# Sound-Card Clock Calibration

ChronoPulse provides Internet SNTP calibration under **Settings / Advanced > Input Device > Calibration**. The calibration measures the selected input device's effective sample rate and stores that floating-point rate for Live timing calculations.

## What the calibration changes

A sample-clock error creates the same fractional error in absolute Rate Error:

```text
1 ppm of residual sample-clock error = 0.0864 seconds/day
```

The calibration grades are:

| Grade | Timebase accuracy | Maximum absolute Rate Error impact | Observation span | Effective observations |
|---|---:|---:|---:|---:|
| Operational | <= 2.5 ppm | <= 0.2160 s/day | 2 hours | 30 |
| Precision | <= 1.0 ppm | <= 0.0864 s/day | 4 hours | 60 |
| Reference (optional) | < 0.5 ppm | < 0.0432 s/day | 8 hours | 120 |

Audio continuity is required for every grade. Exactly 0.500 ppm remains **Precision**. Reference additionally requires observations from at least two qualified independent time providers.

**Precision is the normal recommended stopping point.** Beat Error and Amplitude are affected only fractionally by sample-clock error and do not require Reference-grade timing.

## Deliberately simple evidence model

Version 11.2 uses two authoritative uncertainty components:

```text
authoritative allowance =
    max(statistical 95% interval, Internet path allowance)
```

All accepted observations contribute to the authoritative regression from the start of the session. ChronoPulse does not impose a fixed sound-card warm-up because settling behavior is device-specific and the selected device may already have been powered before calibration begins.

Potential settling remains visible in temporal diagnostics and cross-run comparison. Those diagnostics help the user recognize changing operating conditions without discarding a universal, unsupported amount of otherwise valid evidence.

ChronoPulse still calculates whole-run temporal segments and provider-specific slopes. They are displayed and persisted as **diagnostics only**. Qt application-delivery timestamps are not guaranteed to be hardware capture timestamps on every backend, and all providers share the same audio timeline, so those diagnostics do not block an otherwise valid grade.

## Audio-frame timeline

ChronoPulse 11.2 requires Qt 6.11 or newer and uses `QAudioSource`'s callback interface for calibration capture. Qt invokes a minimal callback on its soft-real-time audio thread whenever the backend supplies a buffer. The callback performs only three operations:

1. count complete interleaved frames;
2. timestamp the cumulative frame count with the monotonic clock; and
3. publish that fixed-size point to a lock-free single-producer/single-consumer queue.

The callback does not allocate memory, acquire locks, emit Qt signals, perform network work, or run the estimator. A precise worker-thread timer drains the queue and appends the points to the bracketed audio-frame timeline. This removes the application-thread `QIODevice` ring buffer that could fill while regression or UI work briefly occupied the worker event loop.

The queue has enough fixed capacity to absorb more than sixteen seconds of delay even at a 1 ms callback period, and several minutes at typical callback periods. Exhausting that queue still invalidates the run because reference observations could no longer be bracketed reliably.

The worker invalidates a run on an audio backend error, unexpected stop or suspension, callback format violation, callback-queue exhaustion, a non-monotonic frame timeline, a multi-second loss of audio callbacks, or a sustained gross delivery-rate discontinuity. Normal callback timing variation is not converted into a ppm-level grade penalty.

## SNTP and regression model

ChronoPulse:

1. pins each canonical provider to one resolved endpoint for the run;
2. replaces an endpoint only after bounded repeated transport failure;
3. interpolates the audio capture-head timeline at each accepted SNTP midpoint;
4. fits one shared sample-rate slope with one intercept per resolved endpoint;
5. gives low-delay observations more weight;
6. applies Huber robust weighting to reduce isolated outlier influence; and
7. calculates a Student's t 95% interval using Kish effective observations.

The Internet path allowance is a conservative engineering allowance derived from qualified endpoint delay and time span. It is not a traceable laboratory confidence interval.

## Confirmation and applying a result

A maturity promotion is confirmed after **three consecutive accepted SNTP observations** support it. Repainting the UI or waiting without new observations cannot advance confirmation. Loss of support downgrades immediately, and an audio-continuity failure invalidates the run.

- Operational may be applied with an accuracy notice.
- Precision is the normal recommended completion point.
- Reference is an optional extended result.
- Collecting cannot be applied.

## Reading the display

The normal result panel shows:

- measured sample rate and clock error;
- statistical 95% interval;
- Internet path allowance;
- authoritative timebase allowance;
- Rate Error contribution in seconds/day;
- grade, limiting factor, and next-grade estimate; and
- three-observation confirmation progress when applicable.

Advanced diagnostic values include:

- first-half, second-half, and block-rate variation; and
- provider-specific slope comparison and resolution.

Those fields are explicitly labeled **Diagnostic only** and are not included in the authoritative allowance.

## Time-provider configuration

The Calibration tab displays the complete provider list. Enter one SNTP/NTP hostname or IP address per line. The first distinct provider is preferred for the first scheduled observation. ChronoPulse rotates scheduled observations through the visible list and may try the remaining entries as fallbacks when the scheduled provider fails within a polling slot.

The standard list is Google Public NTP, Cloudflare Time, NTP Pool, and Windows Time. **Restore Default Providers** restores that list. ChronoPulse does not append hidden providers. Aliases operated by the same organization are normalized to one provider so they cannot be counted as independent Reference-grade evidence. Up to 16 providers may be configured.

The complete configured order is stored with each new calibration history record. Older records may contain only the former single preferred-server field.

## Expected duration

ChronoPulse polls every 15 seconds during the first 10 minutes, every 30 seconds until one hour, then at the selected steady-state interval. Server rotation selects the provider for the next scheduled observation and does not create an extra request.

With roughly 50-55 ms low-delay endpoint RTT, typical total run times are approximately:

- Operational: about 3-3.5 hours;
- Precision: about 7-8 hours; and
- optional Reference: about 14.5-16 hours.

These are estimates. Statistical resolution, route changes, effective observation count, and provider coverage can move them.

## Stored results and history

Completed calibrations are immutable history records. A separate index selects the active record and whether calibration is enabled. Records retain the authoritative evidence plus temporal and provider diagnostics for troubleshooting and cross-run comparison.

When a new result is applied, ChronoPulse compares it with the previous active result in ppm and seconds/day. The application never automatically averages historical calibrations.

Legacy records remain readable. Because older records do not contain the full v11.2 evidence, migration does not retroactively promote them to Reference.

Playback uses the immutable calibration snapshot in the recording sidecar. Calibration changes time interpretation only; it never resamples audio.

## Operating guidance

During calibration:

- keep the device on the same USB port and power source;
- prevent sleep;
- keep the network active;
- avoid connecting or disconnecting other audio devices; and
- keep the computer in a reasonably consistent thermal and power state.

Internet SNTP calibration is intended to make ChronoPulse's absolute Rate Error accurate enough for watch analysis. It is not a GPS/PPS-disciplined laboratory time reference.
