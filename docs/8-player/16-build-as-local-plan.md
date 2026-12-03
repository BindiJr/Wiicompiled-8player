# 16. Building racers 5–8 as local players from the start: plan (Nov 30, 2026)

Part of the [8-player research notes](README.md). Draft by the audit session, for comment by the
rendering session. **Status: done; since Dec 3, 2026 the only path** (the `MKW_EXP_LOCAL_AT_BUILD` switch is gone). The
parity check, the fixes and the retired patches are in [20](20-local-parity.md). User playtest of that build
(Dec 1, 21:11): finish lines, Ghost Valley 2 Boos and laughter, kart detail, driving, tricks, items and Next Race
all work for players 5–8; the item-warning sound is not confirmed yet.

## Why

Today the race is built with racers 5–8 as CPUs. Their screens 4–7 are assigned after the camera
manager is built (`AssignSpectatorScreens`). Their scenario type and kart flags are switched to
local after the race is built (`InputManager_Update`). Everything the game decides at build time
from "local or CPU" and "which screen" is therefore decided wrongly for them, and patched afterwards
one piece at a time:

| Build-time decision | Patched today | Still wrong |
|---|---|---|
| Kart status `+0x14` bits `0x1`/`0x2` | swapped after the build | — |
| Kart status `0x4000` (`Kart::Sub::InitEntity`, USA `0x80591BE8`, local non-bike) | **can't**: setting it mid-race froze a pad-driven kart | the trick animation and other driver animations (T6) |
| `KartActor` / `CharacterActor` link (local bit, screen) | audio stage 2 relinks; voice fix | partly |
| `Item::Player +564` (screen) | per-call item bank | — |
| `Effects::Player` (racer-kind fields at construction) | not patched | trick sparkle (inferred) |
| Driver animation set (trick reactions) | not patched | T6 |
| Kart archives (full detail when the racer has a screen) | `FullDetailDriver`, `HasFullArchive` | T-pose history |

Building them as local from the start lets the game make every one of these decisions itself. It
retires the swaps above and stops the next one in this family before it's found by a player.

## What changes

At `Racedata::InitRace` (menu → race scenario copy), before anything race-side is built:

1. Racers 4–7 (players 5–8) get scenario type local (`+0x10` = 0) and screens 4–7 (`+0x5`).
   `hudPlayerIds[4..7]` = racers 4–7 (the 8-entry overlap with cupId stays, as note 14 found; the
   cupId readers are GP-only, note 13).
2. The screen count (`+37`) is 8 from the start (it already is in the race scene).
3. **The local count (`+38`) stays 4.** `RacedataScenario::ComputePlayerCounts` (USA `0x8052AC40`)
   would make it 8 from the types, so it's put back to 4 right after. Racedata `+38` sizes the
   HUD's per-slot arrays and the AI's local tables (note 13).
4. Their controller channel (`+0x6`) stays −1. Their holders are the extra pads' (`+0x48`, as now,
   set in `RaceinfoPlayer::__ct`). `EndRace` already gives their kart the AI holder.

What goes away afterwards: `AssignSpectatorScreens`'s deferral, the type and flag swap in
`InputManager_Update`, the per-call "local for this call" type swaps (B4: name balloons, minimap),
audio stage 2's relink, the voice fix, and the item bank's `+564` rewrite (the game's own value is
then 4–7, so the per-call bank can no longer key off `+564 < 4` and needs replacing; see question 2).

## The two open design questions

### 1. What a local racer 5–8 indexes at build

Every build-time reader of "local" or "screen" that indexes a structure sized 4. Known:

- **Covered** (grown or shadowed, notes 10, 13): Lakitu, POW, Blooper, item warnings, ClipInfo,
  ObjFIB, sound triggers, echo, ambience.
- **Covered by keeping `+38` = 4**: HUD per-slot arrays (page `+0x60`, `+468`, flag bytes `+96..+99`).
- **To check:** kart archive loading (hi-detail for every racer with a screen: memory for 8 full
  driver/kart archives, note 03), camera creation per screen (already 8), effect buffers per local
  player, `KartActor::Link`'s 4-local list (RaceMgr `+24..+36`, note 10: "no room"), the AI's local
  tables (indexed by local index, not racer).

Audio, at build (rendering/audio session, note 10):

- **Race audio's screen count stays 4.** `Audio::RaceMgr::__ct` copies racedata `+37` into its `+76`,
  which about a dozen audio loops use as the bound of 4-entry arrays (the 4 listeners at sound
  manager `+1764`, RaceMgr screen data, the item sound flags at RaceRSARPlayer `+21..+24`, ambience
  faders). `Audio_RaceMgr_ct_80710688` wraps the constructor in `WithScreenCountCapped`; that must
  stay with the switch on.
