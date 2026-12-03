#include "TraceLoader.h"
#include "TracePyramid.h"
#include "WatchRecords/TraceSourceQuery.h"
#include <QCoreApplication>
#include <QMetaObject>
#include <QSqlError>
#include <QSqlQuery>
#include <QThread>
#include <QUuid>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cmath>
#include <deque>
#include <limits>
#include <map>
#include <mutex>
#include <stdexcept>

namespace WatchAnalysis
{
namespace
{
using namespace TraceHistory;
struct Cancelled {};
struct Row { qint64 id; Sample sample; };
struct Gap { qint64 before, after; };
struct Source
{
    qint64 id = -1, first = 0, last = 0;
    QString position;
    bool staged = false;
};
struct Cache
{
    explicit Cache(qint64 width) : raw(width), smooth(width) {}
    Pyramid raw, smooth;
    SegmentSmoother smoother;
    std::vector<Gap> gaps;
    qint64 cursorTime = -1, cursorId = -1;
    quint64 used = 0;
    std::size_t bytes() const { return raw.memoryBytes() + smooth.memoryBytes() + gaps.capacity() * sizeof(Gap); }
};
// Adaptive base levels keep multi-day summary memory bounded; finer views
// bypass them and query the original indexed rows.
qint64 initialBucketWidth(const Source& source)
{
    qint64 width = 1000;
    while ((source.last / width + 2) * 8 * static_cast<qint64>(sizeof(Envelope)) > 16 * 1024 * 1024)
        width *= 2;
    return width;
}
void requireQuery(QSqlQuery& query)
{
    if (!query.exec()) throw std::runtime_error(query.lastError().text().toStdString());
}
QString table(const Source& source) { return source.staged ? QStringLiteral("position_capture_trace_samples") : QStringLiteral("measurement_trace_samples"); }
QString foreignKey(const Source& source) { return source.staged ? QStringLiteral("capture_id") : QStringLiteral("position_test_id"); }

// Queries are short, keyset-paged reads. Each query is destroyed BEFORE doing
// CPU preparation, releasing SQLite's read lock so capture writes can proceed.
// There is no long-lived read transaction or shared GUI-thread SQL connection.
template<class Check, class Consume>
void readRows(QSqlDatabase& db, const Source& source, qint64 first, qint64 last,
              qint64 afterTime, qint64 afterId, Check check, Consume consume)
{
    if (source.id <= 0 || last < first) return;
    for (;;)
    {
        check();
        std::vector<Row> page;
        {
            QSqlQuery query(db);
            query.setForwardOnly(true);
            query.prepare(QStringLiteral(
                "SELECT id,elapsed_ms,rate_s_per_day,amplitude_deg,beat_error_ms,provisional FROM %1"
                " WHERE %2=:source AND elapsed_ms BETWEEN :first AND :last"
                " AND (elapsed_ms,id)>(:time,:row) ORDER BY elapsed_ms,id LIMIT 2048")
                .arg(table(source), foreignKey(source)));
            query.bindValue(":source", source.id); query.bindValue(":first", std::max(first, afterTime));
            query.bindValue(":last", last); query.bindValue(":time", afterTime); query.bindValue(":row", afterId);
            requireQuery(query);
            while (query.next())
                page.push_back({query.value(0).toLongLong(), {query.value(1).toLongLong(),
                    {query.value(2).toDouble(), query.value(3).toDouble(), query.value(4).toDouble()},
                    query.value(5).toBool()}});
            if (query.lastError().isValid()) throw std::runtime_error(query.lastError().text().toStdString());
        }
        for (std::size_t i = 0; i < page.size(); ++i)
        {
            if ((i & 255U) == 0) check();
            consume(page[i]);
        }
        if (page.size() < 2048) break;
        afterTime = page.back().sample.time; afterId = page.back().id;
    }
}
QVector<Source> sourcesFor(QSqlDatabase& db, const TraceRequest& request,
                         QStringList& positionsWithData)
{
    QVector<Source> sources;
    positionsWithData.clear();
    QSqlQuery query(db);
    query.prepare(WatchTraceStorage::sourceBoundsQuery());
    query.bindValue(":watch", request.watchId); requireQuery(query);
    while (query.next())
    {
        const QString position = query.value(1).toString();
        const auto bounds = WatchTraceStorage::readSourceBounds(query);
        if (!bounds.hasSamples) continue;
        // Preserve record-wide legend membership before the live replacement
        // hides an older saved trace. No additional sample query is needed.
        positionsWithData.push_back(position);
        if (request.live && position == request.livePosition) continue;
        sources.push_back({query.value(0).toLongLong(), bounds.first,
            bounds.last, position, false});
    }
    if (query.lastError().isValid()) throw std::runtime_error(query.lastError().text().toStdString());
    if (request.live && request.liveFirst >= 0)
    {
        sources.push_back({request.captureId, request.liveFirst, request.liveLast, request.livePosition, true});
        if (!positionsWithData.contains(request.livePosition))
            positionsWithData.push_back(request.livePosition);
    }
    return sources;
}
Sample fromMeasurement(const WatchMeasurementSample& sample)
{
    return {sample.elapsedMilliseconds, {sample.rateSecondsPerDay, sample.amplitudeDegrees, sample.beatErrorMilliseconds}, sample.provisional};
}
void noteGap(std::vector<Gap>& gaps, qint64 previous, qint64 next)
{
    if (previous >= 0 && next - previous > gapMilliseconds) gaps.push_back({previous, next});
}
} // namespace

struct TraceLoader::State
{
    std::atomic<quint64> generation{0};
    std::atomic_bool active{true};
    bool busy = false; // GUI thread only
    std::function<void(TraceResult)> completed; // GUI thread only
};

class TraceLoader::Worker final : public QThread
{
public:
    struct Job { TraceRequest request; std::weak_ptr<State> state; quint64 generation; };
    ~Worker() override
    {
        mStopping.store(true); mReady.notify_one();
        wait(); // cancellation is checked between bounded read/preparation pages
    }
    void submit(Job job)
    {
        std::lock_guard<std::mutex> lock(mMutex);
        // Each view gets one pending slot; gestures replace rather than queue.
        const auto state = job.state.lock();
        mJobs.erase(std::remove_if(mJobs.begin(), mJobs.end(), [&](const Job& old) {
            return old.state.expired() || old.state.lock() == state;
        }), mJobs.end());
        mJobs.push_back(std::move(job)); mReady.notify_one();
    }
private:
    void run() override
    {
        for (;;)
        {
            Job job;
            {
                std::unique_lock<std::mutex> lock(mMutex);
                mReady.wait(lock, [this] { return mStopping.load() || !mJobs.empty(); });
                if (mStopping.load()) return;
                job = std::move(mJobs.front()); mJobs.pop_front();
            }
            auto check = [&] {
                const auto state = job.state.lock();
                if (mStopping.load() || !state || !state->active.load()
                    || state->generation.load() != job.generation
                    || !job.request.access || !job.request.access->valid.load()) throw Cancelled{};
            };
            TraceResult result;
            try
            {
                check();
                // The lease also makes database import/close safe on Windows.
                std::lock_guard<std::mutex> lease(job.request.access->mutex);
                check();
                const QString name = QStringLiteral("ChronoPulseTrace_%1")
                    .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
                {
                    // All creation, queries and destruction occur on this thread.
                    QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", name);
                    db.setDatabaseName(job.request.databasePath);
                    db.setConnectOptions("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=50");
                    try
                    {
                        if (!db.open()) throw std::runtime_error(db.lastError().text().toStdString());
                        result = prepare(db, job.request, check);
                    }
                    catch (...)
                    {
                        db.close(); db = QSqlDatabase(); QSqlDatabase::removeDatabase(name);
                        throw;
                    }
                    db.close();
                }
                QSqlDatabase::removeDatabase(name);
                check();
            }
            catch (const Cancelled&) { result.error = QStringLiteral("Trace request was cancelled."); }
            catch (const std::exception& error) { result.error = QString::fromUtf8(error.what()); }
            const auto weak = job.state; const auto generation = job.generation;
            QMetaObject::invokeMethod(QCoreApplication::instance(),
                [weak, generation, result = std::move(result)]() mutable {
                    const auto state = weak.lock();
                    if (!state || !state->active.load() || state->generation.load() != generation) return;
                    state->busy = false;
                    if (state->completed) state->completed(std::move(result));
                }, Qt::QueuedConnection);
        }
    }

