# Differential test: does 8-view change the race itself, or only what is drawn and heard?
#
#   .\Launcher\Test-SimDiff.ps1 -ExeDir "$env:LOCALAPPDATA\Programs\WiiCompiled\SomeTestFolder"
#   ... -GameArgs '--headless','--race-players=4','--race-cpu','--race=0x05'      # another course
#   ... -BootSection 2B -GameArgs '--headless','--race-players=4','--race-cpu','--race-battle=balloon'
#   ... -ExtraEnv @{ MKW_TEST_MENU_PLAYERS = '5' }                                 # 6 screens with a TV
#
# Races the same seeded, all-CPU race three times headless and records every racer's race completion, place,
# the input its kart read and its position on every input tick (MKW_RACE_STATE_TRACE, race_determinism.cpp):
#   on   8-view on (4 player screens + 4 spectated CPUs on screens 5-8)
#   on2  the same again: the control. If on and on2 differ, the race is not deterministic and the
#        comparison below says nothing (MKW_RACE_DETERMINISTIC should prevent that).
#   off  8-view off (the game's own 4-player split screen)
# 8-view only adds screens, cameras, HUD and sound, so on and off must race identically: the first tick
# where they differ is an 8-view hook leaking into the simulation (docs/8-player/44-technical-audit.md
# section 3, item 11a). Exit code 0 when on = on2 = off, 1 otherwise.
# Waits while any WiiCompiled, ninja or cmake process runs (one game at a time). About 1 minute per run.
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$ExeDir,
    # seconds after GO before MKW_TEST_END_RACE ends the race
    [int]$EndRaceAfter = 40,
    [int]$RunTimeout = 240,
    # where the traces go (default: a new folder under %TEMP%)
    [string]$OutDir = '',
    # the race: boot section (MKW_BOOT_SECTION), the game's arguments, and any further environment for
    # both runs (8-view's own switch is set by the script)
    [string]$BootSection = '23',
    [string[]]$GameArgs = @('--headless', '--race-players=4', '--race-cpu'),
    [hashtable]$ExtraEnv = @{},
    # names an environment variable that each run gets set to "<OutDir>\<run>.probe" (for a probe build
    # that writes its own per-run file, e.g. MKW_SIMDIFF_PROBE)
    [string]$ProbeEnv = ''
)
$ErrorActionPreference = 'Stop'
$exe = (Resolve-Path -LiteralPath (Join-Path $ExeDir 'WiiCompiled.exe')).Path
if ($exe -match '\\native-build\\') { throw 'Copy the build to a test folder; never run from native-build.' }
if (-not $OutDir) { $OutDir = Join-Path $env:TEMP ("simdiff-" + (Get-Date -Format 'yyyyMMdd-HHmmss')) }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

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

