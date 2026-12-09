# 64. Updating the karts in parallel by speculating and checking (feasibility, Dec 8, 2026)

Part of the [8-player research notes](README.md). Research only: no code, builds, test games or benchmarks.
Branch `w/kart-parallel`. Background: [53](53-draw-threads.md) (draw threads, on branch `w/draw-threads`),
60 (game-thread profile, on `w/native-audio-loops`), [61](61-mutex-fast-path.md), [62](62-sound-on-its-own-thread.md).

**How claims are marked.** **[code]** = read in the generated C++ (the Dec 7 build in `simdiff-course-ws`, NTSC-U,
with names from `projects/mkwii-ntsc-u/MAP.txt`) or in the runtime source. **[doc NN]** = taken from that doc's
measurements. **[inferred]** = my reading or estimate; nothing measured it. Addresses are USA unless marked PAL.

## Short version

**No-go.** Three reasons, each enough on its own:

1. **The pool is small.** All kart updates together cost **0.6 to 0.8 ms** of the ~9.4 ms game thread at 8
   karts [doc 17, 48, 60], about 70 to 100 µs per kart. At 12 karts that is about 0.9 to 1.2 ms [inferred]. Even a
   perfect 4-core split saves at most about 0.5 ms at 8 karts.
2. **The overhead is larger than the work.** Each kart job is about 1/10 the size of one screen draw. Doc 53's
   private-view machinery cost 2.4 ms a frame (refresh 1.0, write-back 1.4) to run 8 screen draws on private views,
   and a draw on a worker thread took twice as long as on the game thread [doc 53 §7-8]. Speculating on karts needs
   all of that **plus read tracking on every load**, which doc 53 never had. My estimate: a speculative kart job
   costs 2 to 3 times the serial job [inferred].
3. **Conflicts are not rare; they are the game.** Karts read each other in both passes (bumping, slipstream). Kart
   code starts sounds and effects from shared pools nearly every frame, and item hits draw from the race's
   random-number stream [code for the paths, inferred for the frequency]. With 8 to 12 karts in a pack, most frames
   would conflict and fall back, paying for the speculation and then for the serial run as well.

Expected net at 8 karts: between roughly **-0.3 ms (a loss)** when most frames conflict and **+0.1 ms** in the
best case [inferred]. The same effort spent on making serial kart code faster (native KCL queries, matrix math)
keeps exactness easy and is worth more. If this is ever revisited, start with the measurement probe in
section 8, not a parallel build.

