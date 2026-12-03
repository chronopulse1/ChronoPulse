/* Detector.cpp -- silence-based burst detector.
 *
 * See Detector.h for the full algorithm description and field-by-field
 * struct documentation. In brief:
 *
 *   1. An envelope sample in silence goes into a 256-slot ring buffer
 *      (one sample per ms); the 75th percentile of that buffer is the
 *      effective noise floor. This is robust to occasional spikes from
 *      microphone bumps or background noise.
 *
 *   2. The reference peak level is the median of the last 16 accepted
 *      burst peaks. Median (not mean) so a single anomalously loud or
 *      quiet beat doesn't move the working threshold.
 *
 *   3. Threshold = noise_floor + fraction * (ref_peak - noise_floor)
 *      with fractions 3% (onset), 2% (release), 20% (min-peak). The
 *      onset fraction is intentionally low because watch impulses
 *      have sharp leading edges -- we want to catch them as early as
 *      possible, then the higher min-peak fraction screens out
 *      anything that didn't actually rise into a real impulse.
 *
 *   4. State machine: SILENCE <-> BURST. Transitions gated by
 *      wall-clock time since previous burst ended (silence gate) and
 *      since current burst peak was seen (burst-end gate). This makes
 *      the detector robust to noisy envelopes that wobble across a
 *      threshold many times -- only sustained crossings count.
 *
 *   5. On accepted burst, emits A (onset-crossing time, linear
 *      interpolation between the sample below threshold and the first
 *      above) and C (peak time, parabolic interpolation across the
 *      maximum and its two neighbors). A is deferred until burst end
 *      because we need to know the burst's max amplitude before we
 *      can trust it to be a real beat (rejecting spurious crossings
 *      that never grew into a full impulse).
 *
 *   6. V5.2 C-search-skip: within an accepted burst, the C peak is
 *      sought only past a small skip window from burst start, so we
 *      don't mis-place C onto the A's own decay tail or onto an
 *      intermediate sub-impulse. The skip is 3% of the beat period
 *      once BPH is known, falling back to 3 ms pre-sync.
 *
 *   7. V5.4 C-onset detection: at burst-emission time, walk backward
 *      from the C peak in a small envelope ring buffer to find the
 *      half-height crossing on the C cluster's rising edge. Two
 *      safeguards keep the walk reliable: a minimum below-threshold
 *      dwell (so within-cluster ringing notches don't register as
 *      onsets) and a search bound (so the walk can't cross out of
 *      the C cluster into A territory). The result is attached to
 *      the emitted event in onset_* fields. Whether onset or peak is
 *      reported as the primary timing depends on c_placement mode
 *      handled in Timegrapher.cpp.
 *
 * V5.5: file renamed from detector.c to Detector.cpp; compiles under
 * C++17. No algorithmic change. The detector is plain procedural code
 * (no constructors, no exceptions, no STL) so the C->C++ rename is
 * essentially cosmetic at the source level.
 *
 * V5.6: regime-change detector. A new short ring (regime_peak_ring,
 * 8 entries) tracks recent burst peaks. When a new peak is >= 10x
 * the rolling minimum AND both are above 0.001, the detector sets
 * regime_reset_pending. The library reads-and-clears this flag via
 * tg_detector_consume_regime_reset and flushes adaptive state to
 * recover from polluted preludes (e.g. ambient noise before the
 * watch arrives on the microphone). One reset per second max via
 * an internal cooldown using total_samples + regime_last_reset_idx.
 *
 * V5.7: two additions to support output alignment in the library.
 * (1) tg_detector_process gains an optional onset_thr_series output
 * parameter that captures the per-sample onset threshold (the exact
 * value each envelope sample is tested against). (2) New function
 * tg_detector_get_release_watermark returns the smallest abs sample
 * index that could still produce a not-yet-emitted event -- equal to
 * burst_start_idx during a burst, total_samples otherwise. The
 * library uses this to release processed_pcm / onset_threshold_series
 * / events as one mutually-consistent window per call.
 *
 * V5.12: env_ring growth. The envelope-history ring (which the V5.4
 * C-onset backward walk reads) was a fixed 50 ms; at <= 14400 BPH the
 * post-sync emission delay (burst_end = 0.2 * period) exceeded it, so
 * the C peak's neighbourhood was overwritten before the walk ran and
 * onset detection silently failed on every beat (clean fallback to
 * peak placement). tg_detector_set_min_silence and
 * tg_detector_set_c_onset_search_max now grow the ring via
 * env_ring_ensure (growth-only, order-preserving copy) so the walk
 * always has its data across the full supported BPH range.
 *
 * V5.13: quiet-watch registration. (1) Downward regime detection:
 * structured bursts rejected by min_peak (>= 10x noise, >= 25% of
 * the gate, >= 50 ms apart, height-consistent, six in a row) trip
 * the shared regime flush -- catches a quiet watch placed after
 * louder handling, which formerly latched the thresholds high
 * forever. (2) regime_trigger_peak: recorded at both trip sites so
 * the library-side flush can SEED the peak history and median cache
 * instead of clearing to empty (flush-to-zero collapsed min_peak to
 * the noise floor and caused a 1 s reset thrash loop on quiet
 * watches). See design.md 3.7.
 *
 * V5.14: phase-gated C selection. When the library supplies an
 * expected A->C offset (post-lock), the C pick prefers an impulse
 * cluster near the expected phase over a merely-louder impulse
 * elsewhere in the burst -- fixing misplaced C on multi-impulse
 * watches (a loud middle impulse winning the raw max). Mechanical
 * window search only; the expectation (seed, EMA, re-anchor) is
 * maintained library-side. See design.md 3.8.
 */
#include "Detector.h"

/* ---- V5.16 A-onset revision tunables ------------------------------
 *
 * A noise-led burst is one whose envelope never rose meaningfully in
 * its opening samples: real ticks put their A impulse at the very
 * front, so an opening this quiet means the burst was started by
 * low-level texture (scrape, hum, gear noise) that bridged into the
 * real tick. The recorded onset is then noise, not the tick, and the
 * A is re-placed on the dominant impulse's rising edge. Observed in
 * the field on a 1 Hz clock: pre-beat scrape captured burst onsets
 * for ~8 s after lock, producing +/-100 ms A wobble ("snow" and wild
 * rate readings); with revision the A grid is exact to the sample.
 *
 * TG_AREV_PROBE_S      opening window probed for early energy.
 * TG_AREV_NOISELED_FRAC  the burst is noise-led if the probe never
 *   reached this fraction of the final burst max. NOTE (V5.18): this
 *   test alone does NOT separate texture from a genuinely quiet A.
 *   A field 21600 movement was measured with real A impulses at
 *   5.6-14.7% of the burst max -- overlapping the 5.5-7.1% measured
 *   for a clock's scrape texture. Height ratio is necessary but not
 *   sufficient; the decay test below is what actually decides.
 * TG_AREV_DECAY_S / TG_AREV_IMPULSIVE_RATIO / TG_AREV_LONG_LEAD_S /
 * TG_AREV_IMPULSIVE_RATIO_LONG   (V5.18) the opening is an IMPULSE --
 *   a real, merely faint, A that must be left alone -- if the
 *   envelope DECAY_S after the opening peak has STAYED DOWN by at
 *   least the applicable ratio. The distinction is transient versus
 *   sustained energy, not amplitude or timing. A tick's impulse is a
 *   single excitation: measured across six movements (~850 beats) it
 *   falls to 1/e within 0.42-1.62 ms (p10-p90) and is still down at
 *   3 ms. Sustained sources are not down at 3 ms, by either of two
 *   routes -- scrape texture never decays at all (93% of sampled
 *   windows never reach 1/e within 10 ms), while a tone decays fast
 *   at the sample level and comes straight back up, leaving the
 *   level at 3 ms near its own peak. Both fail for the same reason,
 *   energy still present, which is why the test reads the level at a
 *   fixed offset rather than a decay time. Measured ratios over the
 *   3 ms after the opening peak:
 *       quiet-but-real A (21600 movement)  1.90 - 13.62
 *       scrape texture   (1 Hz clock)      1.26 -  1.99
 *       tonal interference (7 kHz)         1.00 -  7.33 (median 1.14)
 *   (well-formed A's on six other movements median 2.6-9.6, so the
 *   faint-A population above is not unusually sharp.)
 *   Real A's and scrape overlap narrowly at 1.90-1.99, so this test
 *   alone cannot separate every case. Burst lead resolves exactly
 *   that overlap, being the one dimension where those two are far
 *   apart: 11-30 ms for the real A's above, 140-328 ms for scrape,
 *   because an impulse train is set by escapement mechanics while a
 *   texture bridge is admitted by min_silence (0.4 x period). So a
 *   lead beyond LONG_LEAD_S is independent evidence of bridging and
 *   raises the allowance to IMPULSIVE_RATIO_LONG. Interference-led
 *   bursts sit in the short-lead population and are governed by the
 *   strict ratio, which preserves ~93% of their corrections.
 *   Note the asymmetry of the two errors this balances: a missed
 *   revision leaves one beat's A on texture, while a false revision
 *   moves a good A onto the drop and destroys that beat's amplitude.
 * TG_AREV_WALK_FRAC    the revised onset is the backward crossing of
 *   this fraction of the burst max (low, to land at the foot of the
 *   rising edge rather than partway up it).
 * TG_AREV_BRIDGE_S / TG_AREV_BUMP_FRAC   after landing, look back up
 *   to BRIDGE_S for a leading bump >= BUMP_FRAC of the burst max
 *   (e.g. a clock's unlock precursor) and anchor on that bump's own
 *   leading edge instead -- so revised beats land on the same tick
 *   feature the natural (non-revised) path anchors, keeping one
 *   consistent timebase across detection-regime changes. */
