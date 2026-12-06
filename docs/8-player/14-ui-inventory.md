# 14. UI for 8 players: inventory and design (Nov 30, 2026)

Part of the [8-player research notes](README.md). The game's UI (sections, pages, the race HUD, the
pause, results and next-race menus, the player-select menus) was written for at most 4 local
players, and its menus for at most 5 "menu players" (4 + the extra-controller slot). The 8-view
mode reached screens 5–8 one control at a time. This note lists every place the UI keeps per-player
or per-slot state, what the 8-player code covers today, and a design in the shape of the audio one
([10](10-audio-inventory.md)): **grow** a 4-entry structure to 8 where the game sizes it from a count,
**bank** (a second copy of the 4-player state, swapped in) where the size is fixed.

Addresses are USA unless marked PAL (hook names in `eight_view_mode.cpp` carry the PAL address).
"Verified" means read in the translated code; "inferred" means a reading of names, offsets or
neighbouring code, not yet confirmed. Line numbers refer to the working tree of Nov 30, 2026.

## How the UI picks its player count

Three counts drive almost everything:

| Count | Where | Read by | 8-player value today |
|---|---|---|---|
| Race local count | race scenario `+6` (Racedata `+38`) | `RaceHUD::GetLocalPlayerCount` (`0x8083523C`), `InitActions`, `InitCtrlRaceBase`, `BeforeControlUpdate`, `RaceMenu::OnActivate`, `VSPause::GetButtonsBRCTRName`, `CtrlRaceResult::FillName` (verified) | 4; raised to 8 only while the HUD is built and while the name balloons update (`WithHudLocalsRaised`, :1450) |
| Menu local count | `SectionParams +292` (`SectionMgr +0x98`), read by the global `GetLocalPlayerCount` (`0x8083B9B0`) | every select page (`CharacterSelect`, `MultiKartSelect`, `MultiDriftSelect`, `MultiTeamSelect`, `MiiSelect`, `VSTeamsView`), `RegisterPad`/`ConfirmPads`, `Menu::IsMultiplayer`, `Menu::AreAllPlayersActive`, `ModelRenderer`, `RaceMenu::OnButtonClick`, ~70 callers (verified) | 4 (the 5–8 buttons click as 4P) |
| Section pad mask | `SectionPad +0x58`, 5 slots of 16 bytes at `+4` (`SectionMgr +52`) | `ManipulatorManager::GetControllerHolder` (`0x805D4338`: player *i* reads slot *i*'s holder), the reconnect page (verified) | slots 0–3; slot 4 borrowed by a pad 5–8 for the pause menu or the reconnect screen (`EightViewAfterSectionPadUpdate`, :4419) |

And one array: `hudPlayerIds` (`u8[4]` at Racedata `+0xB84`, readers inline `GetPlayerIdOfLocalPlayer`
`0x8052D428`) maps a HUD slot to a racer. Slots 4–7 read `settings.cupId` (`+0xB88`), which the
8-view mode overwrites with racers 5–8 for the race ([09](09-audit.md) A5). **The whole HUD for
players 5–8 depends on that overlap** (see "Readers of hudPlayerIds" below).

## Inventory

### Race HUD (`Pages::RaceHUD` / `VSMultiHUD`): structures sized from the local count

These grow to 8 already, because the HUD is built with the count raised (verified in
`RaceHUD::InitCtrlRaceBase` `0x80836230`):

| Structure | Where | Size rule | Slots 4–7 today |
|---|---|---|---|
| Per-player controls (`CtrlRaceRankNum`, `CtrlRaceLap`, `CtrlRaceItemWindow`) | `Page::AddControl` per slot | loop over the count | **Covered**: built for 8, variant names rewritten to slot 0–3's (`snprintf` hook :1863), own slot `+0x190` kept |
| Count (3-2-1-GO / FINISH!) controls | page `+0x58` (`+88`), `new[]` of count × 2 × 408 B | count × 2 | Built for 8, but never started (see the flags below) |
| `RaceBalloons` managers | page `+0x1D4` (`+468`), `new[]` of count × 196 B, `RaceBalloons::Init` per slot | count | **Covered**: 8 |
| Name balloon controls | page `+0x1D0` (`+464`), `new[]` of `GetCtrlRaceNameBalloonCount` × 392 B; control *i* serves slot *i* mod count (`divw`) | vtable count | **Covered**: 16 (`VSMultiHUD_GetCtrlRaceNameBalloonCount`, :2160) |
| Menu player mask of the HUD page | page `+128` `PageManipulatorManager`, mask `(1 << count) − 1` (`InitActions` `0x80834BD4`) | count | Pads 5–8 have no slot: pause is injected (`RaceHUD_BeforeControlUpdate`, :4753) |

### Race HUD: fixed 4-entry state

| Structure | Where | Indexed by slot in | Slots 4–7 today |
|---|---|---|---|
| Countdown/FINISH flags | page `+96`, **one byte per slot, 4 bytes** (next field `+100`, a u32, then `+104`; inferred: focused-player state of `ChangeFocusedPlayer`) | `BeforeControlUpdate` (`0x8083525C`): per slot, starts the countdown, sets message 1205/1206 and fades in the count control on finish; loop bound is the real count (verified) | **Not reached.** Spectator cells borrow slot 0–3's countdown until GO (`drawBorrowedCountdown`, :1703); FINISH! is replayed by `ShowSpectatorFinish` (:2236). Raising the count during `BeforeControlUpdate` would write flags 4–7 over `+100..+103` |
| Per-player layers | `RendererRaceUIScreen::Draw` maps screen 0–3 to layers 2–5, anything else to 2 (verified, note 01) | screen | **Covered**: screens 4–7 draw layers 6–9 (`Section_Draw`, :2327) |
| Shared-layer quadrant positions | layout variants `CtrlRace<Name>_4_<0..3>` (Race.szs) | slot | **Covered** by placement at draw time (`DrawSharedHud`, :1573); constants set by eye (09 B7, C) |
| Item window frame colour | baked into the variant `CtrlRaceItemWindow_4_N` | slot | **Not covered**: slots 4–7 show the borrowed slot's frame. The highlights `hilight_curr` / `hilight_next` are coloured by `HudSlotColorEnable` (verified: `CtrlRaceItemWindow::Init` passes those pane names), so they already get slots 4–7's colours |
| Divider | `partition_line` control, one `+` | — | **Covered**: drawn twice more (:1973) |

### Readers of `hudPlayerIds[slot]` in the UI (all verified by a scan for `+2948` reads)

Every per-player HUD control finds its racer this way, so each one reads `cupId`'s bytes for slots 4–7:

| Reader | What it does | Slots 4–7 |
|---|---|---|
| `CtrlRaceBase::GetPlayerId` (`0x807E2F4C`) | racer of a control; used by ~20 controls: `CtrlRaceLap::Init/OnUpdate`, `CtrlRaceRankNum::Init/OnUpdate/Load/IsInactive`, `CtrlRaceItemWindow::OnUpdate/IsInactive/HasStarted`, `CtrlRace2DMapCharacter::CalculatePosition`, battle and ghost controls | works through the cupId overlap |
| `CtrlRaceBase::HudSlotColorEnable` (`0x807E2674`) | colours named panes with `GetHudSlotIdColor(slot)`; team colours when the racer has a team | works; called by item window, lap, rank, time, score `Init` |
| `RaceBalloons::Init/Update/OnItemObjTargeting`, `CtrlRaceItemBalloon::OnUpdate` | name balloons and incoming-item alerts | works through the overlap |
| `RaceHUD::HasPlayerRaceEnded` (`0x80835844`) | "has slot *n*'s racer finished" | works through the overlap |
| `RaceHUD::BeforeControlUpdate`, `RaceHUD::OnInit` | per-slot countdown/finish (bound: real count), ghost data for slot 0 | slots 4–7 not reached |
| `CtrlRaceTime::InitSelf/GetPlayerId`, `TTLeaderboard`, `BattleLeaderboardUpdate::FillRows`, `GPVSLeaderboardUpdate::Func_0x6c` (license VS-win tallies, slots 0–1), `WWLeaderboardUpdate` helper `0x8083A6DC` | time trial, battle, save statistics, online | not used in local VS, or slot 0–1 only |

Consequence: fixing A5 by "stop writing past the array" (09) would silently break every row above for
slots 4–7, and the reads are inlined, so they cannot be redirected with one hook.

### Colours

| Source | Entries | Slots 4–7 / menu player 5 |
|---|---|---|
| `ControlManipulator::GetHudSlotIdColor` (`0x805D596C`): table USA `0x8088FD18`, 24 B per entry; slots 0–3 → entries 0–3, anything else → entry 4 (verified) | 5 | **Covered** for race callers by the hook (:2031), only while 8-view is active and `screens == 8` |
| `ControlManipulator::GetHudSlotIdColorSingle` (`0x805D5A04`): loops the **5** menu players of the control's `ControlsManipulatorManager`, then reads the table **directly**, not through `GetHudSlotIdColor` (verified) | 5 | **Not covered**: the 8-view hook doesn't reach it. Menu player 5 (a pad 5–8 in the pause menu) gets entry 4, the neutral default. Callers: `PushButton`, `NumericEditBox`, `RadioButtonControl`, `SheetSelectButton`, `TabControl::OptionButton`, `UpDownControl` `::Update` |
| Results rows: brlan animations 0–3 players, 4 plain, 5–6 teams | 7 | **Covered** by remap + recolour (`CtrlRaceResult_Fill` :4040, `_SetHighlight` :4067, `RecolourResultRow` (wipe.part.h), `kExtraHudColours` (divider.part.h); see [11](11-player-colours.md)) |
| Minimap icon: `CtrlRace2DMapCharacter::InitSelf` colours by `Racedata::GetHudSlotId(racer)` = scenario player `+5` (the screen) (verified) | — | **Covered**: racers 5–8 have screens 4–7 |
| Name balloon: `CtrlRaceNameBalloon::UpdateInfo` colours local racers only | — | **Covered per call**: type forced local, colour slot overridden (:2204) |

### Results flow (VS, local multiplayer)

| Step | Page / function | Player-count dependence | 8-player today |
|---|---|---|---|
| Race end | `GMDataVS::CanRaceEnd` (`0x8053150C`) | waits for local racers | **Covered**: also waits for racers 5–8 (boot_race.cpp :388) |
| HUD → next page | `RaceHUD::GetNextPage` returns page `+68`, set by `HasRaceEnded` (verified) | — | — |
| Race results | `GPVSLeaderboardUpdate` (`FillRows` `0x8085A1C8`), rows `CtrlRaceResult` (12) | `Fill` gives local players (type 0) the moving highlight and the colour of their screen | **Covered** per call (type forced local, animation 4–7 → 0, recoloured) |
| Total standings | `GPVSLeaderboardTotal::FillRows` (`0x8085A458`), highlight through `0x807EB6FC` | same | **Covered** per call |
| Which page follows | `GPVSLeaderboardUpdate::GetNextPage` (`0x8085A2E4`) chooses page 48 or 50 **by section id** (36–39 vs others); `GPVSLeaderboardTotal::GetNextPage` 68/32/34 by section (verified) | section, not count | Not count-driven; the "team-battle score screen" bug (06) is therefore more likely a section choice than a count (inferred) |
| Names on rows | `CtrlRaceResult::FillName` (`0x807EACCC`): Mii from `SectionParams +392` (MiiGroup) **by racer index**; reads the race local count (verified) | racer index | Fine for racers 5–8 (inferred: they show their character name, as CPUs) |
| Next Race / Quit | `Pages::VSRaceEnd` (a `RaceMenu`): layout `AfterMenuVS` or `AfterMenuVSLast` (`IsFinalRace`), `GetButtonCount` 2 or 1 (verified) | menu mask = race local count | Pads 1–4 only. There is no "change character" in this menu; players 5–8 can only change picks by quitting to the menus |
| Team totals | `TeamVSLeaderboardTotal` (`0x8083ACC0`) | teams | Not looked at for 8 players: racers 5–8 have no team picked (see menus) |

### Pause menu

| Item | Where | 8-player today |
|---|---|---|
| Who may pause | HUD page manipulator mask `(1 << count) − 1` over SectionPad slots (`InitActions`, verified) | Pads 5–8 injected as menu player 5 (`RaceHUD_BeforeControlUpdate`, :4753) |
| Pause page | `Pages::VSPause`, 2 buttons, layout `PauseMenuVSMulti` (count > 1) or `PauseMenuVS` (verified) | — |
| Pause menu players | `RaceMenu::OnActivate` (`0x80837F9C`): mask `(1 << count) − 1` and the pauser's cursor (page `+68`) into the `ControlsManipulatorManager` at page `+284` (verified) | Count read as 5 for a pause from pad 5–8 (`RaceMenu_OnActivate`, :4786); slot 4 borrowed while the menu is up |
| Menu players per page | `ControlsManipulatorManager::__ct` (`0x805D5ED4`): **5** player blocks of 92 B at `+84`, inline (verified) | Hard limit of 5: cannot grow without moving every page's inline manager |
| Cursor colour of menu player 5 | `GetHudSlotIdColorSingle` → table entry 4 | Default colour (cosmetic) |
| Expiry of a pause request | 3 input updates | 09 B8, open |

### Player-select menus (how 5–8 get their picks)

| Item | Where | Size | 8-player today |
|---|---|---|---|
| Player count buttons | `MainMenu::CreateControl` / `OnButtonClick` | ids 1–3 (+ 8–11 added) | **Covered**: 5–8 buttons, click as 4P, `g_menuPlayers` (:78, :5324) |
| Join screen | `RegisterPad` / `ConfirmPads`, count from `SectionParams +292` | 4 | 4 players register; pads 5–8 are taken from the runtime (F10), not joined |
| Per-player select controls | `CharacterSelect::OnInit` (`0x80822AFC`): `new[]` count × 376 B at `+2320`, × 392 B at `+2324`; `MultiKartSelect` × 388 B; `MultiDriftSelect` × 372 B / × 384 B (verified) | count | Would grow, but layouts (`CtrlMenuCharacterSelect` cursors, kart model slots) exist for 1–4 only (inferred) |
| Inline per-player page fields | `CharacterSelect +2292 + p × 4` (4 × u32, the count follows at `+2308`) (verified) | **4** | A count of 8 would overwrite the count field |
| Picks | `SectionParams +300 + p × 4` character (written by `OnButtonDriverClick`, verified); `+340` Mii (MiiSelect), `+356` drift (MultiDriftSelect), `+372` team (MultiTeamSelect) (writes verified; 4 entries each inferred from the 16-byte spacing) | **4** | **Not covered.** Players 5–8 race whatever character and kart the game gives CPU racers 5–8 (inferred: the game's CPU fill; no runtime code touches their picks), no Mii, no team, automatic drift by default |
| Team assignment | `MultiTeamSelect::AssignCPUTeams` (`0x80857600`), `VSTeamsView::AssignTeams` | players + CPUs | Racers 5–8 get CPU teams (inferred) |

### Menus: who controls what

`ManipulatorManager::GetControllerHolder` reads SectionPad slot *i* for menu player *i* (verified),
and every page has at most 5 menu players (`ControlsManipulatorManager`, verified). So a pad 5–8 can
take part in a menu only by holding SectionPad slot 4, which is what the pause and reconnect code do.

## What the current approach costs

1. **Grow by raising the count for one call** (HUD build, balloon update): sound, because the game
   sizes those arrays from the count. Limited by the one inline array (`+96` flags) that doesn't grow.
2. **Per-call fakes** (type local around `NameBalloon::UpdateInfo`, `2DMapCharacter::CalculatePosition`,
   `CtrlRaceResult::Fill`; colour slot override; animation 4–7 → 0; count 5 around `RaceMenu::OnActivate`).
   Each new UI symptom needs one more.
3. **The cupId overlap** is load-bearing for the whole HUD of players 5–8 (table above), but every
   other reader of `cupId` in the race scene needs a save/restore wrapper.

## Proposed design

### 1. Race HUD: keep growing, stop faking

- **One role state, set once.** In pads mode racers 5–8 are already made local (scenario `+0x10 = 0`,
  kart bits) after the race is built. Keep that for the whole race scene (and restore at exit, as
  `RestoreRacerTypes` does) for spectated CPUs too, i.e. "local for the UI" is a race-long fact,
  not a per-call one. Then the three type swaps (balloon, minimap, results `Fill`) can go: the
  game's own code sees local racers with screens 4–7.
- **Racer index = screen.** With the default spectate rule (first CPUs in racer order) the racers on
  screens 4–7 are racers 4–7, so the game's colour lookups by racer index and by screen agree, and
  `g_colourSlotOverride` is unnecessary. Make that a rule for pads mode (`MKW_EIGHT_VIEW_SPECTATE`
  only for spectator testing).
- **hudPlayerIds: accept 8 entries for the race scene.** The compiled HUD can only read slots 4–7 at
  `+0xB88..+0xB8B`, so the overlap *is* the grown array. Treat `cupId` as the displaced field: list
  its readers during the race scene once (A5's search, extended to the results pages) and wrap
  those, instead of the reverse. Write the 8 entries once at race build, restore `cupId` at scene
  exit (already done).
- **Countdown/FINISH: a bank of 4 flags.** The only fixed per-slot state in `BeforeControlUpdate` is
  page `+96..+99`. A second 4-byte copy for slots 4–7 plus a pass that swaps it in with
  `hudPlayerIds[0..3]` ↔ `[4..7]` and the count controls pointer `+88` advanced by 4 × 2 × 408 would
  let the game start and finish slots 4–7 itself. `BeforeControlUpdate` does more than this loop
  (pause, ghost, tallies), so it can't simply run twice; until the loop is isolated, keep the
  borrowed countdown and `ShowSpectatorFinish` (they already work per slot).
- **Item frame colour:** recolour the frame pane at draw like the results rows (same rules), or add
  `HudSlotColorEnable` on the frame for slots 4–7 at `CtrlRaceItemWindow::Init`.

### 2. Menus during a race: one bank of one (menu player 5)

The 5-player menu limit is inline in every page and can't grow. Make SectionPad slot 4 the bank for
pads 5–8 in all race menus, not only the pause:

- slot 4 holds whichever pad 5–8 last pressed a button (holder, ids, mask bit), from race start to race
  end (it is free in a local race; the borrow code exists);
- every race menu's mask includes bit 4: run `RaceMenu::OnActivate` (pause and `VSRaceEnd`) with the
  count read as 5 when 8-player is on, not only for a pause from pad 5–8;
- menu player 5's cursor colour: answer `GetHudSlotIdColorSingle` for player 4 with a neutral
  "players 5–8" colour, or the colour of the pad holding the slot.

### 3. Player select: a second round with banked picks

Players 5–8 need characters, karts and drift types. The select pages are fixed at 4 (inline fields,
layouts, `SectionParams` arrays), so run them a second time as a bank:

1. After players 1–4 finish the drift select (before the course select), save bank 0: `SectionParams`
   `+292` (count), `+300` characters, `+340` Miis, `+356` drift, `+372` teams (and the kart array
   next to the characters, to locate), and SectionPad slots 0–3.
2. Swap in bank 1: SectionPad slots 0–3 hold pads 5–8's holders (the extra `RealControllerHolder`s,
   made at menu time instead of race time), count = N − 4, picks cleared.
3. Let the game run `CharacterSelect` → `MultiKartSelect` → `MultiDriftSelect` again (page change
   through the game's own next-page mechanism; the page titles could say "Players 5–8").
4. Store bank 1's picks, restore bank 0, and write bank 1's picks into menu-scenario racers 4..N−1
   (character, kart, drift; the scenario has 12 entries, so they fit). Racers 4..N−1 are then the
   ones the 8-view mode makes local, which keeps racer index = screen.

The same bank answers the team select (teams for racers 4–7) if team VS is wanted later.

### Costs and risks

- `BeforeControlUpdate`'s per-slot loop is inlined with other work: banking it needs either a hook on
  a smaller callee or keeping the borrow.
- The second select round needs page-flow hooks (`GetNextPage` of `MultiDriftSelect`, back button
  from the second round, the 3D model renderer reading `SectionParams +292`), and its SectionPad swap
  must be undone on every exit path (back to the main menu, disconnect pages).
- Pads 5–8 need controller holders outside races (today they're made in `RaceinfoPlayer::__ct`).
- Hooks on page methods are reached through generated indirect dispatch (e.g. `RaceMenu::OnActivate`
  needed `LocalBuild.ps1`); boot-test every build.

### Guard while building it

Before raising any count for a whole function, fill page `+100..+103` of the HUD (after the flags),
`CharacterSelect +2308` and the byte after `ControlsManipulatorManager`'s 5th block with a pattern
and report changes, as proposed for audio.

## Open questions

- Which page is 50 (multiplayer VS results follow-up) and where the team score panel of 06 comes
  from: log the section id and page ids at race end on the menu route.
- Exact offset of the kart array in `SectionParams` (next to `+300`) and where the game copies
  `SectionParams` picks into the menu scenario (one function to hook for step 3.4).
- Where the CPU racers' characters and karts are chosen (the game's CPU fill) for racers 4–7.
- Readers of `cupId` (`+0xB88`) during the race and results scenes: the A5 list, so the overlap can
  be made permanent for the race scene.
- `GetHudSlotIdColorSingle`'s index source (`+120` of the control) and whether a 5th-player colour can
  be answered there without touching the table.
