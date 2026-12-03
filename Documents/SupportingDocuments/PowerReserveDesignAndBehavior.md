# Power Reserve — design and behavior

Introduced in ChronoPulse **15.3**. This document describes the implemented
behavior; earlier proposals involving an audio-level or quiet-room threshold
are superseded.

## Operator workflow

1. Open or create the saved Watch Record for the watch being tested.
2. Select its physical position using the existing position buttons. Leave the
   watch in that position for the entire test.
3. Open **Power Reserve**, immediately before **ISO Display**. Select **LIVE**
   input and configure the microphone, BPH, lift angle, and integration normally.
4. Set **Expected reserve** in hours. This is a comparison marker, not a timer
   that stops acquisition. Fractional hours are accepted; 0.02 h is 72 seconds.
5. Fully wind the watch and press the existing right-rail **Run** button. The
   elapsed clock starts immediately, including audio setup and integration
   warmup. There is no separate settling interval or position sequence.
6. The test first establishes credible ticking, then continues beyond the
   expected reserve until ticking is absent for three minutes or the user stops.
7. Review the result, export the display as PNG, or select an earlier result in
   **Test History**. **New Test** returns to setup without deleting any history.

The tab is available for every movement type. Its visibility is an
application-wide **Visible Tabs** preference (`visible_tabs/power_reserve`).
The last expected-hours setting is also an application preference; each saved
test retains its own expected duration and position.

### BPH changes during observation (revised v15.6)

Auto BPH remains adaptive throughout Power Reserve. There is no BPH lock and
no change to `Timegrapher.cpp` or any other file in `TimeGrapher/`. This release
is rebuilt from the supplied v15.5 preliminary source and supersedes the
earlier, withdrawn v15.6 BPH-hold implementation.

A new nominal BPH estimate does not imply lost audio samples. When the existing
analytics preflight detects a material BPH change, the host handles it locally
for an active Power Reserve run:

1. `ContinuePowerReserveAfterBphChange` adopts the new estimate through the
   opt-in `ChronoAnalytics::setBphPreservingStatistics` API. It clears only the
   phase/integration history and old tracked period. Live cumulative Deviation
   statistics are retained; the next rate/amplitude result must warm up fully.
2. `Controller::nominalBphChanged` clears the completed-beat deduplication index,
   because the fresh fit can reuse an old index. The model seals the previous
   trend bucket and marks the crossing measurement interval as a gap. Saved
   trends, coverage and accumulated gain/loss are retained; no error is
   integrated through the gap.
3. `Model::nominalBphChanged` starts a new four-beat qualification sequence.
   Last credible beat, observation time and the three-minute confirmation
   origin remain unchanged. A BPH estimate or fewer than four new accepted
   beats cannot postpone confirmation. Repeated changes restart qualification,
   not the observation or countdown. A late returning batch cannot undo an
   already established three-minute no-beat interval.

The detector context, queued PCM, source sample counter, run ID, start time and
audio-source offset remain intact. Processing continues with the current
detector result. Existing Auto/manual selection is untouched. Display-tab
changes do not change the latched run mode.

Only Power Reserve invokes this continuation path. Normal, ISO and Tourbillon
keep the existing material-BPH reset/interruption policy and default analytics
API. Real audio discontinuities still interrupt Power Reserve. Historical
observations are not modified or reclassified, and database schema remains 50.

### Viewing Deviation during a run

The Deviation tab shows live diagnostic histograms during Power Reserve. Those
histograms are temporary and are not saved as positional measurements. Since
v15.4, its status explicitly states this instead of promising to replace the
stored watch position. Selecting another tab does not change the active run
type. Power Reserve continues saving its own chart data and run history for
review through **Power Reserve > Test History**.

## What constitutes a stop

Power Reserve uses accepted, synchronized A events from ChronoAnalytics, not
the rate/amplitude display's full-integration validity flag. A fading amplitude
reading alone therefore cannot end the test while credible beats continue.

