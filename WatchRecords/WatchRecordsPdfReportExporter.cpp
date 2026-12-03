#include "WatchRecordsPdfReportExporter.h"

#include "WatchDatabase.h"
#include "WatchRecordsPdfReportCharts.h"
#include "WatchRecordsPdfReportModel.h"
#include "WatchRecordsPdfPowerReserve.h"
#include "WatchAnalysis/PositionPresentation.h"
#include "WatchAnalysis/RadarRatePlotGeometry.h"
#include "WatchAnalysis/PositionSetDefinition.h"
#include "Isochronism/IsochronismModel.h"
#include "Isochronism/IsochronismPlotData.h"
#include "TourbillonPolar/TourbillonPolarModel.h"
#include "TourbillonPolar/TourbillonPolarPlotRenderer.h"
#include "MovementType.h"

#include <QAbstractTextDocumentLayout>
#include <QColor>
#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QFont>
#include <QImage>
#include <QIODevice>
#include <QMarginsF>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QSaveFile>
#include <QSet>
#include <QStringList>
#include <QTextDocument>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

namespace
{
constexpr int kMaximumChartSamplesPerPositionTest = 2500;
constexpr int kPdfResolutionDpi = 144;
constexpr qreal kPdfPageMarginMillimeters = 12.0;
constexpr qreal kPdfFooterHeightMillimeters = 8.0;
constexpr qreal kDocumentMarginPixels = 8.0;
constexpr qreal kChartWidthFraction = 0.96;
const char kRadarImageUrl[] = "chronopulse://report/radar";
const char kTotalTraceImageUrl[] = "chronopulse://report/total-trace";
const char kCoverLogoImageUrl[] = "chronopulse://report/cover-logo";

QString tourbillonImageUrl(int runIndex)
{
    return QStringLiteral("chronopulse://report/tourbillon-polar-%1").arg(runIndex);
}

QString isochronismImageUrl(int testIndex)
{
    return QStringLiteral("chronopulse://report/isochronism-%1").arg(testIndex);
}

QString deviationImageUrl(int positionIndex)
{
    return QStringLiteral("chronopulse://report/deviation-%1")
        .arg(positionIndex);
}

struct PdfPageGeometry
{
    QSizeF documentPageSize;
    int maximumChartWidthPixels = 1;
    qreal footerTopPixels = 0.0;
    qreal footerHeightPixels = 0.0;
};

PdfPageGeometry pdfPageGeometry(const QPdfWriter& writer)
{
    const QSizeF paintSize(
        writer.pageLayout().paintRectPixels(writer.resolution()).size());
    const qreal footerHeight =
        kPdfFooterHeightMillimeters * writer.resolution() / 25.4;
    const qreal footerTop = qMax<qreal>(1.0, paintSize.height() - footerHeight);
    const qreal availableChartWidth =
        qMax<qreal>(1.0, paintSize.width() - (2.0 * kDocumentMarginPixels));

    PdfPageGeometry geometry;
    // The text document uses only the area above the footer. This prevents
    // page numbers from overlapping tables, notes, or graph captions.
    geometry.documentPageSize = QSizeF(paintSize.width(), footerTop);
    geometry.maximumChartWidthPixels = qMax(
        1, static_cast<int>(std::floor(availableChartWidth * kChartWidthFraction)));
    geometry.footerTopPixels = footerTop;
    geometry.footerHeightPixels = footerHeight;
    return geometry;
}

QImage fitChartToPdfPage(const QImage& chart, int maximumWidthPixels)
{
    if (chart.isNull() || chart.width() <= maximumWidthPixels)
        return chart;

    // QTextDocument does not reliably apply percentage widths to image
    // resources. Give it a correctly sized intrinsic image instead, while
    // retaining the chart's aspect ratio and high-quality antialiasing.
    return chart.scaledToWidth(maximumWidthPixels, Qt::SmoothTransformation);
}

bool renderDocumentWithPageNumbers(QTextDocument* document,
                                   QPdfWriter* writer,
                                   const PdfPageGeometry& geometry)
{
    if (!document || !writer || geometry.documentPageSize.isEmpty())
        return false;

    const int pageCount = document->pageCount();
    if (pageCount <= 0)
        return false;

    QPainter painter(writer);
    if (!painter.isActive())
        return false;

    const qreal pageWidth = geometry.documentPageSize.width();
    const qreal pageHeight = geometry.documentPageSize.height();
    for (int pageIndex = 0; pageIndex < pageCount; ++pageIndex)
    {
        if (pageIndex > 0 && !writer->newPage())
            return false;

        // QTextDocument lays out all pages in one vertical coordinate space.
        // Clip to the requested page before translating its slice to the PDF.
        QAbstractTextDocumentLayout::PaintContext context;
        context.clip = QRectF(0.0, pageIndex * pageHeight,
                              pageWidth, pageHeight);
        painter.save();
        // PaintContext::clip is only a layout hint; the painter clip is the
        // hard boundary that keeps document content out of the footer.
        painter.setClipRect(QRectF(0.0, 0.0, pageWidth, pageHeight));
        painter.translate(0.0, -pageIndex * pageHeight);
        document->documentLayout()->draw(&painter, context);
        painter.restore();

        const qreal separatorY = geometry.footerTopPixels + 1.0;
        painter.save();
        painter.setPen(QColor(QStringLiteral("#b8c8d6")));
        painter.drawLine(QPointF(kDocumentMarginPixels, separatorY),
                         QPointF(pageWidth - kDocumentMarginPixels, separatorY));
        QFont footerFont(QStringLiteral("Segoe UI"));
        footerFont.setPointSizeF(8.0);
        painter.setFont(footerFont);
        painter.setPen(QColor(QStringLiteral("#526273")));
        painter.drawText(
            QRectF(0.0, separatorY, pageWidth,
                   qMax<qreal>(1.0, geometry.footerHeightPixels - 1.0)),
            Qt::AlignHCenter | Qt::AlignVCenter,
            QStringLiteral("Page %1 of %2").arg(pageIndex + 1).arg(pageCount));
        painter.restore();
    }
    return true;
}

void setError(QString* errorMessage, const QString& message)
{
    if (errorMessage)
        *errorMessage = message;
}

QString htmlText(const QString& value,
                 const QString& emptyText = QStringLiteral("-"))
{
    const QString simplified = value.trimmed();
    return simplified.isEmpty() ? emptyText : simplified.toHtmlEscaped();
}

QString htmlMultilineText(const QString& value)
{
    QString result = htmlText(value);
    result.replace(QStringLiteral("\r\n"), QStringLiteral("<br>"));
    result.replace(QLatin1Char('\n'), QStringLiteral("<br>"));
    result.replace(QLatin1Char('\r'), QStringLiteral("<br>"));
    return result;
}

QString formatLocalDateTime(const QDateTime& utcDateTime)
{
    return utcDateTime.isValid()
        ? utcDateTime.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss t"))
        : QStringLiteral("-");
}

QString formatDuration(qint64 milliseconds)
{
    const qint64 totalSeconds = qMax<qint64>(0, milliseconds) / 1000;
    const qint64 hours = totalSeconds / 3600;
    const qint64 minutes = (totalSeconds % 3600) / 60;
    const qint64 seconds = totalSeconds % 60;
    return hours > 0
        ? QStringLiteral("%1:%2:%3")
              .arg(hours)
              .arg(minutes, 2, 10, QLatin1Char('0'))
              .arg(seconds, 2, 10, QLatin1Char('0'))
        : QStringLiteral("%1:%2")
              .arg(minutes)
              .arg(seconds, 2, 10, QLatin1Char('0'));
}

QString formatNumber(double value, int decimals)
{
    return std::isfinite(value)
        ? QString::number(value, 'f', decimals)
        : QStringLiteral("-");
}

QString watchIdentifier(qint64 watchId)
{
    return QStringLiteral("WATCH-%1").arg(watchId, 6, 10, QLatin1Char('0'));
}

QString informationRow(const QString& label, const QString& value)
{
    return QStringLiteral("<tr><th>%1</th><td>%2</td></tr>")
        .arg(label.toHtmlEscaped(), value);
}

QString coverWatchTitle(const WatchRecord& record)
{
    QStringList titleParts;
    for (const QString& part : {record.brand, record.series})
    {
        const QString cleaned = part.simplified();
        if (!cleaned.isEmpty())
            titleParts.push_back(cleaned);
    }
    if (!titleParts.isEmpty())
        return titleParts.join(QLatin1Char(' '));

    const QString type = record.type.simplified();
    return type.isEmpty()
        ? QStringLiteral("Watch %1").arg(watchIdentifier(record.id))
        : type;
}

QString positionCompletenessText(const WatchRecordsPdf::ReportModel& model)
{
    if (!model.expectedPositions.isEmpty())
    {
        const int expected = model.expectedPositions.size();
        const int completed = qBound(
            0, expected - model.missingPositions.size(), expected);
        return QStringLiteral("%1 of %2 expected positions complete")
            .arg(completed)
            .arg(expected);
    }
    return QStringLiteral("%1 recorded position%2")
        .arg(model.positions.size())
        .arg(model.positions.size() == 1 ? QString() : QStringLiteral("s"));
}

TourbillonPolar::Analysis tourbillonAnalysis(const WatchTourbillonRun& run);

const WatchTourbillonRun* latestTourbillonRunWithSamples(
    const QVector<WatchTourbillonRun>& runs)
{
    for (auto it = runs.crbegin(); it != runs.crend(); ++it)
    {
        if (!it->samples.isEmpty())
            return &(*it);
    }
    return nullptr;
}

bool isoTestHasResults(const WatchIsoTestSummary& summary)
{
    return summary.zeroHourPositionCount > 0
        || summary.elapsedPositionCount > 0;
}

bool isoTestHasResults(const WatchIsoTest& test)
{
    return !test.results.isEmpty();
}

Isochronism::Analysis isoAnalysis(const WatchIsoTest& test)
{
    std::vector<Isochronism::Measurement> measurements;
    measurements.reserve(static_cast<std::size_t>(test.results.size()));
    for (const WatchIsoPositionResult& result : test.results)
    {
        Isochronism::Measurement measurement;
        measurement.position = result.position.toStdString();
        measurement.phase = result.phase;
        measurement.rateSecondsPerDay = result.averageRateSecondsPerDay;
        measurement.beatErrorMilliseconds =
            result.averageBeatErrorMilliseconds;
        measurement.amplitudeDegrees = result.averageAmplitudeDegrees;
        measurement.durationMilliseconds = result.durationMilliseconds;
        measurement.sampleCount = result.sampleCount;
        measurements.push_back(measurement);
    }
    return Isochronism::analyze(measurements);
}

QString isoMeasurementDateRange(const QVector<WatchIsoTest>& tests)
{
    QDate earliest;
    QDate latest;
    for (const WatchIsoTest& test : tests)
    {
        if (!isoTestHasResults(test) || !test.summary.startedUtc.isValid())
            continue;
        const QDate date = test.summary.startedUtc.toLocalTime().date();
        if (!earliest.isValid() || date < earliest)
            earliest = date;
        if (!latest.isValid() || date > latest)
            latest = date;
    }
    if (!earliest.isValid())
        return QStringLiteral("Unavailable");
    if (earliest == latest)
        return earliest.toString(QStringLiteral("MMMM d, yyyy"));
    return QStringLiteral("%1 - %2")
        .arg(earliest.toString(QStringLiteral("MMMM d, yyyy")),
             latest.toString(QStringLiteral("MMMM d, yyyy")));
}

const WatchIsoTest* latestIsoTestWithResults(const QVector<WatchIsoTest>& tests)
{
    for (auto it = tests.crbegin(); it != tests.crend(); ++it)
    {
        if (isoTestHasResults(*it))
            return &(*it);
    }
    return nullptr;
}

QString isoStateText(Isochronism::TestState state,
                     const Isochronism::Analysis& analysis)
{
    QString text;
    switch (state)
    {
    case Isochronism::TestState::Active:
        text = QStringLiteral("Active");
        break;
    case Isochronism::TestState::LegacyWaitingForElapsedTime:
        text = QStringLiteral("Legacy - waiting");
        break;
    case Isochronism::TestState::LegacyPhase2:
        text = QStringLiteral("Legacy - second session");
        break;
    case Isochronism::TestState::Complete:
        text = QStringLiteral("Complete");
        break;
    case Isochronism::TestState::Abandoned:
        text = QStringLiteral("Abandoned");
        break;
    }

    if (!analysis.complete)
    {
        text += state == Isochronism::TestState::Complete
            ? QStringLiteral(" / Incomplete data")
            : QStringLiteral(" / Partial");
    }
    return text;
}

QString isoTargetText(qint64 seconds)
{
    if (seconds <= 0)
        return QStringLiteral("-");
    if (seconds % (24 * 60 * 60) == 0)
    {
        const qint64 days = seconds / (24 * 60 * 60);
        return QStringLiteral("%1 day%2")
            .arg(days)
            .arg(days == 1 ? QString() : QStringLiteral("s"));
    }
    if (seconds % (60 * 60) == 0)
    {
        const qint64 hours = seconds / (60 * 60);
        return QStringLiteral("%1 hour%2")
            .arg(hours)
            .arg(hours == 1 ? QString() : QStringLiteral("s"));
    }
    if (seconds < 60 * 60)
    {
        const qint64 minutes = seconds / 60;
        const qint64 remainder = seconds % 60;
        const QString elapsed = minutes > 0
            ? QStringLiteral("%1 min %2 sec").arg(minutes).arg(remainder)
            : QStringLiteral("%1 sec").arg(remainder);
        return QStringLiteral("%1 (%2 h)")
            .arg(elapsed)
            .arg(seconds / 3600.0, 0, 'f', 2);
    }
    return QStringLiteral("%1 hours").arg(seconds / 3600.0, 0, 'f', 2);
}

QString signedNumber(double value, int decimals)
{
    return std::isfinite(value)
        ? QStringLiteral("%1%2")
              .arg(value >= 0.0 ? QStringLiteral("+") : QString())
              .arg(value, 0, 'f', decimals)
        : QStringLiteral("-");
}

QVector<Isochronism::PlotPoint> isoPlotPoints(const WatchIsoTest& test)
{
    QVector<Isochronism::PlotPoint> points;
    points.reserve(test.curveSamples.size());
    for (const WatchIsoCurveSample& sample : test.curveSamples)
    {
        Isochronism::PlotPoint point;
        point.position = sample.position;
        point.amplitudeDegrees = sample.amplitudeDegrees;
        point.rateSecondsPerDay = sample.rateSecondsPerDay;
        points.push_back(std::move(point));
    }
    return points;
}

QString combinedMeasurementDateRange(
    const WatchRecordsPdf::ReportModel& model,
    const QVector<WatchTourbillonRun>& tourbillonRuns,
    const QVector<WatchIsoTest>& isoTests,
    const QVector<PowerReserve::Run>& powerReserveRuns)
{
    QDate earliest;
    QDate latest;
    const auto includeDate = [&earliest, &latest](const QDateTime& utc) {
        if (!utc.isValid())
            return;
        const QDate date = utc.toLocalTime().date();
        if (!earliest.isValid() || date < earliest)
            earliest = date;
        if (!latest.isValid() || date > latest)
            latest = date;
    };
    for (const WatchRecordsPdf::PositionResult& position : model.positions)
        includeDate(position.lastTestUtc);
    for (const WatchTourbillonRun& run : tourbillonRuns)
    {
        if (!run.samples.isEmpty())
            includeDate(run.startedUtc);
    }
    for (const WatchIsoTest& test : isoTests)
    {
        if (isoTestHasResults(test))
            includeDate(test.summary.startedUtc);
    }
    for (const auto& run : powerReserveRuns)
    {
        includeDate(run.startedUtc);
        includeDate(run.endedUtc.isValid() ? run.endedUtc : run.updatedUtc);
    }
    if (!earliest.isValid())
        return QStringLiteral("Unavailable");
    if (earliest == latest)
        return earliest.toString(QStringLiteral("MMMM d, yyyy"));
    return QStringLiteral("%1 - %2")
        .arg(earliest.toString(QStringLiteral("MMMM d, yyyy")),
             latest.toString(QStringLiteral("MMMM d, yyyy")));
}

QString coverHtml(const WatchRecord& record,
                  const WatchRecordsPdf::ReportModel& model,
                  const QVector<WatchTourbillonRun>& tourbillonRuns,
                  const QVector<WatchIsoTest>& isoTests,
                  const QVector<PowerReserve::Run>& powerReserveRuns,
                  const QString& version,
                  const QDateTime& generatedAt,
                  bool logoAvailable)
{
    const WatchTourbillonRun* latestPolar =
        latestTourbillonRunWithSamples(tourbillonRuns);
    const WatchIsoTest* latestIso = latestIsoTestWithResults(isoTests);
    const bool tourbillonOnly = model.positions.isEmpty() && latestPolar;
    const bool isoOnly = model.positions.isEmpty() && !latestPolar && latestIso;
    const bool powerReserveOnly = model.positions.isEmpty() && !latestPolar
        && !latestIso && !powerReserveRuns.isEmpty();
    const bool powerReservePartial = std::any_of(
        powerReserveRuns.cbegin(), powerReserveRuns.cend(),
        [](const PowerReserve::Run& run) { return !WatchRecordsPdf::powerReserveStopConfirmed(run); });
    const bool polarPartial = std::any_of(
        tourbillonRuns.cbegin(), tourbillonRuns.cend(),
        [](const WatchTourbillonRun& run) {
            return !run.samples.isEmpty() && !run.completedNormally;
        });
    const bool isoPartial = std::any_of(
        isoTests.cbegin(), isoTests.cend(),
        [](const WatchIsoTest& test) {
            if (!isoTestHasResults(test))
                return false;
            const Isochronism::Analysis analysis = isoAnalysis(test);
            return !analysis.complete
                || test.summary.state != Isochronism::TestState::Complete;
        });
    const bool warningsPresent = (!model.positions.isEmpty()
        && !model.warnings.isEmpty())
        || polarPartial || isoPartial || powerReservePartial;

    QString html = QStringLiteral("<div class='cover'>");
    if (logoAvailable)
    {
        html += QStringLiteral(
            "<p class='cover-logo' align='center'><img src='%1'></p>")
            .arg(QString::fromLatin1(kCoverLogoImageUrl));
    }
    html += QStringLiteral(
        "<div class='cover-brand'>CHRONOPULSE</div>"
        "<div class='cover-title'>WATCH ANALYSIS REPORT</div>"
        "<div class='cover-tagline'>Precision timing and positional analysis</div>"
        "<div class='cover-rule'>&#160;</div>"
        "<div class='cover-watch'>%1</div>"
        "<table class='cover-identity'>"
        "<tr><th>Owner</th><td>%2</td><th>Reference</th><td>%3</td></tr>"
        "<tr><th>Caliber</th><td>%4</td><th>Serial number</th><td>%5</td></tr>"
        "</table>")
        .arg(coverWatchTitle(record).toHtmlEscaped(),
             htmlText(record.ownerName),
             htmlText(record.reference),
             htmlText(record.caliber),
             htmlText(record.serialNumber));

    QString dataSetText;
    QString measurementRange;
    QString statusText;
    if (tourbillonOnly)
    {
        const TourbillonPolar::Summary summary = tourbillonAnalysis(*latestPolar).summary;
        const QString xpRate = summary.xp.rate.valid
            ? QStringLiteral("%1 s/day").arg(summary.xp.rate.value, 0, 'f', 2)
            : QStringLiteral("-");
        const QString cagePeriod = QStringLiteral("%1 s").arg(latestPolar->rotationSeconds);
        const int runCount = static_cast<int>(std::count_if(
            tourbillonRuns.cbegin(), tourbillonRuns.cend(),
            [](const WatchTourbillonRun& run) { return !run.samples.isEmpty(); }));
        html += QStringLiteral(
            "<table class='cover-metrics'><tr>"
            "<td><div class='cover-metric-label'>TOURBILLON XP RATE</div>"
            "<div class='cover-metric-value'>%1</div></td>"
            "<td><div class='cover-metric-label'>CAGE PERIOD</div>"
            "<div class='cover-metric-value'>%2</div></td>"
            "<td><div class='cover-metric-label'>POLAR RUNS</div>"
            "<div class='cover-metric-value'>%3</div></td>"
            "</tr></table>")
            .arg(xpRate, cagePeriod)
            .arg(runCount);
        dataSetText = isoTests.isEmpty()
            ? QStringLiteral("Tourbillon Polar")
            : QStringLiteral("Tourbillon Polar + Isochronism");
        measurementRange = combinedMeasurementDateRange(
            model, tourbillonRuns, isoTests, powerReserveRuns);
        statusText = polarPartial || isoPartial
            ? QStringLiteral("Contains partial data")
            : QStringLiteral("Complete");
    }
    else if (isoOnly)
    {
        const Isochronism::Analysis analysis = isoAnalysis(*latestIso);
        const QString firstMetric = analysis.complete
            ? QStringLiteral("%1 s/day")
                  .arg(analysis.ieSecondsPerDay, 0, 'f', 2)
            : QStringLiteral("%1 of 6").arg(
                  static_cast<qulonglong>(analysis.zeroHourCount));
        const QString secondMetric = analysis.complete
            ? QStringLiteral("%1 s/day")
                  .arg(analysis.imStarSecondsPerDay, 0, 'f', 2)
            : QStringLiteral("%1 of 6").arg(
                  static_cast<qulonglong>(analysis.elapsedCount));
        const QString thirdMetric = analysis.complete
            ? QStringLiteral("%1&deg;")
                  .arg(signedNumber(analysis.dxAmplitudeDegrees, 1))
            : isoTargetText(latestIso->summary.targetElapsedSeconds).toHtmlEscaped();
        html += QStringLiteral(
            "<table class='cover-metrics'><tr>"
            "<td><div class='cover-metric-label'>%1</div>"
            "<div class='cover-metric-value'>%2</div></td>"
            "<td><div class='cover-metric-label'>%3</div>"
            "<div class='cover-metric-value'>%4</div></td>"
            "<td><div class='cover-metric-label'>%5</div>"
            "<div class='cover-metric-value'>%6</div></td>"
            "</tr></table>")
            .arg(analysis.complete ? QStringLiteral("ISO Ie")
                                   : QStringLiteral("0h POSITIONS"),
                 firstMetric,
                 analysis.complete ? QStringLiteral("ISO Im*")
                                   : QStringLiteral("Nh POSITIONS"),
                 secondMetric,
                 analysis.complete ? QStringLiteral("DX AMPLITUDE")
                                   : QStringLiteral("ELAPSED TARGET"),
                 thirdMetric);
        dataSetText = QStringLiteral("Isochronism");
        measurementRange = isoMeasurementDateRange(isoTests);
        statusText = isoPartial
            ? QStringLiteral("Contains partial test")
            : QStringLiteral("Complete");
    }
    else if (powerReserveOnly)
    {
        const auto& latest = powerReserveRuns.constLast();
        const bool confirmed = WatchRecordsPdf::powerReserveStopConfirmed(latest);
        html += QStringLiteral(
            "<table class='cover-metrics'><tr>"
            "<td><div class='cover-metric-label'>DETECTED RESERVE</div>"
            "<div class='cover-metric-value'>%1</div></td>"
            "<td><div class='cover-metric-label'>EXPECTED RESERVE</div>"
            "<div class='cover-metric-value'>%2 h</div></td>"
            "<td><div class='cover-metric-label'>POWER RESERVE TESTS</div>"
            "<div class='cover-metric-value'>%3</div></td></tr></table>")
            .arg(confirmed ? PowerReserve::durationText(latest.lastBeatMilliseconds)
                           : QStringLiteral("Not confirmed"))
            .arg(latest.expectedMilliseconds / 3600000.0, 0, 'f', 3)
            .arg(powerReserveRuns.size());
        dataSetText = QStringLiteral("Power Reserve");
        statusText = powerReservePartial ? QStringLiteral("Contains partial observation")
                                        : QStringLiteral("Complete");
    }
    else
    {
        const QString rateAverage = model.rate.valid
            ? QStringLiteral("%1 s/day").arg(model.rate.average, 0, 'f', 2)
            : QStringLiteral("-");
        const QString rateStdDev = model.rate.valid
            ? QStringLiteral("%1 s/day").arg(model.rate.standardDeviation, 0, 'f', 2)
            : QStringLiteral("-");
        const QString rateDeltaPeak = model.rate.deltaPeakValid
            ? QStringLiteral("%1 s/day").arg(model.rate.deltaPeak, 0, 'f', 2)
            : QStringLiteral("-");
        html += QStringLiteral(
            "<table class='cover-metrics'><tr>"
            "<td><div class='cover-metric-label'>OVERALL RATE</div>"
            "<div class='cover-metric-value'>%1</div></td>"
            "<td><div class='cover-metric-label'>STDDEV OF ALL COMBINED POSITIONS</div>"
            "<div class='cover-metric-value'>%2</div></td>"
            "<td><div class='cover-metric-label'>DELTAPEAK</div>"
            "<div class='cover-metric-value'>%3</div></td>"
            "</tr></table>")
            .arg(rateAverage, rateStdDev, rateDeltaPeak);
        dataSetText = positionCompletenessText(model);
        if (!tourbillonRuns.isEmpty())
            dataSetText += QStringLiteral(" + Tourbillon Polar");
        if (!isoTests.isEmpty())
            dataSetText += QStringLiteral(" + Isochronism");
        measurementRange = combinedMeasurementDateRange(
            model, tourbillonRuns, isoTests, powerReserveRuns);
        statusText = warningsPresent
            ? QStringLiteral("Warnings present")
            : QStringLiteral("Complete");
    }

    if (!powerReserveRuns.isEmpty())
    {
        if (!powerReserveOnly)
            dataSetText += QStringLiteral(" + Power Reserve");
        measurementRange = combinedMeasurementDateRange(
            model, tourbillonRuns, isoTests, powerReserveRuns);
        if (powerReservePartial)
            statusText = QStringLiteral("Contains partial data");
    }
    html += QStringLiteral(
        "<table class='cover-status'><tr>"
        "<td><div class='cover-status-label'>DATA SET</div>"
        "<div class='cover-status-value'>%1</div></td>"
        "<td class='%2'><div class='cover-status-label'>STATUS</div>"
        "<div class='cover-status-value'>%3</div></td>"
        "</tr></table>"
        "<table class='cover-details'>"
        "<tr><th>Measurements</th><td>%4</td>"
        "<th>Generated</th><td>%5</td></tr>"
        "<tr><th>Record ID</th><td>%6</td>"
        "<th>ChronoPulse version</th><td>%7</td></tr>"
        "</table>")
        .arg(dataSetText.toHtmlEscaped(),
             warningsPresent ? QStringLiteral("cover-status-warning")
                             : QStringLiteral("cover-status-complete"),
             statusText.toHtmlEscaped(),
             measurementRange.toHtmlEscaped(),
             generatedAt.toString(
                 QStringLiteral("MMMM d, yyyy 'at' h:mm AP t")).toHtmlEscaped(),
             watchIdentifier(record.id).toHtmlEscaped(),
             version.toHtmlEscaped());
    if (warningsPresent)
    {
        html += QStringLiteral(
            "<div class='cover-warning-note'>Review the Notes and Warnings "
            "section for details.</div>");
    }
    html += QStringLiteral("</div>");
    return html;
}

QString booleanText(bool value)
{
    return value ? QStringLiteral("On") : QStringLiteral("Off");
}

QString settingValue(
    const QVector<WatchPositionTestContext>& contexts,
    const std::function<QString(const WatchPositionTestContext&)>& getter)
{
    QSet<QString> values;
    for (const WatchPositionTestContext& context : contexts)
    {
        if (context.metadataAvailable)
            values.insert(getter(context).trimmed());
    }
    if (values.isEmpty())
        return QStringLiteral("Unavailable (legacy data)");
    if (values.size() > 1)
        return QStringLiteral("Mixed - see per-position settings");
    const QString value = *values.cbegin();
    return value.isEmpty() ? QStringLiteral("Unavailable") : value;
}

QString settingsHtml(const QVector<WatchPositionTestContext>& contexts,
                     WatchAnalysis::PositionNomenclature nomenclature)
{
    auto commonRow = [&contexts](
                         const QString& label,
                         const std::function<QString(const WatchPositionTestContext&)>& getter)
    {
        return informationRow(label, htmlText(settingValue(contexts, getter)));
    };

    QString html = QStringLiteral("<h2>Recorded Run Settings</h2><table class='identity'>");
    html += commonRow(QStringLiteral("ChronoPulse version"),
                      [](const auto& c) { return c.applicationVersion; });
    html += commonRow(QStringLiteral("Position set"),
                      [](const auto& c)
                      {
                          return WatchAnalysis::isSupportedPositionMode(c.positionMode)
                              ? WatchAnalysis::positionSetDefinition(c.positionMode).displayName
                              : QStringLiteral("Unavailable");
                      });
    html += commonRow(QStringLiteral("Input mode / device"),
                      [](const auto& c)
                      {
                          return QStringLiteral("%1 / %2").arg(c.inputMode, c.inputDevice);
                      });
    html += commonRow(QStringLiteral("BPH"),
                      [](const auto& c)
                      {
                          return c.resolvedBph > 0
                              ? QStringLiteral("%1 (%2)").arg(c.resolvedBph).arg(c.bphMode)
                              : QStringLiteral("%1 (unresolved)").arg(c.bphMode);
                      });
    html += commonRow(QStringLiteral("Lift angle"),
                      [](const auto& c)
                      {
                          return QStringLiteral("%1°").arg(c.liftAngleDegrees);
                      });
    html += commonRow(QStringLiteral("Integration time"),
                      [](const auto& c) { return c.integrationSetting; });
    html += commonRow(QStringLiteral("Sample rate"),
                      [](const auto& c)
                      {
                          return c.sampleRateHz > 0
                              ? QStringLiteral("%1 Hz").arg(c.sampleRateHz)
                              : QStringLiteral("Unavailable");
                      });
    html += commonRow(QStringLiteral("High-pass cutoff"),
                      [](const auto& c)
                      {
                          return QStringLiteral("%1 Hz").arg(c.highPassCutoffHz, 0, 'f', 1);
                      });
    html += commonRow(QStringLiteral("Electrical noise filter"),
                      [](const auto& c) { return booleanText(c.electricalNoiseFilterEnabled); });
    html += commonRow(QStringLiteral("C-event timing"),
                      [](const auto& c) { return c.cEventTimingMode; });
    html += commonRow(QStringLiteral("Microphone AGC"),
                      [](const auto& c)
                      {
                          return c.agcAvailable ? booleanText(c.agcEnabled)
                                                : QStringLiteral("Unavailable");
                      });
    html += commonRow(QStringLiteral("Audio enhancements"),
                      [](const auto& c)
                      {
                          return c.enhancementsAvailable
                              ? booleanText(c.enhancementsEnabled)
                              : QStringLiteral("Unavailable");
                      });
    html += commonRow(QStringLiteral("Stabilization"),
                      [](const auto& c) { return formatDuration(c.stabilizationMilliseconds); });
    html += commonRow(QStringLiteral("Planned measurement"),
                      [](const auto& c) { return formatDuration(c.plannedMeasurementMilliseconds); });
    html += QStringLiteral("</table>");

    html += QStringLiteral(
        "<h3>Per-position settings and quality</h3>"
        "<table class='settings'><thead><tr>"
        "<th>Position</th><th>Version</th><th>BPH</th><th>Lift</th>"
        "<th>Integration / sample rate</th><th>Filters / processing</th>"
        "<th>Quality summary</th></tr></thead><tbody>");
    for (const WatchPositionTestContext& context : contexts)
    {
        const QString position = WatchAnalysis::shortPositionName(
            context.position, nomenclature).toHtmlEscaped();
        if (!context.metadataAvailable)
        {
            html += QStringLiteral(
                "<tr><td>%1</td><td colspan='6'>Unavailable - recorded before "
                "per-run metadata storage</td></tr>").arg(position);
            continue;
        }
        const QString processing = QStringLiteral(
            "HP %1 Hz; line filter %2; AGC %3; enhancements %4; C %5")
            .arg(context.highPassCutoffHz, 0, 'f', 1)
            .arg(booleanText(context.electricalNoiseFilterEnabled))
            .arg(context.agcAvailable ? booleanText(context.agcEnabled)
                                      : QStringLiteral("N/A"))
            .arg(context.enhancementsAvailable
                     ? booleanText(context.enhancementsEnabled)
                     : QStringLiteral("N/A"))
            .arg(context.cEventTimingMode);
        const QString quality = context.qualitySampleCount > 0
            ? QStringLiteral(
                  "n=%1; rate σ avg/max %2/%3 s/day; amp σ avg/max %4/%5°; "
                  "residual avg/max %6/%7 µs; "
                  "noise/rejected max (diagnostic only) %8/%9; "
                  "window min/max %10/%11 s")
                  .arg(context.qualitySampleCount)
                  .arg(context.averageRateSigmaSecondsPerDay, 0, 'f', 2)
                  .arg(context.maximumRateSigmaSecondsPerDay, 0, 'f', 2)
                  .arg(context.averageAmplitudeSigmaDegrees, 0, 'f', 1)
                  .arg(context.maximumAmplitudeSigmaDegrees, 0, 'f', 1)
                  .arg(context.averageResidualRmsMicroseconds, 0, 'f', 1)
                  .arg(context.maximumResidualRmsMicroseconds, 0, 'f', 1)
                  .arg(context.maximumNoiseEventCount)
                  .arg(context.maximumRejectedEventCount)
                  .arg(context.minimumIntegrationWindowSeconds, 0, 'f', 1)
                  .arg(context.maximumIntegrationWindowSeconds, 0, 'f', 1)
            : QStringLiteral("No quality samples available");
        html += QStringLiteral(
            "<tr><td>%1</td><td>%2</td><td>%3 %4</td><td>%5°</td>"
            "<td>%6 / %7 Hz</td><td>%8</td><td>%9</td></tr>")
            .arg(position,
                 htmlText(context.applicationVersion),
                 context.resolvedBph > 0 ? QString::number(context.resolvedBph)
                                         : QStringLiteral("-"),
                 htmlText(context.bphMode),
                 QString::number(context.liftAngleDegrees),
                 htmlText(context.integrationSetting),
                 QString::number(context.sampleRateHz),
                 processing.toHtmlEscaped(),
                 quality.toHtmlEscaped());
    }
    html += QStringLiteral("</tbody></table>");
    return html;
}

QString positionResultsHtml(
    const QVector<WatchRecordsPdf::PositionResult>& positions,
    WatchAnalysis::PositionNomenclature nomenclature)
{
    QString html = QStringLiteral(
        "<h2>All-Position Results</h2>"
        "<table class='results'><thead><tr>"
        "<th>Position</th><th>Duration</th><th>Samples</th>"
        "<th>Average Rate<br>(s/day)</th>"
        "<th>Average Beat Error<br>(ms)</th>"
        "<th>Average Amplitude<br>(deg)</th><th>Last Test</th>"
        "</tr></thead><tbody>");
    for (const auto& position : positions)
    {
        html += QStringLiteral(
            "<tr><td>%1</td><td>%2</td><td>%3</td><td>%4</td>"
            "<td>%5</td><td>%6</td><td>%7</td></tr>")
            .arg(WatchAnalysis::shortPositionName(
                     position.position, nomenclature).toHtmlEscaped(),
                 formatDuration(position.durationMilliseconds),
                 QString::number(position.sampleCount),
                 formatNumber(position.averageRateSecondsPerDay, 2),
                 formatNumber(position.averageBeatErrorMilliseconds, 3),
                 formatNumber(position.averageAmplitudeDegrees, 1),
                 formatLocalDateTime(position.lastTestUtc).toHtmlEscaped());
    }
    html += QStringLiteral("</tbody></table>");
    return html;
}

QString metricCell(double value, bool valid, int decimals)
{
    return valid ? formatNumber(value, decimals) : QStringLiteral("-");
}

QString statisticsHtml(const WatchRecordsPdf::ReportModel& model,
                       WatchAnalysis::PositionNomenclature nomenclature)
{
    auto row = [](const QString& label,
                  const QString& rate,
                  const QString& beat,
                  const QString& amplitude)
    {
        return QStringLiteral("<tr><th>%1</th><td>%2</td><td>%3</td><td>%4</td></tr>")
            .arg(label.toHtmlEscaped(), rate, beat, amplitude);
    };
    const auto& r = model.rate;
    const auto& b = model.beatError;
    const auto& a = model.amplitude;
    QString html = QStringLiteral(
        "<h2>Overall Statistics</h2>"
        "<table class='metrics matrix'><thead><tr><th>Statistic</th>"
        "<th>Rate (s/day)</th><th>Beat Error (ms)</th>"
        "<th>Amplitude (deg)</th></tr></thead><tbody>");
    html += row(QStringLiteral("Overall Average"),
                metricCell(r.average, r.valid, 2), metricCell(b.average, b.valid, 3),
                metricCell(a.average, a.valid, 1));
    html += row(QStringLiteral("StdDev of all combined positions"),
                metricCell(r.standardDeviation, r.valid, 2),
                metricCell(b.standardDeviation, b.valid, 3),
                metricCell(a.standardDeviation, a.valid, 1));
    html += row(QStringLiteral("AvgH"),
                metricCell(r.averageHorizontal, r.horizontalValid, 2),
                metricCell(b.averageHorizontal, b.horizontalValid, 3),
                metricCell(a.averageHorizontal, a.horizontalValid, 1));
    html += row(QStringLiteral("AvgV"),
                metricCell(r.averageVertical, r.verticalValid, 2),
                metricCell(b.averageVertical, b.verticalValid, 3),
                metricCell(a.averageVertical, a.verticalValid, 1));
    html += row(QStringLiteral("DeltaH"),
                metricCell(r.deltaHorizontal, r.deltaHorizontalValid, 2),
                metricCell(b.deltaHorizontal, b.deltaHorizontalValid, 3),
                metricCell(a.deltaHorizontal, a.deltaHorizontalValid, 1));
    html += row(QStringLiteral("DeltaV"),
                metricCell(r.deltaVertical, r.deltaVerticalValid, 2),
                metricCell(b.deltaVertical, b.deltaVerticalValid, 3),
                metricCell(a.deltaVertical, a.deltaVerticalValid, 1));
    html += row(QStringLiteral("DeltaPeak"),
                metricCell(r.deltaPeak, r.deltaPeakValid, 2),
                metricCell(b.deltaPeak, b.deltaPeakValid, 3),
                metricCell(a.deltaPeak, a.deltaPeakValid, 1));
    html += row(QStringLiteral("AvgV − AvgH"),
                metricCell(r.averageVerticalMinusHorizontal,
                           r.verticalMinusHorizontalValid, 2),
                metricCell(b.averageVerticalMinusHorizontal,
                           b.verticalMinusHorizontalValid, 3),
                metricCell(a.averageVerticalMinusHorizontal,
                           a.verticalMinusHorizontalValid, 1));
    html += QStringLiteral("</tbody></table><table class='metrics extras'>");
    html += informationRow(QStringLiteral("Measured positions"),
                           QString::number(model.positions.size()));
    html += informationRow(QStringLiteral("Stored samples"),
                           QString::number(model.totalSampleCount));
    html += informationRow(QStringLiteral("Total test duration"),
                           formatDuration(model.totalDurationMilliseconds));
    html += informationRow(
        WatchAnalysis::deltaRateLabel(nomenclature),
        model.deltaRateValid
            ? QStringLiteral("%1 s/day").arg(model.deltaRateSecondsPerDay, 0, 'f', 2)
            : QStringLiteral("-"));
    html += informationRow(
        QStringLiteral("DVm"),
        model.dvmPhi.valid
            ? QStringLiteral("%1 s/day").arg(model.dvmPhi.dvmSecondsPerDay, 0, 'f', 2)
            : QStringLiteral("-"));
    html += informationRow(
        QStringLiteral("Φ (crown angle)"),
        model.dvmPhi.phiValid
            ? QStringLiteral("%1°").arg(model.dvmPhi.phiDegrees, 0, 'f', 1)
            : QStringLiteral("-"));
    html += QStringLiteral(
        "</table><p class='method'>Overall statistics use complete stored "
        "position means with equal weight per measured position. "
        "StdDev of all combined positions is the population standard deviation "
        "of those position means; it is not a within-position sample sigma. "
        "Horizontal positions are DU and DD; all other measured positions are "
        "vertical.</p>");
    return html;
}

QString notesAndWarningsHtml(const WatchRecord& record,
                             const WatchRecordsPdf::ReportModel& model,
                             const QVector<WatchTourbillonRun>& tourbillonRuns,
                             const QVector<WatchIsoTest>& isoTests,
                             const QVector<PowerReserve::Run>& powerReserveRuns)
{
    QString html = QStringLiteral("<h2>Notes and Warnings</h2>");
    html += QStringLiteral("<h3>Watch-record notes</h3><div class='notes'>%1</div>")
        .arg(htmlMultilineText(record.notes));
    const int partialRuns = static_cast<int>(std::count_if(
        tourbillonRuns.cbegin(), tourbillonRuns.cend(),
        [](const WatchTourbillonRun& run) {
            return !run.samples.isEmpty() && !run.completedNormally;
        }));
    const int partialIsoTests = static_cast<int>(std::count_if(
        isoTests.cbegin(), isoTests.cend(),
        [](const WatchIsoTest& test) {
            if (!isoTestHasResults(test))
                return false;
            return !isoAnalysis(test).complete
                || test.summary.state != Isochronism::TestState::Complete;
        }));

    // buildReportModel() deliberately reports unavailable legacy position-set
    // context for an empty standard data family. That diagnostic is irrelevant
    // to a valid Polar-only or ISO-only report, so include model warnings only
    // when standard-position rows are actually present.
    QStringList warnings = model.positions.isEmpty()
        ? QStringList()
        : model.warnings;
    if (partialRuns > 0)
    {
        warnings.push_back(QStringLiteral(
            "%1 stored Tourbillon Polar run%2 ended before the configured "
            "mechanical rotation count completed. Partial data is retained "
            "and identified in the Polar section.")
            .arg(partialRuns)
            .arg(partialRuns == 1 ? QString() : QStringLiteral("s")));
    }
    if (partialIsoTests > 0)
    {
        warnings.push_back(QStringLiteral(
            "%1 stored ISO test%2 is active, abandoned, or missing one or "
            "more 0h/Nh endpoints. Partial data is retained and identified "
            "in the Isochronism section.")
            .arg(partialIsoTests)
            .arg(partialIsoTests == 1 ? QString() : QStringLiteral("s")));
    }

    const auto partialPowerReserveTests = std::count_if(
        powerReserveRuns.cbegin(), powerReserveRuns.cend(),
        [](const PowerReserve::Run& run) { return !WatchRecordsPdf::powerReserveStopConfirmed(run); });
    if (partialPowerReserveTests > 0)
    {
        warnings.push_back(QStringLiteral(
            "%1 Power Reserve test(s) do not confirm a stopped watch. They are reported as "
            "partial observations, with their saved status and reason in the Power Reserve section.")
            .arg(static_cast<qlonglong>(partialPowerReserveTests)));
    }
    html += QStringLiteral("<h3>Report warnings</h3>");
    if (warnings.isEmpty())
    {
        html += model.positions.isEmpty()
            ? QStringLiteral(
                  "<p>No Tourbillon Polar, ISO, or Power Reserve completion warnings were "
                  "detected. Standard-position warnings are not applicable "
                  "because this report contains no stored standard-position "
                  "measurements.</p>")
            : QStringLiteral(
                  "<p>No missing-position, completeness, setting-consistency, "
                  "stabilization, signal-quality, Polar, ISO, or Power Reserve completion warnings were "
                  "detected.</p>");
    }
    else
    {
        html += QStringLiteral("<ul class='warnings'>");
        for (const QString& warning : warnings)
            html += QStringLiteral("<li>%1</li>").arg(warning.toHtmlEscaped());
        html += QStringLiteral("</ul>");
    }
    return html;
}

QString graphHtml(const WatchRecordsPdfReportOptions& options,
                  const QVector<WatchRecordsPdf::PositionResult>& positions,
                  WatchAnalysis::PositionNomenclature nomenclature)
{
    if (positions.isEmpty())
        return QString();

    QString html = QStringLiteral(
        "<div class='graph'><h2>Radar Display</h2>"
        "<p class='graph-image' align='center'><img src='%1'></p></div>")
        .arg(QString::fromLatin1(kRadarImageUrl));
    for (int index = 0; index < positions.size(); ++index)
    {
        const QString label = WatchAnalysis::shortPositionName(
            positions.at(index).position, nomenclature);
        html += QStringLiteral(
            "<div class='graph'><h2>Deviation - %1</h2>"
            "<p class='graph-image' align='center'><img src='%2'></p>"
            "<p class='footer-note'>The average, population sigma (\u03c3), "
            "and histogram use all stored samples for this position.</p></div>")
            .arg(label.toHtmlEscaped(), deviationImageUrl(index));
    }
    html += QStringLiteral(
        "<div class='graph'><h2>Total Trace</h2>"
        "<p class='graph-image' align='center'><img src='%1'></p>"
        "<p class='footer-note'>Dense graphs are evenly decimated to at most "
        "%2 samples per position test. Tables, statistics, and Deviation "
        "histograms use the complete "
        "stored sample set.</p></div>")
        .arg(QString::fromLatin1(kTotalTraceImageUrl))
        .arg(kMaximumChartSamplesPerPositionTest);
    if (!options.includeIndividualPositionTraces)
        return html;
    for (int index = 0; index < positions.size(); ++index)
    {
        const QString label = WatchAnalysis::shortPositionName(
            positions.at(index).position, nomenclature);
        html += QStringLiteral(
            "<div class='graph'><h2>Position Trace - %1</h2>"
            "<p class='graph-image' align='center'>"
            "<img src='chronopulse://report/position-%2'></p></div>")
            .arg(label.toHtmlEscaped()).arg(index);
    }
    return html;
}

TourbillonPolar::Config tourbillonConfig(const WatchTourbillonRun& run)
{
    TourbillonPolar::Config config;
    config.direction = run.rotationDirection == 0
        ? TourbillonPolar::RotationDirection::Clockwise
        : TourbillonPolar::RotationDirection::CounterClockwise;
    config.rotationSeconds = run.rotationSeconds;
    config.rotations = std::max(1, run.rotations);
    config.binWidthDegrees = run.binWidthDegrees > 0.0 ? run.binWidthDegrees : 5.0;
    return config;
}

std::vector<TourbillonPolar::HistoryPoint> tourbillonHistory(
    const WatchTourbillonRun& run)
{
    std::vector<TourbillonPolar::HistoryPoint> history;
    history.reserve(static_cast<std::size_t>(run.samples.size()));
    for (const WatchTourbillonSample& sample : run.samples)
    {
        TourbillonPolar::HistoryPoint point;
        point.completedBeatIndex = sample.completedBeatIndex;
        point.angleDegrees = sample.angleDegrees;
        point.revolution = sample.revolution;
        point.measurement.valid = true;
        point.measurement.rateSecondsPerDay = sample.rateSecondsPerDay;
        point.measurement.beatErrorMilliseconds = sample.beatErrorMilliseconds;
        point.measurement.amplitudeDegrees = sample.amplitudeDegrees;
        history.push_back(point);
    }
    return history;
}

TourbillonPolar::Analysis tourbillonAnalysis(const WatchTourbillonRun& run)
{
    return TourbillonPolar::Model::analyzeHistory(
        tourbillonConfig(run), tourbillonHistory(run));
}

QString tourbillonMetricSummaryHtml(const WatchTourbillonRun& run)
{
    if (run.samples.isEmpty())
        return QString();

    const TourbillonPolar::Summary summary = tourbillonAnalysis(run).summary;
    const auto row = [](const QString& label,
                        const TourbillonPolar::CardinalResult& value)
    {
        if (!value.rate.valid && !value.beatError.valid && !value.amplitude.valid)
        {
            return QStringLiteral(
                "<tr><td>%1</td><td>-</td><td>-</td><td>-</td><td>0</td></tr>")
                .arg(label);
        }
        const std::size_t count = std::max({
            value.rate.count, value.beatError.count, value.amplitude.count});
        return QStringLiteral(
            "<tr><td>%1</td><td>%2</td><td>%3</td><td>%4</td><td>%5</td></tr>")
            .arg(label)
            .arg(value.rate.valid ? QString::number(value.rate.value, 'f', 2) : QStringLiteral("-"))
            .arg(value.beatError.valid ? QString::number(value.beatError.value, 'f', 2) : QStringLiteral("-"))
            .arg(value.amplitude.valid ? QString::number(value.amplitude.value, 'f', 1) : QStringLiteral("-"))
            .arg(static_cast<qulonglong>(count));
    };

    QString html = QStringLiteral(
        "<table><tr><th>Polar value</th><th>Rate (s/d)</th><th>Beat Error (ms)</th>"
        "<th>Amplitude (&deg;)</th><th>Samples</th></tr>");
    html += row(QStringLiteral("P000"), summary.p000);
    html += row(QStringLiteral("P090"), summary.p090);
    html += row(QStringLiteral("P180"), summary.p180);
    html += row(QStringLiteral("P270"), summary.p270);
    html += row(QStringLiteral("Xv"), summary.xv);
    html += row(QStringLiteral("Xp"), summary.xp);
    html += QStringLiteral("</table>");
    return html;
}

QImage renderTourbillonPolarRate(const WatchTourbillonRun& run)
{
    const std::vector<TourbillonPolar::HistoryPoint> history = tourbillonHistory(run);
    const TourbillonPolar::Analysis analysis =
        TourbillonPolar::Model::analyzeHistory(tourbillonConfig(run), history);

    TourbillonPolarRender::Input input;
    input.analysis = &analysis;
    input.history = &history;
    input.metric = TourbillonPolar::Metric::Rate;
    input.plotMode = TourbillonPolar::PlotMode::Averaged;
    input.haveCurrentPhase = false;

    TourbillonPolarRender::Palette palette;
    palette.background = QColor(Qt::white);
    palette.text = QColor(QStringLiteral("#17324d"));
    palette.secondaryText = QColor(QStringLiteral("#526273"));
    palette.gridMajor = QColor(QStringLiteral("#9fb2c6"));
    palette.gridMinor = QColor(QStringLiteral("#d6e1e8"));
    palette.trace = QColor(QStringLiteral("#007ea8"));
    palette.phase = QColor(QStringLiteral("#b23a8a"));

    return TourbillonPolarRender::renderImage(
        QSize(1800, 1160), input, palette);
}

QString tourbillonTimebaseHtml(const WatchTourbillonRun& run)
{
    const auto& timebase = run.timebase;
    const QString nominal = timebase.nominalSampleRateHz > 0
        ? QStringLiteral("%1 Hz").arg(timebase.nominalSampleRateHz)
        : QStringLiteral("Unavailable");
    if (!timebase.provenanceAvailable)
    {
        return QStringLiteral(
            "<p><b>Timebase:</b> Nominal %1; Effective rate and calibration "
            "provenance unavailable for this legacy Polar run.</p>")
            .arg(nominal.toHtmlEscaped());
    }
    const QString effective = timebase.effectiveSampleRateHz > 0.0
        ? QStringLiteral("%1 Hz").arg(timebase.effectiveSampleRateHz, 0, 'f', 3)
        : QStringLiteral("Unavailable");

    QString html = QStringLiteral(
        "<p><b>Timebase:</b> Nominal %1; Effective %2; Correction %3")
        .arg(nominal.toHtmlEscaped(), effective.toHtmlEscaped(),
             timebase.correctionApplied ? QStringLiteral("Applied")
                                        : QStringLiteral("Not applied"));
    if (timebase.correctionApplied)
    {
        html += QStringLiteral("; Clock error %1 ppm; Uncertainty %2 ppm")
            .arg(timebase.clockErrorPpm, 0, 'f', 3)
            .arg(timebase.uncertaintyPpm, 0, 'f', 3);
        if (!timebase.calibrationId.trimmed().isEmpty())
            html += QStringLiteral("; Calibration %1")
                .arg(htmlText(timebase.calibrationId));
        if (!timebase.calibrationMethod.trimmed().isEmpty())
            html += QStringLiteral("; Method %1")
                .arg(htmlText(timebase.calibrationMethod));
        if (!timebase.calibrationDateUtc.trimmed().isEmpty())
            html += QStringLiteral("; Calibrated %1")
                .arg(htmlText(timebase.calibrationDateUtc));
    }
    html += QStringLiteral(".</p>");
    return html;
}

QString tourbillonRunsHtml(const QVector<WatchTourbillonRun>& runs,
                           WatchAnalysis::PositionNomenclature nomenclature)
{
    if (runs.isEmpty())
        return QString();
    QString html = QStringLiteral("<div class='page-break'></div><h1>Tourbillon Polar Analysis</h1>");
    for (int i = 0; i < runs.size(); ++i)
    {
        const WatchTourbillonRun& run = runs.at(i);
        html += QStringLiteral("<h2>Polar Run %1</h2>").arg(i + 1);
        html += QStringLiteral(
            "<table><tr><th>Started</th><th>Status</th><th>Start Position</th><th>Direction</th></tr>"
            "<tr><td>%1</td><td>%2</td><td>%3</td><td>%4</td></tr>"
            "<tr><th>Cage Period</th><th>Rotations</th><th>BPH</th><th>Lift Angle</th></tr>"
            "<tr><td>%5 s</td><td>%6</td><td>%7</td><td>%8&deg;</td></tr></table>")
            .arg(formatLocalDateTime(run.startedUtc))
            .arg(run.completedNormally ? QStringLiteral("Complete") : QStringLiteral("Stopped / Partial"))
            .arg(WatchAnalysis::shortPositionName(run.startPosition, nomenclature).toHtmlEscaped())
            .arg(run.rotationDirection == 0 ? QStringLiteral("Clockwise") : QStringLiteral("Counter-clockwise"))
            .arg(run.rotationSeconds)
            .arg(run.rotations)
            .arg(run.referenceBph)
            .arg(run.liftAngleDegrees);
        html += tourbillonMetricSummaryHtml(run);
        html += QStringLiteral(
            "<p><b>Recorded context:</b> %1; %2; Integration %3; ChronoPulse %4.</p>")
            .arg(htmlText(run.inputMode), htmlText(run.inputDevice),
                 htmlText(run.integrationSetting), htmlText(run.applicationVersion));
        html += tourbillonTimebaseHtml(run);
        if (!run.samples.isEmpty())
        {
            // Keep the run configuration, numerical results, and acquisition
            // context together before starting the dedicated graph page.
            html += QStringLiteral(
                "<div class='graph'><h3>Tourbillon Polar Rate - Averaged</h3>"
                "<p class='graph-image' align='center'><img src='%1'></p>"
                "<p class='footer-note'>The graph uses the same 5-degree binning and "
                "P000/P090/P180/P270/Xp analysis as the live Polar Display.</p></div>")
                .arg(tourbillonImageUrl(i));
        }
    }
    return html;
}

QString isochronismTestsHtml(
    const QVector<WatchIsoTest>& tests,
    WatchAnalysis::PositionNomenclature nomenclature)
{
    if (tests.isEmpty())
        return QString();

    QString html = QStringLiteral(
        "<div class='page-break'></div><h1>Isochronism Analysis</h1>"
        "<p class='method'>Each position is measured continuously. The 0h "
        "endpoint is the first complete integration result after the one-minute "
        "settling period; Nh is the final result at the elapsed target.</p>");
    for (int testIndex = 0; testIndex < tests.size(); ++testIndex)
    {
        const WatchIsoTest& test = tests.at(testIndex);
        const Isochronism::Analysis analysis = isoAnalysis(test);
        html += QStringLiteral("<h2>ISO Test %1</h2>").arg(testIndex + 1);
        html += QStringLiteral(
            "<table class='iso-meta'>"
            "<tr><th>Started</th><td>%1</td><th>Status</th><td>%2</td></tr>"
            "<tr><th>Elapsed target</th><td>%3</td><th>0h / Nh positions</th>"
            "<td>%4 / %5 of 6</td></tr>"
            "<tr><th>Last updated</th><td>%6</td><th>ChronoPulse version</th>"
            "<td>%7</td></tr></table>")
            .arg(formatLocalDateTime(test.summary.startedUtc),
                 isoStateText(test.summary.state, analysis).toHtmlEscaped(),
                 isoTargetText(test.summary.targetElapsedSeconds).toHtmlEscaped())
            .arg(static_cast<qulonglong>(analysis.zeroHourCount))
            .arg(static_cast<qulonglong>(analysis.elapsedCount))
            .arg(formatLocalDateTime(test.summary.updatedUtc),
                 htmlText(test.summary.applicationVersion));

        html += QStringLiteral(
            "<h3>Position Endpoints</h3>"
            "<table class='iso-results'><thead><tr>"
            "<th>Position</th><th>Rate 0h<br>(s/d)</th><th>Rate Nh<br>(s/d)</th>"
            "<th>ISO<br>(s/d)</th><th>Amplitude 0h<br>(&deg;)</th>"
            "<th>Amplitude Nh<br>(&deg;)</th><th>Beat Error 0h<br>(ms)</th>"
            "<th>Beat Error Nh<br>(ms)</th></tr></thead><tbody>");
        for (const Isochronism::PositionAnalysis& position : analysis.positions)
        {
            const QString label = WatchAnalysis::shortPositionName(
                QString::fromStdString(position.position), nomenclature);
            html += QStringLiteral(
                "<tr><td>%1</td><td>%2</td><td>%3</td><td>%4</td>"
                "<td>%5</td><td>%6</td><td>%7</td><td>%8</td></tr>")
                .arg(label.toHtmlEscaped(),
                     position.hasFullyWound
                         ? signedNumber(position.fullyWound.rateSecondsPerDay, 2)
                         : QStringLiteral("-"),
                     position.hasAfterElapsed
                         ? signedNumber(position.afterElapsed.rateSecondsPerDay, 2)
                         : QStringLiteral("-"),
                     position.hasFullyWound && position.hasAfterElapsed
                         ? signedNumber(position.isochronismSecondsPerDay, 2)
                         : QStringLiteral("-"),
                     position.hasFullyWound
                         ? formatNumber(position.fullyWound.amplitudeDegrees, 1)
                         : QStringLiteral("-"),
                     position.hasAfterElapsed
                         ? formatNumber(position.afterElapsed.amplitudeDegrees, 1)
                         : QStringLiteral("-"),
                     position.hasFullyWound
                         ? formatNumber(position.fullyWound.beatErrorMilliseconds, 2)
                         : QStringLiteral("-"),
                     position.hasAfterElapsed
                         ? formatNumber(position.afterElapsed.beatErrorMilliseconds, 2)
                         : QStringLiteral("-"));
        }
        html += QStringLiteral("</tbody></table>");

        if (analysis.complete)
        {
            html += QStringLiteral(
                "<h3>ISO Characteristics</h3>"
                "<table class='iso-characteristics'><thead><tr>"
                "<th>Mean</th><th>0h</th><th>Nh</th><th>DX (0h - Nh)</th>"
                "</tr></thead><tbody>"
                "<tr><td>Rate (s/day)</td><td>%1</td><td>%2</td><td>%3</td></tr>"
                "<tr><td>Beat Error (ms)</td><td>%4</td><td>%5</td><td>%6</td></tr>"
                "<tr><td>Amplitude (&deg;)</td><td>%7</td><td>%8</td><td>%9</td></tr>"
                "</tbody></table>")
                .arg(signedNumber(analysis.meanRate0h, 2),
                     signedNumber(analysis.meanRateNh, 2),
                     signedNumber(analysis.dxRateSecondsPerDay, 2),
                     formatNumber(analysis.meanBeatError0h, 2),
                     formatNumber(analysis.meanBeatErrorNh, 2),
                     signedNumber(analysis.dxBeatErrorMilliseconds, 2),
                     formatNumber(analysis.meanAmplitude0h, 1),
                     formatNumber(analysis.meanAmplitudeNh, 1),
                     signedNumber(analysis.dxAmplitudeDegrees, 1));
            html += QStringLiteral(
                "<table class='iso-characteristics extras'><tr>"
                "<th>Ie</th><td>%1 s/day</td><th>Im</th><td>%2 s/day</td>"
                "<th>Im*</th><td>%3 s/day</td><th>Pmax</th><td>%4 s/day</td>"
                "</tr></table>")
                .arg(formatNumber(analysis.ieSecondsPerDay, 2),
                     signedNumber(analysis.imSecondsPerDay, 2),
                     signedNumber(analysis.imStarSecondsPerDay, 2),
                     formatNumber(analysis.pmaxSecondsPerDay, 2));
            html += QStringLiteral(
                "<p class='method'>Ie is the absolute difference between the "
                "mean 0h and Nh rates. Im is the largest signed positional ISO "
                "value in the NIHS position set; Im* includes all six positions. "
                "Pmax is the full-wind positional rate spread.</p>");
        }
        else
        {
            html += QStringLiteral(
                "<p class='warnings'><b>Partial ISO test:</b> Ie, Im, Im*, "
                "Pmax, and DX require both endpoints for all six positions and "
                "are intentionally not calculated.</p>");
        }

        if (!test.curveSamples.isEmpty())
        {
            html += QStringLiteral(
                "<div class='graph'><h3>ISO Curve - Rate vs Amplitude</h3>"
                "<p class='graph-image' align='center'><img src='%1'></p>"
                "<p class='footer-note'>Faint points are stored integration "
                "results. Solid traces are five-degree amplitude-bin means, "
                "matching the ISO Display.</p></div>")
                .arg(isochronismImageUrl(testIndex));
        }
    }
    return html;
}

QString reportHtml(const WatchRecord& record,
                   const WatchRecordsPdf::ReportModel& model,
                   const QVector<WatchTourbillonRun>& tourbillonRuns,
                   const QVector<WatchIsoTest>& isoTests,
                   const QVector<PowerReserve::Run>& powerReserveRuns,
                   WatchAnalysis::PositionNomenclature nomenclature,
                   const WatchRecordsPdfReportOptions& options,
                   const QDateTime& generatedAt,
                   bool coverLogoAvailable)
{
    QString version = QCoreApplication::applicationVersion().trimmed();
    if (version.isEmpty())
        version = QStringLiteral("unknown");
    QString html = QStringLiteral(
        "<!DOCTYPE html><html><head><meta charset='utf-8'><style>"
        "body { font-family: 'Segoe UI', sans-serif; color: #1d2d3d; font-size: 9.2pt; }"
        "h1 { color: #0b567a; font-size: 23pt; margin: 0 0 3px 0; }"
        "h2 { color: #0b6f94; font-size: 14pt; margin: 16px 0 6px 0; }"
        "h3 { color: #31566d; font-size: 11pt; margin: 10px 0 4px 0; }"
        ".subtitle { color: #526273; margin-bottom: 12px; }"
        // Qt's rich-text importer flattens nested <div> blocks. A page break
        // on the outer cover can therefore attach to its first child (the
        // logo paragraph) and leave page 1 containing only the logo. Put the
        // break on the detailed report's first heading, which maps directly
        // to one QTextBlock and has deterministic pagination.
        ".cover { text-align: center; }"
        ".report-start { page-break-before: always; }"
        ".cover-logo { margin: 12px 0 2px 0; }"
        ".cover-brand { color: #0b6f94; font-size: 14pt; font-weight: bold; margin-top: 2px; }"
        ".cover-title { color: #17324d; font-size: 27pt; font-weight: bold; margin-top: 8px; }"
        ".cover-tagline { color: #526273; font-size: 11pt; margin-top: 4px; }"
        ".cover-rule { background: #27a7d8; height: 3px; margin: 18px 11% 22px 11%; }"
        ".cover-watch { color: #17324d; font-size: 19pt; font-weight: bold; margin: 0 0 13px 0; }"
        "table { border-collapse: collapse; width: 100%; page-break-inside: avoid; }"
        "th, td { border: 1px solid #b8c8d6; padding: 5px; vertical-align: top; }"
        "th { background: #e7f4fa; color: #17324d; text-align: left; }"
        ".cover-identity { width: 90%; margin: 0 5%; font-size: 9pt; }"
        ".cover-identity th { width: 14%; }"
        ".cover-identity td { width: 36%; text-align: left; }"
        ".cover-metrics { width: 90%; margin: 20px 5% 14px 5%; table-layout: fixed; }"
        ".cover-metrics td { width: 33%; background: #f4fafc; padding: 13px 5px; text-align: center; }"
        ".cover-metric-label { color: #526273; font-size: 7.5pt; font-weight: bold; }"
        ".cover-metric-value { color: #0b567a; font-size: 17pt; font-weight: bold; margin-top: 5px; }"
        ".cover-status { width: 90%; margin: 0 5% 14px 5%; table-layout: fixed; }"
        ".cover-status td { width: 50%; padding: 10px 6px; text-align: center; background: #f4fafc; }"
        ".cover-status td.cover-status-complete { background: #e7f7ef; color: #166534; }"
        ".cover-status td.cover-status-warning { background: #fff4d6; color: #8a4b08; }"
        ".cover-status-label { font-size: 7.5pt; font-weight: bold; }"
        ".cover-status-value { font-size: 12pt; font-weight: bold; margin-top: 3px; }"
        ".cover-details { width: 90%; margin: 0 5%; font-size: 8pt; }"
        ".cover-details th { width: 15%; }"
        ".cover-details td { width: 35%; text-align: left; }"
        ".cover-warning-note { color: #8a4b08; font-size: 8pt; margin-top: 8px; }"
        ".identity th, .metrics th { width: 31%; }"
        ".results, .settings { font-size: 8pt; }"
        ".results th, .matrix th { text-align: center; }"
        ".results td { text-align: right; }"
        ".results td:first-child, .results td:last-child { text-align: left; }"
        ".iso-meta { font-size: 8pt; }"
        ".iso-meta th { width: 18%; }"
        ".iso-meta td { width: 32%; }"
        ".iso-results { font-size: 7.2pt; table-layout: fixed; }"
        ".iso-results th, .iso-results td { text-align: center; padding: 4px 2px; }"
        ".iso-results th:first-child, .iso-results td:first-child { text-align: left; }"
        ".iso-characteristics { font-size: 8pt; }"
        ".iso-characteristics th, .iso-characteristics td { text-align: center; }"
        ".matrix td { text-align: right; }"
        ".extras { margin-top: 8px; }"
        ".method, .footer-note { color: #526273; font-size: 8pt; }"
        ".notes { border: 1px solid #b8c8d6; background: #f7fafc; padding: 7px; }"
        ".warnings { color: #7a2f18; }"
        ".page-break { page-break-before: always; }"
        ".graph { page-break-before: always; page-break-inside: avoid; }"
        ".graph-image { margin: 0; text-align: center; }"
        "</style></head><body>");
    html += coverHtml(record, model, tourbillonRuns, isoTests, powerReserveRuns, version,
                      generatedAt, coverLogoAvailable);
    html += QStringLiteral(
        "<h1 class='report-start'>ChronoPulse Watch Report</h1>");
    html += QStringLiteral("<div class='subtitle'>%1 | Generated %2 | ChronoPulse %3</div>")
        .arg(watchIdentifier(record.id).toHtmlEscaped(),
             generatedAt.toString(
                 QStringLiteral("yyyy-MM-dd HH:mm:ss t")).toHtmlEscaped(),
             version.toHtmlEscaped());
    html += QStringLiteral("<h2>Watch and Owner Information</h2><table class='identity'>");
    html += informationRow(QStringLiteral("Owner"), htmlText(record.ownerName));
    html += informationRow(QStringLiteral("Record ID"), watchIdentifier(record.id));
    html += informationRow(QStringLiteral("Record date"),
                           record.recordDate.isValid()
                               ? record.recordDate.toString(Qt::ISODate).toHtmlEscaped()
                               : QStringLiteral("-"));
    html += informationRow(QStringLiteral("Brand"), htmlText(record.brand));
    html += informationRow(QStringLiteral("Series"), htmlText(record.series));
    html += informationRow(QStringLiteral("Type"), htmlText(record.type));
    html += informationRow(QStringLiteral("Caliber"), htmlText(record.caliber));
    html += informationRow(QStringLiteral("Reference"), htmlText(record.reference));
    html += informationRow(QStringLiteral("Serial number"), htmlText(record.serialNumber));
    html += informationRow(
        QStringLiteral("Current movement type"),
        record.movementType == ChronoPulse::MovementType::Tourbillon
            ? QStringLiteral("Tourbillon") : QStringLiteral("Standard"));
    html += QStringLiteral("</table>");

    // Standard-position, Tourbillon, ISO and Power Reserve are independent histories.
    // Render only the sections backed by the selections made for this report.
    if (!model.positions.isEmpty())
    {
        html += settingsHtml(model.contexts, nomenclature);
        html += positionResultsHtml(model.positions, nomenclature);
        html += statisticsHtml(model, nomenclature);
    }
    html += notesAndWarningsHtml(record, model, tourbillonRuns, isoTests, powerReserveRuns);
    html += tourbillonRunsHtml(tourbillonRuns, nomenclature);
    html += WatchRecordsPdf::powerReserveTestsHtml(powerReserveRuns, nomenclature);
    html += isochronismTestsHtml(isoTests, nomenclature);
    if (!model.positions.isEmpty())
        html += graphHtml(options, model.positions, nomenclature);
    html += QStringLiteral("</body></html>");
    return html;
}
} // namespace

