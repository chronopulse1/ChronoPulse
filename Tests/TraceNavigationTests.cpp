#include "WatchAnalysis/DialPositionTraceWidget.h"
#include "WatchAnalysis/TotalTraceWidget.h"
#include "WatchAnalysis/TraceNavigationWidget.h"
#include "WatchAnalysis/WatchTraceReduction.h"
#include "WatchAnalysis/WatchAnalysisCommon.h"
#include "WatchRecords/WatchDatabase.h"
#include "qcustomplot.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDate>
#include <QLabel>
#include <QThread>
#include <QEventLoop>
#include <QPushButton>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

void verifyProvisionalTraces();
void verifyTraceSourceQueries();
void verifyTraceWorker(WatchDatabase&, qint64, const QVector<WatchMeasurementSample>&);
void verifyTraceGapsAndLiveTail(WatchDatabase&, qint64, const QVector<WatchMeasurementSample>&);

namespace
{
void require(bool ok, const char* message)
{
    if (!ok)
        throw std::runtime_error(message);
}
void noError(const QString& error)
{
    if (!error.isEmpty())
        throw std::runtime_error(error.toStdString());
}
void processNavigation()
{
    QEventLoop loop;
    QTimer::singleShot(110, &loop, &QEventLoop::quit);
    loop.exec();
}
WatchAnalysis::TraceNavigationWidget* navigation(QWidget& widget)
{
    auto* child = widget.findChild<QWidget*>(QStringLiteral("TraceNavigation"));
    require(child, "trace navigation is missing");
    return static_cast<WatchAnalysis::TraceNavigationWidget*>(child);
}
QList<QCustomPlot*> plots(QWidget& widget)
{
    return widget.findChildren<QCustomPlot*>();
}
void waitForTrace(QWidget& widget)
{
    QElapsedTimer timeout;
    timeout.start();
    do
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(1);
        if (timeout.elapsed() > 30000) throw std::runtime_error("trace worker timed out");
    } while (widget.property("traceLoading").toBool());
    for (auto* label : widget.findChildren<QLabel*>())
        if (label->text().startsWith("Unable to load trace:"))
            throw std::runtime_error(label->text().toStdString());
}
void expectAxes(QWidget& widget, double lower, double upper)
{
    waitForTrace(widget);
    for (QCustomPlot* plot : plots(widget))
    {
        require(std::abs(plot->xAxis->range().lower - lower) < 1e-6, "panel left axes differ");
        require(std::abs(plot->xAxis->range().upper - upper) < 1e-6, "panel right axes differ");
        for (int i = 0; i < plot->graphCount(); ++i)
            require(!plot->graph(i)->adaptiveSampling(), "plot resampling can swallow prepared gaps");
        require(plot->plottingHints().testFlag(QCP::phFastPolylines), "fast line rendering regressed");
        require(plot->notAntialiasedElements().testFlag(QCP::aePlottables), "curve antialiasing regressed");
    }
}
void expectLegend(TotalTraceWidget& widget, const QStringList& positionsWithData)
{
    waitForTrace(widget);
    const auto labels = widget.findChildren<QLabel*>(QStringLiteral("WatchAnalysisLegendItem"));
    require(labels.size() == WatchAnalysis::allPositions().size(), "Total Trace legend is incomplete");
    for (const auto& position : WatchAnalysis::allPositions())
    {
        const auto tooltip = WatchAnalysis::longPositionName(
            position, WatchAnalysis::PositionNomenclature::Crown);
        const auto label = std::find_if(labels.begin(), labels.end(), [&](const auto* item) {
            return item->toolTip() == tooltip;
        });
        require(label != labels.end(), "Total Trace position legend is missing");
        if ((!(*label)->isHidden()) != positionsWithData.contains(position))
        {
            const auto* record = widget.findChild<QLabel*>(QStringLiteral("WatchAnalysisActiveRecord"));
            throw std::runtime_error(QStringLiteral(
                "Total Trace legend %1: expected %2, visible %3; %4")
                .arg(position, positionsWithData.join(','))
                .arg(!(*label)->isHidden())
                .arg(record ? record->text() : QString()).toStdString());
        }
    }
}
void selectRange(QWidget& widget, int seconds)
{
    for (QComboBox* combo : widget.findChildren<QComboBox*>())
    {
        if (combo->findText(QStringLiteral("Full Record")) >= 0)
        {
            const int index = combo->findData(seconds);
            require(index >= 0, "time range is missing");
            combo->setCurrentIndex(index);
            // activated also fires when reselecting the current Full Record item.
            combo->activated(index);
            waitForTrace(widget);
            return;
        }
    }
    throw std::runtime_error("time range combo is missing");
}
void pan(QWidget& widget, double lower, double upper)
{
    plots(widget).constFirst()->xAxis->setRange(lower, upper);
    processNavigation();
    expectAxes(widget, lower, upper);
}
qint64 createWatch(WatchDatabase& database)
{
    WatchRecord record;
    record.ownerName = QStringLiteral("Trace Navigation Test Owner");
    record.recordDate = QDate::currentDate();
    record.brand = QStringLiteral("Viewport Regression");
    record.type = QStringLiteral("Men's watch");
    QString error;
    const auto id = database.saveWatch(record, &error);
    noError(error);
    require(id > 0, "watch creation failed");
    return id;
}
QVector<WatchMeasurementSample> sourceSamples(qint64 origin, int count)
{
    QVector<WatchMeasurementSample> samples;
    samples.reserve(count);
    const auto time = QDateTime(QDate(2026, 1, 1), QTime(0, 0), QTimeZone::UTC);
    for (int i = 0; i < count; ++i)
    {
        WatchMeasurementSample sample;
        sample.elapsedMilliseconds = origin + i * 125LL;
        sample.recordedAtUtc = time.addMSecs(sample.elapsedMilliseconds);
        sample.rateSecondsPerDay = std::sin(i * 0.11) * 2.0 + 25.0;
        sample.amplitudeDegrees = 270.0 + std::cos(i * 0.03) * 8.0;
        sample.beatErrorMilliseconds = 0.2 + std::sin(i * 0.05) * 0.03;
        samples.push_back(sample);
    }
    return samples;
}
WatchPositionTestContext captureContext()
{
    WatchPositionTestContext context;
    context.metadataAvailable = true;
    context.applicationVersion = QStringLiteral("14.7");
    context.positionMode = 6;
    context.inputMode = QStringLiteral("Simulation");
    return context;
}
void storePosition(WatchDatabase& database, qint64 watchId, const QString& position,
                   const QVector<WatchMeasurementSample>& samples, int startDay)
{
    QString error;
    const auto start = QDateTime(QDate(2026, 1, startDay), QTime(0, 0), QTimeZone::UTC);
    const auto id = database.beginPositionCapture(watchId, position, start,
                                                   captureContext(), &error);
    noError(error);
    require(database.appendPositionCaptureSamples(id, samples, &error), "staging failed");
    noError(error);
    const auto duration = samples.constLast().elapsedMilliseconds;
    require(database.finalizePositionCapture(id, start.addMSecs(duration), duration, &error),
            "ordinary position finalization failed");
    noError(error);
}
void verifyRawWindowDetailAndSmoothing(WatchDatabase& database, qint64 watchId,
                                     const QVector<WatchMeasurementSample>& original)
{
    QString error;
    const auto sources = database.traceSources(watchId, &error);
    noError(error);
    require(sources.size() == 2, "source metadata must include all positions");
    const auto source = sources.constFirst();
    require(source.firstElapsedMilliseconds == original.constFirst().elapsedMilliseconds,
            "source origin lost during metadata lookup");
    const qint64 start = source.firstElapsedMilliseconds + 300000;
    const qint64 end = start + 60000;
    const auto raw = database.traceWindow(source, start, end, 12000, 0, {}, &error);
    noError(error);
    require(raw.size() == 483, "60-second viewport lost original detail or boundary neighbors");
    require(raw.constFirst().elapsedMilliseconds == start - 125, "missing left clipping neighbor");
    require(raw.constLast().elapsedMilliseconds == end + 125, "missing right clipping neighbor");
    const auto smooth = database.traceWindow(source, start, end, 12000, 2000, {}, &error);
    noError(error);
    require(smooth.size() == raw.size(), "smoothing changed source timestamps/counts");
    for (int selected : {0, 1, 100, 482})
    {
        const auto& actual = smooth.at(selected);
        long double sum = 0;
        int count = 0;
        for (const auto& sample : original)
        {
            if (std::abs(sample.elapsedMilliseconds - actual.elapsedMilliseconds) <= 1000)
            { sum += sample.rateSecondsPerDay; ++count; }
        }
        require(std::abs(actual.rateSecondsPerDay - static_cast<double>(sum / count)) < 1e-9,
                "viewport smoothing omitted neighboring raw context");
    }
    const auto reduced = database.traceWindow(source, start, end, 64, 0, {}, &error);
    noError(error);
    require(reduced.size() <= 64, "viewport point cap exceeded");
    const auto extreme = std::max_element(raw.cbegin(), raw.cend(), [](const auto& a, const auto& b)
        { return a.rateSecondsPerDay < b.rateSecondsPerDay; });
    require(std::any_of(reduced.cbegin(), reduced.cend(), [&](const auto& sample)
        { return sample.elapsedMilliseconds == extreme->elapsedMilliseconds; }), "window extremum disappeared");
}
void verifyStoredWidgets(WatchDatabase& database, qint64 watchId)
{
    DialPositionTraceWidget dial(&database);
    TotalTraceWidget total(&database);
    dial.setPositionMode(6);
    dial.setActiveWatch(watchId, QStringLiteral("Regression"));
    dial.setPreferredPosition(QStringLiteral("DU"));
    total.setActiveWatch(watchId, QStringLiteral("Regression"));
    dial.resize(1280, 750);
    total.resize(1280, 750);
    dial.show();
    total.show();
    dial.refresh();
    total.refresh();
    expectAxes(dial, 0, 7200);
    expectAxes(total, 0, 10800);
    expectLegend(total, {"DU", "DD"});
    for (QWidget* widget : {static_cast<QWidget*>(&dial), static_cast<QWidget*>(&total)})
    {
        const double extent = navigation(*widget)->viewport().extent();
        for (int seconds : {60, 300, 600, 1800, 3600, 7200, 14400, 28800, 43200, 86400, 172800})
        {
            selectRange(*widget, seconds);
            expectAxes(*widget, std::max(0.0, extent - seconds), extent);
        }
        selectRange(*widget, 60);
        if (widget == &total)
        {
            require(plots(total).constFirst()->graph(0)->dataCount() == 0,
                    "latest viewport unexpectedly includes the earlier position");
            expectLegend(total, {"DU", "DD"});
        }
        auto* scroll = widget->findChild<QScrollBar*>(QStringLiteral("TraceHistoryScrollBar"));
        require(scroll && scroll->isEnabled(), "full-history scrollbar must be enabled");
        scroll->setValue(0);
        processNavigation();
        expectAxes(*widget, 0, 60);
        if (widget == &total)
        {
            require(plots(total).constFirst()->graph(1)->dataCount() == 0,
                    "earliest viewport unexpectedly includes the later position");
            expectLegend(total, {"DU", "DD"});
        }
        require(plots(*widget).constFirst()->graph(0)->dataCount() > 400,
                "scrolling backwards did not retrieve historical detail");
        pan(*widget, 300, 360);
        widget->findChild<QCheckBox*>()->setChecked(false);
        expectAxes(*widget, 300, 360);
        selectRange(*widget, -1);
        pan(*widget, 1000, 1300);
        selectRange(*widget, -1); // Reselect same item after a wheel zoom.
        expectAxes(*widget, 0, extent);
    }
    // A view spanning two position runs retains the complete concatenated origin.
    pan(total, 7170, 7230);
    const auto* rate = plots(total).constFirst();
    require(rate->graph(0)->dataCount() > 100 && rate->graph(1)->dataCount() > 100,
            "viewport crossing DU/DD boundary omitted a segment");
    require(rate->graph(1)->data()->constBegin()->key >= 7200,
            "later position timestamps were re-anchored to the viewport");
    pan(dial, 300, 360);
    dial.hide();
    dial.setActiveWatch(watchId, QStringLiteral("Updated description"));
    dial.show();
    dial.refresh();
    expectAxes(dial, 300, 360);

    // Membership is refreshed for the selected record, including empty records
    // and positions added later; earlier records must not leave stale entries.
    WatchRecord other;
    other.ownerName = QStringLiteral("Legend regression owner");
    other.brand = QStringLiteral("Legend regression record");
    other.recordDate = QDate::currentDate();
    other.type = QStringLiteral("Men's watch");
    QString error;
    const auto otherWatch = database.saveWatch(other, &error);
    noError(error);
    require(otherWatch > 0 && otherWatch != watchId, "legend record creation failed");
    total.setActiveWatch(otherWatch, QStringLiteral("Empty legend record"));
    expectLegend(total, {});
    storePosition(database, otherWatch, QStringLiteral("CR"), sourceSamples(0, 33), 3);
    total.refresh();
    expectAxes(total, 0, 4);
    expectLegend(total, {"CR"});
    total.beginLiveCapture(otherWatch, QStringLiteral("Waiting for replacement"), QStringLiteral("CR"));
    expectLegend(total, {"CR"});
    const int crGraph = WatchAnalysis::allPositions().indexOf(QStringLiteral("CR"));
    require(crGraph >= 0 && plots(total).constFirst()->graph(crGraph)->dataCount() == 0,
            "empty replacement unexpectedly plotted the older saved trace");
    total.clearLiveCapture();
    expectAxes(total, 0, 4);
    expectLegend(total, {"CR"});
    require(plots(total).constFirst()->graph(crGraph)->dataCount() > 0,
            "clearing a live replacement did not restore the saved curve");
    total.beginLiveCapture(otherWatch, QStringLiteral("New live position"), QStringLiteral("CU"));
    expectLegend(total, {"CR"}); // Let the initial frame finish before the first sample.
    auto live = sourceSamples(0, 1).front();
    live.provisional = true;
    total.appendLiveSample(otherWatch, QStringLiteral("CU"), live);
    expectLegend(total, {"CR", "CU"});
    total.clearLiveCapture();
    expectLegend(total, {"CR"});
    total.setActiveWatch(watchId, QStringLiteral("Original legend record"));
    expectAxes(total, 0, 10800);
    expectLegend(total, {"DU", "DD"});
}
void verifyStagedTailAndLiveHold(WatchDatabase& database, qint64 watchId)
{
    auto samples = sourceSamples(22079, 6001);
    for (auto& sample : samples)
        sample.recordedAtUtc = sample.recordedAtUtc.addDays(2);
    const auto prefix = samples.mid(0, 5900);
    const auto tail = samples.mid(5900);
    QString error;
    const auto capture = database.beginPositionCapture(watchId, QStringLiteral("DU"),
        samples.constFirst().recordedAtUtc, captureContext(), &error);
    noError(error);
    require(database.appendPositionCaptureSamples(capture, prefix, &error), "live staging failed");
    noError(error);
    WatchTraceSource source;
    source.id = capture;
    source.staged = true;
    source.firstElapsedMilliseconds = samples.constFirst().elapsedMilliseconds;
    source.lastElapsedMilliseconds = samples.constLast().elapsedMilliseconds;
    const qint64 first = samples.at(5850).elapsedMilliseconds;
    const auto window = database.traceWindow(source, first, source.lastElapsedMilliseconds,
                                               12000, 2000, tail, &error);
    noError(error);
    require(window.size() == 152, "staging/tail boundary duplicated or dropped samples");
    require(window.constLast().elapsedMilliseconds == source.lastElapsedMilliseconds,
            "uncommitted tail is missing");
    require(database.discardPositionCapture(capture, &error), "cleanup failed");
    noError(error);

    DialPositionTraceWidget dial(&database);
    TotalTraceWidget total(&database);
    dial.beginLiveCapture(watchId, QStringLiteral("Live"), QStringLiteral("DU"));
    total.beginLiveCapture(watchId, QStringLiteral("Live"), QStringLiteral("DU"));
    const auto liveId = database.beginPositionCapture(watchId, QStringLiteral("DU"),
        samples.constFirst().recordedAtUtc, captureContext(), &error);
    noError(error);
    for (const auto& sample : samples)
    {
        dial.appendLiveSample(watchId, QStringLiteral("DU"), sample);
        total.appendLiveSample(watchId, QStringLiteral("DU"), sample);
    }
    require(database.appendPositionCaptureSamples(liveId, samples, &error), "live write failed");
    noError(error);
    dial.samplesStaged(liveId);
    total.samplesStaged(liveId);
    dial.show(); total.show();
    dial.refresh(); total.refresh();
    selectRange(dial, 60); selectRange(total, 60);
    // Old DU is replaced; DD remains 3600 seconds followed by live DU.
    expectAxes(total, 4290, 4350);
    pan(dial, 300, 360);
    pan(total, 3900, 3960);
    auto next = samples.constLast();
    next.elapsedMilliseconds += 125;
    next.recordedAtUtc = next.recordedAtUtc.addMSecs(125);
    dial.appendLiveSample(watchId, QStringLiteral("DU"), next);
    total.appendLiveSample(watchId, QStringLiteral("DU"), next);
    dial.refresh(); total.refresh();
    expectAxes(dial, 300, 360); expectAxes(total, 3900, 3960);
    dial.finishLiveCapture(); total.finishLiveCapture();
    expectAxes(dial, 300, 360); expectAxes(total, 3900, 3960);
    require(database.appendPositionCaptureSamples(liveId, {next}, &error), "final tail staging failed");
    noError(error);
    dial.samplesStaged(liveId); total.samplesStaged(liveId);
    require(database.finalizePositionCapture(liveId, next.recordedAtUtc,
        next.elapsedMilliseconds, &error), "live commit failed");
    noError(error);
    dial.clearLiveCapture(); total.clearLiveCapture();
    dial.setActiveWatch(watchId, QStringLiteral("Saved"));
    total.setActiveWatch(watchId, QStringLiteral("Saved"));
    dial.refresh(); total.refresh();
    expectAxes(dial, 300, 360); expectAxes(total, 3900, 3960);
}