Two smaller findings may be useful elsewhere: the per-kart **character animation** (`DriverController::Update`)
and **effect updates** may be visual-only work (doc 65's question), and a **deferred sound-call queue** would help
both this idea and doc 62.

## 1. Where the per-kart update is

The race update is `RaceScene::OnCalc` (USA `0x8054EE4C`, PAL `0x80554E6C`) → `RaceScene::UpdateRaceInstances`
(`0x8054EAB4`), which calls, in this order **[code]**:

| # | Call | USA | Static reach |
|---|---|---|---|
| 1 | `Raceinfo::Update` | `8052E66C` | 51 functions |
| 2 | `EntityManager::Update` (the spatial grid of karts, items, objects) | `80781580` | 1 |
| 3 | `ObjectsMgr::Update` (course objects) | `80816DE0` | 14 (mostly virtual calls) |
| 4 | `AI::Manager::Update` | `8072BE04` | 2 (virtual calls) |
| 5 | `DriverMgr::Update` | `80784818` | 1 |
| 6 | **`Kart::Manager::Update`** | **`805897C4`** (PAL `8058FFE8`) | **790 functions** |
| 7 | `Lakitu::Manager::Update` | `8071A290` | |
| 8 | `Item::Manager::Update` (item rolls, item objects) | `80790844` | 428 |
| 9 | `0x80816FAC` (unnamed) | | |
| 10 | `Effects::Mgr::Update` | `80678700` | |

**`Kart::Manager::Update` is not "one kart, then the next".** It has four parts **[code]**:

1. **Reset loop**, every kart: clears a halfword at +132 of a sub-object and sets six floats (+48 to +68) to one
   constant. Trivial.
2. **Pass A**, every kart: `Kart::Player::UpdateKartSub` (`80588690`), a tail call to **`Kart::Sub::Update`**
   (`8058FC5C`). This covers input (`Kart::Status::UpdateFromInput`, `KartAIController::Update`), all of
   `Kart::Movement::Update` (acceleration, steering, drift, boosts, slipstream, offroad, cannons, zippers, tricks),
   damage, respawn, and the physics step (`Kart::PhysicsHolder::Update` → `Kart::Physics::Update`).
3. **Pass B**, every kart: **`Kart::Player::Update2`** (`80588698`) → `Kart::Player::ApplyPhysics` (`805904D8`).
   This covers collision: kart against kart (`Kart::Collision::CheckKartCollision`, 5,139 statements, 38 indirect
   calls), against objects (`CheckObjectCollision`), against items (`CheckItemCollision`), wheels and suspension
   against the course (`WheelPhysicsHolder::Update`, `CourseMgr::UpdateKCL`), triggers and out of bounds,
   `ApplyCollisionForce`. After that come `Kart::Sub::UpdateTransforms`, `DriverController::Update` (character
   model animation) and `nw4r::g3d::ScnObj::SetMtx`.
4. **Serial tail**: `Kart::Damage::UpdatePOWParams` inlined (a global halfword countdown at `0x809BD0DA`), then
   `0x8059E3F8` on a global object at `0x809BD198` (a 600-frame counter that clears one byte at +830 of one kart in
   turn).

So the game already runs **all karts' movement, then all karts' collision**, with an implicit barrier between the
passes. Any parallel scheme has to split per pass: two parallel phases and two joins per frame. Pass B's collision
order is sequential by design: kart *j* sees kart *i* (for *i* < *j*) already pushed this frame [inferred from the
pass structure; section 3 row 5].

**Size [code]** (static closure over direct calls; it includes rare paths and does not follow the indirect calls):

| | Functions | Statements | Indirect call sites | Load sites | Store sites |
|---|---|---|---|---|---|
| Pass A (`Kart::Sub::Update`) | 600 | 134,849 | 268 | 15,100 | 6,586 |
| Pass B (`Kart::Player::Update2`) | 487 | 120,816 | 260 | 12,170 | 5,941 |
| Whole `Kart::Manager::Update` | 790 | 195,976 | 422 | 22,828 | 10,155 |

For comparison, doc 53's draw path was 322 to 831 functions. The kart closure is the same order of size.

**Cost [doc]:** `Kart::Manager::Update` is 0.8 ms (doc 17, older build), 4.9% ≈ 0.57 ms (doc 48), "karts 3.6%" ≈
0.58 ms (doc 60, geometry cache on, 9.4 ms busy). That covers 4 human and 4 CPU karts on the default M8 course.
**Per kart ≈ 70 to 100 µs** [inferred: divided evenly]. No profile splits pass A from pass B, or humans from CPUs.
CPU driving decisions sit outside this function (`Input::AIController::UpdateImpl`, in the input phase) [code:
`KartAIController::Update` inside pass A is 40 statements]. `Item::Manager::Update` (item rolls, item objects) is
separate as well, and part of doc 60's remaining "race" 0.4 ms.

## 2. What would have to be built (the scheme in the brief)

For each pass: give each worker its own copy-on-write view of guest memory (doc 53 stage 2/3 built exactly this:
`GuestFlat::InitializeAltViews`, one view per thread). Run kart *k*'s pass on a worker, record every word it reads
and writes, then validate in kart order on the game thread: kart *k* commits if nothing it read was written by a
kart before it in this pass. If anything conflicts, discard the speculation and run the pass serially, or re-run
only the karts that conflict, in order. Then write the committed words back to shared memory in kart order.

## 3. The shared state karts touch, and how often it would conflict

Found by walking the static call graph of both passes for shared managers [code]. The "how often" column is
**[inferred]** throughout: nothing measured it (section 8 is the probe that would).

| # | Shared state | Where (pass, path) [code] | How often [inferred] | Per-kart or replayable? |
|---|---|---|---|---|
| 1 | **Kart's own objects** (`Kart::Player/Sub/Movement/Physics/Collision/Damage`, hitboxes, wheels) | both | every frame, private | Already per kart [inferred from the object layout; a probe must confirm no two karts share a page *word*] |
| 2 | **Stack** | both | every frame | Per worker stack, as in doc 53 |
| 3 | **Course collision query scratch**: `CourseMgr::IsColliding*`, `KCLManager::IsColliding*FillInfo*/AddEntry`, `KCLController::FindTrianglesList`, `CourseMgr::UpdateKCL` → `KCLManager::Update` | A (`Movement::UpdateStickyRoad`, `0x8057F2D4`, respawn) and B (wheels, triggers) | **every kart, every frame**. Writes to manager-held result lists ("AddEntry") would be a write-write conflict on every frame | Probably privatizable: if each query clears and refills its lists, they are dead between karts. Each worker gets its own copy, like doc 53's per-screen scratch. Needs proof per global |
| 4 | **Entity grid queries**: `EntityManager::Prepare`, `PrepareFromEntity/FromSphere`, `FindEntitiesClose*`, `GetNext*`, `UpdateIndexes` | A (object KCL) and B (kart and item collision) | every kart, every frame | Query cursors look like scratch (privatize). `EntityManager::RemoveEntity` (item killed) is a real shared write |
| 5 | **Other karts' live state**: `CheckKartCollision` iterates `EntityManager::GetNextKartPlayer`; `Movement::UpdateSlipStream` reads race-wide tables (globals `0x809B8F68/70`) | B (bumping) and A (slipstream) | **whenever two karts are close**: most frames in an 8-12 kart pack, and every frame on the start grid | **No.** The original semantics is ordered (kart *j* sees kart *i*'s new state). A true conflict; fall back |
| 6 | **Item objects**: `Item::Manager::CheckKartCollision` → `Item::Obj::OnPlayerCollision/KillObj`, `Item::EVENTBuffer::QueueSendEntry`; `Item::Player::LoseItemFromDmg` → `Item::ObjHolder::Spawn` (shared pool); item kill from pass A (`0x8057AB84` path) | B, sometimes A | every frame reads the item list; writes on each hit, a few per kart per lap, more in battle | No: a hit changes what the next kart sees. Fall back on frames with a hit |
| 7 | **Race random numbers**: `DriverMgr::GetRaceinfoRandom` + `Random::NextFloatLimited` in the item-hit path | B | on item hits | No: the value depends on the position in one stream. Fall back |
| 8 | **Audio random**: `Random::NextLimited` in `Audio::CharacterActor::PlayCharacterSound` (a `Random` held at +24 of an audio object; whether it is per actor or shared is not checked) | A and B | on character voice lines | Per actor if it is per actor; otherwise as row 9 |
| 9 | **Sound starts**: `Audio::KartActor::Play{Boost,Ramp,Cannon,Horn,BushCollision}Sound`, `SetPitch`, `Audio::CharacterActor::*`, `SoundTriggerMgr::ApplyTrigger`, `Audio::Manager::WriteSeqVariable`, down to `nw4r::snd::SoundStartable::detail_StartSound`, the `SoundPlayer` priority lists and `SoundThread` | A and B | **frequent**: boosts, drifts, bumps, horn, terrain triggers | Only if deferred: record the call and replay it in kart order at commit. That works only for calls whose results the kart code never reads back, and starts write sound handles back into the actor. Otherwise each sound start is a serialization point. The sound mutex and the interrupt flag are process-wide [doc 62] |
| 10 | **Effects**: `Effects::Player::CreateAndUpdateEffectsByIdx/UpdateEffectsByIdx/FollowFade…` (via `0x806AE924`), `Effects::Mgr::CreateOneTimeEffect` → `EGG::EffectManager::CreateEffect` (shared emitter pool), `Effects::Mgr::UpdatePlayerFrom{Wheel,Kart}Collision` | A and B | **frequent**: sparks, dust, splashes | Per-player effect objects, but creation takes slots from a shared pool, and the slot order matters later (doc 53 stage 3 failed on exactly this: effect order). Deferrable only if effects are proved visual-only (doc 65) |
| 11 | **Rumble**: `Input::ControllerHolder::RequestRumble` → `RumbleController` | A and B | on bumps and boosts | Per controller; output only. Easy to defer |
| 12 | **Lakitu**: `Lakitu::Manager::ToggleVisible`, `DoEnableRespawnAction` | A | on respawn | Per player slot, but through one manager; rare |
| 13 | **Finish order**: `RaceinfoPlayer::EndRace` → `Raceinfo::EndPlayerRace` (reached from `Kart::Status::ApplyStartBoost` → `RaceinfoPlayer::UpdateRealLocal`) | A | once per kart per race | True order dependency (two karts finishing in one frame). Rare; fall back |
| 14 | **Model matrices**: `DriverController::Update` → `TicoModel::Update`, `PSMTXConcat`, `ScnObj::SetMtx` | B | every frame | Per kart's own models [inferred]; see section 7 |
| 15 | **Heap** | | allocation and free are about 0 in a race [doc 60 §7] | Not an issue; the pools in rows 6 and 10 are the issue |
| 16 | **OS state**: interrupt flag, current-thread word, mutexes | through sound and hooks | frequent (row 9) | The flag is process-wide [doc 62]; doc 53 stage 3 made it per thread for draw threads |
| 17 | **Our own hooks on the path** (8-player items, audio 3D, Lakitu, pads parts in `runtime/src/hle/eight_view/`) | both | every frame | Must follow the worker's view, as doc 53 stage 2 arranged for the draw |

