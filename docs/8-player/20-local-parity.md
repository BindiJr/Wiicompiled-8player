# 20. Racers 5–8 as local players: parity check of every reader (Dec 1, 2026)

Part of the [8-player research notes](README.md). Follows [16](16-build-as-local-plan.md): racers 5–8 (pads mode) are now
built as local players from `Racedata::InitRace` on. **This is the only path** since Dec 3, 2026 (the `MKW_EXP_LOCAL_AT_BUILD=0` fallback, which built them as
CPUs, was removed).

This note lists every game function that reads one of the "local / screen" facts, says what it does with racers 5–8
local, and what was fixed. Addresses are USA unless marked PAL. "(inferred)" marks a reading that was not confirmed.

## What the switch sets

Right after `Racedata::InitRace` (`MakeSpectatorsLocalAtBuild` in `eight_view_mode.cpp`):

| Field | Racers 5–8 | Notes |
|---|---|---|
| type `+0x10` (racedata `+0x38 + r*240`) | 0 (local) | put back to CPU at scene exit (`RestoreRacerTypes`) |
| screen `+0x5` (racedata `+45 + r*240`) | 4–7 | hidden (−1) while `Kart::Manager::__ct` runs (rule 2) |
| `hudPlayerIds[4..7]` (racedata `+2948`, the cupId bytes) | racers 4–7 | as before |
| screen count `+37`, global `[0x808B0540]` | 8 | as before |
| local count `+38` | **4** | rule 1 |
| kart status `+0x14` | bit 0x2 set, 0x1 clear | by the game (`Kart::Status::__ct`) |

### Rules that keep it working

1. **The local count `+38` stays 4.** It sizes the HUD's per-slot state, the AI's 4-slot local table, the Boo groups
   and the (unreferenced) TruckChimSmk loop. Where a structure must hold all 8 local racers, `+38` is raised for that one call
   (the Boo constructor below).
2. **Racers 5–8's screen stays hidden during `Kart::Manager::__ct`.** `Kart::Part::CreateModelDirectors` and
   `Create2ndModelDirector` would otherwise set ModelDirector screen bits `0x10000 << 4..7` (other flags) or loop to
   the global count of 8. `Kart_Manager_ct_8058fb2c` does this and must stay.
3. **The AI files racers 5–8 as CPUs** (`AI_RaceTables_Add_807414B8`, `IsRealLocal` hook): its local table has 4 slots.
4. **Spectator code must not take "local" to mean "players 1–4".** `IsLocalRacer(r)` is now true for racers 5–8; the
   one place that relied on it (`Kart_BRRESHandle_ct_80576b3c`) checks `IsSpectated` too.
5. **A "safe" 4-slot loop is safe only while nothing fills slots 4–7 of the same state.** Recheck its partners
   whenever a fix makes a writer fill slots 4–7. Example (Dec 5, 2026): `Pages::RaceHUD::AfterControlUpdate`
   `0x80835A28` was marked safe here because it loops 4 slots. Once the shell-alert fix made `OnItemObjTargeting`
   fill slots 4–7, the per-frame clear in `AfterControlUpdate` never reset them, and players 5–8's red-shell alert
   stayed on (fixed at PAL `0x808574B8`). When you extend a writer, search for every reader and every clearer of
   the same fields.

## How the search was done (reusable)

A scanner over the flattened generated code (`all.txt`: one line per statement, prefixed with the function address)
tags each function that:

- loads the Racedata pointer (`[0x809B8F68]`) and reads byte `+37` or `+38` through it (register moves followed);
- reads the global screen count (`0x808B0000 + 1344`);
- reads `hudPlayerIds` (`+2948`);
- reads `+45` (screen) or `+56` (type) in a function that multiplies by 240;
- reads kart status `+0x14` through the `+0 → +4 → +20` chain and tests bit 0x1/0x2;
- calls an accessor: `GetHudSlotId`, `GetPlayerIdOfLocalPlayer`, `Kart::Link::IsLocal/IsCPU/GetScreenIdx`,
  `KartAIController::IsCPU/IsRealLocal`, `DriverMgr::IsPlayerComputer`, `RaceinfoPlayer::UpdateRealLocal`,
  `GameScene/RaceScene::GetScreenCount`, `RaceHUD::GetLocalPlayerCount`, `GetHudSlotIdColor`.

339 functions matched. Online, ghost, time-trial, battle-only and mission functions were set aside (31), and so were
the libraries below `0x80500000`. The other 305 were read one by one (table at the end).

**Not covered by the search:** functions that test the local bit on a kart-status pointer they were passed (not
through the `+0 → +4` chain); fields derived from "local" at build and read later (`KartActor +224`,
`CharacterActor +1786`, `Effects::Player +297`, `Item::Player +25`); and calls through vtables. The derived fields are
set by the game itself now, so their readers see what a human player's would. The test runs below are the backstop.

## What was fixed (racers 5–8 built as local)

| Problem | Function | Fix | Checked |
|---|---|---|---|
| Ghost Valley 2's Boos (`b_teresa`): the constructor makes one Boo group per local kart in a buffer sized by `+38` (4), and writes the 5th–8th past it (its error handler doesn't stop the write). **Heap overrun.** | ctor `0x80770128` (PAL `0x80753B34`) | `Obj_BTeresa_ct_80753b34`: `+38` = number of local racers for the call | headless, Ghost Valley 2: "groups made for 8 local karts" |
| The Boos of groups 4–7 set ModelDirector bit `0x10000 << 4..7` (other flags); a Boo is meant to show only on its owner's screen | Boo start `0x8076F2AC` (PAL `0x80752CB8`, vtable) | `Obj_BTeresaBoo_Start_80752cb8` puts the flag bits back and records the model; `ModelDirector_UpdateVisibility` shows it only on its own screen | headless: Boos started on screens 5–8 (6 each); **playtested: Boos and laughter work** |
| Racers 5–8's karts got the LOD body: the `BRRESHandle` wrapper skipped them because they're local now | `Kart::BRRESHandle::__ct` (PAL `0x80576B3C`) | condition `!IsLocalRacer(r) \|\| IsSpectated(r)` | playtested: looks right |
| Players 5–8 never heard an item coming: `ItemWarningMgr::Init` sets up warnings for race audio's 4 screens only (warnings 4–7 stayed at screen −1). Not new with the switch | `0x807143E8` (PAL `0x806F8188`) | `ItemWarningMgr_Init_806f8188`: count 8 for the grown manager | "item warnings: set up for 8 screens". **Not confirmed by ear yet** |
| Audio "local players still racing" (`Audio::RaceMgr +41`, u8): `SetKartSound` sets it to 4, but every local kart's finish takes one off, so it went 4 → 0 → 255. Its only reader is `KartActor::PlayEngineSound`'s engine mix (for 2, 3 or 4 players racing; solo otherwise), not the results music | `KartActor::UpdateLapSounds` `0x807048AC` | `KeepAudioPlayersRacing` (race tick): the unfinished local racers, at most 4, while more than 4 are local | not heard |

### Retired (the game makes these decisions itself now)

| Removed | What the game does instead | Evidence |
|---|---|---|
| `InputManager_Update`'s after-the-build flip: type → local, kart flags 0x1 → 0x2, the voice fix (`CharacterActor +1786/+1773/+1785`, finish lines `+320..+328`) and audio stage 2 (`EightViewAudioRacerBecameLocal`: `KartActor +179/+224/+96`) | `Kart::Status::__ct` sets the local bit. `CharacterActor::Link` (from `DriverController::Init`, after the screens are restored) sets `+1786 = 1`, `+1773` = 4–7 and `+1785 = 0`, and fills the finish lines. `KartActor::Link` sets `+179` = 4–7 and `+224 = 1` | test runs below: racers 5–8 show `+1786 1`, `+1773 4..7`, filled finish lines, and `+1785` 0 → 1 after the finish (the line started) |
| `Audio_RaceRSARPlayer_LoadCharacterGroups_80716170` (extra character banks for racers 5–8) removed Dec 3, 2026 (it only ran with the switch off) | the race scene loads the banks again after the menu route's restart, with racers 5–8 already local | menu route with the wrapper off (`MKW_EIGHT_VIEW_PADS_VOICE=0`): all four finish lines started |

`EightViewAudioRacerBecameLocal` (in `eight_view_audio.cpp`), left without a caller, has since been deleted. The env switches `MKW_EIGHT_VIEW_PADS_LOCAL` and `MKW_EIGHT_VIEW_PADS_KARTLOCAL` are gone with the flip.

**Kept on purpose:**
- `AssignSpectatorScreens`: still the screen assignment (called from `Activate` now; from the camera manager in the
  no-pads spectator mode).
- The per-call "local for this call" type swaps (name balloon `UpdateInfo`, minimap `CalculatePosition`, results
  `Fill`): with racers 5–8 already local they only add the colour override, and the no-pads spectator mode (CPUs on
  screens 5–8) still needs them.
- The item-sound bank (`Item::Player +564` → 0–3 per call): it keys off the scenario screen (4–7), which the game now
  copies into `+564` itself, so it works unchanged.
- `RaceScene_OnEnter`'s type swap (archives): a no-op for racers that are already local; still needed for spectated CPUs.

## Known symptoms, re-checked

| Symptom | Now |
|---|---|
| Players 5–8's finish voice | From the game itself (above). **Playtested: works.** |
| Ghost Valley 2 Boos and laughter on screens 5–8 | Groups made for all 8 karts; Boos start on screens 5–8. **Playtested: Boos and laughter work.** |
| RaceMgr `+41` below 0 after 8 local finishes | Fixed (above). |
| Results music chosen from screens 1–4 only | Not the case: `0x8070A71C` picks the GP/VS end music from RaceMgr `+63` (the best-placed screen owner), which the `UpdateLocalPlayerParams` hook already extends to screens 5–8. Only battle loops `hudPlayerIds[0..3]`. The final-lap music now also starts on racers 5–8's lap (`UpdateLapSounds` → `SetRaceState(5)`). |

## Test runs (Dec 1, 2026, build `LocalParityTest`)

| Run | Result |
|---|---|
| Quick start, Waluigi Stadium (0x12), pads 5–8 from port 1 with A held, race ended at 70 s | Races. AI tables intact. Racers 5–8's finish lines filled by the game, `+1785` 0 → 1. No guard report, no fault. |
| Quick start, Ghost Valley 2 (0x19), same | "Boos: groups made for 8 local karts". No guard report. |
| Quick start, Ghost Valley 2, racers 5–8 AI-driven | Boos start on screens 5, 6, 7 and 8 (6 each). No guard report. |
| Menu route, 5 players (`MKW_TEST_PADS`), each race ended 25 s after GO, A on pad 1 through the results and Next Race | **Three races in a row**: menus → race → finish → results → Next Race. Each: "local at build", AI tables intact, item warnings for 8 screens, racers 5–8's finish voices from the game. No guard report, no fault. |
| Menu route, same, character-bank wrapper off | Racers 5–8's finish lines start: the wrapper isn't needed. |

**User playtest of the deployed build (Experiment, Dec 1, 2026, 21:11 build):** racers 5–8's finish character lines
play; Ghost Valley 2's Boos and their laughter work on screens 5–8; kart detail on screens 5–8 looks right; driving,
tricks, items and Next Race are fine. The item-warning sound on screens 5–8 is not confirmed yet (the user will check
over time).

Racer 8's finish lines read `FFFFFFFF` in the quick-start runs: its CPU-fill character there was probably a Mii (the
lines then come from the racer's Mii table, `+1789`) (inferred). On the menu route players 5–8 can't pick a Mii.

## Still open (not fixed; none is new with the switch)

