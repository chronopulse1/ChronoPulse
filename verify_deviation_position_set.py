#!/usr/bin/env python3
"""Static guard for Deviation selector/position-set synchronization."""
from pathlib import Path
import re

root = Path(__file__).resolve().parent
cpp = (root / "MainWindow.cpp").read_text(encoding="utf-8")
hdr = (root / "MainWindow.h").read_text(encoding="utf-8")
defs = (root / "WatchAnalysis" / "PositionSetDefinition.h").read_text(encoding="utf-8")

checks = {
    "helper declared": "void    RefreshDeviationPositionChoices(void);" in hdr,
    "helper defined": "void MainWindow::RefreshDeviationPositionChoices(void)" in cpp,
    "run-start synchronization declared": (
        "void    SynchronizeDeviationForRunStart(void);" in hdr
    ),
    "run-start synchronization defined": (
        "void MainWindow::SynchronizeDeviationForRunStart(void)" in cpp
    ),
    "central definition used": (
        "WatchAnalysis::positionSetDefinition(mCurrentPositionMode)" in cpp
        and "for (const QString& position : definition.positions)" in cpp
    ),
    "deviation no longer populated from all positions": (
        "WatchAnalysis::allPositions()" not in cpp[
            cpp.index("void MainWindow::InitializeDeviationDisplay(void)"):
            cpp.index("void MainWindow::RefreshDeviationPositionChoices(void)")
        ]
    ),
    "position-set changes refresh deviation choices": re.search(
        r"void MainWindow::UpdatePositionSetVisibility\s*\([^)]*\).*?"
        r"RefreshDeviationPositionChoices\(\);",
        cpp,
        re.S,
    ) is not None,
    "stored-data fallback excludes hidden positions": (
        "mDeviationPositionComboBox->findData(" in cpp
        and "summary.position) >= 0" in cpp
    ),
    "normal run mirrors latched position": (
        "const QString runPosition = mCurrentWatchPosition.trimmed().toUpper();" in cpp
        and "mDeviationPositionComboBox->findData(runPosition)" in cpp
        and "mDeviationPositionComboBox->setCurrentIndex(index);" in cpp
    ),
    "run synchronization occurs after type latch": re.search(
        r"mActiveMeasurementRunType\s*=\s*mRequestedMeasurementRunType;\s*"
        r"SynchronizeDeviationForRunStart\(\);",
        cpp,
        re.S,
    ) is not None,
    "polar run does not masquerade as normal deviation": (
        "if (mActiveMeasurementRunType == MeasurementRunType::TourbillonPolar)" in cpp
        and "Tourbillon Polar run — live Deviation is diagnostic only" in cpp
    ),
    "polar setup does not retarget deviation selector": (
        "&& !(IsTourbillonMovement() && IsTourbillonPolarTabActive())" in cpp
    ),
    "deviation selector locked during measurement": (
        "mDeviationPositionComboBox->setEnabled(!measurementActive);" in cpp
    ),
    "all supported modes remain centralized": all(
        f"{mode},\n        QStringLiteral(\"{mode} positions\")" in defs
        for mode in (3, 5, 6, 10)
    ),
}

failed = [name for name, ok in checks.items() if not ok]
for name, ok in checks.items():
    print(("PASS" if ok else "FAIL") + ": " + name)

if failed:
    raise SystemExit("Deviation position-set verification failed: " + ", ".join(failed))
