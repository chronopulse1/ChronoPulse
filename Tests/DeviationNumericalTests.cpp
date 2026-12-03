#include "ChronoAnalytics.h"
#include "DeviationDisplayModel.h"
#include "WatchAnalysis/MeasurementAdmission.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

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

bool closeEnough(double actual, double expected, double tolerance = 1.0e-11)
{
    return std::abs(actual - expected)
        <= tolerance * std::max({1.0, std::abs(actual), std::abs(expected)});
}

std::int64_t histogramCount(const chrono::DeviationStats& stats)
{
    return std::accumulate(stats.bins.cbegin(), stats.bins.cend(),
                           std::int64_t{0});
}

double seriesCount(const chrono::DeviationDisplaySeries& series)
{
    return std::accumulate(series.counts.cbegin(), series.counts.cend(), 0.0);
}

void verifyIntegrationRecoveryPreservesStatistics()
{
    chrono::ChronoAnalytics analytics;
    analytics.setSampleRate(48000.0);
    analytics.setLiftAngle(52.0);
    analytics.setBph(28800);
    chrono::Integration integration;
    integration.value = 8.0;
    analytics.setIntegration(integration);
    auto feed = [&](double start, int count) {
        for (int i = 0; i < count; ++i)
        {
            const double seconds = start + i * 0.125;
            REQUIRE(analytics.onA(seconds * 48000.0));
            analytics.onC((seconds + 0.01) * 48000.0);
        }
    };
    feed(1.0, 80);
    REQUIRE(analytics.result().valid && analytics.result().full_window
        && !analytics.result().rate_warming && analytics.result().amplitude_deg > 0.0);
    analytics.recordSample(analytics.result());
    const auto count = analytics.deviationRate().n;
    const double mean = analytics.deviationRate().mean;
    analytics.invalidateIntegrationWindow();
    REQUIRE(!analytics.result().valid);
    REQUIRE(analytics.deviationRate().n == count);
    REQUIRE(analytics.deviationRate().mean == mean);
    REQUIRE(!analytics.requiresResetForBph(28800));
    REQUIRE(analytics.requiresResetForBph(21600));
    // Preserve absolute sample-domain time across a 22-second interruption;
    // a short post-gap prefix cannot reuse the pre-gap full window.
    feed(33.0, 8);
    REQUIRE(!analytics.result().full_window);
    // A second invalidation models lock reacquisition after unsynced events.
    analytics.invalidateIntegrationWindow();
    feed(34.0, 80);
    REQUIRE(analytics.result().valid && analytics.result().full_window
        && !analytics.result().rate_warming && analytics.result().amplitude_deg > 0.0);
    analytics.recordSample(analytics.result());
    REQUIRE(analytics.deviationRate().n == count + 1);
    REQUIRE(std::abs(analytics.result().rate) < 1e-6);
}

void verifyRateFitCountsAfterOutlierRejection()
{
    const auto configure = [](chrono::ChronoAnalytics& analytics) {
        analytics.setSampleRate(48000.0);
        analytics.setBph(28800);
    };
    const auto feed = [](chrono::ChronoAnalytics& analytics, int index,
                         double jitter = 0.0, double rate = 0.0) {
        const double period = 0.125 / (1.0 + rate / 86400.0);
        const double time = 10.0 + index * period + jitter;
        REQUIRE(analytics.onA(time * 48000.0));
        analytics.onC((time + 0.008) * 48000.0);
    };

    // Four clean points on each parity meet the default minimum exactly.
    chrono::ChronoAnalytics clean;
    configure(clean);
    for (int i = 0; i < 8; ++i) feed(clean, i);
    const auto ready = clean.resultWindow(20.0);
    REQUIRE(ready.valid && !ready.full_window && !ready.rate_warming);
    REQUIRE(WatchAnalysis::isTraceMeasurement(ready));

    // One rejected timestamp leaves only three usable points in the affected
    // parity. Exercise tic-only, toc-only and two-sided rejection separately.
    for (int mask : {1, 2, 3})
    {
        chrono::ChronoAnalytics analytics;
        configure(analytics);
        for (int i = 0; i < 8; ++i)
        {
            const bool outlier = (i == 2 && (mask & 1)) || (i == 3 && (mask & 2));
            feed(analytics, i, outlier ? 0.001 : 0.0);
        }
        const auto early = analytics.resultWindow(20.0);
        REQUIRE(early.valid && !early.full_window);
        REQUIRE(early.n_beats == 8);
        REQUIRE(early.n_rejected == ((mask & 1) != 0) + ((mask & 2) != 0));
        REQUIRE(early.rate_warming);
        REQUIRE(!WatchAnalysis::isTraceMeasurement(early));

        // A populated window does not override an under-supported rate fit.
        const auto full = analytics.resultWindow(1.0);
        REQUIRE(full.valid && full.full_window && full.rate_warming);
        REQUIRE(!WatchAnalysis::isCompleteMeasurement(full));
        analytics.recordSample(full);
        analytics.updateDeviationCurrent(full);
        REQUIRE(analytics.deviationRate().n == 0);
        REQUIRE(!analytics.deviationRate().has_current);

        // After another tic/toc pair, each rejected fit retains four points.
        feed(analytics, 8);
        feed(analytics, 9);
        const auto recovered = analytics.resultWindow(1.25);
        REQUIRE(recovered.valid && recovered.full_window && !recovered.rate_warming);
        REQUIRE(WatchAnalysis::isCompleteMeasurement(recovered));
        REQUIRE(std::abs(recovered.rate) < 1.0e-6);
        analytics.recordSample(recovered);
        REQUIRE(analytics.deviationRate().n == 1);

        // The configurable minimum also applies after rejection.
        analytics.setMinRateFitPoints(5);
        const auto stricter = analytics.resultWindow(20.0);
        REQUIRE(stricter.rate_warming);
        REQUIRE(!WatchAnalysis::isTraceMeasurement(stricter));
    }

    // Qualification depends on fit support, not an arbitrary rate limit.
    chrono::ChronoAnalytics fast;
    configure(fast);
    for (int i = 0; i < 32; ++i) feed(fast, i, 0.0, 900.0);
    const auto highRate = fast.resultWindow(20.0);
    REQUIRE(highRate.valid && !highRate.rate_warming);
    REQUIRE(WatchAnalysis::isTraceMeasurement(highRate));
    REQUIRE(std::abs(highRate.rate - 900.0) < 1.0e-6);
}

