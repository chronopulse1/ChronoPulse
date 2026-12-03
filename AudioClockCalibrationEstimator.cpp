#include "AudioClockCalibrationEstimator.h"

#include "AudioCalibrationPolicy.h"
#include "AudioCalibrationUnits.h"

#include <QSet>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace
{
// An interval that differs by more than 1% is not credible as sound-card clock
// error. Reject the timing observation and allow the next good observation to
// bridge over it. Actual capture interruption is detected independently from
// QAudioSource state and the rolling audio-frame timeline in the worker.
constexpr double kMaximumObservationIntervalDeviation = 0.01;
constexpr int kHuberPasses = 3;
constexpr double kHuberCutoffScale = 1.5;

constexpr double kMinimumTemporalSegmentSpanSeconds = 20.0 * 60.0;
constexpr double kMinimumTemporalSegmentEffectiveObservations = 8.0;
constexpr int kMinimumQualifiedTemporalBlocks = 3;

constexpr int kMinimumProviderObservationCount = 20;
constexpr double kMinimumProviderEffectiveObservations = 15.0;
constexpr double kMinimumProviderAbsoluteSpanSeconds = 2.0 * 3600.0;
constexpr double kMinimumProviderSpanFraction = 0.50;
constexpr double kProviderEarlyCoverageFraction = 0.25;
constexpr double kProviderLateCoverageFraction = 0.75;

constexpr int kMinimumNetworkEndpointObservationCount = 3;
constexpr double kMinimumNetworkEndpointEffectiveObservations = 2.5;
constexpr double kMinimumNetworkEndpointAbsoluteSpanSeconds = 15.0 * 60.0;
constexpr double kMinimumNetworkEndpointSpanFraction = 0.10;

bool finiteNonNegative(double value)
{
    return std::isfinite(value) && value >= 0.0;
}
}

void AudioClockCalibrationEstimator::reset(
    int nominalSampleRate, double warmStartSampleRate)
{
    mNominalSampleRate = nominalSampleRate;
    mWarmStartSampleRate = (std::isfinite(warmStartSampleRate)
                            && warmStartSampleRate > 0.0)
        ? warmStartSampleRate : 0.0;
    mObservations.clear();
}

QString AudioClockCalibrationEstimator::normalizedIdentity(
    const QString& value)
{
    return value.trimmed().toLower();
}

QString AudioClockCalibrationEstimator::providerFromEndpointIdentity(
    const QString& endpointIdentity)
{
    const QString normalized = normalizedIdentity(endpointIdentity);
    const int separator = normalized.indexOf(QLatin1Char('|'));
    return separator > 0 ? normalized.left(separator) : normalized;
}

AudioClockCalibrationEstimator::AppendResult
AudioClockCalibrationEstimator::appendObservation(
    long double referenceSeconds,
    double framePosition,
    double roundTripMilliseconds,
    const QString& providerIdentity,
    const QString& endpointIdentity,
    int endpointReplacementCount)
{
    const QString endpointKey = normalizedIdentity(endpointIdentity);
    const QString providerKey = normalizedIdentity(providerIdentity).isEmpty()
        ? providerFromEndpointIdentity(endpointKey)
        : normalizedIdentity(providerIdentity);
    if (mNominalSampleRate <= 0) {
        return {AppendStatus::Rejected,
                QStringLiteral("The nominal sample rate is invalid.")};
    }
    if (endpointKey.isEmpty() || providerKey.isEmpty()) {
        return {AppendStatus::Rejected,
                QStringLiteral(
                    "The SNTP observation had no resolved endpoint or provider identity.")};
    }
    if (!std::isfinite(static_cast<double>(referenceSeconds))
        || !std::isfinite(framePosition)
        || !std::isfinite(roundTripMilliseconds)
        || roundTripMilliseconds < 0.0)
    {
        return {AppendStatus::Rejected,
                QStringLiteral(
                    "The SNTP observation contained a non-finite value.")};
    }

    // Captured frames must advance globally because observations are paired in
    // local steady-clock order. Reference time is checked per endpoint: two
    // independent NTP endpoints can have different constant offsets, and a
    // provider can move to a replacement address after controlled failover.
    if (!mObservations.isEmpty()
        && framePosition <= mObservations.constLast().framePosition)
    {
        return {AppendStatus::Rejected,
                QStringLiteral(
                    "The audio-frame observation did not advance monotonically.")};
    }

    const Observation *previousEndpointObservation = nullptr;
    for (auto it = mObservations.crbegin(); it != mObservations.crend(); ++it) {
        if (it->endpointIdentity == endpointKey) {
            previousEndpointObservation = &(*it);
            break;
        }
    }

    if (previousEndpointObservation) {
        const long double referenceDelta =
            referenceSeconds - previousEndpointObservation->referenceSeconds;
        const double frameDelta =
            framePosition - previousEndpointObservation->framePosition;
        if (referenceDelta <= 0.0L || frameDelta <= 0.0) {
            return {AppendStatus::Rejected,
                    QStringLiteral(
                        "The SNTP endpoint timeline did not advance monotonically.")};
        }

        const double intervalRate =
            frameDelta / static_cast<double>(referenceDelta);
        const double relativeDeviation = std::abs(
            intervalRate / static_cast<double>(mNominalSampleRate) - 1.0);
        if (!std::isfinite(intervalRate) || intervalRate <= 0.0
            || relativeDeviation > kMaximumObservationIntervalDeviation)
        {
            return {AppendStatus::Rejected,
                    QStringLiteral(
                        "The SNTP timing interval was inconsistent with the captured "
                        "audio timeline and was rejected. Calibration is continuing; "
                        "the direct audio continuity monitor will cancel only if the "
                        "capture stream itself is interrupted.")};
        }
    }

    mObservations.append({referenceSeconds,
                          framePosition,
                          roundTripMilliseconds,
                          providerKey,
                          endpointKey,
                          std::max(0, endpointReplacementCount)});
    return {AppendStatus::Accepted, QString()};
}

AudioClockCalibrationEstimator::AppendResult
AudioClockCalibrationEstimator::appendObservation(
    long double referenceSeconds,
    double framePosition,
    double roundTripMilliseconds,
    const QString& endpointIdentity)
{
    return appendObservation(referenceSeconds,
                             framePosition,
                             roundTripMilliseconds,
                             providerFromEndpointIdentity(endpointIdentity),
                             endpointIdentity);
}

int AudioClockCalibrationEstimator::observationCount() const
{
    return mObservations.size();
}

