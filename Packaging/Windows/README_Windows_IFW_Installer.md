# ChronoPulse Windows Installer — Qt Installer Framework

ChronoPulse uses the **Qt Installer Framework (Qt IFW)** for installation and
in-place updates. The published Windows artifact is a single setup executable.
A small native bootstrapper embeds the internal Qt IFW installer together with
its private local update repository, extracts them to the Windows temporary
folder while setup is running, and removes them afterward.

`windeployqt.exe` collects Qt, plugins, multimedia and SQLite. MinGW builds also
collect their compiler DLLs. MSVC builds embed and execute the official Visual
C++ Redistributable matching the application architecture.

## Install the required tools

Use the Qt Maintenance Tool and install:

- Qt **6.11 or newer**: MSVC ARM64 for Snapdragon, or MinGW/MSVC x64 for Intel/AMD
- The matching compiler (MinGW through Qt; MSVC through Visual Studio Installer)
- CMake
- Ninja
- Qt Installer Framework

The installer script also accepts tools installed outside `C:\Qt`.

For MSVC, install **Desktop development with C++**, the **ARM64 build tools**
(for Snapdragon), and a **Windows SDK** using Visual Studio Installer. Qt 6.11
lists MSVC 2022 for Windows ARM64. A newer installed MSVC toolset can be selected
by this script, but its compatibility still needs a native build and test run.
An existing Developer Command Prompt targeting the selected architecture is
reused; otherwise `vswhere` and `VsDevCmd.bat` initialize Visual Studio.
The setup process is launched with `ProcessStartInfo` so Windows PowerShell
does not re-quote the nested `cmd /c` command. Its environment dump uses Unicode;
only a successful setup for the requested architecture is imported.

## Build

Open Command Prompt in the ChronoPulse source directory and run:

```bat
Packaging\Windows\build_windows_installer.bat -Clean
```

The script searches normal Qt locations automatically. On Snapdragon it selects
an ARM64 kit; on x64 it selects an x64 kit, preferring MinGW at equal Qt versions.
Kit architecture is read from `Qt6Core.dll`, not guessed from the folder name.
Both compiler paths explicitly use Ninja, independent of Qt Creator's JOM setting.

Discovery checks `C:\Qt`, `%USERPROFILE%\Qt`, `QTDIR` when set, and the directory
of `windeployqt.exe` on `PATH`. It accepts installation bases, version directories,
kit roots and kit `bin` directories, searching at most two directory levels.
An explicit `-QtRoot` (or `QT_ROOT`) overrides these hints. MinGW import libraries
may use either `libQt6Core.a` or `libQt6Core.dll.a`.

For your Windows Snapdragon machine:

```bat
Packaging\Windows\build_windows_installer.bat ^
  -QtRoot "C:\Qt\6.11.2\msvc2022_arm64" -Clean
```

Use the actual installed kit path. There is no MinGW prerequisite for MSVC.
To select a particular Visual Studio installation or supply a missing runtime
installer, add `-VsInstallPath "C:\Program Files\Microsoft Visual Studio\18\Community"`
or `-VcRedist "C:\Downloads\vc_redist.arm64.exe"`. Obtain the runtime installer
from Microsoft and use a version at least as new as the compiler used to build.
The script otherwise searches the selected Visual Studio's redistributable files.

To select the x64 MinGW tools explicitly:

```bat
Packaging\Windows\build_windows_installer.bat ^
  -QtRoot "C:\Qt\6.11.2\mingw_64" ^
  -MinGwBin "C:\Qt\Tools\mingw1310_64\bin" ^
  -IfwRoot "C:\Qt\Tools\QtInstallerFramework\4.10" ^
  -Clean
```

`-IfwRoot` can identify either the Qt IFW installation directory or its `bin`
directory.

## No compatible Qt kit found

On an Intel/AMD x64 PC, select `mingw_64` or `msvc2022_64`, using the installed
version and location. The previous message incorrectly showed an ARM64 example
even on x64. For example, if this kit exists:

```bat
Packaging\Windows\build_windows_installer.bat -QtRoot "C:\Qt\6.11.2\mingw_64"
```

Use `msvc2022_64` instead for the MSVC x64 kit. An ARM64 kit targets Snapdragon,
and a 32-bit x86 kit is not supported by this packaging script. The Qt 6.11
minimum comes from ChronoPulse's callback-based audio capture and must not be
lowered merely to bypass kit discovery. Install a compatible desktop kit with
the Qt Maintenance Tool if the only installed version is older.

Discovery failures now list the searched locations and the reason each candidate
was rejected: old version, architecture mismatch, missing files or invalid
metadata. A kit outside the searched locations can be selected with `-QtRoot`.
No `-Clean` is needed for this discovery correction.