The acquisition policy requires four consecutive accepted beats, with adjacent
intervals between 0.5 and 1.5 times the expected beat period, to establish or
re-establish ticking. The detector and analytics apply their existing trigger
and synchronization checks first. A lone click does not establish ticking or
cancel an existing no-beat countdown.

Once ticking has been established, three consecutive minutes of analyzed audio
without credible beats confirms a stopped watch. Returning credible ticking
before that boundary clears the countdown. A returning event after the entire
interval cannot retroactively erase the stop, even when several events arrive
in one detector processing batch.

**Detected reserve ends at the last credible beat.** It excludes the following
three-minute confirmation interval. The history also retains total elapsed
observation time and the confirmation/finish timestamp. No initial ticking
means there is no measured stopping time: the display continues waiting until
the operator stops or a recording failure interrupts acquisition.

There is no audio-level threshold and no attempt to classify compressors,
ultrasonic cleaners, or silence acoustically. As agreed for this implementation,
noise that masks watch beats for three minutes can produce an early detected
stopping time. The result and setup describe that limitation.

## States and interruption behavior

| Stored state | Display / meaning |
|---|---|
| 0 — WaitingForBeats | Initial credible ticking has not been established. |
| 1 — Ticking | Credible beats are being detected. |
| 2 — NoBeats | Ticking is absent; the confirmation countdown is in progress. |
| 3 — Completed | Three minutes without credible beats confirmed a stop. |
| 4 — Stopped | User stopped the run; saved as a partial observation. |
| 5 — Interrupted | Observation failed or the application closed; partial. |

Normal detector lock loss leaves a measurement gap and allows continued
listening. It does not invoke the ordinary measurement's automatic epoch reset.
The existing measurement Reset button is disabled for Power Reserve.

Known audio-device failure, ring-buffer discontinuity or detector processing
failure interrupts the run. A material BPH change alone no longer interrupts
Power Reserve; it follows the continuation policy above. Recording failures
cannot become successful stopped-watch measurements simply because time passes.

Saved reasons distinguish dropped ring samples (with count), a backwards/reset
producer sample counter, an excessive packet-delivery interval, a stalled last
packet, and startup without PCM. Existing clock/suspend, storage, exit and
user-stop handling remains in place. No BPH change suppresses those safeguards.

The existing beat/sync gates still determine credible ticking. There is no
acoustic classifier: noise that resembles qualified ticking can delay a result,
while noise that masks beats can produce the early result described above.

Capture continuity uses inexpensive shared, mutex-protected steady-clock
timestamps: audio-source start, most recent delivered packet, and the longest
packet-delivery interval. More than five seconds without delivery, a recorded
delivery interval exceeding five seconds, or startup with no delivered PCM for
ten seconds interrupts the test. This checks delivery of samples, **not their
audio level**. Silent PCM continues through the beat detector normally.

A wall-clock/steady-clock disagreement over five seconds also interrupts the
run; this covers forced suspend on platforms whose steady clock excludes sleep
and large system-clock adjustments. The existing Windows, macOS, and Linux
system-sleep inhibitor is acquired before the worker starts and released on
stop/exit. Display sleep and screen lock remain available.

Stop confirmation advances with processed PCM time. GUI callback delays and
queued-but-unprocessed audio are not counted as missing watch beats. Rate and
amplitude points use the completed beat's source timestamp, not callback time.
Both source timestamps and audio duration use the latched effective sample rate.
The application does not claim to detect every possible driver-level loss;
ordinary capture still depends on delivery of a continuous audio stream.

## Graphs and calculations

Both plots use elapsed time since Start, labeled in hours, with synchronized
horizontal navigation. **Full Run** shows the growing whole recording. Fixed
time ranges choose a viewport width; dragging, zooming, the scrollbar and
**Latest** navigate the complete recording. The expected-duration marker is
orange; confirmed stopping time is red. A future expected-duration marker
appears once it falls within the visible time range; it does not stretch the
recording's navigation extent. Partial runs have no red stopping marker.

