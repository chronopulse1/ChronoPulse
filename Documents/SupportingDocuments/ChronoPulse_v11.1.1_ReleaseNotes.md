# ChronoPulse v11.1.1 Release Notes

## Sound-card calibration grades

Version 11.1.1 replaces the former 0.25 ppm Good gate with explicit maturity grades tied to the practical effect on absolute watch Rate Error:

| Grade | Overall timebase allowance | Maximum Rate Error contribution | Minimum span | Minimum effective observations |
|---|---:|---:|---:|---:|
| Operational | <=2.5 ppm | <=0.2160 s/day | 2 hours | 30 |
| Precision | <=1.0 ppm | <=0.0864 s/day | 4 hours | 60 |
| Reference (optional) | <0.5 ppm | <0.0432 s/day | 8 hours | 120 |

Precision is the normal recommended completion point. Reference is optional. Exactly 0.500 ppm remains Precision.

The 0–100 quality score is retained for database and recording-sidecar compatibility, but explicit grade requirements now determine whether a result can be applied and how it is presented.

## Calibration workflow and diagnostics

- Operational results can be applied after a confirmation.
- Precision results can be applied directly or allowed to continue toward optional Reference.
- Reference results are identified as the highest optional grade.
- The calibration page now shows the maximum Rate Error contribution from the timebase allowance.
- The page identifies the condition limiting the next grade.
- When the statistical fit permits a meaningful projection, it estimates the total elapsed time and remaining time to the next grade.
- Stored v11.1 calibrations are reassessed under the v11.1.1 grade policy when loaded.

## SNTP scheduling fix

Server rotation no longer resolves and queries the next endpoint immediately after every fourth successful observation. Rotation now selects the endpoint for the next scheduled timer tick. This restores the documented polling cadence and removes approximately 33% excess steady-state requests seen with the former rotation path.

## Numerical and compatibility verification

The deterministic calibration test suite now covers:

- exact 2.500, 1.000, 0.500, and 0.499 ppm grade boundaries;
- low-latency progression to Precision and Reference;
- realistic 50–55 ms Internet paths and next-grade projections;
- endpoint-specific intercepts;
- robust handling of network outliers;
- audio-frame interpolation under bursty delivery; and
- Kish effective observation count in statistical degrees of freedom.

The persistence JSON remains format version 1 and adds optional fields. Older records remain readable by v11.1.1, while older readers can ignore the added fields.

## Deferred estimator enhancements

This maintenance release does not add split-run temporal-stability scoring, pinned endpoint sets, endpoint-slope agreement, temperature characterization, or calibration history. Those changes require broader repeatability validation and remain candidates for a later feature release.
