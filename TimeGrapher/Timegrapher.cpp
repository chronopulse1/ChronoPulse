/* Timegrapher.cpp -- Public API entry point and pipeline glue.
 *
 * This translation unit owns the public tg_* API and the orchestration
 * that wires the per-stage primitives (Dsp, Detector, Bph) into a
 * single streaming pipeline. The actual per-stage work happens in
 * the corresponding .cpp files.
 *
 * Pipeline (per call to tg_process):
 *
 *   1. DC blocker          -- single-pole HPF (Dsp.cpp), default 200 Hz.
 *                             Removes mic wind, table rumble, mains hum.
 *
 *   2. Envelope            -- full-wave rectify + 0.15 ms one-pole LPF
 *                             (Dsp.cpp). Output is the slow-moving
 *                             envelope of the impulse activity.
 *
 *   3. Detector            -- silence-based burst detector (Detector.cpp).
 *                             Emits A and C events with sub-sample
 *                             timing, plus V5.4 C-onset metadata.
 *
 *   4. BPH detection       -- Rayleigh phase-score over event history
 *                             (Bph.cpp). Once a candidate exceeds the
 *                             lock threshold AND clears the V5.3 median
 *                             A-to-A guard, sync state moves to SYNCED.
 *
 *   5. Sync PLL            -- once locked, a small period-tracking PLL
 *                             refines the beat period to follow drift.
 *                             Sync is lost after a configurable number
 *                             of consecutive missed expected events.
 *
 *   6. Release pipeline    -- (V5.7) pending envelope + threshold +
 *                             events accumulate in per-call buffers
 *                             until the detector's release watermark
 *                             advances past them. The watermark is
 *                             burst_start_idx during a burst and the
 *                             current sample index between bursts;
 *                             below it, no future event can be
 *                             stamped. Each tg_process call therefore
 *                             returns processed_pcm, the per-sample
 *                             onset-threshold series, and events that
 *                             all describe ONE mutually-consistent
 *                             window of audio. Latency is adaptive:
 *                             zero between bursts, ~one burst duration
 *                             during a burst.
 *
 * V5.7 history: this replaces a fixed 50 ms envelope delay line that
 * placed processed_pcm BEHIND the events rather than aligning them
 * (so an event late in a block could index past the end of the
 * processed_pcm returned in the same call). The detector never read
 * the delayed buffer so it provided no look-ahead either; the line
 * served neither documented purpose. Removing it and gating output
 * on the detector's release watermark gives correct alignment with
 * minimum-possible latency.
 *
 * The library only emits timing events here. Per-event amplitude,
 * predicted-time pairing gates, and window-averaged readouts live in
 * libtgan and libtgacf respectively, both built on top of this API.
 *
 * Thread safety: a single tg_context_t is owned by the calling thread.
 * Multiple streams = multiple contexts, no shared global state.
 *
 * V5.4 additions handled here:
 *   - tg_c_placement_t enum and the c_placement field on tg_config_t.
 *   - tg_set_c_placement / tg_get_c_placement runtime control.
 *   - Promotion of raw events (which always carry both peak and onset
 *     timings on C) to public tg_event_t per the c_placement mode.
 *     PEAK -> primary trio = peak; ONSET -> primary trio = onset (with
 *     silent fallback to peak if onset detection failed for that beat).
 *     Onset metadata fields are populated identically in both modes.
 *
 * V5.5: file renamed from timegrapher.c to Timegrapher.cpp; compiles
 * under C++17. The public API in Timegrapher.h is wrapped in
 * extern "C" so the ABI is identical to V5.4 for C, C++, Rust,
 * Python (cffi), and other foreign-function callers.
 *
 * V5.6: regime-change reset coordination. After each detector pass
 * we consume the detector's regime_reset_pending flag (via
 * tg_detector_consume_regime_reset). On a true return we flush our
 * library-level state -- event history, sync/PLL internals, cached
 * BPH/period -- and the detector's own adaptive state (peak median,
 * noise floor), while preserving the detector's sample clock and
 * env_ring abs-index reference so timestamps and the C-onset
 * backward walk stay correct. The triggering peak is stamped into
 * the regime ring so the next beat doesn't immediately re-trigger.
 * Surfaces as tg_result_t.detector_reset_event.
 *
 * V5.7: replaced the fixed 50 ms envelope delay line with a release
 * pipeline driven by tg_detector_get_release_watermark. The library
 * now appends each block's envelope, per-sample onset thresholds,
 * and detector-emitted events into pending buffers, then releases
 * the contiguous prefix [released_abs, watermark) as one mutually-
 * consistent window per tg_process call. Result: every event's
 * sample_index falls inside the processed_pcm window of the same
 * call (was: up to 71/540 events outside the window in V5.6).
 * Adaptive latency: 0 between bursts (watermark = total_samples),
 * ~one-burst during a burst (watermark = burst_start_idx). New
 * fields onset_threshold_series / onset_threshold_series_len on
 * tg_result_t expose the per-sample threshold curve. Public API
 * unchanged.
 *
 * V5.8: processed_pcm_raw added to tg_result_t -- the time-domain
 * waveform for the same release window, aligned 1:1 with
 * processed_pcm. tg_raw_pcm_mode_t selects HPF output (default) or
 * literal input PCM; runtime control via tg_set_raw_pcm_mode.
 *
 * V5.9: time-windowed BPH detection. Only A events from the last
 * TG_DETECT_WINDOW_S (4.0 s) participate in the Rayleigh phase
 * score, the half-period median guard, and the A->C offset estimate
 * at lock. Fixes slow re-acquisition after noisy interruptions:
 * junk events from a noisy gap now age out of the detection set in
 * <= 4 s instead of needing to be numerically outnumbered across the
 * full 256-event history (measured: ~12 s -> ~3 s re-lock after the
 * watch returns to the microphone). Cold start unaffected.
 *
 * V5.10: PLL hardening (implemented in Bph.cpp tg_sync_update; see
 * its header and design.md 5.1). Half-beat A-match guard + companion
 * starvation re-anchor fix chronic sync losses on multi-impulse
 * watches whose middle impulse lands inside the A tolerance window.
 *
 * V5.11: synced-rate-consistency monitor. While synced (AUTO mode),
 * periodically re-scores the recent A-event window against all
 * candidate rates; if a challenger clearly beats the locked rate for
 * two consecutive checks, drops sync to re-detect. Catches a smooth
 * watch swap to a (near-)multiple rate (e.g. 21600->28800) that
 * produces no watchdog-tripping starvation gap. See design.md 5.
 *
 * V5.14: phase-gated C selection expectation. Seeds from the median
 * of the first 10 plausible post-lock A->C intervals, then maintains
 * an EMA updated by trusted (in-window) beats and re-anchored after
 * a consistent run of distrusted beats, pushing the expected offset
 * to the detector each block. Fixes misplaced C on multi-impulse
 * watches. See design.md 3.8.
 *
 * V5.15: height-stratified acquisition. Scores each detection window
 * twice -- all events, and the tallest half -- and locks by
 * agreement or score dominance. Fixes no-lock / divisor-mislock on
 * streams whose sub-impulses cancel the raw phase score, while
 * staying bit-identical on clean streams (the picks agree there).
 * See design.md 4.x and the TG_STRAT_* constants above.
 */

#include "Timegrapher.h"
#include "Dsp.h"
#include "Detector.h"
#include "Bph.h"

#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdio.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ---- V5.15 height-stratified acquisition -------------------------
 *
 * Some movements (or rigs with hot analog gain / limiting) produce
 * loud sub-impulses between the main ticks. Those extra A events sit
 * at fractional beat phases and cancel the Rayleigh phase score, so
 * acquisition fails at the true rate -- or worse, a divisor rate can
 * outscore it (the contaminated event stream drags the median A->A
 * interval down, disarming the pick function's min_period guard, and
 * a 2x-rate candidate locks). Observed in the field on an 18000 BPH
 * movement: clean lock at low input gain, 36000 mislock at medium
 * gain, no lock at high gain.
 *
 * The main ticks remain the TALLEST events even when compressed to
 * within ~10% of the sub-impulses, and their height ORDERING is
 * consistent. So acquisition scores twice: once on all windowed
 * events (the pre-V5.15 path, unchanged), and once on the tallest
 * TG_STRAT_KEEP_FRAC of them. The stratified subset looks like a
 * clean stream: its A->A median is the true beat period, which
 * re-arms the pick function's existing min_period divisor guard, and
 * its score at the true rate is ~1.0.
 *
 * Agreement rule at the lock site:
 *   - both picks agree (or stratified unavailable): lock as before
 *     -- bit-identical behavior on clean streams;
 *   - both qualify but disagree: the stratified winner is taken only
 *     if decisive (score >= TG_STRAT_DECISIVE); otherwise no lock
 *     this window (wait for cleaner data rather than guess);
 *   - only the stratified pick qualifies: lock it (the contaminated-
 *     stream fix);
 *   - only the raw pick qualifies: lock it (stratified subset too
 *     small or unscorable).
 *
 * Tuning:
 *   TG_STRAT_KEEP_FRAC   fraction of windowed A events kept, by
 *     descending height. 0.5 assumes at most ~1 sub-impulse per main
 *     tick survives detection on average; LOWER it (e.g. 0.35) if a
 *     movement produces 2+ detected subs per beat, at the cost of
 *     needing a longer window to keep >= 8 events in the subset.
 *   TG_STRAT_DECISIVE    score the stratified winner must reach to
 *     OVERRIDE a qualifying-but-different raw winner. Keep well
 *     above the 0.7 lock threshold: overriding is only safe when the
 *     tall subset is near-perfectly periodic. Lowering it makes the
 *     override more eager (risk: overriding a legitimate raw lock on
 *     a watch whose tall events happen to alias); raising it toward
 *     1.0 makes contaminated mid-gain streams take longer to lock.
 */
