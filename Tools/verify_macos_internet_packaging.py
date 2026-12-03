#!/usr/bin/env python3
"""Static verification for macOS bundle metadata, deployment, and SNTP diagnostics."""

from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def read(relative: str) -> str:
    return (ROOT / relative).read_text(encoding="utf-8")


def main() -> int:
    cmake = read("CMakeLists.txt")
    plist = read("Packaging/macOS/ChronoPulseInfo.plist.in")
    packager = read("Packaging/macOS/build_macos_ifw_installer.sh")
    maintenance_package = read(
        "Packaging/macOS/IFW/packages/qt.tools.maintenance/meta/package.xml.in"
    )
    verifier = read("Packaging/macOS/verify_macos_app_bundle.sh")
    entitlements = read("Packaging/macOS/ChronoPulse.entitlements")
    sntp_h = read("SntpClient.h")
    sntp_cpp = read("SntpClient.cpp")
    worker_h = read("AudioClockCalibrationWorker.h")
    worker_cpp = read("AudioClockCalibrationWorker.cpp")

    require(cmake.count("MACOSX_BUNDLE_INFO_PLIST") == 1,
            "CMake must define one authoritative macOS plist template")
    require("Packaging/macOS/ChronoPulseInfo.plist.in" in cmake,
            "CMake must use the production plist template")
    require("TARGET ChronoPulse POST_BUILD" not in cmake,
            "CMake must not ad-hoc sign the incomplete app bundle")
    require("COMMAND codesign" not in cmake,
            "all macOS signing must remain in the package creator")
    require("Qt${QT_VERSION_MAJOR}::Network" in cmake,
            "ChronoPulse must link Qt Network")

    for key in (
        "CFBundleExecutable",
        "CFBundleIdentifier",
        "CFBundleName",
        "CFBundleDisplayName",
        "CFBundlePackageType",
        "CFBundleShortVersionString",
        "CFBundleVersion",
        "CFBundleIconFile",
        "NSMicrophoneUsageDescription",
    ):
        require(f"<key>{key}</key>" in plist,
                f"plist template is missing {key}")

    require("com.apple.security.device.audio-input" in entitlements,
            "macOS entitlements must retain audio input")
    require("com.apple.security.app-sandbox" not in entitlements,
            "direct distribution must not unexpectedly enable App Sandbox")

    for token in (
        "verify_macos_app_bundle.sh",
        'step "Verifying deployed ChronoPulse.app"',
        'step "Verifying installer payload application"',
        '--entitlements "$entitlements"',
    ):
        require(token in packager, f"package creator is missing: {token}")

    require("<AutoDependOn>com.chronopulse.app</AutoDependOn>" in maintenance_package,
            "maintenance-tool component must follow the application")
    require("<Checkable>false</Checkable>" in maintenance_package,
            "maintenance-tool component must not expose a selection checkbox")
    for forbidden in ("<Default>", "<Virtual>", "<ForcedInstallation>"):
        require(forbidden not in maintenance_package,
                f"maintenance-tool component contains forbidden metadata: {forbidden}")
    for token in (
        "verify_ifw_package_xml",
        "verify_maintenance_component_xml",
        'step "Validating Qt Installer Framework package metadata"',
        "do not combine <ForcedInstallation> with <Virtual>",
    ):
        require(token in packager,
                f"Qt IFW semantic package validation is missing: {token}")

    for token in (
        "QtNetwork.framework",
        "otool -L",
        "com.apple.security.device.audio-input",
        "com.apple.security.app-sandbox",
        "CFBundleIdentifier",
        "CFBundleShortVersionString",
        "codesign --verify --deep --strict",
    ):
        require(token in verifier, f"bundle verifier is missing: {token}")

    for token in (
        "requestFailed",
        "mDnsFailureCount",
        "mUdpSendFailureCount",
        "mReplyTimeoutCount",
        "DNS lookup failed",
        "UDP send failure",
        "SNTP reply timeout",
        "No usable SNTP response was obtained",
        "pinned",
        "endpointReplaced",
    ):
        require(token in sntp_h + sntp_cpp,
                f"SNTP diagnostic implementation is missing: {token}")

    require("handleSntpRequestFailure" in worker_h + worker_cpp,
            "audio worker must forward transport diagnostics without labeling them as protocol rejections")
    require("Rejected SNTP observation: %1" in worker_cpp,
            "protocol-level observation rejection should remain distinct")

    print("macOS Internet packaging and SNTP diagnostic verification passed")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except AssertionError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        raise SystemExit(1)
