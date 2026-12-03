# Tourbillon Polar Design and Behavior — ChronoPulse v13.0

## Purpose

ChronoPulse v13.0 adds a dedicated **Polar Display** measurement for tourbillon
movements. It is intentionally separate from the existing Radar Display:

- **Radar Display** compares stored measurements made with the complete watch in
  different physical positions.
- **Tourbillon Polar** keeps the watch in one vertical position and associates
  rate, beat error, and amplitude with the angular phase of the rotating
  tourbillon cage.

The implementation follows the measurement contract described by the Witschi
Chronoscope X1 (G3) Polar display: CW/CCW cage rotation, 24/30/60/120/180/240 s
rotation periods, vertical cardinal start positions, complete cage rotations,
and P000/P090/P180/P270/Xv/Xp results. ChronoPulse presents number of rotations
rather than an arbitrary measuring-time field so invalid non-integral rotation
counts cannot be configured. Five rotations are the default. The source
one-hour maximum is enforced by a shared policy, so the maximum rotation count
depends on cage period: 150/120/60/30/20/15 rotations for
24/30/60/120/180/240-second cages respectively.

## User-facing run contract

`Movement Type` is per-Watch-Record movement metadata and a capability, not a run mode:

- **Standard**: Tourbillon Polar cannot be started.
- **Tourbillon**: normal ChronoPulse measurements remain available and Polar may
  be selected.

`MovementType` is represented by a typed enum rather than raw numeric values.
The active run type is selected only when the user presses the main **Run**
button:

- Run pressed from any ordinary tab -> `MeasurementRunType::Normal`.
- Run pressed while **Polar Display** is current ->
  `MeasurementRunType::TourbillonPolar`.

`MainWindow::PrepareMeasurementRun()` latches that choice. Changing tabs after
Run is display-only and never changes the active run type. Consequently a user
may inspect Event Scope, Signal Scopes, Beat Scope, or other displays while a
Polar acquisition continues in the background. Visiting Polar during a normal
run does not convert the normal run.

## Allowed positions

Polar acquisition supports only the four vertical cardinal positions:

- CU (3H)
- CR (12H)
- CD (9H)
- CL (6H)

DU, DD, and intermediate vertical positions are not Polar start positions. They
remain available for ordinary measurements of a tourbillon watch.

The Polar Start Position combo and ChronoPulse's common right-side position rail
are two views of the same physical orientation while Polar is being configured.
Entering Polar while idle therefore replaces any stale DU, DD, or intermediate
selection with the configured CU/CR/CD/CL start position. Changing the Polar
combo updates the rail, and clicking a cardinal rail button updates the combo.
The four cardinal buttons are shown even when the currently selected normal
Position Set would ordinarily hide one of them. A second click cannot clear the
selected Polar position; Polar setup behaves as a required radio selection.

Run performs a final fail-closed synchronization check and will not start a
Polar acquisition unless the common watch-position state exactly matches the
configured Polar start position. Visiting Polar during an already-running
normal measurement never changes that latched normal position or run type.

## P000 synchronization and stabilization

The operator stabilizes the watch **before** pressing Run, visually aligns the
chosen cage reference with P000, and then starts the Polar run. The ordinary
post-Run ChronoPulse stabilization delay is bypassed for Polar because allowing
the cage to rotate after P000 alignment but before acquisition would invalidate
the phase reference.

The first accepted A event with a valid BPH establishes the model's mechanical
P000 beat ordinal. This removes dependence on UI paint timing and uses the same
gap-aware beat indexing already maintained by `ChronoAnalytics`.

## Mechanical phase calculation

The model is in `TourbillonPolar/TourbillonPolarModel.*` and deliberately has no
Qt, audio-device, database, or widget dependency.

For reference BPH `B` and cage rotation period `T` seconds:

```
beatsPerRevolution = B * T / 3600
beatOffset          = completedBeatIndex - referenceBeatIndex
phaseDegrees        = beatOffset * 360 / beatsPerRevolution
```

Counterclockwise rotation reverses the angular sign before normalization into
`[0, 360)`.

The accepted/completed beat ordinal supplied by `ChronoAnalytics` is gap-aware.
A missing detector event therefore does not permanently shift Polar phase in
the way a naive `angle += degreesPerBeat` counter would.

The computer's wall clock is **not** the completion authority. A watch that is
running fast or slow is mechanically geared to its own escapement, so Polar
completion occurs after the configured number of mechanical cage rotations.
The nominal rotation time remains useful for UI/metadata only.

### Terminal P000 policy

The first completed reading at or beyond the configured terminal P000 marks the
run complete but is **not added as another measurement**. This avoids an
N-revolution run containing N+1 P000 values while other angular locations have
only N contributions. The terminal event remains the mechanical completion
marker, while the retained history and angular averages contain one P000
contribution per requested revolution.

