#ifndef AUDIOCLOCKCALIBRATIONTYPES_H
#define AUDIOCLOCKCALIBRATIONTYPES_H

#include <QMetaType>
#include <QString>
#include <QVector>
#include <QtGlobal>

/**
 * User-facing calibration maturity grades.
 *
 * Operational is useful for ordinary watch work. Precision is the normal
 * recommended stopping point. Reference is an optional extended run with
 * qualified coverage from at least two independent providers.
 */
enum class AudioCalibrationGrade
{
    Unavailable = 0,
    Collecting,
    Operational,
    Precision,
    Reference
};

/** The condition currently preventing the next confirmed calibration grade. */
enum class AudioCalibrationLimitingFactor
{
    None = 0,
    AudioContinuity,
    ObservationSpan,
    EffectiveObservations,
    StatisticalFit,
    NetworkPath,
    TemporalInstability,
    EndpointDisagreement,
    IndependentProviders,
    GradeConfirmation
};

/**
 * One chronological regression segment used to evaluate clock stationarity.
 *
 * Segment results remain available as diagnostics instead of being collapsed
 * into one opaque number. That makes thermal settling and step changes visible
 * in the UI, persisted history, and support exports.
 */
struct AudioCalibrationTemporalSegmentStatistics
{
    QString label;
    double startOffsetSeconds = 0.0;
    double endOffsetSeconds = 0.0;
    int acceptedObservations = 0;
    double effectiveObservations = 0.0;
    double measuredSampleRate = 0.0;
    double errorPpm = 0.0;
    bool haveStatistical95Interval = false;
    double statistical95Ppm = 0.0;
    bool qualifiedForStability = false;
};
Q_DECLARE_METATYPE(AudioCalibrationTemporalSegmentStatistics)

/**
 * Diagnostics for one independently operated time-service provider.
 *
 * A provider can use more than one resolved IP only after controlled failover.
 * The estimator keeps one intercept per resolved endpoint while fitting one
 * provider slope, so an address replacement cannot create a slope step.
 */
struct AudioCalibrationReferenceStatistics
{
    QString providerIdentity;
    QVector<QString> endpointIdentities;
    int endpointReplacementCount = 0;
    int acceptedObservations = 0;
    double effectiveObservations = 0.0;
    double observationSpanSeconds = 0.0;
    double measuredSampleRate = 0.0;
    double errorPpm = 0.0;
    bool haveStatistical95Interval = false;
    double statistical95Ppm = 0.0;
    double representativeLowDelayRoundTripMilliseconds = 0.0;
    double networkAllowancePpm = 0.0;
    double slopeLeverageFraction = 0.0;
    bool coversEarlyAndLate = false;
    bool qualifiedForNetworkAllowance = false;
    bool qualifiedForAgreement = false;
};
Q_DECLARE_METATYPE(AudioCalibrationReferenceStatistics)

/** Complete live calibration result published by the worker. */
struct AudioClockCalibrationStatistics
{
    bool running = false;
    bool haveEstimate = false;
    bool haveStatistical95Interval = false;
    bool haveUncertainty = false;

    // True only while a previous stored calibration is shown as a provisional
    // warm-start estimate. It never influences quality or persistence.
    bool usingWarmStart = false;
    bool audioContinuityValid = true;

    qint64 elapsedSeconds = 0;

    // Every accepted observation contributes to the authoritative regression
    // from the beginning of the session. Device-specific settling behavior is
    // visible through diagnostics and cross-run comparison rather than a fixed,
    // unsupported global exclusion period.
    int acceptedObservations = 0;

    // Kish effective sample size after delay and robust weighting. This drives
    // statistical degrees of freedom and maturity assessment. The raw accepted
    // count remains separately available for user diagnostics.
    double effectiveObservations = 0.0;
    int rejectedObservations = 0;
    int audioDiscontinuities = 0;
    int endpointReplacementCount = 0;

    int nominalSampleRate = 0;
    double measuredSampleRate = 0.0;
    double errorPpm = 0.0;
    double secondsPerDay = 0.0;

    // Full-run conditional line-fit interval.
    double statistical95Ppm = 0.0;
    double statistical95SecondsPerDay = 0.0;
    int statisticalDegreesOfFreedom = 0;

