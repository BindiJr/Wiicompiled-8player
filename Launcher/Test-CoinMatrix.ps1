# Coin Runners coin-pile check: which kart coin piles each screen draws, against the base game's rule.
#
#   .\Launcher\Test-CoinMatrix.ps1 -ExeDir "$env:LOCALAPPDATA\Programs\WiiCompiled\<test folder>"            # 8 players
#   .\Launcher\Test-CoinMatrix.ps1 -ExeDir ... -Players 4      # the base game's 4-player split (8-player mode off)
#   .\Launcher\Test-CoinMatrix.ps1 -Log <console.log>          # check a log only, no run
#
# The run boots Coin Runners headless in battle section 0x2B, CPUs driving every kart, with
# MKW_EIGHT_VIEW_COINMATRIX=1 (runtime/src/hle/eight_view/coin_matrix.part.h). Once a second the game logs, for
# each screen, which racers' kart piles that screen drew in its last frame and every racer's coins:
#   coinmatrix: screen N racer R: drawn [a b ...] coins c1 .. c12 frames F: f1 .. f12
#
# The rule (the base game's, from a 4-player reference run; docs/8-player/24-battle-mode.md):
#   screen S draws racer R's pile  <=>  R holds at least one coin  and  R is not the racer on screen S.
#
# Each log line is one sample per screen x racer cell. A cell fails when it disagrees with the rule in at
# least -MinBad samples and in more than -MaxBadShare of the samples where the rule applies that way
# (a pile can lag its coin count by a frame, so one stray sample is not a failure). Exit 0 on PASS, 1 on FAIL.
# Before a run it waits while any WiiCompiled, ninja or cmake process runs (a build, or someone playing).
[CmdletBinding()]
param(
    [string]$ExeDir,
    [ValidateSet(4, 8)][int]$Players = 8,
    # with -Players 8: the menu's player count (5-8; 6 gives the 3x2 grid of 6 screens). 0 = the boot's own (8 screens)
    [ValidateSet(0, 5, 6, 7, 8)][int]$MenuPlayers = 0,
    [string]$Log,
    # seconds after GO before MKW_TEST_END_RACE ends the race
    [int]$EndRaceAfter = 40,
    [int]$Timeout = 220,
    [int]$MinBad = 2,
    # The own stack's height on screen per model unit in the 4-player reference (the "~H" of coinhud lines)
    [double]$RefStackSize = 0.0028, # measured Dec 6, 2026 (4 players, Delfino Pier)
    [double]$SizeTolerance = 0.15,
    [double]$MaxBadShare = 0.25
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

function Invoke-Run {
    $exe = Join-Path $ExeDir 'WiiCompiled.exe'
    if (-not (Test-Path -LiteralPath $exe)) { throw "No WiiCompiled.exe in $ExeDir" }
    $exe = (Resolve-Path -LiteralPath $exe).Path
    if ($exe -match '\\native-build\\') { throw 'Copy the build to a test folder; never run from native-build.' }

    $envs = @{ MKW_EIGHT_VIEW_COINMATRIX = '1'; MKW_TEST_END_RACE = "$EndRaceAfter"; MKW_BOOT_SECTION = '2B' }
    if ($Players -eq 8) {
        $envs += @{ MKW_EIGHT_VIEW = '1'; MKW_EIGHT_VIEW_BATTLE = '1'; MKW_EIGHT_VIEW_PADS = '1'; MKW_EIGHT_VIEW_PADS_CPU = '1' }
        if ($MenuPlayers -gt 0) { $envs['MKW_TEST_MENU_PLAYERS'] = "$MenuPlayers" }
    } else {
        # "0" turns the 8-player screens off whatever Config.toml's [eight_player] says.
        $envs += @{ MKW_EIGHT_VIEW = '0'; MKW_EIGHT_VIEW_BATTLE = '0' }
    }
    $runArgs = @('--headless', '--race-players=4', '--race-cpu', '--race-battle=coin')

    while ($true) {
        $busy = @(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.ProcessName -in @('WiiCompiled', 'ninja', 'cmake') })
        if ($busy.Count -eq 0) { break }
        Write-Host ("  waiting: {0} running" -f (($busy | ForEach-Object { "$($_.ProcessName) ($($_.Id))" }) -join ', '))
        Start-Sleep -Seconds 15
    }
    $t0 = Get-Date
    $saved = @{}
    foreach ($k in $envs.Keys) {
        $saved[$k] = [Environment]::GetEnvironmentVariable($k, 'Process')
        [Environment]::SetEnvironmentVariable($k, [string]$envs[$k], 'Process')
    }
    try {
        $proc = Start-Process -FilePath $exe -ArgumentList $runArgs -PassThru -WorkingDirectory $ExeDir -WindowStyle Hidden
    } finally {
        foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k], 'Process') }
    }
    Write-Host "Coin matrix: $Players players, $exe (pid $($proc.Id))"
    $roots = @((Join-Path $env:LOCALAPPDATA 'WiiCompiled8P\Logs'), (Join-Path $ExeDir 'UserData\Logs'))
    $sinceSecs = ([DateTimeOffset]$t0).ToUnixTimeSeconds() - 5
    $logFile = $null; $endedAt = $null
    $deadline = $t0.AddSeconds($Timeout)
    while ((Get-Date) -lt $deadline) {
        Start-Sleep -Seconds 2
        if (-not $logFile) {
            foreach ($root in $roots) {
                if (-not (Test-Path -LiteralPath $root)) { continue }
                $hit = Get-ChildItem -LiteralPath $root -Directory -Filter "*_pid$($proc.Id)" -ErrorAction SilentlyContinue |
                    Where-Object { $_.Name -match "_(\d+)_pid$($proc.Id)$" -and [long]$Matches[1] -ge $sinceSecs } |
                    Select-Object -First 1
                if ($hit) { $logFile = Join-Path $hit.FullName 'console.log'; break }
            }
        }
        if ($proc.HasExited) { break }
        if (-not $endedAt -and $logFile -and (Test-Path -LiteralPath $logFile) -and
            (Select-String -LiteralPath $logFile -SimpleMatch 'test: ending the race' -Quiet)) { $endedAt = Get-Date }
        if ($endedAt -and ((Get-Date) - $endedAt).TotalSeconds -ge 3) { break }
    }
    if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force; $proc.WaitForExit(15000) | Out-Null }
    Start-Sleep -Seconds 2
    if (-not $logFile -or -not (Test-Path -LiteralPath $logFile)) { throw 'No console.log found for the run.' }
    if (-not $endedAt) { Write-Host '  note: the race did not reach "test: ending the race"' -ForegroundColor Yellow }
    return $logFile
}

