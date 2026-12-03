#include "PowerReserve/PowerReserveModel.h"
#include "PowerReserve/PowerReserveStorage.h"
#include "PowerReserve/PowerReserveIo.h"
#include "PowerReserve/PowerReserveController.h"
#include "PowerReserve/PowerReserveWidget.h"
#include "WatchRecords/WatchDatabase.h"
#include "Theme/ChronoPulseTheme.h"
#include "qcustomplot.h"
#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QPushButton>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTableWidget>
#include <QTimer>
#include <QDir>
#include <QThread>
#include <QVariant>
#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace
{
using namespace PowerReserve;
void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}
void noError(const QString &error)
{
    if (!error.isEmpty())
        throw std::runtime_error(error.toStdString());
}
void waitFor(const std::function<bool()> &complete)
{
    QElapsedTimer timer;
    timer.start();
    while (!complete())
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(1);
        require(timer.elapsed() < 15000, "asynchronous operation timed out");
    }
}
void establish(Model &model, qint64 from = 0)
{
    for (qint64 t = from; t <= from + 750; t += 250)
        model.acceptedBeat(t, 250);
}
void modelTests()
{
    Model empty;
    empty.audioAdvanced(24 * 3600000);
    require(empty.state() == State::WaitingForBeats,
            "no initial ticking must not certify exhaustion");
    empty.acceptedBeat(1000, 250);
    empty.acceptedBeat(2000, 250);
    require(empty.lastBeat() < 0, "isolated clicks established ticking");

    Model end;
    establish(end);
    end.audioAdvanced(2750);
    require(end.state() == State::NoBeats, "missing beats should display countdown");
    end.acceptedBeat(120000, 250); // One random click during confirmation.
    end.audioAdvanced(180749);
    require(isActive(end.state()), "completed before three minutes");
    end.audioAdvanced(180750);
    require(end.state() == State::Completed && end.lastBeat() == 750,
            "confirmation included silence or an isolated click in reserve");

    Model resume;
    establish(resume);
    resume.audioAdvanced(150000);
    establish(resume, 179000);
    resume.audioAdvanced(180750);
    require(resume.state() == State::Ticking, "credible returning beats did not reset countdown");
    resume.audioAdvanced(359750);
    require(resume.state() == State::Completed && resume.lastBeat() == 179750,
            "new countdown origin incorrect");

    Model late;
    establish(late);
    establish(late, 181000); // All events delivered before the enclosing PCM slice closes.
    late.audioAdvanced(182000);
    require(late.state() == State::Completed && late.lastBeat() == 750,
            "a late returning batch erased the preceding three-minute stop");

    Model weak;
    establish(weak);
    for (qint64 t = 1000; t <= 1000000; t += 250)
    {
        weak.acceptedBeat(t, 250);
        weak.audioAdvanced(t);
    }
    require(weak.state() == State::Ticking, "missing amplitude readings ended credible ticking");
    weak.stop(true);
    require(weak.state() == State::Interrupted, "known interruption became completed reserve");

    Model integral;
    require(integral.measurement(20000, 864, 300), "first measurement rejected");
    integral.measurement(21000, 864, 299);
    integral.measurement(22000, 864, 298);
    integral.invalidateMeasurement();
    integral.measurement(25000, -864, 297);
    integral.measurement(26000, -864, 296);
    require(std::abs(integral.accumulatedSeconds() - 0.01) < 1e-12,
            "integral sign, units or missing-interval handling incorrect");
    require(integral.covered() == 3000 && integral.gapCount() == 2,
            "measurement coverage included warmup or gaps");
    require(!integral.measurement(26000, 42, 200), "duplicate time accepted");
    require(!integral.measurement(27000, std::numeric_limits<double>::quiet_NaN(), 200),
            "NaN accepted");

    Model tail;
    establish(tail);
    tail.measurement(0, 25, 280);
    tail.measurement(500, 25, 280);
    tail.audioAdvanced(180750);
    tail.stop(false);
    const auto trailingGaps = tail.takeGaps();
    require(trailingGaps.size() == 1 && trailingGaps.front().first == 500 &&
                trailingGaps.front().last == 750,
            "final measurement gap included confirmation time or disappeared");
    tail.stop(false);
    require(tail.takeGaps().empty(), "repeated finalization duplicated the trailing gap");

    Model extrema;
    for (qint64 t = 0; t < 10000; t += 125)
        extrema.measurement(t, t == 3125 ? 90 : 25, t == 4875 ? 100 : 280);
    extrema.finishTrend();
    const auto points = extrema.takePoints();
    require(points.size() <= 8, "ten-second trend bucket exceeded its representative budget");
    require(std::any_of(points.begin(), points.end(),
                        [](const Point &p) { return p.milliseconds == 3125 && p.rate == 90; }),
            "rate spike discarded");
    require(std::any_of(points.begin(), points.end(), [](const Point &p)
                        { return p.milliseconds == 4875 && p.amplitude == 100; }),
            "amplitude dip discarded");
    require(points.front().milliseconds == 0 && points.back().milliseconds == 9875,
            "bucket endpoints discarded");
}

