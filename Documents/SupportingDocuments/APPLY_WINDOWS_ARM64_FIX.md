# v15.6 Windows Qt kit discovery correction (x64 and ARM64)

Apply this cumulative patch to the revised, non-locking v15.6 source. Copy the
contents of the ChronoPulse folder over the source root, keeping subdirectories
and replacing matching files. Both WindowsBuildTools.ps1 and the installer
driver must be updated. The patch retains the preceding Windows corrections.

For Intel/AMD x64, select a Qt 6.11+ mingw_64 or msvc2022_64 kit. For Snapdragon,
select a Qt 6.11+ msvc2022_arm64 kit. Use the installed version and actual path.
Example only, if this x64 kit exists:

```bat
Packaging\Windows\build_windows_installer.bat -QtRoot "C:\Qt\6.11.2\mingw_64"
```

No -Clean is needed for this correction. Automatic discovery additionally uses
QTDIR and windeployqt.exe on PATH, accepts direct kit/bin/version roots, and
reports why candidates were rejected. An explicitly selected kit remains
authoritative. The Qt 6.11 minimum is required by callback-based audio capture;
install a compatible kit if only an older version is installed.

This patch cannot install a missing Qt kit or establish the actual Qt layout on
the target PC. If selection still fails, the new error identifies the searched
locations and rejected kits. All application and detector files are unchanged
by this follow-up. See the release notes for validation scope.

The archive name retains ARM64 for continuity; its Windows build corrections
support MSVC ARM64, MSVC x64 and MinGW x64.

---

# Windows ARM64 installer correction for revised ChronoPulse v15.6

The latest correction addresses the missing staged `Qt6PrintSupport.dll`.
The installer script now explicitly requests every required Qt module from
windeployqt and uses the same list for DLL validation. It pins qtpaths.exe to
the selected kit and validates source/deployed architectures. Replace
`Packaging/Windows/build_windows_ifw_installer.ps1` along with the included
files and rerun the installer script without `-Clean`.

This cumulative package also addresses BOTH MSVC C3493 sites in
`WatchAnalysis/TraceDecimator.h`: the streaming bucket-size bound and the
aligned-vector metric-count bound now have static constexpr storage, so their
lambdas can use them without local-variable captures. The streaming test also
uses explicit timestamp conversions to address the reported C4244 warnings.
Replace the included header AND `Tests/TraceDecimatorTests.cpp`, along with the
other included files. Rerun the installer script to resume compilation; this
correction does not require `-Clean`.

This package also fixes CMake's `Invalid character escape` error when loading the
Windows SDK resource compiler path. All CMake path arguments now use forward
slashes, with explicit PATH/FILEPATH cache types. The script detects old caches
containing native backslash paths and clears the build configuration before
retrying. Replace BOTH packaging PowerShell scripts as described below.

This revision also fixes `GetFullPath: Illegal characters in path`. The combined
toolchain cache key is hashed as text after normalizing its individual paths.
Replace BOTH `Packaging/Windows/build_windows_ifw_installer.ps1` and
`Packaging/Windows/WindowsBuildTools.ps1`, along with the included tests/docs.
Your source folder does not need to be renamed.

This package includes the Visual Studio setup quoting follow-up. It fixes the
`'""C:\Program' is not recognized` error when Visual Studio is installed under
Program Files. Reapply it over the previous ARM64 patch as well, replacing
`Packaging/Windows/WindowsBuildTools.ps1` and the accompanying tests/docs.

Apply this small patch to the revised, non-locking v15.6 source from this
conversation. Copy the contents of its `ChronoPulse` directory into your
existing source root (the directory containing `CMakeLists.txt`), replacing
the matching files and retaining the subdirectories.

If your folder contains another version, use the complete updated v15.6 source
in a fresh folder instead. This patch contains no TimeGrapher files and cannot
undo the rejected earlier BPH-lock implementation.

From Command Prompt in the source root, run:

```bat
Packaging\Windows\build_windows_installer.bat -QtRoot "C:\Qt\6.11.2\msvc2022_arm64"
```

Use the actual installed Qt ARM64 kit path. Install Qt 6.11+, CMake, Ninja and
Qt Installer Framework. Visual Studio must have Desktop development with C++,
ARM64 build tools and a Windows SDK. The script discovers Visual Studio and
uses Ninja independently of the Qt Creator generator setting.

If necessary, add `-VsInstallPath` for a particular Visual Studio installation
and `-VcRedist` for the official `vc_redist.arm64.exe` matching the compiler.
See `Packaging/Windows/README_Windows_IFW_Installer.md` for the full instructions.

Expected output after a successful build/test/package run:
`Output/Installers/Windows/ChronoPulse-Setup-15.6-Windows-arm64.exe`.

The MinGW x64 build path remains available. The Power Reserve behavior,
database schema and all eight TimeGrapher files are unchanged. Source version
remains 15.6; this is a build correction, not an installer version increment.
The existing updater requires a higher version for an in-place upgrade.

Validation for the latest deployment correction: both Windows packaging source
checks and PowerShell grammar checks passed. The deployment contract rejects
the previous implicit-only request and accepts the corrected module request.
Actual windeployqt execution remains to be verified on Windows.

Validation for the earlier header correction: TraceDecimatorTests and
PowerReserveReportPolicyTests compiled and passed under GCC 13.3, C++17 with
warnings treated as errors. Earlier ARM64 packaging checks also passed: two
other portable C++ suites, six source contracts, PowerShell grammar checks,
simulated IFW operations, and a CMake 3.30.9 SDK path regression test. Windows
PowerShell fixture execution, MSVC/Qt compilation and real install/upgrade
acceptance still need to run on Windows; no compiled installer is supplied.

## Included source files

- `CMakeLists.txt`
- `ChronoAnalytics.cpp`
- `Documents/SupportingDocuments/ChronoPulse_v15.6_ReleaseNotes.md`
- `Packaging/Windows/IFW/packages/com.chronopulse.application/meta/installscript.qs`
- `Packaging/Windows/README_Windows_IFW_Installer.md`
- `Packaging/Windows/WindowsBuildTools.ps1`
- `Packaging/Windows/build_windows_ifw_installer.ps1`
- `Tests/README.md`
- `Tests/TraceDecimatorTests.cpp`
- `Tests/WindowsBuildToolsTests.ps1`
- `Tools/verify_windows_cmake_paths.py`
- `Tools/verify_windows_cmake_regeneration_fix.py`
- `Tools/verify_windows_ifw_upgrade.py`
- `WatchAnalysis/TraceDecimator.h`
