#!/usr/bin/env python3
"""Verify the complete ChronoPulse Radar Display terminology refactor."""

from __future__ import annotations

from pathlib import Path
import re
import zipfile


ROOT = Path(__file__).resolve().parents[1]
OLD_TERM = re.compile(r"polar", re.IGNORECASE)


def read(relative_path: str) -> str:
    return (ROOT / relative_path).read_text(encoding="utf-8")


required_files = (
    "WatchAnalysis/RadarDisplayWidget.h",
    "WatchAnalysis/RadarDisplayWidget.cpp",
    "WatchAnalysis/RadarRatePlotWidget.h",
    "WatchAnalysis/RadarRatePlotWidget.cpp",
)
removed_files = (
    "WatchAnalysis/PolarDisplayWidget.h",
    "WatchAnalysis/PolarDisplayWidget.cpp",
    "WatchAnalysis/PolarRatePlotWidget.h",
    "WatchAnalysis/PolarRatePlotWidget.cpp",
)

for relative_path in required_files:
    assert (ROOT / relative_path).is_file(), f"Missing renamed file: {relative_path}"
for relative_path in removed_files:
    assert not (ROOT / relative_path).exists(), f"Stale feature file: {relative_path}"

cmake = read("CMakeLists.txt")
main_header = read("MainWindow.h")
main_source = read("MainWindow.cpp")
display_header = read("WatchAnalysis/RadarDisplayWidget.h")
display_source = read("WatchAnalysis/RadarDisplayWidget.cpp")
plot_header = read("WatchAnalysis/RadarRatePlotWidget.h")
report_charts = read("WatchRecords/WatchRecordsPdfReportCharts.cpp")
report_exporter = read("WatchRecords/WatchRecordsPdfReportExporter.cpp")
dark_theme = read("Theme/ChronoPulseTheme.qss")
light_theme = read("Theme/ChronoPulseLightTheme.qss")

for expected in required_files:
    assert expected in cmake, f"CMake does not include {expected}"
assert "class RadarDisplayWidget;" in main_header
assert "mRadarDisplayWidget" in main_header and "mRadarDisplayWidget" in main_source
assert 'QStringLiteral("Radar Display")' in main_source
assert "class RadarDisplayWidget" in display_header
assert "class RadarRatePlotWidget" in plot_header
assert "struct RadarRateValue" in plot_header
assert 'QStringLiteral("Radar Rate Display")' in display_source
assert 'QStringLiteral("Radar_Display.png")' in display_source
assert "renderRadarDisplay" in report_charts and "renderRadarDisplay" in report_exporter
assert "kRadarImageUrl" in report_exporter
assert "RadarDisplayTab" in dark_theme and "RadarDisplayTab" in light_theme

# Project-owned text must use the canonical feature name. Vendor QCustomPlot
# sources and the listed signal-processing files legitimately retain their
# coordinate/electrical terminology and are outside this product-name check.
excluded_roots = {"build", "QCustomPlot"}
excluded_files = {
    "SignalScopes/SignalScopeDisplayTypes.h",
    "SignalScopes/SignalScopeFourQImageAdapter.cpp",
    "SignalScopes/SignalScopeQImageWidget.cpp",
    "TgwSynth.cpp",
    "TgwSynth.h",
    "TimeGrapher/Timegrapher.h",
    "Tools/verify_radar_display_rename.py",
}
text_suffixes = {
    ".cpp", ".h", ".md", ".py", ".qss", ".txt", ".ui", ".cmake", ".qs", ".in"
}
stale_occurrences = []
for path in ROOT.rglob("*"):
    if not path.is_file() or path.suffix.lower() not in text_suffixes:
        continue
    relative = path.relative_to(ROOT).as_posix()
    if relative in excluded_files or relative.split("/", 1)[0] in excluded_roots:
        continue
    if OLD_TERM.search(path.read_text(encoding="utf-8", errors="ignore")):
        stale_occurrences.append(relative)
assert not stale_occurrences, f"Stale display terminology: {stale_occurrences}"

docx_files = (
    "Documents/ChronoPulse_v11.4_Software_Architecture.docx",
    "Documents/ChronoPulse_v11.4_User_Manual.docx",
    "Documents/SupportingDocuments/ChronoPulse_DVm_Phi_Mathematical_Theory.docx",
)
for relative_path in docx_files:
    with zipfile.ZipFile(ROOT / relative_path) as document:
        xml_text = "".join(
            document.read(name).decode("utf-8", errors="ignore")
            for name in document.namelist()
            if name.endswith((".xml", ".rels"))
        )
    assert not OLD_TERM.search(xml_text), f"Stale DOCX text: {relative_path}"

print("Radar Display terminology verification passed.")