if (-not $Log) {
    if (-not $ExeDir) { throw 'Give -ExeDir (run the game) or -Log (check a console.log).' }
    $Log = Invoke-Run
}
Write-Host "log: $Log"

$re = [regex]'coinmatrix: screen (\d+) racer (-?\d+): drawn \[([\d ]*)\] coins ([\d ]+) frames (\d+): ([\d ]+)(?:\| listed \d+ options ([0-9A-Fa-f ]+))?'
$samples = @()
foreach ($line in [IO.File]::ReadLines($Log)) {
    # The rule is for the battle itself: once MKW_TEST_END_RACE ends it, the end-of-battle scene takes every
    # pile away (all screens at once; seen Dec 6, 2026), so later samples aren't counted.
    if ($line.Contains('test: ending the race')) { break }
    $m = $re.Match($line)
    if (-not $m.Success) { continue }
    $drawn = @(); if ($m.Groups[3].Value.Trim()) { $drawn = @($m.Groups[3].Value.Trim() -split ' ' | ForEach-Object { [int]$_ }) }
    # "drawn" there is "in the screen's gathered draw list". nw4r::g3d::ScnMdlSimple::G3dProc (USA 0x80071410)
    # returns at once for task t when the object's option word (+204) has bit 1 << (t - 1): 0x20 for DRAW_OPA (6),
    # 0x40 for DRAW_XLU (7). The game sets those per screen (ModelDirector::UpdateVisibility), so a pile is drawn
    # only when it is listed and not both bits are set.
    if ($m.Groups[7].Success -and $m.Groups[7].Value.Trim()) {
        $opts = @($m.Groups[7].Value.Trim() -split ' ' | ForEach-Object { [Convert]::ToUInt32($_, 16) })
        $drawn = @($drawn | Where-Object { ($opts[$_ - 1] -band 0x60) -ne 0x60 })
    }
    $samples += [pscustomobject]@{
        Screen = [int]$m.Groups[1].Value
        Racer  = [int]$m.Groups[2].Value
        Drawn  = $drawn
        Coins  = @($m.Groups[4].Value.Trim() -split ' ' | ForEach-Object { [int]$_ })
    }
}
if ($samples.Count -eq 0) {
    Write-Host 'FAIL: no coinmatrix lines (a build without coin_matrix.part.h, or not a Coin Runners race)' -ForegroundColor Red
    exit 1
}
# Samples taken while nobody holds a coin say nothing about piles (the start of the race).
$screens = @($samples | ForEach-Object { $_.Screen } | Sort-Object -Unique)
$owner = @{}
foreach ($s in $samples) { $owner[$s.Screen] = $s.Racer }
Write-Host ("{0} samples, screens {1}; racers on them: {2}" -f $samples.Count, ($screens -join ' '),
    (($screens | ForEach-Object { "$_=r$($owner[$_])" }) -join ' '))

