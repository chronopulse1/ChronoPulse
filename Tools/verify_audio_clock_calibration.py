#!/usr/bin/env python3
"""Static and numerical checks for ChronoPulse audio-clock calibration."""

from __future__ import annotations

from pathlib import Path
import random
import sys

ROOT = Path(__file__).resolve().parents[1]


def text(relative: str) -> str:
    return (ROOT / relative).read_text(encoding="utf-8")


MAIN_CPP = text("MainWindow.cpp")
MAIN_H = text("MainWindow.h")
WIDGET_CPP = text("AudioCalibrationWidget.cpp")
WIDGET_H = text("AudioCalibrationWidget.h")
WIDGET_UI = text("AudioCalibrationWidget.ui")
PLAYBACK_UI = text("PlaybackCalibrationWidget.ui")
MAIN_UI = text("MainWindow.ui")
CONTROLLER_CPP = text("AudioCalibrationController.cpp")
CONTROLLER_H = text("AudioCalibrationController.h")
STORE_CPP = text("AudioCalibrationStore.cpp")
WORKER_CPP = text("AudioClockCalibrationWorker.cpp")
WORKER_H = text("AudioClockCalibrationWorker.h")
CALLBACK_CAPTURE_H = text("AudioCallbackCapture.h")
CALLBACK_CAPTURE_CPP = text("AudioCallbackCapture.cpp")
CAPTURE_QUEUE_H = text("AudioCapturePointQueue.h")
SNTP_CPP = text("SntpClient.cpp")
SNTP_H = text("SntpClient.h")
PROVIDER_CONFIG_H = text("SntpProviderConfiguration.h")
PROVIDER_CONFIG_CPP = text("SntpProviderConfiguration.cpp")
ESTIMATOR_CPP = text("AudioClockCalibrationEstimator.cpp")
ESTIMATOR_H = text("AudioClockCalibrationEstimator.h")
TYPES_H = text("AudioClockCalibrationTypes.h")
POLICY_H = text("AudioCalibrationPolicy.h")
POLICY_CPP = text("AudioCalibrationPolicy.cpp")
PRESENTATION_H = text("AudioCalibrationPresentation.h")
PRESENTATION_CPP = text("AudioCalibrationPresentation.cpp")
SERIALIZATION_H = text("AudioCalibrationSerialization.h")
SERIALIZATION_CPP = text("AudioCalibrationSerialization.cpp")
UNITS_H = text("AudioCalibrationUnits.h")
SIDECAR_H = text("RecordingCalibrationSidecar.h")
SIDECAR_CPP = text("RecordingCalibrationSidecar.cpp")
PLAYBACK_CPP = text("PlaybackCalibrationWidget.cpp")
CMAKE = text("CMakeLists.txt")


def require(condition: bool, message: str) -> None:
    if not condition:
        print(f"ERROR: {message}", file=sys.stderr)
        raise SystemExit(1)


def numerical_regression_check() -> None:
    """Reproduce the estimator slope with a known -25 ppm sample clock."""
    nominal = 48_000.0
    actual = 47_998.8
    random.seed(109)
    observations: list[tuple[float, float]] = []
    constant_delivery_latency = 0.041

    for seconds in range(0, 12 * 3600 + 1, 60):
        reference = 3_990_000_000.0 + seconds
        timing_noise = random.gauss(0.0, 0.0015)
        frame = (seconds + constant_delivery_latency + timing_noise) * actual
        observations.append((reference, frame))

    x0, y0 = observations[0]
    xs = [x - x0 for x, _ in observations]
    ys = [y - y0 for _, y in observations]
    n = float(len(observations))
    sx = sum(xs)
    sy = sum(ys)
    sxx = sum(x * x for x in xs)
    sxy = sum(x * y for x, y in zip(xs, ys))
    slope = (n * sxy - sx * sy) / (n * sxx - sx * sx)
    ppm = (slope / nominal - 1.0) * 1_000_000.0

    require(abs(slope - actual) < 0.01,
            f"regression recovered {slope}, expected {actual}")
    require(abs(ppm + 25.0) < 0.25,
            f"regression recovered {ppm} ppm, expected -25 ppm")


