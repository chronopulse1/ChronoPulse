# Designer-Based Calibration Interfaces

ChronoPulse calibration interfaces are defined in Qt Designer `.ui` files.

## Files

- `AudioCalibrationWidget.ui` defines the complete Internet calibration page.
- `PlaybackCalibrationWidget.ui` defines the complete read-only playback
  calibration page.
- `MainWindow.ui` defines the nested **Live Setup / Playback Calibration** and
  **Input Setup / Calibration** tab containers.

The corresponding C++ classes contain only behavior and state presentation.
They do not construct frames, labels, controls, tab pages, or layouts.

## Layout rules

- All margins, spacing, row heights, stretch factors, word wrapping, and size
  policies are maintained in Designer.
- The calibration page uses a Designer-owned scroll area so reduced-height windows scroll instead of compressing or overlapping results.
- The calibration status panel remains above the calibration buttons.
- The Calibration Quality row has sufficient height and a fixed gap separates
  it from the stored-calibration summary.
- Playback Calibration uses a scroll area so narrow windows scroll instead of
  overlapping values.
- Theme selectors continue to use `AudioClockCalibrationPage`,
  `PlaybackCalibrationPage`, and the existing result-label object names.

## Runtime responsibilities

C++ is limited to:

- connecting intent signals,
- loading preferences and results,
- formatting values,
- enabling or disabling controls,
- setting status/quality dynamic properties, and
- hiding the Playback Calibration tab outside Playback mode.

Runtime layout construction or reparenting of these pages is intentionally
prohibited.

## Generated-UI access policy

`AudioCalibrationWidget` and `PlaybackCalibrationWidget` access Designer-owned
controls directly through their generated `Ui` objects. They do not cache a
parallel set of `QPointer` aliases. This leaves one authoritative control name
and one ownership path for every widget.
