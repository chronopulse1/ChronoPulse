# ChronoPulse v12.2 Windows PDF Model CTest Fix

Date: 2026-08-18

## Corrected

- Corrected the legacy-data warning text exercised by
  `PdfReportModelTests`. The report model now explicitly identifies position
  tests without stored run metadata as legacy position tests.
- This aligns the generated PDF warning with the established report design
  document and the deterministic C++ test expectation.

## Verification

- Strengthened `Tools/verify_watch_records_pdf_report.py` to require the exact
  legacy-metadata warning contract instead of accepting an unrelated use of
  the word `legacy` elsewhere in the model.
- No calculations, database schema, capture behavior, or platform-specific
  source code changed.
