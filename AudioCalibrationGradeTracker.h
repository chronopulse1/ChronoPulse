#ifndef AUDIOCALIBRATIONGRADETRACKER_H
#define AUDIOCALIBRATIONGRADETRACKER_H

#include "AudioClockCalibrationTypes.h"

#include <array>

/**
 * Observation-based grade confirmation for one calibration session.
 *
 * The estimator reports the highest grade supported by the current post-warm-
 * up evidence. A promotion becomes saveable after three consecutive accepted
 * SNTP observations support that threshold. Loss of support downgrades
 * immediately, and audio-continuity failure invalidates every grade.
 *
 * Counting accepted observations rather than wall time prevents a stalled
 * reference stream from completing confirmation while avoiding the long,
 * redundant 10/30-minute holds previously added to multi-hour requirements.
 */
class AudioCalibrationGradeTracker
{
public:
    static constexpr int kRequiredConsecutiveObservations = 3;

    void reset();
    void apply(AudioClockCalibrationStatistics *statistics);

    static int confirmationObservationsForGrade(
        AudioCalibrationGrade grade) noexcept;

private:
    static constexpr std::size_t kGradeCount = 5;
    static std::size_t gradeIndex(AudioCalibrationGrade grade) noexcept;

    AudioCalibrationGrade mConfirmedGrade = AudioCalibrationGrade::Unavailable;
    std::array<int, kGradeCount> mConsecutiveSupportedObservations {
        0, 0, 0, 0, 0
    };
    int mLastAcceptedObservationCount = -1;
};

#endif // AUDIOCALIBRATIONGRADETRACKER_H
