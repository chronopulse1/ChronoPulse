# ChronoPulse v14.7 — Trace history navigation

## What changed

Dial Trace and Total Trace now treat **Time Range as the visible window width**.
The complete recording remains available to browse at every setting. On a
24-hour trace, selecting 1 hour initially shows hours 23–24; the horizontal
scrollbar or plot drag can then reach any earlier hour. Elapsed labels retain
the full recording's origin instead of restarting at zero for each window.

- A horizontal scrollbar below the plots covers the entire recording.
- **Latest** returns to the newest data and resumes following it.
- Panning into history holds that location through live updates, tab changes,
  smoothing changes, and normal stop/save refreshes of the same recording.
- All panels within each tab remain synchronized during pan and wheel zoom.
- Selecting **Full Record**, including reselecting it after a manual zoom, fits
  the entire recording. Selecting another preset returns to the newest interval.
- Presets longer than the available data display the available span. As a live
  recording grows, the view expands until it reaches the selected duration.
- Changing the watch, Dial Trace position, or starting a new run resets navigation.

Stored-record navigation retrieves original measurements for the interval on
screen before smoothing and reduction. This restores detail when browsing a
short interval of a long record. One real sample beyond each boundary and the
centered two-second smoother's neighboring context are included for clipping
and consistent averaging. No synthetic measurement samples are created.

## Live acquisition and performance

Following the latest live data retains the established bounded raw/smoothed
live envelopes and 250 ms refresh cadence. It does not read an overnight SQL
history on every beat. Panning back reloads the original staged measurements
for the visible interval, merging the bounded batch not yet written to SQLite.
A stationary historical window is cached once its smoothing context is complete.
The current position replaces its previous stored segment in Total Trace.

Graph detail while automatically following a long live run is still bounded
by the existing live-memory reduction policy. Stored views and historical
browsing reload source measurements; the screen remains subject to its normal
display point limit. Very large windows can still require a substantial initial
read and reduction on the GUI thread. This release does not move audio or
rendering to another thread.

## Compatibility

The v14.6 fast-line rendering settings, solid 2.0-pixel pens, position colors,
and disabled curve antialiasing are retained. The Smoothing checkbox remains
an independent measurement-display option. QCustomPlot is unchanged.

No database migration is needed. The new queries are read-only. The only
capture integration addition notifies the trace widgets after a successful
staging write, allowing them to release their matching uncommitted tail.
Failed writes retain that tail. ISO calculations, audio timing, Deviation,
reports and recording persistence rules are unchanged.

Total Trace retains its established continuous accepted-sample timeline:
position runs are concatenated in recording order using their first-to-last
accepted sample spans. Startup/trailing time and calendar gaps between runs
are not added to that timeline.

## Design and verification

See `TraceDecimationDesignAndBehavior.md` for the navigation/data boundaries.
`TraceViewportTests` exercises every preset, history holds, follow/latest,
short captures, full-record fitting and invalid-range handling.
`TraceNavigationTests` exercises the real widgets with a temporary SQLite
recording, raw window detail, smoothing halos, staged/uncommitted data, position
boundaries, synchronized axes, live updates and saving.

Validation in this workspace:

- Linux / GCC 13.3 / Qt 6.11.2 Release: full application and trace test targets build successfully.
- CTest: TraceDecimatorTests, TraceViewportTests and TraceNavigationTests pass.
- Trace reduction and system-sleep source-contract checks pass.
- Windows and macOS builds and physical audio-device runs have not been executed
  in this environment.
