#ifndef POWERRESERVEMODEL_H
#define POWERRESERVEMODEL_H

#include <array>
#include <cstdint>
#include <vector>

namespace PowerReserve
{
// Persisted values: append new states rather than renumbering existing ones.
enum class State
{
    WaitingForBeats,
    Ticking,
    NoBeats,
    Completed,
    Stopped,
    Interrupted
};
constexpr std::int64_t confirmationMilliseconds = 180000;
constexpr std::int64_t measurementGapMilliseconds = 2000;
constexpr std::int64_t trendBucketMilliseconds = 10000;
bool isActive(State state);

struct Point
{
    std::int64_t milliseconds = 0;
    double rate = 0.0;
    double amplitude = 0.0;
    double accumulatedSeconds = 0.0;
    bool provisional = false;
};
struct Gap
{
    std::int64_t first = 0;
    std::int64_t last = 0;
    bool displayOnly = false;
};

// Pure acquisition policy. All times share the Start origin and use the
// continuous audio timeline, never the time a queued GUI callback executes.
// The host must interrupt on missing audio or a changed measurement epoch.
class Model final
{
  public:
    void acceptedBeat(std::int64_t milliseconds, double periodMilliseconds);
    void audioAdvanced(std::int64_t milliseconds);
    void stop(bool interrupted);
    bool measurement(std::int64_t milliseconds, double rate, double amplitude, bool provisional = false);
    void invalidateMeasurement();
    // A new nominal estimate is not a break in audio observation. Preserve
    // lastBeat/observed/history, exclude the crossing measurement interval,
    // and require four fresh accepted beats at the new rate.
    void nominalBphChanged();
    void finishTrend();

    State state() const { return state_; }
    std::int64_t lastBeat() const { return lastBeat_; }
    std::int64_t observed() const { return observed_; }
    std::int64_t covered() const { return covered_; }
    double accumulatedSeconds() const { return accumulated_; }
    std::int64_t gapCount() const { return gapCount_; }
    std::int64_t gapMilliseconds() const { return gapMilliseconds_; }
    std::vector<Point> takePoints();
    std::vector<Gap> takeGaps();
    std::vector<Gap> takeDisplayGaps();
    std::vector<Point> previewPoints() const;

  private:
    void sealBucket();
    void addToBucket(const Point &point);
    State state_ = State::WaitingForBeats;
    std::int64_t observed_ = 0, lastBeat_ = -1, candidateBeat_ = -1;
    int consecutiveBeats_ = 0;
    double period_ = 250.0;
    bool measurementInvalidated_ = false;
    bool haveMeasurement_ = false, bucketUsed_ = false;
    bool finalized_ = false;
    Point previous_; // last accepted reading only: provisional points never update it
    std::int64_t lastDisplayTime_ = -1;
    bool displayInvalidated_ = false;
    // First, last, and the minimum/maximum of all three chart values. Work
    // per measurement is constant; no growing history is scanned on the GUI.
    std::array<Point, 8> bucket_{};
    std::int64_t bucketIndex_ = -1, covered_ = 0;
    std::int64_t gapCount_ = 0, gapMilliseconds_ = 0;
    double accumulated_ = 0.0;
    std::vector<Point> readyPoints_;
    std::vector<Gap> readyGaps_;
    std::vector<Gap> readyDisplayGaps_;
};
} // namespace PowerReserve
#endif
