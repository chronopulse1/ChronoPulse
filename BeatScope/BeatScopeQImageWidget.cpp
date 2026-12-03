#include "BeatScopeQImageWidget.h"

#include <QPainter>
#include <QPaintEvent>
#include <QResizeEvent>
#include <QFontMetrics>
#include <algorithm>
#include <cmath>

namespace {
constexpr float kMinimumDisplayPeak = 1.0e-12f;

struct DegreeMarkForPaint {
    int x = 0;
    int label = 0;
};

struct TimeGridSpacing {
    double minorMs = 1.0;
    double majorMs = 5.0;
    double labelMs = 5.0;
};

static TimeGridSpacing chooseTimeGridSpacing(double spanMs) {
    /*
        Adaptive grid spacing is required for very low BPH watches.

        At 3600 BPH one beat is about 1000 ms. A fixed 1 ms / 5 ms grid
        produces hundreds of vertical lines and labels, which makes the full
        period panel look wrong even though the sample-to-time conversion is
        correct.

        These values keep the zoom panels detailed while keeping the full-period
        view readable from 3600 BPH through high-beat watches.
    */
    if (spanMs <= 50.0) {
        return {1.0, 5.0, 5.0};
    }
    if (spanMs <= 120.0) {
        return {2.0, 10.0, 10.0};
    }
    if (spanMs <= 300.0) {
        return {5.0, 25.0, 25.0};
    }
    if (spanMs <= 750.0) {
        return {10.0, 50.0, 50.0};
    }
    if (spanMs <= 1500.0) {
        return {25.0, 100.0, 100.0};
    }
    if (spanMs <= 3000.0) {
        return {50.0, 250.0, 250.0};
    }
    if (spanMs <= 6000.0) {
        return {100.0, 500.0, 500.0};
    }
    return {250.0, 1000.0, 1000.0};
}

static bool isNearlyMultiple(double value, double step) {
    if (step <= 0.0) {
        return false;
    }
    const double nearest = std::round(value / step) * step;
    return std::abs(value - nearest) <= 1.0e-6 * std::max(1.0, step);
}

static QString formatGridLabel(double valueMs) {
    QString number;
    if (std::abs(valueMs - std::round(valueMs)) < 1.0e-6) {
        number = QString::number(int(std::lround(valueMs)));
    } else {
        number = QString::number(valueMs, 'f', 1);
    }
    return number + QStringLiteral(" ms");
}

float peakValue(const QVector<float>& samples) {
    float peak = kMinimumDisplayPeak;
    for (float v : samples) {
        peak = std::max(peak, std::abs(v));
    }
    return peak;
}
}

BeatScopeQImageWidget::BeatScopeQImageWidget(QWidget* parent)
    : QWidget(parent) {
    setMinimumSize(700, 500);
    setAutoFillBackground(false);
}

void BeatScopeQImageWidget::reset() {
    m_data = BeatScopeDisplayData{};
    m_statusText.clear();
    m_sharedDisplayPeak = 1.0f;
    if (!m_image.isNull()) {
        m_image.fill(m_renderOptions.outerBackgroundColor);
    }
    update();
}

void BeatScopeQImageWidget::setDisplayData(const BeatScopeDisplayData& data) {
    m_data = data;
    rebuildImage();
    update();
}

void BeatScopeQImageWidget::setStatusMessage(const QString& text) {
    m_statusText = text;
    rebuildImage();
    update();
}

void BeatScopeQImageWidget::setRenderOptions(const BeatScopeRenderOptions& options) {
    m_renderOptions = options;
    rebuildImage();
    update();
}

void BeatScopeQImageWidget::paintEvent(QPaintEvent*) {
    ensureImage();
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.drawImage(rect(), m_image);
}

void BeatScopeQImageWidget::resizeEvent(QResizeEvent*) {
    rebuildImage();
}

void BeatScopeQImageWidget::ensureImage() {
    const QSize s = size().expandedTo(QSize(1, 1));
    if (m_image.size() == s && m_image.format() == QImage::Format_ARGB32_Premultiplied) {
        return;
    }
    m_image = QImage(s, QImage::Format_ARGB32_Premultiplied);
    m_image.fill(m_renderOptions.outerBackgroundColor);
}

