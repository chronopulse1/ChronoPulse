#ifndef TGW_SYNTH_H
#define TGW_SYNTH_H

/*
 * Tgw_synth.h - streaming synthetic mechanical-watch PCM generator.
 *
 * ---------------------------------------------------------------------------
 * PURPOSE
 * ---------------------------------------------------------------------------
 * Tgw_synth generates a continuous mono float-PCM stream that imitates the
 * sound a microphone picks up from a running mechanical watch. It exists to
 * exercise detectors and timegrapher software - in particular libtgwave -
 * against a signal whose every shock has an exactly known ground-truth time.
 *
 * It is the streaming C counterpart of libtgwave: same project, same C ABI
 * style (tgw_synth_* functions, tgw_synth_*_t types, extern "C"), but it is
 * a signal SOURCE rather than an analyzer.
 *
 * ---------------------------------------------------------------------------
 * WHAT IT MODELS - THE FIVE ESCAPEMENT SHOCKS
 * ---------------------------------------------------------------------------
 * A Swiss-lever escapement makes five distinct mechanical impacts per beat.
 * Tgw_synth places all five, every beat, as the ground truth:
 *
 *     1. UNLOCK       - the pallet horn frees the escape tooth
 *     2. IMPULSE_BEG  - the escape tooth meets the pallet impulse face
 *     3. IMPULSE_END  - the tooth leaves the impulse face
 *     4. DROP         - the next tooth falls onto the locking face (loudest)
 *     5. LOCK         - the tooth settles; the balance swings on freely
 *
 * A legacy timegrapher sees only two of these: its "A" event is the UNLOCK
 * shock and its "C" event is the DROP shock. Tgw_synth emits all five so a
 * five-shock analyzer can be validated, while remaining compatible with the
 * classic A/C view (A = shock 1, C = shock 4).
 *
 * Each shock is rendered as a CAUSAL damped sinusoid: silence, then a strike
 * at the shock onset, then an exponential ringdown. There is no energy before
 * the onset, so the onset time is the unambiguous ground-truth timestamp.
 *
 * ---------------------------------------------------------------------------
 * STREAMING CONTRACT
 * ---------------------------------------------------------------------------
 * The generator is stateful and pull-driven. The caller owns the output
 * buffer; each call fills the next contiguous block of samples:
 *
 *     tgw_synth_t stream;
 *     tgw_synth_config_t cfg;
 *     tgw_synth_realistic_config(&cfg);
 *     tgw_synth_init(&stream, &cfg, err, sizeof err);
 *
 *     tgw_synth_event_t  ev[8];
 *     float              buf[1024];
 *     for (;;) {
 *         tgw_synth_fill_result_t r =
 *             tgw_synth_fill(&stream, buf, 1024, ev, 8);
 *         ... consume r.samples_written audio samples ...
 *         ... consume r.events_written ground-truth beats ...
 *     }
 *
 *   - The stream begins at absolute sample index 0 after init / reset.
 *   - Each fill continues exactly where the previous fill stopped.
 *   - Any block size is valid, including odd sizes such as 257.
 *   - A beat's shock packet may begin in one block and finish in a later
 *     one; resonator, noise-filter and RNG state persist across blocks.
 *   - The event side-channel is optional: pass events = NULL, capacity = 0
 *     for audio only. It does not affect the generated audio.
 *   - Output is fully deterministic: identical config + identical block
 *     sequence produce identical samples, and the audio is independent of
 *     how the caller chunks its fill calls.
 *
 * ---------------------------------------------------------------------------
 * UNITS - READ THIS TO AVOID THE COMMON MISTAKE
 * ---------------------------------------------------------------------------
 * pcm_peak_amplitude   Digital loudness only: a normalized float-PCM
 *                      full-scale fraction in [0, 1]. NOT a watch property.
 *
 * amplitude_deg        The mechanical balance amplitude in degrees, the
 *                      quantity a timegrapher reports (e.g. 270). This drives
 *                      the unlock-to-drop TIME; it has nothing to do with
 *                      how loud the PCM is.
 *
 * lift_angle_deg       The escapement lift angle in degrees, combined with
 *                      amplitude_deg to derive the unlock-to-drop time.
 *
 * timing_jitter_us,    Tiny per-beat timing perturbations, kept in
 * bph_wander_*_us      microseconds because they are small next to the beat.
 *
 * Build (C99 or later):
 *   cc -O2 -std=c11 -Wall -Wextra -c Tgw_synth.c
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ========================== fixed limits =========================== */

