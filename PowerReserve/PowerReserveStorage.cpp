#include "PowerReserveStorage.h"
#include "PowerReserveReportPolicy.h"
#include "WatchRecords/WatchDatabase.h"
#include "WatchAnalysis/TraceDecimator.h"
#include "WatchAnalysis/TraceSegments.h"
#include <limits>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>
#include <cmath>

namespace PowerReserve
{
QString stateText(State state)
{
    switch (state)
    {
    case State::WaitingForBeats:
        return QStringLiteral("Waiting for ticking");
    case State::Ticking:
        return QStringLiteral("Ticking");
    case State::NoBeats:
        return QStringLiteral("No beats — confirming");
    case State::Completed:
        return QStringLiteral("Stopped watch detected");
    case State::Stopped:
        return QStringLiteral("Stopped by user — partial");
    case State::Interrupted:
        return QStringLiteral("Interrupted — partial");
    }
    return QStringLiteral("Unknown");
}
QString durationText(qint64 ms)
{
    if (ms < 0)
        return QStringLiteral("—");
    const auto seconds = ms / 1000;
    return QStringLiteral("%1:%2:%3")
        .arg(seconds / 3600)
        .arg((seconds / 60) % 60, 2, 10, QLatin1Char('0'))
        .arg(seconds % 60, 2, 10, QLatin1Char('0'));
}
QStringList schemaStatements()
{
    return {
        QStringLiteral(
            "CREATE TABLE power_reserve_runs ("
            "id INTEGER PRIMARY KEY AUTOINCREMENT, watch_id INTEGER NOT NULL,"
            "position TEXT NOT NULL CHECK(length(position)>0), started_utc TEXT NOT NULL,"
            "updated_utc TEXT NOT NULL, ended_utc TEXT NOT NULL DEFAULT '',"
            "state INTEGER NOT NULL CHECK(state BETWEEN 0 AND 5),"
            "expected_ms INTEGER NOT NULL CHECK(expected_ms>0),"
            "elapsed_ms INTEGER NOT NULL DEFAULT 0 CHECK(elapsed_ms>=0),"
            "last_beat_ms INTEGER NOT NULL DEFAULT -1, observed_ms INTEGER NOT NULL DEFAULT 0,"
            "covered_ms INTEGER NOT NULL DEFAULT 0, accumulated_s REAL NOT NULL DEFAULT 0,"
            "gap_count INTEGER NOT NULL DEFAULT 0, gap_ms INTEGER NOT NULL DEFAULT 0,"
            "reason TEXT NOT NULL DEFAULT '', metadata_json TEXT NOT NULL,"
            "FOREIGN KEY(watch_id) REFERENCES watches(id) ON DELETE CASCADE)"),
        QStringLiteral("CREATE INDEX idx_power_reserve_watch ON power_reserve_runs(watch_id,id)"),
        QStringLiteral("CREATE TABLE power_reserve_points ("
                       "run_id INTEGER NOT NULL, elapsed_ms INTEGER NOT NULL CHECK(elapsed_ms>=0),"
                       "rate REAL NOT NULL, amplitude REAL NOT NULL CHECK(amplitude>0), "
                       "accumulated_s REAL NOT NULL,"
                       "PRIMARY KEY(run_id,elapsed_ms),"
                       "FOREIGN KEY(run_id) REFERENCES power_reserve_runs(id) ON DELETE CASCADE) "
                       "WITHOUT ROWID"),
        QStringLiteral("CREATE TABLE power_reserve_gaps ("
                       "run_id INTEGER NOT NULL, first_ms INTEGER NOT NULL, last_ms INTEGER NOT "
                       "NULL CHECK(last_ms>first_ms),"
                       "PRIMARY KEY(run_id,first_ms),"
                       "FOREIGN KEY(run_id) REFERENCES power_reserve_runs(id) ON DELETE CASCADE) "
                       "WITHOUT ROWID")};
}
bool saveCheckpoint(QSqlDatabase &db, const Checkpoint &checkpoint, QString *error)
{
    if (error)
        error->clear();
    const auto &r = checkpoint.run;
    if (r.id <= 0 || r.watchId <= 0 || !std::isfinite(r.accumulatedSeconds))
    {
        if (error)
            *error = QStringLiteral("Invalid Power Reserve checkpoint.");
        return false;
    }
    if (r.state == State::Completed &&
        (r.lastBeatMilliseconds < 0 ||
         r.observedMilliseconds - r.lastBeatMilliseconds < confirmationMilliseconds))
    {
        if (error)
            *error = QStringLiteral(
                "Power Reserve has not completed its no-beat confirmation interval.");
        return false;
    }
    if (!db.transaction())
    {
        if (error)
            *error = db.lastError().text();
        return false;
    }
    const auto fail = [&](const QString &message)
    {
        db.rollback();
        if (error)
            *error = message;
        return false;
    };
    QSqlQuery update(db);
    update.prepare(
        QStringLiteral("UPDATE power_reserve_runs SET updated_utc=?, ended_utc=?, state=?,"
                       "elapsed_ms=?,last_beat_ms=?,observed_ms=?,covered_ms=?,accumulated_s=?,gap_"
                       "count=?,gap_ms=?,reason=? "
                       "WHERE id=? AND watch_id=?"));
    update.addBindValue(r.updatedUtc.toUTC().toString(Qt::ISODateWithMs));
    update.addBindValue(r.endedUtc.isValid() ? r.endedUtc.toUTC().toString(Qt::ISODateWithMs)
                                             : QStringLiteral(""));
    update.addBindValue(static_cast<int>(r.state));
    update.addBindValue(r.elapsedMilliseconds);
    update.addBindValue(r.lastBeatMilliseconds);
    update.addBindValue(r.observedMilliseconds);
    update.addBindValue(r.coveredMilliseconds);
    update.addBindValue(r.accumulatedSeconds);
    update.addBindValue(r.gapCount);
    update.addBindValue(r.gapMilliseconds);
    update.addBindValue(r.reason.isNull() ? QStringLiteral("") : r.reason);
    update.addBindValue(r.id);
    update.addBindValue(r.watchId);
    if (!update.exec())
        return fail(update.lastError().text());
    if (update.numRowsAffected() != 1)
        return fail(QStringLiteral("Power Reserve run no longer exists."));
    QSqlQuery insert(db);
    insert.prepare(QStringLiteral("INSERT OR IGNORE INTO power_reserve_points(run_id,elapsed_ms,rate,amplitude,accumulated_s,provisional) VALUES(?,?,?,?,?,?)"));
    for (const auto &p : checkpoint.points)
    {
        if (p.milliseconds < 0 || !std::isfinite(p.rate) || !std::isfinite(p.amplitude) ||
            p.amplitude <= 0.0 || !std::isfinite(p.accumulatedSeconds))
            return fail(QStringLiteral("Invalid Power Reserve trend sample."));
        insert.bindValue(0, r.id);
        insert.bindValue(1, static_cast<qint64>(p.milliseconds));
        insert.bindValue(2, p.rate);
        insert.bindValue(3, p.amplitude);
        insert.bindValue(4, p.accumulatedSeconds);
        insert.bindValue(5, p.provisional);
        if (!insert.exec())
            return fail(insert.lastError().text());
    }
    insert.prepare(QStringLiteral("INSERT OR IGNORE INTO power_reserve_gaps VALUES(?,?,?)"));
    QSqlQuery displayInsert(db);
    displayInsert.prepare(QStringLiteral("INSERT OR IGNORE INTO power_reserve_display_gaps VALUES(?,?,?)"));
    for (const auto &gap : checkpoint.gaps)
    {
        QSqlQuery& target = gap.displayOnly ? displayInsert : insert;
        target.bindValue(0, r.id);
        target.bindValue(1, static_cast<qint64>(gap.first));
        target.bindValue(2, static_cast<qint64>(gap.last));
        if (!target.exec())
            return fail(target.lastError().text());
    }
    if (!db.commit())
        return fail(db.lastError().text());
    return true;
}
} // namespace PowerReserve

