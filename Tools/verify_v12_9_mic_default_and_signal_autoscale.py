#!/usr/bin/env python3
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
main = (ROOT / "MainWindow.cpp").read_text(encoding="utf-8")
hdr = (ROOT / "SignalScopes/SignalScopeFourQImageAdapter.h").read_text(encoding="utf-8")
cpp = (ROOT / "SignalScopes/SignalScopeFourQImageAdapter.cpp").read_text(encoding="utf-8")
cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
version = (ROOT / "ChronoPulseVersion").read_text(encoding="utf-8").strip()

checks = [
    (version == "12.9", "ChronoPulseVersion is not 12.9"),
    ("static constexpr float DEFAULT_MICROPHONE_GAIN = 0.50f;" in main,
     "factory microphone gain is not 50%"),
    ("#if defined(Q_OS_APPLE)\nstatic constexpr float DEFAULT_MICROPHONE_GAIN" not in main,
     "macOS still has a separate microphone-gain default"),
    ("autoAmplitudeHeadroom = 1.12" in hdr,
     "Signal Scope autoscale headroom is not 12%"),
    ("autoAmplitudeHysteresis = 0.05" in hdr,
     "Signal Scope autoscale hysteresis is missing"),
    ("autoAmplitudeMaxFullScale" not in hdr and "autoAmplitudeMaxFullScale" not in cpp,
     "legacy Signal Scope 0.50 autoscale ceiling is still present"),
    ("nextAutoAmplitudeFullScale(" in cpp,
     "Signal Scope adapter is not using the tested autoscale helper"),
    ("opt.amplitudeFullScale = 0.005;" in cpp,
     "Signal Scope autoscale does not bootstrap at its minimum range"),
    ("ChronoPulseSignalScopeAutoScaleTests" in cmake,
     "Signal Scope autoscale CTest target is missing"),
]

failures = [message for ok, message in checks if not ok]
if failures:
    for failure in failures:
        print(f"FAIL: {failure}")
    sys.exit(1)
print("v12.9 microphone default and Signal Scope autoscale verification passed")
