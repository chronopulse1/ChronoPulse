# Isochronism Test Design and Behavior

## Purpose

The **ISO Display** measures how a watch's rate changes as its balance amplitude
falls during one continuous run. Each position is an independent experiment:
the operator fully winds the watch, selects a position, and records it for the
chosen Elapsed Target. This is intentionally separate from Radar positional
analysis and Tourbillon Polar cage-angle analysis.

## Compact user interface

The tab uses ChronoPulse's existing theme, global Run/Pause control, integration
setting, header timer, and right-side position rail. It adds no duplicate Run
button and no second position selector. The compact controls show:

- Elapsed Target (1, 6, 12, 24, or 48 hours, plus Custom);
- the fixed one-minute settling interval before 0h;
- completed-position progress;
- New Test and Manage Tests;
- the Rate-versus-Amplitude curve;
- six 0h/Nh endpoint rows and calculated values; and
- Export Image.

Entering ISO while idle temporarily presents the established six-position set:
DU, DD, CL, CD, CR, and CU. It does not change the user's normal Position Set.
The ordinary Overall Measurement Time is disabled while ISO setup is visible
because the ISO Elapsed Target owns the run duration.

## Continuous position workflow

1. Open a saved Watch Record and enter **ISO Display**.
2. Choose the Elapsed Target and select **New Test**.
3. Fully wind the watch and place it in one required position.
4. Press Run and confirm that the watch is wound and undisturbed.
5. For a physical Live run, ChronoPulse waits exactly one minute before opening
   the microphone or creating capture rows. The amber header countdown and beat
   indicator show this settling state.
6. When settling ends, acquisition and the ISO elapsed clock begin together.
   Only complete results received while the detector currently confirms sync
   are eligible. The first accepted result becomes the 0h candidate.
7. ChronoPulse records continuously until the Elapsed Target is reached. The
   final complete integration result becomes Nh, and all intermediate results
   contribute to the Rate-versus-Amplitude curve.
8. Fully wind the watch again and repeat for another position.
9. Completing all six independent runs finishes the ISO test.

Playback and Simulation skip mechanical settling, consistent with ChronoPulse's
existing timing policy. Their measurement duration is still controlled by the
ISO Elapsed Target.

The Reset action is disabled during ISO acquisition. Resetting would destroy
the fully-wound 0h anchor. A run stopped before its target, or one that fails
the accepted-sample timeline checks below, does not replace any previously
completed ISO endpoints or curve for that position. The ordinary position
history still retains the capture for diagnosis. A successful repeat of a
completed position atomically replaces that position's ISO endpoints and
curve.

## Endpoint and characteristic calculations

Each stored integration result is already an average over the selected
ChronoPulse Integration Time. No additional arbitrary endpoint window is
introduced. Promotion validates the accepted timeline transactionally:

- the first accepted result must arrive within the earlier of five minutes or
  half the Elapsed Target;
- the final accepted result must be within five seconds of the target;
- at least five accepted results are required;
- accepted results must span at least half the target.

As of v14.8, gaps between accepted results are diagnostic rather than an
automatic failure. Signal loss discards the affected integration history and
requires a fresh complete window after reacquisition, while preserving the
original acquisition clock, 0h and deadline. Actual audio-stream discontinuities
and material BPH changes still stop and invalidate the ISO run. See
`ChronoPulse_v14.8_ReleaseNotes.md` for diagnostic fields, interpretation and
persistence limits.

These rules prevent late reacquisition from being relabeled as fully-wound 0h
and prevent a stale pre-loss result from being relabeled as Nh.

```text
0h = first complete integration result after settling
Nh = final complete integration result at the elapsed target
```

For each position `p`:

```text
ISO(p) = Rate0h(p) - RateNh(p)
```

After all six positions are complete:

```text
DX Rate       = mean(Rate0h)       - mean(RateNh)
DX Beat Error = mean(BeatError0h)  - mean(BeatErrorNh)
DX Amplitude  = mean(Amplitude0h)  - mean(AmplitudeNh)
Ie            = abs(DX Rate)
Pmax          = max(Rate0h) - min(Rate0h)
```

`Im` is the signed value with the largest magnitude in the NIHS position set,
which omits physical 12H (canonical CR, crown right). `Im*` includes all six positions.

## ISO curve and data volume

Every accepted complete result is offered to a fixed ten-second acquisition
bucket. A bucket needs at least five results. Rate, Beat Error, and Amplitude
are each filtered independently around their median using a median-absolute-
deviation gate, then the retained values are averaged. There is deliberately
no absolute Rate cutoff: a watch consistently running at +50 s/day remains
valid diagnostic evidence, while one isolated +50 s/day result in a +25 s/day
bucket cannot dominate the point.

The live display and final database promotion use the same
`CurveSampleAggregator`; their numerical meanings cannot drift apart. The
ordinary position trace remains the full-fidelity source. Five-degree robust
Rate means expose the curve trend. When raw plot points exceed the display
budget, selection uses stable physical-amplitude buckets and retains actual
minimum, maximum, and median Rate representatives. An already-recorded legacy
outlier therefore remains visible rather than appearing and disappearing as
new samples change an every-Nth index.

