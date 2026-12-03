#include "IsochronismCurveAggregator.h"

#include <algorithm>
#include <cmath>

namespace Isochronism
{
namespace
{
constexpr double kMadToSigma = 1.4826;

double median(std::vector<double> values)
{
    if (values.empty())
        return 0.0;

    const std::size_t middleIndex = values.size() / 2;
    auto middle = values.begin() + static_cast<std::ptrdiff_t>(middleIndex);
    std::nth_element(values.begin(), middle, values.end());
    const double upper = *middle;
    if ((values.size() & 1U) != 0U)
        return upper;

    const double lower = *std::max_element(values.begin(), middle);
    return 0.5 * (lower + upper);
}
}

RobustMeanResult robustMean(const std::vector<double>& values,
                            double gateSigma,
                            double absoluteGateFloor)
{
    RobustMeanResult result;
    std::vector<double> finiteValues;
    finiteValues.reserve(values.size());
    for (const double value : values)
    {
        if (std::isfinite(value))
            finiteValues.push_back(value);
    }
    result.inputCount = finiteValues.size();
    if (finiteValues.empty())
        return result;

    const double center = median(finiteValues);
    std::vector<double> deviations;
    deviations.reserve(finiteValues.size());
    for (const double value : finiteValues)
        deviations.push_back(std::fabs(value - center));

    const double mad = median(std::move(deviations));
    const double normalizedSigma = std::isfinite(gateSigma) && gateSigma >= 0.0
        ? gateSigma : 0.0;
    const double normalizedFloor =
        std::isfinite(absoluteGateFloor) && absoluteGateFloor >= 0.0
            ? absoluteGateFloor : 0.0;
    const double threshold = std::max(
        normalizedFloor, normalizedSigma * kMadToSigma * mad);

    // The median itself always passes. Use long double for the accumulation so
    // unusually large but legitimate rates do not lose avoidable precision.
    long double sum = 0.0L;
    for (const double value : finiteValues)
    {
        if (std::fabs(value - center) <= threshold)
        {
            sum += static_cast<long double>(value);
            ++result.usedCount;
        }
    }
    if (result.usedCount == 0)
        return result;

    result.value = static_cast<double>(
        sum / static_cast<long double>(result.usedCount));
    result.valid = std::isfinite(result.value);
    return result;
}

CurveSampleAggregator::CurveSampleAggregator(CurveAggregationConfig config)
    : config_(config)
{
    if (config_.bucketDurationMilliseconds <= 0)
        config_.bucketDurationMilliseconds = 10000;
    if (config_.minimumSamplesPerBucket == 0)
        config_.minimumSamplesPerBucket = 1;
    if (!std::isfinite(config_.madGateSigma) || config_.madGateSigma < 0.0)
        config_.madGateSigma = 3.5;
    if (!std::isfinite(config_.rateGateFloorSecondsPerDay)
        || config_.rateGateFloorSecondsPerDay < 0.0)
    {
        config_.rateGateFloorSecondsPerDay = 1.0;
    }
    if (!std::isfinite(config_.beatErrorGateFloorMilliseconds)
        || config_.beatErrorGateFloorMilliseconds < 0.0)
    {
        config_.beatErrorGateFloorMilliseconds = 0.02;
    }
    if (!std::isfinite(config_.amplitudeGateFloorDegrees)
        || config_.amplitudeGateFloorDegrees < 0.0)
    {
        config_.amplitudeGateFloorDegrees = 0.5;
    }
}

bool CurveSampleAggregator::isUsable(const CurveInputSample& sample)
{
    return sample.elapsedMilliseconds >= 0
        && std::isfinite(sample.rateSecondsPerDay)
        && std::isfinite(sample.beatErrorMilliseconds)
        && sample.beatErrorMilliseconds >= 0.0
        && std::isfinite(sample.amplitudeDegrees)
        && sample.amplitudeDegrees > 0.0
        && sample.amplitudeDegrees <= 360.0;
}

void CurveSampleAggregator::beginBucket(const CurveInputSample& sample,
                                        std::int64_t bucketIndex)
{
    haveBucket_ = true;
    bucketIndex_ = bucketIndex;
    samples_.clear();
    samples_.push_back(sample);
}

std::optional<CurveAggregate> CurveSampleAggregator::add(
    const CurveInputSample& sample)
{
    if (!isUsable(sample))
        return std::nullopt;

    const std::int64_t newBucket =
        sample.elapsedMilliseconds / config_.bucketDurationMilliseconds;
    if (!haveBucket_)
    {
        beginBucket(sample, newBucket);
        return std::nullopt;
    }

    // Live and database samples are chronological. Ignore a stale row rather
    // than allowing it to reopen an earlier bucket and destabilize the curve.
    if (newBucket < bucketIndex_)
        return std::nullopt;
    if (newBucket == bucketIndex_)
    {
        samples_.push_back(sample);
        return std::nullopt;
    }

    const std::optional<CurveAggregate> completed = finalizeCurrent();
    beginBucket(sample, newBucket);
    return completed;
}

std::optional<CurveAggregate> CurveSampleAggregator::finish()
{
    const std::optional<CurveAggregate> completed = finalizeCurrent();
    reset();
    return completed;
}

void CurveSampleAggregator::reset()
{
    haveBucket_ = false;
    bucketIndex_ = 0;
    samples_.clear();
}

std::optional<CurveAggregate> CurveSampleAggregator::finalizeCurrent() const
{
    if (!haveBucket_ || samples_.size() < config_.minimumSamplesPerBucket)
        return std::nullopt;

    std::vector<double> rates;
    std::vector<double> beatErrors;
    std::vector<double> amplitudes;
    rates.reserve(samples_.size());
    beatErrors.reserve(samples_.size());
    amplitudes.reserve(samples_.size());
    for (const CurveInputSample& sample : samples_)
    {
        rates.push_back(sample.rateSecondsPerDay);
        beatErrors.push_back(sample.beatErrorMilliseconds);
        amplitudes.push_back(sample.amplitudeDegrees);
    }

    const RobustMeanResult rate = robustMean(
        rates, config_.madGateSigma, config_.rateGateFloorSecondsPerDay);
    const RobustMeanResult beatError = robustMean(
        beatErrors, config_.madGateSigma,
        config_.beatErrorGateFloorMilliseconds);
    const RobustMeanResult amplitude = robustMean(
        amplitudes, config_.madGateSigma,
        config_.amplitudeGateFloorDegrees);
    if (!rate.valid || !beatError.valid || !amplitude.valid)
        return std::nullopt;

    CurveAggregate result;
    result.bucketIndex = bucketIndex_;
    result.firstElapsedMilliseconds = samples_.front().elapsedMilliseconds;
    result.lastElapsedMilliseconds = samples_.back().elapsedMilliseconds;
    result.recordedAtUtcMilliseconds =
        samples_.front().recordedAtUtcMilliseconds;
    result.inputSampleCount = samples_.size();
    result.usedRateSampleCount = rate.usedCount;
    result.usedBeatErrorSampleCount = beatError.usedCount;
    result.usedAmplitudeSampleCount = amplitude.usedCount;
    result.rateSecondsPerDay = rate.value;
    result.beatErrorMilliseconds = beatError.value;
    result.amplitudeDegrees = amplitude.value;
    return result;
}

} // namespace Isochronism
