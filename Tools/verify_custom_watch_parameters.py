#!/usr/bin/env python3
"""Verify the Custom Watch Type persistence, UI, and Radar Display contracts."""

from pathlib import Path
import sqlite3
import sys
import re

ROOT = Path(__file__).resolve().parents[1]


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def verify_source_contract() -> None:
    version = (ROOT / "ChronoPulseVersion").read_text(encoding="utf-8").strip()
    cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    db_h = (ROOT / "WatchRecords/WatchDatabase.h").read_text(encoding="utf-8")
    db_cpp = (ROOT / "WatchRecords/WatchDatabase.cpp").read_text(encoding="utf-8")
    profile_h = (ROOT / "WatchRecords/WatchToleranceProfile.h").read_text(encoding="utf-8")
    profile_cpp = (ROOT / "WatchRecords/WatchToleranceProfile.cpp").read_text(encoding="utf-8")
    dialog_h = (ROOT / "WatchRecords/WatchCustomParametersDialog.h").read_text(encoding="utf-8")
    dialog_cpp = (ROOT / "WatchRecords/WatchCustomParametersDialog.cpp").read_text(encoding="utf-8")
    test_cpp = (ROOT / "Tests/CustomWatchParametersTests.cpp").read_text(encoding="utf-8")
    widget_h = (ROOT / "WatchRecords/WatchRecordsWidget.h").read_text(encoding="utf-8")
    widget_cpp = (ROOT / "WatchRecords/WatchRecordsWidget.cpp").read_text(encoding="utf-8")
    radar_cpp = (ROOT / "WatchAnalysis/RadarDisplayWidget.cpp").read_text(encoding="utf-8")
    export_cpp = (ROOT / "WatchRecords/WatchRecordsSpreadsheetExporter.cpp").read_text(encoding="utf-8")

    require(re.fullmatch(r"[0-9]+\.[0-9]+(?:\.[0-9]+){0,2}[A-Za-z]?", version),
            f"invalid application version: {version}")
    require("WatchCustomParametersDialog.cpp" in cmake and "WatchCustomParametersDialog.h" in cmake,
            "Custom parameters dialog is not part of the build")
    require("ChronoPulseCustomWatchParametersTests" in cmake
            and "CustomWatchParametersTests.cpp" in cmake,
            "Custom watch database/policy test target is missing")
    require("WatchToleranceProfile customToleranceProfile" in db_h,
            "WatchRecord does not carry its custom tolerance profile")
    require("constexpr int kSchemaVersion = 51" in db_cpp,
            "watch database schema was not advanced to 51")
    require("migrateSchema44To45" in db_h and "migrateSchema44To45" in db_cpp,
            "schema 44-to-45 migration is missing")
    require("migrateSchema45To46" in db_h and "migrateSchema45To46" in db_cpp,
            "schema 45-to-46 migration is missing")
    require("migrateSchema46To47" in db_h and "migrateSchema46To47" in db_cpp,
            "schema 46-to-47 migration is missing")
    require("migrateSchema47To48" in db_h and "migrateSchema47To48" in db_cpp,
            "schema 47-to-48 migration is missing")
    require("watch_custom_tolerances" in db_cpp,
            "custom tolerance table is missing")
    require("ON DELETE CASCADE" in db_cpp,
            "custom tolerance rows are not cascade-owned by watch records")
    require("ON CONFLICT(watch_id) DO UPDATE" in db_cpp,
            "custom tolerance upsert is missing")
    require("DELETE FROM watch_custom_tolerances" in db_cpp,
            "standard-type save does not remove obsolete custom data")
    require("mDatabase.transaction()" in db_cpp and "mDatabase.rollback()" in db_cpp,
            "custom watch persistence is not transaction-protected")

    for token in (
        "customWatchType",
        "standardWatchTypes",
        "resolvedProfile",
        "validateCustomProfile",
        "profilesEqual",
    ):
        require(token in profile_h and token in profile_cpp,
                f"tolerance policy contract missing {token}")

    require("maximum Beat Error" in dialog_cpp or "Maximum Beat Error" in dialog_cpp,
            "custom dialog does not expose maximum Beat Error")
    require("Horizontal Amplitude" in dialog_cpp and "Vertical Amplitude" in dialog_cpp,
            "custom dialog does not expose both Amplitude ranges")
    require("Copy Profile" in dialog_cpp and "standardWatchTypes" in dialog_cpp,
            "copy-from-standard workflow is missing")
    require("Watch Parameters..." in widget_cpp and "mWatchParametersButton" in widget_h,
            "conditional Watch Parameters button is missing")
    require("mCustomToleranceDraft" in widget_h,
            "custom parameters are not kept in the form draft")
    require("profilesEqual" in widget_cpp,
            "custom parameters do not participate in unsaved-change detection")
    require("resolvedProfile" in radar_cpp,
            "Radar Display does not resolve custom watch tolerances")
    require("missing or invalid Watch Parameters" in radar_cpp,
            "Radar Display lacks an explicit invalid-Custom message")
    require("Custom Rate Error Range" in export_cpp,
            "active-watch export omits custom Rate Error limits")
    require("Custom Horizontal Amplitude Min" in export_cpp,
            "all-watch export omits custom Amplitude columns")
    require("Custom Beat Error Max" in export_cpp,
            "all-watch export omits custom Beat Error maximum")
    require("Custom watches also require Watch Parameters" in widget_cpp,
            "Watch Records instructions do not mention Custom parameters")
    require(dialog_h.count("Q_OBJECT") == 1,
            "custom parameter dialog is not a Qt object")
    require("saveWatch" in test_cpp and "deleteWatch" in test_cpp
            and "watch_custom_tolerances" in test_cpp,
            "Custom watch C++ tests do not cover persistence and cascade cleanup")


