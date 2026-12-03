#include "WatchRecordsPdfReportCharts.h"

#include "ChronoAnalytics.h"
#include "DeviationDisplayModel.h"
#include "PowerReserve/PowerReserveReportPolicy.h"
#include "WatchAnalysis/RadarRatePlotGeometry.h"

#include <QFont>
#include <QMap>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QSet>
#include <QtMath>

#include <algorithm>
#include <cstddef>
#include <cmath>
#include <limits>

namespace WatchRecordsPdf
{
namespace
{
constexpr double kPi = 3.14159265358979323846;

// QPainter retains its brush, pen, font, and transforms between draw calls.
// Keeping each panel in a scoped state prevents one chart (especially its bar
// brush) from changing the background or border of the following chart.
class ScopedPainterState final
{
public:
    explicit ScopedPainterState(QPainter* painter)
        : mPainter(painter)
    {
        if (mPainter)
            mPainter->save();
    }

    ~ScopedPainterState()
    {
        if (mPainter)
            mPainter->restore();
    }

    ScopedPainterState(const ScopedPainterState&) = delete;
    ScopedPainterState& operator=(const ScopedPainterState&) = delete;

private:
    QPainter* mPainter = nullptr;
};

// Draw a whole contiguous style segment in one path. Restarting a dashed pen
// for every source edge resets its dash phase and makes dense data look solid.
// This shared helper also keeps isolated real points visible in printed charts.
class StyledTracePath final
{
public:
    StyledTracePath(QPainter& painter, const QColor& color, double width)
        : mPainter(painter), mState(&painter), mColor(color), mWidth(width) {}
    ~StyledTracePath() { gap(); }
    StyledTracePath(const StyledTracePath&) = delete;
    StyledTracePath& operator=(const StyledTracePath&) = delete;