// Opt-in standalone benchmark; production ChronoPulse has no diagnostic timer,
// environment flag, checkbox or performance logger.
void benchmarkLongTrace()
{
    QTemporaryDir directory;
    WatchDatabase database;
    QString error;
    require(database.open(directory.filePath("benchmark.sqlite"), &error), "benchmark database failed");
    const auto watch = createWatch(database);
    int day = 0;
    for (const auto& position : {QString("DU"), QString("DD"), QString("CL")})
        storePosition(database, watch, position, sourceSamples(22079, 230401), ++day);
    // 3 x 8 hours at 8 samples/second = 691,203 original measurement rows.
    TotalTraceWidget total(&database);
    total.resize(1280, 750); total.show(); processNavigation();
    QElapsedTimer clock, pulse;
    double maximumHeartbeatInterval = 0;
    pulse.start();
    QTimer heartbeat;
    heartbeat.setInterval(10);
    QObject::connect(&heartbeat, &QTimer::timeout, [&] {
        maximumHeartbeatInterval = std::max(maximumHeartbeatInterval, pulse.nsecsElapsed() / 1000000.0);
        pulse.restart();
    });
    heartbeat.start();
    // Exercise normal GUI-side staging while the independent reader is busy.
    // The artificial 50 ms cadence deliberately overlaps the short cold load.
    const auto capture = database.beginPositionCapture(watch, "CU", QDateTime::currentDateTimeUtc(),
                                                       captureContext(), &error);
    require(capture > 0, "benchmark capture failed");
    double maximumStagingMs = 0;
    int batches = 0;
    QTimer staging;
    staging.setInterval(50);
    QObject::connect(&staging, &QTimer::timeout, [&] {
        const auto batch = sourceSamples(1000 + batches * 8000, 64);
        QElapsedTimer write; write.start();
        require(database.appendPositionCaptureSamples(capture, batch, &error), "concurrent staging failed");
        maximumStagingMs = std::max(maximumStagingMs, write.nsecsElapsed() / 1000000.0);
        ++batches;
    });
    staging.start();
    clock.start();
    total.setActiveWatch(watch, "24-hour / three-position benchmark");
    const double requestMs = clock.nsecsElapsed() / 1000000.0;
    waitForTrace(total);
    std::cout << "total_initial_request=" << requestMs << " ms\n"
              << "total_cold_frame_ready=" << clock.nsecsElapsed() / 1000000.0 << " ms\n";
    staging.stop();
    std::cout << "concurrent_staging_batches=" << batches << "\n"
              << "maximum_staging_write=" << maximumStagingMs << " ms\n";
    require(database.discardPositionCapture(capture, &error), "benchmark staging cleanup failed");
    clock.restart(); total.refresh(); waitForTrace(total);
    std::cout << "total_warm_frame_ready=" << clock.nsecsElapsed() / 1000000.0 << " ms\n";
    clock.restart(); selectRange(total, 60);
    std::cout << "total_60s_frame_ready=" << clock.nsecsElapsed() / 1000000.0 << " ms\n";
    clock.restart(); selectRange(total, -1);
    std::cout << "total_full_frame_ready=" << clock.nsecsElapsed() / 1000000.0 << " ms\n";
    clock.restart();
    for (auto* plot : plots(total)) plot->replot(QCustomPlot::rpImmediateRefresh);
    std::cout << "total_draw=" << clock.nsecsElapsed() / 1000000.0 << " ms\n";
    QCoreApplication::processEvents(); heartbeat.stop();
    int points = 0;
    for (int i = 0; i < plots(total).front()->graphCount(); ++i)
        points += plots(total).front()->graph(i)->dataCount();
    std::cout << "plotted_points_per_metric=" << points << "\n"
              << "maximum_10ms_heartbeat_interval=" << maximumHeartbeatInterval << " ms\n";
}
}