#define TG_AREV_PROBE_S              0.010
#define TG_AREV_NOISELED_FRAC        0.15
#define TG_AREV_DECAY_S              0.003
#define TG_AREV_IMPULSIVE_RATIO      1.8
#define TG_AREV_LONG_LEAD_S          0.100
#define TG_AREV_IMPULSIVE_RATIO_LONG 2.5
#define TG_AREV_WALK_FRAC            0.10
#define TG_AREV_BRIDGE_S             0.100
#define TG_AREV_BUMP_FRAC            0.20
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

void tg_detector_reset(tg_detector_t *d) {
    d->in_burst              = 0;
    d->burst_start_idx       = 0;
    d->burst_start_time      = 0.0;
    d->burst_start_offset    = 0.0;
    d->burst_max             = 0.0;
    d->burst_max_idx         = 0;
    d->burst_max_y_minus1    = 0.0;
    d->burst_max_y_plus1     = 0.0;
    d->have_peak_plus1       = 0;
    /* V5.2 */
    d->c_have_peak           = 0;
    d->burst_c_max           = 0.0;
    d->burst_c_idx           = 0;
    d->burst_c_y_minus1      = 0.0;
    d->burst_c_y_plus1       = 0.0;
    d->c_have_peak_plus1     = 0;
    d->prev_sample           = 0.0;
    d->last_event_sample     = 0;
    d->total_samples         = 0;
    /* Start with a large virtual silence credit so the first real tick
     * isn't blocked by the silence gate. */
    d->silence_samples       = 1ULL << 30;

    /* V4.5: A-to-A counter starts large too so first real tick passes
     * the gate. The min_a_interval_samples *threshold* is preserved
     * (it's a config setting, not runtime state). */
    d->samples_since_last_a  = 1ULL << 30;

    /* Bootstrap fallbacks */
    d->noise_floor           = 1e-6;
    d->signal_ceiling        = 1e-4;

    /* Clear both history buffers and their caches */
    for (int i = 0; i < TG_PEAK_HISTORY_N; ++i)  d->peak_history[i]  = 0.0;
    d->peak_history_count    = 0;
    d->peak_history_head     = 0;
    d->median_peak_cache     = 0.0;
    for (int i = 0; i < TG_NOISE_HISTORY_N; ++i) d->noise_history[i] = 0.0;
    d->noise_history_count   = 0;
    d->noise_history_head    = 0;
    d->noise_last_sample_idx = 0;
    d->noise_percentile_cache = 0.0;

    /* V5.6: regime-change detector. Clear ring and reset state. The
     * last_reset_idx is NOT cleared here (it tracks history that lives
     * across resets to enforce cooldown). Use tg_detector_init for a
     * full wipe of the regime tracker too. */
    for (int i = 0; i < TG_REGIME_RING_N; ++i) d->regime_peak_ring[i] = 0.0;
    d->regime_peak_count    = 0;
    d->regime_peak_head     = 0;
    d->regime_reset_pending = 0;
    d->quiet_reject_streak = 0;
    d->quiet_reject_first_peak = 0.0;
    d->quiet_reject_last_idx = 0;
    d->regime_trigger_peak = 0.0;

    /* V5.4: clear envelope ring buffer (don't free; kept across resets). */
    if (d->env_ring && d->env_ring_capacity > 0) {
        for (size_t i = 0; i < d->env_ring_capacity; ++i) d->env_ring[i] = 0.0f;
    }
    d->env_ring_head        = 0;
    d->env_ring_newest_abs  = 0;
    d->env_ring_has_data    = 0;
}

void tg_detector_init(tg_detector_t *d, double fs) {
    d->fs = fs;

    /* EMA time constants used only for bootstrap fallbacks (until the
     * percentile and median buffers have enough samples). */
    d->noise_alpha = 1.0 - exp(-1.0 / (0.3 * fs));  /* tau 0.3 s */
    d->ceil_alpha  = 1.0 - exp(-1.0 / (1.5 * fs));  /* tau 1.5 s */

    d->warmup_samples = (uint64_t)(0.2 * fs);  /* skip first 200 ms */

    /* Pre-sync defaults:
     *   min_silence = 20 ms (minimum time between beats before lock)
     *   burst_end   = 10 ms (minimum time past peak before emitting C)
     * These get tightened once BPH is locked; see
     * tg_detector_set_min_silence(). */
    d->min_silence_samples = (uint64_t)(0.020 * fs);
    d->burst_end_samples   = (uint64_t)(0.010 * fs);

    /* Sample the envelope into the noise-percentile buffer once per ~1 ms
     * during silence. 256 slots -> ~250 ms of recent silence history. */
    d->noise_sample_interval = (uint64_t)(0.001 * fs);
    if (d->noise_sample_interval < 1) d->noise_sample_interval = 1;

    /* Default gate fractions. These are the scale-invariant knobs that
     * determine detection sensitivity. */
    d->onset_fraction    = 0.03;
    d->min_peak_fraction = 0.20;

    /* V4.5: A-to-A interval gate disabled at init / pre-sync. Library
     * sets it once BPH is known via tg_detector_set_min_a_interval. */
    d->min_a_interval_samples = 0;

    /* V5.2: C-search skip default. 3 ms covers the common multi-impulse
     * "first sub-impulse spike" cases while staying below physical
     * t_AC_min for any reasonable amplitude. Library may tighten this
     * with tg_detector_set_c_search_skip() once BPH is known. */
    d->c_search_skip_samples = (uint64_t)(0.003 * fs);
    d->c_expected_offset_samples = 0;   /* V5.14: disabled until lock */

    /* V5.4: C-onset detection defaults.
     * Search bound 5 ms pre-sync (library tightens to t_AC_min/2 once
     * BPH is known). Dwell 0.3 ms below half-height to skip
     * within-cluster ringing notches. */
    d->c_onset_search_max_samples = (uint64_t)(0.005 * fs);
    d->c_onset_dwell_samples      = (uint64_t)(0.0003 * fs);
    if (d->c_onset_dwell_samples < 2) d->c_onset_dwell_samples = 2;

    /* Allocate the recent-envelope ring buffer. Size to cover:
     *   - burst_end_samples (~25 ms post-peak before emit) — this
     *     is when find_c_onset runs, so peak is already that old
     *   - the backward search window itself (up to 5 ms)
     *   - margin for the burst's pre-peak portion
     *
     * 50 ms is the INITIAL size only (V5.12): it covers pre-sync
     * operation (fixed 20 ms silence gate -> 10 ms burst_end). Once
     * BPH locks, tg_detector_set_min_silence grows the ring via
     * env_ring_ensure to cover the period-dependent emission delay,
     * so the C-onset walk always has the C peak's neighbourhood
     * available even at 12000 BPH. Cost at the largest growth
     * (12000 BPH, 192 kHz): ~230 KB. */
    if (d->env_ring) {
        free(d->env_ring);
        d->env_ring = NULL;
    }
    d->env_ring_capacity = (size_t)(0.050 * fs);
    if (d->env_ring_capacity < 256) d->env_ring_capacity = 256;
    d->env_ring          = (float*)calloc(d->env_ring_capacity, sizeof(float));
    d->env_ring_head     = 0;
    d->env_ring_newest_abs = 0;
    d->env_ring_has_data   = 0;

    /* V5.6: regime-change detector. last_reset_idx is set once at init
     * to 0 (meaning "no reset has happened yet"). tg_detector_reset
     * does not clear this -- it persists across resets to enforce
     * the cooldown gate, so a reset can't be triggered again
     * immediately. */
    d->regime_last_reset_idx = 0;

    tg_detector_reset(d);
}