- **`KartActor::Link` for racers 5–8 as local:** screen 4–7 (`+179`) and `+224 = 1` from the game
  itself. Safe: `SoundTriggerMgr` and `EchoMgr` are grown when they're created inside
  `RaceMgr::__ct` (needs `EightViewScreenCount() > 4` by then: `g_state` is active from Activate), and
  ambience calls for screens 4–7 go to the shadow manager. `SetKartSound`'s 4-slot local kart list is
  simply full for them (it scans for a free slot below 4): no overflow; they stay out of it.
- **`CharacterActor::Link`:** `+1786 = 1` and `+1773` = 4–7. `+1773` only feeds the pan function
  (`0x806F2764`), which writes nothing.
- **Item sounds:** the bank keys off the racer's screen (4–7); the RSAR hooks take screen + 4 while
  `EightViewItemSoundBank()` is true.
- With the switch on, audio stage 2's relink and the voice fix don't run (they sit in the after-build
  flag swap, which the switch skips). Checked in the user's first run with the switch: triggers and
  echo grown, ambience shadow made, no relink/voice lines, no guard report.

Method: a test switch (`MKW_EXP_LOCAL_AT_BUILD=1`) doing steps 1–3 with guards (fill patterns after
every 4-entry block in notes 10, 13, 14; audio guards) and logging the first overrun. Run it before
any cleanup.

### 2. Screen numbers at build: 4–7, or bank-1 slot 0–3

