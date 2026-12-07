# Interleaved A/B benchmark of headless boot races (docs/8-player/17-performance.md, 28-wild-performance-ideas.md).
#
# Runs every configuration in turn (A B C A B C ...), each a headless boot race with MKW_PERF_STATS=2, and
# averages the per-frame lines of the race windows. Measurements on a shared machine are easily spoiled, so:
#   - each run waits until no build (ninja, clang, cmake) and no other WiiCompiled has run for -QuietSeconds;
#   - while a run is going, any such process that appears marks the run "disturbed", and disturbed runs are
#     left out of the averages (they are still listed);
#   - the log is found by the process id, never by "newest folder".
# Never point -Exe at a build someone is playing (Experiment while the game is open) or at native-build.
#
# Example (8 players at 60 fps, three switches against the default):
#   .\Launcher\Bench-Race.ps1 -Exe "$env:LOCALAPPDATA\Programs\WiiCompiled\InterpTest\WiiCompiled.exe" `
#       -Configs ([ordered]@{ default = @{}; dl = @{ MKW_GX_VTX_SHADOW_DL = '1' } })
# A configuration's EXE entry runs another build instead of -Exe (to compare builds); AFFINITY and PRIORITY
# override -Affinity and -Priority for that configuration. E.g.
#   -Configs ([ordered]@{ base = @{}; pgo = @{ EXE = 'C:\...\PgoUseTest\WiiCompiled.exe' } })
[CmdletBinding()]
param(
    [string]$Exe = '',
    # name -> hashtable of environment variables for that configuration
    [System.Collections.IDictionary]$Configs = ([ordered]@{ default = @{} }),
    # environment shared by every configuration (default: 8 screens, racers 5-8 local and CPU-driven, 60 fps)
    [hashtable]$BaseEnv = @{
        MKW_EIGHT_VIEW = '1'; MKW_EIGHT_VIEW_PADS = '1'; MKW_EIGHT_VIEW_PADS_CPU = '1'
        MKW_FRAMERATE = '60'; MKW_BOOT_SECTION = '27'
    },
    [string[]]$GameArgs = @('--race-players=4', '--race-cpu', '--headless'),
    [int]$Runs = 2,
    [int]$Seconds = 110,
    # race windows (240 frames each) dropped at the start of every run
    [int]$SkipWindows = 1,
    # a window counts as race only with at least this many draws (menus and loading draw a handful)
    [int]$MinDraws = 1000,
    [int]$QuietSeconds = 30,
    [int]$MaxWaitMinutes = 30,
    # a disturbed run is repeated (after waiting for quiet again) up to this many times in all
    [int]$Attempts = 3,
    # restrict the game to these logical CPUs (bit mask; 0 = all), e.g. 0xFF = the first 8, to imitate a smaller CPU
    [long]$Affinity = 0,
    # process priority class for the game (Normal, AboveNormal, High)
    [string]$Priority = 'Normal',
    [string]$OutDir = '',
    # quiet-machine limits (Bench-Guard.ps1): other programs' average CPU in % of one logical CPU, one program's,
    # and the lowest median CPU speed in % of base clock
    [double]$OtherCpuLimit = 50,
    [double]$SingleCpuLimit = 25,
    [double]$MinPerformance = 95,
    # Only summarize these existing console.log files (no runs; -Exe is then ignored)
    [string[]]$MeasureLog = @()
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

if ($MeasureLog.Count -eq 0) {
    if (-not $Exe -or -not (Test-Path -LiteralPath $Exe)) { throw "No executable at $Exe" }
    $Exe = (Resolve-Path -LiteralPath $Exe).Path
}
if ($Exe -match '\\native-build\\') { throw 'Copy the build to a test folder; never run from native-build.' }
# The runtime's data folder (kApplicationDirectoryName in runtime_config.h); builds from before the
# 8-player fork got its own product name log to WiiCompiled\Logs instead.
# A portable build (portable.txt beside the exe) logs to <exe folder>\UserData\Logs instead; both are searched.
$logRoots = @((Join-Path $env:LOCALAPPDATA 'WiiCompiled8P\Logs'))
if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $OutDir = Join-Path $env:TEMP ("wiicompiled-bench-" + (Get-Date -Format 'yyyyMMdd-HHmmss'))
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

function Get-Company([int]$OwnPid) {
    $names = 'ninja', 'clang', 'clang++', 'cmake', 'WiiCompiled', 'x86_64-w64-mingw32-clang++', 'lld', 'ld.lld'
    @(Get-Process -ErrorAction SilentlyContinue | Where-Object {
            ($names -contains $_.ProcessName -or $_.ProcessName -like 'clang*') -and $_.Id -ne $OwnPid
        } | ForEach-Object { "$($_.ProcessName):$($_.Id)" })
}

Import-Module (Join-Path $PSScriptRoot 'BenchGuard.psm1') -Force

function Wait-Quiet {
    $deadline = (Get-Date).AddMinutes($MaxWaitMinutes)
    $quietSince = Get-Date
    while ($true) {
        $company = @(Get-Company -OwnPid 0)
        if ($company.Count -gt 0) {
            $quietSince = Get-Date
            if ((Get-Date) -gt $deadline) { throw "Machine not quiet after $MaxWaitMinutes min: $($company -join ' ')" }
        } elseif (((Get-Date) - $quietSince).TotalSeconds -ge $QuietSeconds) {
            # Also no other program busy (Defender, Windows Update, indexing...) and the CPU not slowed, over 5 s.
            $g = New-BenchGuard -OtherCpuLimit $OtherCpuLimit -SingleCpuLimit $SingleCpuLimit -MinPerformance $MinPerformance
            for ($i = 0; $i -lt 5; ++$i) { Start-Sleep -Seconds 1; Step-BenchGuard $g }
            $v = Get-BenchGuardVerdict $g
            if (-not $v.Disturbed) { return }
            Write-Host "  waiting for quiet: $(Format-BenchGuardVerdict $v)"
            $quietSince = Get-Date
            if ((Get-Date) -gt $deadline) { throw "Machine not quiet after $MaxWaitMinutes min: $($v.Reasons)" }
        }
        Start-Sleep -Seconds 2
    }
}

# One 240-frame window is four lines (runtime/src/perf_stats.cpp, format of Dec 6, 2026):
#   [perf] busy ms/frame over 240 frames: avg A median M p95 P max X
#   [perf] waits/frame: <Site> <count>x <ms>ms ...        (EndFrameSync = frame-end join with the GX worker,
#                                                          VI = pacing idle, FrameSlot, GXDrawDone, ...)
#   [perf] cpu ms/frame: game G gx-worker W
#   [perf] per frame: wall ... | game busy ... | gx worker busy B (frame begin b, end e) | render worker busy R |
#          present F fps (...) | draws D
# The per-frame line closes the window. Fields (ms per frame unless noted):
#   busy/p95 game thread busy (avg, p95); efs EndFrameSync wait; vi VI wait (idle); slot FrameSlot wait;
#   gcpu/wcpu thread CPU time of the game thread and GX worker; gxw GX worker busy; gxend its frame-end share
#   (aurora_end_frame_gx: mostly waiting for aurora's command processor); rw render worker busy; fps presented.
$busyRegex = [regex]'\[perf\] busy ms/frame over \d+ frames: avg (?<busy>[\d.]+) median [\d.]+ p95 (?<p95>[\d.]+)'
$waitsRegex = [regex]'\[perf\] waits/frame:(?<rest>.*)$'
$siteRegex = [regex]'(?<site>\w+) [\d.]+x (?<ms>[\d.]+)ms'
$cpuRegex = [regex]'\[perf\] cpu ms/frame: game (?<gcpu>[\d.]+)(?: gx-worker (?<wcpu>[\d.]+))?'
$lineRegex = [regex]('\[perf\] per frame: wall (?<wall>[\d.]+) \| game busy [\d.]+ \| gx worker busy (?<gxw>[\d.]+) ' +
    '\(frame begin [\d.]+, end (?<gxend>[\d.]+)\) \| render worker busy (?<rw>[\d.]+) \| present (?<fps>[\d.]+) fps')
$drawRegex = [regex]'\| draws (?<draws>\d+)'
$fields = 'wall', 'busy', 'p95', 'efs', 'vi', 'slot', 'gcpu', 'wcpu', 'gxw', 'gxend', 'rw', 'fps', 'draws'

function Measure-Log([string]$Path) {
    $windows = @()
    $pending = @{}
    foreach ($line in [IO.File]::ReadAllLines($Path)) {
        $b = $busyRegex.Match($line)
        if ($b.Success) { $pending = @{ busy = [double]$b.Groups['busy'].Value; p95 = [double]$b.Groups['p95'].Value }; continue }
        $wm = $waitsRegex.Match($line)
        if ($wm.Success) {
            foreach ($s in $siteRegex.Matches($wm.Groups['rest'].Value)) {
                switch ($s.Groups['site'].Value) {
                    'EndFrameSync' { $pending.efs = [double]$s.Groups['ms'].Value }
                    'VI' { $pending.vi = [double]$s.Groups['ms'].Value }
                    'FrameSlot' { $pending.slot = [double]$s.Groups['ms'].Value }
                }
            }
            continue
        }
        $c = $cpuRegex.Match($line)
        if ($c.Success) {
            $pending.gcpu = [double]$c.Groups['gcpu'].Value
            if ($c.Groups['wcpu'].Success) { $pending.wcpu = [double]$c.Groups['wcpu'].Value }
            continue
        }
        $m = $lineRegex.Match($line)
        if (-not $m.Success) { continue }
        $d = $drawRegex.Match($line)
        $window = $pending
        $pending = @{}
        if (-not $d.Success -or [int]$d.Groups['draws'].Value -lt $MinDraws) { continue }
        $w = [ordered]@{}
        foreach ($f in $fields) {
            $w[$f] = if ($f -eq 'draws') { [double]$d.Groups['draws'].Value }
                     elseif ($m.Groups[$f].Success) { [double]$m.Groups[$f].Value }
                     elseif ($window.ContainsKey($f)) { $window[$f] } else { 0.0 }
        }
        $windows += [pscustomobject]$w
    }
    $windows = @($windows | Select-Object -Skip $SkipWindows)
    if ($windows.Count -eq 0) { return $null }
    $avg = [ordered]@{ windows = $windows.Count }
    foreach ($f in $fields) { $avg[$f] = [math]::Round(($windows | Measure-Object -Property $f -Average).Average, 2) }
    [pscustomobject]$avg
}

if ($MeasureLog.Count -gt 0) {
    $MeasureLog | ForEach-Object {
        $m = Measure-Log $_
        if ($m) { $m | Add-Member -NotePropertyName log -NotePropertyValue $_ -PassThru } else { Write-Warning "no race windows in $_" }
    } | Format-Table windows, wall, busy, p95, efs, vi, slot, gcpu, wcpu, gxw, gxend, rw, fps, draws, log -AutoSize |
        Out-String -Width 400 | Write-Host
    return
}

$results = @()
$names = @($Configs.Keys)
for ($run = 1; $run -le $Runs; ++$run) {
    foreach ($name in $names) {
      for ($attempt = 1; $attempt -le $Attempts; ++$attempt) {
        Wait-Quiet
        $runEnv = @{}
        $runExe = $Exe
        $runAffinity = $Affinity
        $runPriority = $Priority
        foreach ($k in $BaseEnv.Keys) { $runEnv[$k] = $BaseEnv[$k] }
        foreach ($k in $Configs[$name].Keys) {
            if ($k -eq 'EXE') { $runExe = (Resolve-Path -LiteralPath $Configs[$name][$k]).Path; continue }
            if ($k -eq 'AFFINITY') { $runAffinity = [long]$Configs[$name][$k]; continue }
            if ($k -eq 'PRIORITY') { $runPriority = [string]$Configs[$name][$k]; continue }
            $runEnv[$k] = $Configs[$name][$k]
        }
        $runEnv["MKW_PERF_STATS"] = '2'
        $saved = @{}
        foreach ($k in $runEnv.Keys) {
            $saved[$k] = [Environment]::GetEnvironmentVariable($k, 'Process')
            [Environment]::SetEnvironmentVariable($k, [string]$runEnv[$k], 'Process')
        }
        $started = Get-Date
        try {
            $proc = Start-Process -FilePath $runExe -ArgumentList $GameArgs -PassThru -WorkingDirectory (Split-Path $runExe)
        } finally {
            foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k], 'Process') }
        }
        if ($runAffinity -ne 0) { $proc.ProcessorAffinity = [IntPtr]$runAffinity }
        if ($runPriority -ne 'Normal') { $proc.PriorityClass = $runPriority }
        $company = @{}
        $guard = New-BenchGuard -IgnorePid $proc.Id -OtherCpuLimit $OtherCpuLimit -SingleCpuLimit $SingleCpuLimit -MinPerformance $MinPerformance
        $end = (Get-Date).AddSeconds($Seconds)
        while ((Get-Date) -lt $end -and -not $proc.HasExited) {
            foreach ($c in (Get-Company -OwnPid $proc.Id)) { $company[$c] = $true }
            Start-Sleep -Seconds 2
            Step-BenchGuard $guard
        }
        $verdict = Get-BenchGuardVerdict $guard
        $crashed = $proc.HasExited
        if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force; $proc.WaitForExit(10000) | Out-Null }
        # Process ids get reused: take the folder for this id created after this run started.
        $runRoots = @(@($logRoots) + (Join-Path (Split-Path $runExe) 'UserData\Logs') | Where-Object { Test-Path -LiteralPath $_ })
        $logDir = Get-ChildItem -LiteralPath $runRoots -Directory |
            Where-Object { $_.Name -like "*_pid$($proc.Id)" -and $_.CreationTime -ge $started.AddSeconds(-2) } |
            Sort-Object CreationTime | Select-Object -Last 1
        $log = if ($logDir) { Join-Path $logDir.FullName 'console.log' } else { $null }
        $m = if ($log -and (Test-Path -LiteralPath $log)) { Measure-Log $log } else { $null }
        # Split-screen frame rate levels this run went through (auto mode), e.g. "native 60 > 30 interpolated to 60"
        $levels = if ($log -and (Test-Path -LiteralPath $log)) {
            (Select-String -LiteralPath $log -Pattern '\[exp\] frame rate: ([^(:]+) \(' | ForEach-Object { $_.Matches[0].Groups[1].Value.Trim() }) -join ' > '
        } else { '' }
        $row = [ordered]@{
            config    = $name
            run       = $run
            disturbed = ($company.Count -gt 0 -or $verdict.Disturbed)
            crashed   = $crashed
            # e.g. "clang-22 x41, ninja x1"
            company   = (($company.Keys | ForEach-Object { ($_ -split ':')[0] } | Group-Object |
                    ForEach-Object { "$($_.Name) x$($_.Count)" }) -join ', ')
            # other programs' CPU (% of one logical CPU), the busiest of them, CPU speed (% of base clock)
            other_cpu = $verdict.OtherCpu
            other_top = $verdict.Top
            cpu_speed = $verdict.PerfMedian
            guard     = $verdict.Reasons
            log       = $log
            levels    = $levels
        }
        foreach ($f in @('windows') + $fields) { $row[$f] = if ($m) { $m.$f } else { $null } }
        $results += [pscustomobject]$row
        $flag = if ($row.disturbed) { "  DISTURBED: $(@($row.company, $row.guard | Where-Object { $_ }) -join '; ')" } elseif ($crashed) { '  EXITED EARLY' } else { '' }
        $flag += "  [others $($row.other_cpu)%, cpu speed $($row.cpu_speed)%]"
        if ($levels) { $flag += "  [levels: $levels]" }
        Write-Host ("{0,-12} run {1}.{2}: busy {3} p95 {4} end-sync {5} idle {6} gx {7} gx-end {8} fps {9} ({10} windows){11}" -f
            $name, $run, $attempt, $row.busy, $row.p95, $row.efs, $row.vi, $row.gxw, $row.gxend, $row.fps, $row.windows, $flag)
        if (-not $row.disturbed) { break }
      }
    }
}

$results | Export-Csv -NoTypeInformation -Path (Join-Path $OutDir 'runs.csv')
$summary = foreach ($name in $names) {
    $good = @($results | Where-Object { $_.config -eq $name -and -not $_.disturbed -and -not $_.crashed -and $_.windows })
    $s = [ordered]@{ config = $name; runs = $good.Count }
    foreach ($f in $fields) {
        $s[$f] = if ($good.Count) { [math]::Round(($good | Measure-Object -Property $f -Average).Average, 2) } else { $null }
    }
    [pscustomobject]$s
}
$summary | Export-Csv -NoTypeInformation -Path (Join-Path $OutDir 'summary.csv')
Write-Host ''
Write-Host 'ms per frame, mean of undisturbed runs (vi = idle):'
$summary | Format-Table config, runs, wall, busy, p95, efs, vi, gcpu, wcpu, gxw, gxend, rw, fps, draws -AutoSize | Out-String | Write-Host
Write-Host "CSV: $OutDir"
