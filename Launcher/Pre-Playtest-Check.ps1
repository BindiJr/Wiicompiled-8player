# Pre-playtest check: headless 8-player cases on one build, PASS/FAIL per case.
#
#   .\Launcher\Pre-Playtest-Check.ps1 -ExeDir "$env:LOCALAPPDATA\Programs\WiiCompiled\MergePlay"
#   .\Launcher\Pre-Playtest-Check.ps1 -ExeDir ... -Only M8,B8     # some cases only
#   .\Launcher\Pre-Playtest-Check.ps1 -ExeDir ... -Quick          # M8, B8, C8: about 3 minutes, for
#                                                               # day-to-day work; the full set before a playtest
#   .\Launcher\Pre-Playtest-Check.ps1 -ExeDir ... -Parallel 2     # two cases at once: about half the time
#   .\Launcher\Pre-Playtest-Check.ps1 -ExeDir ... -Switch MKW_X=1 # a playtest switch for every case
#
# Each case runs in its own fresh copy of -ExeDir under %LOCALAPPDATA%\Programs\WiiCompiled\TestRuns (Test-Slot.ps1
# New-TestCopy): the build's files, clean settings (only the disc folder from -ExeDir's Config.toml; -KeepSettings
# for the whole file), its NAND, and a warm shader cache from -ShaderCacheFrom (default MergePlay, only read). The
# game gets a clean environment: every MKW_* / AURORA_* variable of the shell is dropped, then the case's own and
# -Switch's are set. After the case the copy keeps only UserData\Logs (4 days).
# MKW_CHECK_SWITCHES in the shell (NAME=VALUE,...) is the one variable read here: its switches go to every case like
# -Switch's (which win). Runners that can only set the environment (the second PC's run-check.ps1, through
# Remote-Check's job) hand switches over that way.
# Each case boots the game headless with test switches, waits for "test: ending the race" (or a timeout),
# stops the game and reads that run's console.log:
#   - "race screens 4 -> N" with the case's N
#   - "test: ending the race"
#   - none of "unmapped guest touch", "Runtime error", any "ERROR" line (the guest heap check's included) or
#     an audio guard overrun, and no crash* file in the run's log folder
# Each case takes a pass/fail test slot (Test-Slot.ps1): at most 2 pass/fail games machine-wide, none while a timing
# run holds or waits for the PC or a WiiCompiled.exe runs that was not started through the slots (someone playing).
# Problem reports that a crash put on the desktop are removed when their report.txt names the case copy's exe
# (only those); the run's log folder keeps the crash files.
# Cases come from docs/8-player/38-race-screen-table.md section 4. Never forces a boot section that does not
# match the racer count (team VS 0x27 with 1 racer crashes for test reasons only).
# Exit code: 0 when every case passes, 1 otherwise. About 1 minute per case (half that with -Parallel 2).
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$ExeDir,
    [string[]]$Only = @(),
    # M8, B8 and C8 only (8-screen VS, balloon battle, Coin Runners)
    [switch]$Quick,
    # seconds after GO before MKW_TEST_END_RACE ends the race
    [int]$EndRaceAfter = 30,
    # per-case limit, boot to end of race
    [int]$CaseTimeout = 180,
    # cases at once (1 or 2; each takes a pass/fail test slot)
    [ValidateRange(1, 2)][int]$Parallel = 1,
    # playtest switches for every case, NAME=VALUE (override the case's own)
    [string[]]$Switch = @(),
    # the race course for every race case (internal id, e.g. 0x04 Toad's Factory; replaces the case's own --race=)
    [string]$Course = '',
    # copy the whole Config.toml of -ExeDir (the user's resolution, MSAA, lighting) instead of clean settings
    [switch]$KeepSettings,
    # a warm folder whose UserData\Cache\dawn_cache.db seeds each copy; '' for a cold cache
    [string]$ShaderCacheFrom = (Join-Path $env:LOCALAPPDATA 'Programs\WiiCompiled\MergePlay'),
    # writes each case's result (name, ok, seconds, log, why) here as JSON
    [string]$ResultFile = '',
    # MKW_TEST_FAST: the game's retraces this many times as often (pass/fail only; 1 = real time, the default).
    # Off by default: 8- and 12-screen races already run below 60 fps headless, so it saved little (M8 62 -> 45 s,
    # M12 43 -> 46 s on Mark, Dec 10, 2026) and B8 took 183 s instead of 45 s (doc 40, T6).
    [ValidateRange(1, 16)][int]$Fast = 1,
    # Copies render small and plain: a 1280x720 window, resolution x1, MSAA off, per-pixel lighting off. Off by default:
    # it saved no time on Mark (doc 40, T6), and the default settings keep MSAA and lighting covered.
    [switch]$SmallRender
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
. (Join-Path $PSScriptRoot 'Test-Slot.ps1')

$exe = Join-Path $ExeDir 'WiiCompiled.exe'
if (-not (Test-Path -LiteralPath $exe)) { throw "No WiiCompiled.exe in $ExeDir" }
$exe = (Resolve-Path -LiteralPath $exe).Path
if ($exe -match '\\native-build\\') { throw 'Copy the build to a test folder; never run from native-build.' }
$switches = ConvertTo-SwitchTable (@($env:MKW_CHECK_SWITCHES) + @($Switch))
# MKW_CHECK_COURSE=<id> as a switch is the same as -Course (it reaches the second PC through MKW_CHECK_SWITCHES)
# MKW_CHECK_WINDOW=WxH as a switch: the copies' window size (it reaches the second PC through MKW_CHECK_SWITCHES)
$checkWindow = $null
if ($switches.ContainsKey('MKW_CHECK_WINDOW')) {
    $checkWindow = $switches['MKW_CHECK_WINDOW'] -split 'x'
    $switches.Remove('MKW_CHECK_WINDOW')
}
if ($switches.ContainsKey('MKW_CHECK_COURSE')) {
    if (-not $Course) { $Course = $switches['MKW_CHECK_COURSE'] }
    $switches.Remove('MKW_CHECK_COURSE')
}

# MKW_GUEST_HEAP_CHECK: the race heap is walked every 300 race steps and at race exit (heap_check.part.h); a
# write past a grown manager's block shows as a "heap-check: ERROR" line (docs/8-player/44-technical-audit.md A1).
# MKW_TEST_SKIP_INTRO (boot_race.cpp): the course's opening pan (~3 s) and, in races from the menus, the course
# flyover (~16 s) are skipped the way the game skips them; the countdown and the race are unchanged.
$race = @{ MKW_EIGHT_VIEW = '1'; MKW_TEST_END_RACE = "$EndRaceAfter"; MKW_GUEST_HEAP_CHECK = '300'; MKW_TEST_SKIP_INTRO = '1' }
# Most cases only check that the screens and HUD come up, the setup lines appear and the race ends cleanly: 10 s of
# race does that ($short). M8 (the long VS race, also a heap-check net) and C8M (samples the coin piles over time) keep
# -EndRaceAfter. Boot, load and countdown take about 12 s whatever the race length.
$short = $race.Clone(); $short['MKW_TEST_END_RACE'] = "$([Math]::Min($EndRaceAfter, 10))"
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

