[CmdletBinding()]
param(
    [string]$QtRoot = $env:QT_ROOT,
    [string]$MinGwBin = $env:MINGW_BIN,
    [string]$IfwRoot = $env:QT_IFW_ROOT,
    [string]$VsInstallPath,
    [string]$VcRedist,
    [switch]$Clean
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

function Write-Step([string]$Message)
{
    Write-Host ""
    Write-Host "==> $Message" -ForegroundColor Cyan
}

function Get-CommandPath([string]$Name)
{
    $command = Get-Command $Name -ErrorAction SilentlyContinue
    if ($null -ne $command) {
        return $command.Source
    }
    return $null
}

function Assert-File([string]$Path, [string]$Description)
{
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "$Description was not found: $Path"
    }
}

function Get-StableProjectId([string]$Path)
{
    $normalizedPath = [System.IO.Path]::GetFullPath($Path).TrimEnd('\').ToLowerInvariant()
    return Get-StableTextId $normalizedPath
}

function Repair-FutureProjectTimestamps([string]$Root)
{
    # ZIP timestamps do not carry a time-zone. A ZIP created on a UTC machine
    # can therefore extract on Windows with source files several hours in the
    # future. Ninja then sees a CMake input newer than build.ninja and repeats
    # "Re-running CMake" forever. Normalize only genuinely future source files.
    $now = Get-Date
    $futureCutoff = $now.AddMinutes(2)
    $safeTimestamp = $now.AddMinutes(-2)
    $excludedPrefixes = @(
        (Join-Path $Root "build-windows-release"),
        (Join-Path $Root "build-windows-ifw"),
        (Join-Path $Root "Output"),
        (Join-Path $Root ".git")
    ) | ForEach-Object { [System.IO.Path]::GetFullPath($_).TrimEnd('\') + '\' }

    $repaired = 0
    Get-ChildItem -LiteralPath $Root -File -Recurse -Force -ErrorAction Stop |
        ForEach-Object {
            $fullPath = [System.IO.Path]::GetFullPath($_.FullName)
            $excluded = $false
            foreach ($prefix in $excludedPrefixes) {
                if ($fullPath.StartsWith($prefix, [System.StringComparison]::OrdinalIgnoreCase)) {
                    $excluded = $true
                    break
                }
            }

            if (-not $excluded -and $_.LastWriteTime -gt $futureCutoff) {
                $_.LastWriteTime = $safeTimestamp
                $repaired++
            }
        }

    return $repaired
}

function Invoke-Native([string]$Executable, [string[]]$Arguments)
{
    Write-Host ("  " + $Executable + " " + ($Arguments -join " "))
    & $Executable @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "Command failed with exit code $LASTEXITCODE`: $Executable"
    }
}

function Find-QtKit([string]$RequestedRoot)
{
    $searchRoots = @("C:\Qt", (Join-Path $env:USERPROFILE "Qt"))
    # Developer prompts and custom installations can put Qt outside the defaults.
    # These are discovery hints; an explicit -QtRoot (or QT_ROOT) stays authoritative.
    if (-not [string]::IsNullOrWhiteSpace($env:QTDIR)) { $searchRoots += $env:QTDIR }
    $deploymentTool = Get-CommandPath "windeployqt.exe"
    if (-not [string]::IsNullOrWhiteSpace($deploymentTool)) { $searchRoots += Split-Path $deploymentTool -Parent }
    return Find-WindowsQtKit $RequestedRoot ($searchRoots | Select-Object -Unique) (Get-WindowsHostArchitecture)
}

function Get-MinGwCandidate([string]$Bin)
{
    # Validate the target, not the folder name: an x86 compiler can be stored
    # in a directory ending in "_64". Keep packaging tools from the same kit.
    foreach ($tool in @("g++.exe", "gcc.exe", "windres.exe", "objdump.exe")) {
        if (-not (Test-Path -LiteralPath (Join-Path $Bin $tool) -PathType Leaf)) {
            throw "Missing $tool in $Bin"
        }
    }
    $compiler = Join-Path $Bin "g++.exe"
    $versionOutput = @(& $compiler -dumpfullversion 2>$null)
    $versionExitCode = $LASTEXITCODE
    $versionText = ($versionOutput -join "").Trim()
    if ($versionExitCode -ne 0 -or $versionText -notmatch '^\d+\.\d+(?:\.\d+)?$') {
        throw "Could not read the GCC version from $compiler"
    }
    foreach ($tool in @("g++.exe", "gcc.exe")) {
        $targetOutput = @(& (Join-Path $Bin $tool) -dumpmachine 2>$null)
        $targetExitCode = $LASTEXITCODE
        $target = ($targetOutput -join "").Trim()
        if ($targetExitCode -ne 0 -or $target -ne "x86_64-w64-mingw32") {
            throw "$tool in $Bin targets '$target'; a 64-bit Windows MinGW compiler is required."
        }
    }
    return [pscustomobject]@{
        Bin = $Bin
        Version = [version]$versionText
        VersionText = $versionText
    }
}

function Find-MinGwBin([string]$RequestedBin, [string]$ResolvedQtRoot)
{
    $qtBase = Split-Path (Split-Path $ResolvedQtRoot -Parent) -Parent
    $qconfig = Join-Path $ResolvedQtRoot "mkspecs\qconfig.pri"
    $requiredPrefix = $null
    if (Test-Path -LiteralPath $qconfig) {
        $text = Get-Content -LiteralPath $qconfig -Raw
        $majorMatch = [regex]::Match($text, '(?m)^\s*QT_GCC_MAJOR_VERSION\s*=\s*(\d+)\s*$')
        $minorMatch = [regex]::Match($text, '(?m)^\s*QT_GCC_MINOR_VERSION\s*=\s*(\d+)\s*$')
        if ($majorMatch.Success -and $minorMatch.Success) {
            $requiredPrefix = "$($majorMatch.Groups[1].Value).$($minorMatch.Groups[1].Value)"
        }
    }

    $explicit = -not [string]::IsNullOrWhiteSpace($RequestedBin)
    $candidateBins = @()
    if ($explicit) {
        $candidate = (Resolve-Path -LiteralPath $RequestedBin).Path
        if (Test-Path -LiteralPath (Join-Path $candidate "bin\g++.exe")) {
            $candidate = Join-Path $candidate "bin"
        }
        $candidateBins += $candidate
    }
    else {
        $toolsDirectory = Join-Path $qtBase "Tools"
        if (Test-Path -LiteralPath $toolsDirectory -PathType Container) {
            $candidateBins += Get-ChildItem -LiteralPath $toolsDirectory -Directory -ErrorAction SilentlyContinue |
                Where-Object { $_.Name -match '^mingw' } |
                ForEach-Object { Join-Path $_.FullName "bin" }
        }
        $pathCompiler = Get-CommandPath "g++.exe"
        if (-not [string]::IsNullOrWhiteSpace($pathCompiler)) {
            $candidateBins += Split-Path $pathCompiler -Parent
        }
    }

    $valid = @()
    $rejected = @()
    foreach ($candidate in ($candidateBins | Select-Object -Unique)) {
        try {
            $valid += Get-MinGwCandidate $candidate
        }
        catch {
            # Explicit selections must never silently fall back to another kit.
            if ($explicit) { throw }
            $rejected += "$candidate : $($_.Exception.Message)"
        }
    }
    if ($valid.Count -eq 0) {
        $details = if ($rejected.Count -gt 0) { $rejected -join "; " } else { "No compiler candidates found." }
        throw "No usable 64-bit MinGW toolchain was found. Pass -MinGwBin with its bin directory. $details"
    }

    # qconfig records the compiler used to build Qt, not a mandatory exact
    # compiler version for every application. Prefer that version, but permit
    # another installed GCC as Qt Creator does. Compatibility is still checked
    # by the actual configure/build/tests; a version difference is not proof
    # of either compatibility or incompatibility.
    $ordered = @($valid | Sort-Object -Property @{Expression = { $_.Version }; Descending = $true}, Bin)
    $selected = $null
    if (-not [string]::IsNullOrWhiteSpace($requiredPrefix)) {
        $selected = $ordered | Where-Object {
            "$($_.Version.Major).$($_.Version.Minor)" -eq $requiredPrefix
        } | Select-Object -First 1
    }
    if ($null -eq $selected) { $selected = $ordered[0] }
    if (-not [string]::IsNullOrWhiteSpace($requiredPrefix) -and
        "$($selected.Version.Major).$($selected.Version.Minor)" -ne $requiredPrefix) {
        Write-Warning "Qt was built with GCC $requiredPrefix; using GCC $($selected.VersionText) from $($selected.Bin). Compatibility is not guaranteed. If build or runtime checks fail, use the toolchain matching Qt. Use -MinGwBin to select the compiler used by your working Qt Creator kit."
    }
    Write-Host "Selected MinGW GCC $($selected.VersionText): $($selected.Bin)"
    return $selected.Bin
}

function Find-QtTool([string]$ToolName, [string]$QtBase)
{
    $fromPath = Get-CommandPath $ToolName
    if ($null -ne $fromPath) {
        return $fromPath
    }

    $patterns = switch ($ToolName.ToLowerInvariant()) {
        "cmake.exe" { @("Tools\CMake_64\bin\cmake.exe", "Tools\CMake\bin\cmake.exe") }
        "ninja.exe" { @("Tools\Ninja\ninja.exe") }
        default { @() }
    }

    foreach ($relativePath in $patterns) {
        $candidate = Join-Path $QtBase $relativePath
        if (Test-Path -LiteralPath $candidate -PathType Leaf) {
            return $candidate
        }
    }
    throw "$ToolName was not found. Install it with the Qt Maintenance Tool or add it to PATH."
}

function Find-BinaryCreator([string]$RequestedRoot, [string]$QtBase)
{
    if (-not [string]::IsNullOrWhiteSpace($RequestedRoot)) {
        $resolved = (Resolve-Path -LiteralPath $RequestedRoot).Path
        $direct = Join-Path $resolved "binarycreator.exe"
        $inBin = Join-Path $resolved "bin\binarycreator.exe"
        if (Test-Path -LiteralPath $direct -PathType Leaf) { return $direct }
        if (Test-Path -LiteralPath $inBin -PathType Leaf) { return $inBin }
        throw "binarycreator.exe was not found below -IfwRoot $resolved"
    }

    $fromPath = Get-CommandPath "binarycreator.exe"
    if ($null -ne $fromPath) {
        return $fromPath
    }

    $ifwParents = @(
        (Join-Path $QtBase "Tools\QtInstallerFramework"),
        (Join-Path $QtBase "Tools")
    ) | Where-Object { Test-Path -LiteralPath $_ -PathType Container }

    $candidates = @()
    foreach ($parent in $ifwParents) {
        $candidates += Get-ChildItem -LiteralPath $parent -Filter binarycreator.exe -File -Recurse -ErrorAction SilentlyContinue |
            Where-Object { $_.DirectoryName -match 'QtInstallerFramework|QtIFW' }
    }

    $selected = $candidates | Sort-Object FullName -Descending | Select-Object -First 1
    if ($null -eq $selected) {
        throw "binarycreator.exe was not found. Install Qt Installer Framework with the Qt Maintenance Tool, or pass -IfwRoot."
    }
    return $selected.FullName
}

$scriptDirectory = Split-Path -Parent $MyInvocation.MyCommand.Path
. (Join-Path $scriptDirectory "WindowsBuildTools.ps1")
$projectRoot = (Resolve-Path (Join-Path $scriptDirectory "..\..")).Path
$versionFile = Join-Path $projectRoot "ChronoPulseVersion"
$licenseAgreementFileName = "ChronoPulseLicenseAgreement.txt"
$licenseAgreementDisplayName = "ChronoPulse License Agreement"
$licenseAgreementPath = Join-Path $projectRoot $licenseAgreementFileName
Assert-File $versionFile "ChronoPulse version file"
Assert-File $licenseAgreementPath "ChronoPulse license agreement"
$version = (Get-Content -LiteralPath $versionFile -Raw).Trim()
$versionMatch = [regex]::Match($version, '^([0-9]+\.[0-9]+(?:\.[0-9]+){0,2})(?:[A-Za-z][A-Za-z0-9]*)?$')
if (-not $versionMatch.Success) {
    throw "ChronoPulseVersion contains an invalid installer version: $version"
}

# Keep the release suffix in names/UI; IFW and Windows version resources
# require the numeric components.
$numericVersion = $versionMatch.Groups[1].Value
$componentParts = @($numericVersion -split '\.')
while ($componentParts.Count -lt 3) {
    $componentParts += "0"
}
$componentVersion = ($componentParts -join ".")
$releaseDate = Get-Date -Format "yyyy-MM-dd"

$qtKit = Find-QtKit $QtRoot
$resolvedQtRoot = $qtKit.Root
$targetArchitecture = $qtKit.Architecture
$qtBase = Split-Path (Split-Path $resolvedQtRoot -Parent) -Parent
$resolvedMinGwBin = $null
$vcRedistFile = ""
if ($qtKit.Compiler -eq "mingw") {
    $resolvedMinGwBin = Find-MinGwBin $MinGwBin $resolvedQtRoot
    $compiler = Join-Path $resolvedMinGwBin "g++.exe"
    $gpp = $compiler
    $windRes = Join-Path $resolvedMinGwBin "windres.exe"
    $objDump = Join-Path $resolvedMinGwBin "objdump.exe"
    Assert-File $gpp "g++.exe"
    Assert-File $windRes "windres.exe"
    Assert-File $objDump "objdump.exe"
}
else {
    Initialize-MsvcEnvironment $targetArchitecture $VsInstallPath
    $compiler = Get-RequiredBuildTool "cl.exe"
    $resourceCompiler = Get-RequiredBuildTool "rc.exe"
    $manifestTool = Get-RequiredBuildTool "mt.exe"
    $dumpBin = Get-RequiredBuildTool "dumpbin.exe"
    $vcRedistPath = Find-VcRedistributable $VcRedist $targetArchitecture
    $vcRedistFile = "vc_redist.$targetArchitecture.exe"
}
$cmake = Find-QtTool "cmake.exe" $qtBase
$ninja = Find-QtTool "ninja.exe" $qtBase
$binaryCreator = Find-BinaryCreator $IfwRoot $qtBase
$ifwBin = Split-Path $binaryCreator -Parent
$installerBase = Join-Path $ifwBin "installerbase.exe"
$repoGen = Join-Path $ifwBin "repogen.exe"
$winDeployQt = Join-Path $resolvedQtRoot "bin\windeployqt.exe"
$qtPaths = Join-Path $resolvedQtRoot "bin\qtpaths.exe"

Assert-File $installerBase "Qt Installer Framework installerbase.exe"
Assert-File $repoGen "Qt Installer Framework repogen.exe"
Assert-File $winDeployQt "windeployqt.exe"
Assert-File $qtPaths "qtpaths.exe from the selected Qt kit"

# Keep generated Ninja/CMake and Qt IFW staging files out of OneDrive or any
# other synchronized source directory. Sync clients can rewrite timestamps
# while Ninja is checking them, which can cause an endless CMake regeneration
# loop even when configuration itself succeeds.
$workspaceBase = if (-not [string]::IsNullOrWhiteSpace($env:LOCALAPPDATA)) {
    Join-Path $env:LOCALAPPDATA "ChronoPulseBuild"
}
else {
    Join-Path $env:TEMP "ChronoPulseBuild"
}
$projectWorkspace = Join-Path $workspaceBase (Get-StableProjectId $projectRoot)
# Separate caches when Qt, compiler, or target changes. A previous MinGW/JOM
# configuration must never be reused for an ARM64/MSVC package build.
$toolchainId = Get-StableToolchainId $resolvedQtRoot $compiler $targetArchitecture
$projectWorkspace = Join-Path $projectWorkspace $toolchainId
$buildDirectory = Join-Path $projectWorkspace "build-windows-release"
$ifwWorkDirectory = Join-Path $projectWorkspace "build-windows-ifw"
$outputDirectory = Join-Path $projectRoot "Output\Installers\Windows"
$packagesDirectory = Join-Path $ifwWorkDirectory "packages"
$configDirectory = Join-Path $ifwWorkDirectory "config"
$dataDirectory = Join-Path $packagesDirectory "com.chronopulse.application\data"
$metaDirectory = Join-Path $packagesDirectory "com.chronopulse.application\meta"
$singleExePayloadDirectory = Join-Path $ifwWorkDirectory "single-exe-payload"
$repositoryDirectory = Join-Path $singleExePayloadDirectory "repository"
$internalInstallerPath = Join-Path $singleExePayloadDirectory "ChronoPulse-IFW-Setup.exe"
$payloadArchivePath = Join-Path $ifwWorkDirectory "ChronoPulseInstallerPayload.zip"
$bootstrapResourcePath = Join-Path $ifwWorkDirectory "ChronoPulseInstallerBootstrap.rc"
$bootstrapObjectPath = Join-Path $ifwWorkDirectory "ChronoPulseInstallerBootstrap.res.o"
$installerPath = Join-Path $outputDirectory "ChronoPulse-Setup-$version-Windows-$targetArchitecture.exe"
$installerHashPath = "$installerPath.sha256"
$legacyBundleDirectory = Join-Path $outputDirectory "ChronoPulse-$version-Windows-x64"
$legacyBundleZipPath = Join-Path $outputDirectory "ChronoPulse-$version-Windows-x64-Installer-Bundle.zip"
$legacyBundleHashPath = "$legacyBundleZipPath.sha256"
$legacyBuildDirectory = Join-Path $projectRoot "build-windows-release"
$legacyIfwWorkDirectory = Join-Path $projectRoot "build-windows-ifw"

if (Test-CMakePathCacheNeedsReset $buildDirectory) {
    Write-Step "Clearing the previous CMake configuration containing native backslash paths"
    $Clean = $true
}

$repairedTimestampCount = Repair-FutureProjectTimestamps $projectRoot
if ($repairedTimestampCount -gt 0) {
    Write-Step "Corrected $repairedTimestampCount future-dated source file timestamp(s)"
    # A previously generated Ninja graph may already contain the bad ordering.
    # Start this build from a clean local workspace after repairing timestamps.
    $Clean = $true
}

if ($Clean) {
    Write-Step "Cleaning previous Windows build and installer staging directories"
    Remove-Item -LiteralPath $buildDirectory -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $ifwWorkDirectory -Recurse -Force -ErrorAction SilentlyContinue
    # Remove legacy in-source build trees created by older ChronoPulse scripts.
    Remove-Item -LiteralPath $legacyBuildDirectory -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $legacyIfwWorkDirectory -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Step "Using local non-synchronized build workspace: $projectWorkspace"
New-Item -ItemType Directory -Force -Path $buildDirectory, $outputDirectory | Out-Null

$oldPath = $env:PATH
$env:PATH = (@(
    (Split-Path $cmake -Parent),
    (Split-Path $ninja -Parent),
    (Join-Path $resolvedQtRoot "bin"),
    (Split-Path $compiler -Parent),
    $ifwBin,
    $oldPath
) -join ";")

try {
    Write-Step "Configuring ChronoPulse $version"
    $configureArguments = @(
        "-S", (ConvertTo-CMakePath $projectRoot),
        "-B", (ConvertTo-CMakePath $buildDirectory),
        "-G", "Ninja",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DBUILD_TESTING=ON",
        "-DCMAKE_PREFIX_PATH:PATH=$(ConvertTo-CMakePath $resolvedQtRoot)",
        "-DCMAKE_MAKE_PROGRAM:FILEPATH=$(ConvertTo-CMakePath $ninja)",
        "-DCMAKE_CXX_COMPILER:FILEPATH=$(ConvertTo-CMakePath $compiler)",
        # ChronoPulse does not use Vulkan. Qt's WrapVulkanHeaders lookup is
        # optional, so disable it explicitly to keep Windows package builds
        # free of a misleading missing-Vulkan status message.
        "-DCMAKE_DISABLE_FIND_PACKAGE_WrapVulkanHeaders=TRUE"
    )
    if ($qtKit.Compiler -eq "msvc") {
        $configureArguments += @(
            "-DCMAKE_RC_COMPILER:FILEPATH=$(ConvertTo-CMakePath $resourceCompiler)",
            "-DCMAKE_MT:FILEPATH=$(ConvertTo-CMakePath $manifestTool)"
        )
    }
    Invoke-Native $cmake $configureArguments

    Write-Step "Building the Release executable and calibration numerical tests"
    Invoke-Native $cmake @("--build", $buildDirectory, "--config", "Release", "--parallel")

    $ctest = Join-Path (Split-Path $cmake -Parent) "ctest.exe"
    if (-not (Test-Path -LiteralPath $ctest -PathType Leaf)) {
        throw "ctest.exe was not found beside CMake: $ctest"
    }
    Write-Step "Running deterministic calibration numerical tests"
    Invoke-Native $ctest @("--test-dir", $buildDirectory, "-C", "Release", "--output-on-failure")

    $builtExecutableCandidates = @(
        (Join-Path $buildDirectory "ChronoPulse.exe"),
        (Join-Path $buildDirectory "Release\ChronoPulse.exe")
    )
    $builtExecutable = $builtExecutableCandidates |
        Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } |
        Select-Object -First 1
    if ($null -eq $builtExecutable) {
        throw "The build completed, but ChronoPulse.exe was not found in $buildDirectory"
    }
    Assert-PeArchitecture $builtExecutable $targetArchitecture

    Write-Step "Preparing the Qt Installer Framework package tree"
    Remove-Item -LiteralPath $ifwWorkDirectory -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $configDirectory, $dataDirectory, $metaDirectory | Out-Null

    Copy-Item -LiteralPath $builtExecutable -Destination (Join-Path $dataDirectory "ChronoPulse.exe") -Force

    $templateRoot = Join-Path $scriptDirectory "IFW"
    $configTemplate = Get-Content -LiteralPath (Join-Path $templateRoot "config\config.xml.in") -Raw
    $configXml = $configTemplate.Replace("@CHRONOPULSE_VERSION@", $version).Replace("@IFW_COMPONENT_VERSION@", $componentVersion)
    Set-Content -LiteralPath (Join-Path $configDirectory "config.xml") -Value $configXml -Encoding UTF8

    $controllerTemplate = Get-Content -LiteralPath (Join-Path $templateRoot "config\controller.qs.in") -Raw
    $controllerScript = $controllerTemplate.Replace("@CHRONOPULSE_VERSION@", $version)
    Set-Content -LiteralPath (Join-Path $configDirectory "controller.qs") -Value $controllerScript -Encoding UTF8

    $packageTemplate = Get-Content -LiteralPath (Join-Path $templateRoot "packages\com.chronopulse.application\meta\package.xml.in") -Raw
    $packageXml = $packageTemplate.Replace("@IFW_COMPONENT_VERSION@", $componentVersion).Replace("@RELEASE_DATE@", $releaseDate)

    # Keep the IFW metadata and the staged file synchronized. A stale or
    # misspelled license reference would otherwise fail late inside
    # binarycreator, after the application and runtime deployment work.
    [xml]$packageDocument = $packageXml
    $licenseEntry = @($packageDocument.Package.Licenses.License) |
        Where-Object {
            $_.name -eq $licenseAgreementDisplayName -and
            $_.file -eq $licenseAgreementFileName
        } |
        Select-Object -First 1
    if ($null -eq $licenseEntry) {
        throw "The Windows Qt IFW package metadata does not reference the ChronoPulse license agreement."
    }

    Set-Content -LiteralPath (Join-Path $metaDirectory "package.xml") -Value $packageXml -Encoding UTF8

    $componentScript = Get-Content -LiteralPath (Join-Path $templateRoot "packages\com.chronopulse.application\meta\installscript.qs") -Raw
    $componentScript = $componentScript.Replace("@VC_REDIST_FILE@", $vcRedistFile)
    Set-Content -LiteralPath (Join-Path $metaDirectory "installscript.qs") -Value $componentScript -Encoding UTF8
    Copy-Item -LiteralPath $licenseAgreementPath -Destination (Join-Path $metaDirectory $licenseAgreementFileName) -Force
    Assert-File (Join-Path $metaDirectory $licenseAgreementFileName) "Staged ChronoPulse license agreement"
    Copy-Item -LiteralPath (Join-Path $projectRoot "Icons\windows\ChronoPulse_AppIcon.ico") -Destination (Join-Path $configDirectory "chronopulse.ico") -Force
    Copy-Item -LiteralPath (Join-Path $projectRoot "Icons\windows\png\ChronoPulse_64x64.png") -Destination (Join-Path $configDirectory "chronopulse-window.png") -Force
    Copy-Item -LiteralPath (Join-Path $projectRoot "Icons\ChronoPulse_master_256x256_transparent.png") -Destination (Join-Path $configDirectory "chronopulse-logo.png") -Force

    Write-Step "Deploying Qt and compiler runtime files with windeployqt"
    $stagedExecutable = Join-Path $dataDirectory "ChronoPulse.exe"
    # Keep the deployment request and the required-DLL checks in sync.
    # Import scanning can omit linked modules with no retained symbols in a
    # Release executable. Explicit requests include every packaged module.
    $requiredQtModules = @(
        "Core", "Gui", "Widgets", "Sql", "Network", "PrintSupport",
        "Multimedia", "MultimediaWidgets"
    )
    # MSVC uses the official redistributable, executed by the IFW component.
    # Do not collect arbitrary compiler DLLs from the developer's PATH.
    $runtimeOption = if ($qtKit.Compiler -eq "msvc") { "--no-compiler-runtime" } else { "--compiler-runtime" }
    $deploymentArguments = @(
        "--release",
        $runtimeOption,
        "--no-translations",
        "--qtpaths", $qtPaths,
        "--dir", $dataDirectory
    )
    foreach ($module in $requiredQtModules) {
        $moduleDll = Join-Path $resolvedQtRoot ("bin\Qt6{0}.dll" -f $module)
        Assert-File $moduleDll "Required Qt module in the selected kit"
        Assert-PeArchitecture $moduleDll $targetArchitecture
        $deploymentArguments += "--" + $module.ToLowerInvariant()
    }
    $deploymentArguments += $stagedExecutable
    Invoke-Native $winDeployQt $deploymentArguments
    if ($qtKit.Compiler -eq "msvc") {
        Copy-Item -LiteralPath $vcRedistPath -Destination (Join-Path $dataDirectory $vcRedistFile) -Force
    }

    $requiredDeploymentFiles = @(
        "ChronoPulse.exe",
        "platforms\qwindows.dll",
        "sqldrivers\qsqlite.dll"
    )
    $requiredDeploymentFiles += @($requiredQtModules | ForEach-Object { "Qt6{0}.dll" -f $_ })
    foreach ($relativePath in $requiredDeploymentFiles) {
        Assert-File (Join-Path $dataDirectory $relativePath) "Required deployed file"
    }

    $multimediaPluginDirectory = Join-Path $dataDirectory "multimedia"
    $multimediaPlugin = Get-ChildItem -LiteralPath $multimediaPluginDirectory -Filter *.dll -File -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if ($null -eq $multimediaPlugin) {
        throw "windeployqt did not deploy a Qt Multimedia backend plugin to $multimediaPluginDirectory"
    }
    # This includes plugins and codec DLLs; packaging a mixture can succeed
    # while the installed application fails to load on the destination PC.
    Get-ChildItem -LiteralPath $dataDirectory -Filter *.dll -File -Recurse |
        ForEach-Object { Assert-PeArchitecture $_.FullName $targetArchitecture }

    Write-Step "Creating the seamless single-executable Windows installer"
    Remove-Item -LiteralPath $singleExePayloadDirectory -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $payloadArchivePath -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $bootstrapResourcePath -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $bootstrapObjectPath -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $installerPath -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $installerHashPath -Force -ErrorAction SilentlyContinue

    # Remove output generated by the short-lived v10.3 bundle design. The
    # published Windows artifact is once again one setup executable.
    Remove-Item -LiteralPath $legacyBundleDirectory -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $legacyBundleZipPath -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $legacyBundleHashPath -Force -ErrorAction SilentlyContinue

    New-Item -ItemType Directory -Force -Path $singleExePayloadDirectory | Out-Null

    # The internal Qt IFW installer remains fully offline for first-time
    # installations. For an update, the bootstrap launches the already
    # installed maintenance tool against the local repository extracted beside
    # this internal installer.
    Invoke-Native $binaryCreator @(
        "--offline-only",
        "-t", $installerBase,
        "-c", (Join-Path $configDirectory "config.xml"),
        "-p", $packagesDirectory,
        $internalInstallerPath
    )
    Assert-File $internalInstallerPath "Internal ChronoPulse Qt IFW installer"

    Invoke-Native $repoGen @(
        "-p", $packagesDirectory,
        $repositoryDirectory
    )
    Assert-File (Join-Path $repositoryDirectory "Updates.xml") "Generated local update repository"

    # Package the internal installer and its repository into one ZIP. This ZIP
    # is not distributed separately; it is embedded as RCDATA in the final
    # bootstrap executable and extracted to %TEMP% only while setup is running.
    Compress-Archive `
        -Path (Join-Path $singleExePayloadDirectory "*") `
        -DestinationPath $payloadArchivePath `
        -CompressionLevel Optimal `
        -Force
    Assert-File $payloadArchivePath "Embedded installer payload archive"

    $bootstrapTemplateRoot = Join-Path $scriptDirectory "Bootstrap"
    $bootstrapSource = Join-Path $bootstrapTemplateRoot "ChronoPulseInstallerBootstrap.cpp"
    $bootstrapResourceTemplate = Join-Path $bootstrapTemplateRoot "ChronoPulseInstallerBootstrap.rc.in"
    Assert-File $bootstrapSource "ChronoPulse installer bootstrap source"
    Assert-File $bootstrapResourceTemplate "ChronoPulse installer bootstrap resource template"

    $fileVersionParts = @($componentParts)
    while ($fileVersionParts.Count -lt 4) {
        $fileVersionParts += "0"
    }
    $fileVersionCommas = ($fileVersionParts[0..3] -join ",")

    # windres accepts forward slashes in quoted resource paths and avoids the
    # backslash escaping ambiguity of Windows RC string literals.
    $iconResourcePath = (Join-Path $projectRoot "Icons\windows\ChronoPulse_AppIcon.ico").Replace("\", "/")
    $payloadResourcePath = $payloadArchivePath.Replace("\", "/")
    $resourceTemplate = Get-Content -LiteralPath $bootstrapResourceTemplate -Raw
    $resourceScript = $resourceTemplate.Replace("@ICON_PATH@", $iconResourcePath).Replace("@PAYLOAD_PATH@", $payloadResourcePath).Replace("@FILE_VERSION_COMMAS@", $fileVersionCommas).Replace("@CHRONOPULSE_VERSION@", $version)
    Set-Content -LiteralPath $bootstrapResourcePath -Value $resourceScript -Encoding ASCII

    Write-Step "Embedding the updater payload in the final setup executable"
    if ($qtKit.Compiler -eq "mingw") {
        Invoke-Native $windRes @(
            "-i", $bootstrapResourcePath,
            "-o", $bootstrapObjectPath,
            "-O", "coff"
        )

        Invoke-Native $gpp @(
            "-std=c++17",
            "-O2",
            "-DNDEBUG",
            "-municode",
            "-mwindows",
            # The published bootstrap must run before it can unpack any private
            # payload. Full static linkage is therefore required; static-libgcc
            # and static-libstdc++ alone still leave libwinpthread-1.dll dynamic.
            "-static",
            "-static-libgcc",
            "-static-libstdc++",
            $bootstrapSource,
            $bootstrapObjectPath,
            "-o", $installerPath,
            "-lshell32",
            "-luser32",
            "-ladvapi32"
        )
        $importTable = (& $objDump -p $installerPath 2>&1 | Out-String)
        if ($LASTEXITCODE -ne 0) { throw "objdump.exe could not inspect the completed setup executable." }
    }
    else {
        $bootstrapResourceObject = Join-Path $ifwWorkDirectory "ChronoPulseInstallerBootstrap.res"
        $bootstrapCppObject = Join-Path $ifwWorkDirectory "ChronoPulseInstallerBootstrap.obj"
        Invoke-Native $resourceCompiler @("/nologo", "/fo", $bootstrapResourceObject, $bootstrapResourcePath)
        # /MT keeps the bootstrap independent of the redistributable it must
        # first unpack. The Qt application itself uses its kit's normal CRT.
        Invoke-Native $compiler @(
            "/nologo", "/std:c++17", "/EHsc", "/O2", "/MT", "/utf-8", "/DNDEBUG", "/DNOMINMAX",
            "/Fo$bootstrapCppObject", "/Fe$installerPath",
            $bootstrapSource, $bootstrapResourceObject,
            "/link", "/SUBSYSTEM:WINDOWS", "/MACHINE:$targetArchitecture",
            "shell32.lib", "user32.lib", "advapi32.lib"
        )
        $importTable = (& $dumpBin /nologo /dependents $installerPath 2>&1 | Out-String)
        if ($LASTEXITCODE -ne 0) { throw "dumpbin.exe could not inspect the completed setup executable." }
    }
    Assert-File $installerPath "Completed seamless ChronoPulse setup executable"
    Assert-PeArchitecture $installerPath $targetArchitecture
    Write-Step "Verifying that the setup bootstrap has no compiler runtime DLL dependencies"

    $forbiddenRuntimeDlls = @(
        "libwinpthread-1.dll",
        "libgcc_s_seh-1.dll",
        "libgcc_s_dw2-1.dll",
        "libstdc++-6.dll"
    )
    foreach ($runtimeDll in $forbiddenRuntimeDlls) {
        if ($importTable -match [regex]::Escape($runtimeDll)) {
            throw "The setup bootstrap still depends on $runtimeDll. The installer is not standalone."
        }
    }
    if ($importTable -match '(?i)\b(?:vcruntime|msvcp|concrt)\d+[^\s]*\.dll\b') {
        throw "The setup bootstrap still depends on a Visual C++ runtime DLL; /MT linkage is required."
    }

    $installerHash = Get-FileHash -LiteralPath $installerPath -Algorithm SHA256
    Set-Content -LiteralPath $installerHashPath -Value "$($installerHash.Hash.ToLowerInvariant())  $([IO.Path]::GetFileName($installerPath))" -Encoding ASCII

    Write-Host ""
    Write-Host "Seamless Windows installer created successfully:" -ForegroundColor Green
    Write-Host "  $installerPath"
    Write-Host "  $installerHashPath"
    Write-Host ""
    Write-Host "Distribute only the setup executable. Its private update repository is embedded and extracted automatically." -ForegroundColor Yellow
    Write-Host "Qt kit:       $resolvedQtRoot"
    Write-Host "Compiler:     $compiler"
    Write-Host "Architecture: $targetArchitecture"
    Write-Host "Qt IFW:       $ifwBin"
}
finally {
    $env:PATH = $oldPath
}
