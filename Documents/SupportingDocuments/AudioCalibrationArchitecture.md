# Audio Calibration Architecture

The sound-card clock calibration feature is divided into focused components so
that user-interface presentation, grade policy, persistence compatibility,
audio capture, SNTP transport, and numerical estimation can evolve and be
tested independently.

## Component responsibilities

### `AudioCalibrationWidget`

Owns the behavior of the complete **Input Device > Calibration** page. The
control hierarchy, layout, spacing, size policies, and light/dark-theme object
names are authored in `AudioCalibrationWidget.ui`; the C++ class wires signals
and presents immutable controller state. It emits user intent only and contains
no database, audio, network, or calibration-math code.

`updateUi()` is deliberately a short coordinator. Selection, controls, active
session results, uncertainty, grade progress, stored results, and saved-result
summaries are rendered by separate helper methods. Calibration thresholds are
not duplicated in the Designer file; explanatory text is generated from the
current policy through `AudioCalibrationPresentation`.

### `AudioCalibrationController`

Runs on the GUI thread and coordinates one calibration session. It validates
the selected device/rate, persists user preferences, creates and stops the
worker thread, applies or discards a result, handles Reset/Enable, and presents
warnings. `MainWindow` provides only the current audio selection and whether the
shared input path is idle. Reset and enable-state changes are rejected while a
normal measurement owns the Live timebase. Selection changes clear session-only
statistics before a different device/rate record is displayed.

### `AudioCalibrationStore`

Is the persistence boundary for device/rate calibration records. It constructs
the stable database key, validates stored JSON, saves results, removes Reset
records, toggles enable state, and reads/writes calibration preferences. Stored
records are reassessed against the current grade policy when loaded. The
explicit grade is authoritative, and the legacy score is normalized into the
matching compatibility band before serialization.

### `AudioCalibrationPolicy`

Contains grade thresholds and assessment rules only. Callers populate the named
`AssessmentInput` structure rather than passing adjacent booleans, counts,
spans, and ppm values positionally. The policy determines the current grade,
next grade, limiting factor, and compatibility score.

The grade requirements are:

| Grade | Overall allowance | Minimum span | Minimum effective observations |
|---|---:|---:|---:|
| Operational | <= 2.5 ppm | 2 hours | 30 |
| Precision | <= 1.0 ppm | 4 hours | 60 |
| Reference | strictly < 0.5 ppm | 8 hours | 120 |

Audio continuity is required for every grade. Exactly 0.500 ppm remains
Precision.

### `AudioCalibrationPresentation`

Owns human-readable grade names, style properties, limiting-factor names,
policy-derived requirement summaries, grade labels, and calibration guidance.
It does not define thresholds. As a final compatibility safeguard, it normalizes
a legacy score to the explicit grade before displaying both together.

### `AudioCalibrationSerialization`

Owns stable lowercase grade tokens and the mapping between explicit grades and
legacy 0-100 score bands:

- Collecting: 0-59
- Operational: 60-79
- Precision: 80-94
- Reference: 95-100

The explicit grade always wins. A stale score is repaired instead of being
allowed to produce a contradictory label.

### `AudioCalibrationUnits`

Provides the shared ppm, fractional-rate, and seconds/day conversions used by
the estimator, Live-recording sidecars, stored-result presentation, and
playback presentation. This prevents copies of conversion constants and
formulas from drifting apart.

### `AudioClockCalibrationWorker`

Runs on a dedicated `QThread`. It owns the temporary `QAudioSource`, drains
fixed timestamp points from the callback bridge, maps steady-clock timestamps to
fractional frame positions, detects stalls/restarts/discontinuities, and
coordinates the SNTP client and estimator. It has no widget or database
dependency.

`AudioCallbackCapture` and `AudioCapturePointQueue` form the soft-real-time
boundary. The Qt audio callback only counts complete frames and publishes one
fixed-size point through a lock-free SPSC queue. Allocation, locks, Qt signals,
network traffic, timeline updates, and statistics remain off the audio thread.

### `SntpClient`

Owns asynchronous DNS, UDP port 123 communication, NTP request/reply token
matching, packet validation, endpoint selection, timeout handling, and fallback
servers. It emits validated server/local midpoint observations and contains no
audio or regression logic. Successful server rotation selects the endpoint for
the next scheduled poll and does not generate an extra request.

### `AudioClockCalibrationEstimator`

