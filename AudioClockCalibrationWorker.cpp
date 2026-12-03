#include "AudioClockCalibrationWorker.h"

#include "SharedAudio.h"
#include "SntpClient.h"

#include <QAudioFormat>
#include <QAudioSource>
#include <QSpan>
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace {
// The rolling-rate check is a coarse continuity guard, not the clock
// calibration itself. A long window and a generous threshold prevent normal
// Core Audio/WASAPI/ALSA buffer delivery from being mistaken for oscillator
// error or dropped audio.
constexpr qint64 kProgressHistoryNanoseconds = 65'000'000'000LL;
constexpr qint64 kContinuityStartupGraceNanoseconds = 65'000'000'000LL;
constexpr qint64 kMinimumContinuityWindowNanoseconds = 55'000'000'000LL;
constexpr qint64 kRollingContinuityCheckIntervalNanoseconds = 10'000'000'000LL;
constexpr qint64 kNoAudioDataTimeoutNanoseconds = 3'000'000'000LL;
constexpr double kEndpointBufferToleranceSeconds = 0.250;
constexpr double kTemporaryDeliveryJitterDeviation = 0.02; // 2%
constexpr double kSustainedDiscontinuityDeviation = 0.05; // 5%
constexpr int kRequiredSustainedDiscontinuityChecks = 3;
constexpr qint64 kPendingObservationMaximumAgeNanoseconds = 3'000'000'000LL;
}

AudioClockCalibrationWorker::AudioClockCalibrationWorker(QObject *parent)
    : QObject(parent)
{
}

AudioClockCalibrationWorker::~AudioClockCalibrationWorker()
{
    cleanup();
}

qint64 AudioClockCalibrationWorker::steadyNowNanoseconds()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

void AudioClockCalibrationWorker::start(
    const QAudioDevice& inputDevice,
    const QString& inputDeviceDisplayName,
    int nominalSampleRate,
    const QStringList& ntpServers,
    int queryIntervalSeconds,
    int maximumRoundTripMilliseconds,
    double warmStartSampleRate)
{
    if (mRunning)
        return;

    mFinishedEmitted = false;
    if (inputDevice.isNull()) {
        failAndFinish(QStringLiteral("No audio input device was selected."));
        return;
    }
    if (nominalSampleRate <= 0) {
        failAndFinish(QStringLiteral("The selected sample rate is invalid."));
        return;
    }
    if (ntpServers.isEmpty()) {
        failAndFinish(QStringLiteral(
            "Enter at least one SNTP/NTP provider hostname or IP address."));
        return;
    }

    mInputDeviceDisplayName = inputDeviceDisplayName.trimmed();
    if (mInputDeviceDisplayName.isEmpty())
        mInputDeviceDisplayName = inputDevice.description();
    mNominalSampleRate = nominalSampleRate;
    mTotalFrames = 0;
    mFrameTimeline.clear();
    mAudioCallbackCapture.reset(CHANNELS);
    mPendingSntpObservations.clear();
    mEstimator.reset(nominalSampleRate, warmStartSampleRate);
    mGradeTracker.reset();
    mLastStatistics = {};
    mHaveLastStatistics = false;
    mRejectedObservations = 0;
    mAudioDiscontinuities = 0;
    mEndpointReplacementCount = 0;
    mLastRoundTripMilliseconds = 0.0;
    mAudioContinuityValid = true;
    mStartedSteadyNanoseconds = 0;
    mLastRollingContinuityCheckNanoseconds = 0;
    mSevereRollingDeviationChecks = 0;
    mDeliveryJitterWarningActive = false;
    mRunning = true;

    publishStatistics();
    if (!beginAudioSession(inputDevice))
        return;

    mSntpClient = new SntpClient(this);
    connect(mSntpClient, &SntpClient::observationReceived,
            this, &AudioClockCalibrationWorker::handleSntpObservation);
    connect(mSntpClient, &SntpClient::observationRejected,
            this, &AudioClockCalibrationWorker::handleSntpRejection);
    connect(mSntpClient, &SntpClient::requestFailed,
            this, &AudioClockCalibrationWorker::handleSntpRequestFailure);
    connect(mSntpClient, &SntpClient::endpointReplaced, this,
            [this](const QString& provider,
                   const QString& previousAddress,
                   const QString& replacementAddress,
                   int) {
                ++mEndpointReplacementCount;
                emit statusChanged(QStringLiteral(
                    "Time provider %1 replaced endpoint %2 with %3 after "
                    "repeated transport failures; calibration is continuing.")
                    .arg(provider, previousAddress, replacementAddress));
            });
    connect(mSntpClient, &SntpClient::statusChanged, this,
            [this](const QString& networkStatus) {
                emit statusChanged(QStringLiteral(
                    "Capturing %1 at %2 Hz; %3")
                    .arg(mInputDeviceDisplayName)
                    .arg(mNominalSampleRate)
                    .arg(networkStatus));
            });

    emit statusChanged(QStringLiteral(
        "Capturing %1 at %2 Hz; starting Internet time observations…")
        .arg(mInputDeviceDisplayName)
        .arg(mNominalSampleRate));
    mSntpClient->start(ntpServers,
                       queryIntervalSeconds,
                       maximumRoundTripMilliseconds);
}

