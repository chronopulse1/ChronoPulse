# ChronoPulse v14.1 Trace Decimation Accuracy Release Notes

## Summary

Dial Trace and Total Trace now use a shared full-span reduction policy that
better represents long measurements and removes the former visual imbalance
between older and recent data.

## Corrected behavior

- Every-Nth trace sampling is replaced by equal-duration, extrema-preserving
  buckets.
- Actual first, last, minimum, and maximum source samples are retained for all
  aligned metrics.
- Optional two-second smoothing is computed from chronological raw data before
  any reduction.
- Stored overnight traces are reduced incrementally through forward-only SQLite
  cursors, bounding memory use.
- Live compaction covers the complete elapsed span uniformly. A dense recent
  tail no longer makes the left side appear smoother solely because it is old.
- Rate, Beat Error, and Amplitude share one retained timestamp set in Total
  Trace; Rate and Amplitude do the same in Dial Trace.

## Data preservation

Acquired measurement rows are unchanged. The correction affects only bounded
retrieval and graph presentation. No database schema migration is required.

## Verification

`TraceDecimatorTests.cpp` and
`Tools/verify_trace_decimation_accuracy.py` protect the reducer, smoother,
streaming database path, and both widgets.
