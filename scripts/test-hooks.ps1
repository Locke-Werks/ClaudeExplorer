<#
.SYNOPSIS
    Exercises install / status / uninstall of cxhook, or of wethook, against a
    scratch settings file.

.DESCRIPTION
    Everything runs under CX_HOOK_ROOT, which moves both the settings file and
    the event log into a new folder under build/test-hooks. Nothing here can reach the real
    ~/.claude/settings.json, which is the whole point: a registration bug that
    eats that file is the one failure in this product that costs somebody real
    work.

    The seed file is deliberately not empty. It carries a hook belonging to
    somebody else and a handful of unrelated top-level keys, because the failure
    worth catching is not "did it write its entries", it is "did it write its
    entries and quietly drop everything around them".

    scripts/test-hooks-together.ps1 checks that the two leave each other alone.

.PARAMETER Exe
    The program to test. Defaults to the product's Debug build.

.PARAMETER Product
    Whose receiver it is. Wetware's has two more verbs for its installer, which
    are tested as well.

.PARAMETER StandIn
    wethook_standin.exe, which plays Wetware.exe for `wethook close`. Defaults to
    the one of the same build.
#>

[CmdletBinding()]
param(
    [string] $Exe = '',

    [ValidateSet('ClaudeExplorer', 'Wetware')]
    [string] $Product = 'ClaudeExplorer',

    [string] $StandIn = ''
)

$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)

if ($Product -eq 'Wetware') {
    $program = 'wethook'; $marker = '_wetware'; $title = 'Wetware'; $backup = '.wet-backup'
} else {
    $program = 'cxhook'; $marker = '_claudeexplorer'; $title = 'Claude Explorer'; $backup = '.cx-backup'
}
if (-not $Exe) { $Exe = "build/vs/bin/Debug/$program.exe" }

if (-not (Test-Path $Exe)) {
    throw "$Exe not found. Build first: cmake --build --preset vs"
}
$Exe = (Resolve-Path $Exe).Path

$expectedEvents = @(
    'SessionStart', 'SessionEnd', 'UserPromptSubmit', 'PreToolUse', 'PostToolUse',
    'Notification', 'Stop', 'SubagentStart', 'SubagentStop'
)
$wetwareEvents = @('PermissionRequest', 'PreCompact', 'Elicitation', 'ConfigChange', 'TeammateIdle')
if ($Product -eq 'Wetware') { $expectedEvents += $wetwareEvents }

# A new one for each run, left there for a look at what a failed check saw.
$root = Join-Path (Get-Location).Path "build\test-hooks\$program-$(Get-Date -Format yyyyMMdd-HHmmss)-$(Get-Random)"
New-Item -ItemType Directory -Path $root | Out-Null
$settings = Join-Path $root 'settings.json'

$failures = New-Object System.Collections.Generic.List[string]
function Check([string] $what, [scriptblock] $test) {
    $ok = $false
    try { $ok = [bool] (& $test) } catch { $ok = $false }
    if ($ok) {
        Write-Host "  ok    $what"
    } else {
        Write-Host "  FAIL  $what" -ForegroundColor Red
        $failures.Add($what)
    }
}

function Ours([object] $doc) {
    $n = 0
    foreach ($ev in $doc.hooks.PSObject.Properties) {
        foreach ($group in @($ev.Value)) {
            foreach ($h in @($group.hooks)) {
                if ($h.PSObject.Properties.Name -contains $marker) { $n++ }
            }
        }
    }
    return $n
}

function Theirs([object] $doc) {
    $n = 0
    foreach ($ev in $doc.hooks.PSObject.Properties) {
        foreach ($group in @($ev.Value)) {
            foreach ($h in @($group.hooks)) {
                if ($h.PSObject.Properties.Name -notcontains $marker) { $n++ }
            }
        }
    }
    return $n
}

