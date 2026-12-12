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
    [Parameter(Mandatory = $true)][string]$Exe,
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
    # Do not wait for a quiet machine (only for other test games to end), run each start once, and keep
    # disturbed runs in the summary; they are still marked. For effects much larger than the noise of a
    # build in the background, e.g. counting slow starts.
    [switch]$KeepDisturbed
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

if (-not (Test-Path -LiteralPath $Exe)) { throw "No executable at $Exe" }
$Exe = (Resolve-Path -LiteralPath $Exe).Path
if ($Exe -match '\\native-build\\') { throw 'Copy the build to a test folder; never run from native-build.' }
# The runtime's data folder (kApplicationDirectoryName in runtime_config.h); builds from before the
# fork got its own product name log to WiiCompiled\Logs instead. The folder was WiiCompiled8P until the game's
# first run after the rename to 12-Player moved it; a PC where that hasn't happened yet still has the old one.
$logRoot = Join-Path $env:LOCALAPPDATA 'WiiCompiled12P\Logs'
if (-not (Test-Path $logRoot) -and (Test-Path (Join-Path $env:LOCALAPPDATA 'WiiCompiled8P\Logs'))) { $logRoot = Join-Path $env:LOCALAPPDATA 'WiiCompiled8P\Logs' }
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
    if ($KeepDisturbed) {
        while (Get-Process WiiCompiled -ErrorAction SilentlyContinue) { Start-Sleep -Seconds 3 } # one test game at a time
        return
    }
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

# The perf log (MKW_PERF_STATS=2) writes one block per 240-frame window; the "per frame" line closes it:
#   [perf] busy ms/frame over 240 frames: avg 8.568 median 8.436 p95 9.601 max 11.247
#   [perf] waits/frame: Other 11.95x 0.079ms GXDrawDone 3.97x 0.019ms EndFrameSync 3.34x 0.896ms ... VI 5.52x 7.060ms AudioJoin 11.11x 0.038ms ...
#   [perf] cpu ms/frame: game 8.643 gx-worker 6.048
#   [perf] per frame: wall 16.67 | game busy 8.57 | gx worker busy 5.99 (frame begin 0.01, end 0.92) | render worker busy 7.66 | present 60.0 fps (60.0 new) | draws 2549
# Logs from before Dec 2026 had everything on the "per frame" line; those are still read ($oldLineRegex).
$lineRegex = [regex]('\[perf\] per frame: wall (?<wall>[\d.]+) \| game busy (?<busy>[\d.]+) \| gx worker busy (?<gxw>[\d.]+) ' +
    '\(frame begin [\d.]+, end [\d.]+\) \| render worker busy (?<rw>[\d.]+) \| present (?<fps>[\d.]+) fps')
$oldLineRegex = [regex]('\[perf\] per frame: wall (?<wall>[\d.]+) \| game busy (?<busy>[\d.]+), waits: vi (?<vi>[\d.]+) ' +
    'gx-mid (?<gxmid>[\d.]+) gx-end (?<gxend>[\d.]+) aurora [\d.]+ audio (?<audio>[\d.]+) \| gx worker busy (?<gxw>[\d.]+) ' +
    '\(frame begin [\d.]+, end [\d.]+\) \| render worker busy (?<rw>[\d.]+) \| present (?<fps>[\d.]+) fps')
$busyRegex = [regex]'\[perf\] busy ms/frame over \d+ frames: avg [\d.]+ median (?<busymed>[\d.]+) p95 (?<busyp95>[\d.]+)'
$cpuRegex = [regex]'\[perf\] cpu ms/frame: game (?<cpugame>[\d.]+) gx-worker (?<cpugx>[\d.]+)'
# a wait's name in the log -> its column (ms per frame)
$waitNames = [ordered]@{ vi = 'VI'; gxmid = 'GXDrawDone'; gxend = 'EndFrameSync'; audio = 'AudioJoin' }
$drawRegex = [regex]'\| draws (?<draws>\d+)'
# busy = game thread busy (mean of the window), busymed / busyp95 = its median and 95th percentile frame,
# vi = idle, gxmid / gxend = waits for the GX worker, cpugame / cpugx = CPU time of the two threads
$fields = 'wall', 'busy', 'busymed', 'busyp95', 'vi', 'gxmid', 'gxend', 'audio', 'cpugame', 'cpugx', 'gxw', 'rw', 'fps'

