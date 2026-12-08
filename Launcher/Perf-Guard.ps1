# Performance regression guard: is a candidate build slower than the build it replaces?
# (docs/8-player/33-draw-replay.md, "Perf guard")
#
# Runs the two builds as alternating headless 8-screen races (Bench-Race.ps1), throws out the runs that say
# nothing about the build, and prints a verdict:
#   OK                                         nothing got slower beyond the noise
#   REGRESSION: game busy +0.62 ms (...)       something did; the line names what and by how much
#   NOT ENOUGH CLEAN RUNS                      too few runs survived; run it again on a quieter PC
#
#   .\Launcher\Perf-Guard.ps1 -Base C:\...\LastPushed -Candidate C:\...\PlaytestBuild
#   .\Launcher\Perf-Guard.ps1 -FromCsv D:\bench\runs.csv -BaseName base -CandidateName new   # judge saved runs again
#
# What is compared, as the median over each build's clean runs (ms per frame):
#   game busy        the game thread's busy time (median frame of each 4 s window, averaged per run)
#   busy + wait      game busy plus the end-of-frame wait: when the frame is really finished
#   GX worker busy   the GX worker's own time
#   game busy p95    the slow frames
# A run is left out when
#   - other programs were busy during it (Bench-Race's quiet-machine guard), or
#   - it was a slow start: the placement log shows the GX worker under another last-level cache than the
#     game thread (doc 33, "Slow starts"). Builds with the keep-together rule never start slow; older ones do.
# The threshold comes from the measured spread: 2.5 standard errors of the difference of two medians
# (from the runs' median absolute deviation), and never less than -MinMs. A difference below it is noise.
# Exit code: 0 OK, 1 regression, 2 not enough clean runs.
# Never point -Base or -Candidate at native-build or at a build someone is playing; copy it first.
[CmdletBinding()]
param(
    [string]$Base = '',
    [string]$Candidate = '',
    [int]$Rounds = 6,
    [int]$Seconds = 90,
    # windows (4 s each) dropped at the start of each run's race
    [int]$SkipWindows = 8,
    [string]$OutDir = '',
    # the smallest difference ever called a regression, whatever the spread says
    [double]$MinMs = 0.15,
    # clean runs each build needs for a verdict
    [int]$MinRuns = 4,
    # judge an existing Bench-Race runs.csv instead of running anything
    [string]$FromCsv = '',
    [string]$BaseName = 'base',
    [string]$CandidateName = 'candidate',
    # wait for a quiet PC before every run (Bench-Race's own check; it gives up after 30 minutes). Without
    # it every run is made once and the busy ones are dropped afterwards, which always finishes.
    [switch]$WaitForQuiet
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

function Get-Median($Values) {
    $v = @($Values | Where-Object { $null -ne $_ } | ForEach-Object { [double]$_ } | Sort-Object)
    if ($v.Count -eq 0) { return [double]::NaN }
    ($v[[int][math]::Floor(($v.Count - 1) / 2)] + $v[[int][math]::Floor($v.Count / 2)]) / 2
}

# Where the placement log (MKW_CORE_PLACEMENT=log) left the game thread and the GX worker: 'split' when under
# different last-level caches (a slow start), 'together', or 'unknown' (no placement log, or not placed).
function Get-ChainPlacement([string]$Log, [string]$WhereLine) {
    $where = $WhereLine
    if (-not $where -and $Log -and (Test-Path -LiteralPath $Log)) {
        $m = @(Select-String -LiteralPath $Log -Pattern 'core placement: where: (.*)$')
        if ($m.Count) { $where = $m[-1].Matches[0].Groups[1].Value }
    }
    if ($where) {
        $gx = if ($where -match "'GX worker' cache (\d+)") { $Matches[1] } else { $null }
        $main = if ($where -match "'Main thread' cache (\d+)") { $Matches[1] } else { $null }
        if ($null -eq $gx -or $null -eq $main) { return 'unknown' }
        if ($gx -eq $main) { return 'together' } else { return 'split' }
    }
    if (-not $Log -or -not (Test-Path -LiteralPath $Log)) { return 'unknown' }
    # Builds from before the "where:" line: follow the moves. The log lists every core's mask and cache at
    # start, names the busy threads every ten seconds, and logs each thread's move to a core mask.
    $cacheOf = @{}; $nameOf = @{}; $maskOf = @{}
    foreach ($line in [IO.File]::ReadAllLines($Log)) {
        if ($line.IndexOf('core placement:') -lt 0) { continue }
        if ($line -match 'core placement: core mask (0x[0-9a-f]+) rank \d+ cache (\d+)') { $cacheOf[$Matches[1]] = $Matches[2]; continue }
        if ($line -match "core placement: thread (\d+) '([^']+)'") { $nameOf[$Matches[1]] = $Matches[2]; continue }
        if ($line -match 'core placement: thread (\d+) \(\d+%\) to core mask (0x[0-9a-f]+)') { $maskOf[$Matches[1]] = $Matches[2]; continue }
        if ($line -match 'core placement: thread (\d+) released') { $maskOf.Remove($Matches[1]) }
    }
    $cache = @{}
    foreach ($id in $maskOf.Keys) {
        if ($nameOf.ContainsKey($id) -and $cacheOf.ContainsKey($maskOf[$id])) { $cache[$nameOf[$id]] = $cacheOf[$maskOf[$id]] }
    }
    if (-not $cache.ContainsKey('GX worker') -or -not $cache.ContainsKey('Main thread')) { return 'unknown' }
    if ($cache['GX worker'] -eq $cache['Main thread']) { return 'together' } else { return 'split' }
}

if (-not $FromCsv) {
    foreach ($dir in @($Base, $Candidate)) {
        if (-not $dir -or -not (Test-Path -LiteralPath (Join-Path $dir 'WiiCompiled.exe'))) { throw "No WiiCompiled.exe in '$dir' (give -Base and -Candidate, two build folders)." }
        if ($dir -match '\\native-build(\\|$)') { throw 'Copy the build to a test folder; never run from native-build.' }
    }
    if (-not $OutDir) { $OutDir = Join-Path $env:TEMP ('perf-guard-' + (Get-Date -Format 'yyyyMMdd-HHmmss')) }
    New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
    $bench = @{
        Exe = (Join-Path $Base 'WiiCompiled.exe')
        Configs = ([ordered]@{ $BaseName = @{}; $CandidateName = @{ EXE = (Join-Path $Candidate 'WiiCompiled.exe') } })
        BaseEnv = @{
            MKW_EIGHT_VIEW = '1'; MKW_EIGHT_VIEW_PADS = '1'; MKW_EIGHT_VIEW_PADS_CPU = '1'; MKW_FRAMERATE = '60'
            MKW_BOOT_SECTION = '27'; MKW_RACE_DETERMINISTIC = '1'; MKW_CORE_PLACEMENT = 'log'
        }
        Runs = $Rounds; Seconds = $Seconds; SkipWindows = $SkipWindows; OutDir = $OutDir
    }
    if (-not $WaitForQuiet) { $bench.KeepDisturbed = $true }
    & (Join-Path $PSScriptRoot 'Bench-Race.ps1') @bench | Out-Null
    $FromCsv = Join-Path $OutDir 'runs.csv'
} elseif (-not $OutDir) {
    $OutDir = Split-Path -Parent (Resolve-Path -LiteralPath $FromCsv).Path
}

$runs = @(Import-Csv -LiteralPath $FromCsv)
$columns = @($runs | Select-Object -First 1 | ForEach-Object { $_.PSObject.Properties.Name })
$rows = foreach ($r in $runs) {
    if ($r.config -ne $BaseName -and $r.config -ne $CandidateName) { continue }
    $whereLine = if ($columns -contains 'placement') { $r.placement } else { '' }
    $why = ''
    if (-not $r.windows -or $r.crashed -eq 'True') { $why = 'no race measured' }
    elseif ($r.disturbed -eq 'True') { $why = "other programs busy ($($r.other_cpu)% of a CPU: $((($r.other_top -split ',')[0]).Trim()))" }
    else {
        $placement = Get-ChainPlacement $r.log $whereLine
        if ($placement -eq 'split') { $why = 'slow start (GX worker under the other cache)' }
    }
    [pscustomobject]@{
        config = $r.config; run = $r.run; dropped = $why
        busy = [double]$r.busymed; p95 = [double]$r.busyp95; sum = [double]$r.busymed + [double]$r.gxend
        gxw = [double]$r.gxw; idle = [double]$r.vi
    }
}
$rows = @($rows)
$metrics = [ordered]@{ busy = 'game busy'; sum = 'busy + wait'; gxw = 'GX worker busy'; p95 = 'game busy p95' }
$out = [System.Collections.Generic.List[string]]::new()
$out.Add("Perf guard: $CandidateName against $BaseName, 8 screens ($FromCsv)")
$clean = @{}
foreach ($name in @($BaseName, $CandidateName)) {
    $all = @($rows | Where-Object { $_.config -eq $name })
    $clean[$name] = @($all | Where-Object { -not $_.dropped })
    $dropped = @($all | Where-Object { $_.dropped })
    $out.Add(("  {0,-10} {1} runs, {2} clean; game busy of the clean runs: {3}" -f $name, $all.Count, $clean[$name].Count,
            (($clean[$name] | ForEach-Object { '{0:N2}' -f $_.busy }) -join ' ')))
    foreach ($d in $dropped) { $out.Add(("             run {0} left out: {1} (game busy {2:N2})" -f $d.run, $d.dropped, $d.busy)) }
}
$exit = 0
if ($clean[$BaseName].Count -lt $MinRuns -or $clean[$CandidateName].Count -lt $MinRuns) {
    $out.Add("NOT ENOUGH CLEAN RUNS (each build needs $MinRuns): no verdict. Run it again when the PC is quiet.")
    $exit = 2
} else {
    $n = [math]::Min($clean[$BaseName].Count, $clean[$CandidateName].Count)
    $worse = [System.Collections.Generic.List[string]]::new()
    $out.Add('  ms per frame        base   candidate    change   threshold')
    foreach ($key in $metrics.Keys) {
        $b = @($clean[$BaseName] | ForEach-Object { $_.$key }); $c = @($clean[$CandidateName] | ForEach-Object { $_.$key })
        $mb = Get-Median $b; $mc = Get-Median $c
        # spread: median absolute deviation of every clean run from its own build's median
        $dev = @($b | ForEach-Object { [math]::Abs($_ - $mb) }) + @($c | ForEach-Object { [math]::Abs($_ - $mc) })
        $sigma = 1.4826 * (Get-Median $dev)
        $threshold = [math]::Max($MinMs, 2.5 * 1.2533 * $sigma * [math]::Sqrt(2.0 / $n))
        $diff = $mc - $mb
        $mark = if ($diff -gt $threshold) { 'SLOWER' } elseif ($diff -lt -$threshold) { 'faster' } else { '' }
        $out.Add(("  {0,-15} {1,8:N2} {2,11:N2} {3,9:+0.00;-0.00} {4,11:N2}  {5}" -f $metrics[$key], $mb, $mc, $diff, $threshold, $mark))
        if ($mark -eq 'SLOWER') { $worse.Add(("{0} {1:+0.00} ms ({2:N2} to {3:N2}, threshold {4:N2})" -f $metrics[$key], $diff, $mb, $mc, $threshold)) }
    }
    $out.Add(("  idle                {0,5:N2} {1,11:N2}" -f (Get-Median ($clean[$BaseName] | ForEach-Object { $_.idle })), (Get-Median ($clean[$CandidateName] | ForEach-Object { $_.idle }))))
    if ($worse.Count) {
        $out.Add('REGRESSION: ' + ($worse -join '; '))
        # Time can move between the threads without the frame getting longer (doc 33, "Replay round 2").
        if (-not ($worse | Where-Object { $_ -like 'busy + wait*' })) {
            $out.Add('  (busy + wait is not slower: on this PC the frame finishes when it did; the listed thread does more.)')
        }
        $exit = 1
    } else { $out.Add('OK: nothing slower beyond the noise.') }
}
$out | ForEach-Object { Write-Host $_ }
$out | Set-Content -LiteralPath (Join-Path $OutDir 'perf-guard.txt') -Encoding UTF8
exit $exit
