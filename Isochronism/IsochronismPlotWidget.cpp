#include "IsochronismPlotWidget.h"

#include "ChronoPulsePlotStyle.h"
#include "ChronoPulseTheme.h"
#include "WatchAnalysis/WatchAnalysisCommon.h"

#include <QPen>

IsochronismPlotWidget::IsochronismPlotWidget(QWidget* parent)
    : QCustomPlot(parent)
{
    setMinimumSize(420, 280);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setInteractions(QCP::iRangeDrag | QCP::iRangeZoom);
    axisRect()->setRangeDrag(Qt::Horizontal | Qt::Vertical);
    axisRect()->setRangeZoom(Qt::Horizontal | Qt::Vertical);
    xAxis->setLabel(QStringLiteral("Amplitude (°)"));
    yAxis->setLabel(QStringLiteral("Rate (s/d)"));
    xAxis->setNumberFormat(QStringLiteral("f"));
    xAxis->setNumberPrecision(0);
    yAxis->setNumberFormat(QStringLiteral("f"));
    yAxis->setNumberPrecision(1);
    legend->setVisible(true);
    legend->setBrush(Qt::NoBrush);
    legend->setBorderPen(Qt::NoPen);
    setNoAntialiasingOnDrag(true);
    applyThemeColors();
}

void IsochronismPlotWidget::setPoints(
    const QVector<Isochronism::PlotPoint>& points)
{
    points_ = points;
    rebuildPlot();
}

void IsochronismPlotWidget::setPositionNomenclature(
    WatchAnalysis::PositionNomenclature nomenclature)
{
    if (nomenclature_ == nomenclature)
        return;
    nomenclature_ = nomenclature;
    rebuildPlot();
}

void IsochronismPlotWidget::applyThemeColors()
{
    ChronoPulseTheme::styleCustomPlot(this);
    legend->setVisible(true);
    legend->setBrush(Qt::NoBrush);
    legend->setBorderPen(Qt::NoPen);
    rebuildPlot();
}

QString IsochronismPlotWidget::rangeDescription() const
{
    return QStringLiteral("Amplitude range: %1°–%2°    Rate range: %3 to %4 s/d")
        .arg(qRound(amplitudeMinimum_))
        .arg(qRound(amplitudeMaximum_))
        .arg(qRound(rateMinimum_), 0, 10)
        .arg(qRound(rateMaximum_), 0, 10);
}

void IsochronismPlotWidget::rebuildPlot()
{
    clearGraphs();
    clearItems();

    const Isochronism::PlotData plotData =
        Isochronism::buildPlotData(points_);
    for (const Isochronism::PlotSeries& series : plotData.series)
    {
        QVector<double> rawAmplitude;
        QVector<double> rawRate;
        rawAmplitude.reserve(series.rawPoints.size());
        rawRate.reserve(series.rawPoints.size());
        for (const Isochronism::PlotPoint& point : series.rawPoints)
        {
            rawAmplitude.push_back(point.amplitudeDegrees);
            rawRate.push_back(point.rateSecondsPerDay);
        }

        const QColor color = WatchAnalysis::colorForPosition(series.position);
        QColor pointColor = color;
        pointColor.setAlpha(125);
        QCPGraph* rawGraph = addGraph();
        rawGraph->setName(QString());
        rawGraph->setLineStyle(QCPGraph::lsNone);
        rawGraph->setScatterStyle(QCPScatterStyle(
            QCPScatterStyle::ssCircle,
            QPen(pointColor, 1.0), QBrush(pointColor), 4.0));
        rawGraph->setData(rawAmplitude, rawRate, true);
        rawGraph->removeFromLegend();

        QVector<double> smoothAmplitude;
        QVector<double> smoothRate;
        smoothAmplitude.reserve(series.trendPoints.size());
        smoothRate.reserve(series.trendPoints.size());
        for (const Isochronism::PlotPoint& point : series.trendPoints)
        {
            smoothAmplitude.push_back(point.amplitudeDegrees);
            smoothRate.push_back(point.rateSecondsPerDay);
        }

        QCPGraph* trend = addGraph();
        trend->setName(WatchAnalysis::shortPositionName(
            series.position, nomenclature_));
        trend->setPen(QPen(color, 2.0));
        trend->setLineStyle(QCPGraph::lsLine);
        trend->setScatterStyle(QCPScatterStyle(
            QCPScatterStyle::ssCircle,
            QPen(color, 1.5), QBrush(color), 5.0));
        trend->setData(smoothAmplitude, smoothRate, true);
    }

    auto* zeroLine = new QCPItemLine(this);
    const QColor zeroColor = ChronoPulseTheme::isLight()
        ? QColor(23, 40, 56) : QColor(255, 255, 255);
    zeroLine->setPen(QPen(zeroColor, 1.2, Qt::DashLine));

    amplitudeMinimum_ = plotData.amplitudeMinimum;
    amplitudeMaximum_ = plotData.amplitudeMaximum;
    rateMinimum_ = plotData.rateMinimum;
    rateMaximum_ = plotData.rateMaximum;

    xAxis->setRange(amplitudeMinimum_, amplitudeMaximum_);
    yAxis->setRange(rateMinimum_, rateMaximum_);
    zeroLine->start->setCoords(amplitudeMinimum_, 0.0);
    zeroLine->end->setCoords(amplitudeMaximum_, 0.0);
    WatchAnalysis::replotWhenReady(this);
}
