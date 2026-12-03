#include "IsochronismPlotData.h"

#include "IsochronismCurveAggregator.h"
#include "IsochronismModel.h"

#include <QMap>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace
{
constexpr double kAmplitudeBinWidth = 5.0;
constexpr double kMinimumPhysicalAmplitude = 0.0;
constexpr double kMaximumPhysicalAmplitude = 360.0;
constexpr int kRawRepresentativesPerBucket = 3;

struct Bin
{
    double amplitudeSum = 0.0;
    std::vector<double> rates;
};

bool pointLess(const Isochronism::PlotPoint& left,
               const Isochronism::PlotPoint& right)
{
    if (left.amplitudeDegrees != right.amplitudeDegrees)
        return left.amplitudeDegrees < right.amplitudeDegrees;
    return left.rateSecondsPerDay < right.rateSecondsPerDay;
}

void appendUniqueIndex(QVector<qsizetype>* indices, qsizetype index)
{
    if (indices && !indices->contains(index))
        indices->push_back(index);
}

/**
 * Select actual samples on a grid anchored to the physical 0..360 degree
 * amplitude domain. The grid depends on the point budget, not on the current
 * sample count/range, so successive redraws cannot make an existing extreme
 * blink merely because its every-Nth index changed.
 */
void selectStableRawPoints(QVector<Isochronism::PlotPoint>* points,
                           int maximumPoints)
{
    if (!points || points->size() <= maximumPoints)
        return;
    if (maximumPoints <= 0)
    {
        points->clear();
        return;
    }

    const int representativesPerBucket =
        std::min(kRawRepresentativesPerBucket, maximumPoints);
    const int bucketCount = std::max(
        1, maximumPoints / representativesPerBucket);
    const double bucketWidth =
        (kMaximumPhysicalAmplitude - kMinimumPhysicalAmplitude)
        / static_cast<double>(bucketCount);

    QMap<int, QVector<qsizetype>> buckets;
    for (qsizetype index = 0; index < points->size(); ++index)
    {
        const double normalized = std::clamp(
            points->at(index).amplitudeDegrees,
            kMinimumPhysicalAmplitude,
            kMaximumPhysicalAmplitude);
        int bucket = static_cast<int>(
            std::floor((normalized - kMinimumPhysicalAmplitude) / bucketWidth));
        bucket = std::clamp(bucket, 0, bucketCount - 1);
        buckets[bucket].push_back(index);
    }

    QVector<Isochronism::PlotPoint> compact;
    compact.reserve(maximumPoints);
    for (auto bucket = buckets.cbegin(); bucket != buckets.cend(); ++bucket)
    {
        QVector<qsizetype> byRate = bucket.value();
        std::sort(byRate.begin(), byRate.end(),
                  [points](qsizetype left, qsizetype right) {
                      const Isochronism::PlotPoint& lhs = points->at(left);
                      const Isochronism::PlotPoint& rhs = points->at(right);
                      if (lhs.rateSecondsPerDay != rhs.rateSecondsPerDay)
                          return lhs.rateSecondsPerDay < rhs.rateSecondsPerDay;
                      return lhs.amplitudeDegrees < rhs.amplitudeDegrees;
                  });

        QVector<qsizetype> selected;
        selected.reserve(representativesPerBucket);
        if (representativesPerBucket == 1)
        {
            appendUniqueIndex(&selected, byRate.at(byRate.size() / 2));
        }
        else
        {
            appendUniqueIndex(&selected, byRate.constFirst());
            appendUniqueIndex(&selected, byRate.constLast());
            if (representativesPerBucket >= 3)
                appendUniqueIndex(&selected, byRate.at(byRate.size() / 2));
        }

        std::sort(selected.begin(), selected.end(),
                  [points](qsizetype left, qsizetype right) {
                      return pointLess(points->at(left), points->at(right));
                  });
        for (const qsizetype index : selected)
            compact.push_back(points->at(index));
    }

    std::sort(compact.begin(), compact.end(), pointLess);
    *points = std::move(compact);
}
} // namespace

