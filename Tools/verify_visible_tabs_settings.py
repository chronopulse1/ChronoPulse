#!/usr/bin/env python3
"""Verify the global Visible Tabs integration without launching Qt."""

from pathlib import Path
import re
import sys


ROOT = Path(__file__).resolve().parents[1]


def read(relative_path: str) -> str:
    return (ROOT / relative_path).read_text(encoding="utf-8")


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def main() -> int:
    main_cpp = read("MainWindow.cpp")
    main_h = read("MainWindow.h")
    widget_h = read("VisibleTabsSettingsWidget.h")
    widget_cpp = read("VisibleTabsSettingsWidget.cpp")
    cmake = read("CMakeLists.txt")
    documentation = read(
        "Documents/SupportingDocuments/VisibleTabsSettingsDesignAndBehavior.md"
    )

    expected_tabs = [
        ("rate_event", "Rate/Event", "mCombinedScopeTab"),
        ("advanced_event_scope_1", "Adv Event Scope 1", "ui->AdvEventScope1Tab"),
        ("advanced_event_scope_2", "Adv Event Scope 2", "ui->AdvEventScope2Tab"),
        ("beat_scope", "Beat Scope", "ui->BeatScopeTab"),
        ("sound_scope", "Sound Scope", "ui->SoundScopeTab"),
        ("signal_scopes", "Signal Scopes", "ui->SignalScopesTab"),
        ("deviation", "Deviation", "ui->DeviationTab"),
        ("radar_display", "Radar Display", "mRadarDisplayWidget"),
        ("dial_trace", "Dial Trace", "mDialPositionTraceWidget"),
        ("total_trace", "Total Trace", "mTotalTraceWidget"),
        ("reg_pins", "Reg Pins", "mRegPinsWidget"),
        ("power_reserve", "Power Reserve", "mPowerReserveWidget"),
        ("iso_display", "ISO Display", "mIsochronismWidget"),
    ]

    initialize_match = re.search(
        r"void MainWindow::InitializeVisibleTabsSettings\(void\)(.*?)"
        r"void MainWindow::ApplyVisibleTabPreferences\(void\)",
        main_cpp,
        re.DOTALL,
    )
    require(initialize_match is not None, "Visible Tabs initializer is missing")
    initializer = initialize_match.group(1)

    last_position = -1
    for key, label, page in expected_tabs:
        pattern = (
            rf'registerTab\(QStringLiteral\("{re.escape(key)}"\),\s*'
            rf'QStringLiteral\("{re.escape(label)}"\),\s*{re.escape(page)}\);'
        )
        match = re.search(pattern, initializer)
        require(match is not None, f"missing exact tab mapping: {label}")
        require(match.start() > last_position, f"tab order changed near: {label}")
        last_position = match.start()

    require(initializer.count("registerTab(") == len(expected_tabs),
            "unexpected number of registerTab references")
    require('QStringLiteral("polar_display")' not in initializer,
            "Polar must not be a global Visible Tabs preference")
    require("positionsIndex + 1" in initializer,
            "Visible Tabs is not inserted immediately after Positions")
    require('QStringLiteral("Visible Tabs")' in initializer,
            "Visible Tabs page title is missing")

    require("QHash<QString, QPointer<QWidget>>" in main_h,
            "MainWindow does not use a stable page registry")
    require("setTabVisible(index, visible)" in main_cpp,
            "tab visibility is not applied without removing pages")
    require("indexOf(page)" in main_cpp,
            "tab application relies on fragile numeric indexes")
    require('QStringLiteral("visible_tabs/%1").arg(key)' in main_cpp,
            "stable application-setting key prefix is missing")
    require('QStringLiteral("1")).trimmed().toLower()' in main_cpp,
            "new preferences do not default to visible")
    require("mWatchDatabase.applicationSetting" in main_cpp
            and "mWatchDatabase.setApplicationSetting" in main_cpp,
            "preferences do not use the global application-settings store")

    polar_match = re.search(
        r"void MainWindow::UpdateTourbillonPolarTabVisibility\(void\)(.*?)"
        r"WatchTourbillonTimebaseContext",
        main_cpp,
        re.DOTALL,
    )
    require(polar_match is not None and "IsTourbillonMovement()" in polar_match.group(1),
            "Polar visibility is no longer controlled by Movement Type")

    require(main_cpp.count("UpdateVisibleTabsControlsEnabled();") >= 4,
            "Visible Tabs is not locked across all run-state transitions")
    require("mWorkerSessionState == WorkerSessionState::Idle" in main_cpp,
            "Visible Tabs editing lacks the worker-idle guard")
    require("QSignalBlocker" in widget_cpp,
            "programmatic checkbox restoration can emit persistence signals")
    require("showAllRequested" in widget_h and "setEditingEnabled" in widget_h,
            "Visible Tabs widget API is incomplete")
    require("VisibleTabsSettingsWidget.cpp" in cmake
            and "VisibleTabsSettingsTests" in cmake,
            "new implementation or test is absent from CMake")
    require(re.search(r"not stored with a Watch\s+Record", documentation)
            and "Polar Display" in documentation,
            "global-versus-watch-specific behavior is not documented")

    print("Visible Tabs integration verification passed.")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except AssertionError as error:
        print(f"Visible Tabs integration verification failed: {error}", file=sys.stderr)
        raise SystemExit(1)
