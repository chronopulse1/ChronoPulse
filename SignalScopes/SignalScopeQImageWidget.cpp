#include "SignalScopeQImageWidget.h"

#include <QFontMetrics>
#include <QPainter>
#include <QPaintEvent>
#include <QResizeEvent>

#include <algorithm>
#include <cmath>

namespace signalscope {

SignalScopeQImageWidget::SignalScopeQImageWidget(QWidget *parent)
    : QWidget(parent) {
    setMinimumSize(320, 160);
    setAutoFillBackground(false);
}

void SignalScopeQImageWidget::setOptions(const ImageDisplayOptions &options) {
    m_options = options;
    clearImage();
}

void SignalScopeQImageWidget::setAmplitudeFullScale(double amplitudeFullScale) {
    if (amplitudeFullScale <= 0.0) {
        amplitudeFullScale = 1.0e-6;
    }
    m_options.amplitudeFullScale = amplitudeFullScale;
    update();
}

void SignalScopeQImageWidget::setBeatPeriodSeconds(double beatPeriodSeconds) {
    m_beatPeriodSeconds = std::max(0.0, beatPeriodSeconds);
    update();
}

void SignalScopeQImageWidget::setRoutes(QVector<DisplayRoute> routes) {
    std::sort(routes.begin(), routes.end(),
              [](const DisplayRoute &a, const DisplayRoute &b) {
                  return a.zOrder < b.zOrder;
              });

    m_routes = std::move(routes);
    m_previousUpperY.clear();
    m_previousLowerY.clear();
    m_havePacketScaleOverride = false;
    m_packetMsPerColumnOverride = 0.0;
}

void SignalScopeQImageWidget::clearImage() {
    ensureImage();
    m_image.fill(m_options.backgroundColor);
    m_pending.clear();
    m_havePending = false;
    m_triggeredX = 0;
    m_triggerAnchorX = 0;
    m_haveLastTriggerSampleIndex = false;
    m_haveAtoCSamples = false;
    m_havePendingAEventSampleIndex = false;
    m_previousUpperY.clear();
    m_previousLowerY.clear();
    m_havePacketScaleOverride = false;
    m_packetMsPerColumnOverride = 0.0;
    m_packetFirstSampleIndex = 0;
    m_packetSampleCount = 0;
    m_havePacketGeometry = false;
    m_packetAEvents.clear();
    update();
}

void SignalScopeQImageWidget::appendBlock(const FilteredBlockView &block) {
    if (!block.samples || block.sampleCount <= 0) {
        return;
    }

    m_sampleRateHz = std::max(1.0, block.sampleRateHz);
    m_havePacketScaleOverride = false;
    m_packetMsPerColumnOverride = 0.0;
    m_packetFirstSampleIndex = 0;
    m_packetSampleCount = 0;
    m_havePacketGeometry = false;
    m_packetAEvents.clear();

    ensureImage();

    if (!m_havePending) {
        m_pendingFirstSampleIndex = block.firstSampleIndex;
        m_havePending = true;
    } else {
        const std::uint64_t expected =
            m_pendingFirstSampleIndex + static_cast<std::uint64_t>(m_pending.size());

        if (block.firstSampleIndex != expected) {
            /*
                Discontinuous stream. Reset pending partial column so old and
                new sample clocks are not mixed.
            */
            m_pending.clear();
            m_pendingFirstSampleIndex = block.firstSampleIndex;
        }
    }

    const qsizetype oldSize = m_pending.size();
    m_pending.resize(oldSize + block.sampleCount);

    for (qsizetype i = 0; i < block.sampleCount; ++i) {
        m_pending[oldSize + i] = block.samples[i];
    }

    const int samplesPerColumn = std::max(1, m_options.samplesPerColumn);

    updateACEstimate(block.events, block.eventCount);

    QPainter painter(&m_image);
    painter.setRenderHint(QPainter::Antialiasing, false);

    while (m_pending.size() >= samplesPerColumn) {
        const std::uint64_t s0 = m_pendingFirstSampleIndex;
        const std::uint64_t s1 = s0 + static_cast<std::uint64_t>(samplesPerColumn);

        drawOneColumn(painter,
                      s0,
                      m_pending.constData(),
                      samplesPerColumn,
                      block.events,
                      block.eventCount);

        m_pending.erase(m_pending.begin(), m_pending.begin() + samplesPerColumn);
        m_pendingFirstSampleIndex = s1;
    }

    update();
}

void SignalScopeQImageWidget::renderPacket(const FilteredBlockView &block) {
    if (!block.samples || block.sampleCount <= 0) {
        return;
    }

    m_sampleRateHz = std::max(1.0, block.sampleRateHz);
    ensureImage();

    m_image.fill(m_options.backgroundColor);
    m_pending.clear();
    m_havePending = false;
    m_previousUpperY.clear();
    m_previousLowerY.clear();

    m_havePacketScaleOverride = true;
    m_packetFirstSampleIndex = block.firstSampleIndex;
    m_packetSampleCount = block.sampleCount;
    m_havePacketGeometry = true;
    m_packetAEvents.clear();

    if (m_image.width() > 1) {
        if (m_options.fixedTimeScaleEnabled && m_options.fixedVisibleTimeMs > 0.0) {
            m_packetMsPerColumnOverride =
                m_options.fixedVisibleTimeMs / double(m_image.width() - 1);
        } else if (block.sampleCount > 1) {
            m_packetMsPerColumnOverride =
                (1000.0 * double(block.sampleCount - 1)) /
                (double(m_sampleRateHz) * double(m_image.width() - 1));
        } else {
            m_packetMsPerColumnOverride = msPerColumn();
        }
    } else {
        m_packetMsPerColumnOverride = msPerColumn();
    }

    updateACEstimate(block.events, block.eventCount);

    for (qsizetype i = 0; i < block.eventCount; ++i) {
        if (block.events[i].type == WatchEventType::A &&
            block.events[i].sampleIndex >= block.firstSampleIndex &&
            block.events[i].sampleIndex <
                block.firstSampleIndex + static_cast<std::uint64_t>(block.sampleCount)) {
            m_packetAEvents.push_back(block.events[i].sampleIndex);
        }
    }

    std::sort(m_packetAEvents.begin(), m_packetAEvents.end());
    m_packetAEvents.erase(std::unique(m_packetAEvents.begin(), m_packetAEvents.end()),
                          m_packetAEvents.end());

    bool haveA = false;
    std::uint64_t firstA = 0;
    for (qsizetype i = 0; i < block.eventCount; ++i) {
        if (block.events[i].type == WatchEventType::A) {
            firstA = block.events[i].sampleIndex;
            haveA = true;
            break;
        }
    }

    if (m_options.fixedTimeScaleEnabled) {
        /* Fixed 0..N ms packet view starts at A, so A is always x=0. */
        m_triggerAnchorX = 0;
    } else if (haveA && firstA >= block.firstSampleIndex && block.sampleCount > 1) {
        const double aPos = double(firstA - block.firstSampleIndex) /
                            double(block.sampleCount - 1);
        m_triggerAnchorX = std::clamp(int(std::lround(aPos * double(std::max(1, m_image.width() - 1)))),
                                      0,
                                      std::max(0, m_image.width() - 1));
    } else {
        m_triggerAnchorX = 0;
    }
    m_triggeredX = m_triggerAnchorX;

    QPainter painter(&m_image);
    painter.setRenderHint(QPainter::Antialiasing, false);

    const int dataTop = plotTopY();
    const int dataBottom = plotBottomY();
    const int dataHeight = std::max(1, dataBottom - dataTop);
    if (m_options.drawZeroLine && dataBottom > dataTop) {
        painter.setPen(QPen(m_options.zeroLineColor, 1));
        const int y0 = dataTop + dataHeight / 2;
        painter.drawLine(0, y0, std::max(0, m_image.width() - 1), y0);
    }

    for (const DisplayRoute &route : m_routes) {
        if (!route.enabled) {
            continue;
        }
        renderPacketRoute(painter, route, block.samples, block.sampleCount);
    }

    /*
        Do not draw a red A marker line in packet mode. A is still used as the
        timing anchor for the bottom ms scale, but it is not painted over the
        signal.
    */
    Q_UNUSED(haveA);

    update();
}

void SignalScopeQImageWidget::paintEvent(QPaintEvent *) {
    ensureImage();

    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter.drawImage(rect(), m_image);
    drawHorizontalGridOverlay(painter);
    drawDegreeScaleOverlay(painter);
    drawTimeScaleOverlay(painter);
    drawPanelBorderOverlay(painter);
}

void SignalScopeQImageWidget::resizeEvent(QResizeEvent *) {
    clearImage();
}

void SignalScopeQImageWidget::ensureImage() {
    const QSize s = size().expandedTo(QSize(1, 1));

    if (m_image.size() == s && m_image.format() == QImage::Format_ARGB32_Premultiplied) {
        return;
    }

    m_image = QImage(s, QImage::Format_ARGB32_Premultiplied);
    m_image.fill(m_options.backgroundColor);

    m_pending.clear();
    m_havePending = false;
    m_triggeredX = 0;
    m_triggerAnchorX = 0;
    m_haveLastTriggerSampleIndex = false;
    m_haveAtoCSamples = false;
    m_havePendingAEventSampleIndex = false;
    m_previousUpperY.clear();
    m_previousLowerY.clear();
    m_havePacketScaleOverride = false;
    m_packetMsPerColumnOverride = 0.0;
    m_packetFirstSampleIndex = 0;
    m_packetSampleCount = 0;
    m_havePacketGeometry = false;
    m_packetAEvents.clear();
}

void SignalScopeQImageWidget::drawOneColumn(QPainter &painter,
                                            std::uint64_t columnFirstSampleIndex,
                                            const SignalScopeSample *samples,
                                            qsizetype sampleCount,
                                            const DisplayEvent *events,
                                            qsizetype eventCount) {
    if (m_image.isNull()) {
        return;
    }

    int x = 0;

    if (m_options.timebaseMode == TimebaseMode::ContinuousSampleClock) {
        x = xFromSampleIndex(columnFirstSampleIndex);
    } else {
        const std::uint64_t s1 =
            columnFirstSampleIndex + static_cast<std::uint64_t>(sampleCount);

        if (hasTriggerInRange(columnFirstSampleIndex, s1, events, eventCount)) {
            handleTrigger(painter);
        }

        x = m_triggeredX;

        if (x < 0 || x >= m_image.width()) {
            if (!m_options.wrapAtRightEdge) {
                return;
            }
            x = ((x % m_image.width()) + m_image.width()) % m_image.width();
        }
    }

    const int dataTop = plotTopY();
    const int dataBottom = plotBottomY();
    const int dataHeight = std::max(1, dataBottom - dataTop);

    if (m_options.clearColumnBeforeDraw) {
        painter.fillRect(QRect(x, dataTop, 1, dataHeight), m_options.backgroundColor);
    }

    if (m_options.drawZeroLine && dataBottom > dataTop) {
        painter.setPen(QPen(m_options.zeroLineColor, 1));
        painter.drawPoint(x, dataTop + dataHeight / 2);
    }

    for (const DisplayRoute &route : m_routes) {
        if (!route.enabled) {
            continue;
        }

        drawRouteColumn(painter, x, route, samples, sampleCount);
    }

    if (m_options.timebaseMode == TimebaseMode::TriggeredByA) {
        advanceTriggeredX();
    }
}

void SignalScopeQImageWidget::drawRouteColumn(QPainter &painter,
                                              int x,
                                              const DisplayRoute &route,
                                              const SignalScopeSample *samples,
                                              qsizetype sampleCount) {
    const int displayIndex = static_cast<int>(route.display);
    if (displayIndex < 0 || displayIndex >= static_cast<int>(SignalDisplay::Count)) {
        return;
    }

    double minLower = 1.0e30;
    double maxUpper = -1.0e30;

    for (qsizetype i = 0; i < sampleCount; ++i) {
        const TracePair &trace = samples[i].display[displayIndex];
        minLower = std::min(minLower, static_cast<double>(trace.lower));
        maxUpper = std::max(maxUpper, static_cast<double>(trace.upper));
    }

    const int yUpper = valueToY(maxUpper, route);
    const int yLower = valueToY(minLower, route);
    const int yTop = std::min(yUpper, yLower);
    const int yBottom = std::max(yUpper, yLower);
    const QString key = routeKey(route);

    /*
        Representative signed sample for RawSampleLine.

        The previous raw display used per-column min/max values. That is useful
        for showing bounds, but it visually looks like an envelope outline.
        RawSampleLine draws one actual signed sample per column and connects
        those points, which looks like the raw waveform instead of an envelope.
    */
    const qsizetype representativeIndex =
        std::clamp(sampleCount / 2,
                   qsizetype(0),
                   std::max<qsizetype>(0, sampleCount - 1));
    const TracePair &representativeTrace =
        samples[representativeIndex].display[displayIndex];
    const int yRepresentative =
        valueToY(static_cast<double>(representativeTrace.upper), route);

    switch (route.drawMode) {
        case DrawMode::FilledLowerUpper:
            /*
                FilledLowerUpper draws a solid vertical min/max column.

                For envelope-style scopes, this creates the filled oscilloscope
                look used by the reference displays.
            */
            painter.setPen(Qt::NoPen);
            painter.setBrush(route.fillColor);
            painter.drawRect(QRect(x, yTop, 1, std::max(1, yBottom - yTop + 1)));

            painter.setPen(QPen(route.penColor, std::max(1.0, route.penWidth)));
            painter.drawPoint(x, yUpper);
            painter.drawPoint(x, yLower);
            break;

        case DrawMode::UpperLine:
            painter.setPen(QPen(route.penColor, route.penWidth));
            if (m_previousUpperY.contains(key)) {
                painter.drawLine(x - 1, m_previousUpperY.value(key), x, yUpper);
            } else {
                painter.drawPoint(x, yUpper);
            }
            m_previousUpperY[key] = yUpper;
            break;

        case DrawMode::LowerLine:
            painter.setPen(QPen(route.penColor, route.penWidth));
            if (m_previousLowerY.contains(key)) {
                painter.drawLine(x - 1, m_previousLowerY.value(key), x, yLower);
            } else {
                painter.drawPoint(x, yLower);
            }
            m_previousLowerY[key] = yLower;
            break;

        case DrawMode::RawSampleLine:
            painter.setPen(QPen(route.penColor, route.penWidth));
            if (m_previousUpperY.contains(key)) {
                painter.drawLine(x - 1, m_previousUpperY.value(key), x, yRepresentative);
            } else {
                painter.drawPoint(x, yRepresentative);
            }
            m_previousUpperY[key] = yRepresentative;
            break;

        case DrawMode::UpperAndLowerLines: {
            painter.setPen(QPen(route.penColor, route.penWidth));

            const QString upperKey = key + QStringLiteral("_upper");
            const QString lowerKey = key + QStringLiteral("_lower");

            if (m_previousUpperY.contains(upperKey)) {
                painter.drawLine(x - 1, m_previousUpperY.value(upperKey), x, yUpper);
            } else {
                painter.drawPoint(x, yUpper);
            }

            if (m_previousLowerY.contains(lowerKey)) {
                painter.drawLine(x - 1, m_previousLowerY.value(lowerKey), x, yLower);
            } else {
                painter.drawPoint(x, yLower);
            }

            m_previousUpperY[upperKey] = yUpper;
            m_previousLowerY[lowerKey] = yLower;
            break;
        }
    }
}

void SignalScopeQImageWidget::renderPacketRoute(QPainter &painter,
                                              const DisplayRoute &route,
                                              const SignalScopeSample *samples,
                                              qsizetype sampleCount) {
    if (!samples || sampleCount <= 0 || m_image.width() <= 0) {
        return;
    }

    const int displayIndex = static_cast<int>(route.display);
    if (displayIndex < 0 || displayIndex >= static_cast<int>(SignalDisplay::Count)) {
        return;
    }

    const int width = m_image.width();
    const QString key = routeKey(route);

    auto columnMinMax = [&](int x, double *minLower, double *maxUpper) -> bool {
        qsizetype s0 = 0;
        qsizetype s1 = 0;
        if (!sampleRangeForPacketColumn(x, sampleCount, &s0, &s1)) {
            return false;
        }

        double localMin = 1.0e30;
        double localMax = -1.0e30;
        for (qsizetype i = s0; i < s1; ++i) {
            const TracePair &trace = samples[i].display[displayIndex];
            localMin = std::min(localMin, static_cast<double>(trace.lower));
            localMax = std::max(localMax, static_cast<double>(trace.upper));
        }

        *minLower = localMin;
        *maxUpper = localMax;
        return true;
    };

    auto drawConnectedLine = [&](bool useUpper, bool useLower) {
        bool havePrevUpper = false;
        bool havePrevLower = false;
        int prevUpperX = 0;
        int prevLowerX = 0;
        int prevUpperY = 0;
        int prevLowerY = 0;

        for (int x = 0; x < width; ++x) {
            double minLower = 0.0;
            double maxUpper = 0.0;
            if (!columnMinMax(x, &minLower, &maxUpper)) {
                havePrevUpper = false;
                havePrevLower = false;
                continue;
            }

            if (useUpper) {
                const int y = valueToY(maxUpper, route);
                if (havePrevUpper) {
                    painter.drawLine(prevUpperX, prevUpperY, x, y);
                } else {
                    painter.drawPoint(x, y);
                }
                prevUpperX = x;
                prevUpperY = y;
                havePrevUpper = true;
            }

            if (useLower) {
                const int y = valueToY(minLower, route);
                if (havePrevLower) {
                    painter.drawLine(prevLowerX, prevLowerY, x, y);
                } else {
                    painter.drawPoint(x, y);
                }
                prevLowerX = x;
                prevLowerY = y;
                havePrevLower = true;
            }
        }
    };

    switch (route.drawMode) {
    case DrawMode::FilledLowerUpper:
        painter.setPen(Qt::NoPen);
        painter.setBrush(route.fillColor);
        for (int x = 0; x < width; ++x) {
            double minLower = 0.0;
            double maxUpper = 0.0;
            if (!columnMinMax(x, &minLower, &maxUpper)) {
                continue;
            }

            const int yUpper = valueToY(maxUpper, route);
            const int yLower = valueToY(minLower, route);
            const int yTop = std::min(yUpper, yLower);
            const int yBottom = std::max(yUpper, yLower);
            painter.drawRect(QRect(x, yTop, 1, std::max(1, yBottom - yTop + 1)));
        }

        painter.setPen(QPen(route.penColor, std::max(1.0, route.penWidth)));
        for (int x = 0; x < width; ++x) {
            double minLower = 0.0;
            double maxUpper = 0.0;
            if (!columnMinMax(x, &minLower, &maxUpper)) {
                continue;
            }
            painter.drawPoint(x, valueToY(maxUpper, route));
            painter.drawPoint(x, valueToY(minLower, route));
        }
        break;
    case DrawMode::UpperLine:
        painter.setPen(QPen(route.penColor, route.penWidth));
        drawConnectedLine(true, false);
        break;
    case DrawMode::LowerLine:
        painter.setPen(QPen(route.penColor, route.penWidth));
        drawConnectedLine(false, true);
        break;
    case DrawMode::UpperAndLowerLines:
        painter.setPen(QPen(route.penColor, route.penWidth));
        drawConnectedLine(true, true);
        break;
    case DrawMode::RawWaveform:
        renderRawPacketWaveform(painter, route, samples, sampleCount);
        break;
    }
}

void SignalScopeQImageWidget::renderRawPacketWaveform(QPainter &painter,
                                                      const DisplayRoute &route,
                                                      const SignalScopeSample *samples,
                                                      qsizetype sampleCount) {
    if (!samples || sampleCount <= 0 || m_image.width() <= 0) {
        return;
    }

    const int displayIndex = static_cast<int>(route.display);
    if (displayIndex < 0 || displayIndex >= static_cast<int>(SignalDisplay::Count)) {
        return;
    }

    const int width = m_image.width();
    painter.setPen(QPen(route.penColor, route.penWidth));

    const double visibleSamples = m_options.fixedTimeScaleEnabled
        ? double(fixedVisibleSampleCount())
        : double(sampleCount);
    const double samplesPerPixel = width > 0 ? (visibleSamples / double(width)) : visibleSamples;

    if (samplesPerPixel <= 2.0) {
        int prevX = 0;
        int prevY = 0;
        bool havePrev = false;

        for (int x = 0; x < width; ++x) {
            double sourceIndex = 0.0;
            if (!samplePositionForPacketX(x, sampleCount, &sourceIndex)) {
                havePrev = false;
                continue;
            }

            const double sampleValue = sampleValueAtNormalizedPosition(
                samples,
                sampleCount,
                displayIndex,
                (sampleCount > 1) ? (sourceIndex / double(sampleCount - 1)) : 0.0);
            const int y = valueToY(sampleValue, route);

            if (havePrev) {
                painter.drawLine(prevX, prevY, x, y);
            } else {
                painter.drawPoint(x, y);
            }

            prevX = x;
            prevY = y;
            havePrev = true;
        }

        return;
    }

    for (int x = 0; x < width; ++x) {
        qsizetype s0 = 0;
        qsizetype s1 = 0;
        if (!sampleRangeForPacketColumn(x, sampleCount, &s0, &s1)) {
            continue;
        }

        double minValue = 1.0e30;
        double maxValue = -1.0e30;

        for (qsizetype i = s0; i < s1; ++i) {
            const double v = static_cast<double>(samples[i].display[displayIndex].upper);
            minValue = std::min(minValue, v);
            maxValue = std::max(maxValue, v);
        }

        const int y0 = valueToY(minValue, route);
        const int y1 = valueToY(maxValue, route);
        const int yTop = std::min(y0, y1);
        const int yBottom = std::max(y0, y1);

        if (yTop == yBottom) {
            painter.drawPoint(x, yTop);
        } else {
            painter.drawLine(x, yTop, x, yBottom);
        }
    }
}

double SignalScopeQImageWidget::sampleValueAtNormalizedPosition(const SignalScopeSample *samples,
                                                                qsizetype sampleCount,
                                                                int displayIndex,
                                                                double position) const {
    if (!samples || sampleCount <= 0) {
        return 0.0;
    }
    if (sampleCount == 1) {
        return samples[0].display[displayIndex].upper;
    }

    const double clamped = std::clamp(position, 0.0, 1.0);
    const double sourceIndex = clamped * double(sampleCount - 1);
    const qsizetype i0 = static_cast<qsizetype>(std::floor(sourceIndex));
    const qsizetype i1 = std::min(sampleCount - 1, i0 + 1);
    const double frac = sourceIndex - double(i0);

    const double v0 = static_cast<double>(samples[i0].display[displayIndex].upper);
    const double v1 = static_cast<double>(samples[i1].display[displayIndex].upper);
    return v0 + (v1 - v0) * frac;
}

int SignalScopeQImageWidget::valueToY(double value, const DisplayRoute &route) const {
    const double fullScale = std::max(1.0e-12, m_options.amplitudeFullScale);
    const int dataTop = plotTopY();
    const int h = plotHeight();
    const int dataBottom = std::max(dataTop, plotBottomY() - 1);

    if (route.verticalScaleMode == VerticalScaleMode::UnipolarFullHeight) {
        /*
            One-sided display mapping.

            Used by Rectified Event Enhanced Signal Scope. Zero maps to the
            bottom of the plot and +fullScale maps to the top, so the display
            uses the full vertical area instead of wasting the lower half on
            impossible negative values.
        */
        const double normalized =
            std::clamp((value * route.gain) / fullScale, 0.0, 1.0);
        return std::clamp(
            static_cast<int>(std::lround(
                static_cast<double>(dataBottom) -
                normalized * static_cast<double>(std::max(1, h - 1)))),
            dataTop,
            dataBottom);
    }

    /*
        Signed display mapping.

        Used by raw, smoothed, and event-enhanced scopes. Zero is centered
        vertically and positive/negative values share the screen.
    */
    const double normalized =
        std::clamp((value * route.gain) / fullScale, -1.0, 1.0);
    const double center =
        static_cast<double>(dataTop) + static_cast<double>(h - 1) * 0.5;
    const double half = static_cast<double>(h - 1) * 0.46;

    return std::clamp(static_cast<int>(std::lround(center - normalized * half)),
                      dataTop,
                      dataBottom);
}

int SignalScopeQImageWidget::xFromSampleIndex(std::uint64_t sampleIndex) const {
    if (m_image.width() <= 0) {
        return 0;
    }

    const std::uint64_t column =
        sampleIndex / static_cast<std::uint64_t>(std::max(1, m_options.samplesPerColumn));

    if (m_options.wrapAtRightEdge) {
        return static_cast<int>(column % static_cast<std::uint64_t>(m_image.width()));
    }

    return std::clamp(static_cast<int>(column), 0, m_image.width() - 1);
}

QString SignalScopeQImageWidget::routeKey(const DisplayRoute &route) const {
    if (!route.routeId.isEmpty()) {
        return route.routeId;
    }

    return QString::number(static_cast<int>(route.display));
}

bool SignalScopeQImageWidget::hasTriggerInRange(std::uint64_t s0,
                                                std::uint64_t s1,
                                                const DisplayEvent *events,
                                                qsizetype eventCount) const {
    if (!events || eventCount <= 0) {
        return false;
    }

    for (qsizetype i = 0; i < eventCount; ++i) {
        if (events[i].type != WatchEventType::A) {
            continue;
        }

        if (events[i].sampleIndex >= s0 && events[i].sampleIndex < s1) {
            return true;
        }
    }

    return false;
}

void SignalScopeQImageWidget::handleTrigger(QPainter &painter) {
    if (m_options.clearImageOnTrigger) {
        m_image.fill(m_options.backgroundColor);
    }

    if (m_options.resetXOnTrigger) {
        m_triggeredX = 0;
        m_triggerAnchorX = 0;
        m_previousUpperY.clear();
        m_previousLowerY.clear();
    }

    if (m_options.drawTriggerLine && m_image.width() > 0) {
        painter.setPen(QPen(m_options.triggerLineColor, 1));
        painter.drawLine(m_triggerAnchorX,
                         plotTopY(),
                         m_triggerAnchorX,
                         std::max(plotTopY(), plotBottomY() - 1));
    }
}

void SignalScopeQImageWidget::advanceTriggeredX() {
    ++m_triggeredX;

    if (m_triggeredX < m_image.width()) {
        return;
    }

    if (m_options.wrapAtRightEdge) {
        m_triggeredX = 0;
        m_previousUpperY.clear();
        m_previousLowerY.clear();
    } else {
        m_triggeredX = m_image.width();
    }
}

int SignalScopeQImageWidget::plotTopY() const {
    return m_options.showTopDegreeScale ? std::max(0, m_options.topDegreeScaleHeightPx) : 0;
}

int SignalScopeQImageWidget::plotHeight() const {
    const int topReserve = plotTopY();
    const int bottomReserve = m_options.showBottomTimeScale ? std::max(0, m_options.bottomTimeScaleHeightPx) : 0;
    return std::max(1, m_image.height() - topReserve - bottomReserve);
}

int SignalScopeQImageWidget::plotBottomY() const {
    return plotTopY() + plotHeight();
}

double SignalScopeQImageWidget::packetMsPerColumn() const {
    return m_packetMsPerColumnOverride;
}

double SignalScopeQImageWidget::visibleTimeMs() const {
    if (m_options.fixedTimeScaleEnabled && m_options.fixedVisibleTimeMs > 0.0) {
        return m_options.fixedVisibleTimeMs;
    }

    if (m_havePacketScaleOverride && m_packetMsPerColumnOverride > 0.0 && m_image.width() > 1) {
        return m_packetMsPerColumnOverride * double(m_image.width() - 1);
    }

    return msPerColumn() * double(std::max(1, m_image.width() - 1));
}

qsizetype SignalScopeQImageWidget::fixedVisibleSampleCount() const {
    const double samples =
        (double(std::max(1.0, m_sampleRateHz)) * visibleTimeMs()) / 1000.0;
    return std::max<qsizetype>(1, static_cast<qsizetype>(std::llround(samples)));
}

bool SignalScopeQImageWidget::sampleRangeForPacketColumn(int x,
                                                         qsizetype sampleCount,
                                                         qsizetype *s0Out,
                                                         qsizetype *s1Out) const {
    if (!s0Out || !s1Out || sampleCount <= 0 || m_image.width() <= 0) {
        return false;
    }

    const int width = std::max(1, m_image.width());
    const qsizetype visibleSamples = m_options.fixedTimeScaleEnabled
        ? fixedVisibleSampleCount()
        : sampleCount;

    qsizetype s0 = static_cast<qsizetype>((static_cast<long long>(x) * visibleSamples) / width);
    qsizetype s1 = static_cast<qsizetype>((static_cast<long long>(x + 1) * visibleSamples) / width);

    if (s1 <= s0) {
        s1 = s0 + 1;
    }

    if (s0 >= sampleCount) {
        return false;
    }

    s1 = std::min(s1, sampleCount);
    if (s1 <= s0) {
        return false;
    }

    *s0Out = s0;
    *s1Out = s1;
    return true;
}

bool SignalScopeQImageWidget::samplePositionForPacketX(int x,
                                                       qsizetype sampleCount,
                                                       double *sourceIndex) const {
    if (!sourceIndex || sampleCount <= 0 || m_image.width() <= 1) {
        return false;
    }

    const double visibleSamples = m_options.fixedTimeScaleEnabled
        ? double(fixedVisibleSampleCount())
        : double(sampleCount - 1);

    const double pos = (double(x) / double(m_image.width() - 1)) * visibleSamples;
    if (pos < 0.0 || pos > double(sampleCount - 1)) {
        return false;
    }

    *sourceIndex = pos;
    return true;
}

double SignalScopeQImageWidget::msPerColumn() const {
    if (m_havePacketScaleOverride && m_packetMsPerColumnOverride > 0.0) {
        return m_packetMsPerColumnOverride;
    }
    return 1000.0 * double(std::max(1, m_options.samplesPerColumn)) / double(std::max(1.0, m_sampleRateHz));
}

int SignalScopeQImageWidget::degreeZeroX() const {
    if (m_options.degreeScaleZeroReference == DegreeScaleZeroReference::C &&
        m_haveAtoCSamples) {
        const double cColumns =
            double(m_lastAtoCSamples) / double(std::max(1, m_options.samplesPerColumn));
        return m_triggerAnchorX + static_cast<int>(std::lround(cColumns));
    }
    return m_triggerAnchorX;
}

int SignalScopeQImageWidget::timeZeroX() const {
    if (m_options.timeScaleZeroReference == DegreeScaleZeroReference::C &&
        m_haveAtoCSamples) {
        const double cColumns =
            double(m_lastAtoCSamples) / double(std::max(1, m_options.samplesPerColumn));
        return m_triggerAnchorX + static_cast<int>(std::lround(cColumns));
    }
    return m_triggerAnchorX;
}

int SignalScopeQImageWidget::packetXForSampleIndex(std::uint64_t sampleIndex) const {
    if (!m_havePacketGeometry || m_image.width() <= 1) {
        return 0;
    }

    if (sampleIndex <= m_packetFirstSampleIndex) {
        return 0;
    }

    const double visibleSamples = m_options.fixedTimeScaleEnabled
        ? double(fixedVisibleSampleCount())
        : double(std::max<qsizetype>(1, m_packetSampleCount - 1));

    const double dx = double(sampleIndex - m_packetFirstSampleIndex);
    const double pos = dx / std::max(1.0, visibleSamples);

    return std::clamp(static_cast<int>(std::lround(pos * double(m_image.width() - 1))),
                      0,
                      std::max(0, m_image.width() - 1));
}

double SignalScopeQImageWidget::pickNiceTickStepMs(double visibleMs) const {
    const double target = std::max(0.1, visibleMs / 8.0);
    static const double steps[] = {0.1,0.2,0.5,1.0,2.0,5.0,10.0,20.0,50.0,100.0,200.0,500.0,1000.0};
    for (double s : steps) {
        if (s >= target) {
            return s;
        }
    }
    return 1000.0;
}

double SignalScopeQImageWidget::pickNiceTickStepDeg(double visibleDeg) const {
    const double target = std::max(5.0, visibleDeg / 8.0);
    static const double steps[] = {5.0,10.0,20.0,25.0,30.0,45.0,50.0,60.0,90.0,120.0,180.0,360.0};
    for (double s : steps) {
        if (s >= target) {
            return s;
        }
    }
    return 360.0;
}

void SignalScopeQImageWidget::drawHorizontalGridOverlay(QPainter &painter) {
    if (!m_options.showHorizontalGrid || m_image.isNull()) {
        return;
    }

    const int width = m_image.width();
    const int dataTop = plotTopY();
    const int dataBottom = plotBottomY();
    const int dataHeight = std::max(1, dataBottom - dataTop);

    if (width <= 1 || dataBottom <= dataTop) {
        return;
    }

    /*
        Match Advanced Event Scope grid behavior:
            5 horizontal divisions at 0%, 25%, 50%, 75%, and 100%.

        Top and bottom are major grid lines. Inner divisions use the minor grid
        color. No y-axis numeric labels are drawn.
    */
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false);

