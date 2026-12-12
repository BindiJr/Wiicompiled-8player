# 93. Running a Mario Kart local with this mod (study, Dec 12, 2026)

What it would take for WiiCompiled 12-Player to be how a Mario Kart **local** gets run, the way Smash has locals: one
PC and one TV is a whole 12-player "setup". Docs only; nothing here is built. Outside facts have their source at the
end of the line; things nobody has checked are marked *unverified*. Items that need the user's or the org's decision
are marked **[org]**.

SECTION1

## 2. What the game already gives us

### The VS rules page (the license's rules, `boot_menu.cpp` header)

The game's own rules page (Pages::VSSettings, page 115, reached from Solo Race / Team Race > Rules) stores one
choice per row in the license: **class**, **CPUs**, **vehicles**, **courses**, **items**, for VS and battle
separately (`RKSYS::LicenseMgr::GetCC` and neighbours). With them:

VSRULES

These are saved per license, so a setup keeps its rules between sets. `MKW_MENU_RULES` (doc 47) can already write
them at boot for tests; the same path is the natural seat for a ruleset preset (section 3.2).

### Points, standings and the awards

- After each VS race the game shows the race results (12 rows; doc 11, doc 66 row "Results rows") and then the
  **total standings** (`GPVSLeaderboardTotal::FillRows`, `0x8085A458`; sort `ComparePlayers`, `0x8085A5F4`: ties on
  points go to local racers, then by racer index). Points per place come from the game's table.
  VSPOINTS
- After the last race of the set the **award scene** shows the winners (`Racedata::InitAwards`, `0x80530864`). The
  mod already makes players 5-8 count as local there (screens.part.h `AwardsRacersLocal`); up to 8 local players
  have been seen on the VS award. Players 9-12 on the award are *unverified*.
- **Team VS** (red/blue): the team page takes 6 per team (`kTeamMax = 6`, doc 66: 6v6 fits). Players 5-8 pick their
  team on the same page (`menu_team_select.part.h`). Players 9-12 have **no team round yet** (backlog M16) and
  "Check Teams" lists players 1-4 only (M18). So team formats above 8 players are not ready today.
- The TV tower (doc 22) has a broadcast-style standings board, off by default: it already reads the live order.

### What works at 12 players today (Dec 12)

| Part | 12 players |
|---|---|
| Menus: "9-12 Players", connect, picks on one card grid | works (milestones 1-3, doc 66, doc 85) |
| VS race, 12 screens 4x3, 0 CPUs | works (check M12) |
| Race results rows and total standings, 12 rows | works (the crash on rows for screens 9-12 was fixed, doc 66) |
| Award scene with players 9-12 | *unverified* |
| Team VS with 9-12 players | not ready: no team round (M16), Check Teams shows 4 (M18) |
| Balloon Battle / Coin Runners at 12 | works, little played (M17 stray marker) |
| Controller drop mid-race | the game's reconnect window, extended to 12 (doc 39, `reconnect.part.h`); a pad missing from the start races as a CPU (doc 9, A3) |
| Results written anywhere outside the game | **none**: nothing logs places or points |

## 3. The gap, and a plan

The principle: **the one-TV 12-player VS race is the product; everything event-shaped sits on top of it, switched
on by an "Event" setting, and never changes a normal game.** Each feature follows the game's own UI parts
(doc 78's rule: extend the game's own pages and data; the pick-page rules: one card grid, one text size). Sizes:
S = a day or less, M = a few days, L = a week or more.

### 3.1 Set format and running standings (the core)

**Today:** a VS "set" is the game's own grand total over its race count, with the game's points and total
standings page after each race. That is already most of a mogi: 12 players, one table of points, a total after
every race. What is missing is a set length that matches the community's (12 races; section 1) and a points table
the community recognises.

**What it would look like:**
- **Race count**: offer the community length on the game's own race-count row (or a preset that sets it). The
  game's grand total then runs over the whole set with no new page. *Unverified:* whether the game's total
  standings and award flow hold for a set longer than its own choices; check before promising 12.
- **Points table**: an Event choice "Game's points / Lounge points" that swaps the table the game reads, so the
  standings page shows the community's numbers in the game's own font and rows. Nothing new on screen. **[org]**
  which table (section 1 gives the options).
- **Standings between races**: the game's own total standings page is the between-race screen. With 12 rows on a
  TV it is readable today; if not, the row text size follows the pick-page rule (one text size, fit to the cell).