void tg_detector_destroy(tg_detector_t *d) {
    if (!d) return;
    if (d->env_ring) {
        free(d->env_ring);
        d->env_ring = NULL;
    }
    d->env_ring_capacity   = 0;
    d->env_ring_head       = 0;
    d->env_ring_newest_abs = 0;
    d->env_ring_has_data   = 0;
}

/* V5.12: grow the envelope-history ring, preserving contents.
 *
 * The ring must always cover the span between the OLDEST envelope
 * sample the C-onset walk can need and "now". The walk runs at
 * C-event emission time, which is burst_end_samples (= min_silence/2)
 * AFTER the C peak, and then walks up to c_onset_search_max_samples
 * (+ dwell) BACKWARD from that peak. With the pre-V5.12 fixed 50 ms
 * ring, any watch slower than 18000 BPH (period > 250 ms, burst_end
 * > 50 ms) had the C peak's neighbourhood overwritten before the walk
 * ran -- onset detection silently failed (onset_valid = 0, falling
 * back to peak placement) on 100%% of post-sync beats at 12000-14400
 * BPH. tg_detector_set_min_silence now grows the ring to fit.
 *
 * Growth only (never shrinks); contents are preserved oldest-to-
 * newest so env_ring_at() addressing stays exact across the resize. */
static int env_ring_ensure(tg_detector_t *d, size_t needed) {
    if (!d || needed <= d->env_ring_capacity) return 0;
    size_t new_cap = d->env_ring_capacity ? d->env_ring_capacity : 256;
    while (new_cap < needed) new_cap *= 2;
    float *nb = (float*)calloc(new_cap, sizeof(float));
    if (!nb) return -1;   /* keep old ring; onset may degrade, never crash */
    /* Copy existing samples oldest-to-newest into the new buffer's
     * front. The newest sample currently sits at (head-1) mod cap;
     * the ring holds up to env_ring_capacity valid samples (all of
     * them once has_data wraps; before that, head samples). We copy
     * the full capacity window -- slots never written are zero from
     * calloc-time and read as 0.0 which env_ring_at() would have
     * returned anyway for out-of-window ages. */
    size_t old_cap = d->env_ring_capacity;
    for (size_t age = 0; age < old_cap; ++age) {
        size_t newest_slot = (d->env_ring_head + old_cap - 1) % old_cap;
        size_t src = (newest_slot + old_cap - age) % old_cap;
        /* place so that the newest sample ends at index old_cap-1 in
         * the new buffer, ages increasing toward index 0 */
        nb[old_cap - 1 - age] = d->env_ring[src];
    }
    free(d->env_ring);
    d->env_ring          = nb;
    d->env_ring_capacity = new_cap;
    /* Newest sample now lives at index old_cap-1; head points at the
     * next write slot. env_ring_newest_abs is unchanged. */
    d->env_ring_head     = old_cap % new_cap;
    return 0;
}

void tg_detector_set_c_search_skip(tg_detector_t *d, double skip_s) {
    if (skip_s < 0.0) skip_s = 0.0;
    d->c_search_skip_samples = (uint64_t)(skip_s * d->fs);
}

void tg_detector_set_c_expected_offset(tg_detector_t *d, double offset_s) {
    if (!d) return;
    if (offset_s <= 0.0) { d->c_expected_offset_samples = 0; return; }
    d->c_expected_offset_samples = (uint64_t)(offset_s * d->fs);
}

void tg_detector_set_c_onset_search_max(tg_detector_t *d, double max_s) {
    if (!d) return;
    if (max_s < 0.0) max_s = 0.0;
    uint64_t s = (uint64_t)(max_s * d->fs);
    /* V5.12: try to grow the ring to fit the requested walk span
     * (plus the emission delay already configured). Only if growth
     * fails do we cap to the ring - the walk must never run off the
     * buffer's tail. */
    env_ring_ensure(d, (size_t)(d->min_silence_samples + s
                                + d->c_onset_dwell_samples + 64));
    if (s + d->c_onset_dwell_samples >= d->env_ring_capacity) {
        s = (d->env_ring_capacity > d->c_onset_dwell_samples + 1)
                ? (d->env_ring_capacity - d->c_onset_dwell_samples - 1)
                : 0;
    }
    d->c_onset_search_max_samples = s;
}

void tg_detector_set_c_onset_dwell(tg_detector_t *d, double dwell_s) {
    if (!d) return;
    if (dwell_s < 0.0) dwell_s = 0.0;
    uint64_t s = (uint64_t)(dwell_s * d->fs);
    if (s < 2) s = 2;
    d->c_onset_dwell_samples = s;
}

void tg_detector_set_min_silence(tg_detector_t *d, double min_silence_s) {
    uint64_t s = (uint64_t)(min_silence_s * d->fs);
    if (s < 2) s = 2;
    d->min_silence_samples = s;
    /* burst_end is half of min_silence: long enough to declare the tick
     * over, short enough that the next beat's A is always well outside. */
    d->burst_end_samples = s / 2;
    if (d->burst_end_samples < 2) d->burst_end_samples = 2;

    /* V5.12: the C-onset walk runs at emission time, burst_end samples
     * after the C peak, then walks back c_onset_search_max (+ dwell)
     * before the peak. The envelope-history ring must span that whole
     * reach or the walk reads overwritten data and onset detection
     * silently fails (this is exactly what happened at <= 14400 BPH
     * with the old fixed 50 ms ring: burst_end = 0.2 * period grew
     * past the ring). Use the full min_silence (2x burst_end) for
     * margin. Growth-only; failure keeps the old ring (onset may fall
     * back to peak on slow watches, but nothing breaks). */
    size_t need = (size_t)(s
                    + d->c_onset_search_max_samples
                    + d->c_onset_dwell_samples + 64);
    env_ring_ensure(d, need);
}

void tg_detector_set_min_a_interval(tg_detector_t *d, double min_a_s) {
    if (!d) return;
    if (min_a_s <= 0.0) {
        d->min_a_interval_samples = 0;  /* disable */
    } else {
        d->min_a_interval_samples = (uint64_t)(min_a_s * d->fs);
    }
}

static inline double parabolic_offset(double y_m1, double y_0, double y_p1) {
    double denom = (y_m1 - 2.0 * y_0 + y_p1);
    if (fabs(denom) < 1e-20) return 0.0;
    double off = 0.5 * (y_m1 - y_p1) / denom;
    if (off < -0.5) off = -0.5;
    if (off >  0.5) off =  0.5;
    return off;
}

/* V5.4: read the envelope sample at absolute index `abs` from the
 * ring buffer. The ring stores the most recent `env_ring_capacity`
 * samples ending at `env_ring_newest_abs` (the abs index of the last
 * sample written). Returns 0 if `abs` is out of range. */
static inline double env_ring_at(const tg_detector_t *d, uint64_t abs) {
    if (!d->env_ring || d->env_ring_capacity == 0) return 0.0;
    if (!d->env_ring_has_data)                     return 0.0;
    uint64_t newest_abs = d->env_ring_newest_abs;
    if (abs > newest_abs) return 0.0;
    uint64_t age = newest_abs - abs;
    if (age >= d->env_ring_capacity) return 0.0;
    /* The most-recent slot is at (head - 1) mod cap. */
    size_t newest_slot = (d->env_ring_head + d->env_ring_capacity - 1)
                            % d->env_ring_capacity;
    size_t idx = (newest_slot + d->env_ring_capacity - age)
                            % d->env_ring_capacity;
    return (double)d->env_ring[idx];
}