/* Supported sample-rate range, Hz. */
#define TGW_SYNTH_FS_MIN          48000.0
#define TGW_SYNTH_FS_MAX          384000.0

/* Supported beat-rate range, beats per hour. The lower bound is a slow
 * pocket watch; the upper bound covers exotic high-frequency movements.
 * NOTE: the five-shock pattern is laid out correctly across this whole
 * range, but a downstream phase labeller may lose reliability above
 * ~72000 BPH because the shocks crowd together. Every production watch
 * (18000-36000 typical) is far inside the reliable region. */
#define TGW_SYNTH_BPH_MIN         3600.0
#define TGW_SYNTH_BPH_MAX         360000.0

/* Rate error, seconds per day. */
#define TGW_SYNTH_RATE_MIN_SPD   (-999.0)
#define TGW_SYNTH_RATE_MAX_SPD    999.0

/* Beat error magnitude, milliseconds (sign allowed both ways). */
#define TGW_SYNTH_BEATERR_MAX_MS  9.9

/* Balance amplitude, degrees. */
#define TGW_SYNTH_AMP_MIN_DEG     80.0
#define TGW_SYNTH_AMP_MAX_DEG     360.0

/* Lift angle, degrees. */
#define TGW_SYNTH_LIFT_MIN_DEG    10.0
#define TGW_SYNTH_LIFT_MAX_DEG    90.0

/* The escapement makes exactly five shocks per beat. */
#define TGW_SYNTH_NUM_SHOCKS      5

/* Upper bound on shock packets sounding at the same instant. One beat's
 * packet normally finishes before the next begins; this headroom covers
 * high-BPH cases where a long ringdown tail overlaps the following beat. */
#define TGW_SYNTH_MAX_ACTIVE_PACKETS  8

/* ============================== enums ============================== */

/* Which of the five escapement shocks a ground-truth record describes.
 * The numbering matches libtgwave's tgw_shock_phase_t exactly, so a
 * simulator event and a libtgwave result can be compared directly. */
typedef enum {
    TGW_SYNTH_SHOCK_UNLOCK      = 1,
    TGW_SYNTH_SHOCK_IMPULSE_BEG = 2,
    TGW_SYNTH_SHOCK_IMPULSE_END = 3,
    TGW_SYNTH_SHOCK_DROP        = 4,
    TGW_SYNTH_SHOCK_LOCK        = 5
} tgw_synth_shock_phase_t;

/* A beat's parity. Beats alternate tick / tock; the two can be given
 * slightly different spectra (see enable_tick_tock_spectral_diff) to
 * imitate the asymmetry of a real movement. */
typedef enum {
    TGW_SYNTH_TICK = 0,   /* even beat_index */
    TGW_SYNTH_TOCK = 1    /* odd  beat_index */
} tgw_synth_beat_kind_t;

/* =========================== acoustics ============================= */

/* ============================== fixed limits ======================= */

/* Maximum number of resonant modes per shock. A real mechanical impact
 * excites several modes of the case+movement at once: a sharp high-
 * frequency tap from the contacting jewel itself, plus longer-lived
 * lower-frequency rings from the case. Measurements of real watch
 * recordings show 2-4 distinct spectral peaks per shock. */
#define TGW_SYNTH_MAX_MODES_PER_SHOCK 4

