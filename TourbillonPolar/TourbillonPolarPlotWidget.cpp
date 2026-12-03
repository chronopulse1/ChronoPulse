#include "TourbillonPolarPlotWidget.h"

#include "TourbillonPolarPlotRenderer.h"
#include "Theme/ChronoPulseTheme.h"

#include <QPaintEvent>
#include <QPainter>

TourbillonPolarPlotWidget::TourbillonPolarPlotWidget(QWidget* parent)
    : QWidget(parent)
{
    setMinimumSize(500, 360);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setToolTip(QStringLiteral(
        "Tourbillon Polar trace versus cage angle. Averaged mode plots the "
        "mean for each 5-degree angular bin. Current + History plots each "
        "chronological measurement as a trail. Cage phase is derived from "
        "escapement beats, not the computer wall clock."));
}

void TourbillonPolarPlotWidget::setModel(const TourbillonPolar::Model* model)
{
    model_ = model;
    update();
}

void TourbillonPolarPlotWidget::setMetric(TourbillonPolar::Metric metric)
{
    metric_ = metric;
    update();
}

void TourbillonPolarPlotWidget::setPlotMode(TourbillonPolar::PlotMode mode)
{
    plotMode_ = mode;
    update();
}

void TourbillonPolarPlotWidget::setCurrentPhase(double angleDegrees, bool valid)
{
    currentPhaseDegrees_ = angleDegrees;
    haveCurrentPhase_ = valid;
    update();
}

void TourbillonPolarPlotWidget::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);

    TourbillonPolar::Analysis analysis;
    const std::vector<TourbillonPolar::HistoryPoint>* history = nullptr;
    if (model_)
    {
        analysis = TourbillonPolar::Model::analyzeHistory(
            model_->config(), model_->history());
        history = &model_->history();
    }

    TourbillonPolarRender::Input input;
    input.analysis = model_ ? &analysis : nullptr;
    input.history = history;
    input.metric = metric_;
    input.plotMode = plotMode_;
    input.currentPhaseDegrees = currentPhaseDegrees_;
    input.haveCurrentPhase = haveCurrentPhase_;

    TourbillonPolarRender::Palette palette;
    palette.background = ChronoPulseTheme::plotBackground();
    palette.text = ChronoPulseTheme::textPrimary();
    palette.secondaryText = ChronoPulseTheme::textSecondary();
    palette.gridMajor = ChronoPulseTheme::gridMajor();
    palette.gridMinor = ChronoPulseTheme::gridMinor();
    palette.trace = ChronoPulseTheme::accentGreen();
    palette.phase = ChronoPulseTheme::accentMagenta();

    QPainter painter(this);
    TourbillonPolarRender::paint(painter, rect(), input, palette);
}
