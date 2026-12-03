#ifndef CHRONOPULSE_PROVISIONAL_TRACE_SCHEMA_H
#define CHRONOPULSE_PROVISIONAL_TRACE_SCHEMA_H

#include <QStringList>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>

namespace WatchTraceStorage
{
// Accepted tables retain their existing meaning for every statistics, ISO,
// histogram and spreadsheet caller. Only trace readers use the union views.
// Synthetic view IDs disambiguate the two source tables for keyset paging.
inline QStringList schemaStatements(bool staged)
{
    const QString accepted = staged ? QStringLiteral("position_capture_samples")
                                    : QStringLiteral("measurement_samples");
    const QString provisional = staged ? QStringLiteral("position_capture_provisional_samples")
                                       : QStringLiteral("measurement_provisional_samples");
    const QString view = staged ? QStringLiteral("position_capture_trace_samples")
                               : QStringLiteral("measurement_trace_samples");
    const QString key = staged ? QStringLiteral("capture_id") : QStringLiteral("position_test_id");
    const QString parent = staged ? QStringLiteral("position_capture_sessions") : QStringLiteral("position_tests");
    return {
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS %1 (id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "%2 INTEGER NOT NULL, recorded_utc TEXT NOT NULL,"
            "elapsed_ms INTEGER NOT NULL CHECK(elapsed_ms>=0), rate_s_per_day REAL NOT NULL,"
            "beat_error_ms REAL NOT NULL CHECK(beat_error_ms>=0),"
            "amplitude_deg REAL NOT NULL CHECK(amplitude_deg>0),"
            "FOREIGN KEY(%2) REFERENCES %3(id) ON DELETE CASCADE)").arg(provisional, key, parent),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_%1_time ON %1(%2,elapsed_ms,id)")
            .arg(provisional, key),
        QStringLiteral(
            "CREATE VIEW IF NOT EXISTS %1 AS SELECT id*2 AS id,%2,recorded_utc,elapsed_ms,"
            "rate_s_per_day,beat_error_ms,amplitude_deg,0 AS provisional FROM %3 UNION ALL "
            "SELECT id*2+1,%2,recorded_utc,elapsed_ms,rate_s_per_day,beat_error_ms,"
            "amplitude_deg,1 FROM %4").arg(view, key, accepted, provisional)
    };
}

// Power Reserve trend rows carry their display status; the model remains the
// sole writer of accepted-only integration totals. Display gaps describe lost
// estimates, whereas the original gaps still describe missing accepted time.
inline QStringList powerReserveStatements()
{
    return {
        QStringLiteral("ALTER TABLE power_reserve_points ADD COLUMN provisional INTEGER NOT NULL DEFAULT 0 CHECK(provisional IN (0,1))"),
        QStringLiteral("CREATE TABLE power_reserve_display_gaps ("
            "run_id INTEGER NOT NULL,first_ms INTEGER NOT NULL,last_ms INTEGER NOT NULL CHECK(last_ms>first_ms),"
            "PRIMARY KEY(run_id,first_ms),FOREIGN KEY(run_id) REFERENCES power_reserve_runs(id) ON DELETE CASCADE) WITHOUT ROWID")
    };
}

inline bool validateSchema(const QSqlDatabase& database, QString* error)
{
    // A claimed v51 file must actually contain its trace status and union
    // view. Reject an incomplete import before changing the active database.
    const QStringList probes = {
        QStringLiteral("SELECT id,position_test_id,recorded_utc,elapsed_ms,rate_s_per_day,beat_error_ms,amplitude_deg,provisional FROM measurement_trace_samples LIMIT 0"),
        QStringLiteral("SELECT run_id,elapsed_ms,rate,amplitude,accumulated_s,provisional FROM power_reserve_points LIMIT 0"),
        QStringLiteral("SELECT run_id,first_ms,last_ms FROM power_reserve_display_gaps LIMIT 0")
    };
    for (const auto& probe : probes)
    {
        QSqlQuery query(database);
        if (!query.exec(probe))
        {
            if (error) *error = QStringLiteral("Incomplete provisional trace schema: %1").arg(query.lastError().text());
            return false;
        }
    }
    return true;
}
} // namespace WatchTraceStorage
#endif