    void add(const QPointF& point, bool provisional)
    {
        if (!mHavePrevious)
        {
            mPath.moveTo(point);
            mDashed = provisional;
        }
        else
        {
            const bool dashed = provisional || mPreviousProvisional;
            if (dashed != mDashed)
            {
                if (mPath.elementCount() > 1) flush();
                mPath = QPainterPath{};
                mPath.moveTo(mPrevious);
                mDashed = dashed;
            }
            mPath.lineTo(point);
        }
        mPrevious = point;
        mPreviousProvisional = provisional;
        mHavePrevious = true;
    }
    void gap()
    {
        flush();
        mPath = QPainterPath{};
        mHavePrevious = false;
    }
private:
    void flush()
    {
        if (mPath.elementCount() == 0) return;
        mPainter.setPen(QPen(mColor, mWidth, mDashed ? Qt::DashLine : Qt::SolidLine));
        mPainter.setBrush(Qt::NoBrush);
        if (mPath.elementCount() == 1)
            mPainter.drawEllipse(mPath.currentPosition(), mDashed ? 2.5 : 1.8, mDashed ? 2.5 : 1.8);
        else
            mPainter.drawPath(mPath);
    }
    QPainter& mPainter;
    ScopedPainterState mState;
    QColor mColor;
    double mWidth;
    QPainterPath mPath;
    QPointF mPrevious;
    bool mHavePrevious = false, mPreviousProvisional = false, mDashed = false;
};

QString canonicalPosition(const QString& value)
{
    return value.trimmed().toUpper();
}

QStringList orderedPositions(const QSet<QString>& positions)
{
    static const QStringList canonicalOrder = {
        QStringLiteral("DU"), QStringLiteral("DD"), QStringLiteral("CL"),
        QStringLiteral("CD-"), QStringLiteral("CD"), QStringLiteral("CD+"),
        QStringLiteral("CR"), QStringLiteral("CU+"), QStringLiteral("CU"),
        QStringLiteral("CU-")
    };
    QStringList result;
    for (const QString& position : canonicalOrder)
    {
        if (positions.contains(position))
            result.push_back(position);
    }
    QStringList additional;
    for (const QString& position : positions)
    {
        if (!canonicalOrder.contains(position))
            additional.push_back(position);
    }
    additional.sort(Qt::CaseInsensitive);
    result.append(additional);
    return result;
}

QColor positionColor(int index)
{
    static const QColor colors[] = {
        QColor(QStringLiteral("#0072B2")), QColor(QStringLiteral("#D55E00")),
        QColor(QStringLiteral("#009E73")), QColor(QStringLiteral("#CC79A7")),
        QColor(QStringLiteral("#E69F00")), QColor(QStringLiteral("#56B4E9")),
        QColor(QStringLiteral("#7A3E9D")), QColor(QStringLiteral("#6B8E23")),
        QColor(QStringLiteral("#B22222")), QColor(QStringLiteral("#4D4D4D"))
    };
    return colors[index % (sizeof(colors) / sizeof(colors[0]))];
}

QColor isoPositionColor(const QString& position)
{
    const QString canonical = position.trimmed().toUpper();
    for (std::size_t index = 0;
         index < Isochronism::kRequiredPositions.size(); ++index)
    {
        if (canonical == QString::fromLatin1(
                Isochronism::kRequiredPositions.at(index)))
        {
            return positionColor(static_cast<int>(index));
        }
    }
    return positionColor(0);
}

double traceValue(const WatchPositionTraceSample& sample, int metric)
{
    switch (metric)
    {
        case 0: return sample.rateSecondsPerDay;
        case 1: return sample.beatErrorMilliseconds;
        case 2: return sample.amplitudeDegrees;
        default: return std::numeric_limits<double>::quiet_NaN();
    }
}

void drawTitle(QPainter* painter, const QString& title)
{
    painter->setPen(QColor(QStringLiteral("#17324D")));
    painter->setFont(QFont(QStringLiteral("Sans Serif"), 20, QFont::Bold));
    painter->drawText(QRectF(60.0, 20.0, 1680.0, 42.0),
                      Qt::AlignLeft | Qt::AlignVCenter, title);
}

QPointF isoPointToPixel(const Isochronism::PlotPoint& point,
                        const Isochronism::PlotData& data,
                        const QRectF& plot)
{
    const double amplitudeSpan = std::max(
        data.amplitudeMaximum - data.amplitudeMinimum,
        std::numeric_limits<double>::epsilon());
    const double rateSpan = std::max(
        data.rateMaximum - data.rateMinimum,
        std::numeric_limits<double>::epsilon());
    return QPointF(
        plot.left()
            + ((point.amplitudeDegrees - data.amplitudeMinimum) / amplitudeSpan)
                * plot.width(),
        plot.bottom()
            - ((point.rateSecondsPerDay - data.rateMinimum) / rateSpan)
                * plot.height());
}

void drawTracePanel(QPainter* painter,
                    const QRectF& panel,
                    const QVector<WatchPositionTraceSample>& samples,
                    const QStringList& positions,
                    int metric,
                    const QString& title,
                    const QString& unit)
{
    double minimum = std::numeric_limits<double>::infinity();
    double maximum = -std::numeric_limits<double>::infinity();
    double maximumSeconds = 0.0;
    for (const WatchPositionTraceSample& sample : samples)
    {
        const double value = traceValue(sample, metric);
        if (!std::isfinite(value))
            continue;
        minimum = std::min(minimum, value);
        maximum = std::max(maximum, value);
        maximumSeconds = std::max(
            maximumSeconds, qMax<qint64>(0, sample.elapsedMilliseconds) / 1000.0);
    }

    painter->setPen(QColor(QStringLiteral("#27364A")));
    painter->setFont(QFont(QStringLiteral("Sans Serif"), 15, QFont::DemiBold));
    painter->drawText(QRectF(panel.left(), panel.top() - 34.0,
                             panel.width(), 28.0),
                      Qt::AlignLeft | Qt::AlignVCenter,
                      QStringLiteral("%1 (%2)").arg(title, unit));
    painter->fillRect(panel, Qt::white);
    painter->setPen(QPen(QColor(QStringLiteral("#B9C5D3")), 2.0));
    painter->drawRect(panel);
    if (!std::isfinite(minimum) || !std::isfinite(maximum))
    {
        painter->setPen(QColor(QStringLiteral("#66788A")));
        painter->drawText(panel, Qt::AlignCenter, QStringLiteral("No samples"));
        return;
    }

    const double minimumSpan = metric == 0 ? 1.0 : (metric == 1 ? 0.1 : 5.0);
    double span = std::max(maximum - minimum, minimumSpan);
    const double midpoint = (minimum + maximum) / 2.0;
    minimum = midpoint - span * 0.6;
    maximum = midpoint + span * 0.6;
    span = maximum - minimum;
    maximumSeconds = std::max(1.0, maximumSeconds);

    painter->setFont(QFont(QStringLiteral("Sans Serif"), 10));
    for (int tick = 0; tick <= 4; ++tick)
    {
        const double ratio = tick / 4.0;
        const double x = panel.left() + ratio * panel.width();
        const double y = panel.bottom() - ratio * panel.height();
        painter->setPen(QPen(QColor(QStringLiteral("#E2E8F0")), 1.0));
        painter->drawLine(QPointF(x, panel.top()), QPointF(x, panel.bottom()));
        painter->drawLine(QPointF(panel.left(), y), QPointF(panel.right(), y));
        painter->setPen(QColor(QStringLiteral("#526273")));
        painter->drawText(QRectF(x - 45.0, panel.bottom() + 4.0, 90.0, 24.0),
                          Qt::AlignHCenter | Qt::AlignTop,
                          QString::number(ratio * maximumSeconds, 'f', 0));
        painter->drawText(QRectF(panel.left() - 105.0, y - 12.0, 95.0, 24.0),
                          Qt::AlignRight | Qt::AlignVCenter,
                          QString::number(minimum + ratio * span,
                                          'f', metric == 1 ? 2 : 1));
    }

    QMap<qint64, QVector<const WatchPositionTraceSample*>> captures;
    for (const WatchPositionTraceSample& sample : samples)
        captures[sample.positionTestId].push_back(&sample);
    painter->setRenderHint(QPainter::Antialiasing, true);
    for (auto capture = captures.cbegin(); capture != captures.cend(); ++capture)
    {
        const QVector<const WatchPositionTraceSample*>& values = capture.value();
        if (values.isEmpty())
            continue;
        const int colorIndex = qMax(
            0, positions.indexOf(canonicalPosition(values.constFirst()->position)));
        StyledTracePath curve(*painter, positionColor(colorIndex), 2.5);
        for (const WatchPositionTraceSample* sample : values)
        {
            const double value = traceValue(*sample, metric);
            if (!std::isfinite(value)) { curve.gap(); continue; }
            const double seconds = qMax<qint64>(0, sample->elapsedMilliseconds) / 1000.0;
            curve.add(QPointF(panel.left() + seconds / maximumSeconds * panel.width(),
                panel.bottom() - (value - minimum) / span * panel.height()), sample->provisional);
        }
    }
    painter->setPen(QColor(QStringLiteral("#526273")));
    painter->drawText(QRectF(panel.left(), panel.bottom() + 27.0,
                             panel.width(), 24.0),
                      Qt::AlignHCenter | Qt::AlignTop,
                      QStringLiteral("Elapsed time (seconds)"));
}

double histogramX(double value,
                  double minimum,
                  double span,
                  const QRectF& panel)
{
    return panel.left() + ((value - minimum) / span) * panel.width();
}

void drawHistogramSeries(QPainter* painter,
                         const QRectF& panel,
                         const chrono::DeviationDisplaySeries& series,
                         double sourceWidth,
                         double minimum,
                         double span,
                         double maximumCount,
                         const QColor& color)
{
    if (sourceWidth <= 0.0 || maximumCount <= 0.0)
        return;

    const double barWidth = qMax(
        1.0, (sourceWidth / span) * panel.width() - 1.0);
    painter->setPen(Qt::NoPen);
    painter->setBrush(color);
    for (std::size_t index = 0; index < series.centers.size(); ++index)
    {
        const double count = series.counts[index];
        const double height = panel.height() * count / maximumCount;
        const double center = histogramX(
            series.centers[index], minimum, span, panel);
        painter->drawRect(QRectF(center - 0.5 * barWidth,
                                 panel.bottom() - height,
                                 barWidth,
                                 height));
    }
}

void drawHistogramPanel(QPainter* painter,
                        const QRectF& panel,
                        const QVector<double>& input,
                        double sourceBinWidth,
                        const QString& title,
                        const QString& unit,
                        int valueDecimals,
                        int sigmaDecimals)
{
    ScopedPainterState panelState(painter);

    chrono::DeviationStats stats;
    chrono::resetDeviationStats(stats, sourceBinWidth);
    for (double value : input)
        chrono::addDeviationSample(stats, value);

    painter->setFont(QFont(QStringLiteral("Sans Serif"), 15, QFont::DemiBold));
    painter->setPen(QColor(QStringLiteral("#27364A")));
    painter->drawText(QRectF(panel.left(), panel.top() - 35.0,
                             panel.width(), 28.0),
                      Qt::AlignLeft | Qt::AlignVCenter,
                      QStringLiteral("%1 (%2)").arg(title, unit));
    painter->fillRect(panel, Qt::white);
    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(QColor(QStringLiteral("#B9C5D3")), 2.0));
    painter->drawRect(panel);
    if (stats.n <= 0 || stats.bins.empty())
    {
        painter->setPen(QColor(QStringLiteral("#66788A")));
        painter->drawText(panel, Qt::AlignCenter, QStringLiteral("No samples"));
        return;
    }

