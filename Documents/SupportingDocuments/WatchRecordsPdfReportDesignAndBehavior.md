# Watch Records PDF Report: Design and Behavior

## Purpose

`Export PDF Report` creates a printable, active-watch report from stored
standard-position, Tourbillon Polar, Power Reserve, and Isochronism measurements. It is
distinct from database backup and spreadsheet export. PDF export never changes
completed measurements.

The top Watch Records action row is intentionally ordered as:

1. `Export Database`
2. `Import Database`
3. `Export Spreadsheet`
4. `Export PDF Report`

PDF export is enabled only when the database is open, a watch is active, at
least one of those four stored data families contains reportable measurements,
no run or pending Power Reserve save is active, and no other export/import
operation is in progress. Partial Power Reserve observations are reportable,
but are not presented as confirmed stopping-time measurements.

## Component boundaries

- `WatchRecordsWidget` owns the detail prompt, save dialog, busy state, and
  success/error messages. `choosePdfReportOptions` handles the detail prompt;
  `selectPdfTourbillonRuns`, `selectPdfIsoTests` and `selectPdfPowerReserveTests`
  own each history-selection flow. Table construction and checked-ID collection
  are separate helpers in the Power Reserve selector.
- `WatchRecordsPdfReportExporter` loads the active record, coordinates report
  resources, assembles HTML, and commits the PDF atomically.
- `WatchRecordsPdfReportModel` performs cumulative position aggregation, the
  complete statistic-family calculations, DVm/Phi input preparation, expected
  position-set checks, and warning classification. It has no rendering code.
- `WatchRecordsPdfReportCharts` renders the white-background Radar, Deviation,
  Total Trace, optional individual-position trace, Power Reserve trends, and
  Isochronism curve images.
- `WatchRecordsPdfPowerReserve` selects tests and formats their saved summary,
  settings, limitations and chart references. `PowerReserveReportPolicy` owns
  confirmation guards, coverage denominators and streamed gap breaks.
- Power Reserve HTML assembly uses `powerReserveSummaryHtml`,
  `recordedAcquisitionSettingsHtml` and `powerReserveTrendPageHtml`. Chart helpers
  separately prepare value ranges and draw axes, curves, reserve markers, panels
  and the legend, preserving the report's existing geometry and units.
- `PowerReserveRecordAccessState` retains a pending history refresh until the
  host, run and pending save are finished. MainWindow feeds it from both save
  notifications and host UI transitions, including stop mode. Either completion
  order refreshes committed history before enabling export; failed saves remain
  locked until retry succeeds. Repeated events do not repeat the refresh.
- `WatchDatabase` persists and retrieves immutable run context and aggregate
  quality diagnostics.

This split keeps UI state, numerical policy, graphics, and storage independently
auditable and testable.

## Stored run context and schema 46

A report must describe the settings that produced each stored position, not the
settings selected when the report is exported. Schema 46 therefore adds a
versioned JSON run-context field and aggregate quality columns to completed
`position_tests`. The same fields exist in `position_capture_sessions`, so a
pending capture preserves its context through retry or application restart.

Static context captured at run start includes:

- ChronoPulse version and position-set mode;
- Live, Playback, or Simulation input and the selected device/source;
- automatic/manual BPH mode and resolved BPH;
- lift angle, integration setting, and effective sample rate;
- high-pass cutoff and electrical-noise-filter state;
- C-event onset/peak policy;
- AGC and audio-enhancement availability and actual state;
- stabilization duration; and
- planned measurement duration.

Only complete integration results admitted to the stored trace contribute to
the quality aggregates. A staged batch updates count, average inputs, maxima,
and integration-window range in the same transaction as its samples. Finalizing
a capture promotes its samples, context, and quality values in the existing
atomic replacement transaction.

Databases at schema 44 migrate to 45 and then 46. Schema 45 databases migrate
directly to 46. Existing position tests receive empty context and zero quality
aggregates. The report labels those historical values unavailable; it never
guesses past settings. Existing pending-capture tables are upgraded by adding
only missing columns so staged samples are not discarded.

## Tourbillon Polar persistence and reporting (schemas 47-48)

