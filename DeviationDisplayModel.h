#pragma once

#include "ChronoAnalytics.h"

#include <cstdint>
#include <vector>

namespace chrono {

// Qt-independent bar data for one Deviation histogram. Every displayed group
// uses one nominal width, including the final partial group; the two series
// differ only by mean +/- sigma coloring.
struct DeviationDisplaySeries
{
    std::vector<double> centers;
    std::vector<double> counts;
};

struct DeviationDisplayBars
{
    double bar_width = 0.0;
    DeviationDisplaySeries in_band;
    DeviationDisplaySeries out_of_band;
    int maximum_count = 0;
    std::int64_t total_count = 0;
};

DeviationDisplayBars buildDeviationDisplayBars(
    const DeviationStats& stats,
    int targetBarCount = 36,
    int maximumUncombinedBarCount = 48);

} // namespace chrono
