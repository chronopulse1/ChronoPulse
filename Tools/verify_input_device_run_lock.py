#!/usr/bin/env python3
"""Static regression checks for the input-device lock during active runs."""

from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
MAIN = (ROOT / "MainWindow.cpp").read_text(encoding="utf-8")
HEADER = (ROOT / "MainWindow.h").read_text(encoding="utf-8")
DESIGN = (
    ROOT
    / "Documents"
    / "SupportingDocuments"
    / "InputDeviceRunLockDesignAndBehavior.md"
).read_text(encoding="utf-8")


def function_body(signature: str, next_signature: str) -> str:
    start = MAIN.index(signature)
    end = MAIN.index(next_signature, start)
    return MAIN[start:end]


run_mode = function_body(
    "void   MainWindow::SetGuiRunMode(void)",
    "void MainWindow::SetGuiStoppingMode(void)",
)
stop_mode = function_body(
    "void   MainWindow::SetGuiStopMode(void)",
    "void MainWindow::LiveStart(void)",
)
selection_handler = function_body(
    "void MainWindow::on_InputDeviceComboBox_currentIndexChanged(int index)",
    "void MainWindow::ApplyInputDeviceSelection(int index)",
)
refresh = function_body(
    "void MainWindow::RefreshAudioDevices(bool preserveIdleInputSelection)",
    "void MainWindow::LoadIntegrationTimes(void)",
)

assert "mInputDeviceSelectionLocked = true;" in run_mode
assert "mLockedInputDevice =" in run_mode
assert "ui->InputDeviceComboBox->setEnabled(false);" in run_mode
assert run_mode.index("mLockedInputDevice =") < run_mode.index(
    "ui->InputDeviceComboBox->setEnabled(false);"
)

assert "mInputDeviceSelectionLocked = false;" in stop_mode
assert "mLockedInputDevice = QAudioDevice();" in stop_mode
assert "ui->InputDeviceComboBox->setEnabled(true);" in stop_mode

assert "if (mInputDeviceSelectionLocked)" in selection_handler
assert "ui->InputDeviceComboBox->setCurrentIndex(lockedIndex);" in selection_handler
assert "ApplyInputDeviceSelection(index);" in selection_handler

assert "mInputDeviceSelectionLocked" in refresh
assert "mLockedInputDevice" in refresh
assert "(current run)" in refresh
assert "if (!mInputDeviceSelectionLocked)" in refresh

assert "mInputDeviceSelectionLocked=false" in HEADER
assert "selector is" in DESIGN and "disabled" in DESIGN
assert "AGC and enhancement state" in DESIGN

print("Input-device active-run lock verification passed.")