# Screens = the N in "race screens 4 -> N"; Expect / Forbid = extra log lines (regex).
$cases = @(
    @{ Name = 'M8';   Env = $race + $pads + @{ MKW_BOOT_SECTION = '23' }; Args = $raceArgs; Screens = 8 }
    # No CPU with a player's character (eight_view_cpu_picks.cpp): M8 with a clash planted at race setup (the first CPU
    # given player 5's character); the race-setup check has to pick again. Not in -Quick.
    @{ Name = 'CPUPICK'; Env = $short + $pads + @{ MKW_BOOT_SECTION = '23'; MKW_TEST_MENU_PLAYERS = '8'; MKW_TEST_CPU_CLASH = '1' }; Args = $raceArgs; Screens = 8
       Expect = @('cpu picks: test: racer 9 given player 5', 'cpu picks: CPU has a player''s character',
                  'cpu picks: race setup: no CPU has a character of players 1-8') }
    # 12 screens in a 4x3 grid (MKW_TWELVE_VIEW, docs/8-player/66 section 7): players 5-8 on CPU-driven pads as in M8,
    # screens 9-12 follow the next four CPUs. First 12-player milestone; not in -Quick.
    # 9-11 players (a 9-12 pick, MKW_TEST_MENU_PLAYERS=N): players 5-N on CPU-driven pads, 3x3 for 9, 4x3 with 2 / 1
    # TV screens for 10 / 11 (docs/8-player/66 section 10).
    @{ Name = 'M9';   Env = $short + $pads + @{ MKW_BOOT_SECTION = '23'; MKW_TEST_MENU_PLAYERS = '9' }; Args = $raceArgs; Screens = 9
       Expect = @('pads: racer 9 \(screen 9\) driven by extra pad 5') }
    @{ Name = 'M10';  Env = $short + $pads + @{ MKW_BOOT_SECTION = '23'; MKW_TEST_MENU_PLAYERS = '10' }; Args = $raceArgs; Screens = 12
       Expect = @('screens 11-12 are TV screens', 'pads: racer 10 \(screen 10\) driven by extra pad 6') }
    @{ Name = 'M11';  Env = $short + $pads + @{ MKW_BOOT_SECTION = '23'; MKW_TEST_MENU_PLAYERS = '11' }; Args = $raceArgs; Screens = 12
       Expect = @('screens 12-12 are TV screens', 'pads: racer 11 \(screen 11\) driven by extra pad 7') }
    @{ Name = 'M12';  Env = $short + $pads + @{ MKW_BOOT_SECTION = '23'; MKW_TWELVE_VIEW = '1' }; Args = $raceArgs; Screens = 12
       Expect = @('twelve-screen: cameras 9-12 built for racers', 'culling screens 5-12 from cameras 5-12',
                  'pads: racer 12 \(screen 12\) driven by extra pad 8') }
    # The in-race reconnect window for players 5-12 (Dec 11, 2026): a 12-player race whose players 5-12 are on pads, not
    # CPU-driven (MKW_EIGHT_VIEW_PADS_CPU makes the race leave their pads alone, so a drop can't show there). The dropped
    # pad (MKW_TEST_PAD_DROP=3,P; P = 5-12, default 9 here) reads as there until 3 s after GO, then gone for 8 s; the
    # others have no pad, so their racers are CPUs. Pictures with MKW_CAPTURE_FRAMES / MKW_CAPTURE_DIR.
    @{ Name = 'DROP12'; Env = (& { $e = $race.Clone(); $e['MKW_TEST_END_RACE'] = '20'; $e }) + @{ MKW_EIGHT_VIEW_PADS = '1'; MKW_BOOT_SECTION = '23'; MKW_TEST_MENU_PLAYERS = '12'; MKW_TEST_PAD_DROP = '3,9' }
       Args = $raceArgs; Screens = 12
       Expect = @('test: pad \d+ unplugged for 8 s', "pads: racer \d+'s pad disconnected", "pads: racer \d+'s pad is back") }
    # Ghost Valley 2 with 12 players: every player's Boos start on their own screen (screens 9-12's were never
    # shown: the start was handled for screens 5-8 only, Dec 11, 2026).
    @{ Name = 'GV12'; Env = $race + $pads + @{ MKW_BOOT_SECTION = '23'; MKW_TEST_MENU_PLAYERS = '12' }; Args = $raceArgs + '--race=0x19'; Screens = 12
       Expect = @('Boos: a Boo started on screen 9 ', 'Boos: a Boo started on screen 12 ') }
    @{ Name = 'M6TV'; Env = $short + $pads + @{ MKW_BOOT_SECTION = '23'; MKW_TEST_MENU_PLAYERS = '5' }; Args = $raceArgs; Screens = 6
       Expect = @('six-screen: .*TV screens') }
    @{ Name = 'M8TV'; Env = $short + $pads + @{ MKW_BOOT_SECTION = '23'; MKW_TEST_MENU_PLAYERS = '7' }; Args = $raceArgs; Screens = 8 }
    @{ Name = 'M2';   Env = $short + @{ MKW_BOOT_SECTION = '21' }; Args = @('--headless', '--race-players=2', '--race-cpu'); Screens = 4 }
    @{ Name = 'M3';   Env = $short + @{ MKW_BOOT_SECTION = '23' }; Args = @('--headless', '--race-players=3', '--race-cpu'); Screens = 8 }
    @{ Name = 'B6';   Env = $short + $pads + $battle + @{ MKW_TEST_MENU_PLAYERS = '5' }; Args = $battleArgs; Screens = 6 
       Expect = @('battle end: racer \d+ placed beside') }
    # A 9-12 player pick in battle: 12 screens since Dec 11, 2026. It runs to time-up, and racers 9-12 get an
    # end-of-battle point (racer 9 had none and the battle crashed at time-up).
    @{ Name = 'B12';  Env = $race + $pads + $battle + @{ MKW_TEST_MENU_PLAYERS = '12' }; Args = $battleArgs; Screens = 12
       Expect = @('battle end: racer 12 placed beside') }
    # The old cap, kept as a kill switch (MKW_TWELVE_BATTLE=0): 8 screens, players 9-12 sit out.
    @{ Name = 'B12CAP'; Env = $short + $pads + $battle + @{ MKW_TEST_MENU_PLAYERS = '12'; MKW_TWELVE_BATTLE = '0' }; Args = $battleArgs; Screens = 8
       Expect = @('twelve: a battle with 12 players has 8 screens') }
    @{ Name = 'B8';   Env = $short + $pads + $battle; Args = $battleArgs; Screens = 8
       Expect = @('battle end: racer \d+ placed beside') }
    # Coin Runners, 8 screens (the coin manager capped to 4 screens; build #13 ran out of heap while the race
    # loaded). Any extra per-screen coin stacks must be made once per race, not once per coin.
    @{ Name = 'C8';   Env = $short + $pads + $battle; Args = $raceArgs + '--race-battle=coin'; Screens = 8
       Expect = @('coin manager: per-screen 2D coin stacks for 4 screens', 'battle end: racer \d+ placed beside')
       Forbid = @('coin stacks: .*made(?s:.*)coin stacks: .*made') }
    # Coin Runners with 12 players at 12 screens: screens 5-12 each get a coin stack (it stopped at 8).
    @{ Name = 'C12';  Env = $race + $pads + $battle + @{ MKW_TEST_MENU_PLAYERS = '12' }; Args = $raceArgs + '--race-battle=coin'; Screens = 12
       Expect = @('coin stacks: 8 made for screens 5-12', 'battle end: racer 12 placed beside') }
    # Coin Runners at 6 screens (5 players + the TV screen) and with 9 players (12 screens, 3 of them TV screens): for
    # the battle HUD pictures (doc 73's rule at every grid; Dec 11, 2026).
    @{ Name = 'C6';   Env = $short + $pads + $battle + @{ MKW_TEST_MENU_PLAYERS = '5' }; Args = $raceArgs + '--race-battle=coin'; Screens = 6 }
    @{ Name = 'C9';   Env = $short + $pads + $battle + @{ MKW_TEST_MENU_PLAYERS = '9' }; Args = $raceArgs + '--race-battle=coin'; Screens = 9 }
    # Coin Runners, 8 screens: every screen x racer coin-pile cell against the base game's rule (a pile shows on every
    # screen but its owner's while the racer holds coins). Launcher/Test-CoinMatrix.ps1 reads the run's log. Not in -Quick.
    @{ Name = 'C8M';  Env = $race + $pads + $battle + @{ MKW_EIGHT_VIEW_COINMATRIX = '1' }; Args = $raceArgs + '--race-battle=coin'
       Screens = 8; CoinMatrix = $true }
    # Solo testing through the menus (8 players, VS, Luigi Circuit): port 1 scripted with MKW_EXP_PAD1_SCRIPT
    # (MKW_TEST_PADS would turn solo testing off); the stand-ins join and pick by themselves.
    @{ Name = 'SOLO'; Env = $short + @{ MKW_BOOT_SECTION = '54'; MKW_TEST_MENU_PLAYERS = '8'; MKW_SOLO_TESTING = '1'
                                       MKW_EXP_PAD1_SCRIPT = $soloScript }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Screens = 8; Timeout = 330
       Expect = @('menu: solo testing: player 8 joins', 'players 5-8 have picked their drift',
                  'picks: racers 5-8 get players 5-8''s picks', 'assigned scr[\s\S]{0,300}?eens 4-7 to spectated' <# another thread's line can land inside it #>,
                  'cpu picks: race setup: no CPU has a character of players 1-8') }
    # The same through the menus as a 12-player game: players 9-12 join on the connect page (solo testing's
    # stand-ins), pick with players 1-8 on the shared pages (M13; MKW_TWELVE_PICK_ROUND=1 for the old round of their
    # own), and drive racers 9-12 with those picks on pads 9-12 (docs/8-player/66 section 10).
    # SOLO12 in team VS, on the menu boot (MKW_MENU_RULES mode=teams: Team Race on the Solo / Team Race page; the team
    # page confirmed with A): all 12 pick on the shared pages, then the team page. Its timed script put the DOWN on
    # Battle on a slow boot.
    @{ Name = 'TEAM12'; Env = $short + @{ MKW_MENU_BOOT = 'race'; MKW_MENU_RULES = 'mode=teams'; MKW_TEST_MENU_PLAYERS = '12' }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Screens = 12; Timeout = 400
       Expect = @('\[menu-boot\] page 114: A \(Team Race\)', 'menu: solo testing: player 12 joins',
                  'picks: player 12: character .* \(shared pages\)', 'picks: racers 5-12 get players 5-12''s picks') }
    # The battle menus at 12 players (M16, Dec 11, 2026): Battle on the VS / Battle page (MKW_MENU_RULES mode=battle, or
    # mode=coin for Coin Runners), then the pilot presses A through the pages: character select, team select (players
    # 5-12 pick red or blue), the team confirmation. Ends when players 5-12's teams are in. Pictures with
    # MKW_CAPTURE_FRAMES / MKW_CAPTURE_DIR.
    @{ Name = 'MBBATTLE12'; Env = $short + @{ MKW_MENU_BOOT = 'race'; MKW_MENU_RULES = 'cpu=none,mode=battle'; MKW_TEST_MENU_PLAYERS = '12' }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Timeout = 400; Until = "menu: players 5-12's teams .* -> racers 1-12"
       Expect = @('\[menu-boot\] page 128: A \(Battle\)', 'menu: team boxes for players 5-12', 'menu: player 12 picks team') }
    # Player 1 picks a Mii with players 5-8 on the shared pages (Mii audit, Dec 11, 2026): the menu boot walks port 1 to
    # the first Mii button (mii=1; the Mii buttons need MKW_UNLOCK_ALL), the others pick as usual, and the race starts.
    @{ Name = 'MII8'; Env = $short + @{ MKW_MENU_BOOT = 'race'; MKW_MENU_RULES = 'cpu=none,mii=1'; MKW_TEST_MENU_PLAYERS = '8'; MKW_UNLOCK_ALL = '1' }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Screens = 8; Timeout = 400
       Expect = @('\[menu-boot\] page 107: A \(Mii button\)') }
    # Player 5 races as a Mii (doc 90 milestone 1): the character select starts them choosing Mii 0 (the first guest
    # Mii on the test NAND), their test pad's A takes it, and the race is built with that Mii on racer 5.
    @{ Name = 'MIIP5'; Env = $short + @{ MKW_MENU_BOOT = 'race'; MKW_MENU_RULES = 'cpu=none'; MKW_TEST_MENU_PLAYERS = '8'; MKW_UNLOCK_ALL = '1'; MKW_TEST_EXTRA_MII = '0' }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Screens = 8; Timeout = 400
       Expect = @('menu: player 5 picks character (2[4-9]|3[0-9]|4[01])\b', 'picks: player 5: character (2[4-9]|3[0-9]|4[01]),') }
    # The same at 12 screens with player 1 on a Mii too (two Mii heads in the tightest race heap).
    @{ Name = 'MIIP5X12'; Env = $short + @{ MKW_MENU_BOOT = 'race'; MKW_MENU_RULES = 'cpu=none,mii=1'; MKW_TEST_MENU_PLAYERS = '12'; MKW_UNLOCK_ALL = '1'; MKW_TEST_EXTRA_MII = '1' }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Screens = 12; Timeout = 400
       Expect = @('\[menu-boot\] page 107: A \(Mii button\)', 'picks: player 5: character (2[4-9]|3[0-9]|4[01]),') }
    # Player 5 a Mii in battle, in Coin Runners, and through to the results (doc 90 milestone 1, the rest of it).
    @{ Name = 'MIIP5B'; Env = $short + @{ MKW_MENU_BOOT = 'race'; MKW_MENU_RULES = 'cpu=none,mode=battle'; MKW_TEST_MENU_PLAYERS = '8'; MKW_UNLOCK_ALL = '1'; MKW_TEST_EXTRA_MII = '0' }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Screens = 8; Timeout = 400
       Expect = @('picks: player 5: character (2[4-9]|3[0-9]|4[01]),') }
    @{ Name = 'MIIP5C'; Env = $short + @{ MKW_MENU_BOOT = 'race'; MKW_MENU_RULES = 'cpu=none,mode=coin'; MKW_TEST_MENU_PLAYERS = '8'; MKW_UNLOCK_ALL = '1'; MKW_TEST_EXTRA_MII = '0' }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Screens = 8; Timeout = 400
       Expect = @('picks: player 5: character (2[4-9]|3[0-9]|4[01]),') }
    @{ Name = 'MIIP5R'; Env = @{ MKW_EIGHT_VIEW = '1'; MKW_GUEST_HEAP_CHECK = '300'; MKW_TEST_SKIP_INTRO = '1'; MKW_MENU_BOOT = 'results'; MKW_MENU_RULES = 'cpu=none'; MKW_TEST_MENU_PLAYERS = '8'; MKW_TEST_END_RACE = '5'; MKW_UNLOCK_ALL = '1'; MKW_TEST_EXTRA_MII = '0' }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Timeout = 330
       Until = '\[menu-boot\] reached results'; Expect = @('picks: player 5: character (2[4-9]|3[0-9]|4[01]),', 'test: ending the race') }
    @{ Name = 'MII12'; Env = $short + @{ MKW_MENU_BOOT = 'race'; MKW_MENU_RULES = 'cpu=none,mii=1'; MKW_TEST_MENU_PLAYERS = '12'; MKW_UNLOCK_ALL = '1' }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Screens = 12; Timeout = 400
       Expect = @('\[menu-boot\] page 107: A \(Mii button\)') }
    @{ Name = 'SOLO12'; Env = $short + @{ MKW_BOOT_SECTION = '54'; MKW_TEST_MENU_PLAYERS = '12'; MKW_SOLO_TESTING = '1'
                                         MKW_EXP_PAD1_SCRIPT = $soloScript }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Screens = 12; Timeout = 330
       Expect = @('menu: connect screen with 12 boxes', 'menu: solo testing: player 12 joins',
                  'menu: character select with players 5-12 on the roster', 'picks: player 12: character .* \(shared pages\)', 'picks: racers 5-12 get players 5-12''s picks',
                  'cpu picks: race setup: no CPU has a character of players 1-12',
                  'pads: racer 12 \(screen 12\) driven by extra pad 8') }
    # SOLO with the VS rules' CPU: None (user, Dec 9, 2026: no CPUs gave the 4-player split). Players 5-8's racers
    # were left empty, so they got no screens. Only the 8 players race. The menu boot (MKW_MENU_BOOT, boot_menu.cpp)
    # walks the menus (port 1 presses once each page is up, no timed script) with CPU: None in the license's rules.
    @{ Name = 'NOCPU'; Env = $short + @{ MKW_MENU_BOOT = 'race'; MKW_MENU_RULES = 'cpu=none'; MKW_TEST_MENU_PLAYERS = '8' }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Screens = 8; Timeout = 330
       Expect = @('\[menu-boot\] rules: cpu .* -> 3', '\[menu-boot\] course picked',
                  'race setup: 4 of racers 5-8 were empty \(CPU: None\)', 'picks: racers 5-8 get players 5-8''s picks',
                  'assigned screens 4-7 to spectat' <# another thread's log line can land inside it #>) }
    # The same as a 12-player game: players 9-12 join and pick on the shared pages (M13), and with no CPUs the race is the
    # 12 players on 12 screens.
    @{ Name = 'NOCPU12'; Env = $short + @{ MKW_MENU_BOOT = 'race'; MKW_MENU_RULES = 'cpu=none'; MKW_TEST_MENU_PLAYERS = '12' }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Screens = 12; Timeout = 400
       Expect = @('\[menu-boot\] rules: cpu .* -> 3', 'menu: solo testing: player 12 joins', 'picks: player 12: character .* \(shared pages\)',
                  '\[menu-boot\] course picked', 'pads: racer 12 \(screen 12\) driven by extra pad 8') }
    # Menu boot to single pages (Until: the case ends at that line, no race). 8 players unless said otherwise.
    @{ Name = 'MBCONNECT'; Env = @{ MKW_MENU_BOOT = 'connect'; MKW_TEST_MENU_PLAYERS = '12' }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Timeout = 300
       Until = '\[menu-boot\] reached connect'; Expect = @('menu: connect screen with 12 boxes') }
    # B32: players 9-12's boxes lit like 1-8's on the join and confirm pages (pictures with MKW_CAPTURE_DIR)
    @{ Name = 'MBCONFIRM'; Env = @{ MKW_MENU_BOOT = 'connect'; MKW_TEST_MENU_PLAYERS = '12'; MKW_CAPTURE_DIR = 'captures' }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Timeout = 300
       Until = 'menu: confirm page captured'; Expect = @('menu: connect screen with 12 boxes') }
    # The reconnect window over the confirm page (M14 follow-up): a 5-player game, virtual pads 2-5 join, then pad 2 is
    # unplugged (MKW_TEST_PADS OFF) and plugged back; pictures with MKW_CAPTURE_DIR (frames 2900-3500).
    @{ Name = 'RECONNECT2'; Env = @{ MKW_MENU_BOOT = 'connect'; MKW_TEST_MENU_PLAYERS = '5'; MKW_CAPTURE_FRAMES = '2900,3100,3300,3500'
                                     MKW_TEST_PADS = '1600:2:A,1600:3:A,1600:4:A,1600:5:A,1700:2:A,1700:3:A,1700:4:A,1700:5:A,1800:2:A,1800:3:A,1800:4:A,1800:5:A,1900:2:A,1900:3:A,1900:4:A,1900:5:A,2000:2:A,2000:3:A,2000:4:A,2000:5:A,2100:2:A,2100:3:A,2100:4:A,2100:5:A,2200:2:A,2200:3:A,2200:4:A,2200:5:A,2600:2:OFF,3800:2:ON' }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Timeout = 300
       Until = 'frame-003500'; Expect = @('menu-boot\] reached connect') }
    @{ Name = 'MBCHARS'; Env = @{ MKW_MENU_BOOT = 'characters'; MKW_TEST_MENU_PLAYERS = '8' }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Timeout = 300
       Until = '\[menu-boot\] reached characters'; Expect = @('menu: solo testing: player 8 joins') }
    @{ Name = 'MBKARTS'; Env = @{ MKW_MENU_BOOT = 'karts'; MKW_TEST_MENU_PLAYERS = '6' }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Timeout = 300
       Until = '\[menu-boot\] reached karts'; Expect = @('menu: player 6 picks character') }
    @{ Name = 'MBRULES'; Env = @{ MKW_MENU_BOOT = 'rules'; MKW_MENU_RULES = 'cpu=easy,cc=100,items=frantic'; MKW_TEST_MENU_PLAYERS = '8' }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Timeout = 300
       Until = '\[menu-boot\] reached rules'; Expect = @('\[menu-boot\] rules: cpu .* -> 0', '\[menu-boot\] rules: cc .* -> 1',
                                                      '\[menu-boot\] rules: items .* -> 1') }
    @{ Name = 'MBCUPS'; Env = @{ MKW_MENU_BOOT = 'cups'; MKW_TEST_MENU_PLAYERS = '8' }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Timeout = 330
       Until = '\[menu-boot\] reached cups'; Expect = @('players 5-8 have picked their drift') }
    @{ Name = 'MBRESULTS'; Env = @{ MKW_EIGHT_VIEW = '1'; MKW_GUEST_HEAP_CHECK = '300'; MKW_TEST_SKIP_INTRO = '1'; MKW_MENU_BOOT = 'results'; MKW_TEST_MENU_PLAYERS = '8'; MKW_TEST_END_RACE = '5' }
       Args = @('--headless', '--race-players=4', '--race=0x0D'); Timeout = 330
       Until = '\[menu-boot\] reached results'; Expect = @('test: ending the race') }
)
if ($Quick -and $Only.Count -eq 0) { $Only = @('M8', 'B8', 'C8') }
# Night readability captures (doc 57; only when named in -Only): NR<screens>-<lightmap>-<bloom>, Moonview Highway
# (0x0A), deterministic, screens 1 / 4 (the game's own split) / 8. lightmap: off, flat, half, norim, rim (the
# AURORA_LIGHTMAP_MODE diagnostics and options); bloom: game, none, new (soft threshold + modern blur). Each case
# captures into its own subfolder of MKW_CAPTURE_DIR (MKW_CAPTURE_STEPS from the switches).
$nrLightmap = @{ OFF = @{}; FLAT = @{ AURORA_LIGHTMAP_MODE = '1' }; HALF = @{ AURORA_LIGHTMAP_MODE = '2'; AURORA_LIGHTMAP_GAIN = '0.5' }
                 NORIM = @{ AURORA_LIGHTMAP_MODE = '3' }; RIM = @{ AURORA_LIGHTMAP_MODE = '4' }; SOFT = @{ AURORA_LIGHTMAP_MODE = '5' }; SOFTER = @{ AURORA_LIGHTMAP_MODE = '5'; AURORA_LIGHTMAP_SOFT = '0.12,0.3' }
                 PIX = @{ AURORA_LIGHTMAP_PIXEL = '1' }; PIXSOFT = @{ AURORA_LIGHTMAP_PIXEL = '1'; AURORA_LIGHTMAP_MODE = '5' }
                 ADD = @{ AURORA_SKIP_ADDITIVE = '1' }; KEYTONE = @{ AURORA_KEY_LIGHT = '0.5:1' }; KEYNEUTRAL = @{ AURORA_KEY_LIGHT = '0.6:0.2' }; KEYOFF = @{ AURORA_KEY_LIGHT = '0:1' }; KEYCAP = @{ AURORA_KEY_LIGHT = '1:0:0.55:1' }; DST = @{ AURORA_SKIP_BLEND = '6:7+7:6+6:1+7:1+1:6+1:7' }; MASK = @{ AURORA_BLOOM_RACER_MASK = '1' }; PIXMASK = @{ AURORA_LIGHTMAP_PIXEL = '1'; AURORA_BLOOM_RACER_MASK = '1' }
                 SOFTMASK = @{ AURORA_LIGHTMAP_MODE = '5'; AURORA_BLOOM_RACER_MASK = '1' }; PIXSOFTMASK = @{ AURORA_LIGHTMAP_PIXEL = '1'; AURORA_LIGHTMAP_MODE = '5'; AURORA_BLOOM_RACER_MASK = '1' } }
$nrBloom = @{ GAME = @{ MKW_GLOW = 'original' }; NONE = @{ MKW_BLOOM_STRENGTH = '0' }; NEW = @{ AURORA_BLOOM_SOFT = '1'; AURORA_BLOOM_MODERN = '1' } }
foreach ($name in @($Only | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim().ToUpperInvariant() })) {
    if ($name -notmatch '^NR(1|4|8)-([A-Z]+)-([A-Z]+)$' -or -not $nrLightmap.ContainsKey($Matches[2]) -or -not $nrBloom.ContainsKey($Matches[3])) { continue }
    $n = [int]$Matches[1]
    $e = @{ MKW_TEST_END_RACE = "$EndRaceAfter"; MKW_RACE_DETERMINISTIC = '1'; MKW_FRAMERATE = '60'; MKW_BOOT_SECTION = $(if ($n -eq 1) { '20' } else { '27' }) }
    if ($n -eq 8) { $e += @{ MKW_EIGHT_VIEW = '1'; MKW_EIGHT_VIEW_PADS = '1'; MKW_EIGHT_VIEW_PADS_CPU = '1' } }
    foreach ($k in $nrLightmap[$Matches[2]].Keys) { $e[$k] = $nrLightmap[$Matches[2]][$k] }
    foreach ($k in $nrBloom[$Matches[3]].Keys) { $e[$k] = $nrBloom[$Matches[3]][$k] }
    $cases += @{ Name = $name; Env = $e; Args = @('--headless', "--race-players=$([Math]::Min($n, 4))", '--race-cpu', '--race=0x0A')
                 Screens = $n; CapSub = $name.ToLowerInvariant(); Timeout = 120 }
}
# Course matrix captures (doc 78; only when named in -Only): CM<screens>-<course>, deterministic, screens 1 / 8 / 12,
# the current defaults unless the switches say otherwise (MKW_GLOW, MKW_NIGHT_RACER_LIGHTING, ...). course: DK (DK
# Summit), MOON (Moonview Highway, night), MALL (Coconut Mall), DAISY (Daisy Circuit, dusk), LUIGI (Luigi Circuit).
# Each case captures into its own subfolder of MKW_CAPTURE_DIR.
$cmCourse = @{ DK = '0x06'; MOON = '0x0A'; MALL = '0x05'; DAISY = '0x09'; LUIGI = '0x08' }
foreach ($name in @($Only | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim().ToUpperInvariant() })) {
    if ($name -notmatch '^CM(1|8|12)-([A-Z]+)$' -or -not $cmCourse.ContainsKey($Matches[2])) { continue }
    $n = [int]$Matches[1]
    $e = @{ MKW_TEST_END_RACE = "$EndRaceAfter"; MKW_RACE_DETERMINISTIC = '1'; MKW_FRAMERATE = '60'; MKW_BOOT_SECTION = $(if ($n -eq 1) { '20' } else { '27' }) }
    if ($n -ge 8) { $e += @{ MKW_EIGHT_VIEW = '1'; MKW_EIGHT_VIEW_PADS = '1'; MKW_EIGHT_VIEW_PADS_CPU = '1' } }
    if ($n -eq 12) { $e['MKW_TWELVE_VIEW'] = '1' }
    $cases += @{ Name = $name; Env = $e; Args = @('--headless', "--race-players=$([Math]::Min($n, 4))", '--race-cpu', "--race=$($cmCourse[$Matches[2]])")
                 Screens = $n; CapSub = $name.ToLowerInvariant(); Timeout = 150 }
}# Interpolation strobe captures (B30; only when named in -Only): IS<screens>-<bloom>-<OLD|FIX>, Luigi Circuit,
# 30 interpolated to 60 (MKW_FRAMERATE=60i), each captured step also saving the interpolated frame before it
# (AURORA_CAPTURE_SLOTS=1, step-N-s0.bmp). OLD = interpolated frames skip the post-effect tasks as before the fix.
foreach ($name in @($Only | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim().ToUpperInvariant() })) {
    if ($name -notmatch '^IS(1|4|8)-([A-Z]+)-(OLD|FIX)$' -or -not $nrBloom.ContainsKey($Matches[2])) { continue }
    $n = [int]$Matches[1]
    $e = @{ MKW_TEST_END_RACE = "$EndRaceAfter"; MKW_FRAMERATE = '60i'; AURORA_CAPTURE_SLOTS = '1'; MKW_BOOT_SECTION = $(if ($n -eq 1) { '20' } else { '27' }) }
    if ($n -eq 8) { $e += @{ MKW_EIGHT_VIEW = '1'; MKW_EIGHT_VIEW_PADS = '1'; MKW_EIGHT_VIEW_PADS_CPU = '1' } }
    foreach ($k in $nrBloom[$Matches[2]].Keys) { $e[$k] = $nrBloom[$Matches[2]][$k] }
    if ($Matches[3] -eq 'OLD') { $e['AURORA_INTERP_REPLAY_TASKS'] = '0' }
    $cases += @{ Name = $name; Env = $e; Args = @('--headless', "--race-players=$([Math]::Min($n, 4))", '--race-cpu')
                 Screens = $n; CapSub = $name.ToLowerInvariant(); Timeout = 120 }
}
# M15: the results pages after a VS race (race results, then the standings), each captured (MKW_CAPTURE_DIR, a folder
# per case) and A pressed for the next (only when named in -Only): RESULTS8 / RESULTS12, and at 21:9 (1680x720) RESULTS8W /
# RESULTS12W.
$resultsNamed = @($Only | ForEach-Object { $_ -split ',' } | Where-Object { $_.Trim() -match '^RESULTS' }).Count -gt 0
foreach ($n in @(8, 12) | Where-Object { $resultsNamed }) {
    foreach ($w in @(@('', $null), @('W', '1680x720'))) {
        $c = @{ Name = "RESULTS$n$($w[0])"; CapSub = "results$n$($w[0])"
                Env = @{ MKW_EIGHT_VIEW = '1'; MKW_MENU_BOOT = 'results'; MKW_TEST_MENU_PLAYERS = "$n"; MKW_TEST_END_RACE = '5'
                         MKW_TEST_RESULTS_PAGES = '3' }
                Args = @('--headless', '--race-players=4', '--race=0x0D'); Timeout = 330
                Until = 'results: pages captured'; Expect = @('test: ending the race', 'results: page 2 captured') }
        if ($w[1]) { $c['Window'] = $w[1] }
        $cases += $c
    }
}