qint64 watch(WatchDatabase &database)
{
    WatchRecord r;
    r.ownerName = QStringLiteral("Power Reserve Tests");
    r.brand = QStringLiteral("Test Movement");
    r.recordDate = QDate::currentDate();
    r.type = QStringLiteral("Men's watch");
    QString error;
    const auto id = database.saveWatch(r, &error);
    noError(error);
    return id;
}
Run newRun(WatchDatabase &db, qint64 watchId)
{
    Run run;
    run.watchId = watchId;
    run.position = QStringLiteral("DU");
    run.metadataJson = QStringLiteral("{\"test\":true}");
    run.startedUtc = QDateTime::currentDateTimeUtc();
    run.updatedUtc = run.startedUtc;
    QString error;
    run.id = db.createPowerReserveRun(run, &error);
    noError(error);
    require(run.id > 0, "run creation failed");
    return run;
}
void sql(const QString &path, const std::function<void(QSqlDatabase &)> &work)
{
    const QString name = QStringLiteral("power-reserve-test-inspection");
    {
        auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
        db.setDatabaseName(path);
        require(db.open(), "test connection failed");
        QSqlQuery pragma(db);
        require(pragma.exec(QStringLiteral("PRAGMA foreign_keys=ON")), "foreign keys not enabled");
        work(db);
        db.close();
    }
    QSqlDatabase::removeDatabase(name);
}
void execute(const QString &path, const QString &statement)
{
    sql(path,
        [&](QSqlDatabase &db)
        {
            QSqlQuery q(db);
            if (!q.exec(statement))
                noError(q.lastError().text());
        });
}
void save(Io &io, WatchDatabase &db, const Checkpoint &checkpoint)
{
    bool done = false;
    QString error;
    io.save(db.databaseFilePath(), db.traceReadAccess(), checkpoint,
            [&](QString result)
            {
                error = result;
                done = true;
            });
    waitFor([&] { return done; });
    noError(error);
}
PlotFrame plot(Io &io, WatchDatabase &db, qint64 id, qint64 first, qint64 last, int budget = 800)
{
    PlotRequest request;
    request.path = db.databaseFilePath();
    request.access = db.traceReadAccess();
    request.runId = id;
    request.first = first;
    request.last = last;
    request.pointBudget = budget;
    bool done = false;
    PlotFrame result;
    io.plot(request,
            [&](PlotFrame frame)
            {
                result = std::move(frame);
                done = true;
            });
    waitFor([&] { return done; });
    noError(result.error);
    return result;
}

