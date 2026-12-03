#!/usr/bin/env python3
"""Static verification for ChronoPulse's seamless Qt IFW update contract."""

from __future__ import annotations

import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

PROJECT_ROOT = Path(__file__).resolve().parents[1]
VERSION_FILE = PROJECT_ROOT / "ChronoPulseVersion"
LICENSE_FILE_NAME = "ChronoPulseLicenseAgreement.txt"
LICENSE_DISPLAY_NAME = "ChronoPulse License Agreement"
LICENSE_FILE = PROJECT_ROOT / LICENSE_FILE_NAME
CONFIG_TEMPLATE = PROJECT_ROOT / "Packaging/Windows/IFW/config/config.xml.in"
CONTROLLER_TEMPLATE = PROJECT_ROOT / "Packaging/Windows/IFW/config/controller.qs.in"
PACKAGE_TEMPLATE = (
    PROJECT_ROOT
    / "Packaging/Windows/IFW/packages/com.chronopulse.application/meta/package.xml.in"
)
MACOS_PACKAGE_TEMPLATE = (
    PROJECT_ROOT
    / "Packaging/macOS/IFW/packages/com.chronopulse.app/meta/package.xml.in"
)
COMPONENT_SCRIPT = (
    PROJECT_ROOT
    / "Packaging/Windows/IFW/packages/com.chronopulse.application/meta/installscript.qs"
)
BUILD_SCRIPT = PROJECT_ROOT / "Packaging/Windows/build_windows_ifw_installer.ps1"
BOOTSTRAP_SOURCE = (
    PROJECT_ROOT / "Packaging/Windows/Bootstrap/ChronoPulseInstallerBootstrap.cpp"
)
BOOTSTRAP_RESOURCE = (
    PROJECT_ROOT / "Packaging/Windows/Bootstrap/ChronoPulseInstallerBootstrap.rc.in"
)
CMAKE_LISTS = PROJECT_ROOT / "CMakeLists.txt"
README = PROJECT_ROOT / "Packaging/Windows/README_Windows_IFW_Installer.md"


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def read(path: Path) -> str:
    require(path.is_file(), f"Missing file: {path.relative_to(PROJECT_ROOT)}")
    return path.read_text(encoding="utf-8")


def parse_template_xml(path: Path, replacements: dict[str, str]) -> ET.Element:
    text = read(path)
    for marker, value in replacements.items():
        text = text.replace(marker, value)
    return ET.fromstring(text)


def verify_qt_deployment(build: str) -> None:
    """Required modules must be requested, not merely checked after scanning."""
    module_list = re.search(r"\$requiredQtModules\s*=\s*@\((.*?)\)", build, re.DOTALL)
    require(module_list is not None, "Qt deployment needs a shared required-module list")
    modules = re.findall(r'"([A-Za-z0-9]+)"', module_list.group(1))
    require(
        set(modules) == {"Core", "Gui", "Widgets", "Sql", "Network", "PrintSupport",
                         "Multimedia", "MultimediaWidgets"}
        and len(modules) == len(set(modules)),
        "Qt deployment must retain every required module, including PrintSupport",
    )
    request_start = build.find('$deploymentArguments = @(')
    deploy_call = build.find('Invoke-Native $winDeployQt $deploymentArguments')
    require(0 <= request_start < deploy_call, "windeployqt must receive the explicit module arguments")
    request = build[request_start:deploy_call]
    for token in (
        '"--qtpaths", $qtPaths',
        'foreach ($module in $requiredQtModules)',
        'Assert-File $moduleDll "Required Qt module in the selected kit"',
        'Assert-PeArchitecture $moduleDll $targetArchitecture',
        '$deploymentArguments += "--" + $module.ToLowerInvariant()',
        '$deploymentArguments += $stagedExecutable',
    ):
        require(token in request, f"Incomplete Qt module deployment request: {token}")
    require(
        '$qtPaths = Join-Path $resolvedQtRoot "bin\\qtpaths.exe"' in build
        and 'Assert-File $qtPaths "qtpaths.exe from the selected Qt kit"' in build,
        "Qt deployment must resolve paths using the selected kit",
    )
    staged_checks = build[deploy_call:]
    require(
        '$requiredDeploymentFiles += @($requiredQtModules | ForEach-Object { "Qt6{0}.dll" -f $_ })'
        in staged_checks,
        "Required DLL checks must derive from the same modules requested for deployment",
    )
    for token in (
        '"platforms\\qwindows.dll"',
        '"sqldrivers\\qsqlite.dll"',
        'Assert-File (Join-Path $dataDirectory $relativePath) "Required deployed file"',
        'Assert-PeArchitecture $_.FullName $targetArchitecture',
    ):
        require(token in staged_checks, f"Qt deployment must retain staged-file validation: {token}")


