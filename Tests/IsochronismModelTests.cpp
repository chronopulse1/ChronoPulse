#include "Isochronism/IsochronismModel.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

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

Isochronism::Measurement reading(const char* position,
                                 Isochronism::Phase phase,
                                 double rate,
                                 double beatError,
                                 double amplitude)
{
    Isochronism::Measurement value;
    value.position = position;
    value.phase = phase;
    value.rateSecondsPerDay = rate;
    value.beatErrorMilliseconds = beatError;
    value.amplitudeDegrees = amplitude;
    value.durationMilliseconds = 600000;
    value.sampleCount = 30;
    return value;
}

std::vector<Isochronism::Measurement> witschiExample()
{
    using Isochronism::Phase;
    return {
        reading("DU", Phase::FullyWound, 9.1, 0.0, 298.0),
        reading("DD", Phase::FullyWound, 10.0, 0.0, 294.0),
        reading("CL", Phase::FullyWound, 8.3, 0.1, 287.0),
        reading("CD", Phase::FullyWound, 3.2, 0.1, 283.0),
        reading("CR", Phase::FullyWound, 7.2, 0.1, 287.0),
        reading("CU", Phase::FullyWound, 11.2, 0.1, 278.0),
        reading("DU", Phase::AfterElapsedTime, 8.6, 0.0, 298.0),
        reading("DD", Phase::AfterElapsedTime, 11.7, 0.0, 286.0),
        reading("CL", Phase::AfterElapsedTime, 11.2, 0.1, 264.0),
        reading("CD", Phase::AfterElapsedTime, 2.6, 0.1, 268.0),
        reading("CR", Phase::AfterElapsedTime, 6.7, 0.1, 275.0),
        reading("CU", Phase::AfterElapsedTime, 11.1, 0.1, 279.0)
    };
}

void verifyWitschiCharacteristicValues()
{
    const Isochronism::Analysis analysis =
        Isochronism::analyze(witschiExample());
    require(analysis.complete, "six paired positions should complete ISO analysis");
    require(analysis.zeroHourCount == 6 && analysis.elapsedCount == 6,
            "endpoint counts should include every required position");

    // Page 28: ISO = rate(0h) - rate(24h). The largest magnitude keeps its
    // sign, so the 6H/CL value is -2.9 s/d rather than +2.9 s/d.
    requireNear(analysis.positions.at(2).isochronismSecondsPerDay,
                -2.9, 1.0e-12, "CL ISO sign convention");
    requireNear(analysis.imSecondsPerDay, -2.9, 1.0e-12,
                "NIHS Im should preserve the signed extreme");
    requireNear(analysis.imStarSecondsPerDay, -2.9, 1.0e-12,
                "Im* should include all six positions");
    requireNear(analysis.ieSecondsPerDay, 0.4833333333333334, 1.0e-12,
                "Ie should be the absolute mean-rate difference");
    requireNear(analysis.dxRateSecondsPerDay, -0.4833333333333334, 1.0e-12,
                "DX rate should retain direction");
    requireNear(analysis.dxBeatErrorMilliseconds, 0.0, 1.0e-12,
                "DX beat error");
    requireNear(analysis.dxAmplitudeDegrees, 9.5, 1.0e-12,
                "DX amplitude should be 0h mean minus Nh mean");
    requireNear(analysis.pmaxSecondsPerDay, 8.0, 1.0e-12,
                "Pmax should equal the full-wind positional range");
}

void verifyPartialAndReplacementBehavior()
{
    std::vector<Isochronism::Measurement> values;
    values.push_back(reading("du", Isochronism::Phase::FullyWound,
                             1.0, 0.1, 280.0));
    values.push_back(reading(" DU ", Isochronism::Phase::FullyWound,
                             2.0, 0.1, 279.0));
    const Isochronism::Analysis partial = Isochronism::analyze(values);
    require(!partial.complete && partial.zeroHourCount == 1,
            "a partial test should report progress without characteristic values");
    requireNear(partial.positions.front().fullyWound.rateSecondsPerDay,
                2.0, 1.0e-12, "a repeated position should replace its earlier result");
}

void verifyNihsImExcludesTwelveH()
{
    std::vector<Isochronism::Measurement> values = witschiExample();
    // CR is physical 12H. Give it a deliberately dominant 20 s/d difference
    // so this test distinguishes NIHS Im from all-position Im*.
    for (Isochronism::Measurement& value : values)
    {
        if (value.position == "CR"
            && value.phase == Isochronism::Phase::AfterElapsedTime)
        {
            value.rateSecondsPerDay = -12.8;
        }
    }
    const Isochronism::Analysis analysis = Isochronism::analyze(values);
    require(analysis.complete, "modified six-position example remains complete");
    requireNear(analysis.imSecondsPerDay, -2.9, 1.0e-12,
                "NIHS Im must exclude the 12H/CR outlier");
    requireNear(analysis.imStarSecondsPerDay, 20.0, 1.0e-12,
                "Im* must include the 12H/CR outlier");
}

