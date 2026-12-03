# Provisional trace behavior (v15.9)

## Admission and ownership

`WatchAnalysis/MeasurementAdmission.h` defines trace eligibility independently of quality-badge colour. `isTraceMeasurement` admits a valid result after the minimum rate fit; `isCompleteMeasurement` additionally requires the full integration window. MainWindow also applies the existing stabilization/no-data gate, active capture ownership, fresh completed-beat check and detector synchronization for provisional values. The held numeric rate is never a source value.

The minimum rate-fit count is evaluated using each robust fit's retained `n_used`, after its MAD-based outlier rejection. The input vectors are compacted but not resized by the refit and therefore cannot supply this count. Both parities must retain at least `min_rate_fit_pts_` points (default four). A populated integration window does not bypass this qualification. The numeric estimates remain available in the engine result with `rate_warming=true`, while trace/complete-measurement admission and Deviation statistics continue to reject them until support recovers.

Accepted positional samples remain in `measurement_samples` / `position_capture_samples`. Provisional positional estimates use separate tables. Only trace readers use the union views, which expose an explicit `provisional` status. Existing statistics, Deviation, quality aggregation, ISO endpoint/curve and spreadsheet queries retain their accepted-only sources. Capture staging, promotion and discard remain transactional, with foreign-key cascades for both kinds of history.

A warm-up-only capture has zero accepted samples. Its trace can be saved and reopened without synthesizing an accepted mean or endpoint. Existing captures are replaced only at successful finalization, as before.

## Timeline endpoint lookup

`WatchRecords/TraceSourceQuery.h` supplies the shared saved-position bounds query for the background trace worker and `WatchDatabase::traceSources`. It seeks the first and last `elapsed_ms` directly in each accepted/provisional table using their existing position/time indexes, then merges at most two endpoint pairs in C++. SQL NULL denotes an empty source table; zero remains a valid elapsed time.

Do not find these endpoints with correlated subqueries against the union view. SQLite can materialize that combined history and create temporary indexes/sorting structures before returning an endpoint, making repeated refreshes scale with the whole database. The combined view remains appropriate for bounded sample paging. No database migration or additional stored summaries are required for the indexed endpoint query.

## Rendering and reduction

A complete-to-complete edge is solid. An edge touching a provisional reading is dashed. A genuine missing-data interval has a NaN separator and is never joined by either graph. Small provisional markers keep a single isolated source reading visible.

`TraceSegments.h` preserves status boundaries in addition to ordinary extrema. The worker-owned pyramid retains these boundaries through coarsening. Fine zoom reads original rows. `CenteredTraceSmoother` finishes its pending centers before a status change or a source gap, preventing either side from changing the other side's displayed value. Retained boundaries may add points beyond the ordinary screen-sized extrema budget; this cost is proportional to actual status changes, not source beats.

`StyledTrace.h` supplies the shared QCustomPlot split. PDF chart drawing follows the same edge policy; PNG exports capture the plotted view and style key. XLSX data remains accepted-only.

`TraceResult::positionsWithData` supplies record-wide legend membership separately from the viewport's sample series. The worker records saved positions from its indexed endpoint lookup before filtering a live replacement, then adds positions containing valid live samples. Total Trace uses this metadata for legend visibility and continues to plot only the requested window. Empty captures/positions do not create entries, and a previously saved position remains listed while its live replacement is still empty. A fresh frame replaces membership when the active record or available history changes. Clearing a live capture reloads visible saved history, restoring an older saved curve or removing a discarded live-only legend entry as appropriate.

## Power Reserve

`Model::measurement(..., provisional)` reduces provisional rate/amplitude estimates into their own contiguous trend buckets. It does not update the last accepted integration endpoint, accumulated seconds, covered time or beat-stop state. The next complete reading starts a new accepted interval; integration resumes only between successive complete readings.

Accepted-coverage gaps describe time excluded from gain/loss. Display gaps describe missing estimates or explicit invalidation. They are persisted separately, and `PowerReserveReportPolicy::withGapBreaks` is shared by the asynchronous plot worker and PDF loader. Provisional points have no plotted accumulated value. A display gap breaks all curves; a coverage gap breaks accumulated gain/loss and any complete-only crossing edge, while valid dashed rate/amplitude estimates can remain visible.

Stop confirmation continues to consume credible beats independently of measurement completeness. No provisional rate estimate qualifies a beat or changes the watch's stopping time.

## Migration and failure handling

Schema 50-to-51 migration installs the additional tables/views and Power Reserve status column in a transaction. Historical Power Reserve points default to complete. A failed migration rolls back its version and schema edits. Claimed schema-51 files are checked for the required trace columns/views before opening/importing. Staged batches and checkpoints preserve provisional status through retries and application restart; repeated Power Reserve checkpoints remain idempotent.

## Regression coverage

The existing CTest suites exercise admission, status-isolated smoothing, real SQLite staging/finalization/reopen, a warm-up-only capture, short provisional segments at overview/detail resolution, QCustomPlot pen splitting, accepted-only averages/quality/Deviation/spreadsheet sources, migration rollback/retry, ISO provisional outlier exclusion, Power Reserve integration/coverage exclusion, genuine gaps and printed report sources.

`DeviationNumericalTests` additionally exercise actual retained-point readiness after tic/toc outlier rejection, including complete-window admission and recovery. `TraceSourceQueryTests` and `TraceNavigationTests` verify record-wide membership independently of the plotted window, empty and warm-up-only positions, record changes and live replacement/discard transitions. The existing indexed-query and large-history checks remain active.
