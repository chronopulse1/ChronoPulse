// AudioWorker.cpp
#include "AudioWorker.h"

#include <QMetaObject>
#include <QThread>
#include <QMutexLocker>

#include <algorithm>
#include <chrono>
#include <cstring>


TAudioWorker::TAudioWorker(TMasterAudioDataRaw *RawAudio,QObject *parent)
    : QObject(parent), mRawAudio(RawAudio)
{
    mRawAudio->TotalSamplesWritten=0;
    mRawAudio->WriteIndex=0;
    mRawAudio->MainThrd_LastTotalSamplesWritten=0;
    mRawAudio->MainThrd_LastWriteIndex=0;
    mRawAudio->FPS=0.0;
    mRawAudio->SPF=0.0;
    mRawAudio->SPS=0.0;
    TimerStarted=false;
    LastTime=0.0;
    FrameCount=0;
    SampleCount=0;
    UserRequestedStop=false;
    mAudioOutput = new AudioOutputEngine(this);
}

TAudioWorker::~TAudioWorker()
{
    // QAudioSource is parented to this worker.  Normal stop and input-failure
    // handling both leave it alive until the worker is destroyed, ensuring it
    // is never deleted from inside one of its own signal/backend callbacks.
}

void TAudioWorker::QueueAudioInputFailure(const char *reason)
{
    if (mFinished || UserRequestedStop || mFailureHandlingQueued)
        return;

    mFailureHandlingQueued = true;

    const QAudio::Error error = mAudioInput
        ? mAudioInput->error()
        : QAudio::FatalError;

    qWarning() << reason << "QAudio error:" << error;

    // stateChanged() can be emitted synchronously by QAudioSource::start() or
    // stop().  Never stop or destroy the source while that emission (or the
    // Windows audio backend callback which caused it) is still on the stack.
    QMetaObject::invokeMethod(this,
                              &TAudioWorker::HandleAudioInputFailure,
                              Qt::QueuedConnection);
}

void TAudioWorker::stateChangeAudioInput(QAudio::State s)
{
    if (s == QAudio::StoppedState && !UserRequestedStop && !mFinished)
    {
        // Prevent readyRead work from using the backend device after Windows
        // has invalidated it.  The QIODevice itself remains owned by
        // QAudioSource and is not deleted here.
        mAudioInputDevice.clear();
        QueueAudioInputFailure("Unexpected audio input stop.");
        return;
    }

    //qDebug() << "Input Audio State change:" << s;
}

