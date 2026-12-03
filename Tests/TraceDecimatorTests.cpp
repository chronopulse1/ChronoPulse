#include "WatchAnalysis/TraceDecimator.h"
#include "WatchAnalysis/TraceSmoother.h"
#include "WatchAnalysis/MeasurementAdmission.h"
#include <limits>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
struct Sample
{
    long long elapsed = 0;
    std::array<double, 3> values{};
};

void require(bool condition, const std::string& message)
{
    if (!condition)
        throw std::runtime_error(message);
}

bool containsElapsed(const std::vector<Sample>& samples, long long elapsed)
{
    return std::any_of(samples.cbegin(), samples.cend(),
                       [elapsed](const Sample& sample)
                       {
                           return sample.elapsed == elapsed;
                       });
}

void decimate(std::vector<Sample>* samples, std::size_t maximumPoints)
{
    WatchAnalysis::TraceDecimation::decimateSamples<3>(
        samples,
        maximumPoints,
        [](const Sample& sample) { return sample.elapsed; },
        [](const Sample& sample, std::size_t metric)
        {
            return sample.values[metric];
        });
}

std::vector<Sample> sourceSamples(int count)
{
    std::vector<Sample> samples;
    samples.reserve(static_cast<std::size_t>(count));
    for (int index = 0; index < count; ++index)
    {
        Sample sample;
        sample.elapsed = index * 100LL;
        sample.values = {std::sin(index * 0.1),
                         0.1 + 0.001 * (index % 5),
                         270.0 + std::cos(index * 0.05)};
        samples.push_back(sample);
    }
    return samples;
}

void verifyUnboundedInputIsUnchanged()
{
    std::vector<Sample> samples = sourceSamples(20);
    const std::vector<Sample> original = samples;
    decimate(&samples, 20);
    require(samples.size() == original.size(),
            "a trace at the limit must not be reduced");
    for (std::size_t index = 0; index < samples.size(); ++index)
        require(samples[index].elapsed == original[index].elapsed,
                "source order must remain unchanged");
}

void verifyEndpointsAndEveryMetricExtremumSurvive()
{
    std::vector<Sample> samples = sourceSamples(100);
    samples[37].values[0] = 100.0;
    samples[62].values[2] = 400.0;
    samples[75].values[1] = 3.0;
    decimate(&samples, 24);

    require(samples.size() <= 24, "the requested display bound is strict");
    require(samples.front().elapsed == 0,
            "the first physical sample must survive");
    require(samples.back().elapsed == 9900,
            "the last physical sample must survive");
    require(containsElapsed(samples, 3700), "rate spike must survive");
    require(containsElapsed(samples, 6200), "amplitude spike must survive");
    require(containsElapsed(samples, 7500), "beat-error spike must survive");
}

void verifyElapsedTimeRatherThanDensityDefinesBuckets()
{
    std::vector<Sample> samples;
    for (int index = 0; index < 90; ++index)
        samples.push_back(Sample{index, {0.0, 0.0, 270.0}});
    for (int index = 0; index < 10; ++index)
        samples.push_back(Sample{9000 + index * 1000LL,
                                 {static_cast<double>(index), 0.1, 270.0}});
    samples[95].values[0] = 80.0;

    decimate(&samples, 24);
    require(containsElapsed(samples, 14000),
            "a sparse late-time excursion must not be erased by dense early data");
}

void verifyRepeatedCompactionRetainsReality()
{
    std::vector<Sample> samples = sourceSamples(10000);
    samples[1200].values[0] = -75.0;
    samples[8100].values[0] = 95.0;
    decimate(&samples, 1000);
    decimate(&samples, 120);
    require(containsElapsed(samples, 120000),
            "repeated compaction must retain the negative excursion");
    require(containsElapsed(samples, 810000),
            "repeated compaction must retain the positive excursion");
}

void verifyAlignedVectorsUseOneIndexSet()
{
    std::vector<double> time;
    std::vector<double> rate;
    std::vector<double> amplitude;
    for (int index = 0; index < 100; ++index)
    {
        time.push_back(index);
        rate.push_back(index == 25 ? 50.0 : 0.0);
        amplitude.push_back(index == 70 ? 350.0 : 270.0);
    }
    WatchAnalysis::TraceDecimation::decimateAligned(
        &time, 16, &rate, &amplitude);
    require(time.size() == rate.size() && time.size() == amplitude.size(),
            "aligned metrics must retain equal lengths");
    require(std::find(time.cbegin(), time.cend(), 25.0) != time.cend(),
            "rate extremum timestamp must remain aligned");
    require(std::find(time.cbegin(), time.cend(), 70.0) != time.cend(),
            "amplitude extremum timestamp must remain aligned");
}