bool AudioClockCalibrationWorker::beginAudioSession(
    const QAudioDevice& inputDevice)
{
    QAudioFormat format;
    format.setSampleRate(mNominalSampleRate);
    format.setChannelCount(CHANNELS);
    format.setSampleFormat(SAMPLE_FORMAT);
    if (!inputDevice.isFormatSupported(format)) {
        failAndFinish(QStringLiteral(
            "%1 does not support %2 Hz mono floating-point capture.")
            .arg(mInputDeviceDisplayName)
            .arg(mNominalSampleRate));
        return false;
    }

    if (format.bytesPerFrame() <= 0) {
        failAndFinish(QStringLiteral("The audio format has no valid frame size."));
        return false;
    }

    mAudioDrainTimer = new QTimer(this);
    mAudioDrainTimer->setTimerType(Qt::PreciseTimer);
    mAudioDrainTimer->setInterval(10);
    connect(mAudioDrainTimer, &QTimer::timeout,
            this, &AudioClockCalibrationWorker::drainAudioCallbackPoints);

    mStatusTimer = new QTimer(this);
    mStatusTimer->setInterval(1000);
    connect(mStatusTimer, &QTimer::timeout,
            this, &AudioClockCalibrationWorker::publishPeriodicStatus);

    mContinuityTimer = new QTimer(this);
    mContinuityTimer->setTimerType(Qt::CoarseTimer);
    mContinuityTimer->setInterval(1000);
    connect(mContinuityTimer, &QTimer::timeout,
            this, &AudioClockCalibrationWorker::checkAudioContinuity);

    mAudioSource = new QAudioSource(inputDevice, format, this);
    mAudioSource->setVolume(1.0f);

    // The Qt 6.11 callback interface delivers audio directly on the backend's
    // soft-real-time thread and does not use the application-thread QIODevice
    // ring buffer. The callback below only counts complete frames, timestamps
    // the cumulative count, and writes one fixed-size point to a lock-free SPSC
    // queue. All allocation, signals, timeline work, and regression remain on
    // this worker thread.
    mStartedSteadyNanoseconds = steadyNowNanoseconds();
    appendProgressPoint(mStartedSteadyNanoseconds, 0.0);
    mAudioCallbackCapture.startAccepting();
    mAudioSource->start(
        [this](QSpan<const float> interleavedSamples) noexcept {
            captureAudioCallback(interleavedSamples);
        });

    if (mAudioSource->error() != QAudio::NoError
        || mAudioSource->state() == QAudio::StoppedState)
    {
        mAudioCallbackCapture.stopAccepting();
        failAndFinish(QStringLiteral(
            "Unable to start callback-based capture on the selected audio input."));
        return false;
    }

    connect(mAudioSource, &QAudioSource::stateChanged,
            this, &AudioClockCalibrationWorker::handleAudioStateChanged);

    mAudioDrainTimer->start();
    mStatusTimer->start();
    mContinuityTimer->start();
    drainAudioCallbackPoints();
    return true;
}

void AudioClockCalibrationWorker::stop()
{
    if (!mRunning) {
        cleanup();
        emitFinishedOnce();
        return;
    }

    mRunning = false;
    publishStatistics();
    cleanup();
    emit statusChanged(QStringLiteral("Calibration stopped."));
    emitFinishedOnce();
}

