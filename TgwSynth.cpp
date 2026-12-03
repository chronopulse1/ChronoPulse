/*
 * Tgw_synth.c - streaming synthetic mechanical-watch PCM generator.
 *
 * Implementation of the API declared in Tgw_synth.h. See that header
 * for the streaming contract, the unit conventions and the five-shock
 * escapement model. This file is plain C (C11) and performs no heap
 * allocation: every buffer is caller-owned.
 *
 * Signal chain, evaluated once per output sample:
 *
 *     dry    = sum over active packets of five causal damped sinusoids
 *     wet    = dry + case-resonance colouration            (if enabled)
 *     mixed  = wet + band-limited noise                    (if enabled)
 *     out    = high-pass(mixed) then clip to [-1, +1]       (mic model)
 *
 * Determinism: the PRNG is advanced in a fixed order - a fixed number
 * of draws when a beat is scheduled, then exactly one draw per output
 * sample for noise. Because draws are tied to sample and beat counts,
 * not to fill-call boundaries, the output is identical regardless of
 * how the caller chunks its fill calls.
 */
#include "TgwSynth.h"

#include <math.h>
#include <string.h>
#include <stdio.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ============================ PRNG ================================= *
 * splitmix64: tiny, fast, fully deterministic. One 64-bit state word.
 */