AudioClockCalibrationStatistics
AudioClockCalibrationEstimator::initializeStatistics(
    bool running,
    bool audioContinuityValid,
    qint64 elapsedSeconds,
    int rejectedObservations,
    int audioDiscontinuities,
    double lastRoundTripMilliseconds) const
{
    AudioClockCalibrationStatistics statistics;
    statistics.running = running;
    statistics.audioContinuityValid = audioContinuityValid;
    statistics.audioDiscontinuities = audioDiscontinuities;
    statistics.elapsedSeconds = elapsedSeconds;
    statistics.nominalSampleRate = mNominalSampleRate;
    statistics.acceptedObservations = mObservations.size();
    statistics.rejectedObservations = rejectedObservations;
    statistics.lastRoundTripMilliseconds = lastRoundTripMilliseconds;

    QVector<double> delays;
    delays.reserve(mObservations.size());
    for (const Observation& observation : mObservations)
        delays.append(observation.roundTripMilliseconds);
    statistics.medianRoundTripMilliseconds = median(delays);
    return statistics;
}

void AudioClockCalibrationEstimator::applyWarmStartEstimate(
    AudioClockCalibrationStatistics *statistics) const
{
    if (!statistics || mWarmStartSampleRate <= 0.0
        || mNominalSampleRate <= 0)
    {
        return;
    }

    // A prior calibration is useful for immediate orientation, but it must not
    // influence the new regression or quality assessment. It disappears as soon
    // as the current session can produce an independent slope.
    statistics->haveEstimate = true;
    statistics->usingWarmStart = true;
    statistics->measuredSampleRate = mWarmStartSampleRate;
    statistics->errorPpm = AudioCalibrationUnits::sampleRateErrorPpm(
        mWarmStartSampleRate, static_cast<double>(mNominalSampleRate));
    statistics->secondsPerDay =
        AudioCalibrationUnits::ppmToSecondsPerDay(statistics->errorPpm);
}

QVector<int> AudioClockCalibrationEstimator::allObservationIndices() const
{
    QVector<int> indices;
    indices.reserve(mObservations.size());
    for (int index = 0; index < mObservations.size(); ++index)
        indices.append(index);
    return indices;
}

QVector<int> AudioClockCalibrationEstimator::indicesForChronologicalRange(
    double startOffsetSeconds,
    double endOffsetSeconds,
    bool includeEnd) const
{
    QVector<int> indices;
    if (mObservations.isEmpty() || mNominalSampleRate <= 0
        || !std::isfinite(startOffsetSeconds)
        || !std::isfinite(endOffsetSeconds)
        || endOffsetSeconds <= startOffsetSeconds)
    {
        return indices;
    }

    const double frameOrigin = mObservations.constFirst().framePosition;
    const double epsilon = 1.0e-9;
    for (int index = 0; index < mObservations.size(); ++index) {
        const double offset =
            (mObservations.at(index).framePosition - frameOrigin)
            / static_cast<double>(mNominalSampleRate);
        const bool afterStart = offset + epsilon >= startOffsetSeconds;
        const bool beforeEnd = includeEnd
            ? offset <= endOffsetSeconds + epsilon
            : offset < endOffsetSeconds - epsilon;
        if (afterStart && beforeEnd)
            indices.append(index);
    }
    return indices;
}

QVector<int> AudioClockCalibrationEstimator::indicesForProvider(
    const QString& providerIdentity,
    const QVector<int>& sourceIndices) const
{
    QVector<int> indices;
    const QString key = normalizedIdentity(providerIdentity);
    indices.reserve(sourceIndices.size());
    for (int index : sourceIndices) {
        if (index >= 0 && index < mObservations.size()
            && mObservations.at(index).providerIdentity == key)
        {
            indices.append(index);
        }
    }
    return indices;
}

bool AudioClockCalibrationEstimator::prepareObservations(
    const QVector<int>& sourceIndices,
    PreparedObservations *prepared) const
{
    if (!prepared || sourceIndices.size() < 2 || mNominalSampleRate <= 0)
        return false;

    QVector<int> indices = sourceIndices;
    std::sort(indices.begin(), indices.end());
    indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
    indices.erase(std::remove_if(indices.begin(), indices.end(),
                                 [this](int index) {
                                     return index < 0
                                         || index >= mObservations.size();
                                 }),
                  indices.end());
    if (indices.size() < 2)
        return false;

    const int count = indices.size();
    prepared->sourceIndices = indices;
    prepared->referenceOffsets = QVector<long double>(count);
    prepared->frameOffsets = QVector<long double>(count);
    prepared->chronologicalOffsetsSeconds = QVector<double>(count);
    prepared->roundTripMilliseconds = QVector<double>(count);
    prepared->delayWeights = QVector<long double>(count, 1.0L);
    prepared->endpointKeys = QVector<QString>(count);
    prepared->providerKeys = QVector<QString>(count);
    prepared->minimumRttByEndpoint.clear();

    const Observation& first = mObservations.at(indices.constFirst());
    const long double referenceOrigin = first.referenceSeconds;
    const long double frameOrigin =
        static_cast<long double>(first.framePosition);
    for (int preparedIndex = 0; preparedIndex < count; ++preparedIndex) {
        const Observation& observation =
            mObservations.at(indices.at(preparedIndex));
        prepared->referenceOffsets[preparedIndex] =
            observation.referenceSeconds - referenceOrigin;
        prepared->frameOffsets[preparedIndex] =
            static_cast<long double>(observation.framePosition) - frameOrigin;
        prepared->chronologicalOffsetsSeconds[preparedIndex] =
            static_cast<double>(prepared->frameOffsets[preparedIndex])
            / static_cast<double>(mNominalSampleRate);
        prepared->roundTripMilliseconds[preparedIndex] =
            observation.roundTripMilliseconds;
        prepared->endpointKeys[preparedIndex] = observation.endpointIdentity;
        prepared->providerKeys[preparedIndex] = observation.providerIdentity;

        if (!prepared->minimumRttByEndpoint.contains(
                observation.endpointIdentity)
            || observation.roundTripMilliseconds
                < prepared->minimumRttByEndpoint.value(
                    observation.endpointIdentity))
        {
            prepared->minimumRttByEndpoint.insert(
                observation.endpointIdentity,
                observation.roundTripMilliseconds);
        }
    }

    prepared->observationSpanSeconds =
        prepared->chronologicalOffsetsSeconds.constLast()
        - prepared->chronologicalOffsetsSeconds.constFirst();
    return prepared->observationSpanSeconds > 0.0;
}