void AudioClockCalibrationWorker::captureAudioCallback(
    QSpan<const float> interleavedSamples) noexcept
{
    mAudioCallbackCapture.capture(
        interleavedSamples,
        static_cast<std::int64_t>(steadyNowNanoseconds()));
}

void AudioClockCalibrationWorker::drainAudioCallbackPoints()
{
    if (!mRunning)
        return;

    if (mAudioCallbackCapture.formatError()) {
        invalidateForAudioDiscontinuity(QStringLiteral(
            "The audio backend delivered a callback whose sample count was "
            "not a complete interleaved frame. Calibration was canceled so "
            "an invalid frame timeline cannot be stored."));
        return;
    }

    if (mAudioCallbackCapture.overflowed()) {
        invalidateForAudioDiscontinuity(QStringLiteral(
            "The calibration worker could not consume callback timestamps for "
            "an extended period. Calibration was canceled because reference "
            "observations can no longer be bracketed reliably."));
        return;
    }

    AudioCallbackCapture::Point point;
    while (mAudioCallbackCapture.pop(&point)) {
        if (point.totalFrames < mTotalFrames) {
            invalidateForAudioDiscontinuity(QStringLiteral(
                "The captured audio-frame counter moved backward. Calibration "
                "was canceled so an invalid stream cannot be stored as clock "
                "error."));
            return;
        }

        mTotalFrames = static_cast<quint64>(point.totalFrames);
        appendProgressPoint(
            static_cast<qint64>(point.steadyNanoseconds),
            static_cast<double>(point.totalFrames));
        if (!mRunning)
            return;
    }
}

void AudioClockCalibrationWorker::handleAudioStateChanged(QAudio::State state)
{
    if (!mRunning || !mAudioSource || state == QAudio::ActiveState)
        return;

    // Callback capture has no QIODevice ring-buffer IdleState. Qt documents
    // only Active, Suspended, and Stopped states for this interface. Any other
    // state therefore means the backend is no longer providing a trustworthy
    // uninterrupted frame sequence.
    QString reason;
    if (state == QAudio::SuspendedState) {
        reason = QStringLiteral(
            "The audio input was suspended during calibration.");
    } else if (state == QAudio::StoppedState
               && mAudioSource->error() != QAudio::NoError)
    {
        reason = QStringLiteral(
            "The audio backend reported a capture error and stopped during "
            "calibration.");
    } else if (state == QAudio::StoppedState) {
        reason = QStringLiteral(
            "The audio input stopped unexpectedly during calibration.");
    } else {
        reason = QStringLiteral(
            "The callback-based audio input entered an unexpected idle state "
            "during calibration.");
    }
    invalidateForAudioDiscontinuity(reason);
}

void AudioClockCalibrationWorker::appendProgressPoint(
    qint64 steadyNanoseconds, double totalFrames)
{
    if (!mFrameTimeline.append(steadyNanoseconds,
                               totalFrames,
                               kProgressHistoryNanoseconds))
    {
        if (mRunning) {
            invalidateForAudioDiscontinuity(QStringLiteral(
                "The captured audio-frame timeline became non-monotonic. "
                "Calibration was canceled so an invalid stream cannot be "
                "stored as sound-card clock error."));
        }
        return;
    }

    // An SNTP midpoint normally precedes receipt by only a few milliseconds,
    // but the latest Qt audio callback can still be older. Waiting for the
    // next real callback provides a bracketing point and removes the noisy
    // two-callback extrapolation that previously slowed early convergence.
    processPendingSntpObservations();
}

QString AudioClockCalibrationWorker::endpointDisplayName(
    const SntpObservation& observation) const
{
    if (observation.serverAddress.trimmed().isEmpty())
        return observation.serverName.trimmed();
    return QStringLiteral("%1 (%2)")
        .arg(observation.serverName.trimmed(),
             observation.serverAddress.trimmed());
}

void AudioClockCalibrationWorker::handleSntpObservation(
    const SntpObservation& observation)
{
    if (!mRunning)
        return;

    mLastRoundTripMilliseconds = observation.roundTripMilliseconds;
    mPendingSntpObservations.push_back(observation);
    processPendingSntpObservations();

    if (!mPendingSntpObservations.empty()
        && mPendingSntpObservations.back().localMidpointSteadyNanoseconds
            == observation.localMidpointSteadyNanoseconds)
    {
        emit statusChanged(QStringLiteral(
            "Received an SNTP observation from %1; waiting for the next "
            "audio buffer to bracket its midpoint.")
            .arg(endpointDisplayName(observation)));
    }
}

