#include "WatchAnalysis/TraceLoader.h"
#include "WatchAnalysis/DialPositionTraceWidget.h"
#include "WatchAnalysis/TotalTraceWidget.h"
#include "WatchAnalysis/StyledTrace.h"
#include "WatchRecords/WatchDatabase.h"
#include <QCoreApplication>
#include <QDate>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace
{
void check(bool value, const char* message)
{
    if (!value) throw std::runtime_error(message);
}
void checked(bool value, const QString& error)
{
    if (!value || !error.isEmpty()) throw std::runtime_error(error.toStdString());
}
WatchAnalysis::TraceResult load(WatchAnalysis::TraceLoader& loader,
    const WatchAnalysis::TraceRequest& request, WatchAnalysis::TraceResult& result)
{
    loader.request(request);
    QElapsedTimer timer; timer.start();
    while (loader.busy())
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        check(timer.elapsed() < 30000, "provisional trace worker timed out");
        QThread::msleep(1);
    }
    checked(true, result.error);
    return result;
}
void inspect(const QString& path, const std::function<void(QSqlQuery&)>& action)
{
    const QString name = QStringLiteral("provisional-schema-test");
    {
        auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
        db.setDatabaseName(path);
        check(db.open(), "provisional inspection open failed");
        { QSqlQuery query(db); action(query); }
        db.close();
    }
    QSqlDatabase::removeDatabase(name);
}
void execute(QSqlQuery& query, const QString& sql)
{
    if (!query.exec(sql)) throw std::runtime_error(query.lastError().text().toStdString());
}
void verifyFrame(const WatchAnalysis::TraceSeries& frame)
{
    check(frame.x.size() == frame.provisional.size(), "trace status lost alignment");
    bool sawProvisional = false, sawComplete = false, sawSingleWarmup = false;
    int gaps = 0;
    for (qsizetype i = 0; i < frame.x.size(); ++i)
    {
        if (!std::isfinite(frame.rate[i])) { ++gaps; continue; }
        if (frame.provisional[i])
        {
            sawProvisional = true;
            check(frame.rate[i] == 1000, "provisional values mixed with accepted smoothing");
            if (std::abs(frame.x[i] - 200.0) < 1e-9) sawSingleWarmup = true;
        }
        else
        {
            sawComplete = true;
            check(frame.rate[i] == 10, "accepted smoothing included provisional readings");
        }
    }
    check(sawProvisional && sawComplete && sawSingleWarmup,
          "overview erased a short status segment");
    check(gaps == 1, "overview changed genuine gap count");
}
}

