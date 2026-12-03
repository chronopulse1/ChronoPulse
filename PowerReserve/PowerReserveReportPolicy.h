#ifndef POWERRESERVEREPORTPOLICY_H
#define POWERRESERVEREPORTPOLICY_H

#include "PowerReserveModel.h"

#include <algorithm>
#include <limits>

namespace PowerReserve::ReportPolicy
{
// A partial observation must never be presented as a measured stopping time.
// Check the persisted confirmation extent as well as the state, so a damaged
// or externally edited Completed row cannot certify an unconfirmed stop.
inline bool confirmedStop(State state, std::int64_t lastBeat, std::int64_t observed)
{
    return state == State::Completed && lastBeat >= 0 && observed >= lastBeat
        && observed - lastBeat >= confirmationMilliseconds;
}

inline std::int64_t measurementSpan(State state, std::int64_t lastBeat,
                                    std::int64_t observed, std::int64_t elapsed)
{
    return confirmedStop(state, lastBeat, observed)
        ? lastBeat : std::max<std::int64_t>(0, elapsed);
}

inline double coveragePercent(std::int64_t covered, std::int64_t span)
{
    return span > 0
        ? 100.0 * std::clamp(static_cast<double>(covered) / span, 0.0, 1.0)
        : 0.0;
}

// Accepted-coverage gaps and missing-display gaps are different timelines.
// A provisional rate/amplitude can be drawn through a coverage gap, but there
// is never an accumulated-error value for that estimate. Both UI and PDF use
// this policy so reopening or exporting cannot change the interpretation.
template <typename NextGap>
std::vector<Point> withGapBreaks(const std::vector<Point>& points, NextGap nextGap)
{
    Gap gap;
    bool haveGap = nextGap(&gap);
    std::int64_t coverageEnd = -1, displayEnd = -1;
    std::vector<Point> result;
    result.reserve(points.size() * 2);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const Point* previous = nullptr;
    for (const auto& source : points)
    {
        auto point = source;
        // Gaps arrive in start-time order. Two sweep endpoints suffice even
        // when a long coverage gap overlaps several shorter display gaps.
        // Reports never load an unbounded history of gaps into memory.
        while (haveGap && gap.first < point.milliseconds)
        {
            auto& end = gap.displayOnly ? displayEnd : coverageEnd;
            end = std::max(end, gap.last);
            haveGap = nextGap(&gap);
        }
        if (previous)
        {
            const bool coverageGap = coverageEnd > previous->milliseconds;
            const bool displayGap = displayEnd > previous->milliseconds;
            if (displayGap || (coverageGap && !previous->provisional && !point.provisional))
                result.push_back({previous->milliseconds + (point.milliseconds - previous->milliseconds) / 2,
                                  nan, nan, nan});
            else if (coverageGap)
            {
                // Reuse the actual previous timestamp/value solely to insert
                // an accumulated-error break. Do not invent an intermediate
                // rate reading or bridge a genuine display gap.
                auto separator = *previous;
                separator.accumulatedSeconds = nan;
                result.push_back(separator);
            }
        }
        if (point.provisional) point.accumulatedSeconds = nan;
        result.push_back(point);
        previous = &source;
    }
    return result;
}
} // namespace PowerReserve::ReportPolicy
#endif
