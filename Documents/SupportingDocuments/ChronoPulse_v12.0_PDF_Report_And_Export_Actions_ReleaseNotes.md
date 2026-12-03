# ChronoPulse v12.0 PDF Report and Export Actions Release Notes

## Summary

This update adds a printable all-position PDF report for the active watch and consolidates the Watch Records file actions into one upper action row.

## User-visible changes

- `Export Database` and `Import Database` remain first in the upper Watch Records heading row.
- `Export Spreadsheet` now appears immediately after `Import Database`.
- The new `Export PDF Report` action appears immediately after `Export Spreadsheet`.
- The Stored Test Data by Position heading is no longer occupied by an export button.
- PDF export is available only when the database is open, a watch is active, completed position data exists, no test is running, and no other file action is executing.

## PDF report

The report includes watch identity and notes, cumulative results for every stored position, full-data overall statistics, DVm/Phi when calculable, and overlaid rate-error, beat-error, and amplitude traces. Repeated captures of one position are combined with sample-count weighting.

Dense traces may be decimated for display only. Report tables and calculations continue to use the complete stored dataset. PDF output is committed atomically so a failed export does not leave a partial destination file.

## Compatibility and unchanged behavior

- Existing SQLite database export/import behavior is unchanged.
- Existing active-watch/all-watch XLSX export behavior is unchanged.
- No database schema or stored watch data is changed.
- No Windows, macOS, Linux, audio-capture, enhancement, AGC, or input-device selection code is modified by this feature.

## Engineering notes

PDF creation is isolated in `WatchRecordsPdfReportExporter`; the widget contains only UI orchestration. One centralized helper owns all four file-action enablement states. The focused static contract is `Tools/verify_watch_records_pdf_report.py`.