def student_t_95_check() -> None:
    for token in (
        "12.7062047364L",
        "3.1824463053L",
        "2.3060041352L",
        "2.0484071418L",
        "2.0422724563L",
        "twoSided95StudentTCritical(degreesOfFreedom)",
    ):
        require(token in ESTIMATOR_CPP,
                f"Student's t implementation is missing {token}")
    require("1.96L * slopeStandardError" not in ESTIMATOR_CPP,
            "small-sample intervals must not use a fixed 1.96 multiplier")


def verify_architecture() -> None:
    for token in (
        "AudioCalibrationRecord.h",
        "AudioCalibrationPolicy.cpp",
        "AudioCalibrationPresentation.cpp",
        "AudioCalibrationSerialization.cpp",
        "AudioCalibrationUnits.h",
        "AudioCalibrationGradeTracker.cpp",
        "AudioCalibrationComparison.cpp",
        "AudioCalibrationRecordValidation.cpp",
        "AudioCalibrationHistoryDialog.cpp",
        "SntpProviderIdentity.cpp",
        "SntpProviderConfiguration.cpp",
        "AudioCalibrationStore.cpp",
        "AudioCalibrationWidget.cpp",
        "AudioCalibrationWidget.ui",
        "AudioCalibrationController.cpp",
        "AudioClockCalibrationTypes.h",
        "AudioClockCalibrationEstimator.cpp",
        "SntpClient.cpp",
        "AudioClockCalibrationWorker.cpp",
        "PlaybackCalibrationWidget.ui",
        "Qt${QT_VERSION_MAJOR}::Network",
    ):
        require(token in CMAKE, f"CMakeLists.txt is missing {token}")

    # MainWindow is now a thin host bridge, not the calibration implementation.
    for token in (
        "std::unique_ptr<AudioCalibrationController>",
        "QPointer<AudioCalibrationWidget>",
        "RefreshAudioCalibrationSelection",
        "UpdateAudioCalibrationHostState",
        "mAudioCalibrationController->selectedCalibration()",
    ):
        require(token in MAIN_H + MAIN_CPP,
                f"MainWindow calibration bridge is missing {token}")

    forbidden_mainwindow_tokens = (
        "mAudioCalibrationServerEdit",
        "mAudioCalibrationStatusLabel",
        "mAudioCalibrationWorker",
        "mAudioCalibrationThread",
        "mSelectedCalibratedSampleRate",
        "ResetCurrentAudioCalibration",
        "SaveCurrentAudioCalibration",
        "AudioCalibrationStorageKey",
        "QHostInfo::lookupHost",
        "QUdpSocket",
        "twoSided95StudentTCritical",
    )
    for token in forbidden_mainwindow_tokens:
        require(token not in MAIN_CPP + MAIN_H,
                f"MainWindow still owns extracted responsibility: {token}")

    for token in (
        "startRequested",
        "finishRequested",
        "cancelRequested",
        "resetRequested",
        "useCalibrationChanged",
        "preferencesChanged",
        "setStatistics",
        "setStoredCalibration",
        "setStopping",
        "!mRunning && mHostIdle && mStoredRecord.valid",
        "Calibration Running…",
        "Statistical accuracy",
        "Network accuracy",
        "Timebase accuracy",
        "Rate Error impact",
        "Calibration grade",
        "AudioCalibrationRateAllowanceValueLabel",
        "AudioCalibrationLimitingFactorValueLabel",
        "AudioCalibrationNextGradeValueLabel",
        "AudioCalibrationProvidersPlainTextEdit",
        "AudioCalibrationRestoreDefaultProvidersButton",
        "providerServers",
    ):
        require(token in WIDGET_H + WIDGET_CPP + WIDGET_UI,
                f"AudioCalibrationWidget is missing {token}")

    for token in (
        "AudioCalibrationStore",
        "std::unique_ptr<AudioCalibrationStore>",
        "QThread",
        "startCalibration",
        "finishAndApply",
        "resetCalibration",
        "setCalibrationEnabled",
        "shutdownAndWait",
        "selectedCalibrationChanged",
        "requestReloadAudioDevices",
        "mRunning = false",
        "mWidget->setStopping(true)",
        "mWidget->clearSessionResults()",
        "mStatistics = {};",
        "mWidget->setHostIdle(idle)",
    ):
        require(token in CONTROLLER_H + CONTROLLER_CPP,
                f"AudioCalibrationController is missing {token}")

    require("new AudioClockCalibrationWorker" in CONTROLLER_CPP,
            "controller must create the worker")
    require("moveToThread(thread)" in CONTROLLER_CPP,
            "controller must move the worker to its dedicated thread")
    require("QThread::terminate" not in CONTROLLER_CPP + WORKER_CPP,
            "calibration shutdown must remain cooperative")
    require("thread->wait();" not in CONTROLLER_CPP,
            "calibration shutdown must not contain an unbounded wait")
    require("thread->wait(gracefulTimeout)" in CONTROLLER_CPP,
            "calibration shutdown is missing its requested bounded wait")
    require("thread->wait(finalGraceTimeout)" in CONTROLLER_CPP,
            "calibration shutdown is missing its bounded final grace wait")
    require("thread->setParent(nullptr)" in CONTROLLER_CPP,
            "a stalled calibration thread must be isolated from controller ownership")
    require("isolating the session to keep shutdown bounded" in CONTROLLER_CPP,
            "calibration shutdown is missing its bounded isolation diagnostic")

    # The worker owns audio continuity only; network protocol and regression
    # must stay in their dedicated collaborators.
    for token in (
        "SntpClient",
        "AudioClockCalibrationEstimator",
        "mTotalFrames = static_cast<quint64>(point.totalFrames)",
        "framePositionAt",
        "checkAudioContinuity",
        "invalidateForAudioDiscontinuity",
        "mEstimator.appendObservation",
    ):
        require(token in WORKER_CPP + WORKER_H,
                f"audio worker is missing {token}")

    callback_sources = (
        CALLBACK_CAPTURE_H + CALLBACK_CAPTURE_CPP + CAPTURE_QUEUE_H
    )
    for token in (
        "QSpan<const float>",
        "mAudioSource->start(",
        "captureAudioCallback",
        "drainAudioCallbackPoints",
        "Qt::PreciseTimer",
        "mAudioCallbackCapture.lastCallbackNanoseconds()",
        "publishCachedStatistics",
    ):
        require(token in WORKER_CPP + WORKER_H,
                f"callback-based calibration capture is missing {token}")
    for token in (
        "mTotalFrames.fetch_add",
        "mPoints.push",
        "std::memory_order_release",
        "single-producer/single-consumer",
        "Capacity = 16'384",
    ):
        require(token in callback_sources,
                f"lock-free callback bridge is missing {token}")
    for forbidden in (
        "mAudioDevice",
        "QIODevice::readyRead",
        "readAll()",
        "ring buffer filled during calibration",
    ):
        require(forbidden not in WORKER_CPP + WORKER_H,
                f"legacy QIODevice capture path remains: {forbidden}")
    require("QT_VERSION VERSION_LESS 6.11" in CMAKE,
            "callback capture must enforce its Qt 6.11 minimum")
    require("QMutex" not in callback_sources
            and "std::mutex" not in callback_sources,
            "the soft-real-time callback bridge must remain lock-free")
    for token in (
        "kProgressHistoryNanoseconds = 65'000'000'000LL",
        "kMinimumContinuityWindowNanoseconds = 55'000'000'000LL",
        "kRollingContinuityCheckIntervalNanoseconds = 10'000'000'000LL",
        "kEndpointBufferToleranceSeconds = 0.250",
        "kTemporaryDeliveryJitterDeviation = 0.02",
        "kSustainedDiscontinuityDeviation = 0.05",
        "kRequiredSustainedDiscontinuityChecks = 3",
        "Audio delivery was temporarily uneven",
        "A sustained audio-stream discontinuity was detected",
        "mSevereRollingDeviationChecks",
    ):
        require(token in WORKER_CPP + WORKER_H,
                f"persistence-based continuity policy is missing {token}")
    require("kMaximumRollingRateDeviation" not in WORKER_CPP,
            "legacy single-window 0.5% continuity cancellation remains")

    # Keep the worker/estimator integration signatures synchronized. The
    # resolved hostname/address identity is the fixed-effects key and must be
    # forwarded by every accepted observation.
    for token in (
        "observation.roundTripMilliseconds,\n            observation.providerIdentity",
        "endpointIdentity,\n            observation.endpointReplacementCount",
        "const QString& serverName = QString()",
        "Rejected SNTP observation from %1: %2",
    ):
        require(token in WORKER_CPP + WORKER_H,
                f"worker/estimator integration is missing {token}")

    for forbidden in (
        "QUdpSocket",
        "QHostInfo::lookupHost",
        "qToBigEndian",
        "qFromBigEndian",
        "twoSided95StudentTCritical",
        "weightedResidualSquares",
        "slopeStandardError",
        "minimumRttByEndpoint",
        "Huber IRLS",
        "usingWarmStart",
    ):
        require(forbidden not in WORKER_CPP + WORKER_H,
                f"worker still contains extracted logic: {forbidden}")

    for token in (
        "QHostInfo::lookupHost",
        "QUdpSocket",
        "packet.mid(24, 8) != mTransmitToken",
        "advanceProviderForCycle",
        "exhaustCycle",
        "No usable SNTP response was obtained",
        "kRequestTimeoutMilliseconds = 3'000",
        "adaptiveQueryIntervalSeconds",
        "rotateScheduledProviderAfterSuccess",
        "mSteadyStateQueryIntervalSeconds",
        "const QStringList& providerServers",
        "it never appends hidden providers",
    ):
        require(token in SNTP_CPP + SNTP_H,
                f"SntpClient is missing {token}")
    for token in (
        'QStringLiteral("time.google.com")',
        'QStringLiteral("time.cloudflare.com")',
        'QStringLiteral("pool.ntp.org")',
        'QStringLiteral("time.windows.com")',
        "kMaximumProviders = 16",
        "ValidationResult",
        "defaultProviders",
        "splitText",
        "toText",
        "validate",
    ):
        require(token in PROVIDER_CONFIG_H + PROVIDER_CONFIG_CPP,
                f"provider configuration is missing {token}")
    for hidden_default in (
        'QStringLiteral("time.google.com")',
        'QStringLiteral("time.cloudflare.com")',
        'QStringLiteral("pool.ntp.org")',
        'QStringLiteral("time.windows.com")',
    ):
        require(hidden_default not in SNTP_CPP,
                "SntpClient still appends a hidden hard-coded provider")
    require("QHostInfo::fromName" not in SNTP_CPP,
            "SntpClient must not use blocking DNS")
    rotation_body = SNTP_CPP.split(
        "void SntpClient::rotateScheduledProviderAfterSuccess()", 1)[1].split(
            "void SntpClient::exhaustCycle", 1)[0]
    require("resolveCurrentServer();" not in rotation_body,
            "successful server rotation must wait for the next scheduled poll")
    require("sendQuery();" not in rotation_body,
            "successful server rotation must not send an unscheduled query")

    for token in (
        "appendObservation",
        "calculate(",
        "weightedResidualSquares",
        "slopeStandardError",
        "minimumRttByEndpoint",
        "applyHuberReweighting",
        "usingWarmStart",
        "statistical95Ppm",
        "networkFloorPpm",
        "AudioCalibrationPolicy::assess",
    ):
        require(token in ESTIMATOR_CPP + ESTIMATOR_H,
                f"estimator is missing {token}")

    require("processedUSecs" not in WORKER_CPP,
            "calibration must count frames, not use processedUSecs()")
    require("EffectiveSampleRateRounded" not in MAIN_CPP + MAIN_H,
            "fractional calibrated sample rates must not be rounded")

    # Guard the architectural objective itself: future edits must not quietly
    # fold networking/statistics back into the worker or calibration state back
    # into MainWindow. These are generous ceilings, not style targets.
    require(len(WORKER_CPP.splitlines()) < 725,
            "AudioClockCalibrationWorker has grown beyond its focused role")
    require(len(CONTROLLER_CPP.splitlines()) < 850,
            "AudioCalibrationController has grown beyond its orchestration role")
    require(MAIN_CPP.count("AudioCalibration") < 70,
            "MainWindow is accumulating calibration implementation details again")