## Angular accumulation and history

The model uses 5-degree bins (72 bins/revolution). Each complete ChronoPulse
measurement contributes its available:

- rate (s/day)
- beat error (ms)
- amplitude (degrees)

to the bin associated with the cage phase at that completed beat. Multiple cage
revolutions naturally average into the same angular bins.

In parallel, every accepted measurement is retained as a chronological
`HistoryPoint` containing its completed beat index, mechanically derived cage
angle, revolution number, and the unaveraged chronometric values. The history is
presentation data only; it does not alter the averaged results.

The summary exposes:

- P000, P090, P180, P270 — cardinal angular-bin averages
- Xv — mean of the four valid cardinal averages
- Xp — mean of all accepted measurements in the run

## Polar plot modes

The **Plot Mode** control can be changed at any time, including while a Polar run
is active. It changes only rendering and does not restart or reconfigure the
measurement.

### Averaged

This is the original v13.0 behavior. The polar curve is drawn from the average
value in each populated 5-degree angular bin. It is useful for revealing the
repeatable cage-angle pattern after multiple revolutions suppress random
measurement noise.

The single-line footer reports the metric/mode label, minimum and maximum
populated bin averages, and the true `Xp` all-sample average. `Xp` is
intentionally not calculated as an unweighted mean of bin averages, because
unequal bin populations would make those two quantities different.

### Current + History

This mode draws the **chronological unaveraged measurements** around the polar
plot. Each new accepted reading extends the line, while prior readings and prior
cage revolutions remain visible as a trail. The latest valid value for the
selected metric is highlighted with a point.

This view is intended to provide the trail-style behavior visible in traditional
tourbillon Polar displays while preserving ChronoPulse's separate averaged mode.
The summary table remains based on averaged P000/P090/P180/P270/Xv/Xp results in
both plot modes.

The same single-line footer reports minimum, current, Xp, and maximum values
for the selected metric. The current cage-phase radial indicator remains
independent of the metric's radial value.

The selected Plot Mode is persisted independently of the acquisition
configuration and is restored on the next application launch.

## Fail-closed phase protection

A Polar result is meaningful only while its P000-to-beat-ordinal relationship
remains intact. The implementation therefore fails closed instead of silently
re-anchoring when the analytics epoch would change.

- A material detected-BPH change (>2%) latches phase loss in the model.
- Automatic epoch restart requests (extended signal loss, audio discontinuity,
  material BPH change) are rejected for an active Polar run; existing
  fail-closed worker logic then stops the run.
- The live Reset control is disabled during a Polar run because resetting
  ChronoAnalytics would destroy the P000 reference.

This policy prefers an explicit interrupted run over a plausible-looking but
physically misregistered plot.

## UI architecture

`TourbillonPolarWidget` owns Polar-specific controls and presentation:

- rotation sense
- rotation time
- start position
- rotation count
- metric selector
- plot-mode selector, vertically below Metric
- summary table
- PNG export
- stored Run History management (view/delete)

The acquisition controls are locked during an active run. Metric and Plot Mode
remain enabled because they are presentation-only.

**Export Image** is placed in a dedicated bottom action row and anchored at the
bottom-right of the tab. This keeps its location stable through resize and
separates actions from display selectors.

### Stored Run History

The bottom action row also exposes **Run History** when the active watch has
stored Tourbillon data. The history dialog lists date/time, start position,
rotation sense/period, requested rotations, BPH, completion status, and sample
count. Row selection is extended so several runs can be selected at once.

- **View Selected** requires exactly one row and loads that run into the normal
  Polar renderer. Rate/Beat Error/Amplitude and Averaged/Current + History
  remain available, but acquisition configuration is read-only while the
  historical snapshot is visible. The status strip is explicitly labelled
  Historical so stored data cannot be mistaken for a live cage phase.
- **Delete Selected** accepts one or many runs and requires destructive
  confirmation. `WatchDatabase::deleteTourbillonRuns()` deletes only matching
  run IDs belonging to the active watch. The existing foreign-key cascade
  removes their `tourbillon_samples`; the watch, standard-position data,
  Movement Type, and unselected Polar runs are untouched.
- **Return to Live Setup** leaves historical viewing and restores the Polar
  configuration that was active before history was opened. The main Run action
  is intentionally blocked while a historical snapshot is displayed, so a
  stored run's read-only configuration can never become a new live run by
  accident.

The Qt-independent model supports an explicit `loadHistorical()` path. A
historical model retains the original configuration, P000 reference, history,
and completion state but is deliberately **not armed**, so accidental live
`ingest()` calls are ignored. This keeps read-only database viewing separated
from acquisition without duplicating the analyzer or renderer.

