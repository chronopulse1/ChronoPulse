#include "BeatScopeTimegrapherAdapter.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace {
constexpr double kPi = 3.141592653589793238462643383279502884;

static int medianInt(QVector<int> values) {
    if (values.isEmpty()) return 0;
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}
}

void BeatScopeTimegrapherAdapter::setOptions(const Options& options) {
    m_options = options;
    if (m_options.minEventPairsForBuild < 4) m_options.minEventPairsForBuild = 4;
    if (m_options.buildEveryNewPairs < 1) m_options.buildEveryNewPairs = 1;
    if (m_options.maxHistorySeconds < 1.0) m_options.maxHistorySeconds = 1.0;
    if (m_options.minGoodPairsBeforeOutlierRejection < 2) m_options.minGoodPairsBeforeOutlierRejection = 2;
    if (m_options.maxPulseRelativeDeviation < 0.05) m_options.maxPulseRelativeDeviation = 0.05;
    if (m_options.maxPulseDeviationMs < 0.25) m_options.maxPulseDeviationMs = 0.25;
    if (m_options.maxPulseDurationMs < 10.0) m_options.maxPulseDurationMs = 10.0;
    if (m_options.minPlausibleAmplitudeDegrees < 1.0) m_options.minPlausibleAmplitudeDegrees = 1.0;
    if (m_options.maxPlausibleAmplitudeDegrees <= m_options.minPlausibleAmplitudeDegrees) {
        m_options.maxPlausibleAmplitudeDegrees = m_options.minPlausibleAmplitudeDegrees + 1.0;
    }
    m_options.buildConfig.sampleRateHz = m_sampleRateHz;
}

void BeatScopeTimegrapherAdapter::reset(double sr) {
    m_sampleRateHz = (std::isfinite(sr) && sr > 0.0) ? sr : 48000.0;
    m_options.buildConfig.sampleRateHz = m_sampleRateHz;
    m_rectifiedHistory.clear();
    m_eventPairs.clear();
    m_historyStartSample = 0;
    m_haveHistory = false;
    m_haveOpenA = false;
    m_openASample = 0;
    m_newPairsSinceBuild = 0;

    m_detectorSynced = false;
    m_currentDetectedBph = 0;
    m_lastSyncedBph = 0;
    m_lastSyncStatus = TG_SYNC_NOT_SYNCED;
    if (m_bphOverrideOwnedByDetector) {
        m_options.buildConfig.bphOverride = 0.0;
        m_bphOverrideOwnedByDetector = false;
    }
    clearSyncChangeFlags();
}

void BeatScopeTimegrapherAdapter::setLiftAngleDegrees(double lift) {
    m_options.buildConfig.liftAngleDegrees = lift;
}

void BeatScopeTimegrapherAdapter::setBphOverride(double bph) {
    m_options.buildConfig.bphOverride = bph;
    m_bphOverrideOwnedByDetector = false;
}

void BeatScopeTimegrapherAdapter::clearBphOverride() {
    m_options.buildConfig.bphOverride = 0.0;
    m_bphOverrideOwnedByDetector = false;
}

void BeatScopeTimegrapherAdapter::clearSyncChangeFlags() {
    m_syncGainedSinceLastResult = false;
    m_syncLostSinceLastResult = false;
    m_bphChangedSinceLastResult = false;
}

uint64_t BeatScopeTimegrapherAdapter::roundedPrimarySample(const tg_event_t& e) {
    const double x = double(e.sample_index) + e.sub_sample_offset;
    return x <= 0.0 ? 0 : uint64_t(std::llround(x));
}

uint64_t BeatScopeTimegrapherAdapter::roundedCOnsetSample(const tg_event_t& e) {
    if (!e.onset_valid) return roundedPrimarySample(e);
    const double x = double(e.onset_sample_index) + e.onset_sub_sample_offset;
    return x <= 0.0 ? 0 : uint64_t(std::llround(x));
}

