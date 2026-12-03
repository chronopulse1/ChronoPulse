#!/usr/bin/env python3
"""Verify Watch Records identity preservation and list-management behavior."""

from pathlib import Path
import sqlite3
import sys

ROOT = Path(__file__).resolve().parents[1]


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def between(text: str, start: str, end: str) -> str:
    start_index = text.find(start)
    require(start_index >= 0, f"missing start marker: {start}")
    end_index = text.find(end, start_index + len(start))
    require(end_index >= 0, f"missing end marker: {end}")
    return text[start_index:end_index]


def verify_source_contract() -> None:
    db_h = (ROOT / "WatchRecords/WatchDatabase.h").read_text(encoding="utf-8")
    db_cpp = (ROOT / "WatchRecords/WatchDatabase.cpp").read_text(encoding="utf-8")
    widget_h = (ROOT / "WatchRecords/WatchRecordsWidget.h").read_text(encoding="utf-8")
    widget_cpp = (ROOT / "WatchRecords/WatchRecordsWidget.cpp").read_text(encoding="utf-8")
    version = (ROOT / "ChronoPulseVersion").read_text(encoding="utf-8").strip()

    cleaned = between(
        db_cpp,
        "QString WatchDatabase::cleanedIdentityText",
        "QString WatchDatabase::normalizedKey",
    )
    require("return cleanedText(value);" in cleaned,
            "identity values are not preserved through cleanedText")
    require("folded ==" not in cleaned and "toCaseFolded" not in cleaned,
            "identity cleaner still contains placeholder interpretation logic")

    meaningful = between(widget_cpp, "bool isMeaningfulValue", "QString safeExportFileComponent")
    require("!value.trimmed().isEmpty()" in meaningful,
            "placeholder values are still treated as missing")

    for token in (
        "WatchOwnerUsage",
        "WatchBrandUsage",
        "ownerUsage",
        "renameOwner",
        "deleteUnusedOwner",
        "brandUsage",
        "canClearBrand",
        "replaceBrand",
    ):
        require(token in db_h and token in db_cpp, f"database list-management contract missing {token}")

    require("mManageListsButton" in widget_h, "Manage Lists button member is missing")
    require("Manage Lists..." in widget_cpp, "Manage Lists button text is missing")
    require("&WatchRecordsWidget::manageOwnersAndBrands" in widget_cpp,
            "Manage Lists button is not connected")
    require("Delete Unused Owner" in widget_cpp,
            "safe unused-owner deletion action is missing")
    require("Clear Brand from Records" in widget_cpp,
            "brand clearing action is missing")
    require("mDatabase->canClearBrand" in widget_cpp,
            "Clear Brand button is not guarded by database preflight")
    require('QStringLiteral("")' in widget_cpp,
            "Clear Brand still passes a null QString to SQLite")
    require('trimmed.isNull() ? QStringLiteral("") : trimmed' in db_cpp,
            "optional text is not normalized to a non-null empty string")
    require("hasUnsavedFormChanges()" in between(
        widget_cpp,
        "void WatchRecordsWidget::manageOwnersAndBrands",
        "void WatchRecordsWidget::refreshAfterPositionSave",
    ), "list management does not protect unsaved form edits")
    require(version == "12.6", f"expected version 12.6, found {version}")


