# ChronoPulse v12.2 input-device run-lock fix

Date: 2026-08-18

## Corrected behavior

- The **Input Device** selector is now disabled for the complete duration of a
  Live, Playback, or Simulation run.
- A different microphone can no longer appear selected briefly and then be
  reverted by the run-lock handler.
- The endpoint selected when **Start** is pressed remains the immutable run
  endpoint until **Stop** completes.

## Preserved behavior

- Audio-device hot-plug notifications and **Rescan** can still refresh the
  available-device list without changing the active endpoint.
- A disconnected run endpoint is never silently replaced.
- Stopped-state preferred-device selection and plug-in priority are unchanged.
- Existing AGC, audio-enhancement, sample-rate, and cross-platform audio paths
  are unchanged.

## Verification

The new static regression check verifies the paired UI transitions, the locked
endpoint snapshot, the defensive change-handler guard, refresh preservation,
and the stopped-state unlock behavior.