void AudioClockCalibrationWorker::processPendingSntpObservations()
{
    if (!mRunning)
        return;

    const qint64 now = steadyNowNanoseconds();
    while (!mPendingSntpObservations.empty()) {
        const SntpObservation observation = mPendingSntpObservations.front();
        double framePosition = 0.0;
        const AudioFrameTimeline::LookupStatus lookup =
            mFrameTimeline.framePositionAt(
                observation.localMidpointSteadyNanoseconds,
                &framePosition);

        if (lookup == AudioFrameTimeline::LookupStatus::AwaitingFuturePoint) {
            if (now - observation.localMidpointSteadyNanoseconds
                <= kPendingObservationMaximumAgeNanoseconds)
            {
                break;
            }

            mPendingSntpObservations.pop_front();
            rejectObservation(QStringLiteral(
                "No later audio-frame point arrived within three seconds to "
                "bracket the SNTP midpoint."),
                observation.roundTripMilliseconds,
                endpointDisplayName(observation));
            continue;
        }

        mPendingSntpObservations.pop_front();
        if (lookup == AudioFrameTimeline::LookupStatus::BeforeHistory) {
            rejectObservation(QStringLiteral(
                "The SNTP midpoint was older than the retained audio-frame "
                "history."),
                observation.roundTripMilliseconds,
                endpointDisplayName(observation));
            continue;
        }
        if (lookup != AudioFrameTimeline::LookupStatus::Interpolated) {
            rejectObservation(QStringLiteral(
                "No valid bracketed audio-frame position was available for "
                "the SNTP response."),
                observation.roundTripMilliseconds,
                endpointDisplayName(observation));
            continue;
        }

        acceptBracketedSntpObservation(observation, framePosition);
    }
}

void AudioClockCalibrationWorker::acceptBracketedSntpObservation(
    const SntpObservation& observation, double framePosition)
{
    const QString endpointIdentity = observation.endpointIdentity.trimmed().isEmpty()
        ? QStringLiteral("%1|%2")
              .arg(observation.serverName.trimmed().toLower(),
                   observation.serverAddress.trimmed().toLower())
        : observation.endpointIdentity;

    const AudioClockCalibrationEstimator::AppendResult result =
        mEstimator.appendObservation(
            observation.referenceSeconds,
            framePosition,
            observation.roundTripMilliseconds,
            observation.providerIdentity.trimmed().isEmpty()
                ? observation.serverName
                : observation.providerIdentity,
            endpointIdentity,
            observation.endpointReplacementCount);
    if (result.status
        == AudioClockCalibrationEstimator::AppendStatus::Rejected)
    {
        rejectObservation(result.message,
                          observation.roundTripMilliseconds,
                          endpointDisplayName(observation));
        return;
    }

    emit statusChanged(QStringLiteral(
        "Accepted SNTP observation %1 from %2; last round trip %3 ms.")
        .arg(mEstimator.observationCount())
        .arg(endpointDisplayName(observation))
        .arg(observation.roundTripMilliseconds, 0, 'f', 1));
    publishStatistics();
}

void AudioClockCalibrationWorker::handleSntpRejection(
    const QString& reason, double roundTripMilliseconds)
{
    rejectObservation(reason, roundTripMilliseconds);
}

void AudioClockCalibrationWorker::handleSntpRequestFailure(
    const QString& message)
{
    ++mRejectedObservations;
    emit statusChanged(message);
    publishStatistics();
}

