#ifndef AUDIOCALIBRATIONCOMPARISON_H
#define AUDIOCALIBRATIONCOMPARISON_H

#include "AudioCalibrationRecord.h"

/**
 * Cross-run comparison for two completed calibrations of the same timebase.
 *
 * A one-ppm minimum warning threshold prevents harmless sub-display changes
 * from becoming alarming. When both records contain uncertainty allowances,
 * their sum becomes the stronger threshold because two statistically
 * compatible results should not be described as materially different.
 */
namespace AudioCalibrationComparison
{
inline constexpr double kMinimumWarningThresholdPpm = 1.0;

struct Result
{
    bool available = false;
    double differencePpm = 0.0;
    double differenceSecondsPerDay = 0.0;
    double warningThresholdPpm = kMinimumWarningThresholdPpm;
    bool materiallyDifferent = false;
};

Result compare(const AudioCalibrationRecord& newer,
               const AudioCalibrationRecord& older) noexcept;
}

#endif // AUDIOCALIBRATIONCOMPARISON_H
