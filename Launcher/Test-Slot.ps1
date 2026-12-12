# Test slots: how test games share the PC (docs/8-player/40-backlog.md T2). Dot-source it:
#
#   . (Join-Path $PSScriptRoot 'Test-Slot.ps1')
#   $slot = Enter-TestSlot -Kind PassFail          # waits for a slot
#   try   { $dir  = New-TestCopy -ExeDir $ExeDir -Name 'M8'
#           $proc = Start-TestGame -Dir $dir -Arguments @('--headless', ...) -Env @{ MKW_EIGHT_VIEW = '1' } }
#   finally { Exit-TestSlot $slot }
#
# Two kinds of test game:
#   PassFail  a check that passes or fails (Pre-Playtest-Check, Visual-Check, ...). Up to 2 run at once machine-wide,
#             each in its own copy of the build folder (never two games in one folder: they would share one NAND).
#             Waits while a Timing run holds or waits for the PC, and while a WiiCompiled.exe runs that was not
#             started through these functions (someone playing, or an older script that does not know the slots).
#   Timing    a measurement (benchmarks, frame times). Runs alone: waits until both PassFail slots are free, keeps
#             new PassFail runs out while it waits and runs, and also waits until no WiiCompiled.exe and no build
#             (ninja, cmake, clang, lld, ccache) runs.
#
# Built on named mutexes, which Windows frees when their holder dies: a crashed or killed script never leaves a slot
# stuck (the next waiter gets an AbandonedMutexException, which counts as getting it). A mutex belongs to the thread
# that took it, so enter and exit a slot on the same thread (an ordinary script does).
#
# The games a script starts through Start-TestGame are noted in %LOCALAPPDATA%\Programs\WiiCompiled\TestSlots\games
# (pid + start time + the script's pid). Any other WiiCompiled.exe is a foreign game and blocks both kinds. A noted
# game whose script has died (Ctrl+C, crash) and that runs from a TestRuns copy is stopped by the next Enter-TestSlot.

# (No Set-StrictMode here: dot-sourcing would change the caller's.)

$script:TestSlotRoot = Join-Path $env:LOCALAPPDATA 'Programs\WiiCompiled'
$script:TestSlotGames = Join-Path $script:TestSlotRoot 'TestSlots\games'
$script:TestRunsRoot = Join-Path $script:TestSlotRoot 'TestRuns'
$script:TestSlotPassFailCount = 2
$script:TestSlotBuildTools = @('ninja', 'cmake', 'clang', 'clang++', 'clang-cl', 'lld-link', 'ld.lld', 'ccache')
# Slot mutexes this thread holds (a mutex can be taken again by its own holder, so the free ones are tracked here).
if (-not (Get-Variable -Name TestSlotHeld -Scope Script -ErrorAction SilentlyContinue)) { $script:TestSlotHeld = @{} }

function Get-TestSlotMutex([string]$Name) {
    $created = $false
    return New-Object System.Threading.Mutex($false, "Global\WiiCompiledTestSlot-$Name", [ref]$created)
}

# $true when this thread now holds $Mutex. An abandoned mutex (its holder died) is held too.
function Wait-TestSlotMutex([System.Threading.Mutex]$Mutex, [int]$Milliseconds) {
    try { return $Mutex.WaitOne($Milliseconds) }
    catch [System.Threading.AbandonedMutexException] { return $true }
}

function Get-ProcessStartTicks($Process) {
    try { return $Process.StartTime.ToUniversalTime().Ticks } catch { return 0 }
}

