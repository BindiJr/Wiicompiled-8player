# 13. Race state and gameplay for 8 players: inventory and design (Nov 30, 2026)

Part of the [8-player research notes](README.md). The companion of
[10-audio-inventory.md](10-audio-inventory.md) for everything that isn't audio: the race scenario,
Raceinfo, karts, items, cameras, Lakitu, effects and the race HUD's per-player state. It answers
audit items A5 (hudPlayerIds/cupId overlap) and A6 ("4-entry arrays indexed by local players") from
[09-audit.md](09-audit.md), lists what the 8-view code covers today, and proposes one design in
place of per-call fakes.

Addresses are USA unless marked PAL. Hook names in `eight_view_mode.cpp` carry the PAL address.
**Verified** means read in the translated code (`build_shards/base_common`). **Inferred** means
it's my reading of the code, not yet confirmed in play. Nothing here was run.

## How the search was done (reusable)

The shards were flattened into one file with each line prefixed by its function address, so a
regex over the whole game takes about 4 s. The searches behind each table:

| Question | Search |
|---|---|
| Who reads `hudPlayerIds[i]` | `+ 2948)` (Racedata `+0xB84`). Every reader inlines `Racedata::GetPlayerIdOfLocalPlayer` (`0x8052D428`), so the list is complete for that accessor |
| Who reads a racer's screen | the inlined leaf `Racedata::GetHudSlotId` (`0x8052D3D0`, racedata `+ racer*240 + 45`) and `Kart::Link::GetScreenIdx` (`0x8058A5E0`, through the kart's camera) |
| Who reads the screen / local counts | byte reads of `+37` / `+38` in functions that load the Racedata pointer (`[0x809B8F68]`, `0x809C0000 - 28824` in the code), and `[0x808B0540]` (the global screen count copy) |
| Who reads the kart local bit | the inlined `Kart::Link::IsLocal` (`0x80589E2C`: KartObject → `+0` → `+4` → `+0x14 & 2`) |
| Who reads a racer's type | `racer * 240` together with a 32-bit read of `+56` (scenario player `+0x10`) |
| cupId readers | `+ 2952)` (Racedata `+0xB88`) and scenario-relative `+ 2920)` |

Indirect calls (vtables) are not followed, so a function that reaches a per-screen table only
through a virtual call can be missing. Each table says how complete it is.

## How the race state is put together

### Racedata race scenario (Racedata `+0x20`, USA instance pointer `0x809B8F68`)

| Field | Racedata offset | Scenario offset | 8-player value today | Notes |
|---|---|---|---|---|
| player count | `+0x24` (36) | `+0x4` | 12 | Many per-racer arrays are sized from this (verified for EffectSpawner, LeafEffect, TruckChimSmk, Effects::Mgr) |
| screen count | `+0x25` (37) | `+0x5` | **8** | Raised by `Racedata::InitRace` hook. Copied by `ScnMgr::InitScn` to the global `0x808B0540` |
| local count | `+0x26` (38) | `+0x6` | **4** (never raised for the race) | Raised to 8 only while the HUD is built (`WithHudLocalsRaised`) and to 5 around `RaceMenu::OnActivate` |
| raw count | `+0x27` (39) | `+0x7` | 2–4 | Must stay ≤ 4: 8 overran a driver table (note 06) |
| players | `+0x28 + i*0xF0` | `+0x8` | | `+0x5` screen (s8, −1 none), `+0x6` controller channel (s8), `+0x10` type (0 local, 1 CPU, 3 ghost, 4 remote, 5 none) |
| `hudPlayerIds` | `+0xB84` (2948) | `+0xB64` | `[0..3]` humans, `[4..7]` **written over cupId** | `u8[4]` in the game |
| `cupId` | `+0xB88` (2952) | `+0xB68` | holds racer ids 5–8 during the race | Real value kept in `g_state.savedCupId` |
| `gameMode` / `gameType` | `+0xB70` / `+0xB74` | `+0xB50` / `+0xB54` | 1 (VS) | |
| `modeFlags` | `+0xB90` | `+0xB70` | | bit 2 teams, bit 4 checked by `CanRaceEnd` |

