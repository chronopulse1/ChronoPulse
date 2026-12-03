#include "TourbillonPolarModel.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace TourbillonPolar {
namespace {

constexpr double kFullCircleDegrees = 360.0;
constexpr double kMinBinWidthDegrees = 1.0;
constexpr double kMaxBinWidthDegrees = 45.0;
constexpr double kBphMaterialChangeFraction = 0.02;

struct Accumulator
{
    double sum = 0.0;
    std::size_t count = 0;

    void add(double value)
    {
        if (!std::isfinite(value))
            return;
        sum += value;
        ++count;
    }

    AverageValue average() const
    {
        AverageValue result;
        result.count = count;
        result.valid = count > 0;
        result.value = result.valid ? sum / static_cast<double>(count) : 0.0;
        return result;
    }
};

struct BinAccumulator
{
    Accumulator rate;
    Accumulator beatError;
    Accumulator amplitude;
};

double normalizeDegreesImpl(double degrees)
{
    double value = std::fmod(degrees, kFullCircleDegrees);
    if (value < 0.0)
        value += kFullCircleDegrees;
    if (value >= kFullCircleDegrees)
        value -= kFullCircleDegrees;
    return value;
}

std::size_t binIndexForAngleImpl(double angleDegrees,
                             double binWidthDegrees,
                             std::size_t binCount)
{
    if (binCount == 0)
        return 0;

    // Bins are centred on exact cardinal angles.  Adding half a bin before
    // floor() means P000/P090/P180/P270 belong to their natural bins rather
    // than sitting on an implementation-dependent boundary.
    const double centered = normalizeDegreesImpl(
        angleDegrees + binWidthDegrees / 2.0);
    const std::size_t index = static_cast<std::size_t>(
        std::floor(centered / binWidthDegrees));
    return index % binCount;
}

CardinalResult cardinalFromBin(const std::vector<BinAccumulator>& bins,
                               std::size_t index)
{
    CardinalResult result;
    if (index >= bins.size())
        return result;
    result.rate = bins[index].rate.average();
    result.beatError = bins[index].beatError.average();
    result.amplitude = bins[index].amplitude.average();
    return result;
}

AverageValue combineCardinalMetric(const std::array<std::size_t, 4>& indices,
                                   const std::vector<BinAccumulator>& bins,
                                   Metric metric)
{
    double sum = 0.0;
    std::size_t contributingSamples = 0;
    for (const std::size_t index : indices)
    {
        if (index >= bins.size())
            return {};

        AverageValue value;
        switch (metric)
        {
        case Metric::Rate:      value = bins[index].rate.average(); break;
        case Metric::BeatError: value = bins[index].beatError.average(); break;
        case Metric::Amplitude: value = bins[index].amplitude.average(); break;
        }
        // Xv is defined only when all four cardinal values exist.  Returning an
        // invalid result is safer than silently averaging a partial set.
        if (!value.valid)
            return {};
        sum += value.value;
        contributingSamples += value.count;
    }

    AverageValue result;
    result.valid = true;
    result.value = sum / static_cast<double>(indices.size());
    result.count = contributingSamples;
    return result;
}

} // namespace

Model::Model()
{
    clear();
}

const Model::RotationTimeList& Model::supportedRotationTimes()
{
    return TourbillonPolar::kSupportedRotationTimes;
}

bool Model::isSupportedRotationTime(int seconds)
{
    return TourbillonPolar::isSupportedRotationTime(seconds);
}

bool Model::isValidConfig(const Config& config)
{
    if (!TourbillonPolar::isValidRotationDirection(config.direction))
        return false;
    if (!isSupportedRotationTime(config.rotationSeconds))
        return false;
    if (!TourbillonPolar::isValidRotationCount(
            config.rotationSeconds, config.rotations))
    {
        return false;
    }
    if (!std::isfinite(config.binWidthDegrees)
        || config.binWidthDegrees < kMinBinWidthDegrees
        || config.binWidthDegrees > kMaxBinWidthDegrees)
    {
        return false;
    }

    const double binCount = kFullCircleDegrees / config.binWidthDegrees;
    return std::fabs(binCount - std::round(binCount)) < 1.0e-9;
}

