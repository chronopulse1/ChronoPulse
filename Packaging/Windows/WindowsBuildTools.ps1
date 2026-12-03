# Windows packaging helpers. Keep discovery separate from the build driver so
# it can be exercised with fixture kits without compiling or installing Qt.
# Compatible with Windows PowerShell 5.1; importing this file performs no build.

function Get-StableTextId([string]$Text)
{
    # Hash opaque text. A cache identity can contain separators such as '|'
    # that are deliberately not valid in Windows filesystem paths.
    $sha256 = [Security.Cryptography.SHA256]::Create()
    try {
        $bytes = [Text.Encoding]::UTF8.GetBytes($Text)
        $hash = $sha256.ComputeHash($bytes)
        return ([BitConverter]::ToString($hash).Replace("-", "").Substring(0, 12))
    }
    finally { $sha256.Dispose() }
}

function Get-StableToolchainId([string]$QtRoot, [string]$Compiler, [string]$Architecture)
{
    # Normalize each real path before composing the key. Never normalize the
    # combined key as a path: Windows rejects its separator characters.
    $qtPath = [IO.Path]::GetFullPath($QtRoot).TrimEnd('\').ToLowerInvariant()
    $compilerPath = [IO.Path]::GetFullPath($Compiler).TrimEnd('\').ToLowerInvariant()
    $target = $Architecture.ToLowerInvariant()
    return Get-StableTextId "$qtPath|$compilerPath|$target"
}

function ConvertTo-CMakePath([string]$Path)
{
    # CMake writes tool paths into quoted strings in generated .cmake files.
    # Native backslashes can become escapes such as \P or \a when reloaded.
    # Normalize real paths here and use CMake's forward-slash representation.
    return [IO.Path]::GetFullPath($Path).Replace('\', '/')
}

function Test-CMakePathCacheNeedsReset([string]$BuildDirectory)
{
    $cache = Join-Path $BuildDirectory "CMakeCache.txt"
    if (-not (Test-Path -LiteralPath $cache -PathType Leaf)) { return $false }
    $content = Get-Content -LiteralPath $cache -Raw
    # Changing -D values alone does not repair an already generated compiler
    # file. Migrate the prior script's cache before CMake can load that file.
    return [bool]($content -match '(?m)^CMAKE_(?:CXX_COMPILER|RC_COMPILER|MT|MAKE_PROGRAM|PREFIX_PATH):[^=\r\n]+=.*\\')
}

function Get-WindowsHostArchitecture
{
    # A PowerShell process running under emulation reports its own architecture
    # in PROCESSOR_ARCHITECTURE; ARCHITEW6432 identifies the actual Windows host.
    $architecture = $env:PROCESSOR_ARCHITEW6432
    if ([string]::IsNullOrWhiteSpace($architecture)) {
        $architecture = $env:PROCESSOR_ARCHITECTURE
    }
    switch ($architecture.ToUpperInvariant()) {
        "ARM64" { return "arm64" }
        "AMD64" { return "x64" }
        default { throw "Windows packaging requires an x64 or ARM64 Windows host." }
    }
}

function Get-PeArchitecture([string]$Path)
{
    # Inspect the target DLL/executable, not its folder name or the architecture
    # of a host-side Qt tool. ARM64EC/ARM64X are deliberately not native ARM64.
    $reader = [IO.BinaryReader]::new([IO.File]::OpenRead($Path))
    try {
        if ($reader.BaseStream.Length -lt 64 -or $reader.ReadUInt16() -ne 0x5a4d) {
            throw "Invalid Windows executable: $Path"
        }
        $reader.BaseStream.Position = 0x3c
        $offset = $reader.ReadUInt32()
        if ($offset -lt 64 -or $offset + 6 -gt $reader.BaseStream.Length) {
            throw "Invalid PE header offset: $Path"
        }
        $reader.BaseStream.Position = $offset
        if ($reader.ReadUInt32() -ne 0x4550) {
            throw "Invalid PE signature: $Path"
        }
        switch ($reader.ReadUInt16()) {
            0x8664 { return "x64" }
            0xaa64 { return "arm64" }
            default { throw "Unsupported PE architecture in $Path (expected x64 or native ARM64)." }
        }
    }
    finally { $reader.Dispose() }
}

function Assert-PeArchitecture([string]$Path, [string]$Expected)
{
    $actual = Get-PeArchitecture $Path
    if ($actual -ne $Expected) {
        throw "Architecture mismatch: $Path is $actual; selected Qt kit is $Expected."
    }
}

function Get-QtKitInfo([string]$Root)
{
    $resolved = (Resolve-Path -LiteralPath $Root).Path
    if (Test-Path -LiteralPath (Join-Path $resolved "windeployqt.exe") -PathType Leaf) {
        $resolved = Split-Path $resolved -Parent
    }
    foreach ($file in @("bin\windeployqt.exe", "bin\Qt6Core.dll", "mkspecs\qconfig.pri")) {
        if (-not (Test-Path -LiteralPath (Join-Path $resolved $file) -PathType Leaf)) {
            throw "Incomplete shared Qt desktop kit: $resolved (missing $file)."
        }
    }
    $qconfig = Get-Content -LiteralPath (Join-Path $resolved "mkspecs\qconfig.pri") -Raw
    $versionMatch = [regex]::Match($qconfig, '(?m)^[ \t]*QT_VERSION[ \t]*=[ \t]*(\d+\.\d+\.\d+)[ \t]*(?:#[^\r\n]*)?\r?$')
    if (-not $versionMatch.Success) {
        throw "Cannot read QT_VERSION from $resolved\mkspecs\qconfig.pri."
    }
    $version = [version]$versionMatch.Groups[1].Value
    if ($version -lt [version]"6.11.0") {
        throw "Qt $version at $resolved is too old; ChronoPulse requires Qt 6.11 or newer for callback-based audio capture."
    }
    $compiler = if (Test-Path -LiteralPath (Join-Path $resolved "lib\Qt6Core.lib")) {
        "msvc"
    }
    elseif ((Test-Path -LiteralPath (Join-Path $resolved "lib\libQt6Core.a")) -or
            (Test-Path -LiteralPath (Join-Path $resolved "lib\libQt6Core.dll.a"))) {
        "mingw"
    }
    else { throw "Cannot identify MSVC or MinGW import libraries in $resolved." }
    $architecture = Get-PeArchitecture (Join-Path $resolved "bin\Qt6Core.dll")
    if ($compiler -eq "mingw" -and $architecture -ne "x64") {
        throw "This packaging script supports MinGW x64 and MSVC x64/ARM64 kits."
    }
    return [pscustomobject]@{
        Root = $resolved
        Version = $version
        Compiler = $compiler
        Architecture = $architecture
    }
}

function Get-WindowsQtKitRoots([string[]]$SearchRoots)
{
    # Accept an installation base, version directory, kit root or bin directory.
    # Keep traversal bounded to the normal Qt layout; never scan whole drives.
    $pending = @($SearchRoots | Where-Object { -not [string]::IsNullOrWhiteSpace($_) })
    $visited = @{}
    for ($depth = 0; $depth -le 2; $depth++) {
        $next = @()
        foreach ($directory in $pending) {
            if (-not (Test-Path -LiteralPath $directory -PathType Container)) { continue }
            $resolved = (Resolve-Path -LiteralPath $directory).Path
            if ($visited.ContainsKey($resolved)) { continue }
            $visited[$resolved] = $true
            $looksLikeKit = $false
            foreach ($marker in @("bin\windeployqt.exe", "windeployqt.exe", "bin\Qt6Core.dll", "mkspecs\qconfig.pri")) {
                if (Test-Path -LiteralPath (Join-Path $resolved $marker) -PathType Leaf) {
                    $looksLikeKit = $true
                    break
                }
            }
            if ($looksLikeKit) {
                # Include incomplete kits so validation can explain rejection.
                $resolved
            }
            elseif ($depth -lt 2) {
                $next += @(Get-ChildItem -LiteralPath $resolved -Directory | Select-Object -ExpandProperty FullName)
            }
        }
        $pending = $next
    }
}

function Find-WindowsQtKit([string]$RequestedRoot, [string[]]$SearchRoots, [string]$HostArchitecture)
{
    if (-not [string]::IsNullOrWhiteSpace($RequestedRoot)) {
        $kit = Get-QtKitInfo $RequestedRoot
        if ($kit.Architecture -eq "arm64" -and $HostArchitecture -ne "arm64") {
            throw "Build the ARM64 installer on Windows ARM64: packaging runs the target's tests."
        }
        return $kit
    }
    $candidates = @()
    $rejections = @()
    foreach ($directory in (Get-WindowsQtKitRoots $SearchRoots)) {
        try {
            $kit = Get-QtKitInfo $directory
            if ($kit.Architecture -eq $HostArchitecture) {
                $candidates += $kit
            }
            else {
                $rejections += "$($kit.Root): Qt $($kit.Version) targets $($kit.Architecture); this host needs $HostArchitecture."
            }
        }
        catch {
            $rejections += $_.Exception.Message
            Write-Verbose $_.Exception.Message
        }
    }
    # Retain MinGW as the x64 default when both compilers have the same Qt
    # version. Snapdragon auto-selection chooses a native ARM64 kit.
    $sortProperties = @(
        @{Expression = 'Version'; Descending = $true}
        @{Expression = { if ($_.Compiler -eq 'mingw') { 0 } else { 1 } }}
        'Root'
    )
    $selected = $candidates | Sort-Object -Property $sortProperties | Select-Object -First 1
    if ($null -eq $selected) {
        $example = if ($HostArchitecture -eq "arm64") {
            'C:\Qt\6.11.2\msvc2022_arm64'
        } else {
            'C:\Qt\6.11.2\mingw_64 (MinGW) or C:\Qt\6.11.2\msvc2022_64 (MSVC)'
        }
        $details = if ($rejections.Count -gt 0) {
            "Rejected kits:`n  " + (($rejections | Select-Object -Unique) -join "`n  ")
        } else {
            "No Qt kit candidates were found in the searched locations."
        }
        throw "No Qt 6.11+ $HostArchitecture desktop kit was found.`nSearched: $($SearchRoots -join '; ')`n$details`nPass -QtRoot to your installed kit directory; examples: $example. Install a Qt 6.11+ $HostArchitecture desktop kit with the Qt Maintenance Tool if none is installed."
    }
    return $selected
}

function Get-MsvcEnvironment(
    [string]$DeveloperCommand,
    [ValidateSet('arm64', 'x64')][string]$Architecture,
    [ValidateSet('arm64', 'x64')][string]$HostArchitecture)
{
    # Windows PowerShell's native argument binder re-quotes a nested cmd /c
    # string. Supply cmd's raw command line through ProcessStartInfo instead.
    # Keep the path in the child environment so spaces, &, parentheses and
    # literal % characters in it are data, not another shell expansion pass.
    $startInfo = [Diagnostics.ProcessStartInfo]::new()
    $startInfo.FileName = $env:ComSpec
    $startInfo.UseShellExecute = $false
    $startInfo.CreateNoWindow = $true
    $startInfo.RedirectStandardOutput = $true
    $startInfo.StandardOutputEncoding = [Text.Encoding]::Unicode
    $startInfo.EnvironmentVariables['CHRONOPULSE_VS_COMMAND'] = $DeveloperCommand
    $startInfo.Arguments = '/d /v:off /u /s /c ""%CHRONOPULSE_VS_COMMAND%" -no_logo -arch={0} -host_arch={1} >nul && set"' -f $Architecture, $HostArchitecture

    $process = [Diagnostics.Process]::new()
    $process.StartInfo = $startInfo
    try {
        [void]$process.Start()
        # Only stdout is redirected, so inherited stderr remains visible and
        # cannot fill a second pipe while we read the Unicode environment dump.
        $output = $process.StandardOutput.ReadToEnd()
        $process.WaitForExit()
        if ($process.ExitCode -ne 0) {
            throw "Visual Studio could not initialize the $Architecture compiler and Windows SDK (exit code $($process.ExitCode))."
        }
    }
    finally { $process.Dispose() }

    $variables = @{}
    foreach ($line in ($output -split '\r?\n')) {
        if ($line -match '^([^=]+)=(.*)$' -and $Matches[1] -ne 'CHRONOPULSE_VS_COMMAND') {
            $variables[$Matches[1]] = $Matches[2]
        }
    }
    if ($variables['VSCMD_ARG_TGT_ARCH'] -ne $Architecture) {
        throw "Visual Studio did not return an initialized $Architecture environment."
    }
    return $variables
}

function Initialize-MsvcEnvironment([string]$Architecture, [string]$RequestedInstall)
{
    # A correctly initialized developer prompt is authoritative. Otherwise use
    # Visual Studio's own setup script, including its SDK INCLUDE/LIB settings.
    if ([string]::IsNullOrWhiteSpace($RequestedInstall) -and
        $env:VSCMD_ARG_TGT_ARCH -eq $Architecture -and (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
        return
    }
    $install = $RequestedInstall
    if ([string]::IsNullOrWhiteSpace($install)) {
        $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
        if (-not (Test-Path -LiteralPath $vswhere)) {
            throw "Visual Studio discovery tool was not found. Use an $Architecture Developer Command Prompt or pass -VsInstallPath."
        }
        $component = if ($Architecture -eq "arm64") {
            "Microsoft.VisualStudio.Component.VC.Tools.ARM64"
        } else { "Microsoft.VisualStudio.Component.VC.Tools.x86.x64" }
        $install = & $vswhere -latest -products '*' -requires $component -property installationPath
        if ($LASTEXITCODE -ne 0 -or [string]::IsNullOrWhiteSpace($install)) {
            throw "Install Visual Studio Desktop development with C++, the $Architecture build tools, and a Windows SDK; or pass -VsInstallPath."
        }
    }
    $developerCommand = Join-Path $install.Trim() "Common7\Tools\VsDevCmd.bat"
    if (-not (Test-Path -LiteralPath $developerCommand -PathType Leaf)) {
        throw "Visual Studio environment script was not found: $developerCommand"
    }
    $hostArchitecture = Get-WindowsHostArchitecture
    $variables = Get-MsvcEnvironment $developerCommand $Architecture $hostArchitecture
    # Import only a successful, architecture-checked setup. Failed setup must
    # not partially replace the packaging process's INCLUDE/LIB/PATH settings.
    foreach ($entry in $variables.GetEnumerator()) {
        [Environment]::SetEnvironmentVariable($entry.Key, $entry.Value, 'Process')
    }
}

function Get-RequiredBuildTool([string]$Name)
{
    $command = Get-Command $Name -CommandType Application -ErrorAction SilentlyContinue
    if ($null -eq $command) { throw "$Name was not found in the Visual Studio build environment. Check the C++ tools and Windows SDK installation." }
    return $command.Source
}

function Find-VcRedistributable([string]$RequestedFile, [string]$Architecture)
{
    $name = "vc_redist.$Architecture.exe"
    if (-not [string]::IsNullOrWhiteSpace($RequestedFile)) {
        $resolved = (Resolve-Path -LiteralPath $RequestedFile).Path
        if ([IO.Path]::GetFileName($resolved) -ine $name) { throw "Expected $name for this Qt kit." }
        return $resolved
    }
    if (-not [string]::IsNullOrWhiteSpace($env:VCToolsRedistDir)) {
        $candidate = Join-Path $env:VCToolsRedistDir $name
        if (Test-Path -LiteralPath $candidate -PathType Leaf) { return $candidate }
    }
    if (-not [string]::IsNullOrWhiteSpace($env:VSINSTALLDIR)) {
        $root = Join-Path $env:VSINSTALLDIR "VC\Redist"
        if (Test-Path -LiteralPath $root) {
            $candidate = Get-ChildItem -LiteralPath $root -Filter $name -File -Recurse |
                Sort-Object @{Expression = { [version]$_.VersionInfo.FileVersionRaw }; Descending = $true} |
                Select-Object -First 1
            if ($null -ne $candidate) { return $candidate.FullName }
        }
    }
    throw "$name was not found. Install the Visual C++ Redistributable files, or pass -VcRedist with the official Microsoft installer matching your compiler."
}
