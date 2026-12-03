#include "RadarRatePlotGeometry.h"

#include <QtMath>

#include <algorithm>
#include <cmath>
#include <limits>

namespace WatchAnalysis
{
namespace
{
struct RateLimits
{
    double minimum = kRadarFallbackMinimumRate;
    double maximum = kRadarFallbackMaximumRate;
};

RateLimits validatedRateLimits(double minimum, double maximum)
{
    if (!std::isfinite(minimum) || !std::isfinite(maximum)
        || maximum <= minimum)
    {
        return {};
    }
    return {minimum, maximum};
}

bool finitePoint(const QPointF& point)
{
    return std::isfinite(point.x()) && std::isfinite(point.y());
}
} // namespace

double radarRateRadiusForValue(double value,
                               double minimumAcceptableRate,
                               double maximumAcceptableRate,
                               double plotRadius)
{
    if (!std::isfinite(value) || !std::isfinite(plotRadius)
        || plotRadius <= 0.0)
    {
        return std::numeric_limits<double>::quiet_NaN();
    }

    const RateLimits limits = validatedRateLimits(
        minimumAcceptableRate, maximumAcceptableRate);
    const double span = limits.maximum - limits.minimum;
    const double innerRadius = plotRadius * kRadarInnerLimitRatio;
    const double outerRadius = plotRadius * kRadarOuterLimitRatio;

    if (value < limits.minimum)
    {
        const double overflowRange = std::max(1.0, span * 0.25);
        const double ratio = std::clamp(
            (limits.minimum - value) / overflowRange, 0.0, 1.0);
        return innerRadius * (1.0 - ratio);
    }
    if (value > limits.maximum)
    {
        const double overflowRange = std::max(1.0, span * 0.25);
        const double ratio = std::clamp(
            (value - limits.maximum) / overflowRange, 0.0, 1.0);
        return outerRadius + (plotRadius - outerRadius) * ratio;
    }

    const double ratio = (value - limits.minimum) / span;
    return innerRadius + ratio * (outerRadius - innerRadius);
}

QVector<double> radarRateGridValues(double minimumAcceptableRate,
                                    double maximumAcceptableRate)
{
    const RateLimits limits = validatedRateLimits(
        minimumAcceptableRate, maximumAcceptableRate);
    const QVector<double> requested = {
        limits.minimum,
        (limits.minimum + 0.0) / 2.0,
        0.0,
        (0.0 + limits.maximum) / 2.0,
        limits.maximum
    };

    QVector<double> result;
    result.reserve(requested.size());
    for (double value : requested)
    {
        const bool duplicate = std::any_of(
            result.cbegin(), result.cend(),
            [value](double existing)
            {
                return std::abs(existing - value) < 1.0e-9;
            });
        if (!duplicate)
            result.push_back(value);
    }
    return result;
}

QString radarRateScaleLabel(double value)
{
    if (qFuzzyIsNull(value))
        return QStringLiteral("0");
    return QStringLiteral("%1%2")
        .arg(value > 0.0 ? QStringLiteral("+") : QString())
        .arg(value, 0, 'f', qAbs(value - qRound(value)) < 0.001 ? 0 : 1);
}

RadarRateTraceGeometry buildRadarRateTraceGeometry(
    const QVector<QPointF>& points)
{
    RadarRateTraceGeometry result;
    result.validPointIndexes.reserve(points.size());
    for (int index = 0; index < points.size(); ++index)
    {
        if (finitePoint(points.at(index)))
            result.validPointIndexes.push_back(index);
    }

    if (result.validPointIndexes.size() >= 3
        && result.validPointIndexes.size() == points.size())
    {
        result.path.moveTo(points.at(0));
        if (points.size() == 3)
        {
            for (int index = 1; index < points.size(); ++index)
                result.path.lineTo(points.at(index));
        }
        else
        {
            for (int index = 0; index < points.size(); ++index)
            {
                const QPointF& p0 = points.at(
                    (index - 1 + points.size()) % points.size());
                const QPointF& p1 = points.at(index);
                const QPointF& p2 = points.at((index + 1) % points.size());
                const QPointF& p3 = points.at((index + 2) % points.size());
                const QPointF control1 = p1 + (p2 - p0) / 6.0;
                const QPointF control2 = p2 - (p3 - p1) / 6.0;
                result.path.cubicTo(control1, control2, p2);
            }
        }
        result.path.closeSubpath();
        result.closed = true;
    }
    else if (result.validPointIndexes.size() >= 2)
    {
        result.path.moveTo(points.at(result.validPointIndexes.first()));
        for (int index = 1; index < result.validPointIndexes.size(); ++index)
            result.path.lineTo(points.at(result.validPointIndexes.at(index)));
    }

    return result;
}

} // namespace WatchAnalysis