Analysis Model::analyzeHistory(const Config& config,
                               const std::vector<HistoryPoint>& history)
{
    Analysis analysis;
    if (!isValidConfig(config))
        return analysis;

    const std::size_t binCount = static_cast<std::size_t>(
        std::llround(kFullCircleDegrees / config.binWidthDegrees));
    std::vector<BinAccumulator> accumulators(binCount);
    Accumulator overallRate;
    Accumulator overallBeatError;
    Accumulator overallAmplitude;

    for (const HistoryPoint& point : history)
    {
        if (!point.measurement.valid || !std::isfinite(point.angleDegrees))
            continue;

        const std::size_t index = binIndexForAngleImpl(
            point.angleDegrees, config.binWidthDegrees, binCount);
        BinAccumulator& bin = accumulators[index];

        if (std::isfinite(point.measurement.rateSecondsPerDay))
        {
            bin.rate.add(point.measurement.rateSecondsPerDay);
            overallRate.add(point.measurement.rateSecondsPerDay);
        }
        if (std::isfinite(point.measurement.beatErrorMilliseconds))
        {
            bin.beatError.add(point.measurement.beatErrorMilliseconds);
            overallBeatError.add(point.measurement.beatErrorMilliseconds);
        }
        if (std::isfinite(point.measurement.amplitudeDegrees)
            && point.measurement.amplitudeDegrees > 0.0)
        {
            bin.amplitude.add(point.measurement.amplitudeDegrees);
            overallAmplitude.add(point.measurement.amplitudeDegrees);
        }
    }

    analysis.bins.reserve(binCount);
    for (std::size_t index = 0; index < binCount; ++index)
    {
        BinResult result;
        result.angleDegrees = normalizeDegreesImpl(
            static_cast<double>(index) * config.binWidthDegrees);
        result.rate = accumulators[index].rate.average();
        result.beatError = accumulators[index].beatError.average();
        result.amplitude = accumulators[index].amplitude.average();
        analysis.bins.push_back(result);
    }

    const std::array<std::size_t, 4> cardinalIndexes{
        binIndexForAngleImpl(0.0, config.binWidthDegrees, binCount),
        binIndexForAngleImpl(90.0, config.binWidthDegrees, binCount),
        binIndexForAngleImpl(180.0, config.binWidthDegrees, binCount),
        binIndexForAngleImpl(270.0, config.binWidthDegrees, binCount)
    };

    analysis.summary.p000 = cardinalFromBin(accumulators, cardinalIndexes[0]);
    analysis.summary.p090 = cardinalFromBin(accumulators, cardinalIndexes[1]);
    analysis.summary.p180 = cardinalFromBin(accumulators, cardinalIndexes[2]);
    analysis.summary.p270 = cardinalFromBin(accumulators, cardinalIndexes[3]);
    analysis.summary.xv.rate = combineCardinalMetric(
        cardinalIndexes, accumulators, Metric::Rate);
    analysis.summary.xv.beatError = combineCardinalMetric(
        cardinalIndexes, accumulators, Metric::BeatError);
    analysis.summary.xv.amplitude = combineCardinalMetric(
        cardinalIndexes, accumulators, Metric::Amplitude);
    analysis.summary.xp.rate = overallRate.average();
    analysis.summary.xp.beatError = overallBeatError.average();
    analysis.summary.xp.amplitude = overallAmplitude.average();
    return analysis;
}

void Model::clear()
{
    armed_ = false;
    haveReference_ = false;
    complete_ = false;
    phaseLost_ = false;
    referenceBph_ = 0;
    referenceBeatIndex_ = -1;
    lastCompletedBeatIndex_ = -1;
    history_.clear();
}

bool Model::arm(const Config& config)
{
    clear();
    if (!isValidConfig(config))
        return false;

    config_ = config;
    armed_ = true;
    return true;
}

bool Model::loadHistorical(const Config& config,
                           int referenceBph,
                           std::int64_t referenceBeatIndex,
                           const std::vector<HistoryPoint>& history,
                           bool completedNormally)
{
    clear();
    if (!isValidConfig(config) || referenceBph <= 0
        || referenceBeatIndex < 0 || history.empty())
    {
        return false;
    }

    // Stored history is display-only. Do not arm the model: ingest() therefore
    // remains fail-closed if a caller accidentally routes a live sample to a
    // historical result.
    config_ = config;
    referenceBph_ = referenceBph;
    referenceBeatIndex_ = referenceBeatIndex;
    haveReference_ = true;
    complete_ = completedNormally;
    history_ = history;

    lastCompletedBeatIndex_ = referenceBeatIndex_;
    for (const HistoryPoint& point : history_)
    {
        if (point.completedBeatIndex >= referenceBeatIndex_)
            lastCompletedBeatIndex_ = std::max(lastCompletedBeatIndex_,
                                               point.completedBeatIndex);
    }
    return true;
}

bool Model::beginAtBeatIndex(std::int64_t beatIndex, int bph)
{
    if (!armed_ || haveReference_ || beatIndex < 0 || bph <= 0)
        return false;

    referenceBeatIndex_ = beatIndex;
    referenceBph_ = bph;
    haveReference_ = true;
    lastCompletedBeatIndex_ = beatIndex - 1;
    return true;
}

