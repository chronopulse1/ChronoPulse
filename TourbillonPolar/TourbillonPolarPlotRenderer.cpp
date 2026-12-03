#include "TourbillonPolarPlotRenderer.h"

#include <QFont>
#include <QPainter>
#include <QPolygonF>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace TourbillonPolarRender {
namespace {

constexpr double kPi = 3.141592653589793238462643383279502884;
constexpr double kDegreesToRadians = kPi / 180.0;
constexpr double kFooterHeight = 22.0;
constexpr double kBottomReserve = 62.0;

struct PlotPoint
{
    double angle = 0.0;
    double value = 0.0;
};

QPointF polarPoint(const QPointF& center,
                   double radius,
                   double angleDegrees,
                   double normalizedRadius)
{
    const double rad = (angleDegrees - 90.0) * kDegreesToRadians;
    return QPointF(center.x() + radius * normalizedRadius * std::cos(rad),
                   center.y() + radius * normalizedRadius * std::sin(rad));
}

double fallbackMean(const std::vector<double>& values)
{
    if (values.empty())
        return 0.0;
    double sum = 0.0;
    for (const double value : values)
        sum += value;
    return sum / static_cast<double>(values.size());
}

const TourbillonPolar::AverageValue& averageForMetric(
    const TourbillonPolar::BinResult& bin,
    TourbillonPolar::Metric metric)
{
    switch (metric)
    {
    case TourbillonPolar::Metric::Rate: return bin.rate;
    case TourbillonPolar::Metric::BeatError: return bin.beatError;
    case TourbillonPolar::Metric::Amplitude: return bin.amplitude;
    }
    return bin.rate;
}

TourbillonPolar::AverageValue overallAverageForMetric(
    const TourbillonPolar::Analysis* analysis,
    TourbillonPolar::Metric metric)
{
    if (!analysis)
        return {};
    switch (metric)
    {
    case TourbillonPolar::Metric::Rate: return analysis->summary.xp.rate;
    case TourbillonPolar::Metric::BeatError: return analysis->summary.xp.beatError;
    case TourbillonPolar::Metric::Amplitude: return analysis->summary.xp.amplitude;
    }
    return {};
}

bool measurementValueForMetric(const TourbillonPolar::Measurement& measurement,
                               TourbillonPolar::Metric metric,
                               double* value)
{
    if (!value || !measurement.valid)
        return false;

    double candidate = 0.0;
    switch (metric)
    {
    case TourbillonPolar::Metric::Rate:
        candidate = measurement.rateSecondsPerDay;
        break;
    case TourbillonPolar::Metric::BeatError:
        candidate = measurement.beatErrorMilliseconds;
        break;
    case TourbillonPolar::Metric::Amplitude:
        candidate = measurement.amplitudeDegrees;
        if (candidate <= 0.0)
            return false;
        break;
    }
    if (!std::isfinite(candidate))
        return false;
    *value = candidate;
    return true;
}

QString metricName(TourbillonPolar::Metric metric)
{
    switch (metric)
    {
    case TourbillonPolar::Metric::Rate: return QStringLiteral("Rate");
    case TourbillonPolar::Metric::BeatError: return QStringLiteral("Beat Error");
    case TourbillonPolar::Metric::Amplitude: return QStringLiteral("Amplitude");
    }
    return QStringLiteral("Rate");
}

QString metricUnit(TourbillonPolar::Metric metric)
{
    switch (metric)
    {
    case TourbillonPolar::Metric::Rate: return QStringLiteral("s/d");
    case TourbillonPolar::Metric::BeatError: return QStringLiteral("ms");
    case TourbillonPolar::Metric::Amplitude: return QStringLiteral("°");
    }
    return QString();
}

QString plotModeName(TourbillonPolar::PlotMode mode)
{
    return mode == TourbillonPolar::PlotMode::Averaged
        ? QStringLiteral("Averaged")
        : QStringLiteral("Current + History");
}

int metricDecimals(TourbillonPolar::Metric metric)
{
    return metric == TourbillonPolar::Metric::Amplitude ? 1 : 2;
}

} // namespace

