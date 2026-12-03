#ifndef CHRONOPULSE_TRACE_SOURCE_QUERY_H
#define CHRONOPULSE_TRACE_SOURCE_QUERY_H

#include <QSqlQuery>
#include <QString>
#include <QVariant>
#include <algorithm>

namespace WatchTraceStorage
{
// Result columns: position-test ID, position, accepted first/last time, then
// provisional first/last time. Keep each endpoint on its original indexed
// table: a correlated lookup through the UNION view can scan the entire sample
// history and build temporary indexes before returning even a single endpoint.
// Equal-time rows need no ID tie-break because only elapsed_ms is returned.
inline QString sourceBoundsQuery()
{
    return QStringLiteral(
        "SELECT pt.id,pt.position,"
        "(SELECT elapsed_ms FROM measurement_samples WHERE position_test_id=pt.id"
        " ORDER BY elapsed_ms LIMIT 1),"
        "(SELECT elapsed_ms FROM measurement_samples WHERE position_test_id=pt.id"
        " ORDER BY elapsed_ms DESC LIMIT 1),"
        "(SELECT elapsed_ms FROM measurement_provisional_samples WHERE position_test_id=pt.id"
        " ORDER BY elapsed_ms LIMIT 1),"
        "(SELECT elapsed_ms FROM measurement_provisional_samples WHERE position_test_id=pt.id"
        " ORDER BY elapsed_ms DESC LIMIT 1)"
        " FROM position_tests pt WHERE pt.watch_id=:watch ORDER BY pt.started_utc,pt.id");
}

struct SourceBounds
{
    bool hasSamples = false;
    qint64 first = 0;
    qint64 last = 0;
};

// Merge at most two endpoint pairs. SQL NULL means that table has no samples;
// elapsed time zero is a valid endpoint, including a warm-up-only recording.
inline SourceBounds readSourceBounds(const QSqlQuery& row)
{
    SourceBounds result;
    for (int column = 2; column <= 4; column += 2)
    {
        const QVariant first = row.value(column);
        const QVariant last = row.value(column + 1);
        if (first.isNull() || last.isNull())
            continue;
        const qint64 firstTime = first.toLongLong();
        const qint64 lastTime = last.toLongLong();
        if (!result.hasSamples)
        {
            result.first = firstTime;
            result.last = lastTime;
            result.hasSamples = true;
        }
        else
        {
            result.first = std::min(result.first, firstTime);
            result.last = std::max(result.last, lastTime);
        }
    }
    return result;
}
} // namespace WatchTraceStorage

#endif