static uint64_t sm_next(uint64_t *st)
{
    uint64_t z = (*st += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/* Uniform double in [0, 1). */
static double sm_unit(uint64_t *st)
{
    return (double)(sm_next(st) >> 11) * (1.0 / 9007199254740992.0);
}

/* Uniform double in [-1, +1). */
static double sm_signed(uint64_t *st)
{
    return 2.0 * sm_unit(st) - 1.0;
}

/* ============================ helpers ============================== */

static double clampd(double v, double lo, double hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* ====================== configuration helpers ====================== */

/* Common skeleton shared by the clean and realistic presets: the
 * horology, the shock layout and the five shocks' acoustics. The
 * presets differ only in the noise / variation / colouration block. */
static void fill_common(tgw_synth_config_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));

    cfg->sample_rate  = 48000.0;
    cfg->bph          = 21600.0;          /* 6 Hz, a very common rate  */
    cfg->start_time_s = 0.005;            /* let the stream settle     */
    cfg->seed         = 0x5EED1234ULL;

    cfg->rate_error_s_per_day   = 0.0;
    cfg->beat_error_ms          = 0.0;
    cfg->amplitude_deg          = 270.0;
    cfg->lift_angle_deg         = 52.0;
    cfg->derive_unlock_to_drop  = 1;
    cfg->manual_unlock_to_drop_s= 0.004;
    cfg->min_unlock_to_drop_s   = 0.0005;
    cfg->max_unlock_to_drop_s   = 0.060;

    /* Shock placement: fractions of the unlock->drop interval. */
    cfg->frac_impulse_begin = 0.18;
    cfg->frac_impulse_end   = 0.68;
    cfg->frac_lock          = 1.20;

    cfg->pcm_peak_amplitude = 0.70;

    /* Per-shock acoustics. DROP is the loudest by design, so it stays
     * the dominant feature regardless of sample rate - no separate
     * "C anchor" trick is needed. Carriers descend from the small
     * sharp unlock click to the heavier drop thud. */
    /* index 0 = UNLOCK */
    cfg->shocks[0].amplitude  = 0.55;
    cfg->shocks[0].tau_s      = 0.00060;
    cfg->shocks[0].carrier_hz = 6200.0;
    /* index 1 = IMPULSE_BEG */
    cfg->shocks[1].amplitude  = 0.30;
    cfg->shocks[1].tau_s      = 0.00055;
    cfg->shocks[1].carrier_hz = 5200.0;
    /* index 2 = IMPULSE_END */
    cfg->shocks[2].amplitude  = 0.32;
    cfg->shocks[2].tau_s      = 0.00055;
    cfg->shocks[2].carrier_hz = 4800.0;
    /* index 3 = DROP (loudest) */
    cfg->shocks[3].amplitude  = 1.00;
    cfg->shocks[3].tau_s      = 0.00090;
    cfg->shocks[3].carrier_hz = 3600.0;
    /* index 4 = LOCK */
    cfg->shocks[4].amplitude  = 0.48;
    cfg->shocks[4].tau_s      = 0.00070;
    cfg->shocks[4].carrier_hz = 4200.0;

    cfg->tail_after_lock_s = 0.008;       /* covers ~6 tau of ringdown */
}

void tgw_synth_clean_config(tgw_synth_config_t *cfg)
{
    if (!cfg) return;
    fill_common(cfg);

    /* A noise-free, perfectly periodic oracle: every realism feature
     * off. Use this to verify timing equations. */
    cfg->noise_rms     = 0.0;
    cfg->noise_low_hz  = 100.0;
    cfg->noise_high_hz = 18000.0;

    cfg->mic_hpf_hz      = 0.0;           /* off */
    cfg->resonance1_hz   = 3200.0;
    cfg->resonance1_q    = 4.0;
    cfg->resonance1_gain = 0.0;           /* off */
    cfg->resonance2_hz   = 7400.0;
    cfg->resonance2_q    = 3.0;
    cfg->resonance2_gain = 0.0;           /* off */

    cfg->timing_jitter_us        = 0.0;
    cfg->bph_wander_depth_us     = 0.0;
    cfg->bph_wander_step_us      = 0.0;
    cfg->amplitude_drift_depth   = 0.0;
    cfg->amplitude_drift_period_s= 60.0;
    cfg->packet_gain_variation   = 0.0;
    cfg->shape_delay_jitter_us   = 0.0;
    cfg->shape_frequency_jitter  = 0.0;
    cfg->shape_decay_jitter      = 0.0;

    cfg->enable_shape_variation        = 0;
    cfg->enable_amplitude_drift        = 0;
    cfg->enable_resonance              = 0;
    cfg->enable_bandlimited_noise      = 0;
    cfg->enable_bph_wander             = 0;
    cfg->enable_tick_tock_spectral_diff= 0;
}

void tgw_synth_realistic_config(tgw_synth_config_t *cfg)
{
    if (!cfg) return;
    fill_common(cfg);

    /* Field-recording conditions. The noise and variation magnitudes
     * are deliberately modest so that rate error and beat error stay
     * measurable in short captures. */
    cfg->noise_rms     = 0.012;
    cfg->noise_low_hz  = 120.0;
    cfg->noise_high_hz = 16000.0;

    cfg->mic_hpf_hz      = 100.0;
    cfg->resonance1_hz   = 3200.0;
    cfg->resonance1_q    = 4.0;
    cfg->resonance1_gain = 0.18;
    cfg->resonance2_hz   = 7400.0;
    cfg->resonance2_q    = 3.0;
    cfg->resonance2_gain = 0.10;

    /* Timing variation in realistic mode.
     *
     * This mode is used as a KNOWN-RATE TEST FIXTURE: when the caller
     * configures a rate, the simulator must reproduce that rate exactly
     * over the measurement window, with no slow drift. So the bounded
     * random walk on the beat period (bph_wander) is OFF. The only
     * timing variation retained is per-beat acoustic jitter, which is
     * what a real microphone recording exhibits and which averages out
     * to zero over many beats - it does not bias the displayed rate.
     *
     *   timing_jitter_us       per-beat zero-mean random offset (KEPT).
     *                          Drawn from U[-J,+J) each beat. Models
     *                          escapement friction noise and small
     *                          beat-to-beat balance amplitude micro
     *                          variations. With J=8 us, the per-beat
     *                          rate scatter is (J/T_beat)*86400 ~ 4.1
     *                          s/day RMS at 21600 BPH - matches a
     *                          clean microphone recording of a healthy
     *                          modern movement. Being zero-mean, it
     *                          adds scatter but no rate offset.
     *
     *   bph_wander_*           bounded random walk on the beat period
     *                          (DISABLED: depth=step=0, enable flag 0).
     *                          A non-zero walk integrates into a visible
     *                          straight-line phase drift over a one-
     *                          minute plot (e.g. depth=15 produced a
     *                          per-run mean of ~+/-6 s/day at 28800 BPH,
     *                          read as a constant non-zero rate even
     *                          when the configured rate was 0). For a
     *                          test fixture that is undesired, so it is
     *                          off here. Set depth>0 and the enable flag
     *                          to model a real watch's slow drift.
     *
     * History: defaults were jitter=12, depth=40, step=6 (too noisy by
     * ~2x), then jitter=8, depth=15, step=2. The residual depth=15 walk
     * still showed as a clean diagonal drift on the ChronoPulse phase
     * plot, so for fixture use the walk is now fully disabled. */
    cfg->timing_jitter_us        = 8.0;
    cfg->bph_wander_depth_us     = 0.0;
    cfg->bph_wander_step_us      = 0.0;
    cfg->amplitude_drift_depth   = 0.08;
    cfg->amplitude_drift_period_s= 45.0;
    cfg->packet_gain_variation   = 0.06;
    cfg->shape_delay_jitter_us   = 35.0;
    cfg->shape_frequency_jitter  = 0.04;
    cfg->shape_decay_jitter      = 0.10;

    cfg->enable_shape_variation        = 1;
    cfg->enable_amplitude_drift        = 1;
    cfg->enable_resonance              = 1;
    cfg->enable_bandlimited_noise      = 1;
    cfg->enable_bph_wander             = 0;
    cfg->enable_tick_tock_spectral_diff= 1;
}

void tgw_synth_default_config(tgw_synth_config_t *cfg)
{
    tgw_synth_realistic_config(cfg);
}

/* ====================== movement archetypes ======================== *
 *
 * Each archetype helper builds on tgw_synth_realistic_config() and
 * then overrides the shock specs with a multi-mode model derived
 * from systematic measurements of real recordings of that movement
 * family.
 *
 * For documentation: the measured medians across 9 beats of NH35 and
 * NH39A at 48 kHz gave (amp%, tau_ms, top freqs in kHz):
 *
 *                NH35                    NH39A             archetype
 *   UNLOCK     14, 1.35, 19.5/19.5     23, 3.33, 19.8/20.2     ~19, 2 ms
 *   IMP_BEG    52, 2.54, 12.2/21.5     33, 2.36, 12.2/21.5    ~42, 2.5 ms
 *   DROP      100, 1.95, 12.2/21.0    100, 1.20, 16.2/13.8   ~100, 1.7 ms
 *   LOCK       18, 3.62, 12.2/13.5      9, 3.51, 12.8/13.0    ~14, 3.5 ms
 *
 * The distinctive feature is that UNLOCK lives in a different frequency
 * band (~19.5 kHz) from the other shocks (~12-16 kHz). The archetype
 * models each shock with two modes whose amplitudes sum to roughly the
 * measured envelope ratio, splitting energy between the dominant peak
 * and a secondary peak observed in the FFT. */
void tgw_synth_archetype_nh35_config(tgw_synth_config_t *cfg)
{
    if (!cfg) return;
    tgw_synth_realistic_config(cfg);

    cfg->bph             = 21600.0;
    cfg->amplitude_deg   = 270.0;
    cfg->lift_angle_deg  = 52.0;

    /* PCM level. Real microphone recordings vary in absolute level by
     * orders of magnitude depending on the microphone, recording
     * setup, and bit depth, so we keep the default pcm_peak_amplitude
     * (0.70). The archetype matches RELATIVE shock amplitudes, not
     * absolute. Users can scale --pcm-peak as needed; the simulated
     * envelope shape, frequencies and tau values remain correct. */

    /* Case resonance, calibrated from real NH35 inter-shock spectra.
     * The inter-shock gap between IB and DR was FFT'd across 9 beats
     * of /mnt/user-data/uploads/21600BPH_NH35.wav: the case rings
     * dominantly at 12.1 kHz (Q~16) and 21.3 kHz (Q~41). These are
     * the modes that sustain energy between shocks in real audio. */
    cfg->resonance1_hz   = 12100.0;
    cfg->resonance1_q    = 16.0;
    cfg->resonance1_gain = 0.30;
    cfg->resonance2_hz   = 21300.0;
    cfg->resonance2_q    = 41.0;
    cfg->resonance2_gain = 0.40;

    /* UNLOCK - high-frequency clack, ~14% of DROP, ~1.4 ms ring.
     * Real measurements (NH35 beats 40-200): amp 14.3%, tau 1.35 ms,
     * dominant 19.5 kHz. Two modes sum to roughly the measured ratio. */
    cfg->shocks[0].num_modes = 2;
    cfg->shocks[0].modes[0].amplitude  = 0.07;
    cfg->shocks[0].modes[0].tau_s      = 0.0014;
    cfg->shocks[0].modes[0].carrier_hz = 19500.0;
    cfg->shocks[0].modes[1].amplitude  = 0.05;
    cfg->shocks[0].modes[1].tau_s      = 0.0013;
    cfg->shocks[0].modes[1].carrier_hz = 20000.0;

    /* IMPULSE_BEG - medium hit, ~52% of DROP, ~2.5 ms ring. Tau set
     * shorter than envelope-measured value because the multi-mode
     * sum sustains the envelope longer than any single mode's tau. */
    cfg->shocks[1].num_modes = 2;
    cfg->shocks[1].modes[0].amplitude  = 0.35;
    cfg->shocks[1].modes[0].tau_s      = 0.0015;
    cfg->shocks[1].modes[0].carrier_hz = 12200.0;
    cfg->shocks[1].modes[1].amplitude  = 0.17;
    cfg->shocks[1].modes[1].tau_s      = 0.0013;
    cfg->shocks[1].modes[1].carrier_hz = 21500.0;
    /* IMPULSE_BEG offset from UNLOCK: real ~4.75 ms; unlock-to-drop
     * is ~11.3 ms; so frac = 0.42. */
    cfg->frac_impulse_begin = 0.42;

    /* IMPULSE_END - at 48 kHz IMPULSE_END is usually not separately
     * resolvable from IMPULSE_BEG. We model it as very faint and
     * place it so close to IMPULSE_BEG that it overlaps in envelope.
     * Real recordings show the envelope dipping nearly to silence
     * between IMPULSE_BEG and DROP, so the IMPULSE_END level here
     * is kept small enough to not sustain that gap. */
    cfg->shocks[2].num_modes = 2;
    cfg->shocks[2].modes[0].amplitude  = 0.015;
    cfg->shocks[2].modes[0].tau_s      = 0.0010;
    cfg->shocks[2].modes[0].carrier_hz = 12500.0;
    cfg->shocks[2].modes[1].amplitude  = 0.010;
    cfg->shocks[2].modes[1].tau_s      = 0.0008;
    cfg->shocks[2].modes[1].carrier_hz = 20000.0;
    cfg->frac_impulse_end = 0.80;

    /* DROP - the loudest shock; 100% by definition.
     *   mode 0: 12-14 kHz primary
     *   mode 1: 21 kHz secondary
     * Both taus are short; in real recordings the DROP decay returns
     * near silence within ~5 ms. */
    cfg->shocks[3].num_modes = 2;
    cfg->shocks[3].modes[0].amplitude  = 0.70;
    cfg->shocks[3].modes[0].tau_s      = 0.0014;
    cfg->shocks[3].modes[0].carrier_hz = 13500.0;
    cfg->shocks[3].modes[1].amplitude  = 0.35;
    cfg->shocks[3].modes[1].tau_s      = 0.0011;
    cfg->shocks[3].modes[1].carrier_hz = 21000.0;

    /* LOCK - faint settling, ~18% of DROP, ~3.6 ms ring (much longer
     * than UNLOCK because the lever-on-banking-pin contact damps
     * slowly through the case mass). Mode amplitudes are sized to
     * give a measured envelope ratio near the target after the
     * envelope's RMS averaging. */
    cfg->shocks[4].num_modes = 2;
    cfg->shocks[4].modes[0].amplitude  = 0.10;
    cfg->shocks[4].modes[0].tau_s      = 0.0060;
    cfg->shocks[4].modes[0].carrier_hz = 12200.0;
    cfg->shocks[4].modes[1].amplitude  = 0.05;
    cfg->shocks[4].modes[1].tau_s      = 0.0055;
    cfg->shocks[4].modes[1].carrier_hz = 13200.0;

    /* Lock sits ~1.20x the unlock-drop interval from unlock (default
     * placement is fine for this archetype). */
}

/* ------------------ Rolex 3135/3235 family ----------------- *
 *
 * Measured medians across hulk, FreeSprung, Starbucks at 28800 BPH:
 *
 *               hulk      FreeSprung  Starbucks   archetype
 *   UNLOCK    18, 3.1,12.2  20,1.4,12.5  36,3.4,16.2   ~20%, 2 ms
 *   IMP_BEG   63, 2.3,12.2  59,1.7,15.8  36,---,15.5   ~60%, 1.8 ms
 *   DROP     100, 2.3,12.2 100,1.3,16.0 100,1.3,16.5   ~100%, 1.5 ms
 *   LOCK      16, 2.0,12.2   7,4.4,12.2   7,5.7,13.0   ~10%, 2.5 ms
 *
 * Distinctive features: IMPULSE quite strong (~60% of DROP, more than
 * the NH35 family's ~50%), LOCK quieter (~10% vs NH35's ~17%), and
 * primary frequencies tighter in the 12-16 kHz band with less of the
 * high-frequency UNLOCK signature that distinguishes NH35. */
void tgw_synth_archetype_rolex_config(tgw_synth_config_t *cfg)
{
    if (!cfg) return;
    tgw_synth_realistic_config(cfg);

    cfg->bph             = 28800.0;
    cfg->amplitude_deg   = 280.0;
    cfg->lift_angle_deg  = 52.0;

    /* Case resonance, calibrated from real Rolex 3135 hulk inter-shock
     * spectra. The case rings primarily at 12.0 kHz (Q~6, broader than
     * NH35's tight 12.1 kHz resonance) and at 18.5 kHz (low Q~4). The
     * broader Q indicates a heavier movement with more loss. */
    cfg->resonance1_hz   = 12000.0;
    cfg->resonance1_q    = 6.0;
    cfg->resonance1_gain = 0.30;
    cfg->resonance2_hz   = 18500.0;
    cfg->resonance2_q    = 4.0;
    cfg->resonance2_gain = 0.15;

    /* UNLOCK - ~20% of DROP, ~2 ms ring, 13 kHz primary.
     * Less high-frequency content than NH35; UNLOCK shares the band
     * with the rest. */
    cfg->shocks[0].num_modes = 2;
    cfg->shocks[0].modes[0].amplitude  = 0.12;
    cfg->shocks[0].modes[0].tau_s      = 0.0021;
    cfg->shocks[0].modes[0].carrier_hz = 13000.0;
    cfg->shocks[0].modes[1].amplitude  = 0.06;
    cfg->shocks[0].modes[1].tau_s      = 0.0018;
    cfg->shocks[0].modes[1].carrier_hz = 15500.0;

    /* IMPULSE_BEG - ~60% of DROP, ~1.8 ms ring. */
    cfg->shocks[1].num_modes = 2;
    cfg->shocks[1].modes[0].amplitude  = 0.42;
    cfg->shocks[1].modes[0].tau_s      = 0.0014;
    cfg->shocks[1].modes[0].carrier_hz = 13000.0;
    cfg->shocks[1].modes[1].amplitude  = 0.20;
    cfg->shocks[1].modes[1].tau_s      = 0.0012;
    cfg->shocks[1].modes[1].carrier_hz = 16000.0;
    cfg->frac_impulse_begin = 0.38;

    /* IMPULSE_END - faint, sits close to IMPULSE_BEG. */
    cfg->shocks[2].num_modes = 2;
    cfg->shocks[2].modes[0].amplitude  = 0.015;
    cfg->shocks[2].modes[0].tau_s      = 0.0010;
    cfg->shocks[2].modes[0].carrier_hz = 13500.0;
    cfg->shocks[2].modes[1].amplitude  = 0.010;
    cfg->shocks[2].modes[1].tau_s      = 0.0008;
    cfg->shocks[2].modes[1].carrier_hz = 16000.0;
    cfg->frac_impulse_end = 0.80;

    /* DROP - 100%. Primary mode 13 kHz with secondary ~16 kHz. */
    cfg->shocks[3].num_modes = 2;
    cfg->shocks[3].modes[0].amplitude  = 0.70;
    cfg->shocks[3].modes[0].tau_s      = 0.0013;
    cfg->shocks[3].modes[0].carrier_hz = 13000.0;
    cfg->shocks[3].modes[1].amplitude  = 0.30;
    cfg->shocks[3].modes[1].tau_s      = 0.0010;
    cfg->shocks[3].modes[1].carrier_hz = 16500.0;

    /* LOCK - quiet (~10% of DROP), ~2.5 ms ring at 12 kHz. */
    cfg->shocks[4].num_modes = 2;
    cfg->shocks[4].modes[0].amplitude  = 0.06;
    cfg->shocks[4].modes[0].tau_s      = 0.0050;
    cfg->shocks[4].modes[0].carrier_hz = 12200.0;
    cfg->shocks[4].modes[1].amplitude  = 0.03;
    cfg->shocks[4].modes[1].tau_s      = 0.0045;
    cfg->shocks[4].modes[1].carrier_hz = 13200.0;
}

/* ------------------ ETA-style 8215 family ------------------ *
 *
 * Measured medians across InCase and jubilee at 21600 BPH:
 *
 *                InCase             jubilee          archetype
 *   UNLOCK    13, 2.6, 18.8       28, 5.4, 16.2     ~20%, 3 ms
 *   IMP_BEG   17, 1.5, 18.8       30, 2.2, 16.0     ~24%, 2 ms
 *   DROP     100, 1.4, 18.5      100, 1.8, 13.2     ~100%, 1.5 ms
 *   LOCK       7, 3.3, 20.8       15, 3.9, 13.2     ~11%, 3.5 ms
 *
 * Distinctive feature: all shocks except DROP are FAINT - this family
 * has a very loud drop relative to everything else, the opposite of
 * the Watham wristwatch. Energy concentrated in 16-19 kHz. */
void tgw_synth_archetype_eta8215_config(tgw_synth_config_t *cfg)
{
    if (!cfg) return;
    tgw_synth_realistic_config(cfg);

    cfg->bph             = 21600.0;
    cfg->amplitude_deg   = 270.0;
    cfg->lift_angle_deg  = 52.0;

    /* Case resonance, calibrated from real ETA 8215 InCase inter-shock
     * spectra. Distinctive feature: a clear 4 kHz low-frequency case
     * mode (Q~10) - the only archetype with significant sub-10 kHz
     * case ring, suggesting a larger or more flexible case. Secondary
     * high-Q ring at 19 kHz (Q~40) very narrow. */
    cfg->resonance1_hz   = 4100.0;
    cfg->resonance1_q    = 10.0;
    cfg->resonance1_gain = 0.20;
    cfg->resonance2_hz   = 19000.0;
    cfg->resonance2_q    = 40.0;
    cfg->resonance2_gain = 0.20;
    cfg->shocks[0].num_modes = 2;
    cfg->shocks[0].modes[0].amplitude  = 0.11;
    cfg->shocks[0].modes[0].tau_s      = 0.0029;
    cfg->shocks[0].modes[0].carrier_hz = 17500.0;
    cfg->shocks[0].modes[1].amplitude  = 0.06;
    cfg->shocks[0].modes[1].tau_s      = 0.0025;
    cfg->shocks[0].modes[1].carrier_hz = 18800.0;

    /* IMPULSE_BEG - also quiet (~24% of DROP, very unusual!), 17 kHz. */
    cfg->shocks[1].num_modes = 2;
    cfg->shocks[1].modes[0].amplitude  = 0.16;
    cfg->shocks[1].modes[0].tau_s      = 0.0018;
    cfg->shocks[1].modes[0].carrier_hz = 17500.0;
    cfg->shocks[1].modes[1].amplitude  = 0.08;
    cfg->shocks[1].modes[1].tau_s      = 0.0015;
    cfg->shocks[1].modes[1].carrier_hz = 18800.0;
    cfg->frac_impulse_begin = 0.30;

    /* IMPULSE_END - rarely separately audible. */
    cfg->shocks[2].num_modes = 2;
    cfg->shocks[2].modes[0].amplitude  = 0.008;
    cfg->shocks[2].modes[0].tau_s      = 0.0008;
    cfg->shocks[2].modes[0].carrier_hz = 17500.0;
    cfg->shocks[2].modes[1].amplitude  = 0.005;
    cfg->shocks[2].modes[1].tau_s      = 0.0007;
    cfg->shocks[2].modes[1].carrier_hz = 19000.0;
    cfg->frac_impulse_end = 0.80;

    /* DROP - dominant; everything else is small relative to this. */
    cfg->shocks[3].num_modes = 2;
    cfg->shocks[3].modes[0].amplitude  = 0.70;
    cfg->shocks[3].modes[0].tau_s      = 0.0014;
    cfg->shocks[3].modes[0].carrier_hz = 16000.0;
    cfg->shocks[3].modes[1].amplitude  = 0.30;
    cfg->shocks[3].modes[1].tau_s      = 0.0011;
    cfg->shocks[3].modes[1].carrier_hz = 18500.0;

    /* LOCK - very quiet (~11% of DROP), ~3.5 ms ring. */
    cfg->shocks[4].num_modes = 2;
    cfg->shocks[4].modes[0].amplitude  = 0.06;
    cfg->shocks[4].modes[0].tau_s      = 0.0055;
    cfg->shocks[4].modes[0].carrier_hz = 15000.0;
    cfg->shocks[4].modes[1].amplitude  = 0.03;
    cfg->shocks[4].modes[1].tau_s      = 0.0050;
    cfg->shocks[4].modes[1].carrier_hz = 18000.0;
}

/* ------------------ Watham 18000 wristwatch ----------------- *
 *
 * Measured medians (Watham, 18000 BPH, single sample):
 *
 *   UNLOCK    30%, 2.4 ms, 18.0 kHz
 *   IMP_BEG   72%, 1.9 ms, 16.2 kHz
 *   DROP     100%, 2.8 ms, 19.0 kHz
 *   LOCK      44%, 1.7 ms, 19.0 kHz
 *
 * Distinctive feature: LOUD all-around - the impulse is nearly as
 * loud as the drop, the lock is much louder than typical modern
 * watches. Slower beat rate (18000 BPH = 5 Hz). Energy in 16-19 kHz. */
void tgw_synth_archetype_watham_config(tgw_synth_config_t *cfg)
{
    if (!cfg) return;
    tgw_synth_realistic_config(cfg);

    cfg->bph             = 18000.0;
    cfg->amplitude_deg   = 260.0;
    cfg->lift_angle_deg  = 50.0;

    /* OPTIONAL vintage rate drift - OFF by default.
     *
     * realistic_config() disables bph_wander so every archetype is an
     * exact-rate test fixture. A real vintage 18000 BPH wristwatch does
     * drift more than that, so if you want this archetype to *demo* that
     * looseness, uncomment the four lines below. They are local to
     * watham; no other config is affected.
     *
     * Sizing: depth=60 us at T_beat=200 ms gives a rate envelope of
     * (60/200000)*86400 ~ +/-26 s/day over a one-minute window - loose
     * like an old basic movement, clearly looser than a modern caliber.
     * step=8 us keeps the step/depth ratio near 0.13, so decorrelation
     * is ~(60/8)^2 = 56 beats (~11 s): slow drift, not erratic jumping.
     * Scale depth linearly to taste (30 -> ~+/-13, 90 -> ~+/-39 s/day). */
    /* cfg->timing_jitter_us    = 8.0;  */
    /* cfg->bph_wander_depth_us = 60.0; */
    /* cfg->bph_wander_step_us  = 8.0;  */
    /* cfg->enable_bph_wander   = 1;    */

    /* Case resonance, calibrated from real Watham 18000 BPH inter-shock
     * spectra. The vintage wristwatch case rings at 16.1 kHz (Q~16) and
     * a broader 19 kHz mode (Q~7). Higher case-ring frequencies than
     * modern movements suggest smaller case or different material.
     * Gains tuned upward to match real inter-shock fill of ~14%. */
    cfg->resonance1_hz   = 16100.0;
    cfg->resonance1_q    = 16.0;
    cfg->resonance1_gain = 0.55;
    cfg->resonance2_hz   = 19000.0;
    cfg->resonance2_q    = 7.0;
    cfg->resonance2_gain = 0.35;
    cfg->shocks[0].num_modes = 2;
    cfg->shocks[0].modes[0].amplitude  = 0.18;
    cfg->shocks[0].modes[0].tau_s      = 0.0025;
    cfg->shocks[0].modes[0].carrier_hz = 18000.0;
    cfg->shocks[0].modes[1].amplitude  = 0.10;
    cfg->shocks[0].modes[1].tau_s      = 0.0022;
    cfg->shocks[0].modes[1].carrier_hz = 16200.0;

    /* IMPULSE_BEG - loud (~72% of DROP), ~1.9 ms, 16 kHz. */
    cfg->shocks[1].num_modes = 2;
    cfg->shocks[1].modes[0].amplitude  = 0.50;
    cfg->shocks[1].modes[0].tau_s      = 0.0015;
    cfg->shocks[1].modes[0].carrier_hz = 16200.0;
    cfg->shocks[1].modes[1].amplitude  = 0.25;
    cfg->shocks[1].modes[1].tau_s      = 0.0013;
    cfg->shocks[1].modes[1].carrier_hz = 17200.0;
    cfg->frac_impulse_begin = 0.42;

    /* IMPULSE_END - quiet, very close to IMPULSE_BEG. */
    cfg->shocks[2].num_modes = 2;
    cfg->shocks[2].modes[0].amplitude  = 0.020;
    cfg->shocks[2].modes[0].tau_s      = 0.0010;
    cfg->shocks[2].modes[0].carrier_hz = 16500.0;
    cfg->shocks[2].modes[1].amplitude  = 0.012;
    cfg->shocks[2].modes[1].tau_s      = 0.0008;
    cfg->shocks[2].modes[1].carrier_hz = 18500.0;
    cfg->frac_impulse_end = 0.80;

    /* DROP - 100%, ~2.8 ms ring, 19 kHz primary. */
    cfg->shocks[3].num_modes = 2;
    cfg->shocks[3].modes[0].amplitude  = 0.70;
    cfg->shocks[3].modes[0].tau_s      = 0.0022;
    cfg->shocks[3].modes[0].carrier_hz = 19000.0;
    cfg->shocks[3].modes[1].amplitude  = 0.35;
    cfg->shocks[3].modes[1].tau_s      = 0.0018;
    cfg->shocks[3].modes[1].carrier_hz = 18500.0;

    /* LOCK - LOUD by typical standards (~44% of DROP), 19 kHz. */
    cfg->shocks[4].num_modes = 2;
    cfg->shocks[4].modes[0].amplitude  = 0.30;
    cfg->shocks[4].modes[0].tau_s      = 0.0020;
    cfg->shocks[4].modes[0].carrier_hz = 19000.0;
    cfg->shocks[4].modes[1].amplitude  = 0.15;
    cfg->shocks[4].modes[1].tau_s      = 0.0018;
    cfg->shocks[4].modes[1].carrier_hz = 19200.0;
}

/* ------------------ ST3600 stress-test archetype ----------- *
 *
 * Measured (ST3600, 21600 BPH): the UNLOCK and IMPULSE_BEG events are
 * placed so close together that the picker reports them as essentially
 * one event on many beats (offset ~0.9 ms instead of the typical ~4-5
 * ms). This is a real picker-failure case that the simulator should
 * reproduce so we can build robustness against it.
 *
 *   UNLOCK    72%, 11.6 ms (anomalously long), 13.2 kHz
 *   IMP_BEG   74%, 4.2 ms,  12.2 kHz   <-- only 0.9 ms after UNLOCK
 *   DROP     100%, 2.5 ms, 12.2 kHz
 *   LOCK      49%, 2.5 ms, 12.2 kHz
 *
 * The "loud UNLOCK with long tau" is itself probably the result of
 * UNLOCK and IMPULSE merging in real measurement, but for the
 * simulator we model them as two close, similarly-loud events that
 * the picker must learn to separate (or fail gracefully on). */
void tgw_synth_archetype_st3600_merged_config(tgw_synth_config_t *cfg)
{
    if (!cfg) return;
    tgw_synth_realistic_config(cfg);

    cfg->bph             = 21600.0;
    cfg->amplitude_deg   = 270.0;
    cfg->lift_angle_deg  = 52.0;

    /* Case resonance, calibrated from real ST3600 inter-shock spectra.
     * Very high-Q resonance at 12.2 kHz (Q~37) - much tighter than
     * NH35's 12.1 kHz Q~16 case. This sustained narrow ring is part
     * of what makes the merged-UNL acoustic pattern: the case keeps
     * ringing at 12 kHz long enough that subsequent shocks merge with
     * it acoustically. Secondary at 20.1 kHz (Q~29). Gains tuned to
     * match real inter-shock fill of ~21%. */
    cfg->resonance1_hz   = 12200.0;
    cfg->resonance1_q    = 37.0;
    cfg->resonance1_gain = 0.55;
    cfg->resonance2_hz   = 20100.0;
    cfg->resonance2_q    = 29.0;
    cfg->resonance2_gain = 0.40;
    cfg->shocks[0].num_modes = 2;
    cfg->shocks[0].modes[0].amplitude  = 0.35;
    cfg->shocks[0].modes[0].tau_s      = 0.0028;
    cfg->shocks[0].modes[0].carrier_hz = 13200.0;
    cfg->shocks[0].modes[1].amplitude  = 0.18;
    cfg->shocks[0].modes[1].tau_s      = 0.0024;
    cfg->shocks[0].modes[1].carrier_hz = 15800.0;

    /* IMPULSE_BEG - similarly loud (~55%), close in time to UNLOCK.
     * The acoustic merger is achieved with frac_impulse_begin near
     * 0.08 (instead of the typical 0.35-0.45) so the two events sit
     * within ~1 ms of each other for a 10 ms unlock-to-drop. */
    cfg->shocks[1].num_modes = 2;
    cfg->shocks[1].modes[0].amplitude  = 0.40;
    cfg->shocks[1].modes[0].tau_s      = 0.0025;
    cfg->shocks[1].modes[0].carrier_hz = 12200.0;
    cfg->shocks[1].modes[1].amplitude  = 0.20;
    cfg->shocks[1].modes[1].tau_s      = 0.0022;
    cfg->shocks[1].modes[1].carrier_hz = 14600.0;
    cfg->frac_impulse_begin = 0.08;

    /* IMPULSE_END - not separately resolved. */
    cfg->shocks[2].num_modes = 2;
    cfg->shocks[2].modes[0].amplitude  = 0.010;
    cfg->shocks[2].modes[0].tau_s      = 0.0008;
    cfg->shocks[2].modes[0].carrier_hz = 13000.0;
    cfg->shocks[2].modes[1].amplitude  = 0.006;
    cfg->shocks[2].modes[1].tau_s      = 0.0006;
    cfg->shocks[2].modes[1].carrier_hz = 15000.0;
    cfg->frac_impulse_end = 0.85;

    /* DROP - 100%, normal placement (~9 ms after UNLOCK). */
    cfg->shocks[3].num_modes = 2;
    cfg->shocks[3].modes[0].amplitude  = 0.70;
    cfg->shocks[3].modes[0].tau_s      = 0.0017;
    cfg->shocks[3].modes[0].carrier_hz = 12200.0;
    cfg->shocks[3].modes[1].amplitude  = 0.32;
    cfg->shocks[3].modes[1].tau_s      = 0.0014;
    cfg->shocks[3].modes[1].carrier_hz = 13600.0;

    /* LOCK - loud (~49% of DROP), typical timing. */
    cfg->shocks[4].num_modes = 2;
    cfg->shocks[4].modes[0].amplitude  = 0.30;
    cfg->shocks[4].modes[0].tau_s      = 0.0030;
    cfg->shocks[4].modes[0].carrier_hz = 12200.0;
    cfg->shocks[4].modes[1].amplitude  = 0.15;
    cfg->shocks[4].modes[1].tau_s      = 0.0028;
    cfg->shocks[4].modes[1].carrier_hz = 12600.0;
}

/* ========================== validation ============================= */

int tgw_synth_is_supported_rate(double sample_rate)
{
    return sample_rate >= TGW_SYNTH_FS_MIN &&
           sample_rate <= TGW_SYNTH_FS_MAX;
}

int tgw_synth_validate_config(const tgw_synth_config_t *cfg,
                              char *err, size_t err_size)
{
    /* Local helper so every failure path is one line. */
    #define FAIL(...) do { \
        if (err && err_size) snprintf(err, err_size, __VA_ARGS__); \
        return 0; \
    } while (0)

    if (!cfg) FAIL("cfg is NULL");

    if (!tgw_synth_is_supported_rate(cfg->sample_rate))
        FAIL("sample_rate %.0f out of range [%.0f, %.0f]",
             cfg->sample_rate, TGW_SYNTH_FS_MIN, TGW_SYNTH_FS_MAX);

    if (cfg->bph < TGW_SYNTH_BPH_MIN || cfg->bph > TGW_SYNTH_BPH_MAX)
        FAIL("bph %.0f out of range [%.0f, %.0f]",
             cfg->bph, TGW_SYNTH_BPH_MIN, TGW_SYNTH_BPH_MAX);

    if (cfg->start_time_s < 0.0)
        FAIL("start_time_s %.4f must be >= 0", cfg->start_time_s);

    if (cfg->rate_error_s_per_day < TGW_SYNTH_RATE_MIN_SPD ||
        cfg->rate_error_s_per_day > TGW_SYNTH_RATE_MAX_SPD)
        FAIL("rate_error_s_per_day %.1f out of range [%.0f, %.0f]",
             cfg->rate_error_s_per_day,
             TGW_SYNTH_RATE_MIN_SPD, TGW_SYNTH_RATE_MAX_SPD);

    if (fabs(cfg->beat_error_ms) > TGW_SYNTH_BEATERR_MAX_MS)
        FAIL("beat_error_ms %.2f exceeds +/-%.1f",
             cfg->beat_error_ms, TGW_SYNTH_BEATERR_MAX_MS);

    if (cfg->amplitude_deg < TGW_SYNTH_AMP_MIN_DEG ||
        cfg->amplitude_deg > TGW_SYNTH_AMP_MAX_DEG)
        FAIL("amplitude_deg %.1f out of range [%.0f, %.0f]",
             cfg->amplitude_deg,
             TGW_SYNTH_AMP_MIN_DEG, TGW_SYNTH_AMP_MAX_DEG);

    if (cfg->lift_angle_deg < TGW_SYNTH_LIFT_MIN_DEG ||
        cfg->lift_angle_deg > TGW_SYNTH_LIFT_MAX_DEG)
        FAIL("lift_angle_deg %.1f out of range [%.0f, %.0f]",
             cfg->lift_angle_deg,
             TGW_SYNTH_LIFT_MIN_DEG, TGW_SYNTH_LIFT_MAX_DEG);

    if (cfg->pcm_peak_amplitude < 0.0 || cfg->pcm_peak_amplitude > 1.0)
        FAIL("pcm_peak_amplitude %.3f must be in [0, 1]",
             cfg->pcm_peak_amplitude);

    if (cfg->noise_rms < 0.0 || cfg->noise_rms > 1.0)
        FAIL("noise_rms %.3f must be in [0, 1]", cfg->noise_rms);

    if (!cfg->derive_unlock_to_drop &&
        (cfg->manual_unlock_to_drop_s <= 0.0))
        FAIL("manual_unlock_to_drop_s %.5f must be > 0 when "
             "derive_unlock_to_drop is 0", cfg->manual_unlock_to_drop_s);

    if (cfg->min_unlock_to_drop_s <= 0.0 ||
        cfg->max_unlock_to_drop_s <= cfg->min_unlock_to_drop_s)
        FAIL("unlock-to-drop clamp range [%.5f, %.5f] is invalid",
             cfg->min_unlock_to_drop_s, cfg->max_unlock_to_drop_s);

    if (!(cfg->frac_impulse_begin > 0.0 &&
          cfg->frac_impulse_begin < cfg->frac_impulse_end &&
          cfg->frac_impulse_end   < 1.0 &&
          cfg->frac_lock          > 1.0))
        FAIL("shock fractions must satisfy "
             "0 < impulse_begin < impulse_end < 1 < lock "
             "(got %.3f, %.3f, %.3f)",
             cfg->frac_impulse_begin, cfg->frac_impulse_end,
             cfg->frac_lock);

    /* Physical consistency: the whole five-shock pattern, including
     * the lock shock's ringdown tail, must fit inside one beat or
     * adjacent beats overlap. This can only fail at extreme BPH. */
    {
        const double beat_period = 3600.0 / cfg->bph;
        const double u2d = tgw_synth_compute_unlock_to_drop_s(cfg);
        const double span = cfg->frac_lock * u2d + cfg->tail_after_lock_s;
        if (span > 0.92 * beat_period)
            FAIL("shock pattern spans %.2f ms of a %.2f ms beat "
                 "(> 92%%): raise amplitude or lower BPH",
                 span * 1e3, beat_period * 1e3);
    }

    #undef FAIL
    return 1;
}

