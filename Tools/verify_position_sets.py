#!/usr/bin/env python3
"""Verify the shared 3/5/6/10 watch-position-set architecture."""
from __future__ import annotations

import sys
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def main() -> int:
    definition = (ROOT / "WatchAnalysis/PositionSetDefinition.h").read_text(encoding="utf-8")
    main_cpp = (ROOT / "MainWindow.cpp").read_text(encoding="utf-8")
    radar = (ROOT / "WatchAnalysis/RadarDisplayWidget.cpp").read_text(encoding="utf-8")
    reg_pins = (ROOT / "WatchAnalysis/RegPinsWidget.cpp").read_text(encoding="utf-8")
    dial_trace = (ROOT / "WatchAnalysis/DialPositionTraceWidget.cpp").read_text(encoding="utf-8")
    exporter = (ROOT / "WatchRecords/WatchRecordsSpreadsheetExporter.cpp").read_text(encoding="utf-8")
    ui_path = ROOT / "MainWindow.ui"
    ET.parse(ui_path)
    ui = ui_path.read_text(encoding="utf-8")

    expected_ui = (
        "3 positions",
        "5 positions",
        "6 positions",
        "10 positions",
        "3: DU, CD, CL",
        "5: DU, DD, CL, CD, CU",
        "6: DU, DD, CL, CD, CR, CU",
        "10: DU, DD, CL, CD-, CD, CD+, CR, CU+, CU, CU-",
    )
    for token in expected_ui:
        require(token in ui, f"Position-set UI is missing: {token}")

    for mode in (3, 5, 6, 10):
        require(f"mode == {mode}" in definition,
                f"Supported-mode validation is missing {mode}")
        require(f"        {mode}," in definition,
                f"Definition is missing mode {mode}")

    for token in (
        "combo->addItem(definition.displayName, definition.mode)",
        "combo->findData(normalizedMode)",
        "combo->currentData().toInt",
        "positionSet.positions.contains",
        "QString::number(positionSet.mode)",
        "normalizePositionMode(storedPositionMode, 6)",
    ):
        require(token in main_cpp, f"MainWindow position-set contract is missing: {token}")

    require("positionSetDefinition(mPositionMode).positions" in dial_trace,
            "Dial Trace does not use the shared position-set definition")
    require("const QStringList positions = positionSet.positions" in radar,
            "Radar Display does not use the active shared position set")
    require("if (positionSet.supportsDvmPhi)" in radar,
            "Radar Display does not suppress unsupported DVm/Phi calculations")
    require("not computed for the %1-position set" in radar,
            "Radar Display does not explain unavailable DVm/Phi")
    require("definition.supportsRegPinsRecommendation" in reg_pins,
            "Reg Pins does not use the shared capability flag")
    require("regPinsUnavailableReason" in reg_pins,
            "Reg Pins does not display the shared non-computation reason")
    require("const QStringList includedPositions = positionSet.positions" in exporter,
            "Spreadsheet export does not use the active shared position set")
    require("if (positionSet.supportsDvmPhi)" in exporter,
            "Spreadsheet export does not respect DVm/Phi capability")

    print("PASS: shared 3/5/6/10 position-set architecture verified")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except AssertionError as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        raise SystemExit(1)
