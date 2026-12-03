# Deviation Display: Design and Behavior

## Purpose

The Deviation tab shows cumulative distributions of complete Rate and
Amplitude measurements for one measurement epoch. It can display the current
live epoch, the exact graph frozen at Stop, or a stored position reconstructed
from the active watch record.

The stored-position selector is a viewing control. It never changes the
right-side watch position that owns database recording. Before a **normal**
measurement starts, ChronoPulse mirrors the latched right-side run position
into this selector and locks it for the run. The disabled selector therefore
identifies the exact positional bucket receiving the live measurement even if
the user had previously been inspecting another stored position.

Tourbillon Polar is intentionally different. Its CU/CR/CD/CL start position is
a cage-phase reference, not an ordinary positional Deviation database bucket.
Entering/configuring Polar does not retarget the Deviation selector, and during
a Polar run the selector stays locked while the status explicitly states that
live Deviation is diagnostic only and is not persisted as a normal position.

Power Reserve also uses live Deviation for diagnostics only. Its histograms
remain temporary; the run does not start ordinary positional capture or replace
the watch's stored position. Since v15.4, the live status explicitly says that
these histograms are not saved. This message follows the latched run type, so
switching to Deviation during a Power Reserve run cannot show the normal
position-replacement message. Power Reserve's own results are saved separately
and remain available through **Power Reserve > Test History**.

## Measurement eligibility and cadence

A result is eligible only when it is valid, represents a complete integration
window, has a settled rate fit, contains finite Rate and Amplitude values, and
has positive Amplitude. Provisional startup readings and cold rate fits are
never admitted.

Each newly completed beat is evaluated once. Eligible histogram/statistics
samples are limited to one every 250 milliseconds, or at most four readings per
second. The first live histogram is held until 12 eligible readings have been
collected; those readings are retained and become the initial display.

The current marker is intentionally independent of the 250 ms histogram
cadence. It follows every eligible completed reading and may therefore appear
outside the histogram's cumulative minimum or maximum. Stored reconstruction
uses the same rule by taking the latest completed stored row as its current
marker.

## Statistics and source bins

Rate uses 0.02 s/day source bins and Amplitude uses 0.10 degree source bins.
Minimum, maximum, arithmetic mean, and population standard deviation are
maintained exactly with Welford's online algorithm. Histogram rebinning never
changes those exact statistics.

Rate values are displayed to two decimal places and Rate sigma to one decimal
place. Amplitude values and Amplitude sigma are both displayed to one decimal
place. Retaining the decimal on Amplitude sigma prevents a valid sub-degree
spread from being presented as zero; formatting never changes the full-
precision statistic used by the histogram.

The source histogram expands in either direction. If an extreme value would
require more than 4096 bins, the histogram widens its bin size and redistributes
existing counts by their old bin centers. The count total is preserved.

## Display-bar construction

`DeviationDisplayModel` converts source bins into Qt-independent display-bar
series and selects one nominal merged width for the entire histogram. Every
displayed group uses that width, including the partial final group. Empty space
inside the final nominal interval carries no count; it simply keeps the visual
bar rhythm uniform. Each merged group is classified by its center as inside or
outside mean plus/minus one population sigma. The sum of all displayed bar
heights always equals the source-histogram count.

The horizontal range includes the cumulative extrema and the independent
current marker. New live extremes expand the range immediately. Contraction is
delayed to avoid distracting axis movement. Stored and completed views fit
their data immediately.

## Run-position synchronization

`MainWindow::SynchronizeDeviationForRunStart()` runs immediately after the
requested measurement type is latched. For a normal positioned run it selects
`mCurrentWatchPosition` in the Deviation combo using the same centralized
position-set definitions as the right rail. Signals are blocked while the
programmatic selection is applied, so run startup cannot be mistaken for a
user request to load historical data. If the selector is unexpectedly stale,
it is rebuilt once from the active position set and a warning is emitted rather
than silently displaying the wrong position.

The live Deviation display is refreshed immediately after GUI run mode is
entered. This clears any stale stored presentation and disables the selector
even during the pre-worker Live stabilization interval. On Stop the selector
returns to its normal historical-view behavior.

## Measurement-epoch lifecycle

A measurement epoch is one indivisible unit across:

- analytics and Deviation statistics;
- the 250 ms sampling/deduplication gates;
- staged position-database samples;
- Dial Trace and Total Trace live capture;
- capture elapsed time; and
- the overall measurement timer.

`MainWindow::RestartMeasurementEpoch()` is the sole mid-run restart operation.
Manual Reset, extended signal loss, an audio-stream discontinuity, and a
material BPH change all use it.

The position capture is restarted before live analytics are cleared. Existing
staged rows from the invalidated epoch are discarded, while the previously
finalized position run remains untouched. Analytics, graphs, collection gates,
capture timing, and the configured overall measurement duration then restart
together.

If database staging cannot be restarted, ChronoPulse closes the collection
gate and stops the run. It does not continue with live and stored data from
different epochs.

## Stop and stored reconstruction

Stop takes a value-copy snapshot of both live Deviation statistics structures,
including their histogram bins and current markers. Database finalization and
queued UI work cannot mutate that frozen graph.

The saved position is replaced only when the new staged capture contains valid
samples and the complete SQLite transaction commits. Empty or failed captures
leave the previous finalized position run unchanged.

Stored reconstruction uses the same Welford and histogram functions as the
live engine and reapplies the 250 ms sampling cadence. Extremely long runs may
load an evenly distributed subset of at most 100,000 stored rows for responsive
historical display; full stored samples remain available to reporting and
trace features.

## Verification and source ownership

- `ChronoAnalytics.h/.cpp`: eligibility, exact statistics, source histogram,
  material-BPH preflight, and current-marker state.
- `DeviationDisplayModel.h/.cpp`: count-preserving display aggregation, one
  uniform nominal bar width, and sigma-band coloring.
- `MainWindow.h/.cpp`: collection cadence, rendering, selector behavior,
  synchronized epoch lifecycle, stored reconstruction, and failure handling.
- `Tests/DeviationNumericalTests.cpp`: deterministic numerical and display-model
  regression coverage.
- `Tools/verify_deviation_correctness.py`: static integration contract covering
  all automatic-reset paths, current-marker ordering, and the Rate/Amplitude
  sigma display precision.
- `Tools/verify_running_reset.py`: manual running-reset contract.
