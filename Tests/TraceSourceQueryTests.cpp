#include "WatchRecords/TraceSourceQuery.h"
#include "WatchRecords/WatchDatabase.h"
#include "WatchAnalysis/TraceLoader.h"
#include <QCoreApplication>
#include <QDate>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QSqlError>
#include <QTemporaryDir>
#include <QThread>
#include <initializer_list>
#include <stdexcept>

namespace
{
void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}
void execute(QSqlQuery& query, const QString& statement)
{
    if (!query.exec(statement)) throw std::runtime_error(query.lastError().text().toStdString());
}
qint64 createWatch(WatchDatabase& database, const QString& brand)
{
    WatchRecord record;
    record.ownerName = QStringLiteral("Trace endpoint regression");
    record.brand = brand;
    record.recordDate = QDate::currentDate();
    record.type = QStringLiteral("Men's watch");
    QString error;
    const auto id = database.saveWatch(record, &error);
    if (id <= 0 || !error.isEmpty()) throw std::runtime_error(error.toStdString());
    return id;
}
qint64 addPosition(QSqlQuery& query, qint64 watch, const QString& position)
{
    query.prepare(QStringLiteral(
        "INSERT INTO position_tests(watch_id,position,started_utc,ended_utc)"
        " VALUES(:watch,:position,'2026-01-01T00:00:00Z','2026-01-01T00:00:06Z')"));
    query.bindValue(":watch", watch);
    query.bindValue(":position", position);
    if (!query.exec()) throw std::runtime_error(query.lastError().text().toStdString());
    return query.lastInsertId().toLongLong();
}
void addSamples(QSqlQuery& query, qint64 position, bool provisional,
                std::initializer_list<qint64> times)
{
    const QString table = provisional ? QStringLiteral("measurement_provisional_samples")
                                      : QStringLiteral("measurement_samples");
    query.prepare(QStringLiteral(
        "INSERT INTO %1(position_test_id,recorded_utc,elapsed_ms,rate_s_per_day,beat_error_ms,amplitude_deg)"
        " VALUES(:position,'2026-01-01T00:00:00Z',:elapsed,:rate,0.1,270)").arg(table));
    for (const auto time : times)
    {
        query.bindValue(":position", position);
        query.bindValue(":elapsed", time);
        query.bindValue(":rate", provisional ? 1000.0 : 10.0);
        if (!query.exec()) throw std::runtime_error(query.lastError().text().toStdString());
    }
}
WatchAnalysis::TraceResult load(WatchAnalysis::TraceLoader& loader,
    const WatchAnalysis::TraceRequest& request, WatchAnalysis::TraceResult& result)
{
    loader.request(request);
    QElapsedTimer timer; timer.start();
    while (loader.busy())
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        require(timer.elapsed() < 30000, "endpoint regression trace request timed out");
        QThread::msleep(1);
    }
    if (!result.error.isEmpty()) throw std::runtime_error(result.error.toStdString());
    return result;
}
}