/* ===================== unlock-to-drop geometry ===================== *
 *
 * The balance is approximated as a sinusoidal oscillator. Between the
 * unlock and drop shocks the escape tooth is in contact with the
 * pallet over the lift angle. The time the balance takes to sweep the
 * lift angle, centred on its fastest point (the zero crossing), is
 *
 *     unlock_to_drop = (2 * beat_period / pi)
 *                      * asin(lift_angle / (2 * amplitude))
 *
 * with both angles in the same unit. This is the same relation a
 * timegrapher inverts to read amplitude from the A->C interval.
 */
double tgw_synth_compute_unlock_to_drop_s(const tgw_synth_config_t *cfg)
{
    if (!cfg) return 0.0;

    double u2d;
    if (cfg->derive_unlock_to_drop) {
        const double beat_period = 3600.0 / cfg->bph;
        double ratio = cfg->lift_angle_deg / (2.0 * cfg->amplitude_deg);
        ratio = clampd(ratio, 0.0, 0.999999);
        u2d = (2.0 * beat_period / M_PI) * asin(ratio);
    } else {
        u2d = cfg->manual_unlock_to_drop_s;
    }
    return clampd(u2d, cfg->min_unlock_to_drop_s,
                       cfg->max_unlock_to_drop_s);
}

/* ====================== beat scheduling ============================ */

