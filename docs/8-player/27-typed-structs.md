# 27. Typed game structures (plan, Nov 30, 2026)

Part of the [8-player research notes](README.md).

## Why

The 8-player code reaches into the game's memory with raw offsets, such as
`Memory::Read32(scenario + 8 + i*0xF0 + 0x10)` for a racer's type or `racedata + 0xB84 + screen` for a screen's racer.
The same offset is often written down in several places, sometimes under different names. Three guest-pointer checks
cover different ranges, and the save/restore helpers break if a guest call throws
([09-audit.md](09-audit.md), section C). Mods such as Retro Rewind (built on Pulsar) avoid this by naming the game's
structures once and using the names everywhere. A full decompilation is too big a job, so this is the middle path: a
thin typed layer that the existing code moves onto one section at a time.

## What exists now

[runtime/src/hle/mkw/guest_types.h](../../runtime/src/hle/mkw/guest_types.h) is header-only. Since Dec 3, 2026 it is in use (see "Progress" below).
[guest_types_check.cpp](../../runtime/src/hle/mkw/guest_types_check.cpp) is built with the runtime (the
`src/*.cpp` glob picks it up, so CMake didn't change). It checks that the named offsets add up to the raw constants
used today, and it touches every accessor once so the build checks the whole header.

| Piece | What it gives |
| --- | --- |
| `mkw::IsGuestPointer` | One check: cached MEM1 (`0x80000000` + 24 MiB) or cached MEM2 (`0x90000000` + `kMem2Size`), from `guest_abi/memory.h`. Same bounds as `eight_view_mode.cpp`'s `IsGuestPointer` today |
| `GuestRef<T>` | One field: `Get()`, `Set()`, `Address()`, and `Has`/`SetBits`/`ClearBits` for flag words |
| `GuestObject` | Base for every view: one `uint32_t` address, `Valid()`. Following a pointer from an invalid view gives another invalid view, so nothing is read |
| `ScopedGuestWrite<T>` / `ScopedGuestRestore<T>` | Writes a value (or only saves it) and puts the old value back at the end of the scope, including when an `AccessViolation` unwinds. `Restore()` puts it back early; `Dismiss()` keeps the new value |
| `Racedata`, `RaceScenario`, `ScenarioPlayer`, `Settings` | Race and menu scenario, the screen and local counts, each racer's screen, controller channel, kart, character and type, and the settings (game mode, `hudPlayerIds`, `cupId`, laps, seeds) |
| `Raceinfo`, `RaceinfoPlayer` | Race stage, each racer's finished flag and controller holder (`+0x48`) |
| `KartObjectManager`, `KartProxy` → `KartPointers` → `KartParams` / `KartStatus` | The kart chain, with the player index and the CPU/local flags named |
| `ClipInfoMgr`, `ClipInfo`, `CameraList`, `GlobalScreenCount()` | The culling data the 8-view pass reads and shifts |
| `ModelDirector`, `GameScreen`, `RendererNode` | Screen bits and ClipInfo of a model; a screen's size, position and index |
| `lakitu::Manager`, `lakitu::Player` | The 4-player array, the count, models, shadow and screen |
| `input::Manager`, `RealControllerHolder`, `GcnController`, `PadStatus` | Real holders, AI holders (`+948 + racer × 384`), Wii and GameCube controllers, pad statuses, the holder update flag |
| `item::Manager`, `ObjHolder`, `Object` | The 15 item holders and an item object's ClipInfo |

Every offset carries a comment that names the constant or function it comes from in the current code, or the note
that records it. No offset is new. Where the community decompilation and structure docs use another name for a field
(`localPlayerNum`, `playerInputIdx`, `gameType`, `raceNumber`, `lapCount`, `modeFlags`, …), the comment gives that name
and marks it **[unverified]** when this repo has no evidence for it. The kart chain's community names differ between
sources, so the header uses neutral names and documents the chain instead.

Two things to keep in mind:

- **`Settings::HudPlayerId(screen)` accepts screens 4–7**, because that is what the 8-view code does today: those
  four bytes are `CupId()`. This is [09-audit.md](09-audit.md) A5. The constants `kHudPlayerIdsInGame = 4` and
  `kHudPlayerIdsWithOverlap = 8` make the overlap visible. When A5 is fixed, limit the accessor to 4.
- **Reading a field of an invalid view isn't guarded** (it is a plain guest read). Check `Valid()` (or
  `if (view)`) where the old code checked `IsGuestPointer`.

## Rule for new code (Dec 3, 2026)