/* V5.4: find the C-cluster onset by walking backward from the C peak.
 *
 * Algorithm:
 *   threshold = 0.5 * c_peak_value
 *   walk backward up to search_max samples
 *     count consecutive samples with envelope < threshold
 *     when count >= dwell_samples, the onset is the last sample
 *       (in time) where envelope was >= threshold
 *
 * Returns 1 with onset_idx_out / onset_sub_off_out filled in on
 * success, 0 if onset wasn't found (envelope never dipped sufficiently
 * before peak, or search ran past the bound).
 *
 * onset_sub_off_out is a linear-interpolation refinement on the
 * threshold crossing, in [-0.5, +0.5].
 */
static int find_c_onset(const tg_detector_t *d,
                        uint64_t  c_peak_idx,
                        double    c_peak_value,
                        uint64_t *onset_idx_out,
                        double   *onset_sub_off_out)
{
    if (!d->env_ring || d->env_ring_capacity == 0) return 0;
    if (c_peak_idx == 0)                            return 0;

    double threshold = 0.5 * c_peak_value;
    if (threshold <= 0.0) return 0;

    uint64_t search_max = d->c_onset_search_max_samples;
    if (search_max == 0) return 0;

    /* Don't walk past where the burst started + skip window: that's
     * by definition before the C-search region. */
    uint64_t earliest_idx;
    {
        uint64_t skip_end = d->burst_start_idx + d->c_search_skip_samples;
        uint64_t window_lo = (c_peak_idx > search_max)
                                 ? (c_peak_idx - search_max) : 0;
        earliest_idx = (skip_end > window_lo) ? skip_end : window_lo;
    }
    /* Also bounded by what the ring buffer holds. */
    {
        uint64_t ring_oldest = (d->env_ring_newest_abs >= d->env_ring_capacity - 1)
                                   ? (d->env_ring_newest_abs - (d->env_ring_capacity - 1))
                                   : 0;
        if (earliest_idx < ring_oldest) earliest_idx = ring_oldest;
    }
    if (earliest_idx >= c_peak_idx) return 0;

    /* Walk back: i is the candidate sample index. Track consecutive
     * below-threshold samples. The "last >= threshold" tracker holds
     * the index of the most recent sample we've seen with env >= thr,
     * which becomes the onset boundary when dwell is reached. */
    uint64_t consecutive_below = 0;
    int      have_above        = 0;
    uint64_t last_above_idx    = 0;
    double   last_above_val    = 0.0;

    /* Start from one sample earlier than the peak (peak itself is
     * above threshold by construction). Walk down toward earliest_idx. */
    for (uint64_t i = c_peak_idx; i > earliest_idx; ) {
        --i;
        double v = env_ring_at(d, i);
        if (v >= threshold) {
            have_above        = 1;
            last_above_idx    = i;
            last_above_val    = v;
            consecutive_below = 0;
        } else {
            consecutive_below++;
            if (have_above && consecutive_below >= d->c_onset_dwell_samples) {
                /* Onset is the threshold crossing between the sample
                 * just before last_above_idx (env < thr) and
                 * last_above_idx (env >= thr). Linear interp on
                 * threshold-crossing. */
                double v_prev = (last_above_idx > 0)
                                    ? env_ring_at(d, last_above_idx - 1)
                                    : 0.0;
                double frac = 0.0;
                if (last_above_val > v_prev) {
                    /* monotonic rise across the crossing */
                    frac = (threshold - v_prev) / (last_above_val - v_prev);
                    if (frac < 0.0) frac = 0.0;
                    if (frac > 1.0) frac = 1.0;
                }
                /* sample_index convention: integer index just at or
                 * after the crossing; sub_off in [-0.5, +0.5]. */
                *onset_idx_out     = last_above_idx;
                *onset_sub_off_out = frac - 1.0;  /* in [-1, 0] */
                /* Renormalize to canonical [-0.5, +0.5] range by
                 * shifting integer index when fraction < -0.5. */
                if (*onset_sub_off_out < -0.5) {
                    *onset_sub_off_out += 1.0;
                    if (*onset_idx_out > 0) (*onset_idx_out)--;
                }
                return 1;
            }
        }
    }
    /* Reached the search bound without finding a clean dwell. */
    return 0;
}

/* Insertion-sort a small array in place. N <= 16 so this is fine. */
static void insertion_sort(double *a, int n) {
    for (int i = 1; i < n; ++i) {
        double x = a[i];
        int j = i - 1;
        while (j >= 0 && a[j] > x) { a[j+1] = a[j]; --j; }
        a[j+1] = x;
    }
}

/* Recompute cached median after inserting a peak. Called infrequently. */
static void update_median_cache(tg_detector_t *d) {
    int n = d->peak_history_count;
    if (n < 1) { d->median_peak_cache = 0.0; return; }
    double tmp[TG_PEAK_HISTORY_N];
    for (int i = 0; i < n; ++i) tmp[i] = d->peak_history[i];
    insertion_sort(tmp, n);
    if (n & 1) {
        d->median_peak_cache = tmp[n/2];
    } else {
        d->median_peak_cache = 0.5 * (tmp[n/2 - 1] + tmp[n/2]);
    }
}

/* V5.6: regime-change detector helpers.
 *
 * The regime ring tracks recent burst peak values. When a new peak
 * arrives that's at least TG_REGIME_RATIO (10x) larger than the
 * minimum of the ring, we conclude the acoustic regime has changed
 * (e.g. quiet ambient noise -> watch on microphone) and trip a
 * reset request. The library checks the reset_pending flag after
 * each detector_process and, if set, flushes adaptive state.
 *
 * Suppression gates:
 *   - Need >= 4 prior peaks in the ring before considering a trip
 *     (otherwise the first few peaks of a fresh stream would always
 *     trip on themselves).
 *   - Both old min and new peak must be above TG_REGIME_FLOOR
 *     (default 0.001). Below that we're comparing noise to noise.
 *   - Cooldown: TG_REGIME_COOLDOWN_S (1 s) between resets, tracked
 *     by sample-index distance. Stops consecutive loud impulses
 *     from each triggering their own reset and preventing sync
 *     from ever settling.
 */
static double regime_ring_min(const tg_detector_t *d) {
    if (d->regime_peak_count <= 0) return 0.0;
    double m = d->regime_peak_ring[0];
    for (int i = 1; i < d->regime_peak_count; ++i) {
        if (d->regime_peak_ring[i] < m) m = d->regime_peak_ring[i];
    }
    return m;
}

static void regime_push_peak(tg_detector_t *d, double peak, uint64_t abs_idx) {
    /* Check for regime trip BEFORE storing the new peak: we want to
     * compare against the prior baseline, not include the trigger in
     * the comparison. */
    if (d->regime_peak_count >= 4) {
        double prev_min = regime_ring_min(d);
        int above_floor = (peak       >= TG_REGIME_FLOOR &&
                           prev_min   >= TG_REGIME_FLOOR);
        int abs_floor_jump = (peak >= TG_REGIME_FLOOR &&
                              prev_min < TG_REGIME_FLOOR);
        /* Trip if both peaks are above the floor and the ratio is
         * large enough, OR if the new peak is above the floor and
         * the old min was below it (jump from noise to signal). */
        int ratio_ok = above_floor && (peak >= TG_REGIME_RATIO * prev_min);
        int trip = ratio_ok || abs_floor_jump;
        /* Apply cooldown: skip the trip if we recently reset. */
        if (trip && d->regime_last_reset_idx > 0) {
            uint64_t since = abs_idx - d->regime_last_reset_idx;
            uint64_t cooldown = (uint64_t)(TG_REGIME_COOLDOWN_S * d->fs);
            if (since < cooldown) trip = 0;
        }
        if (trip) {
            d->regime_reset_pending = 1;
            d->regime_last_reset_idx = abs_idx;
            d->regime_trigger_peak   = peak;   /* V5.13: seed source */
        }
    }
    /* Always store the new peak into the ring (regardless of trip). */
    d->regime_peak_ring[d->regime_peak_head] = peak;
    d->regime_peak_head = (d->regime_peak_head + 1) % TG_REGIME_RING_N;
    if (d->regime_peak_count < TG_REGIME_RING_N) d->regime_peak_count++;
}