#define TG_STRAT_KEEP_FRAC  0.5
#define TG_STRAT_DECISIVE   0.9

/*   TG_STRAT_VETO_MIN    smallest tall subset the stratified pick
 *     will evaluate. Below the lockable strength (8 events + span),
 *     a subset this size cannot lock, but a decisive disagreement
 *     with the raw pick vetoes (defers) the lock -- closing the
 *     early-small-window race where a contaminated stream could
 *     slip a divisor mislock through before the full stratified
 *     subset exists. Lower = veto engages earlier (min 4-5, below
 *     which the divisor guard's median is meaningless); higher =
 *     less veto coverage in the earliest windows. */
#define TG_STRAT_VETO_MIN   5

/*   TG_STRAT_HARMONIC_TOL   (V5.17) tolerance on the stratified/raw
 *     period ratio for the parity-harmonic agreement rule. Watches
 *     with a consistent tic/toc loudness asymmetry (a ~10% split was
 *     measured in the field; the asymmetry is ordinary escapement
 *     behavior) make the tallest-half subset a pure single-parity
 *     decimation of the beat grid: a flawless alias at exactly twice
 *     the true period, whose own min-period guard then excludes the
 *     true rate from the subset's candidate scan entirely. Raw and
 *     stratified both score decisively, neither clears the dominance
 *     margin, and the agreement rule defers forever -- a no-lock on
 *     a perfectly healthy watch (reproduced: 10% and 30% split
 *     synthetics never lock in 60 s without this rule).
 *
 *     The fingerprint is: str_period within this tolerance of
 *     2 x raw_period AND raw decisively coherent. The decisive-raw
 *     condition is what separates it from contamination: in the
 *     contaminated divisor-mislock case (SyncIssue family) the
 *     period ratio is ALSO 2 (raw at 36000 over an 18000 watch),
 *     but there raw scores ~0.7 -- diluted by the very sub-impulses
 *     that motivated stratification -- so the rule stands aside and
 *     the dominance path decides, unchanged. The 0.7-vs-0.9 score
 *     gap between the two regimes is the safety margin. Ratio k=2
 *     only: parity decimation is the sole physical mechanism that
 *     produces a clean tall-subset harmonic on a healthy watch. */
#define TG_STRAT_HARMONIC_TOL  0.08

/*   TG_STRAT_MARGIN      when the raw and stratified picks disagree,
 *     the winning side must be decisive (>= TG_STRAT_DECISIVE) AND
 *     beat the other side's score by at least this margin. The two
 *     failure modes are exact mirrors -- a contaminated stream shows
 *     raw ~0.7 / stratified ~1.0 at the true rate, while full-height
 *     interference (heights useless) shows raw ~1.0 / stratified
 *     ~0.75 on a decimated alias -- so score dominance identifies
 *     the trustworthy side. If neither dominates, no lock this
 *     window: genuine ambiguity defers to more data, never guesses. */
#define TG_STRAT_MARGIN     0.1

#define TG_INITIAL_BUF      4096
#define TG_EVENT_HISTORY    256
/* ---- V5.14 phase-gated C-selection: expectation policy -------------
 *
 * The SELECTION geometry (acceptance window, height floor) lives in
 * Detector.h because the detector and this file must use an identical
 * window. The constants below are the library-only POLICY for how the
 * expected A->C offset is seeded and evolved.
 *
 * Seed: the median of the first TG_CSEL_SEED_N plausible post-lock
 * beats becomes the initial expected offset. (We do not seed from the
 * library's ac estimate -- it derives from the A-only event history
 * and collapses to a meaningless period*0.05 fallback.) More beats =
 * a steadier seed but a longer warm-up before selection engages;
 * fewer = faster engage, noisier seed. */
#define TG_CSEL_SEED_N  10

/* EMA smoothing of the expected offset, applied on each trusted
 * (in-window) beat: ema += ALPHA * (t_AC - ema). Smaller = steadier
 * expectation, slower to follow a genuine amplitude drift; larger =
 * more responsive but more swayed by per-beat jitter. */
#define TG_CSEL_EMA_ALPHA  0.05

/* Re-anchor: distrusted (out-of-window) beats freeze the EMA and are
 * collected; once TG_CSEL_REANCHOR_N of them arrive in a row AND their
 * spread (max/min) is within TG_CSEL_REANCHOR_SPREAD, the expectation
 * re-seeds to their median. This recovers from a real change (watch
 * swap, large amplitude shift) without chasing isolated noise beats.
 * Raise N or tighten SPREAD toward 1.0 to demand a more coherent new
 * cluster before abandoning the current expectation. */
#define TG_CSEL_REANCHOR_N       8
#define TG_CSEL_REANCHOR_SPREAD  1.4

/* Plausible-t_AC gate for seed and re-anchor candidates, as fractions
 * of the beat period. Low end = c_search_skip (TG_CSEL_PLAUS_SKIP_FRAC,
 * matching the detector's 3%-of-period skip) plus the onset dwell
 * (TG_CSEL_DWELL_S); high end = TG_CSEL_PLAUS_HI_FRAC of the period, a
 * ceiling well above any real lift-angle A->C offset. Beats outside
 * this range (e.g. a misplaced C at the skip boundary, or a spurious
 * long interval) cannot seed or re-anchor the expectation. */
#define TG_CSEL_PLAUS_SKIP_FRAC  0.03
#define TG_CSEL_DWELL_S          0.0003
#define TG_CSEL_PLAUS_HI_FRAC    0.20

struct tg_context {
    tg_config_t cfg;

    /* DSP chain */
    tg_hpf_t      hpf;
    tg_envelope_t env;
    tg_detector_t det;

    /* BPH and sync tracker */
    tg_sync_t     sync;
    int           current_bph;
    double        current_beat_period;
    double        current_ac_offset;

    /* V5.14: phase-gated C-selection expectation. c_expected_ema is the
     * EMA (seconds) of trusted A->C offsets, seeded at lock from the
     * windowed ac estimate; pushed to the detector each block. Trust
     * rule: an emitted C whose t_AC is within the window updates the
     * EMA; one outside freezes it and feeds the re-anchor streak, which
     * re-seeds the EMA after TG_CSEL_REANCHOR_N consecutive consistent
     * out-of-window beats (handles a genuine watch/amplitude change).
     * 0 = disabled (pre-lock / after loss). */
    double        c_expected_ema;      /* 0 = disabled/seeding */
    int           c_reanchor_streak;
    double        c_reanchor_hist[TG_CSEL_REANCHOR_N];
    int           c_seed_count;         /* V5.14: post-lock seed beats so far */
    double        c_seed_buf[TG_CSEL_SEED_N];  /* plausible t_AC for seed */
    int           c_seeding;            /* 1 = locked, collecting seed beats */

    /* Working buffers (per-call scratch) */
    float    *buf_filt;            /* HPF output                    */
    float    *buf_env;             /* envelope                      */
    size_t    buf_capacity;
    float    *buf_onset_thr;       /* per-sample onset threshold    */
    size_t    buf_onset_thr_capacity;

    /* Running count of envelope samples fed across all tg_process
     * calls. Used to stamp absolute indices on pending samples. */
    uint64_t  total_env_samples_in;

    /* ---- V5.7 release pipeline ---------------------------------------
     *
     * The detector confirms each burst before emitting its event, so
     * there is a brief "in flight" period during which a sample's
     * eventual event is not yet known. To return processed_pcm, the
     * onset-threshold series, and events all describing one window of
     * audio, the library holds samples and events as PENDING until
     * the detector signals that no future event can be stamped at-or-
     * before them (via tg_detector_get_release_watermark).
     *
     * Released window per call: [released_abs, watermark). The pending
     * buffers always hold exactly the samples >= released_abs that
     * have been fed so far; they shrink to zero when no burst is in
     * progress and grow during a burst. Output latency is therefore
     * ADAPTIVE: zero between bursts, ~one burst-duration during one. */
    uint64_t  released_abs;        /* abs index next to be released  */

    /* Pending envelope + threshold ring (linear; oldest sample sits
     * at index 0 after each compaction). Kept as a flat buffer rather
     * than a true ring because the live span shrinks to zero between
     * bursts -- a simple "drop a prefix" compaction is cheap and
     * keeps the bookkeeping minimal. */
    float    *pend_env;
    float    *pend_thr;
    float    *pend_raw;            /* V5.8: raw waveform per raw_pcm_mode */
    size_t    pend_count;          /* live samples in buffer         */
    size_t    pend_capacity;
    uint64_t  pend_first_abs;      /* abs index of pend_env[0]       */

