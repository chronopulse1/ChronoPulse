#include "WatchRecords/WatchDatabase.h"
#include "WatchRecords/WatchToleranceProfile.h"

#include <QCoreApplication>
#include <QDate>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>

#include <cmath>
#include <iostream>

namespace
{
bool nearlyEqual(double left, double right)
{
    return std::abs(left - right) <= 1.0e-9;
}

bool require(bool condition, const char* message)
{
    if (condition)
        return true;

    std::cerr << "FAILED: " << message << '\n';
    return false;
}

WatchToleranceProfile exampleCustomProfile()
{
    WatchToleranceProfile profile;
    profile.watchType = WatchTolerances::customWatchType();
    profile.minimumRateSecondsPerDay = -8.0;
    profile.maximumRateSecondsPerDay = 12.0;
    profile.maximumBeatErrorMilliseconds = 0.8;
    profile.minimumHorizontalAmplitudeDegrees = 250.0;
    profile.maximumHorizontalAmplitudeDegrees = 315.0;
    profile.minimumVerticalAmplitudeDegrees = 225.0;
    profile.maximumVerticalAmplitudeDegrees = 285.0;
    profile.beatErrorMaximumIsExclusive = false;
    profile.valid = true;
    return profile;
}

bool verifyStoredProfile(const WatchToleranceProfile& actual,
                         const WatchToleranceProfile& expected)
{
    return require(actual.valid, "loaded custom profile should be valid")
        && require(actual.watchType == WatchTolerances::customWatchType(),
                   "loaded profile should be canonical Custom type")
        && require(nearlyEqual(actual.minimumRateSecondsPerDay,
                               expected.minimumRateSecondsPerDay),
                   "minimum rate should round-trip")
        && require(nearlyEqual(actual.maximumRateSecondsPerDay,
                               expected.maximumRateSecondsPerDay),
                   "maximum rate should round-trip")
        && require(nearlyEqual(actual.maximumBeatErrorMilliseconds,
                               expected.maximumBeatErrorMilliseconds),
                   "maximum beat error should round-trip")
        && require(nearlyEqual(actual.minimumHorizontalAmplitudeDegrees,
                               expected.minimumHorizontalAmplitudeDegrees),
                   "minimum horizontal amplitude should round-trip")
        && require(nearlyEqual(actual.maximumHorizontalAmplitudeDegrees,
                               expected.maximumHorizontalAmplitudeDegrees),
                   "maximum horizontal amplitude should round-trip")
        && require(nearlyEqual(actual.minimumVerticalAmplitudeDegrees,
                               expected.minimumVerticalAmplitudeDegrees),
                   "minimum vertical amplitude should round-trip")
        && require(nearlyEqual(actual.maximumVerticalAmplitudeDegrees,
                               expected.maximumVerticalAmplitudeDegrees),
                   "maximum vertical amplitude should round-trip")
        && require(!actual.beatErrorMaximumIsExclusive,
                   "Custom beat-error maximum should be inclusive");
}

bool createVersion44Database(const QString& databasePath)
{
    const QString connectionName = QStringLiteral("CustomWatchMigrationSetup_%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));

    bool success = true;
    {
        QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                           connectionName);
        database.setDatabaseName(databasePath);
        success = require(database.open(), "version-44 setup database should open");

        const QStringList statements = {
            QStringLiteral("PRAGMA foreign_keys=ON"),
            QStringLiteral(
                "CREATE TABLE owners("
                " id INTEGER PRIMARY KEY AUTOINCREMENT,"
                " name TEXT NOT NULL, normalized_name TEXT NOT NULL,"
                " created_utc TEXT NOT NULL, updated_utc TEXT NOT NULL)"),
            QStringLiteral(
                "CREATE TABLE watches("
                " id INTEGER PRIMARY KEY AUTOINCREMENT, owner_id INTEGER NOT NULL,"
                " record_date TEXT NOT NULL, brand TEXT NOT NULL DEFAULT '',"
                " series TEXT NOT NULL DEFAULT '', watch_type TEXT NOT NULL DEFAULT '',"
                " caliber TEXT NOT NULL DEFAULT '', reference TEXT NOT NULL DEFAULT '',"
                " serial_number TEXT NOT NULL DEFAULT '', brand_key TEXT NOT NULL DEFAULT '',"
                " series_key TEXT NOT NULL DEFAULT '', watch_type_key TEXT NOT NULL DEFAULT '',"
                " caliber_key TEXT NOT NULL DEFAULT '', reference_key TEXT NOT NULL DEFAULT '',"
                " serial_number_key TEXT NOT NULL DEFAULT '', notes TEXT NOT NULL DEFAULT '',"
                " created_utc TEXT NOT NULL, updated_utc TEXT NOT NULL,"
                " FOREIGN KEY(owner_id) REFERENCES owners(id) ON DELETE RESTRICT)"),
            QStringLiteral(
                "CREATE TABLE position_tests("
                " id INTEGER PRIMARY KEY AUTOINCREMENT, watch_id INTEGER NOT NULL,"
                " position TEXT NOT NULL, started_utc TEXT NOT NULL, ended_utc TEXT NOT NULL,"
                " duration_ms INTEGER NOT NULL DEFAULT 0, sample_count INTEGER NOT NULL DEFAULT 0,"
                " FOREIGN KEY(watch_id) REFERENCES watches(id) ON DELETE CASCADE)"),
            QStringLiteral(
                "CREATE TABLE measurement_samples("
                " id INTEGER PRIMARY KEY AUTOINCREMENT, position_test_id INTEGER NOT NULL,"
                " recorded_utc TEXT NOT NULL, elapsed_ms INTEGER NOT NULL,"
                " rate_s_per_day REAL NOT NULL, beat_error_ms REAL NOT NULL,"
                " amplitude_deg REAL NOT NULL,"
                " FOREIGN KEY(position_test_id) REFERENCES position_tests(id) ON DELETE CASCADE)"),
            QStringLiteral("PRAGMA user_version=44"),
            QStringLiteral(
                "INSERT INTO owners(id, name, normalized_name, created_utc, updated_utc)"
                " VALUES(1, 'Migrated Owner', 'migrated owner', '2026-08-02T00:00:00Z',"
                " '2026-08-02T00:00:00Z')"),
            QStringLiteral(
                "INSERT INTO watches("
                " id, owner_id, record_date, brand, series, watch_type, caliber, reference,"
                " serial_number, brand_key, series_key, watch_type_key, caliber_key,"
                " reference_key, serial_number_key, notes, created_utc, updated_utc)"
                " VALUES(1, 1, '2026-08-02', 'Legacy Brand', '', 'Men''s watch', '',"
                " 'LEGACY-001', '', 'legacy brand', '', 'men''s watch', '', 'legacy-001', '',"
                " '', '2026-08-02T00:00:00Z', '2026-08-02T00:00:00Z')")
        };

        for (const QString& statement : statements)
        {
            QSqlQuery query(database);
            if (!query.exec(statement))
            {
                std::cerr << "FAILED: version-44 setup statement: "
                          << query.lastError().text().toStdString() << '\n';
                success = false;
                break;
            }
        }
        database.close();
    }
    QSqlDatabase::removeDatabase(connectionName);
    return success;
}

bool verifyDatabaseMetadata(const QString& databasePath,
                            qint64 watchId,
                            int expectedToleranceRows)
{
    const QString connectionName = QStringLiteral("CustomWatchTestInspection_%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));

    bool success = true;
    {
        QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                           connectionName);
        database.setDatabaseName(databasePath);
        success = require(database.open(), "inspection database should open");
        if (success)
        {
            QSqlQuery versionQuery(database);
            success = require(versionQuery.exec(QStringLiteral("PRAGMA user_version"))
                                  && versionQuery.next()
                                  && versionQuery.value(0).toInt() == 51,
                              "database schema should be version 51");

            QSqlQuery toleranceQuery(database);
            toleranceQuery.prepare(QStringLiteral(
                "SELECT COUNT(*) FROM watch_custom_tolerances WHERE watch_id=:watch_id"));
            toleranceQuery.bindValue(QStringLiteral(":watch_id"), watchId);
            success = require(toleranceQuery.exec() && toleranceQuery.next()
                                  && toleranceQuery.value(0).toInt()
                                      == expectedToleranceRows,
                              "custom tolerance row count should match expected value")
                && success;
        }
        database.close();
    }
    QSqlDatabase::removeDatabase(connectionName);
    return success;
}
}

