<img src="Icons/ChronoPulse_master_256x256_transparent.png" alt="ChronoPulse logo" width="96">

# ChronoPulse

**Mechanical watch timing, acoustic diagnostics, and long-duration analysis.**

**Version 15.9** · C++17 / Qt 6.11+ · Windows, macOS, Linux, and Raspberry Pi

ChronoPulse turns a suitable audio input into a mechanical-watch analysis workstation. Measure rate, beat error, and balance amplitude; inspect individual escapement events; compare watch positions; and follow changes through a complete winding cycle. Live input, WAV playback, and a built-in movement simulator use the same detection and analysis pipeline.

[Features](#features) · [Displays](#displays) · [Getting started](#getting-started) · [Build from source](#build-from-source) · [Documentation](#documentation)

## Features

- **Timing measurements:** rate in seconds/day, beat error in milliseconds, and amplitude in degrees, with automatic or manual BPH and a movement-specific lift angle.
- **Flexible acquisition:** live microphone input, recorded-audio playback, and configurable acoustic simulation with movement archetypes.
- **Position analysis:** 3-, 5-, 6-, and 10-position sets, Crown or Dial labels, stored position statistics, built-in tolerance profiles, and custom watch limits.
- **Specialized tests:** tourbillon cage-phase analysis, continuous isochronism measurements, and power-reserve observation with saved test histories.
- **Signal inspection:** synchronized A/C event markers, Tic/Toc comparisons, waveform history, raw and processed signal views, and optional electrical-noise rejection.
- **Repeatable records:** local SQLite storage, database export/import, Excel-compatible workbooks, PDF reports, PNG images, WAV recordings, and recording-specific calibration sidecars.
- **Configurable workspace:** dark and light themes, a resizable interface, selectable visible tabs, audio monitoring or beat-tone output, and per-tab parameter defaults.

## Displays

| View | What it shows |
| --- | --- |
| **Rate/Event** | A timegrapher-style Tic/Toc timing sweep alongside the event envelope, trigger threshold, A/C markers, and A-to-A / A-to-C timing. |
| **Advanced Event Scope 1** | A selected A/C event packet with selectable recent packet history. |
| **Advanced Event Scope 2** | Separate Tic/Toc packets with raw and aligned waveform averages. |
| **Beat Scope** | Tic, Toc, and full-period views with amplitude timing references. |
| **Sound Scope** | Acoustic energy arranged in successive beat columns, with optional A/C event overlays. |
| **Signal Scopes** | Raw, Smoothed, Enhanced, and Rectified processing views with automatic vertical scaling. |
| **Deviation** | Rate, amplitude, and beat-error distributions, averages, and statistical spread. |
| **Radar Display** | Stored position comparisons, tolerance highlighting, horizontal/vertical summaries, and DVm/Φ when the required positions are available. |
| **Polar Display** | Tourbillon measurements grouped by cage phase, with averaged and current/history presentations. |
| **ISO Display** | Rate-versus-amplitude behavior and fully wound / elapsed-target endpoints for six independently measured positions. |
| **Power Reserve** | Rate and amplitude through a rundown, expected versus detected reserve, coverage, and accumulated gain/loss. |
| **Reg Pins** | Horizontal versus vertical rate ranges as an aid to regulator-pin diagnostics. |
| **Dial Trace** | Rate and amplitude history for one selected position. |
| **Total Trace** | Position-colored, concatenated histories with aligned rate, amplitude, and beat-error panels. |

The Radar and Polar displays answer different questions: Radar compares physical watch positions; Polar examines the rotating cage of a tourbillon while the watch stays in one vertical position.

## What is new in 15.9

- **Visible warm-up estimates.** Dial Trace, Total Trace, and Power Reserve retain valid provisional readings while the integration window fills. Their status survives saving, reopening, and chart export.
- **Stronger rate readiness.** Both Tic and Toc fits must retain enough usable points after outlier rejection before a rate estimate becomes eligible.
- **A persistent Total Trace legend.** Positions with saved or valid live data remain listed even when their curves are outside the current viewing window.
- **Indexed trace loading.** Endpoint queries use the accepted/provisional table indexes, avoiding the earlier full-history scan during trace refreshes.
- **Restore Defaults buttons.** Analysis, Simulation, and Misc each restore their own factory values through the existing setting handlers. The buttons are unavailable during measurement.

The corrected crown/dial mapping and ISO summary membership introduced in 15.8p are retained. See the [release notes](RELEASE_NOTES_v15.9.md) and [parameter-defaults notes](Documents/SupportingDocuments/ChronoPulse_v15.9_Parameter_Defaults_ReleaseNotes.md).

### Reading trace line styles

| Appearance | Meaning | Included in accepted measurement calculations? |
| --- | --- | --- |
| Solid line | Complete, accepted measurement. | Yes. |
| Dashed line or isolated provisional marker | Valid estimate with enough rate-fit support, but the integration window is still filling. | No. |
| Gap | No eligible estimate, for example during stabilization, lost synchronization, insufficient fit support, or invalid data. | No. |

Provisional readings are excluded from position averages, Deviation statistics, quality summaries, ISO results, and XLSX measurement rows. In Power Reserve they also remain outside accumulated gain/loss and covered measurement time. PNG and PDF trace charts preserve their visual status.

Line style describes measurement completeness; trust badges describe quality. An amber or red quality warning alone does not reject an otherwise complete, valid measurement. A gap alone does not establish that the physical watch stopped.

## Getting started

1. **Choose a source.** Select Live for a physical audio input, Playback for a supported WAV file, or Simulator to explore the application without a watch.
2. **Configure the watch.** Select Auto BPH or the correct manual value, and enter the movement's lift angle. Lift angle is supplied by the operator; it is not detected from the microphone.
3. **Check the signal.** In Live mode, establish stable acoustic contact, adjust gain without clipping, and inspect Rate/Event or Signal Scopes. Microphone gain controls depend on the capabilities exposed by the device and operating system.
4. **Set measurement timing.** A fresh configuration uses 20 s integration, 4 s horizontal/vertical stabilization, and 10 min overall measurement time. Saved preferences can differ. Specialized tests use their own timing policies.
5. **Prepare storage.** To retain positional results, create or open a Watch Record, save its details, and select the physical watch position.
6. **Press Run.** Allow stabilization and integration to complete, then review the values, trust badges, and event shapes. Stop or let the configured measurement finish before changing position.
7. **Review and export.** Compare stored positions, inspect long traces, and generate a report or workbook. Use the dedicated setup in Polar, ISO, or Power Reserve for those workflows.

The [User Manual](Documents/ChronoPulse_v15.9_User_Manual.pdf) includes illustrated workflows, control definitions, measurement interpretation, and troubleshooting.

## Audio and measurement quality

### Playback format

The current WAV reader requires:

| Property | Supported value |
| --- | --- |
| Container | Standard RIFF/WAVE `.wav` |
| Channels | Mono, one channel |
| Encoding | 32-bit IEEE floating point, WAVE format code 3 |
| Sample rate | 48,000, 96,000, 192,000, or 384,000 Hz |

Convert stereo, integer-PCM, 44.1 kHz, or other unsupported files before opening them. Keep any `watch.wav.cal` sidecar alongside its matching `watch.wav`; Playback uses the recording's calibration snapshot rather than substituting the current computer's Live calibration.

### Acoustic timing

Amplitude is derived from the measured A-to-C interval, BPH, and configured lift angle. **C-event onset is the default and intended physical timing reference.** C-peak selection is retained for compatibility and comparison. The scopes expose the selected landmark so event identification can be inspected.

Correct coupling, lift angle, BPH, signal continuity, and sample-clock calibration all affect interpretation. Repeat questionable measurements and inspect the signal rather than relying on a headline value alone.

The optional Electrical Noise Filter targets persistent electrical interference in the analysis path. Raw WAV recordings and monitor output are taken before this filter. Windows Live startup also requests AGC off and disables master audio enhancements to reduce operating-system processing of the measurement input.

### Sample-clock calibration

ChronoPulse measures the selected input device's effective sample rate against Internet SNTP observations. It stores calibration history per device and nominal sample rate, reports statistical and network-path uncertainty, and assigns Operational, Precision, or optional Reference grades. Precision is the normal recommended completion point.

Calibration changes sample-to-time interpretation without resampling the audio. SNTP requires network access to UDP port 123. See the [calibration guide](Documents/SupportingDocuments/AudioClockCalibration.md) and [recording-sidecar reference](Documents/SupportingDocuments/RecordingCalibrationSidecars.md).

## Positions and specialized tests

Normal measurements support 3-, 5-, 6-, and 10-position sets. Crown/Dial label selection changes presentation while stored position identifiers remain stable. Dial labels identify the hour mark uppermost, assuming a crown at 3 o'clock.

<details>
<summary>Crown-to-dial position mapping</summary>

| Crown position | Dial position |
| --- | --- |
| DU | DU |
| DD | DD |
| CL | 6H |
| CD− | 7:30H |
| CD | 9H |
| CD+ | 10:30H |
| CR | 12H |
| CU+ | 1:30H |
| CU | 3H |
| CU− | 4:30H |

</details>

- **Tourbillon Polar:** configure the cage period, rotation direction, start position, and number of rotations. Requires a Watch Record marked as Tourbillon.
- **Isochronism:** fully wind the watch for each of six position runs, then compare the initial and elapsed-target measurements and the intervening rate/amplitude curve. `Im` excludes CR/12H; `Im*` includes all six positions.
- **Power Reserve:** observe a fully wound watch in Live mode. Expected reserve is a comparison marker, not a stop timer. Three minutes without credible beats confirm a stop; the reported reserve ends at the last credible beat. Lost pickup can therefore affect the detected stopping time.

## Saved data and exports

Watch Records, measurement history, specialized test histories, and persistent preferences are stored locally in SQLite. **Settings / Advanced → Misc → Show Database Location…** displays the database path for the current platform.

| Output | Purpose |
| --- | --- |
| Database export/import | Preserve or transfer the stored watch database. |
| Excel-compatible `.xlsx` | Export the active watch or all watch records, with the applicable stored measurements and summaries. |
| PDF report | Share watch information, stored analysis, charts, and applicable specialized test results. |
| PNG image | Export a display using its current theme and view. |
| WAV and `.wav.cal` | Retain source audio and any associated recording-specific calibration metadata. |
| Calibration diagnostics JSON | Inspect or share the evidence behind a saved calibration. |

Version 15.9 uses **database schema 51**. Supported schemas 44–50 migrate automatically. Export a backup before upgrading if you may need to return to an older application: schema-50 applications cannot open schema 51. Earlier recordings cannot acquire warm-up samples retrospectively if those samples were never saved.

Dial and Total Trace load history in the background and reduce large overview plots for display while retaining the original database samples. Full Record, horizontal navigation, zoom, and Latest let you inspect long recordings or resume following incoming data. Smoothing is a display option and stops at status boundaries and gaps.

## Build from source

Run the commands below from the directory containing `CMakeLists.txt` and `ChronoPulseVersion`.

### Requirements

- A **C++17** compiler compatible with the selected Qt kit.
- **Qt 6.11 or newer**, including Widgets, SQL/SQLite, Network, Multimedia, MultimediaWidgets, and PrintSupport. Linux also requires Qt DBus.
- CMake and Ninja. Linux installer creation requires CMake 3.22 or newer.
- Linux ALSA development headers; macOS Xcode command-line tools; or the matching Windows MinGW/MSVC compiler and Windows SDK.
- **Qt Installer Framework** when creating Windows or macOS installers.

QCustomPlot and the watch detector/synthesizer sources used by the application are included in this tree.

### CMake or Qt Creator

Open `CMakeLists.txt` in Qt Creator and select a compatible desktop kit, or configure from a compiler-enabled shell. Replace the Qt path with your installed kit:

```sh
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH="/path/to/your/Qt/kit" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

For manual MSVC builds, use a Developer Command Prompt targeting the same architecture as Qt. A development build requires the appropriate Qt runtime environment; use the packaging scripts below to create deployed installers.

### Windows installer

From Command Prompt:

```bat
Packaging\Windows\build_windows_installer.bat -Clean
```

The packaging tools support Windows x64 and ARM64 with a matching Qt/compiler kit. They discover installed tools and initialize MSVC when needed. Use `-QtRoot` to select a kit explicitly. Output is written under `Output\Installers\Windows\`.

See [Windows packaging](Packaging/Windows/README_Windows_IFW_Installer.md) for kit selection, redistributables, deployment, and updates.

### macOS installer

```sh
bash ./BuildMacOSPackage.sh --clean
```

Use `--qt-root` or `--ifw-root` when automatic discovery does not select the intended tools. The script supports architectures present in the selected Qt kit, including universal builds when the kit contains both architectures. DMGs are written under `Output/Installers/macOS/`.

See [macOS packaging](Packaging/macOS/README_macOS_IFW_Installer.md) for signing, notarization, and update repositories.

### Ubuntu amd64 installer

Build natively on the Ubuntu release intended for distribution, using an x86-64 Qt kit. Install the build/package tools and ALSA development headers, then run:

```sh
bash ./BuildLinuxPackage.sh
```

The wrapper performs a clean build and writes the `.deb` and checksum under `Output/Installers/Ubuntu-amd64/`. Set `QT_ROOT` when selecting the Qt kit explicitly. See [Ubuntu packaging](Packaging/Linux/README_Ubuntu_amd64_Installer.md).

### Raspberry Pi installer

Build natively on the intended Raspberry Pi OS and architecture with the matching Qt kit:

```sh
bash ./BuildPi5Package.sh
```

The wrapper performs a clean build and writes packages under `Output/Installers/RaspberryPi/`. See [Raspberry Pi packaging](Packaging/Linux/README_RaspberryPi_Installer.md).

## Tests and source layout

The CMake project registers **25 CTest suites**, covering numerical analysis, calibration, persistence, position mapping, reports, trace navigation, provisional readings, Power Reserve, and related policies. Run CTest after building as shown above. On headless Linux, set `QT_QPA_PLATFORM=offscreen` for widget-based tests.

Additional source checks and platform packaging fixtures are documented in [Tests/README.md](Tests/README.md). Automated checks complement native audio-device, installer, and long-run validation.

| Path | Responsibility |
| --- | --- |
| `MainWindow.*` | Application workflow, live controls, and coordination. |
| `TimeGrapher/` | Signal processing, event detection, and BPH synchronization. |
| `ChronoAnalytics.*` | Integrated rate, beat error, amplitude, and statistical calculations. |
| `TgwSynth.*` | Acoustic movement simulation. |
| `WatchRecords/` | SQLite persistence, watch management, and exports. |
| `WatchAnalysis/` | Stored-position displays, reports, and trace loading/rendering. |
| `TourbillonPolar/`, `Isochronism/`, `PowerReserve/` | Specialized measurement models and interfaces. |
| `Theme/`, `Icons/` | Shared themes and visual resources. |
| `Packaging/` | Native installer and runtime-deployment tools. |
| `Tests/`, `Tools/`, `verification/` | Regression suites, fixtures, and source checks. |

## Documentation

- [User Manual — PDF](Documents/ChronoPulse_v15.9_User_Manual.pdf) · [Word](Documents/ChronoPulse_v15.9_User_Manual.docx)
- [Software Architecture — PDF](Documents/ChronoPulse_v15.9_Software_Architecture.pdf) · [Word](Documents/ChronoPulse_v15.9_Software_Architecture.docx)
- [v15.9 release notes](RELEASE_NOTES_v15.9.md)
- [Position labels and conventions](Documents/SupportingDocuments/Position_Nomenclature.md)
- [Custom watch tolerances](Documents/SupportingDocuments/CustomWatchParameters.md)
- [Provisional trace behavior](Documents/SupportingDocuments/ProvisionalTraceDesignAndBehavior.md)
- [Sound-card clock calibration](Documents/SupportingDocuments/AudioClockCalibration.md)
- [Amplitude equation](Documents/SupportingDocuments/AMPLITUDE_EQUATION.md)

## License and acknowledgments

The project's [ChronoPulse License Agreement](ChronoPulseLicenseAgreement.txt) is the **MIT License**, copyright © 2026 ChronoPulse — Daniel Plakosh.

Bundled third-party components retain their own notices and license terms. In particular, [QCustomPlot](QCustomPlot/qcustomplot.h), by Emanuel Eichhammer, contains a **GPL version 3 or later** notice. Qt is subject to its applicable Qt license terms.