# Per cell: samples where the rule says "draw" and "don't draw", and how many of each disagreed.
$cells = @{}
foreach ($s in $samples) {
    for ($r = 1; $r -le 12; $r++) {
        $coins = $s.Coins[$r - 1]
        $want = ($coins -gt 0) -and ($r -ne $s.Racer)
        $got = $s.Drawn -contains $r
        $key = "$($s.Screen),$r"
        if (-not $cells.ContainsKey($key)) {
            $cells[$key] = [pscustomobject]@{ Screen = $s.Screen; Racer = $r; Want = 0; Missed = 0; Not = 0; Extra = 0
                                              MissCoins = 0; ExtraCoins = 0; Own = ($r -eq $s.Racer) }
        }
        $c = $cells[$key]
        if ($want) { $c.Want++; if (-not $got) { $c.Missed++; $c.MissCoins = $coins } }
        else { $c.Not++; if ($got) { $c.Extra++; $c.ExtraCoins = $coins } }
    }
}

# The matrix: rows screens, columns racers. '#' drawn as the rule says, '.' not drawn as it says,
# 'M' missing (should draw), 'X' extra (should not draw), lower case when it disagreed only now and then.
Write-Host ''
Write-Host ('screen  ' + ((1..12 | ForEach-Object { '{0,3}' -f $_ }) -join ''))
$failures = @()
foreach ($scr in $screens) {
    $row = ''
    for ($r = 1; $r -le 12; $r++) {
        $c = $cells["$scr,$r"]
        $missBad = $c.Missed -ge $MinBad -and $c.Missed -gt $MaxBadShare * $c.Want
        $extraBad = $c.Extra -ge $MinBad -and $c.Extra -gt $MaxBadShare * $c.Not
        $mark = if ($missBad) { 'M' } elseif ($extraBad) { 'X' } elseif ($c.Missed -gt 0) { 'm' } elseif ($c.Extra -gt 0) { 'x' }
                elseif ($c.Want -gt 0) { '#' } else { '.' }
        $row += '{0,3}' -f $mark
        if ($missBad) {
            $failures += "screen $scr does not draw racer $r ($($c.MissCoins) coins; missing in $($c.Missed) of $($c.Want) samples where it should show)"
        }
        if ($extraBad) {
            $why = if ($c.Own) { 'its own racer' } else { "$($c.ExtraCoins) coins" }
            $failures += "screen $scr draws racer $r ($why; drawn in $($c.Extra) of $($c.Not) samples where it should not)"
        }
    }
    Write-Host ('{0,6}  {1}   (racer {2})' -f $scr, $row, $owner[$scr])
}
Write-Host "  # drawn, . not drawn (both as the rule says); M missing, X extra (failing cells); m/x a stray sample only"
Write-Host ''

