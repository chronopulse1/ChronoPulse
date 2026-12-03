#!/usr/bin/env python3
"""Static regression checks for persistent Input Device gain controls."""
from __future__ import annotations

import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
UI_PATH = ROOT / "MainWindow.ui"
CPP_PATH = ROOT / "MainWindow.cpp"
HEADER_PATH = ROOT / "MainWindow.h"
MIC_API_PATH = ROOT / "MicrophoneControl.h"
AUDIO_WORKER_PATH = ROOT / "AudioWorker.h"


def fail(message: str) -> None:
    raise AssertionError(message)


def widget(root: ET.Element, name: str) -> ET.Element:
    for item in root.iter("widget"):
        if item.get("name") == name:
            return item
    fail(f"Missing UI widget: {name}")


def geometry(item: ET.Element) -> tuple[int, int, int, int]:
    for prop in item.findall("property"):
        if prop.get("name") == "geometry":
            rect = prop.find("rect")
            if rect is None:
                break
            return tuple(int(rect.find(tag).text) for tag in ("x", "y", "width", "height"))
    fail(f"Missing geometry for {item.get('name')}")


def text_property(item: ET.Element) -> str:
    for prop in item.findall("property"):
        if prop.get("name") == "text":
            node = prop.find("string")
            return "" if node is None or node.text is None else node.text
    return ""


def intersects(a: tuple[int, int, int, int], b: tuple[int, int, int, int]) -> bool:
    ax, ay, aw, ah = a
    bx, by, bw, bh = b
    return ax < bx + bw and bx < ax + aw and ay < by + bh and by < ay + ah


def extract_function(source: str, signature: str) -> str:
    start = source.find(signature)
    if start < 0:
        fail(f"Missing function: {signature}")
    brace = source.find("{", start)
    if brace < 0:
        fail(f"Missing opening brace: {signature}")
    depth = 0
    for index in range(brace, len(source)):
        char = source[index]
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
            if depth == 0:
                return source[start:index + 1]
    fail(f"Unterminated function: {signature}")


