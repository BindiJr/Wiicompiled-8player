# Pre-playtest check: headless 8-player cases on one build folder, PASS/FAIL per case.
#
#   .\Launcher\Pre-Playtest-Check.ps1 -ExeDir "$env:LOCALAPPDATA\Programs\WiiCompiled\MergePlay"
#   .\Launcher\Pre-Playtest-Check.ps1 -ExeDir ... -Only M8,B8     # some cases only
#   .\Launcher\Pre-Playtest-Check.ps1 -ExeDir ... -Quick          # M8, B8, C8: about 3 minutes, for
#                                                               # day-to-day work; the full set before a playtest
#
# Each case boots the game headless with test switches, waits for "test: ending the race" (or a timeout),
# stops the game and reads that run's console.log:
#   - "race screens 4 -> N" with the case's N
#   - "test: ending the race"
#   - none of "unmapped guest touch", "Runtime error", any "ERROR" line (the guest heap check's included) or
#     an audio guard overrun, and no crash* file in the run's log folder
# Before each case it waits while any WiiCompiled, ninja or cmake process runs (a build, or someone playing).
# Problem reports that a crash put on the desktop are removed when their report.txt names this folder's exe
# (only those); the run's log folder keeps the crash files.
# Cases come from docs/8-player/38-race-screen-table.md section 4. Never forces a boot section that does not
# match the racer count (team VS 0x27 with 1 racer crashes for test reasons only).
# Exit code: 0 when every case passes, 1 otherwise. About 1.5 minutes per case.
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$ExeDir,
    [string[]]$Only = @(),
    # M8, B8 and C8 only (8-screen VS, balloon battle, Coin Runners)
    [switch]$Quick,
    # seconds after GO before MKW_TEST_END_RACE ends the race
    [int]$EndRaceAfter = 30,
    # per-case limit, boot to end of race
    [int]$CaseTimeout = 180
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$exe = Join-Path $ExeDir 'WiiCompiled.exe'
if (-not (Test-Path -LiteralPath $exe)) { throw "No WiiCompiled.exe in $ExeDir" }
$exe = (Resolve-Path -LiteralPath $exe).Path
if ($exe -match '\\native-build\\') { throw 'Copy the build to a test folder; never run from native-build.' }

# MKW_GUEST_HEAP_CHECK: the race heap is walked every 300 race steps and at race exit (heap_check.part.h); a
# write past a grown manager's block shows as a "heap-check: ERROR" line (docs/8-player/44-technical-audit.md A1).
$race = @{ MKW_EIGHT_VIEW = '1'; MKW_TEST_END_RACE = "$EndRaceAfter"; MKW_GUEST_HEAP_CHECK = '300' }
$pads = @{ MKW_EIGHT_VIEW_PADS = '1'; MKW_EIGHT_VIEW_PADS_CPU = '1' }
# 0x2B is the real battle section (the menus use it for 5-8 players too); without it the boot races the battle in
# the 1-player VS section 0x20 (VS HUD, no battle end). Builds before #7 (docs/8-player/24-battle-mode.md gap 1) fail
# B6/B8 with an unmapped guest touch at 0x524D434D: racers 5-8's end-of-battle point lookup.
$battle = @{ MKW_EIGHT_VIEW_BATTLE = '1'; MKW_BOOT_SECTION = '2B' }
$raceArgs = @('--headless', '--race-players=4', '--race-cpu')
$battleArgs = $raceArgs + '--race-battle=balloon'
# Port 1's presses through the menus (pad reads, ~60 a second; each press lasts 6 reads).
$ev = @(); $t = 1500; $ev += "${t}:A"
foreach ($k in 0..3) { $t += 250; $ev += "${t}:A" }
$t += 300; $ev += "${t}:A"; $t += 200; $ev += "${t}:A"
foreach ($p in 0..2) { $t += 800; $ev += "${t}:A"; $t += 100; $ev += "${t}:A" }
$t += 900; foreach ($k in 0..7) { $ev += "${t}:A"; $t += 150 }
$soloScript = $ev -join ','
# The same with the VS rules' "CPU: None" (NOCPU): on the Solo / Team Race page UP to Rules and A; on the rules
# page DOWN to CPU, RIGHT twice to None, A (on to the next row), DOWN 4 times to OK, A; back on the page DOWN to
# Solo Race and A. The rest as in SOLO, 3350 reads later. The pages wait for input, so each step leaves time to
# spare (200-700 reads): with steps 100 reads apart a slow boot lost the UP and the CPUs stayed on.
$ev = @(); $t = 1500; $ev += "${t}:A"
foreach ($k in 0..1) { $t += 250; $ev += "${t}:A" }
$t += 700; $ev += "${t}:UP"; $t += 200; $ev += "${t}:A"
$t += 450; $ev += "${t}:DOWN"; $t += 200; $ev += "${t}:RIGHT"; $t += 200; $ev += "${t}:RIGHT"; $t += 200; $ev += "${t}:A"
foreach ($k in 0..3) { $t += 200; $ev += "${t}:DOWN" }
$t += 200; $ev += "${t}:A"; $t += 450; $ev += "${t}:DOWN"; $t += 200; $ev += "${t}:A"
$t += 250; $ev += "${t}:A"
$t += 300; $ev += "${t}:A"; $t += 200; $ev += "${t}:A"
foreach ($p in 0..2) { $t += 800; $ev += "${t}:A"; $t += 100; $ev += "${t}:A" }
$t += 900; foreach ($k in 0..7) { $ev += "${t}:A"; $t += 150 }
$noCpuScript = $ev -join ','