/* Push a newly-observed peak into the ring buffer and refresh median.
 * V5.6: also feed the regime-change detector. */
static void push_peak(tg_detector_t *d, double peak, uint64_t abs_idx) {
    d->peak_history[d->peak_history_head] = peak;
    d->peak_history_head = (d->peak_history_head + 1) % TG_PEAK_HISTORY_N;
    if (d->peak_history_count < TG_PEAK_HISTORY_N) d->peak_history_count++;
    update_median_cache(d);
    regime_push_peak(d, peak, abs_idx);
}

/* Compute 75th percentile of noise_history using partial sort. */
static void update_noise_percentile_cache(tg_detector_t *d) {
    int n = d->noise_history_count;
    if (n < 1) { d->noise_percentile_cache = 0.0; return; }
    /* Copy & sort. N <= 256, O(N^2) insertion sort is fine (~65k ops
     * worst case, once per millisecond of silence). */
    double tmp[TG_NOISE_HISTORY_N];
    for (int i = 0; i < n; ++i) tmp[i] = d->noise_history[i];
    insertion_sort(tmp, n);
    /* 75th percentile index */
    int idx = (3 * (n - 1)) / 4;
    d->noise_percentile_cache = tmp[idx];
}

/* Record one downsampled silence-region envelope sample. Called at most
 * once per d->noise_sample_interval samples, only when not in_burst. */
static void push_noise_sample(tg_detector_t *d, double e) {
    d->noise_history[d->noise_history_head] = e;
    d->noise_history_head = (d->noise_history_head + 1) % TG_NOISE_HISTORY_N;
    if (d->noise_history_count < TG_NOISE_HISTORY_N) d->noise_history_count++;
    update_noise_percentile_cache(d);
}

/* Return the current "effective noise floor" for threshold computation.
 *
 * Bootstrap behavior: until we have at least 32 silence samples in the
 * history (~32 ms), fall back to the EMA-tracked min-like noise floor in
 * d->noise_floor. Once the percentile buffer has enough data, use the
 * 75th percentile instead -- this tracks the typical ambient level
 * between ticks rather than its minimum, so the onset threshold sits
 * ABOVE ambient noise instead of within it. */
static double effective_noise(const tg_detector_t *d) {
    if (d->noise_history_count < 32) {
        return d->noise_floor;
    }
    /* Floor the percentile at the EMA noise to avoid pathology if
     * history gets filled with zeros during warmup. */
    double p = d->noise_percentile_cache;
    double f = d->noise_floor;
    return (p > f) ? p : f;
}

/* Compute the current reference peak level used to derive thresholds.
 *
 * Phases:
 *   1. No peaks yet (count == 0):      use signal_ceiling (max-hold).
 *      Needed so initial thresholds are meaningful before any peak has
 *      been committed to history.
 *   2. Bootstrapping (count 1..3):     use max of peak_history.
 *      Avoids median-of-small-sample bias; still robust to single
 *      spurious-first-burst as we've accepted at most a few.
 *   3. Normal operation (count >= 4):  use median of peak_history.
 *      Robust to outliers and sparse-period drift.
 *
 * Always clamped to at least 10 * noise_floor so the threshold calc
 * doesn't collapse below the noise envelope. */
static double reference_peak(const tg_detector_t *d) {
    double floor_ref = 10.0 * d->noise_floor;
    double r;
    if (d->peak_history_count == 0) {
        r = d->signal_ceiling;
    } else if (d->peak_history_count < 4) {
        r = 0.0;
        for (int i = 0; i < d->peak_history_count; ++i) {
            if (d->peak_history[i] > r) r = d->peak_history[i];
        }
    } else {
        r = d->median_peak_cache;
    }
    return (r > floor_ref) ? r : floor_ref;
}

/* Compute the current thresholds from the noise floor and reference
 * peak. Used both inside the main loop and by the public getter. */
static void compute_thresholds(const tg_detector_t *d,
                               double *eff_noise,
                               double *ref_peak,
                               double *span,
                               double *onset_thr,
                               double *min_peak_thr)
{
    double n  = effective_noise(d);
    double r  = reference_peak(d);
    double sp = r - n;
    if (sp < n * 2.0) sp = n * 2.0;
    if (eff_noise)    *eff_noise    = n;
    if (ref_peak)     *ref_peak     = r;
    if (span)         *span         = sp;
    if (onset_thr)    *onset_thr    = n + d->onset_fraction    * sp;
    if (min_peak_thr) *min_peak_thr = n + d->min_peak_fraction * sp;
}

void tg_detector_get_thresholds(const tg_detector_t *d,
                                double *onset_thr,
                                double *min_peak_thr,
                                double *eff_noise,
                                double *ref_peak)
{
    compute_thresholds(d, eff_noise, ref_peak, NULL, onset_thr, min_peak_thr);
}

double tg_detector_get_onset_fraction(const tg_detector_t *d) {
    return d ? d->onset_fraction : 0.0;
}

double tg_detector_get_min_peak_fraction(const tg_detector_t *d) {
    return d ? d->min_peak_fraction : 0.0;
}

static double clamp_fraction(double f) {
    if (f < 0.001) f = 0.001;
    if (f > 0.9)   f = 0.9;
    return f;
}

void tg_detector_set_onset_fraction(tg_detector_t *d, double frac) {
    if (d) d->onset_fraction = clamp_fraction(frac);
}

void tg_detector_set_min_peak_fraction(tg_detector_t *d, double frac) {
    if (d) d->min_peak_fraction = clamp_fraction(frac);
}

