#ifndef ISOCHRONISMMODEL_H
#define ISOCHRONISMMODEL_H

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace Isochronism
{

// The database stores these values, so append new states rather than changing
// existing numeric meanings. Values 1 and 2 belonged to the superseded
// two-session workflow and remain readable so an experimental database can be
// opened safely; new continuous tests use only Active, Complete, or Abandoned.
enum class TestState
{
    Active = 0,
    LegacyWaitingForElapsedTime = 1,
    LegacyPhase2 = 2,
    Complete = 3,
    Abandoned = 4
};

// These are the two endpoints extracted from one continuous position run.
// They are not separate operator-selected phases: 0h is the first complete
// integration result after settling and Nh is the final result at the target.
enum class Phase
{
    FullyWound = 0,
    AfterElapsedTime = 1
};

inline constexpr long long kSettlingMilliseconds = 60LL * 1000LL;

// A continuous ISO run may tolerate a brief detector lock fluctuation, but its
// endpoints must remain tied to the settled, fully-wound start and target.
// These limits are independent of GUI refresh timing and are enforced again
// at the database promotion boundary.
inline constexpr long long kEndpointFreshnessToleranceMilliseconds = 5LL * 1000LL;
// Diagnostic threshold, not a pass/fail limit. Gaps between accepted complete
// results include reacquisition/warm-up and do not prove audio packet loss.
inline constexpr long long kDiagnosticSampleGapMilliseconds = 10LL * 1000LL;
inline constexpr long long kMinimumAcceptedSampleCount = 5;
inline constexpr long long kMaximumInitialEndpointDelayMilliseconds =
    5LL * 60LL * 1000LL;

inline constexpr std::array<const char*, 6> kRequiredPositions{
    "DU", "DD", "CL", "CD", "CR", "CU"
};

struct Measurement
{
    std::string position;
    Phase phase = Phase::FullyWound;
    double rateSecondsPerDay = 0.0;
    double beatErrorMilliseconds = 0.0;
    double amplitudeDegrees = 0.0;
    long long durationMilliseconds = 0;
    long long sampleCount = 0;
};

struct PositionAnalysis
{
    std::string position;
    bool hasFullyWound = false;
    bool hasAfterElapsed = false;
    Measurement fullyWound;
    Measurement afterElapsed;
    // Witschi/NIHS sign convention: rate at 0 h minus rate at Nh.
    double isochronismSecondsPerDay = 0.0;
};

struct Analysis
{
    std::vector<PositionAnalysis> positions;
    bool complete = false;
    std::size_t zeroHourCount = 0;
    std::size_t elapsedCount = 0;

    double meanRate0h = 0.0;
    double meanRateNh = 0.0;
    double meanBeatError0h = 0.0;
    double meanBeatErrorNh = 0.0;
    double meanAmplitude0h = 0.0;
    double meanAmplitudeNh = 0.0;

    double ieSecondsPerDay = 0.0;
    double imSecondsPerDay = 0.0;
    double imStarSecondsPerDay = 0.0;
    double dxRateSecondsPerDay = 0.0;
    double dxBeatErrorMilliseconds = 0.0;
    double dxAmplitudeDegrees = 0.0;
    double pmaxSecondsPerDay = 0.0;
};

struct CaptureTimelineAssessment
{
    bool valid = false;
    bool initialEndpointTimely = false;
    bool finalEndpointFresh = false;
    bool continuityAcceptable = false;
    bool hasSampleGaps = false;
    bool accepted = false;
};

bool isValidState(TestState state);
bool isValidPhase(Phase phase);
bool isRequiredPosition(const std::string& position);
bool isNihsImPosition(const std::string& position);
bool isValidMeasurement(const Measurement& measurement);

// Validates the synchronized, complete integration timeline before a
// continuous position capture may replace stored 0h/Nh ISO data. A complete
// integration can arrive after warm-up, but it must still be near the start.
CaptureTimelineAssessment assessCaptureTimeline(
    long long firstElapsedMilliseconds,
    long long lastElapsedMilliseconds,
    long long maximumSampleGapMilliseconds,
    long long sampleCount,
    long long targetDurationMilliseconds);

// Produces useful partial progress, but characteristic values are populated
// only when all six positions exist in both phases.
Analysis analyze(const std::vector<Measurement>& measurements);

} // namespace Isochronism

#endif // ISOCHRONISMMODEL_H
