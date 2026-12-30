<#
.SYNOPSIS
    Checks that cxhook and wethook share one settings.json without touching each
    other's entries.

.DESCRIPTION
    Claude Explorer and Wetware install, update and uninstall on their own, and
    the hooks in Claude Code's settings.json are the one thing they could fight
    over. This runs both programs against scratch copies of such a file: install
    A, install B, update A, remove A, then the same with A and B swapped. After
    each step it compares the entries of the other app and everything that
    belongs to neither.

    Everything runs under CX_HOOK_ROOT. The real settings.json is only hashed,
    before and after.

.PARAMETER CxHook
    The cxhook.exe to test.

.PARAMETER WetHook
    The wethook.exe to test.

.PARAMETER Released
    A cxhook.exe as it was released, because that is the one on people's
    machines. A copy of it runs, never the installed file. Skipped when it is not
    there, or older than 1.5.0, whose source is known to follow CX_HOOK_ROOT
    everywhere.

.PARAMETER Scratch
    A folder to work in. Each run makes a new one below it and leaves it there,
    for a look at what a failed check saw.
#>

[CmdletBinding()]
param(
    [string] $CxHook   = 'build/vs/bin/Debug/cxhook.exe',
    [string] $WetHook  = 'build/vs/bin/Debug/wethook.exe',
    [string] $Released = "$env:ProgramFiles\Locke Werks\Claude Explorer\cxhook.exe",
    [string] $Scratch  = 'build/test-hooks'
)

$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)

foreach ($exe in $CxHook, $WetHook) {
    if (-not (Test-Path $exe)) { throw "$exe not found. Build it first." }
}
New-Item -ItemType Directory -Force -Path $Scratch | Out-Null
$base = Join-Path (Resolve-Path $Scratch).Path "together-$(Get-Date -Format yyyyMMdd-HHmmss)-$(Get-Random)"
New-Item -ItemType Directory -Path $base | Out-Null

$nine       = 'SessionStart', 'UserPromptSubmit', 'PreToolUse', 'PostToolUse', 'Notification',
              'Stop', 'SubagentStart', 'SubagentStop', 'SessionEnd'
$events     = @{ cx  = $nine
                 wet = $nine + @('PermissionRequest', 'PreCompact', 'Elicitation', 'ConfigChange', 'TeammateIdle') }
$marker    = @{ cx = '_claudeexplorer'; wet = '_wetware' }
$file       = @{ cx = 'cxhook.exe';      wet = 'wethook.exe' }

$failures = New-Object System.Collections.Generic.List[string]
$checks   = 0
$case     = ''
function Check([string] $what, [scriptblock] $test) {
    $script:checks++
    $ok = $false
    try { $ok = [bool] (& $test) } catch { Write-Host "        $_" }
    if (-not $ok) {
        Write-Host "  FAIL  ${case}: $what" -ForegroundColor Red
        $failures.Add("${case}: $what")
    }
}

function RealSettingsHash {
    $real = Join-Path $env:USERPROFILE '.claude\settings.json'
    if (Test-Path $real) { (Get-FileHash $real -Algorithm SHA256).Hash } else { 'none' }
}

function Invoke-Hook([string] $exe, [string] $verb) {
    if (-not $env:CX_HOOK_ROOT -or -not $env:CX_HOOK_ROOT.StartsWith($base)) {
        throw 'refusing to run a hook program outside the scratch folder'
    }
    $script:said = & $exe $verb 2>&1 | Out-String
    $script:code = $LASTEXITCODE
}

function Read-Doc { Get-Content (Join-Path $env:CX_HOOK_ROOT 'settings.json') -Raw | ConvertFrom-Json -AsHashtable }
function Read-Bytes { [Convert]::ToBase64String([IO.File]::ReadAllBytes((Join-Path $env:CX_HOOK_ROOT 'settings.json'))) }