Racers 5–8 (the "spectated" racers, screens 4–7) are built as CPUs (type 1, kart status `+0x14`
bit `0x1`). Their scenario screen `+0x5` and `hudPlayerIds[4..7]` are written when
`RaceCameraMgr::__ct` runs (`AssignSpectatorScreens`); in pads mode the first input update after the
race is built sets their type to 0 and the kart bits to local (`InputManager_Update`).

### Raceinfo (`0x809B8F70`)

`+0xC` `RaceinfoPlayer*` per racer (`+0x8` racer id, `+0x20` position, `+0x26` lap, `+0x38`
flags: `0x2` finished, `+0x48` controller holder), `+0x18` racer id per position (sized by player
count), `+0x28` race stage. Nothing in Raceinfo is per screen or per local player (verified for
`Raceinfo::Update` `0x8052E66C`, `RaceinfoPlayer::Update` `0x805307BC`, `EndLap` `0x8052FE70`,
`EndPlayerRace` `0x8052F124`): ranks, laps and standings are per racer and already sized for 12.

## Inventory

### 1. Per-screen arrays sized for 4 (write past the end with screen 4–7)

| Structure | Created by | Size | Indexed by | Screens 4–7 today |
|---|---|---|---|---|
| `Lakitu::Manager` players | `CreatePlayers` `0x8071A050` (loops player count, reads `hudPlayerIds`, takes a Lakitu per local kart) | 40 B, 4 slots `+0x14`, count `+0x24` | screen | **Covered** by a second 40-byte holder for screens 4–7. **Becomes a risk once racers 5–8 are local**: the game's manager then sees 8 local karts if `CreatePlayers` runs after the flip (it doesn't today: it runs at build). Verified |
| `Item::PowMgr` | `CreateInstance` `0x807D9614` (count from `+37`) | 40 B, `PowScreen*[4]` at `+0x18` | screen | **Covered (grown to 8)** |
| `Item::GessoMgr` | `CreateInstance` `0x807D5CC4` (count from `+37`) | 84 B, `GessoScreen*[4]` at `+0x44` | screen | **Covered (grown to 8)** |
| `Audio::ItemWarningMgr` | `CreateInstance` | 68 B, 4 warnings | screen | **Covered (grown)**; audio, see note 10 |
| `ClipInfoMgr` frustum array and per-object `u8[4]` flags, `float[4]` distances | `ClipInfoMgr::Update` `0x80783344` (global count) | 4 entries | screen | **Covered** by the two-pass update and the folding hooks (note 06) |
| `ObjFIB` per-screen state | `ObjFIB::InitSelf` `0x8079EAB4` (global count) | 4 | screen | **Covered** (folded) |
| ModelDirector screen bits `0x10000 << screen` | `ModelDirector::__ct` `0x80556F18`, `CreateScn` `0x80557B90` (global count) | 4 bits (16–19); bits 20–23 are other flags | screen | **Covered as a class** by `UpdateVisibility` and the POW/Gesso/Lakitu put-backs. Any new loop `for s < screenCount: Enable/DisableScreen(s)` still corrupts bits 20–23 (see `0x80795380` below) |
| `Pages::RaceHUD` per-slot flags (page `+0x60`) and 196-byte entries at `+468` | page build | 4 (inferred from layout; note 06) | local slot, loop bound = **local count** `+38` | Safe while `+38` stays 4. `BeforeControlUpdate` `0x8083525C` and `AfterControlUpdate` `0x80835A28` loop `0..+38` over them (verified) |
| `Item::Obj` spawn helper `0x80795380` | — | ModelDirector bits | loops `s < +37` calling `Enable/DisableScreen(s)` | **Latent**: inside a branch on `gameType == 6` and player types (verified branch, inferred not reached in a local VS race). If reached with 8 screens it clears bits 20–23 of item models |

