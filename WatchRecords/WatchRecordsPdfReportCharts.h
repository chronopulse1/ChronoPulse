#ifndef WATCHRECORDSPDFREPORTCHARTS_H
#define WATCHRECORDSPDFREPORTCHARTS_H

#include "WatchRecordsPdfReportModel.h"
#include "WatchAnalysis/PositionPresentation.h"
#include "Isochronism/IsochronismPlotData.h"

#include <QImage>
#include <QStringList>

namespace WatchRecordsPdf
{

QImage renderRadarDisplay(
    const QVector<PositionResult>& positions,
    const QStringList& expectedPositions,
    WatchAnalysis::PositionNomenclature nomenclature,
    double minimumAcceptableRate,
    double maximumAcceptableRate);

QImage renderDeviationDisplay(
    const QVector<WatchMeasurementSample>& samples,
    const QString& positionLabel);

QImage renderTraceDisplay(
    const QVector<WatchPositionTraceSample>& samples,
    WatchAnalysis::PositionNomenclature nomenclature,
    const QString& title);

QImage renderIsochronismCurve(
    const QVector<Isochronism::PlotPoint>& points,
    WatchAnalysis::PositionNomenclature nomenclature);

QImage renderPowerReserveTrends(const PowerReserve::Run& run,
                               const std::vector<PowerReserve::Point>& points,
                               const QString& positionLabel);

QVector<WatchPositionTraceSample> traceSamplesForPosition(
    const QVector<WatchPositionTraceSample>& samples,
    const QString& position);

} // namespace WatchRecordsPdf

#endif // WATCHRECORDSPDFREPORTCHARTS_H