void persistenceAndPlotTests(WatchDatabase &database, qint64 id)
{
    Io io;
    Checkpoint checkpoint;
    checkpoint.run = newRun(database, id);
    Model model;
    constexpr qint64 last = 80LL * 3600000;
    constexpr qint64 spike = 36LL * 3600000 + 123000;
    // Eighty-hour fixture: each second is measured; persisted data contains
    // true extrema, not every-Nth samples. The single spike must survive a
    // full-run overview and a fine viewport around that same source time.
    for (qint64 t = 0; t <= last; t += 1000)
    {
        if (t >= 150000 && t < 175000)
            continue;
        model.measurement(t, t == spike ? 90 : 25 + std::sin(t / 4000000.0),
                          300 - 180.0 * t / last);
    }
    model.finishTrend();
    checkpoint.points = model.takePoints();
    checkpoint.gaps = model.takeGaps();
    checkpoint.run.state = State::Completed;
    checkpoint.run.lastBeatMilliseconds = last;
    checkpoint.run.observedMilliseconds = checkpoint.run.elapsedMilliseconds =
        last + confirmationMilliseconds;
    checkpoint.run.coveredMilliseconds = model.covered();
    checkpoint.run.accumulatedSeconds = model.accumulatedSeconds();
    checkpoint.run.gapCount = model.gapCount();
    checkpoint.run.gapMilliseconds = model.gapMilliseconds();
    checkpoint.run.updatedUtc = checkpoint.run.endedUtc =
        checkpoint.run.startedUtc.addMSecs(last + confirmationMilliseconds);
    save(io, database, checkpoint);
    save(io, database, checkpoint); // Idempotent retry.
    sql(database.databaseFilePath(),
        [&](QSqlDatabase &db)
        {
            QSqlQuery q(db);
            require(q.exec(QStringLiteral("SELECT count(*) FROM power_reserve_points")) && q.next(),
                    "count query failed");
            require(q.value(0).toLongLong() == static_cast<qint64>(checkpoint.points.size()),
                    "retry duplicated samples");
        });
    auto full = plot(io, database, checkpoint.run.id, 0, last);
    require(full.seconds.size() <= 1700, "full-run frame is not bounded");
    require(std::abs(full.seconds.front()) < 0.001 &&
                std::abs(full.seconds.back() - last / 1000.0) < 0.001,
            "full-run endpoints were lost");
    require(*std::max_element(full.rate.cbegin(), full.rate.cend()) == 90,
            "overview lost a real spike");
    require(
        std::any_of(full.rate.cbegin(), full.rate.cend(), [](double x) { return std::isnan(x); }),
        "overview healed a measurement gap");
    auto zoom = plot(io, database, checkpoint.run.id, spike - 30000, spike + 30000);
    const auto where = std::find(zoom.rate.cbegin(), zoom.rate.cend(), 90);
    require(where != zoom.rate.cend(), "zoom lost source spike");
    require(std::abs(zoom.seconds[where - zoom.rate.cbegin()] - spike / 1000.0) < 0.001,
            "zoom moved spike timestamp");
    auto gapView = plot(io, database, checkpoint.run.id, 140000, 185000);
    require(std::any_of(gapView.rate.cbegin(), gapView.rate.cend(),
                        [](double x) { return std::isnan(x); }),
            "fine view healed gap");

    auto partial = newRun(database, id);
    partial.state = State::Stopped;
    partial.endedUtc = partial.updatedUtc;
    save(io, database, {partial, {{0, 12, 280, 0}}, {}});
    QString error;
    require(!database.deletePowerReserveRun(id + 1, partial.id, &error),
            "another watch could delete this history");
    error.clear();
    require(database.deletePowerReserveRun(id, partial.id, &error), "history deletion failed");
    noError(error);
    sql(database.databaseFilePath(),
        [&](QSqlDatabase &db)
        {
            QSqlQuery q(db);
            require(
                q.exec(QStringLiteral("SELECT count(*) FROM power_reserve_points WHERE run_id=%1")
                           .arg(partial.id)) &&
                    q.next(),
                "cascade check failed");
            require(q.value(0).toInt() == 0, "history deletion left orphan trend points");
        });
    require(database.positionSummaries(id, &error).size() == 0,
            "power reserve changed ordinary position data");
    noError(error);
    require(database.powerReserveRuns(id, &error).front().lastBeatMilliseconds == last,
            "stored reserve includes confirmation");
    noError(error);

    bool stale = false, current = false;
    PlotRequest request;
    request.path = database.databaseFilePath();
    request.access = database.traceReadAccess();
    request.runId = checkpoint.run.id;
    request.last = last;
    io.plot(request, [&](PlotFrame) { stale = true; });
    io.plot(request, [&](PlotFrame) { current = true; });
    waitFor([&] { return current; });
    require(!stale, "superseded plot callback was delivered");
}