void AudioClockCalibrationEstimator::calculateDelayWeights(
    PreparedObservations *prepared) const
{
    if (!prepared
        || prepared->delayWeights.size() != prepared->sourceIndices.size())
    {
        return;
    }

    // Observations near the best RTT seen from the same resolved endpoint
    // receive most influence. Slower replies remain usable but are smoothly
    // down-weighted instead of being discarded.
    for (int preparedIndex = 0;
         preparedIndex < prepared->sourceIndices.size(); ++preparedIndex)
    {
        const Observation& observation =
            mObservations.at(prepared->sourceIndices.at(preparedIndex));
        const double best = prepared->minimumRttByEndpoint.value(
            observation.endpointIdentity, observation.roundTripMilliseconds);
        const double excess = std::max(
            0.0, observation.roundTripMilliseconds - best);
        const double scale = std::max(5.0, 0.25 * best + 5.0);
        const double ratio = excess / scale;
        prepared->delayWeights[preparedIndex] =
            1.0L / (1.0L + ratio * ratio);
    }
}

bool AudioClockCalibrationEstimator::fitEndpointInterceptModel(
    const PreparedObservations& prepared,
    const QVector<long double>& weights,
    RegressionFit *fit)
{
    if (!fit || weights.size() != prepared.referenceOffsets.size()
        || prepared.referenceOffsets.isEmpty())
    {
        return false;
    }

    QHash<QString, long double> sumWeights;
    QHash<QString, long double> sumWeightedReference;
    QHash<QString, long double> sumWeightedFrames;
    for (int index = 0; index < prepared.referenceOffsets.size(); ++index) {
        const QString& endpoint = prepared.endpointKeys[index];
        sumWeights[endpoint] += weights[index];
        sumWeightedReference[endpoint] +=
            weights[index] * prepared.referenceOffsets[index];
        sumWeightedFrames[endpoint] +=
            weights[index] * prepared.frameOffsets[index];
    }

    QHash<QString, long double> meanReference;
    QHash<QString, long double> meanFrames;
    for (auto it = sumWeights.constBegin(); it != sumWeights.constEnd(); ++it) {
        if (it.value() <= 0.0L)
            continue;
        meanReference.insert(
            it.key(), sumWeightedReference.value(it.key()) / it.value());
        meanFrames.insert(
            it.key(), sumWeightedFrames.value(it.key()) / it.value());
    }

    long double centeredXX = 0.0L;
    long double centeredXY = 0.0L;
    for (int index = 0; index < prepared.referenceOffsets.size(); ++index) {
        const QString& endpoint = prepared.endpointKeys[index];
        const long double dx = prepared.referenceOffsets[index]
            - meanReference.value(endpoint);
        const long double dy = prepared.frameOffsets[index]
            - meanFrames.value(endpoint);
        centeredXX += weights[index] * dx * dx;
        centeredXY += weights[index] * dx * dy;
    }
    if (centeredXX <= 1.0e-18L)
        return false;

    const long double slope = centeredXY / centeredXX;
    if (!std::isfinite(static_cast<double>(slope)) || slope <= 0.0L)
        return false;

    fit->slope = slope;
    fit->centeredXX = centeredXX;
    fit->weights = weights;
    fit->intercepts.clear();
    for (auto it = meanReference.constBegin();
         it != meanReference.constEnd(); ++it)
    {
        fit->intercepts.insert(
            it.key(), meanFrames.value(it.key()) - slope * it.value());
    }
    return true;
}

bool AudioClockCalibrationEstimator::applyHuberReweighting(
    const PreparedObservations& prepared,
    RegressionFit *fit)
{
    if (!fitEndpointInterceptModel(prepared, prepared.delayWeights, fit))
        return false;

    // Each pass starts from the immutable delay weights. Multiplying by the
    // previous pass's robust weights would compound suppression
    // (base*huber1*huber2...) and incorrectly erase observations.
    for (int pass = 0; pass < kHuberPasses; ++pass) {
        QVector<double> absoluteResiduals;
        absoluteResiduals.reserve(prepared.referenceOffsets.size());
        for (int index = 0;
             index < prepared.referenceOffsets.size(); ++index)
        {
            const long double prediction = fit->intercepts.value(
                prepared.endpointKeys[index])
                + fit->slope * prepared.referenceOffsets[index];
            absoluteResiduals.append(std::abs(static_cast<double>(
                prepared.frameOffsets[index] - prediction)));
        }

        const double mad = median(absoluteResiduals);
        const double robustScale = std::max(1.0, 1.4826 * mad);
        const double cutoff = kHuberCutoffScale * robustScale;
        QVector<long double> adjusted(
            prepared.referenceOffsets.size(), 0.0L);
        for (int index = 0;
             index < prepared.referenceOffsets.size(); ++index)
        {
            const long double prediction = fit->intercepts.value(
                prepared.endpointKeys[index])
                + fit->slope * prepared.referenceOffsets[index];
            const double residual = std::abs(static_cast<double>(
                prepared.frameOffsets[index] - prediction));
            const double huber = residual <= cutoff
                ? 1.0 : cutoff / residual;
            adjusted[index] = prepared.delayWeights[index] * huber;
        }

        if (!fitEndpointInterceptModel(prepared, adjusted, fit))
            return false;
    }
    return true;
}

double AudioClockCalibrationEstimator::calculateEffectiveObservationCount(
    const QVector<long double>& weights)
{
    long double sumWeights = 0.0L;
    long double sumSquaredWeights = 0.0L;
    for (long double weight : weights) {
        sumWeights += weight;
        sumSquaredWeights += weight * weight;
    }
    if (sumWeights <= 0.0L || sumSquaredWeights <= 0.0L)
        return 0.0;
    return static_cast<double>(
        sumWeights * sumWeights / sumSquaredWeights);
}

