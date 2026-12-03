#include "Isochronism/IsochronismCurveAggregator.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

namespace
{
void require(bool condition, const std::string& message)
{
    if (!condition)
        throw std::runtime_error(message);
}

void requireNear(double actual, double expected, double tolerance,
                 const std::string& message)
{
    if (std::fabs(actual - expected) > tolerance)
        throw std::runtime_error(message);
}

Isochronism::CurveInputSample sample(long long elapsed,
                                     double rate,
                                     double beatError = 0.2,
                                     double amplitude = 270.0)
{
    Isochronism::CurveInputSample value;
    value.elapsedMilliseconds = elapsed;
    value.recordedAtUtcMilliseconds = 1000000 + elapsed;
    value.rateSecondsPerDay = rate;
    value.beatErrorMilliseconds = beatError;
    value.amplitudeDegrees = amplitude;
    return value;
}

void verifyLoneRateOutlierIsRejected()
{
    Isochronism::CurveSampleAggregator aggregator;
    for (int index = 0; index < 9; ++index)
    {
        require(!aggregator.add(sample(index * 1000,
                                       25.0 + 0.1 * (index % 3))),
                "a bucket must not emit before its time boundary");
    }
    require(!aggregator.add(sample(9000, 49.0)),
            "the final input still belongs to the first bucket");

    const auto completed = aggregator.add(sample(10000, 26.0));
    require(completed.has_value(), "crossing ten seconds must emit bucket zero");
    require(completed->inputSampleCount == 10,
            "all complete readings must be considered");
    require(completed->usedRateSampleCount == 9,
            "the isolated doubled-rate value must be rejected");
    requireNear(completed->rateSecondsPerDay, 25.1, 1.0e-12,
                "retained readings should be averaged");
}

void verifyAbsoluteRateIsNotCensored()
{
    Isochronism::CurveSampleAggregator aggregator;
    for (int index = 0; index < 6; ++index)
        aggregator.add(sample(index * 1000, 49.5 + 0.1 * (index % 2)));

    const auto completed = aggregator.finish();
    require(completed.has_value(), "a sufficiently populated final bucket emits");
    require(completed->usedRateSampleCount == 6,
            "a consistently fast watch is valid diagnostic data");
    requireNear(completed->rateSecondsPerDay, 49.55, 1.0e-12,
                "high absolute rate must be retained");
}

void verifyMinimumCountAndPhysicalValidation()
{
    Isochronism::CurveSampleAggregator aggregator;
    aggregator.add(sample(0, 1.0));
    aggregator.add(sample(1000, 1.1));
    aggregator.add(sample(2000, 1.2));
    aggregator.add(sample(3000, 1.3));
    require(!aggregator.finish(),
            "fewer than five complete results must not form a curve point");

    Isochronism::CurveInputSample invalid = sample(0, 1.0);
    invalid.amplitudeDegrees = 0.0;
    require(!aggregator.add(invalid), "zero amplitude is not a physical point");
    invalid = sample(0, 1.0);
    invalid.beatErrorMilliseconds = -0.1;
    require(!aggregator.add(invalid), "negative beat error is invalid");
}

void verifyMetricsAreGatedIndependently()
{
    Isochronism::CurveSampleAggregator aggregator;
    for (int index = 0; index < 8; ++index)
    {
        const double beatError = index == 7 ? 1.8 : 0.2;
        const double amplitude = index == 6 ? 320.0 : 270.0;
        aggregator.add(sample(index * 1000, 12.0, beatError, amplitude));
    }
    const auto completed = aggregator.finish();
    require(completed.has_value(), "independent metric gates should retain bucket");
    require(completed->usedRateSampleCount == 8,
            "valid rate readings need not be discarded with another metric");
    require(completed->usedBeatErrorSampleCount == 7,
            "beat-error outlier should be removed only from beat-error mean");
    require(completed->usedAmplitudeSampleCount == 7,
            "amplitude outlier should be removed only from amplitude mean");
}
}

int main()
{
    try
    {
        verifyLoneRateOutlierIsRejected();
        verifyAbsoluteRateIsNotCensored();
        verifyMinimumCountAndPhysicalValidation();
        verifyMetricsAreGatedIndependently();
        std::cout << "IsochronismCurveAggregatorTests: PASS\n";
        return EXIT_SUCCESS;
    }
    catch (const std::exception& error)
    {
        std::cerr << "IsochronismCurveAggregatorTests: FAIL: "
                  << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