The upper selector chooses **Rate (s/day)** or **Estimated accumulated
gain/loss (s)**. The lower graph shows **Amplitude (°)**.

The estimated accumulated error uses trapezoidal integration of complete source
rate measurements before any display reduction:

    increment_seconds = (previous_rate + current_rate) / 2
                        * elapsed_interval_ms / 86400000

Positive means time gained; negative means time lost. Initialization establishes
zero at the first complete reading. Initial warmup, invalidated integration,
and intervals between accepted readings greater than two seconds are excluded
from the integral and stored as gaps. The estimate carries the sum of measured
intervals across those gaps but does not invent their contribution. The display
explicitly reports measurement coverage and labels the result as an estimate.
Rate/Amplitude graphs show valid provisional warm-up estimates with a dashed
line when available. A gap with no usable estimate remains disconnected.
Provisional estimates are excluded from accumulated gain/loss and coverage.
If valid measurements cease before the run ends, the final missing-measurement
interval is also recorded. For a confirmed stop it ends at the last credible
beat, excluding the three-minute confirmation period.

### Long-run data volume and responsiveness

The GUI acquisition model performs constant work per accepted or provisional measurement.
Uniform ten-second time buckets retain actual first/last readings plus the
minimum/maximum readings for rate, amplitude and accumulated error. Their
timestamps and values remain unchanged. Duplicate representatives are removed.
A gap or status change seals its bucket so complete and provisional representatives stay distinct.

The stored curve is an extrema-preserving summary, not a raw per-beat archive.
At most eight representatives are retained per uninterrupted ten-second bucket;
segment boundaries can add representatives. Zooming displays these saved
representatives. It cannot restore discarded intermediate readings. Accumulated
gain/loss is integrated **before** this reduction, from all accepted readings.

One low-priority Power Reserve worker handles checkpoint writes and history
preparation using its own SQLite connections. Checkpoints are scheduled every
five seconds; the current ten-second trend bucket is sealed at its boundary or
on stop. Thus abrupt termination may lose the open bucket and the uncommitted
batch, while previous checkpoints survive. Normal stop/exit flushes the tail.

The plot worker caches a disposable multilevel envelope, appends newly committed
data, coarsens its overview to control memory, and reads finer saved data for
zoomed viewports. SQL scans are paged/cancelable and window reduction streams
with a bounded output budget. Multiple unresolved gap intervals between two
retained points become one line break. Rendering cost does not grow with every
stored point or every gap. Automatic live refresh runs every two seconds while
visible and acquiring; navigation and control changes also request frames.
Hidden plots are canceled and do not refresh.

Resizing cancels the obsolete worker request and restarts one single-shot
150 ms timer. A burst of resize events therefore requests one new frame after
the final size settles. Other refresh requests share that pending resize
refresh instead of starting extra history queries. Hiding the tab or shutting
down cancels the timer; showing it requests the current view after layout.

Timing policies use named constants in the component that owns them. Equal
numeric values retain separate names when they control different behavior.
For example, changing checkpoint frequency does not change audio-loss policy.

| Owner | Timing policy | Value |
|---|---|---|
| Model | No-beat status delay | At least 2 s and four expected beat periods |
| Model | Stopped-watch confirmation | 180 s |
| Model | Maximum interval included in rate integration | 2 s |
| Model | Trend bucket width | 10 s |
| Controller | Clock discontinuity tolerance | 5 s |
| Controller | Audio packet timeout | 5 s |
| Controller | Startup without PCM timeout | 10 s |
| Controller | Checkpoint interval | 5 s |
| Controller | Status notification interval | 250 ms |
| I/O worker | SQLite busy timeout | 1 s |
| Widget | Automatic live plot refresh | 2 s |
| Widget | Resize refresh delay | 150 ms |