AudioClockCalibrationEstimator::StatisticalInterval
AudioClockCalibrationEstimator::calculateStatisticalInterval(
    const PreparedObservations& prepared,
    const RegressionFit& fit,
    double effectiveObservations)
{
    StatisticalInterval result;
    const int count = prepared.referenceOffsets.size();
    if (count < 3 || fit.centeredXX <= 0.0L || fit.slope <= 0.0L)
        return result;

    long double weightedResidualSquares = 0.0L;
    for (int index = 0; index < count; ++index) {
        const long double residual = prepared.frameOffsets[index]
            - (fit.intercepts.value(prepared.endpointKeys[index])
               + fit.slope * prepared.referenceOffsets[index]);
        weightedResidualSquares +=
            fit.weights[index] * residual * residual;
    }

    const int endpointCount = std::max(
        1, static_cast<int>(fit.intercepts.size()));
    const int effectiveCount = static_cast<int>(
        std::floor(effectiveObservations + 1.0e-12));
    const int degreesOfFreedom = effectiveCount - endpointCount - 1;
    if (degreesOfFreedom <= 0)
        return result;

    const long double variance = weightedResidualSquares
        / static_cast<long double>(degreesOfFreedom);
    const long double slopeStandardError =
        std::sqrt(std::max(0.0L, variance / fit.centeredXX));
    const double ppm = static_cast<double>(
        twoSided95StudentTCritical(degreesOfFreedom)
        * slopeStandardError / fit.slope
        * AudioCalibrationUnits::kPartsPerMillion);
    if (!finiteNonNegative(ppm))
        return result;

    result.available = true;
    result.ppm = ppm;
    result.degreesOfFreedom = degreesOfFreedom;
    return result;
}

bool AudioClockCalibrationEstimator::analyzeIndices(
    const QVector<int>& sourceIndices,
    RegressionAnalysis *analysis) const
{
    if (!analysis)
        return false;
    *analysis = {};
    if (!prepareObservations(sourceIndices, &analysis->prepared))
        return false;

    calculateDelayWeights(&analysis->prepared);
    if (!applyHuberReweighting(analysis->prepared, &analysis->fit))
        return false;

    analysis->effectiveObservations =
        calculateEffectiveObservationCount(analysis->fit.weights);
    analysis->statistical = calculateStatisticalInterval(
        analysis->prepared, analysis->fit, analysis->effectiveObservations);
    analysis->measuredSampleRate =
        static_cast<double>(analysis->fit.slope);
    analysis->errorPpm = AudioCalibrationUnits::sampleRateErrorPpm(
        analysis->fit.slope,
        static_cast<long double>(mNominalSampleRate));
    analysis->available = std::isfinite(analysis->measuredSampleRate)
        && analysis->measuredSampleRate > 0.0
        && std::isfinite(analysis->errorPpm);
    return analysis->available;
}

AudioClockCalibrationEstimator::NetworkAllowance
AudioClockCalibrationEstimator::calculateNetworkAllowance(
    const PreparedObservations& prepared,
    const RegressionFit& fit)
{
    struct EndpointAccumulator
    {
        int count = 0;
        long double sumWeights = 0.0L;
        long double sumSquaredWeights = 0.0L;
        long double sumWeightedReference = 0.0L;
        long double minimumReference =
            std::numeric_limits<long double>::infinity();
        long double maximumReference =
            -std::numeric_limits<long double>::infinity();
        QVector<double> roundTripMilliseconds;
        long double leverage = 0.0L;
    };

    NetworkAllowance result;
    if (prepared.observationSpanSeconds <= 0.0
        || prepared.referenceOffsets.size() != fit.weights.size())
    {
        return result;
    }

    QHash<QString, EndpointAccumulator> endpoints;
    for (int index = 0; index < prepared.referenceOffsets.size(); ++index) {
        EndpointAccumulator& endpoint = endpoints[prepared.endpointKeys[index]];
        const long double weight = fit.weights[index];
        endpoint.count += 1;
        endpoint.sumWeights += weight;
        endpoint.sumSquaredWeights += weight * weight;
        endpoint.sumWeightedReference +=
            weight * prepared.referenceOffsets[index];
        endpoint.minimumReference = std::min(
            endpoint.minimumReference, prepared.referenceOffsets[index]);
        endpoint.maximumReference = std::max(
            endpoint.maximumReference, prepared.referenceOffsets[index]);
        endpoint.roundTripMilliseconds.append(
            prepared.roundTripMilliseconds.at(index));
    }

    QHash<QString, long double> means;
    for (auto it = endpoints.constBegin(); it != endpoints.constEnd(); ++it) {
        if (it.value().sumWeights > 0.0L) {
            means.insert(it.key(),
                         it.value().sumWeightedReference
                             / it.value().sumWeights);
        }
    }
    for (int index = 0; index < prepared.referenceOffsets.size(); ++index) {
        EndpointAccumulator& endpoint = endpoints[prepared.endpointKeys[index]];
        const long double dx = prepared.referenceOffsets[index]
            - means.value(prepared.endpointKeys[index]);
        endpoint.leverage += fit.weights[index] * dx * dx;
    }

    QVector<double> allowances;
    QVector<double> roundTrips;
    QVector<long double> leverageWeights;
    const double minimumSpan = std::max(
        kMinimumNetworkEndpointAbsoluteSpanSeconds,
        kMinimumNetworkEndpointSpanFraction
            * prepared.observationSpanSeconds);
    for (auto it = endpoints.constBegin(); it != endpoints.constEnd(); ++it) {
        const EndpointAccumulator& endpoint = it.value();
        const double effective = endpoint.sumSquaredWeights > 0.0L
            ? static_cast<double>(endpoint.sumWeights * endpoint.sumWeights
                                  / endpoint.sumSquaredWeights)
            : 0.0;
        const double span = static_cast<double>(
            endpoint.maximumReference - endpoint.minimumReference);
        if (endpoint.count < kMinimumNetworkEndpointObservationCount
            || effective < kMinimumNetworkEndpointEffectiveObservations
            || span < minimumSpan
            || endpoint.leverage <= 0.0L
            || endpoint.roundTripMilliseconds.isEmpty())
        {
            continue;
        }

        // A low percentile is much less sensitive than the literal minimum to
        // one implausibly lucky packet while still approximating the shortest
        // path observed for this pinned endpoint.
        const double lowDelayRttMilliseconds = percentile(
            endpoint.roundTripMilliseconds, 0.10);
        const double allowance = 0.5
            * lowDelayRttMilliseconds / 1000.0
            / span * AudioCalibrationUnits::kPartsPerMillion;
        if (!finiteNonNegative(allowance))
            continue;
        allowances.append(allowance);
        roundTrips.append(lowDelayRttMilliseconds);
        leverageWeights.append(endpoint.leverage);
    }

    if (allowances.isEmpty())
        return result;

    const double ppm = weightedMedian(allowances, leverageWeights);
    const double representativeRtt =
        weightedMedian(roundTrips, leverageWeights);
    if (!finiteNonNegative(ppm) || !finiteNonNegative(representativeRtt))
        return result;

    result.available = true;
    result.ppm = ppm;
    result.representativeLowDelayRoundTripMilliseconds =
        representativeRtt;
    result.qualifiedEndpointCount = allowances.size();
    return result;
}