def main() -> int:
    root = ET.parse(UI_PATH).getroot()

    required = {
        "RescanPushButton",
        "ResetGainDefaultsPushButton",
        "StreamGainHorizontalSlider",
        "MicrophoneGainHorizontalSlider",
        "StreamGainValueLabel",
        "MicrophoneGainValueLabel",
    }
    for name in required:
        widget(root, name)

    reset = widget(root, "ResetGainDefaultsPushButton")
    rescan = widget(root, "RescanPushButton")
    if text_property(reset) != "Reset Defaults":
        fail("Unexpected reset-button caption")

    # MainWindow.ui now owns the Input Setup grid. Verify row/column placement
    # rather than absolute geometry so the page remains high-DPI responsive.
    input_grid = next(
        (layout for layout in root.iter("layout")
         if layout.get("name") == "inputSetupGridLayout"),
        None)
    if input_grid is None:
        fail("Missing Designer inputSetupGridLayout")

    positions: dict[str, tuple[int, int]] = {}
    for item in input_grid.findall("item"):
        child = item.find("widget")
        if child is not None and child.get("name"):
            positions[child.get("name")] = (
                int(item.get("row", "0")), int(item.get("column", "0")))

    if positions.get("RescanPushButton") != (0, 2):
        fail("Rescan must occupy input-grid row 0, column 2")
    if positions.get("ResetGainDefaultsPushButton") != (1, 2):
        fail("Reset Defaults must align below Rescan in row 1, column 2")
    if positions.get("SampleRateLabel") != (1, 0):
        fail("Sample Rate label must remain in row 1, column 0")
    if positions.get("SampleRatesComboBox") != (1, 1):
        fail("Sample Rate selector must remain in row 1, column 1")

    vertical_spacing = input_grid.find(
        "property[@name='verticalSpacing']/number")
    if vertical_spacing is None or int(vertical_spacing.text or "0") < 16:
        fail("Input gain rows need at least 16 px of vertical spacing")

    for slider_name in (
        "StreamGainHorizontalSlider",
        "MicrophoneGainHorizontalSlider",
    ):
        slider = root.find(f".//widget[@name='{slider_name}']")
        if slider is None:
            fail(f"Missing slider: {slider_name}")
        height = slider.find("property[@name='minimumSize']/size/height")
        if height is None or int(height.text or "0") < 32:
            fail(f"{slider_name} needs enough height to avoid handle clipping")

    all_text = "\n".join((node.text or "") for node in root.iter("string"))
    if "Stream Gain (fine)" not in all_text or "Microphone Gain" not in all_text:
        fail("Gain captions are missing")
    if re.search(r"\bVolume\b", all_text, flags=re.IGNORECASE):
        fail("User-facing Input Device text still contains Volume")

    cpp = CPP_PATH.read_text(encoding="utf-8")
    header = HEADER_PATH.read_text(encoding="utf-8")
    mic_api = MIC_API_PATH.read_text(encoding="utf-8")
    worker = AUDIO_WORKER_PATH.read_text(encoding="utf-8")

    required_cpp = (
        "DEFAULT_STREAM_GAIN",
        "DEFAULT_MICROPHONE_GAIN",
        'QStringLiteral("input_stream_gain")',
        'QStringLiteral("input_microphone_gain")',
        "on_ResetGainDefaultsPushButton_clicked",
        "LocalSetAudioInputGain",
        "MicrophoneGainChanged",
        "UpdateGainLevelLabels",
    )
    for token in required_cpp:
        if token not in cpp and token not in header:
            fail(f"Missing gain implementation token: {token}")

    bind_controls = extract_function(
        cpp, "void MainWindow::BindSelectedMicrophoneControls(void)")
    if "requestedGain" not in bind_controls or "MicrophoneGainHorizontalSlider->value()" not in bind_controls:
        fail("Device selection does not apply the saved microphone gain")
    if "SetGain(DEFAULT_MICROPHONE_GAIN)" in bind_controls:
        fail("Device selection still forces the hard-coded microphone default")
    if "setSliderPosition(0)" in bind_controls:
        fail("Unavailable devices still erase the saved microphone gain")
    if "if (!SetGain(requestedGain))" not in bind_controls:
        fail("Device configuration does not apply the saved microphone gain directly")
    if "Only fall back to the hardware value when the requested write" not in bind_controls:
        fail("Device configuration may replace a successful requested gain with hardware read-back")

    callback = extract_function(cpp, "void MainWindow::on_MicrophoneGainChanged(float gain)")
    for token in (
        "displayedGain",
        "MICROPHONE_GAIN_READBACK_TOLERANCE",
        'QStringLiteral("input_microphone_gain")',
    ):
        if token not in callback:
            fail(f"Microphone callback is missing read-back protection: {token}")

    for token in (
        "mPendingMicrophoneGainTarget",
        "mMicrophoneGainApplyGeneration",
        "BeginMicrophoneGainApply",
    ):
        if token in cpp or token in header:
            fail(f"Unnecessary microphone-gain state remains: {token}")

    slider_handler = extract_function(
        cpp, "void MainWindow::on_MicrophoneGainHorizontalSlider_valueChanged(int position)")
    if "SetGain(gain)" not in slider_handler:
        fail("Microphone slider does not apply the requested gain")

    reset_function = extract_function(cpp, "void MainWindow::on_ResetGainDefaultsPushButton_clicked()")
    for token in (
        "DEFAULT_STREAM_GAIN",
        "DEFAULT_MICROPHONE_GAIN",
        'QStringLiteral("input_stream_gain")',
        'QStringLiteral("input_microphone_gain")',
        "emit LocalSetAudioInputGain",
        "SetGain(DEFAULT_MICROPHONE_GAIN)",
    ):
        if token not in reset_function:
            fail(f"Reset function is missing: {token}")

    legacy_tokens = (
        "StreamVolumeHorizontalSlider",
        "MicrophoneVolumeHorizontalSlider",
        "LocalSetAudioInputVolume",
        "SetAudioInputVolume",
        "MicrophoneHasVolume",
        "MicrophoneVolumeChanged",
        "UpdateVolumeLevelLabels",
    )
    app_sources = "\n".join((cpp, header, mic_api, worker, UI_PATH.read_text(encoding="utf-8")))
    for token in legacy_tokens:
        if token in app_sources:
            fail(f"Legacy Volume application identifier remains: {token}")

    for token in ("MicrophoneHasGain", "SetGain", "GetGain"):
        if token not in mic_api:
            fail(f"Microphone-control API is missing {token}")

    version = (ROOT / "ChronoPulseVersion").read_text(encoding="utf-8").strip()
    try:
        version_parts = tuple(int(part) for part in version.replace("-", ".").split("."))
    except ValueError:
        fail(f"Invalid ChronoPulse version: {version!r}")
    if version_parts < (10, 1):
        fail(f"Input gain controls require ChronoPulse 10.1 or newer, found {version!r}")

    print("Input gain controls verification passed.")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except AssertionError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        raise SystemExit(1)
