# ChronoPulse v12.3 PDF Radar Display Parity Fix

## Correction

The PDF Radar Rate Display now plots the same absolute position rates as the
application Radar Rate Display. It uses the selected watch's resolved built-in
or custom tolerance profile, the same expected-position order, zero reference,
watch-type rate-limit rings, acceptable band, overflow mapping, and smoothed
trace geometry.

Previously, the PDF independently normalized every point around the overall mean.
That changed the apparent shape and scale even though its underlying
position averages were correct. The report-only mean-normalized calculation has
been removed.

## Design and verification

- A shared `RadarRatePlotGeometry` module now owns radius mapping, guide-ring
  values and labels, and complete/incomplete trace construction.
- The live widget and PDF renderer both consume that module; their colors and
  page layout may differ, but their plotted geometry cannot use separate math.
- Regression tests verify exact -5 to +15 s/day radius values, guide rings,
  smoothing behavior, PDF tolerance rings, and a known DU marker location.
- Static verification rejects the old mean-normalized formula and confirms the
  exporter supplies the stored watch profile and expected positions.