    template<class Check>
    std::vector<Sample> direct(QSqlDatabase& db, const Source& source,
        const TraceRequest& request, qint64 first, qint64 last, Check check, std::vector<Gap>& gaps)
    {
        // One boundary neighbor either side is retained; the smoothing halo is
        // read around those actual centers, not around a decimated substitute.
        qint64 centerFirst = first, centerLast = last;
        if (source.id > 0)
        {
            QSqlQuery neighbor(db);
            neighbor.prepare(QStringLiteral(
                "SELECT (SELECT elapsed_ms FROM %1 WHERE %2=:id AND elapsed_ms<:first ORDER BY elapsed_ms DESC LIMIT 1),"
                "(SELECT elapsed_ms FROM %1 WHERE %2=:id AND elapsed_ms>:last AND elapsed_ms<=:end ORDER BY elapsed_ms LIMIT 1)")
                .arg(table(source), foreignKey(source)));
            neighbor.bindValue(":id", source.id); neighbor.bindValue(":first", first);
            neighbor.bindValue(":last", last); neighbor.bindValue(":end", source.last);
            requireQuery(neighbor);
            if (neighbor.next())
            {
                if (!neighbor.value(0).isNull()) centerFirst = neighbor.value(0).toLongLong();
                if (!neighbor.value(1).isNull()) centerLast = neighbor.value(1).toLongLong();
            }
        }
        if (source.staged)
            for (const auto& value : request.tail)
            {
                if (value.elapsedMilliseconds < first) centerFirst = std::max(centerFirst == first ? qint64{-1} : centerFirst, value.elapsedMilliseconds);
                if (value.elapsedMilliseconds > last && (centerLast == last || value.elapsedMilliseconds < centerLast)) centerLast = value.elapsedMilliseconds;
            }
        const qint64 halo = request.smoothing ? 1000 : 0;
        std::vector<Sample> output;
        SegmentSmoother smoother;
        qint64 previous = -1, databaseLast = -1;
        auto outputPoint = [&](const Sample& sample) {
            if (sample.time >= centerFirst && sample.time <= centerLast) output.push_back(sample);
        };
        auto consume = [&](const Sample& sample) {
            noteGap(gaps, previous, sample.time); previous = sample.time;
            if (request.smoothing) smoother.add(sample, outputPoint); else outputPoint(sample);
        };
        readRows(db, source, std::max<qint64>(0, centerFirst - halo), std::min(source.last, centerLast + halo), -1, -1, check,
            [&](const Row& row) { databaseLast = row.sample.time; consume(row.sample); });
        if (source.staged)
            for (const auto& value : request.tail)
                if (value.elapsedMilliseconds > databaseLast && value.elapsedMilliseconds >= centerFirst - halo
                    && value.elapsedMilliseconds <= centerLast + halo) consume(fromMeasurement(value));
        if (request.smoothing) smoother.finish(outputPoint);
        return output;
    }

