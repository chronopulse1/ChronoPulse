# ChronoPulse 15.5 — Power Reserve report completion and cleanup

Version 15.5 includes the Power Reserve PDF report and the two unused lambda
capture fixes from the 15.4 report update. It corrects report availability after
a completed or interrupted Power Reserve observation and simplifies the report
and selection code.

## Save completion and host shutdown

The final database save and audio shutdown can finish in either order.
Previously, the history refresh ran only from the Power Reserve controller's
change notification. If the save finished while the host was still active,
shutdown could leave the report-availability cache stale. For a watch containing
only Power Reserve data, the PDF action could remain unavailable until the
record was refreshed or reopened.

`MainWindow::UpdatePowerReserveRecordAccess` now handles both controller changes
and host UI transitions. A small Qt-independent `RecordAccessState` retains the
pending history refresh until the run, host and all pending saves have finished.
Failed saves keep Watch Records locked through an explicit retry. The stored
history refreshes before report export is enabled, once per finished observation;
repeated callbacks do not repeatedly reload history. Ordinary host activity does
not schedule a Power Reserve history refresh.

The stop-mode path uses the same access helper instead of independently
unlocking Watch Records.

## Report and UI structure

- Power Reserve HTML assembly now calls separate helpers for the saved summary,
  acquisition settings and trend page. Duration, difference and accumulated-error
  formatting remain separate from page assembly.
- Power Reserve chart rendering now separates axis limits, axes, curves, reserve
  markers, panel composition and the legend. Metric descriptors pair each saved
  value with its label and minimum vertical span; the three panels retain their
  previous dimensions, scale calculations, colors and gap behavior.
- Watch Records separates the detail dialog and each history-selection flow
  from the PDF export action. The Power Reserve selector has dedicated table
  construction and checked-ID helpers. All histories still default to Latest;
  cancellation stops export before asking for a destination.

Database schema 50, measurement calculations, stop confirmation, stored data and
the report's fields/units are unchanged. `ChronoPulseVersion` is now **15.5**;
CMake, splash/application labels and platform packaging derive their versions
from that file. Existing 15.4 metadata in historical measurements remains 15.4.

## Validation

Executed for this update:

- `PowerReserveRecordAccessTests`, compiled as C++17 with GCC and
  `-Wall -Wextra -Wpedantic -Werror`: passed. Covers save-before-shutdown,
  shutdown-before-save, startup before audio, intermediate saves, repeated
  notifications, consecutive observations, failure/retry and ordinary host runs.
- `PowerReserveReportPolicyTests`: passed, including confirmation boundaries,
  partial observations, coverage, gaps and a streamed 80-hour history.
- `Tools/verify_watch_records_pdf_report.py`: passed.
- `Tools/verify_pdf_report_build_contract.py`: passed.

The new state tests exercise the actual policy used by MainWindow. They do not
instantiate the Qt event loop, audio worker or Watch Records widget. The editing
environment has no Qt/CMake toolchain, so the updated application, Qt-dependent
tests and rendered PDF layout have **not** been verified here. Earlier 15.4
build results do not validate this release.

Before distributing native installers, build with the supported Qt 6.11+
configuration, run CTest, and review the completed/partial/no-signal/mixed PDF
fixtures described in `Tests/README.md`. Also confirm that the PDF action becomes
available immediately after the first Power Reserve observation for a watch,
without reopening its record, and remains unavailable during a pending/failed
save.

The supporting design notes and test instructions are updated. The bundled
Word/PDF manuals remain their existing editions.

## PDF text-test correction — September 15, 2026

A reported Pi 5 failure, `PDF incorrectly confirms partial observation`, comes
from a raw substring search in `PowerReserveReportTests`, after its model,
selection, HTML and chart assertions have passed. It means the extracted PDF
text did not contain the exact text `Not confirmed`; it is not a direct
failure of the stop-confirmation policy. Font ligatures and line wrapping can
cause that search to reject the correct label. Windows can pass while skipping
these optional assertions when `pdftotext` is absent.

The test now requests UTF-8 extraction and applies Unicode compatibility
normalization (NFKC) plus whitespace folding before comparing report text. It
still requires the same partial-observation wording. Added cases cover ligatures,
wrapped labels, nonbreaking spaces, empty content and negative examples that
must not normalize into the required label. These cases run on all platforms,
including when the optional extractor is missing.

The test explicitly logs enabled/skipped extraction checks. An installed
extractor that returns no content fails, and missing labels include a bounded
text excerpt for diagnosis. Application/report code, measurement policy,
database schema and version 15.5 are unchanged by this correction.

Python fixture checks using Unicode NFKC and whitespace folding reproduced the raw
comparison failure and preserved all expected positive and negative examples.
Both existing PDF source/build-contract checks passed. These checks do not
execute the new Qt normalization cases: the editing environment still has no
Qt/CMake toolchain. The original Pi PDF was unavailable, so the exact extraction
difference and the native Pi test result still require confirmation. See
`Tests/README.md` for a focused rebuild/rerun and fixture-retention instructions.