void paint(QPainter& painter,
           const QRectF& bounds,
           const Input& input,
           const Palette& palette)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.fillRect(bounds, palette.background);

    const QRectF plotArea = bounds.adjusted(72.0, 36.0, -82.0, -kBottomReserve);
    const QPointF center = plotArea.center();
    const double radius = std::max(
        20.0, std::min(plotArea.width(), plotArea.height()) / 2.0);

    std::vector<PlotPoint> points;
    std::vector<double> values;
    double currentValue = 0.0;
    bool haveCurrentValue = false;

    if (input.analysis)
    {
        if (input.plotMode == TourbillonPolar::PlotMode::Averaged)
        {
            points.reserve(input.analysis->bins.size());
            values.reserve(input.analysis->bins.size());
            for (const auto& bin : input.analysis->bins)
            {
                const auto& average = averageForMetric(bin, input.metric);
                if (!average.valid || !std::isfinite(average.value))
                    continue;
                points.push_back({bin.angleDegrees, average.value});
                values.push_back(average.value);
            }
        }
        else if (input.history)
        {
            points.reserve(input.history->size());
            values.reserve(input.history->size());
            for (const auto& sample : *input.history)
            {
                double value = 0.0;
                if (!measurementValueForMetric(sample.measurement, input.metric, &value))
                    continue;
                points.push_back({sample.angleDegrees, value});
                values.push_back(value);
                currentValue = value;
                haveCurrentValue = true;
            }
        }
    }

    double minValue = 0.0;
    double maxValue = 0.0;
    double centerValue = 0.0;
    double span = 1.0;
    const TourbillonPolar::AverageValue xp =
        overallAverageForMetric(input.analysis, input.metric);
    const bool haveScale = !values.empty();

    if (haveScale)
    {
        const auto [minIt, maxIt] = std::minmax_element(values.begin(), values.end());
        minValue = *minIt;
        maxValue = *maxIt;
        centerValue = xp.valid && std::isfinite(xp.value)
            ? xp.value : fallbackMean(values);
        span = std::max({std::fabs(minValue - centerValue),
                         std::fabs(maxValue - centerValue),
                         1.0e-9});
    }

    const auto normalizedRadius = [centerValue, span](double value) {
        return std::clamp(
            0.55 + 0.40 * (value - centerValue) / span,
            0.08, 0.95);
    };

    static constexpr std::array<double, 5> kScaleRadii{
        0.15, 0.35, 0.55, 0.75, 0.95
    };
    painter.setPen(QPen(palette.gridMajor, 1.0));
    for (const double ringRadius : kScaleRadii)
        painter.drawEllipse(center, radius * ringRadius, radius * ringRadius);

    painter.setPen(QPen(palette.gridMinor, 1.0, Qt::DashLine));
    for (int angle = 0; angle < 360; angle += 30)
        painter.drawLine(center, polarPoint(center, radius, angle, 0.95));

    QFont tickFont = painter.font();
    tickFont.setBold(false);
    tickFont.setPointSizeF(std::max(7.0, tickFont.pointSizeF() - 1.0));
    painter.setFont(tickFont);
    painter.setPen(palette.secondaryText);
    for (int angle = 30; angle < 360; angle += 30)
    {
        if (angle == 90 || angle == 180 || angle == 270)
            continue;
        const QPointF tick = polarPoint(center, radius, angle, 1.06);
        painter.drawText(QRectF(tick.x() - 18.0, tick.y() - 9.0, 36.0, 18.0),
                         Qt::AlignCenter, QString::number(angle));
    }

    if (haveScale)
    {
        painter.setPen(palette.secondaryText);
        for (const double ringRadius : kScaleRadii)
        {
            const double scaleValue = centerValue
                + ((ringRadius - 0.55) / 0.40) * span;
            const QPointF labelPoint = polarPoint(center, radius, 0.0, ringRadius);
            painter.drawText(QRectF(labelPoint.x() + 6.0,
                                    labelPoint.y() - 9.0,
                                    70.0, 18.0),
                             Qt::AlignLeft | Qt::AlignVCenter,
                             QString::number(scaleValue, 'f', metricDecimals(input.metric)));
        }
        const QPointF unitPoint = polarPoint(center, radius, 0.0, 0.95);
        painter.drawText(QRectF(unitPoint.x() + 6.0,
                                unitPoint.y() - 26.0,
                                70.0, 18.0),
                         Qt::AlignLeft | Qt::AlignVCenter, metricUnit(input.metric));
    }

    painter.setPen(palette.text);
    QFont labelFont = painter.font();
    labelFont.setBold(true);
    labelFont.setPointSizeF(std::max(8.0, labelFont.pointSizeF() + 1.0));
    painter.setFont(labelFont);
    painter.drawText(QRectF(center.x() - 30.0, center.y() - radius - 31.0, 60.0, 22.0),
                     Qt::AlignCenter, QStringLiteral("P000"));
    painter.drawText(QRectF(center.x() + radius + 10.0, center.y() - 12.0, 62.0, 24.0),
                     Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("P090"));
    painter.drawText(QRectF(center.x() - 32.0, center.y() + radius + 8.0, 64.0, 22.0),
                     Qt::AlignCenter, QStringLiteral("P180"));
    painter.drawText(QRectF(center.x() - radius - 72.0, center.y() - 12.0, 62.0, 24.0),
                     Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("P270"));

    if (points.empty())
    {
        QFont emptyFont = painter.font();
        emptyFont.setBold(false);
        painter.setFont(emptyFont);
        painter.drawText(QRectF(center.x() - radius * 0.72,
                                center.y() - 36.0,
                                radius * 1.44,
                                72.0),
                         Qt::AlignCenter | Qt::TextWordWrap,
                         QStringLiteral("Waiting for complete Tourbillon Polar measurements"));
    }
    else
    {
        QPolygonF polygon;
        polygon.reserve(static_cast<int>(points.size()) + 1);
        for (const PlotPoint& point : points)
            polygon << polarPoint(center, radius, point.angle, normalizedRadius(point.value));

        QColor historyTrace = palette.trace;
        historyTrace.setAlpha(155);
        if (polygon.size() > 1)
        {
            if (input.plotMode == TourbillonPolar::PlotMode::Averaged)
            {
                polygon << polygon.first();
                painter.setPen(QPen(palette.trace, 2.2));
            }
            else
            {
                painter.setPen(QPen(historyTrace, 1.6));
            }
            painter.setBrush(Qt::NoBrush);
            painter.drawPolyline(polygon);
        }

        if (input.plotMode == TourbillonPolar::PlotMode::CurrentWithHistory
            && haveCurrentValue)
        {
            const PlotPoint& latest = points.back();
            const QPointF currentPoint = polarPoint(
                center, radius, latest.angle, normalizedRadius(currentValue));
            painter.setPen(QPen(palette.trace, 1.5));
            painter.setBrush(palette.trace);
            painter.drawEllipse(currentPoint, 5.0, 5.0);
        }
    }

    QFont footerFont = painter.font();
    footerFont.setBold(false);
    footerFont.setPointSizeF(std::max(7.5, footerFont.pointSizeF() - 0.5));
    painter.setFont(footerFont);
    painter.setPen(palette.text);

    const QString missing = QStringLiteral("—");
    const QString unit = metricUnit(input.metric);
    const int decimals = metricDecimals(input.metric);
    const QString minText = haveScale
        ? QStringLiteral("%1 %2").arg(minValue, 0, 'f', decimals).arg(unit)
        : missing;
    const QString maxText = haveScale
        ? QStringLiteral("%1 %2").arg(maxValue, 0, 'f', decimals).arg(unit)
        : missing;
    const QString xpText = xp.valid && std::isfinite(xp.value)
        ? QStringLiteral("%1 %2").arg(xp.value, 0, 'f', decimals).arg(unit)
        : missing;

    QString footer = QStringLiteral("%1 — %2   Min: %3")
        .arg(metricName(input.metric), plotModeName(input.plotMode), minText);
    if (input.plotMode == TourbillonPolar::PlotMode::CurrentWithHistory)
    {
        const QString currentText = haveCurrentValue
            ? QStringLiteral("%1 %2").arg(currentValue, 0, 'f', decimals).arg(unit)
            : missing;
        footer += QStringLiteral("   Current: %1").arg(currentText);
    }
    footer += QStringLiteral("   Xp: %1   Max: %2").arg(xpText, maxText);

    const QRectF footerRect(bounds.left() + 8.0,
                            bounds.bottom() - kFooterHeight - 3.0,
                            bounds.width() - 16.0,
                            kFooterHeight);
    painter.drawText(footerRect, Qt::AlignCenter | Qt::AlignVCenter, footer);

    if (input.haveCurrentPhase)
    {
        const QPointF tip = polarPoint(center, radius, input.currentPhaseDegrees, 0.98);
        painter.setPen(QPen(palette.phase, 2.0));
        painter.drawLine(center, tip);
        painter.setBrush(palette.phase);
        painter.drawEllipse(tip, 4.0, 4.0);
    }

    painter.restore();
}

QImage renderImage(const QSize& size,
                   const Input& input,
                   const Palette& palette,
                   qreal devicePixelRatio)
{
    if (!size.isValid() || devicePixelRatio <= 0.0)
        return {};

    // Allocate the backing store explicitly in device pixels.  Avoid relying
    // on QSize/qreal operator overloads here so this remains unambiguous
    // across the Qt 6 versions supported by ChronoPulse.
    const QSize pixelSize(
        std::max(1, static_cast<int>(std::lround(
            size.width() * devicePixelRatio))),
        std::max(1, static_cast<int>(std::lround(
            size.height() * devicePixelRatio))));
    QImage image(pixelSize, QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(devicePixelRatio);
    image.fill(palette.background);
    QPainter painter(&image);
    paint(painter, QRectF(QPointF(0.0, 0.0), QSizeF(size)), input, palette);
    return image;
}

} // namespace TourbillonPolarRender
