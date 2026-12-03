#include "RadarRatePlotWidget.h"

#include "ChronoPulseThemeColors.h"
#include "ChronoPulseTheme.h"
#include "RadarRatePlotGeometry.h"
#include "WatchAnalysisCommon.h"

#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr double kHalfPi = kPi / 2.0;
constexpr double kTwoPi = 2.0 * kPi;

QString displayLabelForPosition(const QVector<RadarRateValue>& values,
                                const QString& canonicalPosition)
{
    const auto it = std::find_if(
        values.cbegin(), values.cend(),
        [&canonicalPosition](const RadarRateValue& value)
        {
            return value.position.compare(canonicalPosition,
                                          Qt::CaseInsensitive) == 0;
        });
    if (it == values.cend() || it->displayLabel.trimmed().isEmpty())
        return canonicalPosition;
    return it->displayLabel;
}

QStringList positionsForValues(const QVector<RadarRateValue>& values)
{
    QStringList positions;
    for (const RadarRateValue& value : values)
    {
        const QString position = value.position.trimmed().toUpper();
        if (!position.isEmpty() && !positions.contains(position))
            positions.push_back(position);
    }
    return positions.isEmpty() ? WatchAnalysis::corePositions() : positions;
}
}

RadarRatePlotWidget::RadarRatePlotWidget(QWidget* parent)
    : QWidget(parent)
{
    setMinimumSize(330, 330);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setAttribute(Qt::WA_OpaquePaintEvent, false);
}

void RadarRatePlotWidget::setValues(const QVector<RadarRateValue>& values,
                                    double minimumAcceptableRate,
                                    double maximumAcceptableRate)
{
    mValues = values;
    mMinimumAcceptableRate = minimumAcceptableRate;
    mMaximumAcceptableRate = maximumAcceptableRate;
    update();
}

QSize RadarRatePlotWidget::minimumSizeHint() const
{
    return QSize(330, 330);
}

QVector<QPointF> RadarRatePlotWidget::dataPoints(const QPointF& center,
                                                 double plotRadius) const
{
    const QStringList positions = positionsForValues(mValues);
    QVector<QPointF> points;
    points.reserve(positions.size());

    for (int i = 0; i < positions.size(); ++i)
    {
        const QString& position = positions.at(i);
        auto it = std::find_if(mValues.cbegin(), mValues.cend(),
                               [&position](const RadarRateValue& value)
                               {
                                   return value.position == position && value.valid;
                               });
        if (it == mValues.cend())
        {
            points.push_back(QPointF(qQNaN(), qQNaN()));
            continue;
        }

        const double angle = -kHalfPi + (kTwoPi * i / positions.size());
        const double radius = WatchAnalysis::radarRateRadiusForValue(
            it->rateSecondsPerDay,
            mMinimumAcceptableRate,
            mMaximumAcceptableRate,
            plotRadius);
        points.push_back(center + QPointF(std::cos(angle) * radius,
                                         std::sin(angle) * radius));
    }
    return points;
}