/* Effective beat period after rate error. Positive rate = fast watch
 * = the watch shows more time than elapses = shorter beat interval. */
static double effective_beat_period(const tgw_synth_config_t *cfg)
{
    const double nominal = 3600.0 / cfg->bph;
    return nominal / (1.0 + cfg->rate_error_s_per_day / 86400.0);
}

/* Decide where beat (s->beat_index) lands and what perturbations its
 * leading interval carries. Called once per beat, before its packet
 * is built, so the per-beat PRNG draw order is fixed. */
static void schedule_beat(tgw_synth_t *s)
{
    const tgw_synth_config_t *cfg = &s->cfg;

    if (s->beat_index == 0) {
        /* First beat after reset: anchored at start_time_s, no
         * interval perturbations (there is no previous beat). */
        s->next_beat_time_s     = cfg->start_time_s;
        s->pending_offset_us    = 0.0;
        s->pending_jitter_us    = 0.0;
    } else {
        const double T = effective_beat_period(cfg);

        /* Beat error: tick->tock intervals run long by +d, tock->tick
         * short by -d, where d = beat_error_ms. The interval leading
         * into this beat started at the PREVIOUS beat, whose parity
         * is (beat_index - 1). */
        const double d_s = cfg->beat_error_ms * 1e-3;
        const int prev_is_tick = ((s->beat_index - 1) % 2u) == 0u;
        const double offset_s  = prev_is_tick ? +d_s : -d_s;

        /* Uniform timing jitter. */
        double jitter_s = 0.0;
        if (cfg->timing_jitter_us > 0.0)
            jitter_s = sm_signed(&s->rng_state)
                     * cfg->timing_jitter_us * 1e-6;

        /* Random-walk BPH wander, clamped. */
        if (cfg->enable_bph_wander && cfg->bph_wander_step_us > 0.0) {
            s->current_wander_us += sm_signed(&s->rng_state)
                                  * cfg->bph_wander_step_us;
            s->current_wander_us = clampd(s->current_wander_us,
                                          -cfg->bph_wander_depth_us,
                                          +cfg->bph_wander_depth_us);
        }
        const double wander_s = s->current_wander_us * 1e-6;

        const double interval = T + offset_s + jitter_s + wander_s;
        s->next_beat_time_s  = s->last_beat_time_s + interval;
        s->pending_offset_us = offset_s * 1e6;
        s->pending_jitter_us = jitter_s * 1e6;
    }

    s->next_beat_sample = (uint64_t)llround(
        s->next_beat_time_s * cfg->sample_rate);
}

