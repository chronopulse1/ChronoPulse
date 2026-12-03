#include "AudioFrameTimeline.h"

#include <algorithm>
#include <cmath>

void AudioFrameTimeline::clear()
{
    mPoints.clear();
}

bool AudioFrameTimeline::append(qint64 steadyNanoseconds,
                                double totalFrames,
                                qint64 historyNanoseconds)
{
    if (steadyNanoseconds < 0
        || !std::isfinite(totalFrames)
        || totalFrames < 0.0
        || historyNanoseconds < 0)
    {
        return false;
    }

    if (!mPoints.empty()) {
        const Point& previous = mPoints.back();
        if (steadyNanoseconds <= previous.steadyNanoseconds
            || totalFrames < previous.totalFrames)
        {
            return false;
        }
    }

    mPoints.push_back({steadyNanoseconds, totalFrames});
    const qint64 oldestAllowed = steadyNanoseconds - historyNanoseconds;
    while (mPoints.size() > 2
           && mPoints.front().steadyNanoseconds < oldestAllowed)
    {
        mPoints.pop_front();
    }
    return true;
}

AudioFrameTimeline::LookupStatus AudioFrameTimeline::framePositionAt(
    qint64 steadyNanoseconds, double *framePosition) const
{
    if (!framePosition || mPoints.empty())
        return LookupStatus::Invalid;

    if (steadyNanoseconds < mPoints.front().steadyNanoseconds)
        return LookupStatus::BeforeHistory;
    if (steadyNanoseconds > mPoints.back().steadyNanoseconds)
        return LookupStatus::AwaitingFuturePoint;

    const auto upper = std::lower_bound(
        mPoints.begin(), mPoints.end(), steadyNanoseconds,
        [](const Point& point, qint64 value) {
            return point.steadyNanoseconds < value;
        });

    if (upper == mPoints.end())
        return LookupStatus::AwaitingFuturePoint;

    if (upper->steadyNanoseconds == steadyNanoseconds) {
        *framePosition = upper->totalFrames;
        return std::isfinite(*framePosition)
            ? LookupStatus::Interpolated : LookupStatus::Invalid;
    }

    if (upper == mPoints.begin())
        return LookupStatus::BeforeHistory;

    const Point& after = *upper;
    const Point& before = *(upper - 1);
    const qint64 span = after.steadyNanoseconds - before.steadyNanoseconds;
    if (span <= 0 || after.totalFrames < before.totalFrames)
        return LookupStatus::Invalid;

    const double fraction = static_cast<double>(
        steadyNanoseconds - before.steadyNanoseconds)
        / static_cast<double>(span);
    *framePosition = before.totalFrames
        + fraction * (after.totalFrames - before.totalFrames);
    return std::isfinite(*framePosition)
        ? LookupStatus::Interpolated : LookupStatus::Invalid;
}

std::size_t AudioFrameTimeline::size() const
{
    return mPoints.size();
}

bool AudioFrameTimeline::empty() const
{
    return mPoints.empty();
}

const AudioFrameTimeline::Point& AudioFrameTimeline::front() const
{
    return mPoints.front();
}

const AudioFrameTimeline::Point& AudioFrameTimeline::back() const
{
    return mPoints.back();
}
