# ChronoPulse v12.0 Input-Device Processing-State Fix

## Corrected behavior

- Selecting a microphone no longer changes that endpoint's AGC or Audio
  enhancements state.
- Startup, manual Rescan, priority-based hot-plug selection, and selecting a
  different input now bind the endpoint and display its existing processing
  state without imposing Off.
- Returning to a previously selected microphone therefore shows the state that
  microphone retained in Windows or its platform audio controls.
- Live Start continues to disable AGC and Audio enhancements immediately, as
  required for unprocessed chronometric measurements. The policy is reasserted
  after stabilization and immediately before opening capture.
- Automatic Windows re-enumeration of the same physical endpoint retains the
  existing enhancement-selection recovery needed to survive transient effects
  property-store changes. That recovery is not used for manual selections and
  never writes AGC.

## Design cleanup

The former `ConfigureSoundCard(bool)` mixed endpoint discovery, UI
synchronization, device selection, and Live-run policy. It has been replaced by
three explicit operations:

- `BindSelectedMicrophoneControls()` performs endpoint binding, capability
  discovery, persistent gain application, and read-only AGC/effects display.
- `RestoreMicrophoneEnhancementsAfterAutomaticRebind()` handles only a proven
  automatic rebind of the same physical Windows endpoint.
- `EnforceLiveMicrophoneProcessingPolicy()` owns automatic AGC and Audio
  enhancements Off writes for Live measurement startup.

`ApplyInputDeviceSelection()` no longer accepts a behavior-changing Boolean.
Its single responsibility is to populate the selected device's sample rates,
bind its controls, and refresh calibration selection.

## Verification

- The Windows enhancements static verifier now rejects AGC or effects writes
  in the device-binding function.
- It verifies that manual input selection uses only the read-only binding path.
- It verifies that same-device refresh recovery is scoped to enhancements and
  that all automatic Off writes are owned by the Live-start policy.
- Existing gain and macOS gain-persistence verifiers were updated only for the
  renamed binding function; their behavioral assertions are unchanged.

The application version remains **12.0**.
