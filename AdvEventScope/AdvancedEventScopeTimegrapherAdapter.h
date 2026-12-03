#pragma once

/**
 * @file AdvancedEventScopeTimegrapherAdapter.h
 * @brief Adapter from TimeGrapher tg_result_t blocks to Advanced Event Scope.
 *
 * This mirrors the BeatScope adapter pattern.  It consumes the detector's
 * processed_pcm as the already-rectified display signal, consumes A/C detector
 * events, and builds AdvancedEventScope::DisplayData for the QImage
 * widget.
 */

#include "AdvancedEventScopeBuilder.h"
extern "C" {
#include "Timegrapher.h"
}
#include <QString>

namespace AdvancedEventScope {

class TimegrapherAdapter {
public:
    struct Options {
        double maxHistorySeconds = 8.0;
        int minEventPairsForBuild = 1;
        int buildEveryNewPairs = 1;
        bool useCOnsetWhenValid = false;

        bool useDetectedBphWhenSynced = true;
        bool clearDetectorBphOverrideOnSyncLost = true;
        bool firstPacketIsTic = true;

        Builder::Config buildConfig;
    };

    void setOptions(const Options& options);
    const Options& options() const { return m_options; }

    void reset(double sampleRateHz);

    /**
     * @brief Set the sample rate used for sample->time conversion and packet extraction.
     *
     * MainWindow should call this instead of writing to
     * opt.buildConfig.sampleRateHz directly.  If the sample rate changes while
     * history is present, the adapter clears its streaming history because old
     * processed PCM/event sample positions cannot safely be mixed with a new
     * sample-rate scale.
     */
    void setSampleRateHz(double sampleRateHz);
    double sampleRateHz() const { return m_sampleRateHz; }

    void setLiftAngleDegrees(double liftAngleDegrees);
    double liftAngleDegrees() const { return m_options.buildConfig.liftAngleDegrees; }
    void setBphOverride(double bph);
    void clearBphOverride();
    void setScope1TimeRange(TimeRange range);
    void setScope2AveragingEnabled(bool enabled);

    bool appendResult(const tg_result_t& result, QString* errorMessage = nullptr);

    bool shouldBuildDisplay() const;
    void markDisplayBuilt();

    bool buildDisplay(DisplayData* out, QString* errorMessage = nullptr) const;

    bool isDetectorSynced() const { return m_detectorSynced; }
    int currentDetectedBph() const { return m_detectorSynced ? m_currentDetectedBph : 0; }
    int lastSyncedBph() const { return m_lastSyncedBph; }
    tg_sync_status_t lastSyncStatus() const { return m_lastSyncStatus; }

private:
    static uint64_t roundedPrimarySample(const tg_event_t& event);
    static uint64_t roundedCOnsetSample(const tg_event_t& event);

    void updateSyncAndBphFromResult(const tg_result_t& result);
    void appendProcessedWindow(uint64_t startSample, const float* samples, qsizetype sampleCount);
    void appendEvents(const tg_event_t* events, qsizetype eventCount);
    void cacheCompletedScope2Packets();
    void purgeOldHistory();
    void clearStreamingHistory();

    Options m_options;
    QVector<float> m_processedHistory;
    QVector<EventPair> m_eventPairs;
    QVector<BeatPacket> m_scope2PacketHistory;
    uint64_t m_historyStartSample = 0;
    bool m_haveHistory = false;

    bool m_haveOpenA = false;
    uint64_t m_openASample = 0;
    uint64_t m_nextPacketNumber = 1;
    uint64_t m_lastCachedPacketNumber = 0;

    double m_sampleRateHz = 48000;
    int m_newPairsSinceBuild = 0;

    bool m_detectorSynced = false;
    int m_currentDetectedBph = 0;
    int m_lastSyncedBph = 0;
    tg_sync_status_t m_lastSyncStatus = TG_SYNC_NOT_SYNCED;
    bool m_bphOverrideOwnedByDetector = false;
};

} // namespace AdvancedEventScope
