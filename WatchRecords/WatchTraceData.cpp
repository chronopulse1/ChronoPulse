#include "WatchDatabase.h"
#include "TraceSourceQuery.h"
#include "WatchAnalysis/WatchTraceReduction.h"
#include "WatchAnalysis/TraceSegments.h"
#include <QSqlError>
#include <QSqlQuery>
#include <deque>
#include <functional>
#include <utility>

namespace
{
QString traceQueryError(const QString& action, const QSqlQuery& query)
{
    return action + QStringLiteral(": ") + query.lastError().text();
}

// A viewport stream is SQL rows followed by the owner's uncommitted live tail.
// Only this bounded tail is duplicated; overnight SQL histories remain streamed.
// Centers outside the visible boundary neighbors are smoothing context only.
class TraceWindowStream
{
public:
    TraceWindowStream(QSqlQuery* query, const QVector<WatchMeasurementSample>& tail,
                      qint64 smoothing, qint64 first, qint64 last,
                      std::function<QDateTime(const QVariant&)> decodeUtc)
        : mQuery(query), mTail(tail), mSmoother(smoothing), mFirst(first), mLast(last),
          mDecodeUtc(std::move(decodeUtc)) {}

    bool next(WatchMeasurementSample* destination)
    {
        for (;;)
        {
            while (!mReady.empty())
            {
                const auto point = mReady.front();
                mReady.pop_front();
                if (point.elapsedMilliseconds >= mFirst && point.elapsedMilliseconds <= mLast)
                {
                    *destination = WatchAnalysis::TraceReduction::toMeasurementSample(point);
                    return true;
                }
            }
            WatchMeasurementSample raw;
            if (mQuery && mQuery->next())
            {
                raw.recordedAtUtc = mDecodeUtc(mQuery->value(0));
                raw.elapsedMilliseconds = mQuery->value(1).toLongLong();
                raw.rateSecondsPerDay = mQuery->value(2).toDouble();
                raw.beatErrorMilliseconds = mQuery->value(3).toDouble();
                raw.amplitudeDegrees = mQuery->value(4).toDouble();
                raw.provisional = mQuery->value(5).toBool();
            }
            else
            {
                mQuery = nullptr;
                if (mTailIndex < mTail.size())
                    raw = mTail.at(mTailIndex++);
                else
                {
                    if (mFinished)
                        return false;
                    append(mSmoother.finish());
                    mFinished = true;
                    continue;
                }
            }
            append(mSmoother.add(WatchAnalysis::TraceReduction::toTimedTracePoint(raw)));
        }
    }
private:
    void append(const std::vector<WatchAnalysis::TraceReduction::TimedTracePoint>& points)
    { mReady.insert(mReady.end(), points.begin(), points.end()); }
    QSqlQuery* mQuery;
    const QVector<WatchMeasurementSample>& mTail;
    qsizetype mTailIndex = 0;
    WatchAnalysis::TraceReduction::CenteredTraceSmoother mSmoother;
    qint64 mFirst;
    qint64 mLast;
    std::function<QDateTime(const QVariant&)> mDecodeUtc;
    std::deque<WatchAnalysis::TraceReduction::TimedTracePoint> mReady;
    bool mFinished = false;
};
}

QVector<WatchTraceSource> WatchDatabase::traceSources(qint64 watchId, QString* errorMessage) const
{
    if (errorMessage)
        errorMessage->clear();
    QVector<WatchTraceSource> sources;
    if (!mDatabase.isOpen())
    {
        setError(errorMessage, QStringLiteral("Watch database is not open."));
        return sources;
    }
    // Indexed endpoint seeks avoid scanning/counting every sample merely to
    // establish navigation bounds for a long recording.
    QSqlQuery query(mDatabase);
    query.prepare(WatchTraceStorage::sourceBoundsQuery());
    query.bindValue(QStringLiteral(":watch"), watchId);
    if (!query.exec())
    {
        setError(errorMessage, traceQueryError(QStringLiteral("Unable to inspect trace timeline"), query));
        return sources;
    }
    while (query.next())
    {
        const auto bounds = WatchTraceStorage::readSourceBounds(query);
        if (!bounds.hasSamples)
            continue;
        WatchTraceSource source;
        source.id = query.value(0).toLongLong();
        source.position = query.value(1).toString();
        source.firstElapsedMilliseconds = bounds.first;
        source.lastElapsedMilliseconds = bounds.last;
        sources.push_back(source);
    }
    if (query.lastError().isValid())
    {
        sources.clear();
        setError(errorMessage, traceQueryError(QStringLiteral("Unable to inspect trace timeline"), query));
    }
    return sources;
}

