#ifndef AUDIOCLOCKCALIBRATIONESTIMATOR_H
#define AUDIOCLOCKCALIBRATIONESTIMATOR_H

#include "AudioClockCalibrationTypes.h"

#include <QHash>
#include <QString>
#include <QVector>

/**
 * Pure calibration observation and statistics engine.
 *
 * The estimator has no QObject, thread, network, database, or UI dependency.
 * It validates endpoint-local monotonic observations, fits one shared sample-
 * rate slope with one intercept per resolved endpoint, calculates a Student's
 * t interval using Kish effective sample size, and evaluates a conservative
 * Internet-path allowance. Temporal and provider-specific regressions remain
 * available as diagnostics, but do not enter the authoritative grade.
 *
 * All accepted observations contribute from the start of the session.
 * AudioCalibrationGradeTracker confirms promotions with three consecutive
 * accepted observations before a result can be stored.
 */
class AudioClockCalibrationEstimator
{
public:
    enum class AppendStatus
    {
        Accepted,
        Rejected
    };

    struct AppendResult
    {
        AppendStatus status = AppendStatus::Rejected;
        QString message;
    };

    void reset(int nominalSampleRate, double warmStartSampleRate = 0.0);

    AppendResult appendObservation(long double referenceSeconds,
                                   double framePosition,
                                   double roundTripMilliseconds,
                                   const QString& providerIdentity,
                                   const QString& endpointIdentity,
                                   int endpointReplacementCount = 0);

    // Compatibility overload for deterministic tests and older callers. The
    // provider is derived from the portion before the first '|'.
    AppendResult appendObservation(long double referenceSeconds,
                                   double framePosition,
                                   double roundTripMilliseconds,
                                   const QString& endpointIdentity);

    int observationCount() const;
    AudioClockCalibrationStatistics calculate(
        bool running,
        bool audioContinuityValid,
        qint64 elapsedSeconds,
        int rejectedObservations,
        int audioDiscontinuities,
        double lastRoundTripMilliseconds) const;

private:
    struct Observation
    {
        long double referenceSeconds = 0.0L;
        double framePosition = 0.0;
        double roundTripMilliseconds = 0.0;
        QString providerIdentity;
        QString endpointIdentity;
        int endpointReplacementCount = 0;
    };

    /** Normalized vectors and metadata consumed by one regression fit. */
    struct PreparedObservations
    {
        QVector<int> sourceIndices;
        QVector<long double> referenceOffsets;
        QVector<long double> frameOffsets;
        QVector<double> chronologicalOffsetsSeconds;
        QVector<double> roundTripMilliseconds;
        QVector<long double> delayWeights;
        QVector<QString> endpointKeys;
        QVector<QString> providerKeys;
        QHash<QString, double> minimumRttByEndpoint;
        double observationSpanSeconds = 0.0;
    };

    /** Final robust fixed-effects fit and the weights that produced it. */
    struct RegressionFit
    {
        long double slope = 0.0L;
        long double centeredXX = 0.0L;
        QHash<QString, long double> intercepts;
        QVector<long double> weights;
    };

    struct StatisticalInterval
    {
        bool available = false;
        double ppm = 0.0;
        int degreesOfFreedom = 0;
    };

    struct RegressionAnalysis
    {
        bool available = false;
        PreparedObservations prepared;
        RegressionFit fit;
        StatisticalInterval statistical;
        double measuredSampleRate = 0.0;
        double errorPpm = 0.0;
        double effectiveObservations = 0.0;
    };

    struct NetworkAllowance
    {
        bool available = false;
        double ppm = 0.0;
        double representativeLowDelayRoundTripMilliseconds = 0.0;
        int qualifiedEndpointCount = 0;
    };

    struct TemporalStability
    {
        bool available = false;
        double allowancePpm = 0.0;
        double resolutionPpm = 0.0;
        double firstHalfErrorPpm = 0.0;
        double secondHalfErrorPpm = 0.0;
        int qualifiedBlockCount = 0;
        QVector<AudioCalibrationTemporalSegmentStatistics> segments;
    };

    struct EndpointAgreement
    {
        bool available = false;
        double allowancePpm = 0.0;
        double resolutionPpm = 0.0;
        int observedProviderCount = 0;
        int qualifiedProviderCount = 0;
        int endpointReplacementCount = 0;
        QVector<AudioCalibrationReferenceStatistics> references;
    };

    static QString normalizedIdentity(const QString& value);
    static QString providerFromEndpointIdentity(
        const QString& endpointIdentity);

    AudioClockCalibrationStatistics initializeStatistics(
        bool running,
        bool audioContinuityValid,
        qint64 elapsedSeconds,
        int rejectedObservations,
        int audioDiscontinuities,
        double lastRoundTripMilliseconds) const;
    void applyWarmStartEstimate(
        AudioClockCalibrationStatistics *statistics) const;

    QVector<int> allObservationIndices() const;
    QVector<int> indicesForChronologicalRange(double startOffsetSeconds,
                                               double endOffsetSeconds,
                                               bool includeEnd) const;
    QVector<int> indicesForProvider(
        const QString& providerIdentity,
        const QVector<int>& sourceIndices) const;
    bool prepareObservations(const QVector<int>& sourceIndices,
                             PreparedObservations *prepared) const;
    void calculateDelayWeights(PreparedObservations *prepared) const;
    static bool fitEndpointInterceptModel(
        const PreparedObservations& prepared,
        const QVector<long double>& weights,
        RegressionFit *fit);
    static bool applyHuberReweighting(const PreparedObservations& prepared,
                                      RegressionFit *fit);
    static double calculateEffectiveObservationCount(
        const QVector<long double>& weights);
    static StatisticalInterval calculateStatisticalInterval(
        const PreparedObservations& prepared,
        const RegressionFit& fit,
        double effectiveObservations);
    bool analyzeIndices(const QVector<int>& sourceIndices,
                        RegressionAnalysis *analysis) const;

    static NetworkAllowance calculateNetworkAllowance(
        const PreparedObservations& prepared,
        const RegressionFit& fit);
    AudioCalibrationTemporalSegmentStatistics calculateTemporalSegment(
        const QString& label,
        double startOffsetSeconds,
        double endOffsetSeconds,
        bool includeEnd) const;
    TemporalStability calculateTemporalStability(
        const RegressionAnalysis& fullAnalysis) const;
    EndpointAgreement calculateEndpointAgreement(
        const RegressionAnalysis& fullAnalysis,
        const QVector<int>& sourceIndices) const;

    static void applyEstimate(AudioClockCalibrationStatistics *statistics,
                              int nominalSampleRate,
                              const RegressionAnalysis& analysis);
    static void applyUncertaintyAndAssessment(
        AudioClockCalibrationStatistics *statistics,
        const StatisticalInterval& statistical,
        const NetworkAllowance& network,
        const TemporalStability& temporal,
        const EndpointAgreement& agreement);
    static void applyNextGradeProjection(
        AudioClockCalibrationStatistics *statistics);
    static void clearUncertaintyResults(
        AudioClockCalibrationStatistics *statistics);

    static double median(QVector<double> values);
    static double percentile(QVector<double> values, double fraction);
    static double weightedMedian(const QVector<double>& values,
                                 const QVector<long double>& weights);
    static long double twoSided95StudentTCritical(int degreesOfFreedom);

    int mNominalSampleRate = 0;
    double mWarmStartSampleRate = 0.0;
    QVector<Observation> mObservations;
};

#endif // AUDIOCLOCKCALIBRATIONESTIMATOR_H
