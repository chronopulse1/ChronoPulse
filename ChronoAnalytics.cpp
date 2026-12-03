// ChronoAnalytics.cpp -- watch timing analytics engine.  C++17, no Qt.
//
// THEORY OF OPERATION (read this before changing the math)
//
// The detector (libtimegrapher) emits two events per beat: an A event (the
// first/impulse pulse, precise in time) and a C event (the third pulse, used
// for amplitude). Beats alternate tic, toc, tic, toc. This engine consumes
// that A/C stream and produces rate, beat error and amplitude plus a quality
// block, integrated over a selectable window. The pipeline is:
//
//   1. INDEXING. Each accepted A event is given an integer beat index n,
//      derived from the inter-beat GAP (not a running counter, not an
//      absolute grid): step = round((t - t_prev)/P), n += step. This is
//      differential, so it tolerates large rate error (a +900 s/d watch
//      stretches a beat by ~1%, far from the 50% needed to misround) yet
//      still represents a genuine missed beat as step == 2. Parity (tic/toc)
//      is n & 1.
//
//   2. PHASE GATE. The predicted slot is shifted by the running beat-error
//      estimate (signed by anchor parity: +delta after a tic, -delta after a
//      toc), since a watch with beat error does not place its strokes on a
//      uniform-P grid. An event more than phase_tol of a period from that
//      shifted slot is rejected as off-grid noise (taps, handling). Rejected
//      events never become the anchor, so noise cannot shear the index. The
//      window is narrow, so tap rejection holds even at high BPH where a
//      uniform grid would reject the off-beat as noise. Until the first
//      beat-error estimate exists, a wider bootstrap tolerance seeds it. This
//      is the coarse, external-reference gate.
//
//   3. RATE. Within the window, tic beats and toc beats are fit separately by
//      least squares (timestamp vs index). The slope is the measured beat
//      period; rate = (P_nom - P_meas)/P_meas * 86400, gaining positive.
//      Note the denominator is the MEASURED period: rate is seconds gained
//      per real day. Each fit gets one MAD-gated refit (the fine gate) so a
//      single bad timestamp cannot lever the slope. Rate is NOT a mean of
//      per-beat instantaneous rates -- that telescopes to a two-point
//      estimate and does not improve with integration time; the LSQ slope
//      does. Combined rate = (rate_tic + rate_toc)/2.
//
//   4. BEAT ERROR and AMPLITUDE are per-beat quantities, integrated by
//      windowed MEDIAN (robust to dropouts), not mean. Amplitude is either
//      pooled (all beats) or paired (tic+toc fused per oscillation).
//
//   5. WINDOWING + HOLD. The window length comes from the caller per call
//      (no stateful resize). The result is reported invalid -- so the UI
//      holds -- when the window is noise-dominated, when sync is absent, or
//      (if a clock is supplied) when the newest beat is stale (watch stopped).
//
//   6. RESTART. History is cleared on sync loss, on a material BPH change
//      (different watch), and on a long gap (stale anchor), so a resumed or
//      swapped signal re-anchors cleanly instead of mixing eras in one window.
//
// The engine holds no timer and no thread; "stop" awareness is passive (a
// stale check against a caller-supplied clock). The active no-data watchdog
// lives in the Qt layer (MainWindow), by design.
#include "ChronoAnalytics.h"

#include <algorithm>
#include <cmath>

