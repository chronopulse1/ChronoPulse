#include "RegPinsPlotWidget.h"

#include "ChronoPulseThemeColors.h"

#include <QFontMetrics>
#include <QPaintEvent>
#include <QPainter>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace
{
constexpr double kDefaultScaleMinimum = -14.0;
constexpr double kDefaultScaleMaximum = 16.0;
constexpr int kMinimumRangeHeight = 8;

QColor translucent(const QColor& color, int alpha)
{
    QColor result = color;
    result.setAlpha(alpha);
    return result;
}
}

RegPinsPlotWidget::RegPinsPlotWidget(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("RegPinsPlot"));
    setMinimumSize(420, 360);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void RegPinsPlotWidget::setPositionLabels(const QString& dialPositions,
                                          const QString& verticalPositions)
{
    mDialPositionLabel = dialPositions.trimmed();
    mVerticalPositionLabel = verticalPositions.trimmed();
    update();
}

void RegPinsPlotWidget::setRanges(bool haveDialRange,
                                  double dialMinimum,
                                  double dialMaximum,
                                  bool haveVerticalRange,
                                  double verticalMinimum,
                                  double verticalMaximum)
{
    mHaveDialRange = haveDialRange;
    mHaveVerticalRange = haveVerticalRange;
    mDialMinimum = std::min(dialMinimum, dialMaximum);
    mDialMaximum = std::max(dialMinimum, dialMaximum);
    mVerticalMinimum = std::min(verticalMinimum, verticalMaximum);
    mVerticalMaximum = std::max(verticalMinimum, verticalMaximum);
    update();
}

void RegPinsPlotWidget::clear()
{
    mHaveDialRange = false;
    mHaveVerticalRange = false;
    mDialMinimum = 0.0;
    mDialMaximum = 0.0;
    mVerticalMinimum = 0.0;
    mVerticalMaximum = 0.0;
    update();
}

QSize RegPinsPlotWidget::minimumSizeHint() const
{
    return QSize(520, 430);
}

int RegPinsPlotWidget::tickStepForSpan(double span)
{
    if (span <= 36.0)
        return 1;
    if (span <= 72.0)
        return 2;
    if (span <= 180.0)
        return 5;
    return 10;
}

QString RegPinsPlotWidget::formatValue(double value, int precision)
{
    const double normalized = qFuzzyIsNull(value) ? 0.0 : value;
    return QStringLiteral("%1%2")
        .arg(normalized > 0.0 ? QStringLiteral("+") : QString())
        .arg(normalized, 0, 'f', precision);
}