    template<class Check>
    Cache& fillCache(QSqlDatabase& db, const TraceRequest& request, const Source& source, Check check)
    {
        const QString key = request.access->token + (source.staged ? ":live:" : ":saved:") + QString::number(source.id);
        auto it = mCaches.find(key);
        if (it == mCaches.end())
        {
            it = mCaches.emplace(key, std::make_unique<Cache>(initialBucketWidth(source))).first;
        }
        Cache& cache = *it->second; cache.used = ++mUseSequence;
        readRows(db, source, 0, source.last, cache.cursorTime, cache.cursorId, check,
            [&](const Row& row) {
                noteGap(cache.gaps, cache.cursorTime, row.sample.time);
                cache.raw.add(row.sample);
                cache.smoother.add(row.sample, [&](const Sample& point) { cache.smooth.add(point); });
                cache.cursorTime = row.sample.time; cache.cursorId = row.id;
                if ((row.id & 2047) == 0)
                    while (cache.raw.memoryBytes() + cache.smooth.memoryBytes() > 24 * 1024 * 1024
                        && cache.raw.baseWidth() < 3600000)
                    { cache.raw.coarsen(); cache.smooth.coarsen(); }
            });
        // No source samples are discarded from SQLite. Only disposable summary
        // caches are evicted, and hidden tabs do not initiate cache construction.
        std::size_t bytes = 0;
        for (const auto& entry : mCaches) bytes += entry.second->bytes();
        while (bytes > 96 * 1024 * 1024 && mCaches.size() > 1)
        {
            auto oldest = mCaches.end();
            for (auto candidate = mCaches.begin(); candidate != mCaches.end(); ++candidate)
                if (candidate != it && (oldest == mCaches.end() || candidate->second->used < oldest->second->used)) oldest = candidate;
            bytes -= oldest->second->bytes(); mCaches.erase(oldest);
        }
        return cache;
    }

