#include "AudioOutputEngine.h"

#include <QDebug>
#include <QMutex>
#include <QMutexLocker>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>

namespace
{
constexpr double kBeatToneFrequencyHz = 1200.0;
constexpr double kBeatToneDurationSeconds = 0.012;
constexpr double kBeatToneFadeSeconds = 0.002;
constexpr double kBeatToneLevelDbFs = -24.0;
constexpr double kBeatToneVisualDelaySeconds = 0.300;
constexpr double kBeatToneMinimumSchedulingLeadSeconds = 0.050;
constexpr double kPi = 3.14159265358979323846;
}

// Beat-tone output is a continuous pull stream. It always supplies silence to
// QAudioSink and overlays the precomputed tone at scheduled output frames.
// Keeping the sink active avoids the repeated Active/Idle transitions caused
// by sparse 12 ms writes, which are particularly audible with Linux audio
// backends on Raspberry Pi. The fixed-size schedule also avoids allocations in
// the per-beat path.
class BeatToneStream final : public QIODevice
{
public:
    BeatToneStream(const QAudioFormat &format,
                   const QByteArray &waveform,
                   QObject *parent = nullptr)
        : QIODevice(parent)
        , mFormat(format)
        , mWaveform(waveform)
    {
        mBytesPerFrame = mFormat.bytesPerFrame();
        mToneFrames = mBytesPerFrame > 0
            ? mWaveform.size() / mBytesPerFrame
            : 0;
        const qint64 defaultLead = static_cast<qint64>(std::llround(
            kBeatToneVisualDelaySeconds * mFormat.sampleRate()));
        mSchedulingLeadFrames = std::max<qint64>(1, defaultLead);
    }

    bool isSequential() const override
    {
        return true;
    }

    qint64 bytesAvailable() const override
    {
        // This generator is effectively infinite. QAudioSink still requests
        // only the amount needed to refill its bounded internal ring buffer.
        return std::numeric_limits<qint64>::max() / 4;
    }

    void SetOutputBufferFrames(qint64 bufferedFrames)
    {
        QMutexLocker lock(&mMutex);
        const qint64 visualDelayFrames = static_cast<qint64>(std::llround(
            kBeatToneVisualDelaySeconds * mFormat.sampleRate()));
        const qint64 minimumLeadFrames = static_cast<qint64>(std::llround(
            kBeatToneMinimumSchedulingLeadSeconds * mFormat.sampleRate()));

        // mGeneratedFrames points to the end of the data already supplied to
        // QAudioSink. Subtract the sink's queued frames so the audible tone is
        // approximately aligned with the LED's 300 ms delayed flash.
        mSchedulingLeadFrames = std::max(
            minimumLeadFrames,
            visualDelayFrames - std::max<qint64>(0, bufferedFrames));
    }

    void Schedule(double absoluteSampleIndex, double sourceSampleRate)
    {
        if (!std::isfinite(absoluteSampleIndex)
            || absoluteSampleIndex < 0.0
            || sourceSampleRate <= 0
            || mFormat.sampleRate() <= 0
            || mToneFrames <= 0)
        {
            return;
        }

        QMutexLocker lock(&mMutex);
        const qint64 nowFrame = mGeneratedFrames;

        if (!mHaveAnchor || absoluteSampleIndex < mAnchorSourceSample)
        {
            ClearScheduleLocked();
            mHaveAnchor = true;
            mAnchorSourceSample = absoluteSampleIndex;
            mAnchorOutputFrame = nowFrame + mSchedulingLeadFrames;
        }

        const double sourceDelta = absoluteSampleIndex - mAnchorSourceSample;
        qint64 targetFrame = mAnchorOutputFrame
            + static_cast<qint64>(std::llround(
                sourceDelta * static_cast<double>(mFormat.sampleRate())
                / static_cast<double>(sourceSampleRate)));

        const qint64 minimumFutureFrame = nowFrame
            + static_cast<qint64>(std::llround(
                kBeatToneMinimumSchedulingLeadSeconds
                * mFormat.sampleRate()));

        // If processing temporarily falls behind, never play a burst of overdue
        // tones. Re-anchor this accepted beat in the future and preserve the
        // exact source-sample spacing from this point onward.
        if (targetFrame < minimumFutureFrame)
        {
            ClearScheduleLocked();
            mHaveAnchor = true;
            mAnchorSourceSample = absoluteSampleIndex;
            mAnchorOutputFrame = nowFrame + mSchedulingLeadFrames;
            targetFrame = mAnchorOutputFrame;
        }

        if (mScheduleCount > 0
            && targetFrame <= ScheduledAtLocked(mScheduleCount - 1))
        {
            return; // duplicate or out-of-order event
        }

        PushScheduledLocked(targetFrame);
    }

protected:
    qint64 readData(char *data, qint64 maxLength) override
    {
        if (!data || maxLength <= 0 || mBytesPerFrame <= 0)
            return 0;

        const qint64 producedBytes =
            (maxLength / mBytesPerFrame) * mBytesPerFrame;
        if (producedBytes <= 0)
            return 0;

        std::memset(data, 0, static_cast<std::size_t>(producedBytes));

        QMutexLocker lock(&mMutex);
        const qint64 blockStart = mGeneratedFrames;
        const qint64 blockFrames = producedBytes / mBytesPerFrame;
        const qint64 blockEnd = blockStart + blockFrames;

        float *output = reinterpret_cast<float *>(data);
        const float *tone = reinterpret_cast<const float *>(
            mWaveform.constData());
        const int channels = mFormat.channelCount();

        for (int index = 0; index < mScheduleCount; ++index)
        {
            const qint64 toneStart = ScheduledAtLocked(index);
            if (toneStart >= blockEnd)
                break;

            const qint64 toneEnd = toneStart + mToneFrames;
            if (toneEnd <= blockStart)
                continue;

            const qint64 overlapStart = std::max(blockStart, toneStart);
            const qint64 overlapEnd = std::min(blockEnd, toneEnd);
            const qint64 destinationFrame = overlapStart - blockStart;
            const qint64 toneFrame = overlapStart - toneStart;
            const qint64 copyFrames = overlapEnd - overlapStart;

            const qint64 sampleCount = copyFrames * channels;
            std::memcpy(
                output + destinationFrame * channels,
                tone + toneFrame * channels,
                static_cast<std::size_t>(sampleCount) * sizeof(float));
        }

        mGeneratedFrames = blockEnd;
        while (mScheduleCount > 0
               && ScheduledAtLocked(0) + mToneFrames <= mGeneratedFrames)
        {
            PopScheduledLocked();
        }

        return producedBytes;
    }

