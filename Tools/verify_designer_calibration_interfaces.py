#!/usr/bin/env python3
"""Verify that all calibration interfaces remain Qt Designer-owned."""
from __future__ import annotations

import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def fail(message: str) -> None:
    print(f"ERROR: {message}", file=sys.stderr)
    raise SystemExit(1)


def parse_ui(name: str) -> ET.Element:
    try:
        return ET.parse(ROOT / name).getroot()
    except (OSError, ET.ParseError) as exc:
        fail(f"Unable to parse {name}: {exc}")


def named(root: ET.Element, tag: str, name: str) -> ET.Element:
    for element in root.iter(tag):
        if element.get("name") == name:
            return element
    fail(f"Missing {tag} {name}")


def widget_names(root: ET.Element) -> set[str]:
    return {item.get("name", "") for item in root.iter("widget")}


def ui_aliases(cpp_name: str) -> set[str]:
    text = (ROOT / cpp_name).read_text(encoding="utf-8")
    return set(re.findall(r"mUi->([A-Za-z_][A-Za-z0-9_]*)", text)) - {"setupUi"}


def page_title(widget: ET.Element) -> str:
    for attribute in widget.findall("attribute"):
        if attribute.get("name") == "title":
            node = attribute.find("string")
            return "" if node is None or node.text is None else node.text
    return ""


def main() -> int:
    calibration = parse_ui("AudioCalibrationWidget.ui")
    playback = parse_ui("PlaybackCalibrationWidget.ui")
    main_ui = parse_ui("MainWindow.ui")

    for filename, root, cpp in (
        ("AudioCalibrationWidget.ui", calibration, "AudioCalibrationWidget.cpp"),
        ("PlaybackCalibrationWidget.ui", playback, "PlaybackCalibrationWidget.cpp"),
    ):
        missing = sorted(ui_aliases(cpp) - widget_names(root))
        if missing:
            fail(f"{cpp} references widgets missing from {filename}: {missing}")

    for name in (
        "AudioCalibrationScrollArea",
        "AudioCalibrationScrollContents",
        "AudioClockCalibrationSetupFrame",
        "AudioClockCalibrationResultsFrame",
        "AudioCalibrationStatusLabel",
        "AudioCalibrationQualityValueLabel",
        "AudioCalibrationSavedValueLabel",
    ):
        named(calibration, "widget", name)

    for name in (
        "PlaybackCalibrationScrollArea",
        "PlaybackCalibrationScrollContents",
        "PlaybackCalibrationFrame",
        "PlaybackCalibrationStatusLabel",
        "PlaybackCalibrationQualityValueLabel",
    ):
        named(playback, "widget", name)

    live_tabs = named(main_ui, "widget", "LiveControlSubTabWidget")
    input_tabs = named(main_ui, "widget", "InputDeviceSubTabWidget")
    live_pages = list(live_tabs.findall("widget"))
    input_pages = list(input_tabs.findall("widget"))
    if [page_title(page) for page in live_pages] != [
        "Live Setup", "Playback Calibration"
    ]:
        fail("MainWindow.ui Live Control subtabs are not in the approved order")
    if [page_title(page) for page in input_pages] != [
        "Input Setup", "Calibration"
    ]:
        fail("MainWindow.ui Input Device subtabs are not in the approved order")
    if live_pages[1].get("class") != "PlaybackCalibrationWidget":
        fail("Playback Calibration page is not the Designer custom widget")
    if input_pages[1].get("class") != "AudioCalibrationWidget":
        fail("Calibration page is not the Designer custom widget")

    main_cpp = (ROOT / "MainWindow.cpp").read_text(encoding="utf-8")
    calibration_cpp = (ROOT / "AudioCalibrationWidget.cpp").read_text(encoding="utf-8")
    playback_cpp = (ROOT / "PlaybackCalibrationWidget.cpp").read_text(encoding="utf-8")

    calibration_header = (ROOT / "AudioCalibrationWidget.h").read_text(encoding="utf-8")
    if "QPointer<" in calibration_header:
        fail("AudioCalibrationWidget must access Designer controls through its generated Ui object")
    for stale_alias in (
        "mServerEdit", "mIntervalCombo", "mMaxRttSpin", "mStartButton",
        "mFinishButton", "mCancelButton", "mResetButton", "mUseCheckBox",
        "mStatusLabel", "mQualityValueLabel",
    ):
        if stale_alias in calibration_header + calibration_cpp:
            fail(f"AudioCalibrationWidget still caches Designer alias {stale_alias}")
    forbidden = {
        "MainWindow.cpp": (
            "new QTabWidget(ui->LiveControlTab)",
            "new QTabWidget(ui->InputSetupTab)",
            "new AudioCalibrationWidget",
            "new PlaybackCalibrationWidget",
            "setParent(liveSetupPage)",
            "setParent(inputPage)",
        ),
        "AudioCalibrationWidget.cpp": (
            "void AudioCalibrationWidget::buildUi",
            "new QFrame",
            "new QGridLayout",
            "new QHBoxLayout",
            "new QVBoxLayout",
        ),
        "PlaybackCalibrationWidget.cpp": (
            "new QScrollArea",
            "new QFrame",
            "new QGridLayout",
            "new QVBoxLayout",
        ),
    }
    sources = {
        "MainWindow.cpp": main_cpp,
        "AudioCalibrationWidget.cpp": calibration_cpp,
        "PlaybackCalibrationWidget.cpp": playback_cpp,
    }
    for filename, tokens in forbidden.items():
        for token in tokens:
            if token in sources[filename]:
                fail(f"{filename} reconstructs Designer UI at runtime: {token}")

    cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    for token in ("AudioCalibrationWidget.ui", "PlaybackCalibrationWidget.ui"):
        if token not in cmake:
            fail(f"CMakeLists.txt is missing {token}")

    for theme_name in ("ChronoPulseTheme.qss", "ChronoPulseLightTheme.qss"):
        theme = (ROOT / "Theme" / theme_name).read_text(encoding="utf-8")
        for token in (
            "AudioCalibrationScrollArea",
            "AudioCalibrationScrollContents",
            "PlaybackCalibrationScrollArea",
            "AudioClockCalibrationSetupFrame",
            "AudioClockCalibrationResultsFrame",
        ):
            if token not in theme:
                fail(f"{theme_name} is missing Designer interface selector {token}")

    print("Designer calibration interface verification passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
