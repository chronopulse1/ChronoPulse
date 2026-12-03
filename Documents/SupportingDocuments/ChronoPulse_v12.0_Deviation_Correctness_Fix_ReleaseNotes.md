# ChronoPulse v12.0 Deviation Correctness Fix Release Notes

## Summary

This update corrects Deviation lifecycle consistency after automatic
measurement resets and strengthens display-bar construction and regression
coverage.

## Corrected behavior

- Extended signal loss, audio-stream discontinuities, and material BPH changes
  now restart the complete measurement epoch rather than clearing only live
  analytics.
- Database staging, Dial Trace, Total Trace, Deviation statistics, collection
  gates, capture timing, and the overall measurement timer restart together.
- A reset failure stops the run instead of allowing live and stored Deviation
  data to represent different samples.
- Previously finalized position data remains protected until a non-empty
  replacement capture commits successfully.
- The live current marker now follows every eligible completed reading while
  histogram/statistics sampling remains limited to four readings per second.
  Live, frozen, and stored current markers therefore have the same meaning.
- A partial final display-bar group now uses its exact source-bin width instead
  of the width of a full merged group.
- Display groups crossing the mean plus/minus one-sigma boundary are split at
  source-bin resolution, preventing mixed-band counts from receiving one
  approximate color.

## Verification

The new deterministic `DeviationNumericalTests` cover exact population
statistics, invalid input rejection, negative and boundary values, forced
rebinning, histogram count conservation, current-marker independence,
material-BPH reset preflight, display aggregation, final-group width, and sigma
boundary handling.

`Tools/verify_deviation_correctness.py` enforces the cross-layer epoch contract
for every automatic-reset path. `Tools/verify_running_reset.py` was updated for
the centralized reset helper and the current loop-based Event Scope clearing
implementation.

## Compatibility and unchanged behavior

- The 12-reading initial display threshold is unchanged.
- Eligibility remains based on measurement completeness, not whether the watch
  result is stable.
- Rate and Amplitude source-bin resolutions are unchanged.
- The stored-position selector and right-side recording position remain
  independent.
- The database schema and existing finalized watch records are unchanged.
- No Windows, macOS, Linux, microphone enhancement, AGC, gain, or input-device
  selection behavior is changed.

