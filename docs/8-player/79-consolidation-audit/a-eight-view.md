# Audit: the 8/12-player mod code (eight_view_*)

Read-only audit of `runtime/src/hle/eight_view_*.cpp`, `eight_view_*.h`, `eight_view/*.part.h`,
`mkw/guest_types.h`, `mkw/guest_addresses.h`, `mkw/guest_types_check.cpp`, `boot_race.cpp`, `boot_menu.cpp`,
`race_determinism.cpp` at HEAD f6ef17a1 (branch eight-player-split-screen). Nothing was edited, built or run.

How to read the labels:
- **[V]** verified: I read the code at the cited lines.
- **[S]** script-derived: counted or matched by a parser/regex I wrote over the sources (comments and strings
  stripped). Counts are right to within a few; individual hits were spot-checked, not all read.
- **[I]** inferred: follows from what I read but was not exercised (nothing was built or run).

Paths are relative to `D:\mariokart_8_player\Wiicompiled\runtime\src\hle\` unless they start with `runtime/`.
Fragment names are short: `screens` = `eight_view/screens.part.h`.

Size today [S]: 35 fragments, 20,493 lines. Race unit `eight_view_mode.cpp` (233 lines) + 24 fragments = about
14.9k lines. Menu unit `eight_view_menu.cpp` (280) + 11 fragments = about 5.8k lines. Standalone:
`eight_view_picks.cpp` 971, `eight_view_audio.cpp` 588, `eight_view_cpu_picks.cpp` 272, `eight_view_pads.cpp` 190,
`eight_view_layout.cpp` 139. (Doc 44 E1 says 33 fragments / 16,264 lines and "about 70 race globals"; README says
`kMaxLocals` is 8. All three are out of date: 35 / 20,493 / 225 globals, and `eight_view_counts.h:18` has
`kMaxLocals = 12`.)

---

## 0. The one fact that changes the Q4 plan: the runtime already unity-builds by hashed bucket

**[V]** `runtime/cmake/RuntimeLibrary.cmake:104-127` turns on `UNITY_BUILD ON, UNITY_BUILD_MODE GROUP` for the whole
runtime library and assigns every `src/**/*.cpp` to a group: four name-matched groups (`/hle/gx/`,
`network|socket|dns|dwc|ios`, `os_|system|memory|fiber|scheduler`, `debug|trace|prof`), otherwise
`runtime_<sha256(file name without extension)[0:4] % 8>`. Sources are picked up by
`file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS "src/*.cpp")` (`runtime/CMakeLists.txt:359`), and the library is an
OBJECT library (`runtime/cmake/PublicProducts.cmake:99`), so static hook registrars are never dropped by the linker.

**[S]** Recomputing the hash for today's files:

| Bucket | Files | Lines (.cpp only) | Mod files in it |
|---|---|---|---|
| runtime_0 | 17 | 10,393 | eight_view_picks |
| runtime_1 | 7 | 2,181 | boot_race |
| runtime_2 | 7 | 2,014 | boot_menu, eight_view_audio, eight_view_layout |
| runtime_4 | 13 | 7,380 | settings_overlay, race_determinism, guest_types_check |
| runtime_6 | 10 | 4,900 + 14.7k of fragments | eight_view_mode, eight_view_cpu_picks |
| runtime_7 | 15 | 5,303 + 5.5k of fragments | eight_view_menu, eight_view_pads, split_screen_experiment |

Consequences **[I]**:
1. "Edit one fragment and the whole unit rebuilds" is true, but the unit is the bucket: editing any fragment of the
   race unit recompiles about 19.6k lines (runtime_6), not 11k. Editing `settings_overlay.cpp` recompiles
   `race_determinism.cpp` with it.
2. Turning a fragment into `foo.cpp` does **not** give it its own translation unit. It lands in whichever bucket its
   name hashes to, next to unrelated files, and its anonymous-namespace names (`g_state`, `Enabled`, `Scenario`,
   `Rect`, `IsGuestPointer`, `Place`, `Bank`, ...) can collide with any other file in that bucket. Two new files that
   happen to share a bucket and both define `namespace { bool IsGuestPointer(uint32_t) }` fail to compile; rename a
   file and it can move buckets and start failing. This already constrains today's code: `IsGuestPointer` is defined
   in an anonymous namespace in both `eight_view_menu.cpp:65` and `eight_view_picks.cpp:208`, which only compiles
   because they hash to different buckets (7 and 0).
3. A file name containing `memory`, `system`, `os_`, `prof`, `trace`, `debug`, `ios`, `network` goes to a named
   group (e.g. `eight_view_pos_...` matches `os_`; `eight_view_profile` matches `prof`).

So step 0 of Q4 has to be a build-script change (conductor-owned): give the mod's sources explicit groups, e.g. a
rule `source_normalized MATCHES "/hle/eight_view" -> group "eight_view_race" / "eight_view_menu"` or
`SKIP_UNITY_BUILD_INCLUSION ON` for them. Without it the split is fragile and buys no rebuild-time win.

---

## 1. Structure

### 1.1 What goes where, in order [V]

Race unit, `eight_view_mode.cpp:206-229`:
race_table, screens, coin_matrix, detail_culling, hud, hud_layout, coin_stacks, tv_tower_rows, divider,
name_balloons, lakitu, audio_3d, wipe, audio_2d, items, heap_check, tv_director, tv_tower, results_music, pads,
reconnect, race_input, main_menu, per_race_state.

Menu unit, `eight_view_menu.cpp:270-280`:
menu_texts, menu_box_colours, menu_texts_bmg, menu_connect, menu_extra_players, menu_character_select, menu_models,
menu_kart_select, menu_drift_select, menu_team_select, menu_course_select.

None has an include guard; each starts with the same 4-line "Part of ... not a standalone header" banner.

### 1.2 Real dependency graph [S]

"Uses" = an identifier defined at namespace scope in fragment A appears in fragment B. "Forward" = used before its
definition in include order, so it needs a hand-written prototype.

Race unit (count of symbols used; **F** = forward reference):

| Fragment (lines) | Uses from earlier fragments | Forward uses | Exports (symbols / to how many fragments) |
|---|---|---|---|
| eight_view_mode.cpp (233) | - | screens 2 (MakeHudTune, g_hudTune), hud 1, main_menu 1 | 17 / 24 |
| race_table (264) | mode 5 | pads 2 (PadsForSpectators, PadSlotCount) | 17 / 15 |
| screens (1228) | mode 14, race_table 8 | detail_culling 7, reconnect 3, hud 2, pads 2, per_race_state 2, divider 1, wipe 1, heap_check 1, main_menu 1 | 33 / 17 |
| coin_matrix (557) | mode 5, race_table 1, screens 3 | detail_culling 1 (CoinPileOf) | 3 / 3 |
| detail_culling (2545) | mode 10, race_table 1, screens 4, coin_matrix 1 | audio_3d 1, items 2 | 28 / 10 |
| hud (943) | mode 3, screens 12, detail_culling 6 | hud_layout 2, tv_tower_rows 2, divider 1 | 42 / 14 |
| hud_layout (525) | mode 1, screens 5, hud 7 | - | 3 / 2 |
| coin_stacks (243) | mode 1, race_table 1, screens 5, coin_matrix 1, hud 7 | - | 1 / 1 |
| tv_tower_rows (445) | mode 1, screens 2, hud 22, hud_layout 1 | results_music 2 | 11 / 2 |
| divider (468) | mode 3, screens 9, detail_culling 6, hud 18 | main_menu 1 | 8 / 5 |
| name_balloons (391) | mode 4, race_table 4, screens 5, detail_culling 4, hud 6, divider 1 | - | 3 / 2 |
| lakitu (551) | mode 3, race_table 1, screens 1, detail_culling 3, hud 1 | tv_tower 1 | 4 / 7 |
| audio_3d (694) | mode 1, screens 1, lakitu 4 | - | 6 / 4 |
| wipe (592) | mode 3, race_table 1, screens 5, detail_culling 6, hud 4, divider 5, lakitu 4 | results_music 1 | 9 / 4 |
| audio_2d (214) | mode 1, race_table 1, screens 5, lakitu 3 | items 4 | 2 / 2 |
| items (483) | mode 3, race_table 1, lakitu 3, audio_3d 1, audio_2d 1 | - | 19 / 7 |
| heap_check (253) | mode 1, lakitu 3, audio_3d 2, audio_2d 1, items 2 | - | 2 / 2 |
| tv_director (924) | mode 3, race_table 1, screens 2, detail_culling 1, items 3 | - | 8 / 1 |
| tv_tower (482) | mode 4, race_table 1, screens 6, hud 2, tv_tower_rows 9, name_balloons 1, items 6, heap_check 1, tv_director 8 | - | 1 / 1 |
| results_music (591) | mode 6, race_table 9, lakitu 1, wipe 4 | - | 3 / 2 |
| pads (276) | mode 5, race_table 1, screens 1, hud 1 | main_menu 1 | 21 / 4 |
| reconnect (595) | mode 4, race_table 2, screens 1, hud 3, divider 2, wipe 2, pads 14 | main_menu 1 | 4 / 2 |
| race_input (666) | mode 2, race_table 1, detail_culling 1, hud 1, items 1, pads 12, reconnect 1 | - | 0 / 0 |
| main_menu (578) | mode 2 (g_menuPlayers, g_state) | - | 3 / 5 |
| per_race_state (69) | 10 fragments, 34 symbols | - | 2 / 1 |

Menu unit:

| Fragment (lines) | Uses from earlier | Forward uses | Exports |
|---|---|---|---|
| eight_view_menu.cpp (280) | - | character 1, models 2, drift 2 | 27 / 11 |
| menu_texts (973) | menu.cpp 18 | character, kart, drift, team, course: the five `EightViewMenuGrow*Group` (`menu_texts:90-97`) | 14 / 4 |
| menu_box_colours (176) | menu.cpp 5 | menu_connect 2 (both unused, see 4.1) | 1 / 1 |
| menu_texts_bmg (77) | menu.cpp 1, menu_texts 10 | - | 0 / 0 |
| menu_connect (155) | menu.cpp 4 | character 1, team 1 | 2 / 1 |
| menu_extra_players (353) | menu.cpp 2 | team 1 (PickSoundNote) | 19 / 5 |
| menu_character_select (1013) | menu.cpp 8, texts 2, box_colours 1, extra_players 15 | models 2, kart 1, drift 1, team 1 | 19 / 8 |
| menu_models (645) | menu.cpp 2, extra_players 1, character 3 | kart 1, team 2 | 13 / 6 |
| menu_kart_select (830) | menu.cpp 6, extra_players 16, character 7, models 10 | drift 1 | 10 / 7 |
| menu_drift_select (576) | menu.cpp 5, texts 1, extra_players 16, character 8, models 2, kart 6 | - | 7 / 6 |
| menu_team_select (788) | menu.cpp 7, texts 2, extra_players 19, character 15, models 4, kart 6, drift 1 | - | 6 / 5 |
| menu_course_select (330) | menu.cpp 3, character 2, models 4, kart 1, drift 4 | - | 1 / 1 |

Couplings that are accidents of where code landed, not of the design [V]:
- **Generic helpers live in topic fragments.** `SaveRegisters / RestoreRegisters / SavedRegs` are defined in
  `lakitu:35-47` and used by audio_3d, wipe, audio_2d, items, heap_check, per_race_state.
  `FindChildPane`, `ReadGuestString`, `kCtrlRootPane` are in `hud:31,155,279` and used by 6 fragments.
  `GrownBlocks` and the single `operator new` hook are in `audio_2d:33-84` and used by items.
  `RgbToHsv`, `CollectPanes` are in wipe and used by reconnect; `HudColourA`, `kExtraHudColours`,
  `EightViewSlotColours` are in divider and used by wipe, reconnect and four menu fragments plus picks.
- **State defined away from its owner.** The TV director's `g_tvSteps` and `g_tvPlayer` are defined in
  `items:480-481`; `g_spectatorLakituModels/Shadows/Visible` are defined in `detail_culling:1199-1201` and written
  only by lakitu; the GX state externs `g_viewportState / g_projectionVector / g_scissor*` are declared at the very
  end of `detail_culling:2540-2545` and used only by hud, divider and wipe; the 9-12 pick (`g_twelvePick`,
  `EightViewMenuTwelvePlayers`) lives in `main_menu` (last-but-one fragment) but is needed by
  `eight_view_mode.cpp:65`, `screens` and `pads`.
- **Dispatcher hooks.** A game function can be hooked once (no duplicate `REGISTER_NATIVE_*` address exists in
  `runtime/src` [S]), so one fragment's hook calls into the others by prototype: `OperatorNew_80229dcc`
  (`audio_2d:58-84`) calls five grow/allocated pairs in items, screens and `eight_view_audio.cpp`;
  `RaceScene_OnExit_805549b0` (`screens:639-651`) calls heap check, results rows, Deactivate, HUD, per-race reset;
  `LayoutUIControl_Draw_8063db84` (`wipe:529-590`) calls the menu unit before and after every control draw;
  `Page::InitControlGroup` (`menu_texts:90-97`) asks five pages in turn; `EightViewRaceTick` (`tv_tower:401`)
  drives heap check, HUD countdown and the TV director.

### 1.3 Self-contained vs tangled

Could be a normal `.cpp` + small header today with little risk (after section 0's build rule) [S, I]:

| Fragment | Why |
|---|---|
| main_menu | imports only `g_menuPlayers` and two reads of `g_state`; exports 3 functions |
| race_table | already has a public header; needs `State`, `Scenario()`, and two pad predicates |
| heap_check | exports 2 entry points; reads 5 other fragments' manager pointers only to label blocks (needs 5 getters) |
| tv_director (+ tv_tower, tv_tower_rows as one module) | tv_director exports to tv_tower only; the three export 2 functions to the rest (`EightViewTvEvent`, `ShowSpectatorFinish` reverse) |
| coin_matrix | exports 3; imports grid shape and `CoinPileOf` |
| hud_layout | exports 3 functions to hud and tv_tower_rows; pure solver over `HudControl` |
| menu_texts_bmg, menu_box_colours, menu_course_select | 0-1 exports each |
| audio_2d + audio_3d | export 8 symbols, mostly manager pointers for heap_check and per_race_state |

Tangled:
- **screens** (33 exports to 17 fragments, 11 forward prototypes, the only writer of `g_state`): it is four things
  in one file: switches and grid geometry (`:6-246`), activation (`:303-545`), Racedata/scene hooks (`:570-760`),
  camera table and per-screen object growth (`:777-1228`).
- **hud** (42 exports to 14 fragments): 19 globals, 7 of them written by tv_tower_rows too
  (`g_hud14Build/Page/Controls`, `g_hudBuildSlot`, `g_hudPage`, `g_hudControls`).
- **detail_culling** (2,545 lines, 37 globals, 30 hooks): five unrelated topics by its own section banners
  (`:8` driver detail, `:179` item parity, `:480` and `:593` culling, `:945` animation dice, `:1330` stale-view
  check and view batching, `:1972` shadows, `:2472` far karts) plus Boo/Lakitu/coin-pile model lists.
- **pads / reconnect / race_input**: one module in three files. reconnect uses 14 of pads' symbols, race_input 12;
  9 of pads' 12 globals are written from two or three of the files.
- **menu_extra_players / character / kart / drift / team**: the pages share page-state structs by name
  (`g_chars`, `g_kart`, `g_drift` are each written by `menu_team_select` too).

### 1.4 Shared mutable globals [S]

Namespace-scope non-const variables (function-local statics not counted):

| Unit | Globals | Read by more than one fragment | Written by more than one fragment |
|---|---|---|---|
| Race | 225 | 72 | 50 (25 of those only because `per_race_state` resets them) |
| Menu | 34 | 12 | 5 |
| picks / audio / pads / layout .cpp | about 55 | - | - |

Per fragment (race): detail_culling 37, tv_director 29, hud 19, main_menu 18, tv_tower 15, items 14, pads 12,
screens 11, audio_3d 11, wipe 9, tv_tower_rows 8, audio_2d 6, hud_layout 5, the rest 1-4 each.

`g_state` (`eight_view_mode.cpp:120-129`): 7 fields. Written only in screens (`:333` reset, `:360` assigned,
`:348` savedCupId, `:502` whole struct) [V]. Read 283 times in 24 fragments, mostly `g_state.active` (131) and
`g_state.screens` (106). It is effectively read-only outside screens already, which makes it the easiest thing to
put behind a `const State& EvState()` accessor.

Cross-fragment writers that matter (excluding per_race_state) [S, spot-checked V]:
- hud's build state written by tv_tower_rows: `g_hud14Build`, `g_hud14Page`, `g_hud14Controls`, `g_hudBuildSlot`,
  `g_hudPage`, `g_hudControls` (5 writes).
- `g_tvSteps`, `g_tvPlayer`: defined in items, written by tv_director and tv_tower.
- `g_captionSlide`, `g_countdownSteps` (hud) written by tv_tower.
- `g_spectatorRows`, `g_plainRow`, `g_humanRows` (wipe) written by results_music.
- `g_colourSlotOverride` (divider) written by name_balloons.
- pads' `g_extraPausePending`, `g_extraPausePad`, `g_extraStartHeld`, `g_extraPadUpdating`, `g_extraPadErr`,
  `g_madeLocalCount`, `g_pauseSlotPad`, `g_pauseMenuSeen`, `g_pauseWait` written by reconnect and/or race_input.
- `g_lastRaceTable` written by screens (`:318`) as well as race_table.
- Menu: `g_chars`, `g_kart`, `g_drift` written by menu_team_select; `g_connect` has 31 writes in menu_texts although
  it is declared in `eight_view_menu.cpp:114`.

### 1.5 Is per-race reset centralized? Partly [V]

`RaceScene_OnExit_805549b0` (`screens:639-651`) runs, in order: `EightViewHeapCheckAtExit`, `ClearResultRows`
(wipe:121), `Deactivate` (screens:313: `g_state`, `g_tvFirst`, race table, `ClearHudControls` at hud:939, which
calls `ResetDivider` divider:154), `ClearHud14` (hud:114), `ResetPerRaceState` (per_race_state:12-50).
`ResetPerRaceState` clears 25 globals from 6 fragments directly and calls `EightViewAudioReset`, `CoinMatrixReset`,
`ResetCoinPiles`, `ResetExtraCoinStacks`.

Not covered by that path:
- The TV director's 29 globals reset lazily, when `g_tvSteps == 0` at the next race's first step
  (`tv_director:870,900,907`; comment at `per_race_state:34-39` records that this already caused bug D1).
- tv_tower's board/story state (15 globals) and tv_tower_rows' control pointers (`g_towerBase`, `g_towerRows`,
  `g_captionRows`, `g_captionTitle`, `g_towerLive`) are overwritten when the next HUD is built
  (`tv_tower_rows:139-171, 342-348`), not cleared at exit.
- Guest pointers with no reset at scene exit that I could find [S]: `g_viewRoot` (detail_culling:1327),
  `g_viewScnMgrs` (:1626), `g_viewModels` (:1704), `g_ringUse` (:1458), `g_resultRowGroup` (results_music:16),
  `g_kartSoundsPlayer` (results_music:515), `g_budgetRaceMgr` (audio_3d:518), `g_spectatorLayer`
  (name_balloons:13), `g_cameraTables` (screens:800), `g_ctorHoldPoints` (detail_culling:224),
  `g_mem2ModelAllocator` (lakitu:119), `g_shadowGroundY/Known` (detail_culling:1986-1987). Each is re-set when its
  owner is next built or is validated before use, so this is a hygiene finding, not a claimed bug [I].
- By design: the spectator Lakitu holder and the 8-warning ItemWarningMgr are released by their destructor hooks
  (`per_race_state:9-10`), and `g_archiveKind` is kept on purpose (`per_race_state:48-49`).

The reset is spread over 7 functions in 6 fragments plus lazy resets, and `per_race_state` has to be the last
include because it names 34 symbols from 10 fragments. A split needs the opposite direction: each module
registers its own reset (see 2.3).

---

## 2. Proposed module division

Thirteen modules. Names are file stems under `runtime/src/hle/eight_view/` (drop the `.part.h` files as each lands).

### 2.1 Shared (both units)

**M1 `ev_util`** (new, about 250 lines; header mostly). What both units and picks/audio keep re-declaring:
- register save/restore: `SavedRegs`, `SaveRegisters`, `RestoreRegisters` (lakitu:35-55), a `GuestCall(ctx, entry,
  args...)` helper (section 3.4);
- guest text: `ReadGuestString` (hud:155), `PutGuestString` (eight_view_menu.cpp:199; drop `PutString`
  menu_kart_select:48);
- pane tools: `FindChildPane` (hud:279), `CollectPanes` (wipe:26), a `ForEachChildPane` for the six hand-written
  walks (section 3.5), on top of `mkw::ui::Pane` (guest_types.h:912);
- colour tools: `RgbToHsv`, `EightViewRetint`, `EightViewVtxColourOffset` (wipe:150-335), slot colours
  (divider:160-220);
- `ScratchVector` (eight_view_mode.cpp:187-201), `GrownBlocks` / grown-allocation registry (section 3.2);
- env switch helpers `EnvOff("X")`, `EnvOn("X")`, `EnvIs("X","v")` (section 3.6).
Interface: `ev_util.h`. Risk: low (pure moves; no hooks except the one `operator new` hook, which stays one hook).

**M2 `ev_api.h`** (new header, no code). The cross-file prototypes that are hand-copied today: 209 prototypes in
source files, 177 distinct, 21 declared in two or more files, 26 of them `PAD_HLE_*` (14 distinct) [S]. One header
for `PAD_HLE_*` (owned by `input/pad.cpp`), one for `EightView*`. Risk: none at run time; it turns a silent-UB
class (doc 44 E1) into a compile error. Do this first.

### 2.2 Race side

**M3 `ev_core`**: `State` and `const State& EvState()`, `Enabled`, `EnvOrSetting`, `RaceSetting`, `Scenario`,
`TeamsOn`, `IsLocalRacer`, `ModeSupported`; the race table (race_table whole); switches and counts
(`SixScreenSwitch`, `TwelveViewSwitch`, `TwelveBattleCapped`, `ScreensFor`, `TwelveGridScreens`, `PickSpectated`:
screens:10-50, 370-464); `Activate / Deactivate / AssignSpectatorScreens` (screens:313-545); the menu-pick counts
(`g_menuPlayers`, `g_twelvePick` and their getters, from eight_view_mode.cpp:62-116 and main_menu:76); the Racedata
and scene hooks (screens:570-720); the reset registry (2.3).
From: eight_view_mode.cpp, race_table, screens (about 45%), per_race_state.
Interface: `ev_core.h`: `EvState()`, `RaceTableLive()`, `ScreenRacerAt`, `IsTvScreen`, `HudSlots`, the
`With...Capped` scopes, `EvOnRaceExit(fn)`. Pure parts (`FlagsFor`, `BuildRaceTable` from a plain struct,
`ScreensFor`, `PickSpectated` over an array of types) become unit-testable, which is what doc 44 E1 asks for.
Risk: medium (the only writer of `g_state`; every other module includes it).

**M4 `ev_grid`**: `GridShape`, `kGrids`, `kWideGrids`, `GridFor`, `RaceGrid`, `CellAt`, `CellEdge`, `CellInLayer`,
`CellScale`, `ColumnSide`, `ColumnPan`, `Rect`, `ScissorToCell`, HUD tuning (`g_hudTune`), `CalcDimensions` hook,
the camera table (screens:57-246, 721-1000).
Interface: `ev_grid.h`. Pure functions of (screen count, window aspect): unit-testable. Risk: low-medium.

**M5 `ev_models`**: driver detail and item parity (detail_culling:8-440), animation dice (:945-1198), Boo, coin
piles, far karts (:1199-1326, 2384-2528).
**M6 `ev_culling`**: ClipInfo culling and cull-view (detail_culling:441-944), stale-view check, ring growth, view
batching (:1330-1971), shadows (:1972-2330).
Interface for both: a handful of functions (`SpectatorDistance`, `ClipPoolBase()`, `FlyoverPadSlot`,
`GrowDriverViewRings`, `PowSpectatorVisibility`-style callbacks). Risk: **high**: 30 hooks, the hottest per-frame
code, the SimDiff-sensitive part, and PGO-sensitive [I]. Do last, and as a pure file split first (no logic change).

**M7 `ev_hud`**: hud, hud_layout, coin_stacks, divider, name_balloons.
Interface: `HudControlsFor(page)`, `DrawSharedHud` entry, `HudForSpectators` (or its table replacement),
`EightViewSlotColours`. Risk: medium-high (19 + 5 + 4 + 4 + 3 globals; `DrawSharedHud` is 454 lines).

**M8 `ev_tv`**: tv_director, tv_tower, tv_tower_rows, plus `g_tvSteps / g_tvPlayer` from items:480-481 and
`TvEventType` from lakitu:479.
Interface: `EightViewRaceTick` part, `EightViewTvEvent`, `EightViewGetTvBoard`, `TowerRow / TowerCaptionRow` for
the HUD draw. Risk: low-medium (TV graphics are off by default, `tv_tower_rows:45-54`; the director runs).

**M9 `ev_race_objects`**: lakitu, items (POW, Blooper: items:1-251), coin_matrix, the per-screen object and route
array growth (screens:1029-1100), `AllocateDistanceScratch`.
Interface: visibility callbacks for `ModelDirector::UpdateVisibility`, manager getters for the heap check.
Risk: medium (heap growth: a wrong size is a heap overrun).

**M10 `ev_race_audio`**: audio_3d, audio_2d (minus `operator new`), the music/sound parts of results_music
(:380-591), and the existing `eight_view_audio.cpp` (same topic, already a `.cpp`).
Risk: medium.

**M11 `ev_results`**: wipe's results rows and recolouring (wipe:110-330), results_music's row hooks (:1-345),
awards (screens:594-629). The fall wipe itself (wipe:1-110, 400-590) can sit here or in `ev_hud`.
Risk: medium.

**M12 `ev_input`**: pads, reconnect, race_input, plus the existing `eight_view_pads.cpp`.
Interface: `EightViewPadDriven`, `EightViewAiDriven`, `EightViewRaceActive`, `EightViewAfterSectionPadUpdate`,
`EightViewUpdateExtraController`, `ClearExtraPads`, `MakeSpectatorsLocalAtBuild`, `RestoreRacerTypes`,
`PadsForSpectators`, `PadSlotCount`. Risk: medium (controller rules have their own test script).

**(debug)** heap_check and the test switches (items:253-480) fit a small `ev_debug` file or stay inside M9; I count
it with M9 to keep the number at 13.

### 2.3 Menu side

**M13a `ev_menu_core`**: eight_view_menu.cpp's helpers (`ExtraPlayers`, `ConnectExtras`, `SetPos`, notes), 
menu_extra_players, custom texts (menu_texts:1-260, menu_texts_bmg), and a shared **extra-page record** (3.1).
**M13b `ev_menu_connect`**: connect screen and routing (menu_texts:260-973), menu_connect, menu_box_colours,
main_menu (it is a menu page, it only sits in the race unit for `g_menuPlayers`).
**M13c `ev_menu_pages`**: character, kart, drift, team, course selects and menu_models (banks).
Risk: a/b low-medium; c medium (pages share `g_chars / g_kart / g_drift`; do it together with 3.1).

### 2.4 The two mechanisms a split needs

1. **Reset registry** instead of `per_race_state` naming everyone: `EvOnRaceExit(void (*)())` called from a
   static initializer in each module, run by `RaceScene_OnExit` in registration-independent order (the resets are
   independent clears [I]; heap check must stay first and stays an explicit call). This also pulls the lazy
   TV-director reset into the same place.
2. **Dispatcher hooks stay single**, with explicit calls through headers (simplest, same order as today), not a
   callback list: order inside `OperatorNew`, `RaceScene_OnExit` and `LayoutUIControl_Draw` is behaviour.

### 2.5 Order and risk per step

| Step | What | Risk | Check |
|---|---|---|---|
| 0 | CMake: explicit unity groups (or no unity) for `hle/eight_view*`; rename nothing yet | low; build-script change, conductor | full LocalBuild, M8 |
| 1 | M2 `ev_api.h`: delete the 209 hand-written prototypes in favour of headers | none at run time | compiles |
| 2 | Delete dead code (section 4.1) | low | M8, SOLO |
| 3 | M1 `ev_util`: move helpers, no logic change | low | M8, B8 |
| 4 | `main_menu` out of the race unit into the menu side; `g_menuPlayers / g_twelvePick` behind getters in M3 | low | SOLO, M12 |
| 5 | M3 `ev_core` + M4 `ev_grid`; `g_state` behind `EvState()`; reset registry | medium | full check set |
| 6 | M8 `ev_tv`, M12 `ev_input` (leaf-ish, own tests: M6TV/M8TV, Test-ControllerRules) | low-medium | those cases |
| 7 | M9, M10, M11 | medium | M8, B8, C8, M12 |
| 8 | M7 `ev_hud` | medium-high | Visual-Check |
| 9 | M13a-c menu, together with the shared page record | medium | SOLO, menu boot cases |
| 10 | M5/M6 detail_culling split | high | SimDiff, StaleView, timing |

Every step moves hooks between translation units. Project memory says hooks on dispatch-table functions need a
full LocalBuild; I have not checked whether moving an existing hook to another object file counts, so treat each
step as needing one [I]. The build is profile-guided (README), so a timing run after steps 8 and 10 is prudent [I].

---

## 3. Duplication

Line-exact copy-paste is small: only 19 runs of 6+ identical lines in the whole area (143 lines) [S]. The
duplication is structural: the same sequence re-typed with different names. Pairs below were read side by side.

### 3.1 The four "extra players pick here" pages [V]

Kart, drift and team (and partly character and course) each re-implement the same page record and life cycle:

| Piece | character | kart | drift | team | course |
|---|---|---|---|---|---|
| Page state struct (`page, building, grown, groupCount, strings, player[], baseBox[], next`) | `g_names`+`g_chars` :18-29, 403-409 | :31-40 | :28-36 | :40-50 | :17-26 |
| `EightViewMenuGrow*Group` (identical bodies but the count) | :339-347 | :686-694 | :310-318 | :628-636 | :135-150 |
| `All*Picked` (identical but the struct) | :791-799 | :200-207 | :157-164 | :187-194 | - |
| `EightViewMenuHold*Next` (same skeleton) | :932-944 | :697-705 | :322-334 | :640-652 | - |
| `*Strings` (operator new + N `PutString`) | - | :53-80 | :49-70 | :62-87 | - |
| `Build*Controls` prologue: check, save ctx, carve a loader off the stack, per player `NewObject` box, `Page::AddControl`, variant `"%uP"`, `ControlLoader::Load`, `ControlLoader::__dt`, `InitControlGroup` | - | :96-135 | :72-108 | :89-125 | :38-70 (shorter) |
| Two `PushButton` children per box (`NewObject`, `AddControl`, `PushButton::Load`) | - | - | :109-130 | :126-150 | - |
| `LayOut*Page` using `baseBox[p % 4]` and `EightViewLayoutTuningNow()` | :287-319 | :496-527 | :202-235 | :204-272 | :75-131 |
| OnInit hook: reset struct, read switch, set `building`, call game, build | :360-374 | :708-723 | :469-485 | :655-666 | macro :154-204 |
| OnActivate / AfterControlUpdate guards (`page == g_x.page && page != 0 && !EightViewPicksRoundActive()`) | :954-1001 | :727-770 | :489-533 | :704-738 | macro |

`menu_course_select` already shows the fix for the hooks: one macro pair `EIGHT_VIEW_COURSE_INIT / _LAYOUT` stamps
12 hooks for 4 pages (:154-204).

Proposal: one `ExtraPage` base record (`page, building, grown, groupCount, strings, next, slots[]`) with
`GrowGroup(ctx, perPlayer)`, `AllPicked()`, `HoldNext(ctx, kind, pageId)`, `BuildBoxes(ctx, strings, onBox)`,
`AllocStrings(ctx, {offset, text}...)`. `menu_texts:96-97` then loops over a table of pages instead of an `||` chain.
Estimated removable: about 250-300 lines of 4,200 in these five fragments, and the three page structs stop being
written from `menu_team_select` by name. Risk: medium (menus have fewer automated checks than races).

### 3.2 "Grow the manager's allocation while CreateInstance runs": five implementations [V]

| Where | State | Grow test | After |
|---|---|---|---|
| audio_2d:25-45, 86-113 (ItemWarningMgr) | `g_growItemWarningMgr`, `GrownBlocks g_itemWarningGrown` | inline in `OperatorNew` :59-62 | `Has(mgr)` |
| items:26-99 (PowMgr) | `g_growPowMgr`, `g_powGrown`, `g_powMgr8` | `GrowPowMgrAllocation` :56-62 | scan blocks for screen count :77-88 |
| items:150-250 (GessoMgr) | `g_growGessoMgr`, `g_gessoGrown`, `g_gessoMgr8` | `GrowGessoMgrAllocation` :209-215 | same scan :230-239 |
| screens:1059-1090 (per-screen object) | `g_perScreenObjArmed`, `g_perScreenObjGrown` | `GrowPerScreenObjAllocation` :1070 | fill :1078 |
| eight_view_audio.cpp:57-135 (trigger, echo, ambience managers) | `Grow g_grow` | `EightViewAudioGrowAllocation` :121 | `CreateGrown(ctx, from, to, create)` :98 |

`eight_view_audio.cpp:98` already has the general form (`CreateGrown`, with guard bytes); `Grow` there (:57-65)
and `GrownBlocks` (audio_2d:33-44) are the same struct twice. `OperatorNew_80229dcc` (audio_2d:58-84) tests five
flags on **every** guest `operator new`.
POW vs Blooper are the same code with the type swapped: `PowMgrGrownSize / PowScreenAt / RestorePowSpectatorBits /
GrowPowMgrAllocation / PowMgrAllocated / CreateInstance / PowSpectatorVisibility` (items:26-133) against the
Gesso set (items:150-251); the fuzzy matcher finds 17 consecutive equal lines once names are normalized.
Proposal: one `GrownAllocation { from, to, blocks }` slot armed by a scope (in M1), one template for the
"screens 4-11 model bit" pair. Estimated removable: about 110-130 lines. Risk: medium (sizes are heap safety);
the heap check switch (`MKW_GUEST_HEAP_CHECK`) is the test.

### 3.3 Hand-written prototypes [S, V]

209 prototypes in `.cpp`/`.part.h` files; 21 names declared in 2-4 places:
`EightViewMenuPlayers` x4 (eight_view_mode.cpp:64, eight_view_menu.cpp:34, eight_view_picks.cpp:42,
eight_view_cpu_picks.cpp:42); `PAD_HLE_SoloTesting` x4 (pads:6, eight_view_menu.cpp:45, boot_race.cpp:124,
race_determinism.cpp:346); `EightViewPicksRoundActive` x4 (reconnect:19, race_input:134,
menu_character_select:353 and :946, twice in one file); `EightViewMenuTwelvePlayers` x3; `FrameCaptureNamed` x3;
`PAD_HLE_SoloPlayer` x3; `PAD_HLE_ExtraStatus` x3; `PAD_HLE_TestPadsActive` x3; `PadsForSpectators` and
`PadSlotCount` x2 each (race_table:10-11 and screens:12-13); `AuroraGetSurfaceSize` x2; `GX__SetScissor_80173430`
x2; `ClearResultRows` x2; `ResetDivider` x2; `PAD_HLE_SoloPress`, `EightViewSlotColours`,
`PAD_HLE_SetExtraPadChoice`, `PAD_HLE_GetExtraPadIndex`, `EightViewPicksPlayers`,
`EightViewCpuPicksAfterExtraPicks` x2 each. Heaviest files: screens 25, eight_view_menu.cpp 25,
eight_view_picks.cpp 24, detail_culling 12, race_input 11.
Removable with M2: about 180 lines, and the forward-declaration comments that go with them.

### 3.4 Manual guest calls [S, V]

About 600 `ctx->gpr[N] = ...;` lines and 175 `MKW_GUEST_FUNC(...)` calls (plus 28 `InvokeIndirectCpu`), typed out
argument by argument, e.g. menu_kart_select:115-139 (five calls, 25 lines). Worst files: menu_kart_select 87
assignments, menu_character_select 64, menu_team_select 52, detail_culling 45, tv_tower_rows 36,
menu_drift_select 35. The same calls repeat: `operator new` `MKW_GUEST_FUNC(80229DCC)` 21 times,
`LayoutUIControl::SetMessage` `8063DDB4` 10, `Page::AddControl` `8060246C` 10, `UIControl::AddControl` 4,
`ControlLoader::__dt` 4. No call helper exists in `runtime/include` [S].
Two save/restore conventions sit side by side: `const CpuContext saved = *ctx; ... *ctx = saved;` (86 sites,
copies the whole context including FPRs) and `SaveRegisters / RestoreRegisters` (24 sites, GPRs + lr + cr). They
are not equivalent, so do not merge them blindly [I].
Proposal: `template <class... A> uint32_t GuestCall(CpuContext*, const GuestFunctions::Entry&, A... args)` keeping
the `MKW_GUEST_FUNC(xxxxxxxx)` text at the call site (guest_addresses.h:9-11 says a test reads those as text), plus
named wrappers for the top five (`GuestNew(ctx, size)`, `PageAddControl(...)`). Estimated removable: 250-350 lines.
Risk: low per site, but it is a wide mechanical sweep: run alone.

### 3.5 Pane and layout helpers [V]

- Child-list walk written six times: divider:20-35, hud:279-290 (`FindChildPane`), hud:696, hud:884,
  hud_layout:150, wipe:26-40 (`CollectPanes`); three bound the loop differently (64, 16, 32) and three test
  `node >= 0x80000000u` where the others use `IsGuestPointer`.
- Offsets redefined: root pane `0xBC` three times (`kCtrlRootPane` hud:31 and menu_box_colours:15, `kCtrlRoot`
  eight_view_menu.cpp:226); `kPaneScale = 0x44` twice (hud:33, eight_view_menu.cpp:227, the second one unused);
  `kPaneMaterial = 0x28` twice (wipe:133, menu_box_colours:16); `kControlPos = 0x4` twice (eight_view_menu.cpp:83,
  main_menu:125); `kPaneName = 0xBC` divider:17 against `mkw::ui::Pane::NameAddress()` (guest_types.h:912-921),
  which hud_layout:97 already uses.
- `PutGuestString` (eight_view_menu.cpp:199-203) and `PutString` (menu_kart_select:48-52): identical bodies.
- `IsGuestPointer` wrappers: `using mkw::IsGuestPointer` (eight_view_mode.cpp:171), a forwarding function
  (eight_view_menu.cpp:65-67, eight_view_picks.cpp:208-210), `IsRam` forwarding (boot_race.cpp:106), and a fourth
  with its own literal ranges, `IsRam` in eight_view_audio.cpp:47.
- `Ordinal` defined twice (tv_tower:29-33, menu_texts:52-57). `IsHumanRacer` twice with different meanings
  (tv_tower:160, boot_race.cpp:114).
- `TableCheck` and `TableCheckValue` (race_table:160-192): same body; the second is never called.
Estimated removable: about 80 lines; more important, one bounded walk instead of six.

### 3.6 Env switch readers [S, V]

107 `EnvSwitches::Get(` calls reading 86 distinct switches; 36 are the same 4-6 line static lambda
(`const char* v = Get("X"); return v != nullptr && std::strcmp(v, "0") == 0;`), e.g. detail_culling:19-22,
212-215, 496-499, 908-911, 966-969, 1561-1564; hud_layout:246-249, 253-256, 308-311; wipe:561-564;
race_input:42-45. Two sites call `Get` twice in one expression (menu_kart_select:713-714 and
menu_drift_select:472-473 with the same switch; menu_team_select:53-54).
Proposal: `EnvOff / EnvOn / EnvIs` one-liners in M1. Removable: about 120 lines.

### 3.7 Bank arithmetic [V]

`eight_view_counts.h:41-42` has `BankOf(screen)` / `BankSlot(screen)`; 16 call sites use them, while about 45 sites
write `i / kNativeLocals`, `i % kNativeLocals`, `& 3u` by hand (menu_kart_select:178-182, 263, 396-397, 436-437,
679; menu_team_select:169-172, 403-404, 433-434, 613; menu_character_select:106, 143, 494-495; menu_course_select:59-63,
210-216; menu_drift_select:137-141; audio_3d:45, 175, 182, 194, 385, 439; detail_culling:1100, 1143; wipe:570;
screens:565). There are two bank numberings: by screen (bank 0 = the game's own, `BankOf`) and by extra index
(bank 0 = players 5-8: `BankScope bank(i / kNativeLocals)` in the menus, `g_shadowSoundMgrs[i / kBankSize]`
audio_3d:45). `menu_models:539,582` converts between them by hand. Name the second one (`ExtraBankOf(i)`,
`ExtraBankSlot(i)`); no lines saved, but it removes a class of off-by-one-bank mistakes.

### 3.8 5-8 vs 9-12 "lend the game's slot for the call"

The same trick (write the extra racer into one of the game's 4/8 entries for the duration of a call, restore
after) is hand-written in wipe:558-578 (`lentRacer`), screens:985-1000 (`lent[]`), menu_connect:113-125 (`lent`
SectionPad slot id), race_input:37-68 (`ItemSoundBankScope`), lakitu (per-bank holder). All already use
`mkw::ScopedGuestWrite`, so this is a pattern, not removable duplication [V for the three cited, I for lakitu].

### 3.9 Total

Rough removable lines without behaviour change: prototypes 180, guest calls 250-350, env readers 120, menu page
record 250-300, grown allocations 110-130, pane/colour/string helpers 80, dead code 400-900 (section 4).
About 1,400-2,000 of 23,000.

---

## 4. Dead code and leftovers

### 4.1 Never referenced (comments stripped, whole `runtime/src` + `runtime/include` searched) [S, each V]

| Item | Where | Note |
|---|---|---|
| `kPlayerScreen`, `kPlayerType`, `PlayerEntry()` | eight_view_mode.cpp:53, 54, 143 | the comment at :51-52 says coin_matrix reads them raw; it no longer does |
| `TableCheckValue` | race_table:177-192 (16 lines) | duplicate of `TableCheck` |
| `EightViewScreenAt`, `EightViewScreenHas` | race_table:246-253, 263; declared eight_view_race_table.h:44, 47 | public API with no caller |
| `GridRow` | screens:180 | |
| `kTvMargin` | tv_director:19 | |
| `kTextInfoSize` | menu_connect:17 | |
| `ConnectBoxPlayerOf`, `PointSlot4AtGridFor` | menu_connect:145-146; prototypes menu_box_colours:142-143 | defined and declared, never called |
| `EightViewMenuBeforeControlDraw`, `EightViewMenuAfterControlDraw` | menu_connect:150-155 | empty bodies ("nothing to do for now"), yet called around **every** `LayoutUIControl::Draw` at wipe:533-536 |
| `ShowGridOnGlyph` | reconnect:87-101, marked `[[maybe_unused]]` | see next row |
| The swapped-glyph mechanism | reconnect:53-85 (`SwappedGlyph`, `g_swappedGlyph`, `RestoreSwappedGlyph`), :362-373 (`EightViewReconnectGlyphTick`, called each input update from race_input), calls at :376, :384 | only `ShowGridOnGlyph` ever fills `g_swappedGlyph`, and `g.page` is never assigned anywhere, so the restore and the tick can never do anything. About 60 lines. `CopyGlyph` (:67-73) is called only from `ShowGridOnGlyph` (:100), so it goes too [V]. The comment at reconnect:225-232 still describes it as live |
| unused local `settings` | tv_tower:165 | |
| `kPaneScale` | eight_view_menu.cpp:227 | hud has its own |
| `kLastRaceCourse`, `kPageConfirmPads` | boot_race.cpp:29, boot_menu.cpp:61 | |
| `KartString` / `DriftString` / `TeamString` type names | menu_kart_select:43, menu_drift_select:45, menu_team_select:58 | only the enumerators are used; harmless |

`(void)ctx;` on hook parameters (menu_drift_select:203, menu_kart_select:497, menu_texts:721, pads:226) and
`(void)cameras` (tv_director:193) are unused parameters kept for signatures.

### 4.2 Old paths kept behind a switch

- **The pick "round"** (a second pass through character / vehicle / drift for the extra players). By the code's own
  words it is "the older way" (eight_view_picks.cpp:305-306, 323-325). With defaults it cannot start: players 5-8
  pick on the shared pages unless `MKW_EIGHT_VIEW_SHARED_KARTS=0` (menu_kart_select:711-715,
  menu_drift_select:472-474, `EightViewMenuDriftShared` :338-340), and players 9-12 pick on the shared pages unless
  `MKW_TWELVE_PICK_ROUND=1` (eight_view_menu.cpp:122-129, eight_view_picks.cpp:297-303). What it keeps alive:
  `Round g_round` with 67 references and roughly 450 lines of eight_view_picks.cpp (:160-640, hooks :830-965),
  `SoloRoundPicks` (menu_extra_players:307-336), `EightViewMenuHideExtrasForRound / KeepExtrasHiddenInRound /
  HideExtrasControls` (menu_drift_select:541-576), and 26 `EightViewPicksRoundActive()` guards in 8 fragments.
  `MKW_EIGHT_VIEW_SHARED_KARTS` appears in no launcher script; `MKW_TWELVE_PICK_ROUND` only in a comment
  (Launcher/Pre-Playtest-Check.ps1:156) [S]. Reachability under defaults is [I] (read from the conditions, not
  run). Biggest single removal candidate, but it is a product decision (is the round still wanted as a fallback?).
- **Race table "step 0" compare harness.** race_table:4-7 still says "Nothing reads the table for decisions yet",
  which is false (`ScreenRacerAt`, `HudSlots`, `EightViewPadDriven`, results rows all read it).
  `MKW_EIGHT_VIEW_TABLECHECK` + `TableCheck` (race_table:155-176) is used at two sites only (screens:251, 261),
  which still answer from `g_state` and merely compare; no launcher script sets the switch [S]. Either finish the
  migration (answer from the table, delete the check) or delete the check.
- **Kill switches for settled fixes**: `MKW_WIPE_TWELVE_FIX=0` "the old way, for before/after pictures"
  (wipe:560-565); `MKW_EIGHT_VIEW_ITEM_PARITY=0` (detail_culling:208-216); `MKW_EIGHT_VIEW_CULL=0` "earlier
  behaviour, for comparison" (detail_culling:492-500); the "old method kept" fallback when the scratch word is not
  allocated (detail_culling:441-476, per_race_state:67). The first two are in no launcher script and no doc [S].
- **Layout alternatives that lost**: `MKW_EIGHT_VIEW_HUD_LAP_TOP`, `MKW_EIGHT_VIEW_HUD_ROW` (hud_layout:240-258,
  "tried Dec 9-10"), `MKW_TWELVE_TEN=3232` and its grid row (screens:60, 78, 379; "to compare; the user decides"),
  `MKW_LIGHT_ICONS=round` (reconnect:23-33, menu_connect:38; "the user preferred" square), the six note patterns of
  `MKW_EIGHT_VIEW_NOTES` chosen "by ear" (eight_view_menu.cpp:163-196), `MKW_EIGHT_VIEW_ALERT_SCALE` (divider:242).
- **Features off by default**: TV graphics (`MKW_EIGHT_VIEW_TV_GRAPHICS=1` to bring back; tv_tower_rows:45-61) keep
  tv_tower_rows (445 lines), most of tv_tower (482) and the tower part of `DrawSharedHud` (hud:442-470, 859-868)
  compiled but idle. Cull-view (`MKW_EIGHT_VIEW_CULL_VIEW=1`, "default off until timed", detail_culling:593-944,
  about 350 lines) and view batching (`MKW_VIEW_MATRIX_BATCH`, detail_culling:1678-1971) are measured by
  Launcher/Night-Timing.ps1, so they are live experiments, not leftovers.
- **Experiment switches**: seven `MKW_EXP_*` (items:273, 313, 337, 381, 396; wipe:50, 55; boot_race.cpp:200). Only
  `MKW_EXP_GIVE` and `MKW_EXP_BOOT_BIKES` are used by a launcher script [S].
- 57 of the 86 switches read in this area appear in no launcher script (checked `Launcher/*.ps1, *.psm1, *.json,
  *.txt`; test-case files elsewhere were not searched) [S]. Six appear in neither the scripts nor
  `docs/8-player/*.md`: `MKW_EIGHT_VIEW_ALERT_SCALE`, `MKW_EIGHT_VIEW_ITEM_PARITY`, `MKW_EIGHT_VIEW_TV_GRAPHICS`,
  `MKW_LIGHT_ICONS`, `MKW_TWELVE_LAKITU`, `MKW_WIPE_TWELVE_FIX`.

### 4.3 Not found

No `#if 0`, no `#ifdef`-ed-out blocks, no commented-out code blocks in the area [S: grep for `#if`, and a read of
the flagged files]. The leftovers are all live-compiled code behind run-time switches.

### 4.4 Stale comments and names

- Every fragment's banner says "as before the split on Dec 3, 2026" (35 copies).
- `eight_view_mode.cpp:1-8` describes the mode as "2 players get 4 screens, 3 or 4 players get 8", which `Enabled()`
  (:80-94) says is now test-only.
- Names with a baked-in 8: `g_powMgr8`, `g_gessoMgr8`, `g_itemWarningMgr8`, `ItemWarningMgrSize8`,
  `TriggerMgrSize8`, `EchoMgrSize8`, `InFiveToEightMenus`, `kEightLocals`; they hold 12 now.
- `eight_view_counts.h:26` comments `kExtraLocals` as "Players 5-8" (it is 8: players 5-12); :28-29 says 12 screens
  "only with the 12-screen test switch".
- Log texts still say "players 5-8" / "screens 5-8" in 12-player paths (items:85, audio_2d:99-100, screens:614).

---

## 5. Magic numbers

Counts per file [S] (hook registrations and `MKW_GUEST_FUNC/NEXT` excluded; those stay literal by design,
guest_addresses.h:8-12):

| File | `MKW_GADDR(hex)` inline | raw `0x80....` | `Memory::Read/Write` total | ...with an inline `+ literal` offset | `mkw::` typed uses |
|---|---|---|---|---|---|
| detail_culling | 4 | 3 | 163 | 85 | 164 |
| menu_kart_select | 10 | 0 | 73 | 51 | 1 |
| divider | 0 | 0 | 71 | 37 | 1 |
| audio_3d | 4 | 1 | 71 | 35 | 21 |
| heap_check | 0 | 0 | 45 | 30 | 0 |
| menu_character_select | 2 | 0 | 76 | 29 | 6 |
| menu_models | 2 | 0 | 47 | 27 | 1 |
| coin_matrix | 0 | 0 | 52 | 25 | 3 |
| reconnect | 0 | 2 | 35 | 24 | 13 |
| results_music | 1 | 1 | 40 | 23 | 11 |
| wipe | 4 | 0 | 48 | 21 | 3 |
| menu_team_select | 4 | 0 | 34 | 20 | 16 |
| main_menu | 0 | 0 | 49 | 18 | 0 |
| menu_course_select | 1 | 0 | 26 | 18 | 4 |
| eight_view_audio.cpp | 0 | 3 | 47 | 18 | 0 (6 `MKW_ADDR`) |
| race_input | 0 | 0 | 21 | 15 | 35 |
| boot_race.cpp | 0 | 0 | 20 | 11 | 24 |
| all 46 files | 57 | 17 | 1,182 | 572 | 704 |

- `mkw::addr` / `MKW_ADDR(...)` from guest_addresses.h is used 15 times in the whole area and **zero** times in the
  35 fragments; the fragments use `MKW_GADDR(hex)` 57 times instead. Repeats: `MKW_GADDR(80895CC0)` x5,
  `8081CD3C` x5, `809BD728` x3, `8062B828` (MultiKartBox ctor, as a constructor address for three different page
  boxes) x3.
- The typed layer is used unevenly: detail_culling 164 typed uses but still 85 raw offset reads; the menu
  fragments, hud, divider, coin_matrix, heap_check and main_menu are almost entirely raw.
- Worst examples [V]:
  - menu_kart_select:20-21: `kKartBoxSize = 372, kUpDownSize = 1480, kTextValueSize = 1140, kVehicleModelSize =
    388; kKartPageBoxes = 1984, kKartPageModels = 16244, kKartPageUnlock = 1944`, then bare `kp.text + 372`
    (:146), `Memory::Read8(ctx->gpr[3] + 372) & 3u` (:800), and the same `+ 372` in menu_course_select:261.
  - results_music:355-359: `Memory::Read8(actor + 0xE0)`, `Memory::Read32(actor + 0xDC)`, `Memory::Read8(b + 0x10)`
    with no names; :220 `Memory::Read8(raceMgr + 76) != 4`.
  - Race stage and page state as bare numbers: `RaceStage().Get() >= 4` (hud:662), `stage < 4`, `stage == 2 ||
    stage == 4` (tv_tower:64, 281, 369); `Memory::Read32(page + kPageState) == 4` five times in menu_texts (:637,
    726, 835, 922, 933) and `state == 4` reconnect:368, where menu_texts:726 also has `confirm + 12` beside
    `kPageEndRequested` (= 12) used at :835.
  - Message ids: `ctx->gpr[4] = 9502` (menu_connect:120), `2555 + (i & 3u)` (menu_character_select:891), `1205`
    (name_balloons:164), `kTeamBlueMessage = 3507` (named, good).
  - `0x10000u << s` (the ModelDirector screen bit) four times in items:48, 93, 170, 244 next to
    `mkw::ModelDirector::kScreenBitShift` used at screens:556.
  - `(ctx->gpr[1] - 0x300u) & ~0xFu` / `- 0x100u` stack carving, repeated in each `Build*Controls` and
    menu_connect:102-103 (`0x400`).
  - eight_view_audio.cpp:47 `IsRam` with literal MEM1/MEM2 ranges; hud:283, 696, 873, 884 and reconnect:211
    compare against `0x80000000u` instead of `IsGuestPointer`.

Literal player/racer counts that bypass eight_view_counts.h: my regex finds 143 comparisons or sizes with a bare
4, 8 or 12 [S]; most are legitimately something else (4 colour channels, 4 texels, word sizes, the game's 4-entry
arrays). The ones that are player or racer counts, about 35 [V for those listed]:
- `kPlayerCount = 12` is a private alias in eight_view_mode.cpp:55 (127 uses in 12 fragments) for
  `mkw::kRacerCount` (22 uses, including screens:534-535 and detail_culling in the same unit).
- Racer loops and arrays with a bare 12: detail_culling:1986-1987 (`std::array<float, 12>`), :2012, :2268 (`i <
  12`), :1375 (`racer <= 12`); results_music:251, 428; audio_3d:519; eight_view_audio.cpp:451, 521;
  menu_kart_select:25; boot_race.cpp:61; tv_tower:32.
- Player limits with a bare 4 or 8: **boot_race.cpp:149 `player >= 1 && player <= 8`** in
  `EightViewRacePlayerLocal` (the comment says "player 1-8"; with `kMaxLocals = 12` a solo tester cannot "drive as"
  player 9-12: looks like a missed spot from the 12-player pass, [I] as to whether it matters); boot_race.cpp:510
  (`soloPlayer <= 4`); pads:94 (`PAD_HLE_SoloPlayer() - 5`); menu_connect:28 (`player < 4 ... player - 3u`), :41,
  :44; main_menu:45, 103, 278 (4 extra buttons); eight_view_menu.cpp:172 (8 note steps, clamped at :195, so players
  9-12 all get step 7's note), :257-258 (`k % 4`, `k / 4` columns); items:413 (`r == 4`); screens:238-240
  (`cols == 4`, `& 3u`); race_table:164, 181; eight_view_pads.cpp:40, 133, 167; eight_view_picks.cpp:124.

---

## 6. Largest functions [S; line counts from brace matching]

Over about 150 lines:

| Lines | Function | File:line |
|---|---|---|
| 603 | `DirectTvCamera` | tv_director:253-855 |
| 454 | `DrawSharedHud` | hud:414-867 |
| 208 | `UpdateTvBoard` | tv_tower:173-380 |
| 188 | `ViewCheckAfterCalcView` | detail_culling:1736-1923 |
| 185 | `ClipInfoMgr_Update_80787774` | detail_culling:675-859 |
| 159 | `GuestTypesCompileCheck` | mkw/guest_types_check.cpp:78-236 (a list of accessor touches; fine) |
| 152 | `DrawShadowsWithScreenRemapped` | detail_culling:2140-2291 |
| 151 | `PowMgr_Update_807b22f8` | items:271-421 (mostly test switches inside a hook) |

100-150 lines: `RaceinfoPlayer_ct_80533ed8` 128 (race_input:231), `CreateSpectatorLakitus` 128 (lakitu:191),
`SolveCell` 127 (hud_layout:351), `MainLayout_Draw_805e9268` 123 (wipe:399),
`Audio_Engine3D_UpdateAmbientParam_806f6df4` 123 (audio_3d:342), `UpdateExtraCursors` 115
(menu_character_select:811), `CoinHudScanRoot` 112 (coin_matrix:338), `BuildKartControls` 103
(menu_kart_select:96), `CheckExpHeap` 102 (heap_check:61), `MainMenu_CreateControl_80850580` 101 (main_menu:221).

`DirectTvCamera` has clear seams already marked by its own comments [V]: act and closing stretch (:300-317),
movement sampling (:318-347), item uses (:348-419), overtakes (:420-450), lead changes (:451-469), storylines
(:470-491), candidates (:492-554), blue shell (:555-591), red shell (:592-652), the pack (:653-676), fallback
ladder (:677-706), arbitration (:741-828), logging (:829-855). It is fed by 29 file-scope globals, which is why it
was never split: the pieces need a `TvDirectorState` struct passed around. That struct also fixes its lazy reset
(1.5) and makes the scoring testable (doc 44 E1 names "director scoring").
`DrawSharedHud`: geometry setup (:416-472), per-control placement loop (:485-757, about 270 lines of
per-control-kind branches), per-cell draw (:758-858), tower (:859-867).

---

## 7. Over- and under-engineering

### 7.1 The same question answered by more than one mechanism [V]

**"Which racer is on screen N?"** Five ways:
1. `ScreenRacerAt(screen)` (race_table:237): 19 uses in 8 fragments. The documented one.
2. `EightViewRacerOnScreen(screen)` (race_table:254): same answer, public; 3 uses.
3. `g_state.spectated[screen - nativeScreens]` directly: screens x5, detail_culling:1 use, eight_view_mode.cpp
   `IsSpectated` (:174-181).
4. The game's `Settings().HudPlayerId(i)` read directly: lakitu, wipe, screens, boot_race.cpp (some are the
   deliberate "lend" writes).
5. `EightViewScreenAt` (public, never called).

**"What kind of screen / does it have a HUD?"** `IsTvScreen` (g_state + `g_tvFirst`, screens:247; 12 uses),
`RaceTableLive().At(s)->kind` (3), `RaceTableLive().Has(s, kEv...)` (7), `EightViewIsPlayerScreen` (screens:258,
g_state-based, with a TableCheck against the table), `HudSlots()` (table when live, else g_state: screens:268-274),
`TvRacer(table, racer)` (9 uses), `ExtraPlayerScreen(table, racer)` (6), and two functions for "players 5+ have
HUDs": `HudForSpectators()` (hud:141, from g_state: `screens > 4 && spectatedCount > 0`; 14 uses) and
`SpectatorHud(table)` (race_table:212, `screens > 4 && screens > nativeScreens`; 3 uses), which the comment at
race_table:211 calls "the old HudForSpectators". `g_tvFirst` (screens:246) duplicates `RaceTable::tvFirst`
(race_table:17) and is read directly in hud, tv_director, tv_tower, tv_tower_rows (15 reads).
`g_state.nativeScreens/screens` duplicate `RaceTable::nativeScreens/screens`.

**"Is this racer a human?"** `IsLocalRacer(r)` (scenario type; 6 uses), `scenario.Player(r).IsLocal()` inline (6),
`IsSpectated(r)` (g_state list; 6), `IsPlayerSpectated(r)` (table; results_music:350), `IsHumanRacer(r)` in
tv_tower:160-172 (loops `ScreenRacerAt` over `HudSlots()`), a different `IsHumanRacer(playerId)` in
boot_race.cpp:114 (`g_humanFirst && playerId == 0`), `EightViewPadDriven(r)` (pads:79), `EightViewAiDriven(r)`
(race_input:11), `EightViewRacerHas(r, kEvRaceWaits)`, `EightViewRacePlayerLocal(player)` (boot_race.cpp:147).

The race table (doc 38) was built to be the single answer and the migration stopped half way: decisions are split
between `g_state` + `g_tvFirst` and the table, with a compare harness between them. Finishing it (every predicate a
one-line table read; `g_state` shrinks to `active, assigned, savedCupId`; `g_tvFirst`, `IsSpectated`,
`HudForSpectators`, `TableCheck*` go) is the highest-value cleanup that is not a file move. Risk: medium;
`MKW_EIGHT_VIEW_TABLECHECK` exists precisely to prove equality first.

### 7.2 Where a table would replace branches [V]

- `Activate`'s screen-count ladder (screens:494-497) and TV-screen rule (:505-513) and `ScreensFor` /
  `TwelveGridScreens` (:370-403): a `{players -> screens, tvFrom}` table per (wide, six-switch) would replace four
  functions of nested conditions. `kGrids` (:73-90) is the good example already in the file.
- `ColumnPan` special-cases 4 columns with `kPan4` (screens:238-240) inside a general formula.
- `ConnectGridLook` (eight_view_menu.cpp:228-238) and `PlaceGrid`'s `rows == 3 ? ... : (row == 0 ? ... )`
  (:261): a two-row table.
- `GridGlyph` / `GridIconId` / `TwelveGridIcon` (reconnect:40-46, menu_connect:28-44): per-player icon source as
  arithmetic on magic glyph numbers; a 12-entry table is clearer and is what the comment at reconnect:36-39
  describes in words.
- `*Strings` (3.1): a `{offset, text}` table per page.
- `Racedata_IsAutoCameraSlot` etc. are fine.

### 7.3 Abstractions with one user, or half used

- `eight_view_race_table.h` public API: 5 functions, 2 never called (4.1), 3 with 1-3 callers; the struct is used
  through `RaceTableLive()` inside the unit instead.
- `Grow` / `CreateGrown` in eight_view_audio.cpp: the right abstraction, used by 3 of the 8 grown managers (3.2).
- `mkw::addr` (guest_addresses.h, 154 constants): not used by any fragment (section 5).
- `FilledArray` (eight_view_counts.h:47-56): 4 uses; fine.
- `TableCheckOn` + two `TableCheck` call sites: a harness for a migration that is not proceeding.
- `NotePattern` with six named patterns and a switch (eight_view_menu.cpp:163-196) to pick one array of 8 numbers.
- `EightViewMenuBeforeControlDraw / AfterControlDraw`: an extension point with no extension, on a hot path.
- `kBankedScreens`, `kExtraScreens`, `kMenuExtraLocals`, `kEightLocals` (eight_view_counts.h): four names for
  "8-ish" with comments explaining why each is not the others; `main_menu:47` has a `static_assert` that two
  differences both equal 4. Worth one pass to see which survive once battle and Coin Runners go to 12.

### 7.4 Under-engineered

- No guest-call helper (3.4): 600 register assignments by hand.
- 225 file-scope globals in the race unit with no owner struct per topic; tv_director (29) and hud (19) most
  need a state struct.
- Reset by enumeration in a file that must be included last (1.5).
- Test-only code inside production hooks: `PowMgr_Update_807b22f8` (items:271-421) is 151 lines of which the hook's
  own job is a few; the rest is `MKW_EXP_*` / `MKW_TEST_*` injection. `TestSwitchSteps` (items:257-265) is reset in
  per_race_state. Moving the test injectors into one `ev_test_switches` file would shrink items by about 200 lines
  and make "what is test-only" obvious.
- Logging: 312 of 338 `RT_LOGF` calls pass the newline as `%c` with `10` (e.g. screens:527-528) while a few use
  `\n` in the same file (screens:478, 514). Harmless; one convention would do.
- 31 `static bool s_logged` one-shot flags; a `LogOnce` helper would do.

---

## 8. Notes on the other files in scope

- `mkw/guest_types.h` (1,316 lines, 60 view classes) is sound: bounds-checked index accessors, scoped writes
  (:195-260), `IsGuestPointer` (:65). Its `Pane`, `UIControl`, `ControlGroup` views (:912-990) cover the fields the
  HUD and menu fragments still read raw. The header itself needs no restructuring; the gap is adoption.
- `mkw/guest_types_check.cpp`: static asserts plus a never-called 159-line function whose job is to compile every
  accessor; fine as is.
- `boot_race.cpp` (541; fork changed +417/-48), `boot_menu.cpp` (385, fork-new), `race_determinism.cpp` (848,
  fork-new): standalone, typed-layer users, no function over 100 lines. They share an 8-line include block and
  redeclare `PAD_HLE_SoloTesting / SoloPlayer` (3.3). `boot_race.cpp` reaches into the race unit through
  `EightViewPadDriven`, `EightViewAiDriven`, `EightViewAfterSectionPadUpdate`, `EightViewSpectatorsFinished`
  prototypes (:153-154 and others), which M2 would put in a header.
- `eight_view_picks.cpp` is the fourth-largest file and half of it is the round (4.2).
- `eight_view_layout.cpp/.h` and `eight_view_pads.cpp/.h` are already what the fragments should become: a small
  header, an anonymous namespace, no shared globals.

---

## 9. Ranked by benefit / risk

1. **Shared headers for the 209 hand-written prototypes** (M2). No run-time risk; removes a silent-UB class.
2. **CMake unity grouping for the mod's files** (section 0). Precondition for Q4; without it new `.cpp` files
   collide or do not speed up rebuilds.
3. **Delete verified dead code** (4.1): about 130 lines, including two empty functions called on every control draw
   and the unreachable swapped-glyph tick.
4. **`ev_util`**: registers, pane walk, strings, colours, env switch helpers, one grown-allocation registry
   (3.2, 3.5, 3.6): about 300 lines gone, six pane walks become one.
5. **Finish the race-table migration** (7.1): one answer for "who is on screen N / is it a player"; removes
   `g_tvFirst`, `IsSpectated`, `HudForSpectators`, `TableCheck*`.
6. **Decide the pick round** (4.2): if retired, about 450-550 lines and 26 guards go.
7. **`GuestCall` helper** (3.4): 250-350 lines, mechanical, run alone.
8. **Extract the leaf modules** in the order of 2.5: main_menu, core + grid, tv, input.
9. **One `ExtraPage` record for the menu pages** (3.1): 250-300 lines; do with the menu split.
10. **Split detail_culling and break up `DirectTvCamera` / `DrawSharedHud`** (section 6): biggest readability win,
    highest risk; last.
