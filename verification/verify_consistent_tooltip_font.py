#!/usr/bin/env python3
"""Verify native ChronoPulse tooltips cannot inherit source-widget fonts."""
from pathlib import Path
import re
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
THEMES = [
    ROOT / "Theme" / "ChronoPulseTheme.qss",
    ROOT / "Theme" / "ChronoPulseLightTheme.qss",
]

EXPECTED = {
    "font-family": '"Segoe UI", "Arial"',
    "font-size": "9pt",
    "font-weight": "400",
    "font-style": "normal",
}

for path in THEMES:
    text = path.read_text(encoding="utf-8")
    blocks = re.findall(r"QToolTip\s*\{([^}]*)\}", text, flags=re.S)
    assert len(blocks) == 1, f"{path.name}: expected exactly one QToolTip block"
    block = blocks[0]
    for prop, value in EXPECTED.items():
        pattern = rf"\b{re.escape(prop)}\s*:\s*{re.escape(value)}\s*;"
        assert re.search(pattern, block), f"{path.name}: missing {prop}: {value}"

# Qt's native QTipLabel deliberately evaluates the hovered widget's local
# stylesheet.  A bare widget stylesheet therefore wins over the application
# QToolTip rule.  Every locally styled hint source must use an object selector.
ui_root = ET.parse(ROOT / "MainWindow.ui").getroot()
widgets = {widget.get("name"): widget for widget in ui_root.iter("widget")}

hint_sources = {
    # Tooltips assigned in MainWindow.cpp.
    "BPHValueLabel",
    "LiftAngleValueLabel",
    "BrandNameLabel",
    "ModeLiveStatusLabel",
    "ModePlaybackStatusLabel",
    "ModeSimulationStatusLabel",
    "BeatLedLabel",
    # Dynamic trust hints are intentionally available on the live numeric
    # values as well as their badges.  The values have large local fonts, so
    # they must be object-scoped or Windows can enlarge the native tooltip.
    "RateValueLabel",
    "BeatErrorValueLabel",
    "AmplitudeValueLabel",
}

# Include every tooltip declared directly in the .ui file as well.
for name, widget in widgets.items():
    if any(prop.get("name") == "toolTip" for prop in widget.findall("property")):
        hint_sources.add(name)

for name in sorted(hint_sources):
    widget = widgets.get(name)
    assert widget is not None, f"missing tooltip source widget: {name}"
    style = ""
    for prop in widget.findall("property"):
        if prop.get("name") == "styleSheet":
            style = "".join(prop.itertext()).strip()
            break
    if style:
        assert f"#{name}" in style, (
            f"{name}: local stylesheet must be object-scoped or it can leak "
            "into the native tooltip"
        )

cpp = (ROOT / "MainWindow.cpp").read_text(encoding="utf-8")
assert '"QLabel#%1 { font-size: 8pt;' in cpp, (
    "mode-indicator runtime styles are not object-scoped"
)
assert cpp.count('"QLabel#BeatLedLabel { "') >= 5, (
    "all BeatLed runtime styles must be object-scoped"
)
assert '"QLabel#%1 { color:%2;' in cpp, (
    "trust-badge runtime style must be object-scoped so its 12pt font cannot "
    "leak into native tooltips"
)
assert '"QLabel { color:%1; background-color:rgba(%2,%3,%4,0.16);"' not in cpp, (
    "broad trust-badge QLabel selector can restyle native tooltips"
)
assert "ChronoPulseToolTip" not in cpp and "QTipLabel" not in cpp, (
    "custom/private tooltip renderer detected; native QToolTip should be used"
)

print(
    "PASS: native tooltips use one 9pt font and all locally styled hint "
    "sources are object-scoped"
)


# Trust help must be attached explicitly to the badge and actual numeric value,
# not sprayed across the entire measurement card/caption hierarchy.
assert "ApplyTrustHintToMeasurement" in cpp, "explicit trust hint helper missing"
assert "ApplyTrustHintToCard" not in cpp, "legacy whole-card trust tooltip helper remains"
for name in ("RateValueLabel", "BeatErrorValueLabel", "AmplitudeValueLabel"):
    assert f'QStringLiteral("{name}")' in cpp, f"dynamic trust hint missing from {name}"