# ---- Each screen's own coin HUD ("coinhud" lines; builds from Dec 6, 2026 on) ----
# Rule, from the 4-player reference (every sample): screen N's count (HUD slot N) shows its racer's coins C;
# its stack (stack N) is drawn while C > 0, inside screen N's part of the frame, in its lower half and on its
# outer side next to the count; with C = 0 it isn't drawn; no other screen's stack is drawn in screen N's part.
# Stacks are drawn in one full-screen layer, so their positions are in the whole frame (normalised -1..1).
$hudRe = [regex]'coinhud: screen (\d+) racer (-?\d+) coins (\d+): stacks \[([^\]]*)\] count \[([\d ]*)\]'
$stackRe = [regex]'(\d+):(\d)/(\d+)@(in|out)(-?[\d.]+),(-?[\d.]+)(?:~([\d.]+))?'
$hud = @()
foreach ($line in [IO.File]::ReadLines($Log)) {
    if ($line.Contains('test: ending the race')) { break }
    $m = $hudRe.Match($line)
    if (-not $m.Success) { continue }
    $stacks = @($stackRe.Matches($m.Groups[4].Value) | ForEach-Object {
        [pscustomobject]@{ Stack = [int]$_.Groups[1].Value; In = $_.Groups[4].Value -eq 'in'
                           X = [double]$_.Groups[5].Value; Y = [double]$_.Groups[6].Value
                           Size = $(if ($_.Groups[7].Success) { [double]$_.Groups[7].Value } else { -1.0 }) } })
    $count = @{}
    $nums = @($m.Groups[5].Value.Trim() -split ' ' | Where-Object { $_ } | ForEach-Object { [int]$_ })
    for ($i = 0; $i + 1 -lt $nums.Count; $i += 2) { $count[$nums[$i]] = $nums[$i + 1] }
    $hud += [pscustomobject]@{ Screen = [int]$m.Groups[1].Value; Coins = [int]$m.Groups[3].Value; Stacks = $stacks; Count = $count }
}
if ($hud.Count -gt 0) {
    $nScreens = @($hud | ForEach-Object { $_.Screen } | Sort-Object -Unique).Count
    $cols = switch ($nScreens) { { $_ -le 4 } { 2 } 6 { 3 } default { 4 } }
    $rows = [math]::Max(1, [math]::Ceiling($nScreens / $cols))
    # Screen N's part of the frame (screens fill row by row) and where a point lands in it (0..1 from its left
    # and from its bottom); outer side = left for the left half of the columns (every column in 3x2, as the HUD).
    $cellOf = {
        param([double]$x, [double]$y)
        $c = [math]::Floor(($x + 1) / 2 * $cols); $r = [math]::Floor((1 - $y) / 2 * $rows)
        if ($c -lt 0 -or $c -ge $cols -or $r -lt 0 -or $r -ge $rows) { return 0 }
        return [int]($r * $cols + $c + 1)
    }
    $hudBad = @{}
    $sizes = @()
    $hudN = @{}
    $note = {
        param($key, [bool]$bad)
        if (-not $hudN.ContainsKey($key)) { $hudN[$key] = 0; $hudBad[$key] = 0 }
        $hudN[$key]++
        if ($bad) { $hudBad[$key]++ }
    }
    # A screen whose count never shows (a TV screen) has no own coin HUD to check.
    $hudScreens = @($hud | Where-Object { $_.Count.ContainsKey($_.Screen) } | ForEach-Object { $_.Screen } | Sort-Object -Unique)
    foreach ($h in $hud) {
        $n = $h.Screen
        if ($hudScreens -notcontains $n) { continue }
        & $note "screen $n's count does not show its racer's coins" (-not $h.Count.ContainsKey($n) -or $h.Count[$n] -ne $h.Coins)
        $own = @($h.Stacks | Where-Object { $_.Stack -eq $n -and $_.In })
        if ($h.Coins -gt 0) {
            $ok = $false
            foreach ($s in $own) {
                if ((& $cellOf $s.X $s.Y) -ne $n) { continue }
                $col = ($n - 1) % $cols; $row = [math]::Floor(($n - 1) / $cols)
                $fx = (($s.X + 1) / 2 * $cols) - $col
                $fy = (($s.Y + 1) / 2 * $rows) - ($rows - 1 - $row)
                $outerLeft = ($cols -eq 3) -or ($col -lt $cols / 2)
                $outer = if ($outerLeft) { $fx -le 0.35 } else { $fx -ge 0.65 }
                if ($outer -and $fy -le 0.5) { $ok = $true }
            }
            & $note "screen $n does not show its own stack beside its count" (-not $ok)
            $sized = @($own | Where-Object { $_.Size -ge 0 })
            if ($sized.Count -gt 0) { $sizes += $sized[0].Size }
        } else {
            & $note "screen $n shows its own stack with 0 coins" ($own.Count -gt 0)
        }
        $foreign = @($h.Stacks | Where-Object { $_.Stack -ne $n -and $_.In -and (& $cellOf $_.X $_.Y) -eq $n })
        & $note "screen $n shows another screen's stack" ($foreign.Count -gt 0)
    }
    Write-Host ("Own coin HUD: {0} samples, {1} screens ({2}x{3})" -f $hud.Count, $nScreens, $cols, $rows)
    # The own stacks' size: the 4-player reference's (-RefStackSize, the median there) times the HUD's element
    # scale in the grid, as the count is drawn: the game logs it from the grid table ("coinhud: grid CxR element
    # S", screens.part.h kGrids); builds before that line get the scales of the time (0.62 in 4x2, 0.72 in 3x2).
    # Medians: a stack grows and shrinks for a moment when its coins change.
    if ($sizes.Count -gt 0) {
        $sorted = @($sizes | Sort-Object)
        $median = $sorted[[int]($sorted.Count / 2)]
        $gridElement = 0.0
        foreach ($line in [IO.File]::ReadLines($Log)) {
            $g = [regex]::Match($line, 'coinhud: grid \d+x\d+ element ([\d.]+)')
            if ($g.Success) { $gridElement = [double]$g.Groups[1].Value; break }
        }
        $element = if ($cols -eq 2) { 1.0 } elseif ($gridElement -gt 0) { $gridElement } else { switch ($cols) { 3 { 0.72 } default { 0.62 } } }
        $want = $RefStackSize * $element
        Write-Host ("  own stack size on screen: median {0:N4} (min {1:N4}, max {2:N4}); want {3:N4}" -f $median, $sorted[0], $sorted[-1], $want)
        if ($RefStackSize -gt 0 -and [math]::Abs($median - $want) -gt $SizeTolerance * $want) {
            $failures += "screen stacks are not sized like their counts (median {0:N4}, want {1:N4})" -f $median, $want
        }
    }
    foreach ($key in ($hudN.Keys | Sort-Object)) {
        if ($hudBad[$key] -ge $MinBad -and $hudBad[$key] -gt $MaxBadShare * $hudN[$key]) {
            $failures += "$key (in $($hudBad[$key]) of $($hudN[$key]) samples)"
        }
    }
    if (@($failures | Where-Object { $_ -match '^screen (\d+(''s count| does not show its own| shows)|stacks)' }).Count -eq 0) {
        Write-Host "  own coin HUD: every screen follows the rule" -ForegroundColor Green
    }
} else {
    Write-Host "Own coin HUD: no coinhud lines (an older build): not checked" -ForegroundColor Yellow
}
Write-Host ''
if ($failures.Count -eq 0) {
    Write-Host "PASS: every screen x racer cell follows the rule ($($samples.Count) samples)" -ForegroundColor Green
    exit 0
}
Write-Host "FAIL: $($failures.Count) cells" -ForegroundColor Red
$failures | ForEach-Object { Write-Host "  $_" }
exit 1