size_t tg_detector_process(tg_detector_t *d,
                           const float *envelope, size_t n,
                           tg_raw_event_t *out_events,
                           size_t *out_count, size_t max_events,
                           float *onset_thr_series)
{
    size_t produced = 0;

    for (size_t i = 0; i < n; ++i) {
        double e = (double)envelope[i];
        uint64_t abs_idx = d->total_samples + i;

        /* V5.4: write current envelope sample into the ring buffer.
         * Used by the C-onset backward walk at burst-emission time. */
        if (d->env_ring && d->env_ring_capacity > 0) {
            d->env_ring[d->env_ring_head] = (float)e;
            d->env_ring_head = (d->env_ring_head + 1) % d->env_ring_capacity;
            d->env_ring_newest_abs = abs_idx;
            d->env_ring_has_data   = 1;
        }

        /* EMA-tracked noise floor: snap-down min-tracker, used only as
         * bootstrap fallback before the percentile buffer fills. */
        if (!d->in_burst) {
            if (e < d->noise_floor) {
                d->noise_floor = e;
            } else {
                d->noise_floor += d->noise_alpha * (e - d->noise_floor);
            }
            if (d->noise_floor < 1e-9) d->noise_floor = 1e-9;

            /* Record one silence sample per ~1ms into the noise percentile
             * history. These are our observations of the typical ambient
             * level between ticks. Only collected during silence so burst
             * energy doesn't leak in. */
            if (abs_idx >= d->noise_last_sample_idx + d->noise_sample_interval) {
                push_noise_sample(d, e);
                d->noise_last_sample_idx = abs_idx;
            }
        }

        /* Keep the legacy signal_ceiling updated (for diagnostics). */
        if (e > d->signal_ceiling) {
            d->signal_ceiling = e;
        } else {
            d->signal_ceiling += d->ceil_alpha * (e - d->signal_ceiling);
        }
        if (d->signal_ceiling < d->noise_floor * 3.0) {
            d->signal_ceiling = d->noise_floor * 3.0;
        }

        if (abs_idx < d->warmup_samples) {
            d->prev_sample = e;
            continue;
        }

        /* Thresholds anchored to median of recent peak heights.
         *
         * reference_peak() returns either:
         *   - 10 * noise_floor (no history yet)
         *   - 0.3 * recent_max (1..3 peaks: bootstrapping)
         *   - median of last N peaks (>=4 peaks: normal operation)
         *
         * Unlike the old max-hold ceiling, this is robust to both single
         * loud outliers (median doesn't move) and long quiet stretches
         * (median doesn't decay). After a loud bang, the onset threshold
         * stays anchored to the typical tick peak, not the bang, so
         * subsequent quieter real ticks still clear it. After a gap with
         * no ticks, the reference stays at the typical tick level so
         * background noise can't cross the onset threshold.
         *
         * Onset = 3% above effective_noise : catches true silence->signal.
         *         Because effective_noise is the 75th-percentile of recent
         *         silence samples (not the minimum), this sits ABOVE
         *         typical ambient noise instead of inside it. So 3% is
         *         enough headroom to catch real ticks reliably without
         *         tripping on background rumble.
         * Min-peak = 20% of dynamic range   : rejects noise bumps */
        double span, onset_thr;
        compute_thresholds(d, NULL, NULL, &span, &onset_thr, NULL);

        /* V5.7: per-sample onset-threshold capture. onset_thr is the
         * exact threshold this envelope sample is tested against
         * below, so writing it here gives the caller a curve aligned
         * 1:1 with the envelope. */
        if (onset_thr_series) onset_thr_series[i] = (float)onset_thr;

        /* Silence gate is now wall-clock based: time since the last burst
         * ended, not continuous-below-release count. The purpose of the
         * gate is "enough time has passed for this to be a new beat",
         * which is independent of whether the envelope has continuously
         * stayed below a threshold. On watches with long ring-down tails
         * (NH35) the envelope can hover near release_thr for many ms
         * after the impact, which would reset a count-based gate and
         * block the next legitimate tick.
         *
         * We increment silence_samples every sample we're NOT in a burst,
         * unconditionally -- it represents "samples since last burst
         * ended", i.e. time elapsed. */
        if (!d->in_burst) {
            d->silence_samples++;
        }
        /* V4.5: count wall-clock samples since last A onset, regardless
         * of in-burst state. Used to gate sub-impulses that arrive
         * inside a multi-impulse beat cluster. Saturate at a large
         * value to avoid overflow on long silent stretches. */
        if (d->samples_since_last_a < (1ULL << 60)) {
            d->samples_since_last_a++;
        }

        if (!d->in_burst) {
            /* Silence -> burst transition.
             * Two gates that must BOTH pass:
             *   1) silence_samples >= min_silence_samples
             *      (time since previous burst ended)
             *   2) samples_since_last_a >= min_a_interval_samples
             *      (time since previous A onset; V4.5 sub-impulse gate)
             *
             * Pre-sync min_a_interval_samples is 0 (gate disabled, so
             * BPH detection sees all candidate events). Once sync is
             * locked, the library sets this to ~70% of beat_period to
             * suppress sub-impulses inside multi-impulse beat clusters. */
            uint64_t min_silence_samples = d->min_silence_samples;
            if (e > onset_thr && d->prev_sample <= onset_thr &&
                d->silence_samples >= min_silence_samples &&
                d->samples_since_last_a >= d->min_a_interval_samples)
            {
                d->in_burst = 1;
                d->silence_samples = 0;
                /* NOTE: samples_since_last_a is NOT reset here. The
                 * burst may still fail the min-peak test at burst-end,
                 * in which case no A is emitted and the counter must
                 * not be reset. Reset happens after successful A emit. */

                /* Sub-sample crossing time: linear interpolation between
                 * prev_sample (below threshold) and current sample (above). */
                double frac = 0.0;
                double denom = e - d->prev_sample;
                if (denom > 1e-20) {
                    frac = (onset_thr - d->prev_sample) / denom;
                    if (frac < 0.0) frac = 0.0;
                    if (frac > 1.0) frac = 1.0;
                }
                /* Crossing is at time (abs_idx - 1 + frac). Encode as
                 * integer sample index + offset in [-0.5, +0.5]. */
                uint64_t idx = abs_idx - 1;
                double sub = frac;
                if (sub > 0.5) { idx += 1; sub -= 1.0; }
                d->burst_start_idx    = idx;
                d->burst_start_offset = sub;
                d->burst_start_time   = ((double)idx + sub) / d->fs;

                /* Reset burst max tracking (height check / fallback for C) */
                d->burst_max          = e;
                d->burst_max_idx      = abs_idx;
                d->burst_max_y_minus1 = d->prev_sample;
                d->have_peak_plus1    = 0;

                /* V5.2: reset C-peak tracker. C-peak only updates after
                 * c_search_skip_samples have elapsed since burst start. */
                d->c_have_peak        = 0;
                d->burst_c_max        = 0.0;
                d->burst_c_idx        = 0;
                d->c_have_peak_plus1  = 0;

                /* DON'T emit A yet -- defer until burst ends and we know
                 * the peak height. This lets us discard noise bumps that
                 * cross the low onset threshold but never reach a real
                 * peak. A is emitted at burst-end time using the saved
                 * burst_start_* fields. */
            }
        } else {
            /* Inside a burst. Track running max for the C event.
             *
             * Burst-end detection is WALL-CLOCK based: enough time since
             * the peak was observed. Wall-clock rather than "continuous
             * below release" because long ring-down tails oscillate
             * around release threshold without ever continuously staying
             * below for the required duration -- that would trap us
             * inside a burst indefinitely and miss all subsequent beats.
             * Once the peak has happened and enough time has passed, the
             * tick is effectively over. If a higher sample appears, the
             * peak is updated and the timer resets. */
            if (e > d->burst_max) {
                d->burst_max          = e;
                d->burst_max_idx      = abs_idx;
                d->burst_max_y_minus1 = d->prev_sample;
                d->have_peak_plus1    = 0;
            } else if (!d->have_peak_plus1 && abs_idx == d->burst_max_idx + 1) {
                d->burst_max_y_plus1  = e;
                d->have_peak_plus1    = 1;
            }

            /* V5.2: independently track C-peak only past the skip
             * window (counted from burst start). burst_max may have
             * latched on a sub-impulse near burst start; the C-peak
             * tracker ignores those and finds the true C cluster
             * peak. */
            uint64_t samples_since_burst = abs_idx - d->burst_start_idx;
            if (samples_since_burst >= d->c_search_skip_samples) {
                if (!d->c_have_peak || e > d->burst_c_max) {
                    d->burst_c_max        = e;
                    d->burst_c_idx        = abs_idx;
                    d->burst_c_y_minus1   = d->prev_sample;
                    d->c_have_peak        = 1;
                    d->c_have_peak_plus1  = 0;
                } else if (!d->c_have_peak_plus1 && abs_idx == d->burst_c_idx + 1) {
                    d->burst_c_y_plus1    = e;
                    d->c_have_peak_plus1  = 1;
                }
            }

            uint64_t samples_since_peak = abs_idx - d->burst_max_idx;

            if (samples_since_peak >= d->burst_end_samples) {
                /* Minimum tick height: fraction of the dynamic range. A
                 * real tick's peak is typically at or near reference_peak,
                 * so 20% (default) is well below what we'd expect but well
                 * above any noise-bump that crossed the onset threshold.
                 * Adjustable via tg_detector_set_min_peak_fraction(). */
                double burst_min_peak = effective_noise(d) + d->min_peak_fraction * span;
                int is_real_tick = (d->burst_max >= burst_min_peak);

                if (is_real_tick) {
                    /* V5.16 (guard amended V5.18): A-onset revision for
                     * noise-led bursts.
                     * See the TG_AREV_* tunables at the top of this
                     * file for the mechanism and constants. Must run
                     * BEFORE the A event is constructed below, so the
                     * emitted A carries the revised onset. */
                    if (d->min_a_interval_samples > 0) {
                        uint64_t probe = (uint64_t)(TG_AREV_PROBE_S * d->fs);
                        double   probe_max = 0.0;
                        uint64_t probe_max_idx = d->burst_start_idx;
                        for (uint64_t probe_idx = d->burst_start_idx;
                             probe_idx < d->burst_start_idx + probe && probe_idx < abs_idx; ++probe_idx) {
                            double v = env_ring_at(d, probe_idx);
                            if (v > probe_max) { probe_max = v; probe_max_idx = probe_idx; }
                        }
                        /* Is the opening a transient (a real, faint A)
                         * or sustained energy? Compare the opening peak
                         * with the envelope a short time later: after a
                         * single impulse the level has stayed down;
                         * texture and tones are still present, whether
                         * because they never decayed or because they
                         * decayed and came back. See
                         * TG_AREV_IMPULSIVE_RATIO for the measured
                         * populations. */
                        int opening_is_impulse = 0;
                        {
                            uint64_t lead =
                                (d->burst_max_idx > d->burst_start_idx)
                                ? (d->burst_max_idx - d->burst_start_idx) : 0;
                            /* A long lead is independent evidence that
                             * the burst was bridged from texture, so
                             * allow a sharper opening before calling it
                             * a real A. */
                            double ratio =
                                (lead >= (uint64_t)(TG_AREV_LONG_LEAD_S * d->fs))
                                ? TG_AREV_IMPULSIVE_RATIO_LONG
                                : TG_AREV_IMPULSIVE_RATIO;
                            uint64_t q = probe_max_idx +
                                         (uint64_t)(TG_AREV_DECAY_S * d->fs);
                            if (q < abs_idx) {
                                double after = env_ring_at(d, q);
                                if (after <= 0.0 || probe_max >= ratio * after)
                                    opening_is_impulse = 1;
                            }
                        }
                        if (probe_max > 0.0 &&
                            !opening_is_impulse &&
                            probe_max < TG_AREV_NOISELED_FRAC * d->burst_max) {
                            double thr = TG_AREV_WALK_FRAC * d->burst_max;
                            uint64_t j = d->burst_max_idx;
                            while (j > d->burst_start_idx + 1 &&
                                   env_ring_at(d, j - 1) >= thr) j--;
                            /* Bridge to a leading bump (e.g. the unlock
                             * precursor of a clock tick): if a bump at
                             * >= 20% of the burst max exists within
                             * 100 ms before the landing, the dominant
                             * impulse is not the first feature of the
                             * tick -- anchor on the earlier bump's own
                             * leading edge instead, matching where the
                             * natural (non-revised) path would place A. */
                            {
                                uint64_t look = (uint64_t)(TG_AREV_BRIDGE_S * d->fs);
                                uint64_t lo = (j > look) ? (j - look) : 0;
                                if (lo < d->burst_start_idx) lo = d->burst_start_idx;
                                double bump_thr = TG_AREV_BUMP_FRAC * d->burst_max;
                                uint64_t bi = 0; double bv = 0.0;
                                for (uint64_t q = lo; q < j; ++q) {
                                    double v = env_ring_at(d, q);
                                    if (v >= bump_thr && v > bv) { bv = v; bi = q; }
                                }
                                if (bv > 0.0) {
                                    double bthr = TG_AREV_WALK_FRAC * bv;
                                    j = bi;
                                    while (j > d->burst_start_idx + 1 &&
                                           env_ring_at(d, j - 1) >= bthr) j--;
                                }
                            }
                            double v0 = env_ring_at(d, j - 1);
                            double v1 = env_ring_at(d, j);
                            double fr = (v1 > v0)
                                ? (TG_AREV_WALK_FRAC * d->burst_max - v0) / (v1 - v0)
                                : 0.0;
                            if (fr < 0.0) fr = 0.0;
                            if (fr > 1.0) fr = 1.0;
                            uint64_t ridx = j - 1;
                            double   rsub = fr;
                            if (rsub > 0.5) { ridx += 1; rsub -= 1.0; }
                            d->burst_start_idx    = ridx;
                            d->burst_start_offset = rsub;
                            d->burst_start_time   = ((double)ridx + rsub) / d->fs;
                        }
                    }
                    /* Emit A first (at burst start onset time) */
                    if (produced + *out_count < max_events) {
                        tg_raw_event_t *ev = &out_events[*out_count + produced];
                        ev->sample_index      = d->burst_start_idx;
                        ev->sub_sample_offset = d->burst_start_offset;
                        ev->time_seconds      = d->burst_start_time;
                        ev->peak_value        = (float)d->burst_max;
                        ev->is_onset          = 1;
                        /* V5.4: A events don't carry onset metadata
                         * (the A's primary timing already IS the onset). */
                        ev->onset_sample_index      = 0;
                        ev->onset_sub_sample_offset = 0.0;
                        ev->onset_time_seconds      = 0.0;
                        ev->onset_valid             = 0;
                        produced++;
                    }
                    /* V4.5: now that an A has actually been emitted,
                     * reset the A-to-A interval counter. Failed bursts
                     * (above) do NOT reset it -- they're noise that
                     * passed the onset gate but failed min-peak.
                     *
                     * BUG-FIX: the counter must measure A-to-A, not
                     * burst-end-to-next-A. We're at burst-end now (which
                     * is ~25 ms after the C peak, ~30 ms after the A
                     * onset for typical 28800 BPH). If we reset to 0
                     * here, the next A is gated by 0.7*period from
                     * THIS moment, which effectively requires
                     * (0.7 * period + ~30 ms) between A onsets. For
                     * watches with high beat error (alternating long
                     * and short A-to-A intervals), the short ones can
                     * be just barely too short -- the small first
                     * impulse gets missed and A is mis-placed at the
                     * tail or on the C onset.
                     *
                     * Correct: reset to (current - burst_start) so
                     * the counter reflects time since A onset. */
                    uint64_t burst_dur_samples = abs_idx - d->burst_start_idx;
                    d->samples_since_last_a = burst_dur_samples;
                    /* V5.2: pick C-peak (post-skip) if available; else
                     * fall back to burst_max for backward compat (very
                     * short bursts, or skip > burst duration). */
                    double   c_max_v;
                    uint64_t c_max_idx;
                    double   c_y_m1, c_y_p1;
                    int      c_have_p1;
                    if (d->c_have_peak) {
                        c_max_v   = d->burst_c_max;
                        c_max_idx = d->burst_c_idx;
                        c_y_m1    = d->burst_c_y_minus1;
                        c_y_p1    = d->burst_c_y_plus1;
                        c_have_p1 = d->c_have_peak_plus1;
                    } else {
                        c_max_v   = d->burst_max;
                        c_max_idx = d->burst_max_idx;
                        c_y_m1    = d->burst_max_y_minus1;
                        c_y_p1    = d->burst_max_y_plus1;
                        c_have_p1 = d->have_peak_plus1;
                    }

                    /* V5.14: phase-gated C selection. When the library
                     * has supplied an expected A->C offset (post-lock
                     * only), prefer an impulse cluster near the expected
                     * C phase over a merely-louder impulse elsewhere in
                     * the burst. This fixes misplaced C on multi-impulse
                     * watches (a loud middle impulse winning the raw
                     * max), which otherwise corrupts t_AC and can push C
                     * onto the search-skip boundary where the onset walk
                     * has no room. If the raw global max is already near
                     * the expected phase, nothing changes (byte-identical
                     * to pre-V5.14 on healthy beats). */
                    if (d->c_expected_offset_samples > 0 && d->c_have_peak) {
                        /* window = max(floor, frac * expected offset) */
                        uint64_t w = (uint64_t)(TG_CSEL_WINDOW_FLOOR_S * d->fs);
                        uint64_t w_frac = (uint64_t)(TG_CSEL_WINDOW_FRAC
                                          * (double)d->c_expected_offset_samples);
                        if (w_frac > w) w = w_frac;
                        uint64_t cur_off = (c_max_idx > d->burst_start_idx)
                                             ? (c_max_idx - d->burst_start_idx) : 0;
                        uint64_t dist = (cur_off > d->c_expected_offset_samples)
                                          ? (cur_off - d->c_expected_offset_samples)
                                          : (d->c_expected_offset_samples - cur_off);
                        if (dist > w) {
                            /* Raw max is outside the expected window.
                             * Search the envelope ring for the loudest
                             * sample inside [exp-w, exp+w], floored at the
                             * skip end. Take it only if >= the height
                             * fraction of the raw max (so we never pick
                             * floor noise merely for being in phase). */
                            uint64_t exp_idx = d->burst_start_idx
                                             + d->c_expected_offset_samples;
                            uint64_t lo = (exp_idx > w) ? (exp_idx - w) : 0;
                            uint64_t skip_end = d->burst_start_idx
                                              + d->c_search_skip_samples;
                            if (lo < skip_end) lo = skip_end;
                            uint64_t hi = exp_idx + w;
                            double   best_v = 0.0;
                            uint64_t best_i = 0;
                            int      found  = 0;
                            for (uint64_t candidate_idx = lo; candidate_idx <= hi; ++candidate_idx) {
                                double v = env_ring_at(d, candidate_idx);
                                if (v > best_v) { best_v = v; best_i = candidate_idx; found = 1; }
                            }
                            if (found && best_v >= TG_CSEL_HEIGHT_FRAC * c_max_v) {
                                c_max_idx = best_i;
                                c_max_v   = best_v;
                                c_y_m1    = env_ring_at(d, best_i - 1);
                                c_y_p1    = env_ring_at(d, best_i + 1);
                                c_have_p1 = 1;
                            }
                        }
                    }

                    /* Emit C (at burst peak, with parabolic interp) */
                    double sub_off = 0.0;
                    if (c_have_p1) {
                        sub_off = parabolic_offset(c_y_m1, c_max_v, c_y_p1);
                    }

                    /* V5.4: find C-cluster onset by walking back from the
                     * C peak in the recent envelope ring buffer. Always
                     * computed (cheap); the public-API layer chooses
                     * whether to promote it to primary timing or keep
                     * it as metadata. */
                    uint64_t onset_idx     = 0;
                    double   onset_sub_off = 0.0;
                    int      onset_valid   =
                        find_c_onset(d, c_max_idx, c_max_v,
                                     &onset_idx, &onset_sub_off);

                    if (produced + *out_count < max_events) {
                        tg_raw_event_t *ev = &out_events[*out_count + produced];
                        ev->sample_index      = c_max_idx;
                        ev->sub_sample_offset = sub_off;
                        ev->time_seconds      = ((double)c_max_idx + sub_off) / d->fs;
                        ev->peak_value        = (float)c_max_v;
                        ev->is_onset          = 0;
                        /* V5.4: onset metadata */
                        ev->onset_sample_index      = onset_idx;
                        ev->onset_sub_sample_offset = onset_sub_off;
                        ev->onset_time_seconds      =
                            onset_valid
                                ? ((double)onset_idx + onset_sub_off) / d->fs
                                : 0.0;
                        ev->onset_valid             = onset_valid;
                        produced++;
                    }
                    d->last_event_sample   = c_max_idx;
                    /* Credit the wall-clock time since peak toward the
                     * next silence gate. Use samples_since_peak (from
                     * burst_max_idx) -- this preserves V5.1 behavior
                     * for the silence-gate sizing, even when C is
                     * placed at a different (later) sample via the
                     * V5.2 skip mechanism. */
                    d->silence_samples     = samples_since_peak;
                    /* Record this real peak in the height history. Use
                     * burst_max (the loudest sample in the burst) so
                     * peak history reflects burst loudness independent
                     * of where C was placed. abs_idx for V5.6 regime
                     * detector is the current sample index. */
                    push_peak(d, d->burst_max, abs_idx);
                    /* V5.13: an accepted burst proves the thresholds
                     * fit the scene; clear the quiet-regime evidence. */
                    d->quiet_reject_streak     = 0;
                    d->quiet_reject_first_peak = 0.0;
                    d->quiet_reject_last_idx   = 0;
                } else {
                    /* Noise bump rejected - don't penalize next real tick
                     * by zeroing silence counter. Pretend the whole episode
                     * was quiet so the silence-gate is open for next onset.
                     * Do NOT add to peak history -- history should only
                     * contain real ticks. */
                    d->silence_samples = 1000000;

                    /* V5.13: downward regime detection. Count this
                     * rejection as quiet-regime evidence only if the
                     * burst passes discriminators that separate a
                     * gated-out watch from mic-floor texture:
                     *
                     *  - strength: >= 10x the noise floor AND >= 25% of
                     *    the min_peak gate that rejected it. A wrongly
                     *    gated watch sits just below min_peak; floor-
                     *    texture bumps hover just above the onset
                     *    threshold, far below min_peak.
                     *  - spacing: >= 50 ms since the last COUNTED
                     *    rejection. Real ticks are >= 83 ms apart even
                     *    at 43200 BPH; noise bumps cluster densely
                     *    inside one beat gap and must not rack up the
                     *    streak. Dense repeats are ignored (not counted,
                     *    not streak-breaking: ringing tails of one tick
                     *    shouldn't cancel its evidence).
                     *  - consistency: within 3x of the streak's anchor
                     *    height (ticks vary far less; noise far more).
                     *
                     * At TG_QUIET_REGIME_STREAK counted rejections, trip
                     * the shared V5.6 flush (same regime_reset_pending
                     * flag, same 1 s cooldown). The quiet watch's own
                     * ticks then re-teach ref_peak within a few beats.
                     * A weak rejection clears the streak: a genuinely
                     * gated-out watch produces consistently strong
                     * rejections beat after beat. */
                    double noise = effective_noise(d);
                    int strong = (d->burst_max >= 10.0 * noise) &&
                                 (d->burst_max >= 0.25 * burst_min_peak) &&
                                 (d->burst_max >= TG_REGIME_FLOOR * 0.1);
                    int spaced = (d->quiet_reject_last_idx == 0) ||
                                 ((double)(abs_idx - d->quiet_reject_last_idx)
                                      >= 0.050 * d->fs);
                    if (strong && !spaced) {
                        /* dense repeat of a strong burst: ignore. */
                    } else if (strong) {
                        d->quiet_reject_last_idx = abs_idx;
                        double anchor = d->quiet_reject_first_peak;
                        int consistent = (anchor > 0.0) &&
                                         (d->burst_max >= anchor / 3.0) &&
                                         (d->burst_max <= anchor * 3.0);
                        if (consistent) {
                            d->quiet_reject_streak++;
                        } else {
                            d->quiet_reject_streak     = 1;
                            d->quiet_reject_first_peak = d->burst_max;
                        }
                        if (d->quiet_reject_streak >= TG_QUIET_REGIME_STREAK) {
                            int cooldown_ok = 1;
                            if (d->regime_last_reset_idx > 0) {
                                uint64_t since = abs_idx - d->regime_last_reset_idx;
                                if ((double)since < 1.0 * d->fs) cooldown_ok = 0;
                            }
                            if (cooldown_ok) {
                                d->regime_reset_pending  = 1;
                                d->regime_last_reset_idx = abs_idx;
                                d->regime_trigger_peak   = d->burst_max;
                            }
                            d->quiet_reject_streak     = 0;
                            d->quiet_reject_first_peak = 0.0;
                            d->quiet_reject_last_idx   = 0;
                        }
                    } else {
                        d->quiet_reject_streak     = 0;
                        d->quiet_reject_first_peak = 0.0;
                        d->quiet_reject_last_idx   = 0;
                    }
                }
                d->in_burst          = 0;
            }
        }

        d->prev_sample = e;
    }

    d->total_samples += n;
    *out_count += produced;
    return produced;
}

