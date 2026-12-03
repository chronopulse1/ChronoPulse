#include "TgwSynth.h"
#include "TimeGrapher/Timegrapher.h"
#include "ChronoAnalytics.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace {

struct CaseResult {
    bool synced = false;
    int detectedBph = 0;
    int detectorA = 0;
    int acceptedA = 0;
    chrono::Result analytics;
};

CaseResult runCase(int bph, double seconds)
{
    constexpr double sampleRate = 48000.0;
    constexpr std::size_t blockSamples = 4800; // 100 ms, same streaming shape as the UI path.

    tgw_synth_config_t synthConfig;
    tgw_synth_realistic_config(&synthConfig);
    synthConfig.bph = static_cast<double>(bph);
    synthConfig.sample_rate = sampleRate;
    synthConfig.beat_error_ms = -0.5;
    synthConfig.amplitude_deg = 270.0;
    synthConfig.lift_angle_deg = 52.0;
    synthConfig.rate_error_s_per_day = 5.0;
    synthConfig.pcm_peak_amplitude = 0.40;

    char error[512] = {};
    if (!tgw_synth_validate_config(&synthConfig, error, sizeof(error))) {
        std::fprintf(stderr, "%d BPH simulator config failed: %s\n", bph, error);
        return {};
    }

    tgw_synth_t synth;
    if (!tgw_synth_init(&synth, &synthConfig, error, sizeof(error))) {
        std::fprintf(stderr, "%d BPH simulator init failed: %s\n", bph, error);
        return {};
    }

    tg_config_t detectorConfig;
    tg_config_default(&detectorConfig);
    detectorConfig.sample_rate = sampleRate;
    detectorConfig.bph_mode = TG_BPH_MODE_MANUAL;
    detectorConfig.manual_bph = bph;
    detectorConfig.suppress_pre_sync_events = 1;

    tg_context_t* detector = tg_init(&detectorConfig);
    if (!detector) {
        std::fprintf(stderr, "%d BPH detector init failed\n", bph);
        tgw_synth_destroy(&synth);
        return {};
    }

    chrono::ChronoAnalytics analytics;
    analytics.setSampleRate(sampleRate);
    analytics.setLiftAngle(52.0);
    chrono::Integration integration;
    integration.mode = chrono::IntegMode::Seconds;
    integration.value = 20.0;
    analytics.setIntegration(integration);

    std::vector<float> pcm(blockSamples);
    CaseResult result;
    const int blocks = static_cast<int>(std::ceil(seconds * sampleRate / blockSamples));

    for (int block = 0; block < blocks; ++block) {
        tgw_synth_fill(&synth, pcm.data(), pcm.size(), nullptr, 0);

        tg_result_t detectorResult;
        if (tg_process(detector, pcm.data(), pcm.size(), &detectorResult) != 0) {
            std::fprintf(stderr, "%d BPH detector processing failed\n", bph);
            break;
        }

        const bool haveSync = detectorResult.sync_status == TG_SYNC_SYNCED;
        if (haveSync) {
            result.synced = true;
            result.detectedBph = detectorResult.detected_bph;
        }

        analytics.setBph(haveSync ? detectorResult.detected_bph : 0);
        if (haveSync && detectorResult.measured_period_s > 0.0)
            analytics.setTrackedPeriod(detectorResult.measured_period_s);

        for (std::size_t i = 0; i < detectorResult.num_events; ++i) {
            const tg_event_t& event = detectorResult.events[i];
            const double sampleTime = static_cast<double>(event.sample_index)
                                    + event.sub_sample_offset;
            if (event.type == TG_EVENT_A) {
                ++result.detectorA;
                if (analytics.onA(sampleTime))
                    ++result.acceptedA;
            } else if (event.type == TG_EVENT_C) {
                analytics.onC(sampleTime);
            }
        }
    }

    result.analytics = analytics.result();
    tg_destroy(detector);
    tgw_synth_destroy(&synth);
    return result;
}

bool verifyCase(int bph, double seconds)
{
    const CaseResult result = runCase(bph, seconds);
    const bool enoughAccepted = result.detectorA > 0
        && result.acceptedA >= static_cast<int>(0.80 * result.detectorA);
    const bool rateCorrect = std::fabs(result.analytics.rate - 5.0) < 1.5;
    const bool beatErrorCorrect = std::fabs(result.analytics.beat_err_ms - 0.5) < 0.20;
    const bool amplitudePlausible = result.analytics.amplitude_deg > 230.0
                                 && result.analytics.amplitude_deg < 310.0;

    const bool passed = result.synced
        && result.detectedBph == bph
        && enoughAccepted
        && result.analytics.valid
        && result.analytics.full_window
        && !result.analytics.rate_warming
        && rateCorrect
        && beatErrorCorrect
        && amplitudePlausible;

    std::printf("%s: %d BPH sync=%d detected=%d A=%d accepted=%d valid=%d "
                "full=%d warming=%d rate=%+.3f beat=%.3f amp=%.1f\n",
                passed ? "PASS" : "FAIL",
                bph,
                result.synced ? 1 : 0,
                result.detectedBph,
                result.detectorA,
                result.acceptedA,
                result.analytics.valid ? 1 : 0,
                result.analytics.full_window ? 1 : 0,
                result.analytics.rate_warming ? 1 : 0,
                result.analytics.rate,
                result.analytics.beat_err_ms,
                result.analytics.amplitude_deg);
    return passed;
}

} // namespace

int main()
{
    bool passed = true;
    passed = verifyCase(3600, 45.0) && passed;
    passed = verifyCase(6000, 35.0) && passed;
    passed = verifyCase(7200, 35.0) && passed;
    passed = verifyCase(21600, 25.0) && passed;
    return passed ? 0 : 1;
}
