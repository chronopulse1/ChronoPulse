#!/usr/bin/env python3
"""Check the run wiring that portable ownership tests cannot exercise.

These are source-contract checks, not native sleep or Qt runtime tests.
Run this script from any directory.
"""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / "MainWindow.cpp").read_text(encoding="utf-8")


def body(signature):
    start = source.index("{", source.index(signature))
    depth = 1
    end = start + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


prepare = body("bool MainWindow::PrepareMeasurementRun(void)")
assert prepare.index("mRunSleepInhibitor.acquire") < prepare.index("SetGuiRunMode()")
assert prepare.rindex("return false") < prepare.index("mRunSleepInhibitor.acquire")
assert source.count("mRunSleepInhibitor.acquire(") == 1
for name, next_step in (("LiveStart", "StartMeasurementSequence"),
                        ("PlaybackStart", "StartPlaybackThread"),
                        ("SimStart", "StartSimThread")):
    run = body(f"void MainWindow::{name}(void)")
    assert run.index("PrepareMeasurementRun()") < run.index(next_step)

for signature in ("void MainWindow::StartMeasurementSequence(",
                  "void MainWindow::BeginTimedMeasurement(void)"):
    assert "mRunSleepInhibitor.release" not in body(signature)

stop = body("void MainWindow::StopMeasurementSequence(void)")
assert "mRunSleepInhibitor.release()" in stop
assert "sleepReleased" in stop and "sleep cleanup pending" in stop
timing = body("void MainWindow::UpdateMeasurementTiming(void)")
assert "checkHealth" in timing and "sleep protection lost" in timing
assert "mRunSleepInhibitor.acquire" not in timing
assert "mRunSleepInhibitor.release()" in body("MainWindow::~MainWindow()")
assert "&QCoreApplication::aboutToQuit" in source
for signature in ("void MainWindow::CancelPendingMeasurementStart(void)",):
    assert "SetGuiStopMode()" in body(signature)
for signature in ("void MainWindow::FinishWorkerSession(",
                  "void MainWindow::AbandonWorkerSession("):
    assert "StopMeasurementSequence()" in body(signature)

cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
assert "SystemSleepInhibitor.cpp" in cmake
assert "Qt${QT_VERSION_MAJOR}::DBus" in cmake
assert "ChronoPulseSystemSleepInhibitorTests" in cmake
assert re.fullmatch(r"[0-9]+\.[0-9]+(?:\.[0-9]+){0,2}[A-Za-z]?",
                    (ROOT / "ChronoPulseVersion").read_text().strip())
print("System sleep integration source contract: PASS")
