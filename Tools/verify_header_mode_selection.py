#!/usr/bin/env python3
"""Static contract checks for the clickable header mode selectors."""
from pathlib import Path
import sys
import xml.etree.ElementTree as ET

root = Path(__file__).resolve().parents[1]
cpp = (root / "MainWindow.cpp").read_text(encoding="utf-8")
ui_path = root / "MainWindow.ui"
ET.parse(ui_path)
ui = ui_path.read_text(encoding="utf-8")

required_cpp = [
    "configureHeaderModeLabel(ui->ModeLiveStatusLabel",
    "configureHeaderModeLabel(ui->ModePlaybackStatusLabel",
    "configureHeaderModeLabel(ui->ModeSimulationStatusLabel",
    "watched == ui->ModeLiveStatusLabel",
    "watched == ui->ModePlaybackStatusLabel",
    "watched == ui->ModeSimulationStatusLabel",
    "mWorkerSessionState == WorkerSessionState::Idle",
    "ui->ModeComboBox->isEnabled()",
    "ui->ModeComboBox->findData(requestedMode)",
    "ui->ModeComboBox->setCurrentIndex(requestedIndex)",
    "Pause ChronoPulse before changing mode.",
]
missing = [text for text in required_cpp if text not in cpp]
if missing:
    print("Missing clickable-mode contract elements:")
    for text in missing:
        print(" -", text)
    sys.exit(1)

# There must be no cycling implementation in the header-label handler; each
# label maps directly to its mode. Other unrelated combo boxes may legitimately
# advance their current index.
start = cpp.find("bool MainWindow::eventFilter")
end = cpp.find("void MainWindow::", start + 1)
handler = cpp[start:end if end >= 0 else None]
for forbidden in ("requestedMode = (", "currentIndex() + 1", "cycleMode"):
    if forbidden in handler:
        print("Unexpected cycling mode implementation:", forbidden)
        sys.exit(1)

for name in (
    "ModeLiveStatusLabel",
    "ModePlaybackStatusLabel",
    "ModeSimulationStatusLabel",
):
    if f'name="{name}"' not in ui:
        print("Missing header mode label:", name)
        sys.exit(1)

if "<string>PLAYBACK</string>" not in ui:
    print("Playback header label is not displayed as PLAYBACK")
    sys.exit(1)

print("Header mode selection verification passed.")
