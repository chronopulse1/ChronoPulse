#include "WatchRecords/WatchRecordsPdfReportCharts.h"
#include "WatchAnalysis/RadarRatePlotGeometry.h"
#include "TourbillonPolar/TourbillonPolarModel.h"
#include "TourbillonPolar/TourbillonPolarPlotRenderer.h"

#include <QColor>
#include <QGuiApplication>
#include <QImage>
#include <QDir>
#include <limits>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace
{
void requireCondition(bool condition, const char* expression, int line)
{
    if (!condition)
    {
        throw std::runtime_error(
            std::string("line ") + std::to_string(line)
            + ": requirement failed: " + expression);
    }
}
#define REQUIRE(expression) \
    requireCondition(static_cast<bool>(expression), #expression, __LINE__)

QVector<WatchMeasurementSample> stablePositionSamples()
{
    QVector<WatchMeasurementSample> samples;
    samples.reserve(240);
    for (int index = 0; index < 240; ++index)
    {
        WatchMeasurementSample sample;
        sample.rateSecondsPerDay = 0.70 + 0.10 * (index % 7);
        sample.amplitudeDegrees = 270.1 + 0.1 * (index % 5);
        samples.push_back(sample);
    }
    return samples;
}

void verifyDeviationPanelsHaveIndependentPainterState()
{
    const QImage chart = WatchRecordsPdf::renderDeviationDisplay(
        stablePositionSamples(), QStringLiteral("DU"));
    REQUIRE(!chart.isNull());
    REQUIRE(chart.size() == QSize(1800, 1160));

    // The regression filled the entire second panel with the first panel's
    // cyan bar brush. A healthy amplitude panel retains a substantial white
    // background above and between its bars.
    int whitePixels = 0;
    int inspectedPixels = 0;
    for (int y = 705; y < 755; ++y)
    {
        for (int x = 150; x < 1710; ++x)
        {
            ++inspectedPixels;
            if (chart.pixelColor(x, y) == QColor(Qt::white))
                ++whitePixels;
        }
    }
    REQUIRE(inspectedPixels > 0);
    REQUIRE(whitePixels > inspectedPixels / 2);

    // The renderer uses the same in-sigma color as the live Deviation model;
    // verify that real histogram bars were painted in both panels.
    const QColor inSigma(QStringLiteral("#9FB2C6"));
    bool rateBarsPresent = false;
    bool amplitudeBarsPresent = false;
    for (int y = 150; y <= 530; y += 4)
    {
        for (int x = 130; x <= 1730; x += 4)
            rateBarsPresent = rateBarsPresent || chart.pixelColor(x, y) == inSigma;
    }
    for (int y = 690; y <= 1070; y += 4)
    {
        for (int x = 130; x <= 1730; x += 4)
            amplitudeBarsPresent = amplitudeBarsPresent
                || chart.pixelColor(x, y) == inSigma;
    }
    REQUIRE(rateBarsPresent);
    REQUIRE(amplitudeBarsPresent);
}

bool fuzzyEqual(double left, double right)
{
    return std::abs(left - right) < 1.0e-9;
}

void verifySharedRadarGeometry()
{
    constexpr double plotRadius = 100.0;
    REQUIRE(fuzzyEqual(WatchAnalysis::radarRateRadiusForValue(
                           -5.0, -5.0, 15.0, plotRadius), 22.0));
    REQUIRE(fuzzyEqual(WatchAnalysis::radarRateRadiusForValue(
                           15.0, -5.0, 15.0, plotRadius), 88.0));
    REQUIRE(fuzzyEqual(WatchAnalysis::radarRateRadiusForValue(
                           0.0, -5.0, 15.0, plotRadius), 38.5));
    REQUIRE(fuzzyEqual(WatchAnalysis::radarRateRadiusForValue(
                           3.0, -5.0, 15.0, plotRadius), 48.4));
    REQUIRE(fuzzyEqual(WatchAnalysis::radarRateRadiusForValue(
                           -10.0, -5.0, 15.0, plotRadius), 0.0));
    REQUIRE(fuzzyEqual(WatchAnalysis::radarRateRadiusForValue(
                           20.0, -5.0, 15.0, plotRadius), 100.0));

    const QVector<double> grid =
        WatchAnalysis::radarRateGridValues(-5.0, 15.0);
    REQUIRE(grid == QVector<double>({-5.0, -2.5, 0.0, 7.5, 15.0}));

    QVector<QPointF> complete;
    const double pi = std::acos(-1.0);
    for (int index = 0; index < 6; ++index)
    {
        const double angle = 2.0 * pi * index / 6.0;
        complete.push_back(QPointF(std::cos(angle), std::sin(angle)));
    }
    const WatchAnalysis::RadarRateTraceGeometry smoothed =
        WatchAnalysis::buildRadarRateTraceGeometry(complete);
    REQUIRE(smoothed.closed);
    REQUIRE(smoothed.validPointIndexes.size() == 6);
    REQUIRE(smoothed.path.elementCount() > 7);

    complete[2] = QPointF(qQNaN(), qQNaN());
    const WatchAnalysis::RadarRateTraceGeometry incomplete =
        WatchAnalysis::buildRadarRateTraceGeometry(complete);
    REQUIRE(!incomplete.closed);
    REQUIRE(incomplete.validPointIndexes.size() == 5);
}

void verifyPdfRadarUsesAbsoluteWatchToleranceScale()
{
    const QStringList expected = {
        QStringLiteral("DU"), QStringLiteral("DD"),
        QStringLiteral("CL"), QStringLiteral("CD"),
        QStringLiteral("CR"), QStringLiteral("CU")};
    const QVector<double> rates = {3.0, 1.0, 2.0, 1.0, 4.1, 1.0};
    QVector<WatchRecordsPdf::PositionResult> positions;
    for (int index = 0; index < expected.size(); ++index)
    {
        WatchRecordsPdf::PositionResult result;
        result.position = expected.at(index);
        result.averageRateSecondsPerDay = rates.at(index);
        positions.push_back(result);
    }

    const QImage chart = WatchRecordsPdf::renderRadarDisplay(
        positions, expected,
        WatchAnalysis::PositionNomenclature::Crown,
        -5.0, 15.0);
    REQUIRE(!chart.isNull());
    REQUIRE(chart.size() == QSize(1800, 1160));

    const QColor limitColor(QStringLiteral("#D1495B"));
    const QColor traceColor(QStringLiteral("#007EA8"));
    int limitPixels = 0;
    int tracePixels = 0;
    for (int y = 100; y < 1050; y += 2)
    {
        for (int x = 350; x < 1450; x += 2)
        {
            limitPixels += chart.pixelColor(x, y) == limitColor;
            tracePixels += chart.pixelColor(x, y) == traceColor;
        }
    }
    REQUIRE(limitPixels > 500);
    REQUIRE(tracePixels > 100);

    // DU at +3 s/day must use the shared absolute -5..+15 mapping, not a
    // report-only distance from the overall mean.
    const double duRadius = WatchAnalysis::radarRateRadiusForValue(
        3.0, -5.0, 15.0, 390.0);
    bool duMarkerPresent = false;
    for (int y = qRound(580.0 - duRadius) - 12;
         y <= qRound(580.0 - duRadius) + 12; ++y)
    {
        for (int x = 888; x <= 912; ++x)
            duMarkerPresent = duMarkerPresent
                || chart.pixelColor(x, y) == traceColor;
    }
    REQUIRE(duMarkerPresent);
}
void verifySharedTourbillonPolarRenderer()
{
    TourbillonPolar::Config config;
    config.rotationSeconds = 60;
    config.rotations = 1;
    config.binWidthDegrees = 5.0;

    std::vector<TourbillonPolar::HistoryPoint> history;
    for (int angle = 0; angle < 360; angle += 5)
    {
        TourbillonPolar::HistoryPoint point;
        point.completedBeatIndex = angle;
        point.angleDegrees = angle;
        point.revolution = 1;
        point.measurement.valid = true;
        point.measurement.rateSecondsPerDay = std::sin(qDegreesToRadians(angle)) * 3.0;
        point.measurement.beatErrorMilliseconds = 0.10;
        point.measurement.amplitudeDegrees = 255.0;
        history.push_back(point);
    }

    const TourbillonPolar::Analysis analysis =
        TourbillonPolar::Model::analyzeHistory(config, history);
    REQUIRE(analysis.summary.p000.rate.valid);
    REQUIRE(analysis.summary.p090.rate.valid);
    REQUIRE(analysis.summary.xp.rate.valid);

    TourbillonPolarRender::Input input;
    input.analysis = &analysis;
    input.history = &history;
    input.metric = TourbillonPolar::Metric::Rate;
    input.plotMode = TourbillonPolar::PlotMode::Averaged;

    TourbillonPolarRender::Palette palette;
    palette.background = QColor(Qt::white);
    palette.text = QColor(QStringLiteral("#17324d"));
    palette.secondaryText = QColor(QStringLiteral("#526273"));
    palette.gridMajor = QColor(QStringLiteral("#9fb2c6"));
    palette.gridMinor = QColor(QStringLiteral("#d6e1e8"));
    palette.trace = QColor(QStringLiteral("#007ea8"));
    palette.phase = QColor(QStringLiteral("#b23a8a"));

    const QImage chart = TourbillonPolarRender::renderImage(
        QSize(1800, 1160), input, palette);
    REQUIRE(!chart.isNull());
    REQUIRE(chart.size() == QSize(1800, 1160));

    // The shared renderer must paint both structural content and the Polar
    // trace.  Use tolerant colour matching rather than a single density
    // threshold: Windows and Linux rasterizers can cover a slightly different
    // number of antialiased pixels even though the rendered graph is correct.
    const auto nearColor = [](const QColor& actual, const QColor& expected)
    {
        constexpr int tolerance = 12;
        return std::abs(actual.red() - expected.red()) <= tolerance
            && std::abs(actual.green() - expected.green()) <= tolerance
            && std::abs(actual.blue() - expected.blue()) <= tolerance;
    };

    int paintedPixels = 0;
    int tracePixels = 0;
    for (int y = 80; y < 1080; y += 3)
    {
        for (int x = 100; x < 1700; x += 3)
        {
            const QColor pixel = chart.pixelColor(x, y);
            if (!nearColor(pixel, palette.background))
                ++paintedPixels;
            if (nearColor(pixel, palette.trace))
                ++tracePixels;
        }
    }
    REQUIRE(paintedPixels > 1000);
    REQUIRE(tracePixels > 20);
}

void verifyIsochronismCurveRenderer()
{
    QVector<Isochronism::PlotPoint> points;
    for (const QString& position : {QStringLiteral("DU"), QStringLiteral("DD")})
    {
        for (int amplitude = 220; amplitude <= 300; amplitude += 2)
        {
            Isochronism::PlotPoint point;
            point.position = position;
            point.amplitudeDegrees = amplitude;
            point.rateSecondsPerDay = position == QStringLiteral("DU")
                ? (amplitude - 260.0) / 12.0
                : 1.5 - (amplitude - 260.0) / 18.0;
            points.push_back(point);
        }
    }

    // The shared preparation contract keeps the live plot and PDF graph on
    // identical position filtering, five-degree means, and automatic ranges.
    const Isochronism::PlotData prepared =
        Isochronism::buildPlotData(points);
    REQUIRE(prepared.series.size() == 2);
    REQUIRE(prepared.series.at(0).position == QStringLiteral("DU"));
    REQUIRE(prepared.series.at(1).position == QStringLiteral("DD"));
    REQUIRE(prepared.series.at(0).trendPoints.size() >= 16);
    REQUIRE(prepared.amplitudeMinimum <= 215.0);
    REQUIRE(prepared.amplitudeMaximum >= 305.0);
    REQUIRE(prepared.rateMinimum < 0.0);
    REQUIRE(prepared.rateMaximum > 0.0);

    const QImage chart = WatchRecordsPdf::renderIsochronismCurve(
        points, WatchAnalysis::PositionNomenclature::Crown);
    REQUIRE(!chart.isNull());
    REQUIRE(chart.size() == QSize(1800, 1160));

    const QColor duColor(QStringLiteral("#0072B2"));
    const QColor ddColor(QStringLiteral("#D55E00"));
    int structuralPixels = 0;
    int duPixels = 0;
    int ddPixels = 0;
    for (int y = 80; y < 1080; y += 2)
    {
        for (int x = 80; x < 1720; x += 2)
        {
            const QColor pixel = chart.pixelColor(x, y);
            structuralPixels += pixel != QColor(Qt::white);
            duPixels += pixel == duColor;
            ddPixels += pixel == ddColor;
        }
    }
    REQUIRE(structuralPixels > 1000);
    REQUIRE(duPixels > 20);
    REQUIRE(ddPixels > 20);

    // The raw-point budget is anchored to physical amplitude buckets. A real
    // legacy outlier therefore remains visible after later points arrive
    // instead of blinking in and out with an every-Nth sample index.
    QVector<Isochronism::PlotPoint> dense;
    for (int index = 0; index < 500; ++index)
    {
        Isochronism::PlotPoint point;
        point.position = QStringLiteral("DU");
        point.amplitudeDegrees = 240.0 + 60.0 * index / 499.0;
        point.rateSecondsPerDay = 5.0 + 0.2 * std::sin(index * 0.1);
        dense.push_back(point);
    }
    Isochronism::PlotPoint outlier;
    outlier.position = QStringLiteral("DU");
    outlier.amplitudeDegrees = 270.0;
    outlier.rateSecondsPerDay = 49.0;
    dense.push_back(outlier);

    const auto containsOutlier = [](const Isochronism::PlotData& data)
    {
        if (data.series.isEmpty())
            return false;
        return std::any_of(
            data.series.front().rawPoints.cbegin(),
            data.series.front().rawPoints.cend(),
            [](const Isochronism::PlotPoint& point)
            {
                return std::fabs(point.rateSecondsPerDay - 49.0) < 1.0e-12;
            });
    };
    const Isochronism::PlotData beforeAppend =
        Isochronism::buildPlotData(dense, 30);
    REQUIRE(containsOutlier(beforeAppend));
    for (int index = 0; index < 80; ++index)
    {
        Isochronism::PlotPoint point;
        point.position = QStringLiteral("DU");
        point.amplitudeDegrees = 255.0 + 0.1 * index;
        point.rateSecondsPerDay = 5.1;
        dense.push_back(point);
    }
    const Isochronism::PlotData afterAppend =
        Isochronism::buildPlotData(dense, 30);
    REQUIRE(containsOutlier(afterAppend));
}

} // namespace

namespace
{
void verifyDenseWarmupDashRendering()
{
    QVector<WatchPositionTraceSample> samples;
    std::vector<PowerReserve::Point> reserve;
    for (qint64 time = 0; time <= 100000; time += 20)
    {
        WatchPositionTraceSample sample;
        sample.positionTestId = 1;
        sample.position = QStringLiteral("DU");
        sample.elapsedMilliseconds = time;
        sample.rateSecondsPerDay = 10;
        sample.amplitudeDegrees = 270;
        sample.beatErrorMilliseconds = .2;
        sample.provisional = time < 50000;
        samples.push_back(sample);
        reserve.push_back({time, 10, 270,
            sample.provisional ? std::numeric_limits<double>::quiet_NaN() : 0, sample.provisional});
    }
    const auto trace = WatchRecordsPdf::renderTraceDisplay(samples,
        WatchAnalysis::PositionNomenclature::Crown, QStringLiteral("v15.9 provisional trace"));
    PowerReserve::Run run;
    run.id = 1;
    run.state = PowerReserve::State::Stopped;
    run.elapsedMilliseconds = 100000;
    const auto power = WatchRecordsPdf::renderPowerReserveTrends(run, reserve, QStringLiteral("DU"));
    const auto columns = [](const QImage& image, int first, int last, int center) {
        int count = 0;
        const QColor color(QStringLiteral("#0072B2"));
        for (int x = first; x < last; ++x)
        {
            bool painted = false;
            for (int y = center - 2; y <= center + 2; ++y)
            {
                const auto pixel = image.pixelColor(x, y);
                painted |= std::abs(pixel.red() - color.red()) < 20
                    && std::abs(pixel.green() - color.green()) < 20
                    && std::abs(pixel.blue() - color.blue()) < 20;
            }
            count += painted;
        }
        return count;
    };
    for (const auto& fixture : {std::make_pair(trace, 265), std::make_pair(power, 275)})
    {
        const int dashed = columns(fixture.first, 200, 700, fixture.second);
        const int solid = columns(fixture.first, 1000, 1500, fixture.second);
        REQUIRE(solid > 450);
        REQUIRE(dashed > solid / 3);
        REQUIRE(dashed < solid * .90);
    }
    const auto artifacts = qEnvironmentVariable("CHRONOPULSE_TEST_ARTIFACTS");
    if (!artifacts.isEmpty())
    {
        QDir().mkpath(artifacts);
        REQUIRE(trace.save(QDir(artifacts).filePath(QStringLiteral("v159-pdf-trace.png"))));
        REQUIRE(power.save(QDir(artifacts).filePath(QStringLiteral("v159-pdf-power-reserve.png"))));
    }
}
}

int main(int argc, char* argv[])
{
    QGuiApplication application(argc, argv);
    try
    {
        verifyDenseWarmupDashRendering();
        verifyDeviationPanelsHaveIndependentPainterState();
        verifySharedRadarGeometry();
        verifyPdfRadarUsesAbsoluteWatchToleranceScale();
        verifySharedTourbillonPolarRenderer();
        verifyIsochronismCurveRenderer();
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "PDF report chart tests passed\n";
    return 0;
}
