#ifndef AUDIOCALIBRATIONPRESENTATION_H
#define AUDIOCALIBRATIONPRESENTATION_H

#include "AudioClockCalibrationTypes.h"

#include <QString>

/** User-facing names and summaries for the calibration policy. */
namespace AudioCalibrationPresentation
{
QString gradeName(AudioCalibrationGrade grade);
QString gradeProperty(AudioCalibrationGrade grade);
QString limitingFactorName(AudioCalibrationLimitingFactor factor);

/** Compact policy-derived requirement text for dialogs and progress labels. */
QString gradeRequirementSummary(AudioCalibrationGrade grade);

/** Grade-first label with a score normalized into the matching legacy band. */
QString qualityLabel(AudioCalibrationGrade grade, int score);

QString gradeRequirementsToolTip();
QString calibrationOverviewText();
QString highestOptionalGradeSummary();
}

#endif // AUDIOCALIBRATIONPRESENTATION_H