function Get-Median($Values) {
    $v = @($Values | Where-Object { $null -ne $_ } | Sort-Object)
    if ($v.Count -eq 0) { return $null }
    [math]::Round(($v[[int][math]::Floor(($v.Count - 1) / 2)] + $v[[int][math]::Floor($v.Count / 2)]) / 2, 2)
}

function Measure-Log([string]$Path) {
    $windows = @()
    $w = [ordered]@{}
    foreach ($f in $fields) { $w[$f] = $null }
    foreach ($line in [IO.File]::ReadAllLines($Path)) {
        if ($line.IndexOf('[perf]') -lt 0) { continue }
        $m = $busyRegex.Match($line)
        if ($m.Success) { $w.busymed = [double]$m.Groups['busymed'].Value; $w.busyp95 = [double]$m.Groups['busyp95'].Value; continue }
        $m = $cpuRegex.Match($line)
        if ($m.Success) { $w.cpugame = [double]$m.Groups['cpugame'].Value; $w.cpugx = [double]$m.Groups['cpugx'].Value; continue }
        if ($line.IndexOf('[perf] waits/frame:') -ge 0) {
            foreach ($f in $waitNames.Keys) {
                $m = [regex]::Match($line, " $($waitNames[$f]) [\d.]+x (?<ms>[\d.]+)ms")
                $w[$f] = if ($m.Success) { [double]$m.Groups['ms'].Value } else { 0.0 }
            }
            continue
        }
        $m = $lineRegex.Match($line)
        if (-not $m.Success) { $m = $oldLineRegex.Match($line) }
        if (-not $m.Success) { continue }
        foreach ($f in $fields) { if ($m.Groups[$f].Success) { $w[$f] = [double]$m.Groups[$f].Value } }
        $d = $drawRegex.Match($line)
        if ($d.Success -and [int]$d.Groups['draws'].Value -ge $MinDraws) { $windows += [pscustomobject]$w }
        $w = [ordered]@{}
        foreach ($f in $fields) { $w[$f] = $null }
    }
    $windows = @($windows | Select-Object -Skip $SkipWindows)
    if ($windows.Count -eq 0) { return $null }
    $avg = [ordered]@{ windows = $windows.Count }
    foreach ($f in $fields) {
        $have = @($windows | Where-Object { $null -ne $_.$f })
        $avg[$f] = if ($have.Count) { [math]::Round(($have | Measure-Object -Property $f -Average).Average, 2) } else { $null }
    }
    # Does the speed hold for the whole race? Lowest and highest window (median frame of each).
    $meds = @($windows | Where-Object { $null -ne $_.busymed } | ForEach-Object { $_.busymed })
    $avg.busylow = if ($meds.Count) { ($meds | Measure-Object -Minimum).Minimum } else { $null }
    $avg.busyhigh = if ($meds.Count) { ($meds | Measure-Object -Maximum).Maximum } else { $null }
    [pscustomobject]$avg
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
        # A portable build (portable.txt next to the exe) keeps its logs under its own UserData folder.
        $logDir = Get-ChildItem -Path @((Join-Path (Split-Path $runExe) 'UserData\Logs'), $logRoot) -Directory -ErrorAction SilentlyContinue |
            Where-Object { $_.Name -like "*_pid$($proc.Id)" -and $_.CreationTime -ge $started.AddSeconds(-2) } |
            Sort-Object CreationTime | Select-Object -Last 1
        $log = if ($logDir) { Join-Path $logDir.FullName 'console.log' } else { $null }
        $m = if ($log -and (Test-Path -LiteralPath $log)) { Measure-Log $log } else { $null }
        # Split-screen frame rate levels this run went through (auto mode), e.g. "native 60 > 30 interpolated to 60"
        $levels = if ($log -and (Test-Path -LiteralPath $log)) {
            (Select-String -LiteralPath $log -Pattern '\[exp\] frame rate: ([^(:]+) \(' | ForEach-Object { $_.Matches[0].Groups[1].Value.Trim() }) -join ' > '
        } else { '' }
        $where = @(if ($log -and (Test-Path -LiteralPath $log)) { Select-String -LiteralPath $log -Pattern 'core placement: where: (.*)$' })
        $placement = if ($where.Count) { $where[-1].Matches[0].Groups[1].Value.Trim() } else { '' }
        $split = @($where | Where-Object { $_.Line -match 'SPLIT over caches' }).Count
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
            # MKW_CORE_PLACEMENT=log: where the busy threads ended up (cache, core mask, priority), and
            # how often the log found them split over two caches
            placement = $placement
            split     = $split
        }
        foreach ($f in @('windows') + $fields + @('busylow', 'busyhigh')) { $row[$f] = if ($m) { $m.$f } else { $null } }
        $results += [pscustomobject]$row
        $flag = if ($row.disturbed) { "  DISTURBED: $(@($row.company, $row.guard | Where-Object { $_ }) -join '; ')" } elseif ($crashed) { '  EXITED EARLY' } else { '' }
        $flag += "  [others $($row.other_cpu)%, cpu speed $($row.cpu_speed)%]"
        if ($levels) { $flag += "  [levels: $levels]" }
        Write-Host ("{0,-12} run {1}.{2}: busy {3} (median {4}, windows {5}-{6}) gx-end {7} idle {8} cpu {9}/{10} fps {11} ({12} windows){13}" -f
            $name, $run, $attempt, $row.busy, $row.busymed, $row.busylow, $row.busyhigh, $row.gxend, $row.vi, $row.cpugame,
            $row.cpugx, $row.fps, $row.windows, $flag)
        if ($placement) { Write-Host "             $placement" }
        if (-not $row.disturbed -or $KeepDisturbed) { break }
      }
    }
}