Schema 47 introduced the per-watch `movement_type` field and two dedicated
tables: `tourbillon_runs` and `tourbillon_samples`. Schema 48 preserves that
structure and extends each Polar run with exact timebase/calibration provenance. These rows are
separate from ordinary position tests. Movement Type changes are therefore
non-destructive: historical Standard and Tourbillon measurements can coexist on
one watch record, including after Tourbillon -> Standard -> Tourbillon changes.
Deleting the watch record cascades to the Polar run/sample rows.

The PDF exporter loads both data families independently. If only Tourbillon data
exists, standard-position settings/statistics/graphs are omitted and the cover
shows Tourbillon Xp rate, cage period, and Polar run count. If both data families
exist, both are emitted. Each included Polar run contains its configuration and
P000/P090/P180/P270/Xv/Xp summary plus an averaged Polar Rate graph.

Because stored Polar history can grow indefinitely, PDF export provides three
Tourbillon scopes: **Latest Run** (default), **All Runs**, and **Selected Runs**.
Selected Runs opens the shared history-selection table and accepts any non-empty
subset. The selection is applied in memory before report assembly and does not
modify SQLite data.

Polar summary values are not recalculated by a report-specific formula. Stored
samples are converted to `TourbillonPolar::HistoryPoint` and passed through
`TourbillonPolar::Model::analyzeHistory()`, the same calculation used by the
live tab. The graph is painted by the same `TourbillonPolarPlotRenderer` used by
the live Polar display, with a print-friendly palette.

## Isochronism persistence and reporting (schema 49)

Schema 49 stores each ISO test, its per-position 0h/Nh endpoints, and its
decimated Rate-versus-Amplitude curve under the owning Watch Record. The PDF
exporter treats this history independently from standard positions and
Tourbillon Polar data, so an ISO-only report and any mixed combination are
valid.

PDF export provides **Latest Test** (default), **All Tests**, and **Selected
Tests** scopes. Empty tests are omitted. Selected Tests reuses the ISO history
table in a non-mutating report-selection mode. All and selected histories are
printed oldest to newest; Latest Test chooses the newest test that contains at
least one stored endpoint.

Each included ISO test reports its start/update time, elapsed target, saved
state, application version, and 0h/Nh completion counts. The six-position table
shows rate, amplitude, and beat error at both endpoints plus the signed
per-position `ISO = Rate0h - RateNh`. A complete six-position test also includes
mean 0h/Nh values, signed DX values, Ie, Im, Im*, and Pmax. Active, abandoned,
legacy, or endpoint-incomplete tests are clearly marked partial; characteristics
that require all twelve endpoints are omitted rather than inferred.

The ISO graph is rendered from stored curve samples. Both the live ISO Display
and the PDF call `Isochronism::buildPlotData()`, so required-position filtering,
raw-point decimation, automatic axes, and five-degree amplitude-bin trend means
cannot silently diverge. The PDF changes only the palette and source canvas for
print readability.

## Report contents

### Power Reserve reporting (v15.4 report update, schema 50 unchanged)

Power Reserve is independent of ordinary position, Tourbillon and ISO histories.
The report offers Latest Test, All Tests and Selected Tests; latest includes
partial/no-signal observations, and multiple tests print chronologically.
The summary includes expected and confirmed detected reserve, their difference,
timing, status/reason, coverage, estimated gain/loss, gaps and recorded settings.
The three full-observation plots show rate, amplitude and accumulated gain/loss
with actual saved representatives and explicit breaks at missing intervals.
The stopping-time marker and detected reserve require both Completed state and
a stored full confirmation interval. They are never inferred for partial tests.
Refer to `PowerReserveDesignAndBehavior.md` for data-reduction and coverage rules.

The Power Reserve-only cover uses detected reserve, expected hours and test
count. Mixed covers add the Power Reserve family, dates and partial-state warning
without replacing the primary Standard/Polar/ISO metrics. Ordinary positional
statistics never include Power Reserve trend points.

### Cover page

Every report begins with a dedicated cover page. It uses the packaged
ChronoPulse application icon and the report's existing white, dark-blue, and
cyan print palette. If the logo resource is unavailable, report generation
continues with the complete text layout instead of failing or showing a broken
image marker.

