#!/usr/bin/env python3
"""Static guard for the Crown/Dial position-presentation layer."""
from pathlib import Path
import re
import math
import xml.etree.ElementTree as ET

root = Path(__file__).resolve().parents[1]
read = lambda rel: (root / rel).read_text(encoding="utf-8")

presentation = read("WatchAnalysis/PositionPresentation.h")
definitions = read("WatchAnalysis/PositionSetDefinition.h")
main_cpp = read("MainWindow.cpp")
main_h = read("MainWindow.h")
ui = read("MainWindow.ui")
qrc = read("Theme/ChronoPulseThemeResources.qrc")
watch_records = read("WatchRecords/WatchRecordsWidget.cpp")
exporter = read("WatchRecords/WatchRecordsSpreadsheetExporter.cpp")
radar = read("WatchAnalysis/RadarDisplayWidget.cpp")
reg_pins = read("WatchAnalysis/RegPinsWidget.cpp")
dial_trace = read("WatchAnalysis/DialPositionTraceWidget.cpp")
total_trace = read("WatchAnalysis/TotalTraceWidget.cpp")

ET.parse(root / "MainWindow.ui")
ET.parse(root / "Theme/ChronoPulseThemeResources.qrc")

mapping = {
    "CL": "6H",
    "CD-": "7:30H",
    "CD": "9H",
    "CD+": "10:30H",
    "CR": "12H",
    "CU+": "1:30H",
    "CU": "3H",
    "CU-": "4:30H",
}
icon_names = ["H9", "H730", "H6", "H430", "H3", "H130", "H12", "H1030"]

# Parse each catalog row independently: a regex spanning multiple rows could
# accidentally accept the wrong label from a later position.
entries = {
    fields[0]: fields
    for row in re.findall(r'\{([^{}]+)\}', presentation)
    if len(fields := re.findall(r'"([^"]*)"', row)) == 7
}


def icons_match_orientation():
    for canonical, display in mapping.items():
        fields = entries.get(canonical)
        if not fields:
            return False
        hour, _, minute = display[:-1].partition(":")
        dial_hour = int(hour) + (int(minute) / 60 if minute else 0)
        # At 12H the crown points right. Increasing the uppermost dial hour
        # rotates the watch counter-clockwise in screen coordinates.
        angle = -dial_hour * math.pi / 6
        expected = (32 + 25.8 * math.cos(angle),
                    32 + 25.8 * math.sin(angle))
        for theme in ("ControlIcons", "LightControlIcons"):
            markers = []
            for filename in (fields[5], fields[6]):
                document = ET.parse(root / "Theme" / theme / filename)
                marker = next(e for e in document.getroot()
                              if e.tag.endswith("circle") and e.get("r") == "5.0")
                markers.append((float(marker.get("cx")), float(marker.get("cy"))))
            if any(abs(actual - wanted) > 0.001
                   for marker in markers for actual, wanted in zip(marker, expected)):
                return False
    return True


checks = {
    "presentation enum is centralized": (
        "enum class PositionNomenclature" in presentation
        and "Crown" in presentation and "Dial" in presentation
    ),
    "canonical storage is documented": (
        "Database keys and all calculations continue" in presentation
        and "DU, DD, CL, CD-, CD, CD+, CR, CU+, CU, CU-" in presentation
    ),
    "dial mapping is complete": all(
        canonical in entries and entries[canonical][3] == display
        for canonical, display in mapping.items()
    ),
    "dial positions are unique": len(set(mapping.values())) == 8
        and len({entries[key][3] for key in mapping if key in entries}) == 8,
    "icons preserve physical crown orientation in both themes": icons_match_orientation(),
    "default remains Crown": (
        "mPositionNomenclature=WatchAnalysis::PositionNomenclature::Crown" in main_h
    ),
    "persistent setting loads and saves": (
        main_cpp.count('QStringLiteral("watch_position_nomenclature")') >= 2
        and "positionNomenclatureFromDatabaseValue" in main_cpp
        and "positionNomenclatureDatabaseValue" in main_cpp
    ),
    "selector is present and lockable": (
        "PositionNomenclatureComboBox" in ui
        and "Crown Positions" in ui and "Dial Positions" in ui
        and re.search(r"UpdatePositionControlsEnabled.*?PositionNomenclatureComboBox", main_cpp, re.S)
    ),
    "right rail keeps canonical IDs": (
        'button->setProperty("watchPosition"' in main_cpp
        and "positionIconFileName" in main_cpp
        and "longPositionName" in main_cpp
    ),
    "all dial icons are packaged": all(
        (root / "Theme" / "ControlIcons" / f"{name}.svg").is_file()
        and (root / "Theme" / "LightControlIcons" / f"{name}.svg").is_file()
        and f"ControlIcons/{name}.svg" in qrc
        and f"LightControlIcons/{name}.svg" in qrc
        for name in icon_names
    ),
    "Watch Records uses presentation mapping": (
        "setPositionNomenclature" in watch_records
        and "shortPositionName" in watch_records
        and "longPositionName" in watch_records
    ),
    "Deviation uses presentation mapping": (
        "RefreshDeviationPositionChoices" in main_cpp
        and "displayNameForPosition(position, mPositionNomenclature)" in main_cpp
    ),
    "Radar Display uses presentation mapping": (
        "setPositionNomenclature" in radar
        and "deltaRateLabel" in radar
        and "displayLabel" in read("WatchAnalysis/RadarRatePlotWidget.h")
    ),
    "Reg Pins uses presentation mapping": (
        "setPositionNomenclature" in reg_pins
        and "positionListText" in reg_pins
        and "shortPositionName" in reg_pins
    ),
    "Dial Trace uses presentation mapping": (
        "setPositionNomenclature" in dial_trace
        and "displayNameForPosition(position, mPositionNomenclature)" in dial_trace
    ),
    "Total Trace uses presentation mapping": (
        "setPositionNomenclature" in total_trace
        and "updatePositionLabels" in total_trace
        and "shortPositionName" in total_trace
    ),
    "spreadsheet export follows selected presentation": (
        'applicationSetting(\n                QStringLiteral("watch_position_nomenclature")' in exporter
        and "shortPositionName" in exporter
        and "deltaRateLabel" in exporter
    ),
    "position-set mathematics stays canonical": all(
        token in definitions for token in (
            'QStringLiteral("CL")', 'QStringLiteral("CD-")',
            'QStringLiteral("CD+")', 'QStringLiteral("CR")',
            'QStringLiteral("CU+")', 'QStringLiteral("CU-")'
        )
    ) and not any(display in definitions for display in mapping.values()),
}

failed = [name for name, ok in checks.items() if not ok]
for name, ok in checks.items():
    print(("PASS" if ok else "FAIL") + ": " + name)

if failed:
    raise SystemExit("Position nomenclature verification failed: " + ", ".join(failed))
