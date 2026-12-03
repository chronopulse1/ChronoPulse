#ifndef AUDIOCALIBRATIONPOLICY_H
#define AUDIOCALIBRATIONPOLICY_H

#include "AudioClockCalibrationTypes.h"

#include <limits>

/**
 * Measurement-oriented calibration maturity policy.
 *
 * Grades are based on all accepted regression evidence from the current
 * session. The authoritative allowance is the larger of the statistical
 * line-fit interval and the qualified Internet-path allowance. Temporal and
 * provider-slope analyses are
 * intentionally diagnostic because application delivery timestamps cannot be
 * treated as hardware capture timestamps on every supported backend.
 */
namespace AudioCalibrationPolicy
{
using Grade = AudioCalibrationGrade;
using LimitingFactor = AudioCalibrationLimitingFactor;

inline constexpr double kOperationalMaximumUncertaintyPpm = 2.5;
inline constexpr double kPrecisionMaximumUncertaintyPpm = 1.0;
// Reference is intentionally strict: exactly 0.500 ppm remains Precision.
inline constexpr double kReferenceMaximumUncertaintyPpm = 0.5;

inline constexpr double kOperationalMinimumSpanSeconds = 2.0 * 3600.0;
inline constexpr double kPrecisionMinimumSpanSeconds = 4.0 * 3600.0;
inline constexpr double kReferenceMinimumSpanSeconds = 8.0 * 3600.0;

inline constexpr double kOperationalMinimumEffectiveObservations = 30.0;
inline constexpr double kPrecisionMinimumEffectiveObservations = 60.0;
inline constexpr double kReferenceMinimumEffectiveObservations = 120.0;

inline constexpr int kReferenceMinimumIndependentProviders = 2;

// Data span is inferred from captured frames. A small tolerance prevents a
// correctly timed boundary from being missed solely because the uncalibrated
// device clock is a few parts per million slow.
inline constexpr double kMinimumSpanToleranceSeconds = 0.5;

/** Thresholds that must all be satisfied for one maturity grade. */
struct Requirements
{
    double maximumUncertaintyPpm = std::numeric_limits<double>::infinity();
    double minimumObservationSpanSeconds = 0.0;
    double minimumEffectiveObservations = 0.0;
    int minimumIndependentProviders = 0;
    bool strictUncertaintyMaximum = false;
};

/** Named inputs prevent adjacent counts, spans, and ppm values being swapped. */
struct AssessmentInput
{
    bool audioContinuityValid = false;
    bool haveUncertainty = false;
    double uncertaintyPpm = std::numeric_limits<double>::quiet_NaN();
    double observationSpanSeconds = 0.0;
    int acceptedObservations = 0;
    double effectiveObservations = 0.0;
    int rejectedObservations = 0;
    double medianRoundTripMilliseconds =
        std::numeric_limits<double>::quiet_NaN();

    double statistical95Ppm = std::numeric_limits<double>::quiet_NaN();
    double networkFloorPpm = std::numeric_limits<double>::quiet_NaN();
    int qualifiedIndependentProviders = 0;
};

/** Complete instantaneous result consumed by the estimator and grade tracker. */
struct Assessment
{
    bool available = false;
    int score = -1;
    Grade grade = Grade::Unavailable;
    Grade nextGrade = Grade::Unavailable;
    LimitingFactor limitingFactor = LimitingFactor::None;
};

Requirements requirementsForGrade(Grade grade) noexcept;
Grade nextGradeAfter(Grade grade) noexcept;
bool gradeAtLeast(Grade grade, Grade minimum) noexcept;
bool uncertaintyMeets(double uncertaintyPpm,
                      const Requirements& requirements) noexcept;
bool meetsGrade(Grade grade, const AssessmentInput& input) noexcept;
Assessment assess(const AssessmentInput& input) noexcept;
}

#endif // AUDIOCALIBRATIONPOLICY_H