void BeatScopeQImageWidget::rebuildImage() {
    ensureImage();
    m_image.fill(m_renderOptions.outerBackgroundColor);
    m_sharedDisplayPeak = computeSharedPeak();

    QPainter p(&m_image);
    p.setRenderHint(QPainter::Antialiasing, false);

    const int margin = 10;
    const int gap = 10;

    /*
        v3.15: no bottom footer/status strip.

        Earlier versions reserved 24 pixels at the bottom and drew:
            Fs, BPH, Lift, scale mode, status text

        That footer was visually noisy in the TimeGrapher UI and could be
        mistaken for graph annotation. The full widget height is now used by
        the three panels only. Per-panel time labels include an explicit " ms" suffix.
    */
    const int avail = m_image.height() - 2 * margin - 2 * gap;
    const int ph = std::max(40, avail / 3);

    const QRect tick(margin, margin, m_image.width() - 2 * margin, ph);
    const QRect tock(margin, tick.bottom() + gap + 1, m_image.width() - 2 * margin, ph);
    const QRect period(margin, tock.bottom() + gap + 1, m_image.width() - 2 * margin, ph);

    drawPanel(p,
              tick,
              m_data.tickZoom,
              m_data.tickZoom.cMarkerIndex >= 0 && (!m_data.degreeScalePulseSamples.isEmpty() || !m_data.degreeScaleSampleOffsets.isEmpty()),
              QStringLiteral("Tic zoom"));

    drawPanel(p,
              tock,
              m_data.tockZoom,
              m_data.tockZoom.cMarkerIndex >= 0 && (!m_data.degreeScalePulseSamples.isEmpty() || !m_data.degreeScaleSampleOffsets.isEmpty()),
              QStringLiteral("Toc zoom"));

    drawPeriodPanel(p, period, m_data.fullPeriod, QStringLiteral("Full period"));
    /* v3.15: bottom Fs/BPH/Lift footer intentionally removed. */
}

