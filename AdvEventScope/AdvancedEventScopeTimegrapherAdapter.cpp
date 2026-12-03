#include "AdvancedEventScopeTimegrapherAdapter.h"

#include <algorithm>
#include <cmath>

namespace AdvancedEventScope {
namespace {

static uint64_t samplesFromSeconds(double sampleRateHz, double seconds)
{
    return std::isfinite(sampleRateHz) && sampleRateHz > 0.0 && seconds > 0.0
        ? static_cast<uint64_t>(std::llround(double(sampleRateHz) * seconds))
        : 0;
}

} // namespace

void TimegrapherAdapter::setOptions(const Options& options)
{
    m_options = options;

    // sampleRateHz is owned by the adapter setter/reset path, not by callers
    // writing to Options::buildConfig directly.  Keep Builder::Config in sync
    // with the adapter's current validated sample rate.
    m_options.buildConfig.sampleRateHz = m_sampleRateHz;
}

void TimegrapherAdapter::reset(double sampleRateHz)
{
    m_sampleRateHz = std::isfinite(sampleRateHz) && sampleRateHz > 0.0 ? sampleRateHz : 48000.0;
    clearStreamingHistory();
    m_newPairsSinceBuild = 0;
    m_detectorSynced = false;
    m_currentDetectedBph = 0;
    m_lastSyncedBph = 0;
    m_lastSyncStatus = TG_SYNC_NOT_SYNCED;
    m_bphOverrideOwnedByDetector = false;
    m_options.buildConfig.sampleRateHz = m_sampleRateHz;
}


void TimegrapherAdapter::setSampleRateHz(double sampleRateHz)
{
    const double normalizedSampleRateHz = std::isfinite(sampleRateHz) && sampleRateHz > 0.0 ? sampleRateHz : 48000.0;

    if (normalizedSampleRateHz == m_sampleRateHz) {
        m_options.buildConfig.sampleRateHz = m_sampleRateHz;
        return;
    }

    /*
        Changing sample rate changes every sample->time conversion and packet
        window length.  Existing processed PCM history and open A/C pairing state
        must therefore be cleared so old data is not rendered with the new scale.
    */
    m_sampleRateHz = normalizedSampleRateHz;
    clearStreamingHistory();
    m_newPairsSinceBuild = 0;
    m_detectorSynced = false;
    m_currentDetectedBph = 0;
    m_lastSyncedBph = 0;
    m_lastSyncStatus = TG_SYNC_NOT_SYNCED;
    m_bphOverrideOwnedByDetector = false;
    m_options.buildConfig.sampleRateHz = m_sampleRateHz;
}

void TimegrapherAdapter::setLiftAngleDegrees(double liftAngleDegrees)
{
    /*
        Runtime lift-angle setter.  MainWindow should call this after setOptions()
        and whenever the user changes the lift-angle control.  This avoids direct
        writes to opt.buildConfig.liftAngleDegrees from UI code.
    */
    if (liftAngleDegrees > 0.0 && std::isfinite(liftAngleDegrees)) {
        m_options.buildConfig.liftAngleDegrees = liftAngleDegrees;
    }
}

void TimegrapherAdapter::setBphOverride(double bph)
{
    if (bph > 0.0 && std::isfinite(bph)) {
        m_options.buildConfig.bph = bph;
        m_bphOverrideOwnedByDetector = false;
    }
}

void TimegrapherAdapter::clearBphOverride()
{
    m_options.buildConfig.bph = 0.0;
    m_bphOverrideOwnedByDetector = false;
}

void TimegrapherAdapter::setScope1TimeRange(TimeRange range)
{
    m_options.buildConfig.scope1TimeRange = range;
}

void TimegrapherAdapter::setScope2AveragingEnabled(bool enabled)
{
    m_options.buildConfig.scope2AveragingEnabled = enabled;
}

uint64_t TimegrapherAdapter::roundedPrimarySample(const tg_event_t& event)
{
    const double s = double(event.sample_index) + event.sub_sample_offset;
    return static_cast<uint64_t>(std::llround(std::max(0.0, s)));
}

uint64_t TimegrapherAdapter::roundedCOnsetSample(const tg_event_t& event)
{
    if (!event.onset_valid) {
        return roundedPrimarySample(event);
    }
    const double s = double(event.onset_sample_index) + event.onset_sub_sample_offset;
    return static_cast<uint64_t>(std::llround(std::max(0.0, s)));
}

bool TimegrapherAdapter::appendResult(const tg_result_t& result, QString* errorMessage)
{
    if (errorMessage) {
        errorMessage->clear();
    }

    updateSyncAndBphFromResult(result);

    if (result.processed_pcm_len > 0 && !result.processed_pcm) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("processed_pcm_len > 0 but processed_pcm is null");
        }
        return false;
    }

    appendProcessedWindow(result.processed_pcm_start_sample,
                          result.processed_pcm,
                          static_cast<qsizetype>(result.processed_pcm_len));

    appendEvents(result.events, static_cast<qsizetype>(result.num_events));
    cacheCompletedScope2Packets();
    purgeOldHistory();
    return true;
}

