# Replay-Timing.ps1: the timed answer to "draw replay: default it or delete it?" (doc 79, D1). Runs without any
# Claude session, from a one-time Windows scheduled task in the quiet window.
#
#   .\Launcher\Replay-Timing.ps1 -Dry          # now: skip the build (uses -DryExe), one short pair, keeps disturbed runs
#   .\Launcher\Replay-Timing.ps1               # the night's run (refuses to start outside 00:25-02:30)
#
# Steps, logged to <OutRoot>\replay-timing.log:
#   1. build (from 00:30): a clean checkout of -Branch at its tip in its own worktree (-SourceDir), a release build
#      (PGO + thin LTO, Build-Playtest -Release -Full) in its own workspace, into Programs\WiiCompiled\ReplayTiming;
#   2. wait for -TimingStart (01:00), then hold the timing slot (Test-Slot.ps1, -Kind Timing: no other game, no build);
#   3. alternating pairs, replay off / on, the same exe, with the other two playtest options on in both
#      (AURORA_GEOMETRY_REUSE=1, MKW_GX_DL_DIGEST=generation): Bench-Race.ps1 in batches of -PairsPerBatch, each
#      run a headless 8-screen race of -Seconds; no batch starts after -StopBy (02:20, so the last one ends before 02:30) or once -MaxPairs are done;
#   4. the verdict: Perf-Guard.ps1 over every run (off = base, replay = candidate; it drops disturbed runs and slow
#      starts and takes its threshold from the measured spread, never less than 0.05 ms), then one line in
#      <OutRoot>\RESULT.txt by the small-speedup rule (0.05 ms or more beyond the noise, 3 or more clean pairs):
#        DEFAULT IT    replay makes "busy + wait" (when the frame is really finished) faster and game busy no slower
#        DELETE IT     it does not: no gain alone was the last measurement too (doc 36), and it is 2,200 lines
#        NO VERDICT    too few clean runs; run it again
# Exit code 0 when the run finished (whatever the verdict), 1 when a step failed, 2 when outside the window.
[CmdletBinding()]
param(
    [switch]$Dry,
    [string]$Repo = 'D:\mariokart_8_player\Wiicompiled',
    [string]$Branch = 'eight-player-split-screen',
    [string]$SourceDir = 'D:\mariokart_8_player\replay-timing-src',
    [string]$Workspace = 'D:\mariokart_8_player\replay-timing-ws',
    [string]$OutRoot = 'D:\mariokart_8_player\session-notes\replay-timing-dec12',
    [string]$Toolkit = '',
    [string]$TimingStart = '01:00',
    [string]$StopBy = '02:20',   # last batch start: a batch takes about 8 minutes and another session's runs own 02:30
    [int]$PairsPerBatch = 2,
    [int]$MaxPairs = 12,
    [int]$Seconds = 90,
    # -Dry only: the build to time instead of building one
    [string]$DryExe = "$env:LOCALAPPDATA\Programs\WiiCompiled\MergePlay\WiiCompiled.exe"
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'Test-Slot.ps1')
$programs = Join-Path $env:LOCALAPPDATA 'Programs\WiiCompiled'
if (-not $Toolkit) { $Toolkit = if ($env:COMBINED_TOOLKIT) { $env:COMBINED_TOOLKIT } else { Join-Path $programs 'Toolkit' } }
$now = Get-Date
if (-not $Dry -and -not (($now.Hour -eq 0 -and $now.Minute -ge 25) -or $now.Hour -eq 1 -or ($now.Hour -eq 2 -and $now.Minute -lt 30))) {
    Write-Host "Replay-Timing: $($now.ToString('HH:mm')) is outside 00:25-02:30; not starting."; exit 2
}
if ($Dry) { $OutRoot = Join-Path $OutRoot 'dry-run'; $PairsPerBatch = 1; $MaxPairs = 1; $Seconds = 70 }   # 45 s: the first run of a cold copy had not reached the race
New-Item -ItemType Directory -Force $OutRoot | Out-Null
Start-Transcript -Path (Join-Path $OutRoot 'replay-timing.log') -Append | Out-Null
$resultFile = Join-Path $OutRoot 'RESULT.txt'
$step = 'start'; $commit = '?'
function Write-Result([string]$text) {
    $line = "Replay timing $(Get-Date -Format 'yyyy-MM-dd HH:mm')$(if ($Dry) { ' (dry run)' }), $Branch at ${commit}: $text"
    Add-Content -LiteralPath $resultFile -Value $line -Encoding UTF8
    Write-Host $line
}
# Today's (or, started before midnight, tomorrow's) clock time.
function Get-ClockTime([string]$hhmm) {
    $t = [datetime]::ParseExact($hhmm, 'HH:mm', $null)
    if ((Get-Date).Hour -ge 12 -and $t.Hour -lt 12) { $t = $t.AddDays(1) }
    return $t
}

