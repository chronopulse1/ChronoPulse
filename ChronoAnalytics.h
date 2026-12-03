// ChronoAnalytics.h -- drop-in analytics engine for ChronoPulse.
//
// Replaces the hand-rolled analytics in MainWindow (RlsTicRate, RlsTocRate,
// RollBeatError, RollAmplitude, and the TicTocBeatNumber index) with one
// object that consumes the detector's A/C events and exposes rate, beat
// error, amplitude and a quality block over a selectable integration window.
//
// What it adds over the current code:
//   - GAP-BASED beat indexing rounded against the tracked/nominal period:
//     survives missed/spurious beats AND high rate error (e.g. +900 s/d),
//     unlike both the push-counter (drop-fragile) and the absolute-grid
//     (drift-fragile) approaches.
//   - Robust rate: per-parity LSQ with a MAD-gated outlier refit.
//   - Robust beat error & amplitude: windowed median, not boxcar mean.
//   - Amplitude/beat-error windows COUPLED to the integration setting
//     (the current code leaves them fixed at 10 samples).
//   - A quality block: rate_sigma, residual RMS, gate rejections.
//
// Inputs match the existing call sites: sample-domain event times, BPH,
// and samples/sec. No Qt dependency. C++17.
#ifndef CHRONO_ANALYTICS_H
#define CHRONO_ANALYTICS_H

#include <vector>
#include <cstddef>
#include <cstdint>

namespace chrono {

enum class AmpMode {
    Pooled,   // median over all per-beat amplitudes (tic+toc together)
    Paired    // fuse tic+toc per oscillation, then median (current behavior)
};

struct Config {
    AmpMode amp_mode    = AmpMode::Paired;  // matches ChronoPulse today
    double  gate_k      = 3.0;              // rate residual gate (sigma_MAD)
    double  amp_max_deg  = 360.0;           // reject per-beat amp >= this
};

// Integration-time selection, held as engine state (set once / on change).
// The display does not pick windows or pass a sigma target per refresh; it
// configures this once and then calls the parameterless result().
enum class IntegMode {
    Seconds,      // fixed window of `value` seconds (2..240)
    Vibrations,   // `value` vibrations (beats); window = value * 3600/bph
    Auto          // shortest window >= auto_min_window_s whose
                  // rate_sigma <= auto_target_sd (floor keeps the rate calm)
};
struct Integration {
    IntegMode mode           = IntegMode::Seconds;
    double    value          = 20.0;   // seconds, or vibration count
    double    auto_target_sd = 1.0;    // Auto: rate_sigma target [s/day]
    double    auto_min_window_s = 10.0;// Auto: never integrate over less than
                                       // this many seconds, even if a shorter
                                       // window already meets the sigma target.
                                       // This is what keeps Auto from picking a
                                       // 2 s window (statistically valid but
                                       // visibly jumpy) -- it integrates over a
                                       // span comparable to a manual 10 s
                                       // selection, so the rate is calm at the
                                       // source. Tunable.
};

struct Result {
    bool   valid           = false;
    double rate            = 0.0;   // s/day, gaining positive
    double rate_tic        = 0.0;
    double rate_toc        = 0.0;
    double beat_err_ms     = 0.0;   // >= 0
    double amplitude_deg   = 0.0;
    double amplitude_sigma = 0.0;   // MAD scatter [deg]
    double rate_sigma      = 0.0;   // standard error of rate [s/day]
    double resid_rms_us    = 0.0;   // rate-fit residual RMS [us]
    int    n_rejected      = 0;
    int    noise_in_window = 0;   // off-grid events rejected within the window
    double chosen_window_s = 0.0; // integration window actually used [s]
    int    n_beats         = 0;
    bool   full_window     = false;
    bool   rate_warming    = false;  // too few retained points in either parity fit
};

// Cumulative statistics over a whole measurement period (since the last
// reset()), for the Deviation display. One sample is one per-window reading
// (the value the readout shows), recorded via recordSample(). Min/max/mean/
// sigma are computed exactly and online with Welford's algorithm -- no need to
// store every reading. The current marker may be refreshed more frequently via
// updateDeviationCurrent() and is not part of those cumulative statistics. The
// histogram has a fixed bin WIDTH and auto-extends its range as new samples
// arrive, so it never clips and needs no preset range.
struct DeviationStats {
    long   n        = 0;       // number of readings recorded
    double min      = 0.0;
    double max      = 0.0;
    double mean     = 0.0;     // running mean
    double sigma    = 0.0;     // population standard deviation of the readings
    double current  = 0.0;     // latest complete reading (the live marker line)
    bool   has_current = false;

