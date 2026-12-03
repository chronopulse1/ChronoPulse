#ifndef ISOCHRONISMPLOTWIDGET_H
#define ISOCHRONISMPLOTWIDGET_H

#include <QString>
#include <QVector>

#include "IsochronismPlotData.h"
#include "qcustomplot.h"
#include "WatchAnalysis/PositionPresentation.h"

class IsochronismPlotWidget final : public QCustomPlot
{
public:
    explicit IsochronismPlotWidget(QWidget* parent = nullptr);

    void setPoints(const QVector<Isochronism::PlotPoint>& points);
    void setPositionNomenclature(
        WatchAnalysis::PositionNomenclature nomenclature);
    void applyThemeColors();
    QString rangeDescription() const;

private:
    void rebuildPlot();

    QVector<Isochronism::PlotPoint> points_;
    WatchAnalysis::PositionNomenclature nomenclature_ =
        WatchAnalysis::PositionNomenclature::Crown;
    double amplitudeMinimum_ = 180.0;
    double amplitudeMaximum_ = 320.0;
    double rateMinimum_ = -8.0;
    double rateMaximum_ = 8.0;
};

#endif // ISOCHRONISMPLOTWIDGET_H