if ($Only.Count -gt 0) {
    $want = @($Only | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim().ToUpperInvariant() })
    $cases = @($cases | Where-Object { $want -contains $_.Name.ToUpperInvariant() })
    if ($cases.Count -eq 0) { throw "No case named $($Only -join ', ')" }
}

$desktop = [Environment]::GetFolderPath('Desktop')

# A warm shader cache when -ShaderCacheFrom has none (the second PC has no MergePlay: every case compiled its 4,344
# pipelines from nothing, ~45 s before the game started, Dec 11, 2026). Cases then seed from the newest cache a case
# left behind here and hand theirs on when it has grown; a folder per save, so a copy being read is never replaced.
$warmRoot = Join-Path $env:LOCALAPPDATA 'Programs\WiiCompiled\CheckShaderCache'
$seedHasCache = $ShaderCacheFrom -and @((Join-Path $ShaderCacheFrom 'UserData\Cache\dawn_cache.db'), (Join-Path $ShaderCacheFrom 'Cache\dawn_cache.db')) |
    Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
$useWarm = $ShaderCacheFrom -and -not $seedHasCache
function Get-WarmCache {
    $d = Get-ChildItem -LiteralPath $warmRoot -Directory -ErrorAction SilentlyContinue |
        Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'complete') } | Sort-Object Name | Select-Object -Last 1
    if ($d) { return $d.FullName } else { return $null }
}
function Save-WarmCache([string]$caseDir) {
    try {
        $db = Join-Path $caseDir 'UserData\Cache\dawn_cache.db'
        if (-not (Test-Path -LiteralPath $db)) { return }
        $have = Get-WarmCache
        $haveSize = if ($have) { (Get-Item -LiteralPath (Join-Path $have 'UserData\Cache\dawn_cache.db')).Length } else { 0 }
        if ((Get-Item -LiteralPath $db).Length -le $haveSize + 1MB) { return }
        $dst = Join-Path $warmRoot ('{0}-{1}\UserData\Cache' -f (Get-Date -Format 'yyyyMMdd-HHmmss'), $PID)
        New-Item -ItemType Directory -Force $dst | Out-Null
        foreach ($f in @('dawn_cache.db', 'dawn_cache.db-wal')) {
            if (Test-Path -LiteralPath (Join-Path $caseDir "UserData\Cache\$f")) { Copy-Item -LiteralPath (Join-Path $caseDir "UserData\Cache\$f") $dst }
        }
        Set-Content -LiteralPath (Join-Path (Split-Path (Split-Path $dst)) 'complete') -Value ''
        # older saves go; one being copied from by another check stays until next time
        Get-ChildItem -LiteralPath $warmRoot -Directory | Sort-Object Name | Select-Object -SkipLast 1 |
            ForEach-Object { Remove-Item -LiteralPath $_.FullName -Recurse -Force -ErrorAction SilentlyContinue }
    } catch { }
}