    /* Pending events: detected but not yet released. */
    tg_event_t *pend_events;
    size_t      pend_event_count;
    size_t      pend_event_capacity;

    /* Released-window scratch (caller-visible) */
    float    *out_env;
    float    *out_thr;
    float    *out_raw;             /* V5.8: parallel to out_env */
    size_t    out_window_capacity;

    /* Raw events out of the detector for this batch */
    tg_raw_event_t *raw_events;
    size_t          raw_events_capacity;

    /* User-facing tg_event_t array for the current call */
    tg_event_t     *out_events;
    size_t          out_events_capacity;

    /* Rolling history of recent A event times for BPH detection */
    double   ev_history[TG_EVENT_HISTORY];
    float    ev_history_h[TG_EVENT_HISTORY]; /* V5.15: peak height per event,
                                              * parallel to ev_history */
    size_t   ev_history_head;
    size_t   ev_history_count;

    /* V5.11 synced-rate-consistency monitor. While synced, we
     * periodically re-score recent A events against the locked BPH
     * and the other candidate rates. If a different rate explains the
     * recent events clearly better for two consecutive checks, the
     * watch was swapped to a (near-)multiple rate without a
     * watchdog-tripping gap; force a re-detect. rate_check_time is the
     * stream time of the next scheduled check; rate_challenge_count
     * counts consecutive checks where a challenger rate won. */
    double   rate_check_time;
    int      rate_challenge_count;

    uint64_t total_samples_processed;
};

/* ----- buffer helpers ------------------------------------------------ */

static int ensure_buf(tg_context_t *ctx, size_t n) {
    if (n <= ctx->buf_capacity) return 0;
    size_t new_cap = ctx->buf_capacity ? ctx->buf_capacity : TG_INITIAL_BUF;
    while (new_cap < n) new_cap *= 2;
    float *nf = (float*)realloc(ctx->buf_filt, new_cap * sizeof(float));
    if (!nf) return -1;
    ctx->buf_filt = nf;
    float *ne = (float*)realloc(ctx->buf_env, new_cap * sizeof(float));
    if (!ne) return -1;
    ctx->buf_env = ne;
    ctx->buf_capacity = new_cap;
    return 0;
}

static int ensure_onset_thr(tg_context_t *ctx, size_t n) {
    if (n <= ctx->buf_onset_thr_capacity) return 0;
    size_t new_cap = ctx->buf_onset_thr_capacity ? ctx->buf_onset_thr_capacity : TG_INITIAL_BUF;
    while (new_cap < n) new_cap *= 2;
    float *p = (float*)realloc(ctx->buf_onset_thr, new_cap * sizeof(float));
    if (!p) return -1;
    ctx->buf_onset_thr = p;
    ctx->buf_onset_thr_capacity = new_cap;
    return 0;
}

static int ensure_raw_events(tg_context_t *ctx, size_t n) {
    if (n <= ctx->raw_events_capacity) return 0;
    size_t new_cap = ctx->raw_events_capacity ? ctx->raw_events_capacity : 64;
    while (new_cap < n) new_cap *= 2;
    tg_raw_event_t *p = (tg_raw_event_t*)realloc(
            ctx->raw_events, new_cap * sizeof(tg_raw_event_t));
    if (!p) return -1;
    ctx->raw_events = p;
    ctx->raw_events_capacity = new_cap;
    return 0;
}

static int ensure_out_events(tg_context_t *ctx, size_t n) {
    if (n <= ctx->out_events_capacity) return 0;
    size_t new_cap = ctx->out_events_capacity ? ctx->out_events_capacity : 64;
    while (new_cap < n) new_cap *= 2;
    tg_event_t *p = (tg_event_t*)realloc(
            ctx->out_events, new_cap * sizeof(tg_event_t));
    if (!p) return -1;
    ctx->out_events = p;
    ctx->out_events_capacity = new_cap;
    return 0;
}

/* ----- V5.7 release pipeline helpers --------------------------------- */

/* Pending envelope + threshold + raw buffer: holds samples that have
 * been fed but not yet released, indexed by their offset from
 * pend_first_abs. V5.8: pend_raw added in parallel. */
static int ensure_pending(tg_context_t *ctx, size_t n) {
    if (n <= ctx->pend_capacity) return 0;
    size_t new_cap = ctx->pend_capacity ? ctx->pend_capacity : TG_INITIAL_BUF;
    while (new_cap < n) new_cap *= 2;
    float *e = (float*)realloc(ctx->pend_env, new_cap * sizeof(float));
    if (!e) return -1;
    ctx->pend_env = e;
    float *t = (float*)realloc(ctx->pend_thr, new_cap * sizeof(float));
    if (!t) return -1;
    ctx->pend_thr = t;
    float *r = (float*)realloc(ctx->pend_raw, new_cap * sizeof(float));
    if (!r) return -1;
    ctx->pend_raw = r;
    ctx->pend_capacity = new_cap;
    return 0;
}

/* Pending event queue: detected but not yet released. */
static int ensure_pending_events(tg_context_t *ctx, size_t n) {
    if (n <= ctx->pend_event_capacity) return 0;
    size_t new_cap = ctx->pend_event_capacity ? ctx->pend_event_capacity : 64;
    while (new_cap < n) new_cap *= 2;
    tg_event_t *p = (tg_event_t*)realloc(
            ctx->pend_events, new_cap * sizeof(tg_event_t));
    if (!p) return -1;
    ctx->pend_events = p;
    ctx->pend_event_capacity = new_cap;
    return 0;
}

/* Released-window scratch buffers (caller-visible processed_pcm,
 * onset_threshold_series, and V5.8 processed_pcm_raw). Owned by the
 * context; pointers in tg_result_t remain valid until the next
 * tg_process / tg_flush / tg_destroy. */
static int ensure_out_window(tg_context_t *ctx, size_t n) {
    if (n <= ctx->out_window_capacity) return 0;
    size_t new_cap = ctx->out_window_capacity ? ctx->out_window_capacity : TG_INITIAL_BUF;
    while (new_cap < n) new_cap *= 2;
    float *e = (float*)realloc(ctx->out_env, new_cap * sizeof(float));
    if (!e) return -1;
    ctx->out_env = e;
    float *t = (float*)realloc(ctx->out_thr, new_cap * sizeof(float));
    if (!t) return -1;
    ctx->out_thr = t;
    float *r = (float*)realloc(ctx->out_raw, new_cap * sizeof(float));
    if (!r) return -1;
    ctx->out_raw = r;
    ctx->out_window_capacity = new_cap;
    return 0;
}

/* ----- event history ring -------------------------------------------- */

static void push_event_history(tg_context_t *ctx, double t, float peak) {
    ctx->ev_history[ctx->ev_history_head]   = t;
    ctx->ev_history_h[ctx->ev_history_head] = peak;   /* V5.15 */
    ctx->ev_history_head = (ctx->ev_history_head + 1) % TG_EVENT_HISTORY;
    if (ctx->ev_history_count < TG_EVENT_HISTORY) ctx->ev_history_count++;
}

static void copy_history_linear(const tg_context_t *ctx, double *out) {
    size_t cnt = ctx->ev_history_count;
    if (cnt == 0) return;
    if (cnt < TG_EVENT_HISTORY) {
        memcpy(out, ctx->ev_history, cnt * sizeof(double));
    } else {
        size_t head = ctx->ev_history_head;
        size_t tail_len = TG_EVENT_HISTORY - head;
        memcpy(out,            ctx->ev_history + head, tail_len * sizeof(double));
        memcpy(out + tail_len, ctx->ev_history,        head     * sizeof(double));
    }
}

/* V5.15: same linearization for the parallel peak-height ring, so
 * out_t[i] and out_h[i] describe the same A event. */
static void copy_history_h_linear(const tg_context_t *ctx, float *out) {
    size_t cnt = ctx->ev_history_count;
    if (cnt == 0) return;
    if (cnt < TG_EVENT_HISTORY) {
        memcpy(out, ctx->ev_history_h, cnt * sizeof(float));
    } else {
        size_t head = ctx->ev_history_head;
        size_t tail_len = TG_EVENT_HISTORY - head;
        memcpy(out,            ctx->ev_history_h + head, tail_len * sizeof(float));
        memcpy(out + tail_len, ctx->ev_history_h,        head     * sizeof(float));
    }
}

/* ============================ public API ============================ */