int main(int argc, char* argv[])
{
    QCoreApplication application(argc, argv);

    if (!require(WatchTolerances::supportedWatchTypes().contains(
                     WatchTolerances::customWatchType()),
                 "Custom should be a supported watch type"))
    {
        return 1;
    }

    WatchToleranceProfile custom = exampleCustomProfile();
    QString validationError;
    if (!require(WatchTolerances::validateCustomProfile(custom, &validationError),
                 "example Custom profile should validate"))
    {
        std::cerr << validationError.toStdString() << '\n';
        return 1;
    }

    WatchToleranceProfile invalid = custom;
    invalid.minimumRateSecondsPerDay = invalid.maximumRateSecondsPerDay;
    if (!require(!WatchTolerances::validateCustomProfile(invalid, nullptr),
                 "non-increasing rate range should be rejected"))
    {
        return 1;
    }

    const WatchToleranceProfile resolved = WatchTolerances::resolvedProfile(
        QStringLiteral(" custom "), custom);
    if (!verifyStoredProfile(resolved, custom))
        return 1;

    QTemporaryDir temporaryDirectory;
    if (!require(temporaryDirectory.isValid(),
                 "temporary database directory should be available"))
    {
        return 1;
    }
    const QString databasePath = temporaryDirectory.filePath(
        QStringLiteral("custom-watch-parameters.sqlite"));

    qint64 savedWatchId = -1;
    {
        WatchDatabase database;
        QString error;
        if (!require(database.open(databasePath, &error),
                     "new watch database should open"))
        {
            std::cerr << error.toStdString() << '\n';
            return 1;
        }

        WatchRecord invalidRecord;
        invalidRecord.ownerName = QStringLiteral("Test Owner");
        invalidRecord.recordDate = QDate(2026, 8, 2);
        invalidRecord.brand = QStringLiteral("Test Brand Invalid");
        invalidRecord.type = WatchTolerances::customWatchType();
        invalidRecord.customToleranceProfile = invalid;
        if (!require(database.saveWatch(invalidRecord, &error) < 0,
                     "database should reject invalid Custom parameters"))
        {
            return 1;
        }

        WatchRecord record;
        record.ownerName = QStringLiteral("Test Owner");
        record.recordDate = QDate(2026, 8, 2);
        record.brand = QStringLiteral("Test Brand");
        record.series = QStringLiteral("Custom Series");
        record.type = WatchTolerances::customWatchType();
        record.caliber = QStringLiteral("TEST-1");
        record.reference = QStringLiteral("CUSTOM-001");
        record.serialNumber = QStringLiteral("SERIAL-001");
        record.notes = QStringLiteral("Custom watch parameter round-trip test");
        record.customToleranceProfile = custom;

        savedWatchId = database.saveWatch(record, &error);
        if (!require(savedWatchId > 0, "Custom watch record should save"))
        {
            std::cerr << error.toStdString() << '\n';
            return 1;
        }

        WatchRecord loaded;
        if (!require(database.watchById(savedWatchId, &loaded, &error),
                     "saved Custom watch should load"))
        {
            std::cerr << error.toStdString() << '\n';
            return 1;
        }
        if (!require(WatchTolerances::isCustomWatchType(loaded.type),
                     "loaded watch type should remain Custom")
            || !verifyStoredProfile(loaded.customToleranceProfile, custom))
        {
            return 1;
        }

        const QVector<WatchRecord> searchResults = database.searchWatches(
            QStringLiteral("CUSTOM-001"), -1, QString(), &error);
        if (!require(error.isEmpty() && searchResults.size() == 1,
                     "Custom watch should be returned by search")
            || !verifyStoredProfile(searchResults.front().customToleranceProfile, custom))
        {
            return 1;
        }

        loaded.type = QStringLiteral("Men's watch");
        if (!require(database.saveWatch(loaded, &error) == savedWatchId,
                     "changing Custom watch to a standard type should save"))
        {
            std::cerr << error.toStdString() << '\n';
            return 1;
        }

        WatchRecord standard;
        if (!require(database.watchById(savedWatchId, &standard, &error),
                     "standardized watch should load")
            || !require(!standard.customToleranceProfile.valid,
                        "standard type should not retain active Custom parameters"))
        {
            return 1;
        }

        standard.type = WatchTolerances::customWatchType();
        standard.customToleranceProfile = custom;
        standard.customToleranceProfile.maximumBeatErrorMilliseconds = 0.7;
        if (!require(database.saveWatch(standard, &error) == savedWatchId,
                     "changing a standard watch back to Custom should save"))
        {
            std::cerr << error.toStdString() << '\n';
            return 1;
        }

        WatchRecord restoredCustom;
        if (!require(database.watchById(savedWatchId, &restoredCustom, &error),
                     "restored Custom watch should load")
            || !verifyStoredProfile(restoredCustom.customToleranceProfile,
                                    standard.customToleranceProfile))
        {
            return 1;
        }

        if (!require(database.deleteWatch(savedWatchId, &error),
                     "deleting a Custom watch should succeed"))
        {
            std::cerr << error.toStdString() << '\n';
            return 1;
        }
    }

    if (!verifyDatabaseMetadata(databasePath, savedWatchId, 0))
        return 1;

    QTemporaryDir migrationDirectory;
    if (!require(migrationDirectory.isValid(),
                 "migration test directory should be available"))
    {
        return 1;
    }
    const QString migrationDatabasePath = migrationDirectory.filePath(
        QStringLiteral("watch-schema-44.sqlite"));
    if (!createVersion44Database(migrationDatabasePath))
        return 1;

    {
        WatchDatabase migratedDatabase;
        QString error;
        if (!require(migratedDatabase.open(migrationDatabasePath, &error),
                     "schema-44 database should migrate and open"))
        {
            std::cerr << error.toStdString() << '\n';
            return 1;
        }

        WatchRecord migratedRecord;
        if (!require(migratedDatabase.watchById(1, &migratedRecord, &error),
                     "pre-existing watch should survive schema migration")
            || !require(migratedRecord.brand == QStringLiteral("Legacy Brand"),
                        "migration should preserve existing watch fields")
            || !require(!migratedRecord.customToleranceProfile.valid,
                        "migrated standard watch should not invent Custom parameters"))
        {
            std::cerr << error.toStdString() << '\n';
            return 1;
        }

        migratedRecord.type = WatchTolerances::customWatchType();
        migratedRecord.customToleranceProfile = custom;
        if (!require(migratedDatabase.saveWatch(migratedRecord, &error) == 1,
                     "migrated database should accept Custom parameters"))
        {
            std::cerr << error.toStdString() << '\n';
            return 1;
        }
    }

    if (!verifyDatabaseMetadata(migrationDatabasePath, 1, 1))
        return 1;

    std::cout << "Custom watch parameter tests passed.\n";
    return 0;
}