    // Histogram: bins[i] counts readings in [bin_lo + i*bin_width,
    // bin_lo + (i+1)*bin_width). bin_lo is the lower edge of bin 0.
    double bin_width = 1.0;
    double bin_lo    = 0.0;
    std::vector<int> bins;

    double m2_ = 0.0;          // Welford sum of squared deltas (internal)
};

// Deviation histogram resolution.  These deliberately use finer bins than the
// earlier 0.3 s/day and 1.1 degree settings so a normal, stable watch still
// produces a useful distribution instead of only a handful of broad bars.
inline constexpr double kDeviationRateBinWidth = 0.02;
inline constexpr double kDeviationAmplitudeBinWidth = 0.10;

// Hard ceiling for the underlying histogram storage. If an extreme outlier
// would require more bins, the histogram is automatically rebinned to a wider
// bin width while the exact Welford min/max/mean/sigma values remain unchanged.
inline constexpr std::size_t kDeviationMaxHistogramBins = 4096;

// Shared by the live engine and stored-position reconstruction so both
// Deviation views use exactly the same Welford statistics and histogram math.
void resetDeviationStats(DeviationStats& stats, double binWidth);
void addDeviationSample(DeviationStats& stats, double value);

class ChronoAnalytics {
public:
    explicit ChronoAnalytics(std::size_t capacity = 8192);

    // --- configuration ---
    void setSampleRate(double fs)        { fs_ = fs; }
    void setLiftAngle(double deg)        { lift_angle_ = deg; }

    // Amplitude mode / fit gate, held as state. Set once (or when a user
    // control changes it); result() uses it. Defaults match ChronoPulse.
    void setConfig(const Config& cfg)    { cfg_ = cfg; }
    Config config() const                { return cfg_; }

    // Integration-time selection, held as state. Set once / on change; the
    // parameterless result() reads it. Changing it does NOT discard history:
    // the next result() shows immediately with whatever beats fall in the new
    // window, reporting full_window=false until that window has filled.
    void setIntegration(const Integration& spec) { integ_ = spec; }
    Integration integration() const      { return integ_; }

    // Beat rate / sync, held as state. Call once as soon as BPH is known, and
    // again only when it changes: bph > 0 means synced at that rate; bph <= 0
    // means sync lost. A material change (different watch) restarts cleanly.
    void setBph(int bph);
    // Opt-in for a continuous observation (currently Power Reserve only).
    // A material nominal change discards the integration/phase window and
    // tracked period, while retaining accumulated Deviation statistics.
    // The caller must mark its measurement gap and requalify accepted beats.
    // Ordinary setBph() keeps its existing full-reset behavior.
    void setBphPreservingStatistics(int bph);
    // Pure preflight used by the application to synchronize its database-backed
    // position capture before setBph() clears the analytics measurement epoch.
    // First lock and ordinary detector jitter do not require an epoch restart.
    bool requiresResetForBph(int bph) const;
    // Optional: feed r.measured_period_s from the detector for bulletproof
    // gap rounding. If unset (<=0), rounding uses the nominal 3600/BPH.
    void setTrackedPeriod(double sec)    { tracked_period_ = sec; }
    // Predictive phase gate: reject events whose phase differs from the
    // nearest predicted beat slot by more than this fraction of a period. The
    // slot is predicted with the running beat-error offset applied (see onA),
    // so this is a narrow jitter-only window centred on where the stroke
    // actually lands -- not a band stretched to reach an off-grid beat. Default
    // 0.10 rejects tap/handling noise hard while still passing real beats.
    // Raise toward 0.15 only if a genuinely sick watch is being rejected.
    void setPhaseTolerance(double frac)  { phase_tol_ = frac; }

