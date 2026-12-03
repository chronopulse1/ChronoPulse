# Radar Display naming and behavior

## Canonical product terminology

The stored-position visualization is named **Radar Display**. Its graph title
is **Radar Rate Display**. These names are used consistently by the live user
interface, exported images, PDF reports, documentation, stylesheets, and
verification messages.

## Source-code ownership

The feature is implemented by:

- `RadarDisplayWidget`, which owns the tab, summary table, tolerance display,
  image export, and graph composition;
- `RadarRatePlotWidget`, which renders the position-rate chart; and
- `RadarRateValue`, which carries each canonical position, presentation label,
  rate value, and validity state to the renderer.

`MainWindow` owns the feature through `mRadarDisplayWidget`. The report layer
uses `renderRadarDisplay()` and a radar-specific image resource. Qt object
names and stylesheet selectors use the same terminology.

## Behavior preserved by the rename

This is a terminology-only refactor. It does not change:

- stored watch-position identifiers or database schemas;
- position-set membership or Crown/Dial presentation mapping;
- rate, tolerance, DVm, Φ, or summary calculations;
- chart geometry, colors, limits, or export dimensions; or
- Windows, macOS, Linux, or Raspberry Pi platform behavior.

Vendor-owned coordinate-chart types and signal-processing terms remain
unchanged. They describe mathematical or electrical concepts, not the
ChronoPulse feature name.