void TimegrapherAdapter::updateSyncAndBphFromResult(const tg_result_t& result)
{
    m_lastSyncStatus = result.sync_status;

    if (m_options.useDetectedBphWhenSynced && result.sync_status == TG_SYNC_SYNCED && result.detected_bph > 0) {
        m_detectorSynced = true;
        m_currentDetectedBph = result.detected_bph;
        m_lastSyncedBph = result.detected_bph;
        m_options.buildConfig.bph = double(result.detected_bph);
        m_bphOverrideOwnedByDetector = true;
        return;
    }

    m_detectorSynced = false;
    m_currentDetectedBph = 0;
    if (m_options.clearDetectorBphOverrideOnSyncLost && m_bphOverrideOwnedByDetector) {
        m_options.buildConfig.bph = 0.0;
        m_bphOverrideOwnedByDetector = false;
    }
}

void TimegrapherAdapter::appendProcessedWindow(uint64_t startSample, const float* samples, qsizetype sampleCount)
{
    if (!samples || sampleCount <= 0) {
        return;
    }

    if (!m_haveHistory) {
        m_historyStartSample = startSample;
        m_haveHistory = true;
    }

    const uint64_t currentEnd = m_historyStartSample + static_cast<uint64_t>(m_processedHistory.size());
    if (startSample > currentEnd) {
        const uint64_t gap = startSample - currentEnd;
        const uint64_t maxGapToFill = static_cast<uint64_t>(std::llround(m_sampleRateHz)); // fill up to 1 s gap
        if (gap <= maxGapToFill) {
            m_processedHistory.resize(m_processedHistory.size() + static_cast<qsizetype>(gap));
            std::fill(m_processedHistory.end() - static_cast<qsizetype>(gap), m_processedHistory.end(), 0.0f);
        } else {
            clearStreamingHistory();
            m_historyStartSample = startSample;
            m_haveHistory = true;
        }
    } else if (startSample < currentEnd) {
        // Ignore overlapping samples that are already in history, then append any new tail.
        const uint64_t overlap = currentEnd - startSample;
        if (overlap >= static_cast<uint64_t>(sampleCount)) {
            return;
        }
        samples += overlap;
        sampleCount -= static_cast<qsizetype>(overlap);
    }

    const qsizetype oldSize = m_processedHistory.size();
    m_processedHistory.resize(oldSize + sampleCount);
    for (qsizetype i = 0; i < sampleCount; ++i) {
        m_processedHistory[oldSize + i] = std::max(0.0f, samples[i]);
    }
}

void TimegrapherAdapter::appendEvents(const tg_event_t* events, qsizetype eventCount)
{
    if (!events || eventCount <= 0) {
        return;
    }

    for (qsizetype i = 0; i < eventCount; ++i) {
        const tg_event_t& e = events[i];
        if (e.type == TG_EVENT_A) {
            m_openASample = roundedPrimarySample(e);
            m_haveOpenA = true;
        } else if (e.type == TG_EVENT_C) {
            if (!m_haveOpenA) {
                continue;
            }
            const uint64_t c = m_options.useCOnsetWhenValid ? roundedCOnsetSample(e) : roundedPrimarySample(e);
            if (c > m_openASample) {
                EventPair pair;
                pair.aSampleIndex = m_openASample;
                pair.cSampleIndex = c;
                pair.packetNumber = m_nextPacketNumber++;

                const bool firstOfPair = ((pair.packetNumber - 1u) % 2u) == 0u;
                pair.beatKind = m_options.firstPacketIsTic
                    ? (firstOfPair ? BeatKind::Tic : BeatKind::Toc)
                    : (firstOfPair ? BeatKind::Toc : BeatKind::Tic);

                m_eventPairs.push_back(pair);
                ++m_newPairsSinceBuild;
            }
            m_haveOpenA = false;
        }
    }
}


