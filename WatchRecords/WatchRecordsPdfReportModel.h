#ifndef WATCHRECORDSPDFREPORTMODEL_H
#define WATCHRECORDSPDFREPORTMODEL_H

#include "WatchDatabase.h"
#include "WatchAnalysis/PositionCharacteristicCalculator.h"

#include <QStringList>
#include <QVector>

namespace WatchRecordsPdf
{

struct PositionResult
{
    QString position;
    qint64 durationMilliseconds = 0;
    qint64 sampleCount = 0;
    QDateTime lastTestUtc;
    double averageRateSecondsPerDay = 0.0;
    double averageBeatErrorMilliseconds = 0.0;
    double averageAmplitudeDegrees = 0.0;
};

struct MetricStatistics
{
    bool valid = false;
    int positionCount = 0;
    double average = 0.0;
    double standardDeviation = 0.0;
    double averageHorizontal = 0.0;
    double averageVertical = 0.0;
    double deltaHorizontal = 0.0;
    double deltaVertical = 0.0;
    double deltaPeak = 0.0;
    double averageVerticalMinusHorizontal = 0.0;
    bool horizontalValid = false;
    bool verticalValid = false;
    bool deltaHorizontalValid = false;
    bool deltaVerticalValid = false;
    bool deltaPeakValid = false;
    bool verticalMinusHorizontalValid = false;
};

struct ReportModel
{
    QVector<PositionResult> positions;
    QVector<WatchPositionTestContext> contexts;
    MetricStatistics rate;
    MetricStatistics beatError;
    MetricStatistics amplitude;
    bool deltaRateValid = false;
    double deltaRateSecondsPerDay = 0.0;
    WatchAnalysis::DvmPhiResult dvmPhi;
    int expectedPositionMode = 0;
    QStringList expectedPositions;
    QStringList missingPositions;
    QStringList warnings;
    qint64 totalDurationMilliseconds = 0;
    qint64 totalSampleCount = 0;
};

// Builds one deterministic, renderer-independent report model.  All overall
// metrics use equal weighting of completed position means, matching the
// application's Radar and positional-analysis semantics.
ReportModel buildReportModel(
    const QVector<WatchPositionSummary>& summaries,
    const QVector<WatchPositionStatistics>& statistics,
    const QVector<WatchPositionTestContext>& contexts);

} // namespace WatchRecordsPdf

#endif // WATCHRECORDSPDFREPORTMODEL_H
