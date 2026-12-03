# ChronoPulse v15.8p

Release date: 2026-10-25  
Base: the supplied ChronoPulse v15.7.1 source package.

## Corrected crown and dial positions

Dial labels identify the dial hour mark **uppermost**, assuming a conventional
crown at 3 o'clock. Crown identifiers retain their established physical meaning.

| Crown position | Dial position |
|---|---|
| DU | DU |
| DD | DD |
| CL | 6H |
| CD- | 7:30H |
| CD | 9H |
| CD+ | 10:30H |
| CR | 12H |
| CU+ | 1:30H |
| CU | 3H |
| CU- | 4:30H |

The shared position catalog supplies the corrected names, tooltips, and SVG
filenames to position controls, Deviation, Radar Display, Polar Display, ISO,
Reg Pins, traces, Watch Records, PDF reports, and spreadsheet exports. Both
light and dark dial-icon sets now place the crown marker at the same physical
location as the corresponding crown icon. This includes the CD+ and CU-
diagonal positions.

## Position-dependent diagnostics

- Delta Rate continues to calculate **CL - CU**. The dial-mode label now reads
  **6H - 3H**, derived directly from the shared catalog.
- DVm and Phi retain their crown-position mathematics. Phi's documented
  clockwise reference is now correctly identified as **CR (12H)**.
- ISO still measures and displays all six cardinal positions. Its existing
  `Im` summary rule omits the physical 12H position, now correctly identified
  as **CR**. `Im*` includes all six positions. CU (3H) participates in both
  summaries. Stored ISO endpoints are analyzed with the corrected membership
  when reopened or exported.

The 3/5/6/10 position sets and database crown keys remain stable. The v15.7.1
amplitude-equation correction is retained; rate, beat-error, amplitude, audio
processing, and calibration code are unchanged by this release.

## Existing measurements

No database migration or automatic reassignment of saved positions is performed.
Measurements acquired by following crown labels keep their physical association.
For older runs acquired by following an incorrect dial label, review the actual
orientation used: the saved crown identifier cannot establish how the watch was
physically placed.

## Version and packaging

`ChronoPulseVersion` contains **15.8p**. The About/splash labels, application
version, capture provenance, and installer filenames retain this complete label.
CMake and native version fields use its numeric portion. The Windows executable
numeric resource is 15.8.0.0, the macOS bundle version is 15.8, and Qt Installer
Framework configuration/component versions are 15.8.0. This avoids passing the
letter suffix into numeric-only version fields.

Windows and macOS package creators accept the suffixed label and preserve the
existing license-agreement packaging. The source distribution includes the
original code, QCustomPlot, audio fixtures, supporting files, and the supplied
v15.7 manuals/architecture documents. Those versioned manuals remain background
references; this release note and `Position_Nomenclature.md` document the
v15.8p position correction.

## Validation performed

- Configured and built the complete application and test targets on Linux
  using Qt 6.11.2, GCC 13.3, CMake 3.31.10, and Ninja.
- **All 25 CTest tests passed.** This includes database persistence, PDF report
  models/charts and actual report generation, trace navigation, ISO, calibration,
  signal/noise processing, Polar, and power-reserve tests.
- The new `PositionNomenclatureTests` checks every corrected vertical position,
  both packaged SVG themes, unique labels, all position sets, the ISO summary
  membership, and known DVm/Phi fits at six directions. DU/DD behavior and
  canonical-position normalization are also checked.
- ISO regression fixtures independently verify a dominant CR (12H) outlier
  and a dominant CU (3H) outlier, distinguishing `Im` from `Im*`.
- `VersionParsingTests.cmake` passes valid numeric/suffixed versions and rejects
  malformed labels.
- Eleven focused Python checks passed for position presentation/sets, ISO,
  PDF/report build integration, XLSX export integration, Reg Pins, About, and
  Windows/macOS packaging integration.
- The actual Windows installer version-parsing and configuration-rendering
  code passed under PowerShell 7.4.6 on Linux; its script also passed syntax
  parsing. The actual macOS shell parser/render functions passed numeric and
  suffixed-version fixtures, XML checks, and Bash syntax validation.
- Light and dark position icons were rendered and visually inspected together.

Native Windows/macOS compilation and installer creation were not performed in
this Linux environment. Hardware audio capture was not exercised for this
position-mapping change.

## Build and test

Use the existing platform package launchers or open `CMakeLists.txt` with the
appropriate Qt Creator kit. Qt 6.11 or newer is required. A command-line
developer build uses:

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/Qt/kit -DBUILD_TESTING=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

The version parser can also be tested without Qt:

```sh
cmake -P Tests/VersionParsingTests.cmake
```
