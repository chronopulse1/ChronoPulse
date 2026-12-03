#ifndef ISOCHRONISMPLOTDATA_H
#define ISOCHRONISMPLOTDATA_H

#include <QString>
#include <QVector>

namespace Isochronism
{

struct PlotPoint
{
    QString position;
    double amplitudeDegrees = 0.0;
    double rateSecondsPerDay = 0.0;
};

struct PlotSeries
{
    QString position;
    QVector<PlotPoint> rawPoints;
    QVector<PlotPoint> trendPoints;
};

struct PlotData
{
    QVector<PlotSeries> series;
    double amplitudeMinimum = 180.0;
    double amplitudeMaximum = 320.0;
    double rateMinimum = -8.0;
    double rateMaximum = 8.0;
};

// Prepares the common ISO plot geometry used by both the interactive tab and
// the PDF renderer. Centralizing filtering, stable amplitude-bucket selection,
// robust five-degree trends, and automatic ranges prevents the report curve
// from drifting from the UI. Raw selection retains each bucket's real rate
// extrema, so an already-recorded outlier cannot blink as samples are appended.
PlotData buildPlotData(const QVector<PlotPoint>& points,
                       int maximumRawPointsPerPosition = 2000);

} // namespace Isochronism

#endif // ISOCHRONISMPLOTDATA_H
