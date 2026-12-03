#include "AudioCalibrationComparison.h"
#include "AudioCalibrationGradeTracker.h"
#include "AudioCalibrationPolicy.h"
#include "AudioCalibrationRecordValidation.h"
#include "AudioCalibrationSerialization.h"
#include "AudioCalibrationUnits.h"
#include "AudioCapturePointQueue.h"
#include "AudioClockCalibrationEstimator.h"
#include "AudioFrameTimeline.h"
#include "SntpProviderConfiguration.h"
#include "SntpProviderIdentity.h"

#ifndef CHRONOPULSE_CORE_STUB_TEST
#include "RecordingCalibrationSidecar.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#endif

#include <QString>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
constexpr int kNominalRate = 48'000;

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

void requireNear(double actual,
                 double expected,
                 double tolerance,
                 const char *message)
{
    if (!std::isfinite(actual)
        || std::abs(actual - expected) > tolerance)
    {
        std::cerr << message << ": expected " << expected
                  << " ± " << tolerance << ", got " << actual << '\n';
        throw std::runtime_error(message);
    }
}

AudioClockCalibrationStatistics calculate(
    const AudioClockCalibrationEstimator& estimator,
    qint64 elapsedSeconds,
    int rejectedObservations = 0)
{
    return estimator.calculate(true,
                               true,
                               elapsedSeconds,
                               rejectedObservations,
                               0,
                               5.0);
}


void testAudioCapturePointQueueIsBoundedAndOrdered()
{
    auto queue = std::make_unique<AudioCapturePointQueue>();
    queue->reset();

    require(queue->push({100, 10}),
            "audio callback queue rejected its first point");
    require(queue->push({200, 20}),
            "audio callback queue rejected its second point");

    AudioCapturePointQueue::Point point;
    require(queue->pop(&point),
            "audio callback queue did not return its first point");
    require(point.steadyNanoseconds == 100 && point.totalFrames == 10,
            "audio callback queue changed FIFO ordering");
    require(queue->pop(&point),
            "audio callback queue did not return its second point");
    require(point.steadyNanoseconds == 200 && point.totalFrames == 20,
            "audio callback queue changed the second point");
    require(!queue->pop(&point),
            "audio callback queue reported data after becoming empty");

    queue->reset();
    for (std::size_t index = 0;
         index < AudioCapturePointQueue::Capacity - 1;
         ++index)
    {
        require(queue->push({
                    static_cast<std::int64_t>(index + 1),
                    static_cast<std::uint64_t>(index + 1)}),
                "audio callback queue filled before its documented capacity");
    }
    require(!queue->push({999'999, 999'999}),
            "audio callback queue did not reject an over-capacity point");
    require(queue->overflowed(),
            "audio callback queue did not retain its overflow diagnostic");
}

void testResolvedEndpointChangesHaveIndependentIntercepts()
{
    AudioClockCalibrationEstimator estimator;
    constexpr double trueRate = 47'999.82;
    estimator.reset(kNominalRate);

    // Both identities deliberately share one hostname. Only the resolved IP
    // distinguishes their 200 ms path/clock offsets. A hostname-only intercept
    // would bias the slope as DNS rotates between the two endpoints.
    const QString endpoints[] = {
        QStringLiteral("pool.ntp.org|192.0.2.10"),
        QStringLiteral("pool.ntp.org|192.0.2.20")
    };
    const double offsets[] = {0.100, -0.100};

    int observationIndex = 0;
    for (int seconds = 0; seconds <= 4 * 3600; seconds += 30) {
        const int endpoint = (observationIndex / 4) % 2;
        const auto result = estimator.appendObservation(
            static_cast<long double>(seconds + offsets[endpoint]),
            trueRate * seconds,
            5.0 + endpoint,
            endpoints[endpoint]);
        require(result.status
                    == AudioClockCalibrationEstimator::AppendStatus::Accepted,
                "endpoint-change observation was rejected");
        ++observationIndex;
    }

    const auto stats = calculate(estimator, 4 * 3600);
    require(stats.haveEstimate, "endpoint-change estimate missing");
    requireNear(stats.measuredSampleRate,
                trueRate,
                0.0001,
                "resolved endpoint intercepts did not protect the slope");
}

void testNetworkOutliersAreRejectedOrRobustlyDownWeighted()
{
    AudioClockCalibrationEstimator estimator;
    constexpr double trueRate = 48'000.12;
    estimator.reset(kNominalRate);

    int rejected = 0;
    for (int i = 0; i <= 120; ++i) {
        const double localSeconds = i * 30.0;
        double referenceSeconds = localSeconds;
        double roundTripMilliseconds = 8.0;

        // Five seconds is far beyond credible clock error and must be rejected,
        // not reported as an audio discontinuity that cancels the session.
        if (i == 50)
            referenceSeconds += 5.0;

        // A smaller 100 ms asymmetry remains inside the interval gate. Its high
        // RTT and Huber residual should greatly reduce its regression influence.
        if (i == 70) {
            referenceSeconds += 0.100;
            roundTripMilliseconds = 200.0;
        }

        const auto result = estimator.appendObservation(
            static_cast<long double>(referenceSeconds),
            trueRate * localSeconds,
            roundTripMilliseconds,
            QStringLiteral("time.example|192.0.2.30"));
        if (i == 50) {
            require(result.status
                        == AudioClockCalibrationEstimator::AppendStatus::Rejected,
                    "catastrophic network-time outlier was not rejected");
            ++rejected;
        } else {
            require(result.status
                        == AudioClockCalibrationEstimator::AppendStatus::Accepted,
                    "valid or robustly-weightable observation was rejected");
        }
    }

    const auto stats = calculate(estimator, 3600, rejected);
    requireNear(stats.measuredSampleRate,
                trueRate,
                0.001,
                "network outliers biased the calibrated sample rate");
    require(stats.acceptedObservations == 120,
            "unexpected accepted count after outlier rejection");
}

