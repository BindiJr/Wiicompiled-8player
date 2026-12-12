# 94. Results export (E1, Dec 12, 2026)

**Status:** built, headless-checked (section 4). Doc 93 section 3.3 is the plan; this is what was built.

After every finished VS race, team VS race and battle round, the game writes the result to a `Results` folder
next to the settings: `UserData\Results` in a portable copy, else `%LOCALAPPDATA%\WiiCompiled12P\Results`.
Nothing changes on screen. `MKW_RESULTS_EXPORT=0` turns it off (doc 47).

## 1. Files

One pair of files per set, named by the time its first race finished and the mode:
`2026-12-12_21-04-33_vs.csv` and `2026-12-12_21-04-33_vs.txt` (modes `vs`, `teamvs`, `balloon`, `coin`, `gp`).
A new set starts when the game's race number goes back to 0 (a new set from the menus), skips, or the mode
changes. Each race adds its rows to the CSV and rewrites the text file.

**CSV**, one row per racer per race, by place:

| Column | What |
|---|---|
| `race` | 1, 2, ... within the set |
| `course` | the course's English name |
| `mode` | as in the file name |
| `player` | `P1`-`P12` for a racer with a player's screen (the screen number), `CPU` otherwise |
| `racer` | the game's racer slot, 1-12 |
| `name` | `Player N`, or `CPU <character>` (Mii names: section 5) |
| `character`, `vehicle` | English names |
| `place` | the place the game gave (the results page's) |
| `time` | finish time `m:ss.mmm` (empty in battle) |
| `points`, `total` | the game's own points for this race and its running total |
| `team` | `Blue` / `Red` in team modes, else empty |

**Text** for the community table maker (gb.hlorenzi.com/table, doc 93 section 1): a `#title` line, then one
line per racer, best total first, with the per-race points joined by `+`: `Player 5 15+12+10`. Free-for-all
starts with a `-` line: without it the tool reads the first word of a name as a team tag and put all 12 in one
team "Player". Team modes: `Blue #3070ff`, that team's racers, a blank line, `Red #e03030`, theirs. Checked by
pasting into the tool on Dec 12, 2026 (its own FFA and team examples use the same shapes; FFA sums and team totals
came out right). Paste it as it is; rename to tags there.

## 2. How

`runtime/src/hle/results_export.cpp` hooks `RacedataScenario::UpdatePoints` (USA 0x80529E08, PAL 0x8052E950),
which the game calls once per race to add the race's points to every racer's total, when every place is known.
The hook reads ~12 x 10 values (race scenario: character, vehicle, team, the totals before and after;
Raceinfo: place, finish time) and hands them to a worker thread that writes the files, so the game thread does
no disk work. A race left from the pause menu never reaches UpdatePoints and writes nothing.

Players 5-12 are found the way the race table finds them (doc 38): a racer the race waits for, on screen N, is
player N. With no 8-view table (1-4 players), a local racer on screen N.

Offsets used (race scenario player, 0xF0 each): total before the race +0xD8, after +0xDA (u16). Raceinfo player:
finish `Timer*` at +0x40 (+0x3C is the lap splits). Checked against a dump of every racer in a 12-racer race.

## 3. On by default

The hook runs once per race, after the last place is known, and writes nothing during a race; the files are
written on another thread. Measured on the game thread in the M8 and M12 checks: 124 and 179 us, once (under 1.1%
of one 16.7 ms frame, below frame-time noise). So it is on by default and the switch is a kill switch.

## 4. Checks

Build `w/results-export`, Dec 12, 2026, headless, each result checked against the game's own results page
(frame captures with MKW_CAPTURE_STEPS):

| Run | Racers | Result |
|---|---|---|
| M12 boot race (`MKW_TWELVE_VIEW`) | 12, players 1-12 | CSV rows and order identical to the results page (Mario 15 ... Koopa Troopa 0); P9-P12 named and placed like P1-P4 |
| MII8 menu race (8 players, CPU none, a Mii) | 8 | identical to the results page (Player/Mii 15, Baby Mario 11 ... King Boo 0) |
| TEAM12 menu race (team VS, 12 players) | 12 | 6 Blue, 6 Red; totals 35 + 38 = 73 (run before the team headers got their colours; the final shape was checked in the tool) |
| Pre-Playtest-Check M8, M12 | 8, 12 | pass |

**Found on the way (doc 93 section 2):** the game's points table depends on the racer count. 12 racers:
15-12-10-8-7-6-5-4-3-2-1-0. **8 racers (CPU None): 15-11-8-6-4-2-1-0** (MII8 run, results page and file agree).
So E2's points table choice is open for under-12 races too.

## 5. Not done

- **Mii names.** The race scenario's Mii (+0x14) holds only an id (its 0xB8 bytes were zero past +0x10 even for a
  Mii racer), so rows say `Player N`. The results page gets the name elsewhere (CtrlRaceResult::FillName, USA
  0x807EACCC, formats message 9501 with a `Mii*`); reading that Mii is the follow-up.
- Battle rounds: the game calls UpdatePoints after a battle too, so a B8 balloon round wrote `_balloon` files with
  teams (12 racers, CPUs as `CPU`). Its points (1 for one racer, 0 for the rest in a test-ended round) were not
  checked against the battle results page.
- More than one race in a set: the set logic (race number back to 0 = new file) is untested headless, where
  every run is one race. A playtest set of 2+ races is the check.
- Tags per player (doc 93 3.3, an F10 field) and copy to clipboard: later.
