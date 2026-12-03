#ifndef POWERRESERVEDATA_H
#define POWERRESERVEDATA_H
#include "PowerReserveModel.h"
#include <QDateTime>
#include <QString>
#include <QVector>

namespace PowerReserve
{
// Metadata-only history row; opening history never loads the trend data.
struct Run
{
    qint64 id = -1, watchId = -1;
    QString position, metadataJson;
    QDateTime startedUtc, updatedUtc, endedUtc;
    State state = State::WaitingForBeats;
    qint64 expectedMilliseconds = 70LL * 3600000;
    qint64 elapsedMilliseconds = 0, lastBeatMilliseconds = -1;
    qint64 observedMilliseconds = 0, coveredMilliseconds = 0;
    qint64 gapCount = 0, gapMilliseconds = 0;
    double accumulatedSeconds = 0.0;
    QString reason;
};
struct Checkpoint
{
    Run run;
    std::vector<Point> points;
    std::vector<Gap> gaps;
};
QString stateText(State state);
QString durationText(qint64 milliseconds);
} // namespace PowerReserve
#endif
