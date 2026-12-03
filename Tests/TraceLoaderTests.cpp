#include "WatchAnalysis/TraceLoader.h"
#include "WatchAnalysis/TracePyramid.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

namespace
{
void expect(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}
using namespace WatchAnalysis;
using namespace WatchAnalysis::TraceHistory;

void verifyPyramid()
{
    Pyramid pyramid;
    std::vector<Sample> source;
    for (int i = 0; i < 18003; ++i)
    {
        Sample sample{125LL * i + 22079,
            {std::sin(i * .13), std::cos(i * .07), std::sin(i * .09)}};
        if (i == 4) sample.values[0] = 90; // origin bucket must exist at every level
        if (i == 7049) sample.values[1] = -77;
        source.push_back(sample); pyramid.add(sample);
    }
    for (int pass = 0; pass < 4; ++pass)
    {
        for (int level : {0, 1, 4, 8, 12})
        {
            const auto width = pyramid.levelWidth(level);
            std::map<std::int64_t, Envelope> reference;
            for (const auto& sample : source) reference[sample.time / width].add(sample);
            std::vector<Sample> expected;
            for (const auto& item : reference) item.second.appendTo(expected);
            sortUnique(expected);
            const auto actual = pyramid.query(0, source.back().time, level);
            expect(actual.size() == expected.size(), "pyramid merge changed candidate count");
            for (std::size_t i = 0; i < actual.size(); ++i)
                expect(actual[i].time == expected[i].time && actual[i].values == expected[i].values,
                       "pyramid merge/coarsening changed an original extremum");
        }
        pyramid.coarsen();
        // Continue acquisition after dropping the finest cached level.
        for (int i = 0; i < 37; ++i)
        {
            Sample sample{source.back().time + 125, {i * .1, i * -.5, i * .01}};
            source.push_back(sample); pyramid.add(sample);
        }
    }
    SegmentSmoother smoother;
    std::vector<Sample> smooth;
    const auto collect = [&](const Sample& value) { smooth.push_back(value); };
    smoother.add({0, {2, 200, .1}}, collect);
    smoother.add({125, {4, 220, .2}}, collect);
    smoother.add({10000, {50, 300, .9}}, collect);
    smoother.finish(collect);
    expect(smooth.size() == 3 && smooth[0].values[0] == 3 && smooth[2].values[0] == 50,
           "smoothing crossed a missing interval");
}

TraceResult load(TraceLoader& loader, TraceRequest request, TraceResult& result)
{
    loader.request(std::move(request));
    QElapsedTimer timeout; timeout.start();
    while (loader.busy())
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        if (timeout.elapsed() > 30000) throw std::runtime_error("background trace timed out");
        QThread::msleep(1);
    }
    if (!result.error.isEmpty()) throw std::runtime_error(result.error.toStdString());
    return result;
}
}

// End-to-end checks use a real read-only worker connection and the same stored
// samples as the navigation suite. They validate values, not implementation text.
void verifyTraceWorker(WatchDatabase& database, qint64 watchId,
                       const QVector<WatchMeasurementSample>& original)
{
    verifyPyramid();
    TraceResult result;
    int callbacks = 0;
    TraceLoader loader([&](TraceResult value) { result = std::move(value); ++callbacks; }, nullptr);
    TraceRequest request;
    request.databasePath = database.databaseFilePath();
    request.access = database.traceReadAccess();
    request.watchId = watchId;
    request.position = "DU";
    request.pixelWidth = 128;
    request.smoothing = false;
    auto raw = load(loader, request, result).series.value("DU");
    expect(raw.x.size() <= 544, "worker exceeded screen-sized point budget");
    const auto extrema = std::minmax_element(original.begin(), original.end(), [](const auto& a, const auto& b) {
        return a.rateSecondsPerDay < b.rateSecondsPerDay;
    });
    expect(*std::min_element(raw.rate.begin(), raw.rate.end()) == extrema.first->rateSecondsPerDay
        && *std::max_element(raw.rate.begin(), raw.rate.end()) == extrema.second->rateSecondsPerDay,
        "cached overview lost global raw extrema");
    request.smoothing = true;
    const auto smooth = load(loader, request, result).series.value("DU");
    for (qsizetype i = 0; i < smooth.x.size(); ++i)
    {
        const auto elapsed = qRound64(smooth.x[i] * 1000) + original.front().elapsedMilliseconds;
        const auto center = (elapsed - original.front().elapsedMilliseconds) / 125;
        long double sum = 0; int count = 0;
        for (auto j = std::max<qint64>(0, center - 8); j <= std::min<qint64>(original.size() - 1, center + 8); ++j)
        { sum += original[j].rateSecondsPerDay; ++count; }
        expect(std::abs(smooth.rate[i] - static_cast<double>(sum / count)) < 1e-9,
               "overview smoothing was calculated from reduced data");
    }
    request.viewport.setExtent(7200);
    request.viewport.selectDuration(60);
    request.viewport.navigate(300, 360);
    request.smoothing = false;
    const auto detail = load(loader, request, result).series.value("DU");
    expect(detail.x.size() == 483 && detail.x.front() == 299.875 && detail.x.back() == 360.125,
           "fine zoom failed to recover original rows and clipping neighbors");

    // Rapid gestures/watch changes deliver only the newest request.
    callbacks = 0;
    request.viewport.selectDuration(-1);
    for (int i = 0; i < 25; ++i) loader.request(request);
    request.watchId = -123;
    load(loader, request, result);
    expect(callbacks == 1 && result.series.isEmpty(), "obsolete worker result reached the view");

    // Closing/importing must invalidate cached IDs, cancel readers and release
    // their SQLite file handles before the owning database can be replaced.
    request.watchId = watchId;
    loader.request(request);
    database.close();
    QString error;
    expect(database.open(request.databasePath, &error), "database reopen failed");
    request.access = database.traceReadAccess();
    expect(!load(loader, request, result).series.isEmpty(), "worker did not recover after database reopen");
}

