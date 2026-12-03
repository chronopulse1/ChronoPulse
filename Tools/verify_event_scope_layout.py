#!/usr/bin/env python3
"""Verify the Event Scope graph and footer use the Rate Scope spacing contract."""
from pathlib import Path
import re
import sys
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
UI = ROOT / "MainWindow.ui"
MAIN = ROOT / "MainWindow.cpp"
RESIZE = ROOT / "MainWindowResize.cpp"


def fail(message: str) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    raise SystemExit(1)


def geometry(root: ET.Element, name: str) -> tuple[int, int, int, int]:
    widget = root.find(f".//widget[@name='{name}']")
    if widget is None:
        fail(f"Missing widget {name}")
    rect = widget.find("./property[@name='geometry']/rect")
    if rect is None:
        fail(f"Missing geometry for {name}")
    return tuple(int(rect.find(tag).text) for tag in ("x", "y", "width", "height"))


def checked_by_default(root: ET.Element, name: str) -> bool:
    widget = root.find(f".//widget[@name='{name}']")
    if widget is None:
        fail(f"Missing widget {name}")
    value = widget.find("./property[@name='checked']/bool")
    return value is not None and value.text == "true"


ui_root = ET.parse(UI).getroot()
rate_plot = geometry(ui_root, "RatePlot")
event_plot = geometry(ui_root, "EventScopePlot")
rate_button = geometry(ui_root, "RateScopeExportImageButton")
event_label = geometry(ui_root, "ScopeScaleLabel")
event_spin = geometry(ui_root, "ScopeScaleSpinBox")
event_aa = geometry(ui_root, "EventShowAtoATimeCheckBox")
event_ac = geometry(ui_root, "EventShowAtoCTimeCheckBox")
event_export = geometry(ui_root, "EventScopeExportImageButton")

for name in ("EventShowAtoATimeCheckBox", "EventShowAtoCTimeCheckBox"):
    if not checked_by_default(ui_root, name):
        fail(f"{name} must be enabled by default")

for name, rect in {
    "ScopeScaleLabel": event_label,
    "ScopeScaleSpinBox": event_spin,
    "EventShowAtoATimeCheckBox": event_aa,
    "EventShowAtoCTimeCheckBox": event_ac,
    "EventScopeExportImageButton": event_export,
}.items():
    if rect[1] != 532 or rect[3] != 28:
        fail(f"{name} is not aligned on the y=532, height=28 control row: {rect}")

rate_gap = rate_button[1] - (rate_plot[1] + rate_plot[3])
event_gap = event_label[1] - (event_plot[1] + event_plot[3])
if rate_gap != 6 or event_gap != rate_gap:
    fail(f"Plot-to-control gaps differ: Rate={rate_gap}, Event={event_gap}")

main = MAIN.read_text(encoding="utf-8")
if "setMargins(QMargins(0, 0, 0, 80))" in main:
    fail("Obsolete 80-pixel Event Scope bottom margin is still present")
if "plot->axisRect()->setAutoMargins(QCP::msAll);" not in main:
    fail("Event Scope does not use automatic margins on all sides")

resize = RESIZE.read_text(encoding="utf-8")
match = re.search(r"static constexpr int\s+EventControlsTop\s*=\s*(\d+)\s*;", resize)
if not match or int(match.group(1)) != 532:
    fail("ResizeMetrics::EventControlsTop must be 532")

print("PASS: Event Scope graph/footer layout matches Rate Scope spacing")
