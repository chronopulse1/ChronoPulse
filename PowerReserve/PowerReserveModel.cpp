#include "PowerReserveModel.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace PowerReserve
{
namespace
{
// Showing the no-beat countdown is separate from the three-minute stop rule
// and from the maximum interval accepted for integrating measurements.
constexpr double noBeatsStatusDelayMilliseconds = 2000.0;

double value(const Point &p, int metric)
{
    return metric == 0 ? p.rate : metric == 1 ? p.amplitude : p.accumulatedSeconds;
}
void sortUnique(std::vector<Point> &points)
{
    std::sort(points.begin(), points.end(),
              [](const Point &a, const Point &b) { return a.milliseconds < b.milliseconds; });
    points.erase(std::unique(points.begin(), points.end(), [](const Point &a, const Point &b)
                             { return a.milliseconds == b.milliseconds; }),
                 points.end());
}
} // namespace
bool isActive(State state)
{
    return state == State::WaitingForBeats || state == State::Ticking || state == State::NoBeats;
}
void Model::acceptedBeat(std::int64_t ms, double period)
{
    if (!isActive(state_) || ms < 0 || !std::isfinite(period) || period <= 0.0 ||
        ms <= candidateBeat_)
        return;
    // A detector slice can contain the first returning beat AFTER the full
    // confirmation interval. It must not erase a stop already established by
    // the preceding silent PCM just because events are delivered in a batch.
    if (lastBeat_ >= 0 && ms - lastBeat_ >= confirmationMilliseconds)
    {
        observed_ = std::max(observed_, ms);
        state_ = State::Completed;
        return;
    }
    const auto delta = ms - candidateBeat_;
    // The analytics engine already rejects off-grid triggers. Require four
    // consecutive accepted, synchronized beats as an additional startup /
    // reacquisition guard so one workshop click cannot reset the countdown.
    if (candidateBeat_ < 0 || delta < period * 0.5 || delta > period * 1.5)
        consecutiveBeats_ = 1;
    else
        consecutiveBeats_ = std::min(4, consecutiveBeats_ + 1);
    candidateBeat_ = ms;
    period_ = period;
    if (consecutiveBeats_ >= 4)
    {
        lastBeat_ = ms;
        state_ = State::Ticking;
    }
}
void Model::audioAdvanced(std::int64_t ms)
{
    if (!isActive(state_) || ms < observed_)
        return;
    observed_ = ms;
    if (lastBeat_ < 0)
        return; // Never declare an unobserved watch exhausted.
    const auto absent = ms - lastBeat_;
    if (absent >= confirmationMilliseconds)
        state_ = State::Completed;
    else if (absent >= std::max(noBeatsStatusDelayMilliseconds, 4.0 * period_))
        state_ = State::NoBeats;
}
void Model::stop(bool interrupted)
{
    if (finalized_)
        return;
    if (isActive(state_))
        state_ = interrupted ? State::Interrupted : State::Stopped;
    finishTrend();
    // A completed reserve ends at the last beat, not at confirmation. Record
    // a missing measurement tail (e.g. amplitude faded before ticking ended)
    // without extrapolating rate through it or counting confirmation as reserve.
    const auto end = state_ == State::Completed ? lastBeat_ : observed_;
    const auto first = haveMeasurement_ ? previous_.milliseconds : 0;
    if (end > first)
    {
        readyGaps_.push_back({first, end});
        ++gapCount_;
        gapMilliseconds_ += end - first;
    }
    finalized_ = true;
}
bool Model::measurement(std::int64_t ms, double rate, double amplitude, bool provisional)
{
    if (!isActive(state_) || ms < 0 || !std::isfinite(rate) || !std::isfinite(amplitude) ||
        amplitude <= 0.0 || ms <= lastDisplayTime_)
        return false;
    if (lastDisplayTime_ >= 0
        && (displayInvalidated_ || ms - lastDisplayTime_ > measurementGapMilliseconds))
        readyDisplayGaps_.push_back({lastDisplayTime_, ms, true});
    lastDisplayTime_ = ms;
    displayInvalidated_ = false;
    if (bucketUsed_ && bucket_[0].provisional != provisional)
        sealBucket();
    if (provisional)
    {
        // Display-only estimates neither advance integration nor provide its
        // next trapezoid endpoint. Resume complete measurements across a gap.
        measurementInvalidated_ = true;
        Point point{ms, rate, amplitude, accumulated_, true};
        if (bucketUsed_ && ms / trendBucketMilliseconds != bucketIndex_)
            sealBucket();
        addToBucket(point);
        return true;
    }
    const auto dt = haveMeasurement_ ? ms - previous_.milliseconds : ms;
    const bool gap =
        !haveMeasurement_ || measurementInvalidated_ || dt > measurementGapMilliseconds;
    if (gap)
    {
        sealBucket();
        if (dt > 0)
        {
            readyGaps_.push_back({haveMeasurement_ ? previous_.milliseconds : 0, ms});
            ++gapCount_;
            gapMilliseconds_ += dt;
        }
    }
    else
    {
        // Trapezoidal integration uses complete source readings BEFORE any
        // trend reduction. Unknown intervals contribute no invented error.
        accumulated_ += (previous_.rate + rate) * 0.5 * static_cast<double>(dt) / 86400000.0;
        covered_ += dt;
    }
    Point point{ms, rate, amplitude, accumulated_};
    if (bucketUsed_ && ms / trendBucketMilliseconds != bucketIndex_)
        sealBucket();
    addToBucket(point);
    previous_ = point;
    haveMeasurement_ = true;
    measurementInvalidated_ = false;
    return true;
}
void Model::invalidateMeasurement()
{
    measurementInvalidated_ = true;
    displayInvalidated_ = true;
    sealBucket();
}
void Model::nominalBphChanged()
{
    if (!isActive(state_))
        return;
    // Retain the last confirmed beat as both the stop-countdown origin and
    // a lower timestamp bound. A BPH change or one new event cannot renew it.
    candidateBeat_ = lastBeat_;
    consecutiveBeats_ = 0;
    invalidateMeasurement();
}
void Model::addToBucket(const Point &point)
{
    if (!bucketUsed_)
    {
        bucket_.fill(point);
        bucketUsed_ = true;
        bucketIndex_ = point.milliseconds / trendBucketMilliseconds;
        return;
    }
    bucket_[7] = point;
    for (int metric = 0; metric < 3; ++metric)
    {
        if (value(point, metric) < value(bucket_[1 + 2 * metric], metric))
            bucket_[1 + 2 * metric] = point;
        if (value(point, metric) > value(bucket_[2 + 2 * metric], metric))
            bucket_[2 + 2 * metric] = point;
    }
}
std::vector<Point> Model::previewPoints() const
{
    std::vector<Point> result;
    if (bucketUsed_)
        result.assign(bucket_.begin(), bucket_.end());
    sortUnique(result);
    return result;
}
void Model::sealBucket()
{
    const auto points = previewPoints();
    readyPoints_.insert(readyPoints_.end(), points.begin(), points.end());
    bucketUsed_ = false;
}
void Model::finishTrend()
{
    sealBucket();
}
std::vector<Point> Model::takePoints()
{
    return std::exchange(readyPoints_, {});
}
std::vector<Gap> Model::takeGaps()
{
    return std::exchange(readyGaps_, {});
}
std::vector<Gap> Model::takeDisplayGaps()
{
    return std::exchange(readyDisplayGaps_, {});
}
} // namespace PowerReserve
