#ifndef AUDIOCAPTUREPOINTQUEUE_H
#define AUDIOCAPTUREPOINTQUEUE_H

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

/*
 * AudioCapturePointQueue
 * ----------------------
 * Fixed-capacity single-producer/single-consumer queue used to transfer
 * cumulative frame-count timestamps from QAudioSource's soft-real-time audio
 * callback to the calibration worker thread.
 *
 * The producer performs only fixed-size writes and lock-free atomic index
 * updates. It does not allocate, lock, emit Qt signals, or call into the
 * estimator. The worker thread owns all timeline, network, and statistical
 * processing and drains this queue from its event loop.
 *
 * Capacity is intentionally generous. It absorbs more than sixteen seconds
 * of worker-thread delay even at an unusually small 1 ms callback period, and
 * several minutes at typical callback periods. Queue exhaustion is treated as
 * an internal continuity failure because the worker could no longer bracket
 * reference observations reliably.
 */
class AudioCapturePointQueue
{
public:
    struct Point
    {
        std::int64_t steadyNanoseconds = 0;
        std::uint64_t totalFrames = 0;
    };

    static constexpr std::size_t Capacity = 16'384;

    AudioCapturePointQueue() = default;
    AudioCapturePointQueue(const AudioCapturePointQueue&) = delete;
    AudioCapturePointQueue& operator=(const AudioCapturePointQueue&) = delete;

    // reset() is called only while the audio producer is stopped.
    void reset() noexcept
    {
        mReadIndex.store(0, std::memory_order_relaxed);
        mWriteIndex.store(0, std::memory_order_relaxed);
        mOverflowed.store(false, std::memory_order_relaxed);
    }

    // Called only by the audio callback thread.
    bool push(const Point& point) noexcept
    {
        const std::size_t write =
            mWriteIndex.load(std::memory_order_relaxed);
        const std::size_t next = increment(write);
        if (next == mReadIndex.load(std::memory_order_acquire)) {
            mOverflowed.store(true, std::memory_order_release);
            return false;
        }

        mPoints[write] = point;
        mWriteIndex.store(next, std::memory_order_release);
        return true;
    }

    // Called only by the calibration worker thread.
    bool pop(Point *point) noexcept
    {
        if (!point)
            return false;

        const std::size_t read =
            mReadIndex.load(std::memory_order_relaxed);
        if (read == mWriteIndex.load(std::memory_order_acquire))
            return false;

        *point = mPoints[read];
        mReadIndex.store(increment(read), std::memory_order_release);
        return true;
    }

    bool overflowed() const noexcept
    {
        return mOverflowed.load(std::memory_order_acquire);
    }

private:
    static constexpr std::size_t increment(std::size_t index) noexcept
    {
        return (index + 1) & (Capacity - 1);
    }

    static_assert((Capacity & (Capacity - 1)) == 0,
                  "Audio capture queue capacity must be a power of two");
    static_assert(std::atomic<std::size_t>::is_always_lock_free,
                  "Audio callback queue indices must be lock-free");
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free,
                  "64-bit frame counters must be lock-free");
    static_assert(std::atomic<std::int64_t>::is_always_lock_free,
                  "64-bit timestamps must be lock-free");

    std::array<Point, Capacity> mPoints {};
    std::atomic<std::size_t> mReadIndex {0};
    std::atomic<std::size_t> mWriteIndex {0};
    std::atomic<bool> mOverflowed {false};
};

#endif // AUDIOCAPTUREPOINTQUEUE_H
