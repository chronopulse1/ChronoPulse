#include "AudioCalibrationComparison.h"

#include "AudioCalibrationUnits.h"

#include <algorithm>
#include <cmath>

namespace AudioCalibrationComparison
{
Result compare(const AudioCalibrationRecord& newer,
               const AudioCalibrationRecord& older) noexcept
{
    Result result;
    if (!newer.valid || !older.valid
        || newer.nominalSampleRate <= 0
        || newer.nominalSampleRate != older.nominalSampleRate
        || !std::isfinite(newer.measuredSampleRate)
        || !std::isfinite(older.measuredSampleRate)
        || newer.measuredSampleRate <= 0.0
        || older.measuredSampleRate <= 0.0)
    {
        return result;
    }

    result.available = true;
    result.differencePpm =
        (newer.measuredSampleRate - older.measuredSampleRate)
        / static_cast<double>(newer.nominalSampleRate)
        * AudioCalibrationUnits::kPartsPerMillion;
    result.differenceSecondsPerDay =
        AudioCalibrationUnits::ppmToSecondsPerDay(result.differencePpm);

    const double combinedAllowance =
        (std::isfinite(newer.uncertaintyPpm) && newer.uncertaintyPpm >= 0.0
            ? newer.uncertaintyPpm : 0.0)
        + (std::isfinite(older.uncertaintyPpm) && older.uncertaintyPpm >= 0.0
            ? older.uncertaintyPpm : 0.0);
    result.warningThresholdPpm = std::max(
        kMinimumWarningThresholdPpm, combinedAllowance);
    result.materiallyDifferent =
        std::abs(result.differencePpm) > result.warningThresholdPpm;
    return result;
}
}
