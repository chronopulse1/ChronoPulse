#include "AdvancedEventScopeRenderer.h"

#include <QFont>
#include <QFontMetrics>
#include <QLinearGradient>
#include <algorithm>
#include <cmath>

namespace AdvancedEventScope {
namespace {

static uint64_t samplesFromMs(double sampleRateHz, double ms)
{
    return std::isfinite(sampleRateHz) && sampleRateHz > 0.0 && ms > 0.0
        ? static_cast<uint64_t>(std::llround(double(sampleRateHz) * ms / 1000.0))
        : 0;
}

static QString amplitudeString(double amplitudeDegrees, bool valid, const QString& prefix)
{
    if (!valid) {
        return prefix + QStringLiteral(" --°");
    }
    return prefix + QStringLiteral(" %1°").arg(int(std::lround(amplitudeDegrees)));
}

static QString t1String(double seconds)
{
    return QStringLiteral("%1 ms").arg(seconds * 1000.0, 0, 'f', 2);
}

struct XAxisGridSpec {
    double majorMs = 2.5;  ///< Labeled vertical marker spacing.
    double minorMs = 0.5;  ///< Small tick / minor grid spacing.
};

static XAxisGridSpec gridSpecForVisibleMs(double visibleMs)
{
    // Scope 1 and Scope 2 intentionally use the same 20 ms scale.
    // Wider Scope 1 ranges scale by 10x and 20x so the number of labels
    // remains readable while preserving the requested spacing:
    //   20 ms  : labels 2.5, 5.0, ... 20.0; ticks every 0.5 ms
    //   200 ms : labels 25, 50, ... 200;     ticks every 5 ms
    //   400 ms : labels 50, 100, ... 400;    ticks every 10 ms
    if (visibleMs <= 20.0) {
        return {2.5, 0.5};
    }
    if (visibleMs <= 200.0) {
        return {25.0, 5.0};
    }
    return {50.0, 10.0};
}

static bool isMultipleOf(double value, double step)
{
    if (step <= 0.0) {
        return false;
    }
    const double nearest = std::round(value / step) * step;
    return std::abs(value - nearest) <= 1.0e-6;
}

static QString formatMsLabel(double ms)
{
    // X-axis labels include the unit on every labeled marker, e.g.
    // "2.5 ms", "25 ms", and "400 ms".  Keeping the unit with each
    // number is clearer now that the bottom controls share the footer area and
    // the separate "ms" axis caption is no longer needed.
    const double rounded = std::round(ms);
    QString value;
    if (std::abs(ms - rounded) <= 1.0e-6) {
        value = QString::number(int(rounded));
    } else {
        value = QString::number(ms, 'f', 1);
    }
    return value + QStringLiteral(" ms");
}

static QRect shrink(const QRect& r, int l, int t, int rr, int b)
{
    return QRect(r.left() + l, r.top() + t, std::max(1, r.width() - l - rr), std::max(1, r.height() - t - b));
}

static QFont uiFont(int pointSize, int weight = QFont::Normal)
{
    // Match the ChronoPulse QSS preference while still falling back cleanly on
    // non-Windows platforms where Segoe UI may not be installed.
    return QFont(QStringLiteral("Segoe UI"), pointSize, weight);
}

static QBrush verticalBrush(const QRect& r, const QColor& top, const QColor& bottom)
{
    QLinearGradient g(r.topLeft(), r.bottomLeft());
    g.setColorAt(0.0, top);
    g.setColorAt(1.0, bottom);
    return QBrush(g);
}

} // namespace

LayoutRects Renderer::layoutForSize(const QSize& size, Mode mode)
{
    LayoutRects l;
    const int w = std::max(320, size.width());
    const int h = std::max(240, size.height());
    l.root = QRect(0, 0, w, h);

    // V1.11: There is no top toolbar frame.  All state/control widgets are drawn
    // in the bottom frame so the plot panels gain the vertical space formerly
    // consumed by the Waiting/Ready, time-range, averaging, and zoom controls.
    constexpr int kMargin = FooterControlLayout::OuterMargin;
    constexpr int kFooterHeight = FooterControlLayout::FooterHeight;
    constexpr int kPanelGap = 8;
    constexpr int kStripsHeight = 140;
    constexpr int kContentTop = kMargin;

    l.footer = QRect(kMargin, h - kFooterHeight - kMargin, w - 2 * kMargin, kFooterHeight);

    if (mode == Mode::Scope1) {
        const int scopeBottom = l.footer.top() - kPanelGap - kStripsHeight - kPanelGap;
        l.scope1Panel = QRect(kMargin, kContentTop, w - 2 * kMargin,
                              std::max(160, scopeBottom - kContentTop + 1));
        l.stripsPanel = QRect(kMargin, l.scope1Panel.bottom() + kPanelGap,
                              w - 2 * kMargin, kStripsHeight);
        // V1.14: Scope 1 no longer draws the Y-axis numeric scale or
        // vertical amplitude label, so it uses the same compact left margin
        // as Scope 2.  This gives the waveform a little more horizontal room.
        l.scope1Plot = shrink(l.scope1Panel, 44, 62, 42, 46);
    } else {
        const int stripsTop = l.footer.top() - kPanelGap - kStripsHeight;
        const int avail = stripsTop - kContentTop - kPanelGap;
        const int ph = std::max(120, (avail - kPanelGap) / 2);
        l.scope2UpperPanel = QRect(kMargin, kContentTop, w - 2 * kMargin, ph);
        l.scope2LowerPanel = QRect(kMargin, l.scope2UpperPanel.bottom() + kPanelGap,
                                   w - 2 * kMargin, ph);
        l.stripsPanel = QRect(kMargin, l.scope2LowerPanel.bottom() + kPanelGap,
                              w - 2 * kMargin, kStripsHeight);
        l.scope2UpperPlot = shrink(l.scope2UpperPanel, 44, 58, 42, 42);
        l.scope2LowerPlot = shrink(l.scope2LowerPanel, 44, 58, 42, 42);
    }

    // Bottom-frame controls.  They are still hit-tested exactly like buttons,
    // but are rendered into the QImage, not created as child widgets.
    const int y = l.footer.top() + FooterControlLayout::ControlRowTopOffset;
    // Lay out the complete right-side group from the real Export Image
    // button's left edge. The 24-pixel outer margin moves Export Image, both
    // arrows, and the complete zoom group left as one unit while preserving
    // the existing time-range controls.
    const int exportLeft = w
        - FooterControlLayout::ExportRightMargin
        - FooterControlLayout::ExportButtonWidth;
    const int nextLeft = exportLeft
        - FooterControlLayout::ExportGap
        - FooterControlLayout::NavigationButtonWidth;

    l.nextButton = QRect(nextLeft, y,
                         FooterControlLayout::NavigationButtonWidth, FooterControlLayout::ControlRowHeight);
    l.previousButton = QRect(
        l.nextButton.left()
            - FooterControlLayout::NavigationGap
            - FooterControlLayout::NavigationButtonWidth,
        y,
        FooterControlLayout::NavigationButtonWidth,
        FooterControlLayout::ControlRowHeight);

    const int zoomGroupRight = l.previousButton.left()
        - FooterControlLayout::ZoomGroupGap;
    const int zoomGroupLeft = zoomGroupRight
        - FooterControlLayout::ZoomGroupSpan;
    l.zoomMinusButton = QRect(zoomGroupLeft, y,
                              FooterControlLayout::ZoomButtonWidth, FooterControlLayout::ControlRowHeight);
    l.zoomPlusButton = QRect(
        zoomGroupRight - FooterControlLayout::ZoomButtonWidth,
        y,
        FooterControlLayout::ZoomButtonWidth,
        FooterControlLayout::ControlRowHeight);

    if (mode == Mode::Scope1) {
        l.time20Button = QRect(l.footer.left() + 215, y, 70, FooterControlLayout::ControlRowHeight);
        l.time200Button = QRect(l.footer.left() + 291, y, 80, FooterControlLayout::ControlRowHeight);
        l.time400Button = QRect(l.footer.left() + 377, y, 80, FooterControlLayout::ControlRowHeight);
    } else {
        l.averagingButton = QRect(l.footer.left() + 210, y - 3, 58, 38);
        l.time20Button = QRect(l.footer.left() + 345, y, 70, FooterControlLayout::ControlRowHeight);
    }

    l.stripRects.clear();
    const int stripGap = 10;
    const int stripX0 = l.stripsPanel.left() + 12;
    const int stripTop = l.stripsPanel.top() + 38;
    const int stripH = l.stripsPanel.height() - 52;
    const int stripW = std::max(40, (l.stripsPanel.width() - 24 - stripGap * 7) / 8);
    for (int i = 0; i < 8; ++i) {
        l.stripRects.push_back(QRect(stripX0 + i * (stripW + stripGap), stripTop, stripW, stripH));
    }

    return l;
}

HitTest Renderer::hitTest(const LayoutRects& layout, const QPoint& pos, Mode mode)
{
    HitTest h;
    for (int i = 0; i < layout.stripRects.size(); ++i) {
        if (layout.stripRects[i].contains(pos)) {
            h.kind = HitKind::Strip;
            h.index = i;
            return h;
        }
    }

    if (layout.previousButton.contains(pos)) { h.kind = HitKind::PreviousStrip; return h; }
    if (layout.nextButton.contains(pos)) { h.kind = HitKind::NextStrip; return h; }
    if (layout.time20Button.contains(pos)) { h.kind = HitKind::Time20; return h; }
    if (mode == Mode::Scope1 && layout.time200Button.contains(pos)) { h.kind = HitKind::Time200; return h; }
    if (mode == Mode::Scope1 && layout.time400Button.contains(pos)) { h.kind = HitKind::Time400; return h; }
    if (mode == Mode::Scope2 && layout.averagingButton.contains(pos)) { h.kind = HitKind::AveragingToggle; return h; }
    if (layout.zoomMinusButton.contains(pos)) { h.kind = HitKind::ZoomMinus; return h; }
    if (layout.zoomPlusButton.contains(pos)) { h.kind = HitKind::ZoomPlus; return h; }

    if (mode == Mode::Scope1 && layout.scope1Plot.contains(pos)) { h.kind = HitKind::PlotUpper; return h; }
    if (mode == Mode::Scope2 && layout.scope2UpperPlot.contains(pos)) { h.kind = HitKind::PlotUpper; return h; }
    if (mode == Mode::Scope2 && layout.scope2LowerPlot.contains(pos)) { h.kind = HitKind::PlotLower; return h; }

    return h;
}

bool Renderer::render(QImage* image,
                      const DisplayData& data,
                      const RenderConfig& options,
                      const InteractionState& interaction,
                      double verticalZoom) const
{
    if (!image || image->isNull()) {
        return false;
    }

    image->fill(options.outerBackgroundColor);
    QPainter p(image);
    p.setRenderHint(QPainter::Antialiasing, false);

    const LayoutRects layout = layoutForSize(image->size(), data.mode);

    if (data.mode == Mode::Scope1) {
        drawScope1(p, layout, data, options, interaction, verticalZoom);
    } else {
        drawScope2(p, layout, data, options, interaction, verticalZoom);
    }

    drawFooter(p, layout, data, options, verticalZoom);
    return true;
}

void Renderer::drawButton(QPainter& p, const QRect& r, const QString& text, bool selected, const RenderConfig& opt) const
{
    // These are not real QPushButtons; they are drawn into the QImage so the
    // scope can remain fast and self-contained.  The colors intentionally match
    // ChronoPulseTheme.qss QPushButton/QTabBar styling.
    p.setPen(QPen(selected ? opt.controlSelectedBorder : opt.controlBorder, selected ? 2 : 1));
    p.setBrush(verticalBrush(r,
                             selected ? opt.controlSelectedTop : opt.controlFillTop,
                             selected ? opt.controlSelectedBottom : opt.controlFillBottom));
    p.drawRoundedRect(r, 5, 5);

    p.setPen(selected ? opt.controlSelectedTextColor : opt.controlTextColor);
    p.setFont(uiFont(10, selected ? QFont::Bold : QFont::Normal));
    p.drawText(r, Qt::AlignCenter, text);
}

void Renderer::drawPlusMinus(QPainter& p, const QRect& r, bool plus, const RenderConfig& opt) const
{
    // Small image-drawn +/- controls.  The cyan glyph follows the same accent as
    // the QSS custom arrow wells used by ChronoPulseTheme_v8.
    p.setPen(QPen(opt.controlBorder, 1));
    p.setBrush(verticalBrush(r, opt.controlFillTop, opt.controlFillBottom));
    p.drawRoundedRect(r, 5, 5);

    const QPoint c = r.center();
    p.setPen(QPen(opt.controlGlyphColor, 2));
    p.drawLine(c.x() - 8, c.y(), c.x() + 8, c.y());
    if (plus) {
        p.drawLine(c.x(), c.y() - 8, c.x(), c.y() + 8);
    }
}

void Renderer::drawFooter(QPainter& p,
                          const LayoutRects& layout,
                          const DisplayData& data,
                          const RenderConfig& opt,
                          double verticalZoom) const
{
    // V1.11 bottom control frame.  The top control frame was removed so the
    // waveform panels can grow vertically.  All visible controls remain inside
    // the cached QImage and are hit-tested through LayoutRects.
    p.setPen(QPen(opt.borderColor, 1));
    p.setBrush(verticalBrush(layout.footer, opt.footerFillTop, opt.footerFillBottom));
    p.drawRoundedRect(layout.footer, 6, 6);

    const int buttonY = layout.footer.top() + FooterControlLayout::ControlRowTopOffset;
    const QRect controlRow(layout.footer.left(),
                           buttonY,
                           layout.footer.width(),
                           FooterControlLayout::ControlRowHeight);

    // Waiting/Ready status indicator.
    //
    // The indicator dot and the status text are drawn as one centered group
    // inside the left side of the footer.  Earlier versions placed the dot and
    // text independently, which could make the dot look vertically or
    // horizontally disconnected from the word beside it on some DPI/font
    // combinations.
    const QString statusText = data.ready ? QStringLiteral("Ready")
                                          : QStringLiteral("Waiting");
    const QRect statusRect(layout.footer.left() + 12,
                           controlRow.top(),
                           176,
                           controlRow.height());
    constexpr int kStatusDotSize = 10;
    constexpr int kStatusGap = 8;

    // Use the same font and row rectangle as the adjacent footer captions so
    // Ready/Waiting, Time Range, Averaging, Time, and Zoom share one baseline.
    p.setFont(uiFont(10));
    const QFontMetrics statusMetrics(p.font());
    const int textWidth = statusMetrics.horizontalAdvance(statusText);
    const int groupWidth = kStatusDotSize + kStatusGap + textWidth;
    const int groupLeft = statusRect.left() + std::max(0, (statusRect.width() - groupWidth) / 2);
    const int dotTop = statusRect.center().y() - kStatusDotSize / 2;

    p.setBrush(opt.readyIndicatorColor);
    p.setPen(Qt::NoPen);
    p.drawEllipse(groupLeft, dotTop, kStatusDotSize, kStatusDotSize);

    p.setPen(opt.textColor);
    p.drawText(QRect(groupLeft + kStatusDotSize + kStatusGap,
                     statusRect.top(),
                     textWidth + 4,
                     statusRect.height()),
               Qt::AlignVCenter | Qt::AlignLeft,
               statusText);

    if (data.mode == Mode::Scope1) {
        p.setFont(uiFont(10));
        p.drawText(layout.time20Button.left() - 96, controlRow.top(), 90, controlRow.height(),
                   Qt::AlignVCenter | Qt::AlignRight, QStringLiteral("Time Range"));
        drawButton(p, layout.time20Button, QStringLiteral("20 ms"), data.scope1TimeRange == TimeRange::Ms20, opt);
        drawButton(p, layout.time200Button, QStringLiteral("200 ms"), data.scope1TimeRange == TimeRange::Ms200, opt);
        drawButton(p, layout.time400Button, QStringLiteral("400 ms"), data.scope1TimeRange == TimeRange::Ms400, opt);
    } else {
        p.setFont(uiFont(10));
        p.drawText(layout.averagingButton.left() - 86, controlRow.top(), 80, controlRow.height(),
                   Qt::AlignVCenter | Qt::AlignRight, QStringLiteral("Averaging"));
        drawButton(p, layout.averagingButton,
                   data.scope2AveragingEnabled ? QStringLiteral("Σ On") : QStringLiteral("Σ Off"),
                   data.scope2AveragingEnabled, opt);

        p.drawText(layout.time20Button.left() - 55, controlRow.top(), 50, controlRow.height(),
                   Qt::AlignVCenter | Qt::AlignRight, QStringLiteral("Time"));
        drawButton(p, layout.time20Button, QStringLiteral("20 ms"), true, opt);
    }

    p.setPen(opt.textColor);
    p.setFont(uiFont(10));
    p.drawText(layout.zoomMinusButton.left() - 56, controlRow.top(), 52, controlRow.height(),
               Qt::AlignVCenter | Qt::AlignRight, QStringLiteral("Zoom"));
    drawPlusMinus(p, layout.zoomMinusButton, false, opt);
    const QRect zoomText(layout.zoomMinusButton.right() + 5,
                         controlRow.top(),
                         50,
                         controlRow.height());
    drawButton(p, zoomText,
               QStringLiteral("%1x").arg(verticalZoom, 0, 'f', verticalZoom == std::round(verticalZoom) ? 0 : 1),
               false, opt);
    drawPlusMinus(p, layout.zoomPlusButton, true, opt);

    // Strip navigation remains in the same bottom control frame, but pushed to
    // the far right so it does not compete with the time/zoom controls.
    drawButton(p, layout.previousButton, QStringLiteral("◀"), false, opt);
    drawButton(p, layout.nextButton, QStringLiteral("▶"), false, opt);
}

void Renderer::drawScope1(QPainter& p, const LayoutRects& layout, const DisplayData& data, const RenderConfig& opt, const InteractionState& interaction, double verticalZoom) const
{
    BeatPacket packet;
    const bool havePacket = !data.lastEightPackets.isEmpty();
    int selected = data.selectedStripIndex;
    const int packetCount = static_cast<int>(data.lastEightPackets.size());
    if (selected < 0 || selected >= packetCount) {
        selected = packetCount - 1;
    }
    if (havePacket) {
        packet = data.lastEightPackets[selected];
    }

    const QString title = havePacket
        ? QStringLiteral("Processed PCM (rectified) — selected beat noise: %1 / strip %2 of %3")
              .arg(beatKindText(packet.beatKind))
              .arg(selected + 1)
              .arg(data.lastEightPackets.size())
        : QStringLiteral("Processed PCM (rectified)");

    const QString amp = havePacket
        ? amplitudeString(packet.amplitudeDegrees, packet.amplitudeValid, QStringLiteral("Amplitude:"))
        : QStringLiteral("Amplitude: --°");

    drawPacketPanel(p, layout.scope1Panel, layout.scope1Plot, packet, data.scope1TimeRange,
                    title, amp, data, opt, interaction, verticalZoom);
    drawStrips(p, layout, data.lastEightPackets, selected, opt, interaction);
}

void Renderer::drawScope2(QPainter& p, const LayoutRects& layout, const DisplayData& data, const RenderConfig& opt, const InteractionState& interaction, double verticalZoom) const
{
    Scope2AxisData emptyTic;
    emptyTic.beatKind = BeatKind::Tic;
    Scope2AxisData emptyToc;
    emptyToc.beatKind = BeatKind::Toc;

    const Scope2AxisData* upperAxis = &emptyTic;
    const Scope2AxisData* lowerAxis = &emptyToc;
    QString upperTitle = QStringLiteral("Tic Raw");
    QString lowerTitle = QStringLiteral("Toc Raw");
    int selected = data.selectedStripIndex;

    if (data.scope2AveragingEnabled) {
        if (selected < 0 || selected >= static_cast<int>(data.scope2AveragePresets.size()) ||
            !data.scope2AveragePresets[selected].enabled) {
            selected = 0;
        }

        if (selected >= 0 && selected < static_cast<int>(data.scope2AveragePresets.size())) {
            const Scope2AveragePresetData& preset = data.scope2AveragePresets[selected];
            if (preset.enabled) {
                upperAxis = &preset.ticAxis;
                lowerAxis = &preset.tocAxis;

                if (preset.targetCount == 0) {
                    upperTitle = QStringLiteral("Tic Raw");
                    lowerTitle = QStringLiteral("Toc Raw");
                } else {
                    upperTitle = QStringLiteral("Tic Averaged %1 of %2")
                                     .arg(preset.ticAxis.averageCount)
                                     .arg(preset.targetCount);
                    lowerTitle = QStringLiteral("Toc Averaged %1 of %2")
                                     .arg(preset.tocAxis.averageCount)
                                     .arg(preset.targetCount);
                }
            }
        }
    } else {
        const int sequenceCount = static_cast<int>(data.scope2RawSequences.size());
        if (selected < 0 || selected >= sequenceCount) {
            selected = sequenceCount - 1;
        }

        if (selected >= 0 && selected < sequenceCount) {
            const Scope2SequenceData& sequence = data.scope2RawSequences[selected];
            upperAxis = &sequence.ticAxis;
            lowerAxis = &sequence.tocAxis;
            upperTitle = QStringLiteral("Tic Raw — sequence %1 of %2")
                             .arg(selected + 1)
                             .arg(sequenceCount);
            lowerTitle = QStringLiteral("Toc Raw — sequence %1 of %2")
                             .arg(selected + 1)
                             .arg(sequenceCount);
        }
    }

    drawAverageAxisPanel(p,
                         layout.scope2UpperPanel,
                         layout.scope2UpperPlot,
                         *upperAxis,
                         upperTitle,
                         data,
                         opt,
                         interaction,
                         verticalZoom,
                         true);

    drawAverageAxisPanel(p,
                         layout.scope2LowerPanel,
                         layout.scope2LowerPlot,
                         *lowerAxis,
                         lowerTitle,
                         data,
                         opt,
                         interaction,
                         verticalZoom,
                         false);

    drawScope2Strips(p, layout, data, selected, opt, interaction);
}

void Renderer::drawPacketPanel(QPainter& p,
                               const QRect& panelRect,
                               const QRect& plotRect,
                               const BeatPacket& packet,
                               TimeRange range,
                               const QString& title,
                               const QString& amplitudeText,
                               const DisplayData& data,
                               const RenderConfig& opt,
                               const InteractionState& interaction,
                               double verticalZoom) const
{
    Q_UNUSED(data);
    p.setPen(QPen(opt.borderColor, 1));
    p.setBrush(opt.panelBackgroundColor);
    p.drawRoundedRect(panelRect, 6, 6);

    p.setPen(opt.textColor);
    p.setFont(uiFont(10, QFont::Bold));
    p.drawText(panelRect.adjusted(14, 10, -170, -10), Qt::AlignTop | Qt::AlignLeft, title);

    const QRect ampRect(panelRect.right() - 150, panelRect.top() + 12, 136, 28);
    p.setPen(QPen(opt.amplitudeBoxBorder, 1));
    p.setBrush(opt.amplitudeBoxFill);
    p.drawRoundedRect(ampRect, 4, 4);
    p.setPen(opt.amplitudeBoxText);
    p.drawText(ampRect, Qt::AlignCenter, amplitudeText);

    drawGrid(p, plotRect, timeRangeMs(range), opt);

    if (!packet.processedPcm.isEmpty() && packet.sampleRateHz > 0.0) {
        const int preSamples = static_cast<int>(samplesFromMs(packet.sampleRateHz, preAMsForTimeRange(range)));
        const int visibleSamples = std::max(1, static_cast<int>(samplesFromMs(packet.sampleRateHz, timeRangeMs(range))));
        const uint64_t visibleStart = packet.aSampleIndex > static_cast<uint64_t>(preSamples)
            ? packet.aSampleIndex - static_cast<uint64_t>(preSamples)
            : 0;
        const int firstSample = visibleStart >= packet.windowStartSample
            ? static_cast<int>(std::min<uint64_t>(visibleStart - packet.windowStartSample, static_cast<uint64_t>(packet.processedPcm.size())))
            : 0;
        drawWaveform(p, plotRect, packet.processedPcm, firstSample, visibleSamples, opt, verticalZoom);
        drawMarkersForPacket(p, plotRect, packet, range, opt);

        if (interaction.mouseInside && interaction.hoverKind == HitKind::PlotUpper && plotRect.contains(interaction.mousePosition) && opt.drawMouseTooltip) {
            const double frac = double(interaction.mousePosition.x() - plotRect.left()) / double(std::max(1, plotRect.width()));
            const double ms = std::clamp(frac, 0.0, 1.0) * timeRangeMs(range);
            const int local = firstSample + int(std::lround(frac * double(std::max(1, visibleSamples - 1))));
            float val = 0.0f;
            const int processedCount = static_cast<int>(packet.processedPcm.size());
            if (local >= 0 && local < processedCount) {
                val = packet.processedPcm[local];
            }
            const QString tip = QStringLiteral("%1 ms, env %2").arg(ms, 0, 'f', 2).arg(double(val), 0, 'f', 2);
            const QRect tr(interaction.mousePosition.x() + 8, interaction.mousePosition.y() - 28, 130, 24);
            p.setPen(QPen(opt.tooltipBorderColor, 1));
            p.setBrush(opt.tooltipFillColor);
            p.drawRoundedRect(tr, 3, 3);
            p.setPen(opt.tooltipTextColor);
            p.setFont(uiFont(9));
            p.drawText(tr, Qt::AlignCenter, tip);
        }
    }
}

void Renderer::drawAverageAxisPanel(QPainter& p,
                                    const QRect& panelRect,
                                    const QRect& plotRect,
                                    const Scope2AxisData& axis,
                                    const QString& title,
                                    const DisplayData& data,
                                    const RenderConfig& opt,
                                    const InteractionState& interaction,
                                    double verticalZoom,
                                    bool upper) const
{
    Q_UNUSED(data);
    p.setPen(QPen(opt.borderColor, 1));
    p.setBrush(opt.panelBackgroundColor);
    p.drawRoundedRect(panelRect, 6, 6);

    p.setPen(opt.textColor);
    p.setFont(uiFont(10, QFont::Bold));
    p.drawText(panelRect.adjusted(14, 10, -170, -10), Qt::AlignTop | Qt::AlignLeft, title);

    const QRect ampRect(panelRect.right() - 150, panelRect.top() + 12, 136, 28);
    p.setPen(QPen(opt.amplitudeBoxBorder, 1));
    p.setBrush(opt.amplitudeBoxFill);
    p.drawRoundedRect(ampRect, 4, 4);
    p.setPen(opt.amplitudeBoxText);
    p.drawText(ampRect, Qt::AlignCenter, amplitudeString(axis.averageAmplitudeDegrees, axis.averageAmplitudeValid, QStringLiteral("Amplitude:")));

    drawGrid(p, plotRect, 20.0, opt);
    drawWaveformVector(p, plotRect, axis.averagedProcessedPcm, opt, verticalZoom);
    drawMarkersForAverage(p, plotRect, axis, axis.latestPacket.sampleRateHz, opt);

    const HitKind thisPlotKind = upper ? HitKind::PlotUpper : HitKind::PlotLower;
    if (interaction.mouseInside && interaction.hoverKind == thisPlotKind && plotRect.contains(interaction.mousePosition) && opt.drawMouseTooltip) {
        const double frac = double(interaction.mousePosition.x() - plotRect.left()) / double(std::max(1, plotRect.width()));
        const double ms = std::clamp(frac, 0.0, 1.0) * 20.0;
        const int avgCount = static_cast<int>(axis.averagedProcessedPcm.size());
        int local = int(std::lround(frac * double(std::max(1, avgCount - 1))));
        local = std::clamp(local, 0, std::max(0, avgCount - 1));
        const float val = axis.averagedProcessedPcm.isEmpty() ? 0.0f : axis.averagedProcessedPcm[local];
        const QString tip = QStringLiteral("%1 ms, env %2").arg(ms, 0, 'f', 2).arg(double(val), 0, 'f', 2);
        const QRect tr(interaction.mousePosition.x() + 8, interaction.mousePosition.y() - 28, 130, 24);
        p.setPen(QPen(opt.tooltipBorderColor, 1));
        p.setBrush(opt.tooltipFillColor);
        p.drawRoundedRect(tr, 3, 3);
        p.setPen(opt.tooltipTextColor);
        p.setFont(uiFont(9));
        p.drawText(tr, Qt::AlignCenter, tip);
    }
}

void Renderer::drawGrid(QPainter& p,
                        const QRect& plotRect,
                        double visibleMs,
                        const RenderConfig& opt) const
{
    p.fillRect(plotRect, opt.plotBackgroundColor);
    p.setClipRect(plotRect.adjusted(-80, -20, 20, 28));

    const XAxisGridSpec xGrid = gridSpecForVisibleMs(visibleMs);

    // Draw vertical X-axis grid/ticks from the requested tick spacing, but do
    // not label 0 ms.  Labeled markers start at the first major interval:
    // 2.5 ms for 20 ms views, 25 ms for 200 ms, and 50 ms for 400 ms.
    p.setFont(uiFont(9));
    const int tickTop = plotRect.bottom() + 1;
    const int minorTickBottom = plotRect.bottom() + 5;
    const int majorTickBottom = plotRect.bottom() + 8;
    const int tickCount = int(std::floor((visibleMs / xGrid.minorMs) + 0.5));
    for (int tick = 0; tick <= tickCount; ++tick) {
        const double ms = double(tick) * xGrid.minorMs;
        if (ms > visibleMs + 1.0e-6) {
            break;
        }

        const int x = plotRect.left() + int(std::lround((ms / visibleMs) * plotRect.width()));
        const bool isMajor = ms > 0.0 && isMultipleOf(ms, xGrid.majorMs);

        p.setPen(isMajor ? opt.gridMajorColor : opt.gridMinorColor);
        p.drawLine(x, plotRect.top(), x, plotRect.bottom());
        p.drawLine(x, tickTop, x, isMajor ? majorTickBottom : minorTickBottom);

        if (isMajor) {
            p.setPen(opt.textColor);
            p.drawText(QRect(x - 36, plotRect.bottom() + 9, 72, 18),
                       Qt::AlignCenter, formatMsLabel(ms));
        }
    }

    for (int i = 0; i <= 4; ++i) {
        const int y = plotRect.top() + int(std::lround(double(i) * plotRect.height() / 4.0));
        p.setPen(i == 0 || i == 4 ? opt.gridMajorColor : opt.gridMinorColor);
        p.drawLine(plotRect.left(), y, plotRect.right(), y);
    }

    // No separate axis-unit caption is drawn because every visible X-axis
    // label now includes " ms".
    p.setClipping(false);
}

int Renderer::sampleToX(const QRect& plotRect, int sample, int visibleSamples) const
{
    if (visibleSamples <= 1) {
        return plotRect.left();
    }
    const double f = double(sample) / double(visibleSamples - 1);
    return plotRect.left() + int(std::lround(std::clamp(f, 0.0, 1.0) * plotRect.width()));
}

float Renderer::visiblePeak(const QVector<float>& samples, int firstSample, int visibleSamples) const
{
    float peak = 1.0e-12f;
    if (samples.isEmpty() || visibleSamples <= 0) {
        return peak;
    }
    const int sampleCount = static_cast<int>(samples.size());
    const int start = std::clamp(firstSample, 0, sampleCount);
    const int end = std::clamp(firstSample + visibleSamples, 0, sampleCount);
    for (int i = start; i < end; ++i) {
        peak = std::max(peak, std::abs(samples[i]));
    }
    return peak;
}

float Renderer::vectorPeak(const QVector<float>& samples) const
{
    float peak = 1.0e-12f;
    for (float v : samples) {
        peak = std::max(peak, std::abs(v));
    }
    return peak;
}

int Renderer::valueToY(const QRect& plotRect, float value, float maxValue, double verticalZoom) const
{
    const double safePeak = std::max<double>(1.0e-12, maxValue);
    const double normalized = std::clamp((std::abs(double(value)) / safePeak) * std::max(0.1, verticalZoom), 0.0, 1.0);
    return plotRect.bottom() - int(std::lround(normalized * plotRect.height()));
}

void Renderer::drawWaveform(QPainter& p,
                            const QRect& plotRect,
                            const QVector<float>& samples,
                            int firstSample,
                            int visibleSamples,
                            const RenderConfig& opt,
                            double verticalZoom) const
{
    if (samples.isEmpty() || visibleSamples <= 0) {
        return;
    }

    const int sampleCount = static_cast<int>(samples.size());
    const float peak = visiblePeak(samples, firstSample, visibleSamples);
    QPolygon poly;
    poly.reserve(plotRect.width() + 2);
    poly << QPoint(plotRect.left(), plotRect.bottom());

    for (int x = plotRect.left(); x <= plotRect.right(); ++x) {
        const double f = double(x - plotRect.left()) / double(std::max(1, plotRect.width()));
        int sample = firstSample + int(std::lround(f * double(visibleSamples - 1)));
        sample = std::clamp(sample, 0, std::max(0, sampleCount - 1));
        poly << QPoint(x, valueToY(plotRect, samples[sample], peak, verticalZoom));
    }

    poly << QPoint(plotRect.right(), plotRect.bottom());
    p.setPen(opt.waveformLineColor);
    p.setBrush(opt.waveformFillColor);
    p.drawPolygon(poly);
}

void Renderer::drawWaveformVector(QPainter& p,
                                  const QRect& plotRect,
                                  const QVector<float>& samples,
                                  const RenderConfig& opt,
                                  double verticalZoom) const
{
    if (samples.isEmpty()) {
        return;
    }

    const int sampleCount = static_cast<int>(samples.size());
    const float peak = vectorPeak(samples);
    QPolygon poly;
    poly.reserve(plotRect.width() + 2);
    poly << QPoint(plotRect.left(), plotRect.bottom());

    for (int x = plotRect.left(); x <= plotRect.right(); ++x) {
        const double f = double(x - plotRect.left()) / double(std::max(1, plotRect.width()));
        int sample = int(std::lround(f * double(sampleCount - 1)));
        sample = std::clamp(sample, 0, std::max(0, sampleCount - 1));
        poly << QPoint(x, valueToY(plotRect, samples[sample], peak, verticalZoom));
    }

    poly << QPoint(plotRect.right(), plotRect.bottom());
    p.setPen(opt.waveformLineColor);
    p.setBrush(opt.waveformFillColor);
    p.drawPolygon(poly);
}

void Renderer::drawMarkersForPacket(QPainter& p,
                                    const QRect& plotRect,
                                    const BeatPacket& packet,
                                    TimeRange range,
                                    const RenderConfig& opt) const
{
    if (packet.sampleRateHz <= 0.0 || packet.processedPcm.isEmpty()) {
        return;
    }

    const int preSamples = static_cast<int>(samplesFromMs(packet.sampleRateHz, preAMsForTimeRange(range)));
    const int visibleSamples = std::max(1, static_cast<int>(samplesFromMs(packet.sampleRateHz, timeRangeMs(range))));
    const uint64_t visibleStart = packet.aSampleIndex > static_cast<uint64_t>(preSamples)
        ? packet.aSampleIndex - static_cast<uint64_t>(preSamples)
        : 0;

    auto markerLocal = [&](uint64_t absoluteSample) -> int {
        if (absoluteSample < visibleStart) {
            return -1;
        }
        const uint64_t local = absoluteSample - visibleStart;
        if (local >= static_cast<uint64_t>(visibleSamples)) {
            return -1;
        }
        return static_cast<int>(local);
    };

    const int aLocal = markerLocal(packet.aSampleIndex);
    const int cLocal = markerLocal(packet.cSampleIndex);

    auto drawMarker = [&](int local, QColor color, const QString& label) {
        if (local < 0) {
            return;
        }
        const int x = sampleToX(plotRect, local, visibleSamples);
        p.setPen(QPen(color, 2));
        p.drawLine(x, plotRect.top() - 6, x, plotRect.bottom());
        p.fillRect(QRect(x - 10, plotRect.top() - 16, 20, 20), color);
        p.setPen(opt.markerLabelTextColor);
        p.setFont(uiFont(10, QFont::Bold));
        p.drawText(QRect(x - 10, plotRect.top() - 16, 20, 20), Qt::AlignCenter, label);
    };

    drawMarker(aLocal, opt.aMarkerColor, QStringLiteral("A"));
    drawMarker(cLocal, opt.cMarkerColor, QStringLiteral("C"));

    if (opt.drawACBracket && aLocal >= 0 && cLocal >= 0 && cLocal > aLocal) {
        const int ax = sampleToX(plotRect, aLocal, visibleSamples);
        const int cx = sampleToX(plotRect, cLocal, visibleSamples);
        const int y = plotRect.top() + 32;
        p.setPen(QPen(opt.acBracketColor, 2));
        p.drawLine(ax, y, cx, y);
        p.drawLine(ax, y, ax + 8, y - 5);
        p.drawLine(ax, y, ax + 8, y + 5);
        p.drawLine(cx, y, cx - 8, y - 5);
        p.drawLine(cx, y, cx - 8, y + 5);
        p.setFont(uiFont(9, QFont::Bold));
        p.drawText(QRect((ax + cx) / 2 - 60, y - 22, 120, 18), Qt::AlignCenter, t1String(packet.t1Seconds));
    }
}

void Renderer::drawMarkersForAverage(QPainter& p,
                                     const QRect& plotRect,
                                     const Scope2AxisData& axis,
                                     double sampleRateHz,
                                     const RenderConfig& opt) const
{
    Q_UNUSED(sampleRateHz);
    const int visibleSamples = std::max(1, static_cast<int>(axis.averagedProcessedPcm.size()));

    auto drawMarker = [&](int local, QColor color, const QString& label) {
        if (local < 0 || local >= visibleSamples) {
            return;
        }
        const int x = sampleToX(plotRect, local, visibleSamples);
        p.setPen(QPen(color, 2));
        p.drawLine(x, plotRect.top() - 6, x, plotRect.bottom());
        p.fillRect(QRect(x - 10, plotRect.top() - 16, 20, 20), color);
        p.setPen(opt.markerLabelTextColor);
        p.setFont(uiFont(10, QFont::Bold));
        p.drawText(QRect(x - 10, plotRect.top() - 16, 20, 20), Qt::AlignCenter, label);
    };

    drawMarker(axis.averagedALocalIndex, opt.aMarkerColor, QStringLiteral("A"));
    drawMarker(axis.averagedCLocalIndex, opt.cMarkerColor, QStringLiteral("C"));

    if (opt.drawACBracket && axis.averagedALocalIndex >= 0 && axis.averagedCLocalIndex > axis.averagedALocalIndex && axis.averageT1Seconds > 0.0) {
        const int ax = sampleToX(plotRect, axis.averagedALocalIndex, visibleSamples);
        const int cx = sampleToX(plotRect, axis.averagedCLocalIndex, visibleSamples);
        const int y = plotRect.top() + 32;
        p.setPen(QPen(opt.acBracketColor, 2));
        p.drawLine(ax, y, cx, y);

        // Draw matching inward-facing arrowheads at both A and C.  Scope 2
        // previously omitted the A-side arrowhead, which made the duration
        // marker look like a single-ended leader rather than an A-to-C span.
        p.drawLine(ax, y, ax + 8, y - 5);
        p.drawLine(ax, y, ax + 8, y + 5);
        p.drawLine(cx, y, cx - 8, y - 5);
        p.drawLine(cx, y, cx - 8, y + 5);

        // Keep the duration label above the gold bracket on both Scope 2 axes
        // so it is not obscured by the filled waveform below the line.
        p.setFont(uiFont(9, QFont::Bold));
        p.drawText(QRect((ax + cx) / 2 - 60, y - 22, 120, 18),
                   Qt::AlignCenter,
                   t1String(axis.averageT1Seconds));
    }
}

void Renderer::drawStrips(QPainter& p,
                          const LayoutRects& layout,
                          const QVector<BeatPacket>& strips,
                          int selectedIndex,
                          const RenderConfig& opt,
                          const InteractionState& interaction) const
{
    p.setPen(QPen(opt.borderColor, 1));
    p.setBrush(opt.panelBackgroundColor);
    p.drawRoundedRect(layout.stripsPanel, 6, 6);

    p.setPen(opt.textColor);
    p.setFont(uiFont(10, QFont::Bold));
    p.drawText(layout.stripsPanel.adjusted(12, 8, -12, -8),
               Qt::AlignTop | Qt::AlignLeft,
               QStringLiteral("Last eight events — selectable strips"));

    const int count = std::min(8, static_cast<int>(layout.stripRects.size()));
    for (int i = 0; i < count; ++i) {
        const QRect r = layout.stripRects[i];
        const bool available = i < static_cast<int>(strips.size());
        const bool selected = available && i == selectedIndex;
        const bool hover = available && interaction.hoverKind == HitKind::Strip &&
                           interaction.hoverStripIndex == i;

        p.setPen(QPen(selected ? opt.stripSelectedBorderColor
                              : (hover ? opt.stripHoverBorderColor : opt.stripBorderColor),
                      selected || hover ? 2 : 1));
        p.setBrush(opt.stripBackgroundColor);
        p.drawRoundedRect(r, 4, 4);

        p.setPen(selected ? opt.stripSelectedTextColor : opt.stripTextColor);
        p.setFont(uiFont(9, selected ? QFont::Bold : QFont::Normal));
        p.drawText(r.adjusted(7, 7, -7, -7),
                   Qt::AlignTop | Qt::AlignLeft,
                   QString::number(i + 1));
        if (selected) {
            p.drawText(r.adjusted(7, 7, -8, -7),
                       Qt::AlignTop | Qt::AlignRight,
                       QStringLiteral("SEL"));
        }

        if (!available) {
            continue;
        }

        const BeatPacket& packet = strips[i];
        const QRect pr = r.adjusted(8, 26, -8, -10);
        const int preSamples = static_cast<int>(samplesFromMs(packet.sampleRateHz,
                                                               preAMsForTimeRange(TimeRange::Ms20)));
        const int visibleSamples = std::max(1,
            static_cast<int>(samplesFromMs(packet.sampleRateHz,
                                           timeRangeMs(TimeRange::Ms20))));
        const uint64_t visibleStart = packet.aSampleIndex > static_cast<uint64_t>(preSamples)
            ? packet.aSampleIndex - static_cast<uint64_t>(preSamples)
            : 0;
        const int firstSample = visibleStart >= packet.windowStartSample
            ? static_cast<int>(std::min<uint64_t>(visibleStart - packet.windowStartSample,
                                                   static_cast<uint64_t>(packet.processedPcm.size())))
            : 0;
        drawWaveform(p, pr, packet.processedPcm, firstSample, visibleSamples, opt, 1.0);
    }
}

void Renderer::drawScope2Strips(QPainter& p,
                                const LayoutRects& layout,
                                const DisplayData& data,
                                int selectedIndex,
                                const RenderConfig& opt,
                                const InteractionState& interaction) const
{
    p.setPen(QPen(opt.borderColor, 1));
    p.setBrush(opt.panelBackgroundColor);
    p.drawRoundedRect(layout.stripsPanel, 6, 6);

    p.setPen(opt.textColor);
    p.setFont(uiFont(10, QFont::Bold));
    p.drawText(layout.stripsPanel.adjusted(12, 8, -12, -8),
               Qt::AlignTop | Qt::AlignLeft,
               data.scope2AveragingEnabled
                   ? QStringLiteral("Averaging history — Raw, 5, 10, 15, 25 or 30 intervals")
                   : QStringLiteral("Raw Tic/Toc history — last eight complete sequences"));

    const int count = std::min(8, static_cast<int>(layout.stripRects.size()));
    for (int i = 0; i < count; ++i) {
        const QRect r = layout.stripRects[i];

        const Scope2AxisData* ticAxis = nullptr;
        const Scope2AxisData* tocAxis = nullptr;
        QString modeLabel;
        bool available = false;

        if (data.scope2AveragingEnabled) {
            if (i < static_cast<int>(data.scope2AveragePresets.size())) {
                const Scope2AveragePresetData& preset = data.scope2AveragePresets[i];
                available = preset.enabled;
                if (available) {
                    ticAxis = &preset.ticAxis;
                    tocAxis = &preset.tocAxis;
                    modeLabel = preset.targetCount == 0
                        ? QStringLiteral("RAW")
                        : QString::number(preset.targetCount);
                }
            }
        } else if (i < static_cast<int>(data.scope2RawSequences.size())) {
            const Scope2SequenceData& sequence = data.scope2RawSequences[i];
            available = sequence.isComplete();
            if (available) {
                ticAxis = &sequence.ticAxis;
                tocAxis = &sequence.tocAxis;
                modeLabel = QStringLiteral("RAW");
            }
        }

        const bool selected = available && i == selectedIndex;
        const bool hover = available && interaction.hoverKind == HitKind::Strip &&
                           interaction.hoverStripIndex == i;

        p.setPen(QPen(selected ? opt.stripSelectedBorderColor
                              : (hover ? opt.stripHoverBorderColor : opt.stripBorderColor),
                      selected || hover ? 2 : 1));
        p.setBrush(opt.stripBackgroundColor);
        p.drawRoundedRect(r, 4, 4);

        p.setFont(uiFont(9, selected ? QFont::Bold : QFont::Normal));
        p.setPen(available
                     ? (selected ? opt.stripSelectedTextColor : opt.stripTextColor)
                     : opt.disabledTextColor);
        p.drawText(r.adjusted(7, 7, -7, -7),
                   Qt::AlignTop | Qt::AlignLeft,
                   QString::number(i + 1));

        if (available) {
            // Keep the actual history depth visible even on the selected strip;
            // the magenta border already communicates selection.
            p.drawText(r.adjusted(7, 7, -7, -7),
                       Qt::AlignTop | Qt::AlignRight,
                       modeLabel);
        }

        if (!available || !ticAxis || !tocAxis) {
            continue;
        }

        const QRect waveformRect = r.adjusted(8, 27, -8, -8);
        const int halfHeight = std::max(4, (waveformRect.height() - 3) / 2);
        const QRect ticRect(waveformRect.left(), waveformRect.top(),
                            waveformRect.width(), halfHeight);
        const QRect tocRect(waveformRect.left(), ticRect.bottom() + 4,
                            waveformRect.width(), halfHeight);

        drawWaveformVector(p, ticRect, ticAxis->averagedProcessedPcm, opt, 1.0);
        drawWaveformVector(p, tocRect, tocAxis->averagedProcessedPcm, opt, 1.0);

        p.setPen(QPen(opt.axisLineColor, 1));
        p.drawLine(waveformRect.left(), ticRect.bottom() + 2,
                   waveformRect.right(), ticRect.bottom() + 2);
    }
}

} // namespace AdvancedEventScope
