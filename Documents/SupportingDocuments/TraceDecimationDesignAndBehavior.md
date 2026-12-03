# Dial Trace and Total Trace — design and behavior

## Purpose and scope

The original measurement rows remain the authoritative record. A wide view
cannot draw every oscillation of a multi-day recording, but must retain real
extrema, timestamps, endpoints and missing intervals. Zooming retrieves finer
original detail. Optional smoothing is a separate, explicit operation.

v14.9 implements the first two performance stages: background preparation and
cached multilevel summaries. It retains long-run support. Restricting access to
long traces during measurement remains a possible later fallback, requiring
actual hardware evidence. Power Reserve has its own background acquisition and plotting path.

The audio acquisition/analysis pipeline, ISO acceptance and gap policies,
Deviation and accepted measurement calculations remain separate. In v15.9,
schema 51 adds separately stored provisional warm-up readings and trace status;
see [ProvisionalTraceDesignAndBehavior.md](ProvisionalTraceDesignAndBehavior.md).
Status boundaries survive reduction and smoothing. The existing
WatchDatabase trace-window APIs remain available to other callers. Production
widgets use the new TraceLoader; they no longer use TraceWindowCache or retain
large raw/smoothed live histories on the GUI thread.

## Ownership and scheduling

- Each widget owns a TraceLoader mailbox. Both loaders share one low-priority
  worker thread and its disposable in-memory summary cache.
- The GUI submits an immutable request containing watch/position identity,
  viewport state, smoothing, plot width, capture ID, first/last live timestamps,
  and the owner's small uncommitted batch. It does no historical SQL reading,
  moving-average calculation or envelope construction.
- The worker obtains timeline metadata, reads source rows, smooths, selects a
  resolution and prepares aligned x/rate/amplitude/beat-error vectors.
- Only a current result is delivered through a queued GUI callback. QCustomPlot
  object access, setData, axes and drawing remain on the GUI thread.

Each widget has one replaceable pending request. Every explicit request has a
new generation. A navigation gesture invalidates the preceding generation
immediately; fetching the replacement remains coalesced at 75 ms. A result from
an older watch, position, viewport or smoothing selection cannot overwrite a
newer selection. Resize requests are coalesced at 150 ms.

A visible live trace requests at most one new frame per second. If preparation
is still busy, another live sample does not restart the cold build. Explicit
navigation may supersede it. Hidden tabs cancel their work; subsequent accepted
samples only update first/last timestamps and the small unstaged batch. They do
not load history, smooth or decimate. Destruction invalidates callbacks before
widget members disappear and joins the worker when its last client goes away.

## Database access and capture handoff

The worker creates, uses and removes its own read-only QSQLITE connection on its
own thread. It never borrows the GUI connection. There is no database schema or
journal-mode migration.

Indexed keyset queries read at most 2,048 rows per page. The lower elapsed bound
advances with the cursor, avoiding repeated scans from the beginning. Each query
is destroyed before CPU processing so SQLite read locks do not span smoothing
or envelope construction. Cancellation is checked between pages and every 256
processed rows. The read-only connection has a 50 ms busy timeout; read errors
are shown in the trace status, not silently treated as complete data.

WatchDatabase supplies a shared read-access lease with a unique open-session
token. Closing or importing invalidates the lease, cancels active reads and
waits for the worker's connection to close before the file is moved/replaced.
This also avoids lingering reader handles on Windows. Ordinary capture writes
use their existing GUI connection and do not acquire this lease mutex.

After a successful staging write the owner calls samplesStaged(captureId) on
both widgets. Until then their uncommitted tail remains available. The normal
owner batch is 64 samples; on write failure the existing capture owner stops
accepting additional samples and retains the failed batch. A request snapshot
is bounded by its last accepted timestamp. Rows staged after that request was
created are deduplicated against its tail by the durable prefix boundary.

The persistent source cache advances its cursor only after processing each row.
A cancelled build can therefore resume from the durable prefix already indexed.
Uncommitted tail data is previewed without changing that index. Finalized
positions receive new source IDs; reopening/importing also changes the cache
session token. Old cached IDs cannot stand in for a replacement database.

## Summaries and fidelity

TracePyramid maintains sparse chronological levels whose bucket widths double
at each level. An envelope retains original samples at the first and last time
and at each metric's minimum and maximum: at most eight candidate timestamps.
Ties select the earliest extremum deterministically. Child envelopes merge
without averaging extrema or inventing timestamps. The origin bucket is retained
at every level, including the coarsest levels.

Raw and smoothed pyramids are separate. Smoothing first applies the established
centered two-second physical-time mean to original chronological measurements.
Only then do values enter the smoothed pyramid. Its open right edge is previewed
from a copy of the bounded smoother state. It is never permanently averaged
from a reduced set of rows.