def verify_behavior_and_persistence() -> None:
    for token in (
        'QStringLiteral("measured_sample_rate")',
        'QStringLiteral("statistical_95_interval_ppm")',
        'QStringLiteral("statistical_95_degrees_of_freedom")',
        'QStringLiteral("uncertainty_ppm")',
        'QStringLiteral("network_uncertainty_floor_ppm")',
        'QStringLiteral("effective_observations")',
        'QStringLiteral("quality_score")',
        'QStringLiteral("quality_grade")',
        'QStringLiteral("enabled")',
        'QStringLiteral("configured_servers")',
        "removeApplicationSetting",
    ):
        require(token in STORE_CPP,
                f"calibration persistence is missing {token}")

    for token in (
        'QStringLiteral("audio_clock_ntp_servers")',
        'QStringLiteral("audio_clock_ntp_server")',
        "SntpProviderConfiguration::defaultProviders",
        "SntpProviderConfiguration::validate",
        "mSessionServers",
    ):
        require(token in CONTROLLER_CPP + CONTROLLER_H,
                f"configurable provider persistence is missing {token}")

    for token in (
        "mStore->remove",
        "mStatistics = {}",
        "mSelectedRecord = {}",
        "clearSessionResults",
        "setStoredCalibration(mSelectedRecord)",
    ):
        require(token in CONTROLLER_CPP,
                f"Reset Calibration does not clear {token}")

    require("bool WatchDatabase::removeApplicationSetting" in
            text("WatchRecords/WatchDatabase.cpp"),
            "WatchDatabase does not explicitly remove calibration records")

    for token in (
        "EffectiveSampleRate()",
        "mCfg.sample_rate     = EffectiveSampleRate();",
        "mAnalytics.setSampleRate(EffectiveSampleRate());",
        "SoundScopeCfg.sample_rate_hz = EffectiveSampleRate();",
        "mBeatScopeAdapter.reset(EffectiveSampleRate());",
        "mAdvancedEventScopeAdapter.setSampleRateHz(EffectiveSampleRate());",
        "mSignalScopeAdapter.setSampleRateHz(EffectiveSampleRate()",
        "mEventScopeTicker->SetSampleRate(EffectiveSampleRate());",
    ):
        require(token in MAIN_CPP,
                f"fractional calibration application is missing {token}")

    for token in (
        "Input device selection changed; calibration was canceled.",
        "Sample-rate selection changed; calibration was canceled.",
        "Audio devices changed; calibration was canceled.",
    ):
        require(token in MAIN_CPP,
                f"selection/endpoint safety is missing: {token}")

    # Exact same user-facing device name is passed from the Input Setup combo
    # into the controller, worker status, stored record, and sidecar snapshot.
    for token in (
        "ui->InputDeviceComboBox->currentText().trimmed()",
        "mAudioCalibrationController->setSelection(",
        "mSessionDisplayName",
        "worker->start(device, displayName, rate, providerServers,",
        "device_description",
    ):
        require(token in MAIN_CPP + CONTROLLER_CPP + STORE_CPP,
                f"device display-name consistency is missing {token}")


