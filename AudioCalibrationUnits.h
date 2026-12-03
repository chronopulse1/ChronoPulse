#ifndef AUDIOCALIBRATIONUNITS_H
#define AUDIOCALIBRATIONUNITS_H

/**
 * Shared unit conversions used by sound-card calibration and playback.
 *
 * Keeping these conversions in one header prevents the calibration estimator,
 * persistence layer, and user interfaces from drifting apart numerically.
 */
namespace AudioCalibrationUnits
{
inline constexpr double kPartsPerMillion = 1.0e6;
inline constexpr double kSecondsPerDay = 86'400.0;
inline constexpr double kSecondsPerDayPerPpm =
    kSecondsPerDay / kPartsPerMillion;

constexpr double ppmToSecondsPerDay(double ppm) noexcept
{
    return ppm * kSecondsPerDayPerPpm;
}

constexpr double fractionToPpm(double fraction) noexcept
{
    return fraction * kPartsPerMillion;
}

constexpr double ppmToFraction(double ppm) noexcept
{
    return ppm / kPartsPerMillion;
}

/**
 * Returns `(measured / nominal - 1) * 1e6`.
 *
 * Callers must provide a positive nominal rate. Long-double inputs preserve the
 * estimator slope's precision before the public result is reduced to double.
 */
constexpr double sampleRateErrorPpm(long double measuredSampleRate,
                                    long double nominalSampleRate) noexcept
{
    // Use long-double arithmetic so the shared helper preserves the estimator's
    // sub-micro-ppm slope precision before returning the public double value.
    return static_cast<double>(
        (measuredSampleRate / nominalSampleRate - 1.0L)
        * static_cast<long double>(kPartsPerMillion));
}
}

#endif // AUDIOCALIBRATIONUNITS_H