New or rewritten 8-player code reads and writes game structures through `mkw::` views, not raw
`Memory::Read32(x + 0x48)`. When a field it needs isn't in the header yet, add it to the header in the same
change, with a comment naming its evidence (a function address, a note, a playtest), plus a line in
`guest_types_check.cpp`. Raw reads stay fine for one-off diagnostics and for code that is about to be migrated
in its own step. This keeps the raw-offset count (about 1,300 across the 8-player files on Dec 3) from growing
while the sections below are moved one at a time.

## Progress

- **Step 0 (Dec 3, 2026):** `eight_view_mode.cpp`, `eight_view_menu.cpp`, `eight_view_picks.cpp` and
  `eight_view_cpu_picks.cpp` include the header, and their own `IsGuestPointer` forwards to `mkw::IsGuestPointer`
  (same bounds). The forwarding functions stay, so no call site changed.
- **Added (Dec 3, 2026):** `audio::RaceMgr` (screen count, listener data, positions), `audio::BudgetTable` (the
  sound budget's sizes), `audio::CharacterActor` (a racer's voice and the voice table), and the
  `DriverController` fields from the trick investigation (`Voice`, `LowDetail`, `FarLimit`, `FarFromCameras`,
  `ClipPointer`, `FullDetail`).
- **Migrated (Dec 3, 2026):** the driver-distance hook (`Driver_NearestCameraDistance_80787d18`), the sound
  budget (`AfterActorPosition`, `BudgetTable`, `Audio_RaceMgr_SortAndToggleActors_80712b58`) and the extra
  listeners' RaceMgr reads; `kRaceMgrScreenCount`, `kRaceMgrScreenData(End)`, `kRaceMgrPositions` and the
  budget row constants are gone.
- **Step 1 (Dec 3, 2026):** `WithScreenCountCapped` and `WithRealCupId` (`eight_view/screens.part.h`) are
  `mkw::ScopedGuestWrite`s on `RaceScenario::ScreenCount()` and `Settings::CupId()`, so the old value comes back
  even when a guest call inside throws. Headless 8P race: same log as before.
- **Typed-structs session, Dec 3, 2026 (one commit per step).** Each step was built with the PGO build and
  checked with the headless race (`MKW_EIGHT_VIEW=1 MKW_EIGHT_VIEW_PADS=1 MKW_EIGHT_VIEW_PADS_CPU=1
  MKW_EXTRA_PADS_FROM_PORT1=1 MKW_EXP_PAD_HOLD_A=1 --race-players=4 --race-cpu`, ~100 s), with
  `MKW_RACE_DETERMINISTIC=1 MKW_RACE_TRACE=1` added. The per-second trace of all 12 racers' places and progress
  matched the step 1 build line for line, as did the other `eight-view`/`boot-race` lines. Steps 5 and 9 were
  also run without pads 5-8 (no `MKW_EIGHT_VIEW_PADS_CPU`/`MKW_EXTRA_PADS_FROM_PORT1`), the "has no pad; it
  races as a CPU" path, and matched too. Frame times: no difference above the machine's noise (two A/B orders
  gave opposite results, ±5 ms, with other sessions' tests running).
  - Step 0: the core's `IsGuestPointer` is `using mkw::IsGuestPointer` (divider.part.h's definition is gone).
  - Step 2 (core only): `Scenario()` (typed), `RaceScenario()`, `PlayerEntry()`, `TeamsOn()`, `IsLocalRacer()`;
    `kRacedataPtr`, `kRaceScenario`, `kPlayers`, `kPlayerSize` are gone. `Activate`, `Deactivate`,
    `AssignSpectatorScreens`, `PickSpectated` and the race-finish/`Kart::Manager` hooks are in `screens.part.h`, which
    another session was editing; they still use the raw constants (`kScreenCount`, `kPlayerScreen`, `kHudPlayerIds`,
    `kCupId`, ...). `Settings::kModeFlagTeams` added to the header for `TeamsOn()`.
  - Step 3 (`name_balloons`, `results_music`): the type-local swaps (name balloons, minimap, results rows) and the
    TV racer's screenless swap are `ScopedGuestWrite`s; the results rows read the screen through `ScenarioPlayer`.
    The kart sound actor's `+0xE0` swap is left (no `KartActor` view yet).
  - Step 4 (`name_balloons`, `items`): `ShowSpectatorFinish`, `EightViewSpectatorsFinished` and
    `KeepAudioPlayersRacing` use `Raceinfo`/`RaceinfoPlayer::Finished()`.
  - Step 5 (`pads`, `race_input`, `reconnect`): `input::Manager::AiHolder`, `RaceinfoPlayer::ControllerHolder`,
    `GcnController` (channel 0 during updates is a `ScopedGuestWrite`), `KartObjectManager::Status(racer)` with the
    named CPU/local bits, `KartProxy` for the AI hooks; the pause menu's local count is a `ScopedGuestWrite`.
    `kGcnControllerSize`, `kRealHolderSize`, `kGcnChannel`, `kGcnStatus`, `kRaceinfoPlayerHolder`, `kPadStart`,
    `kTypeCpu` are gone. `KartFlagsAddress` stays (lakitu.part.h, step 6).
  - Steps 7-8 (`detail_culling`, one commit: they share the clip helpers and constants and were built and tested
    together): `ClipInfoMgr`/`ClipInfo`/`CameraList`/`GlobalScreenCount`, `ModelDirector`,
    `DriverController::ModelA/B`, `RendererNode`/`GameScreen`, `item::Manager`; the save/restore pairs around guest
    calls are `ScopedGuestWrite`s. Five of the six `kClip*` constants, `kCameraList*`, `kModelClipInfo`,
    `kClipDistances` and `Racedata()` are gone; `kClipStride` stays while `tv_director.part.h` reads it. `kCameraMode` (settings +0xC, "5 = course flyover") is left raw: the header calls +0xC
    `GameType` [unverified], and this code's evidence says camera mode, so the name needs checking first.
  - Step 9 (`boot_race.cpp`): `IsRam` forwards to `mkw::IsGuestPointer` (MEM1 and MEM2 now; was MEM1 only).
    `LinkPlayerId`/`LinkIsLocal` use `KartProxy`, `SetUpMenuScenario` writes through `Racedata::Menu()`, InitScreens
    and InitRNG use `ScenarioPlayer`/`Settings`, and `GMDataVS_CanRaceEnd` uses `Settings::HudPlayerId` and `Raceinfo`.
    All the scenario layout constants are gone. `ScenarioPlayer::Team()` and `Settings::BattleType()` added to the
    header for `SetUpMenuScenario`.
  - Seen while testing (not caused by this; same on the step 1 build): with no pads 5-8 in the headless race,
    racers 5-8 log "has no pad; it races as a CPU" but stay on the grid (progress 0.97 after 80 s). Fixed since
    in 6b9ce87.