void verifyExactStatistics()
{
    chrono::DeviationStats stats;
    chrono::resetDeviationStats(stats, chrono::kDeviationRateBinWidth);
    const std::vector<double> values = {-3.25, -1.0, 0.25, 4.5, 4.5, 9.0};
    for (double value : values)
        chrono::addDeviationSample(stats, value);

    const double mean = std::accumulate(values.cbegin(), values.cend(), 0.0)
        / static_cast<double>(values.size());
    double variance = 0.0;
    for (double value : values)
        variance += (value - mean) * (value - mean);
    variance /= static_cast<double>(values.size());

    REQUIRE(stats.n == static_cast<long>(values.size()));
    REQUIRE(closeEnough(stats.min, -3.25));
    REQUIRE(closeEnough(stats.max, 9.0));
    REQUIRE(closeEnough(stats.mean, mean));
    REQUIRE(closeEnough(stats.sigma, std::sqrt(variance)));
    REQUIRE(closeEnough(stats.current, values.back()));
    REQUIRE(stats.has_current);
    REQUIRE(histogramCount(stats) == stats.n);
}

void verifyRandomStatisticsAndRebinning()
{
    chrono::DeviationStats stats;
    chrono::resetDeviationStats(stats, chrono::kDeviationRateBinWidth);
    std::mt19937_64 generator(0xC0FFEE);
    std::normal_distribution<double> normal(2.0, 3.5);
    std::vector<double> values;
    values.reserve(20003);
    for (int i = 0; i < 20000; ++i)
        values.push_back(normal(generator));
    values.push_back(-1000000.0);
    values.push_back(1000000.0);
    values.push_back(0.0);

    long double sum = 0.0L;
    for (double value : values)
    {
        sum += value;
        chrono::addDeviationSample(stats, value);
    }
    const long double mean = sum / static_cast<long double>(values.size());
    long double variance = 0.0L;
    for (double value : values)
    {
        const long double difference = value - mean;
        variance += difference * difference;
    }
    variance /= static_cast<long double>(values.size());

    REQUIRE(stats.n == static_cast<long>(values.size()));
    REQUIRE(closeEnough(stats.mean, static_cast<double>(mean), 1.0e-10));
    REQUIRE(closeEnough(stats.sigma,
                        std::sqrt(static_cast<double>(variance)),
                        1.0e-10));
    REQUIRE(stats.bins.size() <= chrono::kDeviationMaxHistogramBins);
    REQUIRE(histogramCount(stats) == stats.n);
}

void verifyBoundaryAndInvalidInputs()
{
    chrono::DeviationStats stats;
    chrono::resetDeviationStats(stats, 0.1);
    for (double value : {-0.2, -0.1, -0.0, 0.0, 0.1, 0.2})
        chrono::addDeviationSample(stats, value);
    const long beforeInvalid = stats.n;
    chrono::addDeviationSample(stats, std::numeric_limits<double>::quiet_NaN());
    chrono::addDeviationSample(stats, std::numeric_limits<double>::infinity());
    REQUIRE(stats.n == beforeInvalid);
    REQUIRE(histogramCount(stats) == stats.n);
}