### 2. Per-screen arrays sized from the count (grow by themselves)

These read the screen or player count when they allocate, so they already have 8 entries. Listed so
nobody "fixes" them.

| Structure | Created by | Sized by | Verified |
|---|---|---|---|
| `RaceCameraMgr` cameras (`+0x14`, `+0x18`) | `__ct` `0x8059D430` | `+0x1C` = global screen count (or player count for replay) | yes |
| `Effects::Mgr` per-screen sub-objects (`+0x9D8`) and per-racer `Effects::Player` (`+0x68`) | `Init` `0x806770F8` | screen count / player count | yes |
| `Effects::Player` per-screen effects (`+1828` = its screen) | `Reset` `0x8068A5D0` | every use bounds-checks against the count (`0x806A8694`, `0x8069AF94`, `0x8069B208`) | yes |
| `Objects::EffectSpawner` `+180`, `LeafEffect` `+188`, `TruckChimSmk` `+184` | their `__ct` | **player count** (12), indexed by screen | yes |
| `RaceBalloons` per screen | HUD build | HUD slot count (8 while built); camera index bounds-checked | yes |
| `GameScreenEffectsMgr` per screen (lightning flash) | race scene | screen count; `ObjThunder::ApplyToPlayers` `0x807A91C0` loops `+37` | yes (and checked in play, note 06) |

### 3. Readers of `hudPlayerIds` (A5)

Complete for the inlined accessor. "Index" is where `i` comes from.

| Function | Index | What it does with the id | 8-player status |
|---|---|---|---|
| `RaceCameraMgr::__ct` `0x8059D430` | camera `0..count` | camera target | **Needs [4..7]**. Covered (ids written before) |
| `Racedata::LoadNextGPTrack` `0x8052D480` (helper of `RaceCamera::Update`) | camera screen | "auto camera" unless local | Covered (hook answers 0 for 4–7) |
| `RendererRaceModels::vf_0x1c` `0x805A9494` | renderer's screen | per-player overlay draw | Reads [4..7] (spectated ids); works in play (inferred safe) |
| `WipeControl::OnUpdate` `0x8064E80C` | control `+0x174` | out-of-bounds wipe | Covered (run per spectator screen by hook) |
| `Effects::Sub9d8::Update` `0x8067998C` | screen (arg) | nearest-racer effect lists, arrays sized by player count | Reads [4..7]; safe (verified sizes) |
| `Lakitu::Manager::CreatePlayers` `0x8071A050` | slots | see table 1 | Covered by the holder |
| `RaceEndTallies::Init` `0x8077F2EC` | | end-of-race tallies, also reads the kart local bit | **Unknown**: read the loop bound next |
| `CtrlRaceBase::HudSlotColorEnable` / `GetPlayerId` `0x807E2674` / `0x807E2F4C` | control slot `+0x190` | HUD colour, player id | Needs [4..7]; covered |
| `RaceBalloons::Update` / `Init` / `OnItemObjTargeting` | balloon screen `+3` | name and item balloons | Needs [4..7]; covered |
| `CtrlRaceItemBalloon::OnUpdate` `0x807E7C94`, `CtrlRaceTime::*` | slot | | Needs [4..7] |
| `Pages::RaceHUD::OnInit` / `BeforeControlUpdate` / `HasPlayerRaceEnded` | slot, bounded by `+38` | | Sees [0..3] only |
| `GMDataVS::CanRaceEnd` `0x8053150C`, `GMDataGP::CanRaceEnd` `0x805313E0` | fixed 0 | team/mode check | Unaffected |
| `GPVSLeaderboardUpdate::Func_0x6c` `0x80859F10`, `0x8083A6DC`, `BattleLeaderboardUpdate::FillRows`, `TTLeaderboard::GetNextPage` | fixed 0 / 1 | standings for players 1–2 | Unaffected |
| audio (`0x8070A71C`…, `ItemWarning*`, `SoundTrigger*`, `RaceAmbienceMgr`, `RSARPlayer`) | | | out of scope (note 10) |

