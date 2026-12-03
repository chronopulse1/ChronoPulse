/* Timegrapher.h - V5.0 detection layer.
 *
 * libtimegrapher provides ONLY signal detection and BPH/sync tracking
 * for mechanical-watch audio. Per-event amplitude, predicted-time gate,
 * autocorrelation, and other analytics live in companion libraries
 * (libtgan, libtgacf) that consume the events emitted here.
 *
 * Streaming pipeline:
 *
 *     PCM (float32 mono)
 *       -> DC blocker (200 Hz HPF)
 *       -> envelope (full-wave rectify + 0.15 ms LPF)
 *       -> silence-based onset detector
 *       -> A and C event timestamps with sub-sample accuracy
 *       -> Rayleigh phase-score BPH detection + PLL sync tracker
 *
 * Output: tg_event_t carrying type, time, sample index, peak value,
 *         and is_pre_sync flag. NO amplitude, NO predicted time,
 *         NO parity, NO gate decision -- those are analytics.
 */
#ifndef TIMEGRAPHER_H
#define TIMEGRAPHER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================== enums ============================= */

typedef enum {
    TG_BPH_MODE_AUTO   = 0,
    TG_BPH_MODE_MANUAL = 1
} tg_bph_mode_t;

typedef enum {
    TG_SYNC_NOT_SYNCED = 0,
    TG_SYNC_SYNCED     = 1,
    TG_SYNC_MISMATCH   = 2     /* manual BPH set but signal doesn't match */
} tg_sync_status_t;

typedef enum {
    TG_EVENT_UNKNOWN = 0,
    TG_EVENT_A       = 1,      /* unlock                             */
    TG_EVENT_C       = 2       /* drop / lock                        */
} tg_event_type_t;

/* V5.4: C-event timing placement.
 *
 * The detector finds a C event in two stages: the C cluster's peak
 * (envelope max past the C-search-skip window) and, optionally, the
 * C cluster's onset (rising-edge crossing of half the peak's height,
 * found by walking back from the peak).
 *
 * c_placement controls which timing fills the primary fields of
 * tg_event_t (sample_index, sub_sample_offset, time_seconds). The
 * other timing is always available as metadata via the onset_*
 * fields when found.
 *
 * PEAK (default, V5.0-V5.3 behavior): primary timing is the C peak.
 * ONSET: primary timing is the C onset; falls back to peak if onset
 *        detection failed for that beat.
 */
typedef enum {
    TG_C_PLACEMENT_PEAK  = 0,
    TG_C_PLACEMENT_ONSET = 1
} tg_c_placement_t;

/* ===================== raw-PCM output mode (V5.8) =================== */
/*
 * processed_pcm_raw on tg_result_t is the time-domain waveform aligned
 * 1:1 with processed_pcm (the envelope). The mode selects WHICH
 * waveform you get:
 *
 *   INPUT : the literal float samples you fed to tg_process. Has
 *           whatever DC offset / sub-200 Hz rumble the microphone
 *           captured. Best when you want to see the original signal
 *           untouched.
 *
 *   HPF   : the HPF output (DC blocker, default cutoff 200 Hz). Same
 *           tick waveforms but centred on zero with rumble removed.
 *           Sits on the same vertical axis as the envelope so the
 *           two plot cleanly on one trace. This is the default.
 *
 * Set at init via tg_config_t.raw_pcm_mode, or at runtime via
 * tg_set_raw_pcm_mode. A switch is safe mid-stream; only future
 * samples are affected (pending samples already in the release buffer
 * remain in whatever mode they were captured under).
 */
typedef enum {
    TG_RAW_PCM_HPF   = 0,   /* default: HPF output (DC-blocked) */
    TG_RAW_PCM_INPUT = 1    /* truly raw input PCM              */
} tg_raw_pcm_mode_t;

/* ========================== configuration ========================= */