void BeatScopeTimegrapherAdapter::updateSyncAndBphFromResult(const tg_result_t& r) {
    clearSyncChangeFlags();

    const bool wasSynced = m_detectorSynced;
    const int oldBph = m_currentDetectedBph;
    const bool nowSynced = (r.sync_status == TG_SYNC_SYNCED && r.detected_bph > 0);

    m_lastSyncStatus = r.sync_status;

    if (nowSynced) {
        m_detectorSynced = true;
        m_currentDetectedBph = r.detected_bph;
        m_lastSyncedBph = r.detected_bph;

        m_syncGainedSinceLastResult = !wasSynced;
        m_bphChangedSinceLastResult = (!wasSynced || oldBph != r.detected_bph);

        if (m_options.useDetectedBphWhenSynced) {
            m_options.buildConfig.bphOverride = double(r.detected_bph);
            m_bphOverrideOwnedByDetector = true;
        }
        return;
    }

    m_detectorSynced = false;
    m_currentDetectedBph = 0;
    m_syncLostSinceLastResult = wasSynced;
    m_bphChangedSinceLastResult = false;

    if (m_options.clearDetectorBphOverrideOnSyncLost && m_bphOverrideOwnedByDetector) {
        m_options.buildConfig.bphOverride = 0.0;
        m_bphOverrideOwnedByDetector = false;
    }
}

bool BeatScopeTimegrapherAdapter::appendResult(const tg_result_t& r, QString* err) {
    if (r.processed_pcm_len > 0 && !r.processed_pcm) {
        if (err) *err = "processed_pcm_len > 0 but processed_pcm is null.";
        return false;
    }

    updateSyncAndBphFromResult(r);

    appendEnvelopeWindow(r.processed_pcm_start_sample,
                         r.processed_pcm,
                         qsizetype(r.processed_pcm_len));
    appendEvents(r.events, qsizetype(r.num_events));
    purgeOldHistory();

    /*
        If sync state or BPH changed, allow the UI to rebuild even if no new A/C
        pair arrived in this specific block. That updates footer metadata and
        the degree-scale lookup immediately.
    */
    if (m_syncGainedSinceLastResult || m_syncLostSinceLastResult || m_bphChangedSinceLastResult) {
        m_newPairsSinceBuild = std::max(m_newPairsSinceBuild, m_options.buildEveryNewPairs);
    }

    return true;
}

bool BeatScopeTimegrapherAdapter::shouldBuildDisplay() const {
    return m_eventPairs.size() >= m_options.minEventPairsForBuild &&
           m_newPairsSinceBuild >= m_options.buildEveryNewPairs;
}

void BeatScopeTimegrapherAdapter::markDisplayBuilt() {
    m_newPairsSinceBuild = 0;
}

void BeatScopeTimegrapherAdapter::appendEnvelopeWindow(uint64_t start,
                                                       const float* samples,
                                                       qsizetype count) {
    if (!samples || count <= 0) return;

    if (!m_haveHistory) {
        m_historyStartSample = start;
        m_haveHistory = true;
    } else {
        const uint64_t expected = m_historyStartSample + uint64_t(m_rectifiedHistory.size());
        if (start != expected) {
            m_rectifiedHistory.clear();
            m_eventPairs.clear();
            m_haveOpenA = false;
            m_newPairsSinceBuild = 0;
            m_historyStartSample = start;
        }
    }

    const qsizetype old = m_rectifiedHistory.size();
    m_rectifiedHistory.resize(old + count);
    for (qsizetype i = 0; i < count; ++i) m_rectifiedHistory[old + i] = samples[i];
}