QVector<WatchMeasurementSample> WatchDatabase::traceWindow(
    const WatchTraceSource& source, qint64 firstElapsedMilliseconds,
    qint64 lastElapsedMilliseconds, int maximumSamples,
    qint64 smoothingWindowMilliseconds,
    const QVector<WatchMeasurementSample>& uncommittedTail, QString* errorMessage) const
{
    if (errorMessage)
        errorMessage->clear();
    QVector<WatchMeasurementSample> samples;
    if (!mDatabase.isOpen())
    {
        setError(errorMessage, QStringLiteral("Watch database is not open."));
        return samples;
    }
    if (lastElapsedMilliseconds < firstElapsedMilliseconds)
        return samples;
    // SQL identifiers are chosen internally. IDs and times are bound values.
    const QString table = source.staged ? QStringLiteral("position_capture_trace_samples")
                                       : QStringLiteral("measurement_trace_samples");
    const QString key = source.staged ? QStringLiteral("capture_id")
                                     : QStringLiteral("position_test_id");
    qint64 centerFirst = firstElapsedMilliseconds;
    qint64 centerLast = lastElapsedMilliseconds;
    if (source.id > 0)
    {
        QSqlQuery neighbors(mDatabase);
        neighbors.prepare(QStringLiteral(
            "SELECT (SELECT elapsed_ms FROM %1 WHERE %2=:id AND elapsed_ms<:first"
            " ORDER BY elapsed_ms DESC LIMIT 1),"
            " (SELECT elapsed_ms FROM %1 WHERE %2=:id AND elapsed_ms>:last"
            " ORDER BY elapsed_ms ASC LIMIT 1)").arg(table, key));
        neighbors.bindValue(QStringLiteral(":id"), source.id);
        neighbors.bindValue(QStringLiteral(":first"), firstElapsedMilliseconds);
        neighbors.bindValue(QStringLiteral(":last"), lastElapsedMilliseconds);
        if (!neighbors.exec() || !neighbors.next())
        {
            setError(errorMessage, traceQueryError(QStringLiteral("Unable to inspect trace window"), neighbors));
            return samples;
        }
        if (!neighbors.value(0).isNull())
            centerFirst = neighbors.value(0).toLongLong();
        if (!neighbors.value(1).isNull())
            centerLast = neighbors.value(1).toLongLong();
    }
    for (const auto& sample : uncommittedTail)
    {
        if (sample.elapsedMilliseconds < firstElapsedMilliseconds)
            centerFirst = sample.elapsedMilliseconds;
        if (sample.elapsedMilliseconds > lastElapsedMilliseconds)
        {
            if (centerLast == lastElapsedMilliseconds || sample.elapsedMilliseconds < centerLast)
                centerLast = sample.elapsedMilliseconds;
            break;
        }
    }
    const qint64 radius = qMax<qint64>(0, smoothingWindowMilliseconds / 2);
    const qint64 readFirst = qMax<qint64>(0, centerFirst - radius);
    const qint64 readLast = centerLast + radius;
    QSqlQuery query(mDatabase);
    if (source.id > 0)
    {
        query.setForwardOnly(true);
        query.prepare(QStringLiteral(
            "SELECT recorded_utc, elapsed_ms, rate_s_per_day, beat_error_ms, amplitude_deg, provisional"
            " FROM %1 WHERE %2=:id AND elapsed_ms BETWEEN :first AND :last"
            " ORDER BY elapsed_ms, id").arg(table, key));
        query.bindValue(QStringLiteral(":id"), source.id);
        query.bindValue(QStringLiteral(":first"), readFirst);
        query.bindValue(QStringLiteral(":last"), readLast);
        if (!query.exec())
        {
            setError(errorMessage, traceQueryError(QStringLiteral("Unable to load trace window"), query));
            return samples;
        }
    }
    QVector<WatchMeasurementSample> tail;
    for (const auto& sample : uncommittedTail)
        if (sample.elapsedMilliseconds >= readFirst && sample.elapsedMilliseconds <= readLast)
            tail.push_back(sample);
    TraceWindowStream stream(source.id > 0 ? &query : nullptr, tail,
        smoothingWindowMilliseconds, centerFirst, centerLast,
        [](const QVariant& value) { return utcFromDatabase(value); });

    // Windows under the cap keep EVERY raw (or raw-smoothed) point. Larger
    // windows replay a bounded prefix into the existing streaming envelope.
    const int budget = qMax(8, maximumSamples);
    WatchMeasurementSample sample;
    while (samples.size() <= budget && stream.next(&sample))
        samples.push_back(sample);
    if (samples.size() > budget)
    {
        qsizetype prefixIndex = 0;
        const auto next = [&samples, &prefixIndex, &stream](WatchMeasurementSample* output)
        {
            if (prefixIndex < samples.size())
            {
                *output = samples.at(prefixIndex++);
                return true;
            }
            return stream.next(output);
        };
        const auto reduced = WatchAnalysis::TraceHistory::
            collectSegmentedSamples<3, WatchMeasurementSample>(
                centerFirst, centerLast, static_cast<std::size_t>(budget), next,
                [](const WatchMeasurementSample& value) { return value.elapsedMilliseconds; },
                [](const WatchMeasurementSample& value, std::size_t metric)
                {
                    return metric == 0 ? value.rateSecondsPerDay
                        : metric == 1 ? value.beatErrorMilliseconds : value.amplitudeDegrees;
                });
        samples.clear();
        samples.reserve(static_cast<qsizetype>(reduced.size()));
        for (const auto& value : reduced)
            samples.push_back(value);
    }
    if (source.id > 0 && query.lastError().isValid())
    {
        samples.clear();
        setError(errorMessage, traceQueryError(QStringLiteral("Unable to read trace window"), query));
    }
    return samples;
}
