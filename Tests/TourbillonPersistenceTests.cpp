#include "MovementType.h"
#include "WatchRecords/WatchDatabase.h"

#include <QCoreApplication>
#include <QDate>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace
{
void requireCondition(bool condition, const char* expression, int line)
{
    if (!condition)
    {
        throw std::runtime_error(
            std::string("line ") + std::to_string(line)
            + ": requirement failed: " + expression);
    }
}
#define REQUIRE(expression) \
    requireCondition(static_cast<bool>(expression), #expression, __LINE__)

void execOrThrow(QSqlQuery& query, const QString& sql)
{
    if (!query.exec(sql))
        throw std::runtime_error(query.lastError().text().toStdString());
}

void createMinimalSchema46Fixture(const QString& path)
{
    const QString connection = QStringLiteral("tourbillon-schema46-fixture");
    {
        QSqlDatabase sql = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        sql.setDatabaseName(path);
        REQUIRE(sql.open());
        QSqlQuery query(sql);
        execOrThrow(query, QStringLiteral("CREATE TABLE owners(id INTEGER PRIMARY KEY)"));
        execOrThrow(query, QStringLiteral("CREATE TABLE watches(id INTEGER PRIMARY KEY)"));
        execOrThrow(query, QStringLiteral(
            "CREATE TABLE watch_custom_tolerances(id INTEGER PRIMARY KEY)"));
        execOrThrow(query, QStringLiteral(
            "CREATE TABLE position_tests("
            " id INTEGER PRIMARY KEY, watch_id INTEGER, position TEXT,"
            " started_utc TEXT, ended_utc TEXT, duration_ms INTEGER, sample_count INTEGER,"
            " run_metadata_json TEXT NOT NULL DEFAULT '',"
            " quality_sample_count INTEGER NOT NULL DEFAULT 0,"
            " quality_rate_sigma_sum REAL NOT NULL DEFAULT 0,"
            " quality_rate_sigma_max REAL NOT NULL DEFAULT 0,"
            " quality_amplitude_sigma_sum REAL NOT NULL DEFAULT 0,"
            " quality_amplitude_sigma_max REAL NOT NULL DEFAULT 0,"
            " quality_residual_rms_sum REAL NOT NULL DEFAULT 0,"
            " quality_residual_rms_max REAL NOT NULL DEFAULT 0,"
            " quality_noise_max INTEGER NOT NULL DEFAULT 0,"
            " quality_rejected_max INTEGER NOT NULL DEFAULT 0,"
            " quality_window_min REAL NOT NULL DEFAULT 0,"
            " quality_window_max REAL NOT NULL DEFAULT 0)"));
        execOrThrow(query, QStringLiteral(
            "CREATE TABLE measurement_samples(id INTEGER PRIMARY KEY,"
            "position_test_id INTEGER,recorded_utc TEXT,elapsed_ms INTEGER,"
            "rate_s_per_day REAL,beat_error_ms REAL,amplitude_deg REAL)"));
        execOrThrow(query, QStringLiteral("PRAGMA user_version = 46"));
        sql.close();
    }
    QSqlDatabase::removeDatabase(connection);
}

void createMinimalSchema47Fixture(const QString& path)
{
    const QString connection = QStringLiteral("tourbillon-schema47-fixture");
    {
        QSqlDatabase sql = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        sql.setDatabaseName(path);
        REQUIRE(sql.open());
        QSqlQuery query(sql);
        execOrThrow(query, QStringLiteral("CREATE TABLE owners(id INTEGER PRIMARY KEY)"));
        execOrThrow(query, QStringLiteral(
            "CREATE TABLE watches(id INTEGER PRIMARY KEY, movement_type INTEGER NOT NULL DEFAULT 0)"));
        execOrThrow(query, QStringLiteral(
            "CREATE TABLE watch_custom_tolerances(id INTEGER PRIMARY KEY)"));
        execOrThrow(query, QStringLiteral(
            "CREATE TABLE position_tests("
            " id INTEGER PRIMARY KEY, run_metadata_json TEXT NOT NULL DEFAULT '',"
            " quality_sample_count INTEGER NOT NULL DEFAULT 0,"
            " quality_rate_sigma_sum REAL NOT NULL DEFAULT 0,"
            " quality_rate_sigma_max REAL NOT NULL DEFAULT 0,"
            " quality_amplitude_sigma_sum REAL NOT NULL DEFAULT 0,"
            " quality_amplitude_sigma_max REAL NOT NULL DEFAULT 0,"
            " quality_residual_rms_sum REAL NOT NULL DEFAULT 0,"
            " quality_residual_rms_max REAL NOT NULL DEFAULT 0,"
            " quality_noise_max INTEGER NOT NULL DEFAULT 0,"
            " quality_rejected_max INTEGER NOT NULL DEFAULT 0,"
            " quality_window_min REAL NOT NULL DEFAULT 0,"
            " quality_window_max REAL NOT NULL DEFAULT 0)"));
        execOrThrow(query, QStringLiteral(
            "CREATE TABLE measurement_samples(id INTEGER PRIMARY KEY,"
            "position_test_id INTEGER,recorded_utc TEXT,elapsed_ms INTEGER,"
            "rate_s_per_day REAL,beat_error_ms REAL,amplitude_deg REAL)"));
        execOrThrow(query, QStringLiteral(
            "CREATE TABLE tourbillon_runs("
            " id INTEGER PRIMARY KEY AUTOINCREMENT, watch_id INTEGER NOT NULL,"
            " started_utc TEXT NOT NULL, ended_utc TEXT NOT NULL,"
            " completed_normally INTEGER NOT NULL DEFAULT 0, start_position TEXT NOT NULL,"
            " rotation_direction INTEGER NOT NULL, rotation_seconds INTEGER NOT NULL,"
            " rotations INTEGER NOT NULL, bin_width_deg REAL NOT NULL,"
            " reference_bph INTEGER NOT NULL DEFAULT 0, reference_beat_index INTEGER NOT NULL DEFAULT -1,"
            " application_version TEXT NOT NULL DEFAULT '', input_mode TEXT NOT NULL DEFAULT '',"
            " input_device TEXT NOT NULL DEFAULT '', bph_mode TEXT NOT NULL DEFAULT '',"
            " lift_angle_deg INTEGER NOT NULL DEFAULT 0, integration_setting TEXT NOT NULL DEFAULT '',"
            " sample_rate_hz INTEGER NOT NULL DEFAULT 0)"));
        execOrThrow(query, QStringLiteral(
            "CREATE TABLE tourbillon_samples(id INTEGER PRIMARY KEY, tourbillon_run_id INTEGER)"));
        execOrThrow(query, QStringLiteral("INSERT INTO watches(id, movement_type) VALUES(1,1)"));
        execOrThrow(query, QStringLiteral(
            "INSERT INTO tourbillon_runs(watch_id,started_utc,ended_utc,completed_normally,"
            "start_position,rotation_direction,rotation_seconds,rotations,bin_width_deg,"
            "reference_bph,reference_beat_index,sample_rate_hz) VALUES("
            "1,'2026-08-30T12:00:00.000Z','2026-08-30T12:05:00.000Z',1,"
            "'CU',0,60,5,5.0,28800,1000,48000)"));
        execOrThrow(query, QStringLiteral("PRAGMA user_version = 47"));
        sql.close();
    }
    QSqlDatabase::removeDatabase(connection);
}

void verifySchema47TimebaseMigration()
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("schema47.db"));
    createMinimalSchema47Fixture(path);

    WatchDatabase database;
    QString error;
    REQUIRE(database.open(path, &error));
    REQUIRE(error.isEmpty());
    database.close();

    const QString connection = QStringLiteral("tourbillon-schema49-timebase-inspect");
    {
        QSqlDatabase sql = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        sql.setDatabaseName(path);
        REQUIRE(sql.open());
        QSqlQuery query(sql);
        REQUIRE(query.exec(QStringLiteral("PRAGMA user_version")));
        REQUIRE(query.next());
        REQUIRE(query.value(0).toInt() == 51);
        REQUIRE(query.exec(QStringLiteral(
            "SELECT timebase_provenance_available,nominal_sample_rate_hz,effective_sample_rate_hz,"
            "timebase_correction_applied,calibration_id,clock_error_ppm,uncertainty_ppm "
            "FROM tourbillon_runs WHERE id=1")));
        REQUIRE(query.next());
        REQUIRE(query.value(0).toInt() == 0);
        REQUIRE(query.value(1).toInt() == 48000);
        REQUIRE(std::fabs(query.value(2).toDouble()) < 1.0e-12);
        REQUIRE(query.value(3).toInt() == 0);
        REQUIRE(query.value(4).toString().isEmpty());
        REQUIRE(std::fabs(query.value(5).toDouble()) < 1.0e-12);
        REQUIRE(std::fabs(query.value(6).toDouble()) < 1.0e-12);
        sql.close();
    }
    QSqlDatabase::removeDatabase(connection);
}