/* One resonant mode of a shock: a causal damped sinusoid component.
 * A shock can sum several of these to reproduce the multi-modal
 * spectra of real mechanical impacts. */
typedef struct tgw_synth_shock_mode {
    double amplitude;     /* linear, relative to pcm_peak_amplitude   */
    double tau_s;         /* ringdown time constant, seconds          */
    double carrier_hz;    /* dominant tone of this mode, Hz           */
} tgw_synth_shock_mode_t;

/* Acoustic description of one escapement shock. The shock is rendered
 * as the SUM of `num_modes` causal damped sinusoids:
 *
 *     s(t) = sum_i  amp_i * exp(-(t - t0) / tau_i)
 *                         * sin(2*pi * carrier_i * (t - t0))    t >= t0
 *          = 0                                                   t <  t0
 *
 * BACKWARD COMPATIBILITY: when num_modes == 0, the legacy single-mode
 * fields (amplitude/tau_s/carrier_hz at the top of the struct) are
 * used. When num_modes > 0, the legacy fields are ignored and the
 * `modes[]` array drives the synthesis - this is how the realistic
 * multi-mode archetypes are built.
 *
 * amplitude is a linear gain relative to pcm_peak_amplitude; DROP is
 * normally the loudest. tau_s sets how fast the strike rings down.
 * carrier_hz is the dominant tone of the impact. */
typedef struct tgw_synth_shock_spec {
    /* Legacy single-mode fields (used iff num_modes == 0). */
    double amplitude;     /* linear, relative to pcm_peak_amplitude    */
    double tau_s;         /* ringdown time constant, seconds           */
    double carrier_hz;    /* dominant carrier frequency, Hz            */

    /* Multi-mode synthesis. Set num_modes > 0 to use the modes[]
     * array; the legacy fields above are then ignored. */
    int                    num_modes;
    tgw_synth_shock_mode_t modes[TGW_SYNTH_MAX_MODES_PER_SHOCK];
} tgw_synth_shock_spec_t;

/* ========================= configuration =========================== */

/* Full generator configuration. Fill it with one of the three
 * tgw_synth_*_config() helpers, then override individual fields. Every
 * field is documented; a value of 0 is a real value, not "use default",
 * so always start from a helper. */