## Output

The final Windows installer is written to:

```text
Output\Installers\Windows\ChronoPulse-Setup-<version>-Windows-x64.exe
Output\Installers\Windows\ChronoPulse-Setup-<version>-Windows-x64.exe.sha256
Output\Installers\Windows\ChronoPulse-Setup-<version>-Windows-arm64.exe
Output\Installers\Windows\ChronoPulse-Setup-<version>-Windows-arm64.exe.sha256
```

Each build produces the EXE and checksum for its selected architecture.
Distribute only the matching `ChronoPulse-Setup-<version>-Windows-<architecture>.exe`. There is no ZIP
bundle and no repository folder for the user to extract or keep.

The setup program installs ChronoPulse in `Program Files\ChronoPulse`, creates
Start Menu and desktop shortcuts, and installs
`ChronoPulseMaintenanceTool.exe` for uninstalling or maintaining the product.

## License agreement

The Windows Qt IFW package presents the **ChronoPulse License Agreement**
from the repository-root `ChronoPulseLicenseAgreement.txt` file, matching
the macOS installer. The package template references that exact filename,
and the build script validates the metadata before copying the agreement
into the component `meta` directory. This keeps one authoritative license
text for both platforms and causes packaging to fail early if the file or
metadata is missing.

## Installing a newer ChronoPulse version

Run the newer setup executable for the same architecture normally.

The bootstrapper extracts the internal Qt IFW setup program and its matching
local repository into a unique `%TEMP%\ChronoPulseSetup_*` directory. It then
looks for the installed ChronoPulse maintenance tool using the normal Program
Files locations, the Windows uninstall registry, an explicitly supplied
`--root`, and the legacy `maintenancetool.exe` filename. When found, the
bootstrapper launches that installed maintenance tool with the private
repository and `--start-updater`. This is important because the maintenance
tool already owns the installed component database; a new installer executable
must not try to install over the same TargetDir. When the updater exits, the
bootstrapper deletes the temporary payload.

For a first-time installation, when no ChronoPulse installation is found, the
same executable runs the internal setup as a normal offline installer. No internet connection or separately distributed repository is required for
either case.

The component `<Version>` is generated from the complete `ChronoPulseVersion`
value. Every published installer must therefore have a version greater than the
installed version. Do not rebuild two different releases with the same version.

ChronoPulse settings and watch records are stored through Qt's application-data
location rather than in the installation directory, so an in-place program
update does not replace the user's database or persisted settings.

## Single-executable bootstrap details

The build creates an internal payload containing:

```text
ChronoPulse-IFW-Setup.exe
repository\Updates.xml
repository\...
```

That payload is compressed and embedded as a Windows `RCDATA` resource in the
published setup executable. The native bootstrapper is compiled with the same
MinGW or MSVC toolchain as ChronoPulse and uses the ChronoPulse installer icon and
Windows version metadata. It is linked fully statically because it must run
before it can unpack any private payload. The build script checks the final
import table and fails if `libwinpthread-1.dll`, `libgcc_s_seh-1.dll`,
`libgcc_s_dw2-1.dll`, `libstdc++-6.dll`, or an MSVC runtime DLL is still required.
MSVC uses `/MT` for this bootstrap only. It uses the
Windows PowerShell `Expand-Archive` command only to unpack its trusted embedded
ZIP into a temporary directory.

The application, Qt DLLs/plugins and outer bootstrap are checked for the target
PE architecture. The internal IFW installer/maintenance tool follows the IFW
distribution installed on the build machine: it may be x64 and run under
Windows 11 ARM64's emulation even when ChronoPulse itself is native ARM64.

MSVC packages stage `vc_redist.arm64.exe` or `vc_redist.x64.exe` and run it with
elevation during installation/update, after extraction and before completion.
Success, already-newer-installed, and reboot-required results are accepted.
The redistributable uses `/norestart` and is retained as a shared system runtime
when ChronoPulse is uninstalled. The packaging script never downloads or installs
prerequisites on the build machine.

For a first-time installation, command-line arguments supplied to the published
setup executable are forwarded to the internal Qt IFW setup process. Existing
installations are always routed through their installed maintenance tool with
the embedded local repository and updater-mode arguments.

## Important

Build the installer from a **Release** build. Do not run the packaging script
as Administrator. The internal installer requests elevation when the user
chooses the Program Files destination.

The generated installer is unsigned. Windows SmartScreen can therefore show
an Unknown Publisher warning until the final setup executable is Authenticode
signed.

## Build workspace and CMake regeneration

