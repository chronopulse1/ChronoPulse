# ChronoPulse v13.0 Release Notes

## Deviation run-position synchronization

- For every **normal positional run**, the Deviation Position selector is
  synchronized to the right-side position latched for that run when Run is
  accepted. The selector is then locked until the run stops, so the visible
  position always identifies the live/stored position bucket being measured.
- Run startup refreshes the live Deviation presentation immediately, including
  during a Live stabilization countdown, so a previously inspected stored
  position is never left visually associated with the new run.
- Tourbillon Polar remains isolated from normal positional Deviation storage.
  Its cage-reference position does not retarget the Deviation selector; during
  a Polar run live Deviation is available only as a diagnostic view and is
  explicitly labelled as not stored under CU/CR/CD/CL.
- The synchronization is centralized in
  `MainWindow::SynchronizeDeviationForRunStart()` and covered by the Deviation
  position-set source verifier.

## Tourbillon Polar measurement

ChronoPulse v13.0 introduces a dedicated **Polar Display** for tourbillon
movements. The feature is based on cage angle rather than ordinary multi-position
watch testing.

### New behavior

- Adds per-record `Movement Type: Standard / Tourbillon` on the **Watch Records** tab, immediately to the right of **Delete Record**.
- The **Polar Display** tab is shown only while an active saved Watch Record has `Movement Type = Tourbillon`; Standard/no-record/new-unsaved states hide it without destroying stored Polar history.
- A Polar run is selected by pressing the main Run button while Polar Display is
  active; the run type is then latched until the run stops.
- Changing tabs does not alter run type. Polar acquisition continues in the
  background while other diagnostic tabs are viewed.
- Supports CW/CCW cage rotation and 24, 30, 60, 120, 180, and 240 second cage
  periods.
- Supports CU/CR/CD/CL vertical cardinal start positions. DU/DD and intermediate
  positions are not used by Polar acquisition but remain available for normal
  measurements.
- Uses escapement beat progression as the primary cage-phase reference instead
  of wall-clock time.
- Defaults to five cage rotations and automatically completes after the
  configured mechanical rotation count.
- Accumulates 5-degree angular bins for rate, beat error, and amplitude.
- Retains chronological unaveraged samples for trail/history presentation.
- Reports P000, P090, P180, P270, Xv, and Xp.
- Allows live selection of Rate, Amplitude, or Beat Error on the Polar plot.
- Exports the Polar display as PNG.

### Dual Polar plot modes

The Polar tab now has two live-selectable presentation modes. Switching between
them does not restart or modify the acquisition:

- **Averaged** — plots the average value in each 5-degree angular bin, preserving
  the original v13.0 averaged behavior.
- **Current + History** — plots each unaveraged chronological value at its cage
  angle and retains earlier values/revolutions as a visible trail. The latest
  value is highlighted.

The Plot Mode preference is persisted. The summary table continues to show the
averaged P000/P090/P180/P270/Xv/Xp results in either display mode.

The plot footer now reports the true all-sample `Xp` rather than an unweighted
mean of populated bin averages. In Current + History mode it also reports the
current value.

### Polar tab layout fixes

- **Export Image** is now anchored at the bottom-right of the Polar tab.
- The plot reserves a separate footer below P180 so the metric/statistics text
  no longer overlaps the P180 label.

### Safety and data-integrity behavior

- Polar runs bypass normal per-position Watch Record capture so angular samples
  cannot contaminate ordinary position records.
- Reset is disabled during Polar acquisition because it would invalidate P000
  phase registration.
- Material BPH changes and analytics epoch discontinuities fail closed rather
  than silently re-anchoring the cage phase.
- The Watch Records form (including Movement Type) and Polar acquisition configuration are locked while a run is active; metric and plot-mode selectors remain available for inspection.
- The terminal P000 that completes the requested rotation count is used as a
  completion marker but is not accumulated as an extra P000 measurement.

### Architecture and cleanup

The numerical phase/acquisition engine remains the Qt-independent
`TourbillonPolar::Model`. It retains one chronological `HistoryPoint` stream as
the canonical run data. `Model::analyzeHistory()` derives averaged angular bins
and P000/P090/P180/P270/Xv/Xp results from that history, and both the live UI
and PDF report use that same analyzer. Plot painting is shared by
`TourbillonPolarPlotRenderer`, so the live Polar tab and the PDF Polar graph use
the same scale, cardinal geometry, and averaged-trace behavior. MainWindow
supplies existing ChronoAnalytics results and the gap-aware beat ordinal.

The v13.0 cleanup also:

- centralizes supported cage rotation periods in the model;
- replaces Movement Type magic values with a typed enum;
- removes unused Polar widget public methods/signals;
- documents Widget and Plot interfaces and lifecycle intent;
- removes a duplicate Polar `updateUi()` call;
- explicitly defines and tests terminal-P000 completion behavior.

Detailed design documentation is in
`Documents/SupportingDocuments/TourbillonPolarDesignAndBehavior.md`.