    qint64 writeData(const char *, qint64) override
    {
        return -1;
    }

private:
    static constexpr int kMaximumScheduledTones = 64;

    qint64 ScheduledAtLocked(int logicalIndex) const
    {
        return mScheduledFrames[
            (mScheduleHead + logicalIndex) % kMaximumScheduledTones];
    }

    void ClearScheduleLocked()
    {
        mScheduleHead = 0;
        mScheduleCount = 0;
    }

    void PushScheduledLocked(qint64 frame)
    {
        // At normal watch rates only a few tones are queued within the delay
        // window. If the fixed queue is ever saturated, discard the oldest
        // pending item rather than allocating or blocking an audio path.
        if (mScheduleCount == kMaximumScheduledTones)
            PopScheduledLocked();

        const int tail =
            (mScheduleHead + mScheduleCount) % kMaximumScheduledTones;
        mScheduledFrames[tail] = frame;
        ++mScheduleCount;
    }

    void PopScheduledLocked()
    {
        if (mScheduleCount <= 0)
            return;
        mScheduleHead =
            (mScheduleHead + 1) % kMaximumScheduledTones;
        --mScheduleCount;
    }

    QAudioFormat mFormat;
    QByteArray mWaveform;
    int mBytesPerFrame = 0;
    qint64 mToneFrames = 0;

    mutable QMutex mMutex;
    qint64 mGeneratedFrames = 0;
    qint64 mSchedulingLeadFrames = 1;
    bool mHaveAnchor = false;
    double mAnchorSourceSample = 0.0;
    qint64 mAnchorOutputFrame = 0;

    std::array<qint64, kMaximumScheduledTones> mScheduledFrames{};
    int mScheduleHead = 0;
    int mScheduleCount = 0;
};

AudioOutputEngine::AudioOutputEngine(QObject *parent)
    : QObject(parent)
{
}

AudioOutputEngine::~AudioOutputEngine()
{
    Stop();
}

void AudioOutputEngine::SetMode(AudioOutputMode mode)
{
    if (mMode == mode)
        return;

    mMode = mode;
    RestartIfActive();
}

void AudioOutputEngine::SetGain(float gain)
{
    mGain = std::clamp(gain, 0.0f, 1.0f);
    if (mSink)
        mSink->setVolume(mGain);
}

void AudioOutputEngine::SetOutputDevice(const QAudioDevice &device)
{
    if (mOutputDevice.id() == device.id())
        return;

    mOutputDevice = device;
    RestartIfActive();
}

void AudioOutputEngine::SetFormat(const QAudioFormat &format)
{
    if (mFormat == format)
        return;

    mFormat = format;
    RebuildBeatTone();
    RestartIfActive();
}

void AudioOutputEngine::RestartIfActive()
{
    Stop();
    StartIfPossible();
}

