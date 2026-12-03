#ifndef AUDIOCALIBRATIONRECORDVALIDATION_H
#define AUDIOCALIBRATIONRECORDVALIDATION_H

#include "AudioCalibrationRecord.h"

#include <QString>

/**
 * Schema-independent invariants for persisted calibration evidence.
 *
 * The store uses this module for both newly completed v11.2 records and lazy
 * migration of legacy single-record calibrations. Keeping the checks outside
 * JSON parsing prevents a record created in memory from bypassing the same
 * scientific and numerical constraints applied when it is reloaded.
 */
namespace AudioCalibrationRecordValidation
{
/** Highest grade supported by v11.1.x evidence alone; never Reference. */
AudioCalibrationGrade legacyGradeFromEvidence(
    double uncertaintyPpm,
    double observationSpanSeconds,
    double effectiveObservations,
    bool audioContinuityValid) noexcept;

/**
 * Returns an empty string when every invariant is satisfied; otherwise returns
 * a user-readable reason. Legacy records intentionally omit temporal and
 * independent-provider evidence, but must still satisfy their grade's ppm,
 * span, observation-count, and continuity requirements.
 */
QString validate(const AudioCalibrationRecord& record,
                 int expectedNominalSampleRate,
                 bool requireCalibrationId);
}

#endif // AUDIOCALIBRATIONRECORDVALIDATION_H
