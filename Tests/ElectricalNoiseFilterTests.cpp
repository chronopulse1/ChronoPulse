#include "ElectricalNoiseFilter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <vector>

namespace
{
constexpr double Pi = 3.141592653589793238462643383279502884;

double measuredAmplitude(const std::vector<float>& samples,
                         double sampleRateHz,
                         double frequencyHz,
                         std::size_t firstSample)
{
    double inPhase = 0.0;
    double quadrature = 0.0;
    const std::size_t count = samples.size() - firstSample;
    for (std::size_t i = firstSample; i < samples.size(); ++i)
    {
        const double phase = 2.0 * Pi * frequencyHz
            * static_cast<double>(i) / sampleRateHz;
        inPhase += static_cast<double>(samples[i]) * std::cos(phase);
        quadrature += static_cast<double>(samples[i]) * std::sin(phase);
    }
    return 2.0 * std::hypot(inPhase, quadrature)
        / static_cast<double>(count);
}

bool approximatelyEqual(float left, float right)
{
    return left == right;
}

void require(bool condition, const char* message)
{
    if (!condition)
    {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}
} // namespace

int main()
{
    constexpr double sampleRateHz = 48000.0;
    constexpr double durationSeconds = 4.0;
    constexpr double retainedToneHz = 997.0;
    constexpr double retainedToneAmplitude = 0.05;
    constexpr std::array<double, 6> interferenceHz =
    {
        60.08, 120.04, 420.30, 1139.70, 3999.80, 6000.20
    };

    const std::size_t sampleCount = static_cast<std::size_t>(
        sampleRateHz * durationSeconds);
    std::vector<float> input(sampleCount, 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i)
    {
        const double timeSeconds = static_cast<double>(i) / sampleRateHz;
        double value = retainedToneAmplitude
            * std::sin(2.0 * Pi * retainedToneHz * timeSeconds);
        for (double frequencyHz : interferenceHz)
        {
            value += 0.025
                * std::sin(2.0 * Pi * frequencyHz * timeSeconds);
        }
        input[i] = static_cast<float>(value);
    }

    ElectricalNoiseFilter filter;
    require(!filter.isEnabled(), "filter must start disabled");

    std::vector<float> disabledOutput = input;
    filter.processInPlace(
        disabledOutput.data(), disabledOutput.size(), sampleRateHz);
    require(std::equal(input.begin(), input.end(), disabledOutput.begin(),
                       approximatelyEqual),
            "disabled filter must leave every sample unchanged");

    filter.setEnabled(true);
    require(filter.isEnabled(), "setEnabled(true) must enable the filter");

    std::vector<float> filtered = input;
    // Exercise streaming state with deliberately irregular block sizes.
    std::size_t offset = 0;
    constexpr std::array<std::size_t, 5> blockSizes =
    {
        127, 511, 1024, 333, 2048
    };
    std::size_t blockIndex = 0;
    while (offset < filtered.size())
    {
        const std::size_t count = std::min(
            blockSizes[blockIndex % blockSizes.size()],
            filtered.size() - offset);
        filter.processInPlace(filtered.data() + offset, count, sampleRateHz);
        offset += count;
        ++blockIndex;
    }

    const std::size_t analysisStart = static_cast<std::size_t>(
        sampleRateHz * 3.0);
    for (double frequencyHz : interferenceHz)
    {
        const double residual = measuredAmplitude(
            filtered, sampleRateHz, frequencyHz, analysisStart);
        std::cout << frequencyHz << " Hz residual amplitude: "
                  << residual << '\n';
        require(residual < 0.0025,
                "persistent interference tone was not sufficiently reduced");
    }

    const double retained = measuredAmplitude(
        filtered, sampleRateHz, retainedToneHz, analysisStart);
    require(std::fabs(retained - retainedToneAmplitude) < 0.001,
            "non-target tone changed excessively");

    // ChronoPulse supports rates from 44.1 through 384 kHz.  Verify that the
    // adaptation time is sample-rate independent at representative rates.
    constexpr std::array<double, 4> additionalSampleRates =
    {
        44100.0, 96000.0, 192000.0, 384000.0
    };
    for (double rateHz : additionalSampleRates)
    {
        const std::size_t rateSampleCount =
            static_cast<std::size_t>(rateHz);
        std::vector<float> rateInput(rateSampleCount, 0.0f);
        for (std::size_t i = 0; i < rateInput.size(); ++i)
        {
            const double timeSeconds = static_cast<double>(i) / rateHz;
            rateInput[i] = static_cast<float>(
                0.025 * std::sin(2.0 * Pi * 60.04 * timeSeconds)
                + 0.025 * std::sin(2.0 * Pi * 6000.10 * timeSeconds)
                + retainedToneAmplitude
                    * std::sin(2.0 * Pi * retainedToneHz * timeSeconds));
        }

        filter.reset();
        filter.processInPlace(rateInput.data(), rateInput.size(), rateHz);
        const std::size_t rateAnalysisStart = rateInput.size() / 2;
        require(measuredAmplitude(
                    rateInput, rateHz, 60.04, rateAnalysisStart) < 0.0025,
                "60 Hz rejection changed excessively with sample rate");
        require(measuredAmplitude(
                    rateInput, rateHz, 6000.10, rateAnalysisStart) < 0.0025,
                "6 kHz rejection changed excessively with sample rate");
        require(std::fabs(measuredAmplitude(
                    rateInput, rateHz, retainedToneHz, rateAnalysisStart)
                - retainedToneAmplitude) < 0.001,
                "non-target response changed excessively with sample rate");
    }

    filter.setEnabled(false);
    require(!filter.isEnabled(), "setEnabled(false) must disable the filter");
    std::vector<float> afterDisable = input;
    filter.processInPlace(
        afterDisable.data(), afterDisable.size(), sampleRateHz);
    require(std::equal(input.begin(), input.end(), afterDisable.begin(),
                       approximatelyEqual),
            "disabling must restore exact pass-through behavior");

    std::cout << "Electrical noise filter tests passed\n";
    return EXIT_SUCCESS;
}