`TourbillonPolarPlotWidget` is a lightweight QPainter renderer and receives a
non-owning pointer to the Qt-independent model. It contains no acquisition
state. The renderer provides a Witschi-style radial metric scale with five
labelled rings plus 30-degree angular markings. A dedicated single-line footer
is kept below P180 so labels and values cannot overlap the P180 cardinal label.
The renderer reads shared `ChronoPulseTheme` colors on every paint;
`ApplyThemeVisuals()` also explicitly repaints/repolishes the Polar subtree so
runtime Dark/Light changes are immediate.

`MainWindow` is the integration boundary. It decides/latches run type, feeds
completed `chrono::Result` values and beat indexes into the widget/model, and
coordinates worker completion. Tourbillon-specific phase mathematics is not
mixed into `ChronoAnalytics`.

## Code-quality cleanup in the v13.0 Polar subsystem

The follow-up v13.0 cleanup intentionally reduced unnecessary API surface and
removed duplicated constants:

- supported cage rotation periods, CW/CCW storage values, and the one-hour
  rotation-count limit are centralized in `TourbillonPolarConfigPolicy.h`; the
  model, UI, database boundary, settings restore path, and tests consume the
  same policy;
- the valid Polar physical positions are defined once in
  `TourbillonPolarPositions.h` and shared by MainWindow and the Polar widget,
  preventing CU/CR/CD/CL population, filtering, synchronization, and run
  validation from drifting apart;
- `MovementType` is a typed enum rather than magic integer 0/1 comparisons;
- unused `TourbillonPolarWidget` public wrappers were removed; the
  `startPositionChanged` signal is intentionally retained because it is the
  user-driven half of bidirectional synchronization between the Polar Start
  Position control and the common ChronoPulse position rail;
- public Widget/Plot interfaces now document lifecycle and ownership intent;
- the duplicate `updateUi()` call in measurement ingestion was removed;
- chronological history is owned by the Qt-independent model; averaged bins and
  P000/P090/P180/P270/Xv/Xp are rebuilt through the shared
  `Model::analyzeHistory()` path so live and persisted-report calculations cannot
  drift;
- terminal-P000 behavior is explicit and unit tested.

## Normal Watch Record isolation

A Polar acquisition does **not** use the ordinary per-position SQLite capture
path. `ValidateWatchRecordForSelectedPosition()` and
`BeginPositionCaptureIfNeeded()` explicitly bypass normal position storage for
`TourbillonPolar` runs. This prevents cage-angle samples from overwriting or
polluting DU/DD/CU/CR/CD/CL position records.

Starting any new measurement, Normal or Polar, clears the retained live Polar
display/result so a new run never begins with stale on-screen data. Completed or
partial Polar acquisition is also persisted independently in Watch Records
using the dedicated `tourbillon_runs` and `tourbillon_samples` tables introduced in
schema 47 and extended with timebase provenance in schema 48.
Normal position rows are never reused for cage-angle data.

Movement Type is watch metadata, not a destructive data conversion. The
per-watch `movement_type` field records the current capability selection, while
standard-position rows and Tourbillon run history remain independent. Therefore
Tourbillon -> Standard -> Tourbillon transitions preserve all historical data;
new Polar runs append to the watch's existing Polar history. Only deleting the
watch record intentionally cascades to its Polar rows.

## PDF and shared analysis/rendering

`TourbillonPolar::Model::analyzeHistory()` is the single calculation path for
angular-bin averages and P000/P090/P180/P270/Xv/Xp. Persisted database samples
are converted back to the same `HistoryPoint` representation before reporting;
there is no separate report-only cardinal-angle algorithm.

`TourbillonPolarPlotRenderer` is a stateless Qt painter shared by the live
`TourbillonPolarPlotWidget` and Watch Records PDF generation. The live widget
supplies the active ChronoPulse theme palette; the PDF supplies a print-friendly
palette. This keeps graph geometry, radial scaling, footer values, and averaged
trace behavior aligned across both outputs.

The PDF report is data-set aware. Standard-position sections are rendered only
when standard-position measurements exist. Tourbillon-only watches receive a
Polar-specific cover summary and Tourbillon sections without empty normal
position tables. Watches containing both histories include both sections, even
if the current Movement Type has since been changed to Standard.

## Testability

`TourbillonPolarModel` is Qt-independent specifically so its numerical behavior
can be compiled and tested without GUI/audio hardware. The v13.0 unit test now
covers:

- supported and invalid configuration contracts, including the period-dependent
  one-hour maximum rotation count
- beats-per-revolution and quarter-turn mapping
- CW and CCW angular behavior
- terminal-P000 completion without duplicate accumulation
- cardinal, Xv, and Xp averages
- multi-revolution P000 averaging
- chronological history angle/revolution metadata
- duplicate completed-beat rejection
- skipped-beat phase progression
- tolerated small BPH jitter
- fail-closed behavior on material BPH change

