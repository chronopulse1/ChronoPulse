# ChronoPulse v12.3 Per-Position PDF Deviation and Sigma Fix

## Summary

This update corrects the PDF Deviation section so its charts describe the same
within-position distributions as the application's Deviation display.

## Corrections

- Replaced the single pooled Deviation page with one page per recorded watch
  position.
- Loaded the complete stored sample set for each position's histogram and
  sigma calculation. Display decimation is now limited to time traces.
- Reused the application's Welford population-sigma and histogram model so the
  PDF and on-screen Deviation displays have one numerical definition.
- Added average, sigma, sample count, minimum, and maximum labels to both the
  rate and amplitude charts.
- Preserved the light/dark plus-or-minus-one-sigma bar treatment used by the
  Deviation display.
- Isolated each histogram's painter state and explicitly disabled the brush
  before drawing panel borders. This prevents the amplitude panel from being
  filled by the preceding rate-chart brush.
- Renamed the overall statistics row to `StdDev of all combined positions` and
  documented that it is the population standard deviation of the equally
  weighted position means, not a within-position sample sigma.

## Verification

- Added `PdfReportChartsTests`, which renders a deterministic chart offscreen
  and guards both histogram rendering and the amplitude-background regression.
- Extended `PdfReportModelTests` with exact rate, beat-error, and amplitude
  population-standard-deviation expectations across the position means.
- Extended the PDF report source contract to require per-position full-data
  loading, sigma labeling, shared Deviation math, painter-state isolation, and
  the new overall-statistic label.
- The existing Deviation numerical tests continue to verify exact population
  sigma and count-preserving histogram behavior.
