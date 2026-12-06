# 15. Character, vehicle and drift picks for players 5–8 (Nov 30, 2026)

Part of the [8-player research notes](README.md). Code: `runtime/src/hle/eight_view_picks.cpp` (the
picks store, `eight_view_picks.h`, and the second round), the shared pages in `eight_view_menu.cpp`
(parts `menu_extra_players`, `menu_character_select`, `menu_kart_select`, `menu_drift_select`,
`menu_team_select`), with call-ins in `eight_view_mode.cpp` (InitRace, Input::Manager::Update,
RaceinfoPlayer_ct) and `boot_race.cpp` (SectionPad::Update). Design from [14](14-ui-inventory.md) §3.

Before this, players 5–8 raced whatever the game gave CPU racers 5–8 (often a bike, which also made
early trick presses start a wheelie).

## The main path: the shared pages

Since Dec 2–3, 2026, players 5–8 pick on the same pages as players 1–4, at the same time: the
character select, the team select (team VS and battle), the vehicle select and the drift select
([18](18-menu-flow.md) §7). VS, team VS and offline battle all go this way. Each page's way on is held
until players 5–8 have picked too. The second round below is only used with
`MKW_EIGHT_VIEW_SHARED_KARTS=0`.

**The same rules on every page (Dec 5, 2026).** One input reader (`menu_extra_players.part.h`) drives
all four pages, with the rules of the game's own cursors for players 1–4:

- The D-pad if any of it is down, else the stick: a direction counts past 40, and stays held while
  past 30. A held direction moves once, then every 15 updates.
- On the update a cursor moves, A and B do nothing. An A or B held through a move counts only once
  released, and an A or B still down from the page before doesn't count.
- B takes back a pick. B with nothing picked does nothing, as for players 2–4: on all four pages the
  game goes back a page only for player 1 (each `OnBackPress` checks for player 0).
- A pad that is gone, or that is also one of players 1–4's, gives no input. The player's pick
  stays, and the game's reconnect screen waits for the pad, as for players 1–4.
- Sounds play as player 5+i with player 1+i's table, on every page. The vehicle page used to play
  them as player 1's.
- The held way on is let go only while players 1–4 are still all picked. One of them can take a pick
  back while the page waits for 5–8. The held call is then dropped, and the game asks again once they
  pick. The check is each player's holder in the page's `ControlsManipulatorManager`: byte `+80` is
  clear once they have picked, the byte every `OnBackPress` reads.

## One picks store (Dec 5, 2026)

`eight_view_picks.h` holds players 5–8's picks for all four pages and for the round. For each player and
each pick (character, vehicle, drift, team) it keeps two things:

- **The last pick.** The page's cursor starts there next time, as SectionParams keeps players 1–4's.
  It is kept across sections. It is forgotten when the main menu's player count changes, and when
  every pad is reset (`SectionPad::ResetAllPads`: the title screen, or the controller screen's
  Reset).
- **Picked on this pass.** Cleared when the page shows again, since everyone picks again, and at
  every section change.

The races take their picks from the store once character, vehicle and drift are all picked. That
happens after the shared drift select or after the round. Racers 5–N get them at each `InitRace`,
and the menus between races (Next race) show them. Before this, the vehicle and drift pages read
the character page's live cursors, and each page kept its own "last pick" that outlived its section.

The CPUs' characters are picked again with the real player count once players 5–N's picks are in
([26](26-cpu-character-picks.md)), in team VS and battle too since Dec 5.

## The second round (`MKW_EIGHT_VIEW_SHARED_KARTS=0` only)

With the shared pages off, in VS without teams:

1. Players 1–4 pick character, vehicle and drift as usual.
2. When their drift select finishes, the game is sent back to the character select instead of the
   course select (or the random/in-order section change), as **bank 1**: menu count = N − 4, and
   SectionPad slots 0..N−5 hold pads 5–8's controller holders, so pad 5 is menu player 1 and so on.
3. The game's own CharacterSelect → MultiKartSelect → MultiDriftSelect run again for players 5–8.
4. When that drift select finishes, its picks are kept, **bank 0** is put back, and the game goes on
   to the course select (or starts the race) exactly as it would have.
5. Each time a race is set up (`Racedata::InitRace`, also for "Next race"), the picks are written into
   menu-scenario racers 4..N−1, which the 8-view mode puts on screens 5–8 and drives with pads 5–8.
   Drift is set on each pad's race holder when it is built (`RaceinfoPlayer_ct`).