**Bottom line of the table.** Rows 3 and 4 would conflict on 100% of frames as they stand, but they can probably be
privatized. That still leaves **rows 5, 9 and 10 firing on most frames**, and none of them can be made per-kart
without changing what the game computes. Row 5 is the physics itself.

## 4. Could those be made per-kart or replayed in order?

- **Scratch (rows 2, 3, 4): yes, probably.** This is doc 53's "per-screen scratch" class: each worker gets its own
  copy, and nothing is written back. It needs a proof per global that the value is dead between karts (written
  before read in each query). The probe in section 8 would find them.
- **Output-only calls (rows 11, and 9 if no result is read back): replayable.** A per-worker call log replayed in
  kart order at commit. Sound is the hard half: `detail_StartSound` fills in handles the actor keeps and checks
  later. A deferred start would need the handle allocation made deterministic and moved to commit time. That is a
  change to nw4r's sound player, and one doc 62 already found too risky for one thread.
- **True order dependencies (rows 5, 6, 7, 13): no.** The game's answer depends on kart order. Speculation can
  only detect these and redo the work. Row 5 is the common case.
- **Effects (row 10): only if visual-only.** If doc 65 shows effect state never feeds back into the simulation,
  effect calls can be logged and replayed in order like sound. If not, they are row-5-like.

