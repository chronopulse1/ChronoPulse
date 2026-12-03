#ifndef AUDIOCALIBRATIONRECORD_H
#define AUDIOCALIBRATIONRECORD_H

#include "AudioClockCalibrationTypes.h"

#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

/**
 * One completed sound-card clock calibration.
 *
 * Measurement fields are immutable after the record is written. The store
 * derives active/enabled from a small per-device history index so selecting a
 * previous calibration never rewrites the diagnostic evidence captured here.
 */
struct AudioCalibrationRecord
{
    bool valid = false;
    bool active = false;
    bool enabled = false;
    // True for pre-v11.2 records that lack the current component-based,
    // qualified-path and optional diagnostic metadata.
    bool legacyWithoutStabilityAnalysis = false;

    QString calibrationId;
    QString deviceDescription;
    int nominalSampleRate = 0;
    double measuredSampleRate = 0.0;

    bool hasStatistical95Interval = false;
    double statistical95Ppm = 0.0;
    int statisticalDegreesOfFreedom = 0;

    double networkUncertaintyFloorPpm = 0.0;
    double representativeBestEndpointRoundTripMilliseconds = 0.0;
    int qualifiedNetworkEndpointCount = 0;

    // Non-authoritative diagnostics retained for support and comparison.
    bool hasTemporalStability = false;
    double temporalStabilityPpm = 0.0;
    double temporalStabilityResolutionPpm = 0.0;
    double firstHalfErrorPpm = 0.0;
    double secondHalfErrorPpm = 0.0;
    int qualifiedTemporalBlockCount = 0;
    QVector<AudioCalibrationTemporalSegmentStatistics> temporalSegments;

    bool hasEndpointAgreement = false;
    double endpointAgreementPpm = 0.0;
    double endpointAgreementResolutionPpm = 0.0;
    int qualifiedIndependentProviders = 0;
    int observedIndependentProviders = 0;
    int endpointReplacementCount = 0;
    QVector<AudioCalibrationReferenceStatistics> referenceStatistics;

    double uncertaintyPpm = 0.0;
    double effectiveObservations = 0.0;
    AudioCalibrationGrade qualityGrade = AudioCalibrationGrade::Unavailable;
    int qualityScore = -1;

    QString calibratedUtc;
    QString method;
    // Complete provider configuration used by this session, in scheduled
    // preference order. server retains the first entry for legacy readers.
    QStringList configuredServers;
    QString server;
    QString applicationVersion;
    qint64 durationSeconds = 0;
    double observationSpanSeconds = 0.0;
    int acceptedObservations = 0;
    int rejectedObservations = 0;
    bool audioContinuityValid = false;
    int audioDiscontinuities = 0;
    double medianRoundTripMilliseconds = 0.0;
};

#endif // AUDIOCALIBRATIONRECORD_H
