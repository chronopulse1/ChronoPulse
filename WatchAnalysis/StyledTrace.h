#ifndef CHRONOPULSE_STYLED_TRACE_H
#define CHRONOPULSE_STYLED_TRACE_H

#include "qcustomplot.h"
#include <limits>
#include <cmath>

namespace WatchAnalysis
{
// One graph per pen style. A transition edge is provisional if either end is
// provisional; the first complete point therefore joins the dashed run without
// relabelling any earlier estimate as accepted. NaNs remain true line breaks.
inline void setStyledTrace(QCPGraph* complete, QCPGraph* provisional,
    const QVector<double>& x, const QVector<double>& y, const QVector<bool>& status,
    QCPGraph* isolated = nullptr)
{
    QVector<double> solid = y, dashedX, dashed, isolatedX, isolatedY;
    dashedX.reserve(x.size() * 2);
    dashed.reserve(y.size() * 2);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const auto warming = [&](qsizetype i) {
        return i >= 0 && i < status.size() && status[i];
    };
    for (qsizetype i = 0; i < y.size(); ++i)
    {
        if (warming(i)) solid[i] = nan;
        // Boundary neighbors may both be complete when a short accepted run
        // lies between two warm-ups. Break that accepted edge in the dashed
        // graph explicitly, rather than draw the same edge with both pens.
        if (i > 0 && !warming(i - 1) && !warming(i))
        {
            dashedX.push_back(x[i]);
            dashed.push_back(nan);
        }
        dashedX.push_back(x[i]);
        dashed.push_back(warming(i) || warming(i - 1) || warming(i + 1) ? y[i] : nan);
        const auto provisionalNeighbor = [&](qsizetype index) {
            return warming(index) && index < y.size() && std::isfinite(y[index]);
        };
        if (warming(i) && std::isfinite(y[i])
            && !provisionalNeighbor(i - 1) && !provisionalNeighbor(i + 1))
        {
            isolatedX.push_back(x[i]);
            isolatedY.push_back(y[i]);
        }
    }
    complete->setData(x, solid, true);
    provisional->setData(dashedX, dashed, true);
    if (isolated) isolated->setData(isolatedX, isolatedY, true);
}

inline void configureProvisionalGraph(QCPGraph* graph, const QColor& color, double width = 2.0)
{
    graph->setAdaptiveSampling(false);
    graph->setPen(QPen(color, width, Qt::DashLine));
    graph->setScatterStyle(QCPScatterStyle::ssNone);
    graph->setName(QStringLiteral("Warm-up (provisional)"));
}

inline void configureProvisionalMarkers(QCPGraph* graph, const QColor& color)
{
    // Mark only isolated provisional readings. Markers on every dense source
    // point would fill the spaces in a dashed line and make it look solid.
    graph->setAdaptiveSampling(false);
    graph->setPen(QPen(color, 1.5));
    graph->setLineStyle(QCPGraph::lsNone);
    graph->setScatterStyle(QCPScatterStyle(QCPScatterStyle::ssCircle, 5.0));
    graph->setName(QStringLiteral("Isolated provisional reading"));
}

inline QString traceStyleLegend()
{
    return QStringLiteral("Solid: complete • Dashed: warm-up (provisional) • Gaps: no usable reading");
}
} // namespace WatchAnalysis
#endif
