#ifndef TRACESMOOTHER_H
#define TRACESMOOTHER_H

#include "TraceSegments.h"
#include <array>
#include <cmath>
#include <cstddef>
#include <deque>
#include <vector>

namespace WatchAnalysis::TraceReduction
{

struct TimedTracePoint
{
    long long recordedAtUtcMilliseconds = 0;
    long long elapsedMilliseconds = 0;
    std::array<double, 3> values{};
    bool provisional = false;
};

/**
 * Bounded-memory centered moving average using a physical-time window.
 * Timestamps remain those of the source samples; only metric values change.
 */
class CenteredTraceSmoother
{
public:
    explicit CenteredTraceSmoother(long long windowMilliseconds = 0)
        : mWindowMilliseconds(windowMilliseconds > 0 ? windowMilliseconds : 0)
        , mRadiusMilliseconds(mWindowMilliseconds / 2)
    {
    }

    std::vector<TimedTracePoint> add(const TimedTracePoint& point)
    {
        std::vector<TimedTracePoint> output;
        add(point, &output);
        return output;
    }

    void add(const TimedTracePoint& point,
             std::vector<TimedTracePoint>* output)
    {
        if (!output)
            return;
        if (mWindowMilliseconds <= 0)
        {
            output->push_back(point);
            return;
        }
        if (mHaveLastElapsed
            && (point.elapsedMilliseconds < mLastElapsedMilliseconds
                || point.elapsedMilliseconds - mLastElapsedMilliseconds > TraceHistory::gapMilliseconds
                || point.provisional != mLastProvisional))
        {
            finish(output);
        }

        mWindowSamples.push_back(point);
        mPendingCenters.push_back(point);
        mLastElapsedMilliseconds = point.elapsedMilliseconds;
        mLastProvisional = point.provisional;
        mHaveLastElapsed = true;
        emitReady(point.elapsedMilliseconds, false, output);
    }

    std::vector<TimedTracePoint> finish()
    {
        std::vector<TimedTracePoint> output;
        finish(&output);
        return output;
    }

    void finish(std::vector<TimedTracePoint>* output)
    {
        if (!output)
            return;
        emitReady(0, true, output);
        reset();
    }

    void reset()
    {
        mWindowSamples.clear();
        mPendingCenters.clear();
        mHaveLastElapsed = false;
        mLastElapsedMilliseconds = 0;
    }

private:
    TimedTracePoint averagedPoint(const TimedTracePoint& center) const
    {
        TimedTracePoint result = center;
        const long long minimumElapsed =
            center.elapsedMilliseconds - mRadiusMilliseconds;
        const long long maximumElapsed =
            center.elapsedMilliseconds + mRadiusMilliseconds;

        std::array<long double, 3> sums{};
        std::array<std::size_t, 3> counts{};
        for (const TimedTracePoint& candidate : mWindowSamples)
        {
            if (candidate.elapsedMilliseconds < minimumElapsed
                || candidate.elapsedMilliseconds > maximumElapsed)
            {
                continue;
            }
            for (std::size_t metric = 0; metric < result.values.size(); ++metric)
            {
                const double value = candidate.values[metric];
                if (!std::isfinite(value))
                    continue;
                sums[metric] += static_cast<long double>(value);
                ++counts[metric];
            }
        }
        for (std::size_t metric = 0; metric < result.values.size(); ++metric)
        {
            if (counts[metric] > 0)
            {
                result.values[metric] = static_cast<double>(
                    sums[metric] / static_cast<long double>(counts[metric]));
            }
        }
        return result;
    }

    void emitReady(long long availableThrough,
                   bool flushAll,
                   std::vector<TimedTracePoint>* output)
    {
        while (!mPendingCenters.empty())
        {
            const TimedTracePoint& center = mPendingCenters.front();
            if (!flushAll
                && center.elapsedMilliseconds + mRadiusMilliseconds
                    > availableThrough)
            {
                break;
            }
            output->push_back(averagedPoint(center));
            mPendingCenters.pop_front();

            const long long earliestNeeded = mPendingCenters.empty()
                ? availableThrough - mRadiusMilliseconds
                : mPendingCenters.front().elapsedMilliseconds
                    - mRadiusMilliseconds;
            while (!mWindowSamples.empty()
                   && mWindowSamples.front().elapsedMilliseconds
                       < earliestNeeded)
            {
                mWindowSamples.pop_front();
            }
        }
    }

    long long mWindowMilliseconds = 0;
    long long mRadiusMilliseconds = 0;
    std::deque<TimedTracePoint> mWindowSamples;
    std::deque<TimedTracePoint> mPendingCenters;
    bool mHaveLastElapsed = false;
    bool mLastProvisional = false;
    long long mLastElapsedMilliseconds = 0;
};

} // namespace WatchAnalysis::TraceReduction

#endif // TRACESMOOTHER_H