typedef struct tgw_synth_config {

    /* ---- stream basics ---- */
    double   sample_rate;         /* Hz; TGW_SYNTH_FS_MIN..FS_MAX            */
    double   bph;                 /* beats/hour; TGW_SYNTH_BPH_MIN..MAX      */
    double   start_time_s;        /* time of the first beat after reset; >=0 */
    uint64_t seed;                /* deterministic RNG seed                  */

    /* ---- horology: the timing model ---- */
    double rate_error_s_per_day;  /* +/-999; positive = fast = shorter beats */
    double beat_error_ms;         /* +/-9.9; timegrapher-style beat error.
                                   * Sign convention:
                                   *   beat_error_ms =
                                   *     0.5 * (tick->tock - tock->tick)     */
    double amplitude_deg;         /* balance amplitude; 80..360              */
    double lift_angle_deg;        /* escapement lift angle; 10..90           */
    int    derive_unlock_to_drop; /* 1 = derive the unlock->drop time from
                                   * amplitude_deg + lift_angle_deg; 0 = use
                                   * manual_unlock_to_drop_s verbatim        */
    double manual_unlock_to_drop_s;/* unlock->drop time when derive = 0      */
    double min_unlock_to_drop_s;  /* lower safety clamp on unlock->drop      */
    double max_unlock_to_drop_s;  /* upper safety clamp on unlock->drop      */

    /* ---- shock placement ----
     * UNLOCK sits at the beat onset (fraction 0) and DROP at the
     * unlock->drop interval (fraction 1). The other three shocks are
     * placed at these fractions OF the unlock->drop interval, so the
     * whole pattern scales correctly with BPH and amplitude. frac_lock
     * is > 1 because LOCK happens shortly after DROP. */
    double frac_impulse_begin;    /* default 0.18                            */
    double frac_impulse_end;      /* default 0.68                            */
    double frac_lock;             /* default 1.20                            */

    /* ---- acoustics ---- */
    double pcm_peak_amplitude;    /* master digital level; 0..1              */
    tgw_synth_shock_spec_t shocks[TGW_SYNTH_NUM_SHOCKS];
                                  /* index 0 = UNLOCK .. 4 = LOCK            */
    double tail_after_lock_s;     /* extra ring time after the LOCK shock,
                                   * so a packet's tail can be captured      */

    /* ---- noise ---- */
    double noise_rms;             /* band-limited noise RMS, normalized PCM  */
    double noise_low_hz;          /* noise band: high-pass corner, Hz        */
    double noise_high_hz;         /* noise band: low-pass corner, Hz         */

    /* ---- microphone / case colouration ---- */
    double mic_hpf_hz;            /* microphone high-pass corner, Hz; 0 = off*/
    double resonance1_hz;         /* case resonance 1: centre frequency, Hz  */
    double resonance1_q;          /* case resonance 1: quality factor        */
    double resonance1_gain;       /* case resonance 1: mix gain              */
    double resonance2_hz;         /* case resonance 2: centre frequency, Hz  */
    double resonance2_q;          /* case resonance 2: quality factor        */
    double resonance2_gain;       /* case resonance 2: mix gain              */

    /* ---- per-beat variation ---- */
    double timing_jitter_us;      /* +/- uniform jitter added to each beat
                                   * interval, microseconds                  */
    double bph_wander_depth_us;   /* random-walk interval-wander clamp, us   */
    double bph_wander_step_us;    /* random-walk step magnitude per beat, us */
    double amplitude_drift_depth; /* slow PCM-gain drift, fraction (0.08 =
                                   * +/-8%)                                  */
    double amplitude_drift_period_s;/* period of the gain-drift sinusoid, s  */
    double packet_gain_variation; /* per-beat random PCM-gain fraction       */
    double shape_delay_jitter_us; /* per-shock onset perturbation, us        */
    double shape_frequency_jitter;/* per-shock carrier variation, fraction   */
    double shape_decay_jitter;    /* per-shock tau variation, fraction       */

    /* ---- realism toggles (1 = on, 0 = off) ---- */
    int enable_shape_variation;   /* vary shock delay/frequency/decay/level  */
    int enable_amplitude_drift;   /* slow PCM-gain drift                     */
    int enable_resonance;         /* case-resonance colouration              */
    int enable_bandlimited_noise; /* band-limit the synthetic noise          */
    int enable_bph_wander;        /* small random-walk interval wander       */
    int enable_tick_tock_spectral_diff;/* tick and tock differ spectrally    */

} tgw_synth_config_t;

/* ===================== ground-truth event ========================== */

/* One escapement shock, exactly located. Emitted as part of a beat
 * event; the analyzer under test is graded against these times. */
typedef struct tgw_synth_shock {
    tgw_synth_shock_phase_t phase;        /* which of the five shocks      */
    double                  time_s;       /* exact onset, sub-sample       */
    uint64_t                sample_index; /* nearest integer sample        */
    double                  amplitude;    /* linear amplitude placed,
                                           * before noise/colouration      */
} tgw_synth_shock_t;

/* One beat of ground truth. The streaming counterpart of a legacy
 * timegrapher event, but it carries all five escapement shocks rather
 * than a single A/C marker. The classic A event is shocks[0] (UNLOCK),
 * the classic C event is shocks[3] (DROP). */
