// SimWorker.cpp
#include <QtGlobal>
#include <QFile>
#include <QThread>
#include <QCoreApplication>
#include <QEventLoop>
#include <QMutexLocker>
#include <QDebug>
#include "SimWorker.h"

#include <algorithm>
#include <cstring>

#if defined(Q_OS_WIN)
#define SIM_SAMPLE_PERIOD_MSEC 10
#define DELAY_FUGE_TIME_MS 1
#elif defined(Q_OS_LINUX)
#define SIM_SAMPLE_PERIOD_MSEC 20
#define DELAY_FUGE_TIME_MS 1
#elif defined(Q_OS_APPLE)
#define SIM_SAMPLE_PERIOD_MSEC 10
#define DELAY_FUGE_TIME_MS 1
#elif defined(Q_OS_ANDROID)
#define SIM_SAMPLE_PERIOD_MSEC 20
#define DELAY_FUGE_TIME_MS 1
#endif

#define SIM_NUMBER_OF_SAMPLES (mSamplesPerSecond/(1000/SIM_SAMPLE_PERIOD_MSEC))

TSimWorker::TSimWorker(TMasterAudioDataRaw *RawAudio,int SamplesPerSecond,QObject *parent)
    : QObject(parent), mRawAudio(RawAudio)
{
    mRawAudio->TotalSamplesWritten=0;
    mRawAudio->WriteIndex=0;
    mRawAudio->MainThrd_LastTotalSamplesWritten=0;
    mRawAudio->MainThrd_LastWriteIndex=0;
    mRawAudio->FPS=0.0;
    mRawAudio->SPF=0.0;
    mRawAudio->SPS=0.0;
    mTimerStarted=false;
    mSamplesPerSecond=SamplesPerSecond;
    mLastTime=0.0;
    mFrameCount=0;
    mSampleCount=0;
    mDataInSize=SIM_NUMBER_OF_SAMPLES;
    mDataIn= new float[mDataInSize];
    mAudioOutput = new AudioOutputEngine(this);
}

TSimWorker::~TSimWorker()
{
    mAudioOutput->Stop();
    delete [] mDataIn;
    // Clean up if necessary
    //qInfo() << "SimWorker Destructor";
}


void TSimWorker::SetAudioOutputMode(AudioOutputMode mode)
{
    mAudioOutput->SetMode(mode);
}

void TSimWorker::SetAudioOutputGain(float gain)
{
    mAudioOutput->SetGain(gain);
}

void TSimWorker::SetAudioOutputDevice(const QAudioDevice &device)
{
    mAudioOutput->SetOutputDevice(device);
}

void TSimWorker::ScheduleBeatTone(double absoluteSampleIndex, double sourceSampleRate)
{
    mAudioOutput->ScheduleBeatTone(absoluteSampleIndex, sourceSampleRate);
}

void TSimWorker::StartSim(tgw_synth_config_t cfg)
{
    int                          BytesIn;
    Q_UNUSED(BytesIn);
    mOutputFormat = QAudioFormat();
    mOutputFormat.setSampleRate(mSamplesPerSecond);
    mOutputFormat.setChannelCount(1);
    mOutputFormat.setSampleFormat(QAudioFormat::Float);
    mAudioOutput->SetFormat(mOutputFormat);
    double                       CurrentTime;
    qint64                       Start,Delta,SleepTime;
    char                         err[256];
    tgw_synth_t                  stream;
    tgw_synth_event_t            events[16];
    tgw_synth_fill_result_t      r;
    cfg.sample_rate = mSamplesPerSecond;

    /* tgw_synth_init returns 1 on success, 0 on failure - opposite of the
     * old WatchSynthStream init which returned a bool. The error buffer
     * convention is identical. Also call tgw_synth_validate_config first
     * to catch problems with a useful message before init clamps. */
    if (!tgw_synth_validate_config(&cfg, err, sizeof(err)))
    {
        fprintf(stderr, "sim config invalid: %s\n", err);
        emit SimDone();
        emit finished();
        return;
    }
    if (tgw_synth_init(&stream, &cfg, err, sizeof(err)) != 1)
    {
        fprintf(stderr, "sim init failed: %s\n", err);
        emit SimDone();
        emit finished();
        return;
    }

    if (!mTimerStarted)
    {
        mTimerStarted=true;
        mTimer.start();
    }

    while (1)
    {
        if (QThread::currentThread()->isInterruptionRequested())
            break;

        // These workers use a paced loop rather than a QTimer. Briefly service
        // queued audio-output control signals so Enable, Gain, and Output Device
        // changes take effect during an active Playback/Simulation run.
        QCoreApplication::processEvents(QEventLoop::AllEvents, 1);

        Start=mTimer.elapsed();

        r = tgw_synth_fill(&stream, (float *)mDataIn, mDataInSize, events, 16);
        if (r.samples_written != (size_t)mDataInSize) {
            fprintf(stderr, "short fill\n");
            break;
        }
        if (QThread::currentThread()->isInterruptionRequested())
        {
            break; // Exit loop early
        }
        unsigned int NumberOfSamples=r.samples_written;
        mAudioOutput->WriteMonitorSamples(
            reinterpret_cast<const char *>(mDataIn),
            static_cast<qint64>(NumberOfSamples) * SAMPLE_SIZE);

        bool wrapped = false;
        {
            QMutexLocker lock(&mRawAudio->Mutex);
            const unsigned int tempWriteIndex = mRawAudio->WriteIndex;
            const unsigned int samplesLeft = std::min<unsigned int>(
                NumberOfSamples,
                static_cast<unsigned int>(mRawAudio->NumberOfAudioSamples) - tempWriteIndex);
            std::memcpy(&mRawAudio->Samples[tempWriteIndex],
                        mDataIn,
                        static_cast<std::size_t>(samplesLeft) * SAMPLE_SIZE);
            if (samplesLeft < NumberOfSamples)
            {
                std::memcpy(mRawAudio->Samples,
                            &mDataIn[samplesLeft],
                            static_cast<std::size_t>(NumberOfSamples - samplesLeft) * SAMPLE_SIZE);
                wrapped = true;
            }
            mRawAudio->WriteIndex =
                (tempWriteIndex + NumberOfSamples)
                % static_cast<unsigned int>(mRawAudio->NumberOfAudioSamples);
            mRawAudio->TotalSamplesWritten += NumberOfSamples;
        }
        if (wrapped)
            qInfo() << "MasterPlaybackData Samples Rollover";
        emit SimDataReady(); // Emit data to the main thread

        ++mFrameCount;
        mSampleCount+=NumberOfSamples;
        CurrentTime = mTimer.elapsed()/1000.0;
        if (CurrentTime-mLastTime > 2) // average fps over 2 seconds
        {
            double fdelta;
            fdelta=CurrentTime-mLastTime;
            {
                QMutexLocker lock(&mRawAudio->Mutex);
                mRawAudio->FPS = mFrameCount / fdelta;
                mRawAudio->SPS = mSampleCount / fdelta;
                mRawAudio->SPF = mSampleCount / mFrameCount;
            }
            mLastTime=CurrentTime;
            mFrameCount=0;
            mSampleCount=0;
        }
        Delta=(mTimer.elapsed()-Start)+DELAY_FUGE_TIME_MS;
        SleepTime=SIM_SAMPLE_PERIOD_MSEC-Delta;
        if (SleepTime<0) SleepTime=0;
        QThread::msleep(SleepTime);
    }
    tgw_synth_destroy(&stream);
    mAudioOutput->Stop();
    emit SimDone();
    emit finished();
    //qInfo()<<"After Finish";
}