void verifySchema46MigrationTo49()
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("schema46.db"));
    createMinimalSchema46Fixture(path);

    WatchDatabase database;
    QString error;
    REQUIRE(database.open(path, &error));
    REQUIRE(error.isEmpty());
    database.close();

    const QString connection = QStringLiteral("tourbillon-schema49-inspect");
    {
        QSqlDatabase sql = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        sql.setDatabaseName(path);
        REQUIRE(sql.open());
        QSqlQuery query(sql);
        REQUIRE(query.exec(QStringLiteral("PRAGMA user_version")));
        REQUIRE(query.next());
        REQUIRE(query.value(0).toInt() == 51);

        REQUIRE(query.exec(QStringLiteral("PRAGMA table_info(watches)")));
        bool hasMovementType = false;
        while (query.next())
            hasMovementType = hasMovementType
                || query.value(1).toString() == QStringLiteral("movement_type");
        REQUIRE(hasMovementType);

        REQUIRE(query.exec(QStringLiteral(
            "SELECT COUNT(*) FROM sqlite_master WHERE type='table' "
            "AND name IN ('tourbillon_runs','tourbillon_samples')")));
        REQUIRE(query.next());
        REQUIRE(query.value(0).toInt() == 2);

        REQUIRE(query.exec(QStringLiteral("PRAGMA table_info(tourbillon_runs)")));
        QStringList runColumns;
        while (query.next())
            runColumns.push_back(query.value(1).toString());
        REQUIRE(runColumns.contains(QStringLiteral("timebase_provenance_available")));
        REQUIRE(runColumns.contains(QStringLiteral("nominal_sample_rate_hz")));
        REQUIRE(runColumns.contains(QStringLiteral("effective_sample_rate_hz")));
        REQUIRE(runColumns.contains(QStringLiteral("timebase_correction_applied")));
        REQUIRE(runColumns.contains(QStringLiteral("calibration_id")));
        REQUIRE(runColumns.contains(QStringLiteral("uncertainty_ppm")));
        sql.close();
    }
    QSqlDatabase::removeDatabase(connection);
}