AudioCalibrationTemporalSegmentStatistics
AudioClockCalibrationEstimator::calculateTemporalSegment(
    const QString& label,
    double startOffsetSeconds,
    double endOffsetSeconds,
    bool includeEnd) const
{
    AudioCalibrationTemporalSegmentStatistics segment;
    segment.label = label;
    segment.startOffsetSeconds = startOffsetSeconds;
    segment.endOffsetSeconds = endOffsetSeconds;

    const QVector<int> indices = indicesForChronologicalRange(
        startOffsetSeconds, endOffsetSeconds, includeEnd);
    segment.acceptedObservations = indices.size();

    RegressionAnalysis analysis;
    if (!analyzeIndices(indices, &analysis))
        return segment;

    segment.effectiveObservations = analysis.effectiveObservations;
    segment.measuredSampleRate = analysis.measuredSampleRate;
    segment.errorPpm = analysis.errorPpm;
    segment.haveStatistical95Interval = analysis.statistical.available;
    segment.statistical95Ppm = analysis.statistical.available
        ? analysis.statistical.ppm : 0.0;
    segment.qualifiedForStability = analysis.statistical.available
        && analysis.prepared.observationSpanSeconds
            >= kMinimumTemporalSegmentSpanSeconds
        && analysis.effectiveObservations
            >= kMinimumTemporalSegmentEffectiveObservations;
    return segment;
}

AudioClockCalibrationEstimator::TemporalStability
AudioClockCalibrationEstimator::calculateTemporalStability(
    const RegressionAnalysis& fullAnalysis) const
{
    TemporalStability result;
    if (!fullAnalysis.available
        || !fullAnalysis.statistical.available
        || fullAnalysis.prepared.observationSpanSeconds <= 0.0)
    {
        return result;
    }

    const double span = fullAnalysis.prepared.observationSpanSeconds;
    const double half = 0.5 * span;
    result.segments.append(calculateTemporalSegment(
        QStringLiteral("First half"), 0.0, half, false));
    result.segments.append(calculateTemporalSegment(
        QStringLiteral("Second half"), half, span, true));

    for (int block = 0; block < 4; ++block) {
        const double start = span * static_cast<double>(block) / 4.0;
        const double end = span * static_cast<double>(block + 1) / 4.0;
        result.segments.append(calculateTemporalSegment(
            QStringLiteral("Quarter %1").arg(block + 1),
            start,
            end,
            block == 3));
    }

    const auto& firstHalf = result.segments.at(0);
    const auto& secondHalf = result.segments.at(1);
    if (!firstHalf.qualifiedForStability
        || !secondHalf.qualifiedForStability)
    {
        return result;
    }

    QVector<double> qualifiedIntervals;
    double evidencePpm = 0.0;
    const double halfSeparation = std::abs(
        firstHalf.errorPpm - secondHalf.errorPpm);
    evidencePpm = std::max(
        evidencePpm,
        0.5 * std::max(
            0.0,
            halfSeparation
                - firstHalf.statistical95Ppm
                - secondHalf.statistical95Ppm));
    qualifiedIntervals.append(firstHalf.statistical95Ppm);
    qualifiedIntervals.append(secondHalf.statistical95Ppm);
    result.firstHalfErrorPpm = firstHalf.errorPpm;
    result.secondHalfErrorPpm = secondHalf.errorPpm;

    QVector<AudioCalibrationTemporalSegmentStatistics> qualifiedBlocks;
    for (int index = 2; index < result.segments.size(); ++index) {
        const auto& block = result.segments.at(index);
        if (!block.qualifiedForStability)
            continue;
        qualifiedBlocks.append(block);
        qualifiedIntervals.append(block.statistical95Ppm);

        // The segment/full comparison catches gradual warm-up and drift; the
        // confidence terms remove differences that the shorter segment cannot
        // resolve independently from ordinary regression scatter.
        const double separation = std::abs(
            block.errorPpm - fullAnalysis.errorPpm);
        evidencePpm = std::max(
            evidencePpm,
            std::max(0.0,
                     separation
                         - block.statistical95Ppm
                         - fullAnalysis.statistical.ppm));
    }
    result.qualifiedBlockCount = qualifiedBlocks.size();
    if (qualifiedBlocks.size() < kMinimumQualifiedTemporalBlocks)
        return result;

    for (int index = 1; index < qualifiedBlocks.size(); ++index) {
        const auto& previous = qualifiedBlocks.at(index - 1);
        const auto& current = qualifiedBlocks.at(index);
        const double separation = std::abs(
            current.errorPpm - previous.errorPpm);
        evidencePpm = std::max(
            evidencePpm,
            0.5 * std::max(
                0.0,
                separation
                    - current.statistical95Ppm
                    - previous.statistical95Ppm));
    }

    // A stability claim cannot be more precise than the segment regressions
    // used to test it. The 75th percentile is conservative without allowing one
    // unusually noisy block to dominate an otherwise well-resolved run.
    const double resolutionPpm = percentile(qualifiedIntervals, 0.75);
    const double allowancePpm = std::max(evidencePpm, resolutionPpm);
    if (!finiteNonNegative(allowancePpm))
        return result;

    result.available = true;
    result.allowancePpm = allowancePpm;
    result.resolutionPpm = resolutionPpm;
    return result;
}

