# ChronoPulse v12.2 Windows PDF Model Include Fix

Date: 2026-08-18

## Corrected

- Fixed the `ChronoPulsePdfReportModelTests` Ninja/MinGW build failure that
  reported `WatchDatabase.h: No such file or directory` while compiling
  `PositionCharacteristicCalculator.h`.
- The PDF report model test target now exposes the same `WatchRecords` and
  `WatchAnalysis` include roots as the main ChronoPulse application target.

## Design impact

This is a build-configuration correction only. It does not change report
calculations, database behavior, runtime behavior, or platform-specific source
code. The existing module-local include style remains intact, avoiding fragile
parent-directory paths in shared public headers.

## Verification

- Added `Tools/verify_pdf_report_build_contract.py` to verify the shared-header
  include contract and confirm that the Windows installer build enables the
  affected CTest target.
- The full source verification suite was rerun after the correction.
