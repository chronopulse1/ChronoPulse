#include "WatchRecords/WatchRecordsPdfReportModel.h"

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

bool closeEnough(double actual, double expected, double tolerance = 1.0e-10)
{
    return std::abs(actual - expected)
        <= tolerance * std::max({1.0, std::abs(actual), std::abs(expected)});
}

WatchPositionSummary summary(const QString& position)
{
    WatchPositionSummary value;
    value.position = position;
    value.durationMilliseconds = 60000;
    value.sampleCount = 10;
    return value;
}

WatchPositionStatistics statistic(const QString& position,
                                  double rate,
                                  double beat,
                                  double amplitude)
{
    WatchPositionStatistics value;
    value.position = position;
    value.sampleCount = 10;
    value.averageRateSecondsPerDay = rate;
    value.averageBeatErrorMilliseconds = beat;
    value.averageAmplitudeDegrees = amplitude;
    return value;
}

WatchPositionTestContext context(const QString& position)
{
    WatchPositionTestContext value;
    value.position = position;
    value.metadataAvailable = true;
    value.applicationVersion = QStringLiteral("12.2");
    value.positionMode = 5;
    value.inputMode = QStringLiteral("Live");
    value.inputDevice = QStringLiteral("Fixture microphone");
    value.bphMode = QStringLiteral("Manual");
    value.resolvedBph = 28800;
    value.liftAngleDegrees = 52;
    value.integrationSetting = QStringLiteral("20 s");
    value.sampleRateHz = 48000;
    value.highPassCutoffHz = 1000.0;
    value.stabilizationMilliseconds = 30000;
    value.plannedMeasurementMilliseconds = 60000;
    value.qualitySampleCount = 10;
    return value;
}

void verifyFullMetricMatrix()
{
    const QStringList positions = {
        QStringLiteral("DU"), QStringLiteral("DD"), QStringLiteral("CL"),
        QStringLiteral("CD"), QStringLiteral("CU")
    };
    QVector<WatchPositionSummary> summaries;
    QVector<WatchPositionStatistics> statistics;
    QVector<WatchPositionTestContext> contexts;
    const double rates[] = {1.0, 3.0, -2.0, 4.0, 0.0};
    for (int index = 0; index < positions.size(); ++index)
    {
        summaries.push_back(summary(positions.at(index)));
        statistics.push_back(statistic(
            positions.at(index), rates[index], 0.1 * index, 250.0 + 5.0 * index));
        contexts.push_back(context(positions.at(index)));
    }

    const WatchRecordsPdf::ReportModel model =
        WatchRecordsPdf::buildReportModel(summaries, statistics, contexts);
    REQUIRE(model.positions.size() == 5);
    REQUIRE(model.totalSampleCount == 50);
    REQUIRE(model.totalDurationMilliseconds == 300000);
    REQUIRE(closeEnough(model.rate.average, 1.2));
    REQUIRE(closeEnough(model.rate.standardDeviation, std::sqrt(4.56)));
    REQUIRE(closeEnough(model.beatError.standardDeviation, std::sqrt(0.02)));
    REQUIRE(closeEnough(model.amplitude.standardDeviation, std::sqrt(50.0)));
    REQUIRE(closeEnough(model.rate.averageHorizontal, 2.0));
    REQUIRE(closeEnough(model.rate.averageVertical, 2.0 / 3.0));
    REQUIRE(closeEnough(model.rate.deltaHorizontal, 2.0));
    REQUIRE(closeEnough(model.rate.deltaVertical, 6.0));
    REQUIRE(closeEnough(model.rate.deltaPeak, 6.0));
    REQUIRE(closeEnough(model.rate.averageVerticalMinusHorizontal, -4.0 / 3.0));
    REQUIRE(model.deltaRateValid);
    REQUIRE(closeEnough(model.deltaRateSecondsPerDay, -2.0));
    REQUIRE(model.missingPositions.isEmpty());
}

void verifyWarningsAndLegacyHandling()
{
    QVector<WatchPositionSummary> summaries = {summary(QStringLiteral("DU"))};
    summaries[0].durationMilliseconds = 10000;
    QVector<WatchPositionStatistics> statistics = {
        statistic(QStringLiteral("DU"), 1.0, 0.1, 270.0)
    };
    WatchPositionTestContext du = context(QStringLiteral("DU"));
    du.stabilizationMilliseconds = 0;
    du.maximumRateSigmaSecondsPerDay = 4.0;
    // These are peak counts from one rolling integration window. They remain
    // useful diagnostics in the quality table but are not report warnings
    // without a denominator and evidence that the condition persisted.
    du.maximumNoiseEventCount = 20;
    du.maximumRejectedEventCount = 8;
    WatchPositionTestContext legacy;
    legacy.position = QStringLiteral("DD");
    const WatchRecordsPdf::ReportModel model = WatchRecordsPdf::buildReportModel(
        summaries, statistics, {du, legacy});
    REQUIRE(model.warnings.join(QStringLiteral(" ")).contains(QStringLiteral("incomplete")));
    REQUIRE(model.warnings.join(QStringLiteral(" ")).contains(QStringLiteral("no stabilization")));
    REQUIRE(model.warnings.join(QStringLiteral(" ")).contains(QStringLiteral("legacy")));
    REQUIRE(model.warnings.join(QStringLiteral(" ")).contains(QStringLiteral("Missing expected positions")));
    REQUIRE(!model.warnings.join(QStringLiteral(" ")).contains(QStringLiteral("off-grid noise")));
    REQUIRE(!model.warnings.join(QStringLiteral(" ")).contains(QStringLiteral("rejected up to")));
}
} // namespace

int main()
{
    try
    {
        verifyFullMetricMatrix();
        verifyWarningsAndLegacyHandling();
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "PDF report model tests passed\n";
    return 0;
}