AudioClockCalibrationEstimator::EndpointAgreement
AudioClockCalibrationEstimator::calculateEndpointAgreement(
    const RegressionAnalysis& fullAnalysis,
    const QVector<int>& sourceIndices) const
{
    EndpointAgreement result;
    if (!fullAnalysis.available || sourceIndices.isEmpty())
        return result;

    QSet<QString> providerSet;
    for (int sourceIndex : sourceIndices) {
        if (sourceIndex >= 0 && sourceIndex < mObservations.size())
            providerSet.insert(mObservations.at(sourceIndex).providerIdentity);
    }
    auto providers = providerSet.values();
    std::sort(providers.begin(), providers.end());
    result.observedProviderCount = providers.size();

    QVector<long double> providerLeverages;
    long double totalProviderLeverage = 0.0L;
    for (const QString& provider : providers) {
        const QVector<int> indices = indicesForProvider(
            provider, sourceIndices);
        RegressionAnalysis analysis;
        AudioCalibrationReferenceStatistics reference;
        reference.providerIdentity = provider;
        reference.acceptedObservations = indices.size();

        QSet<QString> endpoints;
        QVector<double> providerRoundTrips;
        double firstChronologicalOffset =
            std::numeric_limits<double>::infinity();
        double lastChronologicalOffset =
            -std::numeric_limits<double>::infinity();
        const double fullFrameOrigin =
            mObservations.at(sourceIndices.constFirst()).framePosition;
        for (int sourceIndex : indices) {
            const Observation& observation = mObservations.at(sourceIndex);
            endpoints.insert(observation.endpointIdentity);
            providerRoundTrips.append(observation.roundTripMilliseconds);
            const double chronologicalOffset =
                (observation.framePosition - fullFrameOrigin)
                / static_cast<double>(mNominalSampleRate);
            firstChronologicalOffset = std::min(
                firstChronologicalOffset, chronologicalOffset);
            lastChronologicalOffset = std::max(
                lastChronologicalOffset, chronologicalOffset);
        }
        const double fullSpan = fullAnalysis.prepared.observationSpanSeconds;
        reference.coversEarlyAndLate = !indices.isEmpty()
            && fullSpan > 0.0
            && firstChronologicalOffset
                <= kProviderEarlyCoverageFraction * fullSpan
            && lastChronologicalOffset
                >= kProviderLateCoverageFraction * fullSpan;
        reference.endpointIdentities = endpoints.values();
        std::sort(reference.endpointIdentities.begin(),
                  reference.endpointIdentities.end());
        reference.endpointReplacementCount = 0;
        for (int sourceIndex : indices) {
            reference.endpointReplacementCount = std::max(
                reference.endpointReplacementCount,
                mObservations.at(sourceIndex).endpointReplacementCount);
        }
        reference.representativeLowDelayRoundTripMilliseconds =
            percentile(providerRoundTrips, 0.10);

        long double providerLeverage = 0.0L;
        if (analyzeIndices(indices, &analysis)) {
            reference.effectiveObservations =
                analysis.effectiveObservations;
            reference.observationSpanSeconds =
                analysis.prepared.observationSpanSeconds;
            reference.measuredSampleRate = analysis.measuredSampleRate;
            reference.errorPpm = analysis.errorPpm;
            reference.haveStatistical95Interval =
                analysis.statistical.available;
            reference.statistical95Ppm = analysis.statistical.available
                ? analysis.statistical.ppm : 0.0;
            const NetworkAllowance network = calculateNetworkAllowance(
                analysis.prepared, analysis.fit);
            reference.networkAllowancePpm = network.available
                ? network.ppm : 0.0;
            reference.qualifiedForNetworkAllowance = network.available;
            providerLeverage = analysis.fit.centeredXX;

            const double requiredSpan = std::max(
                kMinimumProviderAbsoluteSpanSeconds,
                kMinimumProviderSpanFraction
                    * fullAnalysis.prepared.observationSpanSeconds);
            reference.qualifiedForAgreement =
                reference.acceptedObservations
                    >= kMinimumProviderObservationCount
                && reference.effectiveObservations
                    >= kMinimumProviderEffectiveObservations
                && reference.observationSpanSeconds >= requiredSpan
                && reference.coversEarlyAndLate
                && reference.haveStatistical95Interval;
        }

        result.endpointReplacementCount += reference.endpointReplacementCount;
        result.references.append(reference);
        providerLeverages.append(providerLeverage);
        totalProviderLeverage += providerLeverage;
    }

    for (int index = 0; index < result.references.size(); ++index) {
        if (totalProviderLeverage > 0.0L) {
            result.references[index].slopeLeverageFraction =
                static_cast<double>(providerLeverages.at(index)
                                    / totalProviderLeverage);
        }
    }

    QVector<const AudioCalibrationReferenceStatistics*> qualified;
    for (const auto& reference : result.references) {
        if (reference.qualifiedForAgreement)
            qualified.append(&reference);
    }
    result.qualifiedProviderCount = qualified.size();
    if (qualified.size() < 2)
        return result;

    double evidencePpm = 0.0;
    double resolutionPpm = 0.0;
    for (const auto *reference : qualified)
        resolutionPpm = std::max(
            resolutionPpm, reference->statistical95Ppm);

    for (int first = 0; first < qualified.size(); ++first) {
        for (int second = first + 1; second < qualified.size(); ++second) {
            const double separation = std::abs(
                qualified.at(first)->errorPpm
                - qualified.at(second)->errorPpm);
            const double excess = std::max(
                0.0,
                separation
                    - qualified.at(first)->statistical95Ppm
                    - qualified.at(second)->statistical95Ppm);
            evidencePpm = std::max(evidencePpm, 0.5 * excess);
        }
    }

    result.available = true;
    result.allowancePpm = evidencePpm;
    result.resolutionPpm = resolutionPpm;
    return result;
}

void AudioClockCalibrationEstimator::applyEstimate(
    AudioClockCalibrationStatistics *statistics,
    int nominalSampleRate,
    const RegressionAnalysis& analysis)
{
    if (!statistics || nominalSampleRate <= 0 || !analysis.available)
        return;

    statistics->measuredSampleRate = analysis.measuredSampleRate;
    statistics->errorPpm = analysis.errorPpm;
    statistics->secondsPerDay =
        AudioCalibrationUnits::ppmToSecondsPerDay(statistics->errorPpm);
    statistics->observationSpanSeconds =
        analysis.prepared.observationSpanSeconds;
    statistics->effectiveObservations = analysis.effectiveObservations;
}

