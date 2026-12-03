#ifndef AUDIOCALIBRATIONSERIALIZATION_H
#define AUDIOCALIBRATIONSERIALIZATION_H

#include "AudioClockCalibrationTypes.h"

#include <QString>

/**
 * Stable calibration tokens and legacy-score compatibility helpers.
 *
 * The explicit grade is authoritative in current records and recording
 * sidecars. Score bands remain only so older files and readers can represent
 * the same grade without displaying a contradictory label.
 */
namespace AudioCalibrationSerialization
{
/** Stable lowercase token written to databases and recording sidecars. */
QString gradeToken(AudioCalibrationGrade grade);

/** Accepts stable tokens and legacy display-name capitalization. */
bool tryParseGradeToken(const QString& token,
                        AudioCalibrationGrade *gradeOut);

/** Legacy score-only fallback used for revision-1/revision-2 sidecars. */
AudioCalibrationGrade gradeForCompatibilityScore(int score) noexcept;

/** Clamps any diagnostic score into the band owned by the explicit grade. */
int normalizeCompatibilityScore(AudioCalibrationGrade grade,
                                int score) noexcept;

/** Returns true when a score already belongs to the explicit grade's band. */
bool compatibilityScoreMatchesGrade(AudioCalibrationGrade grade,
                                    int score) noexcept;
}

#endif // AUDIOCALIBRATIONSERIALIZATION_H