The cover identifies the watch and owner, then presents three headline metrics
for the available primary data family. Standard reports use Overall Rate,
`StdDev of all combined positions`, and DeltaPeak; Tourbillon-only reports use
Xp rate, cage period, and run count; ISO-only reports use Ie, Im*, and DX
Amplitude when complete, or endpoint progress and target when partial. It also
shows the selected data families, their combined date range, generation
timestamp, record ID, and ChronoPulse version.
The generation timestamp is captured once and reused in the detailed report
header so the two pages cannot disagree at a date or clock boundary.

The status panel reads `Complete` when the report model produced no warnings.
If missing positions, incomplete runs, setting differences, legacy metadata,
or signal-quality conditions produced warnings, the cover uses an amber
`Warnings present` status and directs the reader to the Notes and Warnings
section. Detailed warning text remains in that later section.

The cover is forced to exactly one logical first page with a
`page-break-before` on the detailed report's first heading. Qt's rich-text
importer can flatten nested `div` elements, so a `page-break-after` on the outer
cover container is not reliable: it may attach to the logo paragraph and leave
page 1 containing only the logo. Anchoring the break to the first heading maps
it to a single text block and keeps the complete cover together on page 1. The
Watch and Owner Information section therefore begins on page 2. The normal
`Page X of Y` footer includes the cover in both values.

### Identity and settings

The header includes report generation date/time and the application version set
from `CHRONOPULSE_APP_VERSION`. There is no hard-coded version fallback.

Watch/owner information includes owner, record ID/date, brand, series, type,
caliber, reference, and serial number. Recorded settings are summarized as one
common value, `Mixed`, or `Unavailable (legacy data)`. A per-position table then
shows each run's configuration and quality summary.

### All-position results

Every completed position has duration, sample count, full-data mean rate error,
mean beat error, mean amplitude, and last-test time. Canonical database keys do
not change; displayed labels follow the selected Crown or Dial nomenclature.

### Overall statistics

The matrix calculates these rows separately for Rate, Beat Error, and Amplitude:

- Overall Average
- StdDev of all combined positions
- AvgH and AvgV
- DeltaH and DeltaV
- DeltaPeak
- AvgV - AvgH

DU and DD are horizontal; every other measured position is vertical. Each
completed position mean has equal weight, matching the positional-comparison
purpose of the report. `StdDev of all combined positions` is the population
standard deviation of those equally weighted position means. It is intentionally
distinct from the within-position sample sigma displayed on each Deviation
chart. Delta Rate is shown for the configured nomenclature; DVm and Phi are
shown when the required valid positions are present.

### Graphs

Every report with standard-position data includes:

- Radar Display of position mean rates;
- one Deviation page per recorded position, with rate and amplitude
  histograms; and
- Total Trace panels for rate, beat error, and amplitude.

The PDF Radar Rate Display and the application Radar Rate Display share the
`RadarRatePlotGeometry` calculation module. Both use the same absolute rate
mapping, expected-position order, zero-rate ring, resolved built-in or custom
watch-tolerance limits, acceptable band, overflow behavior, and trace
smoothing. The PDF does not normalize points around the report's overall mean.
Its white print palette and dimensions differ from the dark application theme,
but the plotted geometry and meaning are identical. If a stored profile is
invalid, both renderers use the documented -20 to +20 s/day fallback scale.

Before choosing a filename, the user may include or omit one detailed trace page
per recorded position. The default is No because those pages can make the PDF
substantially longer. Cancel exits without creating a file.

Each Deviation page loads every stored sample for exactly one position. It uses
the same Welford population-sigma and histogram model as the live/stored
Deviation display, including the same source bin widths and count-preserving
bar merging. Both panels display average, sigma, sample count, minimum, and
maximum. Samples inside plus or minus one sigma use the light bar color; samples
outside that band use the dark bar color. Separating positions prevents normal
position-to-position differences from being misrepresented as within-position
scatter.

Tables and statistics always use complete database aggregates. Only time-trace
graph loading may evenly decimate a dense capture to at most 2,500 display
samples per position test. Decimation changes only trace pixels, never reported
values, Deviation histograms, or stored data. Each capture remains a separate
path so elapsed-time resets do not create false joins.

Each histogram panel saves and restores its complete `QPainter` state and
explicitly disables the brush before drawing its border. This prevents the rate
bar brush from filling the following amplitude panel.