void AudioClockCalibrationEstimator::applyUncertaintyAndAssessment(
    AudioClockCalibrationStatistics *statistics,
    const StatisticalInterval& statistical,
    const NetworkAllowance& network,
    const TemporalStability& temporal,
    const EndpointAgreement& agreement)
{
    if (!statistics)
        return;

    statistics->haveStatistical95Interval = statistical.available;
    if (statistical.available) {
        statistics->statistical95Ppm = statistical.ppm;
        statistics->statistical95SecondsPerDay =
            AudioCalibrationUnits::ppmToSecondsPerDay(statistical.ppm);
        statistics->statisticalDegreesOfFreedom =
            statistical.degreesOfFreedom;
    }

    statistics->networkUncertaintyFloorPpm =
        network.available ? network.ppm : 0.0;
    statistics->representativeBestEndpointRoundTripMilliseconds =
        network.available
            ? network.representativeLowDelayRoundTripMilliseconds
            : 0.0;
    statistics->qualifiedNetworkEndpointCount =
        network.qualifiedEndpointCount;

    // Temporal and provider-specific fits are retained for troubleshooting and
    // history exports. They are not authoritative grade components because
    // Qt application-delivery timing is not a hardware capture timestamp on
    // every backend, and all providers share the same audio timeline.
    statistics->haveTemporalStability = temporal.available;
    statistics->temporalStabilityPpm =
        temporal.available ? temporal.allowancePpm : 0.0;
    statistics->temporalStabilitySecondsPerDay =
        temporal.available
            ? AudioCalibrationUnits::ppmToSecondsPerDay(
                  temporal.allowancePpm)
            : 0.0;
    statistics->temporalStabilityResolutionPpm =
        temporal.available ? temporal.resolutionPpm : 0.0;
    statistics->firstHalfErrorPpm = temporal.firstHalfErrorPpm;
    statistics->secondHalfErrorPpm = temporal.secondHalfErrorPpm;
    statistics->qualifiedTemporalBlockCount =
        temporal.qualifiedBlockCount;
    statistics->temporalSegments = temporal.segments;

    statistics->haveEndpointAgreement = agreement.available;
    statistics->endpointAgreementPpm =
        agreement.available ? agreement.allowancePpm : 0.0;
    statistics->endpointAgreementSecondsPerDay =
        agreement.available
            ? AudioCalibrationUnits::ppmToSecondsPerDay(
                  agreement.allowancePpm)
            : 0.0;
    statistics->endpointAgreementResolutionPpm =
        agreement.available ? agreement.resolutionPpm : 0.0;
    statistics->observedIndependentProviders =
        agreement.observedProviderCount;
    statistics->qualifiedIndependentProviders =
        agreement.qualifiedProviderCount;
    statistics->referenceStatistics = agreement.references;
    statistics->endpointReplacementCount =
        agreement.endpointReplacementCount;

    // A mature estimate requires both independent sources of authoritative
    // uncertainty. Diagnostics above remain visible while either component is
    // still collecting enough accepted evidence.
    if (!statistical.available || !network.available) {
        clearUncertaintyResults(statistics);
        return;
    }

    statistics->uncertaintyPpm = std::max(statistical.ppm, network.ppm);
    statistics->haveUncertainty = finiteNonNegative(
        statistics->uncertaintyPpm);
    if (!statistics->haveUncertainty) {
        clearUncertaintyResults(statistics);
        return;
    }
    statistics->uncertaintySecondsPerDay =
        AudioCalibrationUnits::ppmToSecondsPerDay(
            statistics->uncertaintyPpm);

    AudioCalibrationPolicy::AssessmentInput assessmentInput;
    assessmentInput.audioContinuityValid =
        statistics->audioContinuityValid;
    assessmentInput.haveUncertainty = true;
    assessmentInput.uncertaintyPpm = statistics->uncertaintyPpm;
    assessmentInput.observationSpanSeconds =
        statistics->observationSpanSeconds;
    assessmentInput.acceptedObservations =
        statistics->acceptedObservations;
    assessmentInput.effectiveObservations =
        statistics->effectiveObservations;
    assessmentInput.rejectedObservations =
        statistics->rejectedObservations;
    assessmentInput.medianRoundTripMilliseconds =
        statistics->medianRoundTripMilliseconds;
    assessmentInput.statistical95Ppm = statistical.ppm;
    assessmentInput.networkFloorPpm = network.ppm;
    assessmentInput.qualifiedIndependentProviders =
        agreement.qualifiedProviderCount;

    const AudioCalibrationPolicy::Assessment assessment =
        AudioCalibrationPolicy::assess(assessmentInput);
    statistics->instantaneousQualityScore = assessment.score;
    statistics->qualityScore = assessment.score;
    statistics->instantaneousQualityGrade = assessment.grade;
    statistics->qualityGrade = assessment.grade;
    statistics->nextQualityGrade = assessment.nextGrade;
    statistics->limitingFactor = assessment.limitingFactor;
    applyNextGradeProjection(statistics);
}

void AudioClockCalibrationEstimator::applyNextGradeProjection(
    AudioClockCalibrationStatistics *statistics)
{
    if (!statistics || !statistics->haveUncertainty
        || statistics->nextQualityGrade
            == AudioCalibrationGrade::Unavailable)
    {
        return;
    }

    const AudioCalibrationPolicy::Requirements requirements =
        AudioCalibrationPolicy::requirementsForGrade(
            statistics->nextQualityGrade);
    statistics->nextGradeTargetPpm = requirements.maximumUncertaintyPpm;
    statistics->nextGradeRateErrorSecondsPerDay =
        AudioCalibrationUnits::ppmToSecondsPerDay(
            requirements.maximumUncertaintyPpm);

    // The path allowance and observation count have useful approximately
    // inverse-with-time projections. A statistical interval that is still too
    // large, or missing independent-provider coverage for Reference, has no
    // honest deterministic ETA and is therefore left unprojected.
    if (!statistics->haveStatistical95Interval
        || !AudioCalibrationPolicy::uncertaintyMeets(
            statistics->statistical95Ppm, requirements)
        || statistics->qualifiedIndependentProviders
            < requirements.minimumIndependentProviders)
    {
        return;
    }

    double projectedSpanSeconds =
        requirements.minimumObservationSpanSeconds;
    if (statistics->networkUncertaintyFloorPpm > 0.0
        && statistics->observationSpanSeconds > 0.0
        && requirements.maximumUncertaintyPpm > 0.0)
    {
        double networkRequiredSpanSeconds =
            statistics->observationSpanSeconds
            * statistics->networkUncertaintyFloorPpm
            / requirements.maximumUncertaintyPpm;
        if (requirements.strictUncertaintyMaximum) {
            networkRequiredSpanSeconds = std::nextafter(
                networkRequiredSpanSeconds,
                std::numeric_limits<double>::infinity());
        }
        projectedSpanSeconds = std::max(
            projectedSpanSeconds, networkRequiredSpanSeconds);
    }

    if (statistics->effectiveObservations > 0.0
        && statistics->observationSpanSeconds > 0.0)
    {
        const double observationRequiredSpanSeconds =
            statistics->observationSpanSeconds
            * requirements.minimumEffectiveObservations
            / statistics->effectiveObservations;
        projectedSpanSeconds = std::max(
            projectedSpanSeconds, observationRequiredSpanSeconds);
    }

    if (!std::isfinite(projectedSpanSeconds)
        || projectedSpanSeconds < 0.0)
    {
        return;
    }

    statistics->haveNextGradeProjection = true;
    const double elapsedBeforeObservationSpan = std::max(
        0.0,
        static_cast<double>(statistics->elapsedSeconds)
            - statistics->observationSpanSeconds);
    statistics->projectedNextGradeElapsedSeconds =
        static_cast<qint64>(std::ceil(
            elapsedBeforeObservationSpan + projectedSpanSeconds));
}

