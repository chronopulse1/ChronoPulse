# ChronoPulse v11.1.2 Release Notes

## Calibration code-quality and compatibility cleanup

Version 11.1.2 implements the six cleanup items identified during the v11.1.1
review. The user-facing calibration policy and numerical estimator behavior are
unchanged: Operational remains <=2.5 ppm, Precision remains <=1.0 ppm, and the
optional Reference grade remains strictly below 0.5 ppm.

### 1. Estimator decomposition

`AudioClockCalibrationEstimator::calculate()` is now a short coordinator.
Observation preparation, delay weighting, endpoint-intercept regression, Huber
reweighting, effective sample size, statistical interval, Internet-path
allowance, grade assessment, and next-grade projection are separate named
helpers. The deterministic numerical tests protect the existing results.

### 2. Calibration-widget decomposition

`AudioCalibrationWidget::updateUi()` now delegates selection, controls, session
results, uncertainty, grade progress, stored results, and saved-result summaries
to focused helper methods. The Designer file continues to own all layout and
widget geometry.

### 3. Split policy, presentation, serialization, and units

The former `AudioCalibrationQuality.h` monolith has been removed and replaced by:

- `AudioCalibrationPolicy` for thresholds and assessment;
- `AudioCalibrationPresentation` for user-facing names and policy-derived text;
- `AudioCalibrationSerialization` for stable grade tokens and legacy score
  compatibility; and
- `AudioCalibrationUnits` for ppm, fractional-rate, and seconds/day conversions.

### 4. Named assessment input

The old multi-argument assessment call has been replaced by
`AudioCalibrationPolicy::AssessmentInput`. Named fields make it substantially
harder to swap adjacent counts, time spans, RTT values, or uncertainty values.

### 5. Explicit grade is authoritative

The 0-100 score remains for compatibility, but it can no longer contradict the
explicit grade:

| Explicit grade | Serialized compatibility-score band |
|---|---:|
| Collecting | 0-59 |
| Operational | 60-79 |
| Precision | 80-94 |
| Reference | 95-100 |

Stored calibrations are reassessed under the current policy and normalized when
saved. Recording sidecar schema revision 3 adds
`calibration_quality_grade`. Playback prefers that explicit grade and repairs a
stale score. Revision-1 and revision-2 sidecars remain readable through the
legacy score fallback.

### 6. One source for conversions and requirements

The seconds/day conversion, sample-rate ppm conversion, and calibration grade
requirements now have one implementation source. Runtime guidance and tooltips
are generated from policy values instead of repeating threshold text in the
Designer file or controller.

## Verification additions

The deterministic test suite now verifies:

- exact Operational, Precision, and strict Reference boundaries;
- shared ppm-to-seconds/day and sample-rate conversions;
- grade/score compatibility-band normalization;
- revision-3 sidecar explicit-grade precedence;
- revision-1/revision-2 score fallback;
- preservation of the existing regression, robust weighting, effective sample
  size, and Internet-path convergence behavior; and
- the refactored estimator and widget coordinator boundaries through source
  verification.

A full Qt build and CTest run remains required on a development machine with the
Qt 6 SDK before producing installers.
