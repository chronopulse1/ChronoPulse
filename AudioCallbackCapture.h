#ifndef AUDIOCALLBACKCAPTURE_H
#define AUDIOCALLBACKCAPTURE_H

#include "AudioCapturePointQueue.h"

#include <QSpan>

#include <atomic>
#include <cstdint>

/*
 * AudioCallbackCapture
 * --------------------
 * Soft-real-time-safe bridge between QAudioSource's callback thread and the
 * calibration worker thread. capture() performs no allocation, locking, Qt
 * signal delivery, network work, or statistical calculation.
 *
 * Lifecycle methods are called only while QAudioSource is stopped. capture()
 * has one producer thread; pop() has one consumer thread.
 */
class AudioCallbackCapture
{
public:
    using Point = AudioCapturePointQueue::Point;

    void reset(int channelCount) noexcept;
    void startAccepting() noexcept;
    void stopAccepting() noexcept;

    void capture(QSpan<const float> interleavedSamples,
                 std::int64_t steadyNanoseconds) noexcept;

    bool pop(Point *point) noexcept;
    bool formatError() const noexcept;
    bool overflowed() const noexcept;
    std::int64_t lastCallbackNanoseconds() const noexcept;

private:
    int mChannelCount = 0;
    std::int64_t mProducerLastTimestamp = 0;
    std::atomic<bool> mAccepting {false};
    std::atomic<bool> mFormatError {false};
    std::atomic<std::uint64_t> mTotalFrames {0};
    std::atomic<std::int64_t> mLastCallbackNanoseconds {0};
    AudioCapturePointQueue mPoints;
};

#endif // AUDIOCALLBACKCAPTURE_H