void provisionalPowerReserveTests(WatchDatabase& database, qint64 id)
{
    Model model, acceptedOnly;
    constexpr qint64 last = 2 * 3600000;
    for (qint64 time = 0; time <= last; time += 1000)
    {
        if (time > 60000 && time < 65000) continue;
        const bool provisional = time < 30000 || time == 3600000;
        require(model.measurement(time, provisional ? 1000 : 10, provisional ? 350 : 270, provisional),
            "provisional model sample rejected");
        if (provisional) acceptedOnly.invalidateMeasurement();
        else acceptedOnly.measurement(time, 10, 270);
    }
    require(model.covered() == acceptedOnly.covered()
        && model.accumulatedSeconds() == acceptedOnly.accumulatedSeconds(),
        "provisional readings changed integrated gain/loss or coverage");
    model.stop(false);
    Io io;
    Checkpoint checkpoint;
    checkpoint.run = newRun(database, id);
    checkpoint.run.state = State::Stopped;
    checkpoint.run.elapsedMilliseconds = last;
    checkpoint.run.coveredMilliseconds = model.covered();
    checkpoint.run.accumulatedSeconds = model.accumulatedSeconds();
    checkpoint.points = model.takePoints();
    checkpoint.gaps = model.takeGaps();
    const auto display = model.takeDisplayGaps();
    require(display.size() == 1, "actual source loss did not remain a separate display gap");
    checkpoint.gaps.insert(checkpoint.gaps.end(), display.begin(), display.end());
    save(io, database, checkpoint);
    save(io, database, checkpoint);
    const auto verify = [](const PlotFrame& frame) {
        bool provisional = false, single = false;
        int rateGaps = 0;
        for (qsizetype i = 0; i < frame.seconds.size(); ++i)
        {
            if (!std::isfinite(frame.rate[i])) { ++rateGaps; continue; }
            if (!frame.provisional[i]) continue;
            provisional = true;
            single |= frame.seconds[i] == 3600;
            require(std::isnan(frame.accumulated[i]), "provisional point has accumulated gain/loss");
        }
        require(provisional && single, "PR overview erased provisional segment");
        require(rateGaps == 1, "PR display gap differs from actual source loss");
    };
    verify(plot(io, database, checkpoint.run.id, 0, last));
    auto detail = plot(io, database, checkpoint.run.id, 3590000, 3610000);
    require(std::any_of(detail.provisional.begin(), detail.provisional.end(), [](bool p) { return p; }),
        "PR fine zoom lost warm-up status");
    std::vector<Point> printed;
    QString error;
    require(database.powerReserveReportPoints(id, checkpoint.run.id, &printed, &error, 32),
        "provisional PR report query failed");
    noError(error);
    require(std::any_of(printed.begin(), printed.end(), [](const Point& p) {
        return p.provisional && p.milliseconds == 3600000 && std::isnan(p.accumulatedSeconds);
    }), "PR print reduction lost provisional status or calculated an estimate");
    const auto artifacts = qEnvironmentVariable("CHRONOPULSE_TEST_ARTIFACTS");
    if (!artifacts.isEmpty())
    {
        PowerReserveWidget widget(&database);
        widget.setActiveWatch(id, QStringLiteral("v15.9 provisional Power Reserve verification"));
        QString startError;
        require(widget.beginRun(QStringLiteral("DU"), QStringLiteral("{}"), &startError),
            "provisional widget acquisition did not start");
        noError(startError);
        auto* live = widget.controller();
        AudioHealth health{Controller::steadyMilliseconds(), Controller::steadyMilliseconds(), 0};
        live->tick(health);
        for (qint64 time = 0; time <= 60000; time += 250)
        {
            if (time > 45000 && time < 48000) continue;
            live->acceptedBeat(time, 250);
            live->measurement(time / 250, time, 10 + 2 * std::sin(time / 5000.0),
                270 + 5 * std::cos(time / 5000.0), time < 15000 || (time >= 30000 && time < 35000));
        }
        live->audioAdvanced(60000);
        live->tick(health);
        widget.resize(1280, 820);
        widget.show();
        waitFor([&] {
            const auto plots = widget.findChildren<QCustomPlot*>();
            return !plots.isEmpty() && !plots.front()->graph(1)->data()->isEmpty();
        });
        for (auto* panel : widget.findChildren<QCustomPlot*>()) panel->replot(QCustomPlot::rpImmediateRefresh);
        QDir().mkpath(artifacts);
        require(widget.grab().save(QDir(artifacts).filePath(QStringLiteral("v159-power-reserve.png"))),
            "PR provisional visual fixture save failed");
    }
}

