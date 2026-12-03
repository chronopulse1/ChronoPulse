# ChronoPulse v12.2 Radar Display terminology update

Date: 2026-08-18

## Updated names

- The analysis tab is now **Radar Display**.
- The chart heading is now **Radar Rate Display**.
- Image export now defaults to `Radar_Display.png`.
- PDF report headings and chart resources use Radar Display terminology.

## Source and documentation consistency

- Renamed the display and chart source files, C++ classes, value type, members,
  local variables, Qt object names, stylesheet selectors, report functions,
  tests, and build-system entries.
- Updated supporting Markdown documents, the software-architecture document,
  the user manual, the DVm/Φ technical note, and their maintained PDF copies.
- Added a focused regression verifier to prevent stale feature terminology or
  old feature filenames from returning.

## Functional impact

This update changes names only. Calculations, stored data, database schemas,
position behavior, report values, and platform-specific implementations are
unchanged.

