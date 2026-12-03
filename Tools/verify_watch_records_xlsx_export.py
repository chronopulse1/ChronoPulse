#!/usr/bin/env python3
"""Static contract checks for the Watch Records XLSX export feature."""

from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def main() -> int:
    cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    widget_h = (ROOT / "WatchRecords/WatchRecordsWidget.h").read_text(encoding="utf-8")
    widget_cpp = (ROOT / "WatchRecords/WatchRecordsWidget.cpp").read_text(encoding="utf-8")
    exporter_h = (ROOT / "WatchRecords/WatchRecordsSpreadsheetExporter.h").read_text(encoding="utf-8")
    exporter_cpp = (ROOT / "WatchRecords/WatchRecordsSpreadsheetExporter.cpp").read_text(encoding="utf-8")

    require("WatchRecords/WatchRecordsSpreadsheetExporter.cpp" in cmake,
            "Spreadsheet exporter source is missing from CMakeLists.txt")
    require("WatchRecords/WatchRecordsSpreadsheetExporter.h" in cmake,
            "Spreadsheet exporter header is missing from CMakeLists.txt")
    require("mExportSpreadsheetButton" in widget_h,
            "Watch Records export button member is missing")
    require("Export Spreadsheet" in widget_cpp,
            "Watch Records export button text is missing")
    require("&WatchRecordsWidget::exportSpreadsheet" in widget_cpp,
            "Watch Records export button is not connected")
    require("Active Watch Record" in widget_cpp and "All Watch Records" in widget_cpp,
            "Active/all export choice is missing")
    require("Excel Workbook (*.xlsx)" in widget_cpp,
            "The save dialog does not enforce .xlsx")
    require("exportActiveWatch" in exporter_h and "exportAllWatches" in exporter_h,
            "Exporter public entry points are incomplete")
    require("Movement Type" in exporter_cpp and "movementTypeText" in exporter_cpp,
            "Spreadsheet export does not identify the per-record Movement Type")

    for required_part in (
        "[Content_Types].xml",
        "_rels/.rels",
        "xl/workbook.xml",
        "xl/_rels/workbook.xml.rels",
        "xl/styles.xml",
        "xl/worksheets/sheet",
    ):
        require(required_part in exporter_cpp,
                f"Required XLSX package part is missing: {required_part}")

    for sheet_name in (
        "Watch Information",
        "Watch Records",
        "Measurement Data",
        "Position Summary",
        "Overall Summary",
    ):
        require(sheet_name in exporter_cpp,
                f"Required worksheet is missing: {sheet_name}")

    require("kMaximumMeasurementRowsPerSheet = 200000" in exporter_cpp,
            "Measurement worksheet splitting limit is missing")
    require("Rate Error (s/day)" in exporter_cpp,
            "Rate units are missing from spreadsheet headings")
    require("Beat Error (ms)" in exporter_cpp,
            "Beat-error units are missing from spreadsheet headings")
    require("Amplitude (deg)" in exporter_cpp,
            "Amplitude units are missing from spreadsheet headings")
    require("calculateDvmPhi" in exporter_cpp,
            "DVm/Phi calculation is not included in the overall summary")
    require("watch_position_set" in exporter_cpp,
            "Overall summary does not use the persisted position-set mode")
    require("QSaveFile" in exporter_cpp,
            "Spreadsheet output is not written atomically")

    print("Watch Records XLSX export contract: PASS")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except AssertionError as exc:
        print(f"Watch Records XLSX export contract: FAIL: {exc}", file=sys.stderr)
        raise SystemExit(1)