    for (int i = 0; i <= 4; ++i) {
        const int y = dataTop + int(std::lround(double(i) * double(dataHeight) / 4.0));
        const bool isMajor = (i == 0 || i == 4);

        painter.setPen(QPen(isMajor
                             ? m_options.timeGridMajorColor
                             : m_options.timeGridColor,
                             1));
        painter.drawLine(0, y, width - 1, y);
    }

    painter.restore();
}

void SignalScopeQImageWidget::drawTimeScaleOverlay(QPainter &painter) {
    if (!m_options.showBottomTimeScale || m_image.isNull()) {
        return;
    }

    const int width = m_image.width();
    const int dataTop = plotTopY();
    const int dataBottom = plotBottomY();
    const int axisH = std::max(0, m_options.bottomTimeScaleHeightPx);
    const int bottomPadding = std::max(0, m_options.bottomTimeScaleBottomPaddingPx);

    if (axisH <= 0 || dataBottom <= dataTop || width <= 1) {
        return;
    }

    painter.save();
    painter.setRenderHint(QPainter::TextAntialiasing, false);

    painter.setPen(QPen(m_options.axisLineColor, 1));
    painter.drawLine(0, dataBottom, width - 1, dataBottom);

    QFont font = painter.font();
    const int usableTextHeight = std::max(9, axisH - bottomPadding - 12);
    font.setPixelSize(std::clamp(usableTextHeight, 9, 14));
    painter.setFont(font);
    QFontMetrics fm(font);

    const int preferredBaseline = dataBottom + 8 + fm.ascent();
    const int lowestSafeBaseline =
        m_image.height() - bottomPadding - fm.descent();
    const int textBaselineY = std::min(preferredBaseline, lowestSafeBaseline);

    auto xFromMs = [&](double ms, double visibleMs) {
        const double clamped = std::clamp(ms, 0.0, visibleMs);
        return int(std::lround((clamped / visibleMs) * double(width - 1)));
    };

    auto isMultipleOf = [](double value, double step) {
        if (step <= 0.0) {
            return false;
        }
        const double nearest = std::round(value / step) * step;
        return std::abs(value - nearest) <= 1.0e-6;
    };

    auto formatMsLabel = [](double ms) {
        const double rounded = std::round(ms);
        QString value;
        if (std::abs(ms - rounded) <= 1.0e-6) {
            value = QString::number(int(rounded));
        } else {
            value = QString::number(ms, 'f', 1);
        }
        return value + QStringLiteral(" ms");
    };

    if (m_options.fixedTimeScaleEnabled && m_options.fixedVisibleTimeMs > 0.0) {
        const double visibleMs = std::max(1.0, m_options.fixedVisibleTimeMs);

        /*
            Match Advanced Event Scope V1.13 exactly:
                20 ms  -> labels 2.5, 5.0, ... 20.0 ms; minor ticks 0.5 ms
                200 ms -> labels 25, 50, ... 200 ms;  minor ticks 5 ms
                400 ms -> labels 50, 100, ... 400 ms; minor ticks 10 ms

            The 0 ms vertical grid line is drawn but is not labeled.
        */
        double majorMs = 50.0;
        double minorMs = 10.0;
        if (visibleMs <= 20.0 + 1.0e-6) {
            majorMs = 2.5;
            minorMs = 0.5;
        } else if (visibleMs <= 200.0 + 1.0e-6) {
            majorMs = 25.0;
            minorMs = 5.0;
        }

        const int tickTop = dataBottom + 1;
        const int minorTickBottom = dataBottom + 5;
        const int majorTickBottom = dataBottom + 8;
        const int tickCount =
            int(std::floor((visibleMs / minorMs) + 0.5));

        for (int tick = 0; tick <= tickCount; ++tick) {
            const double ms = double(tick) * minorMs;
            if (ms > visibleMs + 1.0e-6) {
                break;
            }

            const int x = xFromMs(ms, visibleMs);
            const bool isMajor = ms > 0.0 && isMultipleOf(ms, majorMs);

            if (m_options.showVerticalTimeGrid) {
                painter.setPen(QPen(isMajor
                                     ? m_options.timeGridMajorColor
                                     : m_options.timeGridColor,
                                     1));
                painter.drawLine(x, dataTop, x, std::max(dataTop, dataBottom - 1));
            }

            painter.setPen(QPen(isMajor
                                  ? m_options.axisLineColor
                                  : m_options.timeGridMajorColor,
                                  1));
            painter.drawLine(x,
                             tickTop,
                             x,
                             isMajor ? majorTickBottom : minorTickBottom);

            if (isMajor) {
                const QString label = formatMsLabel(ms);
                const int tw = fm.horizontalAdvance(label);
                const int labelX =
                    std::clamp(x - tw / 2, 2, std::max(2, width - tw - 2));
                painter.drawText(labelX, textBaselineY, label);
            }
        }

        painter.restore();
        return;
    }

    const double msPerCol = msPerColumn();
    const double visibleMs = msPerCol * double(std::max(1, width - 1));
    const double stepMs = pickNiceTickStepMs(visibleMs);

    const int zeroX = (m_options.timebaseMode == TimebaseMode::TriggeredByA) ? timeZeroX() : 0;
    const double leftMs = (0 - zeroX) * msPerCol;
    const double rightMs = ((width - 1) - zeroX) * msPerCol;
    const int k0 = int(std::floor(leftMs / stepMs)) - 1;
    const int k1 = int(std::ceil(rightMs / stepMs)) + 1;

    for (int k = k0; k <= k1; ++k) {
        const double ms = k * stepMs;
        const int x = int(std::lround(double(zeroX) + ms / msPerCol));
        if (x < 0 || x >= width) {
            continue;
        }

        if (m_options.showVerticalTimeGrid) {
            painter.setPen(QPen(m_options.timeGridColor, 1));
            painter.drawLine(x, dataTop, x, std::max(dataTop, dataBottom - 1));
        }

        painter.setPen(QPen(m_options.axisLineColor, 1));
        painter.drawLine(x, dataBottom, x, dataBottom + 5);

        const QString label = formatMsLabel(ms);
        const int tw = fm.horizontalAdvance(label);
        painter.drawText(x - tw / 2, textBaselineY, label);
    }

    painter.restore();
}

