#ifndef CHRONOPULSE_TRACE_SEGMENTS_H
#define CHRONOPULSE_TRACE_SEGMENTS_H

#include "TraceDecimator.h"
#include <algorithm>
#include <vector>

namespace WatchAnalysis::TraceHistory
{
inline constexpr long long gapMilliseconds = 2000;

// Retain both sides of every status change and real gap in addition to the
// screen-sized extrema. Otherwise a short warm-up could vanish at overview
// scale, or a solid line could cross an omitted provisional interval. Memory
// is proportional to actual segment boundaries, never every source beat.
template<class Sample, class Time>
std::vector<Sample> segmentEdges(const std::vector<Sample>& samples, Time time,
    long long maximumGap = gapMilliseconds)
{
    std::vector<Sample> edges;
    for (std::size_t i = 1; i < samples.size(); ++i)
        if (samples[i].provisional != samples[i - 1].provisional
            || time(samples[i]) - time(samples[i - 1]) > maximumGap)
        {
            edges.push_back(samples[i - 1]);
            edges.push_back(samples[i]);
        }
    return edges;
}

template<class Sample, class Time>
void appendEdges(std::vector<Sample>& samples, const std::vector<Sample>& edges, Time time)
{
    samples.insert(samples.end(), edges.begin(), edges.end());
    std::stable_sort(samples.begin(), samples.end(), [&](const Sample& a, const Sample& b) {
        return time(a) < time(b);
    });
    samples.erase(std::unique(samples.begin(), samples.end(), [&](const Sample& a, const Sample& b) {
        return time(a) == time(b);
    }), samples.end());
}

template<std::size_t Metrics, class Sample, class Next, class Time, class Value>
std::vector<Sample> collectSegmentedSamples(long long first, long long last,
    std::size_t budget, Next next, Time time, Value value,
    long long maximumGap = gapMilliseconds)
{
    std::vector<Sample> edges;
    Sample previous{};
    bool havePrevious = false;
    const auto read = [&](Sample* sample) {
        if (!next(sample)) return false;
        if (havePrevious && (sample->provisional != previous.provisional
            || time(*sample) - time(previous) > maximumGap))
        {
            edges.push_back(previous);
            edges.push_back(*sample);
        }
        previous = *sample;
        havePrevious = true;
        return true;
    };
    auto result = TraceDecimation::collectExtremaPreservingSamples<Metrics, Sample>(
        first, last, budget, read, time, value);
    appendEdges(result, edges, time);
    return result;
}
} // namespace WatchAnalysis::TraceHistory
#endif