typedef struct {
    /* Required */
    double         sample_rate;        /* Hz, e.g. 48000              */
    tg_bph_mode_t  bph_mode;
    int            manual_bph;         /* used when bph_mode == MANUAL*/

    /* Optional - 0 = library default */
    double  hpf_cutoff_hz;             /* default 200.0               */
    double  envelope_smooth_ms;        /* default 0.15                */
    double  event_min_separation_ms;   /* refractory, default 2.0     */
    double  sync_tolerance_pct;        /* default 3.0                 */
    double  auto_detect_seconds;       /* default 1.5                 */
    int     sync_loss_misses;          /* default 12                  */
    double  pll_period_gain;           /* default 0.01                */
    double  pll_ac_gain;               /* default 0.05                */

    /* Detector threshold tuning (init-time; runtime via tg_set_*).
     * Both 0 -> use built-in defaults: 0.03 onset, 0.20 min-peak. */
    double  onset_fraction_init;
    double  min_peak_fraction_init;

    /* If 1, drop events emitted before BPH lock from the output. */
    int     suppress_pre_sync_events;

    /* V5.4: C-event timing placement. Default 0 = TG_C_PLACEMENT_PEAK
     * (backward compatible with V5.3 and earlier). Runtime changes
     * via tg_set_c_placement(). */
    tg_c_placement_t c_placement;

    /* V5.8: which waveform fills tg_result_t.processed_pcm_raw.
     * Default 0 = TG_RAW_PCM_HPF (DC-blocked output, sits on the
     * same axis as the envelope for clean joint plotting). Set to
     * TG_RAW_PCM_INPUT for the literal input PCM. Runtime changes
     * via tg_set_raw_pcm_mode(). */
    tg_raw_pcm_mode_t raw_pcm_mode;
} tg_config_t;

void tg_config_default(tg_config_t *cfg);

/* ============================ events ============================== */

typedef struct {
    /* Primary timing (chosen per c_placement for C events; for A
     * events this is always the onset). */
    double           time_seconds;     /* sub-sample accurate            */
    uint64_t         sample_index;     /* integer absolute sample index  */
    double           sub_sample_offset;/* in [-0.5, +0.5]                */
    float            peak_value;       /* envelope value at peak         */
    tg_event_type_t  type;
    int              is_pre_sync;      /* 1 if before BPH lock           */

    /* V5.4: C-event onset metadata. Populated for C events when the
     * backward-walk algorithm successfully locates the C cluster's
     * rising edge. Zero / 0 for A events and for C events where
     * onset detection failed (e.g. very noisy signals).
     *
     * onset_time_seconds == (onset_sample_index + onset_sub_sample_offset) / sample_rate.
     *
     * In TG_C_PLACEMENT_ONSET mode, the primary timing fields above
     * carry the same value as the onset_* fields here (i.e. onset is
     * promoted to primary; the original peak is no longer reported).
     * In TG_C_PLACEMENT_PEAK mode, the primary fields carry the peak
     * and these onset_* fields are populated as metadata. */
    uint64_t         onset_sample_index;
    double           onset_sub_sample_offset;
    double           onset_time_seconds;
    int              onset_valid;      /* 1 if onset fields are populated */
} tg_event_t;

/* ============================ result ============================== */