void SignalScopeQImageWidget::drawDegreeScaleOverlay(QPainter &painter) {
    if (!m_options.showTopDegreeScale || m_image.isNull()) {
        return;
    }

    const int width = m_image.width();
    const int topH = std::max(0, m_options.topDegreeScaleHeightPx);
    const int dataTop = plotTopY();

    if (topH <= 0 || dataTop <= 0 || width <= 1) {
        return;
    }

    /*
        BeatScope-style degree scale.

        The old scale tried to force one global 0-degree point from A or C.
        That was not useful for a two-beat packet.

        This scale uses the actual A events present in the rendered packet:
            A0 -> A1 is 0..360 degrees
            A1 -> A2 is 0..360 degrees

        It labels the first interval "tic" and the second "toc" so the top
        scale matches the way the BeatScope display was made useful.
    */
    if (m_packetAEvents.size() < 2) {
        return;
    }

    painter.save();
    painter.setRenderHint(QPainter::TextAntialiasing, false);

    painter.setPen(QPen(m_options.degreeScaleColor, 1));
    painter.drawLine(0, dataTop - 1, width - 1, dataTop - 1);

    QFont font = painter.font();
    font.setPixelSize(std::max(9, topH - 6));
    painter.setFont(font);
    QFontMetrics fm(font);

    const int labelY = 2 + fm.ascent();
    const int tickTop = std::max(0, dataTop - 5);

    for (std::size_t beat = 0; beat + 1 < m_packetAEvents.size(); ++beat) {
        const std::uint64_t a0 = m_packetAEvents[beat];
        const std::uint64_t a1 = m_packetAEvents[beat + 1];

        if (a1 <= a0) {
            continue;
        }

        const int x0 = packetXForSampleIndex(a0);
        const int x1 = packetXForSampleIndex(a1);
        if (x1 <= x0) {
            continue;
        }

        const QString beatLabel = (beat % 2 == 0)
            ? QStringLiteral("tic")
            : QStringLiteral("toc");

        const int labelCenter = (x0 + x1) / 2;
        const int beatLabelWidth = fm.horizontalAdvance(beatLabel);
        painter.drawText(labelCenter - beatLabelWidth / 2,
                         labelY,
                         beatLabel);

        static const int degreeTicks[] = {0, 90, 180, 270, 360};

        for (int deg : degreeTicks) {
            const double f = double(deg) / 360.0;
            const int x = int(std::lround(double(x0) + f * double(x1 - x0)));

            if (x < 0 || x >= width) {
                continue;
            }

            painter.drawLine(x, dataTop - 1, x, tickTop);

            const QString label = QString::number(deg);
            const int tw = fm.horizontalAdvance(label);

            /*
                Do not draw duplicate "360" on top of next beat's "0".
                The boundary tick is drawn; the next beat will label it as 0.
            */
            if (deg == 360 && beat + 2 < m_packetAEvents.size()) {
                continue;
            }

            painter.drawText(x - tw / 2,
                             labelY,
                             label);
        }
    }

    painter.restore();
}

