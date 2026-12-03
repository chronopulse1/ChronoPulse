# ChronoPulse 15.4 — Power Reserve Deviation status

While a Power Reserve run was active, the Deviation tab could incorrectly say
that the current run would replace the watch's stored positional measurement.
Power Reserve uses its own history and never starts ordinary positional capture.

The live Deviation status now reads:

> Power Reserve run — live Deviation is diagnostic only and its histograms are not saved.

The message follows the latched measurement type and takes precedence over the
normal positional-recording status, including when Deviation is opened after
the run has been active for some time. Power Reserve continues saving its own
results in **Power Reserve > Test History**. Measurement calculations, database
storage and the behavior of other run types are unchanged.

The shared version file is now **15.4**, updating the application, splash and
platform packaging metadata. The Deviation and Power Reserve design documents
describe the diagnostic-only histogram behavior.

## Original Deviation-status validation (before the report update)

- The complete Release application built on Linux x86-64 with GCC 13.3 and
  Qt 6.11.2, with application and splash version definitions set to 15.4.
- Existing `DeviationNumericalTests` and `PowerReserveTests` passed.
- `Tools/verify_deviation_correctness.py` passed.
- Native Windows and macOS builds were not run for this release.

## Power Reserve PDF report update - September 14, 2026

- Added Power Reserve summaries, saved acquisition settings, status/reason,
  expected/detected reserve, coverage, gap totals, and rate/amplitude/estimated
  accumulated gain-loss plots to the Watch Records PDF report.
- Added Latest Test, All Tests, and Selected Tests choices. Power Reserve-only
  watches can export reports; final saves and history deletion refresh the
  export action. Partial/interrupted/no-signal observations remain explicitly
  unconfirmed, and confirmed reserve excludes the three-minute confirmation.
- Report charts preserve extrema, original timestamps and stored gaps. The
  accumulated-error value is read from the saved test, not reintegrated from
  reduced points. Reports do not change data or the schema-50 database.
- Removed the two unused `this` captures in `WatchDatabase.cpp` when calling
  the static `utcFromDatabase` helper. The replacement capture list is `[]`;
  this is standard C++ and does not change platform-dependent behavior.
- Retained application/package version 15.4 and the existing measurement code.

### Validation of this report update

Passed locally with GCC, C++17, `-Wall -Wextra -Wpedantic -Werror`:

- PowerReserveReportPolicyTests (new), including an 80-hour streamed history.
- TraceDecimatorTests and TraceViewportTests.
- IsochronismModelTests and TourbillonPolarModelTests.
- Cm108UsbProtocolTests.

The Qt-dependent `PowerReserveReportTests` suite was added for database reads,
history selection, partial/empty observations, escaped metadata, chart markers
and gaps, and actual PDF export (Power Reserve-only, mixed, and standard-only).
It and the existing Qt-dependent suites were **not run** for this update:
the editing environment has no Qt/CMake toolchain, and installing dependencies
was denied. The updated application has **not** been compiled on Linux, Windows,
macOS or Raspberry Pi, and the new PDF pages have **not** been visually verified.
The successful original-release build above does not validate these new changes.
An additional sanitizer attempt could not complete because LeakSanitizer could
not inspect process metadata in this environment; no sanitizer pass is claimed.

Before release, build with the existing Qt 6.11+ configuration, run CTest,
and render/review the generated PDF fixtures. See `Tests/README.md`.