void AudioClockCalibrationEstimator::clearUncertaintyResults(
    AudioClockCalibrationStatistics *statistics)
{
    if (!statistics)
        return;

    statistics->haveUncertainty = false;
    statistics->uncertaintyPpm = 0.0;
    statistics->uncertaintySecondsPerDay = 0.0;
    statistics->instantaneousQualityScore = -1;
    statistics->qualityScore = -1;
    statistics->instantaneousQualityGrade =
        AudioCalibrationGrade::Unavailable;
    statistics->qualityGrade = AudioCalibrationGrade::Unavailable;
    statistics->nextQualityGrade = AudioCalibrationGrade::Unavailable;
    statistics->confirmationCandidateGrade =
        AudioCalibrationGrade::Unavailable;
    statistics->limitingFactor = AudioCalibrationLimitingFactor::None;
    statistics->gradeConfirmationInProgress = false;
    statistics->gradeConfirmationRequiredObservations = 0;
    statistics->gradeConfirmationCompletedObservations = 0;
    statistics->gradeConfirmationRemainingObservations = 0;
    statistics->haveNextGradeProjection = false;
    statistics->projectedNextGradeElapsedSeconds = 0;
    statistics->nextGradeTargetPpm = 0.0;
    statistics->nextGradeRateErrorSecondsPerDay = 0.0;
}

AudioClockCalibrationStatistics AudioClockCalibrationEstimator::calculate(
    bool running,
    bool audioContinuityValid,
    qint64 elapsedSeconds,
    int rejectedObservations,
    int audioDiscontinuities,
    double lastRoundTripMilliseconds) const
{
    AudioClockCalibrationStatistics statistics = initializeStatistics(
        running,
        audioContinuityValid,
        elapsedSeconds,
        rejectedObservations,
        audioDiscontinuities,
        lastRoundTripMilliseconds);

    if (mObservations.size() < 2 || mNominalSampleRate <= 0) {
        applyWarmStartEstimate(&statistics);
        return statistics;
    }

    const QVector<int> observationIndices = allObservationIndices();
    RegressionAnalysis analysis;
    if (!analyzeIndices(observationIndices, &analysis)) {
        applyWarmStartEstimate(&statistics);
        return statistics;
    }

    applyEstimate(&statistics, mNominalSampleRate, analysis);
    const NetworkAllowance network = calculateNetworkAllowance(
        analysis.prepared, analysis.fit);
    const TemporalStability temporal = calculateTemporalStability(analysis);
    const EndpointAgreement agreement = calculateEndpointAgreement(
        analysis, observationIndices);
    applyUncertaintyAndAssessment(
        &statistics,
        analysis.statistical,
        network,
        temporal,
        agreement);
    statistics.haveEstimate = true;
    return statistics;
}

double AudioClockCalibrationEstimator::median(QVector<double> values)
{
    if (values.isEmpty())
        return 0.0;
    std::sort(values.begin(), values.end());
    const int middle = values.size() / 2;
    if ((values.size() & 1) != 0)
        return values.at(middle);
    return 0.5 * (values.at(middle - 1) + values.at(middle));
}

double AudioClockCalibrationEstimator::percentile(
    QVector<double> values, double fraction)
{
    if (values.isEmpty())
        return 0.0;
    std::sort(values.begin(), values.end());
    fraction = std::clamp(fraction, 0.0, 1.0);
    const double position = fraction * static_cast<double>(values.size() - 1);
    const int lower = static_cast<int>(std::floor(position));
    const int upper = static_cast<int>(std::ceil(position));
    if (lower == upper)
        return values.at(lower);
    const double weight = position - static_cast<double>(lower);
    return values.at(lower) * (1.0 - weight) + values.at(upper) * weight;
}

double AudioClockCalibrationEstimator::weightedMedian(
    const QVector<double>& values,
    const QVector<long double>& weights)
{
    if (values.isEmpty() || values.size() != weights.size())
        return 0.0;

    QVector<std::pair<double, long double>> pairs;
    pairs.reserve(values.size());
    long double totalWeight = 0.0L;
    for (int index = 0; index < values.size(); ++index) {
        if (!std::isfinite(values.at(index)) || weights.at(index) <= 0.0L)
            continue;
        pairs.append({values.at(index), weights.at(index)});
        totalWeight += weights.at(index);
    }
    if (pairs.isEmpty() || totalWeight <= 0.0L)
        return 0.0;

    std::sort(pairs.begin(), pairs.end(),
              [](const auto& first, const auto& second) {
                  return first.first < second.first;
              });
    const long double midpoint = 0.5L * totalWeight;
    long double cumulative = 0.0L;
    for (const auto& pair : pairs) {
        cumulative += pair.second;
        if (cumulative >= midpoint)
            return pair.first;
    }
    return pairs.constLast().first;
}

long double AudioClockCalibrationEstimator::twoSided95StudentTCritical(
    int degreesOfFreedom)
{
    static constexpr long double criticalValues[] = {
        0.0L,
        12.7062047364L, 4.3026527297L, 3.1824463053L, 2.7764451052L,
        2.5705818356L, 2.4469118488L, 2.3646242510L, 2.3060041352L,
        2.2621571629L, 2.2281388519L, 2.2009851601L, 2.1788128297L,
        2.1603686565L, 2.1447866879L, 2.1314495456L, 2.1199052992L,
        2.1098155778L, 2.1009220402L, 2.0930240544L, 2.0859634473L,
        2.0796138447L, 2.0738730679L, 2.0686576104L, 2.0638985616L,
        2.0595385528L, 2.0555294386L, 2.0518305165L, 2.0484071418L,
        2.0452296421L, 2.0422724563L
    };

    if (degreesOfFreedom <= 0)
        return std::numeric_limits<long double>::infinity();
    if (degreesOfFreedom <= 30)
        return criticalValues[degreesOfFreedom];

    constexpr long double z = 1.9599639845400542355L;
    const long double v = static_cast<long double>(degreesOfFreedom);
    const long double z2 = z * z;
    const long double z3 = z2 * z;
    const long double z5 = z3 * z2;
    const long double z7 = z5 * z2;
    return z
        + (z3 + z) / (4.0L * v)
        + (5.0L * z5 + 16.0L * z3 + 3.0L * z)
            / (96.0L * v * v)
        + (3.0L * z7 + 19.0L * z5 + 17.0L * z3 - 15.0L * z)
            / (384.0L * v * v * v);
}