Is a deterministic non-`QObject` numerical component. `calculate()` is a short
coordinator over independently named steps that:

1. initialize output statistics;
2. prepare centered observations;
3. calculate endpoint-relative minimum-delay weights;
4. fit one shared slope with an intercept per resolved endpoint;
5. apply Huber robust reweighting;
6. calculate Kish effective observation count and the Student's t interval;
7. calculate the conservative Internet-path allowance;
8. assess the grade and limiting factor; and
9. project the next grade when the network-floor model permits it.

The decomposition preserves the v11.1.1 estimator mathematics while making
individual responsibilities easier to review and test.

### Recording sidecar and playback components

`RecordingCalibrationSidecar` and `PlaybackCalibrationWidget` remain separate.
`PlaybackCalibrationWidget.ui` owns the read-only playback layout. The nested
**Live Setup / Playback Calibration** and **Input Setup / Calibration** tab
hierarchies are authored directly in `MainWindow.ui`; no runtime reparenting or
layout construction is performed.

Recording sidecar major format version 1 remains compatible. Schema revision 3
adds the optional `calibration_quality_grade` field. Revision-1 and revision-2
files fall back to their legacy score; revision-3 and later files treat the
explicit grade as authoritative and normalize the score for old score-only
consumers.

## Data flow

```text
MainWindow selected device/rate + idle state
                    |
                    v
       AudioCalibrationController
          |                    |
          v                    v
AudioCalibrationWidget   AudioCalibrationStore
          ^                    |
          |                    v
          |       AudioCalibrationPolicy
          |        /          |          \
          |  Presentation  Serialization  Units
          |
  queued statistics/status
          |
AudioClockCalibrationWorker (dedicated thread)
          |                    |
          v                    v
     SntpClient     AudioClockCalibrationEstimator
```

When an applied record changes, the controller emits
`selectedCalibrationChanged`. `MainWindow::EffectiveSampleRate()` reads the
controller's immutable selected record for Live mode. Playback continues to use
the valid recording-specific `.wav.cal` measured rate and never the current
computer's Live calibration.

## Threading and ownership

- `MainWindow` uniquely owns `AudioCalibrationController`.
- The controller uniquely owns `AudioCalibrationStore` and creates one
  `QThread` and one worker per calibration session.
- The worker owns its `QAudioSource`, timers, and `SntpClient` on the worker
  thread.
- Worker-to-controller updates are queued to the GUI thread.
- Shutdown remains cooperative and bounded; no `QThread::terminate()` or
  unbounded wait path exists. The controller queues the worker's normal stop
  path, waits for the configured deadline, then allows one short final grace
  period after requesting interruption and event-loop exit. If an operating-
  system backend is still blocked, callbacks into controller state are
  disconnected and the thread is isolated from controller ownership. The
  worker's owned Qt Multimedia and network objects remain alive until that
  thread exits, preventing both a shutdown hang and premature destruction.

## v11.2 production architecture

Version 11.2 extends the cleaned v11.1.2 boundaries without recombining responsibilities. `AudioClockCalibrationEstimator` owns the whole-run robust regression, statistical interval, Internet path allowance, diagnostic temporal/provider analyses, and next-grade projection. `SntpProviderConfiguration` owns the visible provider defaults, parsing, normalization, and validation. `SntpClient` receives the validated list unchanged and owns provider pinning and bounded endpoint replacement; it never appends hidden providers. `AudioCalibrationGradeTracker` owns three-observation promotion confirmation. `AudioCalibrationStore` owns append-only immutable records and the active index. `AudioCalibrationHistoryDialog` renders history and emits user intent only.

The worker uses Qt 6.11 callback-based capture. A minimal soft-real-time callback publishes cumulative frame timestamps to a bounded lock-free queue, and the worker thread drains those points into the interpolation timeline. This removes the QIODevice ring-buffer dependency while keeping stream integrity detection separate from regression and grade policy. Regression is recalculated when evidence changes; one-second UI refreshes republish cached statistics.

The estimator remains deterministic and network-free. The authoritative allowance is `max(statistical interval, Internet path allowance)`. Temporal segments and provider-specific slopes are persisted diagnostics, not grade components. Reference remains stronger than Precision by requiring at least two qualified canonical independent providers.

The controller snapshots device, nominal rate, and requested server at session start, then persists that snapshot only after the worker exits. Reset removes authoritative index/legacy keys even when damaged data cannot be migrated; unreachable immutable documents are inert.