try {
    $env:CX_HOOK_ROOT = $root

    # A settings file with somebody else's hook in it and keys we must not touch.
    $seed = [ordered]@{
        model       = 'opus'
        permissions = [ordered]@{ defaultMode = 'plan' }
        hooks       = [ordered]@{
            SessionStart = @(
                [ordered]@{
                    matcher = 'startup|resume'
                    hooks   = @([ordered]@{
                        type    = 'command'
                        command = '"C:\Program Files\Somebody Else\tool.exe" resume'
                        timeout = 30
                    })
                }
            )
        }
    }
    $seedJson = $seed | ConvertTo-Json -Depth 12
    Set-Content -Path $settings -Value $seedJson -Encoding utf8

    Write-Host "root     $root"
    Write-Host "exe      $Exe"
    Write-Host ''

    # --- status on a file with nothing of ours in it -----------------------
    $out = & $Exe status 2>&1 | Out-String
    Check 'status reports not installed' { $out -match 'not installed' }

    # --- install -----------------------------------------------------------
    & $Exe install | Out-Null
    Check 'install exits 0' { $LASTEXITCODE -eq 0 }

    $doc = Get-Content $settings -Raw | ConvertFrom-Json
    Check "install wrote $($expectedEvents.Count) entries" { (Ours $doc) -eq $expectedEvents.Count }
    Check 'install left the other hook alone' { (Theirs $doc) -eq 1 }
    Check 'install kept unrelated top-level keys' {
        $doc.model -eq 'opus' -and $doc.permissions.defaultMode -eq 'plan'
    }
    Check 'exactly the expected events are registered' {
        $have = $doc.hooks.PSObject.Properties.Name
        -not (Compare-Object $expectedEvents $have)
    }
    Check 'a backup was written' { Test-Path "$settings$backup" }

    # The bug this catches only appears when the exe sits in a path with no
    # space in it: Claude Code runs a hook through bash, where an unquoted
    # backslash is an escape character.
    $cmd = $null
    foreach ($group in @($doc.hooks.PreToolUse)) {
        foreach ($h in @($group.hooks)) {
            if ($h.PSObject.Properties.Name -contains $marker) { $cmd = $h.command }
        }
    }
    Check 'the command is quoted' { $cmd -match '^".*"$' }
    Check "the command names $program.exe and nothing after it" {
        $cmd.Trim('"').EndsWith("$program.exe", [StringComparison]::OrdinalIgnoreCase)
    }
    Check 'the quoted path actually runs' {
        # Through a shell, the way Claude Code invokes it. It reads a payload on
        # stdin and must exit 0 whatever it is handed.
        '{}' | & cmd /c "$cmd" 2>&1 | Out-Null
        $LASTEXITCODE -eq 0
    }

    # --- install again -----------------------------------------------------
    # The point is not only that it does not double. It must not write at all:
    # this file is open in every running session, and rewriting it to produce
    # the bytes it already holds spends a backup and a rename for nothing.
    $before = Get-Content $settings -Raw
    $stamp  = (Get-Item $settings).LastWriteTimeUtc

    $out = & $Exe install 2>&1 | Out-String
    Check 'a second install reports nothing to do' { $out -match 'nothing to do' }

    $doc = Get-Content $settings -Raw | ConvertFrom-Json
    Check 'a second install does not duplicate' { (Ours $doc) -eq $expectedEvents.Count }
    Check 'a second install still spares the other hook' { (Theirs $doc) -eq 1 }
    Check 'a second install leaves the bytes alone' { (Get-Content $settings -Raw) -eq $before }
    Check 'a second install does not touch the file' {
        (Get-Item $settings).LastWriteTimeUtc -eq $stamp
    }

    # --- repair ------------------------------------------------------------
    # A registration that is present but wrong must be fixed, not left because
    # it looked installed. Break the timeout on one entry and install again.
    $doc = Get-Content $settings -Raw | ConvertFrom-Json
    foreach ($group in @($doc.hooks.Stop)) {
        foreach ($h in @($group.hooks)) {
            if ($h.PSObject.Properties.Name -contains $marker) { $h.timeout = 0 }
        }
    }
    Set-Content -Path $settings -Value ($doc | ConvertTo-Json -Depth 12) -Encoding utf8

    & $Exe install | Out-Null
    $doc = Get-Content $settings -Raw | ConvertFrom-Json
    Check 'install repairs a bad timeout' {
        $t = @()
        foreach ($group in @($doc.hooks.Stop)) {
            foreach ($h in @($group.hooks)) {
                if ($h.PSObject.Properties.Name -contains $marker) { $t += $h.timeout }
            }
        }
        $t.Count -eq 1 -and $t[0] -eq 5
    }
    Check 'repair did not duplicate' { (Ours $doc) -eq $expectedEvents.Count }
    Check 'repair still spared the other hook' { (Theirs $doc) -eq 1 }

    # And a hand-added duplicate is collapsed rather than left firing twice.
    $doc = Get-Content $settings -Raw | ConvertFrom-Json
    $dupe = @($doc.hooks.PreToolUse)[-1] | ConvertTo-Json -Depth 12 | ConvertFrom-Json
    $doc.hooks.PreToolUse = @($doc.hooks.PreToolUse) + @($dupe)
    Set-Content -Path $settings -Value ($doc | ConvertTo-Json -Depth 12) -Encoding utf8

    & $Exe install | Out-Null
    $doc = Get-Content $settings -Raw | ConvertFrom-Json
    Check 'install collapses a duplicate entry' { (Ours $doc) -eq $expectedEvents.Count }
    Check 'collapsing still spared the other hook' { (Theirs $doc) -eq 1 }

    $out = & $Exe status 2>&1 | Out-String
    Check 'status reports installed' { $out -match 'installed' -and $out -notmatch 'not installed|missing' }

    if ($Product -eq 'Wetware') {
        # What 1.2.0 left behind: its nine events and none of the later five.
        $whole = Get-Content $settings -Raw
        $doc   = $whole | ConvertFrom-Json
        foreach ($name in $wetwareEvents) { $doc.hooks.PSObject.Properties.Remove($name) }
        Set-Content -Path $settings -Value ($doc | ConvertTo-Json -Depth 12) -Encoding utf8
        Check 'the older registration has nine entries' { (Ours $doc) -eq 9 }

        $out = & $Exe status 2>&1 | Out-String
        Check 'status names the events an older registration lacks' {
            $out -match "(?m)^  missing\s+$($wetwareEvents -join ', ')\s*$" -and $out -match 'wethook install'
        }
        & $Exe install | Out-Null
        $doc = Get-Content $settings -Raw | ConvertFrom-Json
        Check 'install completes an older registration' {
            (Ours $doc) -eq $expectedEvents.Count -and
            -not (Compare-Object $expectedEvents $doc.hooks.PSObject.Properties.Name)
        }
        Check 'completing changed nothing else' {
            ($doc | ConvertTo-Json -Depth 12) -ceq ($whole | ConvertFrom-Json | ConvertTo-Json -Depth 12)
        }
        $out = & $Exe status 2>&1 | Out-String
        Check 'status has nothing missing after that' { $out -notmatch 'missing' }
    }

    # --- the receiver ------------------------------------------------------
    $payload = '{"hook_event_name":"PreToolUse","session_id":"test-session",' +
               '"cwd":"C:\\tmp","tool_name":"Read",' +
               '"tool_input":{"file_path":"C:\\tmp\\x.txt"},"tool_use_id":"toolu_1"}'
    $payload | & $Exe | Out-Null
    Check 'the receiver exits 0' { $LASTEXITCODE -eq 0 }

    $log = Join-Path $root 'agents/events.jsonl'
    Check 'the receiver wrote a line' { Test-Path $log }
    if (Test-Path $log) {
        $line = (Get-Content $log -Tail 1 | ConvertFrom-Json)
        Check 'the line carries the event'   { $line.event -eq 'PreToolUse' }
        Check 'the line carries the session' { $line.session -eq 'test-session' }
        Check 'the line carries the summary' { $line.detail -eq 'C:\tmp\x.txt' }
    }

    $payload = '{"hook_event_name":"PreToolUse","session_id":"test-session",' +
               '"cwd":"C:\\tmp","tool_name":"ScheduleWakeup",' +
               '"tool_input":{"delaySeconds":1200,"prompt":"x"},"tool_use_id":"toolu_2"}'
    $payload | & $Exe | Out-Null
    if (Test-Path $log) {
        $line = (Get-Content $log -Tail 1 | ConvertFrom-Json)
        Check 'a wakeup carries its delay' { $line.ttl -eq 1200000 }
    }

    # The events only Wetware registers. cxhook never gets them, and if it did its
    # line would have neither tool nor detail.
    $utf8 = [Text.UTF8Encoding]::new($false)
    function Send([string] $json) {
        $info = [Diagnostics.ProcessStartInfo]::new($Exe)
        $info.UseShellExecute        = $false
        $info.RedirectStandardInput  = $true
        $info.RedirectStandardOutput = $true
        $info.RedirectStandardError  = $true
        $info.StandardInputEncoding  = $utf8
        $p = [Diagnostics.Process]::Start($info)
        $p.StandardInput.Write($json)
        $p.StandardInput.Close()
        $printed = $p.StandardOutput.ReadToEnd() + $p.StandardError.ReadToEnd()
        $p.WaitForExit()
        [pscustomobject]@{ Code = $p.ExitCode; Printed = $printed }
    }
    $wide = [string][char]0x4E2D   # three bytes, so a cut at 120 after one letter falls inside one
    $cases = @(
        @{ event = 'PermissionRequest'; tool = 'Bash'; detail = 'git push'
           fields = @{ tool_name = 'Bash'; tool_input = @{ command = 'git push'; description = 'Push' } } }
        @{ event = 'PermissionRequest'; tool = 'Bash'; detail = "x$($wide * 39) ..."
           fields = @{ tool_name = 'Bash'; tool_input = @{ command = "x$($wide * 80)" } } }
        @{ event = 'PreCompact'; detail = 'auto'; fields = @{ trigger = 'auto'; custom_instructions = $null } }
        @{ event = 'PreCompact'; detail = 'manual'; fields = @{ trigger = 'manual'; custom_instructions = 'short' } }
        @{ event = 'Elicitation'; tool = 'my-server'; detail = 'Your name?'
           fields = @{ mcp_server_name = 'my-server'; message = 'Your name?'; mode = 'form' } }
        @{ event = 'Elicitation'; tool = 'my-server'; detail = 'First ...'
           fields = @{ mcp_server_name = 'my-server'; message = "First`nsecond" } }
        @{ event = 'Elicitation'; tool = 'my-server'; detail = "x$($wide * 39) ..."
           fields = @{ mcp_server_name = 'my-server'; message = "x$($wide * 80)" } }
        @{ event = 'ConfigChange'; detail = 'C:\p\settings.json'
           fields = @{ source = 'project_settings'; file_path = 'C:\p\settings.json' } }
        @{ event = 'ConfigChange'; detail = 'user_settings'; fields = @{ source = 'user_settings' } }
        @{ event = 'TeammateIdle'; detail = 'researcher'; agent = 'a1'
           fields = @{ teammate_name = 'researcher'; team_name = 'session-1'; agent_id = 'a1' } }
        # Fields that are missing or of another kind are left out, not a failure.
        @{ event = 'PermissionRequest'; fields = @{ tool_input = 7 } }
        @{ event = 'Elicitation'; fields = @{ message = @{ a = 1 } } }
    )
    $number = 0
    foreach ($c in $cases) {
        $number++
        $name = "$($c.event) ($number)"
        $sent = @{ hook_event_name = $c.event; session_id = 'test-session'; cwd = 'C:\tmp' } + $c.fields
        $had  = @(Get-Content $log).Count
        $r    = Send ($sent | ConvertTo-Json -Depth 5 -Compress)
        Check "$name exits 0 and prints nothing" { $r.Code -eq 0 -and $r.Printed -eq '' }

        $want = [ordered]@{ event = $c.event; session = 'test-session'; cwd = 'C:\tmp' }
        if ($Product -eq 'Wetware') {
            if ($c.tool)   { $want.tool   = $c.tool }
            if ($c.detail) { $want.detail = $c.detail }
        }
        if ($c.agent) { $want.agent = $c.agent }
        # Strict, so that half a character is an error and not a replacement.
        $lines = @([Text.UTF8Encoding]::new($false, $true).GetString([IO.File]::ReadAllBytes($log)).TrimEnd("`n") -split "`n")
        Check "$name writes the line it should" {
            $line = $lines[-1] | ConvertFrom-Json
            $line.PSObject.Properties.Remove('ts')
            $lines.Count -eq $had + 1 -and
            ($line | ConvertTo-Json -Compress) -ceq ($want | ConvertTo-Json -Compress)
        }
    }

    # Garbage on stdin is a dropped line, never a non-zero exit: Claude Code
    # reads exit 2 from a PreToolUse hook as "block this tool call".
    'not json at all' | & $Exe | Out-Null
    Check 'malformed input still exits 0' { $LASTEXITCODE -eq 0 }

    # --- uninstall ---------------------------------------------------------
    & $Exe uninstall | Out-Null
    Check 'uninstall exits 0' { $LASTEXITCODE -eq 0 }

    $doc = Get-Content $settings -Raw | ConvertFrom-Json
    Check 'uninstall removed every entry of ours' { (Ours $doc) -eq 0 }
    Check 'uninstall left the other hook alone' { (Theirs $doc) -eq 1 }
    Check 'uninstall kept unrelated top-level keys' {
        $doc.model -eq 'opus' -and $doc.permissions.defaultMode -eq 'plan'
    }
    Check 'the other hook still has its matcher' {
        @($doc.hooks.SessionStart)[0].matcher -eq 'startup|resume'
    }

    $out = & $Exe uninstall 2>&1 | Out-String
    Check 'a second uninstall reports nothing to do' { $out -match "no $title hooks" }

    if ($Product -eq 'Wetware') {
        # A name of the other product left in here would mean a shared log or an
        # entry taken from it. As whole strings between zeros, because the path of
        # the .pdb has the name of this repository in it.
        $text = [System.Text.Encoding]::Latin1.GetString([System.IO.File]::ReadAllBytes($Exe))
        $has  = { param($name) $text.Contains("`0$name`0", [StringComparison]::Ordinal) }
        foreach ($name in '_wetware', 'wethook.exe', 'Wetware', '.wet-backup', '.wet-tmp') {
            Check "the program holds its own name $name" { & $has $name }
        }
        foreach ($name in '_claudeexplorer', 'cxhook.exe', 'ClaudeExplorer', 'Claude Explorer', '.cx-backup', '.cx-tmp') {
            Check "the program does not hold $name" { -not (& $has $name) }
        }

        # As installed: the program beside the app.
        $folder = Join-Path $root 'Locke Werks\Wetware'
        New-Item -ItemType Directory -Force -Path $folder | Out-Null
        $hook = Join-Path $folder 'wethook.exe'
        Copy-Item $Exe $hook
        if (-not $StandIn) {
            $StandIn = Join-Path (Split-Path $Exe -Parent) "..\..\tests\$(Split-Path (Split-Path $Exe -Parent) -Leaf)\wethook_standin.exe"
        }
        $StandIn = (Resolve-Path $StandIn).Path
        $app     = Join-Path $folder 'Wetware.exe'
        Copy-Item $StandIn $app

        # --- autostart-off -------------------------------------------------
        # In a private hive below CX_HOOK_ROOT, not in the user's registry.
        Add-Type -Namespace WetwareTest -Name Hive -MemberDefinition @'
[System.Runtime.InteropServices.DllImport("advapi32.dll", CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
public static extern int RegLoadAppKeyW(string file, out Microsoft.Win32.SafeHandles.SafeRegistryHandle key, int access, int options, int reserved);
'@
        $run      = 'Software\Microsoft\Windows\CurrentVersion\Run'
        $approved = 'Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run'
        function Use-Hive([scriptblock] $work) {
            $handle = $null
            $rc = [WetwareTest.Hive]::RegLoadAppKeyW((Join-Path $root 'registry.dat'), [ref] $handle, 0xF003F, 0, 0)
            if ($rc -ne 0) { throw "RegLoadAppKeyW: $rc" }
            $key = [Microsoft.Win32.RegistryKey]::FromHandle($handle)
            try { & $work $key } finally { $key.Dispose() }
        }
        function Set-Run([string] $value) {
            Use-Hive {
                param($hive)
                $k = $hive.CreateSubKey($run)
                $k.SetValue('Wetware', $value)
                $k.SetValue('Somebody', 'else.exe')
                $k.Dispose()
                $k = $hive.CreateSubKey($approved)
                $k.SetValue('Wetware', [byte[]] (3, 0, 0, 0), 'Binary')
                $k.Dispose()
            }
        }
        function Get-Run([string] $path, [string] $name) {
            Use-Hive { param($hive) $k = $hive.OpenSubKey($path); if ($k) { $k.GetValue($name); $k.Dispose() } }
        }
        $real = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
        $realBefore = Get-ItemProperty $real -ErrorAction SilentlyContinue | Out-String

        & $hook autostart-off | Out-Null
        Check 'autostart-off is content with no value' { $LASTEXITCODE -eq 0 }

        foreach ($value in "`"$app`"", $app, "`"$($app.ToUpper())`" --hidden", "`"$folder\..\Wetware\Wetware.exe`"") {
            Set-Run $value
            & $hook autostart-off | Out-Null
            Check "autostart-off removes: $($value.Replace($root, '...'))" {
                $LASTEXITCODE -eq 0 -and $null -eq (Get-Run $run 'Wetware') -and $null -eq (Get-Run $approved 'Wetware')
            }
            Check 'and leaves the other values' { (Get-Run $run 'Somebody') -eq 'else.exe' }
        }
        Set-Run '"C:\elsewhere\Wetware.exe"'
        & $hook autostart-off | Out-Null
        Check 'autostart-off leaves the value of another copy' {
            $LASTEXITCODE -eq 0 -and (Get-Run $run 'Wetware') -eq '"C:\elsewhere\Wetware.exe"' -and
            $null -ne (Get-Run $approved 'Wetware')
        }
        Check 'the real Run key is unchanged' {
            (Get-ItemProperty $real -ErrorAction SilentlyContinue | Out-String) -eq $realBefore
        }

        # --- close ---------------------------------------------------------
        & $hook close | Out-Null
        Check 'close is content when nothing runs' { $LASTEXITCODE -eq 0 }

        # The stand-in starts both programs on a desktop that is never shown.
        $p = Start-Process $StandIn -ArgumentList '--close', "`"$folder`"" -PassThru -Wait
        Check "close ends the app (stand-in said $($p.ExitCode))" { $p.ExitCode -eq 0 }
        $p = Start-Process $StandIn -ArgumentList '--close-deaf', "`"$folder`"" -PassThru -Wait
        Check "close ends an app that does not answer (stand-in said $($p.ExitCode))" { $p.ExitCode -eq 0 }
    }

    Write-Host ''
    if ($failures.Count -gt 0) {
        throw "$($failures.Count) check(s) failed: $($failures -join '; ')"
    }
    Write-Host 'all checks passed' -ForegroundColor Green
}
finally {
    Remove-Item Env:\CX_HOOK_ROOT -ErrorAction SilentlyContinue
}