void tg_config_default(tg_config_t *cfg) {
    if (!cfg) return;
    memset(cfg, 0, sizeof(*cfg));
    cfg->sample_rate              = 48000.0;
    cfg->bph_mode                 = TG_BPH_MODE_AUTO;
    cfg->manual_bph               = 0;
    cfg->hpf_cutoff_hz            = 200.0;
    cfg->envelope_smooth_ms       = 0.15;
    cfg->event_min_separation_ms  = 2.0;
    cfg->sync_tolerance_pct       = 3.0;
    cfg->auto_detect_seconds      = 1.5;
    cfg->sync_loss_misses         = 12;
    cfg->pll_period_gain          = 0.01;
    cfg->pll_ac_gain              = 0.05;
    cfg->onset_fraction_init      = 0.0;
    cfg->min_peak_fraction_init   = 0.0;
    cfg->suppress_pre_sync_events = 0;
    cfg->c_placement              = TG_C_PLACEMENT_PEAK;  /* V5.4 default */
    cfg->raw_pcm_mode             = TG_RAW_PCM_HPF;       /* V5.8 default */
}

tg_context_t *tg_init(const tg_config_t *cfg_in) {
    if (!cfg_in || cfg_in->sample_rate <= 0.0) return NULL;

    if (cfg_in->bph_mode == TG_BPH_MODE_MANUAL &&
        !tg_is_valid_manual_bph(cfg_in->manual_bph)) {
        return NULL;
    }

    tg_context_t *ctx = (tg_context_t*)calloc(1, sizeof(*ctx));
    if (!ctx) return NULL;
    ctx->cfg = *cfg_in;

    /* Apply zero-defaults at runtime */
    if (ctx->cfg.hpf_cutoff_hz           == 0.0) ctx->cfg.hpf_cutoff_hz           = 200.0;
    if (ctx->cfg.envelope_smooth_ms      == 0.0) ctx->cfg.envelope_smooth_ms      = 0.15;
    if (ctx->cfg.event_min_separation_ms == 0.0) ctx->cfg.event_min_separation_ms = 2.0;
    if (ctx->cfg.sync_tolerance_pct      == 0.0) ctx->cfg.sync_tolerance_pct      = 3.0;
    if (ctx->cfg.auto_detect_seconds     == 0.0) ctx->cfg.auto_detect_seconds     = 1.5;
    if (ctx->cfg.sync_loss_misses        == 0)   ctx->cfg.sync_loss_misses        = 12;
    if (ctx->cfg.pll_period_gain         == 0.0) ctx->cfg.pll_period_gain         = 0.01;
    if (ctx->cfg.pll_ac_gain             == 0.0) ctx->cfg.pll_ac_gain             = 0.05;

    tg_hpf_init     (&ctx->hpf, ctx->cfg.sample_rate, ctx->cfg.hpf_cutoff_hz);
    tg_envelope_init(&ctx->env, ctx->cfg.sample_rate, ctx->cfg.envelope_smooth_ms);
    tg_detector_init(&ctx->det, ctx->cfg.sample_rate);

    /* Init-time threshold fractions */
    if (ctx->cfg.onset_fraction_init    > 0.0)
        tg_detector_set_onset_fraction   (&ctx->det, ctx->cfg.onset_fraction_init);
    if (ctx->cfg.min_peak_fraction_init > 0.0)
        tg_detector_set_min_peak_fraction(&ctx->det, ctx->cfg.min_peak_fraction_init);

    tg_sync_init(&ctx->sync);

    /* V5.7: no fixed delay. The release watermark from the detector
     * drives output: samples and events are held in pending buffers
     * until tg_detector_get_release_watermark says they're safe to
     * surface (no future event can be stamped at-or-before them).
     * Latency is adaptive -- zero between bursts, ~one burst's
     * duration during a burst. */
    ctx->released_abs = 0;

    if (ensure_buf(ctx, TG_INITIAL_BUF) || ensure_raw_events(ctx, 64) ||
        ensure_out_events(ctx, 64) || ensure_onset_thr(ctx, TG_INITIAL_BUF) ||
        ensure_pending(ctx, TG_INITIAL_BUF) ||
        ensure_pending_events(ctx, 64) ||
        ensure_out_window(ctx, TG_INITIAL_BUF))
    {
        tg_destroy(ctx);
        return NULL;
    }
    return ctx;
}

void tg_destroy(tg_context_t *ctx) {
    if (!ctx) return;
    tg_detector_destroy(&ctx->det);   /* V5.4: free env_ring */
    free(ctx->buf_filt);
    free(ctx->buf_env);
    free(ctx->buf_onset_thr);
    free(ctx->pend_env);
    free(ctx->pend_thr);
    free(ctx->pend_raw);
    free(ctx->pend_events);
    free(ctx->out_env);
    free(ctx->out_thr);
    free(ctx->out_raw);
    free(ctx->raw_events);
    free(ctx->out_events);
    free(ctx);
}