    // Conservative Internet path allowance. The legacy member name is retained
    // because it already exists in stored calibration and recording-sidecar
    // schemas; current UI and documentation call it an allowance, not a formal
    // confidence interval.
    double networkUncertaintyFloorPpm = 0.0;
    double representativeBestEndpointRoundTripMilliseconds = 0.0;
    int qualifiedNetworkEndpointCount = 0;

    // Within-run audio-timeline diagnostics. These values can reveal settling,
    // buffering, delivery, or oscillator changes, but they are deliberately
    // not part of the authoritative calibration allowance because application-
    // delivery timestamps are not hardware capture timestamps on every backend.
    bool haveTemporalStability = false;
    double temporalStabilityPpm = 0.0;
    double temporalStabilitySecondsPerDay = 0.0;
    double temporalStabilityResolutionPpm = 0.0;
    double firstHalfErrorPpm = 0.0;
    double secondHalfErrorPpm = 0.0;
    int qualifiedTemporalBlockCount = 0;
    QVector<AudioCalibrationTemporalSegmentStatistics> temporalSegments;

    // Diagnostic comparison between independently operated time-service
    // providers. Reference grade requires coverage from at least two qualified
    // providers, but the provider-slope disagreement estimate is not folded
    // into the authoritative calibration allowance.
    bool haveEndpointAgreement = false;
    double endpointAgreementPpm = 0.0;
    double endpointAgreementSecondsPerDay = 0.0;
    double endpointAgreementResolutionPpm = 0.0;
    int qualifiedIndependentProviders = 0;
    int observedIndependentProviders = 0;
    QVector<AudioCalibrationReferenceStatistics> referenceStatistics;

    // Authoritative operational allowance used by the grade policy. It is the
    // maximum of the whole-run statistical interval and Internet-path
    // allowance. Temporal and provider-slope values above are diagnostics only.
    double uncertaintyPpm = 0.0;
    double uncertaintySecondsPerDay = 0.0;

    // instantaneousQualityGrade is supported by the current accumulated data.
    // qualityGrade is eligible to save after three consecutive accepted SNTP
    // observations support the same maturity threshold.
    AudioCalibrationGrade instantaneousQualityGrade =
        AudioCalibrationGrade::Unavailable;
    AudioCalibrationGrade qualityGrade = AudioCalibrationGrade::Unavailable;
    AudioCalibrationGrade nextQualityGrade = AudioCalibrationGrade::Unavailable;
    AudioCalibrationGrade confirmationCandidateGrade =
        AudioCalibrationGrade::Unavailable;
    AudioCalibrationLimitingFactor limitingFactor =
        AudioCalibrationLimitingFactor::None;

    bool gradeConfirmationInProgress = false;

    // Observation-based confirmation replaces the former 10/30-minute hold.
    // The second-based members remain zero for source/sidecar compatibility.
    int gradeConfirmationRequiredObservations = 0;
    int gradeConfirmationCompletedObservations = 0;
    int gradeConfirmationRemainingObservations = 0;

    // Legacy 0-100 scores remain for sidecar compatibility and diagnostics.
    // Each score is normalized into the band owned by its corresponding grade.
    int instantaneousQualityScore = -1;
    int qualityScore = -1;

    bool haveNextGradeProjection = false;
    qint64 projectedNextGradeElapsedSeconds = 0;
    double nextGradeTargetPpm = 0.0;
    double nextGradeRateErrorSecondsPerDay = 0.0;

    double lastRoundTripMilliseconds = 0.0;
    double medianRoundTripMilliseconds = 0.0;
    double observationSpanSeconds = 0.0;
};
Q_DECLARE_METATYPE(AudioClockCalibrationStatistics)

/** One validated SNTP midpoint in the local steady-clock domain. */
struct SntpObservation
{
    long double referenceSeconds = 0.0L;
    qint64 localMidpointSteadyNanoseconds = 0;
    double roundTripMilliseconds = 0.0;
    QString serverName;
    QString serverAddress;

    // Stable independent-provider identity. Known aliases operated by one
    // organization share a canonical token, and controlled address replacement
    // never changes that identity.
    QString providerIdentity;

    // Regression identity. Hostname alone is insufficient because a replacement
    // address can have a different constant path asymmetry.
    QString endpointIdentity;

    // Monotonic count of address replacements made by the transport during the
    // current run. It is diagnostic only and does not enter the regression.
    int endpointReplacementCount = 0;
};
Q_DECLARE_METATYPE(SntpObservation)

#endif // AUDIOCLOCKCALIBRATIONTYPES_H