typedef struct tgw_synth_event {
    uint64_t              beat_index;    /* 0-based: beat 0, 1, 2, ...      */
    tgw_synth_beat_kind_t kind;          /* tick (even) or tock (odd)       */

    /* Beat anchor = the UNLOCK shock: the physical start of the beat. */
    double                time_s;        /* absolute onset, sub-sample      */
    uint64_t              sample_index;  /* nearest integer sample          */

    /* The five escapement shocks for this beat, ordered by time. */
    tgw_synth_shock_t     shocks[TGW_SYNTH_NUM_SHOCKS];
    int                   num_shocks;    /* always TGW_SYNTH_NUM_SHOCKS     */

    /* Derived timing, for cross-checking the analyzer's measurements. */
    double  unlock_to_drop_s;            /* t(DROP) - t(UNLOCK)             */
    double  interval_from_previous_us;   /* gap to the previous beat; 0 on
                                          * the first beat after reset      */
    double  applied_interval_offset_us;  /* signed beat-error contribution
                                          * for this interval (raw interval
                                          * difference is twice this)       */
    double  timing_jitter_us;            /* random jitter on this interval  */
    double  bph_wander_us;               /* random-walk wander, this beat   */

    /* Echo of the horology applied, for traceability. */
    double  packet_gain;                 /* PCM gain used for this beat     */
    double  amplitude_deg;               /* balance amplitude (from config) */
    double  lift_angle_deg;              /* lift angle      (from config)   */
} tgw_synth_event_t;

/* Per-fill bookkeeping returned by tgw_synth_fill(). */
typedef struct tgw_synth_fill_result {
    uint64_t first_sample_index;  /* absolute index of out_pcm[0]            */
    uint64_t next_sample_index;   /* absolute index the next fill will start */
    size_t   samples_written;     /* samples written; normally == out_count  */
    size_t   events_written;      /* beat events copied to the caller buffer */
    size_t   events_dropped;      /* beat events not copied (buffer full)    */
} tgw_synth_fill_result_t;

/* ===================== internal stream state =======================
 * The fields below are owned by the library. They are exposed only so
 * the caller can allocate a tgw_synth_t (on the stack or anywhere it
 * likes - the generator performs no heap allocation). Treat the struct
 * as opaque: read and write it only through the tgw_synth_* functions.
 */
typedef struct tgw_synth_packet {
    int      active;
    uint64_t start_sample;
    uint64_t end_sample;
    int      kind;
    double   polarity;
    double   gain;
    /* The five placed shocks. Each shock can have multiple resonant
     * modes (legacy single-mode shocks are stored as one mode with
     * num_modes[k] == 1). All positions are in absolute stream
     * coordinates. */
    double   shock_time_s [TGW_SYNTH_NUM_SHOCKS];
    int      num_modes    [TGW_SYNTH_NUM_SHOCKS];
    double   shock_amp    [TGW_SYNTH_NUM_SHOCKS][TGW_SYNTH_MAX_MODES_PER_SHOCK];
    double   shock_carrier[TGW_SYNTH_NUM_SHOCKS][TGW_SYNTH_MAX_MODES_PER_SHOCK];
    double   shock_tau    [TGW_SYNTH_NUM_SHOCKS][TGW_SYNTH_MAX_MODES_PER_SHOCK];
    /* For ground-truth reporting: the dominant (largest) mode's
     * amplitude per shock, kept separately for the legacy event
     * field that reports a scalar amplitude. */
    double   shock_amp_dominant[TGW_SYNTH_NUM_SHOCKS];
} tgw_synth_packet_t;

typedef struct tgw_synth {
    tgw_synth_config_t cfg;

    uint64_t absolute_sample_index;   /* next sample to be generated        */
    uint64_t beat_index;              /* next beat to be scheduled          */
    uint64_t next_beat_sample;        /* sample index of the next beat onset*/
    double   next_beat_time_s;        /* time of the next beat onset        */
    double   last_beat_time_s;        /* time of the previous beat onset    */

    double   current_wander_us;       /* random-walk wander accumulator     */
    double   pending_offset_us;       /* beat-error offset of next interval */
    double   pending_jitter_us;       /* jitter of the next interval        */

    uint64_t rng_state;               /* deterministic PRNG state           */

    tgw_synth_packet_t packets[TGW_SYNTH_MAX_ACTIVE_PACKETS];

    /* persistent filter state (carried across fill calls) */
    double res1_s1, res1_s2;
    double res2_s1, res2_s2;
    double noise_lp_state, noise_hp_state;
    double mic_hp_state;

    int    initialized;
} tgw_synth_t;