    constexpr int kTargetHistogramBarCount = 36;
    constexpr int kMaximumUncombinedBarCount = 48;
    const chrono::DeviationDisplayBars bars =
        chrono::buildDeviationDisplayBars(
            stats,
            kTargetHistogramBarCount,
            kMaximumUncombinedBarCount);
    const double displayBinWidth = bars.bar_width;

    const double observedSpan = std::max(0.0, stats.max - stats.min);
    const double midpoint = 0.5 * (stats.min + stats.max);
    double minimum = stats.min;
    double maximum = stats.max;
    if (observedSpan <= std::numeric_limits<double>::epsilon())
    {
        minimum = midpoint - 2.0 * displayBinWidth;
        maximum = midpoint + 2.0 * displayBinWidth;
    }
    const double padding = std::max(displayBinWidth, observedSpan * 0.06);
    minimum -= padding;
    maximum += padding;
    const double span = std::max(
        maximum - minimum, std::numeric_limits<double>::epsilon());
    const double displayMaximumCount =
        std::max(1, bars.maximum_count) * 1.35;

    const QColor inSigmaColor(QStringLiteral("#9FB2C6"));
    const QColor outsideSigmaColor(QStringLiteral("#52606E"));
    drawHistogramSeries(painter, panel, bars.in_band,
                        bars.bar_width, minimum, span,
                        displayMaximumCount, inSigmaColor);
    drawHistogramSeries(painter, panel, bars.out_of_band,
                        bars.bar_width, minimum, span,
                        displayMaximumCount, outsideSigmaColor);

    const double meanX = histogramX(stats.mean, minimum, span, panel);
    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(QColor(QStringLiteral("#5C91B6")),
                         2.0, Qt::DashLine));
    painter->drawLine(QPointF(meanX, panel.top()),
                      QPointF(meanX, panel.bottom()));

    painter->setPen(QColor(QStringLiteral("#526273")));
    painter->setFont(QFont(QStringLiteral("Sans Serif"), 10));
    for (int tick = 0; tick <= 4; ++tick)
    {
        const double ratio = tick / 4.0;
        painter->drawText(
            QRectF(panel.left() + ratio * panel.width() - 55.0,
                   panel.bottom() + 5.0, 110.0, 25.0),
            Qt::AlignHCenter | Qt::AlignTop,
            QString::number(minimum + ratio * span, 'f', valueDecimals));
    }

    painter->setFont(QFont(QStringLiteral("Sans Serif"), 12, QFont::Bold));
    painter->setPen(QColor(QStringLiteral("#5C91B6")));
    painter->drawText(QRectF(panel.left() + 14.0, panel.top() + 8.0,
                             460.0, 32.0),
                      Qt::AlignLeft | Qt::AlignVCenter,
                      QStringLiteral("avg %1")
                          .arg(stats.mean, 0, 'f', valueDecimals));