void BeatScopeQImageWidget::drawGrid(QPainter& p,
                                     const QRect& r,
                                     int zero,
                                     int total,
                                     bool degree,
                                     int degreeAnchorIndex) {
    if (total <= 1) {
        return;
    }

    p.fillRect(r, m_renderOptions.panelBackgroundColor);
    p.setClipRect(r);

    const double leftMs = xToMs(r.left(), r, zero, m_data.sampleRateHz, total);
    const double rightMs = xToMs(r.right(), r, zero, m_data.sampleRateHz, total);
    const double minMs = std::min(leftMs, rightMs);
    const double maxMs = std::max(leftMs, rightMs);
    const double spanMs = std::max(0.0, maxMs - minMs);
    const TimeGridSpacing grid = chooseTimeGridSpacing(spanMs);

    int lastTimeLabelRight = r.left() - 1000;

    /*
        Draw time grid by actual millisecond values, not by scanning pixels.

        The grid spacing is adaptive. Zoom panels still get 1 ms / 5 ms detail,
        but a 3600 BPH full-period panel gets a coarse readable grid instead
        of hundreds of overlapping 1 ms lines.

        Red is intentionally not used here because red means C marker.
    */
    const double firstMinor = std::ceil(minMs / grid.minorMs) * grid.minorMs;
    for (double ms = firstMinor; ms <= maxMs + 1.0e-9; ms += grid.minorMs) {
        const int x = msToX(r, ms, zero, total);
        if (x < r.left() || x > r.right()) {
            continue;
        }

        const bool major = isNearlyMultiple(ms, grid.majorMs);
        p.setPen(major ? m_renderOptions.majorGridColor : m_renderOptions.minorGridColor);
        p.drawLine(x, r.top(), x, r.bottom());

        if (m_renderOptions.drawTimeLabels && isNearlyMultiple(ms, grid.labelMs)) {
            /*
                Draw every visible time label as an explicit value with units,
                for example "-25 ms" or "100 ms". There is no separate
                "Time (ms)" label anymore.

                Edge labels are clamped inside the panel before drawing so the
                first left label and last right label are not clipped by the
                panel clip rectangle.
            */
            QFont labelFont(QStringLiteral("Sans Serif"), 8);
            p.setFont(labelFont);
            const QFontMetrics fm(labelFont);
            const QString label = formatGridLabel(ms);

            const int margin = 4;
            const int labelWidth = fm.horizontalAdvance(label) + 10;
            const int labelHeight = fm.height() + 2;
            int labelLeft = x - labelWidth / 2;
            labelLeft = std::clamp(labelLeft,
                                   r.left() + margin,
                                   r.right() - margin - labelWidth + 1);

            QRect candidateLabelRect(labelLeft,
                                     r.bottom() - margin - labelHeight,
                                     labelWidth,
                                     labelHeight);

            if (candidateLabelRect.left() > lastTimeLabelRight + 4) {
                p.setPen(m_renderOptions.zeroLineColor);
                p.drawText(candidateLabelRect, Qt::AlignCenter, label);
                lastTimeLabelRight = candidateLabelRect.right();
            }
        }
    }

    p.setPen(m_renderOptions.zeroLineColor);
    p.drawLine(r.left(), r.center().y(), r.right(), r.center().y());

    if (degree && (!m_data.degreeScalePulseSamples.isEmpty() || !m_data.degreeScaleSampleOffsets.isEmpty())) {
        p.setFont(QFont(QStringLiteral("Sans Serif"), 8, QFont::Bold));
        const QVector<int>& pulseSamples = !m_data.degreeScalePulseSamples.isEmpty()
            ? m_data.degreeScalePulseSamples
            : m_data.degreeScaleSampleOffsets;

        /*
            BeatScope v3.8 amplitude-lookup semantics:

            The orange degree marks answer this question:

                "If C occurred at this x-position, what balance amplitude
                 would that A-to-C pulse duration represent?"

            Therefore the lookup marks are always placed relative to A:

                x = A marker + pulseDurationForDegree

            They are not waveform peak markers, and they are not placed relative
            to C. This keeps the visual rule consistent even when the panel's
            time zero is C-aligned.
        */
        const int anchor = (degreeAnchorIndex >= 0) ? degreeAnchorIndex : zero;

        QVector<DegreeMarkForPaint> marks;
        marks.reserve(pulseSamples.size());

        for (int i = 0; i < pulseSamples.size(); ++i) {
            const int pulse = pulseSamples[i];
            const int sampleIndex = anchor + pulse;

            if (sampleIndex < 0 || sampleIndex >= total) {
                continue;
            }

            const int x = sampleToX(r, sampleIndex, total);
            if (x < r.left() || x > r.right()) {
                continue;
            }

            DegreeMarkForPaint mark;
            mark.x = x;
            mark.label = m_data.degreeScaleLabels.value(i);
            marks.push_back(mark);
        }

        /*
            Degree values are not guaranteed to be generated left-to-right.
            Higher amplitudes can map to smaller pulse durations, so a naive
            "last label right edge" pass may draw only the far-right label.
            Sort by x first, then stagger labels onto two short rows so all
            normal labels, e.g. 150/200/250/300, remain visible.
        */
        std::sort(marks.begin(), marks.end(), [](const DegreeMarkForPaint& a,
                                                 const DegreeMarkForPaint& b) {
            return a.x < b.x;
        });

        int lastDegreeLabelRightRow0 = r.left() - 1000;
        int lastDegreeLabelRightRow1 = r.left() - 1000;

        for (const DegreeMarkForPaint& mark : marks) {
            const int x = mark.x;

            p.setPen(m_renderOptions.degreeScaleColor);
            p.drawLine(x, r.top(), x, r.top() + r.height() / 4);

            const int labelWidth = 40;
            const int labelLeft = x - labelWidth / 2;
            const int labelRight = x + labelWidth / 2;

            int row = 0;
            if (labelLeft <= lastDegreeLabelRightRow0 + 2) {
                row = 1;
            }

            int& rowRight = (row == 0) ? lastDegreeLabelRightRow0 : lastDegreeLabelRightRow1;
            if (labelLeft <= rowRight + 2) {
                /*
                    Still too tight even after staggering. Draw the label anyway,
                    clamped inside the panel, because missing degree labels are
                    more misleading than slightly crowded labels.
                */
            }

            const int clampedLeft = std::clamp(labelLeft, r.left(), r.right() - labelWidth + 1);
            const int labelTop = r.top() + 12 + row * 13;

            p.setPen(m_renderOptions.degreeTextColor);
            p.drawText(clampedLeft,
                       labelTop,
                       labelWidth,
                       13,
                       Qt::AlignCenter,
                       QString::number(mark.label) + QStringLiteral("°"));
            rowRight = std::max(rowRight, clampedLeft + labelWidth);
        }

        /* Degree labels identify the optional amplitude lookup scale. */
    }


    /*
        v3.17: The separate "Time (ms)" units label was removed. Each numeric
        x-axis label now includes its own " ms" suffix, which is clearer and
        avoids collisions at the lower-right corner.
    */

    p.setClipping(false);
}

