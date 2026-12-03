# ChronoPulse v14.1 Build Warnings and ISO Test Fix

## Changes

Four UTC timestamp conversions now pass `QTimeZone::UTC` to
`QDateTime::fromMSecsSinceEpoch`, with explicit `<QTimeZone>` includes in:

- `WatchRecords/WatchDatabase.cpp` (two conversions);
- `WatchAnalysis/WatchTraceReduction.h`; and
- `Isochronism/IsochronismWidget.cpp`.

This uses Qt's current time-zone overload while preserving UTC timestamps and
millisecond precision. The repeated warnings in the Windows log came from
compiling these shared files into several application and test targets.
Qt documents the deprecated overload and its replacement in the
[QDateTime obsolete members reference](https://doc.qt.io/qt-6/qdatetime-obsolete.html#fromMSecsSinceEpoch).

## Cause of the failed test

The original `IsochronismPersistenceTests.cpp` failed at line 303 because its
final deletion fixture deliberately submitted a capture whose first sample
arrived at 31 seconds of a 60-second target. That violates the timely-initial-
sample rule. The test correctly expected `ContinuityRejected`, but then
incorrectly expected `hasIsoData()` to return true.

`hasIsoData()` checks for stored ISO endpoints. A newly created test with only
a rejected capture has none, so returning false is correct. The test failure
made CTest return exit code 8, which stopped the Windows installer script.

## Corrected coverage

The persistence test now verifies that an empty test and a rejected late-start
capture have no reportable ISO data. It checks that the rejected test remains
active with no endpoint or curve rows.

It then saves a valid continuous capture and confirms successful promotion,
two persisted endpoints, six curve points, and `hasIsoData() == true` before
deleting the Watch Record. After deletion and reopening the database for direct
SQL inspection, all three ISO tables are checked for remaining rows. This
ensures the cascade test exercises actual child data.

`WatchDatabase.h` documents the endpoint requirement, and `Tests/README.md`
describes the corrected regression coverage.

## Compatibility

The application remains version **14.1**, and the Watch Records schema remains
**49**. The existing ISO acceptance rules, database queries, and installer test
gate are preserved.

## Validation

Verified on Linux x86-64 with Qt **6.11.2** and GCC **13.3.0**:

- Compiled the original archived persistence sources and reproduced the exact
  line-303 `database.hasIsoData(watchId, &error)` failure.
- Built the corrected application and all test targets in Release mode with
  `-Werror=deprecated-declarations` enabled.
- Ran the complete CTest suite: **15 of 15 tests passed**, including
  `IsochronismPersistenceTests`.
- Passed `Tools/verify_isochronism_test.py` and
  `Tools/verify_trace_decimation_accuracy.py`.

The native Windows/MinGW build and installer were not run in this environment.
Use the existing Windows packaging script to rebuild; it retains the complete
CTest gate before installer creation.
