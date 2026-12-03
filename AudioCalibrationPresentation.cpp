#include "AudioCalibrationPresentation.h"

#include "AudioCalibrationGradeTracker.h"
#include "AudioCalibrationPolicy.h"
#include "AudioCalibrationSerialization.h"

#include <QtGlobal>

namespace AudioCalibrationPresentation
{
QString gradeName(AudioCalibrationGrade grade)
{
    switch (grade) {
    case AudioCalibrationGrade::Collecting:
        return QStringLiteral("Collecting");
    case AudioCalibrationGrade::Operational:
        return QStringLiteral("Operational");
    case AudioCalibrationGrade::Precision:
        return QStringLiteral("Precision");
    case AudioCalibrationGrade::Reference:
        return QStringLiteral("Reference");
    case AudioCalibrationGrade::Unavailable:
    default:
        return QStringLiteral("Not available");
    }
}

QString gradeProperty(AudioCalibrationGrade grade)
{
    return AudioCalibrationSerialization::gradeToken(grade);
}

QString limitingFactorName(AudioCalibrationLimitingFactor factor)
{
    switch (factor) {
    case AudioCalibrationLimitingFactor::AudioContinuity:
        return QStringLiteral("Audio continuity");
    case AudioCalibrationLimitingFactor::ObservationSpan:
        return QStringLiteral("Minimum run time");
    case AudioCalibrationLimitingFactor::EffectiveObservations:
        return QStringLiteral("Effective observation count");
    case AudioCalibrationLimitingFactor::StatisticalFit:
        return QStringLiteral("Statistical fit interval");
    case AudioCalibrationLimitingFactor::NetworkPath:
        return QStringLiteral("Internet path allowance");
    case AudioCalibrationLimitingFactor::TemporalInstability:
        return QStringLiteral("Audio-timeline diagnostic");
    case AudioCalibrationLimitingFactor::EndpointDisagreement:
        return QStringLiteral("Time-provider diagnostic");
    case AudioCalibrationLimitingFactor::IndependentProviders:
        return QStringLiteral("Independent provider coverage");
    case AudioCalibrationLimitingFactor::GradeConfirmation:
        return QStringLiteral("Three-observation confirmation");
    case AudioCalibrationLimitingFactor::None:
    default:
        return QStringLiteral("None");
    }
}

QString gradeRequirementSummary(AudioCalibrationGrade grade)
{
    if (grade == AudioCalibrationGrade::Collecting)
        return QStringLiteral("requirements still in progress");
    if (grade == AudioCalibrationGrade::Unavailable)
        return QStringLiteral("not available");

    const AudioCalibrationPolicy::Requirements requirements =
        AudioCalibrationPolicy::requirementsForGrade(grade);
    const QString comparison = requirements.strictUncertaintyMaximum
        ? QStringLiteral("<") : QStringLiteral("≤");
    const int hours = qRound(
        requirements.minimumObservationSpanSeconds / 3600.0);
    const int observations = qRound(
        requirements.minimumEffectiveObservations);

    QString summary = QStringLiteral(
        "%1%2 ppm, ≥%3 hours, ≥%4 effective observations")
        .arg(comparison)
        .arg(requirements.maximumUncertaintyPpm, 0, 'f', 1)
        .arg(hours)
        .arg(observations);
    if (requirements.minimumIndependentProviders > 0) {
        summary += QStringLiteral(", ≥%1 independent providers")
            .arg(requirements.minimumIndependentProviders);
    }
    return summary;
}

QString qualityLabel(AudioCalibrationGrade grade, int score)
{
    if (grade == AudioCalibrationGrade::Unavailable)
        return QStringLiteral("Not available");

    // The explicit grade is authoritative. Repair a stale compatibility score
    // at the presentation boundary as a final defense against contradictory
    // labels from legacy records or third-party sidecars.
    const int normalizedScore =
        AudioCalibrationSerialization::normalizeCompatibilityScore(
            grade, score);
    return normalizedScore >= 0
        ? QStringLiteral("%1 — %2/100")
              .arg(gradeName(grade))
              .arg(normalizedScore)
        : gradeName(grade);
}

QString highestOptionalGradeSummary()
{
    return QStringLiteral("Highest optional grade achieved (%1)")
        .arg(gradeRequirementSummary(AudioCalibrationGrade::Reference));
}

QString gradeRequirementsToolTip()
{
    return QStringLiteral(
        "All accepted observations contribute from the start of the session. "
        "Operational: %1. Precision: %2. Optional Reference: %3. "
        "Each promotion is confirmed by %4 consecutive accepted SNTP "
        "observations. Audio continuity is required throughout; temporal and "
        "provider-slope values are diagnostics only.")
        .arg(gradeRequirementSummary(AudioCalibrationGrade::Operational))
        .arg(gradeRequirementSummary(AudioCalibrationGrade::Precision))
        .arg(gradeRequirementSummary(AudioCalibrationGrade::Reference))
        .arg(AudioCalibrationGradeTracker::kRequiredConsecutiveObservations);
}

QString calibrationOverviewText()
{
    return QStringLiteral(
        "ChronoPulse opens the selected input device, tracks the audio capture "
        "head, and compares captured-frame position with periodic SNTP server "
        "timestamps. The Calibration tab shows the complete configurable "
        "provider list: the first entry is preferred, scheduled observations "
        "rotate through the list, and remaining entries can serve as fallbacks. "
        "Calibration evidence begins with the first accepted observation; no "
        "fixed sound-card warm-up is imposed. Precision is the normal completion "
        "point (%1). Continue longer for the optional Reference grade (%2), "
        "which also requires two qualified independent providers. Temporal and "
        "provider-slope comparisons are retained as diagnostics and do not block "
        "grading. No microphone signal is required.")
        .arg(gradeRequirementSummary(AudioCalibrationGrade::Precision))
        .arg(gradeRequirementSummary(AudioCalibrationGrade::Reference));
}
}
