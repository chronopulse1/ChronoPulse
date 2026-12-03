#!/usr/bin/env python3
"""Static regression checks for the Reg Pins analysis tab."""
from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MAIN = ROOT / "MainWindow.cpp"
HEADER = ROOT / "MainWindow.h"
CMAKE = ROOT / "CMakeLists.txt"
DEFINITIONS = ROOT / "WatchAnalysis" / "PositionSetDefinition.h"
WIDGET = ROOT / "WatchAnalysis" / "RegPinsWidget.cpp"
WIDGET_HEADER = ROOT / "WatchAnalysis" / "RegPinsWidget.h"
PLOT = ROOT / "WatchAnalysis" / "RegPinsPlotWidget.cpp"
PLOT_HEADER = ROOT / "WatchAnalysis" / "RegPinsPlotWidget.h"


def fail(message: str) -> None:
    raise AssertionError(message)


def result(dial_min: float, dial_max: float,
           vertical_min: float, vertical_max: float) -> str:
    if dial_min <= vertical_max and vertical_min <= dial_max:
        return "proper"
    if dial_min > vertical_max:
        gap = dial_min - vertical_max
        return "close" if gap > 2.0 else "within"
    gap = vertical_min - dial_max
    return "open" if gap > 2.0 else "within"


def main() -> int:
    for path in (DEFINITIONS, WIDGET, WIDGET_HEADER, PLOT, PLOT_HEADER):
        if not path.is_file():
            fail(f"Missing Reg Pins source file: {path.relative_to(ROOT)}")

    main_source = MAIN.read_text(encoding="utf-8")
    header_source = HEADER.read_text(encoding="utf-8")
    cmake_source = CMAKE.read_text(encoding="utf-8")
    definitions_source = DEFINITIONS.read_text(encoding="utf-8")
    widget_source = WIDGET.read_text(encoding="utf-8")
    plot_source = PLOT.read_text(encoding="utf-8")
    plot_header_source = PLOT_HEADER.read_text(encoding="utf-8")

    required_main_tokens = (
        '#include "RegPinsWidget.h"',
        'mRegPinsWidget = new RegPinsWidget',
        'mRegPinsWidget->setPositionMode(mCurrentPositionMode)',
        'mRegPinsWidget, QStringLiteral("Reg Pins")',
        'mRegPinsWidget->setActiveWatch(watchId, description)',
        'current == mRegPinsWidget',
        'mRegPinsWidget->refresh()',
        'mRegPinsWidget->applyThemeColors()',
        'mRegPinsWidget->setPositionMode(positionMode)',
    )
    for token in required_main_tokens:
        if token not in main_source:
            fail(f"MainWindow integration is missing: {token}")

    if "class RegPinsWidget;" not in header_source or "mRegPinsWidget=nullptr" not in header_source:
        fail("MainWindow header does not own the Reg Pins widget")

    for relative in (
        "WatchAnalysis/PositionSetDefinition.h",
        "WatchAnalysis/RegPinsPlotWidget.h",
        "WatchAnalysis/RegPinsPlotWidget.cpp",
        "WatchAnalysis/RegPinsWidget.h",
        "WatchAnalysis/RegPinsWidget.cpp",
    ):
        if relative not in cmake_source:
            fail(f"CMake target is missing {relative}")

    radar_position = main_source.find('mRadarDisplayWidget, QStringLiteral("Radar Display")')
    reg_position = main_source.find('mRegPinsWidget, QStringLiteral("Reg Pins")')
    dial_position = main_source.find('mDialPositionTraceWidget, QStringLiteral("Dial Trace")')
    total_position = main_source.find('mTotalTraceWidget, QStringLiteral("Total Trace")')
    if min(radar_position, dial_position, total_position, reg_position) < 0 or not (
        radar_position < dial_position < total_position < reg_position
    ):
        fail("Reg Pins must follow Dial Trace and Total Trace")

    for mode in (3, 5, 6, 10):
        if f"        {mode}," not in definitions_source:
            fail(f"Missing central {mode}-position definition")

    for token in (
        'QStringLiteral("DU"), QStringLiteral("CD"), QStringLiteral("CL")',
        'QStringLiteral("DU"), QStringLiteral("DD"), QStringLiteral("CL"),\n          QStringLiteral("CD"), QStringLiteral("CU")',
        'QStringLiteral("CD-"), QStringLiteral("CD"), QStringLiteral("CD+")',
        'supportsRegPinsRecommendation',
        'supportsDvmPhi',
        'regulator-pin method requires both DU and DD',
    ):
        if token not in definitions_source:
            fail(f"Position-set analytical contract is missing: {token}")

    for token in (
        "WatchAnalysis::normalizePositionMode(positionMode, 6)",
        "WatchAnalysis::positionSetDefinition(mPositionMode).positions",
        "WatchAnalysis::positionSetDefinition(mPositionMode).horizontalPositions",
        "WatchAnalysis::positionSetDefinition(mPositionMode).verticalPositions",
        "definition.supportsRegPinsRecommendation",
        "AnalysisResult::NotComputed",
        "Reg Pins not computed for the %1-position set",
        "two-position Dial range is unavailable",
        "Incomplete %1-position analysis",
        "Complete %1-position analysis.",
    ):
        if token not in widget_source:
            fail(f"3/5/6/10-position Reg Pins support is missing: {token}")

    decision_tokens = (
        "dial.minimum <= vertical.maximum && vertical.minimum <= dial.maximum",
        "gap <= 2.0",
        "Regulator pins need to be closed",
        "Regulator pins need to be opened",
        "Regulator pins appear properly adjusted",
    )
    for token in decision_tokens:
        if token not in widget_source:
            fail(f"Decision logic is missing: {token}")

    expected_cases = {
        (1.0, 4.0, 3.0, 7.0): "proper",
        (5.0, 7.0, 3.0, 3.0): "within",
        (5.1, 7.0, 3.0, 3.0): "close",
        (-5.0, -3.1, -1.0, 2.0): "open",
        (-5.0, -3.0, -1.0, 2.0): "within",
    }
    for values, expected in expected_cases.items():
        actual = result(*values)
        if actual != expected:
            fail(f"Decision boundary failed for {values}: {actual} != {expected}")

    for token in (
        "setPositionLabels",
        "mDialPositionLabel",
        "mVerticalPositionLabel",
    ):
        if token not in plot_source and token not in plot_header_source:
            fail(f"Dynamic Reg Pins plot labels are missing: {token}")

    if 'QStringLiteral("Reg_Pins.png")' not in widget_source:
        fail("Reg Pins image export is missing its default filename")
    if "mExportContentWidget->grab().save" not in widget_source:
        fail("Reg Pins image export does not capture the analysis content")

    print("PASS: Reg Pins 3/5/6/10-position integration and decision logic verified")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except AssertionError as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        raise SystemExit(1)
