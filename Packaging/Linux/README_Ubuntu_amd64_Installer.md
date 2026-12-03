# ChronoPulse Ubuntu amd64 Installer

This package creator builds a self-contained Debian (`.deb`) installer for
64-bit Ubuntu computers using either an Intel or AMD processor.

Ubuntu and Debian call this architecture **amd64**. It is the same 64-bit x86
architecture also called **x86-64** or **Intel 64**; a separate Intel package is
not required.

The package installs:

- ChronoPulse and its private Qt runtime under `/opt/chronopulse`
- the `chronopulse` launcher under `/usr/bin`
- a desktop-menu entry under `/usr/share/applications`
- application icons under `/usr/share/icons/hicolor`

User settings and the watch database remain in the current user's normal Qt
application-data directory. Upgrading or removing the package does not
intentionally remove that data.

## Compatibility rule

Build the package on the **oldest Ubuntu release you intend to support**. Linux
binaries generally run on the same or newer Ubuntu releases, but a package built
on a newer release may require a newer glibc than an older release provides.

Build on an actual Ubuntu amd64 system. The script rejects other architectures
and, by default, non-Ubuntu distributions.

## Prerequisites

Confirm the architecture:

```bash
dpkg --print-architecture
uname -m
```

The expected values are `amd64` and `x86_64`.

Install build and package tools:

```bash
sudo apt update
sudo apt install build-essential cmake ninja-build dpkg-dev binutils file libasound2-dev
```

Use the same Qt 6 x86-64 kit that successfully builds ChronoPulse. A Qt Online
Installer kit normally appears as:

```text
$HOME/Qt/6.11.1/gcc_64
```

Select it explicitly when necessary:

```bash
export QT_ROOT="$HOME/Qt/6.11.1/gcc_64"
```

## Build the installer

From the ChronoPulse source directory:

```bash
chmod +x Packaging/Linux/build_linux_deb.sh
chmod +x Packaging/Linux/build_ubuntu_amd64_deb.sh
./Packaging/Linux/build_ubuntu_amd64_deb.sh --clean
```

The completed package and checksum are placed in:

```text
Output/Installers/Ubuntu-amd64/
```

For ChronoPulse 10.6, the package name will be similar to:

```text
chronopulse_10.6-1_amd64.deb
```

## Inspect and install

```bash
dpkg-deb --info Output/Installers/Ubuntu-amd64/chronopulse_10.6-1_amd64.deb
dpkg-deb --contents Output/Installers/Ubuntu-amd64/chronopulse_10.6-1_amd64.deb
sudo apt install ./Output/Installers/Ubuntu-amd64/chronopulse_10.6-1_amd64.deb
```

Start ChronoPulse from the desktop application menu or run:

```bash
chronopulse
```

Installing a newer `.deb` upgrades the existing installation:

```bash
sudo apt install ./chronopulse_NEW_VERSION_amd64.deb
```

Remove the application with:

```bash
sudo apt remove chronopulse
```

## What the creator validates

The creator stops with a clear error when it detects:

- a non-amd64 host or non-x86-64 executable
- a missing or wrong Qt kit
- CMake older than 3.22
- missing ALSA development headers or packaging tools
- broken symbolic links in the Qt kit
- an invalid Qt deployment script
- a package with incorrect architecture
- missing executable, launcher, desktop entry, Qt platform plugin, or SQLite plugin

A SHA-256 checksum is generated beside the package.

## Distribution test

Before distributing the installer, test it on a clean Ubuntu amd64 machine that
does not contain your Qt development kit. Test both an Intel-based and an
AMD-based computer when available; both use the exact same `amd64` package.

## `dpkg-shlibdeps` reports missing Oracle, Firebird, or Mimer libraries

Qt's deployment scan sees every SQL driver in the Qt kit when the application
links QtSql. ChronoPulse uses only SQLite. The package creator therefore
excludes all optional SQL drivers and performs a final SQLite-only whitelist
before CPack calculates Debian dependencies.

The package must contain:

```text
/opt/chronopulse/plugins/sqldrivers/libqsqlite.so
```

It must not contain `libqsqlibase.so`, `libqsqloci.so`, `libqsqlmimer.so`,
`libqsqlmysql.so`, `libqsqlodbc.so`, or `libqsqlpsql.so`. Do not install Oracle,
Firebird, or Mimer client libraries to work around this error; they are not
required by ChronoPulse.
