# ChronoPulse v13.0 Source Validation

Validation performed on the updated v13.0 source tree before packaging:

- `TourbillonPolarModelTests.cpp` compiled with GCC C++17 using
  `-Wall -Wextra -Wpedantic -Werror` and passed.
- The same Qt-independent model test compiled with Clang C++17 using
  `-Wall -Wextra -Wpedantic -Werror`, AddressSanitizer, and
  UndefinedBehaviorSanitizer and passed.
- The model tests cover configuration validity, CW/CCW phase, shared
  P000/P090/P180/P270/Xv/Xp analysis, multi-revolution P000 behavior,
  chronological history, duplicate results, skipped beat ordinals, tolerated
  BPH jitter, terminal-P000 completion, read-only historical-run loading, and
  fail-closed material BPH change.
- `Tools/verify_tourbillon_polar_v13.py` passed all **94** source/UI contract
  checks. The checks cover the dual plot modes, retained history, true Xp
  footer, radial scale, theme integration, layout, position synchronization,
  typed per-record Movement Type on Watch Records, conditional Polar-tab visibility, schema-48 Polar persistence with latched timebase provenance, historical-run viewing,
  scoped multi-run deletion, lazy history/sample loading, one-hour dynamic
  rotation limits, persistence-boundary validation, historical-view Run guard,
  PDF latest/all/selected filtering, shared analysis and rendering,
  Tourbillon-only PDF behavior, and absence of generated Python
  bytecode in the source tree.
- `Tools/verify_watch_records_pdf_report.py` passed. It verifies that Watch
  Records recognizes stored Polar data, the PDF uses the shared Polar analyzer
  and renderer, Tourbillon-only reports omit inapplicable standard-position
  sections, and the report identifies the watch's current Movement Type.
- `Tools/verify_watch_records_xlsx_export.py` passed and verifies that
  spreadsheet exports carry the per-record Movement Type in both the active-watch
  information sheet and the all-watch-records summary.
- `verify_deviation_position_set.py` passed and now verifies normal-run
  Deviation selector synchronization, run-time locking, and Tourbillon Polar
  isolation in addition to centralized 3/5/6/10-position-set membership.
- `Tools/verify_deviation_correctness.py` passed, preserving the existing
  Deviation measurement-epoch, statistics, and display-model contracts.
- `MainWindow.ui` parsed successfully as XML.
- The Tourbillon source was scanned for `TODO`, `FIXME`, `HACK`, and `XXX`
  markers; none were present in the updated subsystem.
- A Qt/SQLite behavioral CTest, `TourbillonPersistenceTests`, is included. It
  exercises schema 46 -> 48 migration (via 47), Polar save/load, non-destructive
  Standard -> Tourbillon -> Standard/Tourbillon transitions, append-only Polar
  history, metadata-only summaries/lazy run loading, persistence validation including calibration/timebase invariants,
  explicit schema-47 provenance backfill behavior, one/multi-run deletion, and watch-delete cascade behavior.
- `PdfReportChartsTests` now exercises the shared Tourbillon Polar analyzer and
  renderer with a print palette so report rendering cannot silently drift from
  the live Polar implementation.

A complete Qt application build and the Qt-dependent CTests were not executed
in the packaging environment because a Qt 6.11 SDK is not installed there.
They should receive the normal clean native Windows/macOS/Linux Qt build and
CTest pass before production distribution. The critical Polar numerical core
is intentionally Qt-independent, which allows its phase, history, and shared
analysis behavior to be compiled and sanitizer-tested here.