void TimegrapherAdapter::cacheCompletedScope2Packets()
{
    if (!m_haveHistory || m_processedHistory.isEmpty() || m_eventPairs.isEmpty()) {
        return;
    }

    Builder::Config scope2Config = m_options.buildConfig;
    scope2Config.sampleRateHz = m_sampleRateHz;
    scope2Config.firstPacketIsTic = m_options.firstPacketIsTic;
    scope2Config.packetPreAMs = preAMsForTimeRange(TimeRange::Ms20);
    scope2Config.packetWindowMs = timeRangeMs(TimeRange::Ms20);

    const uint64_t historyEndSample = m_historyStartSample +
                                      static_cast<uint64_t>(m_processedHistory.size());
    const uint64_t preSamples = samplesFromSeconds(m_sampleRateHz,
                                                    scope2Config.packetPreAMs / 1000.0);
    const uint64_t windowSamples = std::max<uint64_t>(1,
        samplesFromSeconds(m_sampleRateHz, scope2Config.packetWindowMs / 1000.0));

    for (const EventPair& pair : m_eventPairs) {
        if (pair.packetNumber == 0 || pair.packetNumber <= m_lastCachedPacketNumber) {
            continue;
        }

        const uint64_t windowStart = pair.aSampleIndex > preSamples
            ? pair.aSampleIndex - preSamples
            : 0;
        const uint64_t windowEnd = windowStart + windowSamples;

        // Wait until the complete 20 ms packet is present.  This prevents the
        // retained Scope 2 history from permanently caching a zero-padded tail
        // when A/C occurred near the end of the current detector block.
        if (windowEnd > historyEndSample) {
            break;
        }

        BeatPacket packet = Builder::makePacketFromHistory(m_processedHistory,
                                                            m_historyStartSample,
                                                            pair,
                                                            pair.packetNumber,
                                                            pair.beatKind,
                                                            scope2Config);
        m_scope2PacketHistory.push_back(packet);
        m_lastCachedPacketNumber = pair.packetNumber;
    }

    // Thirty Tic plus thirty Toc packets are required by the largest preset.
    // Retain a small margin so the last eight complete raw sequences remain
    // available even when the cache begins on the second half of a pair.
    constexpr int kMaxScope2Packets = 72;
    if (m_scope2PacketHistory.size() > kMaxScope2Packets) {
        m_scope2PacketHistory.erase(m_scope2PacketHistory.begin(),
                                    m_scope2PacketHistory.end() - kMaxScope2Packets);
    }
}

void TimegrapherAdapter::clearStreamingHistory()
{
    m_processedHistory.clear();
    m_eventPairs.clear();
    m_scope2PacketHistory.clear();
    m_historyStartSample = 0;
    m_haveHistory = false;
    m_haveOpenA = false;
    m_openASample = 0;
    m_nextPacketNumber = 1;
    m_lastCachedPacketNumber = 0;
}

void TimegrapherAdapter::purgeOldHistory()
{
    if (!m_haveHistory || m_processedHistory.isEmpty()) {
        return;
    }

    const uint64_t keepSamples = samplesFromSeconds(m_sampleRateHz, std::max(1.0, m_options.maxHistorySeconds));
    if (static_cast<uint64_t>(m_processedHistory.size()) <= keepSamples) {
        return;
    }

    const uint64_t removeSamples64 = static_cast<uint64_t>(m_processedHistory.size()) - keepSamples;
    const qsizetype removeSamples = static_cast<qsizetype>(removeSamples64);
    m_processedHistory.erase(m_processedHistory.begin(), m_processedHistory.begin() + removeSamples);
    m_historyStartSample += removeSamples64;

    while (!m_eventPairs.isEmpty() && m_eventPairs.front().cSampleIndex < m_historyStartSample) {
        m_eventPairs.removeFirst();
    }

    if (m_haveOpenA && m_openASample < m_historyStartSample) {
        m_haveOpenA = false;
    }
}

bool TimegrapherAdapter::shouldBuildDisplay() const
{
    return m_eventPairs.size() >= m_options.minEventPairsForBuild &&
           m_newPairsSinceBuild >= m_options.buildEveryNewPairs;
}

void TimegrapherAdapter::markDisplayBuilt()
{
    m_newPairsSinceBuild = 0;
}

bool TimegrapherAdapter::buildDisplay(DisplayData* out, QString* errorMessage) const
{
    if (errorMessage) {
        errorMessage->clear();
    }

    if (!out) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("out DisplayData pointer is null");
        }
        return false;
    }

    if (m_eventPairs.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("not enough A/C event pairs yet");
        }
        return false;
    }

    Builder::Config cfg = m_options.buildConfig;
    cfg.sampleRateHz = m_sampleRateHz;
    cfg.firstPacketIsTic = m_options.firstPacketIsTic;

    *out = Builder::buildDisplay(m_processedHistory,
                                 m_historyStartSample,
                                 m_eventPairs,
                                 m_scope2PacketHistory,
                                 cfg);
    return true;
}

} // namespace AdvancedEventScope
