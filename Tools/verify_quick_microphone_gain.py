#!/usr/bin/env python3
"""Static contract checks for the brand-header microphone-gain shortcut."""
from pathlib import Path
import re
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
UI = (ROOT / "MainWindow.ui").read_text(encoding="utf-8")
CPP = (ROOT / "MainWindow.cpp").read_text(encoding="utf-8")
HEADER = (ROOT / "MainWindow.h").read_text(encoding="utf-8")

errors: list[str] = []

def require(condition: bool, message: str) -> None:
    if not condition:
        errors.append(message)

root = ET.fromstring(UI)
widgets = {w.attrib.get("name"): w for w in root.iter("widget")}
quick = widgets.get("QuickMicrophoneGainSlider")
require(quick is not None, "QuickMicrophoneGainSlider is missing from MainWindow.ui")
if quick is not None:
    props = {p.attrib.get("name"): p for p in quick.findall("property")}
    require(props.get("visible") is not None and props["visible"].findtext("bool") == "false",
            "QuickMicrophoneGainSlider must start hidden")
    rect = props.get("geometry")
    if rect is not None:
        r = rect.find("rect")
        actual = tuple(int(r.findtext(k, "-1")) for k in ("x", "y", "width", "height"))
        require(actual == (70, 7, 188, 24),
                f"Quick slider geometry changed unexpectedly: {actual}")

require("ui->BrandNameLabel->installEventFilter(this);" in CPP,
        "BrandNameLabel does not install the click event filter")
require("watched == ui->BrandNameLabel" in CPP and "QEvent::MouseButtonRelease" in CPP,
        "BrandNameLabel click handling is missing")
require("SetQuickMicrophoneGainVisible(true);" in CPP,
        "BrandNameLabel click does not reveal the quick slider")
require("&QSlider::sliderReleased" in CPP and "SetQuickMicrophoneGainVisible(false);" in CPP,
        "Quick slider does not close after the user releases it")
require("ui->MicrophoneGainHorizontalSlider->setValue(position);" in CPP,
        "Quick slider does not drive the Input Device microphone-gain slider")
require("SynchronizeQuickMicrophoneGainSlider();" in CPP,
        "Input Device microphone-gain changes are not synchronized back to the quick slider")
require("ui->BrandNameLabel->setVisible(!visible);" in CPP,
        "ChronoPulse title is not replaced while the quick slider is visible")
require(re.search(r"MeasurementTimerValueLabel->setVisible\(\s*!visible\s*&&\s*mMeasurementTimerRequestedVisible\s*\)", CPP),
        "Timer is not hidden/restored with the quick slider")
require(re.search(r"mMeasurementTimerRequestedVisible\s*=\s*visible;", CPP),
        "Logical timer visibility is not preserved while the quick slider is open")
require("visible && !mQuickMicrophoneGainVisible" in CPP,
        "Timer can become visible underneath the quick slider")
require("bool eventFilter(QObject* watched, QEvent* event) override;" in HEADER,
        "MainWindow eventFilter declaration is missing")
require("mQuickMicrophoneGainVisible=false" in HEADER,
        "Quick-slider visibility state is missing")
require("mMeasurementTimerRequestedVisible=false" in HEADER,
        "Timer requested-visibility state is missing")

if errors:
    for error in errors:
        print(f"FAIL: {error}")
    raise SystemExit(1)

print("Brand-header quick microphone gain contract: PASS")