/* ====================== packet construction ======================== */

/* Find a free packet slot, or NULL if all are busy (only possible at
 * extreme BPH, where validate_config would already have complained). */
static tgw_synth_packet_t *alloc_packet(tgw_synth_t *s)
{
    for (int i = 0; i < TGW_SYNTH_MAX_ACTIVE_PACKETS; ++i)
        if (!s->packets[i].active) return &s->packets[i];
    return NULL;
}

/* Build the packet for the current beat, place its five shocks in
 * absolute stream coordinates, and fill the caller-facing event.
 * Advances beat_index and schedules the following beat. */
static void start_packet(tgw_synth_t *s, tgw_synth_event_t *out_ev)
{
    const tgw_synth_config_t *cfg = &s->cfg;
    tgw_synth_packet_t *p = alloc_packet(s);

    const tgw_synth_beat_kind_t kind =
        (s->beat_index % 2u) ? TGW_SYNTH_TOCK : TGW_SYNTH_TICK;
    const double beat_time = s->next_beat_time_s;
    const double u2d       = tgw_synth_compute_unlock_to_drop_s(cfg);

    /* Per-beat PCM gain: base level, optional random variation, and
     * optional slow sinusoidal drift. */
    double gain = cfg->pcm_peak_amplitude;
    if (cfg->packet_gain_variation > 0.0)
        gain *= 1.0 + cfg->packet_gain_variation
                    * sm_signed(&s->rng_state);
    if (cfg->enable_amplitude_drift &&
        cfg->amplitude_drift_period_s > 0.0) {
        const double ph = 2.0 * M_PI * beat_time
                         / cfg->amplitude_drift_period_s;
        gain *= 1.0 + cfg->amplitude_drift_depth * sin(ph);
    }
    gain = clampd(gain, 0.0, 1.5);

    /* Tick/tock spectral asymmetry. */
    double freq_scale = 1.0, amp_scale = 1.0, polarity = 1.0;
    if (cfg->enable_tick_tock_spectral_diff) {
        if (kind == TGW_SYNTH_TICK) { freq_scale = 1.04; amp_scale = 1.00; }
        else                       { freq_scale = 0.93; amp_scale = 0.91; }
    }
    polarity = (kind == TGW_SYNTH_TICK) ? 1.0 : -0.94;

    /* The five shocks, as fractions of the unlock->drop interval. */
    const double frac[TGW_SYNTH_NUM_SHOCKS] = {
        0.0,                       /* UNLOCK      */
        cfg->frac_impulse_begin,   /* IMPULSE_BEG */
        cfg->frac_impulse_end,     /* IMPULSE_END */
        1.0,                       /* DROP        */
        cfg->frac_lock             /* LOCK        */
    };

    if (p) {
        memset(p, 0, sizeof(*p));
        p->active   = 1;
        p->kind     = (int)kind;
        p->polarity = polarity;
        p->gain     = gain;

        for (int k = 0; k < TGW_SYNTH_NUM_SHOCKS; ++k) {
            const tgw_synth_shock_spec_t *spec = &cfg->shocks[k];
            double delay = frac[k] * u2d;

            /* Per-shock shape variation. The PRNG is drawn in a fixed
             * order (delay, frequency, decay) for every shock so the
             * stream stays deterministic. The same shape jitter is
             * applied uniformly to every mode of a given shock - all
             * modes of one impact share the same impact instant. */
            if (cfg->enable_shape_variation) {
                delay += sm_signed(&s->rng_state)
                       * cfg->shape_delay_jitter_us * 1e-6;
            }
            if (delay < 0.0) delay = 0.0;
            p->shock_time_s[k] = beat_time + delay;

            /* Multi-mode expansion. When the spec defines modes
             * explicitly (num_modes > 0) we use them as-is; otherwise
             * the legacy single-mode fields define mode 0. */
            int nm = spec->num_modes;
            if (nm <= 0) {
                /* Legacy single-mode fallback. */
                double amp     = spec->amplitude * amp_scale;
                double carrier = spec->carrier_hz * freq_scale;
                double tau     = spec->tau_s;
                if (cfg->enable_shape_variation) {
                    carrier *= 1.0 + sm_signed(&s->rng_state)
                                    * cfg->shape_frequency_jitter;
                    tau     *= 1.0 + sm_signed(&s->rng_state)
                                    * cfg->shape_decay_jitter;
                }
                if (tau < 1e-6) tau = 1e-6;
                p->shock_amp    [k][0] = amp;
                p->shock_carrier[k][0] = carrier;
                p->shock_tau    [k][0] = tau;
                p->num_modes    [k]    = 1;
                p->shock_amp_dominant[k] = amp;
            } else {
                if (nm > TGW_SYNTH_MAX_MODES_PER_SHOCK)
                    nm = TGW_SYNTH_MAX_MODES_PER_SHOCK;
                double dom = 0.0;
                for (int m = 0; m < nm; ++m) {
                    double amp     = spec->modes[m].amplitude * amp_scale;
                    double carrier = spec->modes[m].carrier_hz * freq_scale;
                    double tau     = spec->modes[m].tau_s;
                    if (cfg->enable_shape_variation) {
                        carrier *= 1.0 + sm_signed(&s->rng_state)
                                        * cfg->shape_frequency_jitter;
                        tau     *= 1.0 + sm_signed(&s->rng_state)
                                        * cfg->shape_decay_jitter;
                    }
                    if (tau < 1e-6) tau = 1e-6;
                    p->shock_amp    [k][m] = amp;
                    p->shock_carrier[k][m] = carrier;
                    p->shock_tau    [k][m] = tau;
                    if (amp > dom) dom = amp;
                }
                p->num_modes[k] = nm;
                p->shock_amp_dominant[k] = dom;
            }
        }

        p->start_sample = s->next_beat_sample;
        {
            /* End-sample bound uses the LOCK shock's longest mode tau. */
            double tau_max = 0.0;
            for (int m = 0; m < p->num_modes[TGW_SYNTH_NUM_SHOCKS - 1]; ++m) {
                double t = p->shock_tau[TGW_SYNTH_NUM_SHOCKS - 1][m];
                if (t > tau_max) tau_max = t;
            }
            const double last = p->shock_time_s[TGW_SYNTH_NUM_SHOCKS - 1]
                              + 6.0 * tau_max
                              + cfg->tail_after_lock_s;
            p->end_sample = (uint64_t)llround(last * cfg->sample_rate);
        }
    }

    /* Fill the ground-truth event. */
    if (out_ev) {
        memset(out_ev, 0, sizeof(*out_ev));
        out_ev->beat_index   = s->beat_index;
        out_ev->kind         = kind;
        out_ev->time_s       = beat_time;          /* = UNLOCK time   */
        out_ev->sample_index = s->next_beat_sample;
        out_ev->num_shocks   = TGW_SYNTH_NUM_SHOCKS;
        for (int k = 0; k < TGW_SYNTH_NUM_SHOCKS; ++k) {
            const double t = p ? p->shock_time_s[k]
                                : beat_time + frac[k] * u2d;
            out_ev->shocks[k].phase        =
                (tgw_synth_shock_phase_t)(k + 1);  /* 1..5            */
            out_ev->shocks[k].time_s       = t;
            out_ev->shocks[k].sample_index =
                (uint64_t)llround(t * cfg->sample_rate);
            out_ev->shocks[k].amplitude    =
                p ? p->shock_amp_dominant[k] * gain : 0.0;
        }
        out_ev->unlock_to_drop_s = out_ev->shocks[3].time_s
                                 - out_ev->shocks[0].time_s;
        out_ev->bph_wander_us    = s->current_wander_us;
        out_ev->packet_gain      = gain;
        out_ev->amplitude_deg    = cfg->amplitude_deg;
        out_ev->lift_angle_deg   = cfg->lift_angle_deg;
        if (s->beat_index > 0) {
            out_ev->interval_from_previous_us =
                (beat_time - s->last_beat_time_s) * 1e6;
            out_ev->applied_interval_offset_us = s->pending_offset_us;
            out_ev->timing_jitter_us           = s->pending_jitter_us;
        }
    }

    s->last_beat_time_s = beat_time;
    ++s->beat_index;
    schedule_beat(s);
}