void controllerTests(WatchDatabase &database, qint64 id)
{
    Io io;
    Controller controller(&database, &io);
    QString error;
    require(controller.begin(id, QStringLiteral("DU"), 252000000, QStringLiteral("{}"), &error),
            "controller start failed");
    noError(error);
    AudioHealth health{Controller::steadyMilliseconds(), Controller::steadyMilliseconds(), 0};
    controller.tick(health);
    for (qint64 t = 0; t <= 750; t += 250)
        controller.acceptedBeat(t, 250);
    controller.audioAdvanced(180749);
    require(controller.active(), "controller completed too early");
    controller.audioAdvanced(180750);
    require(!controller.active(), "controller failed to stop");
    require(controller.run().state == State::Completed, "completed controller state incorrect");
    waitFor([&] { return !controller.saving(); });
    noError(controller.saveError());

    require(controller.begin(id, QStringLiteral("DD"), 252000000, QStringLiteral("{}"), &error),
            "second controller start failed");
    health = {Controller::steadyMilliseconds(), Controller::steadyMilliseconds(), 5001};
    controller.tick(health);
    require(controller.run().state == State::Interrupted, "missing PCM became a stopped watch");
    waitFor([&] { return !controller.saving(); });

    require(controller.begin(id, QStringLiteral("DU"), 252000000, QStringLiteral("{}"), &error),
            "third controller start failed");
    health = {Controller::steadyMilliseconds(), Controller::steadyMilliseconds(), 0};
    controller.tick(health);
    controller.measurement(1, 20000, 25, 280);
    execute(
        database.databaseFilePath(),
        QStringLiteral("CREATE TRIGGER fail_power_checkpoint BEFORE UPDATE ON power_reserve_runs "
                       "BEGIN SELECT RAISE(ABORT,'deliberate checkpoint failure'); END"));
    controller.finish(false, QStringLiteral("Manual stop"));
    waitFor([&] { return !controller.saveError().isEmpty(); });
    require(controller.saving(), "failed checkpoint was discarded");
    execute(database.databaseFilePath(), QStringLiteral("DROP TRIGGER fail_power_checkpoint"));
    controller.retrySave();
    waitFor([&] { return !controller.saving(); });
    noError(controller.saveError());

    require(controller.begin(id, QStringLiteral("CL"), 252000000, QStringLiteral("{}"), &error),
            "shutdown controller start failed");
    health = {Controller::steadyMilliseconds(), Controller::steadyMilliseconds(), 0};
    controller.tick(health);
    controller.measurement(1, 20000, 26, 270);
    noError(controller.shutdown()); // No GUI acknowledgement required for final durability.
    const auto rows = database.powerReserveRuns(id, &error);
    noError(error);
    require(rows.front().state == State::Interrupted, "exit lost terminal state");
}