void verifyNihsImIncludesCrownUp()
{
    std::vector<Isochronism::Measurement> values = witschiExample();
    // CU is 3H and must participate in both Im and Im*. A dominant CU
    // difference catches the former implementation that excluded crown up.
    values.back().rateSecondsPerDay = -8.8;
    const Isochronism::Analysis analysis = Isochronism::analyze(values);
    require(analysis.complete, "crown-up outlier example remains complete");
    requireNear(analysis.imSecondsPerDay, 20.0, 1.0e-12,
                "NIHS Im must include the 3H/CU outlier");
    requireNear(analysis.imStarSecondsPerDay, 20.0, 1.0e-12,
                "Im* must include the 3H/CU outlier");
}

void verifyValidation()
{
    Isochronism::Measurement value = reading(
        "DU", Isochronism::Phase::FullyWound, 0.0, 0.0, 280.0);
    require(Isochronism::isValidMeasurement(value), "valid ISO measurement");
    value.position = "CD+";
    require(!Isochronism::isValidMeasurement(value),
            "ISO comparison is fixed to the six cardinal positions");
    value = reading("DU", Isochronism::Phase::FullyWound, 0.0, 0.0, 280.0);
    value.sampleCount = 0;
    require(!Isochronism::isValidMeasurement(value),
            "empty captures cannot become ISO results");
    require(!Isochronism::isNihsImPosition("CR"),
            "NIHS Im excludes 12H/CR");
    require(!Isochronism::isNihsImPosition(" cr "),
            "12H exclusion normalizes case and whitespace");
    for (const char* position : {"DU", "DD", "CL", "CD", "CU"})
        require(Isochronism::isNihsImPosition(position),
                "NIHS Im includes every other required position");
    require(!Isochronism::isNihsImPosition("CD+"),
            "NIHS Im excludes positions outside the six-position test");
}

void verifyContinuousCaptureTimelinePolicy()
{
    constexpr long long target = 60000;
    const Isochronism::CaptureTimelineAssessment accepted =
        Isochronism::assessCaptureTimeline(5000, 60000, 5000, 12, target);
    require(accepted.valid && accepted.accepted,
            "a timely, fresh, continuous capture should be promoted");

    const Isochronism::CaptureTimelineAssessment lateInitial =
        Isochronism::assessCaptureTimeline(31000, 60000, 5000, 12, target);
    require(!lateInitial.initialEndpointTimely && !lateInitial.accepted,
            "a late detector lock must not masquerade as fully-wound 0h");

    const Isochronism::CaptureTimelineAssessment staleFinal =
        Isochronism::assessCaptureTimeline(5000, 54000, 5000, 12, target);
    require(!staleFinal.finalEndpointFresh && !staleFinal.accepted,
            "Nh must be represented within five seconds of the target");

    const Isochronism::CaptureTimelineAssessment discontinuous =
        Isochronism::assessCaptureTimeline(5000, 60000, 11000, 12, target);
    require(discontinuous.continuityAcceptable && discontinuous.accepted
            && discontinuous.hasSampleGaps,
            "a missing interval is diagnostic, not loss of the 0h reference");
    constexpr long long day = 24LL * 60 * 60 * 1000;
    const auto overnight = Isochronism::assessCaptureTimeline(20000, day, 22000, 80000, day);
    require(overnight.accepted && overnight.hasSampleGaps,
            "a 22-second accepted-result gap must not negate a 24-hour endpoint comparison");
    const auto missingNh = Isochronism::assessCaptureTimeline(20000, day - 22000, 22000, 80000, day);
    require(!missingNh.accepted && !missingNh.finalEndpointFresh,
            "gap tolerance must never manufacture the final endpoint");

    const Isochronism::CaptureTimelineAssessment tooFew =
        Isochronism::assessCaptureTimeline(5000, 60000, 5000, 4, target);
    require(!tooFew.continuityAcceptable && !tooFew.accepted,
            "a capture needs at least five accepted integration results");
}
}

int main()
{
    try
    {
        verifyWitschiCharacteristicValues();
        verifyPartialAndReplacementBehavior();
        verifyNihsImExcludesTwelveH();
        verifyNihsImIncludesCrownUp();
        verifyValidation();
        verifyContinuousCaptureTimelinePolicy();
        std::cout << "IsochronismModelTests: PASS\n";
        return EXIT_SUCCESS;
    }
    catch (const std::exception& error)
    {
        std::cerr << "IsochronismModelTests: FAIL: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