def verify_ui_and_theme() -> None:
    # The calibration and playback presentations are Designer-owned. C++ may
    # wire state and signals, but must not construct their controls or layouts.
    for token in (
        "AudioClockCalibrationSetupFrame",
        "AudioClockCalibrationResultsFrame",
        "AudioCalibrationStatusLabel",
        "AudioCalibrationQualityValueLabel",
        "storedCalibrationGap",
        "Ready to calibrate.",
        "calibrationButtonLayout",
        "Time providers",
        "One per line. The first is preferred",
        "Restore Default Providers",
    ):
        require(token in WIDGET_UI,
                f"AudioCalibrationWidget.ui is missing {token}")

    for forbidden in (
        "void AudioCalibrationWidget::buildUi",
        "new QFrame",
        "new QGridLayout",
        "new QHBoxLayout",
        "new QVBoxLayout",
    ):
        require(forbidden not in WIDGET_CPP,
                f"Calibration UI must remain Designer-owned: {forbidden}")

    status_pos = WIDGET_UI.index("AudioCalibrationStatusLabel")
    button_pos = WIDGET_UI.index("calibrationButtonLayout", status_pos)
    require(status_pos < button_pos,
            "status panel must remain above calibration buttons")

    for token in (
        "LiveControlSubTabWidget",
        "LiveControlSetupPage",
        "PlaybackCalibrationPage",
        "InputDeviceSubTabWidget",
        "InputDeviceInputSetupPage",
        "AudioClockCalibrationPage",
    ):
        require(token in MAIN_UI, f"MainWindow.ui is missing {token}")
    for forbidden in (
        "new QTabWidget(ui->LiveControlTab)",
        "new PlaybackCalibrationWidget",
        "new QTabWidget(ui->InputSetupTab)",
        "new AudioCalibrationWidget",
        "setParent(liveSetupPage)",
        "setParent(inputPage)",
    ):
        require(forbidden not in MAIN_CPP,
                f"nested calibration tabs must remain Designer-owned: {forbidden}")

    for theme_name in ("ChronoPulseTheme.qss", "ChronoPulseLightTheme.qss"):
        theme = text(f"Theme/{theme_name}")
        for token in (
            "InputDeviceSubTabWidget",
            "AudioClockCalibrationSetupFrame",
            "AudioClockCalibrationResultsFrame",
            'calibrationRunning="true"',
            "QLabel#AudioCalibrationStatusLabel[calibrationRunning",
            'qualityBand="collecting"',
            'qualityBand="operational"',
            'qualityBand="precision"',
            'qualityBand="reference"',
        ):
            require(token in theme, f"{theme_name} is missing {token}")

    for token in (
        "PlaybackCalibrationScrollArea",
        "PlaybackCalibrationFrame",
        "playbackResultGrid",
        "PlaybackCalibrationQualityValueLabel",
        "PlaybackCalibrationDeviceValueLabel",
    ):
        require(token in PLAYBACK_UI,
                f"PlaybackCalibrationWidget.ui is missing {token}")
    for forbidden in (
        "new QScrollArea",
        "new QFrame",
        "new QGridLayout",
        "new QVBoxLayout",
    ):
        require(forbidden not in text("PlaybackCalibrationWidget.cpp"),
                f"Playback UI must remain Designer-owned: {forbidden}")