# Desktop problem reports made since $since whose report.txt exe line is $caseExe; returns their names.
function Remove-OwnReports([datetime]$since, [string]$caseExe) {
    $removed = @()
    $reports = @(Get-ChildItem -LiteralPath $desktop -Filter 'WiiCompiled-report-*' -ErrorAction SilentlyContinue |
        Where-Object { $_.LastWriteTime -ge $since.AddSeconds(-5) })
    foreach ($r in $reports) {
        $txt = if ($r.PSIsContainer) { Join-Path $r.FullName 'report.txt' } else { $null }
        if (-not $txt -or -not (Test-Path -LiteralPath $txt)) { continue }
        $line = Select-String -LiteralPath $txt -Pattern '^exe: (.*)$' | Select-Object -First 1
        if (-not $line -or $line.Matches[0].Groups[1].Value.Trim() -ne $caseExe) { continue }
        $zip = "$($r.FullName).zip"
        Remove-Item -LiteralPath $r.FullName -Recurse -Force
        if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
        $removed += $r.Name
    }
    return $removed
}

# Starts a case in its own copy; returns its state.
function Start-Case($case, $slot) {
    $seed = if ($useWarm -and (Get-WarmCache)) { Get-WarmCache } else { $ShaderCacheFrom }
    $dir = New-TestCopy -ExeDir $ExeDir -Name $case.Name -KeepSettings:$KeepSettings -ShaderCacheFrom $seed
    $caseWindow = if ($case.ContainsKey('Window')) { $case.Window -split 'x' } else { $checkWindow }
    if ($caseWindow -and -not $KeepSettings) {
        Add-Content -LiteralPath (Join-Path $dir 'UserData\Config.toml') -Encoding UTF8 -Value ("`n[video]`nwindow_width = $($caseWindow[0])`n" +
            "window_height = $($caseWindow[1])`n")
    }
    if ($SmallRender -and -not $KeepSettings) {
        Add-Content -LiteralPath (Join-Path $dir 'UserData\Config.toml') -Encoding UTF8 -Value ("`n[video]`nwindow_width = 1280`n" +
            "window_height = 720`nresolution_multiplier = 1`nmsaa = 1`nper_pixel_lighting = false`n")
    }
    $caseEnv = @{}
    foreach ($k in $case.Env.Keys) { $caseEnv[$k] = [string]$case.Env[$k] }
    foreach ($k in $switches.Keys) { $caseEnv[$k] = $switches[$k] }
    if ($Fast -gt 1 -and -not $caseEnv.ContainsKey('MKW_TEST_FAST')) { $caseEnv['MKW_TEST_FAST'] = "$Fast" }
    if ($case.ContainsKey('CapSub') -and $caseEnv['MKW_CAPTURE_DIR']) {
        $caseEnv['MKW_CAPTURE_DIR'] = Join-Path $caseEnv['MKW_CAPTURE_DIR'] $case.CapSub
        New-Item -ItemType Directory -Force $caseEnv['MKW_CAPTURE_DIR'] | Out-Null
    }
    $t0 = Get-Date
    $caseArgs = @($case.Args)
    # A VS course for VS cases; a battle arena (0x20-0x29) for battle cases (boot_race.cpp takes --race= with --race-battle).
    $isBattle = [bool]($caseArgs -match '^--race-battle')
    $isArena = $Course -and ([Convert]::ToInt32(($Course -replace '^0x', ''), 16) -ge 0x20)
    if ($Course -and ($isBattle -eq $isArena)) {
        $caseArgs = @($caseArgs | Where-Object { $_ -notmatch '^--race=' }) + "--race=$Course"
    }
    $proc = Start-TestGame -Dir $dir -Arguments $caseArgs -Env $caseEnv
    $limit = if ($case.ContainsKey('Timeout')) { $case.Timeout } else { $CaseTimeout }
    return [pscustomobject]@{
        Case = $case; Slot = $slot; Dir = $dir; Exe = (Join-Path $dir 'WiiCompiled.exe'); Proc = $proc; T0 = $t0
        Deadline = $t0.AddSeconds($limit); RunDir = $null; Log = $null; EndedAt = $null; ExitedEarly = $false; SettleAt = $null
        ResultsAt = $null
    }
}