**Readers of the race scenario's `cupId`** (verified): only `Racedata::HandleRaceFinish?`
`0x8052D438` (already wrapped) and `RacedataScenario::UpdateFromPrevRace` `0x8052A698`. **Both act
only in GP** (`gameMode == 0`): they preload or pick the next GP course from the cup. So in VS the
overlap has no game reader left besides those already wrapped; the "team score screen" bug (note 06)
is unlikely to come from cupId (inferred). In GP the overlap would load the wrong next course.

### 4. Readers of a racer's screen (`GetHudSlotId`, `GetScreenIdx`)

Complete for the two accessors. A racer's screen is 4–7 for racers 5–8 once
`AssignSpectatorScreens` has run; anything that copied it earlier holds −1.

| Function | Uses the screen for | Bound | Status |
|---|---|---|---|
| `Item::Player::Init` `0x8078E6D4` → `+564` | item roulette and item-get 2D sounds (`0x8078F1D8`, `0x8078F200`, `Item::Player::Update`) | **game checks `< 4` (unsigned)** | Safe; racers 5–8 get **no roulette / item-get sound** (part of T1; audio) |
| `Item::ObjKouraRed::Update` `0x8079FBD4`, `ObjKouraTogezo::Update` `0x807A2470` | `ItemWarningMgr` entry `[screen]` | checks `>= 0` only | Covered by the grown warning manager |
| `Effects::Mgr::InitRace` / `UpdatePlayersVisibility` | effect "is local" flags per racer | `!= -1` | Safe |
| `Objects::EffectSpawner/LeafEffect::OnCollision`, `TruckChimSmk::__ct` | per-screen effect `[screen]` | sized by player count | Safe (verified) |
| `RaceCamera::Init` `0x80596FFC`, `0x80599BD0` | camera params | count | Safe |
| `Item::GessoScreen::UpdateModel`, `GessoMgr::ApplyBlooper`, `PowMgr::AnimateModel`, `PowScreen::UpdateModel` | per-screen POW / blooper | grown arrays | Covered |
| `0x807D8444` | camera `[max(screen,0)]` | camera count | Safe |
| `AI::Character::UpdateLookAtCamera` `0x807443D8` | driver head turn | `>= 0` | Safe |
| `0x8057DF18` | KMP `MSPT` holder `[screen]` | KMP count (inferred) | Inferred safe |
| `0x8076F0A8`, `0x8076FD20`, `0x80770128` (objects) | store the screen, then bounds-check | count | Safe |
| `Kart::BRRESHandle::__ct`, `Kart::Part::CreateModelDirectors`, `Create2ndModelDirector`, `DriverMgr::IsPlayerComputer`, `RaceScene::OnEnter` | build-time detail choices | | Covered (racers 5–8 have no screen at build) |
| `CtrlRace2DMapCharacter::InitSelf`, `CtrlRaceResult::Fill` / `0x807EB6FC` | HUD | | Covered by hooks |
| `Audio::KartActor::Link`, `CharacterActor::Link/Update`, `0x8070A9A8`, `RaceMgr::Calc` | audio | | note 10 |

### 5. Consumers of "local" after racers 5–8 are flipped (A6)

Readers of the scenario type (`+0x10`) or the kart local bit that run **every frame**, so they see
racers 5–8 as local in pads mode.