void BeatScopeTimegrapherAdapter::appendEvents(const tg_event_t* events, qsizetype count) {
    if (!events || count <= 0) return;

    for (qsizetype i = 0; i < count; ++i) {
        const tg_event_t& ev = events[i];
        if (ev.type == TG_EVENT_A) {
            m_openASample = roundedPrimarySample(ev);
            m_haveOpenA = true;
        } else if (ev.type == TG_EVENT_C && m_haveOpenA) {
            const uint64_t c = m_options.useCOnsetWhenValid
                ? roundedCOnsetSample(ev)
                : roundedPrimarySample(ev);
            if (shouldAcceptEventPair(m_openASample, c)) {
                m_eventPairs.push_back({m_openASample, c});
                ++m_newPairsSinceBuild;
            }
            m_haveOpenA = false;
        }
    }
}

int BeatScopeTimegrapherAdapter::referencePulseSamplesForCandidate() const {
    if (m_eventPairs.isEmpty()) return 0;

    /*
        Prefer the same tic/toc parity when enough history exists.  Some
        watches and microphones produce slightly different tic and toc packet
        shapes, so comparing a tic only against recent tic pulses avoids false
        rejections.  Fall back to all accepted pairs during startup.
    */
    QVector<int> sameParity;
    QVector<int> allRecent;
    const int candidateParity = m_eventPairs.size() % 2;
    const int begin = std::max(0, int(m_eventPairs.size()) - 24);

    for (int i = begin; i < m_eventPairs.size(); ++i) {
        const auto& p = m_eventPairs[i];
        if (p.cSampleIndex <= p.aSampleIndex) continue;
        const uint64_t pulse64 = p.cSampleIndex - p.aSampleIndex;
        if (pulse64 > uint64_t(std::numeric_limits<int>::max())) continue;

        const int pulse = int(pulse64);
        allRecent.push_back(pulse);
        if ((i % 2) == candidateParity) sameParity.push_back(pulse);
    }

    if (sameParity.size() >= 4) return medianInt(sameParity);
    return medianInt(allRecent);
}

double BeatScopeTimegrapherAdapter::candidateAmplitudeDegrees(uint64_t aSample, uint64_t cSample) const {
    if (cSample <= aSample || m_sampleRateHz <= 0.0) return 0.0;

    double bph = m_options.buildConfig.bphOverride;
    if (bph <= 0.0 && m_eventPairs.size() >= 2) {
        QVector<int> beatIntervals;
        const int begin = std::max(0, int(m_eventPairs.size()) - 24);
        for (int i = begin; i + 1 < m_eventPairs.size(); ++i) {
            if (m_eventPairs[i + 1].aSampleIndex <= m_eventPairs[i].aSampleIndex) continue;
            const uint64_t delta64 = m_eventPairs[i + 1].aSampleIndex - m_eventPairs[i].aSampleIndex;
            if (delta64 <= uint64_t(std::numeric_limits<int>::max())) beatIntervals.push_back(int(delta64));
        }
        const int beatSamples = medianInt(beatIntervals);
        if (beatSamples > 0) {
            bph = 3600.0 * double(m_sampleRateHz) / double(beatSamples);
        }
    }

    if (bph <= 0.0 || m_options.buildConfig.liftAngleDegrees <= 0.0) return 0.0;

    const double t1Seconds = double(cSample - aSample) / double(m_sampleRateHz);
    const double angle = (kPi * t1Seconds) / (7200.0 / bph);
    const double sine = std::sin(angle);
    if (std::abs(sine) <= 1.0e-12) return 0.0;

    const double amplitude = 0.5 * m_options.buildConfig.liftAngleDegrees / sine;
    return std::isfinite(amplitude) ? amplitude : 0.0;
}