void controllerBphChangeTests(WatchDatabase &database, qint64 id)
{
    Io io;
    Controller controller(&database, &io);
    QString error;
    require(controller.begin(id, QStringLiteral("DU"), 172800000, QStringLiteral("{}"), &error),
            "BPH continuation controller start failed");
    noError(error);
    AudioHealth health{Controller::steadyMilliseconds(), Controller::steadyMilliseconds(), 0};
    controller.tick(health);
    for (qint64 t = 0; t <= 750; t += 250) controller.acceptedBeat(t, 250);
    controller.measurement(42, 1000, 864, 280);
    controller.measurement(43, 2000, 864, 275);
    controller.audioAdvanced(2000);
    controller.tick(health);
    const auto before = controller.run();

    controller.nominalBphChanged();
    // The new fit may reuse index 43; rejecting it would lose the first point
    // and inflate the following gap. Source time, not index, remains monotonic.
    controller.measurement(43, 2100, -864, 270);
    controller.measurement(44, 2200, -864, 265);
    controller.audioAdvanced(2200);
    controller.tick(health);
    require(controller.active() && controller.run().id == before.id
            && controller.run().startedUtc == before.startedUtc
            && controller.run().lastBeatMilliseconds == before.lastBeatMilliseconds
            && controller.run().observedMilliseconds == before.observedMilliseconds + 200,
            "BPH change replaced the run, source origin, or last credible beat");
    require(controller.run().coveredMilliseconds == 1100
            && controller.run().gapCount == 2
            && std::abs(controller.run().accumulatedSeconds - 0.009) < 1e-12,
            "reused beat index lost measurements or old/new rate fits were integrated together");
    controller.finish(false, QStringLiteral("User stopped after nominal BPH change"));
    waitFor([&] { return !controller.saving(); });
    noError(controller.saveError());
    const auto rows = database.powerReserveRuns(id, &error);
    noError(error);
    const auto saved = std::find_if(rows.begin(), rows.end(), [&](const Run& run)
                                   { return run.id == before.id; });
    require(saved != rows.end() && saved->state == State::Stopped
            && saved->coveredMilliseconds == 1100
            && saved->lastBeatMilliseconds == before.lastBeatMilliseconds,
            "checkpoint lost continuous observation across BPH change");
    std::vector<Point> points;
    require(database.powerReserveReportPoints(id, before.id, &points, &error), "saved BPH transition read failed");
    noError(error);
    require(std::any_of(points.begin(), points.end(), [](const Point& point) { return point.rate == 864; })
            && std::any_of(points.begin(), points.end(), [](const Point& point) { return point.rate == -864; })
            && std::any_of(points.begin(), points.end(), [](const Point& point) { return std::isnan(point.rate); }),
            "saved pre/post-BPH curves or gap were lost");

    require(controller.begin(id, QStringLiteral("DU"), 172800000, QStringLiteral("{}"), &error),
            "BPH interruption fixture start failed");
    health = {Controller::steadyMilliseconds(), Controller::steadyMilliseconds(), 0};
    controller.tick(health);
    controller.nominalBphChanged();
    health.maximumPacketGapMs = 5001;
    controller.tick(health);
    require(controller.run().state == State::Interrupted
            && controller.run().reason.contains(QStringLiteral("Audio packet delivery gap"))
            && controller.run().reason.contains(QStringLiteral("5001")),
            "BPH continuation suppressed a real audio discontinuity or its specific cause");
    const auto interruption = controller.run().reason;
    controller.nominalBphChanged();
    controller.finish(false, QStringLiteral("Later host shutdown"));
    require(controller.run().reason == interruption, "later BPH/stop notification replaced the original cause");
    waitFor([&] { return !controller.saving(); });
    noError(controller.saveError());
}

void migrationAndRecoveryTests(const QString &path)
{
    qint64 id = -1;
    {
        WatchDatabase db;
        QString error;
        require(db.open(path, &error), "migration fixture create failed");
        noError(error);
        id = watch(db);
    }
    execute(path, QStringLiteral("DROP TABLE power_reserve_points"));
    execute(path, QStringLiteral("DROP TABLE power_reserve_gaps"));
    execute(path, QStringLiteral("DROP TABLE power_reserve_runs"));
    execute(path, QStringLiteral("DROP TABLE power_reserve_display_gaps"));
    execute(path, QStringLiteral("DROP VIEW measurement_trace_samples"));
    execute(path, QStringLiteral("DROP TABLE measurement_provisional_samples"));
    execute(path, QStringLiteral("PRAGMA user_version=49"));
    {
        WatchDatabase db;
        QString error;
        require(db.open(path, &error), "schema 49 migration failed");
        noError(error);
        WatchRecord record;
        require(db.watchById(id, &record, &error), "migration lost watch");
        noError(error);
        newRun(db, id); // Deliberately leave a checkpoint in an active state.
    }
    {
        WatchDatabase db;
        QString error;
        require(db.open(path, &error), "recovery open failed");
        noError(error);
        const auto rows = db.powerReserveRuns(id, &error);
        noError(error);
        require(rows.size() == 1 && rows.front().state == State::Interrupted,
                "unfinished run was not recovered as interrupted");
        require(rows.front().lastBeatMilliseconds == -1, "recovery invented a stopping time");
        sql(path,
            [&](QSqlDatabase &sqlDb)
            {
                QSqlQuery q(sqlDb);
                require(q.exec(QStringLiteral("PRAGMA user_version")) && q.next(),
                        "schema query failed");
                require(q.value(0).toInt() == 51, "migration did not advance to schema 51");
            });
    }
}