def verify_quality_and_types() -> None:
    for token in (
        "kRequiredConsecutiveObservations = 3",
        "const QVector<int> observationIndices = allObservationIndices()",
        "std::max(statistical.ppm, network.ppm)",
        "Temporal and provider-specific fits are retained for troubleshooting",
        "All accepted observations contribute from the start of the session",
    ):
        require(token in POLICY_H + POLICY_CPP + ESTIMATOR_H + ESTIMATOR_CPP
                + text("AudioCalibrationGradeTracker.h")
                + text("AudioCalibrationGradeTracker.cpp"),
                f"simplified calibration policy is missing {token}")
    for forbidden in (
        "requiresTemporalStability",
        "maximumEndpointAgreementResolutionPpm",
        "kOperationalConfirmationSeconds",
        "kPrecisionConfirmationSeconds",
        "kReferenceConfirmationSeconds",
        "kWarmupExclusionSeconds",
        "gradeEligibleObservationIndices",
        "warmupExcludedObservations",
        "warmupRemainingSeconds",
    ):
        require(forbidden not in POLICY_H + POLICY_CPP
                + text("AudioCalibrationGradeTracker.h")
                + text("AudioCalibrationGradeTracker.cpp"),
                f"obsolete calibration gate remains: {forbidden}")

    for token in (
        "kOperationalMaximumUncertaintyPpm = 2.5",
        "kPrecisionMaximumUncertaintyPpm = 1.0",
        "kReferenceMaximumUncertaintyPpm = 0.5",
        "kOperationalMinimumSpanSeconds = 2.0 * 3600.0",
        "kPrecisionMinimumSpanSeconds = 4.0 * 3600.0",
        "kReferenceMinimumSpanSeconds = 8.0 * 3600.0",
        "kOperationalMinimumEffectiveObservations = 30.0",
        "kPrecisionMinimumEffectiveObservations = 60.0",
        "kReferenceMinimumEffectiveObservations = 120.0",
        "struct AssessmentInput",
        "Assessment assess(const AssessmentInput& input)",
        "requirements.strictUncertaintyMaximum",
        "Grade::Operational",
        "Grade::Precision",
        "Grade::Reference",
    ):
        require(token in POLICY_H + POLICY_CPP,
                f"policy implementation is missing {token}")

    for token in (
        "gradeToken",
        "tryParseGradeToken",
        "gradeForCompatibilityScore",
        "normalizeCompatibilityScore",
        "return {60, 79}",
        "return {80, 94}",
        "return {95, 100}",
    ):
        require(token in SERIALIZATION_H + SERIALIZATION_CPP,
                f"serialization compatibility implementation is missing {token}")

    for token in (
        "gradeRequirementSummary",
        "qualityLabel",
        "highestOptionalGradeSummary",
        "calibrationOverviewText",
        "AudioCalibrationPolicy::requirementsForGrade",
    ):
        require(token in PRESENTATION_H + PRESENTATION_CPP,
                f"presentation implementation is missing {token}")

    require("AudioCalibrationPresentation::calibrationOverviewText()" in WIDGET_CPP,
            "calibration overview must be generated from policy requirements")
    for stale_text in (
        "Precision normally becomes available after at least four hours",
        "Operational: 2.5 ppm or less after 2 hours",
    ):
        require(stale_text not in WIDGET_UI,
                f"Designer UI duplicates calibration policy text: {stale_text}")

    for token in (
        "kSecondsPerDayPerPpm",
        "ppmToSecondsPerDay",
        "sampleRateErrorPpm",
    ):
        require(token in UNITS_H,
                f"shared calibration units are missing {token}")

    require(not (ROOT / "AudioCalibrationQuality.h").exists(),
            "obsolete AudioCalibrationQuality.h still exists")
    all_calibration_cpp = "\n".join(
        path.read_text(encoding="utf-8")
        for path in ROOT.glob("*.cpp")
        if "Calibration" in path.name or path.name == "MainWindow.cpp"
    )
    for obsolete_reference in (
        '#include "AudioCalibrationQuality.h"',
        "AudioCalibrationQuality::",
    ):
        require(obsolete_reference not in all_calibration_cpp,
                "source still references the obsolete quality monolith")
    require("0.0864" not in all_calibration_cpp,
            "a calibration source file bypasses AudioCalibrationUnits")

    for token in (
        "initializeStatistics",
        "prepareObservations",
        "calculateDelayWeights",
        "fitEndpointInterceptModel",
        "applyHuberReweighting",
        "calculateStatisticalInterval",
        "calculateNetworkAllowance",
        "applyUncertaintyAndAssessment",
        "applyNextGradeProjection",
    ):
        require(token in ESTIMATOR_H + ESTIMATOR_CPP,
                f"estimator decomposition is missing {token}")
    calculate_body = ESTIMATOR_CPP.split(
        "AudioClockCalibrationStatistics AudioClockCalibrationEstimator::calculate(",
        1)[1].split(
            "double AudioClockCalibrationEstimator::median", 1)[0]
    require(len(calculate_body.splitlines()) < 65,
            "AudioClockCalibrationEstimator::calculate is no longer a coordinator")

    for token in (
        "updateSelectionPresentation",
        "updateControlPresentation",
        "updateResultPresentation",
        "updateSessionPresentation",
        "updateSessionEstimatePresentation",
        "updateSessionUncertaintyPresentation",
        "updateGradeProgressPresentation",
        "updateStoredResultPresentation",
        "updateSavedCalibrationPresentation",
    ):
        require(token in WIDGET_H + WIDGET_CPP,
                f"widget decomposition is missing {token}")
    update_ui_body = WIDGET_CPP.split(
        "void AudioCalibrationWidget::updateUi()", 1)[1].split(
            "void AudioCalibrationWidget::updateSelectionPresentation()", 1)[0]
    require(len(update_ui_body.splitlines()) < 12,
            "AudioCalibrationWidget::updateUi is no longer a coordinator")

    for token in (
        "AudioCalibrationGrade qualityGrade",
        "SchemaRevision = 4",
        'QStringLiteral("calibration_quality_grade")',
        "normalizeCompatibilityScore",
        "data.qualityGrade",
    ):
        require(token in SIDECAR_H + SIDECAR_CPP + PLAYBACK_CPP,
                f"explicit recording grade compatibility is missing {token}")

    for token in (
        "AudioCalibrationGrade",
        "AudioCalibrationLimitingFactor",
        "AudioClockCalibrationStatistics",
        "Q_DECLARE_METATYPE(AudioClockCalibrationStatistics)",
        "SntpObservation",
        "Q_DECLARE_METATYPE(SntpObservation)",
        "bool haveStatistical95Interval = false",
        "bool haveUncertainty = false",
        "AudioCalibrationGrade qualityGrade",
        "AudioCalibrationGrade nextQualityGrade",
        "AudioCalibrationLimitingFactor limitingFactor",
        "representativeBestEndpointRoundTripMilliseconds",
        "haveNextGradeProjection",
        "int qualityScore = -1",
    ):
        require(token in TYPES_H,
                f"shared calibration types are missing {token}")

    fractional_tokens = {
        "BeatScope/BeatScopeTypes.h": "double sampleRateHz",
        "AdvEventScope/AdvancedEventScopeTypes.h": "double sampleRateHz",
        "SignalScopes/SignalScopeTypes.h": "double sampleRateHz",
        "EventScopeTicker.h": "SetSampleRate(double",
        "AudioOutputEngine.h": "double sourceSampleRate",
    }
    for relative, token in fractional_tokens.items():
        require(token in text(relative),
                f"{relative} does not preserve fractional sample rates")

    nominal = 48_000.0
    window_seconds = 60.0
    endpoint_tolerance_frames = nominal * 0.250

    transient_error_frames = nominal * 0.100
    transient_deviation = max(
        0.0, transient_error_frames - endpoint_tolerance_frames) \
        / (nominal * window_seconds)
    require(transient_deviation < 0.02,
            "buffer-boundary jitter should not trigger a continuity warning")

    severe_error_frames = nominal * 4.0
    severe_deviation = max(
        0.0, severe_error_frames - endpoint_tolerance_frames) \
        / (nominal * window_seconds)
    require(severe_deviation > 0.05,
            "continuity policy would not detect a sustained multi-second loss")


def main() -> None:
    verify_architecture()
    verify_behavior_and_persistence()
    verify_ui_and_theme()
    verify_quality_and_types()
    student_t_95_check()
    numerical_regression_check()
    require(text("ChronoPulseVersion").strip() == "12.6",
            "ChronoPulseVersion is not 12.6")
    document_names = "\n".join(
        path.name for path in (ROOT / "Documents/SupportingDocuments").iterdir())
    require("AudioCalibrationArchitecture.md" in document_names,
            "architecture documentation is missing")
    require("ChronoPulse_v11.2_ReleaseNotes.md" in document_names,
            "v11.2 release notes are missing")
    print("Audio clock calibration verification passed.")


if __name__ == "__main__":
    main()