    // Cold-start phase tolerance, used only until the first beat-error estimate
    // exists (3 accepted A's). Before that the slot offset cannot be predicted,
    // so the gate runs as a relaxed symmetric band wide enough to admit a real
    // beat-error offset and seed the estimate; it tightens to phase_tol_ once
    // the offset is known. Default 0.40 covers beat error up to ~0.40 of a
    // period (e.g. ~9.9 ms even at 43200 bph). Brief by construction.
    void setPhaseBootstrapTolerance(double frac) { phase_boot_tol_ = frac; }

    // Minimum retained points per parity fit before the rate is reported as settled
    // (rate_warming clears). Below this the slope is degenerate/untrustworthy
    // -- the cold-start spike. Default 4 (>= 8 beats). Floor of 2.
    void setMinRateFitPoints(int n) { min_rate_fit_pts_ = (n < 2) ? 2 : n; }

    // Running count of events rejected by the phase gate since reset
    // (a signal-health indicator: climbs while the watch is being tapped).
    std::int64_t noiseRejects() const    { return noise_rejects_; }
    // Restart if a gap larger than this many beats appears (stale anchor /
    // dropout). Default 8 ~= 1 s at 8 Hz; small enough that normal 1-2 beat
    // misses are still tolerated by the gap index.
    void setMaxGapBeats(std::int64_t beats) { max_gap_beats_ = beats; }
    // Stale-hold timeout: result() reports invalid if the newest beat is
    // older than this (requires a now_seconds clock). Default 1.0 s.
    void setStaleTimeout(double sec)     { stale_secs_ = sec; }

    // Discard only the current integration/phase history after signal loss.
    // Keep the established BPH and cumulative statistics; the caller owns the
    // run's elapsed clock and stored 0h reference. New results must warm up.
    void invalidateIntegrationWindow();
    void reset();   // clears history; keeps fs / lift angle

    // --- Deviation statistics (cumulative, since the last reset) -------------
    // Record one complete integration-window reading into the rate and
    // amplitude deviation statistics. Partial/warming results are ignored so
    // startup estimates can never widen the histogram or bias its statistics.
    // Call this at most once per newly completed measurement result.
    void recordSample(const Result& r);
    // Update only the live marker from the newest complete result. Histogram
    // statistics remain rate-limited by recordSample(), while this marker stays
    // consistent with stored reconstruction's latest-completed-reading marker.
    void updateDeviationCurrent(const Result& r);
    const DeviationStats& deviationRate()      const { return dev_rate_; }
    const DeviationStats& deviationAmplitude() const { return dev_amp_; }

    // --- event feed (sample-domain times, exactly like A_Event/C_Event) ---
    // Call once per detector event, in time order. BPH/sync is configured
    // separately via setBph(), so it is not passed here.
    // Returns true only when the A event passes the predictive phase gate and
    // advances the accepted beat timeline. Raw detector events rejected as
    // doubles or handling noise return false.
    bool onA(double a_event_samples);
    void onC(double c_event_samples);

    // --- readout ---
    // Single call the display uses: computes a result for the configured
    // integration mode and BPH, using the held Config. No mode knowledge,
    // window math or sigma target at the call site.
    // now_seconds (optional): current stream/wall time; if > 0 enables the
    // stale-hold (stop detection).
    Result result(double now_seconds = -1.0) const;

    // --- low-level primitives (used by result(); still available directly) ---
    // windowSeconds is an explicit integration window (for example 2 to 240 seconds).
    Result resultWindow(double windowSeconds, const Config& cfg = {},
                        double now_seconds = -1.0) const;

    // Auto integration: shortest window that is >= min_window_s and whose
    // rate_sigma <= target_sigma_sd. min_window_s is the floor that stops Auto
    // from picking a jumpy short window (0 = no floor; callers pass the spec's
    // auto_min_window_s). Falls back to the longest available if none qualify.
    Result resultAuto(double target_sigma_sd, const Config& cfg = {},
                      double min_window_s = 0.0,
                      double now_seconds = -1.0) const;

    static double windowSecondsForVibrations(int vibrations, int bph);