qint64 WatchDatabase::createPowerReserveRun(const PowerReserve::Run &run, QString *error)
{
    if (error)
        error->clear();
    if (!isOpen() || run.watchId <= 0 || run.position.trimmed().isEmpty() ||
        !run.startedUtc.isValid() || run.expectedMilliseconds <= 0)
    {
        setError(error,
                 QStringLiteral(
                     "Select a saved watch, position, and expected reserve before starting."));
        return -1;
    }
    QSqlQuery query(mDatabase);
    query.prepare(
        QStringLiteral("INSERT INTO power_reserve_runs(watch_id,position,started_utc,updated_utc,"
                       "state,expected_ms,metadata_json) VALUES(?,?,?,?,0,?,?)"));
    query.addBindValue(run.watchId);
    query.addBindValue(run.position);
    query.addBindValue(run.startedUtc.toUTC().toString(Qt::ISODateWithMs));
    query.addBindValue(run.startedUtc.toUTC().toString(Qt::ISODateWithMs));
    query.addBindValue(run.expectedMilliseconds);
    query.addBindValue(run.metadataJson);
    if (!query.exec())
    {
        setError(error, query.lastError().text());
        return -1;
    }
    return query.lastInsertId().toLongLong();
}

QVector<PowerReserve::Run> WatchDatabase::powerReserveRuns(qint64 watchId, QString *error) const
{
    if (error)
        error->clear();
    QVector<PowerReserve::Run> rows;
    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "SELECT id,watch_id,position,started_utc,updated_utc,ended_utc,state,expected_ms,"
        "elapsed_ms,last_beat_ms,observed_ms,covered_ms,accumulated_s,gap_count,gap_ms,reason,"
        "metadata_json "
        "FROM power_reserve_runs WHERE watch_id=? ORDER BY id DESC"));
    query.addBindValue(watchId);
    if (!query.exec())
    {
        setError(error, query.lastError().text());
        return rows;
    }
    while (query.next())
    {
        PowerReserve::Run r;
        r.id = query.value(0).toLongLong();
        r.watchId = query.value(1).toLongLong();
        r.position = query.value(2).toString();
        r.startedUtc = QDateTime::fromString(query.value(3).toString(), Qt::ISODateWithMs);
        r.updatedUtc = QDateTime::fromString(query.value(4).toString(), Qt::ISODateWithMs);
        r.endedUtc = QDateTime::fromString(query.value(5).toString(), Qt::ISODateWithMs);
        r.state = static_cast<PowerReserve::State>(query.value(6).toInt());
        r.expectedMilliseconds = query.value(7).toLongLong();
        r.elapsedMilliseconds = query.value(8).toLongLong();
        r.lastBeatMilliseconds = query.value(9).toLongLong();
        r.observedMilliseconds = query.value(10).toLongLong();
        r.coveredMilliseconds = query.value(11).toLongLong();
        r.accumulatedSeconds = query.value(12).toDouble();
        r.gapCount = query.value(13).toLongLong();
        r.gapMilliseconds = query.value(14).toLongLong();
        r.reason = query.value(15).toString();
        r.metadataJson = query.value(16).toString();
        rows.push_back(r);
    }
    return rows;
}
bool WatchDatabase::powerReserveReportPoints(qint64 watchId, qint64 runId,
                                             std::vector<PowerReserve::Point>* points,
                                             QString* error, int maximumPoints) const
{
    if (error)
        error->clear();
    if (!points || !isOpen() || watchId <= 0 || runId <= 0)
    {
        setError(error, QStringLiteral("Invalid Power Reserve report request."));
        return false;
    }
    points->clear();
    // Resolve ownership even when there are no trend points (a legitimate
    // no-signal/interrupted test). Never read another watch's run by id alone.
    QSqlQuery extent(mDatabase);
    extent.prepare(QStringLiteral(
        "SELECT COALESCE(MAX(p.elapsed_ms),0) FROM power_reserve_runs r "
        "LEFT JOIN power_reserve_points p ON p.run_id=r.id "
        "WHERE r.watch_id=? AND r.id=? GROUP BY r.id"));
    extent.addBindValue(watchId);
    extent.addBindValue(runId);
    if (!extent.exec())
    {
        setError(error, extent.lastError().text());
        return false;
    }
    if (!extent.next())
    {
        setError(error, QStringLiteral("The Power Reserve test does not belong to this watch."));
        return false;
    }
    const qint64 last = extent.value(0).toLongLong();
    QSqlQuery query(mDatabase);
    query.setForwardOnly(true);
    query.prepare(QStringLiteral(
        "SELECT elapsed_ms,rate,amplitude,accumulated_s,provisional FROM power_reserve_points "
        "WHERE run_id=? ORDER BY elapsed_ms"));
    query.addBindValue(runId);
    if (!query.exec())
    {
        setError(error, query.lastError().text());
        return false;
    }
    const auto reduced = WatchAnalysis::TraceHistory::collectSegmentedSamples<3,
        PowerReserve::Point>(0, last, static_cast<std::size_t>(qBound(8, maximumPoints, 10000)),
            [&query](PowerReserve::Point* point) {
                if (!query.next())
                    return false;
                *point = {query.value(0).toLongLong(), query.value(1).toDouble(),
                          query.value(2).toDouble(), query.value(3).toDouble(), query.value(4).toBool()};
                return true;
            },
            [](const PowerReserve::Point& point) { return point.milliseconds; },
            [](const PowerReserve::Point& point, std::size_t metric) {
                return metric == 0 ? point.rate
                    : (metric == 1 ? point.amplitude : point.accumulatedSeconds);
            }, std::numeric_limits<long long>::max());
    if (query.lastError().isValid())
    {
        setError(error, query.lastError().text());
        return false;
    }
    QSqlQuery gaps(mDatabase);
    gaps.setForwardOnly(true);
    gaps.prepare(QStringLiteral(
        "SELECT first_ms,last_ms,0 FROM power_reserve_gaps WHERE run_id=:run UNION ALL SELECT first_ms,last_ms,1 FROM power_reserve_display_gaps WHERE run_id=:run ORDER BY first_ms"));
    gaps.bindValue(QStringLiteral(":run"), runId);
    if (!gaps.exec())
    {
        setError(error, gaps.lastError().text());
        return false;
    }
    auto result = PowerReserve::ReportPolicy::withGapBreaks(reduced,
        [&gaps](PowerReserve::Gap* gap) {
            if (!gaps.next())
                return false;
            *gap = {gaps.value(0).toLongLong(), gaps.value(1).toLongLong(), gaps.value(2).toBool()};
            return true;
        });
    if (gaps.lastError().isValid())
    {
        setError(error, gaps.lastError().text());
        return false;
    }
    *points = std::move(result);
    return true;
}

bool WatchDatabase::deletePowerReserveRun(qint64 watchId, qint64 runId, QString *error)
{
    if (error)
        error->clear();
    QSqlQuery query(mDatabase);
    query.prepare(
        QStringLiteral("DELETE FROM power_reserve_runs WHERE id=? AND watch_id=? AND state>=3"));
    query.addBindValue(runId);
    query.addBindValue(watchId);
    if (!query.exec())
    {
        setError(error, query.lastError().text());
        return false;
    }
    if (query.numRowsAffected() != 1)
    {
        setError(error, QStringLiteral("The selected Power Reserve run could not be deleted."));
        return false;
    }
    return true;
}
bool WatchDatabase::recoverPowerReserveRuns(QString *error)
{
    QSqlQuery query(mDatabase);
    if (!query.exec(QStringLiteral("UPDATE power_reserve_runs SET state=5,ended_utc=updated_utc,"
                                   "reason='The application or audio session ended without a final "
                                   "checkpoint; recovered as interrupted.' "
                                   "WHERE state<3")))
    {
        setError(error, query.lastError().text());
        return false;
    }
    return true;
}
