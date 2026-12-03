#!/usr/bin/env python3
"""Static regression checks for the header measurement-timer repaint fix."""

from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
CPP = (ROOT / "MainWindow.cpp").read_text(encoding="utf-8")
HDR = (ROOT / "MainWindow.h").read_text(encoding="utf-8")


def require(condition: bool, message: str) -> None:
    if not condition:
        print(f"FAIL: {message}", file=sys.stderr)
        raise SystemExit(1)


require("mMeasurementTimingTimer.setInterval(100);" in CPP,
        "measurement timer interval must remain 100 ms")
require("QFontDatabase::systemFont(QFontDatabase::FixedFont)" in CPP,
        "measurement timer must use the system fixed-pitch font")
require("MeasurementTimerValueLabel->setFixedWidth" in CPP,
        "measurement timer label must keep a fixed width")
require("QSizePolicy::Fixed, QSizePolicy::Fixed" in CPP,
        "measurement timer label must use a fixed size policy")
require(re.search(
    r"if\s*\(ui->MeasurementTimerValueLabel->text\(\)\s*!=\s*displayText\)\s*"
    r"ui->MeasurementTimerValueLabel->setText\(displayText\);",
    CPP), "timer text must only be assigned when it changes")
require("void MainWindow::ApplyMeasurementTimerStyle(bool stabilizing)" in CPP,
        "measurement timer style helper is missing")
require(re.search(
    r"if\s*\(ui->MeasurementTimerValueLabel->styleSheet\(\)\s*!=\s*desiredStyle\)\s*"
    r"ui->MeasurementTimerValueLabel->setStyleSheet\(desiredStyle\);",
    CPP), "timer stylesheet must only be assigned when the color changes")
require("void    ApplyMeasurementTimerStyle(bool stabilizing);" in HDR,
        "measurement timer style helper declaration is missing")
require("font-size: 10pt; font-weight: 800; color:" not in CPP,
        "timer update path must not reapply font styling on each tick")

print("Measurement timer stability verification passed.")
