#pragma once

/**
 * @file BeatScopeTimegrapherAdapter.h
 * @brief Adapter from TimeGrapher tg_result_t blocks to BeatScopeDisplayData.
 *
 * This optional adapter is the bridge between the existing detector and the
 * BeatScope visualization. It intentionally keeps the detector API names
 * unchanged: tg_result_t, tg_event_t, TG_EVENT_A, TG_EVENT_C.
 *
 * Data flow:
 *   tg_process() -> tg_result_t -> BeatScopeTimegrapherAdapter ->
 *   BeatScopeDisplayData -> BeatScopeQImageWidget
 *
 * BPH/sync semantics:
 *   - When Options::useDetectedBphWhenSynced is true, appendResult() reads
 *     result.sync_status and result.detected_bph on every detector result.
 *   - If result.sync_status == TG_SYNC_SYNCED and detected_bph > 0, the adapter
 *     uses result.detected_bph as BeatScopeBuildConfig::bphOverride.
 *   - If sync is lost, the detector-owned BPH override is cleared by default,
 *     returning BeatScope to A-spacing inference until sync is regained.
 *   - The adapter exposes sync-gained, sync-lost, and BPH-changed flags so the
 *     UI can log or refresh immediately.
 *
 * C-event semantics:
 *   - Default: use the C event primary sample index. With the detector in
 *     TG_C_PLACEMENT_PEAK mode, this means C peak.
 *   - Optional: use C onset metadata when useCOnsetWhenValid is true.
 */

#include "BeatScopeBuilder.h"
extern "C" {
#include "Timegrapher.h"
}
#include <QVector>
#include <cstdint>

class BeatScopeTimegrapherAdapter {
public:
    /**
     * @brief Adapter configuration.
     *
     * Units:
     *   - maxHistorySeconds: seconds of processed envelope history to retain.
     *   - minEventPairsForBuild/buildEveryNewPairs: event-pair counts.
     */
    struct Options {
        double maxHistorySeconds = 8.0;
        int minEventPairsForBuild = 8;
        int buildEveryNewPairs = 2;
        bool useCOnsetWhenValid = false;

        /**
         * @brief Reject obviously bad A/C pairs before they enter BeatScope history.
         *
         * Noise can sometimes produce a false A marker.  If that pair is averaged
         * into BeatScope, the displayed A marker and amplitude readout can be
         * pulled early/late for several refreshes.  This filter accepts the
         * first few plausible pairs, then compares each new A-to-C pulse width
         * against a rolling median of recently accepted pairs.
         */
        bool rejectOutlierEventPairs = true;
        int minGoodPairsBeforeOutlierRejection = 4;
        double maxPulseRelativeDeviation = 0.28;
        double maxPulseDeviationMs = 2.5;
        double maxPulseDurationMs = 300.0;
        double minPlausibleAmplitudeDegrees = 60.0;
        double maxPlausibleAmplitudeDegrees = 500.0;

        /**
         * @brief Automatically use r.detected_bph while r.sync_status is synced.
         *
         * Preconditions:
         *   - appendResult() receives real tg_result_t values from tg_process().
         *
         * Postconditions:
         *   - When r.sync_status == TG_SYNC_SYNCED and r.detected_bph > 0,
         *     BeatScopeBuildConfig::bphOverride is set to r.detected_bph.
         *   - When sync is not synced, behavior depends on
         *     clearDetectorBphOverrideOnSyncLost.
         */
        bool useDetectedBphWhenSynced = true;

        /**
         * @brief Clear detector-owned BPH override when sync is lost.
         *
         * This only clears BPH values that were installed automatically from
         * tg_result_t. It does not clear a manual setBphOverride() value unless
         * that value has later been overwritten by synced detector BPH.
         */
        bool clearDetectorBphOverrideOnSyncLost = true;

        BeatScopeBuildConfig buildConfig;
    };

    void setOptions(const Options& options);
    const Options& options() const { return m_options; }