void BeatScopeQImageWidget::drawWaveform(QPainter& p,
                                         const QRect& r,
                                         const QVector<float>& s,
                                         QColor fill,
                                         float displayPeak) {
    if (s.size() < 2 || r.width() <= 1) {
        return;
    }

    if (displayPeak <= kMinimumDisplayPeak) {
        return;
    }

    p.setPen(QPen(fill, 1));

    const int columnCount = std::max(1, r.width());
    for (int col = 0; col < columnCount; ++col) {
        const int s0 = (col * s.size()) / columnCount;
        int s1 = ((col + 1) * s.size()) / columnCount;
        if (s1 <= s0) {
            s1 = s0 + 1;
        }
        if (s1 > s.size()) {
            s1 = s.size();
        }

        float maxValue = 0.0f;
        for (int i = s0; i < s1; ++i) {
            maxValue = std::max(maxValue, std::abs(s[i]));
        }

        const int x = r.left() + col;
        const int hh = valueToHalfHeight(r, maxValue, displayPeak);
        const int yTop = r.center().y() - hh;
        const int yBottom = r.center().y() + hh;
        p.drawLine(x, yTop, x, yBottom);
    }
}

void BeatScopeQImageWidget::drawPanel(QPainter& p,
                                      const QRect& r,
                                      const BeatScopePanelData& panel,
                                      bool degree,
                                      const QString& title) {
    if (panel.samples.isEmpty()) {
        p.fillRect(r, m_renderOptions.panelBackgroundColor);
        p.setPen(m_renderOptions.zeroLineColor);
        p.drawText(r, Qt::AlignCenter, title + QStringLiteral(" (no data)"));
        return;
    }

    const int zero = (m_data.alignmentMode == BeatScopeAlignmentMode::AlignAtC)
        ? (panel.cMarkerIndex >= 0 ? panel.cMarkerIndex : m_data.zoomReferenceIndex)
        : (panel.aMarkerIndex >= 0 ? panel.aMarkerIndex : m_data.zoomReferenceIndex);
    drawGrid(p, r, zero, panel.samples.size(), degree, panel.aMarkerIndex);

    p.setClipRect(r);

    const float displayPeak = displayPeakForPanel(panel.samples);
    drawWaveform(p, r, panel.samples, m_renderOptions.waveformColor, displayPeak);

    if (panel.aMarkerIndex >= 0) {
        p.setPen(QPen(m_renderOptions.aMarkerColor, 2));
        const int x = sampleToX(r, panel.aMarkerIndex, panel.samples.size());
        p.drawLine(x, r.top(), x, r.bottom());
    }
    if (panel.cMarkerIndex >= 0) {
        p.setPen(QPen(m_renderOptions.cMarkerColor, 2));
        const int x = sampleToX(r, panel.cMarkerIndex, panel.samples.size());
        p.drawLine(x, r.top(), x, r.bottom());
    }

    if (panel.amplitudeDegreesValid && std::isfinite(panel.amplitudeDegrees)) {
        QFont amplitudeFont(QStringLiteral("Sans Serif"), 12, QFont::Bold);
        p.setFont(amplitudeFont);

        const QString amplitudeText = QStringLiteral("Amplitude: %1°")
            .arg(panel.amplitudeDegrees, 0, 'f', 0);

        p.setPen(m_renderOptions.cMarkerColor);
        p.drawText(r.adjusted(6, 4, -6, -6),
                   Qt::AlignLeft | Qt::AlignTop,
                   amplitudeText);
    }

    if (m_renderOptions.drawPanelLegend) {
        p.setPen(m_renderOptions.zeroLineColor);
        p.setFont(QFont(QStringLiteral("Sans Serif"), 9, QFont::Bold));
        QString legend = title + QStringLiteral("  A=blue  C=red");
        if (degree) {
            legend += QStringLiteral("  orange=amplitude lookup");
        }
        p.drawText(r.adjusted(6, 4, -6, -18),
                   Qt::AlignLeft | Qt::AlignBottom,
                   legend);
    }
    p.setClipping(false);
}