void verifyResultAdmissionAndCurrentMarker()
{
    chrono::ChronoAnalytics analytics;
    chrono::Result result;
    result.valid = true;
    result.full_window = true;
    result.rate_warming = false;
    result.rate = 1.25;
    result.amplitude_deg = 275.0;

    analytics.recordSample(result);
    REQUIRE(analytics.deviationRate().n == 1);
    REQUIRE(analytics.deviationAmplitude().n == 1);

    // A complete reading can update the marker without changing histogram
    // counts or exact cumulative extrema between 4 Hz samples.
    result.rate = 8.5;
    result.amplitude_deg = 290.0;
    analytics.updateDeviationCurrent(result);
    REQUIRE(analytics.deviationRate().n == 1);
    REQUIRE(closeEnough(analytics.deviationRate().max, 1.25));
    REQUIRE(closeEnough(analytics.deviationRate().current, 8.5));
    REQUIRE(closeEnough(analytics.deviationAmplitude().current, 290.0));

    result.full_window = false;
    result.rate = 99.0;
    analytics.updateDeviationCurrent(result);
    analytics.recordSample(result);
    result.full_window = true;
    result.rate_warming = true;
    analytics.recordSample(result);
    result.rate_warming = false;
    result.valid = false;
    analytics.recordSample(result);
    result.valid = true;
    result.amplitude_deg = 0.0;
    analytics.recordSample(result);

    REQUIRE(analytics.deviationRate().n == 1);
    REQUIRE(analytics.deviationAmplitude().n == 1);
    REQUIRE(closeEnough(analytics.deviationRate().current, 8.5));
}

void verifyMaterialBphResetPreflight()
{
    chrono::ChronoAnalytics analytics;
    REQUIRE(!analytics.requiresResetForBph(28800));
    analytics.setBph(28800);
    REQUIRE(!analytics.requiresResetForBph(28801));
    REQUIRE(analytics.requiresResetForBph(18000));

    chrono::Result result;
    result.valid = true;
    result.full_window = true;
    result.rate = 0.5;
    result.amplitude_deg = 270.0;
    analytics.recordSample(result);
    REQUIRE(analytics.deviationRate().n == 1);

    analytics.setBph(18000);
    REQUIRE(analytics.deviationRate().n == 0);
    REQUIRE(analytics.deviationAmplitude().n == 0);
}

void verifyDisplayBarAggregation()
{
    chrono::DeviationStats stats;
    stats.bin_width = 1.0;
    stats.bin_lo = 0.0;
    stats.mean = 24.0;
    stats.sigma = 5.0; // boundary splits the source pair at indices 18/19
    stats.bins.resize(51);
    for (int i = 0; i < static_cast<int>(stats.bins.size()); ++i)
        stats.bins[static_cast<std::size_t>(i)] = i + 1;

    const std::int64_t expectedCount = std::accumulate(
        stats.bins.cbegin(), stats.bins.cend(), std::int64_t{0});
    const chrono::DeviationDisplayBars display =
        chrono::buildDeviationDisplayBars(stats, 36, 48);

    const double displayedCount = seriesCount(display.in_band)
        + seriesCount(display.out_of_band);
    REQUIRE(closeEnough(displayedCount, static_cast<double>(expectedCount)));
    REQUIRE(display.total_count == expectedCount);
    REQUIRE(display.bar_width == 2.0);

    // The final group contains one real source bin but remains on the same
    // two-bin display grid, proving that every rendered bar has one width.
    REQUIRE(!display.in_band.centers.empty());
    REQUIRE(!display.out_of_band.centers.empty());
    const auto finalCenter = std::find(
        display.in_band.centers.cbegin(),
        display.in_band.centers.cend(),
        51.0);
    const auto finalCenterOut = std::find(
        display.out_of_band.centers.cbegin(),
        display.out_of_band.centers.cend(),
        51.0);
    REQUIRE(finalCenter != display.in_band.centers.cend()
        || finalCenterOut != display.out_of_band.centers.cend());

    int maximumDisplayedCount = 0;
    for (const chrono::DeviationDisplaySeries* series : {
             &display.in_band,
             &display.out_of_band})
    {
        for (double count : series->counts)
            maximumDisplayedCount = std::max(maximumDisplayedCount,
                                             static_cast<int>(count));
    }
    REQUIRE(display.maximum_count == maximumDisplayedCount);
}

} // namespace

int main()
{
    try
    {
        verifyIntegrationRecoveryPreservesStatistics();
        verifyRateFitCountsAfterOutlierRejection();
        verifyExactStatistics();
        verifyRandomStatisticsAndRebinning();
        verifyBoundaryAndInvalidInputs();
        verifyResultAdmissionAndCurrentMarker();
        verifyMaterialBphResetPreflight();
        verifyDisplayBarAggregation();
        std::cout << "Deviation numerical tests passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Deviation numerical tests FAILED: "
                  << error.what() << '\n';
        return 1;
    }
}