void verifyStreamingSelection()
{
    const std::vector<Sample> source = sourceSamples(200);
    std::size_t nextIndex = 0;
    std::vector<Sample> selected =
        WatchAnalysis::TraceDecimation::collectExtremaPreservingSamples<3,
            Sample>(
                static_cast<long double>(source.front().elapsed),
                static_cast<long double>(source.back().elapsed),
                32,
                [&source, &nextIndex](Sample* sample)
                {
                    if (nextIndex >= source.size())
                        return false;
                    *sample = source[nextIndex++];
                    return true;
                },
                [](const Sample& sample) { return sample.elapsed; },
                [](const Sample& sample, std::size_t metric)
                {
                    return sample.values[metric];
                });
    require(selected.size() <= 32, "streaming selection must stay bounded");
    require(selected.front().elapsed == source.front().elapsed,
            "streaming selector retains first sample");
    require(selected.back().elapsed == source.back().elapsed,
            "streaming selector retains last sample");
}

void verifyCenteredPhysicalTimeSmoothing()
{
    using WatchAnalysis::TraceReduction::CenteredTraceSmoother;
    using WatchAnalysis::TraceReduction::TimedTracePoint;

    CenteredTraceSmoother smoother(2000);
    std::vector<TimedTracePoint> output;
    const auto append = [&output](std::vector<TimedTracePoint> points)
    {
        output.insert(output.end(), points.begin(), points.end());
    };
    append(smoother.add(TimedTracePoint{0, 0, {0.0, 0.0, 0.0}}));
    append(smoother.add(TimedTracePoint{1000, 1000, {10.0, 10.0, 10.0}}));
    append(smoother.add(TimedTracePoint{3000, 3000, {30.0, 30.0, 30.0}}));
    append(smoother.finish());

    require(output.size() == 3, "smoothing must retain source timestamps");
    require(std::fabs(output[0].values[0] - 5.0) < 1.0e-12,
            "the first edge uses available samples inside one second");
    require(std::fabs(output[1].values[0] - 5.0) < 1.0e-12,
            "irregular sampling is governed by physical time, not row count");
    require(std::fabs(output[2].values[0] - 30.0) < 1.0e-12,
            "the final edge remains physically local");
}
void verifyMeasurementAdmission()
{
    chrono::Result complete;
    complete.valid = complete.full_window = true;
    complete.rate = 10;
    complete.amplitude_deg = 270;
    complete.beat_err_ms = .2;
    require(WatchAnalysis::isCompleteMeasurement(complete), "complete result rejected");
    auto provisional = complete;
    provisional.full_window = false;
    require(WatchAnalysis::isTraceMeasurement(provisional)
        && !WatchAnalysis::isCompleteMeasurement(provisional), "warm-up admission is not display-only");
    for (bool full : {false, true})
    {
        auto early = complete;
        early.full_window = full;
        early.rate_warming = true;
        require(!WatchAnalysis::isTraceMeasurement(early), "cold rate fit was plotted");
    }
    auto invalid = provisional;
    invalid.valid = false;
    require(!WatchAnalysis::isTraceMeasurement(invalid), "invalid engine result plotted");
    invalid = provisional;
    invalid.amplitude_deg = 0;
    require(!WatchAnalysis::isTraceMeasurement(invalid), "missing amplitude plotted");
    invalid = provisional;
    invalid.rate = std::numeric_limits<double>::quiet_NaN();
    require(!WatchAnalysis::isTraceMeasurement(invalid), "nonfinite rate plotted");
    // Quality warnings do not alter the amount of available source history.
    complete.rate_sigma = complete.amplitude_sigma = 100;
    complete.noise_in_window = 3;
    require(WatchAnalysis::isCompleteMeasurement(complete), "badge warnings changed admission");

    using namespace WatchAnalysis::TraceReduction;
    CenteredTraceSmoother smoother(2000);
    const auto first = smoother.add({0, 0, {1000, 350, 1.5}, true});
    require(first.empty(), "smoother unexpectedly emitted before future context");
    const auto boundary = smoother.add({125, 125, {10, 270, .2}, false});
    require(boundary.size() == 1 && boundary[0].provisional && boundary[0].values[0] == 1000,
        "smoothing mixed statuses at transition");
    const auto end = smoother.finish();
    require(end.size() == 1 && !end[0].provisional && end[0].values[0] == 10,
        "accepted sample inherited provisional smoothing context");
}

}

int main()
{
    try
    {
        verifyMeasurementAdmission();
        verifyUnboundedInputIsUnchanged();
        verifyEndpointsAndEveryMetricExtremumSurvive();
        verifyElapsedTimeRatherThanDensityDefinesBuckets();
        verifyRepeatedCompactionRetainsReality();
        verifyAlignedVectorsUseOneIndexSet();
        verifyStreamingSelection();
        verifyCenteredPhysicalTimeSmoothing();
        std::cout << "TraceDecimatorTests: PASS\n";
        return EXIT_SUCCESS;
    }
    catch (const std::exception& error)
    {
        std::cerr << "TraceDecimatorTests: FAIL: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