/* ============================== API ================================ */

/* ---- configuration helpers --------------------------------------- *
 *
 * Each fills *cfg with a complete, valid configuration. Always start
 * from one of these; never zero-initialise a config by hand.
 *
 *   clean      - no noise, no jitter, no drift, no colouration. A
 *                noise-free oracle for verifying timing equations.
 *   realistic  - field-recording conditions: band-limited noise,
 *                microphone high-pass, case resonance, beat jitter,
 *                amplitude drift, BPH wander, tick/tock asymmetry.
 *   default    - currently an alias of realistic.
 *
 * Preconditions:  cfg != NULL.
 * Postconditions: *cfg is fully populated and passes
 *                 tgw_synth_validate_config().
 */
void tgw_synth_clean_config    (tgw_synth_config_t *cfg);
void tgw_synth_realistic_config(tgw_synth_config_t *cfg);
void tgw_synth_default_config  (tgw_synth_config_t *cfg);

/* ---- movement archetype helpers ----------------------------------- *
 *
 * Each archetype helper calls tgw_synth_realistic_config() first, then
 * overrides the shock specs (and where appropriate the BPH, lift
 * angle, and amplitude) with a multi-mode model calibrated from real
 * recordings of that movement family. The output of one of these
 * helpers reproduces the spectrum, amplitude ratios and ringdown
 * characteristics of real microphone audio for that movement.
 *
 * Implemented archetypes:
 *
 *   nh35    - Japanese-auto family (Seiko NH35, NH39A). 21600 BPH.
 *             Distinctive feature: UNLOCK lives much higher in frequency
 *             (~19 kHz) than DROP (~12 kHz). UNLOCK and LOCK are quiet
 *             (~15-20% of DROP); IMPULSE is medium (~50% of DROP).
 *
 *   rolex   - Modern Rolex caliber family (3135, 3235). 28800 BPH.
 *             Stronger IMPULSE (~60% of DROP), quieter LOCK (~10%).
 *             All shocks in a tighter 12-16 kHz band; less spectral
 *             contrast between UNLOCK and DROP than NH35.
 *
 *   eta8215 - ETA-style auto family (Seiko 8215 in two cases).
 *             21600 BPH. Distinctive feature: all shocks except DROP
 *             are FAINT (UNLOCK and IMPULSE each ~20% of DROP, LOCK
 *             ~10%). All energy concentrated in the 16-19 kHz band.
 *
 *   watham  - Vintage wristwatch (Watham). 18000 BPH. Distinctive
 *             feature: LOUD all-around - IMPULSE ~72%, UNLOCK ~30%,
 *             LOCK ~44% of DROP. Heavier mechanical impacts.
 *
 *   st3600_merged - Stress-test archetype (ST3600). 21600 BPH but
 *             UNLOCK and IMPULSE_BEG are placed so close together
 *             that they often merge into one acoustic event - a
 *             real picker-failure case to test detector robustness
 *             on. */
void tgw_synth_archetype_nh35_config         (tgw_synth_config_t *cfg);
void tgw_synth_archetype_rolex_config        (tgw_synth_config_t *cfg);
void tgw_synth_archetype_eta8215_config      (tgw_synth_config_t *cfg);
void tgw_synth_archetype_watham_config       (tgw_synth_config_t *cfg);
void tgw_synth_archetype_st3600_merged_config(tgw_synth_config_t *cfg);

/* True if sample_rate is within the supported range. */
int  tgw_synth_is_supported_rate(double sample_rate);