// Real schema and both public read paths, with a large unrelated history.
// Query-plan checks catch unbounded sample scans without flaky wall-clock limits.
void verifyTraceSourceQueries()
{
    QTemporaryDir directory;
    require(directory.isValid(), "endpoint regression temporary directory failed");
    const auto path = directory.filePath(QStringLiteral("trace-endpoints.sqlite"));
    WatchDatabase database;
    QString error;
    require(database.open(path, &error), "endpoint regression database open failed");
    const auto watch = createWatch(database, QStringLiteral("Endpoint cases"));
    const auto otherWatch = createWatch(database, QStringLiteral("Large unrelated history"));
    const auto emptyWatch = createWatch(database, QStringLiteral("No position history"));
    const QString connection = QStringLiteral("trace-endpoint-fixture");
    {
        auto sql = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        sql.setDatabaseName(path);
        require(sql.open(), "endpoint fixture connection failed");
        {
            QSqlQuery query(sql);
            execute(query, QStringLiteral("PRAGMA foreign_keys=ON"));
            require(sql.transaction(), "endpoint fixture transaction failed");
            const auto du = addPosition(query, watch, "DU");
            addSamples(query, du, false, {1000, 3000});
            const auto dd = addPosition(query, watch, "DD");
            addSamples(query, dd, true, {0}); // A single provisional endpoint at zero.
            const auto cl = addPosition(query, watch, "CL");
            addSamples(query, cl, false, {2000, 4000});
            addSamples(query, cl, true, {0, 6000}); // Provisional values extend both ends.
            const auto cd = addPosition(query, watch, "CD");
            addSamples(query, cd, false, {0, 6000});
            addSamples(query, cd, true, {2000, 4000}); // Accepted values extend both ends.
            const auto cr = addPosition(query, watch, "CR");
            addSamples(query, cr, false, {1000, 1000});
            addSamples(query, cr, true, {1000, 1000}); // Equal timestamps and overlapping IDs.
            addPosition(query, watch, "CU"); // Both source tables empty: omit this position.
            const auto large = addPosition(query, otherWatch, "DU");
            execute(query, QStringLiteral(
                "WITH RECURSIVE n(x) AS (SELECT 0 UNION ALL SELECT x+1 FROM n WHERE x<599999)"
                " INSERT INTO measurement_samples(position_test_id,recorded_utc,elapsed_ms,rate_s_per_day,beat_error_ms,amplitude_deg)"
                " SELECT %1,'2026-01-01T00:00:00Z',x*250,10,0.1,270 FROM n").arg(large));
            require(sql.commit(), "endpoint fixture commit failed");

            query.prepare(QStringLiteral("EXPLAIN QUERY PLAN ") + WatchTraceStorage::sourceBoundsQuery());
            query.bindValue(":watch", watch);
            if (!query.exec()) throw std::runtime_error(query.lastError().text().toStdString());
            int acceptedSeeks = 0, provisionalSeeks = 0;
            while (query.next())
            {
                const auto detail = query.value(3).toString().toUpper();
                require(!detail.contains("SCAN MEASUREMENT_")
                    && !detail.contains("SCAN TABLE MEASUREMENT_"),
                    "trace endpoint lookup scans measurement history");
                if (!detail.contains("SEARCH") || !detail.contains("INDEX")) continue;
                if (detail.contains("MEASUREMENT_SAMPLES")) ++acceptedSeeks;
                if (detail.contains("MEASUREMENT_PROVISIONAL_SAMPLES")) ++provisionalSeeks;
            }
            require(acceptedSeeks == 2 && provisionalSeeks == 2,
                    "trace endpoint lookup must use four indexed seeks per position");
        }
        sql.close();
    }
    QSqlDatabase::removeDatabase(connection);

    const auto sources = database.traceSources(watch, &error);
    require(error.isEmpty() && sources.size() == 5, "endpoint metadata omitted a populated position");
    struct Expected { const char* position; qint64 first; qint64 last; };
    const Expected expected[] = {{"DU", 1000, 3000}, {"DD", 0, 0}, {"CL", 0, 6000},
                                 {"CD", 0, 6000}, {"CR", 1000, 1000}};
    for (int i = 0; i < 5; ++i)
        require(sources[i].position == expected[i].position
            && sources[i].firstElapsedMilliseconds == expected[i].first
            && sources[i].lastElapsedMilliseconds == expected[i].last,
            "accepted/provisional endpoints or source order changed");
    require(database.traceSources(emptyWatch, &error).isEmpty() && error.isEmpty(),
            "empty watch returned a trace source");
    require(database.traceSources(-123, &error).isEmpty() && error.isEmpty(),
            "missing watch returned a trace source");

    WatchAnalysis::TraceResult result;
    WatchAnalysis::TraceLoader loader([&](auto frame) { result = std::move(frame); }, nullptr);
    WatchAnalysis::TraceRequest request;
    request.databasePath = path;
    request.access = database.traceReadAccess();
    request.watchId = watch;
    request.smoothing = false;
    const auto total = load(loader, request, result);
    require(total.series.size() == 5 && total.extentSeconds == 14,
            "Total Trace changed concatenated extent or omitted a zero-length position");
    const QStringList recordedPositions = {"DU", "DD", "CL", "CD", "CR"};
    require(total.positionsWithData == recordedPositions,
            "record-wide positions omitted accepted or warm-up-only history");
    request.viewport.setExtent(14);
    request.viewport.selectDuration(1);
    request.viewport.navigate(3, 4);
    const auto narrow = load(loader, request, result);
    require(narrow.series.size() == 1 && narrow.series.contains("CL")
        && narrow.positionsWithData == recordedPositions,
        "legend membership followed the viewport or loaded off-screen samples");
    request.viewport.selectDuration(-1);
    request.position = "CL";
    const auto dial = load(loader, request, result);
    const auto frame = dial.series.value("CL");
    require(dial.extentSeconds == 6 && frame.x.size() == 4
        && frame.x.front() == 0 && frame.x.back() == 6
        && frame.provisional.front() && frame.provisional.back(),
        "Dial Trace clipped provisional endpoints");
    request.position = "CU";
    request.allowPositionFallback = true;
    request.allowedPositions = {QStringLiteral("DD")};
    const auto fallback = load(loader, request, result);
    const auto warmup = fallback.series.value("DD");
    require(fallback.position == "DD" && warmup.x.size() == 1 && warmup.provisional.front(),
            "position fallback lost a warm-up-only recording");

    request.position.clear();
    request.allowPositionFallback = false;
    request.allowedPositions.clear();
    request.live = true;
    request.livePosition = "DD";
    const auto waiting = load(loader, request, result);
    require(!waiting.series.contains("DD") && waiting.positionsWithData == recordedPositions,
            "an empty live replacement hid the saved position's legend entry");

    // A new position enters the legend once it has valid live data, even if
    // only an uncommitted provisional sample exists. Clearing it removes that
    // membership because this position has no saved history.
    request.livePosition = "CU";
    request.liveFirst = request.liveLast = 0;
    WatchMeasurementSample live;
    live.elapsedMilliseconds = 0;
    live.rateSecondsPerDay = 1000;
    live.amplitudeDegrees = 270;
    live.beatErrorMilliseconds = 0.1;
    live.provisional = true;
    request.tail = {live};
    const auto newPosition = load(loader, request, result);
    require(newPosition.positionsWithData.contains("CU")
        && newPosition.series.value("CU").provisional == QVector<bool>{true},
        "uncommitted provisional history did not enter record-wide membership");
    request.liveFirst = request.liveLast = -1;
    request.tail.clear();
    const auto cleared = load(loader, request, result);
    require(cleared.positionsWithData == recordedPositions,
            "discarded live-only data left stale record-wide membership");
    request.live = false;
    request.watchId = emptyWatch;
    const auto empty = load(loader, request, result);
    require(empty.positionsWithData.isEmpty() && empty.series.isEmpty() && !empty.hasSources,
            "empty record retained another watch's legend membership");
}