### Database persistence and movement-type history

Movement Type is edited as part of the Watch Record itself. Unsaved changes do not alter Polar eligibility; only a successful record save changes the visible tab set. New records default to Standard. When changing a Tourbillon record that already has Polar history to Standard, ChronoPulse confirms that the tab will be hidden but the historical runs will remain stored.

Spreadsheet exports identify Movement Type in both the active-watch information sheet and the all-watch-records summary, matching the PDF/database record metadata.

Watch database schema **47** adds dedicated `tourbillon_runs` and
`tourbillon_samples` tables plus a per-watch `movement_type` field. Polar runs
are stored separately from ordinary DU/DD/CU/CR/CD/CL position tests, so changing
a watch from Tourbillon to Standard does not delete or reinterpret its previous
Polar history. Changing it back to Tourbillon later simply re-enables the Polar
capability; new Polar runs append to the existing run history rather than
overwriting it. Deleting the watch record intentionally cascades to its stored
Polar runs and samples.

`MovementType` is now a shared typed contract (`MovementType.h`) used by the UI
and database layer. SQLite still stores the stable numeric representation
`0 = Standard`, `1 = Tourbillon`, but application code does not use scattered
magic-number comparisons.

### Tourbillon run history management

- Added **Run History** to the Polar Display for an active watch with stored
  Tourbillon measurements.
- The history table supports extended row selection, Select All/Clear Selection,
  one-run historical viewing, and multi-run deletion with confirmation.
- Historical viewing reuses the same Polar model/analyzer/renderer and is
  explicitly read-only; the model is not armed for live ingestion.
- Deleting selected runs removes only those `tourbillon_runs` rows and relies on
  the existing foreign-key cascade for their samples. Standard-position data,
  Movement Type, the watch record, and unselected Polar runs are preserved.
- Added **Return to Live Setup** to restore the acquisition configuration that
  was active before a historical run was opened.

### Tourbillon PDF reporting

Stored Tourbillon Polar runs are available to the Watch Records PDF report.
Export now offers **Latest Run** (default), **All Runs**, or **Selected Runs** so
long-lived watch records do not automatically produce oversized reports. Each
included run contains configuration/context, P000/P090/P180/P270/Xv/Xp values,
and an averaged Polar Rate graph rendered with the same shared analyzer and
renderer used by the live Polar display.

A watch that contains only Tourbillon data receives a Tourbillon-specific cover
summary and does not render empty standard-position settings/statistics/graph
sections. A watch that contains both standard-position and historical Polar data
renders both data sets. The report also shows the watch's **current** Movement
Type so a watch that was changed back to Standard can still present its retained
historical Tourbillon runs without ambiguity.

### Verification

A Qt-independent numerical unit test is provided in
`Tests/TourbillonPolarModelTests.cpp`. The release also includes
`Tools/verify_tourbillon_polar_v13.py` for source/UI contract checks.

### Polar scale, start-reset, control layout, and theme follow-up

- Added a Witschi-style radial value scale to the Polar plot. Five concentric
  rings are labelled in the units of the selected metric, with the middle ring
  referenced to the true all-sample Xp value. Angular 30-degree labels are also
  shown around the cage while P000/P090/P180/P270 remain the primary cardinal
  labels.
- Starting **any** new ChronoPulse measurement now clears retained Tourbillon
  Polar plot/results before acquisition begins. Polar configuration and display
  preferences are preserved.
- Plot Mode and its selector are now positioned directly below Metric and its
  selector.
- The former two-line text below P180 is now a single compact footer line that
  contains the metric/mode label followed by min/current/Xp/max values as
  applicable.
- Tourbillon Polar custom painting now consumes the shared ChronoPulse theme
  palette directly and is explicitly repainted/repolished by
  `ApplyThemeVisuals()`, so Dark and Light/Bright changes take effect
  immediately.

### Polar layout and dark-theme readability refinement

- The P000/P090/P180/P270/Xv/Xp summary table now uses the shared
  `WatchAnalysisTable` theme contract. Dark mode therefore uses the same dark
  cell/header backgrounds and light text as the existing Watch Analysis tables;
  Light/Bright mode switches back to the corresponding light palette.
- The Tourbillon Configuration controls were condensed from a four-row form to
  a two-row grid, and Metric/Plot Mode remain together in a compact Display
  group with Plot Mode directly below Metric.
- Run Status is now a shallow full-width status strip instead of sharing the
  configuration row height. Its messages were shortened so status reporting no
  longer consumes plot space.
- The results table is width-bounded and the Polar plot is the expanding member
  of the main content row, giving the graph priority as the window resizes.
- The Polar renderer reserves a dedicated footer strip. P180 is kept above that
  strip, and the single-line Metric/Mode/Min/Current/Xp/Max footer is always
  visible, including before the first sample and immediately after a new run
  clears old Polar data.

### Polar position synchronization fix

