#ifndef WATCHTRACEREDUCTION_H
#define WATCHTRACEREDUCTION_H

#include "TraceDecimator.h"
#include "TraceSmoother.h"
#include "WatchRecords/WatchDatabase.h"

#include <QDateTime>
#include <QTimeZone>
#include <QVector>

#include <cstddef>
#include <algorithm>
#include <vector>

namespace WatchAnalysis::TraceReduction
{

// Include a real neighbor on each side for line clipping; preserve source
// timestamps so navigation cannot change the recording's elapsed-time origin.
inline QVector<WatchMeasurementSample> visibleMeasurementSamples(
    const QVector<WatchMeasurementSample>& samples, qint64 first, qint64 last)
{
    auto begin = std::lower_bound(samples.cbegin(), samples.cend(), first,
        [](const WatchMeasurementSample& sample, qint64 time)
        { return sample.elapsedMilliseconds < time; });
    auto end = std::upper_bound(samples.cbegin(), samples.cend(), last,
        [](qint64 time, const WatchMeasurementSample& sample)
        { return time < sample.elapsedMilliseconds; });
    if (begin != samples.cbegin())
        --begin;
    if (end != samples.cend())
        ++end;
    return QVector<WatchMeasurementSample>(begin, end);
}

inline TimedTracePoint toTimedTracePoint(const WatchMeasurementSample& sample)
{
    TimedTracePoint point;
    point.recordedAtUtcMilliseconds = sample.recordedAtUtc.toMSecsSinceEpoch();
    point.elapsedMilliseconds = sample.elapsedMilliseconds;
    point.provisional = sample.provisional;
    point.values = {sample.rateSecondsPerDay,
                    sample.beatErrorMilliseconds,
                    sample.amplitudeDegrees};
    return point;
}

inline WatchMeasurementSample toMeasurementSample(const TimedTracePoint& point)
{
    WatchMeasurementSample sample;
    sample.recordedAtUtc = QDateTime::fromMSecsSinceEpoch(
        point.recordedAtUtcMilliseconds, QTimeZone::UTC);
    sample.elapsedMilliseconds = point.elapsedMilliseconds;
    sample.provisional = point.provisional;
    sample.rateSecondsPerDay = point.values[0];
    sample.beatErrorMilliseconds = point.values[1];
    sample.amplitudeDegrees = point.values[2];
    return sample;
}

inline void appendSmoothedPoints(const std::vector<TimedTracePoint>& points,
                                 QVector<WatchMeasurementSample>* samples)
{
    if (!samples)
        return;
    samples->reserve(samples->size() + static_cast<qsizetype>(points.size()));
    for (const TimedTracePoint& point : points)
        samples->push_back(toMeasurementSample(point));
}

inline void compactMeasurementSamples(QVector<WatchMeasurementSample>* samples,
                                      std::size_t maximumPoints)
{
    if (!samples || maximumPoints == 0
        || static_cast<std::size_t>(samples->size()) <= maximumPoints)
    {
        return;
    }
    TraceDecimation::decimateSamples<3>(
        samples,
        maximumPoints,
        [](const WatchMeasurementSample& sample)
        {
            return sample.elapsedMilliseconds;
        },
        [](const WatchMeasurementSample& sample, std::size_t metric)
        {
            if (metric == 0)
                return sample.rateSecondsPerDay;
            if (metric == 1)
                return sample.beatErrorMilliseconds;
            return sample.amplitudeDegrees;
        });
}

} // namespace WatchAnalysis::TraceReduction

#endif // WATCHTRACEREDUCTION_H
