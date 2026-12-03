# ChronoPulse v14.2

## Longer trace ranges

Dial Trace and Total Trace now offer **1 hour, 2 hours, 4 hours, 8 hours,
12 hours, 24 hours, and 48 hours**, alongside Full Record and the existing
shorter ranges.

Both selectors use one shared definition in `WatchAnalysisCommon`, with item
values explicitly expressed in seconds. They continue to use the existing
most-recent-duration filtering for live and stored traces. Full Record remains
the default, and selecting a range longer than the available data shows the
available recording.

Elapsed-time tick labels switch from minutes/seconds to hours/minutes/seconds
for hour-scale views. The hour count remains unbounded at 24 and 48 hours.
Formatting is determined during tick generation so linked graph panels also
update correctly when axis synchronization temporarily blocks change signals.

No independent historical panning mode or navigation controls are added. The
existing trace smoothing, display reduction, and acquisition/storage paths
are retained.

## Tab order

Reg Pins is now the final main tab, immediately after Total Trace. The final
analysis tabs are ordered **ISO Display → Dial Trace → Total Trace → Reg Pins**.
Settings / Advanced > Visible Tabs uses the same order. Existing visibility
preferences remain valid because the stable setting keys are unchanged.

## Version and compatibility

`ChronoPulseVersion` is **14.2**. CMake, the application version label, Windows
executable metadata, and platform installer builders obtain the version from
that central file. The Watch Records database schema remains **49**.

This release includes the preceding v14.1 Qt UTC deprecation corrections and
the corrected ISO persistence test fixture. It does not change ISO scatter
point selection or curve calculations.

## Validation

Validated on Linux x86-64 with Qt **6.11.2** and GCC **13.3.0**:

- Full Release application and test build: passed, with no compiler warnings
  and `-Werror=deprecated-declarations` enabled.
- Complete existing CTest suite: **15 of 15 passed**.
- Targeted Qt smoke check: all seven hour ranges, elapsed labels through
  `48:00:00`, linked axes updated with signals blocked, restoration of short
  minute/second labels, and the Full Record default passed.
- Reg Pins order, Visible Tabs settings, trace reduction, ISO integration, and
  Windows IFW upgrade source-contract checks passed for version 14.2.

The native Windows/MinGW build and installer were not run in this environment.