void AudioClockCalibrationWorker::checkAudioContinuity()
{
    if (!mRunning || mStartedSteadyNanoseconds <= 0)
        return;

    drainAudioCallbackPoints();
    if (!mRunning)
        return;

    const qint64 now = steadyNowNanoseconds();

    if (mAudioSource && mAudioSource->error() != QAudio::NoError) {
        invalidateForAudioDiscontinuity(QStringLiteral(
            "The audio backend reported a capture error during calibration."));
        return;
    }

    // This timestamp is written by the audio callback itself, so worker-thread
    // scheduling delays cannot masquerade as a stopped input stream.
    const qint64 lastAudioCallbackNanoseconds = static_cast<qint64>(
        mAudioCallbackCapture.lastCallbackNanoseconds());
    if (lastAudioCallbackNanoseconds <= 0
        || now - lastAudioCallbackNanoseconds
            > kNoAudioDataTimeoutNanoseconds)
    {
        invalidateForAudioDiscontinuity(QStringLiteral(
            "No audio frames were received for more than three seconds. "
            "The device may have stopped, the computer may have slept, or "
            "the input stream may have been interrupted."));
        return;
    }

    processPendingSntpObservations();
    if (now - mStartedSteadyNanoseconds < kContinuityStartupGraceNanoseconds)
        return;

    // The rolling test is deliberately evaluated less frequently than the
    // no-data test. Three failed checks therefore represent a sustained
    // condition rather than three adjacent timer ticks.
    if (mLastRollingContinuityCheckNanoseconds > 0
        && now - mLastRollingContinuityCheckNanoseconds
            < kRollingContinuityCheckIntervalNanoseconds)
        return;
    mLastRollingContinuityCheckNanoseconds = now;

    if (mFrameTimeline.size() < 2)
        return;
    const AudioFrameTimeline::Point& first = mFrameTimeline.front();
    const AudioFrameTimeline::Point& last = mFrameTimeline.back();
    const qint64 spanNanoseconds =
        last.steadyNanoseconds - first.steadyNanoseconds;
    if (spanNanoseconds < kMinimumContinuityWindowNanoseconds)
        return;

    const double frameDelta = last.totalFrames - first.totalFrames;
    const double spanSeconds = double(spanNanoseconds) / 1.0e9;
    const double expectedFrames =
        spanSeconds * static_cast<double>(mNominalSampleRate);
    if (!std::isfinite(frameDelta) || frameDelta <= 0.0
        || !std::isfinite(expectedFrames) || expectedFrames <= 0.0)
    {
        invalidateForAudioDiscontinuity(QStringLiteral(
            "The captured audio-frame timeline became invalid. Calibration "
            "was canceled so an invalid stream cannot be stored as clock error."));
        return;
    }

    // Backend callback buffers may straddle either endpoint of the rolling
    // window. Ignore up to 250 ms of frame-count difference before judging the
    // delivery rate; the SNTP regression still measures the true long-term
    // sample-clock rate without this continuity-only allowance.
    const double rawErrorFrames = std::abs(frameDelta - expectedFrames);
    const double endpointToleranceFrames =
        kEndpointBufferToleranceSeconds
        * static_cast<double>(mNominalSampleRate);
    const double adjustedErrorFrames = std::max(
        0.0, rawErrorFrames - endpointToleranceFrames);
    const double relativeDeviation = adjustedErrorFrames / expectedFrames;
    const double deviationPpm = relativeDeviation * 1.0e6;

    if (relativeDeviation > kSustainedDiscontinuityDeviation) {
        ++mSevereRollingDeviationChecks;
        mDeliveryJitterWarningActive = true;

        if (mSevereRollingDeviationChecks
            >= kRequiredSustainedDiscontinuityChecks)
        {
            invalidateForAudioDiscontinuity(QStringLiteral(
                "A sustained audio-stream discontinuity was detected. The "
                "60-second rolling delivery rate differed from the requested "
                "rate by %1 ppm after buffer-endpoint tolerance in %2 "
                "consecutive checks. Calibration was canceled so the "
                "interruption cannot be stored as sound-card clock error.")
                .arg(deviationPpm, 0, 'f', 0)
                .arg(kRequiredSustainedDiscontinuityChecks));
            return;
        }

        emit statusChanged(QStringLiteral(
            "Audio delivery is substantially uneven (%1 ppm after buffer "
            "tolerance; confirmation %2 of %3). ChronoPulse is continuing "
            "calibration while it verifies whether the condition persists.")
            .arg(deviationPpm, 0, 'f', 0)
            .arg(mSevereRollingDeviationChecks)
            .arg(kRequiredSustainedDiscontinuityChecks));
        return;
    }

    mSevereRollingDeviationChecks = 0;
    if (relativeDeviation > kTemporaryDeliveryJitterDeviation) {
        if (!mDeliveryJitterWarningActive) {
            emit statusChanged(QStringLiteral(
                "Audio delivery was temporarily uneven (%1 ppm after buffer "
                "tolerance). ChronoPulse is continuing calibration while it "
                "verifies that the stream remains continuous.")
                .arg(deviationPpm, 0, 'f', 0));
        }
        mDeliveryJitterWarningActive = true;
        return;
    }

    if (mDeliveryJitterWarningActive) {
        emit statusChanged(QStringLiteral(
            "Audio delivery has returned to its normal buffered range; "
            "calibration is continuing."));
    }
    mDeliveryJitterWarningActive = false;
}