bool BeatScopeTimegrapherAdapter::shouldAcceptEventPair(uint64_t aSample, uint64_t cSample) const {
    if (cSample <= aSample) return false;

    const uint64_t pulseSamples64 = cSample - aSample;
    if (pulseSamples64 > uint64_t(std::numeric_limits<int>::max())) return false;
    const int pulseSamples = int(pulseSamples64);

    if (m_sampleRateHz > 0 && m_options.maxPulseDurationMs > 0.0) {
        const uint64_t maxPulseSamples = uint64_t(std::llround(m_options.maxPulseDurationMs
                                                              * double(m_sampleRateHz) / 1000.0));
        if (maxPulseSamples > 0 && pulseSamples64 > maxPulseSamples) return false;
    }

    const double amplitude = candidateAmplitudeDegrees(aSample, cSample);
    if (amplitude > 0.0) {
        if (amplitude < m_options.minPlausibleAmplitudeDegrees
            || amplitude > m_options.maxPlausibleAmplitudeDegrees) {
            return false;
        }
    }

    if (!m_options.rejectOutlierEventPairs
        || m_eventPairs.size() < m_options.minGoodPairsBeforeOutlierRejection) {
        return true;
    }

    const int referencePulse = referencePulseSamplesForCandidate();
    if (referencePulse <= 0) return true;

    const double fixedAllowanceSamples = m_options.maxPulseDeviationMs * double(m_sampleRateHz) / 1000.0;
    const double relativeAllowanceSamples = double(referencePulse) * m_options.maxPulseRelativeDeviation;
    const double allowed = std::max(fixedAllowanceSamples, relativeAllowanceSamples);
    const double delta = std::abs(double(pulseSamples - referencePulse));

    return delta <= allowed;
}

void BeatScopeTimegrapherAdapter::purgeOldHistory() {
    if (!m_haveHistory || m_sampleRateHz <= 0.0) return;

    const qsizetype maxSamples = qsizetype(std::llround(m_options.maxHistorySeconds * double(m_sampleRateHz)));
    if (maxSamples <= 0) return;

    if (m_rectifiedHistory.size() > maxSamples) {
        const qsizetype rem = m_rectifiedHistory.size() - maxSamples;
        m_rectifiedHistory.erase(m_rectifiedHistory.begin(), m_rectifiedHistory.begin() + rem);
        m_historyStartSample += uint64_t(rem);
    }

    qsizetype keep = 0;
    while (keep < m_eventPairs.size() &&
           (m_eventPairs[keep].aSampleIndex < m_historyStartSample ||
            m_eventPairs[keep].cSampleIndex < m_historyStartSample)) {
        ++keep;
    }
    if (keep > 0) m_eventPairs.erase(m_eventPairs.begin(), m_eventPairs.begin() + keep);
    if (m_haveOpenA && m_openASample < m_historyStartSample) m_haveOpenA = false;
}

QVector<BeatScopeEventPair> BeatScopeTimegrapherAdapter::localEventPairsForCurrentHistory() const {
    QVector<BeatScopeEventPair> local;
    if (!m_haveHistory || m_rectifiedHistory.isEmpty()) return local;

    const uint64_t end = m_historyStartSample + uint64_t(m_rectifiedHistory.size());
    for (const auto& p : m_eventPairs) {
        if (p.aSampleIndex < m_historyStartSample || p.cSampleIndex < m_historyStartSample ||
            p.aSampleIndex >= end || p.cSampleIndex >= end) continue;
        local.push_back({p.aSampleIndex - m_historyStartSample,
                         p.cSampleIndex - m_historyStartSample});
    }
    return local;
}

bool BeatScopeTimegrapherAdapter::buildDisplay(BeatScopeDisplayData* out, QString* err) const {
    if (!out) {
        if (err) *err = "Output pointer is null.";
        return false;
    }

    const auto pairs = localEventPairsForCurrentHistory();
    if (pairs.size() < m_options.minEventPairsForBuild) {
        if (err) *err = QString("Not enough A/C pairs yet. Have %1, need %2.")
            .arg(pairs.size()).arg(m_options.minEventPairsForBuild);
        return false;
    }

    BeatScopeBuildConfig cfg = m_options.buildConfig;
    cfg.sampleRateHz = m_sampleRateHz;
    return BeatScopeBuilder::build(m_rectifiedHistory, pairs, cfg, out, err);
}