$code = 0
try {
    if ($Dry) {
        $exe = $DryExe
        if (-not (Test-Path -LiteralPath $exe)) { throw "no exe at $exe (-DryExe)" }
        $commit = 'the -DryExe build'
    } else {
        # 1. A clean checkout of the branch's tip, and a release build of it in its own workspace.
        $step = 'source'
        $ErrorActionPreference = 'Continue'
        if (-not (Test-Path -LiteralPath (Join-Path $SourceDir '.git'))) {
            & git -C $Repo worktree add --detach $SourceDir $Branch 2>&1 | ForEach-Object { "$_" }
        } else {
            & git -C $SourceDir checkout --quiet --detach $Branch 2>&1 | ForEach-Object { "$_" }
        }
        if ($LASTEXITCODE -ne 0) { throw "checkout of $Branch failed" }
        & git -C $SourceDir submodule update --init aurora-main 2>&1 | ForEach-Object { "$_" }
        if ($LASTEXITCODE -ne 0) { throw 'aurora-main update failed' }
        $ErrorActionPreference = 'Stop'
        $commit = (& git -C $SourceDir rev-parse --short HEAD)
        Write-Host "source: $Branch at $commit in $SourceDir"

        $step = 'build'
        New-Item -ItemType Directory -Force -Path $Workspace | Out-Null
        $assets = Join-Path $Workspace 'Assets'
        if (-not (Test-Path -LiteralPath (Join-Path $assets 'main.dol'))) {
            $from = @('D:\mariokart_8_player\mkw-merge-ws\Assets', (Join-Path $programs 'BuildWorkspace\Assets')) |
                Where-Object { Test-Path -LiteralPath (Join-Path $_ 'main.dol') } | Select-Object -First 1
            if (-not $from) { throw 'No Assets\main.dol to copy into the workspace' }
            Copy-Item -LiteralPath $from -Destination $assets -Recurse -Force
        }
        $deps = Join-Path $Workspace 'Dependencies'
        if (-not (Test-Path -LiteralPath $deps)) {
            New-Item -ItemType Junction -Path $deps -Target (Join-Path $programs 'BuildWorkspace\Dependencies') | Out-Null
        }
        $t = Get-Date
        & (Join-Path $SourceDir 'Launcher\Build-Playtest.ps1') -Release -Full -Target 'ReplayTiming' -Workspace $Workspace `
            -OutDir (Join-Path $OutRoot 'build-out') -Toolkit $Toolkit -RuntimeSource $SourceDir `
            -AuroraSource (Join-Path $SourceDir 'aurora-main')
        $exe = Join-Path $programs 'ReplayTiming\WiiCompiled.exe'
        # Build-Playtest leaves $LASTEXITCODE to its last tool: the build counts when the exe is newer than its start.
        if (-not (Test-Path -LiteralPath $exe) -or (Get-Item -LiteralPath $exe).LastWriteTime -lt $t) { throw 'release build failed' }
        # A new target folder has no settings or NAND: without them the game says "no disc".
        $target = Split-Path -Parent $exe
        if (-not (Test-Path -LiteralPath (Join-Path $target 'portable.txt'))) {
            Copy-Item -LiteralPath (Join-Path $programs 'MergePlay\portable.txt') -Destination $target
            robocopy (Join-Path $programs 'MergePlay\UserData') (Join-Path $target 'UserData') /E /XD Logs /NFL /NDL /NJH /NJS /NP | Out-Null
        }
        Write-Host "built $exe at $(Get-Date -Format HH:mm)"

        $step = 'waiting for the timing slot'
        $start = Get-ClockTime $TimingStart
        while ((Get-Date) -lt $start) { Start-Sleep -Seconds 20 }
    }
    $stop = if ($Dry) { (Get-Date).AddHours(1) } else { Get-ClockTime $StopBy }

    # 2-3. Alternating pairs under the timing slot.
    $step = 'timing'
    $baseEnv = @{
        MKW_EIGHT_VIEW = '1'; MKW_EIGHT_VIEW_PADS = '1'; MKW_EIGHT_VIEW_PADS_CPU = '1'; MKW_FRAMERATE = '60'
        MKW_BOOT_SECTION = '27'; MKW_RACE_DETERMINISTIC = '1'; MKW_CORE_PLACEMENT = 'log'
        AURORA_GEOMETRY_REUSE = '1'; MKW_GX_DL_DIGEST = 'generation'
    }
    $configs = [ordered]@{ off = @{ MKW_DRAW_REPLAY = '0' }; replay = @{ MKW_DRAW_REPLAY = '1' } }   # on by default since D1
    $all = @(); $batch = 0; $pairs = 0
    $slot = Enter-TestSlot -Kind Timing
    try {
        Write-Host "timing slot held at $(Get-Date -Format HH:mm); batches of $PairsPerBatch pair(s), $Seconds s per run, until $($stop.ToString('HH:mm')) or $MaxPairs pairs"
        while ($pairs -lt $MaxPairs -and (Get-Date) -lt $stop) {
            $batch++
            $dir = Join-Path $OutRoot ("batch{0:00}" -f $batch)
            $bench = @{ Exe = $exe; Configs = $configs; BaseEnv = $baseEnv; Runs = $PairsPerBatch; Seconds = $Seconds; OutDir = $dir }
            if ($Dry) { $bench.KeepDisturbed = $true }   # a plumbing check in the daytime: don't wait for a quiet PC
            & (Join-Path $PSScriptRoot 'Bench-Race.ps1') @bench | Out-Null
            $csv = Join-Path $dir 'runs.csv'
            if (-not (Test-Path -LiteralPath $csv)) { Write-Host "batch ${batch}: no results"; break }
            $all += Import-Csv -LiteralPath $csv
            $pairs += $PairsPerBatch
            Write-Host "batch $batch done at $(Get-Date -Format HH:mm) ($pairs pair(s) so far)"
        }
    } finally {
        Exit-TestSlot $slot
    }
    if (-not $all.Count) { throw 'no runs were measured' }
    $runsCsv = Join-Path $OutRoot 'runs.csv'
    $all | Export-Csv -NoTypeInformation -LiteralPath $runsCsv

    # 4. The verdict.
    $step = 'verdict'
    $guard = @{ FromCsv = $runsCsv; BaseName = 'off'; CandidateName = 'replay'; MinMs = 0.05; MinRuns = $(if ($Dry) { 1 } else { 3 }); OutDir = $OutRoot }
    $ErrorActionPreference = 'Continue'
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'Perf-Guard.ps1') @(
        '-FromCsv', $runsCsv, '-BaseName', 'off', '-CandidateName', 'replay', '-MinMs', '0.05',
        '-MinRuns', "$($guard.MinRuns)", '-OutDir', $OutRoot) | ForEach-Object { "$_" }
    $guardExit = $LASTEXITCODE
    $ErrorActionPreference = 'Stop'
    $text = @(Get-Content -LiteralPath (Join-Path $OutRoot 'perf-guard.txt'))
    # Perf-Guard's table lines: "  game busy   base   candidate   change   threshold  mark".
    function Get-Row([string]$name) {
        $l = $text | Where-Object { $_ -match "^\s+$([regex]::Escape($name))\s+(-?[\d.]+)\s+(-?[\d.]+)\s+([+-][\d.]+)\s+([\d.]+)\s*(\w*)" } | Select-Object -First 1
        if (-not $l) { return $null }
        $null = $l -match "^\s+$([regex]::Escape($name))\s+(-?[\d.]+)\s+(-?[\d.]+)\s+([+-][\d.]+)\s+([\d.]+)\s*(\w*)"
        [pscustomobject]@{ Off = [double]$Matches[1]; On = [double]$Matches[2]; Change = [double]$Matches[3]; Threshold = [double]$Matches[4]; Mark = $Matches[5] }
    }
    $busy = Get-Row 'game busy'; $sum = Get-Row 'busy + wait'
    if ($guardExit -eq 2 -or -not $busy -or -not $sum) {
        Write-Result "NO VERDICT: too few clean runs ($pairs pair(s) run). See perf-guard.txt in $OutRoot."
    } else {
        $numbers = 'game busy {0:N2} -> {1:N2} ms ({2:+0.00;-0.00}, threshold {3:N2}); busy + wait {4:N2} -> {5:N2} ms ({6:+0.00;-0.00}, threshold {7:N2}); {8} pair(s)' -f `
            $busy.Off, $busy.On, $busy.Change, $busy.Threshold, $sum.Off, $sum.On, $sum.Change, $sum.Threshold, $pairs
        if ($sum.Mark -eq 'faster' -and $busy.Mark -ne 'SLOWER') {
            Write-Result "DEFAULT IT: draw replay finishes the frame sooner beyond the noise. $numbers"
        } else {
            Write-Result "DELETE IT: draw replay does not finish the frame sooner by 0.05 ms beyond the noise. $numbers"
        }
    }
} catch {
    Write-Result "FAILED at ${step}: $($_.Exception.Message)"
    $code = 1
} finally {
    Stop-Transcript | Out-Null
}
exit $code
