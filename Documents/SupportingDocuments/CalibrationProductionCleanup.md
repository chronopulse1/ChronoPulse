# Calibration Production Cleanup

This maintenance pass completes three non-functional cleanup items after the
Designer-based calibration interface conversion.

## Stale documentation

`CalibrationQuality80AndSidecarVersionPolicy.md` now records that the originally
deferred architecture work was completed by the later calibration architecture
and Designer-interface changes. It no longer describes UI/controller extraction
as pending.

## Bounded cooperative shutdown ownership

`AudioCalibrationController::shutdownAndWait()` queues the worker's regular
`stop()` path so worker-owned audio, timer, DNS, and UDP objects are cleaned up
on their owning thread. The controller waits for the configured graceful
deadline, then issues interruption plus `quit()` and allows one short bounded
final grace period.

If a platform multimedia backend remains blocked after both deadlines, the
controller disconnects all callbacks into controller state and removes the live
`QThread` from controller parent ownership. The worker and its owned resources
remain intact until the native thread eventually exits, at which point the
existing `finished()` cleanup connections reclaim them. If the backend never
returns, those isolated objects deliberately survive only until process exit.
This fail-closed path prevents both an application shutdown hang and destruction
of memory that a live worker may still access. No `QThread::terminate()` and no
unbounded `wait()` path is used.

## Designer widget access

`AudioCalibrationWidget` no longer caches a parallel collection of `QPointer`
aliases for controls already owned by `Ui::AudioCalibrationWidget`. Presentation
code accesses controls directly through the generated `Ui` object. This leaves
one authoritative object name and one ownership path for every Designer control.

These changes do not alter calibration mathematics, quality thresholds,
persistence, `.wav.cal` compatibility, Live/Playback sample-rate precedence, or
user-visible layout.