/* Validate a configuration against every supported range and against
 * physical consistency (the five-shock pattern must fit inside one
 * beat). Returns 1 if valid. On failure returns 0 and, if err != NULL,
 * writes a human-readable description of the first problem found.
 *
 * Preconditions:  cfg != NULL. err may be NULL; if not, err_size > 0.
 */
int  tgw_synth_validate_config(const tgw_synth_config_t *cfg,
                               char *err, size_t err_size);

/* Compute the unlock-to-drop interval, in seconds, that the config
 * implies. If derive_unlock_to_drop is set this evaluates
 *
 *     unlock_to_drop = (2 * beat_period / pi)
 *                      * asin(lift_angle_deg / (2 * amplitude_deg))
 *
 * (beat_period = 3600 / bph). Otherwise it returns
 * manual_unlock_to_drop_s. The result is clamped to
 * [min_unlock_to_drop_s, max_unlock_to_drop_s] either way.
 *
 * Preconditions: cfg != NULL.
 */
double tgw_synth_compute_unlock_to_drop_s(const tgw_synth_config_t *cfg);

/* Initialise a caller-owned stream object. The stream holds only
 * timing, packet, filter and RNG state - it never owns an output
 * buffer and never allocates heap memory.
 *
 * Returns 1 on success. On failure returns 0 and, if err != NULL,
 * writes why (the cause is always a failed config validation).
 *
 * Preconditions:  s != NULL, cfg != NULL.
 * Postconditions: on success, s is ready for tgw_synth_fill(); the
 *                 stream is positioned at absolute sample 0 and the
 *                 first beat is scheduled at start_time_s.
 */
int  tgw_synth_init(tgw_synth_t *s, const tgw_synth_config_t *cfg,
                    char *err, size_t err_size);

/* Rewind a stream to its post-init state: absolute sample 0, beat 0,
 * all filter and RNG state cleared. The configuration is unchanged, so
 * a reset stream regenerates a bit-identical signal.
 *
 * Preconditions: s != NULL and previously initialised.
 */
void tgw_synth_reset(tgw_synth_t *s);

/* Release a stream. The generator holds no heap memory, so this only
 * clears the structure; it is provided for API symmetry and so callers
 * can adopt a consistent lifecycle. Safe to call on a NULL pointer.
 */
void tgw_synth_destroy(tgw_synth_t *s);

/* Generate the next contiguous block of audio.
 *
 *   out_pcm        caller-owned buffer; receives out_count normalized
 *                  float samples in [-1, +1].
 *   out_count      number of samples to generate; any value is valid.
 *   events         optional ground-truth side-channel; may be NULL.
 *   event_capacity number of entries events can hold; 0 if events NULL.
 *
 * Every beat whose UNLOCK shock falls inside this block produces one
 * tgw_synth_event_t. If more beats occur than event_capacity, the
 * surplus are counted in events_dropped and the audio is unaffected.
 *
 * Preconditions:  s != NULL and initialised; out_pcm != NULL when
 *                 out_count > 0; if events != NULL then event_capacity
 *                 describes its real length.
 * Postconditions: out_count samples written; the stream has advanced
 *                 by out_count samples; filter / RNG / packet state is
 *                 carried forward for the next call. The return value
 *                 reports sample and event counts.
 */
tgw_synth_fill_result_t tgw_synth_fill(tgw_synth_t *s,
                                       float *out_pcm, size_t out_count,
                                       tgw_synth_event_t *events,
                                       size_t event_capacity);

/* Absolute index of the next sample the stream will generate. */
uint64_t tgw_synth_current_sample_index(const tgw_synth_t *s);

/* Current stream time in seconds (= sample index / sample rate). */
double   tgw_synth_current_time_s(const tgw_synth_t *s);

/* Human-readable name ("UNLOCK", "DROP", ...) for a shock phase. */
const char *tgw_synth_shock_phase_name(tgw_synth_shock_phase_t phase);

#ifdef __cplusplus
}
#endif

#endif /* TGW_SYNTH_H */
