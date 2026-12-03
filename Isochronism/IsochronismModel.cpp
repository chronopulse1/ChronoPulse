#include "IsochronismModel.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

namespace
{
std::string normalizedPosition(std::string value)
{
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), [](unsigned char c) {
        return !std::isspace(c);
    }));
    value.erase(std::find_if(value.rbegin(), value.rend(), [](unsigned char c) {
        return !std::isspace(c);
    }).base(), value.end());
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::toupper(c));
    });
    return value;
}

double signedLargestMagnitude(const std::vector<double>& values)
{
    if (values.empty())
        return 0.0;
    return *std::max_element(values.begin(), values.end(), [](double lhs, double rhs) {
        return std::fabs(lhs) < std::fabs(rhs);
    });
}
}

namespace Isochronism
{

bool isValidState(TestState state)
{
    const int value = static_cast<int>(state);
    return value >= static_cast<int>(TestState::Active)
        && value <= static_cast<int>(TestState::Abandoned);
}

bool isValidPhase(Phase phase)
{
    return phase == Phase::FullyWound || phase == Phase::AfterElapsedTime;
}

bool isRequiredPosition(const std::string& position)
{
    const std::string cleaned = normalizedPosition(position);
    return std::any_of(kRequiredPositions.begin(), kRequiredPositions.end(),
                       [&cleaned](const char* candidate) {
                           return cleaned == candidate;
                       });
}

bool isNihsImPosition(const std::string& position)
{
    // NIHS 93-10 omits 12H. In ChronoPulse's canonical crown identifiers that
    // physical orientation is CR (crown right); Im* deliberately includes it.
    const std::string cleaned = normalizedPosition(position);
    return isRequiredPosition(cleaned) && cleaned != "CR";
}

bool isValidMeasurement(const Measurement& measurement)
{
    return isRequiredPosition(measurement.position)
        && isValidPhase(measurement.phase)
        && std::isfinite(measurement.rateSecondsPerDay)
        && std::isfinite(measurement.beatErrorMilliseconds)
        && std::isfinite(measurement.amplitudeDegrees)
        && measurement.beatErrorMilliseconds >= 0.0
        && measurement.amplitudeDegrees >= 0.0
        && measurement.durationMilliseconds >= 0
        && measurement.sampleCount > 0;
}

CaptureTimelineAssessment assessCaptureTimeline(
    long long firstElapsedMilliseconds,
    long long lastElapsedMilliseconds,
    long long maximumSampleGapMilliseconds,
    long long sampleCount,
    long long targetDurationMilliseconds)
{
    CaptureTimelineAssessment assessment;
    assessment.valid = firstElapsedMilliseconds >= 0
        && lastElapsedMilliseconds >= firstElapsedMilliseconds
        && maximumSampleGapMilliseconds >= 0
        && sampleCount > 0
        && targetDurationMilliseconds > 0;
    if (!assessment.valid)
        return assessment;

    // A fixed integration can legitimately delay the first complete result.
    // Bound that warm-up to five minutes (the longest selectable integration
    // is four minutes), and use half the target for short diagnostic runs.
    const long long latestInitialEndpoint = std::min(
        kMaximumInitialEndpointDelayMilliseconds,
        targetDurationMilliseconds / 2);
    assessment.initialEndpointTimely =
        firstElapsedMilliseconds <= latestInitialEndpoint;

    const long long earliestFreshEndpoint = std::max(
        0LL,
        targetDurationMilliseconds
            - kEndpointFreshnessToleranceMilliseconds);
    assessment.finalEndpointFresh =
        lastElapsedMilliseconds >= earliestFreshEndpoint;

    // Requiring at least half the target interval after the first accepted
    // reading rejects a late reacquisition masquerading as a continuous run.
    const long long observedSpan =
        lastElapsedMilliseconds - firstElapsedMilliseconds;
    assessment.continuityAcceptable =
        sampleCount >= kMinimumAcceptedSampleCount
        && observedSpan >= targetDurationMilliseconds / 2;
    // Endpoint comparison does not require invented values during a gap.
    // The host independently invalidates an actual acquisition-epoch change.
    // Retain missing-interval diagnostics, without treating their length as
    // proof that the preserved fully-wound reference has been lost.
    assessment.hasSampleGaps = maximumSampleGapMilliseconds
        > kDiagnosticSampleGapMilliseconds;
    assessment.accepted = assessment.initialEndpointTimely
        && assessment.finalEndpointFresh
        && assessment.continuityAcceptable;
    return assessment;
}

Analysis analyze(const std::vector<Measurement>& measurements)
{
    Analysis result;
    result.positions.reserve(kRequiredPositions.size());
    for (const char* position : kRequiredPositions)
    {
        PositionAnalysis value;
        value.position = position;
        result.positions.push_back(value);
    }

    // The last valid value wins. This mirrors the database UPSERT contract
    // used when an operator deliberately repeats one ISO position.
    for (const Measurement& source : measurements)
    {
        if (!isValidMeasurement(source))
            continue;
        const std::string position = normalizedPosition(source.position);
        auto destination = std::find_if(
            result.positions.begin(), result.positions.end(),
            [&position](const PositionAnalysis& value) {
                return value.position == position;
            });
        if (destination == result.positions.end())
            continue;

        Measurement cleaned = source;
        cleaned.position = position;
        if (cleaned.phase == Phase::FullyWound)
        {
            destination->fullyWound = cleaned;
            destination->hasFullyWound = true;
        }
        else
        {
            destination->afterElapsed = cleaned;
            destination->hasAfterElapsed = true;
        }
    }

    for (PositionAnalysis& value : result.positions)
    {
        if (value.hasFullyWound)
            ++result.zeroHourCount;
        if (value.hasAfterElapsed)
            ++result.elapsedCount;
        if (value.hasFullyWound && value.hasAfterElapsed)
        {
            value.isochronismSecondsPerDay =
                value.fullyWound.rateSecondsPerDay
                - value.afterElapsed.rateSecondsPerDay;
        }
    }

    result.complete = result.zeroHourCount == kRequiredPositions.size()
        && result.elapsedCount == kRequiredPositions.size();
    if (!result.complete)
        return result;

    std::vector<double> imValues;
    std::vector<double> imStarValues;
    imValues.reserve(5);
    imStarValues.reserve(kRequiredPositions.size());
    double minimumRate0h = std::numeric_limits<double>::infinity();
    double maximumRate0h = -std::numeric_limits<double>::infinity();

    for (const PositionAnalysis& value : result.positions)
    {
        result.meanRate0h += value.fullyWound.rateSecondsPerDay;
        result.meanRateNh += value.afterElapsed.rateSecondsPerDay;
        result.meanBeatError0h += value.fullyWound.beatErrorMilliseconds;
        result.meanBeatErrorNh += value.afterElapsed.beatErrorMilliseconds;
        result.meanAmplitude0h += value.fullyWound.amplitudeDegrees;
        result.meanAmplitudeNh += value.afterElapsed.amplitudeDegrees;
        minimumRate0h = std::min(minimumRate0h,
                                 value.fullyWound.rateSecondsPerDay);
        maximumRate0h = std::max(maximumRate0h,
                                 value.fullyWound.rateSecondsPerDay);
        imStarValues.push_back(value.isochronismSecondsPerDay);
        if (isNihsImPosition(value.position))
            imValues.push_back(value.isochronismSecondsPerDay);
    }

    const double count = static_cast<double>(kRequiredPositions.size());
    result.meanRate0h /= count;
    result.meanRateNh /= count;
    result.meanBeatError0h /= count;
    result.meanBeatErrorNh /= count;
    result.meanAmplitude0h /= count;
    result.meanAmplitudeNh /= count;

    result.dxRateSecondsPerDay = result.meanRate0h - result.meanRateNh;
    result.dxBeatErrorMilliseconds =
        result.meanBeatError0h - result.meanBeatErrorNh;
    result.dxAmplitudeDegrees = result.meanAmplitude0h - result.meanAmplitudeNh;
    result.ieSecondsPerDay = std::fabs(result.dxRateSecondsPerDay);
    result.imSecondsPerDay = signedLargestMagnitude(imValues);
    result.imStarSecondsPerDay = signedLargestMagnitude(imStarValues);
    result.pmaxSecondsPerDay = maximumRate0h - minimumRate0h;
    return result;
}

} // namespace Isochronism
