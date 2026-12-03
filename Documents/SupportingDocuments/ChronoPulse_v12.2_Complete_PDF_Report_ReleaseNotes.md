# ChronoPulse v12.2 Complete PDF Report Release Notes

## Summary

This update completes the Watch Records `Export PDF Report` feature and corrects
the earlier report's missing settings, statistics, graphs, and warnings.

## Report improvements

- Added recorded BPH, lift angle, integration time, effective sample rate,
  high-pass cutoff, electrical noise filter, C-event policy, AGC, audio
  enhancements, input source, stabilization, and planned measurement duration.
- Added a per-position settings and signal-quality table. Mixed settings are
  identified rather than collapsed into a misleading single value.
- Added Overall Average, population StdDev, AvgH, AvgV, DeltaH, DeltaV,
  DeltaPeak, and AvgV - AvgH for rate, beat error, and amplitude.
- Retained Delta Rate, DVm, and Phi when the required positions are available.
- Added dedicated Radar Display, Deviation, and Total Trace pages.
- Added an optional detailed trace page for each position; the default is Off.
- Added watch notes plus missing/incomplete-position, stabilization,
  mixed-settings, legacy-metadata, and signal-quality warnings.
- Removed the hard-coded version fallback. Reports use the build version from
  `CHRONOPULSE_APP_VERSION`.

## Data correctness and compatibility

Watch database schema 46 stores immutable run context and aggregate quality
diagnostics with each position test. Schema 44 and 45 databases migrate
transactionally. Older completed tests remain usable and are clearly labeled
when historical settings are unavailable. Pending capture recovery is retained.

Existing database export/import, spreadsheet export, watch measurements, audio
processing, and platform-specific device behavior are otherwise unchanged.

## Engineering and verification

Numerical report modeling and chart rendering are separated from UI and PDF
orchestration. `PdfReportModelTests` covers the statistic matrix and warning
rules, while `Tools/verify_watch_records_pdf_report.py` checks the complete
source, schema, UI, and documentation contract. PDF output remains atomic.
