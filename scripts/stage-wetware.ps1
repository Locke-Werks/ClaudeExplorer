<#
.SYNOPSIS
    Stages the payload of Wetware's installer and records which binaries are ours.

.DESCRIPTION
    Copies Wetware.exe, wethook.exe and the Visual C++ runtime DLLs they need into
    the stage folder. Which DLLs those are is read from the import tables, theirs
    and those of the DLLs themselves, so nothing is missing and nothing is there
    without a reason.

    Every import has to be a runtime DLL that gets staged or a part of Windows.
    Anything else stops the script, Qt above all: this app has none.

    Not `cmake --install`, which is Claude Explorer's payload.

    Writes build/payload-ours-wetware.txt for the signing step. The runtime DLLs
    are not on it, they come signed by Microsoft.

.PARAMETER BuildDir
    The configured build tree.

.PARAMETER Config
    The MSVC configuration to take the programs from. Not Debug, whose runtime
    may not be shipped.

.PARAMETER StageDir
    Where to. Must not exist or be empty: a file left from an earlier run would
    be shipped.

.PARAMETER App
    Another Wetware.exe than the one of the build tree, for a test of this script.
#>

[CmdletBinding()]
param(
    [string] $BuildDir = 'build/wetware',
    [string] $Config   = 'Release',
    [string] $StageDir = 'stage-wetware',
    [string] $OursFile = 'build/payload-ours-wetware.txt',
    [string] $App      = ''
)

$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)

if (Test-Path "$StageDir/*") {
    throw "$StageDir is not empty. Take it away or name another -StageDir."
}

# The tools and the runtime of the compiler that built the programs, and not of
# whatever Visual Studio is found first.
$cache = Join-Path $BuildDir 'CMakeCache.txt'
if (-not (Test-Path $cache)) { throw "$BuildDir is not a configured build tree" }
$linker = (Select-String -Path $cache -Pattern '^CMAKE_LINKER:[A-Z]+=(.+)$').Matches[0].Groups[1].Value
if ($linker -notmatch '^(?<vc>.+)[\\/]Tools[\\/]MSVC[\\/](?<version>[\d.]+)[\\/]') {
    throw "$linker is not the linker of a Visual C++ toolset"
}
$vc      = $Matches.vc
$toolset = [version] $Matches.version
$dumpbin = Join-Path (Split-Path $linker -Parent) 'dumpbin.exe'
if (-not (Test-Path $dumpbin)) { throw "$dumpbin not found" }

$redist = Get-ChildItem (Join-Path $vc 'Redist/MSVC') -Directory |
    Where-Object { $_.Name -match '^\d+\.\d+\.\d+$' } |
    Sort-Object { [version] $_.Name } -Descending | Select-Object -First 1
if (-not $redist) { throw "no Visual C++ runtime under $vc\Redist" }

# A program may not run on a runtime older than its toolset.
$have = [version] $redist.Name
if ($have.Major -ne $toolset.Major -or $have.Minor -lt $toolset.Minor) {
    throw "the runtime $have does not fit the toolset $toolset"
}
$crt = @(Get-ChildItem (Join-Path $redist.FullName 'x64') -Directory -Filter 'Microsoft.VC*.CRT')
if ($crt.Count -ne 1) { throw "expected one CRT folder in $($redist.FullName)\x64, found $($crt.Count)" }
$crt = $crt[0].FullName

# Imports and delayed imports.
function Get-Imports([string] $path) {
    $lines = & $dumpbin /nologo /dependents $path
    if ($LASTEXITCODE -ne 0) { throw "dumpbin failed on $path" }
    $names = @($lines | Where-Object { $_ -match '^\s+(\S+\.(dll|drv|exe))\s*$' } | ForEach-Object { $_.Trim() })
    # Every program imports something. None means that the reading went wrong.
    if ($names.Count -eq 0) { throw "no imports found in $path" }
    return $names
}

# By what the file says it belongs to. A runtime or a Qt that some installer put
# into System32 is there on this machine only.
function Test-Windows([string] $name) {
    if ($name -match '^(api|ext)-ms-') { return $true }
    $file = Join-Path ([Environment]::SystemDirectory) $name
    return (Test-Path $file) -and
           (Get-Item $file).VersionInfo.ProductName -match '^Microsoft.{0,2} Windows.{0,2} Operating System$'
}

New-Item -ItemType Directory -Force -Path $StageDir | Out-Null
$StageDir = (Resolve-Path $StageDir).Path

if (-not $App) { $App = Join-Path $BuildDir "bin/$Config/Wetware.exe" }
$sources = [ordered]@{
    'Wetware.exe' = $App
    'wethook.exe' = Join-Path $BuildDir "bin/$Config/wethook.exe"
}
$ours = @()
foreach ($name in $sources.Keys) {
    if (-not (Test-Path $sources[$name])) { throw "$($sources[$name]) is missing" }
    Copy-Item $sources[$name] (Join-Path $StageDir $name)
    $ours += Join-Path $StageDir $name
}

$queue = [System.Collections.Generic.Queue[string]]::new([string[]] $sources.Keys)
while ($queue.Count -gt 0) {
    $name = $queue.Dequeue()
    foreach ($import in Get-Imports (Join-Path $StageDir $name)) {
        if (Test-Path (Join-Path $StageDir $import)) { continue }

        $runtime = Join-Path $crt $import
        if ($import -match '^Qt\d') {
            throw "$name imports $import; Wetware has no Qt"
        } elseif (Test-Path $runtime) {
            # The installer runs it while no other file is there yet.
            if ($name -eq 'wethook.exe') { throw "wethook.exe imports $import; it has to stand alone" }
            Copy-Item $runtime $StageDir
            $queue.Enqueue($import)
        } elseif (-not (Test-Windows $import)) {
            throw "$name imports $import, which is neither the Visual C++ runtime nor a part of Windows"
        }
    }
}

foreach ($dll in Get-ChildItem $StageDir -Filter *.dll) {
    $sig = Get-AuthenticodeSignature $dll.FullName
    if ($sig.Status -ne 'Valid') { throw "$($dll.Name) is $($sig.Status)" }
}

New-Item -ItemType Directory -Force -Path (Split-Path $OursFile -Parent) | Out-Null
$ours | Set-Content $OursFile -Encoding utf8

$files = Get-ChildItem $StageDir -Recurse -File
$mb    = [math]::Round(($files | Measure-Object Length -Sum).Sum / 1MB, 1)
Write-Host ("staged {0} files, {1} MB, runtime {2}" -f $files.Count, $mb, $have)
$files | Sort-Object Length -Descending |
    ForEach-Object { '  {0,8:N0} KB  {1}' -f ($_.Length / 1KB), $_.Name }