# Screens = the N in "race screens 4 -> N"; Expect / Forbid = extra log lines (regex).
$cases = @(
    @{ Name = 'M8';   Env = $race + $pads + @{ MKW_BOOT_SECTION = '23' }; Args = $raceArgs; Screens = 8 }
    # No CPU with a player's character (eight_view_cpu_picks.cpp): M8 with a clash planted at race setup (the first CPU
    # given player 5's character); the race-setup check has to pick again. Not in -Quick.
    @{ Name = 'CPUPICK'; Env = $race + $pads + @{ MKW_BOOT_SECTION = '23'; MKW_TEST_MENU_PLAYERS = '8'; MKW_TEST_CPU_CLASH = '1' }; Args = $raceArgs; Screens = 8
       Expect = @('cpu picks: test: racer 9 given player 5', 'cpu picks: CPU has a player''s character',
                  'cpu picks: race setup: no CPU has a character of players 1-8') }
    # 12 screens in a 4x3 grid (MKW_TWELVE_VIEW, docs/8-player/66 section 7): players 5-8 on CPU-driven pads as in M8,
    # screens 9-12 follow the next four CPUs. First 12-player milestone; not in -Quick.
    # 9-11 players (a 9-12 pick, MKW_TEST_MENU_PLAYERS=N): players 5-N on CPU-driven pads, 3x3 for 9, 4x3 with 2 / 1
    # TV screens for 10 / 11 (docs/8-player/66 section 10).
    @{ Name = 'M9';   Env = $race + $pads + @{ MKW_BOOT_SECTION = '23'; MKW_TEST_MENU_PLAYERS = '9' }; Args = $raceArgs; Screens = 9
       Expect = @('pads: racer 9 \(screen 9\) driven by extra pad 5') }
    @{ Name = 'M10';  Env = $race + $pads + @{ MKW_BOOT_SECTION = '23'; MKW_TEST_MENU_PLAYERS = '10' }; Args = $raceArgs; Screens = 12
       Expect = @('screens 11-12 are TV screens', 'pads: racer 10 \(screen 10\) driven by extra pad 6') }
    @{ Name = 'M11';  Env = $race + $pads + @{ MKW_BOOT_SECTION = '23'; MKW_TEST_MENU_PLAYERS = '11' }; Args = $raceArgs; Screens = 12
       Expect = @('screens 12-12 are TV screens', 'pads: racer 11 \(screen 11\) driven by extra pad 7') }
    @{ Name = 'M12';  Env = $race + $pads + @{ MKW_BOOT_SECTION = '23'; MKW_TWELVE_VIEW = '1' }; Args = $raceArgs; Screens = 12
       Expect = @('twelve-screen: cameras 9-12 built for racers', 'culling screens 5-12 from cameras 5-12',
                  'pads: racer 12 \(screen 12\) driven by extra pad 8') }
    @{ Name = 'M6TV'; Env = $race + $pads + @{ MKW_BOOT_SECTION = '23'; MKW_TEST_MENU_PLAYERS = '5' }; Args = $raceArgs; Screens = 6
       Expect = @('six-screen: .*TV screens') }
    @{ Name = 'M8TV'; Env = $race + $pads + @{ MKW_BOOT_SECTION = '23'; MKW_TEST_MENU_PLAYERS = '7' }; Args = $raceArgs; Screens = 8 }
    @{ Name = 'M2';   Env = $race + @{ MKW_BOOT_SECTION = '21' }; Args = @('--headless', '--race-players=2', '--race-cpu'); Screens = 4 }
    @{ Name = 'M3';   Env = $race + @{ MKW_BOOT_SECTION = '23' }; Args = @('--headless', '--race-players=3', '--race-cpu'); Screens = 8 }
    @{ Name = 'B6';   Env = $race + $pads + $battle + @{ MKW_TEST_MENU_PLAYERS = '5' }; Args = $battleArgs; Screens = 6 
       Expect = @('battle end: racer \d+ placed beside') }
    @{ Name = 'B8';   Env = $race + $pads + $battle; Args = $battleArgs; Screens = 8
       Expect = @('battle end: racer \d+ placed beside') }
    # Coin Runners, 8 screens (the coin manager capped to 4 screens; build #13 ran out of heap while the race
    # loaded). Any extra per-screen coin stacks must be made once per race, not once per coin.
    @{ Name = 'C8';   Env = $race + $pads + $battle; Args = $raceArgs + '--race-battle=coin'; Screens = 8
       Expect = @('coin manager: per-screen 2D coin stacks for 4 screens', 'battle end: racer \d+ placed beside')
       Forbid = @('coin stacks: .*made(?s:.*)coin stacks: .*made') }
    # Coin Runners, 8 screens: every screen x racer coin-pile cell against the base game's rule (a pile shows on every
    # screen but its owner's while the racer holds coins). Launcher/Test-CoinMatrix.ps1 reads the run's log. Not in -Quick.
    @{ Name = 'C8M';  Env = $race + $pads + $battle + @{ MKW_EIGHT_VIEW_COINMATRIX = '1' }; Args = $raceArgs + '--race-battle=coin'
       Screens = 8; CoinMatrix = $true }
    # Solo testing through the menus (8 players, VS, Luigi Circuit): port 1 scripted with MKW_EXP_PAD1_SCRIPT
    # (MKW_TEST_PADS would turn solo testing off); the stand-ins join and pick by themselves.
    @{ Name = 'SOLO'; Env = $race + @{ MKW_BOOT_SECTION = '54'; MKW_TEST_MENU_PLAYERS = '8'; MKW_SOLO_TESTING = '1'
                                       MKW_EXP_PAD1_SCRIPT = $soloScript }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Screens = 8; Timeout = 330
       Expect = @('menu: solo testing: player 8 joins', 'players 5-8 have picked their drift',
                  'picks: racers 5-8 get players 5-8''s picks', 'assigned screens 4-7 to spectated racers',
                  'cpu picks: race setup: no CPU has a character of players 1-8') }
    # The same through the menus as a 12-player game: players 9-12 join on the connect page (solo testing's
    # stand-ins), pick in a round of their own after players 1-8's shared pages, and drive racers 9-12 with those
    # picks on pads 9-12 (docs/8-player/66 section 10).
    @{ Name = 'SOLO12'; Env = $race + @{ MKW_BOOT_SECTION = '54'; MKW_TEST_MENU_PLAYERS = '12'; MKW_SOLO_TESTING = '1'
                                         MKW_EXP_PAD1_SCRIPT = $soloScript }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Screens = 12; Timeout = 330
       Expect = @('menu: connect screen with 12 boxes', 'menu: solo testing: player 12 joins',
                  'picks: players 9-12 pick now', 'picks: player 12: character', 'picks: racers 5-12 get players 5-12''s picks',
                  'cpu picks: race setup: no CPU has a character of players 1-12',
                  'pads: racer 12 \(screen 12\) driven by extra pad 8') }
    # SOLO with the VS rules' CPU: None (user, Dec 9, 2026: no CPUs gave the 4-player split). Players 5-8's racers
    # were left empty, so they got no screens. Only the 8 players race.
    @{ Name = 'NOCPU'; Env = $race + @{ MKW_BOOT_SECTION = '54'; MKW_TEST_MENU_PLAYERS = '8'; MKW_SOLO_TESTING = '1'
                                        MKW_EXP_PAD1_SCRIPT = $noCpuScript }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Screens = 8; Timeout = 480
       Expect = @('race setup: 4 of racers 5-8 were empty \(CPU: None\)', 'picks: racers 5-8 get players 5-8''s picks',
                  'assigned screens 4-7 to spectated racers') }
)
if ($Quick -and $Only.Count -eq 0) { $Only = @('M8', 'B8', 'C8') }
if ($Only.Count -gt 0) {
    $want = @($Only | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim().ToUpperInvariant() })
    $cases = @($cases | Where-Object { $want -contains $_.Name.ToUpperInvariant() })
    if ($cases.Count -eq 0) { throw "No case named $($Only -join ', ')" }
}

