#ifndef AUDIOFRAMETIMELINE_H
#define AUDIOFRAMETIMELINE_H

#include <QtGlobal>

#include <cstddef>
#include <deque>

/**
 * Monotonic audio-frame timeline used by clock calibration.
 *
 * Qt audio backends deliver callback buffers rather than individual samples
 * at perfectly uniform intervals. Calibration timestamps each cumulative
 * callback frame count in the steady-clock domain. A requested instant is used
 * only when bracketed by two real callback points. The class deliberately never
 * extrapolates from the latest point; a newer response is held briefly for the
 * next callback.
 *
 * The class has no QObject or multimedia dependency, which makes the most
 * timing-sensitive part of the worker deterministic and directly testable.
 */
class AudioFrameTimeline
{
public:
    struct Point
    {
        qint64 steadyNanoseconds = 0;
        double totalFrames = 0.0;
    };

    enum class LookupStatus
    {
        Interpolated,
        BeforeHistory,
        AwaitingFuturePoint,
        Invalid
    };

    void clear();

    // Returns false for non-monotonic timestamps, decreasing frame counts, or
    // non-finite input.  At least two points are retained while old history is
    // trimmed so a boundary instant can still be interpolated safely.
    bool append(qint64 steadyNanoseconds,
                double totalFrames,
                qint64 historyNanoseconds);

    LookupStatus framePositionAt(qint64 steadyNanoseconds,
                                 double *framePosition) const;

    std::size_t size() const;
    bool empty() const;
    const Point& front() const;
    const Point& back() const;

private:
    std::deque<Point> mPoints;
};

#endif // AUDIOFRAMETIMELINE_H
