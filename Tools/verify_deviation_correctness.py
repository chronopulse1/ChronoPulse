#!/usr/bin/env python3
"""Static integration checks for the Deviation measurement-epoch contract."""

from pathlib import Path
import sys


ROOT = Path(__file__).resolve().parents[1]
MAIN = (ROOT / "MainWindow.cpp").read_text(encoding="utf-8")
HEADER = (ROOT / "MainWindow.h").read_text(encoding="utf-8")
ANALYTICS = (ROOT / "ChronoAnalytics.cpp").read_text(encoding="utf-8")
MODEL = (ROOT / "DeviationDisplayModel.cpp").read_text(encoding="utf-8")
CMAKE = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
DESIGN = (ROOT / "Documents" / "SupportingDocuments"
          / "DeviationDisplayDesignAndBehavior.md").read_text(encoding="utf-8")
RELEASE_NOTES = (ROOT / "Documents" / "SupportingDocuments"
                 / "ChronoPulse_v12.0_Deviation_Correctness_Fix_ReleaseNotes.md").read_text(
                     encoding="utf-8")

errors: list[str] = []


def require(text: str, where: str, message: str) -> None:
    if text not in where:
        errors.append(message)


def function_body(signature: str, source: str) -> str:
    start = source.find(signature)
    if start < 0:
        errors.append(f"Missing function: {signature}")
        return ""
    brace = source.find("{", start)
    if brace < 0:
        errors.append(f"Missing function body: {signature}")
        return ""

    depth = 0
    for index in range(brace, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[brace + 1:index]
    errors.append(f"Unterminated function body: {signature}")
    return ""


require("enum class MeasurementEpochResetReason", HEADER,
        "measurement reset reasons are not explicit")
require("bool    RestartMeasurementEpoch(", HEADER,
        "central epoch-reset helper is not declared")
require("StopAfterMeasurementEpochRestartFailure", HEADER,
        "automatic reset failure handler is not declared")

epoch_body = function_body("bool MainWindow::RestartMeasurementEpoch(", MAIN)
for text, message in (
    ("RestartPositionCaptureForReset(errorMessage)",
     "epoch reset does not restart database staging/live traces"),
    ("Reset();", "epoch reset does not clear analytics and displays"),
    ("StartMeasurementMonitoring();",
     "epoch reset does not restart no-data monitoring"),
    ("mMeasurementPhaseElapsed.restart();",
     "epoch reset does not restart the measurement timer"),
    ("mOverallMeasurementDurationMs = CurrentOverallMeasurementDurationMs();",
     "epoch reset does not restore the full configured duration"),
    ("mPositionCaptureDurationOverrideMs = -1;",
     "epoch reset leaves a stale capture-duration override"),
):
    require(text, epoch_body, message)

capture_index = epoch_body.find("RestartPositionCaptureForReset(errorMessage)")
analytics_index = epoch_body.find("Reset();")
if capture_index < 0 or analytics_index < 0 or capture_index > analytics_index:
    errors.append("database staging must restart before live analytics are cleared")

no_data_body = function_body("void MainWindow::CheckForNoData()", MAIN)
require("MeasurementEpochResetReason::ExtendedSignalLoss", no_data_body,
        "extended signal loss bypasses the central epoch reset")
require("StopAfterMeasurementEpochRestartFailure", no_data_body,
        "extended-signal-loss reset failure does not stop safely")
if "mAnalytics.reset();" in no_data_body:
    errors.append("extended signal loss still resets analytics independently")

discontinuity_body = function_body(
    "bool MainWindow::ResetAfterAudioDiscontinuity(", MAIN)
require("MeasurementEpochResetReason::AudioDiscontinuity", discontinuity_body,
        "audio discontinuity bypasses the central epoch reset")
require("StopAfterMeasurementEpochRestartFailure", discontinuity_body,
        "audio-discontinuity reset failure does not stop safely")

require("mAnalytics.requiresResetForBph(analyticsBph)", MAIN,
        "material BPH changes are not preflighted")
require("MeasurementEpochResetReason::MaterialBphChange", MAIN,
        "material BPH changes bypass the central epoch reset")
require("return;\n          }\n          // bph<=0", MAIN,
        "stale detector results may continue after a material BPH reset")

display_body = function_body("void MainWindow::UpdateLiveMeasurementDisplay(", MAIN)
current_index = display_body.find("mAnalytics.updateDeviationCurrent(tgr);")
cadence_index = display_body.find(">= DEV_RECORD_INTERVAL_MS")
if current_index < 0:
    errors.append("live current marker is not updated from every complete reading")
elif cadence_index < 0 or current_index > cadence_index:
    errors.append("current marker is incorrectly limited by the 4 Hz histogram cadence")

deviation_display_body = function_body(
    "void MainWindow::UpdateDeviationDisplay(", MAIN)
for text, message in (
    ("constexpr int RateSigmaDecimals = 1;",
     "rate sigma is not displayed to one decimal place"),
    ("constexpr int AmplitudeSigmaDecimals = 1;",
     "amplitude sigma is not displayed to one decimal place"),
    ("RateValueDecimals, RateSigmaDecimals",
     "rate panel bypasses its named display precision"),
    ("AmplitudeValueDecimals, AmplitudeSigmaDecimals",
     "amplitude panel bypasses its named display precision"),
):
    require(text, deviation_display_body, message)

require("void ChronoAnalytics::updateDeviationCurrent", ANALYTICS,
        "current-marker-only analytics update is missing")
require("bool ChronoAnalytics::requiresResetForBph", ANALYTICS,
        "material-BPH reset preflight is missing")

for text, message in (
    ("result.bar_width =",
     "display model does not define one uniform bar width"),
    ("0.5 * static_cast<double>(sourceBinsPerMergedBar)",
     "partial final group is not kept on the common display grid"),
    ("result.total_count += count;",
     "display model does not account for every bar count"),
):
    require(text, MODEL, message)

require("Tests/DeviationNumericalTests.cpp", CMAKE,
        "Deviation numerical tests are not registered with CMake")
require("add_test(NAME DeviationNumericalTests", CMAKE,
        "Deviation numerical CTest is missing")
require("DeviationDisplayModel.cpp", CMAKE,
        "the application target does not include the display model")
require("RestartMeasurementEpoch()", DESIGN,
        "the synchronized measurement-epoch behavior is undocumented")
require("partial final display-bar group", RELEASE_NOTES,
        "historical release notes omit the prior partial-bar correction")

if errors:
    print("Deviation correctness verification FAILED:")
    for error in errors:
        print(f"  - {error}")
    sys.exit(1)

print("Deviation correctness verification passed.")
