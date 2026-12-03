#ifndef ISOCHRONISMCURVEAGGREGATOR_H
#define ISOCHRONISMCURVEAGGREGATOR_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace Isochronism
{

/**
 * One complete ChronoAnalytics result offered to the ISO curve aggregator.
 *
 * Callers must apply the normal measurement-completeness contract before
 * constructing this value. The aggregator deliberately has no absolute rate
 * limit: a consistently fast or slow watch is valid diagnostic information.
 */
struct CurveInputSample
{
    std::int64_t elapsedMilliseconds = 0;
    std::int64_t recordedAtUtcMilliseconds = 0;
    double rateSecondsPerDay = 0.0;
    double beatErrorMilliseconds = 0.0;
    double amplitudeDegrees = 0.0;
};

/** Result for one fixed acquisition-time bucket. */
struct CurveAggregate
{
    std::int64_t bucketIndex = 0;
    std::int64_t firstElapsedMilliseconds = 0;
    std::int64_t lastElapsedMilliseconds = 0;
    std::int64_t recordedAtUtcMilliseconds = 0;
    std::size_t inputSampleCount = 0;
    std::size_t usedRateSampleCount = 0;
    std::size_t usedBeatErrorSampleCount = 0;
    std::size_t usedAmplitudeSampleCount = 0;
    double rateSecondsPerDay = 0.0;
    double beatErrorMilliseconds = 0.0;
    double amplitudeDegrees = 0.0;
};

struct CurveAggregationConfig
{
    std::int64_t bucketDurationMilliseconds = 10000;
    std::size_t minimumSamplesPerBucket = 5;
    double madGateSigma = 3.5;

    // Absolute floors keep normal quantization from being rejected when a
    // nearly constant bucket has a zero or very small MAD.
    double rateGateFloorSecondsPerDay = 1.0;
    double beatErrorGateFloorMilliseconds = 0.02;
    double amplitudeGateFloorDegrees = 0.5;
};

struct RobustMeanResult
{
    bool valid = false;
    double value = 0.0;
    std::size_t inputCount = 0;
    std::size_t usedCount = 0;
};

/**
 * Returns a mean after a median/MAD gate.
 *
 * The gate is relative to the values in this bucket, not to an application
 * rate limit. Consequently a group centred on +50 s/day is retained, while a
 * lone +50 s/day reading in an otherwise +25 s/day bucket cannot dominate the
 * representative point.
 */
RobustMeanResult robustMean(const std::vector<double>& values,
                            double gateSigma,
                            double absoluteGateFloor);

/**
 * Incremental, bounded-memory ten-second ISO curve aggregation.
 *
 * Both the live widget and database promotion use this exact class. add()
 * completes the preceding bucket when a sample enters a later bucket;
 * finish() optionally emits the final partial bucket if it contains the
 * configured minimum number of complete samples.
 */
class CurveSampleAggregator
{
public:
    explicit CurveSampleAggregator(
        CurveAggregationConfig config = CurveAggregationConfig{});

    std::optional<CurveAggregate> add(const CurveInputSample& sample);
    std::optional<CurveAggregate> finish();
    void reset();

    const CurveAggregationConfig& config() const { return config_; }

private:
    std::optional<CurveAggregate> finalizeCurrent() const;
    void beginBucket(const CurveInputSample& sample, std::int64_t bucketIndex);
    static bool isUsable(const CurveInputSample& sample);

    CurveAggregationConfig config_;
    bool haveBucket_ = false;
    std::int64_t bucketIndex_ = 0;
    std::vector<CurveInputSample> samples_;
};

} // namespace Isochronism

#endif // ISOCHRONISMCURVEAGGREGATOR_H