- **Step 6 and the rest of step 2 (Dec 3, 2026, afternoon).** Built with ninja in `native-build` (PGO), once
  without and once with the change, and both raced headless as above; every trace line the two runs share
  matched, in both the default run and the run without `MKW_EIGHT_VIEW_PADS_CPU`. (That second run now gets
  the user's real pads 5-8; a controller unplugged during one run only added "pad disconnected" lines.)
  - Step 6 (`lakitu.part.h`): `lakitu::Manager`/`Player` (holder copy, count, players, models, shadow,
    screen); `KartFlagsAddress` is `KartStatusOf` (`KartObjectManager::Status`); the kart-local swaps in
    `CreateSpectatorLakitus` and `WithSpectatorKartsLocal` are `ScopedGuestWrite`s. `IsRamPointer` and the
    `kLakitu*`/`kKartLocalFlag` constants are gone.
  - Step 2, `screens.part.h`: `Deactivate`, `AssignSpectatorScreens`, `PickSpectated`, `Activate`,
    `CurrentScreenIndex`, `RemapModelScreen`, `LogRaceEndSettings`, `GameScreen::CalcDimensions`, the
    `Kart::Manager::__ct` and `RaceScene::OnEnter` swaps (now `ScopedGuestWrite`s), and
    `DriverController::Load`'s global screen count. Twelve raw constants are gone from the core
    (`kScreenCount`, `kGameMode`, `kCupId`, `kTypeLocal`, `kRendererScreen`, the `kScreen*` fields,
    `kGlobalScreenCount`). Still raw, because committed parts read them: `kLocalCount` (hud),
    `kPlayerScreen`/`kPlayerType`/`kHudPlayerIds`/`kTypeNone`/`PlayerEntry` (tv_tower), `kClipStride`
    (tv_director), `kModelScreenMask` (items).
  - Settled the same day: `GameScreen` +0x34 is a **u16** (note 01 [V], `dynamic_aspect.cpp`), so the header's
    `Flags()` is now a u16 with `kFlagDirty`; the header had it wrong as a u32, the code was right. Settings +0xC
    is one field under two names: the Racedata helper USA `0x8052D480` reads Racedata `+0xB74` and answers
    "automatic camera" for 1-4, and the culling code checks 5 for the course flyover. The header keeps
    `GameType()` with those values and `kGameTypeCourseFlyover`, and `kCameraMode` is gone. Same reads and
    writes as before (compile-checked; no race run for this one).
- **Last parts (Dec 5-6, 2026): `hud`, `items`, `tv_tower`, `tv_tower_rows`, `tv_director`.** New views in the
  header: `ui::Pane` (translation, scale, size, alpha, visible flag, name, child list), `ui::ControlGroup`,
  `ui::UIControl` (vtable, z positions, hidden byte, draw pass, sound ids, root pane, child group),
  `ui::ResultRow` (`CtrlRaceResult`), `item::PowMgr`/`PowScreen`/`GessoMgr`/`GessoScreen`,
  `audio::RaceMgr::LocalsRacing` (+41) and `Timer`. The pane and control reads in the HUD placement, the POW and
  Blooper screen bits, the TV tower's standings, the trace and the test switches go through them; the save and
  restore of the HUD's local count is a `ScopedGuestWrite`. Gone: `kLocalCount`, `kHudPlayerIds`, `kClipStride`,
  `kModelScreenMask` (core), the `kInfo*`, `kSettingsLapCount`, `kRaceCameraPlayer`, `kResultRow*`, `kCtrlHidden`,
  `kLiveSize`, `kPow*`, `kGesso*` and `kCtrlChildren` constants. Follow-up (Dec 10): `coin_matrix.part.h` now
  reads player type and screen through `RaceScenario::Player()` / `ScenarioPlayer`. Still raw:
  `kCtrlPass`/`kCtrlRootPane`/`kPaneTrans`/`kPaneScale` (kept in `hud.part.h` for `divider`, `wipe` and
  `reconnect`); vtable slot reads stay raw (code
  addresses, not fields). Built with ninja; `Pre-Playtest-Check -Quick` (M8, B8, C8) and `-Only M6TV,M8TV` pass.
  A/B deterministic trace (Dec 6, 06:00): identical to a build without the change, default and TV mode (all 87
  per-second traces, and the TV/tower lines, in the TV run).
- **Code layout:** since the split (README, "Code layout") each step below lands in the part for its section, e.g.
  culling and full detail in `detail_culling.part.h`, pads in `pads.part.h` and `race_input.part.h`.

## Not covered yet (on purpose)

Left out until a section that uses them is migrated, so each struct is added together with the code that proves it:
HUD controls and `nw4r::lyt` panes (`UIControl +0x84/+0xBC/+0x68`, pane `+0x2C/+0x44/+0x84/+0xBC`, material colours),
audio (sound manager `+0x6E4/+0x6BC/+0x8BC`, ambient voice outputs), the POW and Blooper managers,
the item warning manager, the wipe, the main-menu buttons, `SectionMgr`/`GlobalContext`/`SectionPad` from
`boot_race.cpp`, `RealControllerHolder +0x4/+0xC/+200` (used by `AttachFirstGcnController`, meaning not written
down), and the test switches' item inventory (`Item::Manager +0x14`, 0x248 per player).

## Migration plan

### Rules for every step

1. **One section per change.** One `// ----` section of `eight_view_mode.cpp` (or one function in `boot_race.cpp`),
   nothing else in the same change. Small diffs are easy to check by eye.
2. **Mechanical only.** Replace `Memory::Read32(x + kFoo)` with `view.Foo().Get()` and so on. Don't change logic,
   order, or which checks happen in the same step. When a step finds a bug, write it down and fix it in its own
   change.
3. **Same reads, same checks.** Where the old code checked `IsGuestPointer(p)` before reading, the new code checks
   `view.Valid()` at the same place. Where the old code read without a check, the new code reads without one too.
   Adding checks is a separate change (09-audit C, "guest writes without checks").
4. **Remove the old constant in the same step** once nothing in the file uses it, so the raw and typed versions of an
   offset never sit side by side for long. `guest_types_check.cpp` already checks that the typed offsets add up to
   the old raw values.
5. **Build and test between steps.** Build through the shared workspace. Then run the headless boot race from
   [06](06-eight-view-mode.md) (`MKW_EIGHT_VIEW=1`, `--race-players=4`, about 90 s) and compare the `eight-view` log
   lines with a run from before the step: same screen counts, same spectated racers, same Lakitu count, no
   `ERROR` lines, the race ends. For the pads sections, also run with `MKW_EIGHT_VIEW_PADS=1` and
   `MKW_EIGHT_VIEW_PADS_CPU=1` (racers 5–8 local, CPU-driven) and check that racers 5–8 finish and their holder
   switches after the line. Anything that touches input or the HUD also needs a short playtest by the user.
6. **Don't migrate while another session is editing the same section.** Coordinate through the notes folder.

### Known behaviour differences to watch for

The typed layer is identical to the raw code except for these, and each one should be noted in the change that hits it:

- `Racedata::Get()` and the other `Get()`s return an invalid view when the global isn't a guest pointer. The current
  `RaceScenario()` only checks `!= 0`. The two only differ for a garbage non-zero pointer, where the old code would
  have thrown `AccessViolation`.
- `boot_race.cpp`'s `IsRam` accepts MEM1 only. Switching it to `mkw::IsGuestPointer` also accepts MEM2 objects, which
  is the fix 09-audit C asks for. Do it as its own change, not as part of a rename.
- `WithScreenCountCapped`, `WithRealCupId` and the other hand-written restores now also restore when a guest call
  throws. That is the point of the change. Nothing else changes.

### Order

| Step | Section of `eight_view_mode.cpp` | What moves | Why this order |
| --- | --- | --- | --- |
| 0 | Includes, `IsGuestPointer`, `IsRamPointer` | Include `mkw/guest_types.h`; make the file's `IsGuestPointer` and `IsRamPointer` call `mkw::IsGuestPointer` (same bounds), then remove them | No behaviour change, and every later step depends on it |
| 1 | `WithScreenCountCapped`, `WithRealCupId` (top of file) | Both become a `ScopedGuestWrite` on `RaceScenario().ScreenCount()` / `Settings().CupId()` | Small, and it fixes a real risk (09-audit C). Used by many hooks, so a headless race tests it well |
| 2 | Top of file: `Racedata()`, `RaceScenario()`, `PlayerEntry`, `IsLocalRacer`, `Deactivate`, `AssignSpectatorScreens`, `PickSpectated`, `Activate`, race finish and `Kart::Manager::__ct` hooks | `mkw::Racedata` / `RaceScenario` / `ScenarioPlayer` / `Settings`; drops `kRaceScenario`, `kScreenCount`, `kLocalCount`, `kPlayers`, `kPlayerSize`, `kPlayerType`, `kGameMode`, `kHudPlayerIds`, `kCupId` | The scenario is read all over the file. Once this is done, later sections can take a `RaceScenario` |
| 3 | Name balloons, minimap, results rows (the type-local swaps) | `ScopedGuestWrite` on `ScenarioPlayer::PlayerType()` | Same pattern as step 1. Prepares 09-audit B4 (one role table) |
| 4 | Raceinfo readers: `ShowSpectatorFinish`, `EightViewSpectatorsFinished`, the race-stage reads, `ResetPerRaceState` | `mkw::Raceinfo` / `RaceinfoPlayer::Finished()` / `RaceStage()` | Four copies of the same chain become one call |
| 5 | Pads 5–8 | `input::Manager::AiHolder`, `RaceinfoPlayer::ControllerHolder`, `GcnController::Channel/Status`, `KartObjectManager::Status(racer).Flags()` with `kFlagCpu`/`kFlagLocal`; `KartFlagsAddress` becomes `Status(racer).Flags().Address()` | The most-edited part of the file. Do it only when the playtest fixes there have settled |
| 6 | Lakitu for the spectator screens | `lakitu::Manager` / `Player`; the kart-local swap in `CreateSpectatorLakitus` becomes a vector of `ScopedGuestWrite` | Contains the A1 holder copy. Keep the 4-player limit visible (`kMaxPlayers`) |
| 7 | Culling for screens 4–7 | `ClipInfoMgr`, `ClipInfo`, `CameraList`, `GlobalScreenCount`, `ModelDirector`, `item::Manager` | Runs every frame for every object. The views are inline and add no cost, but compare the profile (`MKW_PERF_STATS=2`, [07](07-profiling.md)) before and after |
| 8 | Full-detail drivers, model screen remap, shadows | `DriverController`, `ModelDirector::Flags`, `GameScreen`, `RendererNode` | Fewer offsets; can be done any time after step 0 |
| 9 | `boot_race.cpp` | `IsRam` → `mkw::IsGuestPointer` (its own change, see above), `LinkPlayerId`/`LinkIsLocal` → `KartProxy`, `SetUpMenuScenario` → `Racedata::Menu()`, `GMDataVS_CanRaceEnd` → `Settings::HudPlayerId` + `Raceinfo` | Separate file with its own tests (`--race`, `--race-cpu`) |

The HUD, audio, POW/Blooper, wipe and main-menu sections come after these. Each one adds its structs to the header in
the same change (see "Not covered yet").

### Checking names against the community decompilation

The **[unverified]** names only affect readability, not behaviour. To confirm one, find the field in the
decompilation or structure docs, then check that the offset matches this repo's evidence (a constant or a note). If
it matches, drop the mark. If the community uses a different offset, the repo's evidence wins, and the comment should
say so.