(The `MKW_EIGHT_VIEW_PICKS=0` switch that turned the round off was removed on Dec 3, 2026.)

## Answers to 14's open questions (verified in the translated code)

| Question | Answer |
|---|---|
| Kart array in `SectionParams` | `+316`, 4 × u32 (`MultiKartSelect::OnUpDownClick` USA `0x8082D228` writes `+316 + p*4`) |
| Where picks reach the menu scenario | At pick time, directly: `CharacterSelect::OnButtonDriverClick` (`0x80823548`) writes racer *p*'s character (`Racedata +0xC18 + p*240 + 12`), `MultiKartSelect::OnUpDownClick` its vehicle (`+8`). `RaceMenu::OnButtonClick` helpers (`0x80838808`, `0x80839B58`) copy `SectionParams +300/+316` into racers 0..count−1 again for later races. `Racedata::InitRace` (`0x8052B77C`) copies menu → race scenario. |
| Where CPU picks are chosen | Also at menu time, for racers from the count on that are CPU type: characters in `0x808241C8` (called by `OnButtonDriverClick` once all players have one), vehicles in `0x8082A584` (called by `MultiKartSelect::OnUpDownClick` once all have one). Racer types past the count are set CPU by `CharacterSelect::OnActivate`. |
| Drift | `MultiDriftSelect::OnButtonClick` (`0x80855CE4`) writes `SectionParams +356` (2 first button, 1 second) and calls `SectionPad::SetDriftType(p, 1/0)`, which sets **Input::Manager's holder *p*** (`RealControllerHolder::SetDriftType`, `+192`), i.e. a player 1–4 holder. |

Page ids: CharacterSelect 107, KartSelect 108 (single), MultiKartSelect 129, MultiDriftSelect 130.
Page `+1000` next id, `+1004` previous id (`Menu::LoadNextPage*` writes the target's `+1004`;
`LoadPrevPage` goes there). A section's page of id *i* is `Section + 8 + i*4` (0 if absent).

## What is banked

Saved at the start of the round, put back on every way out:

- `SectionParams +292..+388` (count, characters, vehicles, `+332`, Miis, drift, teams);
- the menu scenario's 12 racer entries (bank 1's character select writes characters, types and Miis
  into racers 0–3 and refills CPUs);
- SectionPad slots 0–3 and the mask `+0x58`;
- the drift type of Input::Manager's 4 holders (bank 1's drift select sets them);
- CharacterSelect's previous-page id `+1004` (entering the round from the drift select rewrites it).

The pages' inline 4-entry arrays are sized when the section is built (count 4), and bank 1's count
N − 4 is at most 4, so `CharacterSelect +2292` / `+2308` stay in bounds.

## Ways out of the round

| Way out | Hook | Result |
|---|---|---|
| Forward from bank 1's drift select | `Menu::LoadNextPageById` / `Menu::ChangeSectionById` | picks kept, bank 0 back, then the game's own next page/section |
| Back out of bank 1's character select | `Menu::LoadPrevPage` (page 107) | bank 0 back; players 1–4's drift select again (picks of an earlier finished round stay) |
| Any section change (main menu, disconnect handling, home menu, race) | `SectionMgr::ExitSection` | bank 0 back |
| Race set up while in the round (should not happen) | `Racedata::InitRace` | bank 0 back |

Back from bank 1's kart or drift select goes to bank 1's previous page as usual.

## Limits and open points

- **Mii characters are for players 1–4 only.** The Mii slots (`SectionParams +340`, MiiGroup `+392`)
  hold allocated Miis and aren't banked; the Mii buttons do nothing in bank 1.
- **5 players (bank 1 count 1)**: CharacterSelect would go to the single-player KartSelect (108),
  which the multiplayer section doesn't have; it is sent to MultiKartSelect (129) instead. A
  1-player MultiKartSelect / MultiDriftSelect is untested: check the layout.
- **A missing pad 5–8 during the round** brings up the game's reconnect screen for that player (its
  slot's new id is 0), as for players 1–4. Players 1–4 have no menu input during the round.
- The 3D models, page titles and cursor colours are the game's for players 1–(N−4); no "Players 5–8"
  title.
- Team VS and battle skip the round: with the shared pages off, players 5–8 race the CPUs' picks there.
- Menu controllers are allocated on the menu heap at each round start (a few hundred bytes per
  round, freed with the section).
- Not verified headless: the menu flow needs a person at the controllers. Boot-tested only.
