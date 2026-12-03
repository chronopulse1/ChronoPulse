#pragma once

/**
 * @file AdvancedEventScopeRenderer.h
 * @brief Pure QImage renderer for Advanced Event Scope.
 */

#include "AdvancedEventScopeTypes.h"
#include <QImage>
#include <QPainter>

namespace AdvancedEventScope {

class Renderer {
public:
    static LayoutRects layoutForSize(const QSize& size, Mode mode);

    static HitTest hitTest(const LayoutRects& layout, const QPoint& pos, Mode mode);

    bool render(QImage* image,
                const DisplayData& data,
                const RenderConfig& options,
                const InteractionState& interaction,
                double verticalZoom) const;

private:
    void drawFooter(QPainter& p, const LayoutRects& layout, const DisplayData& data, const RenderConfig& opt, double verticalZoom) const;

    void drawScope1(QPainter& p, const LayoutRects& layout, const DisplayData& data, const RenderConfig& opt, const InteractionState& interaction, double verticalZoom) const;
    void drawScope2(QPainter& p, const LayoutRects& layout, const DisplayData& data, const RenderConfig& opt, const InteractionState& interaction, double verticalZoom) const;

    void drawPacketPanel(QPainter& p,
                         const QRect& panelRect,
                         const QRect& plotRect,
                         const BeatPacket& packet,
                         TimeRange range,
                         const QString& title,
                         const QString& amplitudeText,
                         const DisplayData& data,
                         const RenderConfig& opt,
                         const InteractionState& interaction,
                         double verticalZoom) const;

    void drawAverageAxisPanel(QPainter& p,
                              const QRect& panelRect,
                              const QRect& plotRect,
                              const Scope2AxisData& axis,
                              const QString& title,
                              const DisplayData& data,
                              const RenderConfig& opt,
                              const InteractionState& interaction,
                              double verticalZoom,
                              bool upper) const;

    void drawWaveform(QPainter& p,
                      const QRect& plotRect,
                      const QVector<float>& samples,
                      int firstSample,
                      int visibleSamples,
                      const RenderConfig& opt,
                      double verticalZoom) const;

    void drawWaveformVector(QPainter& p,
                            const QRect& plotRect,
                            const QVector<float>& samples,
                            const RenderConfig& opt,
                            double verticalZoom) const;

    void drawGrid(QPainter& p,
                  const QRect& plotRect,
                  double visibleMs,
                  const RenderConfig& opt) const;

    void drawMarkersForPacket(QPainter& p,
                              const QRect& plotRect,
                              const BeatPacket& packet,
                              TimeRange range,
                              const RenderConfig& opt) const;

    void drawMarkersForAverage(QPainter& p,
                               const QRect& plotRect,
                               const Scope2AxisData& axis,
                               double sampleRateHz,
                               const RenderConfig& opt) const;

    void drawStrips(QPainter& p,
                    const LayoutRects& layout,
                    const QVector<BeatPacket>& strips,
                    int selectedIndex,
                    const RenderConfig& opt,
                    const InteractionState& interaction) const;

    void drawScope2Strips(QPainter& p,
                          const LayoutRects& layout,
                          const DisplayData& data,
                          int selectedIndex,
                          const RenderConfig& opt,
                          const InteractionState& interaction) const;

    void drawButton(QPainter& p, const QRect& r, const QString& text, bool selected, const RenderConfig& opt) const;
    void drawPlusMinus(QPainter& p, const QRect& r, bool plus, const RenderConfig& opt) const;

    int sampleToX(const QRect& plotRect, int sample, int visibleSamples) const;
    int valueToY(const QRect& plotRect, float value, float maxValue, double verticalZoom) const;
    float visiblePeak(const QVector<float>& samples, int firstSample, int visibleSamples) const;
    float vectorPeak(const QVector<float>& samples) const;
};

} // namespace AdvancedEventScope