IngestStatus Model::ingest(std::int64_t completedBeatIndex,
                           int currentBph,
                           const Measurement& measurement)
{
    if (!armed_ || complete_ || phaseLost_ || !haveReference_)
        return IngestStatus::Ignored;
    if (!measurement.valid || completedBeatIndex < referenceBeatIndex_)
        return IngestStatus::Ignored;
    if (completedBeatIndex <= lastCompletedBeatIndex_)
        return IngestStatus::Ignored;

    if (materiallyDifferentBph(currentBph, referenceBph_))
    {
        phaseLost_ = true;
        return IngestStatus::PhaseLost;
    }

    const double beatOffset = static_cast<double>(
        completedBeatIndex - referenceBeatIndex_);

    // The terminal P000 is a completion marker, not an additional sample. If
    // it were retained, an N-revolution run would contain N+1 P000 values
    // while every other angular position contained only N contributions.
    if (beatOffset + 1.0e-9 >= targetBeatOffset())
    {
        lastCompletedBeatIndex_ = completedBeatIndex;
        complete_ = true;
        return IngestStatus::Completed;
    }

    HistoryPoint point;
    point.completedBeatIndex = completedBeatIndex;
    point.angleDegrees = angleForBeatIndex(completedBeatIndex);
    point.revolution = revolutionForBeatIndex(completedBeatIndex);
    point.measurement = measurement;
    history_.push_back(point);

    lastCompletedBeatIndex_ = completedBeatIndex;
    return IngestStatus::Accepted;
}

double Model::beatsPerRevolution() const
{
    if (!haveReference_ || referenceBph_ <= 0 || config_.rotationSeconds <= 0)
        return 0.0;
    return static_cast<double>(referenceBph_)
        * static_cast<double>(config_.rotationSeconds) / 3600.0;
}

double Model::targetBeatOffset() const
{
    return beatsPerRevolution() * static_cast<double>(config_.rotations);
}

double Model::angleForBeatIndex(std::int64_t beatIndex) const
{
    const double beatsPerRev = beatsPerRevolution();
    if (!haveReference_ || beatsPerRev <= 0.0)
        return 0.0;

    const double beatOffset = static_cast<double>(beatIndex - referenceBeatIndex_);
    double angle = beatOffset * kFullCircleDegrees / beatsPerRev;
    if (config_.direction == RotationDirection::CounterClockwise)
        angle = -angle;
    return normalizeDegrees(angle);
}

double Model::currentAngleDegrees() const
{
    if (!haveReference_)
        return 0.0;
    const std::int64_t index = lastCompletedBeatIndex_ >= referenceBeatIndex_
        ? lastCompletedBeatIndex_ : referenceBeatIndex_;
    return angleForBeatIndex(index);
}

int Model::currentRevolution() const
{
    if (!haveReference_)
        return 0;
    const std::int64_t index = lastCompletedBeatIndex_ >= referenceBeatIndex_
        ? lastCompletedBeatIndex_ : referenceBeatIndex_;
    return revolutionForBeatIndex(index);
}

double Model::progressFraction() const
{
    const double target = targetBeatOffset();
    if (!haveReference_ || target <= 0.0)
        return 0.0;
    const std::int64_t index = lastCompletedBeatIndex_ >= referenceBeatIndex_
        ? lastCompletedBeatIndex_ : referenceBeatIndex_;
    const double offset = std::max<double>(
        0.0, static_cast<double>(index - referenceBeatIndex_));
    return std::clamp(offset / target, 0.0, 1.0);
}

std::vector<BinResult> Model::bins() const
{
    return analyzeHistory(config_, history_).bins;
}

Summary Model::summary() const
{
    return analyzeHistory(config_, history_).summary;
}

double Model::normalizeDegrees(double degrees)
{
    return normalizeDegreesImpl(degrees);
}

bool Model::materiallyDifferentBph(int a, int b)
{
    if (a <= 0 || b <= 0)
        return true;
    return std::abs(a - b)
        > static_cast<int>(std::floor(static_cast<double>(b)
                                     * kBphMaterialChangeFraction));
}

std::size_t Model::binIndexForAngle(double angleDegrees) const
{
    const std::size_t binCount = static_cast<std::size_t>(
        std::llround(kFullCircleDegrees / config_.binWidthDegrees));
    return binIndexForAngleImpl(
        angleDegrees, config_.binWidthDegrees, binCount);
}

int Model::revolutionForBeatIndex(std::int64_t beatIndex) const
{
    const double beatsPerRev = beatsPerRevolution();
    if (!haveReference_ || beatsPerRev <= 0.0)
        return 0;

    const double offset = std::max<double>(
        0.0, static_cast<double>(beatIndex - referenceBeatIndex_));
    const int revolution = static_cast<int>(std::floor(offset / beatsPerRev)) + 1;
    return std::clamp(revolution, 1, config_.rotations);
}

} // namespace TourbillonPolar