AudioClockCalibrationStatistics
AudioClockCalibrationWorker::calculateStatistics()
{
    qint64 elapsedSeconds = 0;
    if (mStartedSteadyNanoseconds > 0) {
        elapsedSeconds = std::max<qint64>(
            0,
            (steadyNowNanoseconds() - mStartedSteadyNanoseconds)
                / 1'000'000'000LL);
    }
    AudioClockCalibrationStatistics statistics = mEstimator.calculate(
        mRunning,
        mAudioContinuityValid,
        elapsedSeconds,
        mRejectedObservations,
        mAudioDiscontinuities,
        mLastRoundTripMilliseconds);
    statistics.endpointReplacementCount = mEndpointReplacementCount;
    mGradeTracker.apply(&statistics);
    return statistics;
}

void AudioClockCalibrationWorker::publishStatistics()
{
    mLastStatistics = calculateStatistics();
    mHaveLastStatistics = true;
    emit statisticsUpdated(mLastStatistics);
}

void AudioClockCalibrationWorker::publishCachedStatistics()
{
    if (!mHaveLastStatistics) {
        publishStatistics();
        return;
    }

    AudioClockCalibrationStatistics current = mLastStatistics;
    if (mStartedSteadyNanoseconds > 0) {
        current.elapsedSeconds = std::max<qint64>(
            0,
            (steadyNowNanoseconds() - mStartedSteadyNanoseconds)
                / 1'000'000'000LL);
    }
    emit statisticsUpdated(current);
}

void AudioClockCalibrationWorker::publishPeriodicStatus()
{
    if (!mRunning)
        return;

    // Regression and diagnostic calculations are intentionally performed only
    // when observation evidence changes. The one-second UI tick republishes a
    // cached result with an updated elapsed time. Callback capture continues
    // independently even if a calculation briefly occupies this worker loop.
    drainAudioCallbackPoints();
    if (!mRunning)
        return;
    processPendingSntpObservations();
    publishCachedStatistics();
}

void AudioClockCalibrationWorker::rejectObservation(
    const QString& reason,
    double roundTripMilliseconds,
    const QString& serverName)
{
    ++mRejectedObservations;
    if (roundTripMilliseconds > 0.0)
        mLastRoundTripMilliseconds = roundTripMilliseconds;

    if (serverName.trimmed().isEmpty()) {
        emit statusChanged(
            QStringLiteral("Rejected SNTP observation: %1").arg(reason));
    } else {
        emit statusChanged(
            QStringLiteral("Rejected SNTP observation from %1: %2")
                .arg(serverName.trimmed(), reason));
    }
    publishStatistics();
}

void AudioClockCalibrationWorker::invalidateForAudioDiscontinuity(
    const QString& reason)
{
    if (!mRunning)
        return;
    mAudioContinuityValid = false;
    ++mAudioDiscontinuities;
    failAndFinish(reason);
}

void AudioClockCalibrationWorker::cleanup()
{
    mPendingSntpObservations.clear();
    mAudioCallbackCapture.stopAccepting();
    if (mAudioDrainTimer)
        mAudioDrainTimer->stop();
    if (mStatusTimer)
        mStatusTimer->stop();
    if (mContinuityTimer)
        mContinuityTimer->stop();
    if (mSntpClient)
        mSntpClient->stop();

    if (mAudioSource) {
        disconnect(mAudioSource, nullptr, this, nullptr);
        mAudioSource->stop();
    }
}

void AudioClockCalibrationWorker::failAndFinish(const QString& message)
{
    mRunning = false;
    cleanup();
    publishStatistics();
    emit failed(message);
    emitFinishedOnce();
}

void AudioClockCalibrationWorker::emitFinishedOnce()
{
    if (mFinishedEmitted)
        return;
    mFinishedEmitted = true;
    emit finished();
}