    // Query one cached resolution plus original boundary rows. Keeping this
    // separate from timeline assembly makes raw and cached paths share the same
    // final alignment/budget/gap handling below.
    template<class Check>
    std::vector<Sample> overview(QSqlDatabase& db, const Source& source,
        const TraceRequest& request, qint64 first, qint64 last, qint64 resolution,
        Check check, std::vector<Gap>& gaps)
    {
        Cache& cache = fillCache(db, request, source, check);
        const Pyramid& pyramid = request.smoothing ? cache.smooth : cache.raw;
        if (resolution < pyramid.baseWidth())
            return direct(db, source, request, first, last, check, gaps);
        std::vector<Sample> values;
        int level = 0;
        while (pyramid.levelWidth(level) < resolution) ++level;
        const qint64 width = pyramid.levelWidth(level);
        const qint64 interiorFirst = (first / width + 1) * width;
        const qint64 interiorLast = last / width * width;
        if (interiorFirst < interiorLast)
            values = pyramid.query(interiorFirst, interiorLast - 1, level);
        const auto append = [&](std::vector<Sample> more) { values.insert(values.end(), more.begin(), more.end()); };
        append(direct(db, source, request, first, std::min(last, interiorFirst), check, gaps));
        if (interiorLast > interiorFirst)
            append(direct(db, source, request, interiorLast, last, check, gaps));
        else if (interiorFirst < last)
            append(direct(db, source, request, interiorFirst, last, check, gaps));
        // The persistent index contains only durable SQL rows. Its
        // pending smoothed centers and the uncommitted batch are a
        // small preview, never a second copy of the entire history.
        SegmentSmoother preview = cache.smoother;
        qint64 previous = cache.cursorTime;
        auto addPreview = [&](const Sample& point) { if (point.time >= first && point.time <= last) values.push_back(point); };
        if (source.staged)
            for (const auto& sample : request.tail)
                if (sample.elapsedMilliseconds > cache.cursorTime)
                {
                    const auto point = fromMeasurement(sample);
                    noteGap(gaps, previous, point.time); previous = point.time;
                    if (request.smoothing) preview.add(point, addPreview); else addPreview(point);
                }
        if (request.smoothing) preview.finish(addPreview);
        // Select only gaps intersecting this viewport.
        auto gap = std::lower_bound(cache.gaps.begin(), cache.gaps.end(), first,
            [](const Gap& value, qint64 time) { return value.after < time; });
        for (; gap != cache.gaps.end() && gap->before <= last; ++gap) gaps.push_back(*gap);

        return values;
    }

