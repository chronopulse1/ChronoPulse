# ChronoPulse macOS Installer — Qt Installer Framework

This package creates a **Qt Installer Framework** installation wizard for
macOS. The downloadable artifact is a DMG containing
`ChronoPulse-Setup-<version>-macOS-<architecture>.app`. The DMG is only the
single-file transport container; opening the app inside it starts the same Qt
IFW installation workflow used by the Windows installer.

## Installed layout

Qt IFW needs a dedicated directory for its component database and maintenance
tool. ChronoPulse is therefore installed into its own folder inside
/Applications, where the real bundle is indexed by Spotlight and shown in
Launchpad/Apps like any other application. Administrator accounts install and
uninstall without elevation:

```text
/Applications/ChronoPulse/
    ChronoPulse.app
    ChronoPulseMaintenanceTool.app
    ChronoPulseMaintenanceTool.ini
    ...Qt IFW component metadata...
```

The user-facing application is the real signed bundle:

```text
/Applications/ChronoPulse/ChronoPulse.app
```

Launchpad/Apps and Spotlight list it like any other application. Updating or
uninstalling is done with **ChronoPulse Maintenance Tool** in the same
folder; a full uninstall removes the entire /Applications/ChronoPulse
directory.

ChronoPulse settings and watch records remain in the user's normal Qt
application-data location and are not stored in the installer directory.

## Required tools

Install on the Mac with the Qt Maintenance Tool:

- A Qt 6 macOS desktop kit
- CMake
- Ninja
- Qt Installer Framework

Also install Apple's Xcode command-line tools:

```bash
xcode-select --install
```

## Build an unsigned local-test installer

From the ChronoPulse source directory:

```bash
./BuildMacOSPackage.sh --clean
```

The script automatically searches typical Qt locations. Tools can be selected
explicitly:

```bash
./BuildMacOSPackage.sh \
  --qt-root "$HOME/Qt/6.11.1/macos" \
  --ifw-root "$HOME/Qt/Tools/QtInstallerFramework/4.11" \
  --clean
```

## Build a release installer with online updates

First store Apple notarization credentials once:

```bash
xcrun notarytool store-credentials "ChronoPulseNotary" \
  --apple-id "YOUR_APPLE_ID" \
  --team-id "YOUR_TEAM_ID" \
  --password "YOUR_APP_SPECIFIC_PASSWORD"
```

Then build, sign, notarize, and staple the DMG:

```bash
./BuildMacOSPackage.sh \
  --repository-url "https://your-server.example/chronopulse/macos/arm64" \
  --sign-identity "Developer ID Application: Your Name (TEAMID)" \
  --notary-profile "ChronoPulseNotary" \
  --clean
```

For Intel, Apple Silicon, or a universal build, pass the architecture supported
by the selected Qt kit:

```bash
--architectures arm64
--architectures x86_64
--architectures "arm64;x86_64"
```

A universal build requires a Qt kit whose libraries contain both architectures.

## Output

```text
Output/Installers/macOS/
    ChronoPulse-Setup-<version>-macOS-<architecture>.dmg
    ChronoPulse-Setup-<version>-macOS-<architecture>.dmg.sha256

Output/Repositories/macOS/<architecture>/
    Updates.xml
    ...Qt IFW repository archives and metadata...
```

Upload the complete architecture-specific repository directory to the exact URL
passed through `--repository-url`. Rebuild every release after increasing the
value in `ChronoPulseVersion`.

## First installation and updates

- A first-time user opens the DMG, launches the ChronoPulse Setup app, and
  follows the installation wizard.
- An existing user launches **ChronoPulse Maintenance Tool** and selects Update
  Components. The tool reads the repository URL embedded in the original
  installer.
- A future ChronoPulse **Check for Updates** command can launch the same
  maintenance tool in updater mode, preserving the same workflow on all
  platforms.

## Important signing details

The build script deploys Qt frameworks and plugins with `macdeployqt`, signs the
ChronoPulse executable with the audio-input entitlement required by Hardened
Runtime, signs the app bundle, signs the Qt IFW installer app, signs the DMG,
and optionally notarizes and staples the final DMG.

The actual macOS installer cannot be built on Windows or Linux. Qt's app bundle,
`macdeployqt`, `codesign`, `hdiutil`, and Apple's notarization service all must
run on macOS.

## Signed Maintenance Tool replacement

The `qt.tools.maintenance` component contains the signed
`ChronoPulseMaintenanceTool.app` and Qt IFW's `maintenanceToolUpdater` helper.
Its dedicated component script selects that signed bundle with
`installer.setInstallerBaseBinary()` whenever the component is installed or
updated.

For Qt IFW 4.8 and newer, the component archive is extracted under
`tmpMaintenanceToolApp`. IFW promotes the replacement only after the currently
running maintenance tool no longer needs its installed app bundle. Older IFW
versions retain the required direct-to-installation-root behavior. Do not copy
the ChronoPulse application component script over the maintenance component
script; the two components have different lifecycle responsibilities.

`verification/verify_macos_ifw_installer.py` guards both layouts, the signed
bundle name, installer-base selection, temporary extraction, and separation of
the two component scripts.

## Bundle and Internet-calibration verification

The package creator runs `verify_macos_app_bundle.sh` twice: once after the
application is deployed and signed, and again after it is copied into the Qt
Installer Framework payload. The build stops if any of these checks fail:

- Required `Info.plist` metadata is missing or inconsistent with
  `ChronoPulseVersion`.
- `QtNetwork.framework` is missing or the ChronoPulse executable is not linked
  to it.
- The signed executable does not contain the microphone/audio-input
  entitlement.
- App Sandbox was enabled unexpectedly. ChronoPulse remains a directly
  distributed, non-sandboxed application; no network-client sandbox entitlement
  is required for public SNTP access.
- The application bundle or nested code fails strict code-signature
  verification.

Internet clock calibration uses public SNTP over UDP port 123. Normal web
access over HTTPS does not prove that UDP port 123 is available. ChronoPulse
reports DNS failures, local UDP-send failures, reply timeouts, and the final
all-server failure separately so blocked NTP traffic can be distinguished from
missing Qt deployment or ordinary Internet/DNS problems.