The cleanup preserves the existing durations and comparison boundaries.

As in Dial/Total Trace, QCustomPlot fast polylines are enabled, graph antialiasing
is disabled, pen width is retained, and QCustomPlot's additional adaptive
sampling is disabled. No QCustomPlot source modification is required.

## Storage and recovery

Schema 50 introduced Power Reserve history. Schema **51** adds a provisional
status to retained trend points, a separate display-gap table and provisional
positional trace storage. Migration from schema 50 is transactional; schema
44–49 migration chains remain supported. Existing accepted measurements retain
their status. Builds requiring schema 50 cannot open schema-51 databases.

| Table | Contents |
|---|---|
| `power_reserve_runs` | Watch/position, expected duration, state, start/update/end UTC, elapsed observation, last credible beat, processed-audio extent, covered measurement time, estimated error, gap totals, reason and acquisition metadata JSON. |
| `power_reserve_points` | Run, elapsed milliseconds, rate, amplitude, accumulated error and provisional display status for each retained representative. |
| `power_reserve_gaps` | Run and the source-time start/end of each missing accepted-measurement interval, including startup warmup. |
| `power_reserve_display_gaps` | Intervals without a usable trace estimate; separate from accepted coverage gaps. |

Run metadata format 1 records application version, input mode/device, nominal
and effective sample rates, calibration identity/correction state, integration,
BPH setup, lift angle, filtering, confirmation interval and trend bucket size.
All point times and durations are 64-bit milliseconds.

Checkpoint metadata, points and gaps commit in one transaction. Retrying the
same checkpoint is idempotent. A failed write stops acquisition and retains a
bounded pending batch for **Retry Save**; new runs and database-changing UI
actions remain locked until it is resolved. Exit makes one final idempotent
save attempt and records an error in the normal application log if it fails.

On database open, unfinished active rows become **Interrupted** with the last
checkpoint's timestamp and an explicit recovery reason. They remain viewable;
the application never resumes them as continuous observations. A normal user
stop, interruption, or completion remains in Test History. Deleting one test
cascades only to that test's points/gaps. Deleting its Watch Record cascades to
the associated Power Reserve history.

History rows are metadata-only until a test is viewed. Existing full SQLite
database export/import includes these tables. Power Reserve has **Export
Image**. The v15.4 report update also adds Power Reserve to **Watch Records >
Export PDF Report**, including watches with no ordinary position or ISO data.
Dedicated Power Reserve spreadsheet export is not implemented.

### PDF report

The detail dialog offers **Latest Test** (default), **All Tests**, and
**Selected Tests**. Latest means the newest saved observation, including a
partial/interrupted test. All and selected tests appear oldest first. Selecting
tests never changes history; a missing explicit test ID causes an error.

Each test includes its position, start/update/finish timestamps, saved state and
reason, expected reserve, confirmed detected reserve, detected-minus-expected
difference, elapsed observation, last credible beat, processed audio, covered
measurement time and percentage, estimated accumulated gain/loss, gap totals,
and recorded acquisition settings. Durations include hours:minutes:seconds and
decimal hours. A partial/no-signal test never receives a detected reserve or a
confirmed-stop marker. A Completed state must also have the full stored
three-minute confirmation extent before the report certifies a stopping time.

The three print plots show Rate, Amplitude, and Estimated accumulated gain/loss
against the same elapsed-hours axis. `WatchDatabase::powerReserveReportPoints`
streams saved representatives through the shared extrema-preserving reducer,
then streams stored gaps to insert NaN line breaks. The default budget is 2,500
real extrema points plus status boundaries and at most one separator between adjacent retained points; no raw
multi-day history or unbounded gap list is loaded for a chart. Saved accumulated
error and coverage are not recalculated from reduced data. The expected marker
does not extend the recorded axis; a red stop marker is shown only if confirmed.

