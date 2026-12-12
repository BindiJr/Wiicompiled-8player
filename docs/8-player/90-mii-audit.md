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

## Miis for all 12 players: study and plan (Dec 11, 2026)

The user asked: "Can we not just make Miis work for all 12 players?" **Feasible.** The game already races 12 Miis
online, and its own data has the room; only the pick pages stop at four. Addresses below are the USA build's (the
generated code); hooks take PAL.

### What the game already has for 12

- **The Mii store.** The MiiGroup at SectionParams +392 is built with 12 slots (`SectionParams::__ct` 805CD184:
  `Init(+392, 12, 36, ...)`), face pictures (48 and 32 px) allocated for every slot up front, about 80 KB in all.
  Offline nothing fills slots 5-12.
- **Into the race.** `SectionParams::CopyMiisToRacedata` (805CDBFC) loops all 12 slots, skips empty ones, and copies
  slot r into menu racer r (Racedata +3116 + r*240). No player type or count check.
- **In the race.** Every racer entry holds its own 184-byte Mii. The head model is made per racer from that Mii
  (`DriverController::LoadModels` 807B8DC8, `MiiHeadsModel` 807CB874), a 128 px face. Name tags
  (807E5A1C) and results rows (`FillName` 807EACCC) read MiiGroup[racer], bounded by the group's 12.
  The award scene loops 12 racers. Nothing there is indexed by local player.
- **An empty Mii is the crash** seen in the audit: a Mii character id with the racer's Mii not loaded (valid byte
  +164 = 0) gives a null face model.

### What stops at four

| Limit | Where | Answer |
|---|---|---|
| "Which Mii did each player choose" | SectionParams +340, 4 entries | Players 5-12's choice lives in our pick store |
| The Mii page (96) | One player at a time, by menu slot 1-4 | Players 5-12 choose on their own card: on a Mii button, left / right steps through the Miis, A takes it |
| Card figure | `MenuDriverModelMgr` built for 4: Mii pointer, head and two bodies per slot, a heap each | First milestone shows the Mii's name on the card and no figure; a figure needs the Mii parts banked with the slot (step 4) |
| Mii voices | 4-entry table at the voice manager +16992, counter unchecked (`CharacterActor::Link` 8085F66C) | First milestone caps a game at 4 Miis in all; `parked/mii-voices` has the table for 5-8, to finish and extend to 12 (step 3) |
| "OK" text, name controls on the character page | messages 2555 + slot, 4 name controls | Ours already (cards) |

### Memory

Per Mii racer over an ordinary character: the head model and its face, estimated 40-100 KB (not measured), from the
race heap; the body costs what a character's does. With 216-737 KB free at 12 screens, four Miis should fit and
twelve may not: measure before lifting the cap, and move the face textures to MEM2 (as Lakitu and the Boos) if not.

### Steps

1. **Milestone 1: players 5-8 race as a Mii, VS.** Mii buttons open to players 5-8; a per-card chooser; the Mii
   loaded into MiiGroup slot 5-8; character id from the Mii's size, sex and the outfit button; the game's own copy
   into the race; at most 4 Miis in a game. Check: a test case where player 5 picks a Mii and the race shows it
   with its name. Size: small (a day).
2. Players 9-12, battle and Coin Runners, team modes: the same path, checked per mode. Small.
3. Voices past four Miis: finish `parked/mii-voices`, extend to 12, lift the cap. Medium.
4. Card figures for Miis (and a face picture on the card before that). Medium, the fiddly part.
5. Race memory at 12 Miis: measure, MEM2 if needed. **The risky part**; time-boxed.

Duplicates: the game lets two players take the same Mii (each gets a copy); kept. Online and ghosts: untouched,
all of this is in the local pick pages and local race setup.

### Milestone 1: built (Dec 12, 2026)

Players 5-12 pick a Mii on their own card: on a Mii button, A starts choosing, left / right steps through the
console's Miis and then the six guests (the Mii's name on the card), A takes it, B goes back. The Mii goes into slot
5-12 of the game's Mii store, the character id comes from its size, sex and the button's outfit, and the game's own
copy puts it into the racer. At most four Miis in a game (the voice table); a fifth player is refused with the
cancel sound. A Mii id without a loaded Mii still races the weight class's starter. `MKW_EXTRA_MIIS=0` turns it off.

Checked on Mark (6c810ec6): MIIP5 (player 5 a Mii at 8 screens: the race shows the guest Mii on racer 5 with its
name tag "Player"), MIIP5X12 (players 1 and 5 Miis at 12 screens: loads and finishes), M8, MII8, MII12, SOLO12,
TEAM12, MBCHARS, MBBATTLE12 all pass. Not tested: choosing by hand with a pad (the test starts player 5 already
choosing), more than two Miis.

### Overnight additions (Dec 12, 2026)

- **The Mii's face on the card.** While a player 5-12 chooses or has picked a Mii, their card's picture shows the
  Mii's face (`ShowMiiFace`: the game's `LayoutUIControl::SetMiiPane` on the figure's picture pane, the store's
  48 px face, after the figure control's own update; moving off the Mii puts the figure back by itself). No 3D Mii
  figure yet (step 4 stays open: it needs the Mii head and two bodies per player banked with the model slots).
- **Battle and Coin Runners:** MIIP5B and MIIP5C (player 5 a Mii, battle / Coin Runners at 8 screens) pass on Mark.
- **Results:** MIIP5R passes; the results rows show player 5 as the Mii with its face and name. The end-of-cup award
  scene was not reached (a cup's last race), so it is not checked.

Checked on Mark (2aee6c6): MIIP5 (face on the card: picture `miiface-strip.png`), MIIP5R (results:
`miires-strip.png`), and on b86fc5d MIIP5B, MIIP5C. Pictures in the conductor's notes folder, `mii-audit`.