/* ====================== per-sample synthesis ======================= */

/* Sum of one packet's five causal damped sinusoid groups at an
 * absolute sample. Each shock can have multiple resonant modes; each
 * mode contributes only at and after the shared shock onset. */
static double packet_sample(const tgw_synth_packet_t *p,
                            uint64_t abs_sample, double sr)
{
    const double t = (double)abs_sample / sr;
    double acc = 0.0;
    for (int k = 0; k < TGW_SYNTH_NUM_SHOCKS; ++k) {
        const double dt = t - p->shock_time_s[k];
        if (dt < 0.0) continue;                  /* causal: silent   */
        const int nm = p->num_modes[k] > 0 ? p->num_modes[k] : 1;
        for (int m = 0; m < nm; ++m) {
            const double env = exp(-dt / p->shock_tau[k][m]);
            if (env < 1e-4) continue;            /* ringdown spent   */
            acc += p->shock_amp[k][m] * env
                 * sin(2.0 * M_PI * p->shock_carrier[k][m] * dt);
        }
    }
    return acc * p->gain * p->polarity;
}

/* One biquad band-pass resonator, transposed direct-form II. */
static double resonator(double x, double *z1, double *z2,
                        double sr, double f, double q, double gain)
{
    if (gain == 0.0 || f <= 0.0) return 0.0;
    const double w0    = 2.0 * M_PI * clampd(f, 1.0, 0.45 * sr) / sr;
    const double alpha = sin(w0) / (2.0 * (q > 0.1 ? q : 0.1));
    const double a0 = 1.0 + alpha;
    const double b0 =  alpha / a0;
    const double b2 = -alpha / a0;
    const double a1 = -2.0 * cos(w0) / a0;
    const double a2 = (1.0 - alpha) / a0;

    const double y = b0 * x + *z1;
    *z1 = (*z2) - a1 * y;
    *z2 = b2 * x - a2 * y;
    return gain * y;
}