void RegPinsPlotWidget::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.fillRect(rect(), ChronoPulsePlotColors::PlotBg);

    const QRectF outer = QRectF(rect()).adjusted(20.0, 14.0, -20.0, -18.0);
    if (outer.width() < 160.0 || outer.height() < 180.0)
        return;

    QFont headingFont = font();
    headingFont.setBold(true);
    headingFont.setPointSizeF(std::max(9.0, headingFont.pointSizeF()));
    painter.setFont(headingFont);
    painter.setPen(ChronoPulsePlotColors::TextTitle);

    const qreal headingHeight = QFontMetricsF(headingFont).height() + 5.0;
    const QRectF dialHeadingRect(outer.left(), outer.top(), outer.width() * 0.38, headingHeight);
    const QRectF verticalHeadingRect(outer.right() - outer.width() * 0.38,
                                     outer.top(), outer.width() * 0.38, headingHeight);
    painter.drawText(dialHeadingRect, Qt::AlignCenter, QStringLiteral("Dial Rates"));
    painter.drawText(verticalHeadingRect, Qt::AlignCenter, QStringLiteral("Vertical Rates"));

    QRectF graphRect = outer.adjusted(0.0, headingHeight + 5.0, 0.0, 0.0);

    double scaleMinimum = kDefaultScaleMinimum;
    double scaleMaximum = kDefaultScaleMaximum;
    if (mHaveDialRange)
    {
        scaleMinimum = std::min(scaleMinimum, std::floor(mDialMinimum) - 2.0);
        scaleMaximum = std::max(scaleMaximum, std::ceil(mDialMaximum) + 2.0);
    }
    if (mHaveVerticalRange)
    {
        scaleMinimum = std::min(scaleMinimum, std::floor(mVerticalMinimum) - 2.0);
        scaleMaximum = std::max(scaleMaximum, std::ceil(mVerticalMaximum) + 2.0);
    }

    const int tickStep = tickStepForSpan(scaleMaximum - scaleMinimum);
    scaleMinimum = std::floor(scaleMinimum / tickStep) * tickStep;
    scaleMaximum = std::ceil(scaleMaximum / tickStep) * tickStep;
    if (scaleMaximum <= scaleMinimum)
        scaleMaximum = scaleMinimum + tickStep;

    const qreal ladderWidth = std::clamp(graphRect.width() * 0.13, 58.0, 82.0);
    const qreal sideGap = std::clamp(graphRect.width() * 0.025, 10.0, 20.0);
    const qreal sideWidth = std::max(90.0, (graphRect.width() - ladderWidth - sideGap * 4.0) / 2.0);
    const qreal centerX = graphRect.center().x();
    const QRectF ladderRect(centerX - ladderWidth / 2.0,
                            graphRect.top(), ladderWidth, graphRect.height());
    const QRectF dialColumn(ladderRect.left() - sideGap - sideWidth,
                            graphRect.top(), sideWidth, graphRect.height());
    const QRectF verticalColumn(ladderRect.right() + sideGap,
                                graphRect.top(), sideWidth, graphRect.height());

    auto yForValue = [&](double value)
    {
        const double fraction = (value - scaleMinimum) / (scaleMaximum - scaleMinimum);
        return graphRect.bottom() - fraction * graphRect.height();
    };

    QFont tickFont = font();
    tickFont.setPointSizeF(std::max(8.0, tickFont.pointSizeF() - 1.0));
    painter.setFont(tickFont);

    const int firstTick = static_cast<int>(std::ceil(scaleMinimum / tickStep)) * tickStep;
    const int lastTick = static_cast<int>(std::floor(scaleMaximum / tickStep)) * tickStep;
    for (int value = firstTick; value <= lastTick; value += tickStep)
    {
        const qreal y = yForValue(static_cast<double>(value));
        const bool zeroLine = value == 0;
        const bool majorLine = zeroLine || ((value / tickStep) % 5 == 0);
        QPen gridPen(zeroLine ? ChronoPulsePlotColors::TextPrimary
                              : (majorLine ? ChronoPulsePlotColors::GridMajor
                                           : ChronoPulsePlotColors::GridMinor));
        gridPen.setWidthF(zeroLine ? 2.0 : 1.0);
        painter.setPen(gridPen);
        painter.drawLine(QPointF(dialColumn.left(), y),
                         QPointF(verticalColumn.right(), y));

        painter.setPen(ChronoPulsePlotColors::AxisLine);
        painter.drawLine(QPointF(ladderRect.left(), y), QPointF(ladderRect.right(), y));

        painter.setPen(zeroLine ? ChronoPulsePlotColors::TextPrimary
                                : ChronoPulsePlotColors::TextTick);
        painter.drawText(QRectF(ladderRect.left(), y - 10.0, ladderRect.width(), 20.0),
                         Qt::AlignCenter,
                         value > 0 ? QStringLiteral("+%1").arg(value)
                                   : QString::number(value));
    }

    QPen ladderPen(ChronoPulsePlotColors::AxisLine);
    ladderPen.setWidthF(1.3);
    painter.setPen(ladderPen);
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(ladderRect);

    auto rangeRectFor = [&](const QRectF& column, double minimum, double maximum)
    {
        qreal top = yForValue(maximum);
        qreal bottom = yForValue(minimum);
        if ((bottom - top) < kMinimumRangeHeight)
        {
            const qreal center = (top + bottom) / 2.0;
            top = center - kMinimumRangeHeight / 2.0;
            bottom = center + kMinimumRangeHeight / 2.0;
        }
        return QRectF(column.left() + 9.0,
                      top,
                      column.width() - 18.0,
                      std::max<qreal>(1.0, bottom - top));
    };

    QRectF dialRangeRect;
    QRectF verticalRangeRect;
    if (mHaveDialRange)
    {
        dialRangeRect = rangeRectFor(dialColumn, mDialMinimum, mDialMaximum);
        painter.setPen(QPen(ChronoPulsePlotColors::Cyan, 2.2));
        painter.setBrush(translucent(ChronoPulsePlotColors::Cyan, 72));
        painter.drawRoundedRect(dialRangeRect, 4.0, 4.0);

        painter.setPen(ChronoPulsePlotColors::TextPrimary);
        const QRectF dialTextRect(dialColumn.left() + 4.0,
                                  dialRangeRect.center().y() - 11.0,
                                  dialColumn.width() - 8.0, 22.0);
        painter.drawText(dialTextRect,
                         Qt::AlignCenter,
                         QStringLiteral("%1 to %2")
                             .arg(formatValue(mDialMinimum), formatValue(mDialMaximum)));
    }

    if (mHaveVerticalRange)
    {
        verticalRangeRect = rangeRectFor(verticalColumn,
                                         mVerticalMinimum,
                                         mVerticalMaximum);
        painter.setPen(QPen(ChronoPulsePlotColors::Magenta, 2.2));
        painter.setBrush(translucent(ChronoPulsePlotColors::Magenta, 72));
        painter.drawRoundedRect(verticalRangeRect, 4.0, 4.0);

        painter.setPen(ChronoPulsePlotColors::TextPrimary);
        const QRectF verticalTextRect(verticalColumn.left() + 4.0,
                                      verticalRangeRect.center().y() - 11.0,
                                      verticalColumn.width() - 8.0, 22.0);
        painter.drawText(verticalTextRect,
                         Qt::AlignCenter,
                         QStringLiteral("%1 to %2")
                             .arg(formatValue(mVerticalMinimum),
                                  formatValue(mVerticalMaximum)));
    }

    if (mHaveDialRange && mHaveVerticalRange)
    {
        const double overlapMinimum = std::max(mDialMinimum, mVerticalMinimum);
        const double overlapMaximum = std::min(mDialMaximum, mVerticalMaximum);
        if (overlapMinimum <= overlapMaximum)
        {
            qreal top = yForValue(overlapMaximum);
            qreal bottom = yForValue(overlapMinimum);
            if ((bottom - top) < 5.0)
            {
                const qreal center = (top + bottom) / 2.0;
                top = center - 2.5;
                bottom = center + 2.5;
            }
            const QRectF overlapRect(dialRangeRect.left(),
                                     top,
                                     verticalRangeRect.right() - dialRangeRect.left(),
                                     std::max<qreal>(1.0, bottom - top));
            painter.setPen(QPen(ChronoPulsePlotColors::Green, 1.5));
            painter.setBrush(translucent(ChronoPulsePlotColors::Green, 46));
            painter.drawRect(overlapRect);
        }
        else
        {
            const bool dialAbove = mDialMinimum > mVerticalMaximum;
            const double upperLowerEdge = dialAbove ? mDialMinimum : mVerticalMinimum;
            const double lowerUpperEdge = dialAbove ? mVerticalMaximum : mDialMaximum;
            const qreal top = yForValue(upperLowerEdge);
            const qreal bottom = yForValue(lowerUpperEdge);
            const qreal markerX = ladderRect.center().x();

            QPen gapPen(ChronoPulsePlotColors::Amber, 1.8);
            painter.setPen(gapPen);
            painter.drawLine(QPointF(markerX, top), QPointF(markerX, bottom));
            painter.drawLine(QPointF(markerX - 7.0, top), QPointF(markerX + 7.0, top));
            painter.drawLine(QPointF(markerX - 7.0, bottom), QPointF(markerX + 7.0, bottom));

            const double gap = upperLowerEdge - lowerUpperEdge;
            QRectF gapLabel(ladderRect.left() - 14.0,
                            (top + bottom) / 2.0 - 11.0,
                            ladderRect.width() + 28.0,
                            22.0);
            painter.fillRect(gapLabel, translucent(ChronoPulsePlotColors::PlotBg, 220));
            painter.setPen(ChronoPulsePlotColors::Amber);
            painter.drawText(gapLabel,
                             Qt::AlignCenter,
                             QStringLiteral("Gap %1 s/d").arg(gap, 0, 'f', 1));
        }
    }

    if (!mHaveDialRange && !mHaveVerticalRange)
    {
        painter.setPen(ChronoPulsePlotColors::TextMuted);
        painter.drawText(graphRect,
                         Qt::AlignCenter | Qt::TextWordWrap,
                         QStringLiteral("No stored position rate data is available."));
    }
    else
    {
        QFont keyFont = font();
        keyFont.setPointSizeF(std::max(8.0, keyFont.pointSizeF() - 1.0));
        painter.setFont(keyFont);
        painter.setPen(ChronoPulsePlotColors::TextMuted);
        painter.drawText(QRectF(dialColumn.left(), graphRect.bottom() - 24.0,
                                dialColumn.width(), 22.0),
                         Qt::AlignCenter,
                         mDialPositionLabel);
        painter.drawText(QRectF(verticalColumn.left(), graphRect.bottom() - 24.0,
                                verticalColumn.width(), 22.0),
                         Qt::AlignCenter,
                         mVerticalPositionLabel);
    }
}
