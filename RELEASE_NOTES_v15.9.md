# ChronoPulse v15.9

v15.9 builds on v15.8p, including its corrected crown/dial positions and ISO Im membership.

## Provisional warm-up traces

Dial Trace, Total Trace and Power Reserve now retain and display valid estimates while an integration window fills. Solid lines show complete measurements; dashed lines show provisional warm-up estimates. An on-screen key is included in exported PNG images. Printed PDF traces use the same distinction.

A provisional estimate must have a valid engine result, enough completed beats for the rate fit, a finite rate and beat error, and a positive finite amplitude. It also requires current detector synchronization. No-data, stabilization, insufficient rate-fit data and invalid measurements remain gaps. The software does not fabricate missing points or plot a held headline value.

Smoothing ends at status changes and signal gaps. Viewport reduction preserves short provisional segments, including a single source reading, and their boundaries. The original saved values and status remain available when zooming or reopening a capture.

## Measurement calculations

Provisional position readings have separate storage. Position statistics, Deviation histograms, quality aggregates, ISO endpoints and ISO curves continue to use accepted complete measurements only. XLSX measurement sheets continue to export those accepted measurements only; provisional display estimates are included in trace images and PDF charts.

Power Reserve keeps provisional rate/amplitude representatives with their status but excludes them from integrated gain/loss and covered measurement time. Accepted-coverage gaps are distinct from intervals without a usable display estimate. The accumulated gain/loss plot still breaks across unmeasured intervals and contains no provisional estimate. Beat observation and the three-minute watch-stop confirmation rule are unchanged.

A position capture containing only valid provisional readings can be saved as a trace with zero accepted samples. Its provisional values do not create a position average or ISO endpoint. Starting a replacement capture retains the existing atomic replacement behavior.

## Rate-fit support and Total Trace legend

Rate readiness now requires the configured minimum number of usable points in both tic and toc fits after outlier rejection. The default remains four points per parity. Previously the check counted the original input-vector lengths, even when the robust refit had rejected some of those timestamps. Under-supported fits remain in rate warm-up and do not enter trace capture or accepted statistics. Sufficiently supported fast/slow rates remain eligible; provisional estimates can still fluctuate while the integration window fills.

The Total Trace legend now lists positions with saved or valid live data anywhere in the selected watch record. Entries remain visible while scrolling or zooming to a window that does not contain those positions. Warm-up-only positions are included, and positions with no saved/live samples remain hidden. Legend membership travels with the worker's prepared frame and reuses the existing indexed source metadata, preserving bounded viewport reads. Ending or discarding a visible live capture reloads saved history so the curve and legend reflect the remaining record data.

## Database and compatibility

Database schema 51 adds provisional trace storage and Power Reserve display-gap information. Existing supported databases (schemas 44–50) migrate automatically. Old complete readings remain complete, and existing gaps cannot be reconstructed because earlier versions did not save the missing provisional estimates. Database export/import carries the new data. Applications using schema 50 cannot open a schema-51 database.

## Trace-loading maintenance fix

Dial Trace and Total Trace now find each position's first and last sample with four indexed endpoint lookups across the accepted and provisional tables. Both the background loader and the database trace-source API share this query. The original lookup through the combined trace view could scan all measurement history and build temporary indexes each time a trace refreshed, including when provisional history was empty.

The corrected lookup merges the two endpoint pairs and retains warm-up-only captures, elapsed time zero, equal timestamps, source ordering and the complete concatenated timeline. Sample paging, dashed warm-up rendering, smoothing, statistics, ISO calculations and Power Reserve integration are unchanged. This maintenance fix retains application version 15.9 and database schema 51.

Regression coverage uses the real database schema, both trace-loading paths and 600,000 unrelated accepted readings. Query-plan checks require indexed endpoint seeks so this performance regression can be detected without relying on machine-specific timing limits.

## Validation

This rate-fit and legend maintenance revision built successfully with Qt 6.11.2 / GCC 13.3 / CMake 4.4.4 on Linux. All 25 CTest suites passed, with no compiler warnings in the successful build sequence.

Regression coverage includes valid/provisional/invalid admission, status-isolated smoothing, real SQLite staging/finalization/reopening, warm-up-only captures, migration rollback/retry and legacy Power Reserve status defaults, short status segments through overview/detail reduction, accepted-only statistics/quality/Deviation/spreadsheet data, ISO outlier exclusion, Power Reserve integration/coverage exclusion, live plotting and dense dashed PDF rendering. The new endpoint tests also cover empty tables, zero elapsed times, equal timestamps, mixed accepted/provisional boundaries, source ordering and Dial/Total timelines with a large unrelated history.

New fit-count regressions cover rejection on either/both parities, a fully populated but under-supported fit, recovery with additional usable points, a configurable minimum and a genuine +900 s/day rate. The original engine failed the retained-point regression before the correction. Legend checks cover windows excluding a recorded position, empty/different records, warm-up-only history, uncommitted live samples and live replacement/discard transitions.

An opt-in Total Trace benchmark loaded 691,203 accepted readings across three positions while another position continued staging capture batches. On this Linux test host, the first frame was ready in approximately 1532 ms and a cached refresh in 30 ms; the maximum staging write was approximately 15.5 ms. These are synthetic, machine-dependent measurements, not timing guarantees for other systems.

Native Windows and macOS compilation/installers and physical audio acquisition were not run in this environment.