def create_version_44_database(db: sqlite3.Connection) -> None:
    db.execute("PRAGMA foreign_keys=ON")
    db.executescript(
        """
        CREATE TABLE owners(
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            name TEXT NOT NULL,
            normalized_name TEXT NOT NULL,
            created_utc TEXT NOT NULL,
            updated_utc TEXT NOT NULL
        );
        CREATE TABLE watches(
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            owner_id INTEGER NOT NULL,
            record_date TEXT NOT NULL,
            brand TEXT NOT NULL DEFAULT '',
            series TEXT NOT NULL DEFAULT '',
            watch_type TEXT NOT NULL DEFAULT '',
            caliber TEXT NOT NULL DEFAULT '',
            reference TEXT NOT NULL DEFAULT '',
            serial_number TEXT NOT NULL DEFAULT '',
            brand_key TEXT NOT NULL DEFAULT '',
            series_key TEXT NOT NULL DEFAULT '',
            watch_type_key TEXT NOT NULL DEFAULT '',
            caliber_key TEXT NOT NULL DEFAULT '',
            reference_key TEXT NOT NULL DEFAULT '',
            serial_number_key TEXT NOT NULL DEFAULT '',
            notes TEXT NOT NULL DEFAULT '',
            created_utc TEXT NOT NULL,
            updated_utc TEXT NOT NULL,
            FOREIGN KEY(owner_id) REFERENCES owners(id) ON DELETE RESTRICT
        );
        CREATE TABLE position_tests(
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            watch_id INTEGER NOT NULL,
            position TEXT NOT NULL,
            started_utc TEXT NOT NULL,
            ended_utc TEXT NOT NULL,
            duration_ms INTEGER NOT NULL DEFAULT 0,
            sample_count INTEGER NOT NULL DEFAULT 0,
            FOREIGN KEY(watch_id) REFERENCES watches(id) ON DELETE CASCADE
        );
        CREATE TABLE measurement_samples(
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            position_test_id INTEGER NOT NULL,
            recorded_utc TEXT NOT NULL,
            elapsed_ms INTEGER NOT NULL,
            rate_s_per_day REAL NOT NULL,
            beat_error_ms REAL NOT NULL,
            amplitude_deg REAL NOT NULL,
            FOREIGN KEY(position_test_id) REFERENCES position_tests(id) ON DELETE CASCADE
        );
        PRAGMA user_version=44;
        """
    )
    db.execute("INSERT INTO owners VALUES(1, 'Owner', 'owner', 'now', 'now')")
    db.execute(
        "INSERT INTO watches(id, owner_id, record_date, brand, watch_type, brand_key, "
        "watch_type_key, created_utc, updated_utc) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?)",
        (1, 1, "2026-08-02", "Brand", "Men's watch", "brand",
         "men's watch", "now", "now"),
    )