int tg_process(tg_context_t *ctx,
               const float  *pcm, size_t num_samples,
               tg_result_t  *result)
{
    if (!ctx || !result) return -1;
    memset(result, 0, sizeof(*result));

    /* V5.7 release pipeline.
     *
     * High-level shape (no fixed delay):
     *   1. Run DSP on this block (HPF + envelope), and capture the
     *      detector's per-sample onset threshold in buf_onset_thr.
     *   2. Run the detector on the envelope. Events get stamped with
     *      their true absolute sample indices in the caller's stream.
     *   3. Append the envelope + threshold samples and the emitted
     *      events to the PENDING buffers (indexed by absolute sample
     *      number).
     *   4. Read the detector's release watermark. Every pending
     *      sample with abs index < watermark is "safe": no future
     *      event the detector could emit will be stamped at-or-before
     *      it. Copy those samples into the caller-visible
     *      processed_pcm / onset_threshold_series window, and copy
     *      every pending event with sample_index < watermark into
     *      the caller-visible out_events.
     *   5. Compact pending: drop everything below the watermark.
     *
     * Result: PCM, threshold series, and events in a single
     * tg_result_t all describe one window [released_abs, watermark)
     * and are mutually consistent (an event's sample_index is always
     * within the processed_pcm buffer of the same call). */
    if (num_samples > 0) {
        if (ensure_buf(ctx, num_samples) != 0)         return -2;
        if (ensure_onset_thr(ctx, num_samples) != 0)   return -2;
        tg_hpf_process     (&ctx->hpf, pcm,           ctx->buf_filt, num_samples);
        tg_envelope_process(&ctx->env, ctx->buf_filt, ctx->buf_env,  num_samples);
    }

    /* Detector reads the envelope and emits events with absolute
     * timing. Per-sample onset thresholds go into buf_onset_thr. */
    size_t raw_count = 0;
    if (num_samples > 0) {
        size_t window = (size_t)ctx->det.min_silence_samples;
        if (window < 16) window = 16;
        size_t worst = (2 * num_samples) / window + 4;
        if (ensure_raw_events(ctx, worst) != 0) return -2;
        size_t got = 0;
        tg_detector_process(&ctx->det,
                            ctx->buf_env, num_samples,
                            ctx->raw_events,
                            &got, ctx->raw_events_capacity,
                            ctx->buf_onset_thr);
        raw_count = got;
    }

    /* V5.6: regime-change reset.
     *
     * The detector flags a regime change when a new burst peak is
     * >= 10x the rolling min of recent peaks (typical case: quiet
     * ambient prelude -> watch arriving on microphone). When that
     * happens the adaptive state (event history, sync, noise floor,
     * peak median ring) is polluted with values from the previous
     * regime and would take many seconds to recover.
     *
     * The fix: on a flagged change, flush all polluted adaptive
     * state, then surface a one-shot detector_reset_event so the
     * caller can update UI. The raw events emitted this batch are
     * kept (the triggering event is genuine -- the detector found
     * something loud enough to fire), but the BPH/sync state starts
     * fresh from this event onward.
     *
     * Note: tg_detector_reset internally re-seeds the regime ring
     * with the triggering peak so the next beat won't re-trigger. */
    if (tg_detector_consume_regime_reset(&ctx->det)) {
        result->detector_reset_event = 1;

        /* Capture the triggering peak before flushing. V5.13: the
         * detector records it deterministically at trip time
         * (regime_trigger_peak); fall back to burst_max for safety. */
        double seed_peak = (ctx->det.regime_trigger_peak > 0.0)
                         ? ctx->det.regime_trigger_peak
                         : ctx->det.burst_max;

        /* Flush detector adaptive state. This clears peak_history,
         * noise_history, sync-internal state in the detector itself.
         * The env_ring is also cleared but stays allocated.
         *
         * IMPORTANT: tg_detector_reset zeros several pieces of
         * streaming state that are correct to zero at stream start
         * but wrong when called mid-stream from here:
         *
         *   - total_samples: the detector's sample clock. If reset,
         *     subsequent events would get stamped with absolute sample
         *     indices starting from 0, breaking timestamp continuity.
         *
         *   - env_ring_newest_abs / env_ring_has_data: the absolute
         *     sample-index reference for the C-onset backward-walk
         *     ring. If reset, the backward walk would compute wrong
         *     ring offsets (or skip the walk entirely until refilled).
         *
         * Save and restore these around the reset. */
        uint64_t saved_total = ctx->det.total_samples;
        uint64_t saved_env_newest = ctx->det.env_ring_newest_abs;
        int      saved_env_has   = ctx->det.env_ring_has_data;
        tg_detector_reset(&ctx->det);
        ctx->det.total_samples       = saved_total;
        ctx->det.env_ring_newest_abs = saved_env_newest;
        ctx->det.env_ring_has_data   = saved_env_has;

        /* Re-seed the regime ring so the next beat doesn't re-trip
         * the comparator. Without this, the first post-reset beat
         * would have an empty ring (min would be 0), and the second
         * beat would trip again. */
        ctx->det.regime_peak_ring[0] = seed_peak;
        ctx->det.regime_peak_count   = 1;
        ctx->det.regime_peak_head    = 1;

        /* V5.13: also seed the PEAK HISTORY (which drives ref_peak
         * and therefore min_peak). Flushing it to empty made the
         * thresholds collapse to the noise floor, so mic-floor bumps
         * were accepted as "peaks", the regime ring's rolling min
         * anchored at noise level, and the very next real tick
         * (>= 10x that min) re-tripped the V5.6 comparator -- a
         * 1-second reset thrash loop on any watch whose ticks sit
         * only ~30x above a textured floor. Seeding ref_peak at the
         * triggering burst's level keeps min_peak meaningful from
         * the first post-flush sample: floor bumps stay rejected,
         * the ring never fills with noise, no re-trip. The median
         * updates naturally as real ticks accumulate. */
        if (seed_peak > 0.0) {
            ctx->det.peak_history[0]    = seed_peak;
            ctx->det.peak_history_count = 1;
            ctx->det.peak_history_head  = 1;
            /* ref_peak reads a cached median (updated on push_peak,
             * which is detector-internal); with one entry the median
             * IS the seed. Set the cache directly. */
            ctx->det.median_peak_cache  = seed_peak;
        }

        /* Flush library-level state too: event history, sync state,
         * cached BPH and beat period. Use tg_sync_reset to fully
         * clear the PLL internals (next_a_time, period_est, etc.),
         * not just the synced flag -- otherwise the post-reset
         * watchdog uses stale predictions and immediately unsyncs. */
        ctx->current_bph         = 0;
        ctx->current_beat_period = 0.0;
        ctx->current_ac_offset   = 0.0;
        ctx->c_expected_ema      = 0.0;
        ctx->c_reanchor_streak   = 0;
        tg_detector_set_c_expected_offset(&ctx->det, 0.0);
        ctx->ev_history_count    = 0;
        ctx->ev_history_head     = 0;
        tg_sync_reset(&ctx->sync);

        /* Suppress the raw events from THIS batch. They were emitted
         * on stale thresholds just before the regime change was
         * detected; better to start fresh from the next batch. */
        raw_count = 0;
    }

    /* Push A events into BPH history */
    for (size_t i = 0; i < raw_count; ++i) {
        if (ctx->raw_events[i].is_onset)
            push_event_history(ctx, ctx->raw_events[i].time_seconds,
                               ctx->raw_events[i].peak_value);
    }

    /* BPH detection (V5.9: time-windowed).
     *
     * Only events from the last TG_DETECT_WINDOW_S seconds take part
     * in detection. Without the window, the Rayleigh phase score ran
     * over the entire 256-event history; after a noisy interruption
     * (watch removed with handling bumps / room noise firing spurious
     * events), the junk had to be NUMERICALLY outnumbered by fresh
     * periodic events before the score could pass the lock threshold
     * -- measured at ~12 s of dead time after the watch returned.
     * With the window, junk ages out within TG_DETECT_WINDOW_S
     * seconds regardless of how much of it accumulated; measured
     * re-acquisition is ~2-3 s after the watch returns.
     *
     * 4.0 s holds ~20 A events at the slowest supported rate
     * (18000 BPH), comfortably above the 8-event minimum and wide
     * enough for a reliable phase score. Cold start is unaffected
     * (all history is recent there anyway). */
    static const double TG_DETECT_WINDOW_S = 4.0;

    size_t win_first = 0;       /* index of first in-window event in tmp[] */
    size_t win_count = 0;       /* number of in-window events              */
    int try_detect = 0;
    double tmpw[TG_EVENT_HISTORY];
    if (!ctx->sync.synced && ctx->ev_history_count >= 8) {
        copy_history_linear(ctx, tmpw);
        double latest = tmpw[ctx->ev_history_count - 1];
        double cutoff = latest - TG_DETECT_WINDOW_S;
        win_first = 0;
        while (win_first < ctx->ev_history_count && tmpw[win_first] < cutoff)
            win_first++;
        win_count = ctx->ev_history_count - win_first;
        if (win_count >= 8 &&
            (tmpw[ctx->ev_history_count - 1] - tmpw[win_first])
                >= ctx->cfg.auto_detect_seconds)
            try_detect = 1;
    }

    if (!ctx->sync.synced && try_detect) {
        const double *evw = tmpw + win_first;   /* windowed event set */
        int    matched = 0;
        double phase_score = 0.0;
        double matched_period = 0.0;

        /* ---- raw pick: all windowed events (pre-V5.15 behavior) ---- */
        int    raw_bph = 0;
        double raw_score = 0.0, raw_period = 0.0;
        if (ctx->cfg.bph_mode == TG_BPH_MODE_AUTO) {
            raw_bph = tg_bph_pick_by_phase(evw, win_count,
                                           TG_AUTO_BPH_LIST, TG_AUTO_BPH_COUNT,
                                           0.7, &raw_score, &raw_period);
        } else {
            int u = ctx->cfg.manual_bph;
            double T = 3600.0 / (double)u;
            raw_score = tg_phase_score(evw, win_count, T);
            if (raw_score >= 0.7) { raw_bph = u; raw_period = T; }
        }

        /* ---- V5.15 stratified pick: tallest events only ------------
         * Sub-impulse contamination cancels the raw score (and can
         * disarm the divisor guard by dragging the A->A median down).
         * The main ticks stay the tallest events, so score again on
         * the tallest TG_STRAT_KEEP_FRAC of the window. The subset's
         * own A->A median re-arms the pick function's min_period
         * guard, and a clean subset scores ~1.0 at the true rate.
         *
         * Two strengths of result:
         *   - LOCKABLE (>= 8 subset events spanning
         *     auto_detect_seconds): can be locked directly;
         *   - VETO-ONLY (>= TG_STRAT_VETO_MIN events, below lockable
         *     strength): too small to lock from, but a decisive
         *     disagreement with the raw pick defers the lock until a
         *     bigger window resolves it. Without the veto, a
         *     contaminated stream could slip a divisor mislock
         *     through in the first small windows where the full
         *     stratified subset does not yet exist; with it, clean
         *     cold starts are untouched because their tall subset
         *     always agrees with the raw pick. */
        int    str_bph = 0;
        double str_score = 0.0, str_period = 0.0;
        int    str_lockable = 0;
        {
            float  hw[TG_EVENT_HISTORY];
            copy_history_h_linear(ctx, hw);
            const float *hww = hw + win_first;
            size_t keep = (size_t)((double)win_count * TG_STRAT_KEEP_FRAC);
            if (keep < TG_STRAT_VETO_MIN) keep = 0;
            if (keep >= TG_STRAT_VETO_MIN) {
                float hs[TG_EVENT_HISTORY];
                memcpy(hs, hww, win_count * sizeof(float));
                for (size_t a = 1; a < win_count; ++a) {  /* insertion sort desc */
                    float v = hs[a]; size_t j = a;
                    while (j > 0 && hs[j-1] < v) { hs[j] = hs[j-1]; j--; }
                    hs[j] = v;
                }
                float hthr = hs[keep - 1];
                double evs[TG_EVENT_HISTORY];
                size_t ns = 0;
                for (size_t i = 0; i < win_count && ns < keep; ++i)
                    if (hww[i] >= hthr) evs[ns++] = evw[i];
                if (ns >= TG_STRAT_VETO_MIN) {
                    if (ctx->cfg.bph_mode == TG_BPH_MODE_AUTO) {
                        /* Percentile-based period floor: a clean
                         * stream's tallest-half subset is a decimated
                         * grid (interval MEDIAN = multiple of the true
                         * period, which would exclude the true rate);
                         * adjacent-beat pairs survive decimation, so a
                         * low percentile recovers the true spacing.
                         * Contaminated subsets are consecutive mains,
                         * so the floor still excludes divisor rates. */
                        double ivs[TG_EVENT_HISTORY];
                        size_t ni = 0;
                        for (size_t i = 1; i < ns; ++i) {
                            double dd = evs[i] - evs[i-1];
                            if (dd > 0.0) ivs[ni++] = dd;
                        }
                        for (size_t a = 1; a < ni; ++a) {   /* asc sort */
                            double v = ivs[a]; size_t j = a;
                            while (j > 0 && ivs[j-1] > v) { ivs[j] = ivs[j-1]; j--; }
                            ivs[j] = v;
                        }
                        double p25 = (ni > 0) ? ivs[ni / 4] : 0.0;
                        str_bph = tg_bph_pick_by_phase_minp(evs, ns,
                                       TG_AUTO_BPH_LIST, TG_AUTO_BPH_COUNT,
                                       0.7, 0.7 * p25, &str_score, &str_period);
                    } else {
                        int u = ctx->cfg.manual_bph;
                        double T = 3600.0 / (double)u;
                        str_score = tg_phase_score(evs, ns, T);
                        if (str_score >= 0.7) { str_bph = u; str_period = T; }
                    }
                    str_lockable = (ns >= 8 &&
                        (evs[ns-1] - evs[0]) >= ctx->cfg.auto_detect_seconds);
                }
            }
        }

        /* ---- agreement rule ---------------------------------------- */
        if (raw_bph && (!str_bph || str_bph == raw_bph)) {
            /* raw qualifies, stratified agrees or is unavailable:
             * identical to pre-V5.15 */
            matched = raw_bph; phase_score = raw_score;
            matched_period = raw_period;
        } else if (str_bph && str_lockable && !raw_bph) {
            /* only the tall subset is coherent: contaminated stream */
            matched = str_bph; phase_score = str_score;
            matched_period = str_period;
        } else if (str_bph && raw_bph && str_bph != raw_bph) {
            /* Both produced answers, and they differ. First: the
             * parity-harmonic signature (V5.17). A tallest-half
             * subset coherent at exactly twice the raw period while
             * the full stream is decisively coherent is tic/toc
             * height asymmetry decimating the subset to one parity,
             * not contamination -- agree on raw. See
             * TG_STRAT_HARMONIC_TOL for the full rationale and why
             * the decisive-raw condition provably excludes the
             * contaminated (SyncIssue-class) ratio-2 case. */
            double ratio = (raw_period > 0.0)
                         ? str_period / raw_period : 0.0;
            if (raw_score >= TG_STRAT_DECISIVE &&
                ratio >= 2.0 - TG_STRAT_HARMONIC_TOL &&
                ratio <= 2.0 + TG_STRAT_HARMONIC_TOL) {
                matched = raw_bph; phase_score = raw_score;
                matched_period = raw_period;
            } else {
            /* Otherwise the trustworthy side is the one with score
             * dominance (see TG_STRAT_MARGIN): a decisive,
             * clearly-better score. The stratified side additionally
             * needs a lockable-strength subset to actually lock (a
             * decisive veto-only subset still defers -- strong
             * contrary evidence, too little data to lock from). If
             * neither side dominates, defer: genuine ambiguity waits
             * for more data. */
            int str_wins = (str_score >= TG_STRAT_DECISIVE &&
                            str_score >= raw_score + TG_STRAT_MARGIN);
            int raw_wins = (raw_score >= TG_STRAT_DECISIVE &&
                            raw_score >= str_score + TG_STRAT_MARGIN);
            if (raw_wins && !str_wins) {
                matched = raw_bph; phase_score = raw_score;
                matched_period = raw_period;
            } else if (str_wins && !raw_wins && str_lockable) {
                matched = str_bph; phase_score = str_score;
                matched_period = str_period;
            }
            /* else: no lock this window (veto / defer) */
            }
        }
        /* (neither qualifies, or veto-only stratified alone: no lock) */
        (void)phase_score;

        if (matched) {
            double half = 0.5 * matched_period;
            double sum_small = 0.0; size_t cnt_small = 0;
            for (size_t i = 1; i < win_count; ++i) {
                double d = evw[i] - evw[i-1];
                if (d > 0.0 && d < half) { sum_small += d; cnt_small++; }
            }
            double ac = (cnt_small > 0) ? sum_small / (double)cnt_small
                                        : matched_period * 0.05;
            double tol = matched_period * ctx->cfg.sync_tolerance_pct * 0.01;
            double last_ev = evw[win_count - 1];
            tg_sync_lock(&ctx->sync, matched, matched_period, ac,
                         last_ev, tol, ctx->cfg.sync_loss_misses,
                         ctx->cfg.pll_period_gain, ctx->cfg.pll_ac_gain);
            ctx->current_bph         = matched;
            ctx->current_beat_period = matched_period;
            ctx->current_ac_offset   = ac;
            result->sync_acquired_event = 1;

            /* V5.14: begin the phase-gated C seeding phase. We do NOT
             * seed from the library's ac estimate: ac is derived from
             * the A-only event history, so on a stream with no sub-half-
             * period intervals it collapses to the matched_period*0.05
             * fallback -- a meaningless ~8 ms that would drag the EMA
             * onto the wrong cluster. Instead we collect the first 10
             * plausible post-lock A->C intervals and seed from their
             * median (matching the validated Phase 0 prototype). While
             * seeding, phase-gating stays disabled (detector uses pure
             * loudest-peak), so the seed is measured on unmodified C
             * picks. */
            ctx->c_expected_ema    = 0.0;
            ctx->c_reanchor_streak = 0;
            ctx->c_seed_count      = 0;
            ctx->c_seeding         = 1;
            tg_detector_set_c_expected_offset(&ctx->det, 0.0);

            /* Tighten the silence and A-to-A gates now that BPH is known. */
            tg_detector_set_min_silence(&ctx->det, 0.4 * matched_period);
            tg_detector_set_min_a_interval(&ctx->det, 0.7 * matched_period);

            /* V5.2: tune C-search skip from beat period. The default
             * 3 ms handles the common "first sub-impulse" case. Once
             * BPH is known, scale to ~3% of beat period: long enough
             * to skip past common intermediate sub-impulses (which
             * appear within the first ~5 ms of a burst), short enough
             * to stay safely below the C peak at t_AC even for
             * knocking-amplitude watches.
             *
             * Approximate skip values (3% of period):
             *   18000 BPH (period 200 ms) -> 6.0 ms
             *   21600 BPH (period 167 ms) -> 5.0 ms
             *   28800 BPH (period 125 ms) -> 3.8 ms
             *   36000 BPH (period 100 ms) -> 3.0 ms
             *
             * For comparison, t_AC at 360 deg amplitude (knocking):
             *   18000 BPH lift 50 -> 9.2 ms
             *   21600 BPH lift 50 -> 7.4 ms
             *   28800 BPH lift 52 -> 5.7 ms */
            double skip_s = 0.03 * matched_period;
            tg_detector_set_c_search_skip(&ctx->det, skip_s);
        }
    }

    /* Run sync tracker and detect loss */
    int prev_synced = ctx->sync.synced;
    if (ctx->sync.synced) {
        for (size_t i = 0; i < raw_count; ++i) {
            tg_sync_update(&ctx->sync, ctx->raw_events[i].time_seconds);
            if (!ctx->sync.synced) break;
        }
    }
    /* Time-based sync loss watchdog */
    if (ctx->sync.synced) {
        /* V5.7: total_env_samples_in is still the count at the START
         * of this call here (the post-process bump happens further
         * down). The watchdog wants "stream time at the end of this
         * block", so add num_samples. */
        double stream_t = (double)(ctx->total_env_samples_in + num_samples)
                          / ctx->cfg.sample_rate;
        double tol = ctx->current_beat_period * ctx->cfg.sync_tolerance_pct * 0.01;
        if (stream_t > ctx->sync.next_a_time
            + ctx->cfg.sync_loss_misses * ctx->current_beat_period + tol)
        {
            ctx->sync.synced = 0;
        }
    }

    /* V5.11 synced-rate-consistency monitor.
     *
     * The PLL can keep "matching" a stream whose true rate has changed
     * to a near-multiple of the locked rate: a faster watch's events
     * are a superset of the slower grid's expected slots, so the miss
     * counter never fills and the watchdog never fires. That leaves
     * the library reporting the old BPH indefinitely after a smooth
     * watch swap (no ~2 s starvation gap to trip the watchdog).
     *
     * Guard against it by periodically re-scoring the recent A-event
     * window against every candidate rate while synced. If a
     * challenger rate beats the locked rate's phase score by a clear
     * margin for two consecutive checks, drop sync so the normal
     * detect path re-acquires on the true rate. On a stable watch the
     * locked rate always scores highest, so this never trips (the
     * two-check requirement plus the margin make a spurious swap
     * essentially impossible). */
    if (ctx->sync.synced && ctx->cfg.bph_mode == TG_BPH_MODE_AUTO) {
        double stream_t = (double)(ctx->total_env_samples_in + num_samples)
                          / ctx->cfg.sample_rate;
        if (ctx->rate_check_time == 0.0)
            ctx->rate_check_time = stream_t + 2.0;
        if (stream_t >= ctx->rate_check_time && ctx->ev_history_count >= 8) {
            ctx->rate_check_time = stream_t + 2.0;

            double tmp[TG_EVENT_HISTORY];
            copy_history_linear(ctx, tmp);
            /* window: last TG_DETECT_WINDOW_S seconds */
            double latest = tmp[ctx->ev_history_count - 1];
            double cutoff = latest - 4.0;
            size_t wf = 0;
            while (wf < ctx->ev_history_count && tmp[wf] < cutoff) wf++;
            size_t wc = ctx->ev_history_count - wf;

            if (wc >= 8) {
                const double *evw = tmp + wf;
                double locked_T = ctx->current_beat_period;
                double locked_score = tg_phase_score(evw, wc, locked_T);

                /* Best challenger among the candidate list. */
                double best_score = 0.0; double best_T = 0.0; int best_bph = 0;
                for (size_t i = 0; i < TG_AUTO_BPH_COUNT; ++i) {
                    int cand = TG_AUTO_BPH_LIST[i];
                    if (cand == ctx->current_bph) continue;
                    double T = 3600.0 / (double)cand;
                    double sc = tg_phase_score(evw, wc, T);
                    if (sc > best_score) { best_score = sc; best_T = T; best_bph = cand; }
                }

                /* A challenger must clear the lock threshold and beat
                 * the locked score by a solid margin. */
                if (best_bph != 0 && best_score >= 0.7 &&
                    best_score > locked_score + 0.15) {
                    ctx->rate_challenge_count++;
                    if (ctx->rate_challenge_count >= 2) {
                        ctx->sync.synced = 0;   /* force re-detect */
                    }
                } else {
                    ctx->rate_challenge_count = 0;
                }
                (void)best_T;
            }
        }
    }

    /* V5.14: maintain the phase-gated C expectation from this block's
     * emitted beats. The detector has already applied selection to
     * these C events using the offset from the previous block; here we
     * read the (corrected) t_AC of each beat and evolve the EMA, then
     * push the update to the detector for the next block. Operating on
     * the detector's post-selection output means a corrected beat reads
     * as in-window (trusted) and a beat the detector could NOT correct
     * (no in-window cluster >= 35% of the raw max) reads as out-of-
     * window (distrusted) -- exactly the Phase 0 semantics. */
    if (ctx->sync.synced && (ctx->c_seeding || ctx->c_expected_ema > 0.0)) {
        double last_a = -1.0;
        double period = ctx->current_beat_period;
        double plaus_lo = TG_CSEL_PLAUS_SKIP_FRAC * period + TG_CSEL_DWELL_S;
        double plaus_hi = TG_CSEL_PLAUS_HI_FRAC * period;
        for (size_t i = 0; i < raw_count; ++i) {
            tg_raw_event_t *e = &ctx->raw_events[i];
            if (e->is_onset) {            /* A event */
                last_a = e->time_seconds;
                continue;
            }
            if (last_a < 0.0) continue;   /* C with no preceding A */
            double tac = e->time_seconds - last_a;
            last_a = -1.0;

            /* --- Seeding phase: collect plausible beats, then seed --- */
            if (ctx->c_seeding) {
                if (tac >= plaus_lo && tac <= plaus_hi &&
                    ctx->c_seed_count < TG_CSEL_SEED_N) {
                    ctx->c_seed_buf[ctx->c_seed_count++] = tac;
                }
                if (ctx->c_seed_count >= TG_CSEL_SEED_N) {
                    double s[TG_CSEL_SEED_N];
                    memcpy(s, ctx->c_seed_buf, sizeof s);
                    for (int a = 0; a < TG_CSEL_SEED_N; ++a)
                        for (int b = a+1; b < TG_CSEL_SEED_N; ++b)
                            if (s[b] < s[a]) { double t=s[a]; s[a]=s[b]; s[b]=t; }
                    /* median of an even-sized sorted set */
                    ctx->c_expected_ema = 0.5 * (s[TG_CSEL_SEED_N/2 - 1]
                                                 + s[TG_CSEL_SEED_N/2]);
                    ctx->c_seeding      = 0;
                    tg_detector_set_c_expected_offset(&ctx->det,
                                                      ctx->c_expected_ema);
                }
                continue;
            }

            /* --- Active phase: trust / freeze / re-anchor --- */
            {
                double ema = ctx->c_expected_ema;
                double w = TG_CSEL_WINDOW_FLOOR_S;
                if (TG_CSEL_WINDOW_FRAC * ema > w) w = TG_CSEL_WINDOW_FRAC * ema;
                if (fabs(tac - ema) <= w) {
                    /* trusted / corrected -> update, reset streak */
                    ctx->c_expected_ema += TG_CSEL_EMA_ALPHA * (tac - ema);
                    ctx->c_reanchor_streak = 0;
                } else {
                    /* distrusted -> freeze EMA; feed re-anchor streak
                     * only with plausible values */
                    if (tac >= plaus_lo && tac <= plaus_hi) {
                        ctx->c_reanchor_hist[ctx->c_reanchor_streak
                                             % TG_CSEL_REANCHOR_N] = tac;
                        ctx->c_reanchor_streak++;
                        if (ctx->c_reanchor_streak >= TG_CSEL_REANCHOR_N) {
                            double mn = 1e9, mx = 0.0;
                            for (int k = 0; k < TG_CSEL_REANCHOR_N; ++k) {
                                double v = ctx->c_reanchor_hist[k];
                                if (v < mn) mn = v;
                                if (v > mx) mx = v;
                            }
                            if (mn > 0.0 && mx / mn <= TG_CSEL_REANCHOR_SPREAD) {
                                double s[TG_CSEL_REANCHOR_N];
                                memcpy(s, ctx->c_reanchor_hist, sizeof s);
                                for (int a = 0; a < TG_CSEL_REANCHOR_N; ++a)
                                    for (int b = a+1; b < TG_CSEL_REANCHOR_N; ++b)
                                        if (s[b] < s[a]) {
                                            double t = s[a]; s[a] = s[b]; s[b] = t;
                                        }
                                ctx->c_expected_ema =
                                    0.5 * (s[TG_CSEL_REANCHOR_N/2 - 1]
                                           + s[TG_CSEL_REANCHOR_N/2]);
                            }
                            ctx->c_reanchor_streak = 0;
                        }
                    } else {
                        ctx->c_reanchor_streak = 0;
                    }
                }
            }
        }
        tg_detector_set_c_expected_offset(&ctx->det, ctx->c_expected_ema);
    }

    if (prev_synced && !ctx->sync.synced) {
        result->sync_lost_event = 1;
        ctx->current_bph = 0;
        ctx->current_beat_period = 0.0;
        ctx->current_ac_offset = 0.0;
        ctx->c_expected_ema = 0.0;
        ctx->c_reanchor_streak = 0;
        tg_detector_set_c_expected_offset(&ctx->det, 0.0);
        ctx->ev_history_count = 0;
        ctx->ev_history_head  = 0;
        ctx->rate_check_time = 0.0;
        ctx->rate_challenge_count = 0;
        tg_detector_set_min_silence  (&ctx->det, 0.020);
        tg_detector_set_min_a_interval(&ctx->det, 0.0);
        tg_detector_set_c_search_skip(&ctx->det, 0.003);  /* back to default */
    }

    /* Build sync_status */
    if (ctx->cfg.bph_mode == TG_BPH_MODE_MANUAL) {
        if (ctx->sync.synced) {
            result->sync_status  = TG_SYNC_SYNCED;
            result->detected_bph = ctx->cfg.manual_bph;
        } else if (try_detect) {
            result->sync_status  = TG_SYNC_MISMATCH;
            result->detected_bph = ctx->cfg.manual_bph;
        } else {
            result->sync_status  = TG_SYNC_NOT_SYNCED;
            result->detected_bph = ctx->cfg.manual_bph;
        }
    } else {
        if (ctx->sync.synced) {
            result->sync_status  = TG_SYNC_SYNCED;
            result->detected_bph = ctx->current_bph;
        } else {
            result->sync_status  = TG_SYNC_NOT_SYNCED;
            result->detected_bph = 0;
        }
    }
    result->measured_period_s = ctx->current_beat_period;

    /* V5.7: append this batch's raw events to the pending queue with
     * primary/onset placement applied. Events here are NOT yet released
     * to the caller -- they wait until the detector's release watermark
     * passes their sample_index. */
    if (raw_count > 0) {
        if (ensure_pending_events(ctx, ctx->pend_event_count + raw_count) != 0)
            return -2;
        int pre_sync = (ctx->current_bph <= 0);
        for (size_t i = 0; i < raw_count; ++i) {
            if (pre_sync && ctx->cfg.suppress_pre_sync_events) continue;
            tg_event_t *ev = &ctx->pend_events[ctx->pend_event_count++];
            const tg_raw_event_t *r = &ctx->raw_events[i];
            int is_a = r->is_onset;

            ev->type        = is_a ? TG_EVENT_A : TG_EVENT_C;
            ev->is_pre_sync = pre_sync;
            ev->peak_value  = r->peak_value;

            /* V5.4: choose primary timing per c_placement (C only).
             * For A events the raw timing IS the onset; nothing to
             * choose. For C events:
             *   PEAK  -> primary = peak (raw event's main fields)
             *   ONSET -> primary = onset, falling back to peak if
             *            onset detection failed for this beat */
            int use_onset_primary =
                (!is_a)
                && (ctx->cfg.c_placement == TG_C_PLACEMENT_ONSET)
                && (r->onset_valid != 0);

            if (use_onset_primary) {
                ev->sample_index      = r->onset_sample_index;
                ev->sub_sample_offset = r->onset_sub_sample_offset;
                ev->time_seconds      = r->onset_time_seconds;
            } else {
                ev->sample_index      = r->sample_index;
                ev->sub_sample_offset = r->sub_sample_offset;
                ev->time_seconds      = r->time_seconds;
            }

            /* V5.4: always populate onset metadata fields. For A
             * events these are zeroed at the detector. For C events
             * they reflect the onset detection result. */
            ev->onset_sample_index      = r->onset_sample_index;
            ev->onset_sub_sample_offset = r->onset_sub_sample_offset;
            ev->onset_time_seconds      = r->onset_time_seconds;
            ev->onset_valid             = r->onset_valid;
        }
    }

    /* V5.7: append this block's envelope + threshold samples to the
     * pending buffer (also not yet released to the caller). On first
     * append after a compaction, pend_first_abs follows the running
     * input counter; thereafter samples are simply appended. */
    if (num_samples > 0) {
        if (ensure_pending(ctx, ctx->pend_count + num_samples) != 0) return -2;
        if (ctx->pend_count == 0) {
            ctx->pend_first_abs = ctx->total_env_samples_in;
        }
        memcpy(ctx->pend_env + ctx->pend_count, ctx->buf_env,
               num_samples * sizeof(float));
        memcpy(ctx->pend_thr + ctx->pend_count, ctx->buf_onset_thr,
               num_samples * sizeof(float));
        /* V5.8: copy raw waveform per the configured mode. The HPF
         * output lives in buf_filt (already computed for the envelope
         * pipeline); the literal input is `pcm` itself. */
        const float *raw_src =
            (ctx->cfg.raw_pcm_mode == TG_RAW_PCM_INPUT) ? pcm : ctx->buf_filt;
        memcpy(ctx->pend_raw + ctx->pend_count, raw_src,
               num_samples * sizeof(float));
        ctx->pend_count += num_samples;
    }
    ctx->total_env_samples_in += num_samples;

    /* V5.7: read the detector's release watermark. Everything with
     * abs index < watermark is safe to surface: by the watermark's
     * contract no future event will ever be stamped at-or-before it.
     *
     * Release window for this call: [released_abs, watermark).
     * That's a contiguous prefix of the pending buffer. */
    uint64_t watermark = tg_detector_get_release_watermark(&ctx->det);
    if (watermark < ctx->released_abs) watermark = ctx->released_abs;
    if (watermark > ctx->total_env_samples_in) watermark = ctx->total_env_samples_in;

    uint64_t win_start = ctx->released_abs;
    uint64_t win_end   = watermark;
    size_t   win_len   = (size_t)(win_end - win_start);

    /* Copy released envelope, threshold, and raw samples to the
     * caller-visible scratch buffers. They live at
     * pend_env[win_start - pend_first_abs ..]. V5.8: pend_raw moves
     * in lockstep, populated according to raw_pcm_mode. */
    if (win_len > 0) {
        if (ensure_out_window(ctx, win_len) != 0) return -2;
        size_t off = (size_t)(win_start - ctx->pend_first_abs);
        memcpy(ctx->out_env, ctx->pend_env + off, win_len * sizeof(float));
        memcpy(ctx->out_thr, ctx->pend_thr + off, win_len * sizeof(float));
        memcpy(ctx->out_raw, ctx->pend_raw + off, win_len * sizeof(float));
    }
    result->processed_pcm              = ctx->out_env;
    result->processed_pcm_len          = win_len;
    result->processed_pcm_start_sample = win_start;
    result->onset_threshold_series     = ctx->out_thr;
    result->onset_threshold_series_len = win_len;
    result->processed_pcm_raw          = ctx->out_raw;
    result->processed_pcm_raw_len      = win_len;

    /* Compact pending samples: drop the released prefix. */
    if (win_len > 0) {
        size_t off  = (size_t)(win_end - ctx->pend_first_abs);
        size_t keep = ctx->pend_count - off;
        if (keep > 0) {
            memmove(ctx->pend_env, ctx->pend_env + off, keep * sizeof(float));
            memmove(ctx->pend_thr, ctx->pend_thr + off, keep * sizeof(float));
            memmove(ctx->pend_raw, ctx->pend_raw + off, keep * sizeof(float));
        }
        ctx->pend_count     = keep;
        ctx->pend_first_abs = win_end;
    }

    /* Release pending events with sample_index < watermark. The queue
     * is in detector-emission order, which is monotonic in sample_index
     * for normal inputs, but we scan defensively and compact in case
     * an out-of-order edge case ever appears. */
    size_t emit_count = 0;
    if (ctx->pend_event_count > 0) {
        if (ensure_out_events(ctx, ctx->pend_event_count) != 0) return -2;
        size_t keep = 0;
        for (size_t i = 0; i < ctx->pend_event_count; ++i) {
            tg_event_t *qe = &ctx->pend_events[i];
            if (qe->sample_index < win_end) {
                ctx->out_events[emit_count++] = *qe;
            } else {
                ctx->pend_events[keep++] = *qe;
            }
        }
        ctx->pend_event_count = keep;
    }
    result->events     = ctx->out_events;
    result->num_events = emit_count;

    ctx->released_abs = win_end;

    /* Detector state for diagnostics */
    {
        double onset_thr, min_peak_thr, eff_noise, ref_peak;
        tg_detector_get_thresholds(&ctx->det, &onset_thr, &min_peak_thr,
                                   &eff_noise, &ref_peak);
        result->onset_threshold    = (float)onset_thr;
        result->min_peak_threshold = (float)min_peak_thr;
        result->noise_floor        = (float)eff_noise;
        result->reference_peak     = (float)ref_peak;
    }

    ctx->total_samples_processed += num_samples;
    return 0;
}

