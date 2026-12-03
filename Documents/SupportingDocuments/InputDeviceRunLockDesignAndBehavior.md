# Input-device run lock: design and behavior

## Purpose

ChronoPulse must not change audio endpoints during a measurement. Mixing data
from different microphones, drivers, gain states, or device clocks would make a
run internally inconsistent even when both endpoints remain available.

## User-visible behavior

- Pressing **Start** snapshots the selected input endpoint and disables the
  **Input Device** selector.
- The selected endpoint remains visible, but another endpoint cannot be chosen
  until the run is stopped.
- **Rescan** and operating-system hot-plug notifications may refresh the list;
  they do not change the endpoint associated with the active run.
- If the locked endpoint disappears, ChronoPulse retains a clearly labeled
  `current run` placeholder. A Live run that loses the endpoint cannot silently
  continue on another microphone.
- Pressing **Stop** unlocks the selector. If the locked endpoint disappeared,
  the normal stopped-state device-priority policy selects an available input.
- Automatic preferred-device selection is therefore a stopped-state behavior
  only. It never changes an active Live, Playback, or Simulation run.

## Implementation ownership

`MainWindow::SetGuiRunMode()` owns the transition into the locked UI state. It
records `mLockedInputDevice`, sets `mInputDeviceSelectionLocked`, and disables
`InputDeviceComboBox`.

`MainWindow::RefreshAudioDevices()` may rebuild the list at any time. When the
lock is active it preserves `mLockedInputDevice` by endpoint ID, with the
existing unique-description fallback for backends that regenerate opaque IDs.

`MainWindow::on_InputDeviceComboBox_currentIndexChanged()` keeps its lock check
as defense in depth. This rejects a queued or programmatic index change even
though normal user interaction is already prevented by the disabled widget.

`MainWindow::SetGuiStopMode()` is the single normal unlock point. It clears the
snapshot, enables the selector, and refreshes the list if the locked endpoint
was removed.

## Invariants

1. An active run has one immutable input endpoint.
2. Refreshing or hot-plugging cannot replace that endpoint.
3. No stopped-state automatic-priority decision runs while the lock is active.
4. The selector is enabled again after every normal stop/cancel path that calls
   `SetGuiStopMode()`.
5. AGC and enhancement state are not written merely because a list refresh or
   selection bind occurred; their existing explicit control policies remain
   unchanged.