- The Polar Start Position selector and the common ChronoPulse position rail are
  now synchronized bidirectionally while Polar is configured and idle.
- Entering Polar with DU, DD, or an intermediate position previously selected
  automatically selects the configured CU/CR/CD/CL Polar start position instead
  of carrying the stale normal-test position into the run.
- Polar setup always exposes exactly CU/CR/CD/CL on the right rail, independent
  of the currently selected normal Position Set. Leaving Polar restores the
  normal Position Set and clears a Polar-only position if it is not valid there.
- The selected Polar cardinal position cannot be toggled off by clicking it a
  second time.
- Run now performs a final fail-closed check that the common physical position
  selector exactly matches the configured Polar Start Position.
- Visiting Polar during an already-running normal measurement remains
  display-only and does not alter the normal run's latched position.

### Polar code-quality finalization

- Centralized the CU/CR/CD/CL Tourbillon Polar position contract in
  `TourbillonPolarPositions.h`; MainWindow and the Polar widget now consume the
  same position list and validation helper.
- Removed the remaining direct four-string cardinal-position comparison from
  MainWindow, eliminating the last duplicated Polar position rule.
- Corrected the design documentation to state that `startPositionChanged` is
  intentionally retained and used for bidirectional Polar/right-rail position
  synchronization.

### Persistence/report code-quality follow-up

- `MovementType` is now a single typed `ChronoPulse::MovementType` contract
  shared by MainWindow, Watch Records, and the database boundary; raw 0/1
  comparisons are limited to explicit storage conversion helpers.
- Movement Type is committed through the same transactional Watch Record save path as the rest of the record metadata. Polar eligibility changes only after that save succeeds and the record is reloaded, so a failed save cannot leave the visible tab set out of sync with SQLite.
- Polar P000/P090/P180/P270/Xv/Xp values are calculated only by
  `TourbillonPolar::Model::analyzeHistory()`. Both the live display and PDF use
  that canonical result.
- Polar painting is centralized in `TourbillonPolarPlotRenderer`. The same
  renderer serves the live widget and the PDF (with different palettes), and
  explicitly allocates its image backing store in device pixels for portable
  Qt 6 high-DPI behavior.
- Added Qt/SQLite persistence regression coverage for schema 46 -> 47,
  Standard/Tourbillon switching, append-only Polar history, and watch-delete
  cascades. Generated Python cache files are excluded from the release source.

### Tourbillon history hardening and CTest fixes

- Centralized the Witschi one-hour Polar measurement limit in
  `TourbillonPolarConfigPolicy.h`. Maximum requested rotations now follow the
  selected cage period: 150 (24 s), 120 (30 s), 60 (60 s), 30 (120 s),
  20 (180 s), and 15 (240 s). The UI, restored settings, model, database
  validation, and tests all use this same policy.
- Starting Run while a stored historical Polar snapshot is displayed is now
  blocked with an instruction to **Return to Live Setup** first. This prevents
  historical read-only settings from silently becoming an acquisition setup.
- Run History and PDF run selection now use metadata-only
  `WatchTourbillonRunSummary` queries. Sample rows are loaded lazily only for the
  run(s) actually viewed or included in a report.
- `saveTourbillonRun()` now performs defensive database-boundary validation of
  cage configuration, P000 reference, chronological samples, angles,
  revolutions, and finite measurement values before writing.
- Fixed `saveWatch()` binding of default/empty Notes to the schema's NOT NULL
  column. A null default `QString` previously caused
  `TourbillonPersistenceTests` to fail while creating its minimal watch record.
- Updated `CustomWatchParametersTests` as the Watch Records schema advanced with Tourbillon persistence; schema 48 is now the current format.
- Made the shared Tourbillon PDF-renderer test tolerant of normal cross-platform
  antialiasing differences while still requiring both substantial painted
  content and the configured Polar trace color.

### Tourbillon Polar timebase provenance (schema 48)

- Corrected Tourbillon persistence so stored run metadata records the exact
  **effective sample rate** used by ChronoAnalytics rather than only the nominal
  device/WAV rate.
- Database schema **48** preserves a provenance-available flag, nominal sample
  rate, lossless effective sample rate, correction-applied state, calibration
  ID, clock error, uncertainty, method, and calibration date for each Polar run.
- Live runs snapshot the selected sound-card calibration at P000. Playback runs
  snapshot the recording-specific `.cal` sidecar; they never borrow the current
  computer's calibration.
- Cage angle remains mechanically beat-index based. Timebase correction applies
  to rate/beat-error/amplitude timing and beat detection, not to a wall-clock
  estimate of cage phase.
- Existing schema-47 Polar runs migrate non-destructively: their legacy
  `sample_rate_hz` is preserved as the nominal rate, while exact effective-rate
  and calibration provenance are explicitly marked unavailable rather than
  guessed.
- PDF Tourbillon sections now report nominal/effective rate and calibration
  provenance so historical Polar results are auditable.
