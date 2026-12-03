# Calibration Status and Quality Spacing Fix

## Purpose

The calibration status panel previously occupied vertical space in the
Calibration Results column. On platforms with taller native fonts, the colored
Calibration Quality badge could extend too close to the stored-calibration
heading below it.

## Layout changes

- The `Ready to calibrate` / active calibration status panel now appears in the
  setup column immediately above the Start, Finish & Apply, and Cancel buttons.
- The results column title is now `Calibration Results`.
- The Calibration Quality row reserves additional height for its themed border
  and padding.
- An explicit gap separates the quality badge from the stored-calibration
  heading.

The status label retains the same object name and dynamic running-state
property, so dark/light theme styling and the green running indication continue
to work without duplicating style rules.
