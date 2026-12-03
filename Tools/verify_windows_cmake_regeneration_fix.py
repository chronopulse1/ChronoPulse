#!/usr/bin/env python3
"""Verify the Windows packaging safeguards against endless Ninja/CMake regeneration."""

from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "Packaging/Windows/build_windows_ifw_installer.ps1"
README = ROOT / "Packaging/Windows/README_Windows_IFW_Installer.md"
BUILD_TOOLS = ROOT / "Packaging/Windows/WindowsBuildTools.ps1"


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def main() -> int:
    script = SCRIPT.read_text(encoding="utf-8")
    readme = README.read_text(encoding="utf-8")
    build_tools = BUILD_TOOLS.read_text(encoding="utf-8")

    require(
        '$toolchainId = Get-StableToolchainId $resolvedQtRoot $compiler $targetArchitecture' in script,
        "Toolchain identity must hash separately normalized paths",
    )
    require(
        'Get-StableProjectId "$resolvedQtRoot|' not in script,
        "A composite cache key must not be normalized as a Windows path",
    )
    text_hasher = build_tools.split('function Get-StableTextId', 1)[1].split('function Get-StableToolchainId', 1)[0]
    require('GetFullPath' not in text_hasher, "Opaque text hashing must not invoke path normalization")
    for token in (
        '[IO.Path]::GetFullPath($QtRoot)',
        '[IO.Path]::GetFullPath($Compiler)',
        'return Get-StableTextId "$qtPath|$compilerPath|$target"',
    ):
        require(token in build_tools, f"Missing stable toolchain identity contract: {token}")

    for variable, cache_type, source in (
        ('CMAKE_PREFIX_PATH', 'PATH', 'resolvedQtRoot'),
        ('CMAKE_MAKE_PROGRAM', 'FILEPATH', 'ninja'),
        ('CMAKE_CXX_COMPILER', 'FILEPATH', 'compiler'),
        ('CMAKE_RC_COMPILER', 'FILEPATH', 'resourceCompiler'),
        ('CMAKE_MT', 'FILEPATH', 'manifestTool'),
    ):
        token = f'-D{variable}:{cache_type}=$(ConvertTo-CMakePath ${source})'
        require(token in script, f"CMake path must be typed and use forward slashes: {variable}")
    require('if (Test-CMakePathCacheNeedsReset $buildDirectory)' in script,
            "Legacy CMake compiler files must be invalidated before configuring")
    require(script.index('Test-CMakePathCacheNeedsReset $buildDirectory') < script.index('if ($Clean)'),
            "Cache migration must request cleanup before the cleanup step")

    for token in (
        "function Repair-FutureProjectTimestamps",
        "$futureCutoff = $now.AddMinutes(2)",
        "$safeTimestamp = $now.AddMinutes(-2)",
        "$repairedTimestampCount = Repair-FutureProjectTimestamps $projectRoot",
        "$Clean = $true",
    ):
        require(token in script, f"Missing future-timestamp safeguard: {token}")

    require(
        script.index("$repairedTimestampCount = Repair-FutureProjectTimestamps $projectRoot")
        < script.index('Write-Step "Configuring ChronoPulse $version"'),
        "Future timestamps must be repaired before CMake configuration",
    )

    for token in (
        'Join-Path $env:LOCALAPPDATA "ChronoPulseBuild"',
        '$projectWorkspace = Join-Path $workspaceBase (Get-StableProjectId $projectRoot)',
        '$buildDirectory = Join-Path $projectWorkspace "build-windows-release"',
        '$ifwWorkDirectory = Join-Path $projectWorkspace "build-windows-ifw"',
    ):
        require(token in script, f"Missing local build workspace contract: {token}")

    require(
        '$buildDirectory = Join-Path $projectRoot "build-windows-release"' not in script,
        "Windows build directory is still inside the synchronized source tree",
    )
    require(
        '$ifwWorkDirectory = Join-Path $projectRoot "build-windows-ifw"' not in script,
        "Qt IFW staging directory is still inside the synchronized source tree",
    )

    for token in (
        '$legacyBuildDirectory = Join-Path $projectRoot "build-windows-release"',
        '$legacyIfwWorkDirectory = Join-Path $projectRoot "build-windows-ifw"',
        "Remove-Item -LiteralPath $legacyBuildDirectory",
        "Remove-Item -LiteralPath $legacyIfwWorkDirectory",
    ):
        require(token in script, f"Legacy in-source cleanup is incomplete: {token}")

    require("%LOCALAPPDATA%\\ChronoPulseBuild" in readme, "Local workspace is undocumented")
    require("future" in readme.lower() and "timestamp" in readme.lower(), "Timestamp repair is undocumented")

    print("Windows Ninja/CMake regeneration-loop safeguards verified.")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except AssertionError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        raise SystemExit(1)