    const QRectF sigmaBox(panel.right() - 410.0, panel.top() + 8.0,
                          390.0, 34.0);
    painter->setPen(QPen(QColor(QStringLiteral("#B9C5D3")), 1.0));
    painter->setBrush(inSigmaColor);
    painter->drawRoundedRect(sigmaBox, 3.0, 3.0);
    painter->setPen(QColor(QStringLiteral("#16273A")));
    painter->drawText(sigmaBox.adjusted(10.0, 0.0, -10.0, 0.0),
                      Qt::AlignRight | Qt::AlignVCenter,
                      QStringLiteral("\u03c3 %1    n = %2")
                          .arg(stats.sigma, 0, 'f', sigmaDecimals)
                          .arg(static_cast<qlonglong>(stats.n)));

    painter->setFont(QFont(QStringLiteral("Sans Serif"), 10, QFont::DemiBold));
    painter->setPen(QColor(QStringLiteral("#5C91B6")));
    painter->drawText(QRectF(panel.left() + 10.0, panel.bottom() - 30.0,
                             230.0, 24.0),
                      Qt::AlignLeft | Qt::AlignVCenter,
                      QStringLiteral("min %1")
                          .arg(stats.min, 0, 'f', valueDecimals));
    painter->drawText(QRectF(panel.right() - 240.0, panel.bottom() - 30.0,
                             230.0, 24.0),
                      Qt::AlignRight | Qt::AlignVCenter,
                      QStringLiteral("max %1")
                          .arg(stats.max, 0, 'f', valueDecimals));
}
} // namespace

