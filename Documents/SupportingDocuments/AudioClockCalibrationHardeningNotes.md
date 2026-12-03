# Audio Clock Calibration Hardening Notes — v11.2

The corrected v11.2 calibration deliberately favors a small, auditable evidence model over a multi-gate convergence system.

## Authoritative behavior

- All accepted observations contribute from the start; there is no fixed warm-up exclusion.
- Audio progress is timestamped at the Qt buffer capture head before the buffer is drained.
- The stored sample rate comes from one robust whole-run regression.
- The authoritative allowance is the maximum of the statistical 95% interval and Internet path allowance.
- Temporal segment variation and provider-specific slope comparison remain diagnostic only.
- Operational, Precision, and Reference promotions require three consecutive accepted observations.
- Reference retains the meaningful independent-source requirement: at least two qualified canonical providers.

## Transport and integrity safeguards

- Canonical SNTP providers are pinned to one endpoint during the run.
- Re-resolution occurs only after bounded repeated failures.
- Successful provider rotation never sends an unscheduled extra request.
- Backend errors, persistent Idle/Suspended state, stopped capture, non-monotonic frame progress, and sustained gross discontinuity invalidate the run.
- Repeated UI refreshes do not rerun regression or advance grade confirmation.

## Preserved production features

- Append-only calibration history and active-record selection.
- Cross-run comparison in ppm and seconds/day.
- Recording-sidecar schema revision 4 and legacy schema compatibility.
- Windows/macOS license packaging parity.
- Existing Operational <=2.5 ppm, Precision <=1.0 ppm, and optional Reference <0.5 ppm thresholds.

## External release verification still required

Build the complete application with the supported Qt 6 SDK and run CTest plus platform smoke tests on Windows, macOS, and Linux. Exercise start/cancel/apply, endpoint failover, device removal, Idle/Suspended handling, sleep/wake, history operations, recording sidecars, playback, and shutdown during DNS/audio activity.
