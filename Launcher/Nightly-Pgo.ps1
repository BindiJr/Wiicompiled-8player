# Nightly-Pgo.ps1: an unattended PGO retrain with a timing verdict (doc 40, P13). Run it at night, when nobody plays
# and no other build or game runs; it leaves one result line in the morning. It never changes the shipped profile:
# the new one is a candidate the conductor merges only if it passes the small-speedup rule (0.05 ms or more).
#
#   .\Launcher\Nightly-Pgo.ps1                 # the whole run (~1.5-2 h: two release builds, training, 5 timing pairs)
#   .\Launcher\Nightly-Pgo.ps1 -DryRun         # one short training race, 1 short timing pair: checks the plumbing
#
# Steps, each logged to <OutRoot>\<date>\nightly.log:
#   1. source: a clean checkout of -Branch (default eight-player-split-screen) in its own worktree (-SourceDir), so
#      nobody's uncommitted work goes in, with its aurora-main;
#   2. OLD: a release build (PGO with the shipped profile + thin LTO, Build-Playtest -Release) in its own workspace
#      (-Workspace, never the shared BuildWorkspace), copied to Programs\WiiCompiled\NightlyPgoOld;
#   3. training: Train-Pgo.ps1 against that workspace, the new profile written only to <OutRoot>\<date>\profile
#      (the playtest switches are Train-Pgo's own: geometry reuse, display-list digest, draw replay);
#   4. NEW: the same release build with the new profile (Build-Playtest -Override), copied to
#      Programs\WiiCompiled\NightlyPgoNew;
#   4b. M8 and B8 on the new build (Pre-Playtest-Check); a failure stops the run before the timing;
#   5. timing: Bench-Race.ps1 alternating OLD and NEW (-Pairs runs each), each in a fresh copy (Test-Slot.ps1
#      New-TestCopy), holding the Timing test slot (alone: no other game, no build);
#   6. the verdict: one line appended to <OutRoot>\RESULT.txt and printed.
# Exit code 0 when the run finished (whatever the verdict), 1 when a step failed (the line says which).
#
# Scheduling (doc 40 P13): a Windows scheduled task, e.g. daily at 01:15, "Run only when user is logged on" (the game
# needs the desktop session), action:
#   powershell.exe -NoProfile -ExecutionPolicy Bypass -File D:\mariokart_8_player\Wiicompiled\Launcher\Nightly-Pgo.ps1 -StopBy 09:00
# The conductor asks the user before creating it.
[CmdletBinding()]
param(
    [string]$Repo = 'D:\mariokart_8_player\Wiicompiled',
    [string]$Branch = 'eight-player-split-screen',
    [string]$SourceDir = 'D:\mariokart_8_player\nightly-pgo-src',
    [string]$Workspace = 'D:\mariokart_8_player\nightly-pgo-ws',
    [string]$OutRoot = 'D:\mariokart_8_player\nightly-pgo',
    # The toolkit whose compiler builds both (default: $env:COMBINED_TOOLKIT, else the installed Toolkit). Once main
    # builds the translator from source (w/translator-src), Build-Playtest takes it from there.
    [string]$Toolkit = '',
    [string]$Project = 'mkwii-ntsc-u',
    [int]$Pairs = 5,
    [int]$BenchSeconds = 110,
    [int]$TrainSeconds = 110,
    [string[]]$Scenarios = @(),
    # One short training race and one short timing pair: checks every step without the night's cost.
    [switch]$DryRun,
    # No new step starts after this time (e.g. 09:00, when the user may play); the run ends with a FAILED line saying so.
    [Nullable[datetime]]$StopBy = $null
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
if ($DryRun) {
    $Pairs = 1; $BenchSeconds = 40; $TrainSeconds = 75   # the game writes its profile every 1,800 frames (vi.cpp): 25 s wrote none
    if ($Scenarios.Count -eq 0) { $Scenarios = @('8p-60') }
}
$programs = Join-Path $env:LOCALAPPDATA 'Programs\WiiCompiled'
if (-not $Toolkit) { $Toolkit = if ($env:COMBINED_TOOLKIT) { $env:COMBINED_TOOLKIT } else { Join-Path $programs 'Toolkit' } }
$stamp = Get-Date -Format 'yyyyMMdd-HHmm'
$out = Join-Path $OutRoot $stamp
New-Item -ItemType Directory -Force -Path $out | Out-Null
$resultFile = Join-Path $OutRoot 'RESULT.txt'
Start-Transcript -LiteralPath (Join-Path $out 'nightly.log') | Out-Null
$step = 'start'

function Assert-Time([string]$next) {
    if ($StopBy -and (Get-Date) -ge $StopBy) { throw "out of time: it is past $($StopBy.ToString('HH:mm')) (-StopBy), so $next did not start" }
}

function Write-Result([string]$text) {
    $line = "Nightly PGO $stamp$(if ($DryRun) { ' (dry run)' }): $text"
    Add-Content -LiteralPath $resultFile -Value $line -Encoding UTF8
    Write-Host $line
}

try {
    # 1. A clean checkout of the branch in its own worktree.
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

    # The workspace's game files and prebuilt dependencies, as the conductor's merge workspace has them.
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

    $buildPlaytest = Join-Path $SourceDir 'Launcher\Build-Playtest.ps1'
    $buildOut = Join-Path $out 'build-out'
    $common = @{ Release = $true; Full = $true; Workspace = $Workspace; OutDir = $buildOut; Toolkit = $Toolkit
                 RuntimeSource = $SourceDir; AuroraSource = (Join-Path $SourceDir 'aurora-main') }

    # Build-Playtest leaves $LASTEXITCODE to its last tool (robocopy's 1 means "copied"): a build counts as done when
    # its target's exe was written after it started.
    function Test-Built([string]$target, [datetime]$since) {
        $exe = Join-Path $programs "$target\WiiCompiled.exe"
        return (Test-Path -LiteralPath $exe) -and (Get-Item -LiteralPath $exe).LastWriteTime -ge $since
    }

    # 2. OLD: the shipped profile.
    $step = 'old build'
    Assert-Time $step
    $t = Get-Date
    & $buildPlaytest @common -Target 'NightlyPgoOld'
    if (-not (Test-Built 'NightlyPgoOld' $t)) { throw 'release build with the shipped profile failed' }

    # 3. Training, into a candidate folder only.
    $step = 'training'
    Assert-Time $step
    $profileDir = Join-Path $out 'profile'
    $train = @{ Workspace = $Workspace; Toolkit = $Toolkit; Project = $Project; TrainSeconds = $TrainSeconds
                TrainDir = (Join-Path $programs 'NightlyPgoTrain'); OutDir = $profileDir }
    if ($Scenarios.Count -gt 0) { $train.Scenarios = $Scenarios }
    & (Join-Path $SourceDir 'Launcher\Train-Pgo.ps1') @train
    $gz = Join-Path $profileDir "$Project.profdata.gz"
    if (-not (Test-Path -LiteralPath $gz)) { throw 'training wrote no profile' }

    # 4. NEW: the candidate profile. (LocalBuild names the unpacked profile by its hash, so every compile line changes
    # and the compiler cache can't hand back an object built with the old one.)
    $step = 'new build'
    Assert-Time $step
    $override = @{ "runtime/pgo/$Project.profdata.gz" = $gz; "runtime/pgo/$Project.json" = (Join-Path $profileDir "$Project.json") }
    $t = Get-Date
    & $buildPlaytest @common -Target 'NightlyPgoNew' -Override $override
    if (-not (Test-Built 'NightlyPgoNew' $t)) { throw 'release build with the new profile failed' }

    # 4b. The new build still races: M8 and B8 (pass/fail, before the timing).
    $step = 'M8 + B8'
    Assert-Time $step
    & (Join-Path $SourceDir 'Launcher\Pre-Playtest-Check.ps1') -ExeDir (Join-Path $programs 'NightlyPgoNew') -Only M8,B8
    if ($LASTEXITCODE -ne 0) { throw 'M8 or B8 failed on the new build' }

    # 5. Timing pairs, alone on the PC.
    $step = 'timing'
    Assert-Time $step
    . (Join-Path $SourceDir 'Launcher\Test-Slot.ps1')
    $slot = Enter-TestSlot -Kind Timing
    if (-not $slot) { throw 'no timing slot' }
    try {
        $oldDir = New-TestCopy -ExeDir (Join-Path $programs 'NightlyPgoOld') -Name 'pgo-old'
        $newDir = New-TestCopy -ExeDir (Join-Path $programs 'NightlyPgoNew') -Name 'pgo-new'
        $bench = Join-Path $out 'bench'
        & (Join-Path $SourceDir 'Launcher\Bench-Race.ps1') -Exe (Join-Path $oldDir 'WiiCompiled.exe') `
            -Configs ([ordered]@{ old = @{}; new = @{ EXE = (Join-Path $newDir 'WiiCompiled.exe') } }) `
            -Runs $Pairs -Seconds $BenchSeconds -OutDir $bench
    } finally { Exit-TestSlot $slot }

    # 6. The verdict.
    $step = 'verdict'
    $summary = Import-Csv -LiteralPath (Join-Path $bench 'summary.csv')
    $o = $summary | Where-Object config -eq 'old'
    $n = $summary | Where-Object config -eq 'new'
    if (-not $o -or -not $n -or -not $o.busy_median -or -not $n.busy_median) { throw 'no undisturbed timing runs' }
    $delta = [double]$n.busy_median - [double]$o.busy_median
    $pairsOk = [math]::Min([int]$o.runs, [int]$n.runs)
    $verdict = if ($delta -le -0.05 -and $pairsOk -ge 3) { 'PASSES the 0.05 ms rule: a candidate to merge' }
               elseif ($delta -le -0.05) { "faster, but only $pairsOk undisturbed pair(s); not enough to merge" }
               else { 'not faster by 0.05 ms: keep the shipped profile' }
    Write-Result ("{0} at {1}: game busy {2:N2} -> {3:N2} ms per frame ({4:+0.00;-0.00} ms, {5} pair(s)); {6}. Profile: {7}" -f
        $Branch, $commit, [double]$o.busy_median, [double]$n.busy_median, $delta, $pairsOk, $verdict, $gz)
    $code = 0
} catch {
    Write-Result "FAILED at $step`: $($_.Exception.Message) (log: $(Join-Path $out 'nightly.log'))"
    $code = 1
} finally {
    Stop-Transcript | Out-Null
}
exit $code