# Advances a running case; $true once it is ready to be judged (game stopped, files landed).
function Step-Case($s) {
    if ($s.SettleAt) { return (Get-Date) -ge $s.SettleAt }
    if (-not $s.RunDir) {
        $s.RunDir = Find-TestRunFolder @(Join-Path $s.Dir 'UserData\Logs') $s.Proc.Id $s.T0
        if ($s.RunDir) { $s.Log = Join-Path $s.RunDir 'console.log' }
    }
    $done = $false
    if ($s.Proc.HasExited) { $s.ExitedEarly = $true; $done = $true }
    elseif ((Get-Date) -ge $s.Deadline) { $done = $true }
    else {
        # a menu case (Until) ends at its line instead of the race's end
        $endLine = if ($s.Case.ContainsKey('Until')) { $s.Case.Until } else { 'test: ending the race' }
        if (-not $s.EndedAt -and $s.Log -and (Test-Path -LiteralPath $s.Log) -and
            (Select-String -LiteralPath $s.Log -Pattern $endLine -Quiet)) { $s.EndedAt = Get-Date }
        # Past the end, so a crash in the results scene shows too. A race: until the results scene is reached (the
        # "finish voice ... later" lines, 150 race frames after the finish, just before the results page) and every
        # Expect line is in, then 1 s more; at most 8 s. A menu case (Until): 3 s on its page.
        if ($s.EndedAt) {
            $since = ((Get-Date) - $s.EndedAt).TotalSeconds
            if ($s.Case.ContainsKey('Until')) { if ($since -ge 3) { $done = $true } }
            elseif ($since -ge 8) { $done = $true }
            elseif ($s.ResultsAt) { if (((Get-Date) - $s.ResultsAt).TotalSeconds -ge 1) { $done = $true } }
            else {
                $text = Get-Content -LiteralPath $s.Log -Raw
                $want = @('finish voice: racer \d+ later') + @(if ($s.Case.ContainsKey('Expect')) { $s.Case.Expect })
                if (@($want | Where-Object { $text -notmatch $_ }).Count -eq 0) { $s.ResultsAt = Get-Date }
            }
        }
    }
    if ($done) {
        Stop-TestGame $s.Proc
        $s.SettleAt = (Get-Date).AddSeconds(2) # console.log and crash files land
    }
    return $false
}