/* One-pole low-pass; returns the filtered value and updates state. */
static double one_pole_lp(double x, double *state, double cutoff, double sr)
{
    const double a = exp(-2.0 * M_PI
                         * clampd(cutoff, 1.0, 0.45 * sr) / sr);
    *state = (1.0 - a) * x + a * (*state);
    return *state;
}

/* ============================ lifecycle ============================ */

int tgw_synth_init(tgw_synth_t *s, const tgw_synth_config_t *cfg,
                   char *err, size_t err_size)
{
    if (!s || !cfg) {
        if (err && err_size) snprintf(err, err_size, "NULL argument");
        return 0;
    }
    if (!tgw_synth_validate_config(cfg, err, err_size))
        return 0;

    memset(s, 0, sizeof(*s));
    s->cfg = *cfg;
    s->initialized = 1;
    tgw_synth_reset(s);
    return 1;
}

void tgw_synth_reset(tgw_synth_t *s)
{
    if (!s) return;

    s->absolute_sample_index = 0;
    s->beat_index            = 0;
    s->last_beat_time_s      = 0.0;
    s->current_wander_us     = 0.0;
    s->pending_offset_us     = 0.0;
    s->pending_jitter_us     = 0.0;
    s->rng_state             = s->cfg.seed ? s->cfg.seed : 0xD1CEULL;

    for (int i = 0; i < TGW_SYNTH_MAX_ACTIVE_PACKETS; ++i)
        s->packets[i].active = 0;

    s->res1_s1 = s->res1_s2 = 0.0;
    s->res2_s1 = s->res2_s2 = 0.0;
    s->noise_lp_state = s->noise_hp_state = 0.0;
    s->mic_hp_state   = 0.0;

    /* Schedule beat 0. */
    schedule_beat(s);
}