- **4–7 with grown tables (proposed).** The game sees the real screen everywhere. It works where
  structures are grown or loop over the count. Wherever the game keeps a hard `< 4` (like
  `Item::Player`'s sound gate), it fails safely: it just doesn't act.
- Bank-1 slot 0–3 under `Scope(1)` at build: every per-racer build call for racers 4–7 would run in
  bank 1 and record screens 0–3. Their recorded screens would then be wrong everywhere outside a bank
  scope, and every later reader would need a scope. More hooks, and more places to forget one.

So: real screens 4–7 at build; banks only around runtime code with a hard `< 4` that matters (the
item sounds: key the bank off the racer's screen being 4–7 instead of rewriting `+564`).

## Test plan

CPU-driven headless runs hid the `0x4000` freeze, so every step is checked **pad-driven**:

1. `MKW_EXTRA_PADS_FROM_PORT1` hands port 1's pad to players 5–8, plus a scripted port 1 input
   (accelerate held, a steer pattern, trick presses at known ramps; extend the existing
   `MKW_EXP_PAD_HOLD_A` / trick-mash switches). Racers 5–8 must accelerate, brake, steer, and get
   camera follow and airtime equal to racer 1's (the trick log's airtime with the 12-frame cap
   raised).
2. The guards report nothing over a full race on 3 courses (Moo Moo Meadows, Coconut Mall, a
   course with half-pipes).
3. Then the user plays: tricks (animation, sparkle, jump length), voices, items, Next Race (F9),
   reconnect, pause.

## Steps

1. **Experiment:** the test switch above (steps 1–3 of "What changes"), the guards, the pad-driven
   script. Find every overrun and every freeze. (Audit session: switch and guards. Rendering
   session: audio guards and the scripted trick input.)
2. **Fix what step 1 finds:** grow, shadow or bank each structure.
3. **Turn it on by default,** and remove the swaps listed under "What goes away".
4. **Re-check** the user-visible list with a playtest.

Ownership: race build, scenario and HUD (audit session); audio, voices, tricks (rendering session).
The picks session (`local_15f5684e`) writes picks into racers 4–7 of the *menu* scenario; step 1
reads them there, so the two fit without overlap.

## Step 1 findings so far (audit session, Nov 30 evening)

The switch `MKW_EXP_LOCAL_AT_BUILD=1` is in `eight_view_mode.cpp` (`MakeSpectatorsLocalAtBuild`, called at
the end of `Activate`, right after `Racedata::InitRace`). It changes only the race scenario. The picks
session's writes to the menu scenario are unaffected.

- **Quick-start route (headless, `MKW_EXTRA_PADS_FROM_PORT1` + `MKW_EXP_PAD_HOLD_A`):** boots and races.
  Racers 5–8 stay pad-driven: the held pad drives them straight, with airtime equal to the switch-off
  baseline, so the AI isn't steering them.
- **Menu route (user playtests, 5 players): crashes at race start, every time.** The crash is in
  `AI::Manager::Init` → USA `0x8073169C` → `0x80731B44`, at the call through the vtable of the helper at
  `[AI::Manager +132] +360`; pc = 0, lr `0x80731C70`. It comes in `RaceScene::OnEnterEnd` after
  `GameScene::reinit` (the menu route's scene restart). The quick-start route has no restart, so headless
  runs never reach it.
- **What the helper is:** on the quick-start route, `[mgr+132]+360/+364/+368` are 48/44/44-byte helpers
  with vtables `808C5E10`/`5DD8`/`5DA0` (made in USA `0x80730E50`). On the menu route with the switch,
  `+360` is instead a 40-byte object with vtable `808C5D8C`, the class `AI::CPUDrivingRace::__ct`
  (`0x80726DE8`) installs; `AI::Player::__ct` calls that constructor 4 times. Its `+24` slot is 0.
- **Ruled out:**
  1. The local count used by the AI. Giving `AI::Manager::Init` the true local count changed nothing.
  2. The AI's own "real local" check. Hooking `KartAIController::IsRealLocal` (PAL `0x80726290`) to
     answer "not local" for racers 5–8 changed nothing (it's still in the code).
  3. `[mgr+132]+328..+352` as a 4-slot table: `+328` is an `AI::Player` field.
- **Next:**
  1. Run the same dump on the menu route **without** the switch (`MKW_TEST_AI_DUMP=1`), to see whether
     `+360` normally has the `808C5E10` helper there.
  2. Find which code installs `808C5D8C` into `+360`, or whether `[mgr+132]` is a different object type
     on the menu route.
  3. Then either fix the AI's view of racers 5–8 at that point, or apply the switch only after
     `AI::Manager::Init`.

  The dump code was removed with the `AI::Manager::Init` hook. To repeat it, hook `AI::Manager::Init`
  (PAL `0x80739328`; on the dispatch table, so it needs `LocalBuild.ps1`) and log `[this+132]+280..+372`
  and `this+20..+140` before calling the game's function.

## Menu-route crash: cause and fix (local-at-build session, Nov 30 night)

**Cause.** `AI::Manager::AddKartAIController` (USA `0x8072BC04`) calls USA `0x807315EC` (PAL `0x807414B8`)
for every kart once `[mgr+132]` exists. That function files the kart's AI controller in one of two
tables of the AI race sub-object `[mgr+132]`, 8-byte entries:

| Table | Offset | Slots | Count at |
|---|---|---|---|
| CPU | `+232` | 12 | `+376` |
| local | `+328` | 4 | `+380` |

It decides with `KartAIController::IsCPU` (USA `0x80721E1C`), which reads the race scenario type live
(`racedata +0x38 + racer * 0xF0 == 1`). It does not use `IsRealLocal`. With 8 local racers, the 5th local
entry is written at `+360`, over the helper pointer that `0x80730E50` made. `AI::Manager::Init` →
`0x8073169C` → `0x80731B44` then calls slot `+24` of that object (a CPUDrivingRace, vtable `808C5D8C`):
pc 0. `0x80731B44` also sizes its CPU work as (racer count − racedata `+38`).

The earlier "ruled out" items are explained:
- The `IsRealLocal` hook only changes which list `AddKartAIController` uses at `mgr+84` (12 slots). The
  `0x807315EC` call comes after that either way.
- The `+328` "AI::Player field": `AI::Player` has its own, similar layout. The `+328` at `[mgr+132]` is
  this local table.

Why headless runs never crashed: in boot-race (`--race-players`, with or without `--race-cpu`), racers
1–4 are CPU-driven and file as CPUs. So the local table never got more than 4 entries.

**Fix (in `eight_view_mode.cpp`, needs a full `LocalBuild.ps1`):**
- `AI_RaceTables_Add_807414B8` wraps the filing call. For racers 5–8 it sets their scenario type to
  CPU for that one call and restores local right after, so they go into the CPU table.
- To the AI they are now what they always were: CPU racers. That matches its 4 local slots (racedata
  `+38` stays 4) and `Init`'s CPU count.
- `KartAIController::IsCPU` is not hooked here. `boot_race.cpp` owns that hook for its CPU-driving test
  modes, and `IsCPU` = true elsewhere (`AI::Player` pre-race) means "the AI drives this kart".
- Which racers: `AiSeesAsCpu()`, meaning in `g_madeLocal` and still local. The existing `IsRealLocal`
  hook uses the same helper.
- Their scenario screen (`+0x5`) can't be used to pick them: it reads −1 again by the time the AI is
  set up (the screens 4–7 written at `Activate` don't survive to then). This matters for step 1's
  "screens 4–7 from the start" and should be looked at separately.
- This is a one-call swap, not a data fix. The AI's local tables are fixed at 4 slots, and racers 5–8
  must not be AI-driven, so filing them as CPUs is the consistent choice.
- Logs: `AI tables: racer N filed in the CPU table` per racer 5–8, and `AI init: cpu table …, local
  table …, helper +360 vtable … (intact|OVERWRITTEN)` per race start.

**Checked (headless, quick-start, switch on, 90 s):** racers 5–8 go into the CPU table and the helper
is intact. Racer 5–8 jumps with `MKW_EXTRA_PADS_FROM_PORT1` + `MKW_EXP_PAD_HOLD_A` are identical to the
switch-off baseline (racer 5: 9 and 6 frames; AI racers 12–13), so their pads still drive them, not the
AI.

**Not yet checked:** the menu route itself, and the user test plan (driving, trick animation and jump
on the first Moo Moo Meadows bump vs player 1, sparkle, voices, Next Race).

**User playtest, Nov 30 22:16 (log `base_1796094963_pid78912`):** the switch was **off** in that run. It
has no "local at build" line, and the old after-build swap ran ("racer 5 kart flags 00000001 -> 00000002").
The trick results it gave (bump jump not matching player 1, no trick sparkle, trick voice missing while
other voices play) are therefore the old path's known T6 symptoms, not a result for the switch. The menu
route didn't crash, and player 5 drove normally. F9 (`MKW_TEST_END_RACE`) logs "ending the race" but the
race goes on, headless too. `Raceinfo::CanRaceEnd` has no direct callers, so the game likely asks only
when a racer finishes. Reported to the audit session, which owns that switch.

**User playtest with the switch on, Nov 30 23:1x (log `base_1796098043_pid58096`, audit 22:27 exe):**
5 players, Moo Moo Meadows, menu route, two races (F9 → Next Race).

| Check | Result |
|---|---|
| Race start on the menu route | **Fixed.** Both races start. "AI tables: racer 5 filed in the CPU table (cpu 1, local 4)", "AI init: cpu table 8, local table 4, helper +360 … (intact)" |
| Player 5 drives (accelerate, brake, camera) | OK |
| Race 2 after F9 / Next Race | OK (switch re-applied, tables intact again) |
| Trick on the bumps | Player 5's tricks start where tricks are possible ("racer 5 trick starts (bike)" on the ramps); on the first bumps `trickable 0`, so no trick for anyone. The user still sees player 5's trick look different from player 1's |
| Trick sparkle, trick voice | **Still missing** for player 5 |

So the switch fixes what it changes at build for the AI and the kart flags, but not the trick's look, sparkle
or voice. Note that racer 5 was on a **bike**: `Kart::Sub::InitEntity` sets `0x4000` only for local
**non-bike** karts, so that flag isn't the missing piece here. The remaining differences come from what
draws and voices a trick (driver animation set, `Effects::Player`, `CharacterActor`), the rendering
session's area. The switch stays an experiment (not the default) until those are found: making it the default now
would retire the swaps without fixing the visible problem.

## The trick's look, voice and sparkle for racers 5–8 (rendering/audio session, Nov 30 night)

What `Kart::Trick::Start` (USA 0x8056F684; bike 0x8056FEF4) does besides the trick itself:

1. **Animation:** the DriverController ([kart pointers +20]) trick call, vtable +28 (USA 0x807C2E8C).
   It does nothing while DriverController **+168** (low-detail driver, set at `DriverController::Load`)
   or **+180** is set. +180 is set every frame (USA 0x807BC738) when the nearest camera is farther than
   the driver's limit (+172). The nearest comes from USA 0x807838E8, the least of the four distances in
   the driver's ClipInfo (+0x0C): **screens 0–3's cameras only**. Racer 5 is near only screen 5's camera,
   so its driver counts as far away and every trick call is ignored, whatever racer 5's build type. This
   is the "trick looks different" (no trick pose). It isn't something the switch can change.
   **Fix (built, not yet played):** a wrapper on that helper (PAL 0x80787D18) also takes the distances
   to screens 4–7's cameras from the spectator culling pass. `MKW_EIGHT_VIEW_DRIVER_NEAR=0` turns it off.
   The same +180 probably also turns off other driver animations up close on screens 5–8 (look-back,
   throws, being hit), so this may fix more than the trick.
2. **Voice:** `Kart::Link::PlayCharacterSound(11)` → CharacterActor (DriverController +12) case 11
   (USA 0x808621F8). It plays only with actor +177 = 0, **+1786** (player) set, +1788 = 0, and the
   Raceinfo player's +56 bit 0x2 clear. Under the switch `CharacterActor::Link` copies the kart's local bit,
   so +1786 should be 1. Which check fails isn't known yet.
3. **Sparkle:** not traced to a single gate yet. `Effects::Mgr::UpdatePlayersVisibility` (USA 0x806789BC)
   turns a racer's effects on only when the racer is among the nearest to one of screens 0–3's cameras.
   It never turns off a racer that has a screen of its own, so under the switch this is probably not
   it. The trick-landing effect (USA 0x8069F4C0, from `Movement::EndTrick`) checks Effects::Player
   +7/+37/+39/+40.

**Diagnostics:** with `MKW_EXP_TRICK_LOG=1`, each trick start now logs a line "trick log: racer N
driver low L far F full U pose P type T/V; voice actor A player P +1788 X +1791 Y queued Q; raceinfo
flags Z". Accepted animation: pose 30. One race comparing racer 1 with racer 5 shows which check still
fails for the voice.

**User playtest of the 23:27 build (switch off, log `base_1796099349_pid42300`):** player 5's tricks now
show the animation **and** the effect (the sparkle had the same cause). Still missing: the trick voice,
the drift sound, and drivers on screens 5–8 posing arms-out during the course flyover (audit T7a).

- **Voice and drift sound: the sound budget.** The trick log line for racer 5 read actor +177 = 1, with
  everything else in order (+1786 = 1, +1788 = 0, Raceinfo flags 0x1). +177 is the CharacterActor's
  LinkedRaceActor (+148) byte +29, set by `LinkedRaceActor::Toggle` (USA 0x806FBFCC) from
  `Audio::RaceMgr::SortAndToggleActors` (USA 0x8070B0B4). That function ranks actors by the shortest
  |dx|+|dy|+|dz| to the listener positions at RaceMgr +0x144 (screen count +0x4C, capped at 4) and
  mutes those past their budget. A sound heard only on screens 5–8 ranks as far away and gets muted.
  **Fix (built, not yet played):** while the sort runs, the actors' position getters (vtable +20: PAL
  0x80702668, 0x80701760, 0x807029CC, 0x807029D4, 0x80705394, 0x807056F4) write the nearest of all 8
  listener positions into every slot the sort reads, so its own minimum is the true one. The slots are
  restored after the sort. `MKW_EIGHT_VIEW_AUDIO_BUDGET=0` turns it off. With `MKW_EXP_TRICK_LOG` set,
  each change of a racer 1–8 voice's mute is logged ("audio: racer N voice ...").
- **Flyover arms-out (T7a):** +180 also makes the driver skip its animation (read in several
  DriverController updates, e.g. USA 0x807C3D38), because the game then draws the low-detail stand-in.
  Racers 5–8's single full-model drivers have no stand-in, so during the flyover (every camera far) they
  were drawn unanimated. **Fix (built, not yet played):** the nearest-camera wrapper answers 0 for a
  driver that `FullDetailDriver` set up as a single model (DriverController in r31 at the call).

**Playtest of the 23:39 build (log `base_1796100065_pid87596`):** player 5's voice lines work (sound budget
fixed). The flyover arms-out (T7a) is **not** fixed. Quick-start check (TrickTest 23:46, with
`MKW_EXP_FLYOVER_LOG=1`): the driver check runs during stage 0–1. Racers 5–8 are single full-model
drivers answered "near" by the wrapper. Racers 1–4 start "far" (nearest ≈1.3e9 against a limit of 1.6e7)
and turn near later. The quick-start route has no course flyover (its player intro shots look
animated), so the arms-out case needs a menu-route run with `MKW_EXP_FLYOVER_LOG=1`, plus which drivers
are affected (racers 5–8, or every driver seen on screens 5–8).

**T7a cause and fix (Dec 1, confirmed by the user's playtest at 00:0x):** the arms-out drivers were in the
course flyover, which a race from the menus plays in a scene built **before** 8-view is on (Racedata screen
count 1, `g_state.active` false). Racers 5–8 were plain CPUs with no screen there. Their full archives were
already loaded (ArchiveMgr hook, `WillBeSpectated`), but `DriverMgr::IsPlayerComputer` answered "low
detail", so their full models were drawn unanimated. The IsPlayerComputer hook now also answers 1 in that
scene for a racer that `WillBeSpectated` and has its full archive. It logs "driver: racer N set up for full
detail before 8-view (course flyover)" once per racer; `MKW_EIGHT_VIEW_FLYOVER_DETAIL=0` turns it off. The
earlier guess (the nearest-camera wrapper answering 0 for single full-model drivers) didn't fix the
flyover. It stays for now (harmless during the race), but nothing has shown it's needed; a candidate to remove.