The packaging script deliberately places the CMake/Ninja build tree and Qt IFW
staging tree under `%LOCALAPPDATA%\ChronoPulseBuild`, not inside the source
directory. This prevents OneDrive and other synchronization clients from
changing generated-file timestamps while Ninja is building. The final setup
executable is still written under `Output\Installers\Windows` in the project
directory.

The local workspace is further separated by Qt kit, compiler path and target
architecture, so MSVC ARM64 and MinGW x64 cannot reuse each other's CMake cache.
Only the individual filesystem paths are normalized; the combined cache key
is hashed as text. This avoids Windows rejecting its `|` separators as illegal
path characters. The resulting directory name is a 12-character hexadecimal ID.

All paths passed to CMake use forward slashes. Tool cache arguments explicitly
use `FILEPATH`, and the single Qt prefix uses `PATH`. This prevents a Windows
SDK path such as `C:\Program Files (x86)\...\rc.exe` from producing invalid
escapes in generated compiler files. If the existing cache contains native
backslashes in these settings, the script automatically performs its clean
build procedure before configuring. `-Clean` also forces this cleanup manually.
Packaging runs CTest before deployment; ARM64 packages must be built on ARM64
Windows so those executables can run. Cross-building ARM64 on an x64 host is
intentionally rejected rather than skipping the tests.

The script also detects source files whose Windows modification times are more
than two minutes in the future. This can happen because ZIP timestamps have no
time-zone information. Such timestamps are normalized before CMake runs, and
the local build workspace is cleaned automatically.

When upgrading from an older package that created `build-windows-release` inside
the source directory, run once with `-Clean`; the legacy in-source build and IFW
staging directories will be removed.

## Required Qt DLL deployment

The installer uses one required-module list for both `windeployqt` options and
staged-DLL validation: Core, Gui, Widgets, Sql, Network, PrintSupport, Multimedia
and MultimediaWidgets. Modules are requested explicitly, including
`--printsupport`, because executable import scanning can omit modules with no
retained symbols after Release linking. The previous script could therefore
finish deployment and then report `Required deployed file ... Qt6PrintSupport.dll`.

`--qtpaths` points to the selected kit's `bin/qtpaths.exe`. Before deployment,
each required module DLL must exist in that kit and match the target architecture.
Afterward, all required DLLs, the Windows platform and SQLite plugins, and a
multimedia backend must be staged. All deployed DLL architectures are checked.
The script does not suppress missing-file checks or copy DLLs from other kits.

After applying this correction, rerun the installer script without `-Clean`.
It reuses the compiled application, reruns CTest, and recreates the staging tree.
If the error instead identifies a missing module in the selected kit, repair
that kit using the Qt Maintenance Tool.

## Vulkan header message

ChronoPulse does not use Vulkan directly. The Windows project and packaging
script explicitly disable Qt's optional `WrapVulkanHeaders` discovery, so the
configuration should not print `Could NOT find WrapVulkanHeaders`. A Vulkan SDK
is not required to compile or package ChronoPulse. When using an older cached
build directory, run the installer build with `-Clean` once so CMake starts
with the corrected configuration.

## Verification and references

Run helper discovery tests without compiling Qt:

```bat
powershell.exe -NoProfile -ExecutionPolicy Bypass -File Tests\WindowsBuildToolsTests.ps1
```

These fixtures include real `cmd.exe` launches of a fake Visual Studio setup
script from directories with spaces and shell metacharacters, both target
architectures, Unicode environment values, and setup failure propagation.
They require Windows but do not require Visual Studio or Qt.
They also cover cache keys containing separators, equivalent Windows path
spellings and cache separation by Qt kit, compiler and architecture.

Also run `python Tools/verify_windows_ifw_upgrade.py` and
`python Tools/verify_windows_cmake_regeneration_fix.py`. With CMake available,
`python Tools/verify_windows_cmake_paths.py` reproduces the original RC path
escape error and verifies the corrected path using CMake's real RC compiler
template. It does not require the Windows SDK or a compiler. A successful package
build runs the C++ tests automatically. Verify installation and launch on a
machine without a development environment, then upgrade a lower-version
installation and check that watch data/settings are retained.

The ARM64 changes have source/portable checks in the supplied package, but a
full Windows ARM64 build and installer execution were not available in the
Linux editing environment. Native Windows acceptance remains required.

- [Qt Windows configurations](https://doc.qt.io/qt-6/windows.html)
- [Qt deployment and Microsoft runtimes](https://doc.qt.io/qt-6/windows-deployment.html)
- [Microsoft Visual Studio discovery](https://github.com/microsoft/vswhere/wiki/Find-VC)
- [Qt IFW operations](https://doc.qt.io/qtinstallerframework/operations.html)
