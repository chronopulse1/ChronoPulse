# Deterministic tests

## v15.8p position and release-version regression tests

- `PositionNomenclatureTests.cpp` checks the complete Crown/Dial catalog,
  unique labels, normalized position lookup, horizontal-position behavior,
  all 3/5/6/10 position sets, and actual packaged SVG markers in both themes.
  Marker locations are checked against the geometry of a 3-o'clock crown
  with the named dial hour uppermost. It also cross-checks the ISO `Im`
  exclusion against the shared display catalog and verifies known DVm/Phi
  sinusoidal fits at six directions using the existing crown-angle reference.
- `IsochronismModelTests.cpp` includes independent dominant-outlier fixtures:
  `Im` must exclude CR (12H) and include CU (3H), while `Im*` includes both.
- `VersionParsingTests.cmake` validates suffixed and numeric release labels
  and rejects malformed versions. It can run without a Qt installation:
  `cmake -P Tests/VersionParsingTests.cmake`.
- `verification/verify_position_nomenclature.py` verifies the source/UI/export
  integration and physical icon geometry; it needs only Python's standard
  library.

## Windows installer kit discovery (v15.6 build correction)

Run `powershell.exe -NoProfile -ExecutionPolicy Bypass -File Tests\WindowsBuildToolsTests.ps1`
from the project root. The fixtures verify native ARM64 selection, preserved
MinGW x64 selection, explicit MSVC/x64 choices, Qt minimum version, renamed kit
directories, missing dependencies and malformed/mismatched PE headers. They do
not invoke compilers, modify installed kits or require administrator access.
They also invoke Windows `cmd.exe` with a fake `VsDevCmd.bat` to exercise paths
with spaces/metacharacters, both target architectures, Unicode environment
capture and failed setup. These Windows-only fixtures are not executed by the
Linux grammar checks.
Discovery fixtures also cover direct kit/version/bin roots, explicit-root
precedence, both MinGW import-library suffixes, qconfig whitespace/comments,
and actionable failures for old versions, wrong architectures, missing tools
and absent installations. x64 failures must suggest x64 kits; ARM64 failures
must retain the ARM64 example. These fixtures do not read real `PATH` or `QTDIR`
settings; the build driver supplies those as optional search-root hints.
For this discovery correction, the kit-selection, rejection, import-library
and PE subset was executed successfully under PowerShell 7.4.6 on Linux with
synthetic ARM64/MSVC x64/MinGW x64 kits. This does not execute Windows compiler
setup, Windows-specific path/cache checks, native builds or installation.
Cache identity tests cover the reported `GetFullPath` illegal-character failure,
case/trailing-separator equivalence and different kit/compiler/target selections.
The fixtures also cover forward-slash conversion of the reported Windows SDK
resource-compiler path and detection of old caches requiring cleanup. Run
`python Tools/verify_windows_cmake_paths.py` on any host with CMake to reproduce
the old escape error and check the corrected generated RC compiler file.

`python Tools/verify_windows_ifw_upgrade.py` also checks the Qt deployment
contract: every required module must be explicitly requested, the required-DLL
checks must use the same module list, and kit selection and architecture checks
must remain in place. This catches the previous PrintSupport deployment mismatch.
It is a source check; actual DLL/plugin deployment requires `windeployqt` on
Windows and must be followed by installation/launch testing.

The packaging script uses Ninja for both compilers and runs CTest before
creating an installer. The complete ARM64 build, runtime installation, application
launch and upgrade must still be exercised on Windows. See
`Packaging/Windows/README_Windows_IFW_Installer.md` for commands and requirements.


## Power Reserve BPH continuation (revised v15.6)

`PowerReserveBphChangeTests` exercises model boundaries and the real, unchanged
TimeGrapher detector using synthetic PCM. It verifies:

- Auto BPH changes from 28800 to 21600 and back during one observation;
- new-rate fit warmup while cumulative Deviation statistics remain intact;
- unchanged ordinary material-BPH reset semantics;
- four fresh credible beats after each change, including repeated changes;
- preservation of last beat, observation time, older points and accumulated error;
- explicit measurement gaps even when less than two seconds separates readings;
- no initial-signal false completion, isolated noise, fading/missing strokes,
  exact three-minute boundaries, late batches, and 47-hour timelines; and
- genuine interruptions remaining partial observations.

From the source root, without Qt or audio hardware:

```sh
g++ -std=c++17 -O2 -Wall -Wextra -Wpedantic -Werror -I. \
  Tests/PowerReserveBphChangeTests.cpp PowerReserve/PowerReserveModel.cpp \
  ChronoAnalytics.cpp TimeGrapher/Timegrapher.cpp TimeGrapher/Detector.cpp \
  TimeGrapher/Bph.cpp TimeGrapher/Dsp.cpp \
  -o /tmp/chronopulse_power_reserve_bph_change_tests
/tmp/chronopulse_power_reserve_bph_change_tests
python3 Tools/verify_power_reserve_bph_change.py --baseline /path/to/ChronoPulse_v15.5_prelim.zip
```

The optional `--baseline` argument compares all eight `TimeGrapher/` files
byte for byte with the attachment. Without it, the script checks host scope,
continuity, preserved non-Power-Reserve reset paths and diagnostics. These
source checks do not replace a native Qt build.

The Qt `PowerReserveTests` adds controller/persistence coverage for unchanged
run/start/last-beat identities, reused completed-beat indices after fit reset,
continuous source timestamps, preserved pre/post-change trend data with gaps,
and genuine audio failure after a BPH transition. Existing report tests remain.

Native acceptance on Windows, macOS, Linux and Raspberry Pi:

```sh
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure -R 'PowerReserve|DeviationNumerical|Isochronism|Tourbillon'
```

Start Power Reserve in Auto and exercise a weak-signal rundown. A changed BPH
must leave the run/time origin intact, warm up the new readings, and preserve
earlier curves. Confirm three minutes without qualified beats ends at the last
credible beat. Test returning ticking, manual Stop, audio disconnect, restart,
save/reload and PDF export. Repeat ordinary/ISO/Tourbillon acquisitions to check
their existing policy. Hardware and GUI acceptance is additional to synthetic
PCM, model and source tests.

## System sleep ownership (v14.5)

`SystemSleepInhibitorTests.cpp` uses a fake backend to check idempotent
acquisition/release, failed acquisition and retry, and destruction while active.
It also covers retained ownership after failed release/rollback, prevention of
resource overwrite, health-loss latching and next-run recovery.
It does not require Qt or change the test host's power policy. Run through CTest
as `ChronoPulseSystemSleepInhibitorTests`, or from the source root:

```sh
g++ -std=c++17 -Wall -Wextra -Wpedantic -Werror -I. Tests/SystemSleepInhibitorTests.cpp -o /tmp/chronopulse_sleep_tests
/tmp/chronopulse_sleep_tests
python3 Tools/verify_system_sleep_integration.py
```

Native build and power-policy acceptance steps are in
`Documents/SupportingDocuments/ChronoPulse_v14.5_ReleaseNotes.md` and the v14.4
release notes. Fake-backend
tests and source checks cannot establish real macOS, Windows or Linux sleep
behavior.

## Calibration numerical tests

`CalibrationNumericalTests.cpp` is the deterministic, network-free test program for the Internet SNTP audio-clock calibration mathematics and frame timeline. CTest registers it as `CalibrationNumericalTests`.

Coverage includes:

- endpoint-specific fixed intercepts;
- outlier rejection and robust weighting;
- bracketed audio-frame interpolation;
- Kish effective observations and Student's t degrees of freedom;
- immediate use of accepted observations with no fixed warm-up exclusion;
- Operational, Precision, and strict Reference boundaries;
- realistic low-delay and public-Internet convergence;
- authoritative `max(statistical, network)` uncertainty;
- temporal and provider-slope diagnostics that cannot block a grade;
- visible provider-list defaults, parsing, validation, alias de-duplication, and preference round-tripping;
- qualified independent-provider coverage for Reference;
- three-consecutive-observation grade confirmation;
- grade/legacy-score compatibility;
- cross-run comparison and persisted-record validation; and
- recording-sidecar revision-4 and legacy fallback behavior.