- **Tie-breaks**: the game breaks ties for local racers then by index (`ComparePlayers`). An event needs a written
  rule (e.g. better finish in the last race, then shared place) **[org]**; implement in the same compare, behind
  the Event setting.
- **Track choice**: the game's "Choose / In order / Random" covers it; the community rule of no repeats in a set
  (section 1) would be a small Event guard on Random. **[org]**

Size: M. Depends on nothing except the points table decision.

### 3.2 Ruleset presets

A **ruleset** = class, items, CPUs, vehicles, courses choice, race count, points table, team mode. Today the rules
page writes the license per row; `MKW_MENU_RULES` writes them at boot.
- **Look:** one more row (or a button) on the game's VS rules page, "Ruleset", stepping through named presets with
  the page's own radio buttons; picking one sets the other rows, which stay editable (and the ruleset reads
  "Custom" once one is changed). Nothing beyond the game's own controls.
- **Presets:** "Org standard" (the org's rules), "Lounge-like" (section 1), "Casual" (the game's defaults).
  **[org]** the org standard.
- Stored in the mod's settings file next to the license, so every setup PC carries the same rulesets; a TO copies
  one file to each PC.

Size: S-M.

### 3.3 Results export

The one piece with nothing to extend in the game: nothing leaves the game today.
- At the end of each race and set, write a plain file per set to `%LOCALAPPDATA%\WiiCompiled12P\Results\`: one
  line per racer (player number, the name shown in game (license or Mii name), team, place per race, points per
  race, total), plus course and time. Formats: **CSV** (spreadsheets), and **table-maker text** as section 1
  describes (paste straight into the community's table maker and Discord). start.gg has no free-for-all
  points result to upload into (section 1), so for start.gg the TO enters who advanced; the file is their record.
- A "copy to clipboard" in F10 for the last set.
- Names: the game's player names are licenses and Miis; an event wants the entrant's tag. Option: an F10 field per
  player number for the tag, written only to the export (the game keeps its names). **[org]** whether tags matter.

Size: S for the file, S for clipboard, S-M for tags.

### 3.4 Organiser (TO) controls

What a TO needs to do without walking through menus as player 1:
- **Event panel in F10** (the ImGui overlay is not shown on the mirror window, doc 86 / L4 hand-off, so it is a
  private TO view): set N of M, ruleset, current standings, "restart this race (no points)", "void last race",
  "end set now", tag fields, export. Restarting or voiding uses the game's own flow where it exists (the pause
  menu's restart in VS *unverified* for 12); voiding is a points-table edit, not a game change.
- **Lock**: an Event setting that keeps players from changing rules on the rules page (they still pick
  characters). Optional.
- **Pause authority**: today any player can pause. A TO-only pause (keyboard key) and "players can't pause" as an
  Event option. **[org]**

Size: M (panel), S each for the switches.

### 3.5 Heats and finals across several setups

With 12 players per setup, a local of 24-48 entrants is 2-4 setups racing heats at once, then a final.
- **In the game:** each setup runs its own set and writes its export (3.3). Advancement is the TO's sheet.
- **Tooling outside the game (later):** a small page or spreadsheet template that takes the exports of all setups,
  sorts by total, and draws the next round's seats (top K from each heat; section 1 describes common patterns).
  It can live as a spreadsheet template first; a web page later. No networking between PCs in v1.
- **Seeding the next round:** players re-join on the connect page with their own pads; nothing to carry over in
  the game. **[org]** heat size, sets per round, how many advance.

Size: S (template) to M (page). Out of the game.

### 3.6 Spectators: mirror window and two displays

- **Mirror window** (L4, merged, `MKW_MIRROR_WINDOW`): the audience TV shows the players' screen as is. For an
  event, the useful extra is the **TV tower standings board** (doc 22, off by default) and a between-race
  standings image. Proposal: when Event mode is on and the mirror is open, the mirror can show the full-screen TV
  camera (one big screen following the race, doc 22's director) instead of 12 small cells. That is a later
  step and needs the mirror to have its own view, which L4 does not do today (it copies the present). Size: L.
- **Two displays** (L5, doc 91, prototype): players split 6+6 over two TVs. For a local this halves the TV size
  needed per player; it changes the hardware cost (section 4), not the format. Menus on two screens are session
  two-screen-menus' design, out of scope here.
- **Stream:** the mirror window is a clean capture source for OBS (no F10 overlay on it). Nothing to build.

### 3.7 Quick setup and controller-drop recovery

- **Setup checklist** in `players.md` (or a printed page): PC, TV, 12 pads, pads paired to numbers in F10 >
  Controllers, ruleset loaded. Target: under 5 minutes from a cold PC.
- **Pad numbers that stick:** doc 39's rules already say who is which player and the reconnect window takes a pad
  back. For events the gaps are: wireless pads dropping from 12 Bluetooth links on one PC (doc 72: the controller
  bridges are the answer; not built), and a pad dying for good mid-race. Today a pad absent from the start races as
  a CPU; a pad lost mid-race brings up the game's reconnect window, which pauses everyone. **[org]** the rule for a
  dead pad (restart the race? keep the place?).
- **"Assign by pressing"**: a TO step in F10 that lights each player number in turn and takes the next pad pressed.
  Speeds up seating 12 strangers. Size: S-M (pads.part / F10, shared files: conductor assigns).
- **Crash recovery:** if the game crashes mid-set, the set's standings are lost today. With 3.3 writing after each
  race, the TO can resume: a "start set at race N with these totals" in the Event panel. Size: M.

### 3.8 Anything else found

- **Team formats above 8 players** need M16 / M18 first (team round for 9-12, Check Teams for 12). 2v2 to 6v6 at 12
  players depends on them. Size: as in the backlog.
- **Awards with 9-12 players**: check, likely small.
- **Names on screen**: 12 strangers need their tag on their screen. The game shows license/Mii names on name
  balloons; an Event option could show the player number large in each cell's corner (the HUD already has the
  player's colour). **[org]** whether wanted.
- **Seat map**: which pad sits in which cell. The connect page's 4x3 grid already matches the race grid; a printed
  seat sheet is enough.

### 3.9 Order

Keeps one-TV 12-player VS the solid core: each step is useful on its own at a one-setup event night.

| # | Item | Size | Needs |
|---|---|---|---|
| E0 | **12-player VS solid**: awards with 9-12 checked, any 12-player results bug fixed, a 12-race set played start to end | S-M | playtest |
| E1 | **Results export** (CSV + table-maker text, per race, Results folder) | S | nothing |
| E2 | **Set format**: race count to 12 and the points table choice, tie rule | M | **[org]** table, tie rule |
| E3 | **Ruleset presets** on the rules page, file copied between PCs | S-M | **[org]** org standard |
| E4 | **TO panel in F10**: standings, void/restart race, end set, tags, resume after crash | M | **[org]** pause rule |
| E5 | **Quick setup**: checklist, assign-by-pressing | S-M | conductor (pads, F10 shared files) |
| E6 | **Heats template** (spreadsheet), then page | S-M | **[org]** heat size, advancement |
| E7 | **Team VS at 9-12** (backlog M16, M18) | M-L | already queued |
| E8 | **Spectator view**: TV camera on the mirror, standings between races | L | L4 own view; doc 22 |
| E9 | **Controller bridges** (doc 72) | L | hardware |

E1 first: it is small, touches no shared file, and lets the org run its first event night with a spreadsheet
even before E2-E4.

## 4. Risks, honestly

- **Ownership and the law.** This runs Mario Kart Wii from a disc image. Each setup needs a legitimately owned copy
  of the game, dumped by its owner; the mod ships no game data. For public events this is the TO's to check, and
  even with owned copies, running a modified game at a public event is a grey area that Nintendo's tournament
  guidelines do not bless (section 1). Keep events small, free or at cost, and unsponsored, as the guidelines ask;
  for anything bigger, ask Nintendo or a lawyer first. **[org]**
- **Hardware per setup.** One gaming PC able to hold 12 screens at 60 (doc 66 and the performance track), one TV,
  12 controllers (the largest cost; wired pads need 12 USB ports or hubs, wireless need radios, doc 72), and seats
  for 12 at one TV. That is about the cost of three or four Switch setups and one TV instead of 12 consoles/TVs, but
  it is still a gaming PC. Two-display setups (doc 91) add a second TV. Prices *unverified*; the org should list
  what it already owns. **[org]**
- **One PC is a single point of failure.** A crash stops 12 players, not one. E4's resume and E1's per-race file are
  the answer; a spare PC with the same build helps more.
- **Readability at 12.** 12 cells on one TV is small (doc 74, night-readability work); whether players accept it
  for a ranked set is a playtest question.
- **What can't be checked without a real event:** set length in real time (12 races plus menus, with 12 people
  and pad trouble; a guess is 40-50 minutes), how long seating 12 strangers takes, how often wireless pads drop
  in a room full of radios, whether the community's points table feels right with 12 local players, and whether
  people come. The first event night is the test; run it as a casual set with E1's export and time everything.