QImage renderTraceDisplay(
    const QVector<WatchPositionTraceSample>& samples,
    WatchAnalysis::PositionNomenclature nomenclature,
    const QString& title)
{
    QImage image(1800, 1160, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    drawTitle(&painter, title);

    QSet<QString> positionSet;
    for (const WatchPositionTraceSample& sample : samples)
        positionSet.insert(canonicalPosition(sample.position));
    const QStringList positions = orderedPositions(positionSet);
    painter.setFont(QFont(QStringLiteral("Sans Serif"), 11));
    double legendX = 60.0;
    double legendY = 72.0;
    for (int index = 0; index < positions.size(); ++index)
    {
        const QString label = WatchAnalysis::shortPositionName(
            positions.at(index), nomenclature);
        const double width = 42.0 + painter.fontMetrics().horizontalAdvance(label);
        if (legendX + width > 1735.0)
        {
            legendX = 60.0;
            legendY += 28.0;
        }
        painter.fillRect(QRectF(legendX, legendY + 5.0, 24.0, 5.0),
                         positionColor(index));
        painter.setPen(QColor(QStringLiteral("#34495E")));
        painter.drawText(QRectF(legendX + 30.0, legendY - 3.0,
                                width - 30.0, 22.0),
                         Qt::AlignLeft | Qt::AlignVCenter, label);
        legendX += width + 18.0;
    }

    painter.setPen(QColor(QStringLiteral("#526273")));
    painter.drawText(QRectF(60.0, legendY + 18.0, 1680.0, 24.0), Qt::AlignLeft,
        QStringLiteral("Solid: complete    Dashed: warm-up (provisional)    Gaps: no usable reading"));
    const double firstPanelTop = legendY + 68.0;
    const double panelHeight = 250.0;
    const double panelGap = 92.0;
    const QRectF panel(135.0, firstPanelTop, 1600.0, panelHeight);
    drawTracePanel(&painter, panel, samples, positions, 0,
                   QStringLiteral("Rate Error"), QStringLiteral("s/day"));
    drawTracePanel(&painter, panel.translated(0.0, panelHeight + panelGap),
                   samples, positions, 1,
                   QStringLiteral("Beat Error"), QStringLiteral("ms"));
    drawTracePanel(&painter, panel.translated(0.0, 2.0 * (panelHeight + panelGap)),
                   samples, positions, 2,
                   QStringLiteral("Amplitude"), QStringLiteral("degrees"));
    return image;
}

QImage renderIsochronismCurve(
    const QVector<Isochronism::PlotPoint>& points,
    WatchAnalysis::PositionNomenclature nomenclature)
{
    QImage image(1800, 1160, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    drawTitle(&painter, QStringLiteral("Isochronism - Rate vs Amplitude"));

    const Isochronism::PlotData data = Isochronism::buildPlotData(points);
    const QRectF plot(155.0, 155.0, 1510.0, 845.0);
    painter.fillRect(plot, Qt::white);
    painter.setPen(QPen(QColor(QStringLiteral("#9FB2C6")), 2.0));
    painter.drawRect(plot);

    painter.setFont(QFont(QStringLiteral("Sans Serif"), 11));
    for (int tick = 0; tick <= 5; ++tick)
    {
        const double ratio = tick / 5.0;
        const double x = plot.left() + ratio * plot.width();
        const double y = plot.bottom() - ratio * plot.height();
        painter.setPen(QPen(QColor(QStringLiteral("#DFE7ED")), 1.0));
        painter.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
        painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));

        painter.setPen(QColor(QStringLiteral("#526273")));
        painter.drawText(
            QRectF(x - 60.0, plot.bottom() + 6.0, 120.0, 28.0),
            Qt::AlignHCenter | Qt::AlignTop,
            QString::number(
                data.amplitudeMinimum
                    + ratio * (data.amplitudeMaximum - data.amplitudeMinimum),
                'f', 0));
        painter.drawText(
            QRectF(plot.left() - 125.0, y - 15.0, 110.0, 30.0),
            Qt::AlignRight | Qt::AlignVCenter,
            QString::number(
                data.rateMinimum
                    + ratio * (data.rateMaximum - data.rateMinimum),
                'f', 1));
    }

    if (data.rateMinimum <= 0.0 && data.rateMaximum >= 0.0)
    {
        Isochronism::PlotPoint zero;
        zero.amplitudeDegrees = data.amplitudeMinimum;
        zero.rateSecondsPerDay = 0.0;
        const double zeroY = isoPointToPixel(zero, data, plot).y();
        painter.setPen(QPen(QColor(QStringLiteral("#17324D")),
                            2.0, Qt::DashLine));
        painter.drawLine(QPointF(plot.left(), zeroY),
                         QPointF(plot.right(), zeroY));
    }

    painter.save();
    painter.setClipRect(plot.adjusted(-2.0, -2.0, 2.0, 2.0));
    for (int seriesIndex = 0; seriesIndex < data.series.size(); ++seriesIndex)
    {
        const Isochronism::PlotSeries& series = data.series.at(seriesIndex);
        const QColor color = isoPositionColor(series.position);
        QColor rawColor = color;
        rawColor.setAlpha(105);
        painter.setPen(Qt::NoPen);
        painter.setBrush(rawColor);
        for (const Isochronism::PlotPoint& point : series.rawPoints)
            painter.drawEllipse(isoPointToPixel(point, data, plot), 3.5, 3.5);

        QPainterPath trend;
        bool started = false;
        for (const Isochronism::PlotPoint& point : series.trendPoints)
        {
            const QPointF pixel = isoPointToPixel(point, data, plot);
            if (started)
                trend.lineTo(pixel);
            else
            {
                trend.moveTo(pixel);
                started = true;
            }
        }
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(color, 4.0));
        painter.drawPath(trend);
        painter.setBrush(Qt::white);
        for (const Isochronism::PlotPoint& point : series.trendPoints)
            painter.drawEllipse(isoPointToPixel(point, data, plot), 6.0, 6.0);
    }
    painter.restore();

    painter.setFont(QFont(QStringLiteral("Sans Serif"), 11));
    double legendX = plot.left();
    for (int seriesIndex = 0; seriesIndex < data.series.size(); ++seriesIndex)
    {
        const Isochronism::PlotSeries& series = data.series.at(seriesIndex);
        const QString label = WatchAnalysis::shortPositionName(
            series.position, nomenclature);
        const double itemWidth =
            52.0 + painter.fontMetrics().horizontalAdvance(label);
        painter.setPen(QPen(isoPositionColor(series.position), 4.0));
        painter.drawLine(QPointF(legendX, 104.0),
                         QPointF(legendX + 30.0, 104.0));
        painter.setPen(QColor(QStringLiteral("#34495E")));
        painter.drawText(
            QRectF(legendX + 38.0, 89.0, itemWidth - 38.0, 30.0),
            Qt::AlignLeft | Qt::AlignVCenter, label);
        legendX += itemWidth + 24.0;
    }

    if (data.series.isEmpty())
    {
        painter.setPen(QColor(QStringLiteral("#66788A")));
        painter.setFont(QFont(QStringLiteral("Sans Serif"), 16));
        painter.drawText(plot, Qt::AlignCenter,
                         QStringLiteral("No ISO curve samples"));
    }

    painter.setPen(QColor(QStringLiteral("#27364A")));
    painter.setFont(QFont(QStringLiteral("Sans Serif"), 13, QFont::DemiBold));
    painter.drawText(
        QRectF(plot.left(), 1045.0, plot.width(), 36.0),
        Qt::AlignHCenter | Qt::AlignTop,
        QStringLiteral("Amplitude (degrees)"));
    painter.save();
    painter.translate(38.0, plot.center().y());
    painter.rotate(-90.0);
    painter.drawText(QRectF(-250.0, -20.0, 500.0, 40.0),
                     Qt::AlignCenter, QStringLiteral("Rate (s/day)"));
    painter.restore();
    return image;
}

QVector<WatchPositionTraceSample> traceSamplesForPosition(
    const QVector<WatchPositionTraceSample>& samples,
    const QString& position)
{
    QVector<WatchPositionTraceSample> result;
    const QString wanted = canonicalPosition(position);
    for (const WatchPositionTraceSample& sample : samples)
    {
        if (canonicalPosition(sample.position) == wanted)
            result.push_back(sample);
    }
    return result;
}