def main() -> int:
    version = read(VERSION_FILE).strip()
    version_match = re.fullmatch(
        r"([0-9]+\.[0-9]+(?:\.[0-9]+){0,2})(?:[A-Za-z][A-Za-z0-9]*)?", version)
    require(
        version_match is not None,
        f"Invalid ChronoPulseVersion: {version!r}",
    )
    component_parts = version_match[1].split(".")
    component_version = ".".join(component_parts + ["0"] * max(0, 3 - len(component_parts)))

    config = parse_template_xml(
        CONFIG_TEMPLATE,
        {"@CHRONOPULSE_VERSION@": version, "@IFW_COMPONENT_VERSION@": component_version},
    )
    require(config.findtext("Version") == component_version, "Installer version must be numeric")
    require(config.findtext("ControlScript") == "controller.qs", "ControlScript not configured")
    require(
        config.findtext("TargetDir") == "@ApplicationsDirX64@/ChronoPulse",
        "Unexpected Windows target directory",
    )
    require(
        config.findtext("MaintenanceToolName") == "ChronoPulseMaintenanceTool",
        "Unexpected maintenance-tool name",
    )
    require(
        config.findtext("RepositorySettingsPageVisible") == "false",
        "Repository settings should remain hidden",
    )

    package = parse_template_xml(
        PACKAGE_TEMPLATE,
        {
            "@IFW_COMPONENT_VERSION@": component_version,
            "@RELEASE_DATE@": "2026-07-22",
        },
    )
    require(package.findtext("Version") == component_version, "Component version mismatch")
    require(package.findtext("Essential") == "true", "Application component must remain essential")
    require(package.findtext("ForcedInstallation") == "true", "Application component must remain forced")

    license_entry = package.find("Licenses/License")
    require(license_entry is not None, "Windows package must declare a license agreement")
    require(
        license_entry.get("name") == LICENSE_DISPLAY_NAME,
        "Windows package uses the wrong license display name",
    )
    require(
        license_entry.get("file") == LICENSE_FILE_NAME,
        "Windows package references the wrong license file",
    )
    license_text = read(LICENSE_FILE)
    require(license_text.startswith("MIT License"), "Unexpected license agreement content")

    macos_package = parse_template_xml(
        MACOS_PACKAGE_TEMPLATE,
        {
            "@CHRONOPULSE_VERSION@": version,
            "@IFW_COMPONENT_VERSION@": component_version,
            "@RELEASE_DATE@": "2026-07-22",
        },
    )
    macos_license_entry = macos_package.find("Licenses/License")
    require(macos_license_entry is not None, "macOS package must retain its license agreement")
    require(
        license_entry.attrib == macos_license_entry.attrib,
        "Windows and macOS packages must reference the same license agreement",
    )

    controller = read(CONTROLLER_TEMPLATE)
    require(
        "function Controller()" in controller,
        "Controller function is missing",
    )
    for forbidden in (
        "installer.setUpdater()",
        "installer.setTemporaryRepositories",
        'installer.value("TargetDir")',
    ):
        require(
            forbidden not in controller,
            f"Internal installer controller still performs fragile update-mode switching: {forbidden}",
        )

    build = read(BUILD_SCRIPT)
    verify_qt_deployment(build)
    cmake_lists = read(CMAKE_LISTS)
    require(
        "set(CMAKE_DISABLE_FIND_PACKAGE_WrapVulkanHeaders TRUE CACHE BOOL" in cmake_lists,
        "Windows CMake configuration must disable Qt's optional Vulkan-header probe",
    )
    require(
        cmake_lists.index("CMAKE_DISABLE_FIND_PACKAGE_WrapVulkanHeaders")
        < cmake_lists.index("find_package(QT NAMES Qt6"),
        "The Vulkan-header probe must be disabled before Qt is discovered",
    )
    require(
        '"-DCMAKE_DISABLE_FIND_PACKAGE_WrapVulkanHeaders=TRUE"' in build,
        "Windows packaging must explicitly disable Qt's optional Vulkan-header probe",
    )
    require(
        '$componentVersion = ($componentParts -join ".")' in build,
        "Build script must retain every component-version field",
    )
    require('$componentParts[0..2]' not in build, "Build script still truncates component versions")

    for token in (
        '$licenseAgreementFileName = "ChronoPulseLicenseAgreement.txt"',
        '$licenseAgreementDisplayName = "ChronoPulse License Agreement"',
        '$licenseAgreementPath = Join-Path $projectRoot $licenseAgreementFileName',
        'Assert-File $licenseAgreementPath "ChronoPulse license agreement"',
        '[xml]$packageDocument = $packageXml',
        '$packageDocument.Package.Licenses.License',
        'Copy-Item -LiteralPath $licenseAgreementPath -Destination (Join-Path $metaDirectory $licenseAgreementFileName) -Force',
        'Assert-File (Join-Path $metaDirectory $licenseAgreementFileName) "Staged ChronoPulse license agreement"',
    ):
        require(token in build, f"Windows builder does not stage and validate the license: {token}")

    for token in (
        'config\\controller.qs.in',
        'Join-Path $configDirectory "controller.qs"',
        '.Replace("@CHRONOPULSE_VERSION@", $version)',
        '$repoGen = Join-Path $ifwBin "repogen.exe"',
        'Assert-File $repoGen "Qt Installer Framework repogen.exe"',
        '$singleExePayloadDirectory = Join-Path $ifwWorkDirectory "single-exe-payload"',
        '$internalInstallerPath = Join-Path $singleExePayloadDirectory "ChronoPulse-IFW-Setup.exe"',
        '$repositoryDirectory = Join-Path $singleExePayloadDirectory "repository"',
        'Invoke-Native $repoGen',
        'Assert-File (Join-Path $repositoryDirectory "Updates.xml")',
        'Compress-Archive',
        '$payloadArchivePath',
        'ChronoPulseInstallerBootstrap.cpp',
        'ChronoPulseInstallerBootstrap.rc.in',
        'Invoke-Native $windRes',
        'Invoke-Native $gpp',
        '"-municode"',
        '"-mwindows"',
        '"-static"',
        '"-static-libgcc"',
        '"-static-libstdc++"',
        '$objDump = Join-Path $resolvedMinGwBin "objdump.exe"',
        'libwinpthread-1.dll',
        'libgcc_s_seh-1.dll',
        'libstdc++-6.dll',
        'ChronoPulse-Setup-$version-Windows-$targetArchitecture.exe',
        'Distribute only the setup executable',
        '"-ladvapi32"',
    ):
        require(token in build, f"Build script does not create the single executable correctly: {token}")

    bootstrap_link = build.index('Invoke-Native $gpp')
    require(
        build.index('"-static"', bootstrap_link)
        < build.index('$bootstrapSource', bootstrap_link),
        "Full static linkage must be enabled before the bootstrap object is linked",
    )
    require(
        'The setup bootstrap still depends on $runtimeDll' in build,
        "Build script must fail when a MinGW runtime DLL remains imported",
    )

    require(
        'Compress-Archive -Path (Join-Path $bundleDirectory "*")' not in build,
        "Build script still publishes the old external bundle",
    )
    require(
        "Installer-Bundle.zip" not in build.replace('$legacyBundleZipPath = Join-Path $outputDirectory "ChronoPulse-$version-Windows-x64-Installer-Bundle.zip"', ""),
        "Build script still creates a distributable installer bundle ZIP",
    )

    bootstrap = read(BOOTSTRAP_SOURCE)
    for token in (
        'constexpr int kPayloadResourceId = 201',
        'FindResourceW(',
        'RT_RCDATA',
        'ChronoPulseInstallerPayload.zip',
        'ChronoPulse-IFW-Setup.exe',
        'repository',
        'Updates.xml',
        'Expand-Archive',
        'CreateProcessW(',
        'CommandLineToArgvW(',
        'removeTemporaryDirectory(',
        'fs::remove_all(',
        'Please download the setup executable again',
        'findExistingInstallation(',
        'maintenanceToolInDirectory(',
        'ChronoPulseMaintenanceTool.exe',
        'maintenancetool.exe',
        'SOFTWARE\\\\Microsoft\\\\Windows\\\\CurrentVersion\\\\Uninstall',
        'RegOpenKeyExW(',
        'InstallLocation',
        'ProgramW6432',
        'ProgramFiles',
        'LOCALAPPDATA',
        'utf8PercentEncodeFileUrl(',
        'L"--set-temp-repository"',
        'L"--start-updater"',
        '*existingInstallation->maintenanceTool',
        'internalSetup,',
    ):
        require(token in bootstrap, f"Bootstrap source missing required behavior: {token}")

    require(
        bootstrap.index('*existingInstallation->maintenanceTool')
        < bootstrap.rindex('internalSetup,'),
        "Existing installations must be routed to the maintenance tool before fresh install fallback",
    )
    require(
        'installer.setUpdater()' not in bootstrap,
        "Bootstrap should not depend on controller-script updater switching",
    )

    resource = read(BOOTSTRAP_RESOURCE)
    for token in (
        '#define IDR_CHRONOPULSE_PAYLOAD 201',
        'RCDATA "@PAYLOAD_PATH@"',
        'ICON "@ICON_PATH@"',
        'ChronoPulse Setup',
        '@CHRONOPULSE_VERSION@',
        '@FILE_VERSION_COMMAS@',
    ):
        require(token in resource, f"Bootstrap resource template missing: {token}")

    component_script = read(COMPONENT_SCRIPT)
    require(
        'component.addStopProcessForUpdateRequest("ChronoPulse.exe")' in component_script,
        "Updater must request that ChronoPulse.exe be stopped",
    )

    # The runtime operation is generated per kit. MinGW must not acquire an
    # MSVC prerequisite, while MSVC must ship the file its IFW script executes.
    for token in (
        '$componentScript.Replace("@VC_REDIST_FILE@", $vcRedistFile)',
        'Copy-Item -LiteralPath $vcRedistPath -Destination (Join-Path $dataDirectory $vcRedistFile)',
        '"--no-compiler-runtime"',
        'Assert-PeArchitecture $builtExecutable $targetArchitecture',
        'Assert-PeArchitecture $_.FullName $targetArchitecture',
        'Assert-PeArchitecture $installerPath $targetArchitecture',
        '"/MT"',
        '"-G", "Ninja"',
    ):
        require(token in build, f"Missing Windows architecture/runtime safeguard: {token}")
    for token in (
        'var vcRedistFile = "@VC_REDIST_FILE@"',
        'if (vcRedistFile !== "")',
        'component.addElevatedOperation(',
        '"Execute", "{0,1638,3010}"',
        '"/install", "/quiet", "/norestart"',
    ):
        require(token in component_script, f"Missing MSVC installer prerequisite: {token}")

    tools = read(PROJECT_ROOT / "Packaging/Windows/WindowsBuildTools.ps1")
    require('& $env:ComSpec' not in tools,
            "Do not pass the nested cmd command through PowerShell native argument binding")
    for token in (
        '[Diagnostics.ProcessStartInfo]::new()',
        '$startInfo.UseShellExecute = $false',
        '$startInfo.StandardOutputEncoding = [Text.Encoding]::Unicode',
        "$startInfo.EnvironmentVariables['CHRONOPULSE_VS_COMMAND'] = $DeveloperCommand",
        '/d /v:off /u /s /c',
        '$process.StandardOutput.ReadToEnd()',
        '$process.ExitCode -ne 0',
        "$variables['VSCMD_ARG_TGT_ARCH'] -ne $Architecture",
    ):
        require(token in tools, f"Missing Visual Studio setup quoting safeguard: {token}")

    readme = read(README)
    for token in (
        "Installing a newer ChronoPulse version",
        "single setup executable",
        "Distribute only",
        "%TEMP%\\ChronoPulseSetup_*",
        "No internet connection",
        "There is no ZIP",
        "RCDATA",
        "installed maintenance tool",
        "--start-updater",
        "Windows uninstall registry",
    ):
        require(token in readme, f"README does not document the seamless single-EXE workflow: {token}")
    for token in (LICENSE_DISPLAY_NAME, LICENSE_FILE_NAME):
        require(token in readme, f"README does not document Windows license packaging: {token}")
    require("keep the generated `repository` folder" not in readme, "README still requires a visible repository folder")

    print(f"Windows seamless Qt IFW upgrade contract verified for ChronoPulse {version}.")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (AssertionError, ET.ParseError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        raise SystemExit(1)
