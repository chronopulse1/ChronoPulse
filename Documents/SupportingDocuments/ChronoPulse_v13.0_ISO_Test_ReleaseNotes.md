# ChronoPulse v13.0 ISO Test — Release Notes

## Added

- A compact ISO Display for independent continuous DU, DD, CL, CD, CR, and CU
  measurements.
- Elapsed Target controls the actual acquisition duration for each position.
- A fixed one-minute mechanical settling interval precedes every physical Live
  ISO run; settling data is excluded and 0h begins when acquisition starts.
- The first and final complete integration results automatically become the 0h
  and Nh endpoints. There is no operator-selected Phase 1/Phase 2 workflow.
- Live and stored Rate-versus-Amplitude curves, endpoint comparison, Ie, Im,
  Im*, DX Rate, DX Beat Error, DX Amplitude, and Pmax.
- Saved ISO test history with a compact Manage Tests dialog and PNG export.
- Watch Records PDF reporting for Latest, All, or explicitly Selected ISO
  tests, including 0h/Nh endpoints, complete characteristics, partial-test
  labeling, and the Rate-versus-Amplitude graph.

## Data integrity and performance

- Watch database schema remains version 49.
- One continuous staged capture carries the ISO test identity and atomically
  promotes both endpoints and the position curve when the target is reached.
- Stopping early cannot overwrite a previously completed ISO position.
- A successful repeat replaces both endpoints and the curve together.
- Curve storage uses ten-second means, avoiding a second beat-level copy of an
  overnight position trace.
- Reset is disabled during ISO measurement so the fully-wound 0h anchor cannot
  be silently moved.
- One or more selected ISO tests can be permanently deleted. Deletion is
  transactionally scoped to the active watch and removes only the selected
  tests' endpoints and curves; the Watch Record and ordinary position history
  are preserved.
- ISO history loading and deletion use named widget methods, keeping the modal
  dialog setup small and separating selection, coordination, and persistence
  responsibilities.
- Empty ISO tests are omitted from reports. Report selection is read-only and
  ISO-only reports are supported without requiring ordinary position data.
- The live display and PDF chart share one plot-data preparation module for
  position filtering, automatic ranges, decimation, and five-degree means.

## Verification

- Updated numerical and persistence coverage for the continuous-run lifecycle.
- Added checks for early-stop rejection, endpoint extraction, curve storage,
  six-position completion, scoped multi-test deletion, preservation of ordinary
  position history, schema 49, and foreign-key cascades.
- Added offscreen ISO PDF chart coverage and source-contract checks for report
  selection, database loading, endpoint/characteristic sections, and shared
  graph preparation.
