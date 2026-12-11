# 38. One race screen table

**Status, checked Dec 10, 2026 (doc 79):** Partly built: steps 0-5 are done, 6 is started, 7 and 8 are open (see the Progress section at the end; the table is `eight_view/race_table.part.h`). "Nothing here is built yet" below was true on Dec 5.

Design note, Dec 5, 2026. Nothing here is built yet. Line numbers are from the working tree of Dec 5
(`eight-player-split-screen`, uncommitted edits included); `name_balloons.part.h` was being edited while this was
written, so its numbers may move by a few lines.

The question "which racer is on screen N, and what kind of screen is it" is answered in about fifteen places with
seven different definitions. This note lists them (1), lists the game's 4-entry tables the mod grows or caps (2),
proposes one per-race table that answers every one of those questions (3), gives a migration order with a headless
test per step (4), and explains the `0x55440002` read (5).

Terms used below: **native screens** are screens `0 .. nativeScreens-1`, the ones `Racedata::InitRace` set up
(`g_state.nativeScreens` = the scenario's screen count before `Activate`, 2-4). **Spectator index** `i` is the index into
`g_state.spectated`; that racer is on screen `nativeScreens + i`. **Bank index** is `screen - 4` (the index into the
mod's own 4-entry tables for screens 4-7). These three numbers are equal only when `nativeScreens == 4`.

---

## 1. Inventory

### 1a. The definitions (sources of truth)

| # | Definition | Where | What it really answers | Lifetime / when it changes |
|---|---|---|---|---|
| D1 | `g_state.spectated[]`, `spectatedCount`, `nativeScreens`, `screens` | `eight_view_mode.cpp:118-127`, filled in `Activate` `screens.part.h:263-279` | racers on screens `nativeScreens..` in order, **TV racer included** | set in `Activate`, cleared in `Deactivate` (`screens.part.h:144`) |
| D2 | `IsSpectated(racer)` | `eight_view_mode.cpp:175` | racer is in D1 (**TV racer included**) | as D1 |
| D3 | `IsLocalRacer(racer)` | `eight_view_mode.cpp:167` | scenario `PlayerType == 0` **read live** | changes during the race: pads racers become local in `MakeSpectatorsLocalAtBuild` (`reconnect.part.h:363-383`), go back in `RestoreRacerTypes` (`reconnect.part.h:486`); temporarily flipped by `ScopedGuestWrite`s in `RaceScene_OnEnter` (`screens.part.h:496-500`, spectated → local), `AI_RaceTables_Add` (`reconnect.part.h:452`, local → CPU), balloons/minimap/results (`name_balloons.part.h:91,195`, `results_music.part.h:107`). Same racer, different answer depending on the call stack |
| D4 | `g_tvFirst`, `IsTvScreen`, `IsTvIndex`, `IsTvRacer` | `screens.part.h:63-82`; set `screens.part.h:281-287` = `nativeScreens + PadSlotCount()` | TV screens are `[g_tvFirst, screens)` | as D1; `g_lastRaceTvFirst` kept after the race |
| D5 | `EightViewIsPlayerScreen(screen)` | `screens.part.h:71` | `active && screen < screens && !IsTvScreen` | **true for spectated CPUs** (no-pads mode) and for screen 3 of a 3-local race |
| D6 | `HudSlots()` | `screens.part.h:84` | `min(g_tvFirst, nativeScreens + spectatedCount)`: assumes HUD slot == screen and TV screens last | as D1 |
| D7 | `HudForSpectators()` | `hud.part.h:86` | `screens > 4 && spectatedCount > 0` | **false in a 2-local race** (4 screens, 2 spectated) |
| D8 | `EightViewScreenCount()` | `name_balloons.part.h:149` | `g_state.screens` or 0 | returns **4** in a 2-local race; the comments at `eight_view_audio.cpp:38` and `name_balloons.part.h:147` say "6 or 8 / 8" |
| D9 | raw `hudPlayerIds[screen]` (racedata `+0xB84`, scenario settings `+0x1C`) | see 1b | the racer the game's camera was built for | `[4..7]` valid only between `AssignSpectatorScreens` (`screens.part.h:153-169`) and `Deactivate`; **`[4..7]` read as the cup id** inside `Kart_Manager_ct` (`screens.part.h:481`) and `HandleRaceFinish` (`screens.part.h:385`); in a 6-screen race `[6..7]` **are always cup id bytes** |
| D10 | racer `+0x5` screen field (`ScenarioPlayer::Screen`) | set `screens.part.h:162`, hidden `screens.part.h:479`, `results_music.part.h:86`, reset `screens.part.h:138` | the screen the game thinks the racer owns | −1 during `Kart::Manager::__ct`; −1 for the AI-table fill ("reads -1 again by the time the AI tables are filled", `reconnect.part.h:397`); −1 after the race |
| D11 | `g_madeLocal[]` | `pads.part.h:48`, filled `reconnect.part.h:372-377` | racers made local at build (spectator index `< PadSlotCount()`, so **not** the TV racer) | `Activate` → `RestoreRacerTypes` |
| D12 | `g_extraPads[i]` | `pads.part.h:34`, built `race_input.part.h:113-202` | pad slot `i` == spectator index `i` (`race_input.part.h:129-134`) | per race; flyover build uses a *different* index (D15) |
| D13 | "human" = real controller holder vtable | `race_determinism.cpp:507-516` | who drives the kart **now** (pad or AI holder) | per tick |
| D14 | `WillBeSpectated(racer)` | `detail_culling.part.h:44-64` | prediction before `Activate`: `PickSpectated(ScreensFor(locals) - locals, screensSet=false)` | archive load, flyover |
| D15 | `FlyoverPadSlot(racer)` | `detail_culling.part.h:68-90` | pad slot = predicted index (D14) | flyover scene |

`Activate` calls `ScreensFor(screens)` (`screens.part.h:265`, the parameter is named `locals`), D14/D15 call
`ScreensFor(locals)`. They agree for 2 and 4 local players and disagree for 3 (see 1c, X9).

### 1b. Every consumer

"Def" is the definition from 1a it relies on. "Can disagree" names a concrete case.

**Screen setup and cameras (`screens.part.h`)**

| Where | Asks | Def | Can disagree |
|---|---|---|---|
| `Activate` `:248-309` | builds D1, D4; screen count; TV range | — | TV range from `PadSlotCount()` (menu pick, not frozen with `RaceSetting`) while `spectatedCount` comes from `ScreensFor` |
| `AssignSpectatorScreens` `:153-169` | writes D10 and D9 `[nativeScreens+i]` | D1 | writes `hudPlayerIds[4..7]` over the cup id (09-audit A5) |
| `Racedata_IsAutoCameraSlot` `:394-407` | chase camera for `nativeScreens <= s < screens`, not TV | D1 + D4 | a 3-local race's screen 3 is below `nativeScreens` (4) → keeps the game's automatic camera on one CPU, with no rotation (the game's 3P rotation is off because the count is 8, doc 21) |
| `Kart_Manager_ct` `:464-484` | hides D10/D9 for spectated | D1 | — |
| `RaceScene_OnEnter` `:490-502` | spectated racers typed local for archive choice | D1 (TV included) | TV racer loads the hi-detail archive like a player (intended? not stated) |
| `Kart_BRRESHandle_ct` `:536-546` | `!IsLocalRacer || IsSpectated` | D3 + D2 | D3 reads the live type: during `Kart::Manager::__ct` pads racers are local, others CPU; the `||` hides the difference |
| `DriverController_Load` `:515-528` | global count vs `g_state.screens` | D1 | — |

**Culling (`detail_culling.part.h`)**

| Where | Asks | Def | Can disagree |
|---|---|---|---|
| `FullDetailDriver` `:34`, `ArchiveMgr_LoadKartArchive` `:93`, `DriverMgr_IsPlayerComputer` `:115` | spectated | D2, D14 | 3-local race: D14 predicts 5 racers including the one the game gives screen 3 (X9) |
| `ClipInfoMgr_Update` `:267-428` | shifted pass over cameras `4..7`, `cameraCount >= g_state.screens` | D1 | **always 4 slots**, while the audio pass over the same camera array uses `screens - 4` (`audio_3d.part.h:144,182`). 6 screens: reads cameras 6 and 7 (section 5) |
| same, `:341`, `:347-351` | spectator karts "`nativeScreens + k < 4` skip" | D1 by spectator index | uses spectator index, then `spectators = screens - 4` (bank count) |
| `ObjFIB_PerScreen` `:644` | `screen >= 4` → `& 3` | screen | — |
| `Obj_BTeresa_ct` `:675-692` | count local karts | D3 | Boo group `g` is the `g`-th local **kart in racer order**, assumed = screen `g`. With `MKW_EIGHT_VIEW_SPECTATE=front` or a list, racer order ≠ screen order and a Boo appears on the wrong screen |

**HUD, balloons, colours (`hud`, `tv_tower_rows`, `name_balloons`, `divider`, `wipe`)**

| Where | Asks | Def | Can disagree |
|---|---|---|---|
| `WithHudLocalsRaised` `hud.part.h:113-134` | local count := `HudSlots()` | D6 | 3-local race: HUD built for slot 3 (a CPU), which the game never builds |
| `QuadrantOf` `hud.part.h:89` | layout quadrant | `nativeScreens` | — |
| DrawSharedHud loop `hud.part.h:628-645` | per screen, skip TV; borrowed countdown for `screen >= nativeScreens` | D4, D1 | — |
| `snprintf_80011938` `tv_tower_rows.part.h:368-405` | count `== HudSlots()` → native; slot `>= nativeScreens` remapped | D6 | a variant whose count happens to equal `HudSlots()` but isn't the player count is rewritten too |
| `TowerWanted` `tv_tower_rows.part.h:58` | TV exists | D4 + D7 | — |
| `VSMultiHUD/BattleMultiHUD_GetCtrlRaceNameBalloonCount` `name_balloons.part.h:21-39` | `== nativeScreens` → `2 * HudSlots()` | D6 | — |
| `CtrlRaceNameBalloon_UpdateInfo` `name_balloons.part.h:76-96` | spectated, not TV → colour slot = screen | D1 + D4 | needs `g_hudPage` (so D7); the minimap hook below doesn't → 2-local race: minimap cones coloured for spectated CPUs, balloons plain |
| `ShowSpectatorFinish` `:106-145` | spectated not TV, slot = `nativeScreens + i` | D1 + D4 | — |
| `EightViewSpectatorsFinished` `:160-178` (read by `boot_race.cpp:444-460`) | race waits for spectated, not TV | D1 + D4 | race also waits for **spectated CPUs** (no-pads mode), and in a 2-local race (no HUD for them) |
| `CtrlRace2DMapCharacter_CalculatePosition` `:184-198` | spectated not TV → typed local | D1 + D4 | ignores D7 (see UpdateInfo) |
| `RendererRaceUIScreen_Draw` `:215-228` | **`screen >= 4`** (not `nativeScreens`) | screen | 2-local race: spectator screens 2-3 draw the game's way; consistent only because D7 is false there |
| `TargetSpectatorBalloons` `:288-370` | slots `4 .. HudSlots()`, racer = raw `+0xB84 + slot`, distance `g_spectatorDistance[clip][slot-4]` | D6, D9, bank | assumes slot = screen = bank+4; 3-local or 2-local races give no slots (loop starts at 4) |
| `ControlManipulator_GetHudSlotIdColor` `divider.part.h:132-147` | slot 4-7 → extra colours | screens > 4 | — |
| `WipeControl_OnUpdate` `wipe.part.h:58-65` (test switch) | raw `+0xB84 + screen`, `screen < 8` | D9 | 6-screen: screen 6/7 never occur here; safe by luck |
| wipe redraw `wipe.part.h:419-440` | spectator screens with the same quadrant, skip TV | D1, D4 | — |

**Lakitu (`lakitu.part.h`)**

| Where | Asks | Def | Can disagree |
|---|---|---|---|
| `CreateSpectatorLakitus` `:66-76` | racer = `HudPlayerId(screen)`; local iff `screen >= 4 && !TV` | D9, D4 | uses `>= 4`; `WithSpectatorKartsLocal` (`:111-128`) uses `>= nativeScreens`. 3-local race: comment says a spectator is on screen 3, but `Activate` sets `nativeScreens` = 4 there (the game's 4th screen is a CPU it picked), so screen 3 gets no Lakitu either way. Unverified on a real 3-controller race (09-audit A1) |
| `LakituManager_ToggleVisible` `:202-214` | `HudPlayerId(screen) == racer`, `screen - 4 < 4` | D9 | — |

**Audio (`audio_3d`, `audio_2d`, `results_music`, `race_input`, `items`, `eight_view_audio.cpp`)**

| Where | Asks | Def | Can disagree |
|---|---|---|---|
| `Audio_RaceMgr_UpdatePlayerMatrix` `audio_3d.part.h:130-198` | extra listeners = `screens - 4` | D1 | TV screen gets a listener (intended: you hear the TV) |
| `FullListenerSet` `audio_3d.part.h:252` | 8-listener mixing | count | — |
| ambient voice fold `audio_3d.part.h:342-365` | per screen, pan by column | count | — |
| `ItemWarningMgr_Init` `audio_2d.part.h:77-83` | warning count := `g_state.screens` | D1 | **TV screen gets an item warning** for its CPU (`hudPlayerIds[tv]`); the TV fix of Dec 5 didn't cover it |
| `Audio_RSARPlayer_PlaySound` `audio_2d.part.h:124-157` | pan by column, `screen < screens` | count | — |
| `EnterItemSoundBank` `race_input.part.h:36-51` | racer's **`+0x5`** in 4..7 | D10 | TV racer is banked too, then dropped by `eight_view_audio.cpp:452` (two places must agree) |
| `RaceRsarPlayer_RequestItemSound` `eight_view_audio.cpp:442-469` | `EightViewIsPlayerScreen`, then raw `+0xB84 + screen` | D5, D9 | fixed Dec 5 for TV; still reads the guest array |
| `RaceMgr_UpdateLocalPlayerParams` `eight_view_audio.cpp:375-414` | screens 4-7 with D5, raw `+0xB84` | D5, D9 | music leader includes **spectated CPUs** in no-pads mode (D5 calls them players) |
| `CreateGrown` `eight_view_audio.cpp:86`, `Ambience_Update` `:346` | `EightViewScreenCount() > 4`; `max(count,5)` | D8 | — |
| `SpectatedKartStatus` `results_music.part.h:156-177` (Star/Mega/squish music) | spectated not TV | D1 + D4 | includes spectated CPUs |
| `IsPlayerSpectated` / `SetNonLocalVolumeAndPriority` `results_music.part.h:214-241` | spectated not TV | D1 + D4 | — |
| `KeepAudioPlayersRacing` `items.part.h:398-414` | local racers count | D3 | — |

**Results (`results_music.part.h`)**

| Where | Asks | Def | Can disagree |
|---|---|---|---|
| `ResultsStateScope` `:19-44` | swaps the whole `g_state` and `g_tvFirst` back in after the race | D1, D4 | every hook below the swapped call sees `g_state.active` true on a race that no longer exists |
| `CtrlRaceResult_Fill` `:90-115` | `IsTvRacer` first, then `IsSpectated` | D4, D2 | three predicates for one row (next two lines) |
| `CtrlRaceResult_SetHighlight` `:121-133` | `IsSpectated && !IsTvRacer` | D2, D4 | |
| `NoteResultRow` `:47-73` | spectated non-TV → slot `nativeScreens + i`; else `IsLocalRacer` → `+0x5` | D1, D4, D3, D10 | after the race D3 and D10 read the restored scenario (`RestoreRacerTypes`, `Deactivate`), during the race the flipped one |
| `AnimationGroup_SetAnimation` `:137-145` | row animation 4-7 → 0-3 | screen | **players 5-8's rows use players 1-4's colours** (yellow/blue/red/green), while their balloons, minimap and HUD use `kExtraHudColours` (purple/brown/teal/silver, `divider.part.h:109-114`): the "results rows coloured differently" bug |

**Pads and local status (`pads`, `race_input`, `reconnect`)**

| Where | Asks | Def | Can disagree |
|---|---|---|---|
| `PadsForSpectators` `pads.part.h:55`, `PadSlotCount` `:63` | pads on; how many | setting / menu pick | `PadSlotCount()` is 4 with `MKW_EIGHT_VIEW_PADS=1` and no pick: in a 2-local race pads 5-6 drive screens 3-4, labelled "player 5/6's pad" (`race_input.part.h:200`) |
| `EightViewPadDriven` `pads.part.h:71-84` (`boot_race.cpp:128-136`) | spectator index `< 4` with a holder | D1, D12 | — |
| `EightViewAiDriven` `race_input.part.h:11-21` (`boot_race.cpp:375-386`) | pad racer with no pad | D12 | — |
| `RaceinfoPlayer_ct` `race_input.part.h:113-202` | slot = spectator index, `< PadSlotCount()`; flyover: D15 | D1, D15 | **flyover slot ≠ race slot** in a 3-local race (X9) |
| `RaceinfoPlayer_EndRace` `race_input.part.h:91-108` | holder match | D12 | — |
| `MakeSpectatorsLocalAtBuild` `reconnect.part.h:363-383` | spectator index `< PadSlotCount()` | D1 | — |
| `AiSeesAsCpu` `reconnect.part.h:399-418`, `AI_RaceTables_Add` `:439-460` | D3 local **and** in D11 | D3, D11 | — |
| `race_determinism.cpp:507-516` | real holder vtable | D13 | a pads racer with no pad, or `MKW_EIGHT_VIEW_PADS_CPU=1`, is "not human" here but local in D3 and a player in D5 (correct for recording; just a different question) |

**TV (`tv_director`, `tv_tower`, `settings_overlay.cpp`)**

| Where | Asks | Def | Can disagree |
|---|---|---|---|
| `WriteTvRacer` `tv_director.part.h:194-202`, `RotateTvCamera` `:840-...` | screens `[g_tvFirst, screens)`; `players = HudSlots()` | D4, D6 | — |
| `IsHumanRacer` `tv_tower.part.h:162-173`, `playerOf` `:199-206` | racer in raw `hudPlayerIds[0 .. HudSlots())`; **player number = hud slot + 1** | D9, D6 | in a 3-local race the CPU on screen 3 would be "P4"; in no-pads mode spectated CPUs are "P5-P8" |
| `UpdateTvBoard` `tv_tower.part.h:174-...` → `EightViewGetTvBoard` → `settings_overlay.cpp:2596-2610` | board rows `player` | as above | overlay only draws, no decision of its own |
| Test switches `items.part.h:262-266, 295-299` | raw `+0xB84 + (screen-1)` for screen 1-8 | D9 | `MKW_EXP_THUNDER_SCREEN=7` in a 6-screen race reads a cup id byte as the racer |

### 1c. The disagreements, concretely

| # | Case | Definitions that disagree | Effect | Status |
|---|---|---|---|---|
| X1 | TV CPU counted as a player in audio | D5 (fixed) vs `ItemWarningMgr_Init` (D1) | music leader, Star/Mega, engine volume, roulette fixed Dec 5; **item warnings still set up for the TV screen** | partly open |
| X2 | 6-screen race reads the cup id as racers | D9 `[6..7]` | `eight_view_audio.cpp:394,463` fixed by D5; test switches still can | partly open |
| X3 | Screens 5-8 never got the red-shell icon | game loop over local count (4) vs D6 | hand-written pass `name_balloons.part.h:288` | fixed by hand; any other per-slot `RaceHUD` loop over `+38` is still unhooked (no inventory exists) |
| X4 | Results rows coloured differently | `AnimationGroup` remap (screen − 4) vs `kExtraHudColours` | players 5-8: yellow/blue/red/green rows, purple/brown/teal/silver HUD | open |
| X5 | Results after the race | `ResultsStateScope` swaps `g_state` | any hook in the call tree acts on a dead race; `WithScreenCountCapped` would write the live scenario's screen count | works today, fragile |
| X6 | Spectated CPU vs player (no-pads mode, or `MKW_EIGHT_VIEW_SIX=0` with 5-7 players) | D5 says player; D3 says CPU | race waits for those CPUs, music follows them, balloons/results coloured as players 5-8 | by design so far, never written down |
| X7 | `screen >= 4` vs `screen >= nativeScreens` | `RendererRaceUIScreen_Draw`, `CreateSpectatorLakitus`, `EnterItemSoundBank`, `TargetSpectatorBalloons` vs `IsAutoCameraSlot`, `WithSpectatorKartsLocal`, `snprintf`, `ShowSpectatorFinish` | 2-local race (`nativeScreens` 2): spectator screens 2-3 get a chase camera and a pad but no HUD, no FINISH!, no targeting, while the minimap colours them | open |
| X8 | 3-local race, screen 3 | the game gives screen 3 to a CPU before `Activate`; D5/D6 call it a player screen | HUD controls built for it, `IsPlayerScreen(3)` true, automatic camera on one CPU forever. Not run yet | open, unverified |
| X9 | Prediction vs race | D14/D15 use `ScreensFor(locals)` with `screensSet=false`; `Activate` uses `ScreensFor(screens)` with `screensSet=true` | 3-local race: 5 predicted (including the game's screen-3 CPU) vs 4 spectated; pad 5 drives a different racer in the flyover than in the race | open |
| X10 | Boo groups | kart order vs screen order | Boo on the wrong spectator screen with `MKW_EIGHT_VIEW_SPECTATE` | test-only today |
| X11 | Culling pass slot count | `ClipInfoMgr_Update` 4 vs audio `screens - 4` | reads cameras 6-7 in a 6-screen race (section 5) | open |

---

## 2. The game's 4-entry tables and loops

| Game table / loop | Native size | How the mod handles screens 5-8 today | Risk |
|---|---|---|---|
| **Local count**, Racedata `+38` (scenario `+0x6`) | 1-4 | Kept at `InitRace`'s value. Raised to `HudSlots()` by `WithHudLocalsRaised` (`hud.part.h:113`) around `GetCtrlRaceBaseCount`, `InitCtrlRaceBase` (`tv_tower_rows.part.h:331,346`) and `UpdateRaceBalloons` (`name_balloons.part.h:47`); raised to the local-kart count around the Boo ctor (`detail_culling.part.h:675`). Pads racers are local by type but the count stays 4 (doc 20, rule 1) | Every other loop over `+38` silently skips players 5-8 (X3 was one). AI sizes its CPU work from `racers - +38` (`reconnect.part.h:386-395`), so the count must stay 4 |
| **Screen count**, Racedata `+37` (scenario `+0x5`) | 1-4 | Set to 6/8 in `Activate` (`screens.part.h:277`); capped to 4 by `WithScreenCountCapped` (`screens.part.h:92`) around `Kart::Manager::__ct`, `RaceScene::OnEnter`, `Lakitu::Manager::CreatePlayers`, `GessoMgr::__ct`, `PowMgr::__ct`, coin manager/coin/coin stack, `Audio::RaceMgr::__ct` (`detail_culling.part.h:947-998`). `+0x7` stays 2-4 (`screens.part.h:275`) | Any reader of `+37` outside those scopes that indexes a 4-entry array overruns (`Effects::Mgr::Init` at `FinalizeEnter` was checked safe, doc 20 :250) |
| **Global screen count** (`0x808B4C20 - 0x30`, written by `ScnMgr::InitScn`) | 1-4 | Capped to 4 around `ClipInfoMgr::Update` and `DriverController::Load` (`detail_culling.part.h:291`, `screens.part.h:524`) | `ClipInfoMgr_Update` passes the call through **unclamped** when the value isn't `g_state.screens` (`detail_culling.part.h:274-284`) |
| **`hudPlayerIds[4]`**, settings `+0x1C` | 4 | `[4..7]` written over `cupId` (`+0x20`) by `AssignSpectatorScreens`; real cup id put back around `HandleRaceFinish`, `Kart::Manager::__ct`, and in `Deactivate` | Two meanings for 4 bytes; 6 screens leaves `[6..7]` as cup bytes (X2). The game reads `cupId` elsewhere during the race (GP standings) unguarded |
| **ClipInfo per-screen slots**: `u8 flags[4]` `+0x20`, `f32 distance[4]` `+0x0C`; `ClipInfoMgr` frustum array of 4 | 4 | Second `Update` with the camera list shifted by 4 and the global count 4, saved into `g_spectatorClip` / `g_spectatorDistance`; slot 0's culled bit cleared for objects only screens 4-7 see; folding hooks (`detail_culling.part.h:267-428`) | Slot count fixed at 4 (X11) |
| **Camera list** (`0x809C1868`, count `+4`, array `+8`) and **RaceCameraMgr** camera array (`+0x18`) | one per screen | The game builds a camera per screen (count 6/8). Culling and audio shift the array pointer by 4 entries for their second pass | Shifted passes must not read past `count - 4` entries |
| **GameScreen** per screen | 4 | `CalcDimensions` grid cases for 6 and 8 (`screens.part.h:413-447`) | — |
| **HUD slots** (`Pages::RaceHUD` per-player controls, `RaceBalloons` 196 B each at page `+0x1D4`, layers 2-5) | local count | Built for `HudSlots()` with variants remapped to `QuadrantOf`; layers 6-9 via `Section_Draw` (`name_balloons.part.h:204-228`); balloon count `2 * HudSlots()` | slot == screen assumed everywhere |
| **ModelDirector screen bits** (`16 + screen`, 4 bits) | 4 | `RemapModelScreen` (`screens.part.h:319`); side tables for POW, Blooper, Lakitu, Boo visibility | each new screen-exclusive model needs its own side table |
| **Lakitu::Manager** (4 players) | 4 | A 40-byte holder for screens 4-7 (`lakitu.part.h:50-104`) | holder only fits 4 (09-audit A1) |
| **Item::PowMgr / GessoMgr** per-screen arrays | 4 | allocation grown to 8 (`items.part.h:65-91, 212-236`) | — |
| **Audio::ItemWarningMgr** (4 warnings, Init count = audio screen count 4, `RaceMgr +76`) | 4 | grown to 8; `Init` count := `g_state.screens` (`audio_2d.part.h:52-83`) | includes the TV screen (X1) |
| **Audio tables**: `SoundTriggerMgr u8[4]`, `EchoMgr` 4 blocks, `RaceAmbienceMgr` 4 faders × 3, `Sound3DManager` 4 listeners, `RaceMgr +41` locals racing, RSAR item flags `+21..+24`, `KartActor +0xB3` screen | 4 | grown to 8 / shadow manager / 4 shadow listeners / clamped to 4 / `g_itemFlags` / volume hook instead of making the actor local (`eight_view_audio.cpp`, `audio_3d.part.h`, `items.part.h:398`, `results_music.part.h:206-241`) | `EchoMgr` update still walks 4 blocks (no echo on screens 5-8) |
| **Input::Manager** 4 real holders; **SectionPad** 5 slots | 4 / 5 | extra controller + holder per pad slot; SectionPad slot 4 lent (`race_input.part.h`, `pads.part.h:156-265`) | — |
| **AI race tables**: CPU 12, local 4 | 4 locals | pads racers filed as CPU (`reconnect.part.h:439-460`) | — |
| **Coin manager** `+8104` (4 pointers) | 4 | built for 4 (`detail_culling.part.h:962-987`) | no 2D coin stack on screens 5-8 |

---

## 3. Proposed design: one race screen table

### 3a. Rules

1. **One builder, one time.** `BuildRaceTable()` runs at the end of `Activate` (`screens.part.h:308`, before
   `MakeSpectatorsLocalAtBuild`), from the same inputs `Activate` already has. Nothing writes the table afterwards.
2. **Static facts only.** The table says what each screen *is* for this race. What changes during the race stays
   where it is: who drives a pad racer now (`ExtraPad::onPad/finished/disconnected`), which racer the TV camera shows
   now (`RaceCamera +0x9C`), whether the guest screens are written yet (`g_state.assigned`).
3. **The guest arrays become outputs.** `hudPlayerIds[4..7]` and racer `+0x5` are still written for the game's own
   readers, but no mod code reads them back to learn a racer or a screen.
4. **Named flags, not kinds, at call sites.** Each consumer asks one flag ("has HUD", "player audio", "race waits").
   Kinds pick the flags in one place, so changing what a spectated CPU is (X6) is a one-line change.
5. **After the race, read-only.** `Deactivate("race scene exit")` moves the table into `g_lastRaceTable`;
   `RaceTableForResults()` returns the live table while a race runs, else the last race's. `ResultsStateScope` and
   `g_lastRaceState` / `g_lastRaceTvFirst` go away; `g_state` is never swapped. `Deactivate("new race")` clears it.

### 3b. Types (shared header, plain C++)

New file `runtime/src/hle/eight_view_race_table.h`, included by `eight_view_mode.cpp`, `eight_view_audio.cpp`,
`boot_race.cpp`, `lod_study.cpp`, `race_determinism.cpp`. No guest headers, no `windows.h`.

```cpp
#pragma once
#include <cstdint>

enum class EightViewScreenKind : uint8_t {
    kNone = 0,         // no such screen this race
    kNativePlayer,     // screens 0..nativeScreens-1 owned by a local player (pads 1-4)
    kNativeCpu,        // a native screen the game gave a CPU (3 local players: screen 3)
    kPadPlayer,        // screen >= nativeScreens, driven by pad 5+padSlot (local from the build on)
    kSpectatedCpu,     // screen >= nativeScreens, a CPU shown as "player N" (no pads, or no pad slot left)
    kTv,               // TV screen: automatic camera, no HUD, no Lakitu, not a player
};

enum EightViewScreenFlag : uint16_t {
    kEvHud           = 1u << 0, // per-player HUD controls, FINISH!, shell targeting, name balloon layer
    kEvPlayerColour  = 1u << 1, // balloons, minimap cone, results row coloured by colourSlot
    kEvLakitu        = 1u << 2,
    kEvChaseCamera   = 1u << 3, // IsAutoCameraSlot answers 0
    kEvPlayerAudio   = 1u << 4, // music leader, Star/Mega, loud kart, item roulette, item warning
    kEvRaceWaits     = 1u << 5, // GMDataVS::CanRaceEnd waits for this racer
    kEvLocalAtBuild  = 1u << 6, // scenario type set local in Activate (pads)
    kEvListener      = 1u << 7, // has a 3D listener (all screens today, TV included)
};

struct EightViewScreenInfo {
    uint8_t screen = 0;
    int8_t racer = -1;             // the racer the screen was built for (TV: the CPU hudPlayerIds[tv] holds)
    EightViewScreenKind kind = EightViewScreenKind::kNone;
    uint16_t flags = 0;
    int8_t spectatorIndex = -1;    // screen - nativeScreens for screens >= nativeScreens
    int8_t padSlot = -1;           // 0-3 = pad 5-8 (ExtraPad index), -1 none
    int8_t hudSlot = -1;           // RaceHUD slot (== screen today), -1 none
    int8_t colourSlot = -1;        // GetHudSlotIdColor slot (== screen), -1 plain
    int8_t quadrant = -1;          // layout variant quadrant (QuadrantOf)
    int8_t listener = -1;          // 0-3 game listener, 4-7 shadow listener screen-4
    int8_t bank = -1;              // screen - 4 for screens 4-7 (index into the mod's 4-entry tables)
    uint8_t playerNumber = 0;      // 1-8 on the TV board and in logs, 0 for CPUs/TV
};

// Cross-file API. All return "no 8-view" answers (0, -1, false) when no race table is live.
uint32_t EightViewScreenCount();                          // table screens (4, 6 or 8), else 0  [kept name]
bool EightViewScreenAt(uint32_t screen, EightViewScreenInfo& out);
int32_t EightViewRacerOnScreen(uint32_t screen);          // replaces every raw racedata +0xB84 read
int32_t EightViewScreenOfRacer(uint32_t racer);           // replaces racer +0x5 reads
bool EightViewScreenHas(uint32_t screen, uint16_t flag);
bool EightViewRacerHas(uint32_t racer, uint16_t flag);
bool EightViewIsPlayerScreen(uint32_t screen);            // kept: EightViewScreenHas(screen, kEvPlayerAudio)
uint32_t EightViewCullSlots();                            // screens 4.. that need the shifted culling pass
```

These are ordinary C++ functions; every caller is C++, so `extern "C"` is not needed (the existing
`EightViewScreenCount` / `EightViewIsPlayerScreen` declarations at `eight_view_audio.cpp:38-39` and `lod_study.cpp:56`
are plain C++ too). They are defined outside the anonymous namespace in the new part file below.

### 3c. Table and builder (inside `eight_view_mode.cpp`)

New part `runtime/src/hle/eight_view/race_table.part.h`, included in `eight_view_mode.cpp` **first**, before
`screens.part.h` (it needs forward declarations of `PadsForSpectators`, `PadSlotCount`, as `screens.part.h:12-13`
already has).

```cpp
namespace {
struct RaceTable {
    bool active = false;
    uint8_t nativeScreens = 0, screens = 0, gameLocalCount = 0;
    uint8_t hudSlots = 0;          // last screen with kEvHud + 1 (what WithHudLocalsRaised writes)
    uint8_t tvFirst = 0xFF;
    uint8_t padSlots = 0;
    std::array<EightViewScreenInfo, 8> screen{};
    std::array<int8_t, kPlayerCount> screenOfRacer{}; // -1 when the racer has no screen

    const EightViewScreenInfo* At(uint32_t s) const { return active && s < screens ? &screen[s] : nullptr; }
    const EightViewScreenInfo* OfRacer(uint32_t r) const {
        return r < kPlayerCount && screenOfRacer[r] >= 0 ? &screen[static_cast<size_t>(screenOfRacer[r])] : nullptr;
    }
    bool Has(uint32_t s, uint16_t f) const { const auto* e = At(s); return e && (e->flags & f) == f; }
    bool RacerHas(uint32_t r, uint16_t f) const { const auto* e = OfRacer(r); return e && (e->flags & f) == f; }
    uint32_t CullSlots() const { return screens > 4 ? std::min<uint32_t>(screens - 4u, 4u) : 0u; }
};
RaceTable g_raceTable;      // live race
RaceTable g_lastRaceTable;  // read-only after "race scene exit", cleared on "new race"

const RaceTable& Live() { return g_raceTable; }
const RaceTable& RaceTableForResults() { return g_raceTable.active ? g_raceTable : g_lastRaceTable; }

// The one place kinds become flags. kSpectatedCpu keeps today's behaviour (X6); change it here.
uint16_t FlagsFor(EightViewScreenKind k, bool spectatorHud) {
    constexpr uint16_t kPlayer = kEvHud | kEvPlayerColour | kEvLakitu | kEvChaseCamera | kEvPlayerAudio |
                                 kEvRaceWaits | kEvListener;
    switch (k) {
    case EightViewScreenKind::kNativePlayer: return kPlayer;              // the game does HUD/Lakitu itself
    case EightViewScreenKind::kPadPlayer:    return (spectatorHud ? kPlayer : kPlayer & ~(kEvHud | kEvPlayerColour)) | kEvLocalAtBuild;
    case EightViewScreenKind::kSpectatedCpu: return spectatorHud ? kPlayer : kPlayer & ~(kEvHud | kEvPlayerColour);
    case EightViewScreenKind::kNativeCpu:    return kEvListener;          // like the game's 3P 4th screen
    case EightViewScreenKind::kTv:           return kEvListener;
    default:                                 return 0;
    }
}

// From Activate, after g_state and g_tvFirst are set (screens.part.h:279-287).
void BuildRaceTable(const State& s, uint32_t tvFirst) {
    RaceTable t;
    const mkw::RaceScenario race = Scenario();
    t.active = true;
    t.nativeScreens = s.nativeScreens;
    t.screens = s.screens;
    t.gameLocalCount = race.LocalCount().Get();
    t.tvFirst = static_cast<uint8_t>(tvFirst);
    t.padSlots = PadsForSpectators() ? static_cast<uint8_t>(std::min(PadSlotCount(), s.spectatedCount)) : 0;
    t.screenOfRacer.fill(-1);
    const bool spectatorHud = s.screens > 4 && s.spectatedCount > 0; // today's HudForSpectators
    for (uint32_t sc = 0; sc < s.screens && sc < 8; ++sc) {
        EightViewScreenInfo e;
        e.screen = static_cast<uint8_t>(sc);
        e.bank = sc >= 4 ? static_cast<int8_t>(sc - 4) : -1;
        e.listener = static_cast<int8_t>(sc);
        if (sc < s.nativeScreens) {
            e.racer = race.Settings().HudPlayerId(sc).Get();       // sc < 4: the game's own entry
            e.kind = e.racer >= 0 && race.Player(e.racer).IsLocal() ? EightViewScreenKind::kNativePlayer
                                                                    : EightViewScreenKind::kNativeCpu;
            e.quadrant = static_cast<int8_t>(sc);
        } else {
            const uint32_t i = sc - s.nativeScreens;
            e.spectatorIndex = static_cast<int8_t>(i);
            e.racer = i < s.spectatedCount ? static_cast<int8_t>(s.spectated[i]) : -1;
            e.quadrant = static_cast<int8_t>(i % s.nativeScreens);
            if (e.racer < 0) {
                e.kind = EightViewScreenKind::kNone;           // padded screen with no racer
            } else if (sc >= tvFirst) {
                e.kind = EightViewScreenKind::kTv;
            } else if (i < t.padSlots) {
                e.kind = EightViewScreenKind::kPadPlayer;
                e.padSlot = static_cast<int8_t>(i);
            } else {
                e.kind = EightViewScreenKind::kSpectatedCpu;
            }
        }
        e.flags = FlagsFor(e.kind, spectatorHud);
        if ((e.flags & kEvHud) != 0) { e.hudSlot = static_cast<int8_t>(sc); }
        if ((e.flags & kEvPlayerColour) != 0) { e.colourSlot = static_cast<int8_t>(sc); }
        if (e.kind == EightViewScreenKind::kNativePlayer || e.hudSlot >= 0) { e.playerNumber = static_cast<uint8_t>(sc + 1); }
        if (e.racer >= 0 && e.racer < static_cast<int8_t>(kPlayerCount)) { t.screenOfRacer[e.racer] = static_cast<int8_t>(sc); }
        t.screen[sc] = e;
    }
    // The game builds HUD slots 0..count-1 (local count raised), so the count is the last HUD screen + 1;
    // a screen inside that range without kEvHud (3-local screen 3) is built and must be hidden by the draw.
    t.hudSlots = 0;
    for (uint32_t sc = 0; sc < t.screens; ++sc) {
        if (t.screen[sc].hudSlot >= 0) {
            t.hudSlots = static_cast<uint8_t>(sc + 1);
        }
    }
    g_raceTable = t;
    LogRaceTable(t); // one line: "race table: 1 P1 r0 | ... | 6 TV r9 | cull 2 | hud 5 | pads 1"
}
} // namespace
```

`Deactivate` (`screens.part.h:123-148`): replace lines 142-143 with
`g_lastRaceTable = why is "race scene exit" ? g_raceTable : RaceTable{}; g_raceTable = {};`.

Two checks the builder makes (log once, no assert): HUD slots must be contiguous from 0 (today's code assumes
`hudSlot == screen` and TV last), and `hudSlots == HudSlots()` while both exist (step 0).

### 3d. How each consumer uses it

| Consumer (section 1b) | Becomes |
|---|---|
| `IsSpectated(r)` | `Live().OfRacer(r) && Live().OfRacer(r)->spectatorIndex >= 0` (only for build-time detail: archive, BRRESHandle, `FullDetailDriver`) |
| `IsTvScreen(s)` / `IsTvIndex(i)` / `IsTvRacer(r)` | `At(s)->kind == kTv` / via `screen[nativeScreens+i]` / `OfRacer(r)->kind == kTv`; then deleted |
| `HudSlots()` | `Live().hudSlots` |
| `HudForSpectators()` | `Live().Has(4, kEvHud)` or any spectator entry with `kEvHud` |
| `EightViewIsPlayerScreen` | `Has(s, kEvPlayerAudio)` (same answer as today, X6 kept) |
| `EightViewScreenCount` | `Live().screens` |
| Raw `+0xB84` / `HudPlayerId(s)` reads: `eight_view_audio.cpp:394,463`, `name_balloons.part.h:330`, `wipe.part.h:64`, `items.part.h:265,298`, `tv_tower.part.h:168,201`, `lakitu.part.h:67,120,208` | `EightViewRacerOnScreen(s)` / `At(s)->racer` |
| `EnterItemSoundBank` `+0x5` | `ScreenOfRacer(racer)` + `Has(screen, kEvPlayerAudio)`; then `eight_view_audio.cpp:452` check is redundant but harmless |
| `ItemWarningMgr_Init` count | last screen with `kEvPlayerAudio` + 1 (TV screens are last; X1) |
| `RaceMgr_UpdateLocalPlayerParams`, `SpectatedKartStatus`, `IsPlayerSpectated` | `kEvPlayerAudio` |
| `EightViewSpectatorsFinished` | every entry with `spectatorIndex >= 0 && kEvRaceWaits` finished |
| Name balloon colour, minimap cone, `ShowSpectatorFinish`, `TargetSpectatorBalloons` | `kEvPlayerColour` / `kEvHud`, slot = `hudSlot`, racer = `racer`, distance index = `bank` |
| `RendererRaceUIScreen_Draw`, `CreateSpectatorLakitus`, `WithSpectatorKartsLocal`, `Racedata_IsAutoCameraSlot` | `kEvHud`, `kEvLakitu` (with `bank >= 0` for the holder), `kEvChaseCamera`; the `>= 4` vs `>= nativeScreens` split (X7) is gone because the flag decides |
| `snprintf` slot remap, `QuadrantOf` | `At(slot)->quadrant` |
| `ClipInfoMgr_Update` | shifted pass over `CullSlots()` cameras only (section 5) |
| `g_extraPads[i]`, `RaceinfoPlayer_ct`, `EightViewPadDriven`, `MakeSpectatorsLocalAtBuild` | index by `padSlot`; local-at-build set = entries with `kEvLocalAtBuild` (replaces `g_madeLocal`'s racer list; keep the saved type) |
| `AiSeesAsCpu` | `RacerHas(racer, kEvLocalAtBuild)` (no D3 read needed) |
| `CtrlRaceResult_Fill` / `SetHighlight` / `NoteResultRow` | one helper `ResultRowSlot(racer)` from `RaceTableForResults()`: `kTv` → plain (screenless scope only if the live `+0x5` is still set), `kEvPlayerColour` → `colourSlot`, native player → `screen`, else plain. `ResultsStateScope` deleted |
| `tv_tower` `IsHumanRacer`, `playerOf` | `OfRacer(r)->playerNumber` |
| `WillBeSpectated`, `FlyoverPadSlot` | `PredictRaceTable(scenario)`: the same builder fed with `PickSpectated(..., screensSet=false)` and `ScreensFor(<the screen count Activate will see>)`, cached per scene (fixes X9) |
| `race_determinism.cpp` | unchanged decision (holder vtable = who drives now); log `kind` beside the human mask |
| `KeepAudioPlayersRacing`, `Obj_BTeresa_ct` | keep D3 (they ask what the game counts); Boo group → screen via `ScreenOfRacer` instead of kart order (X10) |

---

## 4. Migration order

Each step builds and runs alone. Common setup for headless runs (PowerShell, from the build output):

```powershell
$env:MKW_EIGHT_VIEW = "1"; $env:MKW_BOOT_SECTION = "23"; $env:MKW_TEST_END_RACE = "60"
# 8 screens, 4+4 pads driven by the CPU:
$env:MKW_EIGHT_VIEW_PADS = "1"; $env:MKW_EIGHT_VIEW_PADS_CPU = "1"; & $exe --headless --race-players=4 --race-cpu
# 6 screens with a TV screen: add  $env:MKW_TEST_MENU_PLAYERS = "5"
# 8 screens with a TV screen:  MKW_TEST_MENU_PLAYERS=7
# 2-local race: --race-players=2, MKW_BOOT_SECTION=21
# 3-local race: --race-players=3 (MKW_BOOT_SECTION=23)
# battle: MKW_EIGHT_VIEW_BATTLE=1, MKW_BOOT_SECTION=2B, --race-battle=balloon
```

Call these runs **M8** (4+4), **M6TV** (5 players), **M8TV** (7 players), **M2**, **M3**, and **B6TV** / **B8** for battle.
Hooks on dispatch-table functions need a full `LocalBuild.ps1`, not ninja only.

| Step | Change | Risk it removes | Headless check |
|---|---|---|---|
| **0** | Add `eight_view_race_table.h`, `race_table.part.h`, `BuildRaceTable` at the end of `Activate`, `LogRaceTable`, move to `g_lastRaceTable` in `Deactivate`. Add `MKW_EIGHT_VIEW_TABLECHECK=1`: at each old predicate's definition (`IsTvScreen`, `HudSlots`, `EightViewIsPlayerScreen`, `IsPlayerSpectated`, `EightViewPadDriven`) compute the table's answer too and log the first mismatch per predicate. No consumer changes | none (instrument) | All runs. Expect one `race table:` line per race. Expected mismatches only: M3 `EightViewIsPlayerScreen(3)` (X8, table says `kNativeCpu`); M2 `HudSlots()` 4 vs 2 (the old value is unused there, `HudForSpectators` is false); M6TV/M8TV/M8 none. M3 assumes the boot gives local count 3 on 4 screens (09-audit says the boot route gives 4 screens); the `race table` line shows what it got. Any other mismatch is a bug in the builder |
| **1** | `ClipInfoMgr_Update`: shifted pass with the global count at `min(CullSlots(), cameraCount - 4)` instead of 4, skip it when that is 0; plain pass with `min(4, cameraCount)`; passthrough branch clamped to `min(global, 4, cameraCount)` | the `0x55440002` read (section 5), X11 | **B6TV** and **M6TV**: no access violation; log "culling screens 4-5 from cameras 4-5 (N cameras ...)". M8 / B8 unchanged ("culling screens 4-7", same frame time) |
| **2** | Raw `hudPlayerIds` readers → `EightViewRacerOnScreen` (list in 3d) | X2 and the cup-id overlap for mod code | **M6TV** with `MKW_EXP_THUNDER_SCREEN=7`: no strike, no log line (before: a strike from a cup byte racer, or none if the byte ≥ 12). **M8** with `MKW_EXP_GIVE=17 MKW_EIGHT_VIEW_ALERTLOG=1`: "shell targeting icon: red shell on screen 5-8" lines as before |
| **3** | Player/TV predicates → flags: `ItemWarningMgr_Init` count, roulette, music leader, Star/Mega, engine volume, race end, balloons, minimap, FINISH!, targeting. Delete `IsTvIndex/IsTvRacer` | X1, X7 | **M8TV** with `MKW_AUDIO_STATS=race-end`: "item warnings: set up for 7 screens" (was 8); no sound start attributed to screen 8 in the race-end window; race ends with racer on screen 8 unfinished. **M2**: "race table" shows screens 2-3 `SpectatedCpu` without `Hud`/`PlayerColour`; no minimap-cone hook calls for them (add a counter under `MKW_EIGHT_VIEW_ALERTLOG`) |
| **4** | Results from `RaceTableForResults()`; one `ResultRowSlot`; delete `ResultsStateScope`, `g_lastRaceState`, `g_lastRaceTvFirst` | X5 (and makes X4 one place to fix) | **M8TV** and **M8** with `MKW_TEST_END_RACE=30`: add a log in `ResultRowSlot` (row, racer, slot) and compare the in-race tower rows with the post-race standings rows: same slot per racer, TV racer plain in both. No "results rows after the race" swap line any more |
| **5** | Pads/local: `padSlot` drives `RaceinfoPlayer_ct`, `EightViewPadDriven`, `MakeSpectatorsLocalAtBuild`, `AiSeesAsCpu`; `g_madeLocal` keeps only the saved types | the spectator-index = pad-slot = screen-4 assumption | **M8** (`MKW_EIGHT_VIEW_PADS_CPU=1`) and **M8TV**: "AI tables: racer N filed in the CPU table" exactly for the `PadPlayer` racers in the table line; `race-inputs` "human racers mask" unchanged; **M2** with `MKW_EIGHT_VIEW_PADS=1`: log names "pad 5 → screen 3" consistently in `race table` and `pads:` lines |
| **6** | HUD: `HudSlots`, `HudForSpectators`, `QuadrantOf`, `snprintf`, balloon count, `WithHudLocalsRaised`, `RendererRaceUIScreen_Draw`, Lakitu → table | X7, X8 (HUD slot for a CPU) | All runs: "race HUD built for N slots (M controls)" with N = table `hud`; **M3**: N stays 8 (the game builds slots 0..N-1), but slot 3's controls are never drawn (a `HUDLOG` count of drawn controls per screen shows 0 for screen 4). Battle **B8**: same control count as the Dec 3 run (67) |
| **7** | `PredictRaceTable` for `WillBeSpectated` / `FlyoverPadSlot`; fix `ScreensFor(locals)` | X9 | **M3**: "kart archive for racer N before 8-view: kind 0 (will be spectated)" lines name exactly the racers the `race table` line puts on screens 4-7. Flyover pad slots need the menu route (windowed, `MKW_BOOT_SECTION=54`, `MKW_TEST_MENU_PLAYERS`), not headless |
| **8** | Remove `IsSpectated`/`IsLocalRacer` from every screen question that is left; `g_state.spectated` becomes private to the builder | the remaining parallel definitions | `MKW_EIGHT_VIEW_TABLECHECK` has nothing left to compare; delete it. All runs as in step 0 |

Order rationale: step 1 is a crash; step 2 removes the guest array that has two meanings; step 3 is the class of bug
that produced X1 and X3; step 4 removes the global swap; later steps change no behaviour except X8/X9, which need a
3-local or menu run to confirm.

Decisions the table makes visible but does not take (leave to the user):
- X6: should a spectated CPU wait the race, lead the music and be coloured as "player N"? One line in `FlagsFor`.
- X4: results rows for players 5-8 need their own colours; the row layout has animations for players 1-4 only, so
  this needs a pane colour write, not an animation index. The table supplies `colourSlot`.
- X8: screen 3 of a 3-local race. Today it gets a HUD; the game gives it none.

Decided by the user (Dec 5, 2026):
- X6: yes. A spectated CPU on screens 5-8 counts as a player: the race waits for it, it can lead the music, and
  it is coloured as "player N".
- X4: yes. Players 5-8's results rows use their own HUD colours (`kExtraHudColours`), not players 1-4's.
- X8: follow the base game. Screen 3 of a 3-player race is the game's free camera with no HUD.

---

## 5. The `0x55440002` pointer

### What the value is

`0x55440002` is not a random pointer: `0x5544` is ASCII `"UD"`, the signature of a **used block header** in the
Revolution SDK expanded heap (`MEMiExpHeapMBlockHead`: `u16 signature` `'UD'` used / `'FR'` free, `u16 attribute`,
`u32 blockSize`, prev, next), which `EGG::ExpHeap` uses. The low half `0x0002` is the attribute word. A header sits
right after the previous block's last byte, so **a pointer read one element past the end of a heap-allocated pointer
array returns exactly this word**. The second sighting confirms the pattern: with the 4-player team-VS section forced
and 1 racer, the section's code looped over 4 screens while the `GameScreen` pointers were allocated for the race's
1 screen, and `GameScreen::SetAndLoadProjection` got `0x55440002` from entry 1. No 8-view code ran there (one local
player, `Activate` doesn't apply), so it is the game's own count mismatch with the same fingerprint.

### Which array, which screen

`ClipInfoMgr::UpdateScreenInfo(frustum r3, camera r4)` (PAL `0x8078707C`, see `lod_study.cpp:373-386`). Its frustum
argument is an element of an inline object array (`ClipScreenInfo::__ct` at `0x8078768C` is a 4-byte constructor,
the shape of a `new[]` of objects), so it is computed, not loaded. The camera argument is **loaded from the camera
list array** (`CameraList` `0x809C1868`, array at `+8`, count at `+4`). So the garbage is a camera pointer read past the
end of the camera list's array.

In a 6-screen race two paths in `ClipInfoMgr_Update` (`detail_culling.part.h:267-428`) can read past it:

1. **The shifted pass reads 4 cameras starting at entry 4** (`:291`, `:295`: global count 4, array + 16) but only
   checks `cameraCount >= g_state.screens` (`:289`), i.e. `>= 6`. With exactly 6 cameras it reads entries 6 and 7;
   entry 6 is the next block's header. That is **slot 2 of the shifted pass = screen 6, which doesn't exist**
   (6 screens are 0-5). The audio pass over the same array is right: it uses `screens - 4` cameras
   (`audio_3d.part.h:144,182`).
2. **The plain pass reads 4 cameras with no count check** (`:291`, then `:326`). If the first `Update` of the scene
   (run under `GameScene::FinalizeEnter`, PAL `0x8051A4DC`) sees a camera list with fewer than 4 cameras registered,
   it reads past them. And when the global count isn't `g_state.screens` yet, the call goes through unclamped
   (`:274-284`).

Evidence for path 1: it is the only difference between the runs that faulted and the ones that didn't. The Dec 3
headless 8-screen battle runs (doc 24, "0 unmapped guest reads") had 8 cameras, so entries 4-7 all exist; the
6-screen battle is the first battle run with 6. Unmapped reads throw (`memory.cpp:624`), so the first one ends the
run; that is why it shows "at race start": the first `ClipInfoMgr::Update` of the race runs inside
`FinalizeEnter`. What is not explained: a 6-screen VS race should read the same entries every frame, and 6-screen VS
was playtested on Dec 3 without a crash. Either the VS camera list holds more than 6 cameras (extra cameras
registered for the course, so entries 6-7 are real pointers and the read is harmless), or path 2 is the battle-only
one. One log settles it: in `ClipInfoMgr_Update`, once per race, log `cameraCount`, `g_state.screens`, the global
count, and the block size at `cameras - 16 + 4` (the header's `blockSize`, so the array's capacity is
`(blockSize - 16) / 4`), for B6TV and M6TV. Path 1 predicts B6TV capacity 6 and M6TV capacity ≥ 8.

### Does the table fix it

Not by itself: the table holds the right number (`CullSlots()` = 2 for 6 screens), and the fix is to use it. Step 1
of section 4 bounds both passes by the table and by `cameraCount`, which removes every past-the-end read of the
camera list in `ClipInfoMgr_Update`, whichever of the two paths it was. If the B6TV check above still faults after
step 1, the read is in a caller of `UpdateScreenInfo` that isn't `ClipInfoMgr::Update`; the wrapper at
`lod_study.cpp:374` is the place to catch it (log `lr`, r3 and r4 when r4 isn't a guest pointer, before
`MKW_GUEST_NEXT`).

## Progress (Dec 5, 2026)

- Steps 0 and 2 done (Dec 5); step 1 done earlier (detail_culling, 6-screen culling).
- Step 3 (partly): `IsTvIndex` and `IsTvRacer` are gone. The name balloons, FINISH! for screens 5-8, the minimap
  cones, the race-end wait (`EightViewSpectatorsFinished`, by `kEvRaceWaits`), Star/Mega music
  (`SpectatedKartStatus`, by `kEvPlayerAudio`) and the loud spectated kart (`IsPlayerSpectated`) read the table through
  `ExtraPlayerScreen` / `TvRacer` (race_table.part.h). The item warning count, battle result jingle and AI team count
  moved onto the table in the battle session's work. `IsTvScreen`, `HudSlots` and `EightViewIsPlayerScreen` stay
  (they are asked during `Activate`, before the table exists) and keep their table checks.
- Step 4 done: the results rows read `RaceTableForResults()` (the live table, or the last race's after the race
  scene's exit); `ResultsStateScope`, `g_lastRaceState` and `g_lastRaceTvFirst` are deleted.
- Step 5 done: `MakeSpectatorsLocalAtBuild` makes local exactly the table's `kEvLocalAtBuild` racers; `AiSeesAsCpu`
  asks `RacerHas(racer, kEvLocalAtBuild)`; `EightViewPadDriven` and `RaceinfoPlayer_ct` take the pad slot from
  `padSlot`. `g_madeLocal` only keeps the saved types for `RestoreRacerTypes`.
- Step 6 started: `HudSlots()` returns the table's `hudSlots` once the table exists (same values in every layout;
  M2 now says 2 where the unused old value was 4). `HudForSpectators`, `QuadrantOf` and the rest are still open
  (hud.part.h was being converted to typed structs at the same time).
- Steps 7-8 open.