void SignalScopeQImageWidget::drawPanelBorderOverlay(QPainter &painter) {
    if (!m_options.drawPanelBorder || m_image.isNull()) {
        return;
    }

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(m_options.panelBorderColor, 1));

    const QRect r = rect().adjusted(0, 0, -1, -1);
    const qreal radius = qreal(std::max(0, m_options.panelBorderRadiusPx));
    painter.drawRoundedRect(r, radius, radius);

    painter.restore();
}

void SignalScopeQImageWidget::updateACEstimate(const DisplayEvent *events,
                                               qsizetype eventCount) {
    if (!events || eventCount <= 0) {
        return;
    }

    for (qsizetype i = 0; i < eventCount; ++i) {
        const DisplayEvent &ev = events[i];
        if (ev.type == WatchEventType::A) {
            m_pendingAEventSampleIndex = ev.sampleIndex;
            m_havePendingAEventSampleIndex = true;
            m_lastTriggerSampleIndex = ev.sampleIndex;
            m_haveLastTriggerSampleIndex = true;
        } else if (ev.type == WatchEventType::C &&
                   m_havePendingAEventSampleIndex &&
                   ev.sampleIndex > m_pendingAEventSampleIndex) {
            m_lastAtoCSamples = ev.sampleIndex - m_pendingAEventSampleIndex;
            m_haveAtoCSamples = true;
        }
    }
}

} // namespace signalscope