Build and run with:

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/Qt
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

The Windows, macOS, and Linux package builders run this CTest and stop before installer creation if it fails.


## macOS CM108 USB hardware-control protocol test

`Cm108UsbProtocolTests.cpp` is a hardware-free C++ contract test registered as
`Cm108UsbProtocolTests`. It protects the direct macOS control path for the known
C-Media CM108 USB input (VID `0x0D8C`, PID `0x013C`) by verifying:

- the exact VID/PID gate;
- AudioControl interface 0 and input Feature Unit 10;
- UAC1 Volume selector `0x02` and Automatic Gain Control selector `0x07`;
- `wValue` and `wIndex` request encoding;
- UAC1 class-specific request direction and range request constants; and
- little-endian signed 8.8-dB encode/decode, including negative values.

The test intentionally contains no IOKit/IOUSBHost dependency, so it runs on
Windows, macOS, and Linux. Hardware behavior is additionally checked by
`Tools/verify_macos_cm108_usb_control.py`, which validates the VID/PID-gated
non-seizing transport, immediate AGC disable/readback during endpoint binding,
and exact `GET_MIN` handling at 0% microphone gain.

## Electrical noise filter tests

`ElectricalNoiseFilterTests.cpp` exercises the optional adaptive electrical-noise
filter independently of Qt or audio hardware. CTest registers it as
`ElectricalNoiseFilterTests`.

Coverage includes:

- disabled-by-default and exact pass-through behavior while disabled;
- streaming operation with irregular audio-block sizes;
- suppression of the measured mains/electronic interference lines;
- preservation of a nearby non-target tone;
- sample-rate-independent behavior from 44.1 through 384 kHz; and
- exact pass-through restoration after the filter is switched off.

The same build and CTest commands above run this test.

`verification/verify_electrical_noise_filter_integration.py` complements the
DSP test with source-level checks for the Misc-tab placement, Off default,
persistent-setting wiring, raw-WAV ordering, and shared analysis integration.

`verification/verify_windows_enhancements_control.py` checks Windows endpoint
identity propagation, APO-based capability discovery, dual-store writes,
same-device selection preservation, read-only AGC/effects behavior during
manual input selection, Live-start ownership of automatic processing-state
writes, and the absence of the stale delayed readback path that could reverse a
successful selection.

## Watch Records PDF report contract

`Tools/verify_watch_records_pdf_report.py` checks the consolidated file-action
order, PDF button lifecycle rules, schema-46 run-context storage, application
version wiring, CMake integration, complete report sections/statistics/graphs,
atomic output, the dedicated cover page and logo fallback, display-only trace
decimation, printable-width chart fitting, centered graph blocks, numbered
footers, the first-heading cover pagination anchor, rejection of the unreliable
outer-cover break, and the accompanying design and release documentation.

`PdfReportModelTests.cpp` is the deterministic report-policy test registered as
`PdfReportModelTests`. It verifies all statistic families for rate, beat error,
and amplitude, including exact population standard deviations across position
means; horizontal/vertical grouping; Delta Rate; expected-position
coverage; incomplete-run and stabilization warnings; and legacy metadata
handling without constructing a PDF or application window. It also verifies
that peak-only off-grid-noise and robust-fit rejection counts remain quality
table diagnostics instead of producing report-level warnings.

`PdfReportChartsTests.cpp` is registered as `PdfReportChartsTests` and renders a
deterministic per-position Deviation chart with Qt's offscreen platform. It
verifies that both rate and amplitude histogram bars are painted and that the
amplitude panel retains a white background instead of inheriting the rate-bar
brush. It also verifies that the PDF and live Radar displays share one
absolute-rate geometry model, including watch-tolerance limits, guide rings,
trace smoothing, and a known position marker location.

