#ifndef RADARRATEPLOTGEOMETRY_H
#define RADARRATEPLOTGEOMETRY_H

#include <QPainterPath>
#include <QPointF>
#include <QString>
#include <QVector>

namespace WatchAnalysis
{

// These ratios define the shared absolute-rate scale used by both the live
// Radar Rate Display and the printable PDF Radar chart. Values inside the
// selected watch tolerance occupy the central 66% of the plot; limited space
// remains on both sides so out-of-tolerance readings stay visible.
inline constexpr double kRadarInnerLimitRatio = 0.22;
inline constexpr double kRadarOuterLimitRatio = 0.88;
inline constexpr double kRadarFallbackMinimumRate = -20.0;
inline constexpr double kRadarFallbackMaximumRate = 20.0;

struct RadarRateTraceGeometry
{
    QPainterPath path;
    QVector<int> validPointIndexes;
    bool closed = false;
};

// Maps one absolute rate value onto the same radial scale for every renderer.
// Invalid tolerance limits fall back to the documented -20 to +20 s/day
// display range. Values beyond a tolerance limit use the reserved overflow
// area and are capped at the center or outer plot edge.
double radarRateRadiusForValue(double value,
                               double minimumAcceptableRate,
                               double maximumAcceptableRate,
                               double plotRadius);

// Produces the two tolerance limits, zero reference, and midpoint guide rings
// used by the Radar Rate Display, with duplicates removed (for example when a
// METAS limit is also zero).
QVector<double> radarRateGridValues(double minimumAcceptableRate,
                                    double maximumAcceptableRate);

QString radarRateScaleLabel(double value);

// Constructs the shared trace shape. Three-position sets use straight edges;
// complete 5/6/10-position sets use the application's closed Catmull-Rom-style
// smoothing; incomplete sets remain an open straight path through valid data.
RadarRateTraceGeometry buildRadarRateTraceGeometry(
    const QVector<QPointF>& points);

} // namespace WatchAnalysis

#endif // RADARRATEPLOTGEOMETRY_H