    void reset(double sampleRateHz);

    /**
     * @brief Manually set display lift angle in degrees.
     *
     * No reset is required. This affects the next buildDisplay() call.
     */
    void setLiftAngleDegrees(double liftAngleDegrees);

    /**
     * @brief Manually set BPH override.
     *
     * No reset is required. This affects the next buildDisplay() call.
     *
     * If Options::useDetectedBphWhenSynced remains true, the next synced
     * tg_result_t will replace this manual value with r.detected_bph. Disable
     * useDetectedBphWhenSynced if a fixed/manual override should win.
     */
    void setBphOverride(double bph);

    /**
     * @brief Clear manual or detector-owned BPH override.
     */
    void clearBphOverride();

    bool appendResult(const tg_result_t& result, QString* errorMessage = nullptr);

    bool shouldBuildDisplay() const;
    void markDisplayBuilt();

    bool buildDisplay(BeatScopeDisplayData* out, QString* errorMessage = nullptr) const;

    /** @brief true when last appendResult() saw TG_SYNC_SYNCED with valid BPH. */
    bool isDetectorSynced() const { return m_detectorSynced; }

    /** @brief Last synced BPH from tg_result_t, or 0 if current sync is not synced. */
    int currentDetectedBph() const { return m_detectorSynced ? m_currentDetectedBph : 0; }

    /** @brief Most recent valid synced BPH, retained for logging/debugging. */
    int lastSyncedBph() const { return m_lastSyncedBph; }

    /** @brief Most recent tg_result_t::sync_status seen by appendResult(). */
    tg_sync_status_t lastSyncStatus() const { return m_lastSyncStatus; }

    /** @brief true only for the most recent appendResult() if sync changed to synced. */
    bool syncGainedSinceLastResult() const { return m_syncGainedSinceLastResult; }

    /** @brief true only for the most recent appendResult() if sync changed away from synced. */
    bool syncLostSinceLastResult() const { return m_syncLostSinceLastResult; }

    /** @brief true only for the most recent appendResult() if synced BPH changed. */
    bool bphChangedSinceLastResult() const { return m_bphChangedSinceLastResult; }

    /**
     * @brief Clear one-shot sync/BPH change flags.
     *
     * Optional. appendResult() also updates these flags every call.
     */
    void clearSyncChangeFlags();

private:
    static uint64_t roundedPrimarySample(const tg_event_t& event);
    static uint64_t roundedCOnsetSample(const tg_event_t& event);

    void updateSyncAndBphFromResult(const tg_result_t& result);
    void appendEnvelopeWindow(uint64_t startSample, const float* samples, qsizetype sampleCount);
    void appendEvents(const tg_event_t* events, qsizetype eventCount);
    bool shouldAcceptEventPair(uint64_t aSample, uint64_t cSample) const;
    double candidateAmplitudeDegrees(uint64_t aSample, uint64_t cSample) const;
    int referencePulseSamplesForCandidate() const;
    void purgeOldHistory();
    QVector<BeatScopeEventPair> localEventPairsForCurrentHistory() const;

    Options m_options;
    QVector<float> m_rectifiedHistory;
    QVector<BeatScopeEventPair> m_eventPairs;
    double m_sampleRateHz = 48000;
    uint64_t m_historyStartSample = 0;
    bool m_haveHistory = false;
    bool m_haveOpenA = false;
    uint64_t m_openASample = 0;
    int m_newPairsSinceBuild = 0;

    bool m_detectorSynced = false;
    int m_currentDetectedBph = 0;
    int m_lastSyncedBph = 0;
    tg_sync_status_t m_lastSyncStatus = TG_SYNC_NOT_SYNCED;
    bool m_bphOverrideOwnedByDetector = false;
    bool m_syncGainedSinceLastResult = false;
    bool m_syncLostSinceLastResult = false;
    bool m_bphChangedSinceLastResult = false;
};
