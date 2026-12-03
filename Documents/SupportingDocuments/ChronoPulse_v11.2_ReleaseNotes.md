# ChronoPulse v11.2 Release Notes

ChronoPulse v11.2 retains the established calibration grades: Operational at 2.5 ppm or less, Precision at 1.0 ppm or less, and optional Reference strictly below 0.5 ppm.

## Calibration model

- Uses accepted observations from the start of the session; no fixed sound-card warm-up is imposed.
- Uses Qt 6.11 callback-based capture and transfers cumulative frame timestamps through a fixed lock-free queue.
- Uses the larger of the statistical 95% interval and Internet path allowance as the authoritative timebase allowance.
- Shortens calibration result labels to Statistical Accuracy, Network Accuracy, Timebase Accuracy, Limiting Factor, and Rate Error Impact; Timebase Accuracy displays seconds/day first with ppm in parentheses.
- Keeps temporal segment and provider-slope analysis as clearly labeled diagnostics rather than grade blockers.
- Confirms a promotion after three consecutive accepted SNTP observations instead of long additional hold periods.
- Requires at least two qualified independent providers for optional Reference.
- Pins canonical SNTP providers and performs bounded controlled endpoint replacement.

## History and traceability

- Stores completed calibrations as append-only immutable history records.
- Supports active-record selection, deletion, detailed inspection, and JSON export.
- Compares new results with the previous active calibration in ppm and seconds/day.
- Migrates legacy single-record settings without retroactively granting v11.2 Reference.
- Uses recording-sidecar schema revision 4 while retaining revisions 1-3.

## Engineering quality

- Keeps UI, transport, estimator, policy, grade confirmation, persistence, and recording metadata responsibilities separate.
- Adds deterministic coverage for immediate evidence use, authoritative uncertainty, diagnostic-only temporal/provider analysis, provider coverage, exact grade boundaries, and three-observation confirmation.
- Preserves strict warning builds for the numerical test target.

## Fixed warm-up-policy correction

- Removes the unsupported universal 30-minute sound-card warm-up exclusion.
- Uses all accepted observations immediately while retaining temporal and cross-run diagnostics for device-specific settling.
- Keeps the application version at **11.2**.

## Audio-capture callback correction

- Replaces QIODevice ring-buffer capture with Qt 6.11's callback-based `QAudioSource` interface on Windows, macOS, and supported Linux backends.
- Keeps the soft-real-time callback allocation-free and lock-free; it only counts frames and publishes fixed-size timestamp points to a bounded SPSC queue.
- Drains and analyzes callback points on the calibration worker thread, so network/statistical work cannot fill Qt's former 250 ms application-thread ring buffer.
- Retains strict invalidation for actual backend stop/suspension, missing callbacks, malformed buffers, or callback-queue exhaustion.
- Requires Qt 6.11 or newer and keeps the application version at **11.2**.

## Configurable time providers

- Replaces the misleading single **Time server** field with a visible, editable provider list.
- Uses the first listed provider as the preferred starting provider and rotates/fails over only among the providers shown in the tab.
- Centralizes the standard Google, Cloudflare, NTP Pool, and Windows Time defaults in one configuration component; the SNTP transport no longer appends hidden hard-coded providers.
- Preserves the former single-server preference during migration and stores the complete configured provider order with new calibration history records.
- Adds **Restore Default Providers** and validates hostnames/IP addresses, duplicate provider aliases, and the 16-provider limit.
- Keeps the application version at **11.2**.

## Packaging

- The Windows Qt Installer Framework package presents the same `ChronoPulseLicenseAgreement.txt` agreement used by macOS.
- The Windows package script validates and stages the license before installer creation.
- The application version remains **11.2**.

## Custom watch parameters

- Added a **Custom** Watch Type to Watch Records.
- Added a conditional **Watch Parameters...** dialog for Rate Error, maximum Beat Error, and horizontal/vertical Amplitude ranges.
- Custom limits are stored per watch, participate in unsaved-change handling, and drive Radar Display tolerance evaluation.
- Watch database schema 44 migrates transactionally to schema 45 without altering existing records.
- Spreadsheet exports include custom tolerance values.
- The application version remains 11.2.