`Tools/verify_watch_database_schema46.py` exercises the 45-to-46 column upgrade,
versioned metadata round-trip, transactional quality-aggregate formula, and
staged-sample promotion in an in-memory SQLite fixture.

## Deviation numerical and lifecycle tests

`DeviationNumericalTests.cpp` is a Qt-independent test of Deviation's exact
statistics, histogram storage, current marker, material-BPH preflight, and
display-bar construction. CTest registers it as `DeviationNumericalTests`.

Coverage includes:

- exact minimum, maximum, arithmetic mean, and population sigma;
- negative values, exact bin boundaries, NaN, and infinity;
- count-preserving rebinning under extreme outliers;
- complete-window/rate-warming/amplitude admission gates;
- current-marker updates that do not change 4 Hz histogram statistics;
- material-BPH reset preflight;
- display-bar count conservation;
- one uniform displayed width across every histogram group, including the
  partial final group; and
- count-preserving in/out-of-sigma coloring.

`Tools/verify_deviation_correctness.py` complements the numerical test with the
source-level contract that manual Reset, extended signal loss, audio
discontinuities, and material BPH changes all use the synchronized
measurement-epoch helper. It also verifies safe failure handling and that the
current marker is updated before the 250 ms histogram cadence gate.

## Splash focus-handoff contract

`Tools/verify_splash_focus_handoff.py` checks the cross-platform startup order
without requiring a graphical desktop. It verifies that the video splash is
dismissed before the main window is shown, the main window is not prematurely
mapped behind the always-on-top splash, maximized state is preserved, immediate
and first-event-loop activation requests are present, focus handoff precedes
`DeferredInit`, and the implementation does not add a Windows-only foreground
override.

## Tourbillon Polar model (v13.0)

`TourbillonPolarModelTests.cpp` exercises the Qt-independent mechanical cage
phase model introduced in v13.0. It verifies 28,800/21,600 BPH phase mapping,
CW/CCW behavior, cardinal/overall averages, exact mechanical completion, and
fail-closed behavior after a material BPH change. The CMake target is
`ChronoPulseTourbillonPolarModelTests` and is registered with CTest when
`BUILD_TESTING` is enabled.


## Tourbillon v13.0 tests

- `TourbillonPolarModelTests.cpp` verifies the Qt-independent beat-derived cage
  phase, CW/CCW behavior, exact mechanical completion, history, angular bins,
  P000/P090/P180/P270/Xv/Xp calculations, read-only historical-run loading, and
  the period-dependent one-hour rotation-count limits.
- `TourbillonPersistenceTests.cpp` is a Qt Core/Sql integration test covering
  schema 46 -> 49 migration (via schemas 47 and 48), typed per-watch Movement Type persistence,
  Tourbillon -> Standard -> Tourbillon history preservation, append-only Polar
  runs, schema-47-to-48 timebase-provenance migration, exact effective-rate
  persistence, metadata-only history summaries/lazy run loading, database-boundary
  validation, explicit one/multi-run deletion, sample cascades, and cascade
  deletion when the watch record is intentionally deleted.
- `PdfReportChartsTests.cpp` exercises the shared Tourbillon Polar renderer and
  the Isochronism report renderer/shared plot-data preparation used by the live
  display and PDF output.

## Isochronism tests

- `IsochronismModelTests.cpp` is a Qt-independent contract test for the 0h-Nh
  sign convention, per-position ISO, NIHS `Im`, all-position `Im*`, `Ie`, DX
  rate/beat error/amplitude, Pmax, partial progress, repeated positions, and
  invalid values. It also verifies the timely-0h, fresh-Nh, minimum-count, and
  maximum-gap rules used to accept a continuous ISO capture.