void RadarRatePlotWidget::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.fillRect(rect(), ChronoPulsePlotColors::PlotBg);

    const QRectF content = rect().adjusted(34, 30, -34, -34);
    const QPointF center = content.center();
    const double plotRadius = std::max(20.0, std::min(content.width(), content.height()) / 2.0);
    const double innerLimitRadius = WatchAnalysis::radarRateRadiusForValue(
        mMinimumAcceptableRate, mMinimumAcceptableRate,
        mMaximumAcceptableRate, plotRadius);
    const double outerLimitRadius = WatchAnalysis::radarRateRadiusForValue(
        mMaximumAcceptableRate, mMinimumAcceptableRate,
        mMaximumAcceptableRate, plotRadius);

    QColor spokeColor = ChronoPulseTheme::axisLine();
    spokeColor.setAlpha(ChronoPulseTheme::isLight() ? 130 : 105);
    QColor gridColor = ChronoPulseTheme::axisLine();
    gridColor.setAlpha(ChronoPulseTheme::isLight() ? 155 : 125);
    QColor acceptableFill = ChronoPulseTheme::accentCyan();
    acceptableFill.setAlpha(ChronoPulseTheme::isLight() ? 24 : 20);
    const QColor zeroColor = ChronoPulseTheme::isLight()
        ? QColor(23, 40, 56)
        : QColor(255, 255, 255);
    const QColor red = ChronoPulsePlotColors::Red;

    painter.setPen(Qt::NoPen);
    painter.setBrush(acceptableFill);
    QPainterPath acceptableBand;
    acceptableBand.setFillRule(Qt::OddEvenFill);
    acceptableBand.addEllipse(center, outerLimitRadius, outerLimitRadius);
    acceptableBand.addEllipse(center, innerLimitRadius, innerLimitRadius);
    painter.drawPath(acceptableBand);

    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(spokeColor, 1.0));
    const QStringList positions = positionsForValues(mValues);
    QFont positionFont = font();
    positionFont.setBold(true);
    positionFont.setPointSizeF(std::max(8.0, font().pointSizeF()));
    painter.setFont(positionFont);

    for (int i = 0; i < positions.size(); ++i)
    {
        const double angle = -kHalfPi + (kTwoPi * i / positions.size());
        const QPointF edge = center + QPointF(std::cos(angle) * plotRadius,
                                              std::sin(angle) * plotRadius);
        painter.drawLine(center, edge);

        const QPointF labelPoint = center + QPointF(
            std::cos(angle) * (plotRadius + 20.0),
            std::sin(angle) * (plotRadius + 20.0));
        const QRectF labelRect(labelPoint.x() - 28.0, labelPoint.y() - 10.0, 56.0, 20.0);
        painter.setPen(ChronoPulsePlotColors::TextPrimary);
        painter.drawText(labelRect, Qt::AlignCenter,
                         displayLabelForPosition(mValues, positions.at(i)));
        painter.setPen(QPen(spokeColor, 1.0));
    }

    const QVector<double> gridValues = WatchAnalysis::radarRateGridValues(
        mMinimumAcceptableRate, mMaximumAcceptableRate);

    QFont tickFont = font();
    tickFont.setPointSizeF(std::max(7.0, font().pointSizeF() - 1.0));
    painter.setFont(tickFont);

    for (double value : gridValues)
    {
        const double radius = WatchAnalysis::radarRateRadiusForValue(
            value, mMinimumAcceptableRate, mMaximumAcceptableRate, plotRadius);
        const bool isLimit = qAbs(value - mMinimumAcceptableRate) < 1.0e-9
                          || qAbs(value - mMaximumAcceptableRate) < 1.0e-9;
        const bool isZero = qAbs(value) < 1.0e-9;

        // METAS uses 0 s/d as its minimum acceptable rate. When the zero and
        // a limit coincide, retain both meanings: a red outer stroke marks the
        // limit and the white inner stroke keeps the zero-reference ring white.
        if (isLimit && isZero)
        {
            painter.setPen(QPen(red, 4.0, Qt::SolidLine));
            painter.drawEllipse(center, radius, radius);
            painter.setPen(QPen(zeroColor, 2.0, Qt::SolidLine));
            painter.drawEllipse(center, radius, radius);
        }
        else
        {
            const QColor ringColor = isZero ? zeroColor
                                            : (isLimit ? red : gridColor);
            painter.setPen(QPen(ringColor,
                                (isLimit || isZero) ? 2.0 : 1.0,
                                (isLimit || isZero) ? Qt::SolidLine : Qt::DashLine));
            painter.drawEllipse(center, radius, radius);
        }

        const QString text = WatchAnalysis::radarRateScaleLabel(value);
        const QRectF textRect(center.x() - 30.0,
                              center.y() - radius - 18.0,
                              60.0,
                              18.0);
        painter.setPen(isZero ? zeroColor
                              : (isLimit ? red : ChronoPulsePlotColors::TextTick));
        painter.drawText(textRect, Qt::AlignCenter, text);
    }

    const QVector<QPointF> points = dataPoints(center, plotRadius);
    const WatchAnalysis::RadarRateTraceGeometry trace =
        WatchAnalysis::buildRadarRateTraceGeometry(points);
    if (!trace.path.isEmpty())
    {
        QColor traceFill = ChronoPulsePlotColors::Cyan;
        traceFill.setAlpha(ChronoPulseTheme::isLight() ? 34 : 25);
        painter.setPen(QPen(ChronoPulsePlotColors::Cyan, 2.5));
        if (trace.closed)
            painter.setBrush(traceFill);
        else
            painter.setBrush(Qt::NoBrush);
        painter.drawPath(trace.path);
    }

    painter.setBrush(ChronoPulsePlotColors::PlotBg);
    painter.setPen(QPen(ChronoPulsePlotColors::Cyan, 2.5));
    for (int index : trace.validPointIndexes)
        painter.drawEllipse(points.at(index), 4.5, 4.5);
}
