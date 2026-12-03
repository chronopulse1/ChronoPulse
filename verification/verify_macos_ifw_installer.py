#!/usr/bin/env python3
"""Static verification for the ChronoPulse macOS Qt IFW package builder."""

from __future__ import annotations

import pathlib
import re
import sys
import xml.etree.ElementTree as ET

ROOT = pathlib.Path(__file__).resolve().parents[1]


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def main() -> int:
    config_template = ROOT / "Packaging/macOS/IFW/config/config.xml.in"
    package_template = (
        ROOT
        / "Packaging/macOS/IFW/packages/com.chronopulse.app/meta/package.xml.in"
    )
    controller = ROOT / "Packaging/macOS/IFW/config/controller.qs"
    maintenance_package = (
        ROOT
        / "Packaging/macOS/IFW/packages/qt.tools.maintenance/meta/package.xml.in"
    )
    maintenance_script = (
        ROOT
        / "Packaging/macOS/IFW/packages/qt.tools.maintenance/meta/installscript.qs"
    )
    installscript = (
        ROOT
        / "Packaging/macOS/IFW/packages/com.chronopulse.app/meta/installscript.qs"
    )
    builder = ROOT / "Packaging/macOS/build_macos_ifw_installer.sh"
    entrypoint = ROOT / "BuildMacOSPackage.sh"
    entitlements = ROOT / "Packaging/macOS/ChronoPulse.entitlements"
    info_plist_template = ROOT / "Packaging/macOS/ChronoPulseInfo.plist.in"
    app_verifier = ROOT / "Packaging/macOS/verify_macos_app_bundle.sh"

    for path in (
        config_template,
        package_template,
        controller,
        installscript,
        maintenance_package,
        maintenance_script,
        builder,
        entrypoint,
        entitlements,
        info_plist_template,
        app_verifier,
    ):
        require(path.is_file(), f"Missing required file: {path.relative_to(ROOT)}")

    config_text = config_template.read_text(encoding="utf-8")
    rendered_config = (
        config_text.replace("@CHRONOPULSE_VERSION@", "10.8")
        .replace("@REMOTE_REPOSITORY_BLOCK@", "")
    )
    config_root = ET.fromstring(rendered_config)
    require(config_root.findtext("Name") == "ChronoPulse", "Wrong installer name")
    require(
        config_root.findtext("TargetDir") == "@ApplicationsDir@/ChronoPulse",
        "Installer must target /Applications/ChronoPulse: a real bundle "
        "under /Applications is Spotlight/Launchpad-visible and installs "
        "without elevation for admin users. Root-owned system targets break "
        "full uninstall (elevated helper); hidden Library targets with an "
        "/Applications symlink are invisible to Spotlight",
    )
    require(
        config_root.findtext("MaintenanceToolAlias") is None,
        "MaintenanceToolAlias must stay removed: the maintenance tool sits "
        "next to the app in /Applications/ChronoPulse",
    )
    require(
        config_root.findtext("MaintenanceToolName")
        == "ChronoPulseMaintenanceTool",
        "Missing stable Maintenance Tool name",
    )
    require(
        config_root.findtext("RunProgram")
        == "@TargetDir@/ChronoPulse.app/Contents/MacOS/ChronoPulse",
        "RunProgram must launch the managed app bundle",
    )

    package_text = package_template.read_text(encoding="utf-8")
    rendered_package = (
        package_text.replace("@CHRONOPULSE_VERSION@", "10.8")
        .replace("@RELEASE_DATE@", "2026-07-27")
    )
    package_root = ET.fromstring(rendered_package)
    require(package_root.findtext("Essential") == "true", "Component must be essential")
    require(
        package_root.findtext("ForcedInstallation") == "true",
        "Component must be forced",
    )
    require(
        package_root.findtext("Script") == "installscript.qs",
        "Component script is not configured",
    )

    maintenance_package_text = maintenance_package.read_text(encoding="utf-8")
    rendered_maintenance_package = (
        maintenance_package_text.replace("@CHRONOPULSE_VERSION@", "10.8")
        .replace("@RELEASE_DATE@", "2026-07-27")
    )
    maintenance_root = ET.fromstring(rendered_maintenance_package)
    require(
        maintenance_root.findtext("Essential") == "true",
        "Maintenance Tool component must be essential",
    )
    require(
        maintenance_root.findtext("AutoDependOn") == "com.chronopulse.app",
        "Maintenance Tool component must follow the application automatically",
    )
    require(
        maintenance_root.findtext("Checkable") == "false",
        "Maintenance Tool component must not expose a selectable checkbox",
    )
    for forbidden in ("Default", "Virtual", "ForcedInstallation"):
        require(
            maintenance_root.find(forbidden) is None,
            f"Maintenance Tool component must not contain {forbidden}",
        )
    require(
        maintenance_root.findtext("Script") == "installscript.qs",
        "Maintenance Tool replacement script is not configured",
    )

    maintenance_text = maintenance_script.read_text(encoding="utf-8")
    install_text = installscript.read_text(encoding="utf-8")
    require(
        maintenance_text != install_text,
        "Maintenance component script must not duplicate the application script",
    )
    require(
        "setInstallerBaseBinary" in maintenance_text,
        "Maintenance component must replace IFW's default tool",
    )
    require(
        "tmpMaintenanceToolApp" in maintenance_text,
        "Maintenance component must use safe temporary replacement on modern IFW",
    )
    require(
        "ChronoPulseMaintenanceTool.app" in maintenance_text,
        "Maintenance component uses the wrong app name",
    )
    for required in (
        "installationStarted.connect",
        "component.updateRequested()",
        "component.installationRequested()",
        'installer.versionMatches(component.ifwVersion, "<4.8.0")',
        "Component.prototype.createOperationsForArchive",
        'component.addOperation(\n        "Extract", archive, "@TargetDir@/tmpMaintenanceToolApp")',
    ):
        require(
            required in maintenance_text,
            f"Maintenance component is missing safe replacement behavior: {required}",
        )

    controller_text = controller.read_text(encoding="utf-8")
    require(
        "setDefaultPageVisible(QInstaller.TargetDirectory, false)"
        in controller_text,
        "Fixed target-directory page must be hidden",
    )
    require(
        "setDefaultPageVisible(QInstaller.ComponentSelection, false)"
        in controller_text,
        "Single-component page must be hidden",
    )

    require(
        "addStopProcessForUpdateRequest" in install_text,
        "Updates and uninstall must request that ChronoPulse is closed",
    )
    require(
        "addElevatedOperation" not in install_text,
        "No elevated operations: the /Applications/ChronoPulse layout "
        "installs and uninstalls without Qt IFW's elevated helper, which "
        "is what keeps macOS full uninstall working",
    )
    require(
        '"CreateLink"' not in install_text and '"Delete"' not in install_text,
        "No /Applications symlink machinery: the app is a real bundle in "
        "/Applications/ChronoPulse (Delete also breaks uninstall on IFW 4.x "
        "without UNDOOPERATION)",
    )
    builder_text = builder.read_text(encoding="utf-8")
    for expected in (
        "macdeployqt",
        "binarycreator",
        "repogen",
        "codesign",
        "notarytool",
        "maintenanceToolUpdater",
        "--mt",
        "stapler",
        "hdiutil create",
        "--hybrid",
        "--offline-only",
    ):
        require(expected in builder_text, f"Builder is missing {expected}")
    require(
        re.search(r"\[\[ \"\$\(uname -s\)\" == \"Darwin\" \]\]", builder_text)
        is not None,
        "Builder must refuse non-macOS hosts",
    )
    require(
        "verify_maintenance_component_xml" in builder_text,
        "Builder must validate maintenance-component selection semantics",
    )
    require(
        "do not combine <ForcedInstallation> with <Virtual>" in builder_text,
        "Builder must reject IFW's forced/virtual conflict before packaging",
    )

    entitlement_root = ET.parse(entitlements).getroot()
    entitlement_text = ET.tostring(entitlement_root, encoding="unicode")
    require(
        "com.apple.security.device.audio-input" in entitlement_text,
        "Missing Hardened Runtime microphone entitlement",
    )

    info_plist = info_plist_template.read_text(encoding="utf-8")
    for key in (
        "CFBundleExecutable",
        "CFBundleIdentifier",
        "CFBundleName",
        "CFBundlePackageType",
        "CFBundleShortVersionString",
        "CFBundleVersion",
        "NSMicrophoneUsageDescription",
    ):
        require(key in info_plist, f"Missing macOS bundle metadata: {key}")

    verifier_text = app_verifier.read_text(encoding="utf-8")
    for expected in (
        "QtNetwork.framework",
        "com.apple.security.device.audio-input",
        "com.apple.security.app-sandbox",
        "codesign --verify --deep --strict",
    ):
        require(expected in verifier_text,
                f"App-bundle verifier is missing {expected}")
    require("verify_macos_app_bundle.sh" in builder_text,
            "Package builder must run the app-bundle verifier")

    print("macOS Qt IFW installer verification passed.")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except AssertionError as exc:
        print(f"FAILED: {exc}", file=sys.stderr)
        raise SystemExit(1)