/* V5.6: atomic read-and-clear of the regime reset flag. Called by
 * the library (Timegrapher.cpp) after each tg_detector_process to
 * see if the detector observed a regime change during that batch.
 * Returns 1 once per detected change; subsequent calls return 0
 * until the next change. */
int tg_detector_consume_regime_reset(tg_detector_t *d) {
    if (!d || !d->regime_reset_pending) return 0;
    d->regime_reset_pending = 0;
    d->quiet_reject_streak = 0;
    d->quiet_reject_first_peak = 0.0;
    d->quiet_reject_last_idx = 0;
    d->regime_trigger_peak = 0.0;
    return 1;
}

/* V5.7: smallest abs sample index that could still produce a not-yet-
 * emitted event. See declaration in Detector.h for the contract.
 *
 *   in_burst == 0  : no pending burst. A future burst's burst_start_idx
 *                    will be one less than the sample where its rising-
 *                    edge crossing is detected (the crossing is encoded
 *                    as integer + sub-sample-offset in [-0.5, +0.5),
 *                    and the integer is the BELOW-threshold sample).
 *                    So the next sample fed (currently total_samples)
 *                    could become burst_start_idx + 1 -- meaning the
 *                    burst's recorded start is the CURRENT total_samples - 1.
 *                    The most recent sample fed must therefore be held
 *                    back. Watermark = total_samples - 1 (clamped at 0).
 *
 *   in_burst != 0  : a burst is in progress. Its event will be stamped
 *                    at burst_start_idx (A events) or somewhere inside
 *                    [burst_start_idx, total_samples) (C events). The
 *                    smallest such index is burst_start_idx.
 *
 * Either way, every sample with abs index < watermark is past every
 * pending event the detector could emit. */
uint64_t tg_detector_get_release_watermark(const tg_detector_t *d) {
    if (!d) return 0;
    if (d->in_burst) return d->burst_start_idx;
    return d->total_samples > 0 ? d->total_samples - 1 : 0;
}
