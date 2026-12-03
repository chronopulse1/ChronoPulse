#include "SignalScopes/SignalScopeAutoScale.h"

#include <cmath>
#include <cstdlib>
#include <iostream>

namespace {

bool nearlyEqual(double a, double b, double tolerance = 1.0e-12)
{
    return std::abs(a - b) <= tolerance;
}

void require(bool condition, const char *message)
{
    if (!condition) {
        std::cerr << "SignalScopeAutoScaleTests: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

} // namespace

int main()
{
    using signalscope::nextAutoAmplitudeFullScale;

    constexpr double headroom = 1.12;
    constexpr double minimum = 0.005;
    constexpr double release = 0.10;
    constexpr double hysteresis = 0.05;

    // A new/larger packet expands immediately and leaves the requested 12%
    // headroom above the observed peak.
    require(nearlyEqual(nextAutoAmplitudeFullScale(
                            0.20, 0.10, headroom, minimum, release, hysteresis),
                        0.224),
            "larger signal did not expand immediately with 12% headroom");

    // v12.9 intentionally has no old 0.50 ceiling. A strong normalized input
    // must therefore be able to produce a full scale larger than 0.5.
    require(nearlyEqual(nextAutoAmplitudeFullScale(
                            0.90, 0.40, headroom, minimum, release, hysteresis),
                        1.008),
            "automatic scale is still capped near the legacy 0.50 limit");

    // Small downward movement inside the hysteresis band should not make the
    // displayed amplitude breathe from packet to packet.
    require(nearlyEqual(nextAutoAmplitudeFullScale(
                            0.17, 0.20, headroom, minimum, release, hysteresis),
                        0.20),
            "hysteresis did not hold a small downward scale change");

    // A meaningful decrease contracts gradually rather than snapping.
    require(nearlyEqual(nextAutoAmplitudeFullScale(
                            0.10, 0.20, headroom, minimum, release, hysteresis),
                        0.1912),
            "release smoothing produced the wrong downward scale");

    // Silence/noise-floor conditions retain a small usable display range.
    require(nearlyEqual(nextAutoAmplitudeFullScale(
                            0.0, 0.0, headroom, minimum, release, hysteresis),
                        minimum),
            "minimum full scale was not enforced");

    std::cout << "SignalScopeAutoScaleTests passed\n";
    return EXIT_SUCCESS;
}
