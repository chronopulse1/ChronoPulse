#!/usr/bin/env python3
"""Check host wiring; optionally compare the entire detector to the input ZIP.

These source checks complement the PCM/model executable, not a native Qt build.
Usage: python3 Tools/verify_power_reserve_bph_change.py [--baseline path/to.zip]
"""
import argparse
from pathlib import Path
import zipfile

ROOT = Path(__file__).resolve().parents[1]


def section(text, start, end):
    return text.split(start, 1)[1].split(end, 1)[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", type=Path)
    args = parser.parse_args()
    host = (ROOT / "MainWindow.cpp").read_text(encoding="utf-8")
    helper = section(host, "bool MainWindow::ContinuePowerReserveAfterBphChange(int bph)",
                     "bool MainWindow::RestartMeasurementEpoch(")
    assert "mActiveMeasurementRunType != MeasurementRunType::PowerReserve" in helper
    assert "!MeasurementDataCollectionActive()" in helper and "!mPowerReserveWidget->controller()->active()" in helper
    assert "mAnalytics.setBphPreservingStatistics(bph);" in helper
    assert "mPowerReserveWidget->controller()->nominalBphChanged();" in helper
    assert "InvalidateDeviationCollectionGate();" in helper
    for forbidden in ("tg_", "CreateDectectors(", "Reset();", "restart()", "mCfg.", "interrupt("):
        assert forbidden not in helper, f"BPH continuation changes acquisition state: {forbidden}"
    assert host.count("setBphPreservingStatistics(") == 1, "opt-in analytics change escaped Power Reserve gate"
    processing = section(host, "void MainWindow::ProcessSamples(", "bool MainWindow::ContinuePowerReserveAfterBphChange(")
    assert "&& !ContinuePowerReserveAfterBphChange(analyticsBph)" in processing
    assert "RestartMeasurementEpoch(\n                      MeasurementEpochResetReason::MaterialBphChange," in processing
    assert "StopAfterMeasurementEpochRestartFailure(\n                      MeasurementEpochResetReason::MaterialBphChange," in processing
    assert "qRound64(consumed * 1000.0 / EffectiveSampleRate())" in processing
    for obsolete in ("tg_hold_current_bph", "tg_release_bph_hold", "locked_bph", "bph_lock_policy"):
        assert obsolete not in host, f"Rejected BPH-hold implementation retained: {obsolete}"
    assert "Audio ring buffer overrun: %1 samples were dropped." in host
    assert "Audio producer sample counter moved backwards or reset." in host
    controller = (ROOT / "PowerReserve/PowerReserveController.cpp").read_text(encoding="utf-8")
    transition = section(controller, "void Controller::nominalBphChanged()", "void Controller::audioAdvanced(")
    assert "lastCompletedBeat_ = -1;" in transition and "model_.nominalBphChanged();" in transition
    for forbidden in ("sourceOffsetMs_ =", "startSteadyMs_ =", "run_ =", "pendingPoints_.clear()", "finish("):
        assert forbidden not in transition
    if args.baseline:
        with zipfile.ZipFile(args.baseline) as baseline:
            names = {name for name in baseline.namelist()
                     if name.startswith("ChronoPulse/TimeGrapher/") and not name.endswith("/")}
            local = {"ChronoPulse/" + path.relative_to(ROOT).as_posix()
                     for path in (ROOT / "TimeGrapher").rglob("*") if path.is_file()}
            assert names == local, "TimeGrapher file inventory differs from input ZIP"
            for name in sorted(names):
                assert baseline.read(name) == (ROOT.parent / name).read_bytes(), f"Detector changed: {name}"
            print(f"All {len(names)} TimeGrapher files match the input ZIP byte for byte.")
    print("Power Reserve BPH continuation host checks passed (scope, clocks, reset gate, diagnostics).")


if __name__ == "__main__":
    main()
