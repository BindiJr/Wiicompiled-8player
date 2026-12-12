<#
.SYNOPSIS
  Headless checks of the "Simple" controls (docs/8-player/42 section 0, 43): player 1 races on Modern (Simple)
  and the game's own kart state must show the result.
.EXAMPLE
  powershell -File Launcher\Test-SimpleControls.ps1 -ExeDir "$env:LOCALAPPDATA\Programs\WiiCompiled\SimpleTest"
.NOTES
  The real-pad route: port 1 is read through PAD__Read_HLE as a pad would be (no MKW_TEST_PADS): A from
  MKW_EXP_PAD_HOLD_A, RT as trigger travel with aurora's click bit at the end (MKW_TEST_TRIGGER), the stick from
  MKW_TEST_STICK, all before the trigger click. MKW_TEST_SIMPLE=1 picks Modern for player 1 the way the drift
  page does (the holder says Automatic), and MKW_TEST_SIMPLE_RESETUP=1 sets every racer up twice, as a 1-player
  race from the menus does when its scene restarts (the playtest bug of Dec 6, 2026: the second setup lost
  Simple). MKW_SIMPLE_LOG=1 logs each Simple action.
  Cases (round 7: tricks come from a flick of the left stick; RT tricks only with MKW_SIMPLE_RT_TRICK=1, which the
  RT trick cases below set). Driving straight from the start without hops, a kart reaches the Grumble Volcano
  jump's trick surface at read ~784 and takes off at ~789 (a bike ~780 and ~786).
  - TRICKUP / TRICKLEFT / TRICKRIGHT / TRICKDOWN: a flick of the stick gives a trick in its direction: on the
    ramp, in the air, and out and back on the road just before it.
  - HELDSTEER: a slow push to a full steer, held over the jump: the kart takes off the trick surface, no trick.
  - AIRSTEER: after a flicked trick, steering in the air reaches the game during the trick.
  - BIKEUP: a bike's flick up on the jump tricks up (held for the takeoff) and doesn't wheelie (round 8).
  - WINDUP: a short pull down, back to the centre, then a longer flick up: the up flick wins (round 8).
  - WINDUPFAST: a one-step pull down swung straight on to up: the peak window picks up, no down at all.
  - TRICKSIDE / TRICKDIAG (round 9): the user's own stick paths from the Dec 7 playtest log (a left flick held
    through the takeoff; a down flick drifting to the right at its end), played on the jump: the trick comes, and
    the flick's X never reaches the game as a steer during the trick (held at the steer from before the flick).
  - REBOUND / REBOUNDROAD: the stick bouncing past the centre after an up flick (in the air, on the ground) is
    ignored, the trick is up (round 8).
  - RTONLY: without the switch, RT presses through the jump only hop: no trick.
  - PLAIN: the same, with the presses 6 reads later, and the takeoff must be a plain trickable surface (Trickable,
    no boost ramp type, no jump pad).
  - TRICK: RT pressed every 12 reads through the Grumble Volcano jump (straight from the start) gives a trick
    (InATrick): from a press on the ramp or in the air, or from a hop's trick press just before it.
  - BOOSTRAMP: RT around a boost ramp (Bowser's Castle, straight from the start) gives a trick, logged as off a
    boost ramp: the game sets RampBoost there, not Trickable.
  - HOPTRICK: one RT press on the road just before the Grumble Volcano jump goes out as a hop with the trick
    press, and the game's buffer tricks off the ramp (round 6: the side-ramp / "press at the lip" fix).
  - HOLD: a bike's stick held up wheelies, and when the game's 3 s limit ends it, wheelies again at once.
  - FLICK: a bike's stick flicked up wheelies at once; flicked down ends it.
  - NOAUTO: a bike driving straight with the stick centred never wheelies by itself (variant B).
  - NOMT: nor out of a mini-turbo.
  - DRIFT: RT on flat ground with the stick held hops into a drift (DriftManual), not a trick.
  - CLASSIC: the same RT presses without the pick: no Simple at all.
  Pad reads run at ~60 a second; the race starts (GO) around read 600-700 in a --race boot.
#>
param(
    [Parameter(Mandatory = $true)][string]$ExeDir,
    [string[]]$Only = @(),
    [int]$CaseTimeout = 120
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$exe = (Resolve-Path -LiteralPath (Join-Path $ExeDir 'WiiCompiled.exe')).Path
if ($exe -match '\\native-build\\') { throw 'Copy the build to a test folder; never run from native-build.' }

# RT presses (analog travel to the end, 6 reads) every $gap reads from $from to $to.
function RtPresses([int]$from, [int]$to, [int]$gap) {
    $out = @()
    for ($t = $from; $t -le $to; $t += $gap) { $out += "$t-$($t + 5):1:255" }
    $out -join ';'
}
$pad = @{ MKW_EXP_PAD_HOLD_A = '1'; MKW_SIMPLE_LOG = '1'; MKW_TEST_SIMPLE_RESETUP = '1' }
$modern = $pad + @{ MKW_TEST_SIMPLE = '1' }
$rt = $modern + @{ MKW_SIMPLE_RT_TRICK = '1' }
$setup = @('test: menu player 1 picked Modern (Simple)', 'races with Simple controls; game drift manual')
$cases = @(
    @{ Name = 'TRICK'; Course = '0x03'; Seconds = 50
       Env = $rt + @{ MKW_TEST_TRIGGER = (RtPresses 700 3000 12) }
       Expect = $setup + @('trick seen') }
    # The same jump is a plain trickable surface (the playtest's "blue little surface"): Trickable (+8 0x40000000)
    # set, no boost ramp type, no jump pad. The trick has to come off it.
    @{ Name = 'PLAIN'; Course = '0x03'; Seconds = 50
       Env = $rt + @{ MKW_TEST_TRIGGER = (RtPresses 706 3000 12) }
       Expect = $setup + @('Trickable 1, ramp type -1', 'trick seen (air', 'plain trickable surface, RT)') }
    # The round-5 probe's press at read 784 lands on the road 3 steps before the ramp surface: it goes out as a hop
    # (with the trick press), and the game's own buffer tricks at takeoff. No later press, so no trick-path press.
    @{ Name = 'HOPTRICK'; Course = '0x03'; Seconds = 40
       Env = $rt + @{ MKW_TEST_TRIGGER = (RtPresses 700 784 12) }
       Expect = $setup + @('trick press up with it', 'hop press)')
       Refuse = @('trick (up|down|left|right) sent') }
    # A boost ramp (dash ramp: RampBoost, ramp type >= 0, no Trickable): Bowser's Castle, straight from the start.
    @{ Name = 'BOOSTRAMP'; Course = '0x0C'; Seconds = 50
       Env = $rt + @{ MKW_TEST_TRIGGER = (RtPresses 700 3000 12) }
       Expect = $setup + @(', boost ramp') }
    # Tricks from the stick: a flick (4 reads out, then back to the centre) in each direction: up on the ramp (a kart
    # is on it from read ~784 and takes off at ~789), left and down in the air's trick window, right on the road
    # just before the ramp (out and back: the game's buffer keeps it to the takeoff).
    @{ Name = 'TRICKUP'; Course = '0x03'; Seconds = 35
       Env = $modern + @{ MKW_TEST_STICK = '785-788:1:0,127' }
       Expect = $setup + @('stick flick up: trick up held for the takeoff (on the ramp', 'trick up sent at takeoff',
                           'trick seen (', 'stick flick)', 'stick path, flick up (x,y per step; it crossed at #5): 0,0')
       }
    @{ Name = 'TRICKLEFT'; Course = '0x03'; Seconds = 35
       Env = $modern + @{ MKW_TEST_STICK = '793-796:1:-127,0' }
       Expect = $setup + @('stick flick left: trick press left sent (in the air', 'trick seen (', 'stick flick)') }
    @{ Name = 'TRICKRIGHT'; Course = '0x03'; Seconds = 35
       Env = $modern + @{ MKW_TEST_STICK = '776-779:1:127,0' }
       Expect = $setup + @('stick flick right: kept for a trick surface (out and back)',
                           'trick right held for the takeoff (out and back', 'trick right sent at takeoff',
                           'trick seen (', 'stick flick)') }
    @{ Name = 'TRICKDOWN'; Course = '0x03'; Seconds = 35
       Env = $modern + @{ MKW_TEST_STICK = '794-797:1:0,-127' }
       Expect = $setup + @('stick flick down: trick press down sent (in the air', 'trick seen (', 'stick flick)') }
    # A held steer: pushed slowly (30 % to 70 % over more than 4 reads) and held over the jump. No trick.
    @{ Name = 'HELDSTEER'; Course = '0x03'; Seconds = 35
       Env = $modern + @{ MKW_TEST_STICK = '770-772:1:40,0;773-775:1:60,0;776-778:1:80,0;779-800:1:100,0' }
       Expect = $setup + @('took off a trick surface')
       Refuse = @('stick flick', 'trick seen') }
    # After a flicked trick, the stick steers in the air: it reaches the game during the trick.
    @{ Name = 'AIRSTEER'; Course = '0x03'; Seconds = 35
       Env = $modern + @{ MKW_TEST_STICK = '793-796:1:0,127;800-802:1:-40,0;803-805:1:-70,0;806-830:1:-100,0' }
       Expect = $setup + @('stick flick)', 'steering in the trick') }
    # A bike's flick up on the jump is an up trick, held for the takeoff (D-pad up on the ground would be a
    # wheelie), never the wheelie (round 8: round 7 sent it as down, the playtest's "down tricks").
    @{ Name = 'BIKEUP'; Course = '0x03'; Seconds = 35; Bikes = $true
       Env = $modern + @{ MKW_TEST_STICK = '781-784:1:0,127' }
       Expect = $setup + @('stick flick up: trick up held for the takeoff (on the ramp', 'trick up sent at takeoff',
                           'trick seen (')
       Refuse = @('wheelie (sent|on)', 'flick down', 'trick down') }
    # Round 8: a wind-up, 2 reads pulled down on the road, then the flick up held 5 reads over the ramp's start.
    @{ Name = 'WINDUP'; Course = '0x03'; Seconds = 35
       Env = $modern + @{ MKW_TEST_STICK = '780-781:1:0,-110;782-782:1:0,0;783-787:1:0,127' }
       Expect = $setup + @('stick flick up over down (a wind-up)', 'trick up sent at takeoff', 'trick seen (')
       Refuse = @('trick down sent') }
    # Round 9: a side trick doesn't steer. The user's left flick (playtest log, Dec 7: "0,0 0,0 0,0 -18,-6 -104,-4
    # -127,3 -127,6 ... -127,24 -44,5") with its crossing on the ramp.
    @{ Name = 'TRICKSIDE'; Course = '0x03'; Seconds = 35
       Env = $modern + @{ MKW_TEST_STICK = '782-783:1:0,0;784-784:1:-18,-6;785-785:1:-104,-4;786-786:1:-127,3;787-793:1:-127,6;794-794:1:-127,24;795-795:1:-44,5;796-796:1:0,0' }
       Expect = $setup + @('trick flick: steer held at x 0 (stick x -104, on the ramp', 'trick left sent at takeoff',
                           'trick seen (')
       Refuse = @('steering in the trick') }
    # ... and the user's down flick whose X drifts to 66 at its end (the log's "steering in the trick (air 5,
    # stick x 66 to the game)").
    @{ Name = 'TRICKDIAG'; Course = '0x03'; Seconds = 35
       Env = $modern + @{ MKW_TEST_STICK = '781-781:1:0,0;782-782:1:3,-3;783-783:1:7,-12;784-784:1:19,-42;785-785:1:61,-127;786-786:1:48,-127;787-791:1:16,-127;792-793:1:23,-127;794-795:1:66,-91;796-796:1:0,0' }
       Expect = $setup + @('trick flick: steer held at x 0 (stick x 66, in the air', 'trick down sent at takeoff',
                           'trick seen (')
       Refuse = @('steering in the trick') }
    @{ Name = 'WINDUPFAST'; Course = '0x03'; Seconds = 35
       Env = $modern + @{ MKW_TEST_STICK = '781-781:1:0,-110;782-786:1:0,127' }
       Expect = $setup + @('stick flick up: trick up held for the takeoff', 'trick up sent at takeoff', 'trick seen (')
       Refuse = @('flick down', 'trick down') }
    # Round 8: the stick bouncing back past the centre after a flick up on the ramp: in the air (read ~790) ...
    @{ Name = 'REBOUND'; Course = '0x03'; Seconds = 35
       Env = $modern + @{ MKW_TEST_STICK = '785-788:1:0,127;789-789:1:0,0;790-791:1:0,-100' }
       Expect = $setup + @('stick flick down ignored (a rebound after up, air', 'trick up sent at takeoff',
                           'trick seen (')
       Refuse = @('trick press down', 'trick down') }
    # ... and on the ground (an up flick on the road, the rebound on the ramp).
    @{ Name = 'REBOUNDROAD'; Course = '0x03'; Seconds = 35
       Env = $modern + @{ MKW_TEST_STICK = '779-782:1:0,127;783-783:1:0,0;784-785:1:0,-100' }
       Expect = $setup + @('stick flick down ignored (a rebound after up)', 'trick up sent at takeoff',
                           'trick seen (')
       Refuse = @('trick press down', 'trick down') }
    # Without MKW_SIMPLE_RT_TRICK, RT through the jump only hops.
    @{ Name = 'RTONLY'; Course = '0x03'; Seconds = 40
       Env = $modern + @{ MKW_TEST_TRIGGER = (RtPresses 700 1500 12) }
       Expect = $setup + @('hop sent (stick centred, air 0)')
       Refuse = @('trick seen', 'trick press', 'trick (up|down|left|right) sent') }
    # The stick held up: a wheelie, and again as soon as the game's 3 s limit ends it (Luigi Circuit's straight).
    @{ Name = 'HOLD'; Course = '0x08'; Seconds = 40; Bikes = $true
       Env = $modern + @{ MKW_TEST_STICK = '760-1300:1:0,127' }
       Expect = $setup + @('wheelie sent (stick', 'wheelie on (stick', 'held up: again', 'wheelie on (stick held up') }
    # A flick of the stick up wheelies at once; a flick down ends it. The stick rests a little to the side.
    @{ Name = 'FLICK'; Course = '0x08'; Seconds = 40; Bikes = $true
       Env = $modern + @{ MKW_TEST_STICK = '600-759:1:27,0;760-765:1:0,127;766-784:1:27,0;785-790:1:0,-127' }
       Expect = $setup + @('wheelie sent (stick flicked up', 'wheelie on (stick flicked up', 'wheelie ended (stick flicked down)') }
    # Variant B starts no wheelie by itself: not on a straight line near top speed ...
    @{ Name = 'NOAUTO'; Course = '0x08'; Seconds = 40; Bikes = $true
       Env = $modern
       Expect = $setup
       Refuse = @('wheelie (sent|on)') }
    # ... nor out of a mini-turbo (a short drift left: R and the stick, 70 reads, then straight).
    @{ Name = 'NOMT'; Course = '0x08'; Seconds = 35; Bikes = $true
       Env = $modern + @{ MKW_TEST_TRIGGER = '760-830:1:255'; MKW_TEST_STICK = '700-759:1:30,0;760-830:1:-127,0' }
       Expect = $setup + @('drifting')
       Refuse = @('wheelie (sent|on)') }
    @{ Name = 'DRIFT'; Course = '0x08'; Seconds = 40
       Env = $modern + @{ MKW_TEST_TRIGGER = '900-1000:1:255'; MKW_TEST_STICK = '880-1000:1:-127,0' }
       Expect = $setup + @('hop sent (stick to the side: drift', 'drifting')
       Refuse = @('trick (up|down|left|right) sent', 'trick seen') }
    @{ Name = 'CLASSIC'; Course = '0x03'; Seconds = 30
       Env = $pad + @{ MKW_TEST_TRIGGER = (RtPresses 700 1500 12) }
       Expect = @()
       Refuse = @('with Simple controls', 'trick (up|down|left|right) sent') }
)
if ($Only.Count -gt 0) {
    $want = @($Only | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim().ToUpperInvariant() })
    $cases = @($cases | Where-Object { $want -contains $_.Name.ToUpperInvariant() })
    if ($cases.Count -eq 0) { throw "No case named $($Only -join ', ')" }
}

$logRoots = @((Join-Path $ExeDir 'UserData\Logs'), (Join-Path $env:LOCALAPPDATA 'WiiCompiled12P\Logs'), (Join-Path $env:LOCALAPPDATA 'WiiCompiled8P\Logs'))
function Find-RunFolder([int]$ProcessId) {
    foreach ($root in $logRoots) {
        if (-not (Test-Path -LiteralPath $root)) { continue }
        $hit = Get-ChildItem -LiteralPath $root -Directory -Filter "*_pid$ProcessId" -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($hit) { return $hit.FullName }
    }
    return $null
}

$failed = 0
foreach ($case in $cases) {
    while (@(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.ProcessName -eq 'WiiCompiled' }).Count -gt 0) {
        Start-Sleep -Seconds 5
    }
    $vars = $case.Env.Clone()
    if ($case.ContainsKey('Bikes') -and $case.Bikes) { $vars.MKW_EXP_BOOT_BIKES = '1' }
    $saved = @{}
    foreach ($k in $vars.Keys) {
        $saved[$k] = [Environment]::GetEnvironmentVariable($k, 'Process')
        [Environment]::SetEnvironmentVariable($k, [string]$vars[$k], 'Process')
    }
    try {
        $proc = Start-Process -FilePath $exe -PassThru -WorkingDirectory $ExeDir -WindowStyle Hidden `
            -ArgumentList @('--headless', "--race=$($case.Course)", '--race-players=1', '--race-human')
    }
    finally { foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k], 'Process') } }
    $t0 = Get-Date
    while (((Get-Date) - $t0).TotalSeconds -lt [Math]::Min($case.Seconds, $CaseTimeout) -and -not $proc.HasExited) {
        Start-Sleep -Seconds 2
    }
    if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force; $proc.WaitForExit(15000) | Out-Null }
    Start-Sleep -Seconds 2
    $runDir = Find-RunFolder $proc.Id
    $log = if ($runDir) { Join-Path $runDir 'console.log' } else { $null }
    $text = if ($log -and (Test-Path -LiteralPath $log)) { Get-Content -LiteralPath $log -Raw } else { '' }
    $why = @()
    if (-not $text) { $why += 'no console.log' }
    foreach ($e in $case.Expect) { if ($text -and -not $text.Contains($e)) { $why += "no line '$e'" } }
    if ($case.ContainsKey('Refuse')) { foreach ($r in $case.Refuse) { if ($text -match $r) { $why += "line '$r' (should not be there)" } } }
    if ($text -match 'unmapped guest touch(?!es)|Runtime error') { $why += 'crash / runtime error' }
    if ($why.Count -eq 0) { Write-Host "PASS $($case.Name)" -ForegroundColor Green }
    else { $failed++; Write-Host "FAIL $($case.Name): $($why -join '; ')`n     log: $log" -ForegroundColor Red }
    if ($text) {
        ($text -split "`n" | Where-Object { $_ -match '\[simple\]' } | Select-Object -First 8) | ForEach-Object { "     $_" }
    }
}
exit $(if ($failed -eq 0) { 0 } else { 1 })