// Real SQLite, background worker and QCustomPlot checks. High provisional
// values make any accidental statistics/smoothing contamination unmistakable.
void verifyProvisionalTraces()
{
    QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("provisional.sqlite"));
    WatchDatabase db;
    QString error;
    checked(db.open(path, &error), error);
    WatchRecord record;
    record.ownerName = QStringLiteral("Warm-up verification");
    record.brand = QStringLiteral("Provisional capture");
    record.recordDate = QDate::currentDate();
    record.type = QStringLiteral("Men's watch");
    const auto watch = db.saveWatch(record, &error);
    checked(watch > 0, error);
    const auto start = QDateTime::currentDateTimeUtc();
    WatchPositionTestContext context;
    context.metadataAvailable = true;
    context.applicationVersion = QStringLiteral("15.9");
    const auto capture = db.beginPositionCapture(watch, QStringLiteral("DU"), start, context, &error);
    checked(capture > 0, error);
    QVector<WatchMeasurementSample> samples;
    qint64 accepted = 0;
    for (qint64 time = 5000; time <= 605000; time += 125)
    {
        const auto elapsed = time - 5000;
        if (elapsed > 400000 && elapsed < 406000) continue;
        WatchMeasurementSample sample;
        sample.elapsedMilliseconds = time;
        sample.recordedAtUtc = start.addMSecs(time);
        sample.provisional = elapsed < 30000 || elapsed == 200000
            || (elapsed >= 300000 && elapsed <= 330000);
        sample.rateSecondsPerDay = sample.provisional ? 1000 : 10;
        sample.amplitudeDegrees = sample.provisional ? 350 : 270;
        sample.beatErrorMilliseconds = sample.provisional ? 1.5 : .2;
        sample.rateSigmaSecondsPerDay = sample.provisional ? 100 : .5;
        sample.integrationWindowSeconds = 60;
        samples.push_back(sample);
        if (!sample.provisional) ++accepted;
    }
    checked(db.appendPositionCaptureSamples(capture, samples, &error), error);
    WatchPendingPositionCapture pending;
    checked(db.latestPendingPositionCapture(&pending, &error), error);
    check(pending.sampleCount == samples.size(), "pending recovery omitted provisional rows");
    WatchAnalysis::TraceResult result;
    WatchAnalysis::TraceLoader loader([&](auto frame) { result = std::move(frame); }, nullptr);
    WatchAnalysis::TraceRequest request;
    request.databasePath = path;
    request.access = db.traceReadAccess();
    request.watchId = watch;
    request.position = QStringLiteral("DU");
    request.pixelWidth = 128;
    request.live = true;
    request.livePosition = QStringLiteral("DU");
    request.captureId = capture;
    request.liveFirst = 5000;
    request.liveLast = 605000;
    for (bool smooth : {false, true})
    {
        request.smoothing = smooth;
        verifyFrame(load(loader, request, result).series.value(QStringLiteral("DU")));
    }
    checked(db.finalizePositionCapture(capture, start.addMSecs(605000), 605000, &error), error);
    const auto statistics = db.positionStatistics(watch, &error);
    checked(true, error);
    check(statistics.size() == 1 && statistics.front().sampleCount == accepted
        && statistics.front().averageRateSecondsPerDay == 10,
        "provisional readings entered accepted statistics");
    const auto contexts = db.positionTestContexts(watch, &error);
    checked(true, error);
    check(contexts.front().qualitySampleCount == accepted
        && contexts.front().averageRateSigmaSecondsPerDay == .5,
        "provisional quality contaminated accepted diagnostics");
    const auto acceptedSamples = db.measurementSamples(watch, QStringLiteral("DU"), &error);
    checked(true, error);
    check(acceptedSamples.size() == accepted, "stored Deviation source included provisional rows");
    const auto spreadsheet = db.allMeasurementSamples(watch, &error);
    checked(true, error);
    check(spreadsheet.size() == accepted, "accepted-only spreadsheet source changed");
    const auto printed = db.allMeasurementSamples(watch, &error, 32, 2000, true);
    checked(true, error);
    int printedGaps = 0;
    bool printedWarmup = false;
    for (const auto& sample : printed)
    {
        printedGaps += !std::isfinite(sample.rateSecondsPerDay);
        printedWarmup |= sample.provisional && sample.rateSecondsPerDay == 1000;
    }
    check(printedWarmup && printedGaps == 1, "PDF reduction erased status or invented gaps");
    request.live = false;
    verifyFrame(load(loader, request, result).series.value(QStringLiteral("DU")));

    // The pen split must not draw an accepted edge twice between warm-ups.
    QCustomPlot plot;
    auto* solid = plot.addGraph();
    auto* dashed = plot.addGraph();
    WatchAnalysis::configureProvisionalGraph(dashed, Qt::blue);
    WatchAnalysis::setStyledTrace(solid, dashed, {0, 1, 2, 3}, {5, 10, 10, 5}, {true, false, false, true});
    check(dashed->pen().style() == Qt::DashLine, "warm-up pen is not dashed");
    check(std::isnan(solid->data()->at(0)->value), "solid graph admitted a provisional value");
    bool split = false;
    for (auto it = dashed->data()->constBegin(); it != dashed->data()->constEnd(); ++it)
        split |= std::isnan(it->value);
    check(split, "dashed graph crossed a complete-only edge");

    // A valid warm-up-only capture is persisted with zero accepted samples.
    const auto only = db.beginPositionCapture(watch, QStringLiteral("DD"), start, context, &error);
    checked(only > 0, error);
    checked(db.appendPositionCaptureSamples(only, {samples.front()}, &error), error);
    checked(db.finalizePositionCapture(only, start.addMSecs(6000), 6000, &error), error);
    const auto sources = db.traceSources(watch, &error);
    checked(true, error);
    check(sources.size() == 2, "warm-up-only trace disappeared after save");
    const auto verifyWidget = [&](QWidget& widget, const QString& name) {
        widget.resize(1280, 820);
        widget.show();
        QElapsedTimer timer; timer.start();
        do
        {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
            check(timer.elapsed() < 30000, "provisional widget timed out");
            QThread::msleep(1);
        } while (widget.property("traceLoading").toBool());
        const auto plots = widget.findChildren<QCustomPlot*>();
        check(!plots.isEmpty(), "provisional widget has no plots");
        bool dashed = false;
        for (auto* panel : plots)
            for (int i = 0; i < panel->graphCount(); ++i)
                dashed |= panel->graph(i)->pen().style() == Qt::DashLine;
        check(dashed, "actual trace widget has no provisional pen");
        // Replots are normally queued. Complete them before inspecting the
        // screenshot, rather than capture the previous empty backing buffer.
        for (auto* panel : plots) panel->replot(QCustomPlot::rpImmediateRefresh);
        const auto artifacts = qEnvironmentVariable("CHRONOPULSE_TEST_ARTIFACTS");
        if (!artifacts.isEmpty())
        {
            QDir().mkpath(artifacts);
            check(widget.grab().save(QDir(artifacts).filePath(name)), "provisional visual fixture save failed");
        }
        widget.hide();
    };
    {
        DialPositionTraceWidget dial(&db);
        dial.setActiveWatch(watch, QStringLiteral("v15.9 warm-up verification"));
        dial.setPreferredPosition(QStringLiteral("DU"));
        verifyWidget(dial, QStringLiteral("v159-dial.png"));
        TotalTraceWidget total(&db);
        total.setActiveWatch(watch, QStringLiteral("v15.9 warm-up verification"));
        verifyWidget(total, QStringLiteral("v159-total.png"));
    }
    checked(db.validateIntegrity(&error), error);
    PowerReserve::Run legacyReserve;
    legacyReserve.watchId = watch;
    legacyReserve.position = QStringLiteral("DU");
    legacyReserve.startedUtc = start;
    legacyReserve.metadataJson = QStringLiteral("{}");
    const auto reserveId = db.createPowerReserveRun(legacyReserve, &error);
    checked(reserveId > 0, error);
    inspect(path, [&](QSqlQuery& query) {
        execute(query, QStringLiteral("INSERT INTO power_reserve_points VALUES(%1,5000,10,270,0,0)").arg(reserveId));
    });
    loader.cancel();
    db.close();
    checked(db.open(path, &error), error);
    request.access = db.traceReadAccess();
    verifyFrame(load(loader, request, result).series.value(QStringLiteral("DU")));
    db.close();

    // Reconstruct schema50, retain actual accepted rows, and verify rollback
    // when the new schema cannot be installed, followed by a successful retry.
    inspect(path, [&](QSqlQuery& query) {
        for (const auto& statement : {
            "DROP VIEW measurement_trace_samples", "DROP TABLE measurement_provisional_samples",
            "DROP VIEW position_capture_trace_samples", "DROP TABLE position_capture_provisional_samples",
            "DROP TABLE power_reserve_display_gaps", "ALTER TABLE power_reserve_points DROP COLUMN provisional",
            "PRAGMA user_version=50", "CREATE TABLE power_reserve_display_gaps(bad_column INTEGER)"})
            execute(query, QString::fromLatin1(statement));
    });
    check(!db.open(path, &error) && !error.isEmpty(), "failed migration unexpectedly opened");
    inspect(path, [&](QSqlQuery& query) {
        execute(query, QStringLiteral("PRAGMA user_version"));
        check(query.next() && query.value(0).toInt() == 50, "failed migration changed version");
        execute(query, QStringLiteral("SELECT COUNT(*) FROM measurement_samples"));
        check(query.next() && query.value(0).toLongLong() == accepted, "migration rollback lost measurements");
        execute(query, QStringLiteral("DROP TABLE power_reserve_display_gaps"));
    });
    error.clear();
    checked(db.open(path, &error), error);
    const auto migrated = db.measurementSamples(watch, QStringLiteral("DU"), &error);
    checked(true, error);
    check(migrated.size() == accepted, "schema50 migration changed accepted history");
    inspect(path, [&](QSqlQuery& query) {
        execute(query, QStringLiteral("SELECT provisional,rate FROM power_reserve_points WHERE run_id=%1").arg(reserveId));
        check(query.next() && !query.value(0).toBool() && query.value(1).toDouble() == 10,
            "schema50 migration changed legacy PR point status or value");
    });
    request.access = db.traceReadAccess();
    const auto migratedFrame = load(loader, request, result).series.value(QStringLiteral("DU"));
    check(std::none_of(migratedFrame.provisional.begin(), migratedFrame.provisional.end(), [](bool p) { return p; }),
        "migration reclassified old complete measurements as provisional");
}