void BeatScopeQImageWidget::drawPeriodPanel(QPainter& p,
                                            const QRect& r,
                                            const BeatScopePeriodData& panel,
                                            const QString& title) {
    if (panel.samples.isEmpty()) {
        p.fillRect(r, m_renderOptions.panelBackgroundColor);
        p.setPen(m_renderOptions.zeroLineColor);
        p.drawText(r, Qt::AlignCenter, title + QStringLiteral(" (no data)"));
        return;
    }

    const int zero = panel.leftCMarkerIndex >= 0 ? panel.leftCMarkerIndex : m_data.periodReferenceIndex;
    drawGrid(p, r, zero, panel.samples.size(), false);

    p.setClipRect(r);

    p.setPen(Qt::NoPen);
    p.setBrush(m_renderOptions.packetWindowColor);
    auto shade = [&](int a, int b) {
        if (a >= 0 && b > a) {
            const int x0 = sampleToX(r, a, panel.samples.size());
            const int x1 = sampleToX(r, b, panel.samples.size());
            p.drawRect(QRect(QPoint(x0, r.top()), QPoint(x1, r.bottom())));
        }
    };
    shade(panel.leftPacketStartIndex, panel.leftPacketEndIndex);
    shade(panel.rightPacketStartIndex, panel.rightPacketEndIndex);

    const float displayPeak = displayPeakForPanel(panel.samples);
    drawWaveform(p, r, panel.samples, m_renderOptions.waveformColor, displayPeak);

    auto mark = [&](int idx, QColor c) {
        if (idx < 0) {
            return;
        }
        p.setPen(QPen(c, 2));
        const int x = sampleToX(r, idx, panel.samples.size());
        p.drawLine(x, r.top(), x, r.bottom());
    };

    mark(panel.leftAMarkerIndex, m_renderOptions.aMarkerColor);
    mark(panel.leftCMarkerIndex, m_renderOptions.cMarkerColor);
    mark(panel.rightAMarkerIndex, m_renderOptions.aMarkerColor);
    mark(panel.rightCMarkerIndex, m_renderOptions.cMarkerColor);

    if (m_renderOptions.drawPanelLegend) {
        p.setPen(m_renderOptions.zeroLineColor);
        p.setFont(QFont(QStringLiteral("Sans Serif"), 9, QFont::Bold));
        p.drawText(r.adjusted(6, 4, -6, -18),
                   Qt::AlignLeft | Qt::AlignBottom,
                   title + QStringLiteral("  shaded=A-to-C windows  A=blue C=red"));
    }
    p.setClipping(false);
}

int BeatScopeQImageWidget::sampleToX(const QRect& r, int idx, int count) const {
    if (count <= 1) {
        return r.left();
    }
    return int(std::lround(r.left() + double(idx) * double(r.width() - 1) / double(count - 1)));
}

int BeatScopeQImageWidget::msToX(const QRect& r, double ms, int zero, int count) const {
    if (count <= 1 || m_data.sampleRateHz <= 0.0) {
        return r.left();
    }

    const double sample = double(zero) + ms * double(m_data.sampleRateHz) / 1000.0;
    return sampleToX(r, int(std::lround(sample)), count);
}

double BeatScopeQImageWidget::xToMs(int x, const QRect& r, int zero, double sr, int count) const {
    if (count <= 1 || r.width() <= 1 || sr == 0) {
        return 0.0;
    }
    const double t = double(x - r.left()) / double(r.width() - 1);
    const double sample = t * double(count - 1);
    return (sample - double(zero)) * 1000.0 / double(sr);
}

int BeatScopeQImageWidget::valueToHalfHeight(const QRect& r, float v, float peak) const {
    if (peak <= kMinimumDisplayPeak) {
        return 0;
    }
    const double n = std::clamp(double(v) / double(peak), 0.0, 1.0);
    return int(std::lround(n * 0.42 * double(r.height())));
}

float BeatScopeQImageWidget::peakForPanel(const QVector<float>& samples) const {
    return peakValue(samples);
}

float BeatScopeQImageWidget::computeSharedPeak() const {
    float peak = kMinimumDisplayPeak;
    peak = std::max(peak, peakValue(m_data.tickZoom.samples));
    peak = std::max(peak, peakValue(m_data.tockZoom.samples));
    peak = std::max(peak, peakValue(m_data.fullPeriod.samples));
    return peak;
}

float BeatScopeQImageWidget::displayPeakForPanel(const QVector<float>& samples) const {
    switch (m_renderOptions.amplitudeScaleMode) {
        case BeatScopeAmplitudeScaleMode::PerPanelAutoScale:
            return peakForPanel(samples);
        case BeatScopeAmplitudeScaleMode::SharedAutoScale:
            return std::max(kMinimumDisplayPeak, m_sharedDisplayPeak);
        case BeatScopeAmplitudeScaleMode::FixedFullScale:
            return std::max(kMinimumDisplayPeak, m_renderOptions.fixedFullScale);
    }
    return std::max(kMinimumDisplayPeak, m_sharedDisplayPeak);
}