$logRoots = @((Join-Path $env:LOCALAPPDATA 'WiiCompiled8P\Logs'), (Join-Path $ExeDir 'UserData\Logs'))
$desktop = [Environment]::GetFolderPath('Desktop')

function Wait-Quiet {
    $said = $false
    while ($true) {
        $busy = @(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.ProcessName -in @('WiiCompiled', 'ninja', 'cmake') })
        if ($busy.Count -eq 0) { return }
        if (-not $said) {
            Write-Host ("  waiting: {0} running" -f (($busy | ForEach-Object { "$($_.ProcessName) ($($_.Id))" }) -join ', '))
            $said = $true
        }
        Start-Sleep -Seconds 10
    }
}

# The run's log folder: <product>_<unix seconds at start>_pid<Id>. Process ids get reused and folders stay 4 days,
# so only a folder whose start time is this case's (not an older run that had the same pid) counts.
function Find-RunFolder([int]$ProcessId, [datetime]$Since) {
    $sinceSecs = ([DateTimeOffset]$Since).ToUnixTimeSeconds() - 5
    foreach ($root in $logRoots) {
        if (-not (Test-Path -LiteralPath $root)) { continue }
        $hit = Get-ChildItem -LiteralPath $root -Directory -Filter "*_pid$ProcessId" -ErrorAction SilentlyContinue |
            Where-Object { $_.Name -match "_(\d+)_pid$ProcessId$" -and [long]$Matches[1] -ge $sinceSecs } |
            Select-Object -First 1
        if ($hit) { return $hit.FullName }
    }
    return $null
}