void tgw_synth_destroy(tgw_synth_t *s)
{
    if (s) memset(s, 0, sizeof(*s));
}

/* ============================== fill =============================== */

tgw_synth_fill_result_t tgw_synth_fill(tgw_synth_t *s,
                                       float *out_pcm, size_t out_count,
                                       tgw_synth_event_t *events,
                                       size_t event_capacity)
{
    tgw_synth_fill_result_t r;
    memset(&r, 0, sizeof(r));
    if (!s || !s->initialized || (out_count > 0 && !out_pcm))
        return r;

    const tgw_synth_config_t *cfg = &s->cfg;
    const double sr = cfg->sample_rate;

    r.first_sample_index = s->absolute_sample_index;

    for (size_t i = 0; i < out_count; ++i) {
        const uint64_t abs = s->absolute_sample_index;

        /* Start every beat whose onset is this sample. (A loop, not an
         * if, so a degenerate config with two beats on one sample is
         * still handled.) */
        while (abs == s->next_beat_sample) {
            tgw_synth_event_t ev;
            start_packet(s, &ev);
            if (events && r.events_written < event_capacity)
                events[r.events_written++] = ev;
            else
                ++r.events_dropped;
        }

        /* Dry signal: every active packet sounding at this sample. */
        double dry = 0.0;
        for (int k = 0; k < TGW_SYNTH_MAX_ACTIVE_PACKETS; ++k) {
            tgw_synth_packet_t *p = &s->packets[k];
            if (!p->active) continue;
            if (abs >= p->end_sample) { p->active = 0; continue; }
            if (abs <  p->start_sample) continue;
            dry += packet_sample(p, abs, sr);
        }

        /* Case-resonance colouration. */
        double wet = dry;
        if (cfg->enable_resonance) {
            wet += resonator(dry, &s->res1_s1, &s->res1_s2, sr,
                             cfg->resonance1_hz, cfg->resonance1_q,
                             cfg->resonance1_gain);
            wet += resonator(dry, &s->res2_s1, &s->res2_s2, sr,
                             cfg->resonance2_hz, cfg->resonance2_q,
                             cfg->resonance2_gain);
        }

        /* Noise. One PRNG draw per sample keeps the stream
         * block-size independent. */
        double n = 0.0;
        if (cfg->noise_rms > 0.0) {
            /* uniform[-1,1] has RMS 1/sqrt(3); scale to noise_rms. */
            n = sm_signed(&s->rng_state) * cfg->noise_rms * 1.7320508;
            if (cfg->enable_bandlimited_noise) {
                const double lp = one_pole_lp(n, &s->noise_lp_state,
                                              cfg->noise_high_hz, sr);
                const double base = one_pole_lp(lp, &s->noise_hp_state,
                                                cfg->noise_low_hz, sr);
                n = lp - base;          /* band-pass = LP minus lower LP */
            }
        } else {
            (void)sm_signed(&s->rng_state);  /* keep draw count fixed  */
        }

        double mixed = wet + n;

        /* Microphone high-pass. */
        if (cfg->mic_hpf_hz > 0.0) {
            const double low = one_pole_lp(mixed, &s->mic_hp_state,
                                           cfg->mic_hpf_hz, sr);
            mixed = mixed - low;
        }

        out_pcm[i] = (float)clampd(mixed, -1.0, 1.0);
        s->absolute_sample_index = abs + 1;
    }

    r.samples_written   = out_count;
    r.next_sample_index = s->absolute_sample_index;
    return r;
}

/* ============================ accessors ============================ */

uint64_t tgw_synth_current_sample_index(const tgw_synth_t *s)
{
    return s ? s->absolute_sample_index : 0;
}

double tgw_synth_current_time_s(const tgw_synth_t *s)
{
    if (!s || s->cfg.sample_rate <= 0.0) return 0.0;
    return (double)s->absolute_sample_index / s->cfg.sample_rate;
}

const char *tgw_synth_shock_phase_name(tgw_synth_shock_phase_t phase)
{
    switch (phase) {
        case TGW_SYNTH_SHOCK_UNLOCK:      return "UNLOCK";
        case TGW_SYNTH_SHOCK_IMPULSE_BEG: return "IMPULSE_BEG";
        case TGW_SYNTH_SHOCK_IMPULSE_END: return "IMPULSE_END";
        case TGW_SYNTH_SHOCK_DROP:        return "DROP";
        case TGW_SYNTH_SHOCK_LOCK:        return "LOCK";
        default:                          return "UNKNOWN";
    }
}
