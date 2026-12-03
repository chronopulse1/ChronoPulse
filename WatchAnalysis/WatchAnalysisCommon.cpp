#include "WatchAnalysisCommon.h"
#include "PositionSetDefinition.h"

#include "ChronoPulsePlotStyle.h"
#include "ChronoPulseThemeColors.h"
#include "ChronoPulseTheme.h"
#include "qcustomplot.h"

#include <QBrush>
#include <QComboBox>
#include <QPen>
#include <QRect>
#include <QSharedPointer>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace
{
constexpr int kDefaultMaximumPlotPoints = 12000;

class ElapsedTimeTicker final : public QCPAxisTickerTime
{
protected:
    double getTickStep(const QCPRange& range) override
    {
        const bool showHours =
            qMax(qAbs(range.lower), qAbs(range.upper)) >= 3600.0;
        // Choose units when generating ticks: synchronized trace axes may
        // change range with signals blocked. The largest unit is unbounded,
        // so an hour-based label remains 24 or 48 hours instead of wrapping.
        setTimeFormat(showHours ? QStringLiteral("%h:%m:%s")
                                : QStringLiteral("%m:%s"));
        setFieldWidth(QCPAxisTickerTime::tuMinutes, showHours ? 2 : 1);
        return QCPAxisTickerTime::getTickStep(range);
    }
};
}