function Invoke-Race([string]$Name, [string]$EightView) {
    $trace = Join-Path $OutDir "$Name.trace"
    Remove-Item -LiteralPath $trace -ErrorAction SilentlyContinue
    $vars = @{
        MKW_EIGHT_VIEW = $EightView; MKW_BOOT_SECTION = $BootSection; MKW_TEST_END_RACE = "$EndRaceAfter"
        MKW_RACE_DETERMINISTIC = '1'; MKW_RACE_STATE_TRACE = $trace
    }
    foreach ($k in $ExtraEnv.Keys) { $vars[$k] = [string]$ExtraEnv[$k] }
    if ($ProbeEnv) { $vars[$ProbeEnv] = Join-Path $OutDir "$Name.probe" }
    Wait-Quiet
    $saved = @{}
    foreach ($k in $vars.Keys) {
        $saved[$k] = [Environment]::GetEnvironmentVariable($k, 'Process')
        [Environment]::SetEnvironmentVariable($k, $vars[$k], 'Process')
    }
    try {
        $proc = Start-Process -FilePath $exe -ArgumentList $GameArgs -PassThru `
            -WorkingDirectory $ExeDir -WindowStyle Hidden
    } finally {
        foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k], 'Process') }
    }
    $deadline = (Get-Date).AddSeconds($RunTimeout)
    $finishedAt = $null
    while ((Get-Date) -lt $deadline -and -not $proc.HasExited) {
        Start-Sleep -Seconds 2
        if (-not $finishedAt -and (Test-Path -LiteralPath $trace)) {
            # stage 4 (finished): MKW_TEST_END_RACE has ended the race
            $last = Get-Content -LiteralPath $trace -Tail 1
            if ($last -match '^\S+ \S+ 4 ') { $finishedAt = Get-Date }
        }
        if ($finishedAt -and ((Get-Date) - $finishedAt).TotalSeconds -ge 3) { break }
    }
    if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force; $proc.WaitForExit(15000) | Out-Null }
    $lines = if (Test-Path -LiteralPath $trace) { @(Get-Content -LiteralPath $trace) } else { @() }
    # The game is stopped from outside, so its last line may be cut off mid-write: not compared.
    if ($lines.Count -gt 0) { $lines = @($lines | Select-Object -First ($lines.Count - 1)) }
    Write-Host ("  {0}: {1} ticks{2}" -f $Name, $lines.Count, $(if ($finishedAt) { '' } else { ' (race did not finish in time)' }))
    return , $lines
}

# "x y z" from a trace's 24 hex digits of f32 bits.
function Format-Position([string]$Hex) {
    if ($Hex.Length -ne 24) { return $Hex }
    $v = for ($k = 0; $k -lt 3; ++$k) {
        $bits = [Convert]::ToUInt32($Hex.Substring($k * 8, 8), 16)
        '{0:0.###}' -f [BitConverter]::ToSingle([BitConverter]::GetBytes($bits), 0)
    }
    return '(' + ($v -join ' ') + ')'
}

# The first tick where two traces differ, as a sentence; '' when they match over the ticks both have.
function Compare-Traces([string[]]$A, [string[]]$B, [string]$NameA, [string]$NameB) {
    $n = [Math]::Min($A.Count, $B.Count)
    if ($n -eq 0) { return "no ticks to compare ($NameA $($A.Count), $NameB $($B.Count))" }
    for ($i = 0; $i -lt $n; ++$i) {
        if ($A[$i] -ceq $B[$i]) { continue }
        $fa = (($A[$i] -split ' \|')[0]).Trim() -split ' '
        $fb = (($B[$i] -split ' \|')[0]).Trim() -split ' '
        $head = "race $($fa[0]) tick $($fa[1]) stage $($fa[2])"
        if ($fa.Count -ne $fb.Count) { return "$head`: $($fa.Count - 3) racers in $NameA, $($fb.Count - 3) in $NameB" }
        for ($r = 3; $r -lt $fa.Count; ++$r) {
            if ($fa[$r] -ceq $fb[$r]) { continue }
            $pa = $fa[$r] -split '/'
            $pb = $fb[$r] -split '/'
            $what = @()
            if ($pa[0] -ne $pb[0]) { $what += "completion $($pa[0]) vs $($pb[0])" }
            if ($pa[1] -ne $pb[1]) { $what += "place $($pa[1]) vs $($pb[1])" }
            # The input's last word is the holder's flags (bit 31 differs for players 5-8's holders at the
            # race's first and last tick: who holds the kart, not what it does), so only the 16 bytes before
            # it count as a different input.
            $ia = if ($pa.Count -gt 2 -and $pa[2].Length -ge 8) { $pa[2].Substring(0, $pa[2].Length - 8) } else { $pa[2] }
            $ib = if ($pb.Count -gt 2 -and $pb[2].Length -ge 8) { $pb[2].Substring(0, $pb[2].Length - 8) } else { $pb[2] }
            if ($ia -ne $ib) { $what += "input $($pa[2]) vs $($pb[2])" }
            # The kart's position (x y z, f32 bits; traces from Dec 7, 2026 on). In battle the completion is
            # always 0, so this is what shows two runs parting there.
            if ($pa.Count -gt 3 -and $pb.Count -gt 3 -and $pa[3] -ne $pb[3]) {
                $what += "position $(Format-Position $pa[3]) vs $(Format-Position $pb[3])"
            }
            if ($what.Count -eq 0) { continue }
            return "$head, racer $($r - 2): " + ($what -join '; ')
        }
    }
    # Runs end at different ticks (the game is stopped from outside a few seconds after the race ends), so
    # only the ticks both have are compared.
    return ''
}