int tg_flush(tg_context_t *ctx, tg_result_t *result) {
    if (!ctx || !result) return -1;
    /* V5.7: no delay line to drain. We just need to push enough
     * trailing silence so that any burst currently in progress can
     * confirm and emit. burst_end_samples + a small margin is
     * sufficient -- the release watermark will then advance past
     * that final burst and flush everything still pending. */
    size_t n = ctx->det.burst_end_samples + 32;
    if (n == 0) { memset(result, 0, sizeof(*result)); return 0; }
    float *silent = (float*)calloc(n, sizeof(float));
    if (!silent) return -2;
    int rc = tg_process(ctx, silent, n, result);
    free(silent);
    return rc;
}

void tg_reset(tg_context_t *ctx) {
    if (!ctx) return;
    tg_hpf_reset     (&ctx->hpf);
    tg_envelope_reset(&ctx->env);
    tg_detector_reset(&ctx->det);
    tg_detector_set_min_silence  (&ctx->det, 0.020);
    tg_detector_set_min_a_interval(&ctx->det, 0.0);
    tg_sync_init(&ctx->sync);
    ctx->current_bph         = 0;
    ctx->current_beat_period = 0.0;
    ctx->current_ac_offset   = 0.0;
    ctx->c_expected_ema      = 0.0;
    ctx->c_reanchor_streak   = 0;
    tg_detector_set_c_expected_offset(&ctx->det, 0.0);
    ctx->ev_history_count    = 0;
    ctx->ev_history_head     = 0;
    ctx->rate_check_time     = 0.0;
    ctx->rate_challenge_count = 0;
    /* V5.7: clear pending buffers + event queue + release watermark. */
    ctx->pend_count             = 0;
    ctx->pend_first_abs         = 0;
    ctx->pend_event_count       = 0;
    ctx->released_abs           = 0;
    ctx->total_env_samples_in   = 0;
    ctx->total_samples_processed = 0;
}

