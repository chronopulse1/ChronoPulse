# Balance Amplitude from the A-to-C Interval

Reference note for ChronoPulse and libtimegrapher. This document holds the
equation, its derivation, its references, and the assumptions under which it
holds. The source files deliberately carry none of this.

## Symbols

| Symbol | Meaning | Unit |
|---|---|---|
| `A` | Balance amplitude (equilibrium position to turning point) | degrees |
| `λ` | Lift angle — balance rotation while the impulse pin is in contact with the pallet fork | degrees |
| `t` | Lift time, measured as the A-to-C interval (first impulse / unlocking, to third impulse / drop) | seconds |
| `n` | Beat number | beats per hour |
| `f` | Balance oscillation frequency, `n / 7200` (each beat is a half oscillation) | Hz |
| `T_osc` | Full oscillation period, `7200 / n` | seconds |

## The equation

    A = λ / (2 · sin(π · f · t))

equivalently, in the form the code uses:

    A = 0.5 · λ / sin(π · t / T_osc)      with T_osc = 7200 / n
    A = 0.5 · λ / sin(π · t · n / 7200)

The inverse, for generating a target amplitude or placing a degree marker:

    t = (T_osc / π) · asin(λ / (2 · A))
      = (2 · beat_period / π) · asin(λ / (2 · A))      with beat_period = 3600 / n

### Derivation

The balance is modelled as a sinusoidal oscillator, `θ(t) = A · sin(2π t / T_osc)`.
The lift angle is swept symmetrically about the zero crossing, so the balance sits
at `±A · sin(π t / T_osc)` at the two ends of the interval. The swept angle is
therefore

    λ = 2 · A · sin(π · t / T_osc)

which rearranges to the equation above. Note the factor 2 is **outside** the sine.
`λ / sin(2π t / T_osc)` is a different expression — it is larger by `1 / cos(π t / T_osc)`
and is not this relation.

## Is it an approximation?

Yes. Three assumptions, all stated by Witschi:

1. **Sinusoidal balance motion.** Holds for a balance with a hairspring provided
   escapement interference is minimal.
2. **The zero crossing lies midway between unlocking and drop.** The lift angle is
   assumed symmetric about the equilibrium position.
3. **The A-to-C interval equals the lift time.** It does not, exactly. A small
   deviation arises from the interval between the escape wheel leaving the pallet
   fork and striking the banking pin — *lost motion*. This is a known systematic
   affecting every acoustic timegrapher, including commercial instruments, and is
   not corrected for here.

The lift angle itself is a per-movement constant supplied by the user; an incorrect
lift angle scales the result proportionally and will usually dominate the error
terms above.

### The small-angle form

For small `π f t`, `sin(x) → x`, giving the widely published linear form:

    A ≈ λ / (2π · f · t) = 3600 · λ / (π · t · n)

This is an approximation *of the equation above*, not an alternative to it. It reads
slightly low, and the gap grows as amplitude falls (roughly 0.2% at 280°, 0.6% at
150°). It is the form printed in the Vibrograf B600 manual and is used by
`libtgacf::amp_from_gap`, which is intentionally left on it.

## References

1. **Witschi Electronic AG**, *Testing Methods for Mechanical Watches*,
   edition 2025-11-18, page 12, formula (6):
   `A = λ / (2 sin(πft)) ≈ λ / (2πft)`.
   Same page: the lift-time definition, the sinusoidal assumption, the note that
   most modern movements use a lift angle near 51°, and the lost-motion caveat.
2. **Vibrograf B600 Operating Manual (B 600 M / Q)**, page 9, section 2.0
   "Calculation of Amplitude": `Amp = (3600 · λ) / (t · π · n)` — the small-angle
   form, with a worked example (λ = 52°, n = 28800, t = 0.009 s → 230°).
   Page 10 documents the instrument's "MS Window" minimum-amplitude cutoff, its
   handling of unstable `t` when the drop pulse is ambiguous.

## Where this is implemented

Exact form (`2·sin` outside):

| Component | Function |
|---|---|
| libtgan | `compute_amplitude_deg()` |
| ChronoPulse | `ChronoAnalytics::onC()` |
| ChronoPulse | `MainWindow::Amplitude()` |
| ChronoPulse | `AdvancedEventScopeAmplitudeExact()` |
| ChronoPulse | `BeatScopeBuilder` — forward readout, and the inverse used for degree markers |
| ChronoPulse | `BeatScopeTimegrapherAdapter::...` — Beat Scope adapter readout |
| TgwSynth | `tgw_synth_compute_unlock_to_drop_s()` — the inverse, used to synthesise audio at a commanded amplitude |

Small-angle form, intentionally:

| Component | Function |
|---|---|
| libtgacf | `amp_from_gap()` |

Because the synthesiser and the readers now invert the same relation, audio
generated at a commanded amplitude reads back at that amplitude, which makes the
simulator a usable end-to-end check of this path.
