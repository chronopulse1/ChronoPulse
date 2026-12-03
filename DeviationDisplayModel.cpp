#include "DeviationDisplayModel.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace chrono {
namespace {

bool centerIsInsideSigma(const DeviationStats& stats, double center)
{
    if (!std::isfinite(stats.sigma)
        || stats.sigma <= std::numeric_limits<double>::epsilon())
    {
        return true;
    }

    return center >= stats.mean - stats.sigma
        && center <= stats.mean + stats.sigma;
}

void appendBar(DeviationDisplaySeries& series,
               double center,
               int count,
               DeviationDisplayBars& result)
{
    series.centers.push_back(center);
    series.counts.push_back(static_cast<double>(count));
    result.maximum_count = std::max(result.maximum_count, count);
    result.total_count += count;
}

} // namespace

DeviationDisplayBars buildDeviationDisplayBars(
    const DeviationStats& stats,
    int targetBarCount,
    int maximumUncombinedBarCount)
{
    DeviationDisplayBars result;
    if (stats.bins.empty()
        || !std::isfinite(stats.bin_width)
        || stats.bin_width <= 0.0)
    {
        return result;
    }

    targetBarCount = std::max(1, targetBarCount);
    maximumUncombinedBarCount = std::max(1, maximumUncombinedBarCount);

    const int sourceBinCount = static_cast<int>(stats.bins.size());
    const int sourceBinsPerMergedBar =
        sourceBinCount <= maximumUncombinedBarCount
            ? 1
            : std::max(1,
                       (sourceBinCount + targetBarCount - 1)
                           / targetBarCount);

    result.bar_width =
        stats.bin_width * static_cast<double>(sourceBinsPerMergedBar);

    for (int first = 0; first < sourceBinCount;
         first += sourceBinsPerMergedBar)
    {
        const int groupSize = std::min(sourceBinsPerMergedBar,
                                       sourceBinCount - first);
        int groupCount = 0;

        for (int offset = 0; offset < groupSize; ++offset)
        {
            const int sourceIndex = first + offset;
            groupCount += stats.bins[static_cast<std::size_t>(sourceIndex)];
        }

        // Center the final partial group's nominal-width bar on the same grid
        // as every other bar. Its unused right-hand span represents empty
        // source bins and does not change the preserved sample count.
        const double center = stats.bin_lo
            + (static_cast<double>(first)
               + 0.5 * static_cast<double>(sourceBinsPerMergedBar))
                  * stats.bin_width;
        appendBar(centerIsInsideSigma(stats, center)
                      ? result.in_band
                      : result.out_of_band,
                  center,
                  groupCount,
                  result);
    }

    return result;
}

} // namespace chrono