bool WatchRecordsPdfReportExporter::exportActiveWatch(
    const WatchDatabase* database,
    qint64 watchId,
    WatchAnalysis::PositionNomenclature nomenclature,
    const QString& filePath,
    const WatchRecordsPdfReportOptions& options,
    QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();
    if (!database || !database->isOpen())
    {
        setError(errorMessage, QStringLiteral("The watch database is not open."));
        return false;
    }
    if (watchId <= 0)
    {
        setError(errorMessage, QStringLiteral("No active watch record is available to report."));
        return false;
    }
    if (filePath.trimmed().isEmpty())
    {
        setError(errorMessage, QStringLiteral("No PDF filename was selected."));
        return false;
    }

    QString error;
    WatchRecord record;
    if (!database->watchById(watchId, &record, &error))
    {
        setError(errorMessage, error.isEmpty()
                                   ? QStringLiteral("The active watch record could not be loaded.")
                                   : error);
        return false;
    }
    const QVector<WatchPositionSummary> summaries =
        database->positionSummaries(watchId, &error);
    if (!error.isEmpty())
    {
        setError(errorMessage, QStringLiteral("Unable to load position summaries: %1").arg(error));
        return false;
    }
    const bool hasSamples = std::any_of(
        summaries.cbegin(), summaries.cend(),
        [](const WatchPositionSummary& summary) { return summary.sampleCount > 0; });
    const QVector<WatchTourbillonRunSummary> tourbillonSummaries =
        database->tourbillonRunSummaries(watchId, &error);
    if (!error.isEmpty())
    {
        setError(errorMessage, QStringLiteral("Unable to load Tourbillon run history: %1").arg(error));
        return false;
    }
    const QVector<WatchIsoTestSummary> isoSummaries =
        database->isoTestSummaries(watchId, &error);
    if (!error.isEmpty())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to load ISO test history: %1").arg(error));
        return false;
    }

    // Resolve only the run ids requested by the report.  Routine "Latest Run"
    // reports therefore load one sample set instead of reading the watch's
    // entire Polar history into memory.
    QVector<qint64> requestedTourbillonRunIds;
    switch (options.tourbillonRunSelection)
    {
    case WatchRecordsTourbillonRunSelection::LatestRun:
        for (auto it = tourbillonSummaries.crbegin(); it != tourbillonSummaries.crend(); ++it)
        {
            if (it->sampleCount > 0)
            {
                requestedTourbillonRunIds.push_back(it->id);
                break;
            }
        }
        break;

    case WatchRecordsTourbillonRunSelection::AllRuns:
        for (const WatchTourbillonRunSummary& run : tourbillonSummaries)
        {
            if (run.sampleCount > 0)
                requestedTourbillonRunIds.push_back(run.id);
        }
        break;

    case WatchRecordsTourbillonRunSelection::SelectedRuns:
        for (const WatchTourbillonRunSummary& run : tourbillonSummaries)
        {
            if (run.sampleCount > 0 && options.selectedTourbillonRunIds.contains(run.id))
                requestedTourbillonRunIds.push_back(run.id);
        }
        break;
    }

    QVector<WatchTourbillonRun> tourbillonRuns = database->tourbillonRunsByIds(
        watchId, requestedTourbillonRunIds, &error);
    if (!error.isEmpty())
    {
        setError(errorMessage, QStringLiteral("Unable to load Tourbillon report samples: %1").arg(error));
        return false;
    }

    // ISO summaries are returned newest first. Build the requested id list in
    // chronological order so multi-test reports read naturally from oldest to
    // newest while Latest Test still resolves to the first reportable row.
    QVector<qint64> requestedIsoTestIds;
    switch (options.isoTestSelection)
    {
    case WatchRecordsIsoTestSelection::LatestTest:
        for (const WatchIsoTestSummary& test : isoSummaries)
        {
            if (isoTestHasResults(test))
            {
                requestedIsoTestIds.push_back(test.id);
                break;
            }
        }
        break;

    case WatchRecordsIsoTestSelection::AllTests:
        for (auto it = isoSummaries.crbegin(); it != isoSummaries.crend(); ++it)
        {
            if (isoTestHasResults(*it))
                requestedIsoTestIds.push_back(it->id);
        }
        break;

    case WatchRecordsIsoTestSelection::SelectedTests:
        for (auto it = isoSummaries.crbegin(); it != isoSummaries.crend(); ++it)
        {
            if (isoTestHasResults(*it)
                && options.selectedIsoTestIds.contains(it->id))
            {
                requestedIsoTestIds.push_back(it->id);
            }
        }
        break;
    }

    QVector<WatchIsoTest> isoTests;
    isoTests.reserve(requestedIsoTestIds.size());
    for (const qint64 isoTestId : requestedIsoTestIds)
    {
        WatchIsoTest test;
        if (!database->isoTestById(watchId, isoTestId, &test, &error))
        {
            setError(errorMessage,
                     QStringLiteral("Unable to load ISO test for the report: %1")
                         .arg(error));
            return false;
        }
        if (isoTestHasResults(test))
            isoTests.push_back(std::move(test));
    }

    // History is newest-first. Filter metadata before loading the bounded
    // chart for each included test, and print all/subsets oldest-first.
    const auto powerReserveHistory = database->powerReserveRuns(watchId, &error);
    if (!error.isEmpty())
    {
        setError(errorMessage, QStringLiteral("Unable to load Power Reserve history: %1").arg(error));
        return false;
    }
    QVector<PowerReserve::Run> powerReserveRuns;
    if (!WatchRecordsPdf::selectPowerReserveTests(powerReserveHistory, options, &powerReserveRuns, &error))
    {
        setError(errorMessage, error);
        return false;
    }
    const bool hasTourbillonSamples = std::any_of(
        tourbillonRuns.cbegin(), tourbillonRuns.cend(),
        [](const WatchTourbillonRun& run) { return !run.samples.isEmpty(); });
    const bool hasIsoResults = std::any_of(
        isoTests.cbegin(), isoTests.cend(),
        [](const WatchIsoTest& test) { return isoTestHasResults(test); });
    if (!hasSamples && !hasTourbillonSamples && !hasIsoResults && powerReserveRuns.isEmpty())
    {
        setError(errorMessage,
                 QStringLiteral("The active watch has no stored measurement data to report."));
        return false;
    }
    const QVector<WatchPositionStatistics> statistics =
        database->positionStatistics(watchId, &error);
    if (!error.isEmpty())
    {
        setError(errorMessage, QStringLiteral("Unable to load position statistics: %1").arg(error));
        return false;
    }
    const QVector<WatchPositionTestContext> contexts =
        database->positionTestContexts(watchId, &error);
    if (!error.isEmpty())
    {
        setError(errorMessage, QStringLiteral("Unable to load recorded run settings: %1").arg(error));
        return false;
    }
    const WatchRecordsPdf::ReportModel model =
        WatchRecordsPdf::buildReportModel(summaries, statistics, contexts);
    // Time traces use bounded display samples. Tables, statistics, and
    // Deviation histograms use the complete stored sample set; histogram
    // decimation would change both distribution shape and sigma.
    const QVector<WatchPositionTraceSample> chartSamples =
        database->allMeasurementSamples(
            watchId, &error, kMaximumChartSamplesPerPositionTest, 0, true);
    if (!error.isEmpty())
    {
        setError(errorMessage, QStringLiteral("Unable to load graph samples: %1").arg(error));
        return false;
    }

    QVector<QVector<WatchMeasurementSample>> deviationSamples;
    deviationSamples.reserve(model.positions.size());
    for (const WatchRecordsPdf::PositionResult& position : model.positions)
    {
        QVector<WatchMeasurementSample> samples = database->measurementSamples(
            watchId, position.position, &error, 0);
        if (!error.isEmpty())
        {
            setError(errorMessage,
                     QStringLiteral("Unable to load complete Deviation samples for %1: %2")
                         .arg(position.position, error));
            return false;
        }
        deviationSamples.push_back(std::move(samples));
    }

    // Capture the timestamp once so the cover and detailed report header can
    // never disagree if generation crosses a clock or date boundary.
    const QDateTime reportGeneratedAt = QDateTime::currentDateTime();

    QSaveFile output(filePath);
    if (!output.open(QIODevice::WriteOnly))
    {
        setError(errorMessage,
                 QStringLiteral("Unable to create '%1': %2")
                     .arg(QFileInfo(filePath).fileName(), output.errorString()));
        return false;
    }
    bool reportRendered = false;
    {
        QPdfWriter writer(&output);
        writer.setResolution(kPdfResolutionDpi);
        writer.setPageSize(QPageSize(QPageSize::Letter));
        writer.setPageMargins(QMarginsF(kPdfPageMarginMillimeters,
                                       kPdfPageMarginMillimeters,
                                       kPdfPageMarginMillimeters,
                                       kPdfPageMarginMillimeters),
                              QPageLayout::Millimeter);
        writer.setTitle(QStringLiteral("ChronoPulse Watch Report - %1")
                            .arg(watchIdentifier(watchId)));
        writer.setCreator(QStringLiteral("ChronoPulse"));

        const PdfPageGeometry geometry = pdfPageGeometry(writer);
        QTextDocument document;
        document.setDefaultFont(QFont(QStringLiteral("Segoe UI"), 10));
        document.setDocumentMargin(kDocumentMarginPixels);
        document.setPageSize(geometry.documentPageSize);
        const auto addChartResource =
            [&document, &geometry](const QUrl& url, const QImage& chart)
            {
                document.addResource(
                    QTextDocument::ImageResource, url,
                    fitChartToPdfPage(chart, geometry.maximumChartWidthPixels));
            };
        QImage coverLogo(QStringLiteral(":/icons/ChronoPulse.png"));
        const bool coverLogoAvailable = !coverLogo.isNull();
        if (coverLogoAvailable)
        {
            coverLogo = coverLogo.scaled(
                QSize(132, 132), Qt::KeepAspectRatio, Qt::SmoothTransformation);
            document.addResource(
                QTextDocument::ImageResource,
                QUrl(QString::fromLatin1(kCoverLogoImageUrl)),
                coverLogo);
        }
        const WatchToleranceProfile radarTolerance =
            WatchTolerances::resolvedProfile(
                record.type, record.customToleranceProfile);
        const double radarMinimumRate = radarTolerance.valid
            ? radarTolerance.minimumRateSecondsPerDay
            : WatchAnalysis::kRadarFallbackMinimumRate;
        const double radarMaximumRate = radarTolerance.valid
            ? radarTolerance.maximumRateSecondsPerDay
            : WatchAnalysis::kRadarFallbackMaximumRate;
        if (!model.positions.isEmpty())
        {
            addChartResource(
                QUrl(QString::fromLatin1(kRadarImageUrl)),
                WatchRecordsPdf::renderRadarDisplay(
                    model.positions, model.expectedPositions, nomenclature,
                    radarMinimumRate, radarMaximumRate));
        }
        for (int index = 0; index < model.positions.size(); ++index)
        {
            const QString label = WatchAnalysis::shortPositionName(
                model.positions.at(index).position, nomenclature);
            addChartResource(
                QUrl(deviationImageUrl(index)),
                WatchRecordsPdf::renderDeviationDisplay(
                    deviationSamples.at(index), label));
        }
        if (!model.positions.isEmpty())
        {
            addChartResource(
                QUrl(QString::fromLatin1(kTotalTraceImageUrl)),
                WatchRecordsPdf::renderTraceDisplay(
                    chartSamples, nomenclature, QStringLiteral("Total Trace")));
        }
        if (options.includeIndividualPositionTraces)
        {
            for (int index = 0; index < model.positions.size(); ++index)
            {
                const auto& position = model.positions.at(index);
                addChartResource(
                    QUrl(QStringLiteral("chronopulse://report/position-%1").arg(index)),
                    WatchRecordsPdf::renderTraceDisplay(
                        WatchRecordsPdf::traceSamplesForPosition(
                            chartSamples, position.position),
                        nomenclature,
                        QStringLiteral("Position Trace - %1")
                            .arg(WatchAnalysis::shortPositionName(
                                position.position, nomenclature))));
            }
        }

        // Persisted Polar samples are rendered with the same shared renderer
        // and analyzer as the live tab.  This prevents report-only bin or
        // cardinal-value behavior from diverging from what the user saw.
        for (int index = 0; index < tourbillonRuns.size(); ++index)
        {
            if (tourbillonRuns.at(index).samples.isEmpty())
                continue;
            addChartResource(
                QUrl(tourbillonImageUrl(index)),
                renderTourbillonPolarRate(tourbillonRuns.at(index)));
        }

        // The PDF renderer and live ISO tab share the same filtering,
        // amplitude ranges, decimation, and five-degree trend preparation.
        for (int index = 0; index < isoTests.size(); ++index)
        {
            if (isoTests.at(index).curveSamples.isEmpty())
                continue;
            addChartResource(
                QUrl(isochronismImageUrl(index)),
                WatchRecordsPdf::renderIsochronismCurve(
                    isoPlotPoints(isoTests.at(index)), nomenclature));
        }
        for (int index = 0; index < powerReserveRuns.size(); ++index)
        {
            const auto& run = powerReserveRuns.at(index);
            std::vector<PowerReserve::Point> points;
            if (!database->powerReserveReportPoints(watchId, run.id, &points, &error))
            {
                output.cancelWriting();
                setError(errorMessage, QStringLiteral("Unable to load Power Reserve trends: %1").arg(error));
                return false;
            }
            addChartResource(QUrl(WatchRecordsPdf::powerReserveImageUrl(index)),
                WatchRecordsPdf::renderPowerReserveTrends(run, points,
                    WatchAnalysis::shortPositionName(run.position, nomenclature)));
        }
        document.setHtml(reportHtml(record, model, tourbillonRuns, isoTests, powerReserveRuns,
                                    nomenclature, options, reportGeneratedAt,
                                    coverLogoAvailable));
        reportRendered = renderDocumentWithPageNumbers(
            &document, &writer, geometry);
    }
    if (!reportRendered)
    {
        output.cancelWriting();
        setError(errorMessage,
                 QStringLiteral("Unable to render the PDF report pages."));
        return false;
    }
    if (!output.commit())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to finish '%1': %2")
                     .arg(QFileInfo(filePath).fileName(), output.errorString()));
        return false;
    }
    return true;
}