# The first tick where the random generators drew differently (the part after " |": who drew, and their
# state after it), as a sentence naming the generators; '' when they match over the ticks both have.
function Compare-Random([string[]]$A, [string[]]$B, [string]$NameA, [string]$NameB) {
    $n = [Math]::Min($A.Count, $B.Count)
    for ($i = 0; $i -lt $n; ++$i) {
        $ra = if ($A[$i] -match ' \|(.*)$') { $Matches[1].Trim() } else { '' }
        $rb = if ($B[$i] -match ' \|(.*)$') { $Matches[1].Trim() } else { '' }
        if ($ra -ceq $rb) { continue }
        $f = $A[$i] -split ' '
        $sa = @($ra -split ' ' | Where-Object { $_ })
        $sb = @($rb -split ' ' | Where-Object { $_ })
        $onlyA = @($sa | Where-Object { $sb -notcontains $_ })
        $onlyB = @($sb | Where-Object { $sa -notcontains $_ })
        return "race $($f[0]) tick $($f[1]) stage $($f[2]): only in ${NameA}: $($onlyA -join ' '); only in ${NameB}: $($onlyB -join ' ')"
    }
    return ''
}

Write-Host "Simulation diff: $exe -> $OutDir"
$on = Invoke-Race 'on' '1'
$on2 = Invoke-Race 'on2' '1'
$off = Invoke-Race 'off' '0'

# Only the racing itself is compared: the ticks before any run leaves stage 2. MKW_TEST_END_RACE ends the
# race a number of seconds of real time after GO, and a headless run without 8-view runs faster than real
# time, so the runs are ended at different ticks of the race (Dec 7, 2026: on at tick 2811, off at 6111).
# From there one run shows the finish and the other is still racing, which is the test's doing, not 8-view's.
function Get-RacingTicks([string[]]$Lines) {
    for ($i = 0; $i -lt $Lines.Count; ++$i) {
        if ($Lines[$i] -match '^\S+ \S+ (\d+) ' -and [int]$Matches[1] -ge 3) { return $i }
    }
    return $Lines.Count
}
$racing = (@($on, $on2, $off) | ForEach-Object { Get-RacingTicks $_ } | Measure-Object -Minimum).Minimum
if ($racing -lt 600) { Write-Host "  only $racing ticks before a run left the race: too few to mean much" -ForegroundColor Yellow }
$on = @($on | Select-Object -First $racing)
$on2 = @($on2 | Select-Object -First $racing)
$off = @($off | Select-Object -First $racing)
Write-Host "  comparing the first $racing ticks (up to the first run's race end)"

$control = Compare-Traces $on $on2 'on' 'on2'
$diff = Compare-Traces $on $off 'on' 'off'
$ok = $true
if ($control) {
    Write-Host "CONTROL DIFFERS (on vs on2): $control" -ForegroundColor Yellow
    Write-Host '  The race is not deterministic run to run, so on vs off below proves nothing.'
    $ok = $false
} else {
    Write-Host "control: on = on2 over $([Math]::Min($on.Count, $on2.Count)) ticks"
}
$rng = Compare-Random $on $off 'on' 'off'
if ($rng) { Write-Host "random draws first differ (on vs off): $rng" }
if ($diff) {
    Write-Host "8-VIEW CHANGES THE RACE (on vs off): $diff" -ForegroundColor Red
    # Which came first tells the cause apart: draws that differ before the racers do mean an extra or
    # missing random draw (look at the generators named above); racers that differ with the draws still
    # equal mean a decision taken on different data (a logic difference: a parity bug).
    $rngTick = if ($rng -match 'tick (\d+)') { [int]$Matches[1] } else { [int]::MaxValue }
    $raceTick = if ($diff -match 'tick (\d+)') { [int]$Matches[1] } else { [int]::MaxValue }
    if (-not (@($on + $off) | Where-Object { $_ -match ' \| \S' } | Select-Object -First 1)) {
        Write-Host '  (These traces have no random draws: a build from before the generator trace. Rebuild to tell the cause.)'
    } elseif ($rngTick -le $raceTick) {
        Write-Host '  The random draws differed at or before that tick: an extra or missing draw, see the generators above.'
    } else {
        Write-Host '  The racers differed with the random draws still equal: a decision on different data.'
    }
    $ok = $false
} else {
    Write-Host "PASS: on = off over $([Math]::Min($on.Count, $off.Count)) ticks"
}
exit $(if ($ok) { 0 } else { 1 })
