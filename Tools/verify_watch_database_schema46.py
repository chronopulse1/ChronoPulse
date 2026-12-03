#!/usr/bin/env python3
"""Exercise schema-46 report metadata and quality aggregation in SQLite."""

import json
import sqlite3


CONTEXT_COLUMNS = (
    ("run_metadata_json", "TEXT NOT NULL DEFAULT ''"),
    ("quality_sample_count", "INTEGER NOT NULL DEFAULT 0"),
    ("quality_rate_sigma_sum", "REAL NOT NULL DEFAULT 0"),
    ("quality_rate_sigma_max", "REAL NOT NULL DEFAULT 0"),
    ("quality_amplitude_sigma_sum", "REAL NOT NULL DEFAULT 0"),
    ("quality_amplitude_sigma_max", "REAL NOT NULL DEFAULT 0"),
    ("quality_residual_rms_sum", "REAL NOT NULL DEFAULT 0"),
    ("quality_residual_rms_max", "REAL NOT NULL DEFAULT 0"),
    ("quality_noise_max", "INTEGER NOT NULL DEFAULT 0"),
    ("quality_rejected_max", "INTEGER NOT NULL DEFAULT 0"),
    ("quality_window_min", "REAL NOT NULL DEFAULT 0"),
    ("quality_window_max", "REAL NOT NULL DEFAULT 0"),
)


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def add_context_columns(db: sqlite3.Connection, table: str) -> None:
    present = {row[1] for row in db.execute(f"PRAGMA table_info({table})")}
    for name, definition in CONTEXT_COLUMNS:
        if name not in present:
            db.execute(f"ALTER TABLE {table} ADD COLUMN {name} {definition}")


def main() -> int:
    db = sqlite3.connect(":memory:")
    db.execute("PRAGMA foreign_keys=ON")
    db.executescript(
        """
        CREATE TABLE watches(id INTEGER PRIMARY KEY);
        CREATE TABLE position_tests(
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            watch_id INTEGER NOT NULL,
            position TEXT NOT NULL,
            started_utc TEXT NOT NULL,
            ended_utc TEXT NOT NULL,
            duration_ms INTEGER NOT NULL DEFAULT 0,
            sample_count INTEGER NOT NULL DEFAULT 0,
            FOREIGN KEY(watch_id) REFERENCES watches(id) ON DELETE CASCADE,
            UNIQUE(watch_id, position)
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
        CREATE TABLE position_capture_sessions(
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            watch_id INTEGER NOT NULL,
            position TEXT NOT NULL,
            started_utc TEXT NOT NULL,
            ended_utc TEXT NOT NULL DEFAULT '',
            duration_ms INTEGER NOT NULL DEFAULT 0,
            created_utc TEXT NOT NULL,
            updated_utc TEXT NOT NULL,
            FOREIGN KEY(watch_id) REFERENCES watches(id) ON DELETE CASCADE
        );
        CREATE TABLE position_capture_samples(
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            capture_id INTEGER NOT NULL,
            recorded_utc TEXT NOT NULL,
            elapsed_ms INTEGER NOT NULL,
            rate_s_per_day REAL NOT NULL,
            beat_error_ms REAL NOT NULL,
            amplitude_deg REAL NOT NULL,
            FOREIGN KEY(capture_id) REFERENCES position_capture_sessions(id) ON DELETE CASCADE
        );
        INSERT INTO watches VALUES(1);
        PRAGMA user_version=45;
        """
    )

    add_context_columns(db, "position_tests")
    add_context_columns(db, "position_capture_sessions")
    db.execute("PRAGMA user_version=46")
    require(db.execute("PRAGMA user_version").fetchone()[0] == 46,
            "migration did not reach schema 46")

    metadata = json.dumps({
        "format": 1,
        "applicationVersion": "12.2",
        "positionMode": 5,
        "resolvedBph": 28800,
    }, separators=(",", ":"))
    capture_id = db.execute(
        "INSERT INTO position_capture_sessions("
        "watch_id, position, started_utc, created_utc, updated_utc, run_metadata_json) "
        "VALUES(1, 'DU', 'start', 'now', 'now', ?)", (metadata,)
    ).lastrowid
    db.executemany(
        "INSERT INTO position_capture_samples("
        "capture_id, recorded_utc, elapsed_ms, rate_s_per_day, beat_error_ms, amplitude_deg) "
        "VALUES(?, 'now', ?, ?, ?, ?)",
        ((capture_id, 1000, 1.0, 0.1, 270.0),
         (capture_id, 2000, 2.0, 0.2, 268.0)),
    )

    # Mirrors appendPositionCaptureSamples for a two-sample batch.
    db.execute(
        "UPDATE position_capture_sessions SET "
        "quality_sample_count=quality_sample_count+2, "
        "quality_rate_sigma_sum=quality_rate_sigma_sum+4.0, "
        "quality_rate_sigma_max=MAX(quality_rate_sigma_max, 3.0), "
        "quality_amplitude_sigma_sum=quality_amplitude_sigma_sum+12.0, "
        "quality_amplitude_sigma_max=MAX(quality_amplitude_sigma_max, 8.0), "
        "quality_residual_rms_sum=quality_residual_rms_sum+30.0, "
        "quality_residual_rms_max=MAX(quality_residual_rms_max, 20.0), "
        "quality_noise_max=MAX(quality_noise_max, 3), "
        "quality_rejected_max=MAX(quality_rejected_max, 4), "
        "quality_window_min=CASE WHEN quality_window_min<=0 THEN 10.0 "
        "ELSE MIN(quality_window_min, 10.0) END, "
        "quality_window_max=MAX(quality_window_max, 20.0) WHERE id=?",
        (capture_id,),
    )
    row = db.execute(
        "SELECT run_metadata_json, quality_sample_count, quality_rate_sigma_sum, "
        "quality_rate_sigma_max, quality_window_min, quality_window_max "
        "FROM position_capture_sessions WHERE id=?", (capture_id,)
    ).fetchone()
    require(json.loads(row[0])["resolvedBph"] == 28800,
            "metadata JSON did not round-trip")
    require(row[1:] == (2, 4.0, 3.0, 10.0, 20.0),
            "quality aggregation produced incorrect values")

    columns = ", ".join(name for name, _ in CONTEXT_COLUMNS)
    db.execute(
        f"INSERT INTO position_tests("
        f"watch_id, position, started_utc, ended_utc, duration_ms, sample_count, {columns}) "
        f"SELECT watch_id, position, started_utc, 'end', 60000, 2, {columns} "
        "FROM position_capture_sessions WHERE id=?", (capture_id,)
    )
    position_test_id = db.execute(
        "SELECT id FROM position_tests WHERE watch_id=1 AND position='DU'"
    ).fetchone()[0]
    db.execute(
        "INSERT INTO measurement_samples("
        "position_test_id, recorded_utc, elapsed_ms, rate_s_per_day, beat_error_ms, amplitude_deg) "
        "SELECT ?, recorded_utc, elapsed_ms, rate_s_per_day, beat_error_ms, amplitude_deg "
        "FROM position_capture_samples WHERE capture_id=? ORDER BY id",
        (position_test_id, capture_id),
    )
    require(db.execute(
        "SELECT COUNT(*) FROM measurement_samples WHERE position_test_id=?",
        (position_test_id,),
    ).fetchone()[0] == 2, "staged samples were not promoted")
    require(db.execute(
        "SELECT quality_rate_sigma_sum / quality_sample_count FROM position_tests"
    ).fetchone()[0] == 2.0, "stored average quality value is incorrect")

    print("Watch database schema-46 metadata/quality verification passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
