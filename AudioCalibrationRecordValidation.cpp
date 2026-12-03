#include "AudioCalibrationRecordValidation.h"

#include "AudioCalibrationPolicy.h"
#include "AudioCalibrationSerialization.h"
#include "SntpProviderConfiguration.h"

#include <QSet>

#include <algorithm>
#include <cmath>

namespace AudioCalibrationRecordValidation
{
namespace
{
constexpr double kMaximumRateDeviationFraction = 0.005;
constexpr double kNumericalTolerance = 1.0e-9;

bool finiteNonNegative(double value) noexcept
{
    return std::isfinite(value) && value >= 0.0;
}

bool finiteValue(double value) noexcept
{
    return std::isfinite(value);
}

bool noGreaterThan(double value, double upperBound) noexcept
{
    const double tolerance = std::max(
        kNumericalTolerance,
        std::abs(upperBound) * kNumericalTolerance);
    return value <= upperBound + tolerance;
}

bool measuredRateIsPlausible(double measured, int nominalRate) noexcept
{
    return nominalRate > 0
        && finiteValue(measured)
        && measured > nominalRate * (1.0 - kMaximumRateDeviationFraction)
        && measured < nominalRate * (1.0 + kMaximumRateDeviationFraction);
}

bool legacyEvidenceMeetsGrade(const AudioCalibrationRecord& record,
                              AudioCalibrationGrade grade) noexcept
{
    // A pre-v11.2 record has no temporal-block or independent-provider
    // evidence. It remains fully usable, but cannot inherit the strengthened
    // Reference claim introduced in v11.2.
    if (!record.audioContinuityValid
        || grade == AudioCalibrationGrade::Reference)
    {
        return false;
    }

    const AudioCalibrationPolicy::Requirements requirements =
        AudioCalibrationPolicy::requirementsForGrade(grade);
    return AudioCalibrationPolicy::uncertaintyMeets(
               record.uncertaintyPpm, requirements)
        && record.observationSpanSeconds
                + AudioCalibrationPolicy::kMinimumSpanToleranceSeconds
            >= requirements.minimumObservationSpanSeconds
        && record.effectiveObservations
            >= requirements.minimumEffectiveObservations;
}

QString validateTemporalSegment(
    const AudioCalibrationTemporalSegmentStatistics& segment,
    int nominalSampleRate)
{
    if (segment.label.trimmed().isEmpty()
        || !finiteNonNegative(segment.startOffsetSeconds)
        || !finiteValue(segment.endOffsetSeconds)
        || segment.endOffsetSeconds <= segment.startOffsetSeconds
        || segment.acceptedObservations < 0
        || !finiteNonNegative(segment.effectiveObservations)
        || segment.effectiveObservations
            > static_cast<double>(segment.acceptedObservations)
                + kNumericalTolerance
        || !finiteValue(segment.errorPpm))
    {
        return QStringLiteral(
            "A persisted temporal segment contains invalid bounds or counts.");
    }

    if (segment.measuredSampleRate != 0.0
        && !measuredRateIsPlausible(
            segment.measuredSampleRate, nominalSampleRate))
    {
        return QStringLiteral(
            "A persisted temporal segment contains an implausible sample rate.");
    }

    if (segment.haveStatistical95Interval
        && (!finiteNonNegative(segment.statistical95Ppm)
            || segment.measuredSampleRate == 0.0))
    {
        return QStringLiteral(
            "A persisted temporal segment contains an invalid confidence interval.");
    }
    if (segment.qualifiedForStability
        && (!segment.haveStatistical95Interval
            || segment.acceptedObservations <= 0))
    {
        return QStringLiteral(
            "A qualified temporal segment is missing regression evidence.");
    }
    return {};
}

QString validateReference(
    const AudioCalibrationReferenceStatistics& reference,
    int nominalSampleRate)
{
    if (reference.providerIdentity.trimmed().isEmpty()
        || reference.endpointReplacementCount < 0
        || reference.acceptedObservations < 0
        || !finiteNonNegative(reference.effectiveObservations)
        || reference.effectiveObservations
            > static_cast<double>(reference.acceptedObservations)
                + kNumericalTolerance
        || !finiteNonNegative(reference.observationSpanSeconds)
        || !finiteValue(reference.errorPpm)
        || !finiteNonNegative(
            reference.representativeLowDelayRoundTripMilliseconds)
        || !finiteNonNegative(reference.networkAllowancePpm)
        || !finiteNonNegative(reference.slopeLeverageFraction)
        || reference.slopeLeverageFraction > 1.0 + kNumericalTolerance)
    {
        return QStringLiteral(
            "A persisted time-provider diagnostic contains invalid values.");
    }

    if (reference.measuredSampleRate != 0.0
        && !measuredRateIsPlausible(
            reference.measuredSampleRate, nominalSampleRate))
    {
        return QStringLiteral(
            "A persisted time-provider diagnostic contains an implausible sample rate.");
    }
    if (reference.haveStatistical95Interval
        && (!finiteNonNegative(reference.statistical95Ppm)
            || reference.measuredSampleRate == 0.0))
    {
        return QStringLiteral(
            "A persisted time-provider diagnostic contains an invalid confidence interval.");
    }
    if (reference.qualifiedForAgreement
        && (!reference.haveStatistical95Interval
            || reference.acceptedObservations <= 0
            || reference.observationSpanSeconds <= 0.0
            || !reference.coversEarlyAndLate))
    {
        return QStringLiteral(
            "A qualified time provider is missing slope evidence.");
    }
    if (reference.qualifiedForNetworkAllowance
        && (reference.endpointIdentities.isEmpty()
            || reference.observationSpanSeconds <= 0.0))
    {
        return QStringLiteral(
            "A qualified network reference is missing endpoint coverage.");
    }

    QSet<QString> endpointIdentities;
    for (const QString& endpoint : reference.endpointIdentities) {
        const QString normalized = endpoint.trimmed().toLower();
        if (normalized.isEmpty() || endpointIdentities.contains(normalized)) {
            return QStringLiteral(
                "A time-provider diagnostic contains duplicate or empty endpoint identities.");
        }
        endpointIdentities.insert(normalized);
    }
    return {};
}
}

AudioCalibrationGrade legacyGradeFromEvidence(
    double uncertaintyPpm,
    double observationSpanSeconds,
    double effectiveObservations,
    bool audioContinuityValid) noexcept
{
    if (!audioContinuityValid
        || !finiteNonNegative(uncertaintyPpm)
        || !finiteNonNegative(observationSpanSeconds)
        || !finiteNonNegative(effectiveObservations))
    {
        return AudioCalibrationGrade::Unavailable;
    }

    const auto meets = [=](AudioCalibrationGrade grade) {
        const AudioCalibrationPolicy::Requirements requirements =
            AudioCalibrationPolicy::requirementsForGrade(grade);
        return AudioCalibrationPolicy::uncertaintyMeets(
                   uncertaintyPpm, requirements)
            && observationSpanSeconds
                    + AudioCalibrationPolicy::kMinimumSpanToleranceSeconds
                >= requirements.minimumObservationSpanSeconds
            && effectiveObservations
                >= requirements.minimumEffectiveObservations;
    };

    // Reference requires qualified independent-provider coverage introduced
    // in v11.2. Legacy records do not contain that evidence, so Precision is
    // their highest truthful migration grade.
    if (meets(AudioCalibrationGrade::Precision))
        return AudioCalibrationGrade::Precision;
    if (meets(AudioCalibrationGrade::Operational))
        return AudioCalibrationGrade::Operational;
    return AudioCalibrationGrade::Unavailable;
}

QString validate(const AudioCalibrationRecord& record,
                 int expectedNominalSampleRate,
                 bool requireCalibrationId)
{
    if (expectedNominalSampleRate <= 0
        || record.nominalSampleRate != expectedNominalSampleRate)
    {
        return QStringLiteral(
            "The calibration nominal sample rate does not match the selected device rate.");
    }
    if (requireCalibrationId && record.calibrationId.trimmed().isEmpty()) {
        return QStringLiteral("The calibration record has no stable ID.");
    }
    if (!measuredRateIsPlausible(
            record.measuredSampleRate, expectedNominalSampleRate))
    {
        return QStringLiteral(
            "The calibration measured sample rate is implausible.");
    }
    if (!record.audioContinuityValid || record.audioDiscontinuities < 0) {
        return QStringLiteral(
            "The calibration does not have valid uninterrupted audio evidence.");
    }
    if (!record.configuredServers.isEmpty()) {
        const SntpProviderConfiguration::ValidationResult configuration =
            SntpProviderConfiguration::validate(record.configuredServers);
        if (!configuration.isValid()
            || configuration.providers != record.configuredServers
            || record.server != configuration.providers.constFirst())
        {
            return QStringLiteral(
                "The calibration contains an invalid or inconsistent configured time-provider list.");
        }
    } else if (!record.legacyWithoutStabilityAnalysis) {
        return QStringLiteral(
            "The calibration does not identify its configured time providers.");
    }
    if (!finiteNonNegative(record.uncertaintyPpm)
        || !finiteValue(record.observationSpanSeconds)
        || record.observationSpanSeconds <= 0.0
        || !finiteNonNegative(record.effectiveObservations)
        || record.acceptedObservations < 0
        || record.rejectedObservations < 0
        || record.durationSeconds < 0
        || record.effectiveObservations
            > static_cast<double>(record.acceptedObservations)
                + kNumericalTolerance
        || !finiteNonNegative(record.medianRoundTripMilliseconds))
    {
        return QStringLiteral(
            "The calibration contains invalid duration, observation, or network values.");
    }
    if (static_cast<double>(record.durationSeconds) + 2.0
        < record.observationSpanSeconds)
    {
        return QStringLiteral(
            "The calibration duration is shorter than its reported observation span.");
    }
    if (!AudioCalibrationPolicy::gradeAtLeast(
            record.qualityGrade, AudioCalibrationGrade::Operational))
    {
        return QStringLiteral(
            "The calibration has no completed Operational-or-better grade.");
    }
    if (record.qualityScore < -1 || record.qualityScore > 100
        || AudioCalibrationSerialization::normalizeCompatibilityScore(
               record.qualityGrade, record.qualityScore)
            != record.qualityScore)
    {
        return QStringLiteral(
            "The calibration compatibility score is outside the band owned by its grade.");
    }

    if (record.hasStatistical95Interval) {
        if (!finiteNonNegative(record.statistical95Ppm)
            || record.statisticalDegreesOfFreedom <= 0
            || !noGreaterThan(record.statistical95Ppm,
                              record.uncertaintyPpm))
        {
            return QStringLiteral(
                "The calibration statistical interval is invalid or exceeds the overall allowance.");
        }
    } else if (!record.legacyWithoutStabilityAnalysis) {
        return QStringLiteral(
            "A v11.2 calibration is missing its statistical interval.");
    }

    if (!finiteNonNegative(record.networkUncertaintyFloorPpm)
        || !finiteNonNegative(
            record.representativeBestEndpointRoundTripMilliseconds)
        || record.qualifiedNetworkEndpointCount < 0
        || !noGreaterThan(record.networkUncertaintyFloorPpm,
                          record.uncertaintyPpm))
    {
        return QStringLiteral(
            "The calibration Internet-path allowance is invalid or exceeds the overall allowance.");
    }

    if (record.legacyWithoutStabilityAnalysis) {
        if (!legacyEvidenceMeetsGrade(record, record.qualityGrade)) {
            return QStringLiteral(
                "The legacy calibration evidence does not support its stored grade.");
        }
        return {};
    }

    if (record.calibrationId.trimmed().isEmpty()
        || record.method.trimmed().isEmpty()
        || record.applicationVersion.trimmed().isEmpty())
    {
        return QStringLiteral(
            "A v11.2 calibration is missing traceability metadata.");
    }
    if (static_cast<double>(record.durationSeconds)
            + AudioCalibrationPolicy::kMinimumSpanToleranceSeconds
        < record.observationSpanSeconds)
    {
        return QStringLiteral(
            "The calibration observation span exceeds its elapsed duration.");
    }
    if (record.qualifiedNetworkEndpointCount <= 0) {
        return QStringLiteral(
            "A v11.2 calibration has no qualified network endpoint.");
    }
    if (record.hasTemporalStability) {
        if (!finiteNonNegative(record.temporalStabilityPpm)
            || !finiteNonNegative(record.temporalStabilityResolutionPpm)
            || !finiteValue(record.firstHalfErrorPpm)
            || !finiteValue(record.secondHalfErrorPpm)
            || record.qualifiedTemporalBlockCount < 0
            || record.qualifiedTemporalBlockCount > 4
            || !noGreaterThan(record.temporalStabilityResolutionPpm,
                              record.temporalStabilityPpm))
        {
            return QStringLiteral(
                "The calibration temporal diagnostic is inconsistent.");
        }

        int qualifiedSegments = 0;
        for (const auto& segment : record.temporalSegments) {
            const QString segmentError = validateTemporalSegment(
                segment, expectedNominalSampleRate);
            if (!segmentError.isEmpty())
                return segmentError;
            if (segment.qualifiedForStability)
                ++qualifiedSegments;
        }
        if (!record.temporalSegments.isEmpty()
            && qualifiedSegments < record.qualifiedTemporalBlockCount)
        {
            return QStringLiteral(
                "The calibration temporal-segment diagnostics do not match their summary.");
        }
    } else if (record.temporalStabilityPpm != 0.0
               || record.temporalStabilityResolutionPpm != 0.0
               || !record.temporalSegments.isEmpty())
    {
        return QStringLiteral(
            "Temporal diagnostic values are present without diagnostic evidence.");
    }

    if (record.qualifiedIndependentProviders < 0
        || record.observedIndependentProviders < 0
        || record.qualifiedIndependentProviders
            > record.observedIndependentProviders
        || record.endpointReplacementCount < 0)
    {
        return QStringLiteral(
            "The calibration provider counts are invalid.");
    }

    QSet<QString> providerIdentities;
    int qualifiedAgreementProviders = 0;
    for (const auto& reference : record.referenceStatistics) {
        const QString referenceError = validateReference(
            reference, expectedNominalSampleRate);
        if (!referenceError.isEmpty())
            return referenceError;

        const QString normalized =
            reference.providerIdentity.trimmed().toLower();
        if (providerIdentities.contains(normalized)) {
            return QStringLiteral(
                "The calibration contains duplicate independent-provider identities.");
        }
        providerIdentities.insert(normalized);
        if (reference.qualifiedForAgreement)
            ++qualifiedAgreementProviders;
    }
    if (record.observedIndependentProviders
            != record.referenceStatistics.size()
        || record.qualifiedIndependentProviders
            != qualifiedAgreementProviders)
    {
        return QStringLiteral(
            "The calibration provider summary does not match its diagnostics.");
    }

    if (record.hasEndpointAgreement) {
        if (!finiteNonNegative(record.endpointAgreementPpm)
            || !finiteNonNegative(
                record.endpointAgreementResolutionPpm)
            || record.qualifiedIndependentProviders < 2)
        {
            return QStringLiteral(
                "The calibration independent-provider diagnostic is invalid.");
        }
    } else if (record.endpointAgreementPpm != 0.0
               || record.endpointAgreementResolutionPpm != 0.0)
    {
        return QStringLiteral(
            "Provider-diagnostic values are present without diagnostic evidence.");
    }

    if (record.qualityGrade == AudioCalibrationGrade::Reference
        && record.qualifiedIndependentProviders
            < AudioCalibrationPolicy::kReferenceMinimumIndependentProviders)
    {
        return QStringLiteral(
            "Reference grade is missing two qualified independent providers.");
    }

    AudioCalibrationPolicy::AssessmentInput input;
    input.audioContinuityValid = record.audioContinuityValid;
    input.haveUncertainty = true;
    input.uncertaintyPpm = record.uncertaintyPpm;
    input.observationSpanSeconds = record.observationSpanSeconds;
    input.acceptedObservations = record.acceptedObservations;
    input.effectiveObservations = record.effectiveObservations;
    input.rejectedObservations = record.rejectedObservations;
    input.medianRoundTripMilliseconds =
        record.medianRoundTripMilliseconds;
    input.statistical95Ppm = record.hasStatistical95Interval
        ? record.statistical95Ppm : 0.0;
    input.networkFloorPpm = record.networkUncertaintyFloorPpm;
    input.qualifiedIndependentProviders =
        record.qualifiedIndependentProviders;
    if (!AudioCalibrationPolicy::meetsGrade(record.qualityGrade, input)) {
        return QStringLiteral(
            "The persisted evidence does not satisfy the calibration grade policy.");
    }

    return {};
}
}
