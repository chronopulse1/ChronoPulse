# ChronoPulse v14.6 — Faster Dial Trace and Total Trace drawing

## Purpose

Long stored and live traces can spend substantial time drawing line segments
on the GUI thread. This release enables the faster solid-line rendering path
and disables curve antialiasing for Dial Trace and Total Trace, following the
rendering measurements and the requested production settings.

## Implementation

The existing `WatchAnalysis::configureTracePlot` function owns the policy:

- `setPlottingHint(QCP::phFastPolylines, true)` enables fast line drawing.
- `setNotAntialiasedElement(QCP::aePlottables, true)` disables data-curve
  antialiasing for the entire plot, including graphs added afterward.

Dial Trace uses this setup for Rate and Amplitude. Total Trace uses it for
Rate, Amplitude, and Beat Error, across all position graphs. Theme changes
preserve the policy. The existing 2.0 logical-pixel line width and position
colors are retained. Axis, grid, and text styling keep their existing settings.
Curve edges and segment joins may look less smooth with antialiasing disabled.

The change is confined to the shared trace-plot setup. The data pipeline,
two-second Smoothing option, extrema-preserving decimation, refresh interval,
database schema, ISO behavior, audio processing, and sleep protection retain
the supplied v14.5 behavior. Stored-trace retrieval and preparation remain
synchronous, so the separate stored-data loading delay is still present.

## Version and package

`ChronoPulseVersion` is `14.6`. CMake, application and splash metadata, Windows
version resources, and platform packaging derive their version from that file.
The existing sleep integration source check is updated to the release version.

The package is based on the supplied `ChronoPulse_v14.5(2).zip`. All original
files are retained, including packaging tools and supporting documents. The
baseline contains no temporary fast-line measurement controls or trace timing
logger, and none are added. The bundled QCustomPlot source is unchanged.

## Validation and platform check

Validation includes the existing trace-decimation and sleep-integration source
checks, inspection of the bundled QCustomPlot API and antialiasing precedence,
and a package comparison against the supplied baseline. Native Qt compilation
and interactive rendering were not available in the editing environment.

On a Qt 6.11 or newer build, check both trace tabs with stored data and live
capture, switch themes and positions, and confirm that the existing Smoothing
and Export Image controls behave as expected. Rendering remains on the GUI
thread; this release does not guarantee that drawing can never delay audio
analysis.