def verify_sql_behavior() -> None:
    db = sqlite3.connect(":memory:")
    db.execute("PRAGMA foreign_keys=ON")
    db.executescript(
        """
        CREATE TABLE owners(
            id INTEGER PRIMARY KEY,
            name TEXT NOT NULL,
            normalized_name TEXT NOT NULL,
            created_utc TEXT NOT NULL,
            updated_utc TEXT NOT NULL
        );
        CREATE TABLE watches(
            id INTEGER PRIMARY KEY,
            owner_id INTEGER NOT NULL,
            brand TEXT NOT NULL DEFAULT '',
            caliber TEXT NOT NULL DEFAULT '',
            brand_key TEXT NOT NULL DEFAULT '',
            caliber_key TEXT NOT NULL DEFAULT '',
            series_key TEXT NOT NULL DEFAULT '',
            watch_type_key TEXT NOT NULL DEFAULT '',
            reference_key TEXT NOT NULL DEFAULT '',
            serial_number_key TEXT NOT NULL DEFAULT '',
            updated_utc TEXT NOT NULL,
            FOREIGN KEY(owner_id) REFERENCES owners(id) ON DELETE RESTRICT,
            CHECK(brand_key <> '' OR series_key <> '' OR watch_type_key <> '' OR
                  caliber_key <> '' OR reference_key <> '' OR serial_number_key <> ''),
            UNIQUE(owner_id, brand_key, series_key, watch_type_key,
                   caliber_key, reference_key, serial_number_key)
        );
        """
    )
    db.execute("INSERT INTO owners VALUES(1, 'Daniel', 'daniel', 'now', 'now')")
    db.execute("INSERT INTO owners VALUES(2, 'Old Owner', 'old owner', 'now', 'now')")
    db.execute(
        "INSERT INTO watches(id, owner_id, brand, caliber, brand_key, caliber_key, "
        "updated_utc) VALUES(1, 1, 'Rolex', 'Unknown', 'rolex', 'unknown', 'now')"
    )
    stored = db.execute("SELECT caliber, caliber_key FROM watches WHERE id=1").fetchone()
    require(stored == ("Unknown", "unknown"), "Unknown was not stored as entered")

    # The guarded owner deletion removes only the unused owner.
    removed = db.execute(
        "DELETE FROM owners WHERE id=? AND NOT EXISTS(SELECT 1 FROM watches WHERE owner_id=?)",
        (2, 2),
    ).rowcount
    require(removed == 1, "unused owner was not deleted")
    blocked = db.execute(
        "DELETE FROM owners WHERE id=? AND NOT EXISTS(SELECT 1 FROM watches WHERE owner_id=?)",
        (1, 1),
    ).rowcount
    require(blocked == 0, "owner with watch records was deleted")

    # Renaming and clearing a brand changes the records that feed the pull-down.
    db.execute(
        "UPDATE watches SET brand=?, brand_key=? WHERE brand_key=?",
        ("Rolex SA", "rolex sa", "rolex"),
    )
    require(db.execute("SELECT brand FROM watches").fetchone()[0] == "Rolex SA",
            "brand rename did not update watch records")
    db.execute(
        "UPDATE watches SET brand=?, brand_key=? WHERE brand_key=?",
        ("", "", "rolex sa"),
    )
    brands = [row[0] for row in db.execute(
        "SELECT brand FROM watches WHERE brand_key <> '' GROUP BY brand_key"
    )]
    require(not brands, "cleared brand still appears in distinct-brand query")

    # The GUI must disable clearing when Brand is the record's only identity.
    db.execute(
        "INSERT INTO watches(id, owner_id, brand, brand_key, updated_utc) "
        "VALUES(2, 1, 'OnlyBrand', 'onlybrand', 'now')"
    )
    brand_only = db.execute(
        "SELECT COUNT(*) FROM watches WHERE brand_key=? AND series_key='' "
        "AND watch_type_key='' AND caliber_key='' AND reference_key='' "
        "AND serial_number_key=''",
        ("onlybrand",),
    ).fetchone()[0]
    require(brand_only == 1, "brand-only clear preflight did not detect invalid record")

    # The GUI must also disable clearing when it would duplicate a blank-brand record.
    db.execute(
        "INSERT INTO watches(id, owner_id, brand, caliber, brand_key, caliber_key, updated_utc) "
        "VALUES(3, 1, '', '3135', '', '3135', 'now')"
    )
    db.execute(
        "INSERT INTO watches(id, owner_id, brand, caliber, brand_key, caliber_key, updated_utc) "
        "VALUES(4, 1, 'ConflictBrand', '3135', 'conflictbrand', '3135', 'now')"
    )
    conflict = db.execute(
        "SELECT COUNT(*) FROM watches AS source WHERE source.brand_key=? AND EXISTS ("
        "SELECT 1 FROM watches AS existing WHERE existing.brand_key='' "
        "AND existing.owner_id=source.owner_id "
        "AND existing.series_key=source.series_key "
        "AND existing.watch_type_key=source.watch_type_key "
        "AND existing.caliber_key=source.caliber_key "
        "AND existing.reference_key=source.reference_key "
        "AND existing.serial_number_key=source.serial_number_key)",
        ("conflictbrand",),
    ).fetchone()[0]
    require(conflict == 1, "duplicate clear preflight did not detect conflicting record")


def main() -> int:
    verify_source_contract()
    verify_sql_behavior()
    print("Watch Records identity/list management verification passed.")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except AssertionError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        raise SystemExit(1)