QImage renderDeviationDisplay(const QVector<WatchMeasurementSample>& samples,
                              const QString& positionLabel)
{
    QVector<double> rates;
    QVector<double> amplitudes;
    rates.reserve(samples.size());
    amplitudes.reserve(samples.size());
    for (const WatchMeasurementSample& sample : samples)
    {
        rates.push_back(sample.rateSecondsPerDay);
        amplitudes.push_back(sample.amplitudeDegrees);
    }

    QImage image(1800, 1160, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    drawTitle(&painter, QStringLiteral("Deviation - %1").arg(positionLabel));
    drawHistogramPanel(&painter, QRectF(130.0, 150.0, 1600.0, 380.0),
                       rates, chrono::kDeviationRateBinWidth,
                       QStringLiteral("Rate distribution"),
                       QStringLiteral("s/day"), 2, 1);
    drawHistogramPanel(&painter, QRectF(130.0, 690.0, 1600.0, 380.0),
                       amplitudes, chrono::kDeviationAmplitudeBinWidth,
                       QStringLiteral("Amplitude distribution"),
                       QStringLiteral("degrees"), 1, 1);
    return image;
}

QImage renderRadarDisplay(
    const QVector<PositionResult>& positions,
    const QStringList& expectedPositions,
    WatchAnalysis::PositionNomenclature nomenclature,
    double minimumAcceptableRate,
    double maximumAcceptableRate)
{
    QImage image(1800, 1160, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    drawTitle(&painter, QStringLiteral("Radar Rate Display"));

    const bool validLimits = std::isfinite(minimumAcceptableRate)
        && std::isfinite(maximumAcceptableRate)
        && maximumAcceptableRate > minimumAcceptableRate;
    const double minimumRate = validLimits
        ? minimumAcceptableRate
        : WatchAnalysis::kRadarFallbackMinimumRate;
    const double maximumRate = validLimits
        ? maximumAcceptableRate
        : WatchAnalysis::kRadarFallbackMaximumRate;

    QStringList plotPositions;
    const auto appendPosition = [&plotPositions](const QString& value)
    {
        const QString canonical = canonicalPosition(value);
        if (!canonical.isEmpty() && !plotPositions.contains(canonical))
            plotPositions.push_back(canonical);
    };
    for (const QString& position : expectedPositions)
        appendPosition(position);
    if (plotPositions.isEmpty())
    {
        for (const PositionResult& position : positions)
            appendPosition(position.position);
    }
    if (plotPositions.isEmpty())
    {
        painter.setPen(QColor(QStringLiteral("#526273")));
        painter.drawText(QRectF(0.0, 100.0,
                                image.width(), image.height() - 100.0),
                         Qt::AlignCenter,
                         QStringLiteral("No position means"));
        return image;
    }

    const QPointF center(900.0, 580.0);
    const double plotRadius = 390.0;
    const double innerLimitRadius = WatchAnalysis::radarRateRadiusForValue(
        minimumRate, minimumRate, maximumRate, plotRadius);
    const double outerLimitRadius = WatchAnalysis::radarRateRadiusForValue(
        maximumRate, minimumRate, maximumRate, plotRadius);

    const QColor spokeColor(QStringLiteral("#9FB2C6"));
    const QColor gridColor(QStringLiteral("#B8C8D6"));
    const QColor acceptableFill(39, 167, 216, 22);
    const QColor zeroColor(QStringLiteral("#17324D"));
    const QColor limitColor(QStringLiteral("#D1495B"));
    const QColor traceColor(QStringLiteral("#007EA8"));
    const QColor textColor(QStringLiteral("#34495E"));

    painter.setPen(Qt::NoPen);
    painter.setBrush(acceptableFill);
    QPainterPath acceptableBand;
    acceptableBand.setFillRule(Qt::OddEvenFill);
    acceptableBand.addEllipse(center, outerLimitRadius, outerLimitRadius);
    acceptableBand.addEllipse(center, innerLimitRadius, innerLimitRadius);
    painter.drawPath(acceptableBand);

    QVector<QPointF> dataPoints;
    dataPoints.reserve(plotPositions.size());
    painter.setFont(QFont(QStringLiteral("Sans Serif"), 11, QFont::DemiBold));
    for (int index = 0; index < plotPositions.size(); ++index)
    {
        const QString& canonical = plotPositions.at(index);
        const double angle = -kPi / 2.0
            + 2.0 * kPi * index / static_cast<double>(plotPositions.size());
        const QPointF direction(std::cos(angle), std::sin(angle));

        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(spokeColor, 2.0));
        painter.drawLine(center, center + direction * plotRadius);

        const QPointF labelPoint = center
            + direction * (plotRadius + 60.0);
        painter.setPen(textColor);
        painter.drawText(QRectF(labelPoint.x() - 70.0,
                                labelPoint.y() - 20.0,
                                140.0, 40.0),
                         Qt::AlignCenter,
                         WatchAnalysis::shortPositionName(
                             canonical, nomenclature));

        const auto result = std::find_if(
            positions.cbegin(), positions.cend(),
            [&canonical](const PositionResult& position)
            {
                return canonicalPosition(position.position) == canonical
                    && std::isfinite(position.averageRateSecondsPerDay);
            });
        if (result == positions.cend())
        {
            dataPoints.push_back(QPointF(qQNaN(), qQNaN()));
            continue;
        }

        const double dataRadius = WatchAnalysis::radarRateRadiusForValue(
            result->averageRateSecondsPerDay,
            minimumRate, maximumRate, plotRadius);
        dataPoints.push_back(center + direction * dataRadius);
    }

    painter.setFont(QFont(QStringLiteral("Sans Serif"), 10));
    const QVector<double> gridValues = WatchAnalysis::radarRateGridValues(
        minimumRate, maximumRate);
    for (double value : gridValues)
    {
        const double radius = WatchAnalysis::radarRateRadiusForValue(
            value, minimumRate, maximumRate, plotRadius);
        const bool isLimit = std::abs(value - minimumRate) < 1.0e-9
                          || std::abs(value - maximumRate) < 1.0e-9;
        const bool isZero = std::abs(value) < 1.0e-9;

        painter.setBrush(Qt::NoBrush);
        if (isLimit && isZero)
        {
            painter.setPen(QPen(limitColor, 6.0, Qt::SolidLine));
            painter.drawEllipse(center, radius, radius);
            painter.setPen(QPen(zeroColor, 3.0, Qt::SolidLine));
            painter.drawEllipse(center, radius, radius);
        }
        else
        {
            const QColor ringColor = isZero ? zeroColor
                                            : (isLimit ? limitColor : gridColor);
            painter.setPen(QPen(ringColor,
                                (isLimit || isZero) ? 3.0 : 2.0,
                                (isLimit || isZero)
                                    ? Qt::SolidLine : Qt::DashLine));
            painter.drawEllipse(center, radius, radius);
        }

        painter.setPen(isZero ? zeroColor
                              : (isLimit ? limitColor : textColor));
        painter.drawText(QRectF(center.x() - 55.0,
                                center.y() - radius - 30.0,
                                110.0, 24.0),
                         Qt::AlignCenter,
                         WatchAnalysis::radarRateScaleLabel(value));
    }

    const WatchAnalysis::RadarRateTraceGeometry trace =
        WatchAnalysis::buildRadarRateTraceGeometry(dataPoints);
    if (!trace.path.isEmpty())
    {
        painter.setPen(QPen(traceColor, 5.0));
        if (trace.closed)
            painter.setBrush(QColor(0, 126, 168, 40));
        else
            painter.setBrush(Qt::NoBrush);
        painter.drawPath(trace.path);
    }

    painter.setBrush(Qt::white);
    painter.setPen(QPen(traceColor, 5.0));
    for (int index : trace.validPointIndexes)
        painter.drawEllipse(dataPoints.at(index), 8.0, 8.0);

    painter.setPen(QColor(QStringLiteral("#526273")));
    painter.setFont(QFont(QStringLiteral("Sans Serif"), 10));
    painter.drawText(
        QRectF(260.0, 1065.0, 1280.0, 30.0),
        Qt::AlignCenter,
        QStringLiteral(
            "Absolute rate scale   Cyan: average rate by position   "
            "Dark: zero rate   Red: watch-type rate limits"));
    painter.drawText(
        QRectF(550.0, 1095.0, 700.0, 28.0),
        Qt::AlignCenter,
        QStringLiteral("Acceptable range: %1 to %2 s/day")
            .arg(WatchAnalysis::radarRateScaleLabel(minimumRate),
                 WatchAnalysis::radarRateScaleLabel(maximumRate)));
    return image;
}

namespace
{
struct PowerReserveChartLayout
{
    static constexpr int width = 1800;
    static constexpr int height = 1420;
    static constexpr int tickIntervals = 4;

    static QRectF panel(int index)
    {
        return QRectF(145, 135 + 415 * index, 1510, 280);
    }
};

struct PowerReserveMetric
{
    const char* title;
    double PowerReserve::Point::*value;
    double minimumSpan;
};

struct PowerReserveValueRange
{
    double low;
    double high;
    bool haveData;
};

const QColor powerReserveExpectedColor(QStringLiteral("#D97706"));
const QColor powerReserveStoppedColor(QStringLiteral("#B91C1C"));

double powerReserveElapsedExtent(const PowerReserve::Run& run,
                                 const std::vector<PowerReserve::Point>& points)
{
    double extent = std::max(1.0, run.elapsedMilliseconds / 1000.0);
    for (const auto& point : points)
        extent = std::max(extent, point.milliseconds / 1000.0);
    return extent;
}

PowerReserveValueRange powerReserveValueRange(
    const std::vector<PowerReserve::Point>& points, const PowerReserveMetric& metric)
{
    double low = std::numeric_limits<double>::infinity();
    double high = -std::numeric_limits<double>::infinity();
    for (const auto& point : points)
    {
        const double value = point.*metric.value;
        if (std::isfinite(value))
        {
            low = std::min(low, value);
            high = std::max(high, value);
        }
    }
    const bool haveData = std::isfinite(low) && std::isfinite(high);
    if (!haveData)
    {
        low = 0;
        high = 1;
    }
    const double padding = std::max(high - low, metric.minimumSpan) * 0.1;
    return {low - padding, high + padding, haveData};
}

void drawPowerReserveAxes(QPainter& painter, const QRectF& panel,
                          const PowerReserveValueRange& range, double extent,
                          const char* title)
{
    painter.setFont(QFont(QStringLiteral("Sans Serif"), 16, QFont::DemiBold));
    painter.setPen(QColor(QStringLiteral("#27364A")));
    painter.drawText(QRectF(panel.left(), panel.top() - 40, panel.width(), 30),
                     Qt::AlignLeft | Qt::AlignVCenter, QString::fromLatin1(title));
    painter.setFont(QFont(QStringLiteral("Sans Serif"), 11));
    for (int tick = 0; tick <= PowerReserveChartLayout::tickIntervals; ++tick)
    {
        const double ratio = tick / static_cast<double>(PowerReserveChartLayout::tickIntervals);
        const double x = panel.left() + ratio * panel.width();
        const double y = panel.bottom() - ratio * panel.height();
        painter.setPen(QPen(QColor(QStringLiteral("#E2E8F0")), 1));
        painter.drawLine(QPointF(x, panel.top()), QPointF(x, panel.bottom()));
        painter.drawLine(QPointF(panel.left(), y), QPointF(panel.right(), y));
        painter.setPen(QColor(QStringLiteral("#526273")));
        painter.drawText(QRectF(x - 65, panel.bottom() + 5, 130, 26),
                         Qt::AlignHCenter, QString::number(ratio * extent / 3600.0, 'g', 4));
        painter.drawText(QRectF(10, y - 13, 125, 26), Qt::AlignRight | Qt::AlignVCenter,
                         QString::number(range.low + ratio * (range.high - range.low), 'g', 5));
    }
    painter.setPen(QPen(QColor(QStringLiteral("#B9C5D3")), 2));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(panel);
    painter.drawText(QRectF(panel.left(), panel.bottom() + 35, panel.width(), 26),
                     Qt::AlignHCenter, QStringLiteral("Elapsed time from Start (hours)"));
}

void drawPowerReserveCurve(QPainter& painter, const QRectF& panel,
                           const std::vector<PowerReserve::Point>& points,
                           const PowerReserveMetric& metric,
                           const PowerReserveValueRange& range, double extent)
{
    StyledTracePath curve(painter, QColor(QStringLiteral("#0072B2")), 2.5);
    for (const auto& point : points)
    {
        const double value = point.*metric.value;
        if (!std::isfinite(value)) { curve.gap(); continue; }
        curve.add(QPointF(panel.left() + point.milliseconds / 1000.0 / extent * panel.width(),
            panel.bottom() - (value - range.low) / (range.high - range.low) * panel.height()), point.provisional);
    }
}

void drawPowerReserveMarker(QPainter& painter, const QRectF& panel,
                            qint64 milliseconds, double extent, const QColor& color)
{
    const double seconds = milliseconds / 1000.0;
    if (milliseconds < 0 || seconds > extent)
        return;
    const double x = panel.left() + seconds / extent * panel.width();
    painter.setPen(QPen(color, 3, Qt::DashLine));
    painter.drawLine(QPointF(x, panel.top()), QPointF(x, panel.bottom()));
}

void drawPowerReservePanel(QPainter& painter, const QRectF& panel,
                           const PowerReserveMetric& metric, const PowerReserve::Run& run,
                           const std::vector<PowerReserve::Point>& points,
                           double extent, bool confirmed)
{
    const ScopedPainterState state(&painter);
    const auto range = powerReserveValueRange(points, metric);
    drawPowerReserveAxes(painter, panel, range, extent, metric.title);
    {
        // Keep clipping local to curves/markers so labels and the next panel
        // retain the caller's painter state.
        const ScopedPainterState clippedState(&painter);
        painter.setClipRect(panel);
        drawPowerReserveCurve(painter, panel, points, metric, range, extent);
        drawPowerReserveMarker(painter, panel, run.expectedMilliseconds, extent,
                               powerReserveExpectedColor);
        if (confirmed)
            drawPowerReserveMarker(painter, panel, run.lastBeatMilliseconds, extent,
                                   powerReserveStoppedColor);
    }
    if (!range.haveData)
    {
        painter.setPen(QColor(QStringLiteral("#526273")));
        painter.drawText(panel, Qt::AlignCenter, QStringLiteral("No stored measurement points"));
    }
}

void drawPowerReserveLegend(QPainter& painter, const PowerReserve::Run& run,
                            double extent, bool confirmed)
{
    painter.setFont(QFont(QStringLiteral("Sans Serif"), 12));
    painter.setPen(powerReserveExpectedColor);
    painter.drawText(QRectF(100, 1350, 1600, 26), Qt::AlignCenter,
                     QStringLiteral("Orange: expected %1 h%2")
                         .arg(run.expectedMilliseconds / 3600000.0, 0, 'f', 3)
                         .arg(run.expectedMilliseconds / 1000.0 > extent
                                  ? QStringLiteral(" (beyond recorded range)") : QString()));
    painter.setPen(confirmed ? powerReserveStoppedColor : QColor(QStringLiteral("#526273")));
    painter.drawText(QRectF(100, 1380, 1600, 26), Qt::AlignCenter,
                     confirmed ? QStringLiteral("Red: confirmed stop at %1 h")
                                     .arg(run.lastBeatMilliseconds / 3600000.0, 0, 'f', 3)
                               : QStringLiteral("Partial observation - stopping time not confirmed"));
}
} // namespace

QImage renderPowerReserveTrends(const PowerReserve::Run& run,
                               const std::vector<PowerReserve::Point>& points,
                               const QString& positionLabel)
{
    QImage image(PowerReserveChartLayout::width, PowerReserveChartLayout::height,
                 QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    drawTitle(&painter, QStringLiteral("Power Reserve - Test #%1 - %2")
                           .arg(run.id).arg(positionLabel));
    painter.setFont(QFont(QStringLiteral("Sans Serif"), 11));
    painter.setPen(QColor(QStringLiteral("#526273")));
    painter.drawText(QRectF(100, 65, 1600, 30), Qt::AlignCenter,
        QStringLiteral("Solid: complete    Dashed: warm-up (provisional); excluded from gain/loss"));
    const double extent = powerReserveElapsedExtent(run, points);
    const bool confirmed = PowerReserve::ReportPolicy::confirmedStop(
        run.state, run.lastBeatMilliseconds, run.observedMilliseconds);
    const PowerReserveMetric metrics[] = {
        {"Rate (s/day)", &PowerReserve::Point::rate, 1.0},
        {"Amplitude (deg)", &PowerReserve::Point::amplitude, 5.0},
        {"Estimated accumulated gain / loss (s)", &PowerReserve::Point::accumulatedSeconds, 0.01}
    };
    int panelIndex = 0;
    for (const auto& metric : metrics)
        drawPowerReservePanel(painter, PowerReserveChartLayout::panel(panelIndex++),
                              metric, run, points, extent, confirmed);
    drawPowerReserveLegend(painter, run, extent, confirmed);
    return image;
}

} // namespace WatchRecordsPdf
