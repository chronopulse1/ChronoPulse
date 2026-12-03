# ChronoPulse v12.3 PDF Pagination and Graph Layout Fix Release Notes

## Summary

This update corrects the PDF report pagination and graph placement defects found
in a generated all-position report.

## Corrections

- Added a centered `Page X of Y` footer to every report page.
- Reserved footer space before document pagination so page numbers cannot cover
  tables, notes, captions, or graphs.
- Corrected Radar Display sizing and centering.
- Corrected Deviation graph sizing and centering.
- Corrected Total Trace and every optional position-trace page using the same
  shared layout path.
- Removed the percentage-based image rule that allowed Qt to retain each
  1,800-pixel chart's oversized intrinsic width and clip its right side.
- Scaled each chart resource proportionally to a bounded width derived from the
  actual Letter-page printable rectangle, then placed it in a centered block.

## Failure handling and scope

If a page cannot be created or painted, PDF generation now fails cleanly and
cancels the atomic `QSaveFile` write. Report calculations, stored measurements,
database schema, chart data, and the optional-position-trace choice are
unchanged; this correction affects only PDF page layout and rendering.

## Verification

`Tools/verify_watch_records_pdf_report.py` now rejects regressions that remove
printable-width chart fitting, centered graph blocks, reserved footer geometry,
page-count rendering, or atomic cancellation after a rendering failure.
