#!/usr/bin/env python3
from pathlib import Path

cpp = Path("MainWindow.cpp").read_text(encoding="utf-8")
hdr = Path("MainWindow.h").read_text(encoding="utf-8")
ui = Path("MainWindow.ui").read_text(encoding="utf-8")
checks = {
    "central state enum": "enum class BeatIndicatorState" in hdr,
    "single state renderer": "void MainWindow::SetBeatIndicatorState" in cpp,
    "state derivation helper": "void MainWindow::UpdateBeatIndicatorState" in cpp,
    "stopped dark gray": "background-color: rgb(48, 52, 56)" in cpp,
    "stabilizing amber": "background-color: rgb(210, 145, 24)" in cpp,
    "unlocked red": "background-color: rgb(170, 34, 42)" in cpp,
    "locked dark green": "background-color: rgb(7, 32, 18)" in cpp,
    "A event bright green": "background-color: rgb(72, 255, 132)" in cpp,
    "stabilization transition": "mMeasurementTimingPhase = MeasurementTimingPhase::Stabilizing;" in cpp and "UpdateBeatIndicatorState();" in cpp,
    "no-data transition": "if (mNoData && !wasNoData)" in cpp and "UpdateBeatIndicatorState();" in cpp,
    "device-change transition": "LoadAudioDevices();\n    UpdateBeatIndicatorState();" in cpp,
    "subtle lower-left LED": '<widget class="QLabel" name="BeatLedLabel">' in ui and '<x>8</x>' in ui and '<y>49</y>' in ui,
    "no persistence": "BeatIndicatorState" not in Path("MainWindowSettings.cpp").read_text(encoding="utf-8") if Path("MainWindowSettings.cpp").exists() else True,
}
failed = [name for name, ok in checks.items() if not ok]
for name, ok in checks.items():
    print(("PASS" if ok else "FAIL"), name)
raise SystemExit(1 if failed else 0)