The worker chooses a common temporal resolution from the visible duration and
plot width. The total candidate budget is four times the plot width, clamped to
512–8,000, shared across visible positions. It is not a separate 6,000-point
allowance for every position. A small per-position endpoint allowance and gap
separators may increase the final count beyond this nominal budget. All panels
use the same selected timestamps.

Coarse summaries are used only for complete buckets inside the viewport. Raw
queries supply partial boundary buckets, clipping neighbors and smoothing
halos. Detail views, including requests finer than the cached base resolution,
read the original indexed samples. A final equal-duration extrema selection
bounds oversized candidate sets on the worker. Below the budget, raw detail is
retained. A screen-sized envelope represents local ranges, not every oscillation;
use a narrower range to inspect a specific event.

The same visible resolution policy applies throughout a run. There is no
preferential full-density recent half. Cache levels may become coarser as a run
grows, but source rows are never overwritten or deleted by that operation.

## Missing intervals

An interval exceeding 2,000 ms between adjacent accepted trace samples is a
display gap. This display threshold does not reject measurements, stop a run or
change ISO gap validity. Gap timestamps are tracked independently of selected
extrema. The prepared frame inserts aligned NaN separators so QCustomPlot does
not draw a line across the interval. Smoothing finishes before a gap and restarts
after it. Y-axis autoscaling ignores these separators.

A viewport inside a gap retains the recording's complete navigation extent.
Missing data does not reset the scrollbar or turn an overnight record into a
shorter recording.

## Memory and cache lifetime

Summary caches are process-local and disposable, shared by the two trace tabs.
They are not saved as substitute database measurements. First viewing an uncached
long source still reads that source in the background; later views reuse its
levels. Reopening the application requires rebuilding them.

The starting base width adapts to the source span. As a live index grows beyond
24 MiB of raw/smoothed pyramid storage it discards its finest summary levels,
retaining the already-merged higher levels. Fine zoom still reads SQLite. An
LRU eviction target of 96 MiB covers cached sources, including gap metadata;
the actively requested source is retained. This is an eviction target, not a
whole-application RAM limit. Qt objects, prepared frames, gap metadata and the
original database are additional storage.

## Time range and position semantics

The existing choices remain Full Record; 60 seconds; 5, 10 and 30 minutes; and
1, 2, 4, 8, 12, 24 and 48 hours. A preset sets the visible width, not the amount
of history accessible. Dragging and the scrollbar traverse the entire record.
Latest resumes following. Reselecting Full Record fits the whole record after a
manual zoom. Panning holds its location through live updates and saving.

Dial Trace uses one position's first accepted timestamp as its origin. Total
Trace concatenates the full accepted-sample spans of positions in stored start
order. A live position replaces its previous stored segment. Startup/tail time
and calendar gaps between separate position recordings are excluded, preserving
the existing Total Trace meaning; gaps within a position retain elapsed time.
Axis ticks show m:ss or h:mm:ss without wrapping hours at midnight.

## Rendering and limitations

Fast line drawing remains enabled, curve antialiasing remains disabled, and
solid pens retain their existing 2.0 logical-pixel width and position colors.
Axis/grid/text settings are unchanged. QCustomPlot's additional adaptive
sampling is disabled for these prepared graphs: its per-pixel consolidation can
move timestamps or swallow a NaN gap separator. The worker already bounds the
frame. No QCustomPlot source changes are needed.
Antialiasing and the Smoothing checkbox control different operations.

Background preparation and smaller frames substantially reduce GUI work, but
GUI painting, ordinary capture writes and other application tasks still take
GUI time. This is not a guarantee of zero audio-processing delay. Real Pi 5,
Windows and macOS measurements remain necessary before claiming performance on
those devices. No diagnostic timer, checkbox or performance log is added to the
production application.

## Verification and reproducibility

- TraceLoaderTests compares pyramid levels/coarsening with direct reference
  extrema, tests original-data smoothing, fine zoom, aligned gaps, SQL/tail
  deduplication, latest-request delivery and database close/reopen.
- TraceNavigationTests uses real Qt widgets and SQLite for all presets, scrolling,
  position joins, historical detail, staging and stop/save continuity.
- TraceDecimatorTests and TraceViewportTests retain coverage for their shared
  legacy helpers and navigation model.
- Tools/verify_trace_decimation_accuracy.py checks source integration boundaries.
- Run ChronoPulseTraceNavigationTests --benchmark for an opt-in synthetic
  three-position, 24-hour benchmark (691,203 original rows). It prints request,
  frame-ready and drawing timings, a GUI heartbeat, and concurrent staging
  latency. This code belongs to the standalone test executable only.