| Function | What "local" changes | Indexes a 4-entry table? |
|---|---|---|
| `GMDataVS::CanRaceEnd` `0x8053150C` | waits for every unfinished local racer (type read per racer) | No. With the flip the game itself already waits for racers 5–8, so `EightViewSpectatorsFinished` only matters without pads (verified) |
| `RaceinfoPlayer::Update` `0x805307BC`, `EndRace` `0x8052FCAC`, `EndLap`, `Raceinfo::EndPlayerRace` | per-racer timing, CPU takeover at the finish (keyed on channel `+0x6`, which stays −1 → hook) | No (verified) |
| `Kart::Collision::CheckItemCollision` `0x8056D72C` | item hit reactions | No (verified the branch) |
| `Item::PlayerObj::TrailUpdate` / `TripleTrailPrepare` / `SpinPrepare` | a local kart's trail sound/rumble call | No |
| `Effects::Items::Create/UpdateKaminariGumoVanEffect`, `0x806894CC` | thundercloud effect per racer | No (per-racer arrays) |
| `0x80588828` | sets the CPU bit when the kart isn't local | No |
| `Item::ObjKouraTogezo::CalcTargetedPlayerId`, `ObjKumo::Update`, `0x807D85A0` | targeting, cloud | No (per racer) |
| `KartAIController::IsCPU` / `IsRealLocal` | AI vs player steering | Hooked in `boot_race.cpp` |
| `AI` rubber-banding `0x8072A600`, `0x80731B44`, `0x80722738`… | read the **local count** `+38`, clamp to ≤ 4 (`0x8072A600`) or use `12 - locals` | Safe while `+38` stays 4; if it were raised, `0x8072A600` clamps but the others should be read first |
| `RacedataScenario::UpdatePoints` `0x80529E08` | after the race, points per racer | Inferred no; the type is restored at scene exit anyway (`RestoreRacerTypes`) |

Spot-checked, not exhaustive: about 80 functions read the type; build-time and online-only ones were
skipped. **No new overflow was found here**: the game's per-frame "local" code is per racer, and
the per-screen code checks the screen against 4 or a count.

### 6. Decided once, when the race is built

Racers 5–8 are built as CPUs and get their screens afterwards. These keep the build-time answer:

| Field | Set by | Value for racers 5–8 | Effect |
|---|---|---|---|
| `Item::Player +25` ("human") | `Item::Player::Init`, from `DriverMgr::IsPlayerComputer` | **1** (that hook answers 1 for full-detail spectated racers) | Item roulette and item logic already treat them as humans (inferred) |
| `Item::Player +564` (screen) | `Item::Player::Init` | −1 if items are set up before the cameras, else 4–7 (order inferred) | Either way the game's `< 4` check skips their 2D item sounds |
| `Item::Player +27` | same, kart status `== 1` | CPU | Inferred: CPU-only item behaviour |
| `Effects::Player +1828` (screen) | `Effects::Player::Reset` via the kart's camera | 4–7 once linked | Safe (count-checked) |
| `Effects::Player` local flags | `Effects::Player::__ct` (kart local bit) | CPU | Kart effects (drift sparks, boost) may use the CPU variant; to check against the T1 trick report |
| kart status `+0x14` | kart build | flipped to local by the pads hook | |
| Kart movement class | `Kart::Sub::Init` `0x8058F524` chooses a variant from a global set in `SetupPlayer` when a racer's type is local/remote | built as a CPU's | **Open**: whether offline local karts get a different movement class (the `*RealLocal` hop/wheelie variants). Worth reading for the trick report |

## What the current approach costs

The 8-view code already does both of the right things for some structures:

- **Grow** (POW, Gesso, item warnings): allocate room for 8 and let the game's own loops fill it.
  Sound, and needed only where the game sizes from the screen count but allocates 4.
- **Bank** (ClipInfo two-pass, audio listeners, the Lakitu holder): run the game's 4-screen code a
  second time with screens 4–7 presented as 0–3.

The fakes are elsewhere: `hudPlayerIds[4..7]` written over cupId and swapped back around readers
(A5), the type set to local around each HUD call while it is permanent in pads mode (B4), and the
Lakitu methods forwarded one by one. The search above shows the per-screen and per-local race state
is **small**: about 8 structures, all already handled or bounded by the game. The rest of race state
(Raceinfo, ranks, items, karts, effects) is per racer and sized for 12.

## Proposed design

