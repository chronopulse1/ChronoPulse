#ifndef TOURBILLONPOLARCONFIGPOLICY_H
#define TOURBILLONPOLARCONFIGPOLICY_H

#include <array>

namespace TourbillonPolar
{

/*
 * Shared Tourbillon Polar configuration policy.
 *
 * Keep cage-period and measurement-duration rules in one Qt-independent
 * contract so the numerical model, UI, database validation, tests, and report
 * path cannot silently diverge. The source manual allows 24/30/60/120/180/240
 * second cage periods and a maximum Polar measurement time of one hour.
 */
enum class RotationDirection : int
{
    Clockwise = 0,
    CounterClockwise = 1
};

using RotationTimeList = std::array<int, 6>;
inline constexpr RotationTimeList kSupportedRotationTimes{
    24, 30, 60, 120, 180, 240
};
inline constexpr int kMaximumMeasurementSeconds = 60 * 60;
inline constexpr int kMinimumRotations = 1;

inline constexpr bool isSupportedRotationTime(int seconds)
{
    for (const int candidate : kSupportedRotationTimes)
    {
        if (candidate == seconds)
            return true;
    }
    return false;
}

inline constexpr int maximumRotationsForPeriod(int rotationSeconds)
{
    return isSupportedRotationTime(rotationSeconds) && rotationSeconds > 0
        ? kMaximumMeasurementSeconds / rotationSeconds
        : 0;
}

inline constexpr bool isValidRotationCount(int rotationSeconds, int rotations)
{
    const int maximum = maximumRotationsForPeriod(rotationSeconds);
    return rotations >= kMinimumRotations && maximum > 0 && rotations <= maximum;
}

inline constexpr bool isValidRotationDirection(RotationDirection direction)
{
    return direction == RotationDirection::Clockwise
        || direction == RotationDirection::CounterClockwise;
}

inline constexpr int rotationDirectionStorageValue(RotationDirection direction)
{
    return static_cast<int>(direction);
}

inline constexpr bool isValidRotationDirectionStorageValue(int value)
{
    return value == rotationDirectionStorageValue(RotationDirection::Clockwise)
        || value == rotationDirectionStorageValue(RotationDirection::CounterClockwise);
}

inline constexpr RotationDirection rotationDirectionFromStorageValue(int value)
{
    return value == rotationDirectionStorageValue(RotationDirection::CounterClockwise)
        ? RotationDirection::CounterClockwise
        : RotationDirection::Clockwise;
}

} // namespace TourbillonPolar

#endif // TOURBILLONPOLARCONFIGPOLICY_H
