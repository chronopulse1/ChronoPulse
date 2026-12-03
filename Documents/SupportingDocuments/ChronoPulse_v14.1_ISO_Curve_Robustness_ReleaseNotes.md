# ChronoPulse v14.1 ISO Curve Robustness Release Notes

## Summary

ChronoPulse v14.1 hardens continuous ISO acquisition against isolated detector
outliers and incomplete synchronized timelines without hiding a watch that is
consistently fast or slow.

## Corrected behavior

- ISO source rows are accepted only while the detector currently confirms
  synchronization.
- The live curve no longer samples one instantaneous GUI value every ten
  seconds. Every complete accepted result contributes to a fixed ten-second
  bucket.
- A bucket requires at least five results. Rate, Beat Error, and Amplitude use
  independent median/MAD gates before their retained values are averaged.
- No absolute Rate threshold is imposed. A stable +50 s/day watch is retained;
  a lone doubled-rate reading in a +25 s/day bucket is rejected from that
  bucket's Rate mean.
- Database promotion uses the same aggregator as the live curve.
- 0h/Nh promotion now requires a timely first result, a fresh final result, at
  least five accepted results, adequate observed span, and no accepted-sample
  gap above ten seconds.
- A stopped-early or continuity-rejected capture remains available as the
  ordinary position trace but cannot replace previously valid ISO endpoints or
  curve samples.
- Over-budget plot data uses stable physical-amplitude buckets and retains
  actual Rate minimum, maximum, and median representatives. A recorded legacy
  outlier therefore cannot blink with successive redraws.

## Deliberate exclusion

Automatic event-timeline phase-step detection and window removal are not part
of this release. The anomaly had not reproduced across machines, and excluding
a guessed interval could erase legitimate movement behavior. This release uses
the lower-risk synchronized-sample, robust aggregation, continuity, and stable
display protections.

## Verification

`IsochronismCurveAggregatorTests`, `IsochronismModelTests`,
`IsochronismPersistenceTests`, `PdfReportChartsTests`, and
`Tools/verify_isochronism_test.py` cover the numerical and integration
contracts.

## Compatibility

The Watch Records schema remains version 49. No migration is required, and
existing ISO tests remain readable and reportable.
