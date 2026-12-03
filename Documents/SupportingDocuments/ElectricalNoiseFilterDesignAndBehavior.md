# Electrical Noise Filter: Design and Behavior

## Purpose and scope

ChronoPulse's optional **Electrical Noise Filter (60 Hz)** removes stable,
narrowband electrical interference observed in the two supplied noise
recordings. It is intended to improve detector and scope inputs without
destroying the short, broadband escapement shocks used for rate, beat-error,
and amplitude measurement.

The control appears on **Settings/Advanced > Misc**, immediately below
**High Pass Cutoff**. The two controls are related to input conditioning but
are independent:

- **High Pass Cutoff** configures the timegrapher detector's normal high-pass
  setting.
- **Electrical Noise Filter (60 Hz)** enables the targeted adaptive canceller
  described here.

Windows microphone effects are a third, operating-system-level concern. Their
selector and measurement-start behavior are documented separately in
`WindowsAudioEnhancementsDesignAndBehavior.md`.

## User-visible behavior

- The first-run/default state is **Off**.
- Once the user changes the checkbox, the choice persists in the watch
  database under the application-setting key
  `analysis_electrical_noise_filter_enabled`.
- The checkbox is disabled during an active measurement, matching other
  analysis controls. Its state can be changed again after the run stops.
- Enabling or disabling the option resets its adaptive history, preventing
  estimates from the previous mode from leaking into the new mode.
- Starting a new detector epoch also resets the adaptive history.

When the filter is Off, `processInPlace()` returns before reading or modifying
the buffer. The disabled path is therefore an exact sample-for-sample
pass-through and performs no filter-state updates.

## Signal path

All Live, Playback, and Simulation modes converge on the shared analysis
consumer in `MainWindow::ProcessSamples`:

```text
worker capture/playback/simulation
              |
              +----> monitor output (raw)
              |
              v
       shared raw ring buffer
              |
              +----> WAV writer (raw)
              |
              v
       analysis block copy
              |
              v
   ElectricalNoiseFilter (optional)
              |
              +----> Sound Scope
              +----> detector / event scopes / analytics
```

Raw WAV recordings and monitor audio are deliberately taken before the filter.
They retain the captured signal so a recording can be reviewed or reprocessed
later. Every scope and detector that consumes the analysis block sees the same
filtered samples when the option is enabled.

## DSP design

`ElectricalNoiseFilter` is a small, allocation-free streaming component in
`ElectricalNoiseFilter.h/.cpp`. It contains two stages.

### Subsonic conditioning

A second-order Butterworth high-pass at 25 Hz removes the measured 7-12 Hz
drift before the adaptive line estimator. This internal conditioning stage is
fixed and is separate from the user-visible detector High Pass Cutoff.

### Adaptive narrowband cancellation

The canceller maintains a sine/cosine oscillator and two adaptive weights for
each target line:

`60, 120, 180, 360, 420, 600, 660, 780, 900, 1020, 1140, 1380, 1500, 3000,
4000, and 6000 Hz`.

The 60 Hz entries cover only the persistent mains harmonics measured in the
recordings; omitted harmonics are intentional. The 3, 4, and 6 kHz entries
target stable electronic tones. Avoiding a full comb filter reduces the risk
of suppressing useful watch energy between those lines.

For every sample, the current sinusoidal estimate is subtracted from the
conditioned input. A normalized time-based adaptation step updates the weights:

```text
adaptation step = 2 / (sample rate * 0.05 seconds)
```

Expressing adaptation in seconds keeps convergence behavior consistent from
44.1 through 384 kHz. Oscillator phases advance recursively without per-sample
trigonometric calls and are renormalized every 4096 samples to limit numerical
drift. Targets above 45% of the current sample rate are automatically inactive.

Non-finite input samples are converted to zero in the enabled path, and output
is bounded to the valid floating-point PCM range `[-1, +1]`.

## State and lifecycle

`setEnabled()` resets state only when the enabled value actually changes.
`reset()` clears the sample-rate configuration, biquad delay values, oscillator
phases, adaptive weights, and renormalization counter. A sample-rate change
causes automatic reconfiguration before the next block is processed.

The component owns no external audio buffers and allocates no memory while
processing. All state is owned by `MainWindow` and is used on the shared
analysis path.

## Verification

`Tests/ElectricalNoiseFilterTests.cpp` provides deterministic, hardware-free
coverage for:

- Off-by-default behavior;
- exact disabled pass-through before and after filtering;
- streaming with irregular block sizes;
- rejection of representative measured interference lines;
- preservation of a nearby non-target tone; and
- consistent operation at 44.1, 48, 96, 192, and 384 kHz.

`verification/verify_electrical_noise_filter_integration.py` checks the UI
placement, unchecked Designer default, persistence wiring, source integration,
and the ordering that keeps WAV recording raw while filtering detector input.

## Source ownership

- `ElectricalNoiseFilter.h/.cpp`: DSP implementation and state.
- `MainWindow.ui`: checkbox placement, default, and guidance.
- `MainWindow.cpp`: persistence, lifecycle, raw/analysis ordering, and UI state.
- `Tests/ElectricalNoiseFilterTests.cpp`: deterministic DSP regression test.
- `verification/verify_electrical_noise_filter_integration.py`: integration
  invariants.
