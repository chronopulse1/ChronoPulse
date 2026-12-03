#!/usr/bin/env python3
"""Static checks for recording-specific .wav.cal playback calibration."""

from __future__ import annotations

from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
MAIN_CPP = (ROOT / "MainWindow.cpp").read_text(encoding="utf-8")
MAIN_H = (ROOT / "MainWindow.h").read_text(encoding="utf-8")
SIDECAR_CPP = (ROOT / "RecordingCalibrationSidecar.cpp").read_text(encoding="utf-8")
SIDECAR_H = (ROOT / "RecordingCalibrationSidecar.h").read_text(encoding="utf-8")
CMAKE = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
MAIN_UI = (ROOT / "MainWindow.ui").read_text(encoding="utf-8")
PLAYBACK_UI = (ROOT / "PlaybackCalibrationWidget.ui").read_text(encoding="utf-8")


def require(condition: bool, message: str) -> None:
    if not condition:
        print(f"ERROR: {message}", file=sys.stderr)
        raise SystemExit(1)


def main() -> None:
    for token in (
        "RecordingCalibrationSidecar.h",
        "RecordingCalibrationSidecar.cpp",
        "PlaybackCalibrationWidget.h",
        "PlaybackCalibrationWidget.cpp",
        "PlaybackCalibrationWidget.ui",
    ):
        require(token in CMAKE, f"CMakeLists.txt is missing {token}")

    for token in (
        'return recordingPath + QStringLiteral(".cal")',
        '"ChronoPulseRecordingCalibration"',
        'QStringLiteral("schema_revision")',
        'QStringLiteral("recording_file")',
        'QStringLiteral("recording_size_bytes")',
        'QStringLiteral("nominal_sample_rate_hz")',
        'QStringLiteral("measured_sample_rate_hz")',
        'QStringLiteral("calibration_applied")',
        'QStringLiteral("statistical_95_interval_ppm")',
        'QStringLiteral("statistical_95_degrees_of_freedom")',
        'QStringLiteral("estimated_uncertainty_ppm")',
        'QStringLiteral("temporal_stability_ppm")',
        'QStringLiteral("provider_agreement_ppm")',
        'QStringLiteral("qualified_independent_providers")',
        'QStringLiteral("calibration_id")',
        'QStringLiteral("calibration_quality_grade")',
        'QStringLiteral("calibration_quality_score")',
        'QSaveFile sidecar',
        'recordingInfo.fileName()',
        'data.recordingSizeBytes != actualSize',
        'data.nominalSampleRateHz != expectedNominalSampleRateHz',
    ):
        require(token in SIDECAR_CPP, f"sidecar implementation is missing {token}")

    for token in (
        "RecordingCalibrationData",
        "RecordingCalibrationLoadStatus",
        "ValidCalibrated",
        "ValidNominal",
        "Invalid",
        "hasStatistical95Interval",
        "statistical95Ppm",
        "statisticalDegreesOfFreedom",
        "qualityGrade",
        "qualityScore",
        "SchemaRevision = 4",
        "legacyWithoutStabilityAnalysis",
        "hasTemporalStability",
        "hasProviderAgreement",
        "EarliestSchemaRevision = 1",
    ):
        require(token in SIDECAR_H, f"sidecar header is missing {token}")

    for token in (
        'object.contains(QStringLiteral("schema_revision"))',
        'schemaRevision < EarliestSchemaRevision',
        'formatVersion != FormatVersion',
        'unknown fields are ignored',
    ):
        require(token in SIDECAR_CPP,
                f"sidecar compatibility policy is missing {token}")

    for token in (
        "AudioCalibrationSerialization::gradeToken",
        "AudioCalibrationSerialization::tryParseGradeToken",
        "AudioCalibrationSerialization::gradeForCompatibilityScore",
        "AudioCalibrationSerialization::normalizeCompatibilityScore",
        "The explicit grade is authoritative",
        "AudioCalibrationUnits::ppmToSecondsPerDay",
        "AudioCalibrationUnits::sampleRateErrorPpm",
    ):
        require(token in SIDECAR_CPP,
                f"sidecar grade/unit compatibility is missing {token}")
    require("0.0864" not in SIDECAR_CPP,
            "sidecar bypasses the shared ppm conversion")

    playback_widget = (ROOT / "PlaybackCalibrationWidget.cpp").read_text(encoding="utf-8")
    for token in (
        "Valid recording calibration loaded and automatically applied",
        "Nominal WAV rate; sidecar rejected",
        "data.qualityGrade",
        "AudioCalibrationPresentation::qualityLabel",
    ):
        require(token in playback_widget,
                f"PlaybackCalibrationWidget.cpp is missing {token}")
    for token in (
        "Playback Recording Calibration",
        "PlaybackCalibrationScrollArea",
        "PlaybackCalibrationStatistical95ValueLabel",
        "PlaybackCalibrationQualityValueLabel",
    ):
        require(token in PLAYBACK_UI,
                f"PlaybackCalibrationWidget.ui is missing {token}")

    for token in (
        "LiveControlSubTabWidget",
        "Live Setup",
        "Playback Calibration",
        "PlaybackCalibrationPage",
    ):
        require(token in MAIN_UI, f"MainWindow.ui is missing {token}")

    for token in (
        "InitializeLiveControlSubTabs",
        "setTabVisible",
        "LoadPlaybackCalibrationForRecording(playbackPath)",
        "CreateLiveRecordingCalibrationSidecar(fileName)",
        "FinalizeLiveRecordingCalibrationSidecar()",
        "RecordingCalibrationLoadStatus::ValidCalibrated",
        "mPlaybackCalibration.data.measuredSampleRateHz",
        'ui->ModeComboBox->currentText() != ModeStrings[LIVE]',
        'QFileInfo(fileName).suffix().isEmpty()',
        'fileName += QStringLiteral(".wav")',
    ):
        require(token in MAIN_CPP, f"MainWindow.cpp is missing {token}")

    require(
        MAIN_CPP.index("LoadPlaybackCalibrationForRecording(playbackPath)")
        < MAIN_CPP.index("PrepareMeasurementRun();", MAIN_CPP.index("void MainWindow::PlaybackStart")),
        "playback sidecar must load before detector/analytics preparation",
    )

    effective_start = MAIN_CPP.index("double MainWindow::EffectiveSampleRate")
    effective_end = MAIN_CPP.index("void MainWindow::DeferredInit", effective_start)
    effective = MAIN_CPP[effective_start:effective_end]
    require("ModeStrings[LIVE]" in effective,
            "Live calibration path is missing from EffectiveSampleRate")
    require("ModeStrings[PLAYBACK]" in effective,
            "Playback calibration path is missing from EffectiveSampleRate")
    require("mAudioCalibrationController->selectedCalibration()" in effective,
            "Live calibration must come from the extracted controller")
    require("calibration.measuredSampleRate" in effective,
            "Live calibration must preserve the selected fractional rate")
    require("mPlaybackCalibration.data.measuredSampleRateHz" in effective,
            "playback must use the recording-sidecar measured rate")

    for token in (
        "mActiveRecordingPath",
        "mActiveRecordingCalibration",
        "mPlaybackCalibration",
        "mPlaybackRecordingPath",
    ):
        require(token in MAIN_H, f"MainWindow.h is missing {token}")

    print("Recording calibration sidecar verification passed.")


if __name__ == "__main__":
    main()