# Desktop problem reports made since $since whose report.txt exe line is this build; returns their names.
function Remove-OwnReports([datetime]$since) {
    $removed = @()
    $reports = @(Get-ChildItem -LiteralPath $desktop -Filter 'WiiCompiled-report-*' -ErrorAction SilentlyContinue |
        Where-Object { $_.LastWriteTime -ge $since.AddSeconds(-5) })
    foreach ($r in $reports) {
        $txt = if ($r.PSIsContainer) { Join-Path $r.FullName 'report.txt' } else { $null }
        if (-not $txt -or -not (Test-Path -LiteralPath $txt)) { continue }
        $line = Select-String -LiteralPath $txt -Pattern '^exe: (.*)$' | Select-Object -First 1
        if (-not $line -or $line.Matches[0].Groups[1].Value.Trim() -ne $exe) { continue }
        $zip = "$($r.FullName).zip"
        Remove-Item -LiteralPath $r.FullName -Recurse -Force
        if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
        $removed += $r.Name
    }
    return $removed
}

$results = @()
$started = Get-Date
Write-Host "Pre-playtest check: $exe ($($cases.Count) cases)"
foreach ($case in $cases) {
    Wait-Quiet
    $t0 = Get-Date
    $saved = @{}
    foreach ($k in $case.Env.Keys) {
        $saved[$k] = [Environment]::GetEnvironmentVariable($k, 'Process')
        [Environment]::SetEnvironmentVariable($k, [string]$case.Env[$k], 'Process')
    }
    try {
        $proc = Start-Process -FilePath $exe -ArgumentList $case.Args -PassThru -WorkingDirectory $ExeDir -WindowStyle Hidden
    } finally {
        foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k], 'Process') }
    }
    $runDir = $null; $log = $null; $endedAt = $null; $exitedEarly = $false
    $deadline = $t0.AddSeconds($(if ($case.ContainsKey('Timeout')) { $case.Timeout } else { $CaseTimeout }))
    while ((Get-Date) -lt $deadline) {
        Start-Sleep -Seconds 2
        if (-not $runDir) { $runDir = Find-RunFolder $proc.Id $t0; if ($runDir) { $log = Join-Path $runDir 'console.log' } }
        if ($proc.HasExited) { $exitedEarly = $true; break }
        if (-not $endedAt -and $log -and (Test-Path -LiteralPath $log) -and
            (Select-String -LiteralPath $log -SimpleMatch 'test: ending the race' -Quiet)) { $endedAt = Get-Date }
        # a few seconds past the race end, so a crash in the results scene shows too
        if ($endedAt -and ((Get-Date) - $endedAt).TotalSeconds -ge 8) { break }
    }
    if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force; $proc.WaitForExit(15000) | Out-Null }
    Start-Sleep -Seconds 2 # console.log and crash files land

    $why = @()
    $text = if ($log -and (Test-Path -LiteralPath $log)) { Get-Content -LiteralPath $log -Raw } else { '' }
    if (-not $text) { $why += 'no console.log' }
    else {
        $m = [regex]::Matches($text, 'race screens (\d+) -> (\d+)')
        if ($m.Count -eq 0) { $why += 'no "race screens" line' }
        elseif ([int]$m[0].Groups[2].Value -ne $case.Screens) { $why += "race screens 4 -> $($m[0].Groups[2].Value), want $($case.Screens)" }
        if ($text -notmatch 'test: ending the race') { $why += 'race never ended' }
        if ($text -match 'unmapped guest touch(?!es)') { $why += 'unmapped guest touch' }
        if ($text -match 'Runtime error') { $why += 'Runtime error' }
        # Lines the runtime marks as errors: heap check, grown-manager misses, [dvd] and others. In the 40 runs
        # before this check was added the only one was a real failure (no DVD root).
        $errorLine = [regex]::Match($text, '(?m)^.*\bERROR\b.*$')
        if ($errorLine.Success) { $why += 'ERROR line: ' + $errorLine.Value.Trim() }
        if ($text -match 'was written past its end') { $why += 'audio guard overrun' }
        if ($case.ContainsKey('Expect')) { foreach ($e in $case.Expect) { if ($text -notmatch $e) { $why += "no line matching '$e'" } } }
        if ($case.ContainsKey('Forbid')) { foreach ($f in $case.Forbid) { if ($text -match $f) { $why += "matched forbidden '$f'" } } }
    }
    if ($case.ContainsKey('CoinMatrix') -and $text) {
        $matrix = & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'Test-CoinMatrix.ps1') -Log $log
        if ($LASTEXITCODE -ne 0) { $why += 'coin matrix: ' + ((@($matrix) | Where-Object { $_ -match '^\s+screen \d+ |^FAIL' }) -join '; ') }
    }
    if ($runDir -and @(Get-ChildItem -LiteralPath $runDir -Filter 'crash*' -ErrorAction SilentlyContinue).Count -gt 0) { $why += 'crash files' }
    if ($exitedEarly -and -not $endedAt) { $why += "game exited (code $($proc.ExitCode))" }
    $reports = @(Remove-OwnReports $t0)
    if ($reports.Count -gt 0) { $why += "problem report removed from desktop ($($reports -join ', '))" }

    $secs = [int]((Get-Date) - $t0).TotalSeconds
    $ok = $why.Count -eq 0
    $results += [pscustomobject]@{ Case = $case.Name; Ok = $ok }
    if ($ok) { Write-Host ("PASS {0,-5} ({1} s)" -f $case.Name, $secs) -ForegroundColor Green }
    else { Write-Host ("FAIL {0,-5} ({1} s): {2}`n     log: {3}" -f $case.Name, $secs, ($why -join '; '), $log) -ForegroundColor Red }
}

$failed = @($results | Where-Object { -not $_.Ok })
Write-Host ("{0} of {1} passed in {2:N1} min" -f ($results.Count - $failed.Count), $results.Count, ((Get-Date) - $started).TotalMinutes)
exit $(if ($failed.Count -eq 0) { 0 } else { 1 })
