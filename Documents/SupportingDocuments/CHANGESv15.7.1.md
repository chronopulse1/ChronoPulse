# Amplitude equation correction — change package

Base: ChronoPulse v15.7. Five files, 18 changed lines (13 code, 5 comment).
No other changes. Equation rationale and references are in
`AMPLITUDE_EQUATION.md`, deliberately not in the source.

## Summary

Every amplitude site computed `λ / sin(2x)` where the correct relation is
`λ / (2·sin(x))`, with `x = π·t_AC/T_osc`. The two agree to first order and
diverge by `1/cos(x)`, so readings were high by ~0.45% at healthy amplitudes
and ~1.3% (≈2°) by 160°.

## Files and lines

### ChronoPulse/ChronoAnalytics.cpp — main measurement path
Feeds the readout, deviation statistics, traces, PDF reports, power reserve.

- 564 — `lift` renamed `t_ac` (the local is a time, not an angle)
- 568 — rename
- 569 — `std::sin(2.0 * kPi * lift / T_osc)` → `std::sin(kPi * t_ac / T_osc)`
- 571 — `lift_angle_ / s` → `0.5 * lift_angle_ / s`

### ChronoPulse/MainWindow.cpp — `MainWindow::Amplitude()`
Called at line 10264 for the Event Scope per-beat annotation.

- 8528 — `LiftAngle/sin((2.0*M_PI*T1)/(7200.0/BPH))` → `0.5*LiftAngle/sin((M_PI*T1)/(7200.0/BPH))`

### ChronoPulse/AdvEventScope/AdvancedEventScopeMath.h

- 28 — `AdvancedEventScopeAmplitudeExact()`: same substitution as MainWindow.cpp
- 52 — `AdvancedEventScopeComputeAmplitudeDegrees()` recomputes the sine inline as
  a near-zero guard rather than calling the function above, so it carried its own
  copy of the old argument. The displayed value comes from line 28 and was already
  correct once that was fixed; this aligns the guard with the computation it
  protects (and stops the stale expression reading as the formula)

### ChronoPulse/BeatScope/BeatScopeTimegrapherAdapter.cpp — Beat Scope adapter readout

- 250 — `(2.0 * kPi * t1Seconds) / (7200.0 / bph)` → `(kPi * t1Seconds) / (7200.0 / bph)`
- 254 — `liftAngleDegrees / sine` → `0.5 * liftAngleDegrees / sine`

### ChronoPulse/BeatScope/BeatScopeBuilder.cpp — forward readout and degree-marker inverse

- 45 — comment: equation restated
- 52 — `(2.0 * kPi * t1Seconds) / (7200.0 / bph)` → `(kPi * t1Seconds) / (7200.0 / bph)`
- 59 — `liftAngleDegrees / sine` → `0.5 * liftAngleDegrees / sine`
- 280, 285 — comment: equation and inverse restated
- 287-289 — comment block instructing against the `λ/(2·amplitude)` form removed;
  that form is now the correct one. Replaced with a pointer to `AMPLITUDE_EQUATION.md`
- 295 — `cfg.liftAngleDegrees / double(deg)` → `cfg.liftAngleDegrees / (2.0 * double(deg))`
- 298 — `beatSeconds * std::asin(ratioExact) / kPi` → `2.0 * beatSeconds * std::asin(ratioExact) / kPi`

The BeatScope inverse (295, 298) must move with the forward (52, 59): it positions
the degree markers, and leaving it on the old relation would put the markers out of
agreement with the readout beside them.

## Verification performed

- `ChronoAnalytics.cpp` compiled and run against libtimegrapher V5.19 on real
  recordings. Amplitude falls as predicted: ST3600 327.89 → 326.85,
  NH35 262.42 → 261.12, MissingA 250.47 → 249.11, Delay 269.55 → 268.28.
  Clean at `-Wall -Wextra`.
- All patched expressions were extracted verbatim from the shipped files,
  compiled, and cross-checked against `libtgan::compute_amplitude_deg` over
  bph ∈ {18000, 21600, 28800, 36000} × amplitude ∈ {320, 280, 230, 180, 150}:
  80 checks, maximum deviation 5.7e-14°.
- BeatScope inverse round-trips its own forward to 5.7e-14°.
- Round-trip against `TgwSynth`: audio synthesised at a commanded amplitude now
  reads back at that amplitude.

`MainWindow.cpp`, `BeatScopeBuilder.cpp` and `BeatScopeTimegrapherAdapter.cpp`
were not compiled as whole translation units here — they need the Qt build. The
edited expressions were extracted from those files and compiled in isolation, so
the arithmetic is verified but the surrounding compilation is not.

No validation against a reference instrument has been performed. The evidence is
agreement with the published equation and internal consistency across the
codebase, not a measurement of a watch of independently known amplitude.

## Expected side effects

- Amplitude readings drop by roughly 1.0–1.4°, more as amplitude falls.
- Deviation-statistics history recorded before the change sits ~1.2° above
  anything recorded after; the amplitude histogram will span the discontinuity
  unless it is reset.
- `AmplitudeTrustState` thresholds were tuned against the old readings. A ~1.2°
  shift is unlikely to cross any of them, but worth a check.
