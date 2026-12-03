# ChronoPulse Raspberry Pi OS Installer

This project can build a self-contained Debian (`.deb`) installer for Raspberry Pi OS. The package installs:

- ChronoPulse and its private Qt runtime under `/opt/chronopulse`
- the `chronopulse` command under `/usr/bin`
- the desktop-menu entry under `/usr/share/applications`
- application icons under `/usr/share/icons/hicolor`

ChronoPulse user settings and its watch database remain in the current user's normal Qt application-data directory. Removing or upgrading the package does not intentionally delete that user data.

## Prerequisites

Build the installer on the Raspberry Pi OS version and architecture you intend to support. A Raspberry Pi 5 with 64-bit Raspberry Pi OS should report `arm64`:

```bash
dpkg --print-architecture
```

Install the packaging tools:

```bash
sudo apt update
sudo apt install build-essential cmake ninja-build dpkg-dev binutils file libasound2-dev
```

Use the same Qt ARM64 kit that successfully builds ChronoPulse. The script automatically searches for a Qt Online Installer kit such as:

```text
$HOME/Qt/6.11.1/gcc_arm64
```

You can select it explicitly when necessary:

```bash
export QT_ROOT="$HOME/Qt/6.11.1/gcc_arm64"
```

## Build the installer

From the ChronoPulse source directory:

```bash
chmod +x Packaging/Linux/build_linux_deb.sh
chmod +x Packaging/Linux/build_raspberry_pi_deb.sh
./Packaging/Linux/build_raspberry_pi_deb.sh --clean
```

The completed package is placed in:

```text
Output/Installers/RaspberryPi/
```

For version 8.6 on a 64-bit Pi, the filename should be similar to:

```text
chronopulse_8.6-7_arm64.deb
```

## Inspect and install

```bash
dpkg-deb --info Output/Installers/RaspberryPi/chronopulse_8.6-7_arm64.deb
dpkg-deb --contents Output/Installers/RaspberryPi/chronopulse_8.6-7_arm64.deb
sudo apt install ./Output/Installers/RaspberryPi/chronopulse_8.6-7_arm64.deb
```

Start ChronoPulse from the desktop application menu or from a terminal:

```bash
chronopulse
```

## Upgrade or remove

Installing a newer ChronoPulse `.deb` upgrades the existing package:

```bash
sudo apt install ./chronopulse_NEW_VERSION_arm64.deb
```

Remove the application with:

```bash
sudo apt remove chronopulse
```

## Clean package test

Before distributing the installer, test it on a second Raspberry Pi or a clean Raspberry Pi OS image that does not have the Qt Online Installer kit. This confirms that all required Qt libraries and plugins were bundled correctly.

## Qt deployment `file unknown error`

In Qt 6.11, the reported line is the call to
`file(GET_RUNTIME_DEPENDENCIES)`. The earlier ChronoPulse package script asked
that command to analyze an executable through CPack's temporary staging tree.
When the staged path could not be resolved, CMake returned only
`file unknown error`.

The package build now:

- analyzes the known build-tree ChronoPulse executable using the deterministic
  `${CMAKE_CURRENT_BINARY_DIR}/ChronoPulse` path rather than relying on a
  generator expression in the install-time script;
- explicitly selects GNU `objdump` from the `binutils` package;
- verifies that `objdump` can read the ARM ELF executable before invoking Qt;
- checks the selected Qt kit for broken symbolic links;
- uses the same CMake and CPack installation throughout the build; and
- saves complete package output to `build-rpi-deb/cpack-rpi.log`.

Always rebuild from a clean package build directory after changing installer
settings or after a failed package attempt:

```bash
./Packaging/Linux/build_raspberry_pi_deb.sh --clean
```

Do not run the build script with `sudo`. Root privileges are needed only when
installing the completed `.deb` with `sudo apt install`.

If packaging still fails, inspect the end of:

```text
build-rpi-deb/cpack-rpi.log
```

The log now prints the exact build-tree executable, staging prefix, and any
`objdump` error before Qt starts dependency discovery.


## Fix 6 deployment-script validation

The Qt install-time deployment script is configured directly as
`build-rpi-deb/.qt/deploy_ChronoPulse_direct.cmake`. The build helper verifies
that this file contains the literal `build-rpi-deb/ChronoPulse` path before it
runs CPack. This avoids the empty executable path seen with the Qt 6.11
`qt_generate_deploy_script()` argument-forwarding path on the affected Pi.


## Qt plugin RPATH layout

The installer explicitly sets Qt deployment directories to `opt/chronopulse/...`
at install time and installs a fixed `qt.conf` in `/opt/chronopulse/bin`. This
prevents GNUInstallDirs from rewriting the private runtime path as
`/usr/opt/chronopulse` while CPack stages the package. Optional MySQL, ODBC,
PostgreSQL, and QML debugging plugins are excluded because ChronoPulse uses the
SQLite driver and does not require QML debugging tools.