namespace Isochronism
{

PlotData buildPlotData(const QVector<PlotPoint>& points,
                       int maximumRawPointsPerPosition)
{
    PlotData result;
    QVector<double> allAmplitudes;
    QVector<double> allRates;
    allAmplitudes.reserve(points.size());
    allRates.reserve(points.size());

    for (const char* rawPosition : kRequiredPositions)
    {
        const QString position = QString::fromLatin1(rawPosition);
        QVector<PlotPoint> values;
        for (const PlotPoint& point : points)
        {
            if (point.position.trimmed().toUpper() != position
                || !std::isfinite(point.amplitudeDegrees)
                || point.amplitudeDegrees <= kMinimumPhysicalAmplitude
                || point.amplitudeDegrees > kMaximumPhysicalAmplitude
                || !std::isfinite(point.rateSecondsPerDay))
            {
                continue;
            }
            PlotPoint normalized = point;
            normalized.position = position;
            values.push_back(normalized);
            allAmplitudes.push_back(point.amplitudeDegrees);
            allRates.push_back(point.rateSecondsPerDay);
        }
        if (values.isEmpty())
            continue;

        std::sort(values.begin(), values.end(), pointLess);

        PlotSeries series;
        series.position = position;
        series.rawPoints = values;
        selectStableRawPoints(
            &series.rawPoints, maximumRawPointsPerPosition);

        // A five-degree robust mean exposes the trend without letting one
        // isolated legacy value pull the line away from representative data.
        QMap<int, Bin> bins;
        for (const PlotPoint& value : values)
        {
            const int key = qRound(value.amplitudeDegrees / kAmplitudeBinWidth);
            Bin& bin = bins[key];
            bin.amplitudeSum += value.amplitudeDegrees;
            bin.rates.push_back(value.rateSecondsPerDay);
        }
        series.trendPoints.reserve(bins.size());
        for (auto bin = bins.cbegin(); bin != bins.cend(); ++bin)
        {
            const RobustMeanResult rate = robustMean(
                bin.value().rates, 3.5, 1.0);
            if (!rate.valid)
                continue;
            PlotPoint mean;
            mean.position = position;
            mean.amplitudeDegrees =
                bin.value().amplitudeSum
                / static_cast<double>(bin.value().rates.size());
            mean.rateSecondsPerDay = rate.value;
            series.trendPoints.push_back(mean);
        }
        result.series.push_back(std::move(series));
    }

    if (allAmplitudes.isEmpty())
        return result;

    const auto amplitudeBounds = std::minmax_element(
        allAmplitudes.cbegin(), allAmplitudes.cend());
    result.amplitudeMinimum = *amplitudeBounds.first;
    result.amplitudeMaximum = *amplitudeBounds.second;
    if (result.amplitudeMaximum - result.amplitudeMinimum < 40.0)
    {
        const double center =
            (result.amplitudeMinimum + result.amplitudeMaximum) / 2.0;
        result.amplitudeMinimum = center - 20.0;
        result.amplitudeMaximum = center + 20.0;
    }
    result.amplitudeMinimum = std::max(0.0, result.amplitudeMinimum - 5.0);
    result.amplitudeMaximum = std::min(360.0, result.amplitudeMaximum + 5.0);

    const auto rateBounds = std::minmax_element(
        allRates.cbegin(), allRates.cend());
    result.rateMinimum = *rateBounds.first;
    result.rateMaximum = *rateBounds.second;
    if (result.rateMaximum - result.rateMinimum < 16.0)
    {
        const double center =
            (result.rateMinimum + result.rateMaximum) / 2.0;
        result.rateMinimum = center - 8.0;
        result.rateMaximum = center + 8.0;
    }
    const double ratePadding = std::max(
        0.5, (result.rateMaximum - result.rateMinimum) * 0.05);
    result.rateMinimum -= ratePadding;
    result.rateMaximum += ratePadding;
    return result;
}

} // namespace Isochronism
