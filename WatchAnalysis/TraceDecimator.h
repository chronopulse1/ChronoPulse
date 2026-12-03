#ifndef TRACEDECIMATOR_H
#define TRACEDECIMATOR_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

namespace WatchAnalysis::TraceDecimation
{
namespace Detail
{
inline void addUnique(std::vector<std::size_t>* indices, std::size_t index)
{
    if (std::find(indices->cbegin(), indices->cend(), index) == indices->cend())
        indices->push_back(index);
}

template <std::size_t MetricCount, typename ValueAt>
std::vector<std::size_t> selectGlobalExtrema(
    std::size_t sampleCount,
    std::size_t maximumPoints,
    ValueAt valueAt)
{
    std::vector<std::size_t> selected;
    selected.reserve(maximumPoints);
    if (sampleCount == 0 || maximumPoints == 0)
        return selected;

    addUnique(&selected, 0);
    if (maximumPoints > 1)
        addUnique(&selected, sampleCount - 1);

    for (std::size_t metric = 0;
         metric < MetricCount && selected.size() < maximumPoints;
         ++metric)
    {
        bool haveValue = false;
        std::size_t minimumIndex = 0;
        std::size_t maximumIndex = 0;
        double minimumValue = 0.0;
        double maximumValue = 0.0;
        for (std::size_t index = 0; index < sampleCount; ++index)
        {
            const double value = valueAt(index, metric);
            if (!std::isfinite(value))
                continue;
            if (!haveValue || value < minimumValue)
            {
                minimumValue = value;
                minimumIndex = index;
            }
            if (!haveValue || value > maximumValue)
            {
                maximumValue = value;
                maximumIndex = index;
            }
            haveValue = true;
        }
        if (haveValue)
        {
            addUnique(&selected, minimumIndex);
            if (selected.size() < maximumPoints)
                addUnique(&selected, maximumIndex);
        }
    }

    std::sort(selected.begin(), selected.end());
    if (selected.size() > maximumPoints)
        selected.resize(maximumPoints);
    return selected;
}

template <typename Container>
void retainIndices(Container* values,
                   const std::vector<std::size_t>& selectedIndices)
{
    Container compacted;
    compacted.reserve(selectedIndices.size());
    for (const std::size_t index : selectedIndices)
        compacted.push_back((*values)[index]);
    *values = std::move(compacted);
}
}

/**
 * Selects real samples for a bounded trace without inventing averaged points.
 *
 * Equal-duration buckets retain first/last and each metric's local minimum and
 * maximum. Duplicate indexes are removed and source order is preserved. This
 * M4-style envelope keeps isolated excursions and transitions that every-Nth
 * sampling can lose. Invalid time data falls back to equal index ranges.
 */
template <std::size_t MetricCount, typename TimeAt, typename ValueAt>
std::vector<std::size_t> selectExtremaPreservingIndices(
    std::size_t sampleCount,
    std::size_t maximumPoints,
    TimeAt timeAt,
    ValueAt valueAt)
{
    static_assert(MetricCount > 0, "At least one trace metric is required.");

    if (sampleCount == 0 || maximumPoints == 0)
        return {};
    if (sampleCount <= maximumPoints)
    {
        std::vector<std::size_t> allIndices(sampleCount);
        for (std::size_t index = 0; index < sampleCount; ++index)
            allIndices[index] = index;
        return allIndices;
    }

    constexpr std::size_t maximumCandidatesPerBucket = 2 + 2 * MetricCount;
    if (maximumPoints < maximumCandidatesPerBucket)
    {
        return Detail::selectGlobalExtrema<MetricCount>(
            sampleCount, maximumPoints, valueAt);
    }
    const std::size_t bucketCount =
        std::max<std::size_t>(1, maximumPoints / maximumCandidatesPerBucket);

    long double firstTime = static_cast<long double>(timeAt(0));
    long double previousTime = firstTime;
    bool useElapsedTime = std::isfinite(firstTime);
    for (std::size_t index = 1; index < sampleCount && useElapsedTime; ++index)
    {
        const long double currentTime =
            static_cast<long double>(timeAt(index));
        if (!std::isfinite(currentTime) || currentTime < previousTime)
            useElapsedTime = false;
        previousTime = currentTime;
    }
    const long double elapsedSpan = previousTime - firstTime;
    if (!(elapsedSpan > 0.0L))
        useElapsedTime = false;

    struct Bucket
    {
        bool used = false;
        std::size_t firstIndex = 0;
        std::size_t lastIndex = 0;
        std::array<bool, MetricCount> hasValue{};
        std::array<std::size_t, MetricCount> minimumIndex{};
        std::array<std::size_t, MetricCount> maximumIndex{};
        std::array<double, MetricCount> minimumValue{};
        std::array<double, MetricCount> maximumValue{};
    };

    std::vector<Bucket> buckets(bucketCount);
    for (std::size_t index = 0; index < sampleCount; ++index)
    {
        std::size_t bucketIndex = 0;
        if (useElapsedTime)
        {
            const long double currentTime =
                static_cast<long double>(timeAt(index));
            const long double scaled =
                ((currentTime - firstTime) / elapsedSpan)
                * static_cast<long double>(bucketCount);
            if (scaled >= static_cast<long double>(bucketCount))
                bucketIndex = bucketCount - 1;
            else if (scaled > 0.0L)
                bucketIndex = static_cast<std::size_t>(scaled);
        }
        else
        {
            const long double scaled =
                (static_cast<long double>(index)
                 * static_cast<long double>(bucketCount))
                / static_cast<long double>(sampleCount);
            bucketIndex = std::min(
                bucketCount - 1, static_cast<std::size_t>(scaled));
        }

        Bucket& bucket = buckets[bucketIndex];
        if (!bucket.used)
        {
            bucket.used = true;
            bucket.firstIndex = index;
        }
        bucket.lastIndex = index;
        for (std::size_t metric = 0; metric < MetricCount; ++metric)
        {
            const double value = valueAt(index, metric);
            if (!std::isfinite(value))
                continue;
            if (!bucket.hasValue[metric] || value < bucket.minimumValue[metric])
            {
                bucket.minimumValue[metric] = value;
                bucket.minimumIndex[metric] = index;
            }
            if (!bucket.hasValue[metric] || value > bucket.maximumValue[metric])
            {
                bucket.maximumValue[metric] = value;
                bucket.maximumIndex[metric] = index;
            }
            bucket.hasValue[metric] = true;
        }
    }

    std::vector<std::size_t> selected;
    selected.reserve(bucketCount * maximumCandidatesPerBucket);
    for (const Bucket& bucket : buckets)
    {
        if (!bucket.used)
            continue;
        selected.push_back(bucket.firstIndex);
        for (std::size_t metric = 0; metric < MetricCount; ++metric)
        {
            if (!bucket.hasValue[metric])
                continue;
            selected.push_back(bucket.minimumIndex[metric]);
            selected.push_back(bucket.maximumIndex[metric]);
        }
        selected.push_back(bucket.lastIndex);
    }
    std::sort(selected.begin(), selected.end());
    selected.erase(std::unique(selected.begin(), selected.end()), selected.end());
    return selected;
}

/** Streaming counterpart that retains only one source bucket at a time. */
template <std::size_t MetricCount,
          typename Sample,
          typename NextSample,
          typename TimeAtSample,
          typename ValueAtSample>
std::vector<Sample> collectExtremaPreservingSamples(
    long double firstTime,
    long double lastTime,
    std::size_t maximumPoints,
    NextSample nextSample,
    TimeAtSample timeAtSample,
    ValueAtSample valueAtSample)
{
    static_assert(MetricCount > 0, "At least one trace metric is required.");
    if (maximumPoints == 0)
        return {};

    // Static storage lets appendBucket use this bound without capturing a
    // local constexpr, which MSVC rejects in this template instantiation.
    static constexpr std::size_t maximumCandidatesPerBucket = 2 + 2 * MetricCount;
    const std::size_t bucketCount = std::max<std::size_t>(
        1,
        maximumPoints >= maximumCandidatesPerBucket
            ? maximumPoints / maximumCandidatesPerBucket
            : 1);
    const long double elapsedSpan = lastTime - firstTime;
    const bool useElapsedTime = std::isfinite(firstTime)
        && std::isfinite(lastTime) && elapsedSpan > 0.0L;

    struct Candidate
    {
        bool valid = false;
        std::size_t ordinal = 0;
        Sample sample{};
    };
    struct Bucket
    {
        bool used = false;
        std::size_t index = 0;
        Candidate first;
        Candidate last;
        std::array<bool, MetricCount> hasValue{};
        std::array<double, MetricCount> minimumValue{};
        std::array<double, MetricCount> maximumValue{};
        std::array<Candidate, MetricCount> minimum;
        std::array<Candidate, MetricCount> maximum;
    };

    std::vector<Sample> selected;
    selected.reserve(maximumPoints);
    Bucket bucket;
    const auto appendBucket = [&selected](const Bucket& completed)
    {
        if (!completed.used)
            return;
        std::vector<Candidate> candidates;
        candidates.reserve(maximumCandidatesPerBucket);
        const auto addCandidate = [&candidates](const Candidate& candidate)
        {
            if (!candidate.valid)
                return;
            const bool duplicate = std::any_of(
                candidates.cbegin(), candidates.cend(),
                [&candidate](const Candidate& existing)
                {
                    return existing.ordinal == candidate.ordinal;
                });
            if (!duplicate)
                candidates.push_back(candidate);
        };
        addCandidate(completed.first);
        for (std::size_t metric = 0; metric < MetricCount; ++metric)
        {
            addCandidate(completed.minimum[metric]);
            addCandidate(completed.maximum[metric]);
        }
        addCandidate(completed.last);
        std::sort(candidates.begin(), candidates.end(),
                  [](const Candidate& lhs, const Candidate& rhs)
                  {
                      return lhs.ordinal < rhs.ordinal;
                  });
        for (const Candidate& candidate : candidates)
            selected.push_back(candidate.sample);
    };

    Sample sample;
    std::size_t ordinal = 0;
    while (nextSample(&sample))
    {
        std::size_t bucketIndex = 0;
        if (useElapsedTime)
        {
            const long double currentTime =
                static_cast<long double>(timeAtSample(sample));
            const long double scaled =
                ((currentTime - firstTime) / elapsedSpan)
                * static_cast<long double>(bucketCount);
            if (scaled >= static_cast<long double>(bucketCount))
                bucketIndex = bucketCount - 1;
            else if (scaled > 0.0L)
                bucketIndex = static_cast<std::size_t>(scaled);
        }

        if (bucket.used && bucketIndex != bucket.index)
        {
            appendBucket(bucket);
            bucket = Bucket{};
        }
        if (!bucket.used)
        {
            bucket.used = true;
            bucket.index = bucketIndex;
            bucket.first = Candidate{true, ordinal, sample};
        }
        bucket.last = Candidate{true, ordinal, sample};

        for (std::size_t metric = 0; metric < MetricCount; ++metric)
        {
            const double value = valueAtSample(sample, metric);
            if (!std::isfinite(value))
                continue;
            if (!bucket.hasValue[metric] || value < bucket.minimumValue[metric])
            {
                bucket.minimumValue[metric] = value;
                bucket.minimum[metric] = Candidate{true, ordinal, sample};
            }
            if (!bucket.hasValue[metric] || value > bucket.maximumValue[metric])
            {
                bucket.maximumValue[metric] = value;
                bucket.maximum[metric] = Candidate{true, ordinal, sample};
            }
            bucket.hasValue[metric] = true;
        }
        ++ordinal;
    }
    appendBucket(bucket);

    if (selected.size() > maximumPoints)
    {
        const std::vector<std::size_t> retained =
            Detail::selectGlobalExtrema<MetricCount>(
                selected.size(), maximumPoints,
                [&selected, &valueAtSample](std::size_t index,
                                             std::size_t metric)
                {
                    return valueAtSample(selected[index], metric);
                });
        Detail::retainIndices(&selected, retained);
    }
    return selected;
}

template <std::size_t MetricCount,
          typename Container,
          typename TimeAtSample,
          typename ValueAtSample>
void decimateSamples(Container* samples,
                     std::size_t maximumPoints,
                     TimeAtSample timeAtSample,
                     ValueAtSample valueAtSample)
{
    if (!samples || maximumPoints == 0
        || static_cast<std::size_t>(samples->size()) <= maximumPoints)
    {
        return;
    }
    const std::vector<std::size_t> selected =
        selectExtremaPreservingIndices<MetricCount>(
            static_cast<std::size_t>(samples->size()),
            maximumPoints,
            [samples, &timeAtSample](std::size_t index)
            {
                return timeAtSample((*samples)[index]);
            },
            [samples, &valueAtSample](std::size_t index, std::size_t metric)
            {
                return valueAtSample((*samples)[index], metric);
            });
    Detail::retainIndices(samples, selected);
}

template <typename TimeContainer, typename... ValueContainers>
void decimateAligned(TimeContainer* times,
                     std::size_t maximumPoints,
                     ValueContainers*... values)
{
    static_assert(sizeof...(ValueContainers) > 0,
                  "At least one aligned metric vector is required.");
    if (!times || ((values == nullptr) || ...) || maximumPoints == 0)
        return;

    const std::size_t sampleCount = static_cast<std::size_t>(times->size());
    if (((static_cast<std::size_t>(values->size()) != sampleCount) || ...)
        || sampleCount <= maximumPoints)
    {
        return;
    }
    // Static storage also makes the array bound available inside the value
    // lambda without MSVC requiring a capture of a local constexpr.
    static constexpr std::size_t metricCount = sizeof...(ValueContainers);
    const std::vector<std::size_t> selected =
        selectExtremaPreservingIndices<metricCount>(
            sampleCount,
            maximumPoints,
            [times](std::size_t index) { return (*times)[index]; },
            [values...](std::size_t index, std::size_t metric)
            {
                const std::array<double, metricCount> metricValues{
                    static_cast<double>((*values)[index])...
                };
                return metricValues[metric];
            });
    Detail::retainIndices(times, selected);
    (Detail::retainIndices(values, selected), ...);
}
}

#endif // TRACEDECIMATOR_H