typedef struct {
    /* Sync state */
    tg_sync_status_t  sync_status;
    int               detected_bph;
    double            measured_period_s;   /* PLL-tracked beat period   */

    /* Events emitted in THIS call. Pointer is owned by the context;
     * remains valid until the next tg_process / tg_flush / tg_destroy.
     * Every event's sample_index lies within the processed_pcm window
     * returned in THIS call -- they're mutually consistent (V5.7). */
    tg_event_t       *events;
    size_t            num_events;

    /* Envelope for the window released in THIS call. processed_pcm[0]
     * corresponds to absolute input sample processed_pcm_start_sample.
     *
     * (V5.7) The library holds samples and events in pending buffers
     * until the detector's release watermark advances past them, then
     * releases an aligned (PCM, threshold, events) tuple. For any
     * event in result.events:
     *
     *     local_offset = event.sample_index - processed_pcm_start_sample
     *
     * is in [0, processed_pcm_len), so callers can index the envelope
     * by event directly. Replaces a former 50 ms delay line that
     * placed PCM BEHIND events instead of aligning them. */
    float            *processed_pcm;
    size_t            processed_pcm_len;
    uint64_t          processed_pcm_start_sample;

    /* V5.7: per-sample onset-detection threshold for the same window,
     * aligned 1:1 with processed_pcm (same length, same start sample).
     * onset_threshold_series[i] is the exact threshold the envelope
     * sample processed_pcm[i] was tested against by the detector.
     * Plot it as a curve over the envelope to see exactly where the
     * detector fires. Pointer is owned by the context; valid until
     * the next tg_process / tg_flush / tg_destroy. */
    float            *onset_threshold_series;
    size_t            onset_threshold_series_len;

    /* V5.8: time-domain waveform for the same window as processed_pcm,
     * aligned 1:1 (same length, same start sample). Contents depend on
     * the raw_pcm_mode setting:
     *
     *   TG_RAW_PCM_HPF   (default): HPF output (DC-blocked, rumble
     *                    removed). Bipolar; same vertical axis as the
     *                    envelope; plots cleanly under processed_pcm.
     *
     *   TG_RAW_PCM_INPUT: the literal input PCM that was fed to
     *                    tg_process for this window.
     *
     * Either way, processed_pcm_raw_len == processed_pcm_len. Pointer
     * is owned by the context; valid until the next tg_process /
     * tg_flush / tg_destroy. */
    float            *processed_pcm_raw;
    size_t            processed_pcm_raw_len;

    /* One-shot edge flags */
    int               sync_lost_event;
    int               sync_acquired_event;
    /* V5.6: set for one tg_process call when the detector observed
     * a large amplitude jump (>= 10x baseline) and the library
     * flushed adaptive state to recover from a polluted prelude
     * (e.g. ambient noise before the watch arrives on the mic). */
    int               detector_reset_event;

    /* Detector state (instantaneous) for diagnostics / UI */
    float             onset_threshold;
    float             min_peak_threshold;
    float             noise_floor;
    float             reference_peak;
} tg_result_t;

/* ============================== API =============================== */

typedef struct tg_context tg_context_t;

tg_context_t *tg_init   (const tg_config_t *cfg);
void          tg_destroy(tg_context_t *ctx);

/* Feed a chunk of float32 mono PCM. Returns 0 on success. */
int tg_process(tg_context_t *ctx,
               const float  *pcm,
               size_t        num_samples,
               tg_result_t  *result);

/* Flush at end-of-stream: pushes a short tail of silence so any burst
 * still in progress can confirm and emit its event, then advances the
 * release watermark past it so all remaining pending PCM, thresholds,
 * and events surface in the returned result. Call once after the last
 * tg_process. (V5.7: no longer drains a fixed-length delay line --
 * the delay line was removed in favor of watermark-driven release --
 * but flush is still needed to close out an in-progress burst.) */
int tg_flush  (tg_context_t *ctx, tg_result_t *result);

/* Clear all runtime state. Configuration is preserved. */
void tg_reset (tg_context_t *ctx);

/* Runtime threshold tuning (clamped [0.001, 0.9]; effective next sample). */
double tg_get_onset_fraction   (const tg_context_t *ctx);
double tg_get_min_peak_fraction(const tg_context_t *ctx);
void   tg_set_onset_fraction   (tg_context_t *ctx, double frac);
void   tg_set_min_peak_fraction(tg_context_t *ctx, double frac);

/* V5.4: runtime C-event placement control. Effective on the next
 * burst. */
tg_c_placement_t tg_get_c_placement(const tg_context_t *ctx);
void             tg_set_c_placement(tg_context_t *ctx, tg_c_placement_t mode);

/* V5.8: runtime raw-PCM output mode control. Safe to flip at any
 * time; only samples fed after the call are captured under the new
 * mode. Pending samples in the release buffer keep whatever mode
 * was in effect when they were captured. */
tg_raw_pcm_mode_t tg_get_raw_pcm_mode(const tg_context_t *ctx);
void              tg_set_raw_pcm_mode(tg_context_t *ctx, tg_raw_pcm_mode_t mode);

#ifdef __cplusplus
}
#endif

#endif /* TIMEGRAPHER_H */
