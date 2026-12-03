# ChronoPulse v14.8 — Recoverable ISO signal interruptions

## Behavior

An ISO run no longer fails solely because usable measurements are temporarily
unavailable or consecutive accepted results are more than ten seconds apart.
The acquisition origin, original fully-wound 0h result, target deadline and
previously recorded data remain unchanged. The countdown continues through an
interruption; the missing interval is not added to the target duration.

On detector lock loss and reacquisition, ChronoPulse discards the current
integration history. The ISO no-data watchdog also discards that history,
rather than restarting the measurement epoch. Recording resumes only after
synchronization and a fresh, complete integration window. Previous deviation
statistics remain intact. No missing samples or endpoint values are generated.

Actual audio-stream discontinuities (including ring-buffer overrun/producer
counter reset) and material BPH changes retain the existing stop-and-invalidate
behavior. User reset remains disabled during ISO. Ordinary measurements and
Tourbillon Polar keep their previous recovery behavior.

## Endpoint safeguards and interpretation

Successful promotion still requires reaching the target, a timely original 0h
result, a fresh Nh result within five seconds of the target, at least five
accepted results and an accepted-result span of at least half the target.
The first accepted result must arrive within the earlier of five minutes or
half the target. A persisted invalidation reason always prevents promotion.
Failed or early runs cannot replace previously successful ISO endpoints or
curves; their ordinary diagnostic position capture is still saved.

There is deliberately no replacement maximum-gap failure threshold. A gap
alone does not establish that the watch stopped, that audio was lost, or that
the original reference was destroyed. A successful endpoint comparison with
gaps is not evidence of uninterrupted watch operation or a complete rundown
curve. Long or frequent gaps require interpretation by the operator.

Accepted-result gaps exceeding ten seconds are summarized on successful save
and recorded in the ordinary position capture's existing JSON metadata:
`isoAcceptedSampleGapCount`, `isoAcceptedSampleGapSpanMilliseconds`, and
`isoMaximumAcceptedSampleGapMilliseconds`. The sum counts the full timestamp
spans of gaps over ten seconds, including recovery integration time; it is not
a measurement of lost audio. The original sample timestamps locate these
intervals. Diagnostics are also saved for early or rejected captures. They
follow the ordinary per-position replacement lifecycle and are not a new
permanent ISO-history/report field. No database schema migration is required.
Previously rejected or abandoned tests are not retrospectively promoted.

## Design

`ChronoAnalytics::invalidateIntegrationWindow()` clears only transient fit,
phase and PLL history, retaining BPH/configuration and cumulative statistics.
`MainWindow::SuspendIsoIntegrationForSignalLoss()` is an ISO-only collection
boundary shared by sync transitions and the watchdog. It never resets either
elapsed timer, the database capture, the ISO widget or the input stream.

`Isochronism::assessCaptureTimeline()` separates missing-interval diagnostics
from endpoint eligibility. Database finalization computes gap diagnostics
from staged accepted rows inside its existing transaction; the persisted
invalidation marker still has precedence. Existing v14.7 trace navigation and
v14.6 fast-line/no-antialiasing rendering are retained.

## Verification

Focused tests cover full-window recovery without pre-gap samples, preserved
statistics and material-BPH detection, a persisted 24-hour run with a 22-second
internal gap, exact original endpoint preservation, database reopen and gap
metadata, stale Nh protection, early-stop/invalidated-run safeguards and the
existing ISO curve aggregation behavior.

Validation completed with GCC 13.3 / Qt 6.11.2 on Linux (Release):

- Full application build passed.
- DeviationNumericalTests, IsochronismModelTests,
  IsochronismCurveAggregatorTests and IsochronismPersistenceTests all passed.
- ISO, Deviation and system-sleep source-contract checks passed.

The day-long database case uses synthetic accepted measurements with original
elapsed timestamps; it does not substitute for a physical overnight capture.
Windows/macOS builds and physical microphone recovery tests were not run here.