For confirmed stops, coverage uses Start-to-last-credible-beat duration and
excludes the confirmation interval. Partial observations use elapsed observation
time. The result is an estimate over measured intervals, not a reconstruction of
missing time or proof that acoustic noise did not mask watch beats.

The cover and warnings include Power Reserve independently of the other data
families. A Power Reserve-only cover shows the latest included detected reserve,
expected reserve, and included test count. The PDF action refreshes after the
final checkpoint commits and after history deletion. No schema migration or
measurement/detection policy changes are required by this report addition.

In v15.5, `MainWindow::UpdatePowerReserveRecordAccess` receives both controller
changes and host start/stop transitions. `PowerReserve::RecordAccessState` keeps
a history refresh pending while a Power Reserve run, unsaved data or a save error
exists. It releases that refresh once the run and host are inactive and saving
has succeeded. The host may stop before or after the final save acknowledgement;
both orders refresh stored history before enabling PDF export. Save errors and
retries retain the lock. Repeated notifications refresh once, and a new
observation rearms the refresh. Host activity without a Power Reserve run does
not schedule an extra history reload.

`WatchRecordsPdfPowerReserve` assembles the summary, acquisition-settings and
trend-page HTML through separate helpers. The chart renderer separates limits,
axes, gap-preserving curves, markers and the legend. Watch Records uses a compact
options helper followed by one selection helper per history family. These
refactorings preserve the report's saved values, fields, units and chart geometry.

## Module responsibilities and validation

| Component | Responsibility |
|---|---|
| `PowerReserveModel` | Qt-free beat qualification, source-time stop rule, integration, gaps and bounded bucket reduction. |
| `PowerReserveController` | One run's clock/health policy, unsaved batches, checkpoint sequencing and finalization. |
| `PowerReserveRecordAccessState` | Qt-free access/refresh policy shared by save notifications and host transitions. |
| `PowerReserveStorage` | Schema statements, history operations and atomic checkpoint SQL. |
| `PowerReserveIo` | Worker-owned SQL connections, cancellation, bounded historical frames and shutdown barrier. |
| `PowerReserveWidget` | Compact controls, status, synchronized charts, history selection/deletion and PNG export. |
| `MainWindow` | Run-type latch, common controls, accepted A events, complete/provisional trace feed, audio health, sleep protection and stop/error integration. |

`PowerReserveTests` covers initial no-signal behavior, isolated clicks, timely
and late reacquisition, the exact three-minute boundary, ticking without
amplitude, cumulative-error sign/units/coverage, extrema retention, an 80-hour
history, zoom and gap preservation, worker cancellation, idempotent writes,
save retry, shutdown, crash recovery, schema 49→50 migration, history deletion,
and the actual Qt widget/history workflow. Resize coverage verifies that a
burst produces one refresh, hiding cancels pending work, and shutdown prevents
late resize events from restarting it. Existing ISO, Dial/Total Trace,
Deviation, database, PDF and sleep-inhibitor tests provide regression coverage.

Native live microphone, forced-sleep, device-disconnect and multi-day watch
checks remain part of platform acceptance on Windows, macOS and Linux/Pi.

`PowerReserveRecordAccessTests` deterministically covers both save/shutdown
orders, repeated callbacks, intermediate checkpoints, two observations, failed
saves/retries and ordinary host activity. `PowerReserveReportPolicyTests` covers
confirmation, coverage and bounded report gap handling; `PowerReserveReportTests`
covers the real SQLite loader, selection, HTML, charts and generated PDFs. See
`Tests/README.md` and `ChronoPulse_v15.5_ReleaseNotes.md` for the checks executed
for this update and the remaining native Qt validation.

For the shared admission, smoothing, plotting and migration rules, see
[ProvisionalTraceDesignAndBehavior.md](ProvisionalTraceDesignAndBehavior.md).