$results | Export-Csv -NoTypeInformation -Path (Join-Path $OutDir 'runs.csv')
$summary = foreach ($name in $names) {
    $good = @($results | Where-Object { $_.config -eq $name -and ($KeepDisturbed -or -not $_.disturbed) -and -not $_.crashed -and $_.windows })
    $s = [ordered]@{ config = $name; runs = $good.Count }
    foreach ($f in $fields) {
        $s[$f] = if ($good.Count) { [math]::Round(($good | Measure-Object -Property $f -Average).Average, 2) } else { $null }
    }
    # Starts differ (docs/8-player/33, "Slow starts"): the median over runs, the spread, and every run's busy.
    $busy = @($good | ForEach-Object { $_.busymed })
    $s.busy_median = Get-Median $busy
    $s.busy_min = if ($busy.Count) { ($busy | Measure-Object -Minimum).Minimum } else { $null }
    $s.busy_max = if ($busy.Count) { ($busy | Measure-Object -Maximum).Maximum } else { $null }
    $s.busy_runs = ($busy | ForEach-Object { '{0:N2}' -f $_ }) -join ' '
    [pscustomobject]$s
}
$summary | Export-Csv -NoTypeInformation -Path (Join-Path $OutDir 'summary.csv')
Write-Host ''
Write-Host "ms per frame, mean of $(if ($KeepDisturbed) { 'all' } else { 'undisturbed' }) runs (vi = idle):"
$summary | Format-Table config, runs, wall, busy, gxmid, gxend, vi, cpugame, cpugx, gxw, rw, fps -AutoSize | Out-String | Write-Host
Write-Host 'game busy per run (median frame of each window, averaged), over undisturbed runs:'
$summary | Format-Table config, runs, busy_median, busy_min, busy_max, busy_runs -AutoSize -Wrap | Out-String | Write-Host
Write-Host "CSV: $OutDir"