    // For keeping the tic/toc diagram plot consistent with the engine's
    // robust index (optional): parity/index of the most recent beat.
    std::int64_t lastBeatIndex() const { return have_last_ ? last_n_ : -1; }
    int  lastBeatParity() const { return have_last_ ? int(last_n_ & std::int64_t{1}) : -1; }

    // Index of the newest beat that has been completed by a matching C event
    // and committed to the analytics ring. Unlike lastBeatIndex(), this does
    // not advance on an A event whose amplitude is still pending.
    std::int64_t latestCompletedBeatIndex() const
    {
        return count_ > 0 ? recent(0).n : -1;
    }
    // The completed result's source time, independent of callback delivery
    // and of a newer A event whose matching C event is still pending.
    double latestCompletedBeatTimeSeconds() const
    {
        return count_ > 0 ? recent(0).t : -1.0;
    }
    // Time (seconds) of the last accepted beat, or -1. Lets the rate diagram
    // place rejected (tap) events differentially on the shared index axis.
    double lastBeatTimeSeconds() const { return have_last_ ? last_a_t_ : -1.0; }

private:
    struct Beat { double t; std::int64_t n; int parity; double beat_err_ms; double amp_deg; };

    const Beat& recent(int i) const;
    double beatPeriod(int bph) const;     // tracked if set, else 3600/bph
    void   pushBeat(double t_s, std::int64_t n, int parity, double beat_err_ms, double amp_deg);
    void   noteNoise(double t_s);
    int    noiseInWindow(double t_from) const;
    void   clearHistory();

    static constexpr int kNoiseRing = 1024;
    double noise_t_[kNoiseRing] = {};
    int    noise_head_ = 0;
    int    noise_n_ = 0;

    // ring
    std::vector<Beat> buf_;
    std::size_t cap_, head_ = 0, count_ = 0;

    // gap index state
    std::int64_t last_n_ = 0;
    double last_a_t_ = 0.0;
    bool   have_last_ = false;

    // pending A awaiting its C (for amplitude)
    bool   have_pending_a_ = false;
    double pend_a_t_ = 0.0;
    std::int64_t pend_a_n_ = 0;
    int    pend_a_parity_ = 0;

    // beat-error 3-tap (seconds)
    double be_times_[3] = {0,0,0};
    int    be_idx_ = 0;
    double pending_beat_err_ms_ = 0.0;
    bool   have_beat_err_ = false;        // completed magnitude available for reporting
    bool   have_phase_beat_err_ = false;  // offset is safe to use for phase prediction
    // Signed outgoing-gap offset for a parity-0 beat (seconds), and the parity
    // of the beat currently in be_times_[0]. Used by the phase gate to place the
    // predicted slot on the correct side of the uniform grid; the reported beat
    // error stays a magnitude.
    double be_signed_off_s_ = 0.0;
    int    be_par0_ = 0;

    // config / sync
    double fs_ = 48000.0;
    double lift_angle_ = 51.0;
    double tracked_period_ = 0.0;
    double phase_tol_ = 0.10;
    int    min_rate_fit_pts_ = 4;   // minimum retained points per parity to settle rate
    double phase_boot_tol_ = 0.40;
    std::int64_t max_gap_beats_ = 8;
    double stale_secs_ = 1.0;
    double newest_beat_t_ = 0.0;
    std::int64_t noise_rejects_ = 0;
    bool   bph_valid_ = false;
    int    bph_ = 0;
    Config      cfg_   = {};   // amplitude mode / gate (set via setConfig)
    Integration integ_ = {};   // integration selection (set via setIntegration)

    // Cumulative deviation stats (since reset).  Fine fixed-width bins keep the
    // histogram detailed while addDeviationSample() still auto-expands at both
    // ends, so no preset rate or amplitude range is required.
    DeviationStats dev_rate_ = [](){
        DeviationStats d;
        d.bin_width = kDeviationRateBinWidth;
        return d;
    }();
    DeviationStats dev_amp_ = [](){
        DeviationStats d;
        d.bin_width = kDeviationAmplitudeBinWidth;
        return d;
    }();
};

} // namespace chrono

#endif // CHRONO_ANALYTICS_H
