# 90. Miis and players 5-12: audit (Dec 11, 2026)

Asked for after the user's report: "players 5-12 can select the same Mii as players 1-4 sometimes, allowing them to
then get sent to another character in race."

**Short answer.** Miis are for players 1-4 only, by design, and every path found keeps players 5-12 off them. The
report was **not reproduced**: in four test runs (8 and 12 players, player 1 picking a Mii before and after the
others) players 5-12 kept their own characters on the cards and in the race. One real hazard was found and closed:
a Mii id on a racer 5-12 crashes the race or stops it loading, so race picks now refuse one. To find the reported
bug we need a picture and log from the moment it happens (F12, then the session's `console.log`).

## How it works today

| Stage | Players 1-4 | Players 5-12 |
|---|---|---|
| Roster | All 24 characters and the two Mii buttons (ids 30 and 32: medium Mii, outfits A and B), once unlocked | The 24 characters only. `Selectable()` (`menu_character_select.part.h`) rejects any button with id 24+, at cursor start, on every move and on every update |
| Mii page (page 96: Wii Console / Guest) | Opens from a Mii button; the game's own page, one player at a time | Never opens. In a pick round (the older, one-group-at-a-time path) `OnMiiButtonClick` is refused (`eight_view_picks.cpp`) |
| Cursor start | Last pick, else the game's default | Last pick, else player 2's character; a Mii there falls back to the first free character |
| Where the pick lives | SectionParams +300 (character) and +340 (Mii), four slots; faces in the MiiGroup at +392 | Our own store (`Picks` in `eight_view_picks.cpp`): character, vehicle, drift. No Mii slot exists |
| Card figure | The game's 4 model slots | Banked model slots (5-8, 9-12). Mii state is not banked; ids 24+ are skipped (`menu_models.part.h`) |
| Race setup | `SectionParams::CopyMiisToRacedata` (the game's) | `WritePicksToMenuScenario` writes character and vehicle into racers 5-12. Nothing Mii |
| CPUs | n/a | `eight_view_cpu_picks.cpp` picks from ids 0-23 only, so a CPU is never a Mii |
| Direct race boot | No Miis (`boot_race.cpp`) | No Miis |

Size and outfit: the Mii page gives the game a Mii, and the game picks the small / medium / large id from the Mii's
own build. That is all the game's code for players 1-4 and untouched.

## What the tests showed

New cases `MII8` and `MII12` (`Pre-Playtest-Check.ps1`): the menu boot walks player 1 to the first Mii button and
takes the Mii page's first Mii (`MKW_MENU_RULES` key `mii=1`, or `mii=late` to do it after the others have picked;
needs `MKW_UNLOCK_ALL=1`, since the test save has no Mii buttons). Players 5-N pick as usual and the race runs.

- 8 players, Mii first: cards, vehicle page, drift page and race all right. Player 1 races as the Mii with the
  name tag "Player"; players 5-8 race King Boo, Luigi, Baby Mario, Birdo as picked.
- 8 players, Mii last (`mii=late`): the same.
- 12 players: the same, all twelve cards right.
- 8 players with the CPU rule left at its default: the same.
- A build that forced Mii id 30 onto player 5: with player 1 also a Mii the game crashed going into the race; with
  no Mii in the game the race never started. So a Mii id on racers 5-12 never shows as "another character": it
  breaks the race.

## Fixed

- **Race picks refuse a Mii id** (`SetRacePicks`, `eight_view_picks.cpp`). If one ever arrives, the player races the
  starter of the Mii's weight class (Baby Mario / Mario / Wario), the vehicle still fits, and the log says
  `picks: player N had Mii character ...`. That line in a user log would be the lead we are missing.

## Not checked

- Results and standings name and face for a Mii in a 5-12 player game (the race's name tag is right).
- Battle and Coin Runners with a Mii (nothing Mii-specific in our battle code, but not run).
- Two of players 1-4 on Miis at once; a Guest Mii; a save with real Miis (the test NAND has the six stock ones).
- Going back to the character page after a race with a Mii, and changing the player count in between.
- Mii voices: see the parked `mii-voices` branch notes; out of scope here.

## Where the report could still come from (guesses, in order)

1. A second visit to the pages (after a race, or after B back from the vehicle page) with a Mii in slot 1-4: the
   model slots for players 5-12 are swapped in and out of the game's four, and Mii models are not banked. A card
   for a player 5-12 could then show player 1-4's Mii while their pick underneath is a normal character, which
   would look exactly like "picked the same Mii, raced as someone else".
2. A player 1-4 controller mistaken for a player 5-12 one on the Mii page.

Making Miis work for players 5-12 would mean a Mii slot per extra player (pick page, model bank, race data, name
tags, results): a feature, not a fix.