function Complete-Case($s) {
    $case = $s.Case; $log = $s.Log; $runDir = $s.RunDir
    if (-not $runDir) {
        $runDir = Find-TestRunFolder @(Join-Path $s.Dir 'UserData\Logs') $s.Proc.Id $s.T0
        if ($runDir) { $log = Join-Path $runDir 'console.log' }
    }
    $why = @()
    $text = if ($log -and (Test-Path -LiteralPath $log)) { Get-Content -LiteralPath $log -Raw } else { '' }
    if (-not $text) { $why += 'no console.log' }
    else {
        if ($case.ContainsKey('Until')) {
            # a menu case: no race; it passes once its line is in the log
            if ($text -notmatch $case.Until) { $why += "no line matching '$($case.Until)'" }
        } else {
            $m = [regex]::Matches($text, 'race screens (\d+) -> (\d+)')
            if ($m.Count -eq 0) { $why += 'no "race screens" line' }
            elseif ([int]$m[0].Groups[2].Value -ne $case.Screens) { $why += "race screens 4 -> $($m[0].Groups[2].Value), want $($case.Screens)" }
            if ($text -notmatch 'test: ending the race') { $why += 'race never ended' }
        }
        if ($text -match 'unmapped guest touch(?!es)') { $why += 'unmapped guest touch' }
        if ($text -match 'Runtime error') { $why += 'Runtime error' }
        # Lines the runtime marks as errors: heap check, grown-manager misses, [dvd] and others. In the 40 runs
        # before this check was added the only one was a real failure (no DVD root).
        $errorLine = [regex]::Match($text, '(?m)^.*\bERROR\b.*$')
        if ($errorLine.Success) { $why += 'ERROR line: ' + $errorLine.Value.Trim() }
        if ($text -match 'was written past its end') { $why += 'audio guard overrun' }
        # A switch table out of order hides switches from the binary search (Dec 10, 2026: HUDLOG missed, 21,000
        # "read but not in the switch table" lines in one battle, B8 timed out).
        if ($text -match 'switch table out of order') { $why += 'env switch table out of order (env_switches.cpp)' }
        if ($text -match 'is read but not in the switch table') { $why += 'a switch is read but not in the switch table (env_switches.cpp)' }
        if ($case.ContainsKey('Expect')) { foreach ($e in $case.Expect) { if ($text -notmatch $e) { $why += "no line matching '$e'" } } }
        if ($case.ContainsKey('Forbid')) { foreach ($f in $case.Forbid) { if ($text -match $f) { $why += "matched forbidden '$f'" } } }
    }
    if ($case.ContainsKey('CoinMatrix') -and $text) {
        $matrix = & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'Test-CoinMatrix.ps1') -Log $log
        if ($LASTEXITCODE -ne 0) { $why += 'coin matrix: ' + ((@($matrix) | Where-Object { $_ -match '^\s+screen \d+ |^FAIL' }) -join '; ') }
    }
    if ($runDir -and @(Get-ChildItem -LiteralPath $runDir -Filter 'crash*' -ErrorAction SilentlyContinue).Count -gt 0) { $why += 'crash files' }
    if ($s.ExitedEarly -and -not $s.EndedAt) { $why += "game exited (code $($s.Proc.ExitCode))" }
    $reports = @(Remove-OwnReports $s.T0 $s.Exe)
    if ($reports.Count -gt 0) { $why += "problem report removed from desktop ($($reports -join ', '))" }
    if ($useWarm -and $text) { Save-WarmCache $s.Dir }
    Remove-TestCopyFiles $s.Dir

    $secs = [int]((Get-Date) - $s.T0).TotalSeconds
    $ok = $why.Count -eq 0
    $tag = if ($Parallel -gt 1) { " [slot $($s.Slot.Index)]" } else { '' }
    if ($ok) { Write-Host ("PASS {0,-6} ({1} s){2}" -f $case.Name, $secs, $tag) -ForegroundColor Green }
    else { Write-Host ("FAIL {0,-6} ({1} s){2}: {3}`n     log: {4}" -f $case.Name, $secs, $tag, ($why -join '; '), $log) -ForegroundColor Red }
    return [pscustomobject]@{ Case = $case.Name; Ok = $ok; Seconds = $secs; Log = $log; Why = @($why) }
}