void testBurstyAudioDeliveryUsesBracketedInterpolation()
{
    AudioFrameTimeline timeline;
    constexpr qint64 history = 65'000'000'000LL;

    require(timeline.append(0, 0.0, history),
            "failed to append initial frame point");
    require(timeline.append(40'000'000LL, 1'920.0, history),
            "failed to append first bursty frame point");

    double framePosition = 0.0;
    require(timeline.framePositionAt(65'000'000LL, &framePosition)
                == AudioFrameTimeline::LookupStatus::AwaitingFuturePoint,
            "timeline extrapolated instead of waiting for a future point");

    // The next callback arrives 85 ms later but the cumulative frame count is
    // still exact. Bracketed interpolation must recover the 65 ms midpoint.
    require(timeline.append(125'000'000LL, 6'000.0, history),
            "failed to append second bursty frame point");
    require(timeline.framePositionAt(65'000'000LL, &framePosition)
                == AudioFrameTimeline::LookupStatus::Interpolated,
            "bracketed midpoint was not interpolated");
    requireNear(framePosition,
                3'120.0,
                1.0e-9,
                "bursty timeline interpolation produced the wrong frame count");
}

void testEffectiveObservationCountControlsDegreesOfFreedom()
{
    AudioClockCalibrationEstimator estimator;
    estimator.reset(kNominalRate);

    // Twenty low-delay observations carry nearly all the information. Twenty
    // 500 ms observations remain accepted but receive negligible delay weight.
    for (int i = 0; i < 40; ++i) {
        const double seconds = i * 60.0;
        const double roundTripMilliseconds = (i % 2 == 0) ? 5.0 : 500.0;
        const auto result = estimator.appendObservation(
            static_cast<long double>(seconds),
            kNominalRate * seconds,
            roundTripMilliseconds,
            QStringLiteral("time.example|192.0.2.40"));
        require(result.status
                    == AudioClockCalibrationEstimator::AppendStatus::Accepted,
                "effective-count test observation was rejected");
    }

    const auto stats = calculate(estimator, 40 * 60);
    require(stats.acceptedObservations == 40,
            "raw accepted observation count changed");
    require(stats.effectiveObservations > 19.0
                && stats.effectiveObservations < 21.0,
            "Kish effective sample size did not reflect heavy down-weighting");
    require(stats.statisticalDegreesOfFreedom == 18,
            "degrees of freedom did not use effective observation count");
}

void testSharedUnitsAndCompatibilityBands()
{
    requireNear(AudioCalibrationUnits::ppmToSecondsPerDay(1.0),
                0.0864,
                1.0e-15,
                "ppm-to-seconds/day conversion changed");
    requireNear(AudioCalibrationUnits::sampleRateErrorPpm(48'000.12, 48'000.0),
                2.5,
                1.0e-9,
                "sample-rate ppm conversion changed");

    const auto precisionRequirements =
        AudioCalibrationPolicy::requirementsForGrade(
            AudioCalibrationGrade::Precision);
    require(!AudioCalibrationPolicy::uncertaintyMeets(
                -0.1, precisionRequirements),
            "negative uncertainty unexpectedly met a grade");
    require(!AudioCalibrationPolicy::uncertaintyMeets(
                std::numeric_limits<double>::quiet_NaN(),
                precisionRequirements),
            "NaN uncertainty unexpectedly met a grade");

    struct GradeCase
    {
        AudioCalibrationGrade grade;
        int minimumScore;
        int maximumScore;
    };
    const GradeCase cases[] = {
        {AudioCalibrationGrade::Collecting, 0, 59},
        {AudioCalibrationGrade::Operational, 60, 79},
        {AudioCalibrationGrade::Precision, 80, 94},
        {AudioCalibrationGrade::Reference, 95, 100}
    };
    for (const GradeCase& gradeCase : cases) {
        const int low = AudioCalibrationSerialization::normalizeCompatibilityScore(
            gradeCase.grade, -100);
        const int high = AudioCalibrationSerialization::normalizeCompatibilityScore(
            gradeCase.grade, 500);
        require(low == gradeCase.minimumScore,
                "compatibility score did not clamp to grade minimum");
        require(high == gradeCase.maximumScore,
                "compatibility score did not clamp to grade maximum");
        require(AudioCalibrationSerialization::compatibilityScoreMatchesGrade(
                    gradeCase.grade, low)
                    && AudioCalibrationSerialization::compatibilityScoreMatchesGrade(
                        gradeCase.grade, high),
                "normalized compatibility score contradicted its grade");
    }

    require(AudioCalibrationSerialization::gradeForCompatibilityScore(59)
                == AudioCalibrationGrade::Collecting,
            "score 59 did not remain Collecting");
    require(AudioCalibrationSerialization::gradeForCompatibilityScore(60)
                == AudioCalibrationGrade::Operational,
            "score 60 did not map to Operational");
    require(AudioCalibrationSerialization::gradeForCompatibilityScore(80)
                == AudioCalibrationGrade::Precision,
            "score 80 did not map to Precision");
    require(AudioCalibrationSerialization::gradeForCompatibilityScore(95)
                == AudioCalibrationGrade::Reference,
            "score 95 did not map to Reference");
}

void testExplicitGradeBoundaries()
{
    const auto assess = [](double uncertaintyPpm,
                           double spanSeconds,
                           double effectiveObservations) {
        AudioCalibrationPolicy::AssessmentInput input;
        input.audioContinuityValid = true;
        input.haveUncertainty = true;
        input.uncertaintyPpm = uncertaintyPpm;
        input.observationSpanSeconds = spanSeconds;
        input.acceptedObservations = static_cast<int>(
            std::ceil(effectiveObservations));
        input.effectiveObservations = effectiveObservations;
        input.rejectedObservations = 0;
        input.medianRoundTripMilliseconds = 42.0;
        input.statistical95Ppm = 0.01;
        input.networkFloorPpm = uncertaintyPpm;
        input.qualifiedIndependentProviders = 2;
        return AudioCalibrationPolicy::assess(input);
    };

    const auto operational = assess(2.500, 2.0 * 3600.0, 30.0);
    require(operational.grade == AudioCalibrationGrade::Operational,
            "2.500 ppm boundary did not produce Operational grade");
    require(operational.score >= 60 && operational.score < 80,
            "Operational score did not stay in its compatibility range");

    const auto precision = assess(1.000, 4.0 * 3600.0, 60.0);
    require(precision.grade == AudioCalibrationGrade::Precision,
            "1.000 ppm boundary did not produce Precision grade");
    require(precision.score >= 80 && precision.score < 95,
            "Precision score did not stay in its compatibility range");

    const auto exactHalf = assess(0.500, 8.0 * 3600.0, 120.0);
    require(exactHalf.grade == AudioCalibrationGrade::Precision,
            "exactly 0.500 ppm must remain Precision");

    const auto reference = assess(0.499, 8.0 * 3600.0, 120.0);
    require(reference.grade == AudioCalibrationGrade::Reference,
            "sub-0.500 ppm boundary did not produce Reference grade");
    require(reference.score >= 95,
            "Reference score did not stay in its compatibility range");

    const auto referenceTooShort = assess(0.499, 8.0 * 3600.0 - 1.0, 120.0);
    require(referenceTooShort.grade == AudioCalibrationGrade::Precision,
            "Reference was granted before the eight-hour minimum");
    require(referenceTooShort.limitingFactor
                == AudioCalibrationLimitingFactor::ObservationSpan,
            "short Reference candidate did not report observation span");

    const auto referenceTooSparse = assess(0.499, 8.0 * 3600.0, 119.999);
    require(referenceTooSparse.grade == AudioCalibrationGrade::Precision,
            "Reference was granted below 120 effective observations");
    require(referenceTooSparse.limitingFactor
                == AudioCalibrationLimitingFactor::EffectiveObservations,
            "sparse Reference candidate did not report effective observations");

    const auto precisionTooShort = assess(1.000, 4.0 * 3600.0 - 1.0, 60.0);
    require(precisionTooShort.grade == AudioCalibrationGrade::Operational,
            "Precision was granted before the four-hour minimum");

    const auto operationalTooShort = assess(2.500, 2.0 * 3600.0 - 1.0, 30.0);
    require(operationalTooShort.grade == AudioCalibrationGrade::Collecting,
            "Operational was granted before the two-hour minimum");

    AudioCalibrationPolicy::AssessmentInput interruptedInput;
    interruptedInput.audioContinuityValid = false;
    interruptedInput.haveUncertainty = true;
    interruptedInput.uncertaintyPpm = 0.1;
    interruptedInput.observationSpanSeconds = 24.0 * 3600.0;
    interruptedInput.acceptedObservations = 500;
    interruptedInput.effectiveObservations = 500.0;
    interruptedInput.medianRoundTripMilliseconds = 5.0;
    interruptedInput.statistical95Ppm = 0.01;
    interruptedInput.networkFloorPpm = 0.1;
    interruptedInput.qualifiedIndependentProviders = 2;
    const auto interrupted = AudioCalibrationPolicy::assess(interruptedInput);
    require(interrupted.grade == AudioCalibrationGrade::Unavailable,
            "interrupted audio was assigned a calibration grade");
    require(interrupted.limitingFactor
                == AudioCalibrationLimitingFactor::AudioContinuity,
            "interrupted audio did not report continuity as limiting");

    require(AudioCalibrationSerialization::compatibilityScoreMatchesGrade(
                operational.grade, operational.score),
            "Operational compatibility score disagrees with its grade");
    require(AudioCalibrationSerialization::compatibilityScoreMatchesGrade(
                precision.grade, precision.score),
            "Precision compatibility score disagrees with its grade");
    require(AudioCalibrationSerialization::compatibilityScoreMatchesGrade(
                reference.grade, reference.score),
            "Reference compatibility score disagrees with its grade");

    AudioCalibrationGrade decodedGrade = AudioCalibrationGrade::Unavailable;
    require(AudioCalibrationSerialization::tryParseGradeToken(
                QStringLiteral("Precision"), &decodedGrade)
                && decodedGrade == AudioCalibrationGrade::Precision,
            "legacy display-name grade could not be decoded");
    require(AudioCalibrationSerialization::tryParseGradeToken(
                QStringLiteral("reference"), &decodedGrade)
                && decodedGrade == AudioCalibrationGrade::Reference,
            "stable grade key could not be decoded");
}

std::vector<double> adaptiveObservationTimes(double durationSeconds)
{
    std::vector<double> times;
    double seconds = 0.0;
    while (true) {
        times.push_back(seconds);
        if (seconds >= durationSeconds)
            break;

        double step = 60.0;
        if (seconds < 10.0 * 60.0)
            step = 15.0;
        else if (seconds < 60.0 * 60.0)
            step = 30.0;
        seconds = std::min(durationSeconds, seconds + step);
    }
    return times;
}

AudioClockCalibrationStatistics convergenceAtHours(double hours)
{
    AudioClockCalibrationEstimator estimator;
    constexpr double trueRate = 47'999.82;
    estimator.reset(kNominalRate);

    const double endpointOffsets[] = {0.0025, -0.0030, 0.0010, -0.0015};
    const double endpointBaseRtt[] = {4.0, 5.0, 6.0, 7.0};
    const double timingJitterMilliseconds[] = {
        -0.35, 0.15, 0.25, -0.10, 0.05, -0.20, 0.30, -0.05
    };
    const double additionalRtt[] = {0.0, 2.0, 6.0, 1.0, 4.0};

    const double durationSeconds = hours * 3600.0;
    const auto times = adaptiveObservationTimes(durationSeconds);
    for (std::size_t i = 0; i < times.size(); ++i) {
        const int endpoint = static_cast<int>((i / 4) % 4);
        const double localSeconds = times[i];
        const double referenceSeconds = localSeconds
            + endpointOffsets[endpoint]
            + timingJitterMilliseconds[i % 8] / 1000.0;
        const double rtt = endpointBaseRtt[endpoint]
            + additionalRtt[i % 5];
        const QString provider = (endpoint % 2 == 0)
            ? QStringLiteral("time-a.example")
            : QStringLiteral("time-b.example");
        const QString identity = QStringLiteral("%1|192.0.2.%2")
            .arg(provider)
            .arg(50 + endpoint);

        const auto result = estimator.appendObservation(
            static_cast<long double>(referenceSeconds),
            trueRate * localSeconds,
            rtt,
            provider,
            identity);
        require(result.status
                    == AudioClockCalibrationEstimator::AppendStatus::Accepted,
                "deterministic convergence observation was rejected");
    }

    const auto stats = calculate(
        estimator, static_cast<qint64>(std::llround(durationSeconds)));
    requireNear(stats.measuredSampleRate,
                trueRate,
                0.001,
                "deterministic convergence slope was inaccurate");
    return stats;
}

void testImmediateEvidenceAndExpectedConvergence()
{
    const auto oneHour = convergenceAtHours(1.0);
    const auto fourHours = convergenceAtHours(4.0);
    const auto fourAndHalfHours = convergenceAtHours(4.52);
    const auto eightAndHalfHours = convergenceAtHours(8.52);
    const auto twentyFourAndHalfHours = convergenceAtHours(24.5);

    require(oneHour.acceptedObservations > 0,
            "one-hour run did not retain accepted observations");
    require(oneHour.observationSpanSeconds > 59.0 * 60.0
                && oneHour.observationSpanSeconds <= 60.0 * 60.0 + 1.0,
            "one-hour run did not use evidence from the start of the session");
    require(oneHour.qualityGrade == AudioCalibrationGrade::Collecting,
            "one-hour run should remain below Operational minimum span");

    // Best endpoint RTTs are 4, 5, 6, and 7 ms. The corrected one-way path
    // allowance is 2.75 ms divided by the complete observation span.
    require(fourHours.uncertaintyPpm > 0.20
                && fourHours.uncertaintyPpm < 0.23,
            "four-hour convergence left its expected deterministic range");
    require(fourAndHalfHours.uncertaintyPpm > 0.17
                && fourAndHalfHours.uncertaintyPpm < 0.20,
            "4.52-hour convergence left its expected deterministic range");
    require(eightAndHalfHours.uncertaintyPpm > 0.080
                && eightAndHalfHours.uncertaintyPpm < 0.100,
            "8.52-hour convergence left its expected deterministic range");
    require(twentyFourAndHalfHours.uncertaintyPpm > 0.028
                && twentyFourAndHalfHours.uncertaintyPpm < 0.036,
            "24.5-hour convergence left its expected deterministic range");

    require(fourHours.qualityGrade == AudioCalibrationGrade::Precision,
            "four-hour low-latency run did not reach Precision");
    require(fourAndHalfHours.qualityGrade == AudioCalibrationGrade::Precision,
            "4.52-hour low-latency run lost Precision");
    require(eightAndHalfHours.qualityGrade == AudioCalibrationGrade::Reference,
            "8.52-hour low-latency run did not reach Reference");
    require(twentyFourAndHalfHours.qualityGrade
                == AudioCalibrationGrade::Reference,
            "24.5-hour low-latency run lost Reference grade");
}

AudioClockCalibrationStatistics typicalInternetConvergenceAtHours(double hours)
{
    AudioClockCalibrationEstimator estimator;
    constexpr double trueRate = 48'000.08;
    estimator.reset(kNominalRate);

    const double endpointOffsets[] = {0.004, -0.005, 0.002, -0.003};
    const double endpointBaseRtt[] = {50.0, 51.0, 54.0, 55.0};
    const double timingJitterMilliseconds[] = {
        -0.50, 0.20, 0.35, -0.15, 0.10, -0.25, 0.40, -0.10
    };
    const double additionalRtt[] = {0.0, 3.0, 8.0, 2.0, 5.0};

    const double durationSeconds = hours * 3600.0;
    const auto times = adaptiveObservationTimes(durationSeconds);
    for (std::size_t i = 0; i < times.size(); ++i) {
        const int endpoint = static_cast<int>((i / 4) % 4);
        const double localSeconds = times[i];
        const double referenceSeconds = localSeconds
            + endpointOffsets[endpoint]
            + timingJitterMilliseconds[i % 8] / 1000.0;
        const double rtt = endpointBaseRtt[endpoint]
            + additionalRtt[i % 5];
        const QString provider = (endpoint % 2 == 0)
            ? QStringLiteral("wan-a.example")
            : QStringLiteral("wan-b.example");
        const QString identity = QStringLiteral("%1|198.51.100.%2")
            .arg(provider)
            .arg(20 + endpoint);
        const auto result = estimator.appendObservation(
            static_cast<long double>(referenceSeconds),
            trueRate * localSeconds,
            rtt,
            provider,
            identity);
        require(result.status
                    == AudioClockCalibrationEstimator::AppendStatus::Accepted,
                "typical-Internet observation was rejected");
    }

    return calculate(
        estimator, static_cast<qint64>(std::llround(durationSeconds)));
}

void testTypicalInternetGradesAndEta()
{
    const auto fourHours = typicalInternetConvergenceAtHours(4.0);
    const auto eightHours = typicalInternetConvergenceAtHours(8.5);
    const auto sixteenHours = typicalInternetConvergenceAtHours(16.0);
    require(fourHours.qualityGrade == AudioCalibrationGrade::Operational,
            "four-hour 50-55 ms path should be Operational");
    require(fourHours.nextQualityGrade == AudioCalibrationGrade::Precision,
            "Operational run did not target Precision next");
    require(fourHours.limitingFactor
                == AudioCalibrationLimitingFactor::ObservationSpan
                || fourHours.limitingFactor
                    == AudioCalibrationLimitingFactor::NetworkPath,
            "typical four-hour run reported an unexpected limiter");
    require(fourHours.haveNextGradeProjection,
            "typical four-hour run did not provide a Precision ETA");
    require(fourHours.projectedNextGradeElapsedSeconds > 7 * 3600
                && fourHours.projectedNextGradeElapsedSeconds < 9 * 3600,
            "Precision ETA left the expected 7-9 hour range");

    require(eightHours.qualityGrade == AudioCalibrationGrade::Precision,
            "8.5-hour 50-55 ms path should be Precision");
    require(eightHours.nextQualityGrade == AudioCalibrationGrade::Reference,
            "Precision run did not target Reference next");
    require(eightHours.haveNextGradeProjection,
            "typical 8.5-hour run did not provide a Reference ETA");
    require(eightHours.projectedNextGradeElapsedSeconds > 15 * 3600
                && eightHours.projectedNextGradeElapsedSeconds < 17 * 3600,
            "Reference ETA left the expected 15-17 hour range");

    require(sixteenHours.qualityGrade == AudioCalibrationGrade::Reference,
            "16-hour 50-55 ms path did not reach optional Reference");
    require(sixteenHours.uncertaintyPpm < 0.5,
            "Reference grade was granted without sub-0.5 ppm allowance");
}

void appendSyntheticObservation(
    AudioClockCalibrationEstimator *estimator,
    double localSeconds,
    double framePosition,
    double providerClockScalePpm,
    int providerIndex,
    double roundTripMilliseconds = 8.0)
{
    const QString provider = providerIndex == 0
        ? QStringLiteral("provider-a.example")
        : QStringLiteral("provider-b.example");
    const QString endpoint = QStringLiteral("%1|203.0.113.%2")
        .arg(provider)
        .arg(10 + providerIndex);
    const double providerOffset = providerIndex == 0 ? 0.003 : -0.004;
    const double referenceSeconds = providerOffset
        + localSeconds * (1.0 + providerClockScalePpm / 1.0e6);
    const auto result = estimator->appendObservation(
        static_cast<long double>(referenceSeconds),
        framePosition,
        roundTripMilliseconds + providerIndex,
        provider,
        endpoint);
    require(result.status
                == AudioClockCalibrationEstimator::AppendStatus::Accepted,
            "synthetic observation was rejected");
}

void testTemporalDriftIsDiagnosticOnly()
{
    AudioClockCalibrationEstimator estimator;
    estimator.reset(kNominalRate);
    constexpr double durationSeconds = 8.5 * 3600.0;
    constexpr double driftRangePpm = 4.0;

    const auto times = adaptiveObservationTimes(durationSeconds);
    for (std::size_t index = 0; index < times.size(); ++index) {
        const double seconds = times[index];
        // Integrate a rate that changes linearly from -2 ppm to +2 ppm. The
        // full-run fit remains the authoritative measurement, while segment
        // slopes expose the non-stationary audio timeline as diagnostics.
        const double frames = kNominalRate
            * (seconds
               - 0.5 * driftRangePpm / 1.0e6 * seconds
               + 0.5 * driftRangePpm / 1.0e6
                   * seconds * seconds / durationSeconds);
        appendSyntheticObservation(
            &estimator,
            seconds,
            frames,
            0.0,
            static_cast<int>((index / 4) % 2));
    }

    const auto statistics = calculate(
        estimator, static_cast<qint64>(durationSeconds));
    require(statistics.haveTemporalStability,
            "drifting timeline did not produce temporal diagnostics");
    require(statistics.temporalStabilityPpm > 1.0,
            "linear drift was hidden from the temporal diagnostics");
    requireNear(statistics.uncertaintyPpm,
                std::max(statistics.statistical95Ppm,
                         statistics.networkUncertaintyFloorPpm),
                1.0e-12,
                "temporal diagnostics leaked into authoritative uncertainty");
    require(statistics.limitingFactor
                != AudioCalibrationLimitingFactor::TemporalInstability,
            "diagnostic temporal variation incorrectly blocked a grade");
    require(AudioCalibrationPolicy::gradeAtLeast(
                statistics.qualityGrade, AudioCalibrationGrade::Precision),
            "diagnostic temporal variation incorrectly prevented Precision");
}

void testIndependentProviderDiagnosticsAndReferenceCoverage()
{
    const auto build = [](double secondProviderScalePpm,
                          bool secondProviderFullSpan) {
        AudioClockCalibrationEstimator estimator;
        estimator.reset(kNominalRate);
        constexpr double durationSeconds = 12.0 * 3600.0;
        const auto times = adaptiveObservationTimes(durationSeconds);
        for (std::size_t index = 0; index < times.size(); ++index) {
            const double seconds = times[index];
            int provider = static_cast<int>((index / 4) % 2);
            if (!secondProviderFullSpan && seconds < 10.5 * 3600.0)
                provider = 0;
            appendSyntheticObservation(
                &estimator,
                seconds,
                kNominalRate * seconds,
                provider == 0 ? 0.0 : secondProviderScalePpm,
                provider,
                6.0);
        }
        return calculate(estimator, 12 * 3600);
    };

    const auto agreeing = build(0.05, true);
    require(agreeing.haveEndpointAgreement,
            "two long-lived providers did not produce diagnostics");
    require(agreeing.qualifiedIndependentProviders == 2,
            "agreeing providers were not both qualified");
    require(agreeing.qualityGrade == AudioCalibrationGrade::Reference,
            "qualified independent providers did not permit Reference");

    const auto disagreeing = build(4.0, true);
    require(disagreeing.haveEndpointAgreement,
            "disagreeing providers did not produce diagnostics");
    require(disagreeing.endpointAgreementPpm > 0.5,
            "provider time-scale disagreement was not detected");
    requireNear(disagreeing.uncertaintyPpm,
                std::max(disagreeing.statistical95Ppm,
                         disagreeing.networkUncertaintyFloorPpm),
                1.0e-12,
                "provider diagnostics leaked into authoritative uncertainty");
    require(disagreeing.limitingFactor
                != AudioCalibrationLimitingFactor::EndpointDisagreement,
            "provider diagnostics incorrectly became a grade limiter");

    const auto shortLived = build(0.0, false);
    require(shortLived.observedIndependentProviders == 2,
            "short-lived provider was not observed");
    require(shortLived.qualifiedIndependentProviders == 1,
            "short-lived provider incorrectly qualified for Reference");
    require(shortLived.qualityGrade == AudioCalibrationGrade::Precision,
            "one qualified provider incorrectly produced Reference");
    require(shortLived.limitingFactor
                == AudioCalibrationLimitingFactor::IndependentProviders,
            "insufficient provider coverage was not reported as limiting");

    AudioClockCalibrationEstimator middleOnlyEstimator;
    middleOnlyEstimator.reset(kNominalRate);
    constexpr double durationSeconds = 12.0 * 3600.0;
    const auto times = adaptiveObservationTimes(durationSeconds);
    for (std::size_t index = 0; index < times.size(); ++index) {
        const double seconds = times[index];
        const int provider = seconds >= 3.5 * 3600.0
                && seconds <= 9.5 * 3600.0
            ? 1 : 0;
        appendSyntheticObservation(
            &middleOnlyEstimator,
            seconds,
            kNominalRate * seconds,
            0.0,
            provider,
            6.0);
    }
    const auto middleOnly = calculate(middleOnlyEstimator, 12 * 3600);
    require(middleOnly.observedIndependentProviders == 2,
            "middle-only provider was not observed");
    require(middleOnly.qualifiedIndependentProviders == 1,
            "provider without early coverage qualified for Reference");
    require(middleOnly.qualityGrade == AudioCalibrationGrade::Precision,
            "middle-only provider incorrectly produced Reference");
}

void testThreeObservationGradeConfirmation()
{
    AudioCalibrationGradeTracker tracker;
    AudioClockCalibrationStatistics statistics;
    statistics.audioContinuityValid = true;
    statistics.instantaneousQualityGrade = AudioCalibrationGrade::Operational;
    statistics.instantaneousQualityScore = 70;
    statistics.acceptedObservations = 100;

    tracker.apply(&statistics);
    require(statistics.qualityGrade == AudioCalibrationGrade::Collecting,
            "Operational was confirmed after only one supported observation");
    require(statistics.gradeConfirmationInProgress
                && statistics.gradeConfirmationRemainingObservations == 2,
            "Operational confirmation did not start at three observations");

    tracker.apply(&statistics);
    require(statistics.gradeConfirmationCompletedObservations == 1,
            "repeated publication without new evidence advanced confirmation");

    statistics.acceptedObservations = 101;
    tracker.apply(&statistics);
    require(statistics.qualityGrade == AudioCalibrationGrade::Collecting
                && statistics.gradeConfirmationRemainingObservations == 1,
            "Operational confirmed before the third supported observation");

    statistics.acceptedObservations = 102;
    tracker.apply(&statistics);
    require(statistics.qualityGrade == AudioCalibrationGrade::Operational,
            "Operational did not confirm on the third supported observation");

    statistics.instantaneousQualityGrade = AudioCalibrationGrade::Precision;
    statistics.instantaneousQualityScore = 88;
    for (int accepted = 103; accepted <= 104; ++accepted) {
        statistics.acceptedObservations = accepted;
        tracker.apply(&statistics);
        require(statistics.qualityGrade == AudioCalibrationGrade::Operational,
                "Precision confirmed before three supported observations");
    }
    statistics.acceptedObservations = 105;
    tracker.apply(&statistics);
    require(statistics.qualityGrade == AudioCalibrationGrade::Precision,
            "Precision did not confirm on the third supported observation");

    statistics.instantaneousQualityGrade = AudioCalibrationGrade::Operational;
    statistics.instantaneousQualityScore = 70;
    statistics.acceptedObservations = 106;
    tracker.apply(&statistics);
    require(statistics.qualityGrade == AudioCalibrationGrade::Operational,
            "confirmed grade did not downgrade immediately");

    statistics.audioContinuityValid = false;
    statistics.instantaneousQualityGrade = AudioCalibrationGrade::Unavailable;
    statistics.acceptedObservations = 107;
    tracker.apply(&statistics);
    require(statistics.qualityGrade == AudioCalibrationGrade::Unavailable,
            "continuity failure did not invalidate confirmation state");
}

void testCrossRunComparisonUsesPracticalThresholds()
{
    AudioCalibrationRecord older;
    older.valid = true;
    older.nominalSampleRate = kNominalRate;
    older.measuredSampleRate = static_cast<double>(kNominalRate);
    older.uncertaintyPpm = 0.4;

    AudioCalibrationRecord newer = older;
    newer.measuredSampleRate = 48'000.07488; // +1.56 ppm.
    newer.uncertaintyPpm = 0.4;

    auto comparison = AudioCalibrationComparison::compare(newer, older);
    require(comparison.available,
            "same-timebase calibration comparison was unavailable");
    requireNear(comparison.differencePpm,
                1.56,
                1.0e-9,
                "cross-run difference was calculated incorrectly");
    requireNear(comparison.differenceSecondsPerDay,
                1.56 * 0.0864,
                1.0e-12,
                "cross-run rate equivalent was calculated incorrectly");
    requireNear(comparison.warningThresholdPpm,
                1.0,
                1.0e-12,
                "one-ppm minimum comparison threshold changed");
    require(comparison.materiallyDifferent,
            "material cross-run change was not detected");

    older.uncertaintyPpm = 0.8;
    newer.uncertaintyPpm = 0.8;
    comparison = AudioCalibrationComparison::compare(newer, older);
    requireNear(comparison.warningThresholdPpm,
                1.6,
                1.0e-12,
                "combined uncertainty did not control comparison threshold");
    require(!comparison.materiallyDifferent,
            "statistically compatible records were flagged as different");

    newer.nominalSampleRate = 44'100;
    comparison = AudioCalibrationComparison::compare(newer, older);
    require(!comparison.available,
            "different nominal sample rates were compared");

    newer = older;
    newer.valid = false;
    comparison = AudioCalibrationComparison::compare(newer, older);
    require(!comparison.available,
            "invalid calibration record was compared");
}

void testProviderIdentityCanonicalization()
{
    require(SntpProviderIdentity::canonicalForHost(
                QStringLiteral("TIME.GOOGLE.COM."))
                == QStringLiteral("google-public-ntp"),
            "Google NTP alias was not canonicalized");
    require(SntpProviderIdentity::canonicalForHost(
                QStringLiteral("time1.google.com"))
                == QStringLiteral("google-public-ntp"),
            "numbered Google NTP host was counted as independent");
    require(SntpProviderIdentity::canonicalForHost(
                QStringLiteral("2.us.pool.ntp.org"))
                == QStringLiteral("ntp-pool-project"),
            "NTP Pool alias was not canonicalized");
    require(SntpProviderIdentity::canonicalForHost(
                QStringLiteral("ntp.private.example"))
                == QStringLiteral("ntp.private.example"),
            "unknown private provider identity was changed");
}


void testProviderConfigurationIsVisibleAndDeterministic()
{
    const QStringList defaults =
        SntpProviderConfiguration::defaultProviders();
    require(defaults == QStringList({
                QStringLiteral("time.google.com"),
                QStringLiteral("time.cloudflare.com"),
                QStringLiteral("pool.ntp.org"),
                QStringLiteral("time.windows.com")
            }),
            "default provider order changed unexpectedly");

    const auto configuration = SntpProviderConfiguration::validate({
        QStringLiteral("TIME.GOOGLE.COM."),
        QStringLiteral("time1.google.com"),
        QStringLiteral("ntp.private.example"),
        QStringLiteral("192.0.2.20")
    });
    require(configuration.isValid(),
            "valid provider configuration was rejected");
    require(configuration.providers == QStringList({
                QStringLiteral("time.google.com"),
                QStringLiteral("ntp.private.example"),
                QStringLiteral("192.0.2.20")
            }),
            "provider configuration did not preserve order or remove aliases");

    const QString encoded =
        SntpProviderConfiguration::toText(configuration.providers);
    require(SntpProviderConfiguration::splitText(encoded)
                == configuration.providers,
            "provider preference text did not round-trip");
    require(!SntpProviderConfiguration::validate({
                 QStringLiteral("https://time.example")
             }).isValid(),
            "provider configuration accepted a URL");
}

void testRecordValidationProtectsPersistedEvidence()
{
    AudioCalibrationRecord record;
    record.valid = true;
    record.calibrationId = QStringLiteral("validation-record");
    record.nominalSampleRate = kNominalRate;
    record.measuredSampleRate = 48'000.02;
    record.hasStatistical95Interval = true;
    record.statistical95Ppm = 0.05;
    record.statisticalDegreesOfFreedom = 300;
    record.networkUncertaintyFloorPpm = 0.70;
    record.representativeBestEndpointRoundTripMilliseconds = 35.0;
    record.qualifiedNetworkEndpointCount = 1;
    record.hasTemporalStability = true;
    record.temporalStabilityPpm = 0.60;
    record.temporalStabilityResolutionPpm = 0.20;
    record.firstHalfErrorPpm = 0.30;
    record.secondHalfErrorPpm = 0.35;
    record.qualifiedTemporalBlockCount = 4;
    for (int index = 0; index < 6; ++index) {
        AudioCalibrationTemporalSegmentStatistics segment;
        segment.label = QStringLiteral("Segment %1").arg(index + 1);
        segment.startOffsetSeconds = index * 1'000.0;
        segment.endOffsetSeconds = (index + 1) * 1'000.0;
        segment.acceptedObservations = 80;
        segment.effectiveObservations = 70.0;
        segment.measuredSampleRate = record.measuredSampleRate;
        segment.errorPpm = 0.30 + 0.01 * index;
        segment.haveStatistical95Interval = true;
        segment.statistical95Ppm = 0.20;
        segment.qualifiedForStability = true;
        record.temporalSegments.append(segment);
    }

    AudioCalibrationReferenceStatistics provider;
    provider.providerIdentity = QStringLiteral("provider-a");
    provider.endpointIdentities.append(
        QStringLiteral("provider-a|192.0.2.10"));
    provider.acceptedObservations = 240;
    provider.effectiveObservations = 200.0;
    provider.observationSpanSeconds = 8.0 * 3600.0;
    provider.measuredSampleRate = record.measuredSampleRate;
    provider.errorPpm = 0.35;
    provider.haveStatistical95Interval = true;
    provider.statistical95Ppm = 0.10;
    provider.representativeLowDelayRoundTripMilliseconds = 35.0;
    provider.networkAllowancePpm = 0.70;
    provider.slopeLeverageFraction = 1.0;
    provider.coversEarlyAndLate = true;
    provider.qualifiedForNetworkAllowance = true;
    provider.qualifiedForAgreement = true;
    record.referenceStatistics.append(provider);
    record.qualifiedIndependentProviders = 1;
    record.observedIndependentProviders = 1;

    record.uncertaintyPpm = 0.80;
    record.effectiveObservations = 400.0;
    record.qualityGrade = AudioCalibrationGrade::Precision;
    record.qualityScore = 80;
    record.calibratedUtc = QStringLiteral("2026-08-02T00:00:00.000Z");
    record.method = QStringLiteral(
        "Internet SNTP with pinned independent providers");
    record.configuredServers =
        SntpProviderConfiguration::defaultProviders();
    record.server = record.configuredServers.constFirst();
    record.applicationVersion = QStringLiteral("11.2");
    record.durationSeconds = 9 * 3600;
    record.observationSpanSeconds = 8.0 * 3600.0;
    record.acceptedObservations = 500;
    record.audioContinuityValid = true;
    record.medianRoundTripMilliseconds = 40.0;

    require(AudioCalibrationRecordValidation::validate(
                record, kNominalRate, true).isEmpty(),
            "valid v11.2 calibration record failed validation");

    AudioCalibrationRecord invalid = record;
    invalid.server = QStringLiteral("time.invalid.example");
    require(!AudioCalibrationRecordValidation::validate(
                 invalid, kNominalRate, true).isEmpty(),
            "inconsistent preferred provider was accepted");

    invalid = record;
    invalid.temporalStabilityPpm = 1.25;
    require(AudioCalibrationRecordValidation::validate(
                invalid, kNominalRate, true).isEmpty(),
            "diagnostic temporal variation was incorrectly capped by the authoritative allowance");

    invalid = record;
    invalid.temporalStabilityResolutionPpm = 0.61;
    require(!AudioCalibrationRecordValidation::validate(
                 invalid, kNominalRate, true).isEmpty(),
            "temporal diagnostic accepted resolution larger than its reported allowance");

    invalid = record;
    invalid.qualityScore = 60;
    require(!AudioCalibrationRecordValidation::validate(
                 invalid, kNominalRate, true).isEmpty(),
            "score outside the explicit grade band was accepted");

    AudioCalibrationRecord reference = record;
    reference.uncertaintyPpm = 0.40;
    reference.networkUncertaintyFloorPpm = 0.30;
    reference.temporalStabilityPpm = 0.25;
    reference.temporalStabilityResolutionPpm = 0.20;
    reference.hasEndpointAgreement = true;
    reference.endpointAgreementPpm = 0.10;
    reference.endpointAgreementResolutionPpm = 0.20;
    reference.qualityGrade = AudioCalibrationGrade::Reference;
    reference.qualityScore = 95;
    reference.referenceStatistics[0].slopeLeverageFraction = 0.5;
    AudioCalibrationReferenceStatistics second = reference.referenceStatistics[0];
    second.providerIdentity = QStringLiteral("provider-b");
    second.endpointIdentities.clear();
    second.endpointIdentities.append(
        QStringLiteral("provider-b|192.0.2.20"));
    second.slopeLeverageFraction = 0.5;
    reference.referenceStatistics.append(second);
    reference.observedIndependentProviders = 2;
    reference.qualifiedIndependentProviders = 2;
    reference.qualifiedNetworkEndpointCount = 2;
    require(AudioCalibrationRecordValidation::validate(
                reference, kNominalRate, true).isEmpty(),
            "valid Reference record failed validation");

    reference.endpointAgreementResolutionPpm = 0.5;
    require(AudioCalibrationRecordValidation::validate(
                reference, kNominalRate, true).isEmpty(),
            "diagnostic provider resolution incorrectly blocked a valid Reference record");

    reference.qualifiedIndependentProviders = 1;
    require(!AudioCalibrationRecordValidation::validate(
                 reference, kNominalRate, true).isEmpty(),
            "Reference was accepted without two qualified independent providers");

    require(AudioCalibrationRecordValidation::legacyGradeFromEvidence(
                0.500, 8.0 * 3600.0, 120.0, true)
                == AudioCalibrationGrade::Precision,
            "legacy evidence at exactly 0.500 ppm incorrectly became Reference");
    require(AudioCalibrationRecordValidation::legacyGradeFromEvidence(
                0.499, 8.0 * 3600.0, 120.0, true)
                == AudioCalibrationGrade::Precision,
            "legacy evidence incorrectly inherited v11.2 Reference semantics");
}

#ifndef CHRONOPULSE_CORE_STUB_TEST
void testRecordingSidecarExplicitGradeIsAuthoritative()
{
    QTemporaryDir directory;
    require(directory.isValid(), "temporary sidecar directory could not be created");

    const QString recordingPath = directory.filePath(
        QStringLiteral("grade-authority.wav"));
    QFile recording(recordingPath);
    require(recording.open(QIODevice::WriteOnly),
            "temporary recording could not be created");
    require(recording.write("RIFF-test", 9) == 9,
            "temporary recording could not be populated");
    recording.close();

    RecordingCalibrationData data;
    data.calibrationApplied = true;
    data.nominalSampleRateHz = kNominalRate;
    data.measuredSampleRateHz = 48'000.12;
    data.clockErrorPpm = 999.0; // Writer must recompute this redundant field.
    data.hasStatistical95Interval = true;
    data.statistical95Ppm = 0.05;
    data.statisticalDegreesOfFreedom = 100;
    data.hasNetworkAllowance = true;
    data.networkAllowancePpm = 0.8;
    data.hasTemporalStability = true;
    data.temporalStabilityPpm = 0.6;
    data.temporalStabilityResolutionPpm = 0.2;
    data.observedIndependentProviders = 1;
    data.uncertaintyPpm = 0.8;
    data.qualityGrade = AudioCalibrationGrade::Precision;
    data.qualityScore = 12; // Deliberately stale and contradictory.
    data.calibrationId = QStringLiteral("test-calibration-id");
    data.calibrationApplicationVersion = QStringLiteral("11.2");
    data.calibrationMethod = QStringLiteral(
        "Internet SNTP with pinned independent providers");
    data.calibrationDateUtc = QStringLiteral("2026-08-02T00:00:00.000Z");
    data.calibrationDurationSeconds = 8 * 3600;
    data.audioDeviceDescription = QStringLiteral("Test input");
    data.recordingStartedUtc = QStringLiteral("2026-08-02T01:00:00.000Z");
    data.recordingSizeBytes = QFileInfo(recordingPath).size();

    QString error;
    require(RecordingCalibrationSidecar::write(recordingPath, data, &error),
            "sidecar writer rejected an authoritative explicit grade");

    auto loaded = RecordingCalibrationSidecar::load(
        recordingPath, kNominalRate);
    require(loaded.status
                == RecordingCalibrationLoadStatus::ValidCalibrated,
            "new sidecar did not load as calibrated");
    require(loaded.data.qualityGrade == AudioCalibrationGrade::Precision,
            "explicit Precision grade was not preserved");
    require(loaded.data.qualityScore >= 80
                && loaded.data.qualityScore < 95,
            "sidecar score was not normalized to the Precision band");
    requireNear(loaded.data.clockErrorPpm,
                2.5,
                1.0e-9,
                "sidecar did not recompute clock error from measured rate");

    const QString sidecarPath =
        RecordingCalibrationSidecar::sidecarPathForRecording(recordingPath);
    QFile sidecar(sidecarPath);
    require(sidecar.open(QIODevice::ReadOnly),
            "written sidecar could not be reopened");
    QJsonDocument document = QJsonDocument::fromJson(sidecar.readAll());
    sidecar.close();
    require(document.isObject(), "written sidecar JSON was invalid");
    QJsonObject object = document.object();
    require(object.value(QStringLiteral("schema_revision")).toInt()
                == RecordingCalibrationSidecar::SchemaRevision,
            "sidecar schema revision was not updated");
    require(object.value(QStringLiteral("calibration_quality_grade")).toString()
                == QStringLiteral("precision"),
            "sidecar did not store the stable explicit grade token");

    // Simulate a hand-edited or older producer with a contradictory score. The
    // explicit grade remains authoritative and the loader repairs the score.
    object.insert(QStringLiteral("calibration_quality_score"), 60);
    require(sidecar.open(QIODevice::WriteOnly | QIODevice::Truncate),
            "sidecar could not be reopened for mismatch test");
    const QByteArray mismatchedJson = QJsonDocument(object).toJson();
    require(sidecar.write(mismatchedJson) == mismatchedJson.size(),
            "mismatched sidecar JSON could not be written");
    sidecar.close();

    loaded = RecordingCalibrationSidecar::load(recordingPath, kNominalRate);
    require(loaded.status
                == RecordingCalibrationLoadStatus::ValidCalibrated,
            "explicit-grade sidecar was rejected because of a stale score");
    require(loaded.data.qualityGrade == AudioCalibrationGrade::Precision
                && loaded.data.qualityScore >= 80
                && loaded.data.qualityScore < 95,
            "explicit grade did not repair its compatibility score");

    // Revision-2 sidecars contain neither an explicit grade nor v11.2
    // component evidence. Their score remains the compatibility fallback and
    // the loader marks them as legacy rather than inventing missing analysis.
    object.remove(QStringLiteral("calibration_quality_grade"));
    object.remove(QStringLiteral("network_allowance_ppm"));
    object.remove(QStringLiteral("temporal_stability_ppm"));
    object.remove(QStringLiteral("temporal_stability_resolution_ppm"));
    object.remove(QStringLiteral("provider_agreement_ppm"));
    object.remove(QStringLiteral("provider_agreement_resolution_ppm"));
    object.remove(QStringLiteral("qualified_independent_providers"));
    object.remove(QStringLiteral("observed_independent_providers"));
    object.remove(QStringLiteral("endpoint_replacement_count"));
    object.remove(QStringLiteral("legacy_without_stability_analysis"));
    object.remove(QStringLiteral("calibration_id"));
    object.remove(QStringLiteral("calibration_application_version"));
    object.insert(QStringLiteral("schema_revision"), 2);
    object.insert(QStringLiteral("calibration_quality_score"), 95);
    require(sidecar.open(QIODevice::WriteOnly | QIODevice::Truncate),
            "sidecar could not be reopened for legacy test");
    const QByteArray legacyJson = QJsonDocument(object).toJson();
    require(sidecar.write(legacyJson) == legacyJson.size(),
            "legacy sidecar JSON could not be written");
    sidecar.close();

    loaded = RecordingCalibrationSidecar::load(recordingPath, kNominalRate);
    require(loaded.status
                == RecordingCalibrationLoadStatus::ValidCalibrated,
            "revision-2 sidecar no longer loads");
    require(loaded.data.qualityGrade == AudioCalibrationGrade::Reference,
            "legacy score fallback did not recover Reference grade");
    require(loaded.data.legacyWithoutStabilityAnalysis,
            "revision-2 sidecar was not marked as legacy evidence");
}
#endif

}

int main()
{
    try {
        testAudioCapturePointQueueIsBoundedAndOrdered();
        testResolvedEndpointChangesHaveIndependentIntercepts();
        testNetworkOutliersAreRejectedOrRobustlyDownWeighted();
        testBurstyAudioDeliveryUsesBracketedInterpolation();
        testEffectiveObservationCountControlsDegreesOfFreedom();
        testSharedUnitsAndCompatibilityBands();
        testExplicitGradeBoundaries();
        testImmediateEvidenceAndExpectedConvergence();
        testTypicalInternetGradesAndEta();
        testTemporalDriftIsDiagnosticOnly();
        testIndependentProviderDiagnosticsAndReferenceCoverage();
        testThreeObservationGradeConfirmation();
        testCrossRunComparisonUsesPracticalThresholds();
        testProviderIdentityCanonicalization();
        testProviderConfigurationIsVisibleAndDeterministic();
        testRecordValidationProtectsPersistedEvidence();
#ifndef CHRONOPULSE_CORE_STUB_TEST
        testRecordingSidecarExplicitGradeIsAuthoritative();
#endif
    } catch (const std::exception& error) {
        std::cerr << "Calibration numerical test failure: "
                  << error.what() << '\n';
        return EXIT_FAILURE;
    }

    std::cout << "All deterministic calibration numerical tests passed.\n";
    return EXIT_SUCCESS;
}