## Architecture and persistence

- `IsochronismModel.*` owns Qt-independent validation, accepted-timeline
  policy, and calculations.
- `IsochronismCurveAggregator.*` owns the shared robust ten-second curve
  reduction used by both live presentation and database promotion.
- `IsochronismTestHistoryDialog.*` owns only history presentation and row
  selection; it does not access or mutate the database.
- `IsochronismWidget.*` owns the named display/delete commands and continuous
  test presentation, while `IsochronismPlotWidget.*` owns plotting.
- `MainWindow` latches the ISO run, applies the one-minute settling contract,
  and uses the ISO target as the measurement deadline.
- `WatchDatabase` revalidates endpoint timing and accepted-sample continuity,
  atomically derives 0h and Nh only from an accepted timeline, stores the
  robust curve, and advances position progress.

Schema 49 remains compatible. Its historical `phase` values now identify the
two derived endpoints, not two user-operated sessions. Experimental schema-49
tests left in the old Waiting or Phase-2 states remain readable and read-only;
a new continuous test can be created after abandoning one.

## Saved-test management and deletion

**Manage Tests** opens a compact history table for the active Watch Record. One
selected test can be displayed; one or more selected tests can be deleted after
an explicit permanent-delete confirmation. The table identifies the test
currently shown on the ISO Display and includes target duration, state, 0h/Nh
position counts, last update time, and application version.

Deletion is watch-scoped and transactional. Removing an `iso_tests` row uses
the schema's foreign-key cascades to remove only that test's
`iso_position_results` and `iso_curve_samples`. It does not delete the Watch
Record, ordinary position tests/samples, or unselected ISO tests. If the
displayed test is deleted, the widget clears its cached data and safely selects
the next applicable saved test (or returns to the blank New Test state).

## PDF reporting

Watch Records enables PDF export when stored ISO endpoints exist, even if the
watch has no standard-position or Tourbillon data. The report prompt provides
**Latest Test** (default), **All Tests**, and **Selected Tests** scopes. Empty
tests are omitted and selecting tests never changes the database.

Every included test contains its saved state and elapsed target, 0h/Nh progress,
the six-position endpoint table, and the Rate-versus-Amplitude graph when curve
samples are available. Complete tests include mean endpoint values, DX Rate,
DX Beat Error, DX Amplitude, Ie, Im, Im*, and Pmax. Partial or abandoned tests
remain reportable but are explicitly labeled; characteristics requiring all
twelve endpoints are not calculated.

The report chart and live tab both use `IsochronismPlotData.*` for filtering,
decimation, auto-ranging, and five-degree amplitude-bin means. This shared
preparation layer keeps the numerical graph content consistent while allowing
the PDF to use a print-friendly palette.

## Verification

- `IsochronismModelTests.cpp` verifies sign conventions and all calculated
  characteristics, plus endpoint freshness and continuity policy.
- `IsochronismCurveAggregatorTests.cpp` verifies minimum bucket population,
  independent robust metric filtering, rejection of an isolated doubled-rate
  result, and retention of consistently high absolute Rate.
- `IsochronismPersistenceTests.cpp` verifies early-stop rejection, extraction
  of both endpoints from one continuous capture, robust curve promotion,
  stale-final/late-initial/internal-gap rejection, six-position completion,
  schema version, watch-scoped multi-test deletion, preservation of ordinary
  position history, and watch-delete cascades.
- `verify_isochronism_test.py` checks source-level integration contracts,
  including the target-duration gate, settling path, and PDF integration.
- `PdfReportChartsTests.cpp` verifies the shared ISO curve preparation and
  offscreen report renderer.

## Deliberate exclusions

The initial implementation does not calculate Witschi's thermal `N` quality
factor or free-balance `Q` factor. `N` needs a thermal coefficient unavailable
from normal acquisition, while `Q` requires a free-balance decay experiment.

Event-timeline phase-step detection is also deliberately not part of v14.1.
The current evidence did not reproduce the suspected phase step across
machines, and automatic exclusion of a guessed affected integration window
could remove legitimate watch behavior. The synchronized-sample gate, robust
bucket aggregation, continuity checks, and stable display selection provide
the lower-risk protections chosen for this release.
# v14.3 invalidation addendum

Unrecoverable automatic-reset failures latch `isoInvalidationReason` in the existing
schema-49 capture metadata before shutdown. `invalidateIsoPositionCapture()`
is ISO-only, transactional, and retains the first reason. Finalization gives
this persisted reason precedence over target time and endpoint freshness.
`TryFinalizePendingPositionCapture()` retries a failed marker write before
allowing finalization. Successful ordinary diagnostic saves retain the reason
while leaving prior ISO endpoint and curve rows intact. See the v14.3 release
notes for boundary-test coverage and persistence limits.
