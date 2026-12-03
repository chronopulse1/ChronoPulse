# ChronoPulse v14.9 — Dial Trace and Total Trace performance

## Baseline and purpose

Built from the complete delivered ChronoPulse v14.8 source package. This release
implements the first two planned trace-performance stages to reduce GUI work
while measuring and viewing long recordings. Long-run trace support is retained.

All original package entries are retained. The source package adds the shared
trace worker, summary pyramid, regression coverage and these release notes.
The canonical application version is 14.9.

## Changes visible to the operator

- Dial Trace and Total Trace load and prepare history in the background. Changing
  watch, position, smoothing or time range replaces an obsolete request.
- Live trace redraw requests are limited to once per second. Hidden trace tabs
  stop preparing history; measurement capture continues through its existing
  path.
- Long views use cached extrema summaries sized to the plot width. Total Trace
  shares a drawing budget across positions. Fine zoom retrieves original data.
- The entire recording remains accessible through the existing time-range,
  scrollbar, drag/zoom and Latest controls. A historical pan remains held during
  live updates and stop/save.
- Original peaks and endpoints are retained by reduction. Missing accepted-sample
  intervals over two seconds break the displayed line and the smoothing window.
  This is a display rule; it does not change ISO gap validity or stop a test.
- Fast line drawing, disabled curve antialiasing, position colors and 2.0-pixel
  pens are retained. QCustomPlot's additional adaptive sampling is disabled for
  these prepared graphs so it cannot swallow a gap separator or move its source
  timestamps. QCustomPlot itself is unchanged.

## Implementation and data protection

The widgets own only view state and the current uncommitted capture batch.
TraceLoader owns per-view request generations; a shared low-priority worker owns
read-only SQL access, raw-first smoothing and disposable summary caches.
Prepared results reach widgets through queued callbacks on the GUI thread.

The worker reads indexed pages of at most 2,048 rows and releases each query
before doing CPU preparation. Live caches advance from their durable cursor;
original source samples remain in SQLite. Closing/importing the database
invalidates the reader lease and releases worker file handles before replacement.
No database schema migration is introduced.

Summary levels preserve first/last and each metric's min/max at original times.
Raw and smoothed levels remain separate. Fine levels can be discarded to control
cache growth because zoom can always retrieve original rows. The cache is local
to the running application; first viewing an uncached source still requires a
background read.

The existing ISO, audio acquisition/analysis, Deviation, other displays, reports,
and power-management behavior are retained from v14.8. Power Reserve remains on
hold. No production diagnostic timer, checkbox, environment switch or performance
log is added. The benchmark belongs to a standalone test executable.

## Verification

Validation environment: Linux x86-64, GCC 13.3, Qt 6.11.2, Release build; Qt's
offscreen platform for GUI tests. Full application build succeeded. All 18 CTest
tests passed, including ISO persistence, report charts, trace navigation,
viewport and reducer tests. Trace and sleep-integration source contracts passed.

New trace checks cover:

- pyramid levels, origin buckets, extrema and coarsening against direct references;
- original-data smoothing and fine-detail recovery with clipping neighbors;
- gap separators and smoothing at gap edges;
- staged/uncommitted tail handoff without duplicated or moved points;
- obsolete request suppression and database close/reopen;
- time-range presets, cross-position joins, linked axes and save continuity;
- preservation of fast-line and prepared-graph rendering settings.

### Synthetic 24-hour benchmark

Three positions of eight hours each, 8 samples/second, 691,203 original rows;
1280 × 750 widget, smoothing enabled. Final v14.9 run included nine concurrent
64-row GUI-side staging writes at an artificial 50 ms cadence to force overlap
with the cold background read.

| Measurement | Observed time |
| --- | ---: |
| v14.8 synchronous Total Trace request, baseline | 675.25 ms |
| v14.9 Total Trace request returns to GUI | 0.11 ms |
| v14.9 first prepared frame ready, cold cache | 479.32 ms |
| v14.9 warm frame ready | 12.31 ms |
| v14.9 60-second detail frame ready | 7.50 ms |
| v14.9 return to Full Record, cached | 11.16 ms |
| v14.9 immediate drawing of all three plots | 4.02 ms |
| Slowest concurrent staging write | 1.95 ms |
| Longest interval between 10 ms GUI heartbeat callbacks | 12.25 ms |

The Full Record frame contained 2,259 plotted points per metric across all three
positions. Original measurements were retained. Request-return time and
frame-ready time measure different things: background preparation is not
instantaneous, but the GUI can process events while it runs. Baseline drawing
measured 6.76 ms in the earlier run. These are illustrative measurements on this
test host, not minimum or maximum performance guarantees.

Run `ChronoPulseTraceNavigationTests --benchmark` to reproduce the synthetic
benchmark after building with `BUILD_TESTING=ON`. It prints results to standard
output and is separate from the production application.

## Remaining hardware validation

Native Windows/MinGW, macOS and Raspberry Pi 5 execution was not available for
this verification. Test the same large record on the Pi 5, both idle and during
measurement: open and leave each trace tab; switch ranges; scroll into history;
toggle Smoothing; and verify stop/save/reopen. Measure GUI/audio behavior on the
actual device before deciding whether stage-three long-run display restrictions
are needed.

GUI painting, ordinary capture writes and other application work still consume
GUI time. Background trace preparation reduces one major cause of delay; it does
not guarantee that audio processing can never be delayed.

For the complete ownership, cache, scheduling, gap and timeline design see
`TraceDecimationDesignAndBehavior.md` in this directory.
