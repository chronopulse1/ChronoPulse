#include "AudioCalibrationPolicy.h"

#include "AudioCalibrationSerialization.h"

#include <QtGlobal>

#include <algorithm>
#include <cmath>

namespace AudioCalibrationPolicy
{
namespace
{
bool finiteNonNegative(double value) noexcept
{
    return std::isfinite(value) && value >= 0.0;
}

LimitingFactor dominantUncertaintyComponent(
    const AssessmentInput& input) noexcept
{
    const bool haveStatistical = finiteNonNegative(input.statistical95Ppm);
    const bool haveNetwork = finiteNonNegative(input.networkFloorPpm);

    if (!haveStatistical)
        return LimitingFactor::StatisticalFit;
    if (!haveNetwork)
        return LimitingFactor::NetworkPath;
    return input.networkFloorPpm >= input.statistical95Ppm
        ? LimitingFactor::NetworkPath
        : LimitingFactor::StatisticalFit;
}
}

Requirements requirementsForGrade(Grade grade) noexcept
{
    switch (grade) {
    case Grade::Operational:
        return {kOperationalMaximumUncertaintyPpm,
                kOperationalMinimumSpanSeconds,
                kOperationalMinimumEffectiveObservations,
                0,
                false};
    case Grade::Precision:
        return {kPrecisionMaximumUncertaintyPpm,
                kPrecisionMinimumSpanSeconds,
                kPrecisionMinimumEffectiveObservations,
                0,
                false};
    case Grade::Reference:
        return {kReferenceMaximumUncertaintyPpm,
                kReferenceMinimumSpanSeconds,
                kReferenceMinimumEffectiveObservations,
                kReferenceMinimumIndependentProviders,
                true};
    case Grade::Collecting:
    case Grade::Unavailable:
    default:
        return {};
    }
}

Grade nextGradeAfter(Grade grade) noexcept
{
    switch (grade) {
    case Grade::Unavailable:
    case Grade::Collecting:
        return Grade::Operational;
    case Grade::Operational:
        return Grade::Precision;
    case Grade::Precision:
        return Grade::Reference;
    case Grade::Reference:
    default:
        return Grade::Unavailable;
    }
}

bool gradeAtLeast(Grade grade, Grade minimum) noexcept
{
    return static_cast<int>(grade) >= static_cast<int>(minimum);
}

bool uncertaintyMeets(double uncertaintyPpm,
                      const Requirements& requirements) noexcept
{
    if (!finiteNonNegative(uncertaintyPpm))
        return false;
    return requirements.strictUncertaintyMaximum
        ? uncertaintyPpm < requirements.maximumUncertaintyPpm
        : uncertaintyPpm <= requirements.maximumUncertaintyPpm;
}

bool meetsGrade(Grade grade, const AssessmentInput& input) noexcept
{
    if (!input.audioContinuityValid || !input.haveUncertainty
        || grade == Grade::Unavailable || grade == Grade::Collecting)
    {
        return false;
    }

    const Requirements requirements = requirementsForGrade(grade);
    return uncertaintyMeets(input.uncertaintyPpm, requirements)
        && input.observationSpanSeconds + kMinimumSpanToleranceSeconds
            >= requirements.minimumObservationSpanSeconds
        && input.effectiveObservations
            >= requirements.minimumEffectiveObservations
        && input.qualifiedIndependentProviders
            >= requirements.minimumIndependentProviders;
}

Assessment assess(const AssessmentInput& input) noexcept
{
    Assessment result;
    if (!input.haveUncertainty
        || !finiteNonNegative(input.uncertaintyPpm)
        || input.observationSpanSeconds <= 0.0
        || input.effectiveObservations < 3.0)
    {
        return result;
    }

    result.available = true;
    if (!input.audioContinuityValid) {
        result.grade = Grade::Unavailable;
        result.limitingFactor = LimitingFactor::AudioContinuity;
        return result;
    }

    if (meetsGrade(Grade::Reference, input)) {
        result.grade = Grade::Reference;
    } else if (meetsGrade(Grade::Precision, input)) {
        result.grade = Grade::Precision;
    } else if (meetsGrade(Grade::Operational, input)) {
        result.grade = Grade::Operational;
    } else {
        result.grade = Grade::Collecting;
    }

    result.nextGrade = nextGradeAfter(result.grade);
    if (result.nextGrade != Grade::Unavailable) {
        const Requirements next = requirementsForGrade(result.nextGrade);
        if (input.observationSpanSeconds + kMinimumSpanToleranceSeconds
            < next.minimumObservationSpanSeconds)
        {
            result.limitingFactor = LimitingFactor::ObservationSpan;
        } else if (input.effectiveObservations
                   < next.minimumEffectiveObservations)
        {
            result.limitingFactor = LimitingFactor::EffectiveObservations;
        } else if (input.qualifiedIndependentProviders
                   < next.minimumIndependentProviders)
        {
            result.limitingFactor = LimitingFactor::IndependentProviders;
        } else if (!uncertaintyMeets(input.uncertaintyPpm, next)) {
            result.limitingFactor = dominantUncertaintyComponent(input);
        }
    }

    // Compatibility scores remain secondary. Their serialized band is forced
    // to match the explicit grade so legacy consumers cannot display a
    // contradictory maturity label.
    int rawScore = 0;
    if (input.uncertaintyPpm < kReferenceMaximumUncertaintyPpm)
        rawScore += 45;
    else if (input.uncertaintyPpm <= kPrecisionMaximumUncertaintyPpm)
        rawScore += 40;
    else if (input.uncertaintyPpm <= kOperationalMaximumUncertaintyPpm)
        rawScore += 32;
    else if (input.uncertaintyPpm <= 5.0)
        rawScore += 20;
    else if (input.uncertaintyPpm <= 10.0)
        rawScore += 10;

    if (input.observationSpanSeconds >= kReferenceMinimumSpanSeconds)
        rawScore += 25;
    else if (input.observationSpanSeconds >= kPrecisionMinimumSpanSeconds)
        rawScore += 22;
    else if (input.observationSpanSeconds >= kOperationalMinimumSpanSeconds)
        rawScore += 16;
    else if (input.observationSpanSeconds >= 30.0 * 60.0)
        rawScore += 8;
    else
        rawScore += qBound(0,
                           int(std::lround(input.observationSpanSeconds
                                           / (30.0 * 60.0) * 7.0)),
                           7);

    if (input.effectiveObservations
        >= kReferenceMinimumEffectiveObservations)
    {
        rawScore += 15;
    } else if (input.effectiveObservations
               >= kPrecisionMinimumEffectiveObservations)
    {
        rawScore += 13;
    } else if (input.effectiveObservations
               >= kOperationalMinimumEffectiveObservations)
    {
        rawScore += 11;
    } else if (input.effectiveObservations >= 10.0) {
        rawScore += 5;
    } else {
        rawScore += qBound(
            0, int(std::floor(input.effectiveObservations / 2.0)), 4);
    }

    if (input.medianRoundTripMilliseconds <= 20.0)
        rawScore += 8;
    else if (input.medianRoundTripMilliseconds <= 50.0)
        rawScore += 6;
    else if (input.medianRoundTripMilliseconds <= 100.0)
        rawScore += 4;
    else if (input.medianRoundTripMilliseconds <= 200.0)
        rawScore += 2;

    if (input.qualifiedIndependentProviders >= 2)
        rawScore += 2;

    const int accepted = std::max(0, input.acceptedObservations);
    const int rejected = std::max(0, input.rejectedObservations);
    const int totalObservations = accepted + rejected;
    const double acceptanceRatio = totalObservations > 0
        ? double(accepted) / double(totalObservations)
        : 0.0;
    if (acceptanceRatio >= 0.95)
        rawScore += 3;
    else if (acceptanceRatio >= 0.85)
        rawScore += 2;
    else if (acceptanceRatio >= 0.70)
        rawScore += 1;

    result.score = AudioCalibrationSerialization::normalizeCompatibilityScore(
        result.grade, rawScore);
    return result;
}
}