void TAudioWorker::StartAudioRecording(QAudioDevice InputDevice,int SampleRate,float gain)
{
    if (mFinished)
        return;

    mInputFormat = QAudioFormat();
    mInputFormat.setSampleRate(SampleRate);
    mInputFormat.setChannelCount(CHANNELS);
    mInputFormat.setSampleFormat(SAMPLE_FORMAT);

    if (mAudioInput) {
        QueueAudioInputFailure("Audio input was started more than once.");
        return;
    }

    if (InputDevice.isNull()) {
        QueueAudioInputFailure("No audio input device was found.");
        return;
    }

    mAudioInput = new QAudioSource(InputDevice,mInputFormat,this);
    mAudioInput->setBufferSize(mInputFormat.bytesForDuration(2000000));
    mAudioInput->setVolume(gain);
    connect(mAudioInput, &QAudioSource::stateChanged,
            this, &TAudioWorker::stateChangeAudioInput);

    {
        QMutexLocker lock(&mRawAudio->Mutex);
        mRawAudio->CaptureStartedSteadyMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    QIODevice * const startedDevice = mAudioInput->start();

    // A backend is allowed to emit StoppedState synchronously from start().
    // In that case stateChangeAudioInput() has already queued the deferred
    // failure handler, so do not attach to a device even if one was returned.
    if (!startedDevice || mFailureHandlingQueued)
    {
        if (!mFailureHandlingQueued)
            QueueAudioInputFailure("QAudioSource::start() returned no input device.");
        return;
    }

    mAudioInputDevice = startedDevice;
    mAudioOutput->SetFormat(mInputFormat);
    connect(mAudioInputDevice.data(), &QIODevice::readyRead,
            this, &TAudioWorker::ProcessAudioInput);
    //qDebug() << "Audio recording started in worker thread.";
}

void TAudioWorker::SetAudioInputGain(float gain)
{
    if(mAudioInput && !mFinished)
        mAudioInput->setVolume(gain);
}


void TAudioWorker::SetAudioOutputMode(AudioOutputMode mode)
{
    mAudioOutput->SetMode(mode);
}

void TAudioWorker::SetAudioOutputGain(float gain)
{
    mAudioOutput->SetGain(gain);
}

void TAudioWorker::SetAudioOutputDevice(const QAudioDevice &device)
{
    mAudioOutput->SetOutputDevice(device);
}

void TAudioWorker::ScheduleBeatTone(double absoluteSampleIndex, double sourceSampleRate)
{
    mAudioOutput->ScheduleBeatTone(absoluteSampleIndex, sourceSampleRate);
}

void TAudioWorker::ProcessAudioInput()
{
    if (mFinished || mFailureHandlingQueued || !mAudioInputDevice)
        return;

    if (!TimerStarted)
    {
        TimerStarted=true;
        Timer.start();
    }
    double CurrentTime;

    QByteArray ba =  mAudioInputDevice->readAll();

    unsigned int NumberOfSamples = ba.length() / SAMPLE_SIZE;
    if (NumberOfSamples == 0)
        return;

    const float* AudioSamples = reinterpret_cast<const float*>(ba.constData());

    mAudioOutput->WriteMonitorSamples(ba.constData(), ba.size());
    bool wrapped = false;
    {
        // Sample bytes and their published position/count form one atomic ring
        // update from the consumer's point of view.
        QMutexLocker lock(&mRawAudio->Mutex);
        const unsigned int tempWriteIndex = mRawAudio->WriteIndex;
        const unsigned int samplesLeft = std::min<unsigned int>(
            NumberOfSamples,
            static_cast<unsigned int>(mRawAudio->NumberOfAudioSamples) - tempWriteIndex);
        std::memcpy(&mRawAudio->Samples[tempWriteIndex],
                    AudioSamples,
                    static_cast<std::size_t>(samplesLeft) * SAMPLE_SIZE);
        if (samplesLeft < NumberOfSamples)
        {
            std::memcpy(mRawAudio->Samples,
                        &AudioSamples[samplesLeft],
                        static_cast<std::size_t>(NumberOfSamples - samplesLeft) * SAMPLE_SIZE);
            wrapped = true;
        }
        mRawAudio->WriteIndex =
            (tempWriteIndex + NumberOfSamples)
            % static_cast<unsigned int>(mRawAudio->NumberOfAudioSamples);
        mRawAudio->TotalSamplesWritten += NumberOfSamples;
        const auto packetMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        if (mRawAudio->LastPacketSteadyMs >= 0)
            mRawAudio->MaximumPacketGapMs = std::max<std::int64_t>(
                mRawAudio->MaximumPacketGapMs, packetMs - mRawAudio->LastPacketSteadyMs);
        mRawAudio->LastPacketSteadyMs = packetMs;
    }
    if (wrapped)
        qInfo() << "MasterAudioData Samples Rollover";
    ++FrameCount;
    SampleCount+=NumberOfSamples;
    CurrentTime = Timer.elapsed()/1000.0;
    if (CurrentTime-LastTime > 2) // average fps over 2 seconds
    {
        double fdelta;
        fdelta=CurrentTime-LastTime;
        {
            QMutexLocker lock(&mRawAudio->Mutex);
            mRawAudio->FPS = FrameCount / fdelta;
            mRawAudio->SPS = SampleCount / fdelta;
            mRawAudio->SPF = SampleCount / FrameCount;
        }
        LastTime=CurrentTime;
        FrameCount=0;
        SampleCount=0;
    }
    //qDebug() << "worker thread: handleResults slot is running in thread" << QThread::currentThreadId()<<" "<<count;
    emit AudioDataReady(); // Emit data to the main thread

}

void TAudioWorker::HandleAudioInputFailure()
{
    if (mFinished)
        return;

    UserRequestedStop = true;
    mAudioOutput->Stop();
    mAudioInputDevice.clear();

    if (mAudioInput) {
        // This runs after the stateChanged/backend callback has returned, so a
        // defensive stop is now safe if start() failed without reaching
        // StoppedState.  The ordinary unplug path is already stopped.
        disconnect(mAudioInput, nullptr, this, nullptr);
        if (mAudioInput->state() != QAudio::StoppedState)
            mAudioInput->stop();
    }

    emit AudioInputDoneInternalError();
    qDebug() << "Audio recording ended after an input error.";
    Finish();
}

void TAudioWorker::Finish()
{
    if (mFinished)
        return;

    mFinished = true;
    emit finished();
}

void TAudioWorker::StopAudioRecording()
{
    if (mFinished)
        return;

    // Set this first because QAudioSource::stop() can synchronously emit
    // StoppedState.  That state change is expected and must not be treated as
    // an unplug/error notification.
    UserRequestedStop = true;
    mAudioOutput->Stop();
    mFailureHandlingQueued = false;

    if (mAudioInputDevice) {
        disconnect(mAudioInputDevice.data(), nullptr, this, nullptr);
        mAudioInputDevice.clear();
    }

    if (mAudioInput) {
        disconnect(mAudioInput, nullptr, this, nullptr);
        mAudioInput->stop();
        // Do not delete mAudioInput here.  It is a child of this worker and is
        // safely destroyed with the worker after the thread finishes.
        //qDebug() << "Audio recording stopped.";
    }

    Finish();
}