WatchTourbillonRun samplePolarRun(qint64 watchId, int seed)
{
    WatchTourbillonRun run;
    run.watchId = watchId;
    run.startedUtc = QDateTime::currentDateTimeUtc().addSecs(seed);
    run.endedUtc = run.startedUtc.addSecs(300);
    run.completedNormally = true;
    run.startPosition = QStringLiteral("CU");
    run.rotationDirection = seed % 2;
    run.rotationSeconds = 60;
    run.rotations = 5;
    run.binWidthDegrees = 5.0;
    run.referenceBph = 28800;
    run.referenceBeatIndex = 1000 + seed;
    run.applicationVersion = QStringLiteral("13.0");
    run.inputMode = QStringLiteral("Live");
    // Deliberately leave one optional NOT NULL metadata field as a null
    // QString; the database boundary must normalize it to an empty string.
    run.inputDevice = QString();
    run.bphMode = QStringLiteral("Manual");
    run.liftAngleDegrees = 52;
    run.integrationSetting = QStringLiteral("2 s");
    run.timebase.provenanceAvailable = true;
    run.timebase.nominalSampleRateHz = 48000;
    run.timebase.effectiveSampleRateHz = 47999.625;
    run.timebase.correctionApplied = true;
    run.timebase.calibrationId = QStringLiteral("polar-timebase-test");
    run.timebase.clockErrorPpm = -7.8125;
    run.timebase.uncertaintyPpm = 0.42;
    run.timebase.calibrationMethod = QStringLiteral("Internet audio clock calibration");
    run.timebase.calibrationDateUtc = QStringLiteral("2026-08-30T12:00:00.000Z");

    for (int index = 0; index < 8; ++index)
    {
        WatchTourbillonSample sample;
        sample.completedBeatIndex = run.referenceBeatIndex + index * 60;
        sample.angleDegrees = index * 45.0;
        sample.revolution = 1;
        sample.rateSecondsPerDay = seed + index * 0.1;
        sample.beatErrorMilliseconds = 0.10 + index * 0.01;
        sample.amplitudeDegrees = 250.0 + index;
        run.samples.push_back(sample);
    }
    return run;
}

