#ifndef TRACEWINDOWCACHE_H
#define TRACEWINDOWCACHE_H
#include "WatchRecords/WatchDatabase.h"
#include <QHash>

namespace WatchAnalysis
{
// One bounded window per source, so stationary history does not trigger an
// overnight SQL scan on each live beat. A staged window becomes immutable only
// after its right boundary neighbor's smoothing halo has finished arriving.
class TraceWindowCache
{
public:
    void clear() { mEntries.clear(); }
    QVector<WatchMeasurementSample> read(WatchDatabase* database,
        const WatchTraceSource& source, qint64 first, qint64 last, int budget,
        qint64 smoothing, const QVector<WatchMeasurementSample>& tail, QString* error)
    {
        if (error)
            error->clear();
        const qint64 key = source.staged ? -qMax<qint64>(1, source.id) : source.id;
        const auto found = mEntries.constFind(key);
        if (found != mEntries.cend())
        {
            const Entry& entry = found.value();
            if (entry.sourceId == source.id && entry.first == first && entry.last == last
                && entry.budget == budget && entry.smoothing == smoothing
                && (!source.staged || entry.sealed
                    || entry.sourceEnd == source.lastElapsedMilliseconds))
                return entry.samples;
        }
        Entry entry;
        entry.sourceId = source.id;
        entry.first = first;
        entry.last = last;
        entry.budget = budget;
        entry.smoothing = smoothing;
        entry.sourceEnd = source.lastElapsedMilliseconds;
        QString loadError;
        entry.samples = database->traceWindow(source, first, last, budget, smoothing, tail, &loadError);
        if (!loadError.isEmpty())
        {
            if (error)
                *error = loadError;
            return {};
        }
        if (!entry.samples.isEmpty())
        {
            const qint64 rightNeighbor = entry.samples.constLast().elapsedMilliseconds;
            entry.sealed = rightNeighbor > last
                && source.lastElapsedMilliseconds >= rightNeighbor + smoothing / 2;
        }
        mEntries.insert(key, entry);
        return entry.samples;
    }
private:
    struct Entry
    {
        qint64 sourceId = -1;
        qint64 first = 0;
        qint64 last = 0;
        qint64 sourceEnd = 0;
        qint64 smoothing = 0;
        int budget = 0;
        bool sealed = false;
        QVector<WatchMeasurementSample> samples;
    };
    QHash<qint64, Entry> mEntries;
};
} // namespace WatchAnalysis
#endif // TRACEWINDOWCACHE_H