// Timing stays in this optional test executable, never in production widgets.
class BenchmarkApplication : public QApplication
{
public:
    using QApplication::QApplication;
    bool notify(QObject* receiver, QEvent* event) override
    {
        if (!arguments().contains("--benchmark")) return QApplication::notify(receiver, event);
        QElapsedTimer clock; clock.start();
        const QByteArray receiverClass = receiver->metaObject()->className();
        const int eventType = event->type();
        const bool handled = QApplication::notify(receiver, event);
        const double milliseconds = clock.nsecsElapsed() / 1000000.0;
        if (arguments().contains("--benchmark") && milliseconds > 30)
            std::cout << "slow_gui_event=" << receiverClass.constData()
                      << " type=" << eventType << " duration=" << milliseconds << " ms\n";
        return handled;
    }
};

int main(int argc, char** argv)
{
    BenchmarkApplication application(argc, argv);
    try
    {
        if (application.arguments().contains("--benchmark"))
        { benchmarkLongTrace(); return 0; }
        QTemporaryDir directory;
        require(directory.isValid(), "temporary database directory failed");
        WatchDatabase database;
        QString error;
        require(database.open(directory.filePath(QStringLiteral("traces.sqlite")), &error), "database open failed");
        noError(error);
        const auto watchId = createWatch(database);
        const auto du = sourceSamples(22079, 57601);
        storePosition(database, watchId, QStringLiteral("DU"), du, 1);
        storePosition(database, watchId, QStringLiteral("DD"), sourceSamples(27000, 28801), 2);
        verifyProvisionalTraces();
        verifyTraceSourceQueries();
        verifyRawWindowDetailAndSmoothing(database, watchId, du);
        verifyTraceWorker(database, watchId, du);
        verifyTraceGapsAndLiveTail(database, watchId, du);
        verifyStoredWidgets(database, watchId);
        verifyStagedTailAndLiveHold(database, watchId);
        std::cout << "Trace navigation/database/widgets: PASS\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