# Whose entry it is: by its marker, or by a command that is the program and
# nothing else. The rule of src/hook/hook.cpp written a second time, on purpose.
function Get-Owner($entry) {
    foreach ($who in 'cx', 'wet') {
        if ($entry.Contains($marker[$who])) { return $who }
    }
    $command = "$($entry['command'])".Trim().Trim('"')
    foreach ($who in 'cx', 'wet') {
        if (($command -split '[\\/]')[-1] -eq $file[$who]) { return $who }
    }
    return 'other'
}

# The entries of one app as text, each with its event, in order.
function Get-Entries($doc, [string] $who) {
    $found = @()
    if ($doc.Contains('hooks')) {
        foreach ($name in $doc['hooks'].Keys) {
            foreach ($group in @($doc['hooks'][$name])) {
                foreach ($entry in @($group['hooks'])) {
                    if ($null -ne $entry -and (Get-Owner $entry) -eq $who) {
                        $found += "$name " + ($entry | ConvertTo-Json -Depth 50 -Compress)
                    }
                }
            }
        }
    }
    return $found -join "`n"
}

# The file without the entries of both apps and without what only they needed.
function Get-Rest($doc) {
    $rest = $doc | ConvertTo-Json -Depth 50 | ConvertFrom-Json -AsHashtable
    if ($rest.Contains('hooks')) {
        foreach ($name in @($rest['hooks'].Keys)) {
            $groups = @()
            foreach ($group in @($rest['hooks'][$name])) {
                $before = @($group['hooks']).Count
                $kept   = @(@($group['hooks']) | Where-Object { (Get-Owner $_) -eq 'other' })
                if ($kept.Count -eq 0 -and $before -gt 0) { continue }
                $group['hooks'] = $kept
                $groups += $group
            }
            if ($groups.Count -eq 0) { $rest['hooks'].Remove($name) } else { $rest['hooks'][$name] = $groups }
        }
        if ($rest['hooks'].Count -eq 0) { $rest.Remove('hooks') }
    }
    return $rest | ConvertTo-Json -Depth 50 -Compress
}

function CountLines([string] $text) { if ($text) { @($text -split "`n").Count } else { 0 } }

# One entry for each event of that app, and none for another event.
function Test-Whole([string] $entries, [string] $who) {
    $names = @($entries -split "`n" | ForEach-Object { ($_ -split ' ')[0] })
    -not (Compare-Object $events[$who] $names)
}

# ------------------------------------------------------------------ the seeds

$plain = @'
{
  "model": "opus",
  "permissions": { "defaultMode": "plan", "allow": ["Bash(git status)"] },
  "hooks": {
    "SessionStart": [
      { "matcher": "startup|resume",
        "hooks": [ { "type": "command", "command": "\"C:\\Program Files\\Somebody Else\\tool.exe\" resume", "timeout": 30 } ] }
    ],
    "PreCompact": [ { "hooks": [ { "type": "command", "command": "notes.cmd" } ] } ]
  }
}
'@

# Commands that mention both programs and belong to neither app, a group and an
# event that somebody left empty, and one group that holds entries of all three.
$lookalikes = @'
{
  "hooks": {
    "PreToolUse": [
      { "matcher": "Bash", "hooks": [
        { "type": "command", "command": "\"C:\\tools\\cxhook.exe\" --verbose" },
        { "type": "command", "command": "C:/tools/wethook.exe status" },
        { "type": "command", "command": "wethook.exe.cmd" },
        { "type": "command", "command": "\"C:\\cxhook.exe\\wetware.cmd\"" } ] },
      { "matcher": "Edit", "hooks": [] },
      { "hooks": [
        { "type": "command", "command": "\"C:\\old\\cxhook.exe\"", "timeout": 5, "_claudeexplorer": true },
        { "type": "command", "command": "mine.cmd" },
        { "type": "command", "command": "\"C:\\old\\wethook.exe\"", "timeout": 5, "_wetware": true } ] }
    ],
    "Stop": []
  }
}
'@

