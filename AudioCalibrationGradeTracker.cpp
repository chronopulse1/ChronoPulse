#include "AudioCalibrationGradeTracker.h"

#include "AudioCalibrationPolicy.h"
#include "AudioCalibrationSerialization.h"
#include "AudioCalibrationUnits.h"

#include <algorithm>

namespace
{
constexpr AudioCalibrationGrade kMaturityGrades[] = {
    AudioCalibrationGrade::Operational,
    AudioCalibrationGrade::Precision,
    AudioCalibrationGrade::Reference
};
}

std::size_t AudioCalibrationGradeTracker::gradeIndex(
    AudioCalibrationGrade grade) noexcept
{
    const int value = static_cast<int>(grade);
    return value >= 0 && value < static_cast<int>(kGradeCount)
        ? static_cast<std::size_t>(value)
        : 0U;
}

int AudioCalibrationGradeTracker::confirmationObservationsForGrade(
    AudioCalibrationGrade grade) noexcept
{
    switch (grade) {
    case AudioCalibrationGrade::Operational:
    case AudioCalibrationGrade::Precision:
    case AudioCalibrationGrade::Reference:
        return kRequiredConsecutiveObservations;
    case AudioCalibrationGrade::Unavailable:
    case AudioCalibrationGrade::Collecting:
    default:
        return 0;
    }
}

void AudioCalibrationGradeTracker::reset()
{
    mConfirmedGrade = AudioCalibrationGrade::Unavailable;
    mConsecutiveSupportedObservations.fill(0);
    mLastAcceptedObservationCount = -1;
}

void AudioCalibrationGradeTracker::apply(
    AudioClockCalibrationStatistics *statistics)
{
    if (!statistics)
        return;

    const AudioCalibrationGrade supported =
        statistics->instantaneousQualityGrade;
    if (!statistics->audioContinuityValid
        || supported == AudioCalibrationGrade::Unavailable)
    {
        reset();
        statistics->qualityGrade = AudioCalibrationGrade::Unavailable;
        statistics->qualityScore = -1;
        statistics->nextQualityGrade = AudioCalibrationGrade::Unavailable;
        statistics->confirmationCandidateGrade =
            AudioCalibrationGrade::Unavailable;
        statistics->gradeConfirmationInProgress = false;
        statistics->gradeConfirmationRequiredObservations = 0;
        statistics->gradeConfirmationCompletedObservations = 0;
        statistics->gradeConfirmationRemainingObservations = 0;
        return;
    }

    const int accepted = std::max(0, statistics->acceptedObservations);
    if (mLastAcceptedObservationCount >= 0
        && accepted < mLastAcceptedObservationCount)
    {
        reset();
    }

    const bool haveNewAcceptedObservation =
        accepted > mLastAcceptedObservationCount;
    if (haveNewAcceptedObservation) {
        // The worker publishes after each accepted observation. If a caller
        // skips counts, one update is still counted as one observed qualifying
        // result rather than assuming the unseen observations also qualified.
        for (AudioCalibrationGrade grade : kMaturityGrades) {
            int& consecutive =
                mConsecutiveSupportedObservations[gradeIndex(grade)];
            if (AudioCalibrationPolicy::gradeAtLeast(supported, grade))
                consecutive = std::min(
                    kRequiredConsecutiveObservations, consecutive + 1);
            else
                consecutive = 0;
        }
        mLastAcceptedObservationCount = accepted;
    } else if (mLastAcceptedObservationCount < 0) {
        mLastAcceptedObservationCount = accepted;
    }

    AudioCalibrationGrade confirmed = AudioCalibrationGrade::Collecting;
    for (AudioCalibrationGrade grade : kMaturityGrades) {
        if (mConsecutiveSupportedObservations[gradeIndex(grade)]
            >= confirmationObservationsForGrade(grade))
        {
            confirmed = grade;
        }
    }

    // Any loss of current evidence support downgrades immediately. Promotion
    // alone is delayed by the consecutive-observation confirmation.
    if (static_cast<int>(confirmed) > static_cast<int>(supported))
        confirmed = supported;
    mConfirmedGrade = confirmed;

    statistics->qualityGrade = mConfirmedGrade;
    statistics->qualityScore =
        AudioCalibrationSerialization::normalizeCompatibilityScore(
            mConfirmedGrade, statistics->instantaneousQualityScore);

    statistics->confirmationCandidateGrade =
        AudioCalibrationGrade::Unavailable;
    statistics->gradeConfirmationInProgress = false;
    statistics->gradeConfirmationRequiredObservations = 0;
    statistics->gradeConfirmationCompletedObservations = 0;
    statistics->gradeConfirmationRemainingObservations = 0;

    const AudioCalibrationGrade next =
        AudioCalibrationPolicy::nextGradeAfter(mConfirmedGrade);
    statistics->nextQualityGrade = next;
    if (next == AudioCalibrationGrade::Unavailable
        || !AudioCalibrationPolicy::gradeAtLeast(supported, next))
    {
        return;
    }

    const int required = confirmationObservationsForGrade(next);
    const int completed = std::min(
        required,
        mConsecutiveSupportedObservations[gradeIndex(next)]);
    if (completed >= required)
        return;

    statistics->confirmationCandidateGrade = next;
    statistics->gradeConfirmationInProgress = true;
    statistics->gradeConfirmationRequiredObservations = required;
    statistics->gradeConfirmationCompletedObservations = completed;
    statistics->gradeConfirmationRemainingObservations =
        required - completed;
    statistics->limitingFactor =
        AudioCalibrationLimitingFactor::GradeConfirmation;

    const AudioCalibrationPolicy::Requirements requirements =
        AudioCalibrationPolicy::requirementsForGrade(next);
    statistics->nextGradeTargetPpm = requirements.maximumUncertaintyPpm;
    statistics->nextGradeRateErrorSecondsPerDay =
        AudioCalibrationUnits::ppmToSecondsPerDay(
            requirements.maximumUncertaintyPpm);
}
