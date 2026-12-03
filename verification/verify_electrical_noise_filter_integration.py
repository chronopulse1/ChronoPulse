#!/usr/bin/env python3
"""Verify filter placement, persistence, isolation, and pass-through behavior."""

from pathlib import Path
import xml.etree.ElementTree as ET


root = Path(__file__).resolve().parents[1]
main = (root / "MainWindow.cpp").read_text(encoding="utf-8")
header = (root / "ElectricalNoiseFilter.h").read_text(encoding="utf-8")
implementation = (root / "ElectricalNoiseFilter.cpp").read_text(encoding="utf-8")
cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
ui = ET.parse(root / "MainWindow.ui")

checkboxes = ui.findall(".//widget[@name='ElectricalNoiseFilterCheckBox']")
assert len(checkboxes) == 1
checked = checkboxes[0].find("./property[@name='checked']/bool")
assert checked is not None and checked.text == "false"
assert "analysis_electrical_noise_filter_enabled" in main
assert "restoreCheckBox(ui->ElectricalNoiseFilterCheckBox" in main
assert "connectCheckBox(ui->ElectricalNoiseFilterCheckBox" in main
assert "if (!mEnabled || !samples" in implementation
assert "ElectricalNoiseFilterTests" in cmake
assert "class ElectricalNoiseFilter final" in header
assert "mElectricalNoiseFilter.processInPlace" in main

raw_write = main.index("mWavWriter->write(mInputBlock.get(), slice)")
filter_call = main.index("mElectricalNoiseFilter.processInPlace")
analysis_call = main.index("tg_process(mCtx.get(), mInputBlock.get(), slice", filter_call)
assert raw_write < filter_call < analysis_call

frame = ui.find(".//widget[@name='MiscFrame']")
assert frame is not None
positions = {}
for name in ("HighLineEdit", "ElectricalNoiseFilterCheckBox", "ThemeComboBox"):
    widget = frame.find(f"./widget[@name='{name}']")
    assert widget is not None, name
    y = widget.find("./property[@name='geometry']/rect/y")
    assert y is not None
    positions[name] = int(y.text)
assert positions["HighLineEdit"] < positions["ElectricalNoiseFilterCheckBox"]
assert positions["ElectricalNoiseFilterCheckBox"] < positions["ThemeComboBox"]
assert positions["ElectricalNoiseFilterCheckBox"] - positions["HighLineEdit"] == 40

print("Electrical noise filter integration verification passed.")