    template<class Check>
    TraceResult prepare(QSqlDatabase& db, const TraceRequest& request, Check check)
    {
        TraceResult result;
        auto sources = sourcesFor(db, request, result.positionsWithData); check();
        result.position = request.position;
        if (!request.position.isEmpty())
        {
            auto found = std::find_if(sources.begin(), sources.end(), [&](const Source& source) { return source.position == request.position; });
            if (found == sources.end() && request.allowPositionFallback)
                found = std::find_if(sources.begin(), sources.end(), [&](const Source& source) {
                    return request.allowedPositions.isEmpty() || request.allowedPositions.contains(source.position);
                });
            if (found == sources.end()) sources.clear();
            else { const Source selected = *found; sources = {selected}; result.position = selected.position; }
        }
        result.hasSources = !sources.isEmpty();
        qint64 duration = 0;
        for (const auto& source : sources) duration += source.last - source.first;
        result.extentSeconds = std::max(1.0, duration / 1000.0);
        auto viewport = request.viewport; viewport.setExtent(result.extentSeconds);
        const qint64 windowFirst = static_cast<qint64>(std::floor(viewport.lower() * 1000.0));
        const qint64 windowLast = static_cast<qint64>(std::ceil(viewport.upper() * 1000.0));
        const int budget = std::clamp(request.pixelWidth * 4, 512, 8000);
        // The same physical-time resolution is used for all visible positions;
        // adding positions does not multiply the plot's screen-sized budget.
        qint64 resolution = 1000;
        while ((windowLast - windowFirst) / resolution + 2 > budget / 8) resolution *= 2;
        const bool detail = (windowLast - windowFirst) * 8 < static_cast<qint64>(budget) * 1000;
        qint64 offset = 0;
        for (const auto& source : sources)
        {
            check();
            const qint64 span = source.last - source.first;
            const qint64 first = source.first + std::max<qint64>(0, windowFirst - offset);
            const qint64 last = source.first + std::min(span, windowLast - offset);
            if (first <= last)
            {
                std::vector<Sample> values;
                std::vector<Gap> gaps;
                if (detail || source.id <= 0 || resolution < initialBucketWidth(source))
                    values = direct(db, source, request, first, last, check, gaps);
                else
                {
                    values = overview(db, source, request, first, last, resolution, check, gaps);
                }
                check(); sortUnique(values);
                // Final aligned extrema reduction is screen-sized and runs here,
                // never in the widget. Raw detail is retained below the budget.
                const int sourceBudget = std::max(16, static_cast<int>(budget * (last - first + 1) / std::max<qint64>(1, windowLast - windowFirst)));
                if (static_cast<int>(values.size()) > sourceBudget)
                {
                    const auto edges = segmentEdges(values, [](const Sample& p) { return p.time; },
                        std::numeric_limits<long long>::max());
                    const int buckets = std::max(1, sourceBudget / 8);
                    std::vector<Envelope> envelopes(static_cast<std::size_t>(buckets));
                    for (const auto& value : values)
                    {
                        const auto index = std::clamp<qint64>((value.time - first) * buckets / std::max<qint64>(1, last - first + 1), 0, buckets - 1);
                        envelopes[static_cast<std::size_t>(index)].add(value);
                    }
                    values.clear(); for (const auto& envelope : envelopes) envelope.appendTo(values);
                    appendEdges(values, edges, [](const Sample& p) { return p.time; });
                    sortUnique(values);
                }
                std::sort(gaps.begin(), gaps.end(), [](const Gap& a, const Gap& b) { return a.before < b.before; });
                TraceSeries series;
                auto gap = gaps.begin(); qint64 previous = -1;
                for (const auto& value : values)
                {
                    while (gap != gaps.end() && gap->after <= previous) ++gap;
                    if (previous >= 0 && gap != gaps.end() && gap->before >= previous && gap->after <= value.time)
                    {
                        const double x = (offset + (gap->before + gap->after) / 2 - source.first) / 1000.0;
                        const double missing = std::numeric_limits<double>::quiet_NaN();
                        series.x.push_back(x); series.rate.push_back(missing); series.amplitude.push_back(missing); series.beatError.push_back(missing); series.provisional.push_back(false);
                    }
                    series.x.push_back((offset + value.time - source.first) / 1000.0);
                    series.rate.push_back(value.values[0]); series.amplitude.push_back(value.values[1]); series.beatError.push_back(value.values[2]); series.provisional.push_back(value.provisional);
                    previous = value.time;
                }
                if (!series.x.isEmpty()) result.series.insert(source.position, std::move(series));
            }
            offset += span;
        }
        return result;
    }
    std::atomic_bool mStopping{false};
    std::mutex mMutex;
    std::condition_variable mReady;
    std::deque<Job> mJobs;
    std::map<QString, std::unique_ptr<Cache>> mCaches;
    quint64 mUseSequence = 0;
};

TraceLoader::TraceLoader(std::function<void(TraceResult)> completed, QObject* parent)
    : QObject(parent), mState(std::make_shared<State>())
{
    // Construction/destruction occur on the GUI thread. The weak reference
    // keeps no worker alive after its last view is destroyed.
    static std::weak_ptr<Worker> sharedWorker;
    mWorker = sharedWorker.lock();
    if (!mWorker)
    {
        mWorker = std::make_shared<Worker>(); sharedWorker = mWorker;
        mWorker->start(QThread::LowPriority);
    }
    mState->completed = std::move(completed);
}
TraceLoader::~TraceLoader()
{
    cancel(); mState->active.store(false); mState->completed = {};
    mState.reset(); mWorker.reset();
}
void TraceLoader::request(TraceRequest request)
{
    const auto generation = ++mState->generation;
    mState->busy = true;
    mWorker->submit({std::move(request), mState, generation});
}
void TraceLoader::cancel() { ++mState->generation; mState->busy = false; }
bool TraceLoader::busy() const { return mState->busy; }
} // namespace WatchAnalysis
