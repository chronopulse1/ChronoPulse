#ifndef CHRONOPULSE_TRACE_PYRAMID_H
#define CHRONOPULSE_TRACE_PYRAMID_H

#include "TraceSmoother.h"
#include "TraceSegments.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace WatchAnalysis::TraceHistory
{
// Compact worker-owned values, never persisted as replacement source rows.
// Missing intervals are tracked separately so reduction cannot hide a gap.
struct Sample
{
    std::int64_t time = 0;
    std::array<double, 3> values{}; // rate, amplitude, beat error
    bool provisional = false;
};

// An associative summary: merging child envelopes preserves first/last and
// each metric's extrema, with the original timestamps.
struct Envelope
{
    std::int64_t bucket = 0;
    std::array<Sample, 8> representatives{};
    bool populated = false;
    void add(const Sample& sample)
    {
        if (!populated)
        {
            representatives.fill(sample);
            populated = true;
            return;
        }
        if (sample.time < representatives[0].time) representatives[0] = sample;
        if (sample.time >= representatives[7].time) representatives[7] = sample;
        for (std::size_t metric = 0; metric < 3; ++metric)
        {
            const auto& low = representatives[1 + 2 * metric];
            const auto& high = representatives[2 + 2 * metric];
            if (sample.values[metric] < low.values[metric]
                || (sample.values[metric] == low.values[metric] && sample.time < low.time))
                representatives[1 + 2 * metric] = sample;
            if (sample.values[metric] > high.values[metric]
                || (sample.values[metric] == high.values[metric] && sample.time < high.time))
                representatives[2 + 2 * metric] = sample;
        }
    }
    void merge(const Envelope& other)
    {
        if (other.populated)
            for (const auto& sample : other.representatives) add(sample);
    }
    void appendTo(std::vector<Sample>& out) const
    {
        if (populated) out.insert(out.end(), representatives.begin(), representatives.end());
    }
};
inline void sortUnique(std::vector<Sample>& samples)
{
    std::stable_sort(samples.begin(), samples.end(), [](const Sample& a, const Sample& b) {
        return a.time < b.time;
    });
    samples.erase(std::unique(samples.begin(), samples.end(), [](const Sample& a, const Sample& b) {
        return a.time == b.time && a.values == b.values && a.provisional == b.provisional;
    }), samples.end());
}

// Sparse, chronological levels. Only a closing base bucket is propagated;
// every incoming beat updates eight candidates, not the entire history.
// The open base bucket is merged temporarily when queried at a coarser level.
class Pyramid
{
public:
    explicit Pyramid(std::int64_t baseWidth = 1000) : mBaseWidth(baseWidth) {}
    void add(const Sample& sample)
    {
        if (mHavePrevious && sample.provisional != mPrevious.provisional)
        {
            mEdges.push_back(mPrevious);
            mEdges.push_back(sample);
        }
        mPrevious = sample;
        mHavePrevious = true;
        const auto bucket = sample.time / mBaseWidth;
        if (mOpen.populated && bucket != mOpen.bucket) seal();
        mOpen.bucket = bucket;
        mOpen.add(sample);
    }
    std::int64_t baseWidth() const { return mBaseWidth; }
    std::int64_t levelWidth(int level) const { return mBaseWidth * (std::int64_t{1} << level); }
    int levelFor(std::int64_t span, int budget) const
    {
        int level = 0;
        while (level < 30 && span / levelWidth(level) + 2 > std::max(1, budget / 8)) ++level;
        return level;
    }
    std::vector<Sample> query(std::int64_t first, std::int64_t last, int level) const
    {
        std::vector<Sample> output;
        if (last < first) return output;
        const auto width = levelWidth(level);
        Envelope open;
        open.bucket = mOpen.bucket / (std::int64_t{1} << level);
        open.merge(mOpen);
        if (level < static_cast<int>(mLevels.size()))
        {
            const auto& values = mLevels[level];
            auto it = std::lower_bound(values.begin(), values.end(), first / width,
                [](const Envelope& entry, std::int64_t bucket) { return entry.bucket < bucket; });
            for (; it != values.end() && it->bucket <= last / width; ++it)
            {
                if (open.populated && it->bucket == open.bucket) open.merge(*it);
                else it->appendTo(output);
            }
        }
        if (open.populated && open.bucket >= first / width && open.bucket <= last / width)
            open.appendTo(output);
        auto edge = std::lower_bound(mEdges.begin(), mEdges.end(), first,
            [](const Sample& sample, std::int64_t time) { return sample.time < time; });
        for (; edge != mEdges.end() && edge->time <= last; ++edge) output.push_back(*edge);
        sortUnique(output);
        return output;
    }
    // Discard only the finest disposable summary level as a live run grows.
    // Higher envelopes already contain exactly the same extrema. Fine zooms
    // still read the immutable original samples from SQLite.
    void coarsen()
    {
        if (mLevels.size() < 2) return;
        mLevels.erase(mLevels.begin());
        mBaseWidth *= 2;
        mOpen.bucket /= 2;
    }
    std::size_t memoryBytes() const
    {
        std::size_t size = sizeof(*this) + mEdges.capacity() * sizeof(Sample);
        for (const auto& values : mLevels) size += values.capacity() * sizeof(Envelope);
        return size;
    }
private:
    void seal()
    {
        Envelope value = mOpen;
        // Keep the origin bucket at EVERY level as well: future coarser
        // queries must include the beginning of the recording.
        for (int level = 0; level < 31; ++level)
        {
            if (level >= static_cast<int>(mLevels.size())) mLevels.emplace_back();
            auto& entries = mLevels[level];
            if (entries.empty() || entries.back().bucket != value.bucket) entries.push_back(value);
            else entries.back().merge(value);
            value = entries.back();
            value.bucket /= 2;
        }
        mOpen = Envelope{};
    }
    std::vector<Sample> mEdges; // status boundaries survive every overview level
    Sample mPrevious;
    bool mHavePrevious = false;
    std::int64_t mBaseWidth;
    Envelope mOpen;
    std::vector<std::vector<Envelope>> mLevels;
};

// Raw-first smoothing. Finish before crossing a gap so the moving average
// cannot bridge a missing interval. A copy provides a bounded live-edge preview.
class SegmentSmoother
{
public:
    template<class Emit> void add(Sample sample, Emit outputPoint)
    {
        if (mLast >= 0 && sample.time - mLast > gapMilliseconds)
        {
            finish(outputPoint);
        }
        mLast = sample.time;
        TraceReduction::TimedTracePoint point;
        point.elapsedMilliseconds = sample.time;
        point.values = sample.values;
        point.provisional = sample.provisional;
        for (const auto& value : mSmoother.add(point)) outputPoint(Sample{value.elapsedMilliseconds, value.values, value.provisional});
    }
    template<class Emit> void finish(Emit outputPoint)
    {
        for (const auto& value : mSmoother.finish()) outputPoint(Sample{value.elapsedMilliseconds, value.values, value.provisional});
    }
    std::int64_t lastTime() const { return mLast; }
private:
    TraceReduction::CenteredTraceSmoother mSmoother{2000};
    std::int64_t mLast = -1;
};
} // namespace WatchAnalysis::TraceHistory
#endif