namespace WatchAnalysis
{
QStringList corePositions()
{
    return positionSetDefinition(6).positions;
}

QStringList allPositions()
{
    return positionSetDefinition(10).positions;
}

QVector<PositionStyle> positionStyles()
{
    if (ChronoPulseTheme::isLight())
    {
        return {
            { QStringLiteral("DU"),  QColor(0x6E, 0x3D, 0xB7) },
            { QStringLiteral("DD"),  QColor(0xB4, 0x23, 0x3A) },
            { QStringLiteral("CL"),  QColor(0x08, 0x7A, 0x4E) },
            { QStringLiteral("CD-"), QColor(0xA6, 0x5B, 0x00) },
            { QStringLiteral("CD"),  QColor(0x8A, 0x5A, 0x00) },
            { QStringLiteral("CD+"), QColor(0xB5, 0x47, 0x0A) },
            { QStringLiteral("CR"),  QColor(0x00, 0x7F, 0xA8) },
            { QStringLiteral("CU+"), QColor(0x2F, 0x5F, 0xB5) },
            { QStringLiteral("CU"),  QColor(0xB5, 0x1D, 0x73) },
            { QStringLiteral("CU-"), QColor(0x2D, 0x6F, 0x8D) }
        };
    }

    return {
        { QStringLiteral("DU"),  QColor(0xB8, 0x84, 0xFF) },
        { QStringLiteral("DD"),  QColor(0xFF, 0x5D, 0x7D) },
        { QStringLiteral("CL"),  QColor(0x4D, 0xFF, 0xB8) },
        { QStringLiteral("CD-"), QColor(0xFF, 0xB3, 0x47) },
        { QStringLiteral("CD"),  QColor(0xFF, 0xD1, 0x66) },
        { QStringLiteral("CD+"), QColor(0xFF, 0x8C, 0x42) },
        { QStringLiteral("CR"),  QColor(0x2E, 0xD0, 0xFF) },
        { QStringLiteral("CU+"), QColor(0x63, 0x9C, 0xFF) },
        { QStringLiteral("CU"),  QColor(0xFF, 0x5C, 0xBA) },
        { QStringLiteral("CU-"), QColor(0x8D, 0xE0, 0xFF) }
    };
}

QColor colorForPosition(const QString& position)
{
    const QString cleaned = position.trimmed().toUpper();
    for (const PositionStyle& style : positionStyles())
    {
        if (style.position == cleaned)
            return style.color;
    }
    return ChronoPulsePlotColors::TextMuted;
}

QString displayNameForPosition(const QString& position,
                               PositionNomenclature nomenclature)
{
    return longPositionName(position, nomenclature);
}

void addTraceTimeRangeOptions(QComboBox* comboBox)
{
    if (!comboBox)
        return;

    // Item values select viewport width; all earlier history remains browsable.
    // Keeping the choices here prevents labels or units from diverging.
    constexpr int kSecondsPerHour = 60 * 60;
    comboBox->addItem(QStringLiteral("Full Record"), -1);
    comboBox->addItem(QStringLiteral("60 seconds"), 60);
    comboBox->addItem(QStringLiteral("5 minutes"), 300);
    comboBox->addItem(QStringLiteral("10 minutes"), 600);
    comboBox->addItem(QStringLiteral("30 minutes"), 1800);
    comboBox->addItem(QStringLiteral("1 hour"), kSecondsPerHour);
    comboBox->addItem(QStringLiteral("2 hours"), 2 * kSecondsPerHour);
    comboBox->addItem(QStringLiteral("4 hours"), 4 * kSecondsPerHour);
    comboBox->addItem(QStringLiteral("8 hours"), 8 * kSecondsPerHour);
    comboBox->addItem(QStringLiteral("12 hours"), 12 * kSecondsPerHour);
    comboBox->addItem(QStringLiteral("24 hours"), 24 * kSecondsPerHour);
    comboBox->addItem(QStringLiteral("48 hours"), 48 * kSecondsPerHour);
}

void configureTracePlot(QCustomPlot* plot,
                        const QString& yAxisLabel,
                        bool showXAxisLabel)
{
    if (!plot)
        return;

    // Give the plot a non-zero layout floor before it is inserted into a
    // hidden tab. This keeps construction/layout transitions entirely in the
    // application layer and avoids touching the third-party QCustomPlot code.
    plot->setMinimumSize(160, 72);

    ChronoPulseTheme::styleCustomPlot(plot);

    // Long Dial Trace and Total Trace histories contain thousands of segments.
    // Fast solid-line drawing without curve antialiasing reduces GUI-thread
    // rendering time. The plot-level override covers graphs added later by
    // either widget, while preserving their pen widths and axis/text styling.
    plot->setPlottingHint(QCP::phFastPolylines, true);
    plot->setNotAntialiasedElement(QCP::aePlottables, true);

    plot->setInteractions(QCP::iRangeDrag | QCP::iRangeZoom);
    plot->axisRect()->setRangeDrag(Qt::Horizontal);
    plot->axisRect()->setRangeZoom(Qt::Horizontal);
    plot->legend->setVisible(false);
    plot->xAxis->setLabel(showXAxisLabel ? QStringLiteral("Elapsed Time") : QString());
    plot->yAxis->setLabel(yAxisLabel);
    plot->xAxis->setNumberFormat(QStringLiteral("f"));
    plot->xAxis->setNumberPrecision(0);
    plot->yAxis->setNumberFormat(QStringLiteral("f"));
    plot->yAxis->setNumberPrecision(1);
    plot->setNoAntialiasingOnDrag(true);
    setElapsedTimeTicker(plot);
}

void setElapsedTimeTicker(QCustomPlot* plot)
{
    if (!plot)
        return;

    QSharedPointer<QCPAxisTickerTime> ticker(new ElapsedTimeTicker);
    ticker->setTimeFormat(QStringLiteral("%m:%s"));
    ticker->setFieldWidth(QCPAxisTickerTime::tuHours, 1);
    ticker->setFieldWidth(QCPAxisTickerTime::tuMinutes, 1);
    ticker->setFieldWidth(QCPAxisTickerTime::tuSeconds, 2);
    plot->xAxis->setTicker(ticker);
}

void replotWhenReady(QCustomPlot* plot)
{
    if (!plot || !plot->isVisible())
        return;

    const QRect viewport = plot->viewport();
    if (plot->width() < 2 || plot->height() < 2 ||
        viewport.width() < 2 || viewport.height() < 2)
    {
        return;
    }

    plot->replot(QCustomPlot::rpQueuedReplot);
}

QVector<double> movingAverage(const QVector<double>& values, int windowSize)
{
    if (values.isEmpty() || windowSize <= 1)
        return values;

    if ((windowSize % 2) == 0)
        ++windowSize;

    const int radius = windowSize / 2;
    QVector<double> result(values.size());
    QVector<double> prefix(values.size() + 1, 0.0);
    for (qsizetype i = 0; i < values.size(); ++i)
        prefix[i + 1] = prefix[i] + values[i];

    for (qsizetype i = 0; i < values.size(); ++i)
    {
        const qsizetype begin = std::max<qsizetype>(0, i - radius);
        const qsizetype end = std::min<qsizetype>(values.size(), i + radius + 1);
        result[i] = (prefix[end] - prefix[begin]) / static_cast<double>(end - begin);
    }
    return result;
}

void decimatePaired(QVector<double>* x, QVector<double>* y, int maximumPoints)
{
    if (!x || !y || x->size() != y->size())
        return;

    if (maximumPoints <= 0)
        maximumPoints = kDefaultMaximumPlotPoints;
    if (x->size() <= maximumPoints)
        return;

    const qsizetype originalSize = x->size();
    const qsizetype stride = std::max<qsizetype>(
        1, (originalSize + maximumPoints - 1) / maximumPoints);

    QVector<double> compactX;
    QVector<double> compactY;
    compactX.reserve(maximumPoints + 1);
    compactY.reserve(maximumPoints + 1);

    for (qsizetype i = 0; i < originalSize; i += stride)
    {
        compactX.push_back(x->at(i));
        compactY.push_back(y->at(i));
    }

    if (compactX.isEmpty() || compactX.constLast() != x->constLast())
    {
        compactX.push_back(x->constLast());
        compactY.push_back(y->constLast());
    }

    *x = std::move(compactX);
    *y = std::move(compactY);
}

void setUsefulYRange(QCustomPlot* plot,
                     const QVector<double>& values,
                     double minimumSpan,
                     double paddingFraction)
{
    if (!plot)
        return;

    if (values.isEmpty())
    {
        plot->yAxis->setRange(-minimumSpan / 2.0, minimumSpan / 2.0);
        return;
    }

    // Trace gap separators are NaNs; they must not replace the finite range.
    double minimum = std::numeric_limits<double>::infinity();
    double maximum = -std::numeric_limits<double>::infinity();
    for (double value : values)
        if (std::isfinite(value))
        { minimum = std::min(minimum, value); maximum = std::max(maximum, value); }
    if (!std::isfinite(minimum) || !std::isfinite(maximum))
    {
        plot->yAxis->setRange(-minimumSpan / 2.0, minimumSpan / 2.0);
        return;
    }

    double span = maximum - minimum;
    if (span < minimumSpan)
    {
        const double center = (minimum + maximum) / 2.0;
        minimum = center - minimumSpan / 2.0;
        maximum = center + minimumSpan / 2.0;
        span = minimumSpan;
    }

    const double padding = std::max(0.01, span * paddingFraction);
    plot->yAxis->setRange(minimum - padding, maximum + padding);
}

QString formatElapsedSeconds(double seconds)
{
    const qint64 totalSeconds = qMax<qint64>(0, qRound64(seconds));
    const qint64 hours = totalSeconds / 3600;
    const qint64 minutes = (totalSeconds % 3600) / 60;
    const qint64 remainingSeconds = totalSeconds % 60;
    if (hours > 0)
        return QStringLiteral("%1:%2:%3")
            .arg(hours)
            .arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(remainingSeconds, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1:%2")
        .arg(minutes)
        .arg(remainingSeconds, 2, 10, QLatin1Char('0'));
}
}
