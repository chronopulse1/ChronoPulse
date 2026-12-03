#include "AudioCalibrationSerialization.h"

#include <QtGlobal>

namespace AudioCalibrationSerialization
{
namespace
{
struct ScoreRange
{
    int minimum = -1;
    int maximum = -1;
};

ScoreRange scoreRangeForGrade(AudioCalibrationGrade grade) noexcept
{
    switch (grade) {
    case AudioCalibrationGrade::Collecting:
        return {0, 59};
    case AudioCalibrationGrade::Operational:
        return {60, 79};
    case AudioCalibrationGrade::Precision:
        return {80, 94};
    case AudioCalibrationGrade::Reference:
        return {95, 100};
    case AudioCalibrationGrade::Unavailable:
    default:
        return {-1, -1};
    }
}
}

QString gradeToken(AudioCalibrationGrade grade)
{
    switch (grade) {
    case AudioCalibrationGrade::Collecting:
        return QStringLiteral("collecting");
    case AudioCalibrationGrade::Operational:
        return QStringLiteral("operational");
    case AudioCalibrationGrade::Precision:
        return QStringLiteral("precision");
    case AudioCalibrationGrade::Reference:
        return QStringLiteral("reference");
    case AudioCalibrationGrade::Unavailable:
    default:
        return QStringLiteral("unavailable");
    }
}

bool tryParseGradeToken(const QString& token,
                        AudioCalibrationGrade *gradeOut)
{
    const QString normalized = token.trimmed().toLower();
    AudioCalibrationGrade grade = AudioCalibrationGrade::Unavailable;
    bool recognized = true;

    if (normalized == QStringLiteral("unavailable")
        || normalized == QStringLiteral("not available"))
    {
        grade = AudioCalibrationGrade::Unavailable;
    } else if (normalized == QStringLiteral("collecting")) {
        grade = AudioCalibrationGrade::Collecting;
    } else if (normalized == QStringLiteral("operational")) {
        grade = AudioCalibrationGrade::Operational;
    } else if (normalized == QStringLiteral("precision")) {
        grade = AudioCalibrationGrade::Precision;
    } else if (normalized == QStringLiteral("reference")) {
        grade = AudioCalibrationGrade::Reference;
    } else {
        recognized = false;
    }

    if (recognized && gradeOut)
        *gradeOut = grade;
    return recognized;
}

AudioCalibrationGrade gradeForCompatibilityScore(int score) noexcept
{
    if (score < 0)
        return AudioCalibrationGrade::Unavailable;
    if (score < 60)
        return AudioCalibrationGrade::Collecting;
    if (score < 80)
        return AudioCalibrationGrade::Operational;
    if (score < 95)
        return AudioCalibrationGrade::Precision;
    return AudioCalibrationGrade::Reference;
}

int normalizeCompatibilityScore(AudioCalibrationGrade grade,
                                int score) noexcept
{
    const ScoreRange range = scoreRangeForGrade(grade);
    if (range.minimum < 0)
        return -1;
    return qBound(range.minimum, score, range.maximum);
}

bool compatibilityScoreMatchesGrade(AudioCalibrationGrade grade,
                                    int score) noexcept
{
    return gradeForCompatibilityScore(score) == grade;
}
}