void verifyMovementSwitchPreservesPolarHistoryAndCascadeDelete()
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("persistence.db"));

    WatchDatabase database;
    QString error;
    REQUIRE(database.open(path, &error));
    REQUIRE(error.isEmpty());

    WatchRecord record;
    record.ownerName = QStringLiteral("Persistence Test Owner");
    record.recordDate = QDate::currentDate();
    record.brand = QStringLiteral("Test Brand");
    record.type = QStringLiteral("Men's watch");
    record.movementType = ChronoPulse::MovementType::Standard;
    const qint64 watchId = database.saveWatch(record, &error);
    if (watchId <= 0)
    {
        throw std::runtime_error(
            std::string("unable to create persistence-test watch: ")
            + error.toStdString());
    }
    REQUIRE(error.isEmpty());

    REQUIRE(database.setWatchMovementType(
        watchId, ChronoPulse::MovementType::Tourbillon, &error));
    WatchRecord stored;
    REQUIRE(database.watchById(watchId, &stored, &error));
    REQUIRE(stored.movementType == ChronoPulse::MovementType::Tourbillon);
    REQUIRE(stored.notes.isEmpty());

    REQUIRE(database.saveTourbillonRun(samplePolarRun(watchId, 1), &error));
    REQUIRE(database.hasTourbillonData(watchId, &error));

    // History listings are metadata-only. Opening the Run History dialog must
    // not load every sample from every stored run merely to show its rows.
    QVector<WatchTourbillonRunSummary> summaries =
        database.tourbillonRunSummaries(watchId, &error);
    REQUIRE(error.isEmpty());
    REQUIRE(summaries.size() == 1);
    REQUIRE(summaries.front().sampleCount == 8);

    WatchTourbillonRun firstStoredRun;
    REQUIRE(database.tourbillonRunById(
        watchId, summaries.front().id, &firstStoredRun, &error));
    REQUIRE(firstStoredRun.samples.size() == 8);
    REQUIRE(firstStoredRun.timebase.provenanceAvailable);
    REQUIRE(firstStoredRun.timebase.nominalSampleRateHz == 48000);
    REQUIRE(std::fabs(firstStoredRun.timebase.effectiveSampleRateHz - 47999.625) < 1.0e-9);
    REQUIRE(firstStoredRun.timebase.correctionApplied);
    REQUIRE(firstStoredRun.timebase.calibrationId == QStringLiteral("polar-timebase-test"));
    REQUIRE(std::fabs(firstStoredRun.timebase.clockErrorPpm + 7.8125) < 1.0e-9);
    REQUIRE(std::fabs(firstStoredRun.timebase.uncertaintyPpm - 0.42) < 1.0e-9);

    // The database boundary independently enforces the shared one-hour Polar
    // policy, rather than relying on the UI spin box to protect persisted data.
    WatchTourbillonRun invalidRun = samplePolarRun(watchId, 99);
    invalidRun.rotationSeconds = 240;
    invalidRun.rotations = 16; // 64 minutes: invalid for a one-hour maximum.
    REQUIRE(!database.saveTourbillonRun(invalidRun, &error));
    REQUIRE(error.contains(QStringLiteral("one-hour"), Qt::CaseInsensitive));
    REQUIRE(database.tourbillonRunSummaries(watchId, &error).size() == 1);

    WatchTourbillonRun invalidTimebase = samplePolarRun(watchId, 100);
    invalidTimebase.timebase.correctionApplied = false;
    REQUIRE(!database.saveTourbillonRun(invalidTimebase, &error));
    REQUIRE(error.contains(QStringLiteral("calibration provenance"), Qt::CaseInsensitive));
    REQUIRE(database.tourbillonRunSummaries(watchId, &error).size() == 1);

    // Movement Type is metadata only. Switching to Standard must never erase
    // historical Polar measurements or reinterpret their stored run context.
    REQUIRE(database.setWatchMovementType(
        watchId, ChronoPulse::MovementType::Standard, &error));
    REQUIRE(database.watchById(watchId, &stored, &error));
    REQUIRE(stored.movementType == ChronoPulse::MovementType::Standard);
    QVector<WatchTourbillonRun> runs = database.tourbillonRuns(watchId, &error);
    REQUIRE(runs.size() == 1);
    REQUIRE(runs.front().samples.size() == 8);

    // Changing back later simply re-enables Tourbillon capability. Existing
    // history remains and a new run is appended rather than overwriting it.
    REQUIRE(database.setWatchMovementType(
        watchId, ChronoPulse::MovementType::Tourbillon, &error));
    REQUIRE(database.saveTourbillonRun(samplePolarRun(watchId, 2), &error));
    runs = database.tourbillonRuns(watchId, &error);
    REQUIRE(runs.size() == 2);
    REQUIRE(runs.at(0).samples.size() == 8);
    REQUIRE(runs.at(1).samples.size() == 8);

    summaries = database.tourbillonRunSummaries(watchId, &error);
    REQUIRE(summaries.size() == 2);
    REQUIRE(summaries.at(0).sampleCount == 8);
    REQUIRE(summaries.at(1).sampleCount == 8);
    const QVector<WatchTourbillonRun> selectedRuns = database.tourbillonRunsByIds(
        watchId, QVector<qint64>{summaries.at(1).id}, &error);
    REQUIRE(error.isEmpty());
    REQUIRE(selectedRuns.size() == 1);
    REQUIRE(selectedRuns.front().id == summaries.at(1).id);
    REQUIRE(selectedRuns.front().samples.size() == 8);

    // Individual and multi-run deletion must be scoped to this watch and must
    // rely on the run->sample foreign-key cascade rather than hand-deleting
    // sample rows. Other Tourbillon history and Movement Type remain intact.
    const qint64 firstRunId = runs.at(0).id;
    const qint64 secondRunId = runs.at(1).id;
    int deletedCount = 0;
    REQUIRE(database.deleteTourbillonRuns(
        watchId, QVector<qint64>{firstRunId}, &deletedCount, &error));
    REQUIRE(deletedCount == 1);
    runs = database.tourbillonRuns(watchId, &error);
    REQUIRE(runs.size() == 1);
    REQUIRE(runs.front().id == secondRunId);
    REQUIRE(runs.front().samples.size() == 8);
    REQUIRE(database.watchById(watchId, &stored, &error));
    REQUIRE(stored.movementType == ChronoPulse::MovementType::Tourbillon);

    REQUIRE(database.saveTourbillonRun(samplePolarRun(watchId, 3), &error));
    runs = database.tourbillonRuns(watchId, &error);
    REQUIRE(runs.size() == 2);
    const qint64 thirdRunId = runs.at(1).id;
    REQUIRE(database.deleteTourbillonRuns(
        watchId, QVector<qint64>{secondRunId, thirdRunId},
        &deletedCount, &error));
    REQUIRE(deletedCount == 2);
    REQUIRE(database.tourbillonRuns(watchId, &error).isEmpty());
    REQUIRE(!database.hasTourbillonData(watchId, &error));

    // Verify the explicit run delete used the foreign-key cascade and did not
    // leave orphan tourbillon_samples rows behind.
    database.close();
    const QString inspectionConnection = QStringLiteral("tourbillon-delete-inspect");
    {
        QSqlDatabase sql = QSqlDatabase::addDatabase(
            QStringLiteral("QSQLITE"), inspectionConnection);
        sql.setDatabaseName(path);
        REQUIRE(sql.open());
        QSqlQuery query(sql);
        REQUIRE(query.exec(QStringLiteral("SELECT COUNT(*) FROM tourbillon_samples")));
        REQUIRE(query.next());
        REQUIRE(query.value(0).toInt() == 0);
        sql.close();
    }
    QSqlDatabase::removeDatabase(inspectionConnection);
    REQUIRE(database.open(path, &error));

    // Recreate one run so deleting the watch still verifies the schema-level
    // watch->run->sample cascade independently of the explicit run API.
    REQUIRE(database.saveTourbillonRun(samplePolarRun(watchId, 4), &error));
    REQUIRE(database.hasTourbillonData(watchId, &error));

    // Deleting the watch is the one intentional destructive operation. The
    // schema-level cascades must remove both Polar run and sample rows.
    REQUIRE(database.deleteWatch(watchId, &error));
    REQUIRE(database.tourbillonRuns(watchId, &error).isEmpty());
    REQUIRE(!database.hasTourbillonData(watchId, &error));
}
} // namespace

int main(int argc, char* argv[])
{
    QCoreApplication application(argc, argv);
    try
    {
        verifySchema46MigrationTo49();
        verifySchema47TimebaseMigration();
        verifyMovementSwitchPreservesPolarHistoryAndCascadeDelete();
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "Tourbillon persistence tests passed\n";
    return 0;
}