- `IsochronismCurveAggregatorTests.cpp` verifies fixed ten-second acquisition
  buckets, minimum bucket population, independent median/MAD metric gates,
  rejection of an isolated doubled-rate value, and retention of a consistently
  high absolute watch rate.
- `IsochronismPersistenceTests.cpp` is a Qt Core/SQL integration test for schema
  49, early-stop rejection, continuous 0h/Nh endpoint extraction, atomic
  staged-capture promotion, robust curve points, late-initial-sample,
  stale-endpoint and internal-gap rejection, empty/rejected-test data presence,
  completed characteristic reconstruction, watch-scoped one/multi-
  test deletion, endpoint/curve cascades, preservation of ordinary position
  history, and watch-delete cascade with verified endpoint/curve rows present
  before deletion and absent after reopening the database.

v14.3 adds ISO invalidation cases to `IsochronismPersistenceTests`: before/at/
after-target rejection, forced finalization failure followed by database reopen
and retry, retention of the first reason and prior ISO data, diagnostic trace
preservation, and rejection of invalidation requests for ordinary captures.

## Trace reduction tests

`TraceDecimatorTests.cpp` protects the common Dial Trace and Total Trace display
pipeline. It verifies equal-duration buckets, first/last and all-metric extrema,
irregular timestamps, repeated full-span compaction, aligned graph vectors,
streaming database selection, and centered two-second physical-time smoothing.
The reducer retains real source samples; it does not manufacture interpolated
or averaged decimation points.

The streaming case and `PowerReserveReportPolicyTests` both instantiate the
bucket lambda that previously failed with MSVC C3493. The aligned-vector case
also instantiates the value lambda with a two-metric array bound. Both bounds
now have static storage, avoiding MSVC's local-constant capture issue. The
streaming fixture explicitly converts its small integer timestamps to the
reducer's floating-point time parameters to avoid C4244 conversion warnings.
For a focused check in an existing configured build (replace `build` with its
actual path):

```bash
cmake --build build --config Release --target ChronoPulseTraceDecimatorTests ChronoPulsePowerReserveReportPolicyTests
ctest --test-dir build -C Release --output-on-failure -R "^(TraceDecimatorTests|PowerReserveReportPolicyTests)$"
```

## Visible Tabs settings tests

- `VisibleTabsSettingsTests.cpp` is registered as `VisibleTabsSettingsTests`.
  It checks ordered option construction, visible-by-default state, signal-safe
  programmatic restoration, stable checkbox/button object names, Show All
  delegation, and disabling/re-enabling editing around a measurement run.
- `Tools/verify_visible_tabs_settings.py` complements the widget test with the
  MainWindow integration contract: exact requested mappings, placement after
  Positions, global persistence with visible defaults, page-preserving tab
  hiding, run-state locks, and continued Movement-Type ownership of Polar.

## Power Reserve PDF report tests

`PowerReserveRecordAccessTests` is Qt-independent and exercises the state used
by MainWindow to coordinate report availability with host shutdown and final
saves. It covers both completion orders, startup before audio, intermediate
checkpoints, duplicate notifications, consecutive observations, failed
saves/retries, and host runs with no Power Reserve data. It verifies that records
stay locked until safe and that stored history refreshes once after completion.

From the project root:

```bash
g++ -std=c++17 -O2 -Wall -Wextra -Wpedantic -Werror -I. Tests/PowerReserveRecordAccessTests.cpp -o /tmp/chronopulse_power_reserve_record_access_tests
/tmp/chronopulse_power_reserve_record_access_tests
```

`PowerReserveReportPolicyTests` is Qt-independent and checks that only a
Completed observation with the full three-minute confirmation can supply a
detected reserve. It covers partial/no-initial-signal and inconsistent states,
64-bit 80-hour histories, measurement-coverage denominators, extrema retention,
negative stored accumulated error and bounded, streamed gap separators.

From the project root, it can be run without Qt or CMake:

```bash
g++ -std=c++17 -O2 -Wall -Wextra -Wpedantic -Werror -I. Tests/PowerReserveReportPolicyTests.cpp -o /tmp/chronopulse_power_reserve_report_policy_tests
/tmp/chronopulse_power_reserve_report_policy_tests
```

`PowerReserveReportTests` requires Qt Core/Widgets/Sql/PrintSupport and exercises
the real SQLite loader and PDF exporter. It covers Latest/All/Selected history,
chronological ordering, duplicate/stale selections, cross-watch ownership,
fractional expected hours, escaped metadata/reasons, negative accumulated error,
gap line breaks, red-marker suppression for partial observations, Power
Reserve-only PDFs, no-signal observations, mixed positional/Power Reserve
reports, and ordinary-position-only reports. It uses only synthetic test data.

Build with the project's supported Qt 6.11+ setup and run the full suite before
release. For the focused checks:

```bash
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure -R 'PowerReserve|PdfReport|CustomWatchParameters|IsochronismPersistence|TourbillonPersistence'
```

To retain PDF fixtures for visual review on Linux/macOS (use the executable
under `build/Release` on multi-configuration builds):

```bash
QT_QPA_PLATFORM=offscreen ./build/ChronoPulsePowerReserveReportTests /tmp/chronopulse_pdf_fixtures
pdftoppm -scale-to 1400 -png /tmp/chronopulse_pdf_fixtures/all_tests.pdf /tmp/chronopulse_pdf_fixtures/all_tests
```

Review every generated fixture, including the completed, partial, no-initial-
ticking, mixed, and standard-only cases. Check page numbers, section breaks,
tables, axis units and labels, gap visibility, expected/confirmed markers and
long metadata wrapping. When `pdftotext` is installed, the integration test also
checks the actual PDF text; otherwise it still tests the HTML content and PDF
creation. The test logs whether extracted-text checks are enabled or skipped;
use `ctest -V -R '^PowerReserveReportTests$'` to see that message for a passing
test too. A Windows pass without `pdftotext` does not include those assertions.
On Windows, set `QT_QPA_PLATFORM=offscreen` using the shell's normal
environment-variable syntax.

The September 15 v15.5 test correction requests UTF-8 output and normalizes
extracted text using Unicode NFKC followed by whitespace folding. Fonts can
encode `fi` as one ligature, and PDF line wrapping can split `Not confirmed`
across lines. These representation differences must not be mistaken for a
confirmed observation. Normalization preserves the required words and negation;
missing labels still fail with an extracted-text diagnostic. An installed
extractor returning an empty result now fails instead of skipping assertions.
The synthetic normalization cases run even when `pdftotext` is absent. They
cover ligatures, newlines, nonbreaking spaces, empty text and negative cases
that must never become a `Not confirmed` label.

To rebuild and rerun only this test from an existing Pi/Linux build directory:

```bash
cmake --build . --target ChronoPulsePowerReserveReportTests -j2
ctest -R '^PowerReserveReportTests$' --output-on-failure -V
```

If it still fails, retain the fixtures using the executable command above and
inspect `latest_partial.pdf`. The original Pi PDF was not available when this
correction was made, so its exact extracted characters were not verified.

For the v15.5 UI acceptance check, use a watch with no ordinary position,
Tourbillon or ISO data. Finish or interrupt its first Power Reserve observation
and verify that PDF export becomes available without reopening the record.
With a deliberately delayed final save, export and record mutation must remain
locked until the save succeeds. A failed save must retain the lock through retry.
Also exercise Latest/All/Selected for every available history family and cancel
each selection dialog; cancellation must stop before the destination dialog.

The v15.4 report update and v15.5 cleanup were authored without an available
Qt/CMake toolchain. The v15.5 record-access and report-policy tests and the two
existing PDF source/build-contract checks passed locally. The access test uses
the production state policy but does not exercise the Qt event loop or widgets.
Native build, Qt integration tests, and rendered-page verification remain
required; see `ChronoPulse_v15.5_ReleaseNotes.md`.