| What | Function | Effect | Next step |
|---|---|---|---|
| Red/spiny shell **HUD alert** for players 5–8 | `Pages::RaceHUD::OnItemObjTargeting` `0x80836FC0` loops slots `< +38` (4); `RaceBalloons::OnItemObjTargeting` `0x807E778C` reads the item's ClipInfo `float[4]` by slot | no on-screen "item coming" alert on screens 5–8 | a second pass with slots 4–7, reading the ClipInfo shadow |
| Shared sound-trigger zones | `SoundTriggerMgr::IsPlayerAheadOfOtherLocal` `0x807110B8`, `ApplyTrigger` `0x80711178` loop `mgr+17` = 4 screens (inferred) | a trigger sound may switch wrongly when players 5–8 enter zones | log trigger changes per screen in a run |
| `CharacterActor::Update` reads ReverbMgr (`[0x809BDB90]`, 172 B) at `+80 + screen*28`: screens 4–7 read past it | `0x8085FBD0` | read only; decides whether to stop a pending sound when `+1740` is set (inferred minor) | grow ReverbMgr, or answer screens 4–7 from entries 0–3 |
| ~~TruckChimSmk reacts to players 1–4 only~~ (not a gap: `0x806CEF14` is never called; Dec 6, 2026) | `0x806CEF14` | none | — |
| `Effects::Mgr::InitRace` writes per-screen bytes for 8 screens into a 4-screen inline block, **if** `Mgr+8` > 0 | `0x806785C4`, `0x80679484` | dormant: nothing seen raising `Mgr+8` | log `[0x809BDA10]+8` in a race |
| A 5th **local Mii** would overrun the 4-entry local Mii table (`[0x809BFF90]+16992`, counter at `+17056`). **New with the switch** for quick start only | `CharacterActor::Link` `0x8085F66C` | not reachable on the menu route (players 5–8 can't pick Miis); quick start could reach it with Miis among racers 1–4 and a CPU-fill Mii among racers 5–8 | block Miis for racers 5–8 in quick start, or a guard |
| Players 5–8's races may count in the save file's license stats | `0x8053213C` (vtable), via `Kart::Values +56` (now made for racers 5–8) | unknown | log its calls per racer |
| Team select: players 5–8 keep their team pick when the page resumes (inferred) | `Pages::MultiTeamSelect::OnResume` `0x80857514` (PAL `0x8084CD30`) | loops the 4 menu players: cursors reset, team back to none, models standing; players 5–8 are skipped | menu session: log when OnResume runs, then repeat `MultiTeamSelect_OnActivate_8084c444`'s per-extra-player reset after it |
| Results rows of racers 5–8: Mii-name slot (MiiGroup by racer index); the controller label reads SectionPad past slot 4 | `CtrlRaceResult::FillName` `0x807EACCC`, `0x807EABAC` | cosmetic; the same as with the old flip | — |

## Full table

Every function the scanner found (305), with what it reads, when it runs, and its status. `covered` = an existing hook
handles it; `safe` = sized by a count, per racer, bounds-checked, or "local" is right for a human player; `FIX` = see
above; `n/a` = not reached in an offline VS race, or a false hit.

| USA | Function | Reads | When | Status | Why |
|---|---|---|---|---|---|
| `805702D8` | Kart::BRRESHandle::__ct | type (+20 = type==0), raw +39, local +38, screen +45 | build (inside Kart::Manager::__ct; also DriverController::LoadModels) | **fixed** (was FIX) | With screen hidden (-1) and raw>=2 the game sets +0x11=1 (LOD body: read by LoadBodyModel 0x80570800 / LoadBikeHandleModel 0x805710B8). Wrapper Kart_BRRESHandle_ct_80576b3c only rewrites +0x11/+0x12 when !IsLocalRacer, so under the switch racers 5-8 get the LOD kart although their full archive is loaded. Condition should be (!IsLocalRacer \|\| IsSpectated). Inferred visual: low-detail kart/bike on screens 5-8. Driver detail unaffected (uses DriverController +168) |
| `806785C4` | Effects::Mgr::InitRace | racer screen +45; Mgr+4 | race build (RaceScene::OnEnterEnd) | FIX? (pre-existing; inferred dormant) | per racer: screen != -1 -> Effects::Player +5/+7=1 (safe). Then loop s<Mgr+4 (=8), k<Mgr+8 writes byte Mgr+1720+s*200+k; inline block is [4][200] (1720+800=2520; object is 2548 bytes). s=4..7 would hit the Sub9d8 pointer at +2520 and run past the object. Harmless only while Mgr+8 (object-effect count; only writer 0x8067855C, no direct caller) is 0. Same overrun in draw helper 0x80679484 (indexes +1720 by the current screen). Not changed by the switch |
| `806CEF14` | 0x806cef14 (TruckChimSmk near-a-local-player test) | local count +38 | never (dead code) | none | loops racers 0..+38-1 (=0..3) testing kart distance, read only. Unreferenced: no relocation in StaticR.rel points at it (it is not in TruckChimSmk's vtable, sec 5 +0x116E0, nor any other) and no translated code calls it (Dec 6, 2026). The smoke's on/off gate is `Effects::Mgr::IsEveryoneLookingForwards` `0x80679838` in `TruckChimSmk::Update`, which loops race cameras `< Mgr+4` (= 8 screens), so it covers screens 5-8 already. Wario's Gold Mine 8-screen capture: smoke drawn on screens 5-8 |
| `80705BC0` | Audio::KartActor::PlayEngineSound | RaceMgr +41 (local racers still racing), actor +224 | every race frame | **fixed** (was FIX (minor)) | For a local actor scales engine volume by a per-count factor when +41 is 2/3/4, none otherwise. +41 starts at 4 (only 4 listed) but all 8 local actors decrement it at their finish: after 3 finishes it reads 1 (solo mix) with 5 still racing; after 4 it wraps (u8 0->255). |
| `807110B8` | Audio::SoundTriggerMgr::IsPlayerAheadOfOtherLocal | hudPlayerIds[0..mgr+17) | race frames (trigger zones) | FIX (inferred) | Loop bound mgr+17 = RaceMgr +76 = 4. For screen 4-7 the target's own position (r27) is never loaded: compares against a stale callee-saved register, so the answer for players 5-8 is garbage. Stack buffer stays in bounds. |
| `80711178` | Audio::SoundTriggerMgr::ApplyTrigger | mgr +18+screen, hudPlayerIds[0..+17) | race frames via KartActor::ApplyKCLSoundTrigger (local actors: now racers 4-7 too, from the build) | FIX (inferred) | Same inlined ahead-of-other-local loop (bound +17 = 4, r25 stale for screen 4-7). +18+screen is inside the grown 8-byte area (covered). Shared trigger sounds/music zones may switch wrongly when players 5-8 enter them. Fix: run with +17 = 8 (position buffer at r1+8 has 12 bytes) or skip the ahead test for 4-7. |
| `80713ADC` | Audio::ItemWarningMgr::PlayTargetedWarning | warning +0 screen, hudPlayerIds | race frames (KouraRed/Togezo) | **fixed** (was FIX (parity)) | Returns if the warning's screen < 0. Warnings 4-7 exist (grown: no overrun) but ItemWarningMgr::Init runs with RaceMgr +76 = 4, so they keep screen -1: players 5-8 never hear the incoming red/blue shell warning. |
| `80713D08` | Audio::ItemWarningMgr::PlayUntargetedWarning | warning screen, hudPlayerIds | race frames (CtrlRaceItemBalloon) | **fixed** (was FIX (parity)) | Same: warnings 4-7 uninitialised (screen -1), silent for 5-8. |
| `807143E8` | Audio::ItemWarningMgr::Init | count = RaceMgr +76 (4), hudPlayerIds[0..count) | race build (RaceMgr::Init) | **fixed** (was FIX (parity)) | Root of the two rows above: call ItemWarning::Init(warning[s], s) for s = 4..7 after it when the manager has 8 warnings. |
| `80770128` | 0x80770128 (object ctor from ObjectsMgr::CreateObject, name-matched branch 0x808113DC) | +38 -> child buffer capacity (+188); one child per kart with bit 0x2 | race build | **fixed** (was FIX) | Buffer (TBuffer at +176: +180 size, +184 data) allocated from +38 = 4; the loop makes a child for every local kart (now 8). The index check (0 <= i < size) only calls vt+24 (range-error handler), then writes [+184 + i*4] anyway and calls vt+32 on it: 4 pointers past the 16-byte buffer (heap overrun) on courses with this object. Note 13 called it safe, with 4 local karts at build. Fix: raise +38 to 8 for the call, or clear racers 4-7's bit 0x2 for the call. |
| `80836FC0` | Pages::RaceHUD::OnItemObjTargeting | localCount+38 | item targeting (ObjKouraRed/Togezo::Update) | FIX | Loops RaceBalloons 0..+38 (=4): slots 4-7 (players 5-8) never get the red/spiny shell targeting alert. Pre-existing gap, not caused by the switch. Raising the count is not enough: RaceBalloons::OnItemObjTargeting reads the item's ClipInfo float[4] by slot (+12+slot*4), so slots 4-7 need a bank/second pass (inferred). |
| `8085FBD0` | Audio::CharacterActor::Update | screen+45, Raceinfo flags, +1786/+1785 | every frame | FIX | Reads ReverbMgr ([0x809BDB90], 172 B; 4 per-screen 28-byte entries at +60) at +80+screen*28: screens 4-7 read +192..+276, past the object (read-only; decides whether to stop a pending sound when +1740 is set). Pre-existing (screens were 4-7 before too), minor (inferred). +1773 only feeds pan. |
| `8052D480` | Racedata::LoadNextGPTrack (auto-camera helper) | hudPlayerIds[screen], type | every frame (RaceCamera::Update) | covered | Racedata_IsAutoCameraSlot_80531fc8 answers 0 for screens 4-7; with the switch the game itself returns 0 (type 0 = chase camera), so the hook becomes redundant |
| `8053150C` | GMDataVS::CanRaceEnd | type per racer, hudPlayerIds fixed slot | every frame (VS) | covered | GMDataVS_CanRaceEnd_80536054 (boot_race.cpp); with the switch the game already waits for racers 5-8 (doc 13 table 5) |
| `8054DC30` | RaceScene::OnEnter | type, screen, raw count +39 | race build (archive loading) | covered | RaceScene_OnEnter_80553c50: WithScreenCountCapped + type local for spectated (already local under the switch). Type 0 -> full+LOD archives, as before via the hook |
| `80556F18` | ModelDirector::__ct(ClipInfo) | global screen count | build (every model) | covered | Screen bits 0x10000<<s; unchanged by the switch (global already 8); doc 13 table 1 (UpdateVisibility put-backs) |
| `8056149C` | GameScreen::__ct | global screen count | build | covered | Passes count to CalcDimensions (GameScreen_CalcDimensions_80566e38 handles 8) |
| `80562370` | (GameScreen layout helper) | global screen count | build | covered | -> CalcDimensions (hooked) |
| `805624A4` | (GameScreen layout helper) | global screen count | build | covered | -> CalcDimensions (hooked) |
| `805625D8` | (GameScreen layout helper, ScnMgrCreator::CreateRace) | global screen count | build | covered | -> CalcDimensions (hooked) |
| `80562920` | GameScreen::Init | global screen count | build | covered | -> CalcDimensions (hooked) |
| `80589E40` | Kart::Link::IsCPU | kart status 0x1 | accessor | covered | KartLink_IsCPU_80590664 (boot_race.cpp, CPU-driving test modes) |
| `8058C0FC` | Kart::Part::CreateModelDirectors | handle +18, screen, global count | build (Kart::Body::CreateModelDirectors) | covered | Only with +18 (owner pair): 0x10000<<screen, or loop < global count (8) setting bits 20-23. +18 is 0 for racers 5-8 only because Kart_Manager_ct_8058fb2c hides their screen; that hiding must stay under the switch |
| `8058C20C` | Kart::Part::Create2ndModelDirector | handle +18, screen, global count | build | covered | Same gate (+18) as above; screen hidden by Kart_Manager_ct |
| `80597198` | RaceCamera::Update | [0x809BD198]+37 (not racedata: tag false hit), Lakitu, auto-camera helper | every frame | covered | Lakitu::Manager::ToggleVisible hooked (LakituManager_ToggleVisible_8071e7ac); auto-camera helper hooked |
| `8059D430` | RaceCameraMgr::__ct | global count, hudPlayerIds, own +38 (local==3 and raw 4 special) | build | covered | RaceCameraMgr_ct_805a8468 (AssignSpectatorScreens, a no-op under the switch since already assigned); cameras sized by global count 8; +38 here is the manager's own field |
| `8064E80C` | WipeControl::OnUpdate | hudPlayerIds[control+0x174] | every frame | covered | hooked (PAL 80651D8C), run per spectator screen; doc 13 table 3 |
| `80708BE4` | Audio::RaceMgr::__ct | screen count +37 -> +76 | race build | covered | WithScreenCountCapped (Audio_RaceMgr_ct_80710688): +76 = 4, 4 listeners. Must stay with the switch (note 16). |
| `80709A70` | Audio::RaceMgr::UpdateLocalPlayerParams | hudPlayerIds[0..+76), positions -> +60..+63 | every race frame | covered | RaceMgr_UpdateLocalPlayerParams_80711514 weighs hudPlayerIds[4..7] after the game's pass; +63 drives the VS/GP end music (EXTRA-b). |
| `8070A71C` | Audio::RaceMgr result-music pick (switch on mode +68) | RaceMgr +63, hudPlayerIds, +76 | SetRaceState / Calc at race end | covered | Jump table on racedata +2928 (mode). Cases 0x8070A794 / 0x8070A7A8 (GP / VS, inferred from case order) use +63 = best-placed screen owner, which the UpdateLocalPlayerParams hook extends to screens 4-7. Online path (+2960 bit 4) also +63. |
| `8070CED8` | Audio::RSARPlayer::PlaySound | hudPlayerIds, +76 | race frames | covered | Hooked (pan by screen column, notes 06/10). |
| `8070DBA4` | 0x8070dba4 (item sound flags) | hudPlayerIds, +76 | race frames | covered | Hooked; item-sound bank for screens 4-7. |
| `8070E6CC` | Audio::RaceRSARPlayer::LoadCharacterGroups | kart status bit 0x2 | flyover scene | covered | Hook marks the menu's players 5-N local for the call. |
| `8071A050` | Lakitu::Manager::CreatePlayers | screen count +37, hudPlayerIds[0..count), kart bit 0x2 (TT replay only) | race build | covered | Capped to 4 by the hook; second holder for 4-7. The local bit only matters for TT replay. |
| `80721E1C` | KartAIController::IsCPU | type +56 == 1 | build + race | covered | Filing call wrapped (AI_RaceTables_Add_807414B8); elsewhere false for 5-8 = human, correct. |
| `80721E60` | KartAIController::IsRealLocal | type +56 | build + race | covered | Hooked (AiSeesAsCpu). |
| `8072BC04` | AI::Manager::AddKartAIController | IsRealLocal | race build | covered | IsRealLocal hook + filing wrapper (note 16). |
| `807315EC` | AI race tables add | AI IsCPU | race build | covered | AI_RaceTables_Add_807414B8. |
| `8073DE08` | 0x8073de08 | IsRealLocal over team lists | AI | covered | Counts through the hooked IsRealLocal. |
| `8073DEEC` | 0x8073deec | IsRealLocal | AI | covered | Same. |
| `8073ED1C` | 0x8073ed1c | IsRealLocal | AI | covered | Hooked. |
| `80783344` | ClipInfoMgr::Update | global screen count | race frames | covered | Two-pass hook. |
| `8078E6D4` | Item::Player::Init | type, screen +45 -> +564, DriverMgr::IsPlayerComputer | race build | covered | +564 is now 4..7 at init (was -1); the game gates sounds on < 4; the item-sound bank hooks (Update + 2 helpers) rewrite it; IsPlayerComputer hooked. |
| `8079EAB4` | Item::ObjFIB::InitSelf | global screen count | race | covered | Folded (note 13). |
| `8079FBD4` | Item::ObjKouraRed::Update | screen | race | covered | Grown warning manager (but see ItemWarningMgr::Init: silent for 4-7). |
| `807A2470` | Item::ObjKouraTogezo::Update | screen | race | covered | Same as KouraRed. |
| `807A91C0` | Item::ObjThunder::ApplyToPlayers | screen count loop | race | covered | Checked in play (notes 06/13). |
| `807AEB5C` | DriverMgr::IsPlayerComputer | type+56, screen+45, gameMode | build (DriverController::Load, Item::Player::Init) | covered | Answers 1 (full detail) for type 0/3, and for a CPU only if screen>=0. With racers 4-7 type 0 the game itself answers 1. Hook (PAL 807BD5BC) also forces 1 for FullDetailDriver: redundant in the race, still needed for the flyover scene. No array indexed. |
| `807B9CF8` | DriverController::Load | IsPlayerComputer, raw count +39, gameMode/Type, global screen count | build | covered | +168 (low-detail driver) = (+39 != 1) && !IsPlayerComputer, so local racers 4-7 get the full driver (correct). Global count capped to 4 by the wrapper (PAL 807C8758) for DriverLimbs; MakeSpectatorDriverSingle still needed for screen bits 4-7. |
| `807D5CC4` | Item::GessoMgr::CreateInstance | screenCount+37 | build | covered | Grown to 8 GessoScreens (hook PAL 807A8F04, note 13); screens 4-7 hit the grown slots. |
| `807D5E60` | Item::GessoMgr::__ct | screenCount+37 | build | covered | Wrapped (PAL 807A90A0, WithScreenCountCapped + grow), note 13. |
| `807D9614` | Item::PowMgr::CreateInstance | screenCount+37 | build | covered | Grown to 8 PowScreens (hook PAL 807B1BC0), note 13. |
| `807D976C` | Item::PowMgr::__ct | screenCount+37 | build | covered | Wrapped (PAL 807B1D18), note 13. |
| `807E1620` | CtrlRace2DMapCharacter::InitSelf | screen+45, GetHudSlotIdColor(screen) | HUD build | covered | Screen>=0 -> pane name, message 9550+screen, colour by screen (GetHudSlotIdColor hook covers 4-7). Unchanged by the switch: screens 4-7 were already set by HUD build. Messages 9554-9557 not checked (uncertain). |
| `807E1B20` | CtrlRace2DMapCharacter::CalculatePosition | type+56 | every frame | covered | Local type gives the coloured cone; the game now sees type 0 itself, so the type swap (PAL 807EB3CC) is redundant (harmless). |
| `807E2674` | CtrlRaceBase::HudSlotColorEnable | hudPlayerIds[slot], GetHudSlotIdColor | HUD build | covered | Slot from control +0x190; hudPlayerIds[4..7] in the cupId bytes written at InitRace; colour hook covers slots 4-7 (note 14). |
| `807E2F4C` | CtrlRaceBase::GetPlayerId | hudPlayerIds[slot] | HUD build/frame | covered | Same cupId-overlap mapping (note 14); returns a racer id, per-racer arrays sized 12. |
| `807E5A1C` | CtrlRaceNameBalloon::UpdateInfo | type+56, GetHudSlotIdColor | every frame | covered | Hooked (PAL 807F0044); type now local natively, the swap is redundant. |
| `807E6D04` | RaceBalloons::Update | hudPlayerIds[balloon screen], race cameras[screen] | every frame | covered | Cameras ([0x809BD198]+24) sized by screen count (8); hudPlayerIds[4..7] via cupId bytes; loop raised by the UpdateRaceBalloons hook. |
| `807E771C` | RaceBalloons::Init | hudPlayerIds[slot] | HUD build | covered | Stores hudPlayerIds[slot]; slots 4-7 read the switch's cupId bytes (hidden only inside Kart::Manager::__ct, restored before the HUD). |
| `807E7C94` | CtrlRaceItemBalloon::OnUpdate | hudPlayerIds[slot], Raceinfo, kart list | every frame | covered | Slot -> racer via hudPlayerIds, then per-racer arrays. The compares with 4 are animation indices (note 13 open question: none bounds an index). |
| `807EB6FC` | CtrlRaceResult::807f5d24 | screen+45 | results | covered | Hooked (PAL 807F5D24): highlight by screen 4-7 remapped. |
| `807EB9C4` | CtrlRaceResult::Fill | screen+45, type+56 | results | covered | Hooked (PAL 807F5FEC); the type swap is now redundant; animation 4-7 remapped. |
| `80834BD4` | Pages::RaceHUD::InitActions | localCount+38 | HUD build | covered | Menu-player mask (1<<count)-1, built under WithHudLocalsRaised; pads 5-8 injected for pause (note 14). Unchanged. |
| `8083525C` | Pages::RaceHUD::BeforeControlUpdate | hudPlayerIds, localCount+38 | every frame | covered | Hooked (PAL 80856CEC); loops 0..+38 over the 4 flag bytes at page +96; +38 stays 4. |
| `80835844` | Pages::RaceHUD::HasPlayerRaceEnded | hudPlayerIds[slot] | every frame | covered | Slot -> racer -> Raceinfo flag; slots 4-7 via cupId bytes. |
| `80836078` | Pages::RaceHUD::GetCtrlRaceBaseCount | localCount+38 | HUD build | covered | Hooked (PAL 80857B08, WithHudLocalsRaised). |
| `80836230` | Pages::RaceHUD::InitCtrlRaceBase | localCount+38 | HUD build | covered | Hooked (PAL 80857CC0). |
| `80837054` | Pages::RaceHUD::UpdateRaceBalloons | localCount+38 | every frame | covered | Hooked (PAL 80858AE4, WithHudLocalsRaised). |
| `80837F9C` | Pages::RaceMenu::OnActivate | localCount+38 | pause / race end | covered | Hooked (PAL 80859A2C, count 5 for pads 5-8). |
| `80524348` | MiiManager::CreateMii(CreationParams) | type (==0) per racer, loop < player count +36 | race build (MiiStatue/MiiObj course objects, MiiRenderMgr) | safe | Skips Miis already used by local racers; per-racer loop bounded by player count (12). Racers 5-8 now take part in the check, which is correct for humans |
| `80529E08` | RacedataScenario::UpdatePoints | type==0 per racer, loop < +36 | results/leaderboard pages (GPVS/WW/Battle FillRows) | safe | Calls RaceinfoPlayer::ComputeGPRank for local racers; per racer; ComputeGPRank exits with rank 7 outside GP (gameMode != 0). Same as doc 13 table 5 |
| `8052D3D0` | Racedata::GetHudSlotId | racer screen +45 | accessor | safe | Leaf accessor; readers listed in doc 13 table 4 |
| `8052D428` | Racedata::GetPlayerIdOfLocalPlayer | hudPlayerIds[i] | accessor | safe | Leaf accessor (inlined everywhere); readers listed in doc 13 table 3 |
| `8052F124` | Raceinfo::EndPlayerRace | channel +46 (<0 skips ghost writing); RaceinfoPlayer +0x38 flags (tag false hit) | racer finish | safe | Channel -1 for racers 5-8 -> skips Input::Manager::EndGhostWriting; counts finished racers per racer (doc 13) |
| `8052FE70` | RaceinfoPlayer::EndLap | type == 4 only | lap end | safe | Only tests remote (4); local/CPU irrelevant (doc 13) |
| `805307BC` | RaceinfoPlayer::Update | type == 4 only; RaceinfoPlayer flags | every frame | safe | Only tests remote (4) (doc 13) |
| `805312A0` | GMData::UpdateLocalPlayer | RaceinfoPlayer +0x38 bit 0x2 per racer | every frame | safe | Tag false hit: per-racer finished flag, loop < player count; GMData +4 table is per racer |
| `8053213C` | (license play stats, vtable only) | channel +46 -> input entry (null-checked); Kart Values +56 (local-only object) | race end (inferred), no direct caller | safe (inferred) | Saturating save-data counters (r28+0x10000-...). Reads Values+56, which Kart::Values::__ct allocates only for type 0: under the switch racers 5-8 now have it (before, the post-build flip left it null). Channel -1 handled. Caller not found (vtable) |
| `8054E1E8` | RaceScene::CreateAndInitInstances | +37 (framerate only) | race build | safe | +37 > 2 -> SetFramerate(1); unchanged (+37 was 8 before the switch). Order: RaceCameraMgr, AI::Manager, Lakitu created before Kart::Manager |
| `8054EF48` | RaceScene::GetScreenCount | +37 | accessor | safe | Accessor; unchanged by the switch |
| `80557B90` | ModelDirector::CreateScn | global screen count | build | safe | Sizes ScnMdlSimple by count+1; unchanged by the switch |
| `8055CCA4` | LightMgrHolder::__ct | global screen count | scene build | safe | EGG::LightMgr sized by the count; unchanged |
| `8055D308` | LightMgrHolderRace::__ct | global screen count | race build | safe | Sized by the count; unchanged |
| `8055D798` | LightMgrHolderMenu_construct | global screen count | menus | safe | Sized by the count; unchanged |
| `8055D91C` | LightMgrHolderMiiBody_construct | global screen count | build | safe | Sized by the count; unchanged |
| `8055E228` | ScnMgr::DrawModelsImpl | global screen count | every frame | safe | Loop bound only; unchanged and already running at 8 screens |
| `8055E508` | ScnMgr::UpdateScnRoot | global screen count | every frame | safe | Loop bound only; unchanged |
| `8056A9A0` | Kart::Collision::CheckKartCollision | kart status bits; team +244 (tag "type" false hit) | every frame | safe | Per racer; the racedata read is the team field. Local bit was already set post-build before the switch |
| `8056D72C` | Kart::Collision::CheckItemCollision | kart local bit, type | every frame | safe | Per racer, no 4-entry table (doc 13 table 5) |
| `80572078` | Kart::Movement::Update | kart status bits | every frame | safe | Per racer (rumble/camera/voice via Link); unchanged: the pads-mode flip set the local bit before the race anyway |
| `80574050` | Kart::Movement::UpdateTurn | Link::IsCPU | every frame | safe | Per racer; IsCPU hooked in boot_race.cpp |
| `80575158` | Kart::Movement::UpdateAcceleration | Link::IsCPU | every frame | safe | Per racer |
| `8057DF18` | (Movement respawn at MSPT) | kart local + 0x4 (online) -> screen; else racer id | from 0x80591BE8 | safe | Offline: MSPT index = racer id (screen only used with online flag 0x4). Doc 13 "inferred safe" confirmed |
| `80580784` | Kart::Movement::UpdateSlipStream | kart status bits | every frame | safe | Per racer |
| `80581544` | Kart::MovementBike::UpdateVehicleRotationVector | Link::IsCPU | every frame | safe | Per racer |
| `80587A08` | Kart::Player::Init | type == 3 (ghost) only | build (SetupPlayer <- Kart::Manager::__ct) | safe | Passes "ghost" to BRRESHandle; two lights per kart for everyone; +88/+92 handlers only with the online flags 0x809BD178/9 |
| `80588828` | (Kart end-race flags, from RaceinfoPlayer::EndRace) | kart local bit, modeFlags +0xB90 | racer finish | safe | Local kart -> also CPU bit 0x1 (AI takes over after the finish); per racer |
| `80588D90` | Kart::Manager::SetupPlayer | type (0 / 4) | build | safe | Sets 0x809BD178 (local) / 0x809BD179 (remote) ONLY when gameMode is 7-10 (online). Offline both stay 0, so Kart::Sub::Init 0x8058F524 builds the plain Movement/MovementBike for every racer: no RealLocal movement variant offline (answers doc 13 open question) |
| `80589E2C` | Kart::Link::IsLocal | kart status 0x2 | accessor | safe | Accessor |
| `8058C79C` | Kart::Values::__ct | type == 0 | build (Kart::Player::__ct) | safe | Local racer -> allocates a 20-byte object at Values +56 (+28 at +52 in GP). Per-racer heap; under the switch racers 5-8 now get it (it was null for them before) |
| `8058DB90` | Kart::Status::__ct | type 0/1/3 | build | safe | Sets status 0x2 (local) for racers 5-8 by itself; 0x4/0x8 only with the online flags. Intended effect of the switch |
| `8058F1B0` | Kart::Status::ComputeStartBoost | Link::IsCPU | race start | safe | Per racer; the local bit was already set before the countdown by the old flip |
| `80591264` | Kart::Sub::UpdateMovingRoad | Link::IsCPU | every frame | safe | Per racer |
| `80591BE8` | (not InitEntity: one-time state change from Kart::Sub::Update) | [0x809BD198]+37/+39, kart local bit, 0x8 | once, when status 0x80000 is set and 0x4000 clear | safe (inferred) | Called only from Kart::Sub::Update (0x8058FC5C), gated on status 0x80000 (set by 0x80591BB8, vtable-only). Local non-remote kart -> 0x4000, ResetPhysics, MSPT respawn, OOB wipe, Lakitu ToggleVisible (hooked); CPU -> 0x1000 + ResetCameraFov. No bike test, not at build. Same path as before the switch (the pads-mode flip already made them local) |
| `80596FFC` | RaceCamera::Init | racer screen vs camera screen, global count (==2) | build (cameras) | safe | Links kart -> camera when the screen matches; screens 4-7 are set at Activate and restored after Kart::Manager::__ct (doc 13 table 4) |
| `805982FC` | RaceCamera::IsAutomatic | kart status 0x10 (not the local bit) | every frame | safe | Tag false hit; 0x10 comes from the controller holder (+81) in Kart::Status::__ct |
| `80598478` | RaceCamera::UpdateCamValues | kart status bits | every frame | safe | Per-camera math, no table |
| `80599BD0` | (RaceCamera param reload) | racer screen, global count | respawn/param change | safe | Same as RaceCamera::Init |
| `805A3518` | FogManager::__ct | global screen count [0x808B0540] | race build | safe | BFGHolder array (+8) new_a'd with count (+12) entries; grows to 8 |
| `805A484C` | ScnMgrCreator::CreateRace | global screen count | race build | safe | loops count: one GameScreen + RendererRaceModels/UIScreen per screen, appended to the renderer's dynamic list (works at 8 already) |
| `805A65B8` | ScnMgrRace::LoadPostEffects | global screen count | race build | safe | only <2 / ==2 decisions; post-effect holder 0x805B4A7C new_a's count entries (+24, count at +36) |
| `805A9494` | RendererRaceModels::vf_0x1c | hudPlayerIds[screen] | every frame, per screen | safe | reads [4..7] (cupId bytes) then Effects::Mgr::IsMTOrPlayer0xF4 per racer (+104 sized 12); doc 13 table 3 |
| `805B4A0C` | 0x805b4a0c (post-effect preset blend) | global screen count | every frame (ScnMgrRace::Draw) | safe | sub-object from the count-sized +24 array by screen; its +4/+5 index the owner's 4 slots (+8..+20) but are preset ids set by 0x805B4968, not screens |
| `805B4A7C` | 0x805b4a7c (post-effect holder __ct) | global screen count | race build | safe | stores count at +36 and new_a's count sub-objects |
| `805B4E60` | MatModelDirector::CopyMaterialsTevColors | global screen count | race build | safe | per-screen material copies new_a'd with count entries (+100) |
| `806770F8` | Effects::Mgr::Init | +36, +37 | race build (GameScene::FinalizeEnter, outside the capped RaceScene::OnEnter) | safe | Mgr+0=players, +4=screens (8); per-screen Sub9d8 array (+2520) new_a'd with +4 entries, each with player-count arrays; +60=1 when screens>=3. See 0x806785C4 for the inline +1720 block |
| `806789BC` | Effects::Mgr::UpdatePlayersVisibility | racer screen +45 | every frame | safe | Sub9d8::Update per screen < Mgr+4 (count-sized); per-racer flags on screen != -1 (+104 sized 12) |
| `8067926C` | 0x8067926c (draw this screen's racer effects) | screen count +37 | every frame, per screen | safe | draws EffectManager group racer+2 for the camera's racer (16 groups); count only ==1 test |
| `8067998C` | Effects::Sub9d8::Update | hudPlayerIds[screen] | every frame | safe | reads [4..7]; per-screen arrays sized by player count (doc 13 table 3) |
| `80679DF8` | 0x80679df8 (object __ct) | screen count +37 | race build | safe | 1-screen vs multi effect variant only |
| `8067A26C` | Objects::FlamePole::__ct | screen count +37 | race build | safe | ==1 test picks effect variant; no per-screen array |
| `80682F34` | 0x80682f34 (object effect update) | screen count +37 | every frame | safe | only acts when count < 2; 0x01010101 model-visibility test skipped at 8 |
| `80688A54` | Effects::Items::__ct | screen count +37 | race build | safe | flags +48/+49 = (count>=2)/(count>=3); arrays sized by player count |
| `806894CC` | 0x806894cc (thundercloud) | kart local bit | every frame | safe | per racer; local gets the one-time effect, right for a human (doc 13 table 5) |
| `8068966C` | Effects::Items::CreateKaminariGumoVanEffect | kart local bit | item use | safe | per racer (doc 13 table 5); racers 4-7 now get the local variant, correct |
| `80689704` | Effects::Items::UpdateKaminariGumoVanEffect | kart local bit | every frame | safe | per racer (doc 13 table 5) |
| `80689B10` | Effects::Player::__ct | kart status 0x2/0x40, IsCPU, type+56, racedata +2960/+244 | race build (per racer) | safe | +297=local bit, +298=CPU or ghost (type 4), +299/+301 from 0x40; all per Effects::Player (one per racer). The 4-element __construct_array blocks (+404,+468,+484,+492,+2124,+2172) are per wheel, not per screen. With the switch racers 4-7 get local=1/cpu=0 here; Reset already did the same for CPUs with a screen, so no change vs before |
| `8068A5D0` | Effects::Player::Reset | global screen count; camera screen -> +1828 | race start | safe | count only <2/<3 detail choices; +1828 = kart camera screen (4-7); a CPU with a screen is promoted to local (+297=1,+298=0). Corrects doc 13 table 6 (flags were already local after Reset) |
| `80691720` | Effects::Player::UpdateNonItemEffects | screen count +37 | every frame | safe | only ==1 tests before using +1828 |
| `8069AF5C` | 0x8069af5c | screen count +37 | every frame | safe | acts only when count == 1 |
| `8069AF94` | 0x8069af94 | screen count +37 | every frame | safe | acts only when count == 1 and +1828 != -1 |
| `8069B208` | 0x8069b208 | screen count +37 | every frame | safe | acts only when count == 1 |
| `8069B490` | 0x8069b490 | screen count +37 | every frame | safe | acts only when count == 1 |
| `8069B868` | Effects::Player::UpdateInkEffect | global screen count | every frame | safe | count only picks a scale (>=3 / ==2); per racer |
| `806AEF58` | 0x806aef58 | screen count +37 | every frame | safe | count == 1 gate, then the three count==1-gated helpers above |
| `806CE3D4` | Objects::TruckChimSmk::__ct | racer screen +45 | race build | safe | +184 sized by player count (doc 13 table 4) |
| `806D1C54` | 0x806d1c54 (object __ct) | screen count +37 | race build | safe | ==1 picks effect variant |
| `806D2288` | 0x806d2288 | screen count +37 | race build | safe | (count>=2) flag picks effect variant |
| `806DC884` | RouteHolder::Init | screen count +37 | race build | safe | +20 = n*count, array new_a'd with that size; +23 = count |
| `806E2758` | Objects::EffectSpawner::OnCollision | racer screen +45 | collision | safe | +180 sized by player count (doc 13 table 4) |
| `806E2B84` | Objects::LeafEffect::OnCollision | racer screen +45 | collision | safe | +188 sized by player count (doc 13 table 4) |
| `806E5790` | obj_FlamePole_v::__ct | screen count +37 | race build | safe | ==1 picks effect variant |
| `806E6594` | 0x806e6594 (object __ct) | screen count +37 | race build | safe | ==1 sets +184 mode; no per-screen array |
| `806E6924` | 0x806e6924 (object update) | kart local bit | every frame | safe | any local kart in state 0x8000/0x400000, over player count (+36); counting 4-7 is correct for humans |
| `806EC7E8` | 0x806ec7e8 (AREA screen-effect object __ct) | kart local bit | race build (ObjectsMgr::CreateObject) | safe | per-racer array (+176, player count) gets an EGG::Effect only for local karts; with the switch racers 4-7 get one (parity gain; before, null). Relies on karts being built before objects (inferred) |
| `806EC8C0` | 0x806ec8c0 (same object update) | kart local bit | every frame | safe | per local racer inside AREA type 1: drives its effect and sets Effects::Player(+104[racer])+168; per racer, no 4-sized table |
| `806EE040` | 0x806ee040 (global effect __ct) | screen count +37 | race build | safe | ==1 picks effect variant into a global |
| `80700B90` | Audio::KartActor::Link | racer screen +45 -> actor +179; kart status bit 0x2 -> +224 (only if screen>=0); +96 or 0x300; SetKartSound | race build (Kart::Manager::Init from RaceScene::OnEnterEnd, after the Kart::Manager::__ct screen hiding is undone) (inferred, matches note 16) | safe | Racers 4-7 now get +179=4..7 and +224=1 from the game. SetKartSound (0x8070BCB0) scans slots +40..3 only; list already full (+40=4) so they are not added and +41 is not incremented: no overflow. Side effect: they still decrement +41 at the finish (EXTRA-a). Stage-2 relink (EightViewAudioRacerBecameLocal) is skipped with the switch, so this is now the only setup. |
| `80706404` | 0x80706404 (actor controller-type setup) | kart status bit 0x2 | Lakitu::Player::Init, Itembox::OnCollision, 0x8086B73C | safe | For a local kart stores the controller type (raceinfo player +72 input holder vt+52) at +180; per racer, no 4-array. Correct for a human (inferred). |
| `80708F5C` | Audio::RaceMgr::Init | kart status bit 0x2 over all karts (Kart::Manager +36) -> +78 local kart count; +76 -> ItemWarningMgr::Init, SoundTriggerMgr | race build (RaceRSARPlayer::Prepare) | safe | +78 becomes 8 (was 4: racers 4-7 were CPU-flagged then). Read only by Calc / 0x807098EC / 0x80709D70: loop racers 0..+78-1 in raceinfo order checking the finished bit, set +79 = all local players finished. With humans = racers 0..7 that is now correct (before: set once players 1-4 finished). Assumes humans are racers 0..N-1 (true with 4 native locals) (inferred). No reader of +79 found by offset scan. |
| `8070EB64` | Audio::RaceRSARPlayer::PlaySound | RaceMgr +64, hudPlayerIds[screen] | race frames | safe | Screen comes from the caller; hudPlayerIds[4..7] = racers 4-7 (cupId bytes); reads raceinfo position only. Sound goes through the covered RSARPlayer::PlaySound. |
| `80713A88` | Audio::ItemWarning::Init | hudPlayerIds[screen] | race build (ItemWarningMgr::Init) | safe | Per warning, called only for screens < count. |
| `80721DD4` | KartAIController::GetStick | Kart::Link::IsCPU (kart bit 0x1) | race frames | safe | Kart built local: returns the pad input (raceinfo player +72 +48). Correct for humans. |
| `80721EA0` | 0x80721ea0 (is local human) | type == 0 and not Kart IsCPU | race | safe | True for 5-8 now; per racer, correct. |
| `80721F08` | thunk Kart::Link::IsCPU | kart bit 0x1 | AI::Player vf_0x20 | safe | Per racer. |
| `80721F9C` | 0x80721f9c | Kart::Link::IsCPU | kart physics (0x8056BF58) | safe | Human path for 5-8, same as 1-4. |
| `80722738` | 0x80722738 (AI) | local count +38 (4), AI mgr +84 list | race frames | safe | Loops the first 4 entries of the AI local list; 5-8 are CPUs to the AI by design (note 16). |
| `8072752C` | 0x8072752c (CPUDrivingRace::Update helper) | +38 | race frames | safe | Bounded by 4; CPUs don't weigh 5-8 as humans (rubber-band/avoidance), by design. |
| `807286D8` | AI::Player::OnStartPreRace | AI IsCPU | race start | safe | 5-8 not CPU -> not AI-driven pre-race, correct. |
| `80728728` | AI::Player::UpdatePreRace | AI IsCPU | pre-race frames | safe | Same. |
| `8072A600` | 0x8072a600 | +38 clamped to <=4 | race | safe | Clamps (note 13). |
| `8072BF08` | AI::Manager::GetLocalPlayerCount | +38 | AI | safe | Returns 4; matches the AI's 4-slot local tables. |
| `8072C5A8` | AiHolder_getBestPreviousScore | IsCPU / IsRealLocal | AI::Manager::Init | safe | Per racer; 5-8 counted as CPU by the hook (inferred GP-score use). |
| `8072FEBC` | 0x8072febc | +38 compare | AI | safe | Equality test against 4; consistent with the AI's view. |
| `807302E8` | 0x807302e8 | +38 compare | AI | safe | Same. |
| `80731B44` | 0x80731b44 (AI::Manager::Init) | racers - +38 | race build | safe | CPU count 12-4; 5-8 in the CPU table, consistent. |
| `80731E20` | 0x80731e20 (AI::Manager::Init) | switch on +38 (0..4) | race build | safe | Per-local-count parameter table; 4 is in range. |
| `8073FE38` | 0x8073fe38 (CPUDrivingRace init) | AI IsCPU | race build | safe | 5-8 now take the human path like 1-4 (before: CPU path). Post-finish AI driving of 5-8 worth a play test. |
| `80757D7C` | obj_Epropeller::__ct | +37 == 1 | race build | safe | Single-screen detail check. |
| `8075CC78` | 0x8075cc78 (DKRockGC) | +37 == 1 | race frames | safe | Single-screen check. |
| `8075F1C8` | 0x8075f1c8 | +37 == 1 | race build | safe | Single-screen check. |
| `80764450` | Objects::Press::LoadAnimations | +37 == 1 | race build | safe | Single-screen check. |
| `8076589C` | 0x8076589c | +37 == 1 | race | safe | Single-screen check. |
| `80771FD4` | 0x80771fd4 | kart bit 0x2 over all karts | race | safe | Takes the position of the last local kart (now racer 7 instead of 3); no array. |
| `80773F70` | 0x80773f70 | kart bit 0x2 over all karts | race | safe | Same pattern, no array (inferred). |
| `807759C8` | 0x807759c8 | +37 == 1 | race build | safe | Single-screen. |
| `80776D6C` | Objects::Karehayama::LoadEffects | +37 == 1 | race build | safe | Single-screen. |
| `8077B810` | 0x8077b810 | +37 <= 1; any local kart with a Mii (+256) | race build | safe | Any-of decision + texture size; no array. |
| `8077BDB0` | 0x8077bdb0 | same | race build | safe | Same. |
| `8077CA24` | Objects::MiiKanban::LoadModels | same | race build | safe | Same. |
| `8077E05C` | Objects::Fall::__ct | +37 <= 1 / == 1 | race build | safe | Single-screen. |
| `8077E5FC` | 0x8077e5fc | kart bit 0x2 over all karts | race | safe | Returns the first local kart in range; 5-8 now count (parity). |
| `8077E6D8` | 0x8077e6d8 | kart bit 0x2 over all karts | race | safe | Same pattern. |
| `8077F2EC` | RaceEndTallies::Init | hudPlayerIds[slot], kart bit 0x2 | RaceHUD::BeforeControlUpdate | safe | Does work only for slot 0, and skips if that kart is local. No loop or 4-array (closes note 13's open item). |
| `80783F98` | 0x80783f98 (racer result class) | per racer: bit 0x40, type, positions | race end, CharacterActor::Update | safe | Per racer (12-sized). |
| `80784194` | 0x80784194 | kart status, type | race end (inferred) | safe | Per-racer result helper (inferred). |
| `80784440` | 0x80784440 | kart status, type | race end (inferred) | safe | Per-racer result helper (inferred). |
| `80789C5C` | Item::PlayerObj::TrailUpdate | kart bit 0x2 | race | safe | Local kart -> sound 246 on its own KartActor; correct for humans. |
| `8078A1D0` | Item::PlayerObj::TripleTrailPrepare | kart bit 0x2 | race | safe | Same. |
| `8078B550` | Item::PlayerObj::SpinPrepare | kart bit 0x2 | race | safe | Same. |
| `807D71C0` | Item::ObjKumo::Update | global screen count, gameType, type==4, Raceinfo flags | every frame (thundercloud) | safe | Global count only tested >1 (split-screen scale; 8 same as 4). Type compared with 4 (remote) only; per-racer. Note 13 table 5. |
| `807D85A0` | 0x807d85a0 (item hit handler, from 0x8079156C <- 0x8056BF58) | type==4, team +244, Raceinfo +56&2 | every frame (item hits) | safe | Only remote (4) and team checks; per racer. Local racers take the same path as racers 1-4. |
| `807E58A0` | CtrlRaceNameBalloon::InitSelf | screenCount+37 | HUD build | safe | Picks a balloon scale for 1, 2 or 3-4 screens; 8 keeps the layout default. +37 was already 8 before the switch. |
| `807E778C` | RaceBalloons::OnItemObjTargeting | hudPlayerIds[slot], item ClipInfo float[slot] | item targeting | safe | Only called for slots < +38 (=4) by RaceHUD::OnItemObjTargeting. It reads the item's ClipInfo float[4] at +12+slot*4, so it must not simply be called for slots 4-7 (see 80836FC0). |
| `807EA2D4` | CtrlRaceRankNum::Init | screenCount+37 | HUD build | safe | ==1 only. |
| `807EA58C` | CtrlRaceRankNum::Load | screenCount+37 | HUD build | safe | ==1 only. |
| `807EABAC` | 0x807eabac (results-row controller label; same code inlined in CtrlRaceResult::Fill) | type+56, gameMode, SectionPad slot[racer] | results | safe | For a local racer it reads SectionMgr+52 slot[racer] (5 slots of 16 B): racers 5-7 read past slot 4. Read-only, the value only feeds SectionPad::GetType (low-nibble switch) -> possibly a wrong controller label. Same as the old after-build flip in pads mode. |
| `807EACCC` | CtrlRaceResult::FillName | localCount+38, type, character | results (GPVSLeaderboardUpdate/Total::FillRows) | safe | Nothing 4-sized. With +38>=2 and type local it shows the MiiGroup (SectionParams+392)[racer] name (msg 9501) instead of the character name. Same as the old flip in pads mode; cosmetic (uncertain). |
| `807ED16C` | CtrlRaceTime::InitSelf | hudPlayerIds[slot], RaceinfoPlayer+38 | HUD build | safe | The +38 read is RaceinfoPlayer+38 (false hit). Slot -> racer, per racer. |
| `807ED380` | CtrlRaceTime::GetPlayerId | hudPlayerIds[slot] | every frame | safe | Slot -> racer via the cupId bytes; per-racer use. |
| `807F013C` | Objects::BeltCurveA::LoadModels | screenCount+37 | build | safe | ==1 only (unchanged, +37 already 8). |
| `807F0228` | Objects::BeltCurveA::LoadAnimations | screenCount+37 | build | safe | ==1 only. |
| `807F0F24` | 0x807f0f24 (object) | screenCount+37 | build | safe | ==1 only. |
| `807F225C` | 0x807f225c (object) | screenCount+37 | build | safe | ==1 only. |
| `807FCEB0` | obj_quicksand::__ct | screenCount+37 | build | safe | <2 only. |
| `80803924` | obj_venice_hasi::__ct | screenCount+37 | build | safe | ==1 only. |
| `8080C1FC` | Object::LoadGraphics | screenCount+37 | build | safe | ==1 only. |
| `8080CC18` | Object::LoadAnimations | screenCount+37 | build | safe | ==1 only. |
| `8080CD60` | 0x8080cd60 (object) | screenCount+37 | build | safe | ==1 only. |
| `8080CF7C` | Object::LoadAnimationsByType | screenCount+37 | build | safe | ==1 only. |
| `80813FD8` | 0x80813fd8 (object OnStart) | localCount+38, gameType | race start | safe | +38>1 stops an animation; +38 stays 4. |
| `80814A9C` | Objects::Itembox::__ct | screenCount+37 | build | safe | ==1 only. |
| `808151A4` | Objects::Itembox::OnCollision | screenCount+37 | every frame | safe | ==1 picks the break effect. |
| `80815B28` | Objects::Heyho2::__ct | screenCount+37 | build | safe | ==1 only. |
| `8081ABCC` | 0x8081abcc (object) | screenCount+37 | build | safe | ==1 only. |
| `808347E8` | Pages::RaceHUD::OnInit | hudPlayerIds[0] | HUD build | safe | Fixed slot 0 (ghost data). |
| `8083523C` | Pages::RaceHUD::GetLocalPlayerCount | localCount+38 | HUD | safe | Returns +38 = 4. |
| `80835A28` | Pages::RaceHUD::AfterControlUpdate | localCount+38 | every frame | safe | Loops 0..+38 (4) over 4-slot page state (note 13). |
| `80838514` | Pages::RaceMenu::OnDispose | localCount+38, +5988 | pause / race end | safe | Loops 0..+38 (4) over 236-byte controller entries. |
| `8083A3B4` | Pages::Leaderboard::__ct | localCount+38 | results | safe | +38>=2 flag only. |
| `8083B4D8` | 0x8083b4d8 (next section by mode, from Raceinfo::Update) | localCount+38 | race end | safe | Dispatches to 8083B514 / 8083B5B8; +38 = 4 gives the same section as before. |
| `8083B514` | 0x8083b514 (section id by local count, VS) | localCount+38, modeFlags | race end | safe | +38 1..4 -> sections 36-39, else -1. Needs +38 <= 4 (it stays 4). |
| `8083B5B8` | 0x8083b5b8 (section id by local count) | localCount+38 | race end | safe | Same, sections 40-43. |
| `8084BF34` | Objects::WLscreenGC::LoadModels | screenCount+37 | build | safe | ==1 only. |
| `80859F10` | Pages::GPVSLeaderboardUpdate::Func_0x6c | hudPlayerIds[0/1], localCount+38 | results | safe | License stats for players 1-2 only (fixed slots, +38==2), note 13. |
| `8085F66C` | Audio::CharacterActor::Link | kart bits 0x2/0x40, screen+45, gameType, screenCount+37 | build (DriverController::Init, actor vtable +312) | safe | With bit 0x2 set by the game and screens 4-7 restored after Kart::Manager::__ct: +1786=1, +1773=screen, +1785=0, +320..+328 filled, +96\|=0x200. Latent: a LOCAL Mii driver takes an entry of a 4-entry table at [0x809BFF90]+16992 (16 B each, counter +17056 right after); a 5th local Mii would use the counter itself and then memory past the object. Players 5-8 can't pick Miis (picks hook 807E3880), so not reached today. See extra row. |
| `8086395C` | 0x8086395c (character voice manager Init, [0x809BFF90]; from Audio::RaceMgr::Init) | gameMode, screenCount+37 | race build | safe | Clears the 12 actor slots (+16364) and the local-Mii counter (+17056); +37>=2 only in mode 3 for a sound-player limit. |
| `808656FC` | 0x808656fc (from ObjectsMgr::Update) | RaceinfoPlayer+56 flag 0x10 | every frame | safe | False hit (Raceinfo flags, not type); per-racer loop. |
| `80869018` | 0x80869018 (object update, vtable) | screenCount+37 | every frame | safe | Inlined loop over race cameras (count +37, array sized by count) testing camera +820 bit 0x20. |
| `80869C0C` | 0x80869c0c (object update, vtable) | screenCount+37 | every frame | safe | Same camera loop. |
| `8086AE88` | 0x8086ae88 (object update, vtable) | screenCount+37 | every frame | safe | Same camera loop. |
| `8086B73C` | 0x8086b73c (object, vtable) | screenCount+37, type+56 | every frame | safe | Type read only when +37==1. |
| `8086BB44` | 0x8086bb44 (object, vtable) | screenCount+37, type+56 | every frame | safe | Type read only when +37==1; camera loop otherwise. |
| `8086C9C8` | 0x8086c9c8 (object update, vtable) | screenCount+37 | every frame | safe | Same camera loop. |
| `80878F14` | 0x80878f14 (object, vtable) | screenCount+37 | every frame | safe | Camera loop. |
| `8087D3D8` | 0x8087d3d8 (object, vtable) | screenCount+37 | every frame | safe | Camera loop. |
| `8087DF28` | 0x8087df28 (object, vtable) | screenCount+37 | every frame | safe | Camera loop. |
| `8087E580` | 0x8087e580 (object, vtable) | screenCount+37 | every frame | safe | Camera loop. |
| `8087F768` | 0x8087f768 (object, vtable) | screenCount+37 | every frame | safe | Camera loop (4 copies). |
| `80882144` | obj_cruiserR::__ct | screenCount+37 | build | safe | >1 test only. |
| `80882FA0` | 0x80882fa0 (object, vtable) | screenCount+37 | every frame | safe | Camera loop. |
| `805313E0` | GMDataGP::CanRaceEnd | hudPlayerIds[0] (fixed) | GP only | n/a | GP only; index fixed 0 |
| `80531DB0` | RaceinfoPlayer::ComputeGPRank | type, channel +46 | results | n/a | gameMode != 0 -> writes rank 7 and returns; GP only |
| `805348BC` | (GMData balloon battle helper) | type | battle only | n/a | Callers GMDataBalloonBattle/OnlineBalloonBattle::Update |
| `80536F58` | (GMData online balloon battle) | type | online battle | n/a | Caller GMDataOnlineBalloonBattle::Update |
| `80537180` | ? | type | online battle | n/a | Callers GMDataOnlineBalloonBattle::Update_case_* |
| `805371AC` | ? | type | online battle | n/a | Callers GMDataOnlineBalloonBattle::Update_case_* |
| `80538F40` | (GMDataOnlineVS helper) | type | online VS | n/a | Caller GMDataOnlineVS::Update |
| `80539144` | (GMDataOnlineVS helper) | type | online VS | n/a | Caller GMDataOnlineVS::Update |
| `80539270` | (GMDataOnlineVS helper) | type | online VS | n/a | Caller GMDataOnlineVS::Update |
| `80539680` | (GMDataOnlineVS helper) | 2 local slots at +264, RaceinfoPlayer flags | online VS | n/a | Fixed 2-slot loop of the online GMData; offline not reached |
| `80539704` | (GMDataOnlineVS helper) | UpdateRealLocal | online VS | n/a | Caller GMDataOnlineVS::Update |
| `8053982C` | (GMDataOnlineVS helper) | gameType, controller | online VS | n/a | Online GMData |
| `80539C48` | (GMDataOnlineVS helper) | channel +46 | online VS | n/a | Caller GMDataOnlineVS::Update |
| `8055008C` | (GMData mission helper) | gameMode==4, RaceinfoPlayer flags | mission only | n/a | Mission (gameMode 4) time-up handling; also called from Kart::Status::ApplyStartBoost but gated on gameMode 4 |
| `80550570` | (GMData mission helper) | RaceinfoPlayer flags, gameMode==4 | mission only | n/a | Gated on gameMode 4 |
| `805506EC` | (GMData mission helper) | gameMode==4 | mission only | n/a | Gated on gameMode 4 |
| `80557980` | ModelDirector::InitG3D | ModelDirector +20 (tag false hit) | build | n/a | Reads the model's own +4/+20, not kart status |
| `80570D6C` | (BRRESHandle model loader) | type == 4, gameMode 7-10 | build | n/a | Online remote only |
| `80570E70` | Kart::BRRESHandle::LoadArmModel | type == 4, gameMode 7-10 | build | n/a | Online remote only |
| `805A5604` | 0x805a5604 (Mii/RFL material draw) | kart status +0x14 bit 0x40 (rotl 26) | every frame (draw) | n/a | false hit: tests 0x40, not the local bit 0x2; picks a TEV setup |
| `8064CBC8` | 0x8064cbc8 (WiFiVSResults row fill) | type+56 | online results page | n/a | only caller Pages::WiFiVSResults::OnActivate |
| `8067388C` | 0x8067388c (competition setup) | type+56 | menus (ServerMgr competition) | n/a | calls ServerMgr::GetCompetitionInfo; not offline VS |
| `806B5CBC` | 0x806b5cbc | kart status bit 0x40 (rotl 26) | every frame | n/a | false hit: bit 0x40, not local |
| `806BC0A0` | Objects::HanachanPart::OnCollision | kart status bit 0x40 | collision | n/a | false hit: bit 0x40 (or TT replay) sets +176 |
| `806C70A4` | Objects::HighwayCar::__ct | global screen count | race build | n/a | value loaded then overwritten (dead read) |
| `806CEC88` | Objects::TruckChimSmk::OnCollision | kart status bit 0x40 | collision | n/a | false hit (0x40); indexes +184 by racer id (sized 12) |
| `8070A7BC` | result-music case (TT, inferred) | hudPlayerIds[0] | race end | n/a | Single-player mode case; only hudPlayerIds[0]. |
| `8070A7DC` | result-music case (battle/team, inferred: CalcTeamScoreDiff) | hudPlayerIds[0..+76) classified by 0x80783F98 | race end | n/a | Battle/team case; bound +76 = 4, never reads past 4. Not a VS race. |
| `8070A8DC` | result-music case (mission, inferred) | hudPlayerIds[0] | race end | n/a | Single-player mode. |
| `8070A8FC` | result-music case (other single-player mode, inferred) | hudPlayerIds[0] | race end | n/a | Single-player mode. |
| `807394AC` | Objects::Poihana::OnCollision | kart bit 0x40 + IsTTReplay | race | n/a | Not the local bit (rotl 26 = 0x40); false hit. |
| `8073DFC8` | 0x8073dfc8 | +56 of another object (team lists) | AI build | n/a | False hit: not the racedata type. |
| `8075D280` | Objects::DKRockGC::OnCollision | kart bit 0x40 + TT replay | race | n/a | False hit (bit 0x40). |
| `80764C4C` | 0x80764c4c | kart bit 0x40 + TT replay | race | n/a | False hit. |
| `80765FA8` | 0x80765fa8 | kart bit 0x40 + TT replay | race | n/a | False hit. |
| `8077717C` | Objects::Karehayama::OnImperviousCollision | kart bit 0x40 + TT replay | race | n/a | False hit. |
| `80784610` | 0x80784610 | kart bit 0x40 | race end | n/a | Ghost/TT path (bit 0x40); false hit. |
| `80790CA0` | Item::Manager::CheckKartCollision | kart bit 0x8 | race | n/a | Not the local bit. |
| `80790FB0` | Item::Manager::CreateItemDirect | type == 4 | race | n/a | Online type only. |
| `80795380` | 0x80795380 (item spawn) | +37 loop, +37 == 4 | race | n/a | Behind +2932 == 6 (note 13: latent, not a local VS race) (inferred). |
| `807A1500` | Item::ObjKouraTogezo::CalcTargetedPlayerId | raceinfo +56 finished bit | race | n/a | False hit (finished bit, not the type). |
| `807B8DC8` | DriverController::LoadModels | kart status bit 0x40, type==4 | build | n/a | False hit: bit 0x40 is the ghost bit (Kart::Status::__ct 0x8058DC60: type 3 -> \|0x40), not local. type==4 (remote) picks a Mii head variant. No 4-sized index. |
| `807CAD0C` | TicoModel::__ct | kart status bit 0x40 | build | n/a | False hit: ghost bit (0x40) picks animation 10 vs 1. Not local/screen. |
| `807CBAB0` | MiiHeadsModel::Init | type==3 | build | n/a | Ghost check only. |
| `807D8D58` | 0x807d8d58 (from Item::ObjHolder::ProcessRecvEVENT) | type==4 | online item events | n/a | Remote-player check in the network event path. |
| `807D9094` | 0x807d9094 (from Item::ObjHolder::ProcessRecvEVENT) | type==4 | online item events | n/a | Same as 807D8D58. |
| `807DE7D4` | CtrlMenuCourseSelectCupSub::OnUpdate | GetHudSlotIdColor(0) | menus | n/a | Fixed slot 0 in the course select menu. |
| `807E19A4` | CtrlRace2DMapCharacer::OnUpdate | type==3, Raceinfo flags | every frame | n/a | Ghost check only. |
| `8081A0D8` | Objects::Pylon01::OnCollision | type==3 | every frame | n/a | Ghost check only. |
| `8082463C` | CharaName::InitSelf | GetHudSlotIdColor | menus | n/a | Menu control colour. |
| `8082C3AC` | MiiName::InitSelf | GetHudSlotIdColor | menus | n/a | Menu control colour. |
| `808309B4` | Pages::VSTeamsView::AssignTeams | stack +56 | menus | n/a | False hit (stack slot), menu only. |
| `808350E4` | Pages::RaceHUD::ChangeFocusedPlayer | type==5, Raceinfo flags | live view only | n/a | Cycles racers mod 12 skipping type 5; not used in local VS. |
| `8083A6DC` | 0x8083a6dc (WWLeaderboardUpdate::FillRows helper) | hudPlayerIds[0] | online results | n/a | Worldwide leaderboard; fixed slot. |
| `8083FE6C` | MachineAbility::InitSelf | GetHudSlotIdColor | menus | n/a | Menu control colour. |
| `80865E48` | 0x80865e48 (battle object, made by 0x8086ED74) | screenCount+37 | build | n/a | >1 tests only; made only in battle modes (gameMode 3/9/10, inferred). |
| `8086D654` | 0x8086d654 (object init, vtable) | screenCount+37 | build | n/a | Float from a per-screen-count table 0x808D77D8[count-1] (4 entries inferred; +184 is another field): count 8 reads past it. Pre-existing; object inferred battle-only (shares data 0x808D7730 with 0x8086D9C0). |
| `8086D9C0` | 0x8086d9c0 (battle object update) | type of camera target | every frame (battle) | n/a | Battle manager entries (+12+n*28, made by 0x8086ED74). |
| `8086E778` | 0x8086e778 (battle object manager init, from ObjectsMgr::CreateInstance) | screenCount+37 -> +8100, gameMode | build | n/a | Copies +37 into +8100; 0x8086ED74 fills a 4-entry pointer array at +8104 for i<+8100 (+8120 is the next field) but only for gameMode 3/9/10 (battle). Would overrun with 8 screens in battle; not offline VS. |
| `80874C3C` | 0x80874c3c (battle manager update, via RaceScene::UpdateRaceInstances) | type+56, Raceinfo flags | every frame (battle) | n/a | Loops the battle manager's +7916 entries; per racer. |
| `8088395C` | 0x8088395c (battle per-racer object __ct, from 0x8086ED74) | screenCount+37, type+56 | build (battle) | n/a | Made only in battle modes. |
| `808843D4` | 0x808843d4 (battle per-screen object) | screenCount+37 | battle | n/a | Byte table [n][count-1]: count 8 reads past a row (pre-existing, battle only). |
| `80884740` | 0x80884740 (battle per-screen object) | localCount+38, camera target type | battle | n/a | Battle-only (0x808841F0 family). |

## Second pass (Dec 5, 2026)

A broader scanner (`hunt.py`, over the same `all.txt`) added two tags: **SW4**, a call to
`AnimationGroup::SetAnimation` `0x8060B4FC` with `r4` = 0..3 (a per-player colour switch for exactly 4), and **TYPE**
in the UI and award ranges, a scenario-type read near `*240`. It caught `AwardDemoResultItem::SetValues` (end-of-cup
rows coloured by slots 0-3 only, fixed at PAL `0x805BBBD0`) and 51 other functions not in the table above. Battle
functions are in scope now, because 8-player battle is on by default. Each one was read for offline VS, team VS and
battle with players 5-8.

The result is 1 FIX (a menu page), 10 covered, 24 safe and 16 n/a. Notes:
- `0x8072C284`, `0x807E34EC` and `0x807E3700` are covered by hooks that were still uncommitted on Dec 5: the AI team
  count at PAL `0x807398AC` and the coin-stack position at PAL `0x807ECF5C`.
- The pause-menu "next" helpers `0x80838C4C` to `0x808391C4` pick the end-of-cup winning or losing demo by looping
  all 12 racers in the race scenario. Players 5-8 are local there, so a win by players 5-8 counts like a win by 1-4.
- License tallies (`RaceEndTallies`, `BattleLeaderboardUpdate::FillRows`) count player 1's license only, as in
  the base game.
- Not checked: `Racedata_InitAwards_80530864` makes award racers 5-8 local. If the award scene links
  CharacterActors, a Mii among players 5-8 could reach the 4-entry local Mii table, the "Still open" row on
  `CharacterActor::Link`. The menu route can't give players 5-8 a Mii yet.

| USA | Function | Reads | When | Status | Why |
|---|---|---|---|---|---|
| `805BDC04` | 0x805bdc04 (menu button handler, Time Trial setup) | writes menu-scenario type 5 (none) to racers 1-11, gameMode +5984 = 2 | menu, TT start | n/a | Sets up a 1-player Time Trial (racers 1-11 = none, mode 2). Not reached in VS/team/battle. |
| `805C6B3C` | FriendButton::OnUpdate | SW4 (SetAnimation r4 0..3) | Wi-Fi friend list | n/a | Online friend roster button; the 0..3 values pick an online-status animation (statuses 61-64), not players. |
| `805CDBFC` | SectionParams::CopyMiisToRacedata | MiiGroup (SectionParams+392)[i] -> menu racer i Mii (+3116..) | menu, before race | safe | Per racer, loop `< 12`, skips null entries; nothing 4-sized. Scanner hit is the `*240` of the Mii copy, not a type read. |
| `80602394` | Pages::BattlePause::GetButtonsBRCTRName | +38 == 1 | battle pause opens | safe | Picks the 1-player vs multi-player pause layout. +38 stays 4, so the multi layout, same as 2-4 players. |
| `80602458` | Pages::VSPause::GetButtonsBRCTRName | +38 == 1 | VS pause opens | safe | Same as BattlePause: only a 1 vs many layout choice. |
| `80613A20` | 0x80613a20 (menu button handler, Time Trial setup) | same writes as 805BDC04; then scene 82/83 -> page 50/51 | menu, TT start | n/a | Twin of 805BDC04 (TT setup from another menu). Not reached in VS/team/battle. |
| `8062194C` | AwardDemoResultItem::SetValues | awards-scenario type (+6168 = 0x1808+slot*240+0x10), SW4 on slot 0..3 | award scene (end of cup) | covered | Slot 4-7 colours: `AwardDemoResultItem_SetValues_805bbbd0` (results_music.part.h) + `NoteAwardRow` recolour (wipe.part.h). Name: a local row with the page flag 0 (or a Mii character) shows the MiiGroup[slot] name (msg 9501); for slots 4-7 that is the same MiiGroup-past-4 name issue as doc 20's CtrlRaceResult::FillName row (cosmetic, inferred). |
| `80622B40` | Pages::AwardResults::PrepareResultItems | awards racers to count +5999, rank +232, +212 | award scene | safe | Loops the award racers by the page's count (or 12) and calls SetValues per racer; nothing 4-sized. The 4-colour limit is in SetValues (covered). |
| `80642D20` | (unnamed, RankingDetailPage area; PAL ~`0x8060D800`) | TYPE (writes menu scenario type +3112 = 5 for racers 1-11) | rankings / ghost download | n/a | Sets up a 1-player ghost race from the rankings page (all other racers "none"); online/TT only. |
| `8064D988` | (unnamed, Pages::WiFiVSResults; PAL `0x806465E0`) | TYPE (race scenario +244/+3320 per racer, loops to page count +5622) | Wi-Fi VS results | n/a | Online results rows, sized by the page's own count. |
| `80650880` | RKNet::PacketMgr::CreateRH1AndExportRH1andUSERandRacedata | TYPE | online | n/a | Online packet export. |
| `806558D0` | RKNet::Controller::GetLocalPlayerId | TYPE (race scenario +56, counts local entries) | online | n/a | Returns early unless the RKNet controller exists; every caller (58 sites, 0x8061C348 and 0x8064D748..0x8065FCF0) is a Wi-Fi page or RKNet code. |
| `80721CE0` | KartAIController::Init | modeFlags bit (teams on), team `+244 + r*240` of its own racer | race build, every racer's AI | safe | Per racer: stores 0/1 at +32 from the racer's own team. No count, no 4-entry state. |
| `80721F0C` | KartAIController::IsGhost | type `+56 + r*240` == 3 | AI queries | n/a | Ghost test (type 3); players 5-8 are type 0, so it answers "not a ghost" exactly as for players 1-4. |
| `80724678` | 0x80724678 (AI, per controller) | team `+244 + r*240` of its own racer (inline 0x8073DD60) | AI update | safe | Picks the red or blue team AI holder (+192/+196) by the racer's own team and fills per-item entries; per racer, loop bounded by the holder's count. |
| `80725798` | 0x80725798 (AI, per controller) | team `+244 + r*240` (inline 0x8073DD60) | AI update | safe | Same pattern as 0x80724678: team holder chosen by the racer's own team, loop bounded by its count. |
| `8072C284` | AiHolder_getRealPlayerCountPerTeam | AI player table (holder +84, 12 entries), team per racer | battle / team VS AI tuning | covered | `AiHolder_GetRealPlayerCountPerTeam_807398ac` (results_music.part.h, PAL 0x807398AC, doc 24 gap 6) adds racers with `kEvLocalAtBuild` missing from the table to their team's count. Not duplicated. |
| `8072F640` | 0x8072F640 (AI, team colour pick) | modeFlags bit, team `+244 + r*240` of its own racer | AI / team mode | safe | Chooses one of two 4-byte constant sets (0x808A1FD4 / 0x808A1FD8) by the racer's own team; nothing per slot. |
| `8077F484` | RaceEndTallies::Init_caseD_3 | `+2920`, controller channel `+46 + r*240` | results (RaceHUD::BeforeControlUpdate) | safe | A jump-table case inside RaceEndTallies::Init (0x8077F2EC), which returns at once unless the HUD slot is 0: license tallies are player 1's only, same as with 4 players. |
| `8077F48C` | RaceEndTallies::Init_caseD_4 | controller channel `+46 + r*240`, InputMgr holder `[0x809B8F4C] + 4 + ch*236` | same | safe | Same body as above (falls through from case 3); reached only for HUD slot 0 (player 1), so racers 5-8's channel is never used here. |
| `8077FAC8` | RaceEndTallies::SetWheelBool | controller channel `+46 + r*240` (s8, skipped if < 0), InputMgr holder by channel | license tallies | n/a | No static caller in the translated code (no call site found); it only sets player 1's license "used wheel" flags (+48/+49). Not reached for players 5-8 in VS/battle. |
| `807CB734` | 0x807cb734 (MiiHeadsModel ctor variant) | menu racer r7's Mii (+3116 + r*240) | award/menu model build | safe | Stores a pointer to racer r's Mii when kind is 1 or 3-6; per racer, no 4-entry table. Scanner hit is +3116 (Mii), not a type read. |
| `807CB874` | MiiHeadsModel::__ct(miiIdx, r9) | same, racer r7 | same | safe | Same as 807CB734 (heap from [0x809BD16C], flags 256). |
| `807CB930` | 0x807cb930 (MiiHeadsModel ctor variant) | same, racer r7 | same | safe | Same, different loader (0x805571D8). |
| `807D18D8` | AwardsMgr::LoadPlayers | given scenario's 12 racers: type ==5 skip, character, Mii (+28) | award scene build | safe | Dedupes characters into a 42-entry table and loads one model per used character (Mii heads for chars >= 24); loops 12 racers, then 42 characters. No local/4 sizing, so award players 5-8 (now local via `Racedata_InitAwards_80530864`) load like the others. |
| `807D64EC` | Item::GessoMgr::ApplyBlooper | team `+244` per racer (loop < racer count `[0x809BF0B0]`), GessoMgr +68 + screen*4, loop < mgr +0 | Blooper used | covered | Per racer and per screen; the per-screen array (+0x44) is grown to 8 screens by `GrowGessoMgrAllocation` / `GessoMgrAllocated` (items.part.h, audio_2d.part.h) and the loop is bounded by the manager's screen count. Doc 24 saw ink on screens 5-8. |
| `807DE530` | CtrlMenuCourseSelectCup::InitSelf | SW4 | course select | n/a | False hit: the loop is over the 8 cup buttons and r4 0..3 are each button's animation groups (selected/free), not players. |
| `807E31E0` | CtrlRaceBattleAddPoint::OnUpdate | team `+244` of the control's own player (0x807E2F4C) | battle HUD, every frame | safe | Picks message 1902/1903 (team colour of the +1/-1 pop) from its own player's team; per control. Placement/owner of `BattleAddPoint_%d_%d` is already handled in hud.part.h (owner = slot, `kAddPointIn/Up`). |
| `807E34EC` | CtrlRaceBattlePoint::SetPanePosition | screen count `+37` (1 / 2 / else), coin manager `[0x809C014C]` | Coin Runners HUD | covered | +37 = 8 takes the 3-4 screen offset (table 0x809BF7F8 +60), the same layout the 8-view HUD scales from (hud.part.h). The stack call 0x807E36B0 for slots 4-7 is handled by `CoinMgr_SetStackPosition_807ecf5c` (detail_culling.part.h, uncommitted). |
| `807E3700` | CtrlRaceBattlePoint::SetPositionAnim | screen count `+37`, slot `+400`, coin manager | Coin Runners HUD | covered | Same as SetPanePosition: 8 screens fall into the 3-4 player offsets; the per-slot stack call goes through the same `CoinMgr_SetStackPosition_807ecf5c` hook. Answer to the brief's question: 5-8 screens use the 3-4 player positions, which is what we want. |
| `807EA9A4` | 0x807EA9A4 (results row: Mii/character picture) | character `+52 + r*240`, gameMode 7-10 | time-trial leaderboards | n/a | Only callers are Pages::TTLeaderboard::FillRows (0x8085B0FC) and 0x8085B7A4 (TT leaderboard): not reached in VS/team VS/battle. |
| `807EC3BC` | CtrlRaceResultTeam::InitSelf | team `+244`, type `+56`, local count `+38`, MiiGroup[racer] | team totals after team VS | covered | 6 rows per team at +0x174 (20 bytes each): a 7th racer on one team overruns into the first row control's vtable; the team cap (`kTeamMax`, `PlayersOnTeam`, `ApplyExtraTeams` in menu_team_select.part.h) keeps teams at 6. The type-0 highlight and `+38 >= 2` Mii name apply to players 5-8 like 1-4 (MiiGroup indexed by racer, as in doc 20's FillName row). |
| `807ECD98` | CtrlRaceResultTeam::ComparePlayers | type `+56` of both entries' racers | team totals sort | safe | Sort tie-break that adds 1 to a non-local racer's key; players 5-8 are type 0 so they sort like players 1-4. |
| `80823018` | Pages::CharacterSelect::OnActivate | TYPE (menu scenario +3112) | character select | covered | Hooked by `CharacterSelect_OnActivate_8083da78` (cursors, pass reset for players 5-8). The type writes (racers 1-11 = none) only run in sections 78-80 (TT, game mode 2); the model loop is sized by SectionParams +292 (4), players 5-8's models are the menu session's own. |
| `80829D44` | Pages::KartSelect::OnButtonClick | TYPE (menu scenario +3104 kart) | single-player kart select | n/a | The 1-player kart page (racer 0's kart, then the CPU picker); local multiplayer uses MultiKartSelect, which the menu session hooks. |
| `8082DEC8` | Pages::MultiPlayer::OnButtonClick | TYPE (menu +3112 for 12 racers) | local multi: VS / battle pick | covered | Racers < SectionParams +292 (4) become local, the rest CPU; by design players 5-8 stay CPU entries in the menu scenario and `WritePicksToMenuScenario` (eight_view_picks.cpp) puts their picks in; the race build makes them local. |
| `8082FAFC` | Pages::SinglePlayer::OnActivate | TYPE (menu +3300 team, all 12) | single-player menu | n/a | Single-player menu; writes team = none for all 12 racers anyway (per racer). |
| `8083179C` | Pages::MainMenu::OnActivate | TYPE (menu +3104..+3112, +3300 for all 12) | main menu | covered | Resets all 12 menu racers (per racer, safe); its "select last clicked button" is fixed for the 5-8 buttons by `MainMenu_OnActivate_80850db0`. |
| `808320A8` | Pages::MainMenu::ResetSectionParamsAndRacedataScenario1 | TYPE (menu +3112 for 12) | main menu click | covered | Local for racers < count (4 for a 5-8 button, which clicks as 4P), CPU up to 12; players 5-8 as CPU entries is the design (`WritePicksToMenuScenario`, then `MakeSpectatorsLocalAtBuild`). SectionParams loops sized by the count. |
| `80833C54` | Pages::TTSplits::__ct | LC | time trial | n/a | Time-trial splits page. |
| `80838664` | Pages::RaceMenu::OnButtonClick (race-end / pause menu) | type reads are in the merged cases below | button press in race scene | safe | The translated body includes the "next" handler 80838C4C and its jump-table cases (80838D7C, 80838F20, 808391C4); all type reads come from those. The rest is button-id dispatch with no player sizing. |
| `80838C4C` | 0x80838c4c (OnButtonClick "next" at end of cup) | race gameMode +2928, raceNumber +2956 (GP), points (VS/battle); scene id 30-35/46-48 | last race of a cup, "next" pressed | safe | Decides whether the cup is over; if so jumps (table 0x808D4394) to the GP/team/battle award-demo pickers below. No per-player read itself. |
| `80838D7C` | 0x80838d7c (GP award demo picker) | 12 racers: race type +56 ==0 and menu +0xE0 rank byte <= 3 | end of GP cup, still in the race scene | safe | If any local racer placed in the top places -> winning-run demo (menu course 55, gameType 7/8) else losing demo (56, gameType 12); menu gameMode = 11 (awards). Loops all 12; racers 5-8 are local here (types restored only at scene exit), so a player 5-8 podium now gets the winning demo, as for 1-4. |
| `80838F20` | 0x80838f20 (team VS award demo picker) | 12 racers: type !=5, team +204, menu score +218; then type ==0 && team == winner | end of team VS cup | safe | Sums team points over all 12, stores the winning team (+112 of the section object), then winning demo (55, gameType 9) if any local racer is on that team. Players 5-8 count as human team members, which is right. |
| `808391C4` | 0x808391c4 (team battle award demo picker) | 12 racers: type ==0 && team +204 == winner (+112) | end of battle cup | safe | Same any-local-on-winning-team test (winning 55/gameType 10, else 56/12) over all 12 racers. |
| `8083AD40` | Pages::BattleLeaderboardUpdate::FillRows | `hudPlayerIds[0]`, type `+56` and +204 per racer (loop < `+36`), team | battle results | safe | The hudPlayerIds[0] / type reads only add battle win/loss counts to player 1's license (save manager), as doc 24 already says; players 5-8 being local just excludes them from the opponent count exactly as players 2-4 are. |
| `8083B8B4` | GetActiveRacedataPlayers | menu scenario type (+3096 base, +16) != 5 | menus | safe | Counts non-empty racers over all 12. |
| `8083D1F8` | CtrlMenuBattleStageSelectCup::InitSelf | SW4 | battle stage select | n/a | False hit, same shape as the course cup: 0..3 are animation groups of each cup button. |
| `8083EE98` | (unnamed, CtrlMenuMRStageSelectLevel InitSelf; PAL `0x807E6F70`) | SW4 | missions | n/a | Mission-mode level buttons; 0..3 are animation groups. |
| `80857514` | Pages::MultiTeamSelect::OnResume | TYPE (menu +3300 team) | team select, when a page laid over it closes (inferred: reconnect window) | FIX | Loops SectionParams +292 (4): un-picks players 1-4 (cursor reset 0x805D762C, menu team = 2, model back to standing) and clears the page's buttons' +128. Players 5-8 keep their pick, team and model pose (menu `OnActivate` hook does this reset for them, `OnResume` has none). Tag: menu, (inferred). |
| `8085A5F4` | Pages::GPVSLeaderboardTotal::ComparePlayers | race scenario type +56 of both rows | total standings sort (race scene) | safe | Tie on points is broken in favour of local racers, then by +4. Players 5-8 are local in the race scene, so they get the same tie treatment as 1-4. |

## Third pass (Dec 5, 2026): per-screen visibility switches

`ModelDirector` shows a model on screen *s* when its bit `0x10000 << s` is set (flags at `md+4`). The setters and
testers are `EnableScreen` `0x80558960`, `DisableScreen` `0x80558978`, `IsVisibleOnScreen` `0x80558990`,
`EnableScreen2` `0x805589B0` and `IsVisibleOnScreen2` `0x805589C8`, called or inlined. For screens 4-7 the bit
lands on other flags, bits 20-23. The default flags are `0x00B00000`, so bits 20, 21 and 23 are already set, and
`0x00200000` doubles as an "on" switch. A game write to those bits can't be read back as a screen request. The mod
answers visibility for screens 4-7 models in the `ModelDirector::UpdateVisibility` hook (`0x8055CC0C` PAL), from
the object's own state, and puts the bits back after the game's calls. The coin-pile bug (doc 24, gap 2) is this
mechanism.

A scan of `all.txt` found 32 users (`hunt2e`). The four already in the full table keep their rows:
`Kart::Part::CreateModelDirectors`/`Create2ndModelDirector` (covered), `0x80795380` (n/a) and
`GessoMgr::ApplyBlooper` (covered). The rest:

| USA | Function | Status | Why |
|---|---|---|---|
| `80556E78` | 0x80556e78 (2nd-model enable loop) | covered | Only caller is `Create2ndModelDirector`, whose screen is hidden (-1) for racers 5-8 during `Kart::Manager::__ct` (rule 2) |
| `805ADF48` | ShadowModelsMgr::Draw | covered | `ShadowModelsMgr_Draw_805b8e70`: screens 4-7 drawn as screen 0 with their own view; owner-only shadows marked culled |
| `805AE018` | ShadowModelsMgr::Draw2 | covered | `ShadowModelsMgr_Draw2_805b8f40`, as above |
| `8071CC60` | Lakitu::PlayerBase::ToggleModelsScreenVisibility | covered | Spectator Lakitus live in the holder (`lakitu.part.h`); `ToggleVisible` remembers the wanted state and `UpdateVisibility` applies it |
| `8071E0D4` | Lakitu::Player::LoadGraphics | covered | As above: the bit it sets for screens 4-7 is not used for their visibility |
| `8071EF90` | 0x8071ef90 (from Lakitu::Player::Update) | safe | Fixed screen 3 (bit `0x80000`) on its 10 models: shows the Lakitu on screen 4 only when the camera target at `[0x809BD198]+44` is its racer (the 3-player TV screen). Never touches bits 20-23 |
| `8076F2AC` | 0x8076f2ac (Boo start) | covered | `Obj_BTeresaBoo_Start_80752cb8` puts bits 16-23 back; `UpdateVisibility` shows each Boo on its own screen |
| `807D4F74` | Item::Player::UseBlooper | covered | `Item_Player_UseBlooper_807a81b4` restores the screens 4-7 bits after it |
| `807D5220` | Item::GessoScreen::__ct | safe | Loops screens 0-3 only (own bit set, the others cleared), so a screens 4-7 squid's bits 20-23 stay at their defaults, which `GessoMgr::CreateInstance`'s hook saves |
| `807D5D98` | Item::GessoMgr::Init | covered (transient) | Clears every squid's own-screen bit outside the hooked calls. See the note below |
| `807D5EE8` | Item::GessoMgr::DeployBlooper | covered (transient) | Calls `GessoScreen::UpdateModel` (hooked), **then** sets the bit. See the note below |
| `807D6070` | Item::GessoMgr::Update | covered (transient) | As `DeployBlooper`; also calls `0x807D5B38` |
| `807D53F4` `807D54B8` `807D5860` `807D5990` `807D59CC` `807D5B38` | GessoScreen state handlers (no direct callers except `0x807D5B38`, from `Update`) | covered (transient) | Go idle (clear) or start flying for a racer (set). `0x807D5860` and `0x807D59CC` set after calling `UpdateModel` |
| `807D96FC` | Item::PowMgr::Init | covered | `Item_PowMgr_Init_807b1ca8` |
| `807D9940` | Item::PowMgr::AnimateModel | covered | `Item_PowMgr_AnimateModel_807b1eec` |
| `807D9F94` | Item::PowScreen::__ct | safe | Loops screens 0-3 only, as the squid's |
| `807DA250` `807DA2BC` `807DA2D8` `807DA378` `807DA3D4` | PowScreen state handlers | covered (inferred) | No direct callers: state-table entries, run from `PowScreen::UpdateModel`'s state machine, inside the hooked call (`Item_PowScreen_UpdateModel_807b29dc` restores after it) |
| `807DA430` | Item::PowScreen::UpdateModel | covered | `Item_PowScreen_UpdateModel_807b29dc` |
| `80883B5C` | 0x80883b5c (kart coin piles, battle) | **FIX (open)** | Doc 24 gap 2: the screens 0-3 coin stacks carry the default bits and show on screens 5, 6 and 8. The coin-reference session is on it |

**Note on the "transient" squid writes.** Whether a screens 4-7 squid shows does not depend on these bits:
`GessoSpectatorVisibility` decides it from the GessoScreen state and racer. The bits go back to their defaults at
the next `UseBlooper` or `GessoScreen::UpdateModel`. Between those calls they can be wrong:
- A squid going idle on screens 5, 6 or 8 loses default bit 20, 21 or 23 ("on" for screen 6's squid). It is
  hidden then anyway.
- Screen 7's squid gets bit 22 (`0x00400000`, default clear, meaning unknown) from `DeployBlooper`, `Update`,
  `0x807D5860` and `0x807D59CC` until the next `UpdateModel`.

No symptom is known (inferred). If a squid on screen 7 ever draws wrongly, restore the bits after
`GessoMgr::Update` (PAL `0x807A92B0`) and `DeployBlooper` (PAL `0x807A9128`), as the `UseBlooper` hook does.