void widgetTests(WatchDatabase &db, qint64 id)
{
    PowerReserveWidget widget(&db);
    widget.setActiveWatch(
        id, QStringLiteral("Active record: Test Movement • Power Reserve Verification"));
    widget.resize(1380, 820);
    widget.show();
    QCoreApplication::processEvents();
    QString error;
    require(widget.validateStart(QStringLiteral("DU"), &error), "valid widget setup refused start");
    require(widget.validateStart(QStringLiteral("DU"), nullptr),
            "validation unexpectedly required error output");
    require(widget.beginRun(QStringLiteral("DU"), QStringLiteral("{}"), &error),
            "widget begin failed");
    noError(error);
    auto *controller = widget.controller();
    AudioHealth health{Controller::steadyMilliseconds(), Controller::steadyMilliseconds(), 0};
    controller->tick(health);
    for (qint64 t = 0; t <= 750; t += 250)
        controller->acceptedBeat(t, 250);
    for (qint64 t = 20000; t <= 25000; t += 250)
        controller->measurement(t, t, 24 + std::sin(t / 1000.0), 280);
    controller->audioAdvanced(180750);
    waitFor([&] { return !controller->saving(); });
    widget.setHostRunState(false);
    // Open the actual history dialog and inspect the 80-hour fixture. This
    // tests selection without adding a production-only preview or test hook.
    QTimer::singleShot(0, &widget,
                       [&]
                       {
                           auto *table = widget.findChild<QTableWidget *>();
                           require(table, "Power Reserve history table missing");
                           for (int row = 0; row < table->rowCount(); ++row)
                           {
                               if (table->item(row, 3)->text() == QStringLiteral("80:00:00"))
                               {
                                   table->selectRow(row);
                                   table->cellDoubleClicked(row, 0);
                                   return;
                               }
                           }
                           throw std::runtime_error("80-hour fixture missing from history");
                       });
    for (auto *button : widget.findChildren<QPushButton *>())
        if (button->text() == QStringLiteral("Test History"))
        {
            button->click();
            break;
        }
    const auto plots = widget.findChildren<QCustomPlot *>();
    waitFor(
        [&]
        {
            return plots.size() == 2 && plots[0]->graph(0)->dataCount() > 0 &&
                   (plots[0]->graph(0)->data()->constEnd() - 1)->key >= 80 * 3600;
        });
    require(!widget.validateStart(QStringLiteral("DU"), nullptr),
            "history view started another run without returning to setup");
    QCoreApplication::processEvents();
    require(plots[0]->axisRect()->left() == plots[1]->axisRect()->left() &&
                plots[0]->axisRect()->right() == plots[1]->axisRect()->right(),
            "history plots did not align equal elapsed times on the first frame");
    for (auto *p : plots)
    {
        require(!p->graph(0)->adaptiveSampling(),
                "Power Reserve plot double-decimates prepared data");
        require(p->plottingHints().testFlag(QCP::phFastPolylines),
                "Power Reserve fast lines missing");
        require(p->xAxis->label().contains(QStringLiteral("hours")),
                "Power Reserve axis not in hours");
    }
    const auto previewDir = qEnvironmentVariable("CHRONOPULSE_TEST_SCREENSHOT_DIR");
    if (!previewDir.isEmpty())
        widget.grab().save(
            QDir(previewDir).filePath(QStringLiteral("PowerReserve_Widget_Dark.png")));
    ChronoPulseTheme::applyTheme(ChronoPulseTheme::Mode::Light);
    widget.applyThemeColors();
    QCoreApplication::processEvents();
    if (!previewDir.isEmpty())
        widget.grab().save(
            QDir(previewDir).filePath(QStringLiteral("PowerReserve_Widget_Light.png")));
    for (auto *combo : widget.findChildren<QComboBox *>())
        if (combo->itemText(0) == QStringLiteral("Rate (s/day)"))
            combo->setCurrentIndex(1);
    // A constant approximately +25 s/day for 80 hours should accumulate
    // approximately +83 seconds, independent of the rate spike's plot scale.
    waitFor(
        [&]
        {
            const double end = (plots[0]->graph(0)->data()->constEnd() - 1)->value;
            return end > 82 && end < 85;
        });
    if (!previewDir.isEmpty())
        widget.grab().save(
            QDir(previewDir).filePath(QStringLiteral("PowerReserve_Widget_Accumulated.png")));

    // Exercise the actual resize scheduler with a burst of distinct sizes.
    // Observe its timeout rather than paint counts: QCustomPlot also paints
    // during resizing without requesting new history data from the worker.
    auto *resizeRefresh =
        widget.findChild<QTimer *>(QStringLiteral("PowerReserveResizeRefreshTimer"));
    require(resizeRefresh && resizeRefresh->isSingleShot() && resizeRefresh->interval() == 150,
            "resize refresh must use one 150 ms single-shot timer");
    int resizeRefreshes = 0;
    const auto resizeConnection =
        QObject::connect(resizeRefresh, &QTimer::timeout, &widget, [&] { ++resizeRefreshes; });
    const QSize originalSize = widget.size();
    for (int step = 1; step <= 20; ++step)
        widget.resize(originalSize.width() + step, originalSize.height());
    require(resizeRefresh->isActive(), "resize burst did not schedule a refresh");
    waitFor([&] { return resizeRefreshes > 0; });
    require(resizeRefreshes == 1 && !resizeRefresh->isActive(),
            "resize burst did not collapse to one refresh");
    QElapsedTimer quiet;
    quiet.start();
    waitFor([&] { return quiet.elapsed() >= 2 * resizeRefresh->interval(); });
    require(resizeRefreshes == 1, "obsolete resize callbacks triggered extra refreshes");

    widget.resize(originalSize);
    require(resizeRefresh->isActive(), "second resize did not schedule a refresh");
    widget.hide();
    require(!resizeRefresh->isActive(), "hiding the tab left a resize refresh pending");
    quiet.restart();
    waitFor([&] { return quiet.elapsed() >= 2 * resizeRefresh->interval(); });
    require(resizeRefreshes == 1, "hidden tab executed a pending resize refresh");

    widget.show();
    QCoreApplication::processEvents();
    widget.resize(originalSize.width() + 1, originalSize.height());
    require(resizeRefresh->isActive(), "visible tab did not resume resize scheduling");
    widget.shutdown();
    require(!resizeRefresh->isActive(), "shutdown left a resize refresh pending");
    widget.resize(originalSize);
    require(!resizeRefresh->isActive(), "a late resize restarted work after shutdown");
    QObject::disconnect(resizeConnection);
}
} // namespace
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    ChronoPulseTheme::applyTheme(ChronoPulseTheme::Mode::Dark);
    try
    {
        modelTests();
        QTemporaryDir directory;
        require(directory.isValid(), "temporary directory failed");
        migrationAndRecoveryTests(directory.filePath(QStringLiteral("migration.sqlite")));
        WatchDatabase database;
        QString error;
        require(database.open(directory.filePath(QStringLiteral("power.sqlite")), &error),
                "database open failed");
        noError(error);
        const auto id = watch(database);
        persistenceAndPlotTests(database, id);
        provisionalPowerReserveTests(database, id);
        controllerTests(database, id);
        controllerBphChangeTests(database, id);
        widgetTests(database, id);
        require(database.validateIntegrity(&error), "database integrity failed");
        noError(error);
        std::cout << "Power Reserve model, persistence, worker, recovery and widget tests passed\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << "FAILED: " << error.what() << '\n';
        return 1;
    }
}
