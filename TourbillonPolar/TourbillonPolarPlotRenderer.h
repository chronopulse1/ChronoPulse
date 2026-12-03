#ifndef TOURBILLONPOLARPLOTRENDERER_H
#define TOURBILLONPOLARPLOTRENDERER_H

#include "TourbillonPolarModel.h"

#include <QColor>
#include <QImage>
#include <QRectF>

class QPainter;

namespace TourbillonPolarRender {

/*
 * Explicit colors keep the renderer reusable.  The live widget supplies the
 * active ChronoPulse theme; PDF generation supplies a print-friendly palette.
 */
struct Palette
{
    QColor background;
    QColor text;
    QColor secondaryText;
    QColor gridMajor;
    QColor gridMinor;
    QColor trace;
    QColor phase;
};

struct Input
{
    const TourbillonPolar::Analysis* analysis = nullptr;      // non-owning
    const std::vector<TourbillonPolar::HistoryPoint>* history = nullptr; // non-owning
    TourbillonPolar::Metric metric = TourbillonPolar::Metric::Rate;
    TourbillonPolar::PlotMode plotMode = TourbillonPolar::PlotMode::Averaged;
    double currentPhaseDegrees = 0.0;
    bool haveCurrentPhase = false;
};

/* Paint the same Polar graph used by both the live tab and PDF reports. */
void paint(QPainter& painter,
           const QRectF& bounds,
           const Input& input,
           const Palette& palette);

/* Convenience wrapper used by report generation and renderer tests. */
QImage renderImage(const QSize& size,
                   const Input& input,
                   const Palette& palette,
                   qreal devicePixelRatio = 1.0);

} // namespace TourbillonPolarRender

#endif // TOURBILLONPOLARPLOTRENDERER_H