See `Tests/TourbillonPolarModelTests.cpp`.

## Compact layout and theme contract

The Polar tab intentionally gives the graph first priority. Configuration uses
only two rows, the Display controls use a compact two-row form, and Run Status
is a bounded-height strip below those controls. The summary table has a bounded
width while `TourbillonPolarPlotWidget` expands to consume remaining space.
This prevents informational controls from progressively shrinking the graph at
ChronoPulse's minimum supported window size.

The result table uses the existing `WatchAnalysisTable` QSS object contract
rather than a platform-default `QTableWidget` palette. This keeps table cells,
headers, grid lines, and text readable under both Dark and Light/Bright themes
and also makes live theme changes consistent with the rest of Watch Analysis.

The renderer owns a dedicated footer rectangle below P180. The circular plot
geometry reserves enough bottom clearance for the P180 label, after which one
single-line footer presents the selected metric/mode followed by Min, optional
Current, Xp, and Max. The footer is drawn even with no acquired samples so its
location never appears/disappears as run state changes.

## Movement Type ownership and Polar-tab lifecycle

`Movement Type` is persisted metadata of each Watch Record and is edited on the
**Watch Records** tab beside **Delete Record**. It is no longer a global Watch
Settings preference. New records default to `Standard`; an unsaved change in the
form does not alter application capabilities. The new value takes effect only
after **Save Changes** succeeds and the record is reloaded. This keeps the UI,
database, report metadata, and run eligibility on one committed source of truth.

The Polar widget has stable lifetime/ownership in `MainWindow`, but its tab is
visible only when the active **saved** Watch Record has `Movement Type =
Tourbillon`. A Standard record, no active record, or a new unsaved record hides
the Polar tab. Hiding the tab never deletes or recreates the widget and never
deletes historical Polar measurements. Changing a Tourbillon record to Standard
therefore hides Polar after the save; changing that same record back to
Tourbillon reveals Polar with its existing Run History intact.

When a Tourbillon record with stored Polar runs is changed to Standard, the Watch
Records editor explicitly warns that the Polar tab will be hidden while the
stored runs will be preserved. Movement Type is locked with the rest of the Watch
Records form during an active measurement.

The main Run path also validates the invariant defensively: Polar acquisition
requires an open, saved Tourbillon Watch Record even if a future non-UI path were
to invoke the run request directly.

## Run-history lifecycle and report selection

Tourbillon runs remain append-only during acquisition. History management is a
separate explicit user action; no Movement Type transition removes measurements.
This preserves the Standard -> Tourbillon -> Standard -> Tourbillon behavior
while allowing erroneous or obsolete individual Polar tests to be cleaned up.

PDF export now offers **Latest Run** (default), **All Runs**, or **Selected
Runs**. Selected Runs reuses the same history table in non-destructive selection
mode. Run History and report selection first query metadata-only
`WatchTourbillonRunSummary` rows, including sample counts, and load sample data
only for the run IDs actually viewed or reported. This keeps database and memory
work proportional to the user's selection instead of the watch's lifetime Polar
history. The database itself is never modified by report selection.

`WatchDatabase::saveTourbillonRun()` validates the persistence boundary before
starting a transaction: watch ownership, vertical-cardinal start position,
CW/CCW direction, supported cage period, period-dependent one-hour rotation
count, bin geometry, P000 reference, chronological beat indexes, angular range,
revolution number, and finite chronometric measurements are all checked. This
keeps invalid persisted data out even if a future caller bypasses UI validation.


## Timebase correction and persistence (schema 48)

Polar measurement values are produced by the normal ChronoPulse analytics path,
which is configured with `EffectiveSampleRate()`. Consequently rate, beat error,
and A-to-C amplitude timing use the corrected sound-card/WAV timebase whenever a
valid calibration is active. Cage angle is intentionally different: it is
derived from the mechanical completed-beat index and configured cage period, not
from wall time. This prevents watch rate error from being misinterpreted as cage
phase error.

At P000 run start `MainWindow` snapshots a `WatchTourbillonTimebaseContext`. Live
mode captures the selected sound-card calibration; Playback captures only the
recording-specific calibration sidecar. The snapshot stores nominal and exact
effective sample rates, whether correction was applied, calibration ID, clock
error, uncertainty, method, and calibration date. The snapshot is persisted with
the run so changing the active calibration later cannot reinterpret history.

Schema 48 adds those fields plus an explicit provenance-available flag to
`tourbillon_runs`. Schema-47 rows migrate by preserving the legacy integer
`sample_rate_hz` as the nominal rate while leaving the exact effective rate at
zero and marking calibration/timebase provenance unavailable. This avoids
claiming that no correction was used when the older schema simply did not
record enough information to know. The legacy integer column remains populated
with the rounded effective rate for new runs for backward compatibility, but
the schema-48 fields are authoritative.