$results = @()
$started = Get-Date
$mode = if ($Parallel -gt 1) { ", $Parallel at once" } else { '' }
Write-Host "Pre-playtest check: $exe ($($cases.Count) cases$mode)"
Write-Host "  copies and logs: $(Get-TestRunRoot)"
$queue = New-Object System.Collections.Queue
foreach ($c in $cases) { $queue.Enqueue($c) }
$running = New-Object System.Collections.ArrayList
$waited = 0.0 # seconds with no case running, waiting for a slot (other games, a timing run)
# The slots are kept from the first case to the last (a timing run started meanwhile waits for the whole check);
# before each case in a kept slot, foreign games are waited out again.
$slots = New-Object System.Collections.ArrayList
$idle = New-Object System.Collections.Queue
try {
    while ($queue.Count -gt 0 -or $running.Count -gt 0) {
        if ($queue.Count -gt 0 -and $running.Count -lt $Parallel) {
            # With nothing running, wait; with a case running, only try (its game must be watched).
            $block = $running.Count -eq 0
            $w0 = Get-Date
            $slot = $null
            if ($idle.Count -gt 0) {
                $ok = if ($block) { Wait-NoForeignGames } else { Wait-NoForeignGames -TimeoutSeconds 0 -Quiet }
                if ($ok) { $slot = $idle.Dequeue() }
            } elseif ($slots.Count -lt $Parallel) {
                $slot = if ($block) { Enter-TestSlot -Kind PassFail } else { Enter-TestSlot -Kind PassFail -TimeoutSeconds 0 -Quiet }
                if ($slot) { [void]$slots.Add($slot) }
                # Take the other slots now, before this case's copy is made: a timing run that starts meanwhile
                # would keep them from the check until it ends.
                while ($slot -and $slots.Count -lt $Parallel -and $queue.Count -gt $slots.Count) {
                    $more = Enter-TestSlot -Kind PassFail -TimeoutSeconds 0 -Quiet
                    if (-not $more) { break }
                    [void]$slots.Add($more); $idle.Enqueue($more)
                }
            }
            if ($block) { $waited += ((Get-Date) - $w0).TotalSeconds }
            if ($slot) {
                $case = $queue.Dequeue()
                try { [void]$running.Add((Start-Case $case $slot)) }
                catch { $idle.Enqueue($slot); throw }
                continue
            }
        }
        Start-Sleep -Seconds 1
        foreach ($s in @($running)) {
            if (-not (Step-Case $s)) { continue }
            $running.Remove($s)
            try { $results += Complete-Case $s } finally { $idle.Enqueue($s.Slot) }
        }
    }
} finally {
    foreach ($s in @($running)) { Stop-TestGame $s.Proc }
    foreach ($slot in @($slots)) { Exit-TestSlot $slot }
}

# In table order (with -Parallel the lines above come in finishing order).
$order = @($cases | ForEach-Object { $_.Name })
$results = @($results | Sort-Object { [array]::IndexOf($order, $_.Case) })
$failed = @($results | Where-Object { -not $_.Ok })
if ($Parallel -gt 1) { Write-Host ("  " + (($results | ForEach-Object { "$($_.Case) $(if ($_.Ok) { 'pass' } else { 'FAIL' })" }) -join ', ')) }
if ($ResultFile) { ConvertTo-Json -InputObject @($results) -Depth 4 | Set-Content -LiteralPath $ResultFile -Encoding UTF8 }
$total = ((Get-Date) - $started).TotalMinutes
Write-Host ("{0} of {1} passed in {2:N1} min{3}" -f ($results.Count - $failed.Count), $results.Count, $total,
    $(if ($waited -ge 5) { " ({0:N1} min of it waiting for a test slot, {1:N1} min running)" -f ($waited / 60), ($total - $waited / 60) } else { '' }))
exit $(if ($failed.Count -eq 0) { 0 } else { 1 })
