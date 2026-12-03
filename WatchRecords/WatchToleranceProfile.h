#ifndef WATCHTOLERANCEPROFILE_H
#define WATCHTOLERANCEPROFILE_H

#include <QString>
#include <QStringList>

struct WatchToleranceProfile
{
    QString watchType;
    double minimumRateSecondsPerDay = 0.0;
    double maximumRateSecondsPerDay = 0.0;
    double minimumHorizontalAmplitudeDegrees = 0.0;
    double maximumHorizontalAmplitudeDegrees = 0.0;
    double minimumVerticalAmplitudeDegrees = 0.0;
    double maximumVerticalAmplitudeDegrees = 0.0;
    double maximumBeatErrorMilliseconds = 0.0;
    bool beatErrorMaximumIsExclusive = true;
    bool valid = false;
};

namespace WatchTolerances
{
// Standard types are application policy; Custom is persisted per watch.
QString customWatchType();
QStringList standardWatchTypes();
QStringList supportedWatchTypes();
bool isCustomWatchType(const QString& watchType);
bool isSupportedWatchType(const QString& watchType);

// Built-in profiles are resolved by type. A Custom profile is accepted only
// after the same validation used by the editor and database layer.
WatchToleranceProfile profileForWatchType(const QString& watchType);
WatchToleranceProfile resolvedProfile(const QString& watchType,
                                      const WatchToleranceProfile& customProfile);
bool validateCustomProfile(const WatchToleranceProfile& profile,
                           QString* errorMessage = nullptr);

// Used by Watch Records draft tracking so custom-parameter edits participate
// in the existing unsaved-change workflow.
bool profilesEqual(const WatchToleranceProfile& left,
                   const WatchToleranceProfile& right);
bool isHorizontalPosition(const QString& position);
}

#endif // WATCHTOLERANCEPROFILE_H