# The way of writing changes, what it says must not.
$odd = "`u{FEFF}{`t`"zeta`":1 ,`r`n`r`n`"alpha`" :{ `"n`":[ 0,-1,2.5,1e3,9007199254740993, true,null,`"`"] ," +
       "`"text`":`"\u00e4\u4e2d \ud83d\ude00 \/ \\ \`" \t`" , `"$([char]0xFC)ber`":`"$([char]0x4E2D)`"}," +
       "`"hooks`":{`"Stop`":[{`"hooks`":[{`"command`":`"C:\\a b\\x.exe`",`"type`":`"command`",`"extra`":{`"deep`":[[],{}]}}]}]},`"last`":{}}"

$seeds = [ordered]@{ plain = $plain; lookalikes = $lookalikes; odd = $odd; empty = '{}'; none = $null }

# ----------------------------------------------------------------- the runs

function Set-Root([string] $name, $content) {
    $root = Join-Path $base $name
    New-Item -ItemType Directory -Force -Path $root | Out-Null
    $env:CX_HOOK_ROOT = $root
    if ($null -ne $content) {
        [IO.File]::WriteAllText((Join-Path $root 'settings.json'), $content, [Text.UTF8Encoding]::new($false))
    }
}

# Two folders for each program: the second is an update that moved.
function New-Program([string] $source, [string] $name, [string] $leaf) {
    foreach ($place in "$name one", "$name-two") {
        $folder = Join-Path $base "programs/$place"
        New-Item -ItemType Directory -Force -Path $folder | Out-Null
        $exe = Join-Path $folder $leaf
        Copy-Item $source $exe
        (Resolve-Path $exe).Path
    }
}

function Test-Pair([string] $label, [string] $a, [string[]] $exeA, [string] $b, [string[]] $exeB) {
    $number = 0
    foreach ($seedName in $seeds.Keys) {
        $script:case = "$label, $seedName"
        $number++
        Set-Root "$($label -replace '\W+', '-')-$number" $seeds[$seedName]
        $rest = if ($null -ne $seeds[$seedName]) { Get-Rest (Read-Doc) } else { '{}' }

        # What of B is in the file before B is installed: an older copy, untouched
        # by A.
        $oldB = if ($null -ne $seeds[$seedName]) { Get-Entries (Read-Doc) $b } else { '' }

        Invoke-Hook $exeA[0] install
        $doc  = Read-Doc
        $ofA  = Get-Entries $doc $a
        Check 'install A works'                       { $code -eq 0 }
        Check 'install A writes one entry per event'  { Test-Whole $ofA $a }
        Check 'install A leaves older entries of B'   { (Get-Entries $doc $b) -ceq $oldB }
        Check 'install A leaves the rest'             { (Get-Rest $doc) -ceq $rest }
        $onlyA = Read-Bytes

        Invoke-Hook $exeB[0] install
        $doc = Read-Doc
        $ofB = Get-Entries $doc $b
        Check 'install B works'                       { $code -eq 0 }
        Check 'install B writes one entry per event'  { Test-Whole $ofB $b }
        Check 'install B leaves A'                    { (Get-Entries $doc $a) -ceq $ofA }
        Check 'install B leaves the rest'             { (Get-Rest $doc) -ceq $rest }

        # An update in the same place has nothing to change.
        $both = Read-Bytes
        Invoke-Hook $exeA[0] install
        Check 'update A in place writes nothing'      { $code -eq 0 -and (Read-Bytes) -ceq $both }

        Invoke-Hook $exeA[1] install
        $doc   = Read-Doc
        $moved = Get-Entries $doc $a
        Check 'update A to another folder moves it'   { (Test-Whole $moved $a) -and $moved -cne $ofA }
        Check 'update A leaves B'                     { (Get-Entries $doc $b) -ceq $ofB }
        Check 'update A leaves the rest'              { (Get-Rest $doc) -ceq $rest }

        foreach ($exe in $exeA[1], $exeB[0]) {
            Invoke-Hook $exe status
            Check "status of $(Split-Path $exe -Leaf) is clean" {
                $said -match '(?m)^  installed\s*$' -and $said -notmatch 'missing|untagged|out of date|not installed'
            }
        }

        Invoke-Hook $exeA[1] uninstall
        $doc = Read-Doc
        Check 'remove A works'                        { $code -eq 0 }
        Check 'remove A takes all of A'               { -not (Get-Entries $doc $a) }
        Check 'remove A leaves B'                     { (Get-Entries $doc $b) -ceq $ofB }
        Check 'remove A leaves the rest'              { (Get-Rest $doc) -ceq $rest }
        Invoke-Hook $exeB[0] install
        Check 'B has nothing to repair after that'    { $said -match 'nothing to do' }

        # And back: with A in again, removing B leaves A as it was.
        Invoke-Hook $exeA[0] install
        Invoke-Hook $exeB[0] uninstall
        $doc = Read-Doc
        Check 'remove B leaves A'                     { (Get-Entries $doc $a) -ceq $ofA }
        Check 'remove B takes all of B'               { -not (Get-Entries $doc $b) }
        if (-not $oldB) {
            # Events can stand in another order than after the first install.
            Check 'A alone is what it was before B'   { (Read-Bytes).Length -eq $onlyA.Length }
        }

        Invoke-Hook $exeA[0] uninstall
        $doc = Read-Doc
        Check 'with both gone the rest is left'       { (Get-Rest $doc) -ceq $rest }
        Check 'with both gone nothing of them is left' {
            -not (Get-Entries $doc $a) -and -not (Get-Entries $doc $b)
        }
    }

    # An entry whose marker was lost and whose path is written another way still
    # belongs to its app, and to that one only.
    foreach ($spelling in 'C:/PROGRA~1/X/{0}', '"c:\program files\x\{0}" ', 'C:\x\{0}', '"C:\x\..\y\{0}"') {
        $script:case = "$label, spelling $spelling"
        $name    = $spelling -f $file[$b].ToUpper()
        $escaped = $name.Replace('\', '\\').Replace('"', '\"')
        Set-Root "$($label -replace '\W+', '-')-spelling-$($number++)" `
            "{`"hooks`":{`"Stop`":[{`"hooks`":[{`"type`":`"command`",`"command`":`"$escaped`"}]}]}}"
        $entry = Get-Entries (Read-Doc) $b
        Check 'the test sees it as B'      { (CountLines $entry) -eq 1 }
        Invoke-Hook $exeA[0] install
        Check 'install A leaves it'        { (Get-Entries (Read-Doc) $b) -ceq $entry }
        Invoke-Hook $exeA[0] uninstall
        Check 'remove A leaves it'         { (Get-Entries (Read-Doc) $b) -ceq $entry }
        Invoke-Hook $exeB[0] install
        Check 'install B replaces it'      { Test-Whole (Get-Entries (Read-Doc) $b) $b }
    }
}

# A wethook that registered nine events, beside cxhook, updated to one that
# registers more. The plain seed has somebody else's PreCompact in it.
function Test-Older([string] $label, [string] $wetExe, [string] $cxExe) {
    $script:case = $label
    Set-Root ($label -replace '\W+', '-') $plain
    $rest = Get-Rest (Read-Doc)
    Invoke-Hook $cxExe install
    Invoke-Hook $wetExe install
    $doc   = Read-Doc
    $ofCx  = Get-Entries $doc 'cx'
    $ofWet = Get-Entries $doc 'wet'
    foreach ($name in $events.wet | Where-Object { $_ -notin $events.cx }) {
        $kept = @(@($doc['hooks'][$name]) | Where-Object { (Get-Owner @($_['hooks'])[0]) -ne 'wet' })
        if ($kept.Count) { $doc['hooks'][$name] = $kept } else { $doc['hooks'].Remove($name) }
    }
    Set-Root ($label -replace '\W+', '-') ($doc | ConvertTo-Json -Depth 50)
    Check 'the older file has nine of each' {
        (CountLines (Get-Entries (Read-Doc) 'wet')) -eq 9 -and (CountLines (Get-Entries (Read-Doc) 'cx')) -eq 9
    }

    Invoke-Hook $wetExe status
    Check 'wethook says what is missing' { $said -match '(?m)^  missing\s+PermissionRequest, PreCompact, Elicitation, ConfigChange, TeammateIdle\s*$' }
    Invoke-Hook $cxExe status
    Check 'cxhook misses nothing'        { $said -notmatch 'missing' }

    Invoke-Hook $wetExe install
    $doc = Read-Doc
    Check 'install completes wethook'    { $code -eq 0 -and (Test-Whole (Get-Entries $doc 'wet') 'wet') }
    Check 'its entries are the usual ones' {
        -not (Compare-Object ($ofWet -split "`n") ((Get-Entries $doc 'wet') -split "`n"))
    }
    Check 'it leaves cxhook'             { (Get-Entries $doc 'cx') -ceq $ofCx }
    Check 'it leaves the rest'           { (Get-Rest $doc) -ceq $rest }

    Invoke-Hook $wetExe uninstall
    $doc = Read-Doc
    Check 'uninstall takes all of wethook' { -not (Get-Entries $doc 'wet') }
    Check 'uninstall leaves cxhook'        { (Get-Entries $doc 'cx') -ceq $ofCx }
    Check 'uninstall leaves the rest'      { (Get-Rest $doc) -ceq $rest }
}

$had    = $env:CX_HOOK_ROOT
$before = RealSettingsHash
try {
    $wet = New-Program $WetHook 'Wetware' 'wethook.exe'
    $cx  = New-Program $CxHook 'Claude Explorer' 'cxhook.exe'

    Test-Pair 'cxhook then wethook' 'cx' $cx 'wet' $wet
    Test-Pair 'wethook then cxhook' 'wet' $wet 'cx' $cx
    Test-Older 'wethook of nine events' $wet[0] $cx[0]

    $version = $null
    if ($Released -and (Test-Path $Released)) {
        $info    = (Get-Item $Released).VersionInfo
        $version = [version]::new($info.ProductMajorPart, $info.ProductMinorPart, $info.ProductBuildPart)
    }
    if ($null -eq $version -or $version -lt [version] '1.5.0') {
        Write-Host 'skipped: no released cxhook.exe of 1.5.0 or later on this machine'
    } else {
        Write-Host "released cxhook.exe $version"
        $old = New-Program $Released 'Released' 'cxhook.exe'
        Test-Pair 'released cxhook then wethook' 'cx' $old 'wet' $wet
        Test-Pair 'wethook then released cxhook' 'wet' $wet 'cx' $old
    }

    # Receivers under one root write one log, so each gets a root of its own here.
    $case    = 'receivers'
    $payload = '{"hook_event_name":"Stop","session_id":"made-up"}'
    foreach ($exe in $cx[0], $wet[0]) {
        Set-Root "log-$(Split-Path $exe -Leaf)" $null
        $payload | & $exe | Out-Null
        Check "$(Split-Path $exe -Leaf) writes its line" {
            (Get-Content (Join-Path $env:CX_HOOK_ROOT 'agents/events.jsonl') -Raw | ConvertFrom-Json).session -eq 'made-up'
        }
    }
}
finally {
    $env:CX_HOOK_ROOT = $had
}

$case = 'this machine'
Check 'the real settings.json is unchanged' { (RealSettingsHash) -eq $before }

if ($failures.Count -gt 0) { throw "$($failures.Count) of $checks checks failed" }
Write-Host "all $checks checks passed" -ForegroundColor Green
