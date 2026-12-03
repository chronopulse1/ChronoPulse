#include "WatchToleranceProfile.h"

#include <cmath>

namespace
{
const QString kWomensWatch = QStringLiteral("Women's watch (small diameter)");
const QString kMensWatch = QStringLiteral("Men's watch");
const QString kCoscSmall = QStringLiteral("COSC chronometer (< 20 mm diameter)");
const QString kCoscLarge = QStringLiteral("COSC chronometer (> 20 mm diameter)");
const QString kMetas = QStringLiteral("METAS-certified chronometer");
const QString kCustom = QStringLiteral("Custom");

WatchToleranceProfile makeProfile(const QString& watchType,
                                  double minimumRate,
                                  double maximumRate)
{
    WatchToleranceProfile profile;
    profile.watchType = watchType;
    profile.minimumRateSecondsPerDay = minimumRate;
    profile.maximumRateSecondsPerDay = maximumRate;

    // ChronoPulse applies the same general amplitude and beat-error guidance to
    // each built-in category. A Custom record stores its own values instead.
    profile.minimumHorizontalAmplitudeDegrees = 260.0;
    profile.maximumHorizontalAmplitudeDegrees = 320.0;
    profile.minimumVerticalAmplitudeDegrees = 240.0;
    profile.maximumVerticalAmplitudeDegrees = 280.0;
    profile.maximumBeatErrorMilliseconds = 0.5;
    profile.beatErrorMaximumIsExclusive = true;
    profile.valid = true;
    return profile;
}

bool approximatelyEqual(double left, double right)
{
    return std::abs(left - right) <= 1.0e-9;
}

void setValidationError(QString* errorMessage, const QString& message)
{
    if (errorMessage)
        *errorMessage = message;
}
}

namespace WatchTolerances
{
QString customWatchType()
{
    return kCustom;
}

QStringList standardWatchTypes()
{
    return {kWomensWatch, kMensWatch, kCoscSmall, kCoscLarge, kMetas};
}

QStringList supportedWatchTypes()
{
    QStringList result = standardWatchTypes();
    result.push_back(kCustom);
    return result;
}

bool isCustomWatchType(const QString& watchType)
{
    return watchType.trimmed().compare(kCustom, Qt::CaseInsensitive) == 0;
}

bool isSupportedWatchType(const QString& watchType)
{
    const QString cleaned = watchType.trimmed();
    for (const QString& supportedType : supportedWatchTypes())
    {
        if (cleaned.compare(supportedType, Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

WatchToleranceProfile profileForWatchType(const QString& watchType)
{
    const QString cleaned = watchType.trimmed();
    if (cleaned.compare(kWomensWatch, Qt::CaseInsensitive) == 0)
        return makeProfile(kWomensWatch, -5.0, 25.0);
    if (cleaned.compare(kMensWatch, Qt::CaseInsensitive) == 0)
        return makeProfile(kMensWatch, -5.0, 15.0);
    if (cleaned.compare(kCoscSmall, Qt::CaseInsensitive) == 0)
        return makeProfile(kCoscSmall, -5.0, 8.0);
    if (cleaned.compare(kCoscLarge, Qt::CaseInsensitive) == 0)
        return makeProfile(kCoscLarge, -4.0, 6.0);
    if (cleaned.compare(kMetas, Qt::CaseInsensitive) == 0)
        return makeProfile(kMetas, 0.0, 5.0);
    return {};
}

WatchToleranceProfile resolvedProfile(const QString& watchType,
                                      const WatchToleranceProfile& customProfile)
{
    if (!isCustomWatchType(watchType))
        return profileForWatchType(watchType);

    QString error;
    if (!validateCustomProfile(customProfile, &error))
        return {};

    WatchToleranceProfile result = customProfile;
    result.watchType = kCustom;
    result.beatErrorMaximumIsExclusive = false;
    result.valid = true;
    return result;
}

bool validateCustomProfile(const WatchToleranceProfile& profile,
                           QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();

    const auto finite = [](double value) { return std::isfinite(value); };
    if (!finite(profile.minimumRateSecondsPerDay)
        || !finite(profile.maximumRateSecondsPerDay)
        || !finite(profile.minimumHorizontalAmplitudeDegrees)
        || !finite(profile.maximumHorizontalAmplitudeDegrees)
        || !finite(profile.minimumVerticalAmplitudeDegrees)
        || !finite(profile.maximumVerticalAmplitudeDegrees)
        || !finite(profile.maximumBeatErrorMilliseconds))
    {
        setValidationError(errorMessage,
                           QStringLiteral("All custom watch parameters must be finite numbers."));
        return false;
    }

    if (profile.minimumRateSecondsPerDay >= profile.maximumRateSecondsPerDay)
    {
        setValidationError(errorMessage,
                           QStringLiteral("The minimum Rate Error must be less than the maximum Rate Error."));
        return false;
    }
    if (profile.maximumBeatErrorMilliseconds < 0.0)
    {
        setValidationError(errorMessage,
                           QStringLiteral("The maximum Beat Error cannot be negative."));
        return false;
    }
    if (profile.minimumHorizontalAmplitudeDegrees < 0.0
        || profile.maximumHorizontalAmplitudeDegrees > 360.0
        || profile.minimumHorizontalAmplitudeDegrees
            >= profile.maximumHorizontalAmplitudeDegrees)
    {
        setValidationError(errorMessage,
                           QStringLiteral("The horizontal Amplitude range must increase and remain between 0 and 360 degrees."));
        return false;
    }
    if (profile.minimumVerticalAmplitudeDegrees < 0.0
        || profile.maximumVerticalAmplitudeDegrees > 360.0
        || profile.minimumVerticalAmplitudeDegrees
            >= profile.maximumVerticalAmplitudeDegrees)
    {
        setValidationError(errorMessage,
                           QStringLiteral("The vertical Amplitude range must increase and remain between 0 and 360 degrees."));
        return false;
    }
    return true;
}

bool profilesEqual(const WatchToleranceProfile& left,
                   const WatchToleranceProfile& right)
{
    if (left.valid != right.valid)
        return false;
    if (!left.valid && !right.valid)
        return true;

    return left.watchType.compare(right.watchType, Qt::CaseInsensitive) == 0
        && approximatelyEqual(left.minimumRateSecondsPerDay,
                              right.minimumRateSecondsPerDay)
        && approximatelyEqual(left.maximumRateSecondsPerDay,
                              right.maximumRateSecondsPerDay)
        && approximatelyEqual(left.minimumHorizontalAmplitudeDegrees,
                              right.minimumHorizontalAmplitudeDegrees)
        && approximatelyEqual(left.maximumHorizontalAmplitudeDegrees,
                              right.maximumHorizontalAmplitudeDegrees)
        && approximatelyEqual(left.minimumVerticalAmplitudeDegrees,
                              right.minimumVerticalAmplitudeDegrees)
        && approximatelyEqual(left.maximumVerticalAmplitudeDegrees,
                              right.maximumVerticalAmplitudeDegrees)
        && approximatelyEqual(left.maximumBeatErrorMilliseconds,
                              right.maximumBeatErrorMilliseconds)
        && left.beatErrorMaximumIsExclusive == right.beatErrorMaximumIsExclusive;
}

bool isHorizontalPosition(const QString& position)
{
    const QString cleaned = position.trimmed().toUpper();
    return cleaned == QStringLiteral("DU") || cleaned == QStringLiteral("DD");
}
}
