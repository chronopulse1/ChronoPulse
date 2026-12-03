#ifndef TOURBILLONPOLARMODEL_H
#define TOURBILLONPOLARMODEL_H

#include "TourbillonPolarConfigPolicy.h"

#include <cstddef>
#include <cstdint>
#include <vector>

/*
 * TourbillonPolarModel
 * --------------------
 * Qt-independent measurement model for the ChronoPulse Tourbillon Polar
 * display. The model deliberately knows nothing about widgets, audio devices,
 * or ChronoAnalytics. MainWindow supplies only completed chronometric readings
 * and the robust accepted-beat index already maintained by ChronoAnalytics.
 *
 * Cage phase is derived from escapement beats rather than wall-clock time:
 *
 *   beatsPerRevolution = BPH * rotationSeconds / 3600
 *   angle = beatOffset * 360 / beatsPerRevolution
 *
 * This is important because the cage is mechanically geared to the movement.
 * A watch that is gaining or losing therefore remains phase-correct relative
 * to its cage even though its nominal 60 s (for example) rotation is not
 * exactly 60.000 s against the computer clock.
 */
namespace TourbillonPolar {

enum class Metric
{
    Rate,
    BeatError,
    Amplitude
};

/*
 * PlotMode controls presentation only; it does not change acquisition.
 * Averaged plots the angular-bin averages accumulated across all revolutions.
 * CurrentWithHistory plots the chronological unaveraged samples so each cage
 * revolution remains visible as a trail, similar to a conventional tourbillon
 * polar history display.
 */
enum class PlotMode
{
    Averaged,
    CurrentWithHistory
};

struct Config
{
    RotationDirection direction = RotationDirection::Clockwise;
    int rotationSeconds = 60;
    int rotations = 5;
    double binWidthDegrees = 5.0;
};

struct Measurement
{
    bool valid = false;
    double rateSecondsPerDay = 0.0;
    double beatErrorMilliseconds = 0.0;
    double amplitudeDegrees = 0.0;
};

struct AverageValue
{
    bool valid = false;
    double value = 0.0;
    std::size_t count = 0;
};

struct CardinalResult
{
    AverageValue rate;
    AverageValue beatError;
    AverageValue amplitude;
};

struct Summary
{
    CardinalResult p000;
    CardinalResult p090;
    CardinalResult p180;
    CardinalResult p270;
    CardinalResult xv;
    CardinalResult xp;
};

struct BinResult
{
    double angleDegrees = 0.0;
    AverageValue rate;
    AverageValue beatError;
    AverageValue amplitude;
};

/*
 * Analysis is the canonical interpretation of a retained Polar history.
 * Both the live UI and persisted-report path use the same analyzer so bin
 * boundaries and P000/P090/P180/P270/Xv/Xp can never drift apart.
 */
struct Analysis
{
    std::vector<BinResult> bins;
    Summary summary;
};

/*
 * One accepted chronological sample retained for Current + History plotting.
 * The measurement values remain unaveraged. angleDegrees is the mechanically
 * derived cage phase at completedBeatIndex; revolution is one-based.
 */
struct HistoryPoint
{
    std::int64_t completedBeatIndex = -1;
    double angleDegrees = 0.0;
    int revolution = 0;
    Measurement measurement;
};


enum class IngestStatus
{
    Ignored,
    Accepted,
    Completed,
    PhaseLost
};

class Model
{
public:
    Model();

    using RotationTimeList = TourbillonPolar::RotationTimeList;

    /* Shared cage-period policy; the one-hour limit makes the maximum dynamic. */
    static const RotationTimeList& supportedRotationTimes();
    static bool isSupportedRotationTime(int seconds);
    static int minimumRotations() { return kMinimumRotations; }
    static int maximumRotationsForPeriod(int seconds)
    {
        return TourbillonPolar::maximumRotationsForPeriod(seconds);
    }
    static bool isValidConfig(const Config& config);

    /* Rebuild averaged bins and summary values from chronological history. */
    static Analysis analyzeHistory(const Config& config,
                                   const std::vector<HistoryPoint>& history);

    void clear();
    bool arm(const Config& config);

    /*
     * Load an immutable stored run for historical viewing. Historical models
     * are intentionally not armed, so displaying database data can never feed
     * new live measurements into that retained run.
     */
    bool loadHistorical(const Config& config,
                        int referenceBph,
                        std::int64_t referenceBeatIndex,
                        const std::vector<HistoryPoint>& history,
                        bool completedNormally);

    /*
     * Anchors P000 to the first accepted escapement beat after acquisition
     * starts. The accepted beat index is gap-aware, so one missed detector
     * event does not permanently shift cage phase.
     */
    bool beginAtBeatIndex(std::int64_t beatIndex, int bph);

    /*
     * Adds one completed chronometric reading. Duplicate completed-beat indexes
     * are ignored because A and C UI refreshes can expose the same integration
     * result more than once.
     *
     * The first reading at or beyond the configured terminal P000 completes
     * the run but is not accumulated. This gives each requested revolution one
     * P000 contribution instead of double-counting the terminal 360-degree
     * endpoint in the first angular bin.
     */
    IngestStatus ingest(std::int64_t completedBeatIndex,
                        int currentBph,
                        const Measurement& measurement);

    bool isArmed() const { return armed_; }
    bool hasPhaseReference() const { return haveReference_; }
    bool isComplete() const { return complete_; }
    bool phaseLost() const { return phaseLost_; }

    const Config& config() const { return config_; }
    int referenceBph() const { return referenceBph_; }
    std::int64_t referenceBeatIndex() const { return referenceBeatIndex_; }
    std::int64_t lastCompletedBeatIndex() const { return lastCompletedBeatIndex_; }

    double beatsPerRevolution() const;
    double targetBeatOffset() const;
    double angleForBeatIndex(std::int64_t beatIndex) const;
    double currentAngleDegrees() const;
    int currentRevolution() const;
    double progressFraction() const;

    std::size_t sampleCount() const { return history_.size(); }
    std::vector<BinResult> bins() const;
    const std::vector<HistoryPoint>& history() const { return history_; }
    Summary summary() const;

private:
    static double normalizeDegrees(double degrees);
    static bool materiallyDifferentBph(int a, int b);
    std::size_t binIndexForAngle(double angleDegrees) const;
    int revolutionForBeatIndex(std::int64_t beatIndex) const;

    Config config_{};
    bool armed_ = false;
    bool haveReference_ = false;
    bool complete_ = false;
    bool phaseLost_ = false;
    int referenceBph_ = 0;
    std::int64_t referenceBeatIndex_ = -1;
    std::int64_t lastCompletedBeatIndex_ = -1;
    std::vector<HistoryPoint> history_;
};

} // namespace TourbillonPolar

#endif // TOURBILLONPOLARMODEL_H
