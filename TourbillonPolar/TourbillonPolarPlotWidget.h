#ifndef TOURBILLONPOLARPLOTWIDGET_H
#define TOURBILLONPOLARPLOTWIDGET_H

#include <QWidget>

#include "TourbillonPolarModel.h"

/*
 * Lightweight QWidget adapter for the shared Tourbillon Polar renderer.
 *
 * Acquisition and statistics remain in TourbillonPolar::Model.  The widget
 * owns no measurement state and therefore cannot alter P000, cage phase, or
 * saved results when the user changes Metric or Plot Mode.
 */
class TourbillonPolarPlotWidget final : public QWidget
{
    Q_OBJECT

public:
    explicit TourbillonPolarPlotWidget(QWidget* parent = nullptr);

    void setModel(const TourbillonPolar::Model* model);
    void setMetric(TourbillonPolar::Metric metric);
    void setPlotMode(TourbillonPolar::PlotMode mode);
    void setCurrentPhase(double angleDegrees, bool valid);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    const TourbillonPolar::Model* model_ = nullptr; // non-owning
    TourbillonPolar::Metric metric_ = TourbillonPolar::Metric::Rate;
    TourbillonPolar::PlotMode plotMode_ = TourbillonPolar::PlotMode::Averaged;
    double currentPhaseDegrees_ = 0.0;
    bool haveCurrentPhase_ = false;
};

#endif // TOURBILLONPOLARPLOTWIDGET_H