void verifyTraceGapsAndLiveTail(WatchDatabase& database, qint64 watchId,
                               const QVector<WatchMeasurementSample>& original)
{
    using namespace WatchAnalysis;
    auto samples = original.mid(0, 40001);
    for (int i = 20000; i < samples.size(); ++i) samples[i].elapsedMilliseconds += 10000;
    samples.last().rateSecondsPerDay = 777.0; // an uncommitted, narrow extreme
    QString error;
    WatchPositionTestContext context;
    context.metadataAvailable = true; context.positionMode = 6;
    context.applicationVersion = "14.9"; context.inputMode = "Simulation";
    const auto capture = database.beginPositionCapture(watchId, "CL", samples.front().recordedAtUtc,
                                                       context, &error);
    if (!error.isEmpty()) throw std::runtime_error(error.toStdString());
    expect(capture > 0, "gap test capture failed");
    expect(database.appendPositionCaptureSamples(capture, samples.mid(0, 40000), &error), "gap test staging failed");
    TraceResult result;
    TraceLoader loader([&](TraceResult value) { result = std::move(value); }, nullptr);
    TraceRequest request;
    request.databasePath = database.databaseFilePath(); request.access = database.traceReadAccess();
    request.watchId = watchId; request.position = "CL"; request.pixelWidth = 512;
    request.live = true; request.livePosition = "CL"; request.captureId = capture;
    request.liveFirst = samples.front().elapsedMilliseconds;
    request.liveLast = samples.back().elapsedMilliseconds;
    request.tail = {samples.back()}; request.smoothing = false;
    const auto before = load(loader, request, result).series.value("CL");
    expect(before.rate.contains(777.0), "unstaged live extremum disappeared from overview");
    expect(std::count_if(before.rate.begin(), before.rate.end(), [](double value) { return std::isnan(value); }) == 1,
           "overview connected points across a missing interval");
    expect(before.x.size() == before.amplitude.size() && before.x.size() == before.beatError.size(),
           "gap split did not keep all metrics aligned");
    expect(database.appendPositionCaptureSamples(capture, request.tail, &error), "tail staging failed");
    // An in-flight request may still carry rows that have since been staged.
    const auto after = load(loader, request, result).series.value("CL");
    expect(before.x == after.x, "SQL/tail overlap duplicated or moved an overview point");
    for (int i = 0; i < before.rate.size(); ++i)
        expect((std::isnan(before.rate[i]) && std::isnan(after.rate[i])) || before.rate[i] == after.rate[i],
               "durable handoff changed a live value");
    request.viewport.setExtent(5010);
    request.viewport.navigate(2501, 2508); // entirely inside the missing interval
    const auto gap = load(loader, request, result);
    expect(gap.hasSources && gap.extentSeconds == 5010, "empty gap lost the full scrolling extent");
    expect(gap.series.value("CL").rate.size() == 3
        && std::isnan(gap.series.value("CL").rate[1]), "detail zoom bridged a missing interval");
    request.viewport.navigate(2498, 2512); request.smoothing = true;
    const auto smooth = load(loader, request, result).series.value("CL");
    for (int i = 0; i < smooth.x.size(); ++i)
    {
        if (!std::isfinite(smooth.rate[i])) continue;
        const auto elapsed = qRound64(smooth.x[i] * 1000) + samples.front().elapsedMilliseconds;
        long double sum = 0; int count = 0;
        for (const auto& sample : samples)
            if (std::abs(sample.elapsedMilliseconds - elapsed) <= 1000)
            { sum += sample.rateSecondsPerDay; ++count; }
        expect(count > 0 && std::abs(smooth.rate[i] - static_cast<double>(sum / count)) < 1e-9,
               "gap-edge smoothing did not use original neighboring samples");
    }
    loader.cancel();
    expect(database.discardPositionCapture(capture, &error), "gap fixture cleanup failed");
}
