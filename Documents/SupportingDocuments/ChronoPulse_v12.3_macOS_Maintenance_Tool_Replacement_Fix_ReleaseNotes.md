# ChronoPulse v12.3 macOS Maintenance Tool Replacement Fix

Date: 2026-08-18

## Corrected

- Replaced the accidental duplicate application-component script in the
  `qt.tools.maintenance` package with a dedicated maintenance-tool lifecycle
  script.
- The component now selects the prepared, signed
  `ChronoPulseMaintenanceTool.app` through
  `installer.setInstallerBaseBinary()` during installation and updates.
- Qt IFW 4.8 and newer now extract the signed replacement and
  `maintenanceToolUpdater` into `tmpMaintenanceToolApp`, preventing an update
  from overwriting the maintenance tool that is currently running.
- Older Qt IFW versions retain their required direct-to-root extraction path.

## Verification

- Strengthened `verification/verify_macos_ifw_installer.py` to reject identical
  application and maintenance scripts and to require both the legacy and
  modern safe-replacement contracts.
- Updated the macOS installer documentation with the signed maintenance-tool
  lifecycle and compatibility behavior.

## Scope

The correction affects only macOS Qt Installer Framework packaging. It does
not change ChronoPulse runtime behavior, Windows or Linux packaging, watch
records, settings, or analysis calculations. A release installer must still be
built, signed, installed, updated, and uninstalled on macOS for final native
validation.