namespace chrono {
namespace {

// C++17 does not provide a standard pi constant; M_PI is not enabled by
// default in MSVC. Keep the same double value on every supported compiler.
constexpr double kPi = 3.14159265358979323846;

double median(std::vector<double>& v) {
    const std::size_t k = v.size();
    if (k == 0) return 0.0;
    auto mid = v.begin() + k/2;
    std::nth_element(v.begin(), mid, v.end());
    const double hi = *mid;
    if (k & 1) return hi;
    const double lo = *std::max_element(v.begin(), mid);
    return 0.5*(lo + hi);
}

constexpr double kFallbackDeviationBinWidth = 1.0;

bool validDeviationBinWidth(double width)
{
    return std::isfinite(width) && width > 0.0;
}

bool isCompleteDeviationResult(const Result& result)
{
    return result.valid
        && result.full_window
        && !result.rate_warming
        && std::isfinite(result.rate)
        && std::isfinite(result.amplitude_deg)
        && result.amplitude_deg > 0.0;
}

// Rebuilds the histogram with a wider bin width so both the existing range and
// the new sample fit within kDeviationMaxHistogramBins. Only histogram display
// resolution changes; the exact running statistics are maintained separately.
void rebinDeviationHistogram(DeviationStats& stats, double value)
{
    const long double oldWidth = stats.bin_width;
    const long double oldLo = stats.bin_lo;
    const long double oldHi = oldLo
        + oldWidth * static_cast<long double>(stats.bins.size());
    const long double valueLd = value;

    const long double rangeLo = std::min(oldLo, valueLd);
    // Add one old-width cell above the sample because histogram ranges are
    // half-open [lo, hi). This guarantees that a value equal to the upper edge
    // receives a valid bin after rebinning.
    const long double rangeHi = std::max(oldHi, valueLd + oldWidth);
    const long double span = std::max(oldWidth, rangeHi - rangeLo);

    long double factor = std::ceil(
        span / (oldWidth * static_cast<long double>(kDeviationMaxHistogramBins)));
    factor = std::max<long double>(1.0L, factor);

    long double newWidth = oldWidth * factor;
    std::size_t newCount = 0;
    for (;;)
    {
        const long double countLd = std::ceil(span / newWidth);
        if (std::isfinite(static_cast<double>(newWidth))
            && newWidth > 0.0L
            && countLd >= 1.0L
            && countLd <= static_cast<long double>(kDeviationMaxHistogramBins))
        {
            newCount = static_cast<std::size_t>(countLd);
            break;
        }

        // The initial estimate can be one bin short because of floating-point
        // rounding. Increase by the minimum whole factor needed and retry.
        const long double extra = std::max<long double>(
            2.0L,
            std::ceil(countLd
                      / static_cast<long double>(kDeviationMaxHistogramBins)));
        factor *= extra;
        newWidth = oldWidth * factor;
    }

    std::vector<int> rebinned(newCount, 0);
    for (std::size_t i = 0; i < stats.bins.size(); ++i)
    {
        const int count = stats.bins[i];
        if (count == 0)
            continue;

        const long double center = oldLo
            + (static_cast<long double>(i) + 0.5L) * oldWidth;
        long double indexLd = std::floor((center - rangeLo) / newWidth);
        indexLd = std::clamp<long double>(
            indexLd, 0.0L, static_cast<long double>(newCount - 1));
        rebinned[static_cast<std::size_t>(indexLd)] += count;
    }

    stats.bin_width = static_cast<double>(newWidth);
    stats.bin_lo = static_cast<double>(rangeLo);
    stats.bins.swap(rebinned);
}

void addDeviationHistogramCount(DeviationStats& stats, double value)
{
    if (!validDeviationBinWidth(stats.bin_width))
    {
        // Recover safely from an invalid caller-supplied width. Discarding the
        // unusable histogram is preferable to division by zero or an enormous
        // allocation; exact statistics remain valid.
        stats.bin_width = kFallbackDeviationBinWidth;
        stats.bin_lo = 0.0;
        stats.bins.clear();
    }

    if (stats.bins.empty())
    {
        const long double width = stats.bin_width;
        const long double lower = std::floor(
            static_cast<long double>(value) / width) * width;
        stats.bin_lo = static_cast<double>(lower);
        stats.bins.assign(1, 0);
    }

    const long double indexLd = std::floor(
        (static_cast<long double>(value)
         - static_cast<long double>(stats.bin_lo))
        / static_cast<long double>(stats.bin_width));

    if (stats.bins.size() <= kDeviationMaxHistogramBins
        && indexLd >= 0.0L
        && indexLd < static_cast<long double>(stats.bins.size()))
    {
        ++stats.bins[static_cast<std::size_t>(indexLd)];
        return;
    }

    if (indexLd < 0.0L)
    {
        const long double prependLd = -indexLd;
        const long double required = prependLd
            + static_cast<long double>(stats.bins.size());
        if (prependLd <= static_cast<long double>(kDeviationMaxHistogramBins)
            && required <= static_cast<long double>(kDeviationMaxHistogramBins))
        {
            const std::size_t prepend = static_cast<std::size_t>(prependLd);
            stats.bins.insert(stats.bins.begin(), prepend, 0);
            stats.bin_lo = static_cast<double>(
                static_cast<long double>(stats.bin_lo)
                - static_cast<long double>(prepend) * stats.bin_width);
            ++stats.bins.front();
            return;
        }
    }
    else
    {
        const long double required = indexLd + 1.0L;
        if (stats.bins.size() <= kDeviationMaxHistogramBins
            && required <= static_cast<long double>(kDeviationMaxHistogramBins))
        {
            const std::size_t index = static_cast<std::size_t>(indexLd);
            stats.bins.resize(index + 1, 0);
            ++stats.bins[index];
            return;
        }
    }

    rebinDeviationHistogram(stats, value);
    long double rebinnedIndex = std::floor(
        (static_cast<long double>(value)
         - static_cast<long double>(stats.bin_lo))
        / static_cast<long double>(stats.bin_width));
    rebinnedIndex = std::clamp<long double>(
        rebinnedIndex,
        0.0L,
        static_cast<long double>(stats.bins.size() - 1));
    ++stats.bins[static_cast<std::size_t>(rebinnedIndex)];
}

void linfit(const std::vector<double>& x, const std::vector<double>& y, int n,
            double& a, double& b, double& Sxx) {
    double sx=0, sy=0, sxx=0, sxy=0;
    for (int i=0;i<n;++i){ sx+=x[i]; sy+=y[i]; sxx+=x[i]*x[i]; sxy+=x[i]*y[i]; }
    Sxx = sxx - sx*sx/n;
    const double Sxy = sxy - sx*sy/n;
    b = (Sxx > 0.0) ? Sxy/Sxx : 0.0;
    a = sy/n - b*(sx/n);
}

struct Fit { double slope=0, resid_rms=0, Sxx=0; int n_used=0, n_rej=0; };

Fit robust_fit(std::vector<double>& x, std::vector<double>& y, double gate_k) {
    Fit f; int n = int(x.size());
    if (n < 2) { f.n_used = n; return f; }
    double a,b,Sxx; linfit(x,y,n,a,b,Sxx);
    if (n >= 4) {
        std::vector<double> res(n), tmp(n);
        for (int i=0;i<n;++i) res[i] = y[i]-(a+b*x[i]);
        tmp = res;
        const double med = median(tmp);
        for (int i=0;i<n;++i) tmp[i] = std::fabs(res[i]-med);
        const double sigma = 1.4826*median(tmp);
        if (sigma > 0.0) {
            int m=0;
            for (int i=0;i<n;++i)
                if (std::fabs(res[i]-med) <= gate_k*sigma) { x[m]=x[i]; y[m]=y[i]; ++m; }
            if (m>=2 && m<n) { f.n_rej=n-m; n=m; linfit(x,y,n,a,b,Sxx); }
        }
    }
    double ss=0; for (int i=0;i<n;++i){ const double r=y[i]-(a+b*x[i]); ss+=r*r; }
    f.slope=b; f.Sxx=Sxx; f.n_used=n;
    f.resid_rms = (n>2) ? std::sqrt(ss/(n-2)) : 0.0;
    return f;
}

} // namespace

double ChronoAnalytics::windowSecondsForVibrations(int vibrations, int bph) {
    if (bph <= 0) return 0.0;
    return double(vibrations) * (3600.0 / double(bph));   // beats * beat period
}

ChronoAnalytics::ChronoAnalytics(std::size_t capacity)
    : buf_(capacity ? capacity : 1), cap_(capacity ? capacity : 1) {}

void ChronoAnalytics::clearHistory() {
    head_ = 0; count_ = 0;
    last_n_ = 0; last_a_t_ = 0.0; have_last_ = false;
    have_pending_a_ = false;
    be_idx_ = 0; have_beat_err_ = false; pending_beat_err_ms_ = 0.0;
    have_phase_beat_err_ = false;
    be_signed_off_s_ = 0.0; be_par0_ = 0;
    noise_rejects_ = 0; noise_head_ = 0; noise_n_ = 0;
    newest_beat_t_ = 0.0;
}

void resetDeviationStats(DeviationStats& stats, double binWidth)
{
    stats = DeviationStats{};
    stats.bin_width = validDeviationBinWidth(binWidth)
        ? binWidth
        : kFallbackDeviationBinWidth;
}

void addDeviationSample(DeviationStats& stats, double value)
{
    if (!std::isfinite(value))
        return;

    // Welford running mean / population variance. These exact statistics do
    // not depend on the histogram bin width or any later rebinning.
    if (stats.n == 0)
    {
        stats.min = stats.max = stats.mean = value;
        stats.sigma = 0.0;
        stats.n = 1;
        stats.m2_ = 0.0;
    }
    else
    {
        ++stats.n;
        const double delta = value - stats.mean;
        stats.mean += delta / static_cast<double>(stats.n);
        stats.m2_ += delta * (value - stats.mean);
        stats.sigma = std::sqrt(
            stats.m2_ / static_cast<double>(stats.n));
        stats.min = std::min(stats.min, value);
        stats.max = std::max(stats.max, value);
    }
    stats.current = value;
    stats.has_current = true;

    addDeviationHistogramCount(stats, value);
}

void ChronoAnalytics::invalidateIntegrationWindow() {
    clearHistory();
    tracked_period_ = 0.0; // reacquisition must supply a fresh PLL estimate
}

void ChronoAnalytics::reset() {
    clearHistory();
    bph_valid_ = false; bph_ = 0;
    resetDeviationStats(dev_rate_, dev_rate_.bin_width);
    resetDeviationStats(dev_amp_, dev_amp_.bin_width);
}

void ChronoAnalytics::recordSample(const Result& r) {
    // Deviation statistics describe complete measurements, not provisional
    // startup estimates. Requiring both a full integration window and a
    // settled rate fit also keeps amplitude aligned with the same measurement
    // interval instead of admitting its earlier partial-window values.
    if (!isCompleteDeviationResult(r))
        return;

    addDeviationSample(dev_rate_, r.rate);
    addDeviationSample(dev_amp_, r.amplitude_deg);
}

void ChronoAnalytics::updateDeviationCurrent(const Result& r) {
    // Use the same completeness contract as recordSample(). The marker may be
    // newer than the 4 Hz histogram sample and may therefore lie outside the
    // histogram's exact min/max range without changing those statistics.
    if (!isCompleteDeviationResult(r))
        return;

    dev_rate_.current = r.rate;
    dev_rate_.has_current = true;
    dev_amp_.current = r.amplitude_deg;
    dev_amp_.has_current = true;
}

double ChronoAnalytics::beatPeriod(int bph) const {
    if (tracked_period_ > 0.0) return tracked_period_;   // detector PLL period
    return (bph > 0) ? 3600.0 / double(bph) : 0.0;        // nominal
}

const ChronoAnalytics::Beat& ChronoAnalytics::recent(int i) const {
    std::size_t idx = (head_ + cap_ - 1 - std::size_t(i)) % cap_;
    return buf_[idx];
}

void ChronoAnalytics::pushBeat(double t_s, std::int64_t n, int parity,
                               double beat_err_ms, double amp_deg) {
    Beat& b = buf_[head_];
    b.t = t_s; b.n = n; b.parity = parity;
    b.beat_err_ms = beat_err_ms; b.amp_deg = amp_deg;
    head_ = (head_ + 1) % cap_;
    if (count_ < cap_) ++count_;
    if (t_s > newest_beat_t_) newest_beat_t_ = t_s;
}

void ChronoAnalytics::noteNoise(double t_s) {
    ++noise_rejects_;
    noise_t_[noise_head_] = t_s;
    noise_head_ = (noise_head_ + 1) % kNoiseRing;
    if (noise_n_ < kNoiseRing) ++noise_n_;
}

int ChronoAnalytics::noiseInWindow(double t_from) const {
    int c = 0;
    for (int i = 0; i < noise_n_; ++i) if (noise_t_[i] >= t_from) ++c;
    return c;
}

bool ChronoAnalytics::requiresResetForBph(int bph) const {
    return bph > 0
        && bph_valid_
        && bph_ > 0
        && std::abs(bph - bph_) > bph_ * 2 / 100;
}

void ChronoAnalytics::setBphPreservingStatistics(int bph) {
    if (requiresResetForBph(bph)) {
        // Retain the observation's accumulated statistics, but never fit a
        // rate/amplitude window across different nominal beat grids.
        invalidateIntegrationWindow();
        bph_ = bph;
    } else {
        setBph(bph); // Existing initial-acquisition / no-sync / jitter rules.
    }
}

void ChronoAnalytics::setBph(int bph) {
    // Held as state; call once when BPH is known, again only on change.
    // bph <= 0 means sync lost for this block. Real captures lose lock for the
    // odd block constantly, so a momentary drop must NOT wipe the window (that
    // would blank the readout and the deviation stats, and make the badges
    // flicker green->grey->green with no warming). We therefore keep the last
    // good BPH and history through brief sync gaps; genuine loss is handled by
    // the application's no-data watchdog. ISO discards only its integration
    // window so that its acquisition origin and stored 0h remain intact. Only a materially different BPH (a different watch) restarts here.
    const bool have_bph = (bph > 0);
    if (!have_bph) {
        return;                              // transient drop: hold state, do not reset
    }
    if (!bph_valid_) {                        // first lock -> start fresh
        reset();
        bph_valid_ = true;
        bph_ = bph;
    } else {
        // Already locked. Restart only on a material BPH change (different watch
        // / re-estimate); a 2% band ignores +/-1 integer jitter on a stable lock.
        if (requiresResetForBph(bph)) {
            reset(); bph_valid_ = true;
        }
        bph_ = bph;
    }
}

bool ChronoAnalytics::onA(double a_event_samples) {
    if (!bph_valid_ || fs_ <= 0.0) return false;

    const double t = a_event_samples / fs_;
    const double P = beatPeriod(bph_);
    if (P <= 0.0) return false;

    // --- gap-based index with a predictive phase gate ---
    // Accept an event only if it lands near a predicted beat slot; reject
    // off-grid detections (tap/handling noise) so they never become the
    // anchor and shear the index. Rejected events do NOT update last_*.
    std::int64_t n;
    // Number of nominal beat slots advanced from the previous accepted A. A
    // value other than one breaks the three-A beat-error sequence because the
    // adjacent timestamp gaps no longer represent consecutive tic/toc strokes.
    std::int64_t acceptedStep = 0;
    if (!have_last_) {
        n = 0;
    } else {
        const double frac = (t - last_a_t_) / P;
        const std::int64_t step = static_cast<std::int64_t>(std::llround(frac));
        if (step > max_gap_beats_) {
            // Long gap: the anchor is stale (watch stopped/removed, or a
            // dropout). Re-anchor on THIS beat before the phase gate, so a
            // resumed signal at a new phase is not locked out by the old grid.
            clearHistory();
            n = 0;
        } else if (step < 1) {
            noteNoise(t); return false;                     // too close -> spurious
        } else {
            // Predict the slot the way a real escapement places it. The two
            // strokes per oscillation are not evenly spaced once the watch has
            // beat error: one half-gap runs long, the other short. A uniform-P
            // grid reads every off-beat as off-grid noise, and since the offset
            // is delta/P, the rejection bites once P shrinks -- at high BPH a
            // normal beat error exceeds the tolerance and every other beat is
            // thrown away (leaving only one parity, so resultWindow can never
            // form a tic/toc pair and outputs nothing).
            //
            // Instead, shift the predicted slot by the running SIGNED beat-error
            // offset. We cannot assume tic->toc is the long half: which physical
            // stroke is labelled parity 0 is just whichever the detector locked
            // first, so the asymmetry can fall either way relative to parity.
            // be_signed_off_s_ records the signed outgoing-gap offset measured
            // for a parity-0 beat; after a parity-1 beat the sign flips. The
            // offset cancels across an even step (whole oscillations), so it
            // applies only to odd steps. The window around the shifted slot
            // stays narrow (jitter only), so tap rejection holds at every BPH.
            const double be_off_frac = (have_phase_beat_err_ && P > 0.0)
                                     ? (be_signed_off_s_ / P) : 0.0;
            const std::int64_t anchor_parity = last_n_ & std::int64_t{1};
            const double parity_sign = (step & std::int64_t{1})
                                     ? (anchor_parity == 0 ? +1.0 : -1.0) : 0.0;
            const double pred_off = parity_sign * be_off_frac;

            // Until the first beat-error estimate exists the offset is unknown,
            // so run the relaxed bootstrap band to seed it; tighten afterwards.
            const double tol = have_phase_beat_err_ ? phase_tol_ : phase_boot_tol_;
            const double phase_err = frac - double(step) - pred_off;
            if (std::fabs(phase_err) > tol) { noteNoise(t); return false; }
            n = last_n_ + step;
            acceptedStep = step;
        }
    }
    last_n_ = n; last_a_t_ = t; have_last_ = true;

    // stash this A; the matching C completes the beat (amplitude)
    have_pending_a_ = true;
    pend_a_t_ = t; pend_a_n_ = n; pend_a_parity_ = int(n & std::int64_t{1});

    // --- beat error from 3 consecutive A's: |t1 - t2| / 2 ---
    // Also derive the SIGNED outgoing-gap offset, tagged to the parity of the
    // slot-0 beat, so the phase gate can place the predicted slot on the correct
    // side regardless of which stroke happens to anchor parity 0. The reported
    // beat error stays a magnitude; only the gate uses the sign.
    const int this_parity = int(n & std::int64_t{1});
    if (acceptedStep != 1)
    {
        // A missed beat (step > 1), first lock, or re-anchor invalidates the
        // in-progress three-timestamp calculation. A gap after a completed
        // estimate also invalidates that estimate for PHASE PREDICTION: if the
        // estimate was seeded from startup transients, keeping its offset can
        // reject every alternate real beat forever (most visible at low BPH).
        // Temporarily return to the wider bootstrap gate and rebuild the phase
        // offset from three consecutive beats. Keep the last completed beat-
        // error magnitude for display until the replacement estimate is ready.
        be_idx_ = 0;
        if (acceptedStep > 1)
        {
            have_phase_beat_err_ = false;
            be_signed_off_s_ = 0.0;
        }
    }
    if (be_idx_ == 0) be_par0_ = this_parity;
    be_times_[be_idx_++] = t;
    if (be_idx_ == 3) {
        const double t1 = be_times_[1] - be_times_[0];   // gap after slot-0 beat
        const double t2 = be_times_[2] - be_times_[1];   // gap after slot-1 beat
        pending_beat_err_ms_ = std::fabs((t1 - t2) / 2.0) * 1000.0;
        // (t1-t2)/2 is the offset of the gap that follows the slot-0 beat;
        // normalise it to "offset following a parity-0 beat".
        be_signed_off_s_ = 0.5 * (t1 - t2) * (be_par0_ == 0 ? 1.0 : -1.0);
        have_beat_err_ = true;
        have_phase_beat_err_ = true;
        be_times_[0] = be_times_[2];
        be_par0_ = this_parity;                          // slot 0 now holds latest A
        be_idx_ = 1;
    }
    return true;
}

void ChronoAnalytics::onC(double c_event_samples) {
    if (!bph_valid_ || !have_pending_a_ || fs_ <= 0.0) return;

    const double t = c_event_samples / fs_;
    const double t_ac = t - pend_a_t_;                 // first->third pulse
    const double T_osc = 7200.0 / double(bph_);        // full oscillation period

    double amp = 0.0;                                  // 0 = "not available"
    if (t_ac > 0.0 && T_osc > 0.0) {
        const double s = std::sin(kPi * t_ac / T_osc);
        if (s > 0.0) {
            const double a = 0.5 * lift_angle_ / s;
            if (std::isfinite(cfg_.amp_max_deg)
                && cfg_.amp_max_deg > 0.0
                && a > 0.0
                && a < cfg_.amp_max_deg)
            {
                amp = a;
            }
        }
    }
    const double be = have_beat_err_ ? pending_beat_err_ms_ : 0.0;
    pushBeat(pend_a_t_, pend_a_n_, pend_a_parity_, be, amp);
    have_pending_a_ = false;
}

Result ChronoAnalytics::resultWindow(double windowSeconds, const Config& cfg,
                               double now_seconds) const {
    Result out;
    out.chosen_window_s = windowSeconds;
    if (count_ < 2 || bph_valid_ == false || bph_ <= 0) return out;

    // Stale hold: if a wall/stream clock is supplied and the newest beat is
    // older than the stale timeout, the signal has stopped -> report invalid
    // so the UI holds (------) instead of a confident, frozen number.
    if (now_seconds > 0.0 && newest_beat_t_ > 0.0 &&
        (now_seconds - newest_beat_t_) > stale_secs_) {
        return out;
    }

    const double P = (bph_ > 0) ? 3600.0 / double(bph_) : 0.0;   // nominal beat period
    if (P <= 0.0) return out;

    int want = int(std::floor(windowSeconds / P + 0.5));         // beats in window
    if (want < 2) want = 2;
    out.full_window = (std::size_t(want) <= count_);
    if (std::size_t(want) > count_) want = int(count_);          // warm-up

    const std::int64_t n0 = recent(want - 1).n;
    const double t_from = recent(want - 1).t;   // window start time

    std::vector<double> xt, yt, xo, yo, be, amp;
    double pend_amp = -1.0; std::int64_t pend_n = -1;

    for (int i = want - 1; i >= 0; --i) {                        // oldest -> newest
        const Beat& b = recent(i);
        const double xn = double(b.n - n0);
        if (b.parity == 0) { xt.push_back(xn); yt.push_back(b.t); }
        else               { xo.push_back(xn); yo.push_back(b.t); }
        be.push_back(b.beat_err_ms);

        if (cfg.amp_mode == AmpMode::Pooled) {
            if (b.amp_deg > 0.0) amp.push_back(b.amp_deg);
        } else { // Paired: fuse tic(n even) with following toc(n+1)
            if (b.amp_deg <= 0.0)     pend_amp = -1.0;
            else if (b.parity == 0) { pend_amp = b.amp_deg; pend_n = b.n; }
            else {
                if (pend_amp > 0.0 && b.n == pend_n + 1)
                    amp.push_back(0.5 * (pend_amp + b.amp_deg));
                pend_amp = -1.0;
            }
        }
    }

    out.n_beats = want;
    if (xt.size() < 2 || xo.size() < 2) return out;

    // HOLD when the window is noise-dominated: if rejected (off-grid)
    // events in this time span rival the accepted beats, the signal is
    // unreliable -> report invalid so the UI holds rather than showing a
    // corrupted rate. (A real timegrapher freezes under heavy tapping.)
    out.noise_in_window = noiseInWindow(t_from);
    if (out.noise_in_window > int(0.5 * double(want))) { out.n_beats = want; return out; }

    const Fit ft = robust_fit(xt, yt, cfg.gate_k);
    const Fit fo = robust_fit(xo, yo, cfg.gate_k);

    // Rate in s/day = seconds gained per *real* day, referenced to the
    // MEASURED period: (P_nom - P_meas) / P_meas * 86400. Dividing by the
    // nominal period instead biases by ~R/86400 and is asymmetric in R.
    out.rate_tic = (ft.slope > 0.0) ? (P - ft.slope) / ft.slope * 86400.0 : 0.0;
    out.rate_toc = (fo.slope > 0.0) ? (P - fo.slope) / fo.slope * 86400.0 : 0.0;
    out.rate     = 0.5 * (out.rate_tic + out.rate_toc);

    // RATE WARM-UP FLAG (informational; the rate value is left intact for any
    // consumer that still wants it). A rate is a least-squares slope, so it
    // cannot be trusted until each parity fit holds enough points: with only 2
    // points the line is degenerate -- zero residual, so rate_sigma reads 0
    // while the slope itself is wild. That is the cold-start spike. Require
    // >= min_rate_fit_pts_ points per parity (default 4, i.e. >= 8 beats) before
    // the rate is considered settled. Count the points retained by each fit:
    // robust_fit compacts rejected inputs in place without resizing the vectors.
    // A rate trace should hold/skip while this is set; amplitude and beat error
    // are per-beat medians and stay valid.
    out.rate_warming = (ft.n_used < min_rate_fit_pts_ ||
                        fo.n_used < min_rate_fit_pts_);

    if (!be.empty()) out.beat_err_ms = std::fabs(median(be));

    if (!amp.empty()) {
        std::vector<double> tmp = amp;
        out.amplitude_deg = median(tmp);
        for (std::size_t k = 0; k < amp.size(); ++k)
            tmp[k] = std::fabs(amp[k] - out.amplitude_deg);
        out.amplitude_sigma = 1.4826 * median(tmp);
    }

    double se_t = (ft.Sxx > 0.0) ? ft.resid_rms/std::sqrt(ft.Sxx) : 0.0;
    double se_o = (fo.Sxx > 0.0) ? fo.resid_rms/std::sqrt(fo.Sxx) : 0.0;
    se_t = (ft.slope > 0.0) ? se_t / ft.slope * 86400.0 : 0.0;
    se_o = (fo.slope > 0.0) ? se_o / fo.slope * 86400.0 : 0.0;
    out.rate_sigma   = 0.5 * std::sqrt(se_t*se_t + se_o*se_o);
    out.resid_rms_us = 0.5 * (ft.resid_rms + fo.resid_rms) * 1.0e6;
    out.n_rejected   = ft.n_rej + fo.n_rej;
    out.valid = true;
    return out;
}

// Auto integration: return the SHORTEST window whose rate uncertainty
// (rate_sigma) meets target_sigma_sd, walking a ladder from responsive to
// stable. Falls back to the longest window if none qualifies. Result carries
// chosen_window_s so the UI can show which integration time was used.
// Single readout the display uses: dispatches on the configured integration
// mode and BPH, using the held Config. No window math or sigma at the caller.
// Changing the integration or BPH does not discard history; the next call
// shows immediately, with full_window=false until the new window fills.
Result ChronoAnalytics::result(double now_seconds) const {
    switch (integ_.mode) {
    case IntegMode::Auto:
        return resultAuto(integ_.auto_target_sd, cfg_, integ_.auto_min_window_s, now_seconds);
    case IntegMode::Vibrations: {
        const double w = windowSecondsForVibrations((int)integ_.value, bph_);
        return resultWindow(w, cfg_, now_seconds);
    }
    case IntegMode::Seconds:
    default:
        return resultWindow(integ_.value, cfg_, now_seconds);
    }
}

Result ChronoAnalytics::resultAuto(double target_sigma_sd, const Config& cfg,
                                   double min_window_s, double now_seconds) const {
    static const double ladder[] = { 2, 4, 6, 8, 10, 20, 30, 40, 50, 60, 120, 180, 240 };

    // Walk short -> long and prefer the first fully populated window that meets
    // the requested rate-sigma target. Measurement readiness is intentionally
    // independent of that outcome target: if no full window meets the target,
    // return the longest full window with full_window=true so callers know the
    // measurement itself is complete and may classify its quality separately.
    Result firstValid;
    Result longestFull;
    bool haveValid = false;
    bool haveFull = false;

    for (double w : ladder) {
        if (w < min_window_s) continue;

        Result r = resultWindow(w, cfg, now_seconds);
        if (!r.valid) continue;

        if (!haveValid) {
            firstValid = r;
            haveValid = true;
        }

        if (!r.full_window) continue;

        longestFull = r;
        haveFull = true;
        if (r.rate_sigma <= target_sigma_sd) return r;
    }

    if (haveFull) return longestFull;

    // At least one provisional result exists, but the minimum Auto window has
    // not filled yet. Preserve it for the readout while explicitly reporting
    // that the integration measurement is still incomplete.
    if (haveValid) {
        firstValid.full_window = false;
        return firstValid;
    }

    return Result{};
}

} // namespace chrono
