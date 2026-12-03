#include "PowerReserveIo.h"
#include "PowerReserveStorage.h"
#include "PowerReserveReportPolicy.h"
#include "WatchAnalysis/TraceSegments.h"
#include "WatchRecords/WatchDatabase.h"
#include "WatchAnalysis/TracePyramid.h"
#include "WatchAnalysis/TraceDecimator.h"
#include <QMetaObject>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QVariant>
#include <algorithm>
#include <atomic>
#include <limits>
#include <mutex>

namespace PowerReserve
{
namespace
{
// Bound contention on a worker connection before reporting a retryable save
// failure or a history read error to the controller/UI.
constexpr int databaseBusyTimeoutMilliseconds = 1000;

using Sample = WatchAnalysis::TraceHistory::Sample;
using Pyramid = WatchAnalysis::TraceHistory::Pyramid;

// Closing the connection before releasing its lease is essential on Windows.
template <class Work>
QString withConnection(const QString &path, const std::shared_ptr<WatchTraceReadAccess> &access,
                       bool readOnly, Work work)
{
    if (!access || !access->valid.load())
        return QStringLiteral("The watch database changed.");
    std::unique_lock<std::mutex> lock(access->mutex);
    if (!access->valid.load())
        return QStringLiteral("The watch database changed.");
    const auto name =
        QStringLiteral("PowerReserve_%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    QString error;
    {
        auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
        db.setDatabaseName(path);
        if (readOnly)
            db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        if (!db.open())
            error = db.lastError().text();
        else
        {
            QSqlQuery pragma(db);
            if (!pragma.exec(QStringLiteral("PRAGMA busy_timeout=%1")
                                 .arg(databaseBusyTimeoutMilliseconds)) ||
                !pragma.exec(QStringLiteral("PRAGMA foreign_keys=ON")))
                error = pragma.lastError().text();
            else
                error = work(db);
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(name);
    return error;
}
Sample readPoint(const QSqlQuery &q)
{
    return {q.value(0).toLongLong(),
            {q.value(1).toDouble(), q.value(2).toDouble(), q.value(3).toDouble()}, q.value(4).toBool()};
}
} // namespace

struct Io::WorkerData
{
    std::atomic<quint64> generation{0};
    QString token, lastSaveError;
    qint64 runId = -1, lastPoint = -1, lastGap = -1, lastDisplayGap = -1;
    Pyramid pyramid{trendBucketMilliseconds};
    std::vector<Gap> gaps;
};
Io::Io(QObject *parent) : QObject(parent), data_(std::make_shared<WorkerData>())
{
    worker_ = new QObject;
    worker_->moveToThread(&thread_);
    connect(&thread_, &QThread::finished, worker_, &QObject::deleteLater);
    thread_.start(QThread::LowPriority);
}
Io::~Io()
{
    flush();
    thread_.quit();
    thread_.wait();
}
void Io::cancelPlot()
{
    data_->generation.fetch_add(1);
}
QString Io::flush()
{
    cancelPlot();
    QString error;
    QMetaObject::invokeMethod(
        worker_, [data = data_, &error] { error = data->lastSaveError; },
        Qt::BlockingQueuedConnection);
    return error;
}
void Io::save(QString path, std::shared_ptr<WatchTraceReadAccess> access, Checkpoint checkpoint,
              std::function<void(QString)> completed)
{
    // A long historical query may be superseded to let a checkpoint through.
    cancelPlot();
    QMetaObject::invokeMethod(
        worker_,
        [this, data = data_, path = std::move(path), access = std::move(access),
         checkpoint = std::move(checkpoint), completed = std::move(completed)]() mutable
        {
            data->lastSaveError = withConnection(path, access, false,
                                                 [&](QSqlDatabase &db)
                                                 {
                                                     QString error;
                                                     saveCheckpoint(db, checkpoint, &error);
                                                     return error;
                                                 });
            QMetaObject::invokeMethod(
                this, [completed = std::move(completed), error = data->lastSaveError]()
                { completed(error); }, Qt::QueuedConnection);
        },
        Qt::QueuedConnection);
}
void Io::plot(PlotRequest request, std::function<void(PlotFrame)> completed)
{
    const auto generation = data_->generation.fetch_add(1) + 1;
    QMetaObject::invokeMethod(
        worker_,
        [this, data = data_, generation, request = std::move(request),
         completed = std::move(completed)]() mutable
        {
            const auto cancelled = [&]
            {
                return data->generation.load() != generation || !request.access ||
                       !request.access->valid.load();
            };
            if (cancelled())
                return;
            PlotFrame frame;
            std::vector<Sample> selected;
            std::vector<Gap> gaps;
            frame.error = withConnection(
                request.path, request.access, true,
                [&](QSqlDatabase &db)
                {
                    if (data->token != request.access->token || data->runId != request.runId)
                    {
                        data->token = request.access->token;
                        data->runId = request.runId;
                        data->lastPoint = data->lastGap = data->lastDisplayGap = -1;
                        data->pyramid = Pyramid(trendBucketMilliseconds);
                        data->gaps.clear();
                    }
                    // Append new persisted representatives to a disposable envelope
                    // cache. Paging makes cancellation/import responsive on long runs.
                    for (;;)
                    {
                        if (cancelled())
                            return QString();
                        QSqlQuery q(db);
                        q.prepare(QStringLiteral(
                            "SELECT elapsed_ms,rate,amplitude,accumulated_s,provisional FROM "
                            "power_reserve_points "
                            "WHERE run_id=? AND elapsed_ms>? ORDER BY elapsed_ms LIMIT 2048"));
                        q.addBindValue(request.runId);
                        q.addBindValue(data->lastPoint);
                        if (!q.exec())
                            return q.lastError().text();
                        int count = 0;
                        while (q.next())
                        {
                            if (++count % 256 == 0 && cancelled())
                                return QString();
                            const auto point = readPoint(q);
                            data->pyramid.add(point);
                            data->lastPoint = point.time;
                        }
                        if (q.lastError().isValid())
                            return q.lastError().text();
                        if (data->pyramid.memoryBytes() > 8 * 1024 * 1024 &&
                            data->pyramid.baseWidth() < 3600000)
                            data->pyramid.coarsen();
                        if (count < 2048)
                            break;
                    }
                    QSqlQuery gapQuery(db);
                    gapQuery.prepare(
                        QStringLiteral("SELECT first_ms,last_ms FROM power_reserve_gaps "
                                       "WHERE run_id=? AND first_ms>? ORDER BY first_ms"));
                    gapQuery.addBindValue(request.runId);
                    gapQuery.addBindValue(data->lastGap);
                    if (!gapQuery.exec())
                        return gapQuery.lastError().text();
                    while (gapQuery.next())
                    {
                        if (cancelled())
                            return QString();
                        data->gaps.push_back(
                            {gapQuery.value(0).toLongLong(), gapQuery.value(1).toLongLong()});
                        data->lastGap = data->gaps.back().first;
                    }
                    if (gapQuery.lastError().isValid())
                        return gapQuery.lastError().text();
                    QSqlQuery displayQuery(db);
                    displayQuery.prepare(QStringLiteral("SELECT first_ms,last_ms FROM power_reserve_display_gaps WHERE run_id=? AND first_ms>? ORDER BY first_ms"));
                    displayQuery.addBindValue(request.runId);
                    displayQuery.addBindValue(data->lastDisplayGap);
                    if (!displayQuery.exec()) return displayQuery.lastError().text();
                    while (displayQuery.next())
                    {
                        if (cancelled()) return QString();
                        data->gaps.push_back({displayQuery.value(0).toLongLong(), displayQuery.value(1).toLongLong(), true});
                        data->lastDisplayGap = displayQuery.value(0).toLongLong();
                    }
                    if (displayQuery.lastError().isValid()) return displayQuery.lastError().text();
                    const auto span = std::max<qint64>(1, request.last - request.first);
                    const int budget = std::clamp(request.pointBudget, 800, 12000);
                    const int level = data->pyramid.levelFor(span, budget);
                    if (span < data->pyramid.baseWidth() * std::max(1, budget / 16))
                    {
                        // Fine zoom reads original 10-second representatives, even
                        // after the disposable in-memory overview has coarsened.
                        QSqlQuery q(db);
                        q.prepare(QStringLiteral(
                            "SELECT elapsed_ms,rate,amplitude,accumulated_s,provisional FROM "
                            "power_reserve_points "
                            "WHERE run_id=? AND elapsed_ms BETWEEN ? AND ? ORDER BY elapsed_ms"));
                        q.addBindValue(request.runId);
                        q.addBindValue(
                            std::max<qint64>(0, request.first - trendBucketMilliseconds));
                        q.addBindValue(request.last + trendBucketMilliseconds);
                        if (!q.exec())
                            return q.lastError().text();
                        selected =
                            WatchAnalysis::TraceHistory::collectSegmentedSamples<3,
                                                                                            Sample>(
                                std::max<qint64>(0, request.first - trendBucketMilliseconds),
                                request.last + trendBucketMilliseconds, budget,
                                [&](Sample *point)
                                {
                                    if (cancelled() || !q.next())
                                        return false;
                                    *point = readPoint(q);
                                    return true;
                                },
                                [](const Sample &p) { return p.time; },
                                [](const Sample &p, std::size_t metric)
                                { return p.values[metric]; }, std::numeric_limits<long long>::max());
                        if (q.lastError().isValid())
                            return q.lastError().text();
                    }
                    else
                        selected = data->pyramid.query(request.first, request.last, level);
                    gaps = data->gaps;
                    return QString();
                });
            if (cancelled())
                return;
            for (const auto &p : request.tail)
                if (p.milliseconds >= request.first - trendBucketMilliseconds &&
                    p.milliseconds <= request.last + trendBucketMilliseconds)
                    selected.push_back(
                        {p.milliseconds, {p.rate, p.amplitude, p.accumulatedSeconds}, p.provisional});
            WatchAnalysis::TraceHistory::sortUnique(selected);
            gaps.insert(gaps.end(), request.gaps.begin(), request.gaps.end());
            // Share line-gap semantics with printed reports. Coverage gaps
            // break accumulated error; a usable provisional trace can still
            // cross that interval until an actual display gap is encountered.
            std::sort(gaps.begin(), gaps.end(), [](const Gap& a, const Gap& b) { return a.first < b.first; });
            std::vector<Point> points;
            points.reserve(selected.size());
            for (const auto& sample : selected)
                points.push_back({sample.time, sample.values[0], sample.values[1], sample.values[2], sample.provisional});
            std::size_t gapIndex = 0;
            const auto prepared = ReportPolicy::withGapBreaks(points, [&](Gap* gap) {
                if (gapIndex == gaps.size()) return false;
                *gap = gaps[gapIndex++];
                return true;
            });
            for (const auto& point : prepared)
            {
                frame.seconds.push_back(point.milliseconds / 1000.0);
                frame.rate.push_back(point.rate);
                frame.amplitude.push_back(point.amplitude);
                frame.accumulated.push_back(point.accumulatedSeconds);
                frame.provisional.push_back(point.provisional);
            }
            QMetaObject::invokeMethod(
                this,
                [data, generation, completed = std::move(completed),
                 frame = std::move(frame)]() mutable
                {
                    if (data->generation.load() == generation)
                        completed(std::move(frame));
                },
                Qt::QueuedConnection);
        },
        Qt::QueuedConnection);
}
} // namespace PowerReserve