def apply_version_45_migration(db: sqlite3.Connection) -> None:
    db.executescript(
        """
        BEGIN;
        CREATE TABLE watch_custom_tolerances(
            watch_id INTEGER PRIMARY KEY,
            minimum_rate_s_per_day REAL NOT NULL,
            maximum_rate_s_per_day REAL NOT NULL,
            maximum_beat_error_ms REAL NOT NULL CHECK(maximum_beat_error_ms >= 0),
            minimum_horizontal_amplitude_deg REAL NOT NULL CHECK(minimum_horizontal_amplitude_deg >= 0),
            maximum_horizontal_amplitude_deg REAL NOT NULL CHECK(maximum_horizontal_amplitude_deg <= 360),
            minimum_vertical_amplitude_deg REAL NOT NULL CHECK(minimum_vertical_amplitude_deg >= 0),
            maximum_vertical_amplitude_deg REAL NOT NULL CHECK(maximum_vertical_amplitude_deg <= 360),
            updated_utc TEXT NOT NULL,
            FOREIGN KEY(watch_id) REFERENCES watches(id) ON DELETE CASCADE,
            CHECK(minimum_rate_s_per_day < maximum_rate_s_per_day),
            CHECK(minimum_horizontal_amplitude_deg < maximum_horizontal_amplitude_deg),
            CHECK(minimum_vertical_amplitude_deg < maximum_vertical_amplitude_deg)
        );
        PRAGMA user_version=45;
        COMMIT;
        """
    )


def verify_sql_behavior() -> None:
    db = sqlite3.connect(":memory:")
    create_version_44_database(db)
    apply_version_45_migration(db)

    require(db.execute("PRAGMA user_version").fetchone()[0] == 45,
            "migration did not set schema version 45")
    require(db.execute("SELECT COUNT(*) FROM watches").fetchone()[0] == 1,
            "migration changed existing watch records")

    db.execute("UPDATE watches SET watch_type='Custom', watch_type_key='custom' WHERE id=1")
    db.execute(
        "INSERT INTO watch_custom_tolerances VALUES(1, -8, 12, 0.8, 250, 315, 225, 285, 'now')"
    )
    stored = db.execute(
        "SELECT minimum_rate_s_per_day, maximum_rate_s_per_day, maximum_beat_error_ms, "
        "minimum_horizontal_amplitude_deg, maximum_vertical_amplitude_deg "
        "FROM watch_custom_tolerances WHERE watch_id=1"
    ).fetchone()
    require(stored == (-8.0, 12.0, 0.8, 250.0, 285.0),
            "custom tolerance values did not round-trip")

    try:
        db.execute(
            "UPDATE watch_custom_tolerances SET minimum_rate_s_per_day=20, "
            "maximum_rate_s_per_day=10 WHERE watch_id=1"
        )
        raise AssertionError("invalid Rate Error range bypassed database constraints")
    except sqlite3.IntegrityError:
        db.rollback()

    # Re-establish the row after the rollback and verify ownership cleanup.
    db.execute(
        "INSERT OR REPLACE INTO watch_custom_tolerances VALUES(1, -8, 12, 0.8, 250, 315, 225, 285, 'now')"
    )
    db.execute("DELETE FROM watches WHERE id=1")
    require(db.execute("SELECT COUNT(*) FROM watch_custom_tolerances").fetchone()[0] == 0,
            "deleting a watch did not cascade to its custom tolerance row")


def main() -> int:
    verify_source_contract()
    verify_sql_behavior()
    print("Custom Watch Parameters verification passed.")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except AssertionError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        raise SystemExit(1)
