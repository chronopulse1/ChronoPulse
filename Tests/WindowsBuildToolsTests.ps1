# Fixture-based discovery tests: no Qt/Visual Studio install or elevation needed.
Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "..\Packaging\Windows\WindowsBuildTools.ps1")

function Assert-Equal($Actual, $Expected, [string]$Message)
{
    if ($Actual -ne $Expected) { throw "$Message (expected $Expected; got $Actual)" }
}

function Assert-Fails([scriptblock]$Action, [string]$Message)
{
    $failed = $false
    try { & $Action | Out-Null } catch { $failed = $true }
    if (-not $failed) { throw $Message }
}

function Get-FailureMessage([scriptblock]$Action)
{
    try { & $Action | Out-Null }
    catch { return $_.Exception.Message }
    throw "Expected an error from the test action."
}

function Write-PeFixture([string]$Path, [UInt16]$Machine)
{
    $bytes = New-Object byte[] 134
    [BitConverter]::GetBytes([UInt16]0x5a4d).CopyTo($bytes, 0)
    [BitConverter]::GetBytes([UInt32]128).CopyTo($bytes, 60)
    [BitConverter]::GetBytes([UInt32]0x4550).CopyTo($bytes, 128)
    [BitConverter]::GetBytes($Machine).CopyTo($bytes, 132)
    [IO.File]::WriteAllBytes($Path, $bytes)
}

function New-KitFixture([string]$Base, [string]$Version, [string]$Name, [UInt16]$Machine, [string]$Compiler)
{
    $kit = Join-Path (Join-Path $Base $Version) $Name
    foreach ($directory in @("bin", "lib", "mkspecs")) {
        New-Item -ItemType Directory -Path (Join-Path $kit $directory) -Force | Out-Null
    }
    Write-PeFixture (Join-Path $kit "bin\Qt6Core.dll") $Machine
    [IO.File]::WriteAllText((Join-Path $kit "bin\windeployqt.exe"), "fixture")
    [IO.File]::WriteAllText((Join-Path $kit "mkspecs\qconfig.pri"), "QT_VERSION = $Version`r`n")
    $library = if ($Compiler -eq "msvc") { "Qt6Core.lib" } else { "libQt6Core.a" }
    [IO.File]::WriteAllText((Join-Path $kit "lib\$library"), "fixture")
    return $kit
}