All chart renderers produce the same 1,800-by-1,160 source canvas. During PDF
assembly, the exporter calculates the printable Letter-page rectangle from the
configured resolution and margins, then scales each chart resource to at most
96% of the text-document content width while preserving its aspect ratio. The
HTML places every fitted resource in an explicitly centered block. This uses the
image's bounded intrinsic size instead of a percentage CSS image width, because
Qt's rich-text renderer does not consistently apply percentage widths to image
resources. Radar, Deviation, Total Trace, and optional position traces therefore
share one clipping and centering policy.

Each graph block starts on a new page and is kept together when it fits. A graph
title remains left-aligned while the chart itself is centered.

Each ISO test that has curve samples adds one Rate-versus-Amplitude graph using
the same 1,800-by-1,160 canvas and page-fitting policy. ISO endpoint tables remain
available even when a legacy or partial test has no stored curve samples.

### Notes and warnings

Watch-record notes are printed verbatim with HTML escaping and preserved line
breaks. The warning engine reports:

- missing positions from the recorded position-set definition;
- stored duration below 90% of the planned duration;
- mixed position sets or materially different run settings;
- Live capture with zero stabilization;
- rate uncertainty above 3.0 s/day;
- amplitude scatter above 20 degrees;
- legacy records without stored settings/quality context.

The same warning section also identifies partial Tourbillon runs and ISO tests
that are active, abandoned, legacy, or missing one or more 0h/Nh endpoints.

These warnings are diagnostic, not pass/fail watch judgments.

The per-position quality table labels and continues to show the maximum
off-grid-noise count and maximum robust-fit rejection count observed in any one
rolling integration window. These peak counts are diagnostics, not report warnings.
They are neither whole-run totals nor percentages, and isolated rejected events
are an expected part of robust detection and rate fitting. An absolute maximum
also becomes more likely during a longer run. Until the stored quality model
includes both an event-count denominator and a persistence measure, these two
values do not affect the cover-page warning status. Rate uncertainty and
amplitude scatter remain the report warnings that express a measured effect on
result confidence.

## Output safety

Qt's PDF writer and text-document engine render into `QSaveFile`. The PDF writer
is destroyed before `commit()`, so the selected destination is atomically
replaced only after generation completes. Cancellation or failure cannot leave
a partial report at the destination filename.

The text document is laid out only in the area above a reserved 8 mm footer.
The exporter paints one document page at a time and adds a centered
`Page X of Y` footer to every physical page. Reserving the footer before layout
prevents page numbers from covering report content. Both the document-layout
hint and the painter's hard clip stop body content at the footer boundary. A
page-creation or painting failure cancels the atomic write.

## Verification

- `PdfReportModelTests` verifies all metric families, positional grouping,
  Delta Rate, missing-position detection, incomplete-run detection,
  stabilization warnings, and legacy handling. Its CMake target exposes the
  same `WatchRecords` and `WatchAnalysis` module include roots as the main
  application, so the shared public headers compile with an identical include
  contract in both targets.
- `PdfReportChartsTests` renders deterministic Deviation and Isochronism images
  offscreen. It verifies independent histogram painter state and confirms that
  the shared ISO plot preparation produces both position trends and a populated
  report graph.
- `CustomWatchParametersTests` now exercises the complete 44-to-46 migration.
- `Tools/verify_watch_records_pdf_report.py` checks UI order/lifecycle,
  schema/context wiring, report sections, statistics, graph renderers, atomic
  output, cover-page structure and logo fallback, fitted and centered chart
  resources, numbered footer rendering, application-version wiring, and
  documentation.
- `Tools/verify_pdf_report_build_contract.py` guards the PDF-model source list,
  shared-header include roots, and Windows installer testing configuration.
- Normal package builds run CTest. A build with Qt is required for executable
  and final generated-PDF render verification.


### Tourbillon timebase provenance

For schema-48 Tourbillon runs, the PDF reports both nominal and exact effective
sample rates plus correction state. When correction was applied it also reports
clock error, uncertainty, calibration ID/method/date when available. These are
acquisition-time snapshots and are not recomputed from the calibration currently
selected when the report is generated. Legacy schema-47 runs explicitly identify effective-rate/calibration provenance
as unavailable after migration; the report does not mislabel that unknown state
as "correction not applied."