A finer-grained fallback (commit karts in order and re-run only the karts whose read set hit an earlier kart's
write set, as optimistic transaction systems do) helps when conflicts are sparse. With packs of 3 to 6 karts
bumping and slipstreaming, re-runs chain through the pack and the pass goes mostly serial again [inferred].

## 5. What translator instrumentation would cost

**Coverage is easy [code].** Every guest memory access in translated code goes through the inline helpers in
`runtime/include/guest_abi/memory_access.h`: `FlatRead8/16/32/Float32/Float64`, `FlatWrite*`, the check-free
`FlatWriteRam*` for proven-RAM stack slots, `ResolveRangeHost` with `Read/WriteResolved*` (stack frames:
`UpdateSlipStream`'s prologue uses them), paired-single `PsqL/PsqSt`, and `FlatZero32` (`dcbz`). Doc 53 stage 2
showed the way to get a second variant without touching the emitter: compile the same generated source again
with a define (`MKW_ALT_TRANSLATION`), rename the functions, and give them their own dispatch table [doc 53 §7].
A third "spec" variant would redefine the helpers to log. Expected cost [doc 53 numbers, scaled]: about
800 to 1,000 extra functions, about 10 MB of C++, about 75 CPU-seconds to compile, and +5 to 6 MB of exe.

**What it does not cover [code + inferred]:** natives and hooks on the kart path (sound natives, mutex hooks,
`memcpy`-style natives, our 8-player hooks). They reach memory through `Memory`'s tables, not the helpers. Each
needs its own logging or must be a serialization point. In pass A and B that is mostly the sound path (row 9).

**Per-access cost [inferred].** Word-granular sets are needed. Different karts' objects, the item pool and
manager scratch share pages, so page-granular tracking would report false conflicts all the time. A per-page
1-bit-per-word bitmap (128 bytes per touched 4 KB page) costs a page-table load, a shift and an OR per access:
about 1 to 2 ns, against a plain load or store that usually hits L1 in under 1 ns. One kart's update makes
roughly 10,000 to 30,000 guest memory accesses (70 to 100 µs of translated code at 1 to 2 ns a statement, and
about 17% of statements are loads or stores per the site counts above: 33,000 of 196,000). Logging therefore adds
about 10 to 60 µs per kart, **+15% to +60%**. On top of that come the view costs doc 53 measured: page refresh and write-back
(stage 2: 2.4 ms for 8 draws), and a draw on a worker running at about half speed (stage 3: 1.3 against 0.7 ms per
screen). Validation (intersect each kart's read bitmap with the earlier karts' write bitmaps over the touched
pages) and the ordered write-back add tens of µs per pass on the game thread.

**Rough frame model, 8 karts, 4 workers, one pass (≈0.3 ms serial) [inferred]:** each worker runs 2 karts at
2 to 3 times the serial cost (≈150 to 220 µs), plus thread wake-up, refresh and diff (≈20 to 50 µs), plus
validate and commit on the game thread (≈30 to 50 µs). That is ≈200 to 320 µs against 300 µs serial. **About
break-even when nothing conflicts, and +200 to 300 µs (a loss) on every frame that conflicts**, because the
serial pass still has to run.

## 6. How exactness would be checked

Exactness is by construction if the conflict detector is complete. The checks prove the detector:

1. **`Test-SimDiff`** (replay a race, nothing may differ) with the switch on: must PASS.
2. **A sensitivity test:** a debug switch that commits *ignoring* detected conflicts must make `Test-SimDiff`
   **fail** on a pack-racing replay. If it still passes, the test cannot see the conflicts and check 1 proves
   nothing.
3. **A check mode like doc 53's `check2`:** run each kart speculatively into a private view and discard it, run
   the real serial pass, and compare word for word the words the speculation wrote against the serial pass's
   final values for karts that validated as conflict-free. Also compare the logged sound, effect and rumble call
   sequence against the serial order.
4. `Pre-Playtest-Check -Only M8,B8` and Visual-Check, switch on and off.
5. Battle (balloon, coin) separately: more item hits, so more conflicts (rows 6 and 7).

## 7. Simpler slices noticed on the way

- **Character animation looks visual-only.** `DriverController::Update` (`807BC900`, reaching `TicoModel::Update`
  and a 1,813-statement `0x807BCAD0`), `ScnObj::SetMtx` and `Kart::Sub::UpdateTransforms` sit at the end of pass B
  and write the kart's and character's model matrices [code for the calls]. If nothing in the simulation reads
  them back [inferred: not checked], they are candidates for doc 65's visual-only rule: run them after all karts'
  physics, batched or on another thread, with no speculation. Their cost is unknown. A sampler focus line on
  `DriverController::Update` would size it before anyone builds anything.
- **Effect updates from kart code** (row 10) are the same question as doc 53 stage 3's blocker. One doc 65
  answer serves both.
- **A deferred call queue for sound starts** (row 9) would be the shared building block for this, for doc 62 (sound
  on its own thread) and for draw threads. Its hard part, deterministic handle allocation at commit, is the same in
  all three.
- **Serial speed-ups inside the karts are the better use of the time.** KCL queries run several times per kart
  per frame in both passes (`KCLManager::IsColliding*`, `KCLController::FindTrianglesList`). A native KCL query,
  checked by comparing its result block word for word against the translated one, stays exact as easily as doc
  60's native sound loops. A sampler focus run on `Kart::Manager::Update` (pass A against pass B, KCL share) would
  say whether that is 0.1 ms or 0.3 ms.

## 8. Size, verdict and smallest prototype

**Size [inferred]:** large. Spec variant of the translation, 2 to 3 days (doc 53's pattern exists). Runtime:
worker pool, per-worker views (exist from doc 53 stage 3, parked), logging helpers, validation, ordered commit,
fallback, per-thread OS state, hooks on views: 2 to 4 weeks. Then making conflicts rare (privatizing KCL and
entity scratch, deferring sound and effects, deterministic sound handles): several more weeks, each piece its own
exactness project. Expected gain: at most about 0.1 to 0.3 ms at 8 karts and perhaps 0.5 ms at 12, and plausibly
a loss given rows 5, 9 and 10.

**Verdict: no-go.** It is not worth building at 8 karts. At 12 it is still not worth building before the draw
(doc 53), sound (doc 62) and the serial kart hot spots above have been worked through.

**If it is revisited (smallest first step, measurement only, no parallelism):**

- **Stage 0, about 1 day, no new translation:** reuse doc 53's write-watch probe (`draw_threads_probe.part.h`:
  snapshot, run, compare MEM1/MEM2 word by word). Bracket each kart's pass-A and pass-B call instead of each
  screen draw. Output: per-kart write sets, classed as *own*, *written by several karts* (scratch candidates or
  real conflicts), *written by one kart and changed by another later in the pass*. This needs no read tracking and
  already answers rows 1, 3 and 4.
- **Stage 1, about 3 to 4 days:** the spec compile with read logging, still run serially in kart order, writing
  per-frame "would this frame have committed?" counts (with rows 3 and 4 treated as private) to a CSV, for
  M8, B8 and a 12-kart race if one exists.
- **Go on only if** at least 90% of frames would commit, and the kart pool at 12 karts is at least 1 ms.

## Not answered

- No profile splits pass A from pass B, or humans from CPU karts; per-kart cost is an even division.
- Whether the audio `Random` (row 8) is per actor or shared.
- Whether `CheckKartCollision` also *writes* into the other kart (it at least reads it). Either way the pass is
  order-dependent.
- Indirect calls (422 sites) were not followed, so the shared-state list is a lower bound.
- Conflict frequencies are reasoned, not counted. Stage 0 or 1 above would count them.