$temporary = Join-Path ([IO.Path]::GetTempPath()) ("ChronoPulseKitTests_" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $temporary | Out-Null
$previousUnicodeValue = $env:CHRONOPULSE_SETUP_TEST_UNICODE
try {
    # Regression for GetFullPath rejecting the '|' separators in a composed
    # cache key. These paths need not exist: identity generation is lexical.
    $qtPath = 'C:\Qt\6.11.2\msvc2022_arm64'
    $compilerPath = 'C:\Program Files\Microsoft Visual Studio\18\Community\VC\Tools\MSVC\14.51.36231\bin\HostARM64\ARM64\cl.exe'
    $toolchainId = Get-StableToolchainId $qtPath $compilerPath 'arm64'
    Assert-Equal ($toolchainId -match '^[0-9A-F]{12}$') $true "Cache ID must be a legal folder name"
    Assert-Equal (Get-StableToolchainId ($qtPath.ToUpperInvariant() + '\') $compilerPath.ToLowerInvariant() 'ARM64') $toolchainId "Equivalent Windows path spellings must share a cache"
    Assert-Equal ((Get-StableToolchainId $qtPath $compilerPath 'x64') -ne $toolchainId) $true "Target architectures must use different caches"
    Assert-Equal ((Get-StableToolchainId ($qtPath + '-other') $compilerPath 'arm64') -ne $toolchainId) $true "Qt kits must use different caches"
    Assert-Equal ((Get-StableToolchainId $qtPath ($compilerPath + '-other') 'arm64') -ne $toolchainId) $true "Compilers must use different caches"
    Assert-Equal (Get-StableTextId 'a|b|arm64') 'E1C22D2BE4F3' "Opaque keys must hash deterministically without path parsing"

    # Reported SDK PATH contains a repeated separator. Generated CMake files
    # must see forward slashes, preserving spaces and parentheses verbatim.
    $rcPath = 'C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\\arm64\rc.exe'
    $cmakeRcPath = ConvertTo-CMakePath $rcPath
    Assert-Equal $cmakeRcPath 'C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/arm64/rc.exe' "Normalize resource compiler path for CMake"
    Assert-Equal (ConvertTo-CMakePath $cmakeRcPath) $cmakeRcPath "Forward-slash paths remain stable"
    Assert-Equal (Test-CMakePathCacheNeedsReset $temporary) $false "Fresh build needs no cache migration"
    $cachePath = Join-Path $temporary 'CMakeCache.txt'
    foreach ($variable in @('CMAKE_RC_COMPILER', 'CMAKE_MT', 'CMAKE_CXX_COMPILER', 'CMAKE_MAKE_PROGRAM', 'CMAKE_PREFIX_PATH')) {
        [IO.File]::WriteAllText($cachePath, "${variable}:UNINITIALIZED=$rcPath`r`n")
        Assert-Equal (Test-CMakePathCacheNeedsReset $temporary) $true "Legacy backslash cache must be cleared"
        [IO.File]::WriteAllText($cachePath, "${variable}:FILEPATH=$cmakeRcPath`r`n")
        Assert-Equal (Test-CMakePathCacheNeedsReset $temporary) $false "Corrected cache must remain reusable"
    }
    [IO.File]::WriteAllText($cachePath, "UNRELATED_PATH:STRING=C:\Other\file`r`n")
    Assert-Equal (Test-CMakePathCacheNeedsReset $temporary) $false "Unrelated native path must not cause a rebuild"

    $armKit = New-KitFixture $temporary "6.11.2" "renamed-arm-kit" 0xaa64 "msvc"
    $mingwKit = New-KitFixture $temporary "6.11.2" "mingw_64" 0x8664 "mingw"
    $msvcKit = New-KitFixture $temporary "6.11.2" "msvc2022_64" 0x8664 "msvc"
    $oldKit = New-KitFixture $temporary "6.10.1" "msvc2022_arm64" 0xaa64 "msvc"
    Assert-Equal (Find-WindowsQtKit "" @($temporary) "arm64").Root $armKit "ARM64 host must select ARM64"
    Assert-Equal (Find-WindowsQtKit "" @($temporary) "x64").Root $mingwKit "x64 default must retain MinGW at equal Qt versions"
    Assert-Equal (Find-WindowsQtKit $msvcKit @() "x64").Compiler "msvc" "Explicit MSVC x64 selection"
    Assert-Equal (Find-WindowsQtKit $mingwKit @() "arm64").Architecture "x64" "Explicit emulated x64 build on ARM64"
    Assert-Equal (Get-QtKitInfo (Join-Path $armKit "bin")).Root $armKit "Accept the Qt bin directory"
    Assert-Equal (Find-WindowsQtKit "" @($mingwKit) "x64").Root $mingwKit "Discover a direct kit root"
    Assert-Equal (Find-WindowsQtKit "" @((Join-Path $mingwKit "bin")) "x64").Root $mingwKit "Discover a PATH bin directory"
    Assert-Equal (Find-WindowsQtKit "" @((Split-Path $mingwKit -Parent)) "x64").Root $mingwKit "Discover a version directory"
    Assert-Equal (Find-WindowsQtKit $msvcKit @($mingwKit) "x64").Root $msvcKit "Explicit kit overrides discovery hints"

    # Compiler identity must not depend on the MinGW import-library suffix.
    Rename-Item -LiteralPath (Join-Path $mingwKit "lib\libQt6Core.a") -NewName 'libQt6Core.dll.a'
    Assert-Equal (Get-QtKitInfo $mingwKit).Compiler "mingw" "Accept GNU DLL import-library naming"
    [IO.File]::WriteAllText((Join-Path $mingwKit "mkspecs\qconfig.pri"), "  QT_VERSION = 6.11.2 # fixture`r`n")
    Assert-Equal (Get-QtKitInfo $mingwKit).Version ([version]'6.11.2') "Accept whitespace and qmake comments"

    # Failed automatic selection must explain the real rejection and give a
    # host-appropriate example instead of always suggesting an ARM64 kit.
    $oldX64 = New-KitFixture (Join-Path $temporary 'old-only') '6.10.1' 'mingw_64' 0x8664 'mingw'
    $failure = Get-FailureMessage { Find-WindowsQtKit "" @($oldX64) "x64" }
    Assert-Equal ($failure.Contains('Qt 6.10.1')) $true "Report the installed version that was rejected"
    Assert-Equal ($failure.Contains($oldX64)) $true "Report the rejected kit path"
    Assert-Equal ($failure.Contains('msvc2022_64')) $true "Offer an MSVC x64 example"
    Assert-Equal ($failure.Contains('msvc2022_arm64')) $false "Do not offer an ARM64 example on x64"
    $failure = Get-FailureMessage { Find-WindowsQtKit "" @($armKit) "x64" }
    Assert-Equal ($failure.Contains('targets arm64; this host needs x64')) $true "Explain architecture mismatch"
    $missingRoot = Join-Path $temporary 'not-installed'
    $failure = Get-FailureMessage { Find-WindowsQtKit "" @($missingRoot) "arm64" }
    Assert-Equal ($failure.Contains($missingRoot)) $true "List the locations searched"
    Assert-Equal ($failure.Contains('msvc2022_arm64')) $true "Retain the ARM64 example on ARM64"
    $incomplete = New-KitFixture (Join-Path $temporary 'incomplete-only') '6.11.2' 'mingw_64' 0x8664 'mingw'
    Remove-Item -LiteralPath (Join-Path $incomplete 'bin\windeployqt.exe')
    $failure = Get-FailureMessage { Find-WindowsQtKit "" @($incomplete) "x64" }
    Assert-Equal ($failure.Contains('missing bin\windeployqt.exe')) $true "Explain incomplete kits even without the deployment tool"
    Assert-Fails { Find-WindowsQtKit $armKit @() "x64" } "Do not skip target tests for an ARM64 cross-build"
    Assert-Fails { Get-QtKitInfo $oldKit } "Qt older than 6.11 must fail"
    $newX64 = New-KitFixture $temporary "6.12.0" "newer-x64" 0x8664 "msvc"
    Assert-Equal (Find-WindowsQtKit "" @($temporary) "arm64").Root $armKit "Newer x64 must not displace native ARM64"
    Assert-Equal (Find-WindowsQtKit "" @($temporary) "x64").Root $newX64 "Select newest supported x64 Qt"
    Assert-Fails { Assert-PeArchitecture (Join-Path $mingwKit "bin\Qt6Core.dll") "arm64" } "Mixed DLL architectures must fail"

    $badPe = Join-Path $temporary "invalid.dll"
    [IO.File]::WriteAllBytes($badPe, [byte[]]@(0, 1, 2))
    Assert-Fails { Get-PeArchitecture $badPe } "Truncated PE must fail"
    Write-PeFixture $badPe 0xa641
    Assert-Fails { Get-PeArchitecture $badPe } "ARM64EC must not pass as ARM64"
    Write-PeFixture $badPe 0xaa64
    $bytes = [IO.File]::ReadAllBytes($badPe)
    $bytes[128] = 0
    [IO.File]::WriteAllBytes($badPe, $bytes)
    Assert-Fails { Get-PeArchitecture $badPe } "Invalid PE signature must fail"

    $redist = Join-Path $temporary "vc_redist.arm64.exe"
    [IO.File]::WriteAllText($redist, "fixture")
    Assert-Equal (Find-VcRedistributable $redist "arm64") $redist "Explicit runtime installer"
    Assert-Fails { Find-VcRedistributable $redist "x64" } "Do not stage ARM64 runtime for x64"
    Remove-Item -LiteralPath (Join-Path $armKit "lib\Qt6Core.lib")
    Assert-Fails { Get-QtKitInfo $armKit } "Incomplete kit must fail"
    Assert-Fails { Find-WindowsQtKit "" @($temporary) "arm64" } "No compatible native kit must give an error"

    # Exercise real cmd.exe quoting with a fake VsDevCmd. This catches the
    # Windows PowerShell argument-binding failure that a grammar check misses.
    $env:CHRONOPULSE_SETUP_TEST_UNICODE = ([string][char]0x00e9) + ' path=value'
    $originalTarget = $env:VSCMD_ARG_TGT_ARCH
    foreach ($directoryName in @('Visual Studio', 'VS & tools (test) %CHRONOPULSE_QUOTE_LITERAL%!')) {
        $fakeDirectory = Join-Path $temporary $directoryName
        New-Item -ItemType Directory -Path $fakeDirectory | Out-Null
        $fakeSetup = Join-Path $fakeDirectory 'VsDevCmd.bat'
        foreach ($architecture in @('arm64', 'x64')) {
            $batch = @'
@echo off
if not "%~1"=="-no_logo" exit /b 91
if not "%~2"=="-arch=@ARCH@" exit /b 92
if not "%~3"=="-host_arch=@ARCH@" exit /b 93
set "VSCMD_ARG_TGT_ARCH=@ARCH@"
set "CHRONOPULSE_SETUP_TEST_RESULT=ready=with spaces & symbols"
exit /b 0
'@
            [IO.File]::WriteAllText($fakeSetup, ($batch.Replace('@ARCH@', $architecture) -replace '\r?\n', "`r`n"), [Text.Encoding]::ASCII)
            $variables = Get-MsvcEnvironment $fakeSetup $architecture $architecture
            Assert-Equal $variables['VSCMD_ARG_TGT_ARCH'] $architecture "Correct target argument"
            Assert-Equal $variables['CHRONOPULSE_SETUP_TEST_RESULT'] 'ready=with spaces & symbols' "Preserve embedded equals and symbols"
            Assert-Equal $variables['CHRONOPULSE_SETUP_TEST_UNICODE'] $env:CHRONOPULSE_SETUP_TEST_UNICODE "Preserve Unicode environment values"
            Assert-Equal ($variables.ContainsKey('CHRONOPULSE_VS_COMMAND')) $false "Do not import private command variable"
            Assert-Equal $env:VSCMD_ARG_TGT_ARCH $originalTarget "Capture must not mutate the parent environment"
        }
        [IO.File]::WriteAllText($fakeSetup, "@echo off`r`nexit /b 27`r`n", [Text.Encoding]::ASCII)
        Assert-Fails { Get-MsvcEnvironment $fakeSetup 'arm64' 'arm64' } "Failed setup must propagate its exit code"
    }
    Write-Host "Windows cache identity, Qt kit discovery, PE architecture and cmd.exe quoting fixture tests passed."
}
finally {
    $env:CHRONOPULSE_SETUP_TEST_UNICODE = $previousUnicodeValue
    Remove-Item -LiteralPath $temporary -Recurse -Force
}