double tg_get_onset_fraction   (const tg_context_t *ctx) {
    return ctx ? tg_detector_get_onset_fraction(&ctx->det) : 0.0;
}
double tg_get_min_peak_fraction(const tg_context_t *ctx) {
    return ctx ? tg_detector_get_min_peak_fraction(&ctx->det) : 0.0;
}
void   tg_set_onset_fraction   (tg_context_t *ctx, double frac) {
    if (ctx) tg_detector_set_onset_fraction(&ctx->det, frac);
}
void   tg_set_min_peak_fraction(tg_context_t *ctx, double frac) {
    if (ctx) tg_detector_set_min_peak_fraction(&ctx->det, frac);
}

/* V5.4 */
tg_c_placement_t tg_get_c_placement(const tg_context_t *ctx) {
    return ctx ? ctx->cfg.c_placement : TG_C_PLACEMENT_PEAK;
}
void tg_set_c_placement(tg_context_t *ctx, tg_c_placement_t mode) {
    if (!ctx) return;
    if (mode != TG_C_PLACEMENT_PEAK && mode != TG_C_PLACEMENT_ONSET) return;
    ctx->cfg.c_placement = mode;
}

/* V5.8: runtime raw-PCM output mode control. Effective on the next
 * tg_process call; samples already in the pending release buffer
 * keep whatever mode they were captured under. */
tg_raw_pcm_mode_t tg_get_raw_pcm_mode(const tg_context_t *ctx) {
    return ctx ? ctx->cfg.raw_pcm_mode : TG_RAW_PCM_HPF;
}
void tg_set_raw_pcm_mode(tg_context_t *ctx, tg_raw_pcm_mode_t mode) {
    if (!ctx) return;
    if (mode != TG_RAW_PCM_HPF && mode != TG_RAW_PCM_INPUT) return;
    ctx->cfg.raw_pcm_mode = mode;
}