# WiiCompiled.exe processes not started through Start-TestGame by a live script. Also stops orphaned test games
# (their script is gone) that run from a TestRuns copy.
function Get-ForeignGames {
    $foreign = @()
    foreach ($p in @(Get-Process -Name 'WiiCompiled' -ErrorAction SilentlyContinue)) {
        $note = Join-Path $script:TestSlotGames "$($p.Id).txt"
        $owned = $false
        if (Test-Path -LiteralPath $note) {
            $f = @((Get-Content -LiteralPath $note -Raw -ErrorAction SilentlyContinue) -split '\s+' | Where-Object { $_ })
            if ($f.Count -ge 3 -and [long]$f[0] -eq (Get-ProcessStartTicks $p)) {
                $owner = Get-Process -Id ([int]$f[1]) -ErrorAction SilentlyContinue
                if ($owner -and (Get-ProcessStartTicks $owner) -eq [long]$f[2]) { $owned = $true }
                else {
                    $path = try { $p.Path } catch { '' }
                    if ($path -and $path.StartsWith($script:TestRunsRoot + '\', [StringComparison]::OrdinalIgnoreCase)) {
                        Write-Host "  stopping orphaned test game $($p.Id) ($path): its script is gone"
                        Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
                        $p.WaitForExit(15000) | Out-Null
                        Remove-Item -LiteralPath $note -Force -ErrorAction SilentlyContinue
                        continue
                    }
                }
            }
        }
        if (-not $owned) { $foreign += $p }
    }
    # notes of games that are gone
    if (Test-Path -LiteralPath $script:TestSlotGames) {
        foreach ($n in @(Get-ChildItem -LiteralPath $script:TestSlotGames -Filter '*.txt' -ErrorAction SilentlyContinue)) {
            if (-not (Get-Process -Id ([int]$n.BaseName) -ErrorAction SilentlyContinue)) {
                Remove-Item -LiteralPath $n.FullName -Force -ErrorAction SilentlyContinue
            }
        }
    }
    return , $foreign
}

function Get-BuildProcesses {
    return , @(Get-Process -ErrorAction SilentlyContinue | Where-Object { $script:TestSlotBuildTools -contains $_.ProcessName })
}

# A foreign game seen once may be another script's game in the moment between its start and its note: only one
# still foreign 3 s later counts.
function Test-ForeignGames {
    $first = Get-ForeignGames
    if ($first.Count -eq 0) { return , @() }
    Start-Sleep -Seconds 3
    $ids = @($first | ForEach-Object Id)
    $now = Get-ForeignGames
    return , @($now | Where-Object { $ids -contains $_.Id })
}

function Format-ProcessList($Processes) {
    return (@($Processes) | ForEach-Object { "$($_.ProcessName) ($($_.Id))" }) -join ', '
}

# Waits until no foreign game runs (see the top); $false when one still runs after -TimeoutSeconds (0: look once).
# A script that keeps its slot across several games calls this before each one.
function Wait-NoForeignGames {
    param([int]$TimeoutSeconds = -1, [switch]$Quiet)
    $deadline = if ($TimeoutSeconds -lt 0) { [datetime]::MaxValue } else { (Get-Date).AddSeconds($TimeoutSeconds) }
    $said = $false
    while ($true) {
        $foreign = Test-ForeignGames
        if ($foreign.Count -eq 0) { return $true }
        if (-not $Quiet -and -not $said) {
            Write-Host "  waiting: $(Format-ProcessList $foreign) running (not started through the test slots)"; $said = $true
        }
        if ((Get-Date) -ge $deadline) { return $false }
        Start-Sleep -Seconds 5
    }
}

# Takes a slot. -TimeoutSeconds -1 (default) waits as long as it takes; 0 tries once. Returns the slot (pass it to
# Exit-TestSlot) or $null when it could not get one in time.
function Enter-TestSlot {
    param(
        [ValidateSet('PassFail', 'Timing')][string]$Kind = 'PassFail',
        [int]$TimeoutSeconds = -1,
        [switch]$Quiet
    )
    $deadline = if ($TimeoutSeconds -lt 0) { [datetime]::MaxValue } else { (Get-Date).AddSeconds($TimeoutSeconds) }
    $left = { if ($deadline -eq [datetime]::MaxValue) { -1 } else { [int][Math]::Max(0, ($deadline - (Get-Date)).TotalMilliseconds) } }
    $said = @{}
    $say = { param($key, $text) if (-not $Quiet -and -not $said.ContainsKey($key)) { Write-Host "  waiting: $text"; $said[$key] = $true } }

    $timing = Get-TestSlotMutex 'Timing'
    if (-not (Wait-TestSlotMutex $timing 0)) {
        & $say 'timing' 'a timing run holds or waits for the PC (or another check is taking a slot)'
        if (-not (Wait-TestSlotMutex $timing (& $left))) { $timing.Dispose(); return $null }
    }
    # This thread holds Timing now: no timing run can start or begin waiting until it is released.
    $held = @()
    try {
        if ($Kind -eq 'Timing') {
            foreach ($i in 0..($script:TestSlotPassFailCount - 1)) {
                $m = Get-TestSlotMutex "PassFail-$i"
                if (-not (Wait-TestSlotMutex $m 0)) {
                    & $say 'slots' 'pass/fail checks are running'
                    if (-not (Wait-TestSlotMutex $m (& $left))) { $m.Dispose(); return $null }
                }
                $held += $m
            }
            while ($true) {
                $busy = @(Get-Process -Name 'WiiCompiled' -ErrorAction SilentlyContinue) + (Get-BuildProcesses)
                if ($busy.Count -eq 0) { break }
                & $say 'busy' "$(Format-ProcessList $busy) running"
                if ((& $left) -eq 0) { return $null }
                Start-Sleep -Seconds 5
            }
            $slot = [pscustomobject]@{ Kind = 'Timing'; Index = -1; Mutexes = @($timing) + $held }
            $held = @(); $timing = $null
            return $slot
        }

        $free = @()
        foreach ($i in 0..($script:TestSlotPassFailCount - 1)) {
            if (-not $script:TestSlotHeld.ContainsKey($i)) { $free += $i }
        }
        if ($free.Count -eq 0) { throw 'Enter-TestSlot: this script already holds every pass/fail slot.' }
        $mutexes = @($free | ForEach-Object { Get-TestSlotMutex "PassFail-$_" })
        $got = -1
        try { $got = [System.Threading.WaitHandle]::WaitAny([System.Threading.WaitHandle[]]$mutexes, 0) }
        catch [System.Threading.AbandonedMutexException] { $got = $_.Exception.MutexIndex }
        if ($got -eq [System.Threading.WaitHandle]::WaitTimeout) {
            & $say 'slots' 'both pass/fail slots are in use'
            try { $got = [System.Threading.WaitHandle]::WaitAny([System.Threading.WaitHandle[]]$mutexes, (& $left)) }
            catch [System.Threading.AbandonedMutexException] { $got = $_.Exception.MutexIndex }
        }
        for ($k = 0; $k -lt $mutexes.Count; ++$k) { if ($k -ne $got) { $mutexes[$k].Dispose() } }
        if ($got -eq [System.Threading.WaitHandle]::WaitTimeout) { return $null }
        $index = $free[$got]
        $held += $mutexes[$got]
        # Release Timing before waiting out foreign games, so a waiting timing run is not kept out by them twice.
        $timing.ReleaseMutex(); $timing.Dispose(); $timing = $null
        $wait = & $left
        if (-not (Wait-NoForeignGames -TimeoutSeconds $(if ($wait -lt 0) { -1 } else { [int][Math]::Ceiling($wait / 1000) }) -Quiet:$Quiet)) { return $null }
        $script:TestSlotHeld[$index] = $true
        $slot = [pscustomobject]@{ Kind = 'PassFail'; Index = $index; Mutexes = @($held) }
        $held = @()
        return $slot
    } finally {
        foreach ($m in $held) { try { $m.ReleaseMutex() } catch {}; $m.Dispose() }
        if ($timing) { try { $timing.ReleaseMutex() } catch {}; $timing.Dispose() }
    }
}

function Exit-TestSlot($Slot) {
    if (-not $Slot) { return }
    foreach ($m in $Slot.Mutexes) { try { $m.ReleaseMutex() } catch {}; $m.Dispose() }
    if ($Slot.Kind -eq 'PassFail') { $script:TestSlotHeld.Remove($Slot.Index) }
    $Slot.Mutexes = @()
}

# A fresh copy of a build folder for one test game: the build's files (not its UserData), portable.txt, and a new
# UserData with
#   Config.toml  only [paths] dvd_root from the settings folder (clean settings: no resolution, MSAA or lighting
#                choices of the user's); -KeepSettings copies the whole Config.toml instead
#   NAND         copied from the settings folder (the save, so the menus open as they do for the user)
#   Cache        dawn_cache.db (+ its -wal) from -ShaderCacheFrom, a warm folder (default MergePlay), so the first
#                race does not compile every shader; read only there. Without one there, the settings folder's Cache.
# The settings folder is the first with a Config.toml that sets dvd_root, of: <ExeDir>\UserData, %LOCALAPPDATA%\WiiCompiled12P or its old name WiiCompiled8P (the
# installed game's, e.g. on the second PC, whose test copies have no UserData), MergePlay\UserData.
# Returns the copy's folder, under -Root (default TestRuns\<script start>-<pid>).
function New-TestCopy {
    param(
        [Parameter(Mandatory = $true)][string]$ExeDir,
        [Parameter(Mandatory = $true)][string]$Name,
        [string]$Root = '',
        [string]$SettingsFrom = '',
        [string]$ShaderCacheFrom = (Join-Path $script:TestSlotRoot 'MergePlay'),
        [switch]$KeepSettings
    )
    $ExeDir = (Resolve-Path -LiteralPath $ExeDir).Path
    if (-not $Root) { $Root = Get-TestRunRoot }
    $dir = Join-Path $Root $Name
    $n = 2
    while (Test-Path -LiteralPath $dir) { $dir = Join-Path $Root "$Name-$n"; ++$n }
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    # robocopy: exit codes below 8 are success
    $null = & robocopy $ExeDir $dir /E /XD (Join-Path $ExeDir 'UserData') /XF portable.txt /NFL /NDL /NJH /NJS /NP /R:2 /W:1
    if ($LASTEXITCODE -ge 8) { throw "Copying $ExeDir to $dir failed (robocopy $LASTEXITCODE)" }
    Set-Content -LiteralPath (Join-Path $dir 'portable.txt') -Value "test copy of $ExeDir" -Encoding ASCII

    if (-not $SettingsFrom) {
        $own = Join-Path $ExeDir 'UserData'
        $SettingsFrom = @($own, (Join-Path $env:LOCALAPPDATA 'WiiCompiled12P'), (Join-Path $env:LOCALAPPDATA 'WiiCompiled8P'), (Join-Path $script:TestSlotRoot 'MergePlay\UserData')) |
            Where-Object { $c = Join-Path $_ 'Config.toml'
                           (Test-Path -LiteralPath $c) -and (Select-String -LiteralPath $c -Pattern '^\s*dvd_root\s*=' -Quiet) } |
            Select-Object -First 1   # a blank Config.toml (one a non-portable build just wrote) has no disc folder: skip it
        if (-not $SettingsFrom) { throw "No Config.toml with a dvd_root in $own, WiiCompiled12P, WiiCompiled8P or MergePlay" }
    }
    $user = Join-Path $dir 'UserData'
    New-Item -ItemType Directory -Force -Path (Join-Path $user 'Cache') | Out-Null
    $config = Join-Path $SettingsFrom 'Config.toml'
    if (-not (Test-Path -LiteralPath $config)) { throw "No Config.toml in $SettingsFrom (needed for the disc folder)" }
    if ($KeepSettings) { Copy-Item -LiteralPath $config -Destination (Join-Path $user 'Config.toml') }
    else {
        $dvd = Select-String -LiteralPath $config -Pattern '^\s*dvd_root\s*=' | Select-Object -First 1
        if (-not $dvd) { throw "No dvd_root in $config" }
        Set-Content -LiteralPath (Join-Path $user 'Config.toml') -Value "[paths]`n$($dvd.Line.Trim())`n" -Encoding UTF8
    }
    $nand = Join-Path $SettingsFrom 'NAND'
    if (Test-Path -LiteralPath $nand) {
        $null = & robocopy $nand (Join-Path $user 'NAND') /E /NFL /NDL /NJH /NJS /NP /R:2 /W:1
        if ($LASTEXITCODE -ge 8) { throw "Copying $nand failed (robocopy $LASTEXITCODE)" }
    }
    if ($ShaderCacheFrom) {
        $cache = @((Join-Path $ShaderCacheFrom 'UserData\Cache'), (Join-Path $ShaderCacheFrom 'Cache'), (Join-Path $SettingsFrom 'Cache')) |
            Where-Object { Test-Path -LiteralPath (Join-Path $_ 'dawn_cache.db') } | Select-Object -First 1
        if (-not $cache) { $cache = Join-Path $ShaderCacheFrom 'Cache' }
        foreach ($f in @('dawn_cache.db', 'dawn_cache.db-wal')) {
            $src = Join-Path $cache $f
            if (Test-Path -LiteralPath $src) {
                # FileShare.ReadWrite: the source may be open in a game; never written here
                $in = [System.IO.File]::Open($src, 'Open', 'Read', 'ReadWrite')
                try {
                    $out = [System.IO.File]::Create((Join-Path $user "Cache\$f"))
                    try { $in.CopyTo($out) } finally { $out.Dispose() }
                } finally { $in.Dispose() }
            }
        }
    }
    return $dir
}

# Deletes a test copy's build files and caches, keeping UserData\Logs (the run's console.log and crash files).
function Remove-TestCopyFiles([string]$Dir) {
    if (-not $Dir -or -not $Dir.StartsWith($script:TestRunsRoot + '\', [StringComparison]::OrdinalIgnoreCase)) { return }
    foreach ($item in @(Get-ChildItem -LiteralPath $Dir -Force -ErrorAction SilentlyContinue)) {
        if ($item.Name -eq 'UserData') {
            foreach ($u in @(Get-ChildItem -LiteralPath $item.FullName -Force | Where-Object { $_.Name -ne 'Logs' })) {
                Remove-Item -LiteralPath $u.FullName -Recurse -Force -ErrorAction SilentlyContinue
            }
        } else { Remove-Item -LiteralPath $item.FullName -Recurse -Force -ErrorAction SilentlyContinue }
    }
}

# This script's folder under TestRuns (one per script run); also deletes run folders older than 4 days.
function Get-TestRunRoot {
    if (-not (Get-Variable -Name TestRunRoot -Scope Script -ErrorAction SilentlyContinue) -or -not $script:TestRunRoot) {
        $script:TestRunRoot = Join-Path $script:TestRunsRoot ("{0}-{1}" -f (Get-Date -Format 'yyyyMMdd-HHmmss'), $PID)
        New-Item -ItemType Directory -Force -Path $script:TestRunRoot | Out-Null
        Get-ChildItem -LiteralPath $script:TestRunsRoot -Directory -ErrorAction SilentlyContinue |
            Where-Object { $_.LastWriteTime -lt (Get-Date).AddDays(-4) } |
            ForEach-Object { Remove-Item -LiteralPath $_.FullName -Recurse -Force -ErrorAction SilentlyContinue }
    }
    return $script:TestRunRoot
}

# NAME=VALUE strings (a check's -Switch argument) as a hashtable. One string may hold several, comma-separated
# (powershell -File passes one string); a comma not followed by NAME= stays in the value (MKW_TEST_PADS lists).
function ConvertTo-SwitchTable([string[]]$Switches) {
    $t = @{}
    foreach ($s in @($Switches | ForEach-Object { $_ -split ',(?=\s*[A-Za-z_][A-Za-z0-9_]*=)' } | Where-Object { $_ })) {
        $i = $s.IndexOf('=')
        if ($i -le 0) { throw "Switch '$s' is not NAME=VALUE" }
        $t[$s.Substring(0, $i).Trim()] = $s.Substring($i + 1)
    }
    return $t
}

# Starts WiiCompiled.exe from $Dir with a clean environment: every MKW_* and AURORA_* variable of this shell is
# removed for the game, then only -Env is set (a leftover MKW_EIGHT_VIEW_PADS in a test shell changed B14's runs).
# Notes the game as this script's (see the top). -Window shows it (hidden by default).
function Start-TestGame {
    param(
        [Parameter(Mandatory = $true)][string]$Dir,
        [string[]]$Arguments = @(),
        [hashtable]$Env = @{},
        [switch]$Window
    )
    $exe = Join-Path $Dir 'WiiCompiled.exe'
    if ($exe -match '\\native-build\\') { throw 'Copy the build to a test folder; never run from native-build.' }
    $saved = @{}
    foreach ($e in @(Get-ChildItem Env: | Where-Object { $_.Name -match '^(MKW|AURORA)_' })) { $saved[$e.Name] = $e.Value }
    foreach ($k in $Env.Keys) { if (-not $saved.ContainsKey($k)) { $saved[$k] = $null } }
    try {
        foreach ($k in @($saved.Keys)) { [Environment]::SetEnvironmentVariable($k, $null, 'Process') }
        foreach ($k in $Env.Keys) { [Environment]::SetEnvironmentVariable($k, [string]$Env[$k], 'Process') }
        $start = @{ FilePath = $exe; PassThru = $true; WorkingDirectory = $Dir }
        if (-not $Window) { $start.WindowStyle = 'Hidden' }
        if ($Arguments.Count -gt 0) { $start.ArgumentList = $Arguments }
        $proc = Start-Process @start
    } finally {
        foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k], 'Process') }
    }
    New-Item -ItemType Directory -Force -Path $script:TestSlotGames | Out-Null
    $me = Get-Process -Id $PID
    Set-Content -LiteralPath (Join-Path $script:TestSlotGames "$($proc.Id).txt") -Encoding ASCII `
        -Value ("{0} {1} {2}" -f (Get-ProcessStartTicks $proc), $PID, (Get-ProcessStartTicks $me))
    return $proc
}

# Stops a test game if it still runs and drops its note.
function Stop-TestGame($Process) {
    if (-not $Process) { return }
    if (-not $Process.HasExited) { Stop-Process -Id $Process.Id -Force -ErrorAction SilentlyContinue; $Process.WaitForExit(15000) | Out-Null }
    Remove-Item -LiteralPath (Join-Path $script:TestSlotGames "$($Process.Id).txt") -Force -ErrorAction SilentlyContinue
}

# The run's log folder under $Root: <product>_<unix seconds at start>_pid<Id>, started at $Since or later.
function Find-TestRunFolder([string[]]$Roots, [int]$ProcessId, [datetime]$Since) {
    $sinceSecs = ([DateTimeOffset]$Since).ToUnixTimeSeconds() - 5
    foreach ($root in $Roots) {
        if (-not (Test-Path -LiteralPath $root)) { continue }
        $hit = Get-ChildItem -LiteralPath $root -Directory -Filter "*_pid$ProcessId" -ErrorAction SilentlyContinue |
            Where-Object { $_.Name -match "_(\d+)_pid$ProcessId$" -and [long]$Matches[1] -ge $sinceSecs } |
            Select-Object -First 1
        if ($hit) { return $hit.FullName }
    }
    return $null
}