void AudioOutputEngine::StartIfPossible()
{
    if (mMode == AudioOutputMode::None || mSink || mOutputDevice.isNull()
        || !mFormat.isValid())
    {
        return;
    }

    if (!mOutputDevice.isFormatSupported(mFormat))
    {
        qWarning() << "Audio output disabled: device does not support"
                   << mFormat << mOutputDevice.description();
        return;
    }

    if (mMode == AudioOutputMode::BeatTone && mBeatTone.isEmpty())
        return;

    mSink = new QAudioSink(mOutputDevice, mFormat, this);
    mSink->setVolume(mGain);

    const int bytesPerSecond = mFormat.bytesForDuration(1'000'000);
    if (bytesPerSecond > 0)
        mSink->setBufferSize(bytesPerSecond / 10); // approximately 100 ms

    if (mMode == AudioOutputMode::BeatTone)
    {
        mBeatToneStream = new BeatToneStream(mFormat, mBeatTone, this);
        if (!mBeatToneStream->open(QIODevice::ReadOnly))
        {
            qWarning() << "Unable to open beat-tone generator.";
            Stop();
            return;
        }

        // Pull mode keeps the output clock running continuously with silence
        // between tones. This avoids Linux/Pi backend wake-up jitter.
        mSink->start(mBeatToneStream);
        if (mSink->state() == QAudio::StoppedState
            && mSink->error() != QAudio::NoError)
        {
            qWarning() << "Unable to start beat-tone audio output.";
            Stop();
            return;
        }

        const int bytesPerFrame = mFormat.bytesPerFrame();
        const qint64 bufferedFrames = bytesPerFrame > 0
            ? static_cast<qint64>(mSink->bufferSize()) / bytesPerFrame
            : 0;
        mBeatToneStream->SetOutputBufferFrames(bufferedFrames);
        return;
    }

    mIoDevice = mSink->start();
    if (!mIoDevice)
    {
        qWarning() << "Unable to start monitor audio output.";
        Stop();
    }
}

void AudioOutputEngine::Stop()
{
    mIoDevice.clear();

    if (mSink)
    {
        mSink->stop();
        delete mSink;
        mSink = nullptr;
    }

    if (mBeatToneStream)
    {
        mBeatToneStream->close();
        delete mBeatToneStream;
        mBeatToneStream = nullptr;
    }
}

void AudioOutputEngine::WriteMonitorSamples(const char *data, qint64 bytes)
{
    if (mMode != AudioOutputMode::Monitor || !data || bytes <= 0)
        return;

    if (!mSink)
        StartIfPossible();
    if (!mSink || !mIoDevice)
        return;

    const int bytesPerFrame = mFormat.bytesPerFrame();
    if (bytesPerFrame <= 0)
        return;

    const qint64 writable =
        (std::min(mSink->bytesFree(), bytes) / bytesPerFrame) * bytesPerFrame;
    if (writable > 0)
        mIoDevice->write(data, writable);
}

void AudioOutputEngine::ScheduleBeatTone(double absoluteSampleIndex,
                                         double sourceSampleRate)
{
    if (mMode != AudioOutputMode::BeatTone)
        return;

    if (!mSink)
        StartIfPossible();
    if (!mSink || !mBeatToneStream)
        return;

    // The per-beat path is a fixed-queue insertion only. The waveform was
    // generated once in RebuildBeatTone(), and QAudioSink continuously pulls
    // silence/tone frames on its own clock.
    mBeatToneStream->Schedule(absoluteSampleIndex, sourceSampleRate);
}

void AudioOutputEngine::RebuildBeatTone()
{
    mBeatTone.clear();
    if (!mFormat.isValid() || mFormat.sampleRate() <= 0
        || mFormat.channelCount() <= 0
        || mFormat.sampleFormat() != QAudioFormat::Float)
    {
        return;
    }

    const int frameCount = std::max(
        1, static_cast<int>(std::lround(
               kBeatToneDurationSeconds * mFormat.sampleRate())));
    const int fadeFrames = std::max(
        1, static_cast<int>(std::lround(
               kBeatToneFadeSeconds * mFormat.sampleRate())));
    const int channels = mFormat.channelCount();
    const float amplitude = static_cast<float>(
        std::pow(10.0, kBeatToneLevelDbFs / 20.0));

    mBeatTone.resize(frameCount * channels * static_cast<int>(sizeof(float)));
    float *samples = reinterpret_cast<float *>(mBeatTone.data());

    for (int frame = 0; frame < frameCount; ++frame)
    {
        double envelope = 1.0;
        if (frame < fadeFrames)
        {
            envelope = 0.5 - 0.5 * std::cos(
                kPi * static_cast<double>(frame)
                / static_cast<double>(fadeFrames));
        }
        else if (frame >= frameCount - fadeFrames)
        {
            const int remaining = frameCount - 1 - frame;
            envelope = 0.5 - 0.5 * std::cos(
                kPi * static_cast<double>(remaining)
                / static_cast<double>(fadeFrames));
        }

        const double time = static_cast<double>(frame)
            / static_cast<double>(mFormat.sampleRate());
        const float value = amplitude * static_cast<float>(envelope)
            * static_cast<float>(std::sin(2.0 * kPi
                                         * kBeatToneFrequencyHz * time));
        for (int channel = 0; channel < channels; ++channel)
            samples[frame * channels + channel] = value;
    }
}
