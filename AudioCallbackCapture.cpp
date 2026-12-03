#include "AudioCallbackCapture.h"

void AudioCallbackCapture::reset(int channelCount) noexcept
{
    mAccepting.store(false, std::memory_order_relaxed);
    mFormatError.store(false, std::memory_order_relaxed);
    mTotalFrames.store(0, std::memory_order_relaxed);
    mLastCallbackNanoseconds.store(0, std::memory_order_relaxed);
    mChannelCount = channelCount;
    mProducerLastTimestamp = 0;
    mPoints.reset();
}

void AudioCallbackCapture::startAccepting() noexcept
{
    mAccepting.store(true, std::memory_order_release);
}

void AudioCallbackCapture::stopAccepting() noexcept
{
    mAccepting.store(false, std::memory_order_release);
}

void AudioCallbackCapture::capture(
    QSpan<const float> interleavedSamples,
    std::int64_t steadyNanoseconds) noexcept
{
    if (!mAccepting.load(std::memory_order_acquire)
        || interleavedSamples.empty())
    {
        return;
    }

    const qsizetype sampleCount = interleavedSamples.size();
    if (mChannelCount <= 0
        || sampleCount <= 0
        || (sampleCount % mChannelCount) != 0)
    {
        mFormatError.store(true, std::memory_order_release);
        return;
    }

    const std::uint64_t frameCount = static_cast<std::uint64_t>(
        sampleCount / mChannelCount);
    const std::uint64_t totalFrames =
        mTotalFrames.fetch_add(frameCount, std::memory_order_relaxed)
        + frameCount;

    // Enforce strict monotonicity even when a platform's steady clock exposes
    // coarser ticks than the audio callback period.
    if (steadyNanoseconds <= mProducerLastTimestamp)
        steadyNanoseconds = mProducerLastTimestamp + 1;
    mProducerLastTimestamp = steadyNanoseconds;
    mLastCallbackNanoseconds.store(
        steadyNanoseconds, std::memory_order_release);

    mPoints.push({steadyNanoseconds, totalFrames});
}

bool AudioCallbackCapture::pop(Point *point) noexcept
{
    return mPoints.pop(point);
}

bool AudioCallbackCapture::formatError() const noexcept
{
    return mFormatError.load(std::memory_order_acquire);
}

bool AudioCallbackCapture::overflowed() const noexcept
{
    return mPoints.overflowed();
}

std::int64_t AudioCallbackCapture::lastCallbackNanoseconds() const noexcept
{
    return mLastCallbackNanoseconds.load(std::memory_order_acquire);
}