1. **Keep two counts with two meanings, and never raise the local count `+38` for the race.**
   `+37` = 8 drives everything that is per screen and sized from the count (table 2). `+38` = 4 keeps
   every 4-entry per-local table in range (RaceHUD `+0x60`, `+468`, AI clamps, Lakitu manager). This is
   already the case; write it down as a rule and add a check (assert `+38 <= 4` in the race tick).

2. **Grow `hudPlayerIds` instead of overlapping cupId.** `hudPlayerIds` is the only 4-entry array in
   the scenario that screens 4–7 need. Two options, in order of preference:
   - **Bank it**: keep `hudPlayerIds[4..7]` in a runtime table and present it as `[0..3]` while the
     game runs per-screen work for screens 4–7. The readers that index by screen (table 3) are few and
     already have hooks or run inside a bank (camera manager build, camera update helper, wipe,
     balloons, renderer overlay). Then `WithRealCupId`, `savedCupId` and the `assigned` dance in
     `Kart_Manager_ct` go away, and GP becomes possible.
   - **Grow in place** is not possible: the scenario is a fixed 0xBF0-byte struct copied by
     `InitRace`, and settings fields follow the array directly.

3. **One bank switch for "screens 4–7 as 0–3"**, shared with the audio design in note 10:
   `EnterBank(1)` swaps in the bank-1 copy of each 4-entry per-screen structure (Lakitu players, the
   hudPlayerIds view, ClipInfo flags, audio rows) and `LeaveBank()` restores. The existing ClipInfo
   second pass and the Lakitu holder become users of it instead of separate mechanisms. Racers 5–8
   keep their real screen (4–7) in the scenario, because the per-racer and count-sized code in
   tables 2 and 4 already copes with it.

4. **Make racers 5–8 local once, at build time, inside bank 1**, instead of flipping after the race
   is built. With `+38` at 4 and the 4-entry structures banked, the build-time decisions in table 6
   (item "human" flag, effect local flags, movement class, Lakitu) can come from the game's own code
   rather than from the CPU path plus patches. The per-call type swaps (B4) are then unnecessary.
   Until then, the post-build flip is safe as far as this search goes (table 5).

5. **Leave the count-sized structures alone** (table 2) and keep **growing** only where the game
   sizes from the count but allocates 4 (POW, Gesso, item warnings), checking the grown block as now.

### Costs and risks

- Banking `hudPlayerIds` needs every per-screen reader inside a bank or behind a hook. Table 3 is the
  list; `RaceEndTallies::Init` and `CtrlRaceItemBalloon::OnUpdate` must be read first.
- Building racers 5–8 as local players runs the game's own local-only setup (`Kart::Player::Init`
  lights, `Effects::Player::__ct`, Lakitu `CreatePlayers`, archive loading) for 8 karts; each must be
  checked against the 4-entry list above before switching, as note 06 found for archives and drivers.
- A guard as in note 10: fill the bytes past each 4-entry structure (Lakitu manager `+0x28`, RaceHUD
  page `+0x64`) with a pattern in a test build and report changes.

## Open questions

- `RaceEndTallies::Init` `0x8077F2EC`: loop bound and table size (reads `hudPlayerIds`, the local bit
  and channel `+0x6`).
- `CtrlRaceItemBalloon::OnUpdate` `0x807E7C94`: eight compares against 4; which ones bound an index.
- `0x80795380` (item spawn): which `gameType` is 6, to confirm the screen-bit loop is never reached
  in a local race.
- Whether offline local karts use a different `Kart::Movement` variant (`Kart::Sub::Init`
  `0x8058F524`, global flags at `0x809BD178/9` set in `Kart::Manager::SetupPlayer`), which would
  explain part of the trick difference on screens 5–8.
- Order of `Item::Player::Init` vs `RaceCameraMgr::__ct` (decides whether `+564` is −1 or 4–7).
- Indirect-call readers: this search doesn't follow vtables; a guard build (above) is the backstop.
