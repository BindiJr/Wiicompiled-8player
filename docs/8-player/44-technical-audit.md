# 44. Independent technical audit of the 8-player fork (Dec 6, 2026)

Part of the [8-player research notes](README.md).

This is a read-only audit of the 8-player fork, checked against its upstream baseline. It covers memory safety,
undefined behaviour, concurrency, rendering, resources, performance, maintainability and leftover 4-player assumptions.
**No production code was changed, and nothing was built or run.** Every finding comes from reading the code.

## 0. Scope and method

| | |
| --- | --- |
| Upstream baseline | `patchzyy/Wiicompiled` `a0f1cf1` (= `origin/main`, merge-base of `HEAD`) |
| Fork | `eight-player-split-screen` at `a15b539` **plus the uncommitted working tree** (about 45 modified and about 10 new files at audit time) |
| Fork size | 136 files, +29,498 / −1,186 lines in `runtime/`, `Launcher/`, `translator/`, `projects/` |
| Renderer submodule | `aurora-main`: fork `BindiJr/aurora-wiicompiled`, 22 commits plus working tree over `patchzyy/aurora-wiicompiled` `origin/main` (42 files, +2,811 / −438) |
| Method | Four parallel reviews, one per area: (1) guest memory and UB, (2) concurrency and resources, (3) the GX and render path, (4) 4-player assumptions, race logic and maintainability. The lead reviewer re-checked the main claims against the source (marked ✔ below) and did the test and CI review directly |

**Line numbers** refer to the working tree on Dec 6, 2026. The working tree is uncommitted and changing, so treat
them as anchors and search for the quoted code.

**Severity:**
- **Critical:** silent corruption or a crash in normal play.
- **High:** corruption, a crash or a broken race that depends on plausible conditions.
- **Medium:** wrong behaviour, a hidden failure mode, or a design that blocks stated goals.
- **Low:** robustness, performance or cleanup.

**Confidence:**
- **Confirmed:** the code path was traced end to end. This does *not* mean it was seen at runtime.
- **Suspected:** the reasoning holds, but it depends on guest-game behaviour or timing that cannot be settled without
  disassembly or a run.

**Origin:**
- **Fork:** introduced by this fork.
- **Upstream:** present at `a0f1cf1`.
- **Mixed:** an upstream call site that the fork's change makes hazardous.

### Context that shapes severity

- Every `Memory::Read*`/`Write*` call checks the address against the region map and throws `Memory::AccessViolation`
  outside it (`runtime/include/guest_abi/memory.h`). A wild guest pointer is therefore a fatal exception, not host UB.
  **The real hazard is a write that stays inside MEM1/MEM2 but lands in the wrong guest object.** Nothing catches those.
- Host-side `std::array`s indexed by screen, racer or slot were found to be bounds-checked wherever they were traced:
  `RaceTable`, the spectator clip and distance arrays, award rows, HUD colours, the Lakitu flags.
- Float type-punning uses `std::memcpy`, so no strict-aliasing UB was found.
- The `mkw::ScopedGuestWrite`/`ScopedGuestRestore` RAII helpers (`guest_types.h:160-208`) are correct. Most of the
  findings below are places that do **not** use them.

---

## 0b. Status overview (Dec 6, 2026, evening; updated after cbd642b)

Where every finding stands. The sections below keep the original findings as written, with corrections
inline.

**Key:**
- **237dd57 / 837bc5a / 896b382 / cbd642b:** committed and pushed (`237dd57`: P0 and batch 2; `837bc5a`: round 3;
  `896b382`, with aurora `22002e9`: rounds 4 and 5, the A8 view rings, the env registry, the sim-diff
  tooling, driver dice, and the input, diagnostics and GX sessions' work; `cbd642b`: D7 first pass, A7, the
  A5 wipe and HUD scopes).
- **reviewed:** looked at; no change needed (the reason is given).
- **wrong:** the finding itself was mistaken.
- **open:** not done yet.

### Findings

| ID | What | Status |
| --- | --- | --- |
| A1 | Grown managers fail open | **237dd57**: every allocation of the size is grown and checked, misses log ERROR. The heap check (**837bc5a**) catches an overrun in headless runs |
| A2 | Racers 5-8 local vs LocalCount 4 | **837bc5a**: inventory [note 46](46-localcount-inventory.md), 32 functions, no new overflow. The one vtable-only getter was judged not worth a hook. The hook-check part was **wrong**: upstream already refuses a stale dispatch table |
| A3 | hudPlayerIds over the cup id | **237dd57**: bounded (throws past slot 8). Keeping screens 4+ in host state only is **open**, together with D7 |
| A4 | Shadow SoundMgr pointer | **837bc5a**: full-size zeroed shadow, RAII swaps |
| A5 | Hand-written restores, throwing destructor | **837bc5a**: RAII sweep, `ScopedValue`, `RestoreMask`. **cbd642b**: the wipe and HUD pane restores |
| A6 | Reconnect glyph restored after free | **237dd57**: restored at every section exit |
| A7 | ClipInfo out-of-bounds writes in ScreenCheck | **cbd642b**: the read is redirected to a word of ours, no write past the ClipInfo |
| A8 | Smaller memory items | View rings from the model's heap: **896b382**. ScreenCount kept for teardown and award racers local: **reviewed** (intended; the next InitRace resets both). Unchecked indexed accessors: **done, Dec 6** (`CheckIndex` in 12 accessors with a fixed game-side size: one log line per accessor, a debug build asserts; ClipInfo and RaceCameraMgr left unchecked because 8-view uses their slots 4-7) |
| B1 | Joinable threads at `std::exit` | **237dd57** |
| B2 | Gamepad name pointer dangles | **237dd57** |
| B3 | SDL event queue can drop hot-plug | **896b382** (input session) |
| B4 | Core placement pins any thread | **896b382** (round 4) |
| B5 | Sampler, problem report, lights thread, LED, containers | Sampler and problem report: **896b382** (diagnostics session). Lights thread and LED: **896b382** (input session). Containers growing per reconnect: **closed, Dec 6**. `g_aHeld` was already rebuilt from the present controllers each update (now reuses its map instead of allocating). `pad_cache` `g_names` keeps old names on purpose (callers hold their pointers; a few bytes per reconnect); `s_seen` is debug-only and capped at 400 |
| C1 | Vertex-copy tests dropped in the merge | **896b382**: `mkw_gx_vtx_shadow_tests`, 17 cases (GX session; see its status section below) |
| C2 | Vertex copy at GXEnd and with invalid types | **896b382** (GX session) |
| C3 | Two display-list caches, two trust policies | **896b382** (GX session) |
| C4 | Draw replay, staging buffers, pipeline reuse, quick_check, allocations | Draw-replay invalidation: **896b382** (GX). Per-frame allocations: **896b382** (diagnostics). `drawsBlocking` reuse: **done, Dec 6** (an identical config is looked up again when draws turn blocking). `quick_check`: **done, Dec 6**, the shader cache's second check removed (~50 ms per start on a 110 MB cache, warm; the one check left is ~60 ms). Staging buffer count: **open**, not measured, stays 5 (comment corrected). Layout shadows, GXGetVtx always syncing: **open**, low |
| D1 | TV director state across races | **837bc5a** |
| D2 | Item::Player +564 rewritten | **837bc5a**: restored after each hooked call |
| D3 | Mode flags without scope guards | **837bc5a** |
| D4 | Replays don't record who is human | **837bc5a**: race files v3 |
| D5 | Solo testing saved and read live | **237dd57**: latched per race, banner. Not keeping it across launches is **open** (the user's call) |
| D6 | 102+ environment switches unchecked | Registry, log, test-switch key and banner (steps 1-3, [note 47](47-env-switches.md)): **896b382**. Converting the remaining direct reads (step 4): **open**, after a commit |
| D7 | No central player-count constant | **cbd642b**, first pass: `runtime/src/hle/eight_view_counts.h` (`kNativeLocals`, `kMaxLocals`, `kExtraLocals`, `kMaxScreens`), used in the pad, race-input, race-table, reconnect, results, screens and picks code and in `input/pad.cpp`. Menus, HUD, TV and culling still have literals: **open**, convert when next touched |
| D8 | USA vtable constant on PAL | **896b382** (round 5) |
| D9 | Frame-counted pause wait | **reviewed**: it counts while the race is paused, so a race-step count would never time out. Kept |
| D10 | Never-reset statics | **896b382** (round 5): the test-switch counters reset per race |
| E1 | `.part.h` units, no seams for tests | **open** (maintainability) |

### Backlog items that turned out differently

- **P0-3, hook self-test:** **wrong.** Upstream already validates the dispatch table at startup.
- **P1-6, CI on the fork branch:** **wrong.** `package.yml` already runs the Windows tests on every push.

### Verification ideas (section 3)

| Item | Status |
| --- | --- |
| 2. Port upstream's vertex-copy tests | **896b382** (C1) |
| 4. Guest heap check | **837bc5a** (`MKW_GUEST_HEAP_CHECK`) |
| 5. ERROR lines fail the pre-playtest check | **837bc5a** |
| 10. Deterministic replay in the headless set | Partly: race files v3 (**837bc5a**) and the per-tick trace (**896b382**) |
| 11a. Simulation diff, 8-view on vs off | Tool **896b382** (`Launcher/Test-SimDiff.ps1`). It matches for 28 s. Driver animation dice fix **896b382** (all drivers' animation rolls on a private state). The rest of the hunt is scheduled overnight (Dec 7, 04:15); see "Sim diff status" in section 3 |
| 6, 7, 8. ASan, UBSan, TSan | **open** |
| 9. Static analysis | **open** |
| 11b, 11c. Golden images; the GX check mode across courses | **open** |
| 12. Region address table test | **open** |

## 1. Findings

### A. Memory safety and undefined behaviour

#### A1. Size-matched allocation growth "fails open": the game still overruns the 4-screen block
- **Severity:** High. **Confidence:** Suspected (depends on the allocation order in each `CreateInstance`). **Origin:** Fork. ✔
- **Where:**
  - `eight_view/audio_2d.part.h:33-48` (`OperatorNew_80229dcc`)
  - `eight_view/items.part.h:50-76` (POW) and `:192-216` (Blooper/Gesso)
  - `eight_view_audio.cpp` (`EightViewAudioGrowAllocation`, the same technique)
- **Evidence:** while a flag is set, the hook grows the *first* `operator new` whose size equals 40 (PowMgr), 84
  (GessoMgr) or 68 (ItemWarningMgr). If the grow misses, the code only logs and drops its host pointer:
  `RT_LOGF("eight-view", "POW: ERROR: the manager's allocation was not grown ..."); g_powMgr8 = 0;`
- **Consequence:**
  - By the code's own comments, with 8 screens the game's `CreateInstance` writes per-screen pointers 5–8 past the end
    of the object, into the next heap block's header.
  - The grow can miss in several ways:
    - an earlier allocation of the same size in the same call
    - a manager that already exists from a non-grown race
    - an allocator path that bypasses this `operator new`
  - When it misses, the overrun has already happened and the heap is silently corrupt. The crash comes later,
    somewhere unrelated.
  - `GetItemWarning(screen 4–7)` is unbounded, so an ItemWarningMgr that survived from a non-grown race is read and
    written 4 slots out of range.
- **Verify:**
  - Log the size and caller of every `operator new` inside each `CreateInstance`.
  - Add an EGG heap-integrity walk at race end (see §3) and run POW and Blooper in 8-screen races.
  - Force a miss with a test switch that pre-allocates a 40-byte block inside the window.
- **Fix:**
  - Fail **closed**: if the grow did not happen, cap the race's screen count for that `CreateInstance` with the
    existing `WithScreenCountCapped`, or disable 8-view for the race.
  - Better: hook the constructor site and allocate the 8-slot object explicitly, so nothing is matched by size.

#### A2. Racers 5–8 made "local" while `Racedata LocalCount` stays 4: a systemic overflow class
- **Severity:** High. **Confidence:** Suspected; the pattern is Confirmed by three instances already patched. **Origin:** Fork.
- **Where:** `eight_view/reconnect.part.h:363-389` (`MakeSpectatorsLocalAtBuild` sets `kTypeLocal`). Instances already
  found the hard way:
  - The AI tables (`reconnect.part.h:396-460`). The comment says "the 5th entry landed on the helper pointer at +360
    … (pc 0)".
  - The Boo group buffer, sized by racedata `+38` (`detail_culling.part.h:681-699`).
  - The audio `LocalsRacing` u8 underflow (`items.part.h`, `KeepAudioPlayersRacing`).
- **Consequence:**
  - Any game code that sizes a buffer by LocalCount (4) and then loops over karts by their local flag can write past
    that buffer. Each such site has only been found after it corrupted memory in a playtest.
  - Two of the existing guards (`KartAIController_IsRealLocal` and the Boo start) are hooks reached through indirect
    dispatch, which need a full `LocalBuild.ps1`. *Correction (Dec 6, while fixing): a ninja-only build cannot leave
    them inactive. Upstream's `TranslatedFunctionRegistry::Finalize` (`abi_bridge.cpp:389-405`) validates the
    generated dispatch table at startup and throws on a stale entry, so such a build refuses to boot.*
  - `AI_Manager_Init` only logs `"OVERWRITTEN"`. It does not refuse to continue.
- **Verify:**
  - In the generated code, find every reader of `Racedata+0x26`/`+0x38` that feeds an allocation size (`new[]` or
    `alloc` with count × stride). Cross-check each against the loops over the kart local flag.
  - Run a ninja-only build and watch the `AI init` log line.
- **Fix:**
  - Keep an audited inventory of LocalCount-sized allocations, in the style of note 13.
  - ~~Add a startup self-test that every required indirect hook is installed~~: already provided by upstream's
    dispatch validation (see the correction above).

#### A3. `hudPlayerIds[4..7]` are stored over `Settings.cupId` for the whole race; the accessor is unbounded
- **Severity:** Medium today, High for the 12-player goal. **Confidence:** Confirmed for the code; the impact depends on
  which game code reads cupId mid-race. **Origin:** Fork (open item 09-audit A5). ✔
- **Where:**
  - `mkw/guest_types.h:284-293`: `HudPlayerId(uint32_t screen)` returns `Field<int8_t>(0x1C + screen)`. The
    constants `kHudPlayerIdsInGame = 4` and `kHudPlayerIdsWithOverlap = 8` are declared but never enforced.
  - `screens.part.h:156-171` writes slots 4–7.
  - Only `WithRealCupId` (`screens.part.h:109-117`), `Deactivate` and `Kart_Manager_ct` put the cup id back.
- **Consequence:**
  - Any game code that reads the cup id outside those wrappers sees racer indices instead.
  - A race torn down without `Deactivate` leaves cupId corrupt for the menus that follow.
  - Screens 8–11 would write `RaceNumber` (+0x24), `LapCount` (+0x25) and `ModeFlags` (+0x28, the teams bit). This
    design cannot reach 12 screens.
- **Fix:**
  - Now: `assert(screen < kHudPlayerIdsWithOverlap)` in the accessor.
  - Properly: keep the racers for screens 4+ only in host state (the `RaceTable` already has them) and hook the few
    readers of `hudPlayerIds[4..]`.

#### A4. The shadow `SoundMgr` points 0x6E4 bytes before a 0x1E0-byte block; the swap is not RAII
- **Severity:** Medium. **Confidence:** Suspected. **Origin:** Fork. ✔
- **Where:**
  - `eight_view/audio_3d.part.h:20-61`: `g_shadowSoundMgr = block - kSoundListeners;`
  - The swap is at `:180-193`.
- **Evidence:**
  - The global sound-manager pointer is redirected to `block − 0x6E4` around `UpdatePlayerMatrix`
    (`MKW_GUEST_NEXT(80711198)`).
  - Only `+0x6E4..+0x8C4` belongs to the fork's block. The comment's claim that "only the listener array and that
    float are read" is unverified.
  - The `Sound3DManager` at `+0x6BC` is `block − 0x28`: unrelated heap memory.
  - The camera array and `RaceMgr` screen count are swapped and restored by hand in the same function.
- **Consequence:**
  - Any other field the game reads through the pointer during the call is read from, or written to, a neighbouring heap
    block.
  - A throw, or a fiber switch inside the call, leaves the global pointing at the shadow.
- **Fix:**
  - Allocate a full-size shadow (at least 0x8C0 bytes).
  - Use `ScopedGuestWrite` for all three swaps.
  - Confirm from the disassembly which offsets `0x80711198` reads.

#### A5. A throwing destructor and other hand-written restores of guest tables
- **Severity:** Medium. **Confidence:** Confirmed for the pattern. **Origin:** Fork. ✔
- **Where:**
  - `detail_culling.part.h:620-636`: `struct RestoreMask { ~RestoreMask() { Memory::Write16(addr, value); } }`.
    Destructors are implicitly `noexcept` (C++11), so if `Write16` throws there, the process calls `std::terminate`
    **unconditionally**, not only during unwinding. The address was checked with `IsGuestPointer` beforehand, so the
    chance is small, but this is the one place where a recoverable fault becomes a hard abort.
  - `audio_3d.part.h:556-569`: the sound-budget table in DOL data (USA `0x8089D488`) is raised to 9/10 and restored by
    hand. It assumes the ranking list on the sort's stack has 12 entries (`kBudgetListSlots`), which has not been
    checked; if the list is shorter, raising N writes past a guest stack array.
  - `audio_3d.part.h:310-322, 428-430` (listener relinking), `wipe.part.h:389-418` and `hud.part.h:587-674` (pane
    matrices and Hidden flags).
- **Fix:**
  - Use `ScopedGuestWrite`/`ScopedGuestRestore` everywhere, or give `RestoreMask` the same `try/catch` as
    `ScopedGuestRestore`.
  - Confirm the stack list size from the disassembly.

#### A6. The reconnect glyph restore can write about 8.9 KB into a freed font texture
- **Severity:** Medium. **Confidence:** Suspected (depends on hook ordering). **Origin:** Fork.
- **Where:**
  - `reconnect.part.h:31` (`g_patchedFonts`, never cleared) and `:38-80` (`g_swappedGlyph.sheets/page`).
  - `eight_view_picks.cpp:793`: `EightViewRestoreReconnectGlyph` runs only `if (!g_state.active)`.
- **Consequence:**
  - If a race ends while the reconnect screen has swapped a glyph, the restore is skipped at
    `SectionMgr::ExitSection`. It runs later, from `Deactivate`.
  - By then the section heap that held the font may already be freed. That is 89 × 50 `u16` written into reused
    guest memory.
  - Because `g_patchedFonts` is keyed by address, a new font loaded at a reused address is wrongly assumed to be
    patched already. That only gives wrong icons.
- **Verify:** log the order of `SectionMgr_ExitSection`, `RaceScene_OnExit` and the restore, with a pad unplugged
  when the race ends.
- **Fix:** restore unconditionally before `ExitSection`'s `NEXT`, and clear `g_patchedFonts` and `g_swappedGlyph` at
  every section exit.

#### A7. Temporary out-of-bounds writes into the next `ClipInfo` during `ScreenCheck`
- **Severity:** Medium-Low. **Confidence:** Confirmed for the write; the impact is Suspected. **Origin:** Fork.
- **Where:** `detail_culling.part.h:180-206, 449-459`. `DistanceBits(screen)` is at `0x0C + 4*screen` in a 0x24-byte
  `ClipInfo`.
- **Consequence:**
  - For screen 5 the write lands on this object's flags word (+0x20).
  - For screens 6–7 it lands on the **next** ClipInfo's `+0` (its live position pointer) and `+4`.
  - For the last ClipInfo in the pool it lands past the pool.
  - The write is restored afterwards (RAII). It is safe only if nothing reads those words during the call.
- **Fix:** hook the read inside `ScreenCheck` (USA `0x8055D2F4`), or use a scratch `ClipInfo` copy instead of writing
  out of bounds.

#### A8. Smaller memory items (Low)
- **`AwardsRacersLocal`** (`screens.part.h:366-389`):
  - Racers 5–8 are made local for the award scene and are never put back. The change is not recorded in
    `g_madeLocal`.
  - The VS award has never held more than 4 locals; the comment says "first tried Dec 5 2026".
  - This is the same overflow class as A2. *Medium-Low, Suspected.*
- **`ScreenCount` not restored in `Deactivate`** (`screens.part.h:280` vs `127-151`):
  - The game's teardown runs with ScreenCount 6 or 8 after `hudPlayerIds[4..7]` were reset to cup-id bytes.
  - The comment "everything … is put back" is inaccurate.
- **`GrowViewRing`** (`detail_culling.part.h:955-1000`):
  - The new ring is allocated from "the current heap" (`gpr[5] = 0`).
  - If that is not the model's own heap, the ScnMdl keeps matrix arrays that dangle after the heap goes, and the GX
    worker reads them every frame.
  - Pass the model's own heap instead (`findContainHeap`).
- **`MakeSpectatorsLocalAtBuild`** (`reconnect.part.h:381-384`): once `g_madeLocalCount` reaches 4, further racers are
  still made local but not recorded. This cannot happen today (`PadSlotCount() <= 4`).
- **Unchecked indexed accessors in `guest_types.h`**: `RaceScenario::Player`, `input::Manager::GameCubeController`,
  `item::Manager::PlayerFor` and others. Add a debug assert in each.

### B. Concurrency, threading and resources

Thread map:
- **Game thread** (guest fibers, ImGui, all eight_view hooks).
- **GX worker** (upstream).
- **AX mix worker** (upstream).
- **Aurora fork, new:** the pad-cache **input thread** (1 kHz) and **lights thread**.
- **Fork, detached:** **core placement** (on by default), **perf sampler** (opt-in) and **problem-report** worker.

No lock-order inversions were found, and no cross-thread access to `g_state`, `g_raceTable` or the other eight_view
globals.

#### B1. Joinable `std::thread` globals plus `std::exit` lead to `std::terminate` on reset or exit
- **Severity:** High. **Confidence:** Confirmed for the path; whether normal play reaches it is Suspected. **Origin:**
  Mixed: the `std::exit` calls are upstream, the threads are fork. ✔
- **Where:**
  - `aurora-main/lib/input/pad_cache.cpp:62` (`std::thread g_thread`) and `:118` (`g_lightThread`). They are joined
    only in `aurora_pad_cache_stop`, and only `aurora::shutdown` calls that.
  - `runtime/src/hle/os/os_reset.cpp:122-133` (`OSResetSystem`) and `:150-152` (`Exit_801AE58C`) call `std::exit`
    without stopping the pad cache.
- **Consequence:**
  - `std::exit` runs static destructors. `~std::thread` on a joinable thread calls `std::terminate`.
  - `TerminateHandler` then reports a crash and exits with code 1, so a clean console reset or game exit becomes a
    crash report.
  - Meanwhile the detached core-placement, sampler and problem-report threads keep touching globals that are being
    destroyed (use-after-free during exit).
  - The window-close path is unaffected: it uses `ExitProcess`.
- **Verify:** reach `OSResetSystem` (HOME menu reset, or a test hook). Expect a terminate popup and exit code 1.
- **Fix:**
  - Call `aurora_pad_cache_stop()` before `std::exit`, or register it with `atexit`.
  - Or hold the threads by leaked pointer, as `gx_worker` does.
  - Give the detached workers a stop flag.

#### B2. `aurora_GetGamepadName` returns a pointer that can dangle; pad identity is the `SDL_Gamepad*` address
- **Severity:** Medium. **Confidence:** Confirmed. **Origin:** Fork (aurora). ✔
- **Where:** `pad_cache.cpp:68-71, 538-540, 850-860`. The caller is `settings_overlay.cpp:399`.
- **Evidence:**
  - Names live in a `std::vector<std::pair<SDL_Gamepad*, std::string>>`.
  - The lookup returns `name.c_str()` after the lock is released.
  - The input thread can `push_back` at any time and reallocate the vector.
- **Consequence:**
  - On reallocation the strings move. A short name such as "Xbox Controller" lives inside the string object
    (small-string optimisation), so the returned pointer now points into freed memory. That is a cross-thread
    use-after-free.
  - Entries are never removed and are keyed by address. A new pad allocated at a closed pad's address inherits the old
    pad's name.
  - The same address-identity assumption appears in the snapshot `find()` (`:315-322`) and in `pad.cpp`
    `g_extraMotorPad` (`:600-617`), where it could stop the wrong pad's motor.
- **Fix:**
  - Store names in a `std::deque` or as `unique_ptr<std::string>`, or copy them into a caller buffer.
  - Key entries by `SDL_JoystickID` and prune them when a pad closes.

#### B3. The input thread produces SDL gamepad events whether or not the game thread drains them
- **Severity:** Medium. **Confidence:** Suspected. **Origin:** Fork (aurora).
- **Where:** `pad_cache.cpp:631` (`SDL_HINT_AUTO_UPDATE_JOYSTICKS=0`) and `:564-570` (`SDL_UpdateJoysticks` every 1 ms).
  Button, axis and sensor events stay enabled.
- **Consequence:**
  - During long stretches without a pump (loading, shader stalls, the start-up cover), events pile up at the pads'
    report rate.
  - SDL's queue holds at most 65,535 events. A dropped `GAMEPAD_ADDED` means `window.cpp` never registers the pad,
    while the input thread has already opened it. The pad stays invisible until it is re-plugged.
- **Verify:** with 8 pads, stall the game thread for 30 s, plug in a pad during the stall, then check whether it
  appears.
- **Fix:**
  - Disable the per-axis, button and sensor event types the game does not need.
  - Or reconcile `SDL_GetGamepads()` against the known controllers every frame.

#### B4. Core placement (default on) pins any hot thread in the process
- **Severity:** Medium. **Confidence:** Confirmed for the mechanics; the effects are Suspected. **Origin:** Fork.
- **Where:** `runtime/src/core_placement.cpp:356-362, 413, 283, 459`.
- **Consequence:**
  - Any thread above 25% of a core is pinned, including GPU-driver, WASAPI, SDL and HID threads.
  - `Release` restores a process mask captured once at start. If the affinity changes later, the restore fails
    silently (the return value is ignored) and the core is marked free anyway, which can put two hot threads on one
    core.
  - The watcher is detached with no stop flag (see B1).
- **Fix:** pin only threads the runtime registers. Re-read the process mask on each pass, check return values, and add
  a stop flag.

#### B5. Smaller concurrency and resource items
- **Perf sampler** (`perf_sampler.cpp:151-254`, opt-in, Medium):
  - It calls `RtlLookupFunctionEntry`/`RtlVirtualUnwind` while the game thread is suspended. That can deadlock on the
    loader lock.
  - The sampler runs at normal priority, so it can be preempted while the game thread is frozen.
  - Fix: copy the stack while the thread is suspended and unwind after `ResumeThread`. Raise the sampler's priority.
- **Problem report** (`problem_report.cpp:129, 188-211`; `main.cpp:796-803`):
  - Folder names have one-second resolution, so an F8 report and a crash in the same second share a folder.
  - The crash handler copies up to 64 MB per file.
  - `tar.exe` is not killed when the zip times out.
- **Lights thread** (`pad_cache.cpp:118-221`): raw `SDL_hid_write` subcommands go to Switch pads that SDL's own
  driver is using on another thread, with separate packet counters. This can cause intermittent subcommand timeouts.
- **`SDL_SetGamepadLED` on the game thread** (`aurora-main/lib/dolphin/pad/pad.cpp:796`): it can wait 100–280 ms on
  the joystick lock that the input thread holds. Queue it to the input thread, as rumble already is.
- **Unbounded containers:**
  - `eight_view_pads.cpp:30` `g_aHeld` is keyed by an SDL instance id that rises with every reconnect, and is never
    pruned.
  - `pad_cache` `g_names` (see B2).
  - `results_music.part.h:433` `s_seen` (debug only).
- **Settings strings shared across threads:** `GetFrameRateMode` (`split_screen_experiment.cpp:101-127, 329-331`)
  copies an `optional<std::string>` from `RuntimeConfigFile` on every race step, while the settings overlay writes it
  through `Mutable()`. Both run on the game thread today, so this is not a live race. It is only safe as long as the
  config is never written from another thread.

### C. Rendering and the GX path

#### C1. The fork's vertex-state copy has no tests: upstream's 513-line suite was dropped in the merge
- **Severity:** Medium. **Confidence:** Confirmed. **Origin:** Fork (merge `2a69515`, "upstream's tracker and its tests
  are dropped", confirmed by the user at the time). ✔
- **Evidence:**
  - `runtime/tests/gx_vtx_shadow_tests.cpp` exists at `a0f1cf1` and not at `HEAD`.
  - The fork's `GxVtxShadow` (`gx_vtx_shadow.cpp`, 566 lines) and its display-list following
    (`gx_dl.cpp` `DlVtxShadowVisitor`, plus the per-list cache) have no unit tests.
  - `gx_runtime_test_stubs.cpp` turns its hooks into no-ops.
  - The only guard is `MKW_GX_VTX_SHADOW=check`, in manual playtests.
- **Consequence:** two edge cases that the deleted suite pinned down are unhandled (C2), and nothing would catch a
  regression.
- **Fix:** point upstream's test cases at the `GxVtxShadow::On*` API, link in `gx_vtx_shadow.cpp` and `gx_dl.cpp`, and
  add tests for nested lists and the list cache.

#### C2. The vertex-state copy diverges after `GXEnd` with a partial vertex, and on invalid attribute types
- **Severity:** Medium. **Confidence:** Confirmed for the code; how often it happens is unknown. **Origin:** Fork. ✔
- **Where:**
  - `gx_vtx_shadow.cpp:266-270` (`OnEnd` clears `g_inPrimitive` and nothing else).
  - The worker side: `gx_fifo.cpp:793` keeps `fifoByteCount` and re-parses the partial-vertex bytes as commands.
  - `gx_vtx_shadow.cpp:115-133`: an invalid attribute type gives a size of 0 and does not drop the copy.
- **Consequence:**
  - Vertex bytes that look like a CP load (`0x08 0x50 …`) are applied to the copy as a descriptor write.
  - `GXGetVtxDesc`/`GXGetVtxAttrFmt` then answer wrongly without syncing, and `nw4r::ef` sets up particle vertices in
    the wrong layout (garbled particles).
  - These are exactly upstream's `BpOpcodeOnlyCountsWhereTheParserIsIdle` and
    `AttributeWithAnInvalidTypeNeverEndsThePayloadEarly` cases.
- **Fix:**
  - In `OnEnd`, call `Drop()` when `g_primitiveBytesLeft != 0`.
  - Drop on any out-of-range attribute type in `OnBegin`, `FeedFifo` and `DlVtxShadowVisitor::DrawVertexSize`.

#### C3. The game-thread display-list cache trusts write generations by default; the worker's cache does not
- **Severity:** Medium. **Confidence:** Suspected (an inconsistency, not a demonstrated failure). **Origin:** Fork.
- **Where:**
  - `gx_dl.cpp:954-1006` (`MKW_GX_VTX_SHADOW_DLCACHE`, on by default).
  - Compare `gx_dl.cpp:1466-1475` and `gx_dl_cache.h:386-395`, where trusting the generation was deliberately left
    opt-in (`MKW_GX_DL_DIGEST=generation`).
- **Consequence:**
  - A cache hit replays the cached CP writes without reading the list's bytes.
  - The generation only changes on DC flush, store, invalidate and DMA hooks. A list rewritten without one of those,
    or a new list at a reused address, is replayed stale.
  - `cache.clear()` at 32,768 entries frees many vectors at once: a frame spike.
- **Fix:** give both caches the same trust policy. Digest the bytes by default, or store a 64-bit digest in each entry
  and check it when the generation is unchanged.

#### C4. Smaller rendering items
- **Draw replay** (opt-in, `draw_replay.cpp:378-389`): recorded `GXSetVtxDesc`/`GXBegin` closures go to the worker
  without passing through `GxVtxShadow`, so the copy stays valid but stale. Invalidate the copy whenever a recording
  contains closures. *Medium for the opt-in path.* ✔
- **Fewer, larger staging buffers in aurora** (`aurora-main/lib/gfx/frame.hpp:14`):
  - The fork has `StagingBufferCount = 5`; upstream has `FrameSlotCount + 3` = 6. ✔
  - The buffers are 3–4× larger (`resources.hpp:8-10`), about 440 MB of mappable memory in total.
  - The fork comment "3 frame slots (was 2)" is wrong: upstream already had 3.
  - Measure map stalls at 8 screens with 5 vs 6 buffers.
- **aurora pipeline reuse** (`command_processor.cpp:515-571, 1061-1066`, default on): a change to `drawsBlocking`
  alone takes the reuse branch, so the blocking pipeline request is skipped. Draws drop out briefly after
  skip-unready-pipelines is turned off. *Low.*
- **`PRAGMA quick_check` on every start** (`aurora-main/lib/sqlite_utils.hpp:108-141`): reads the whole cache database
  on each launch. Run it only after an open or prepare error. *Low, startup time.*
- **Layout code trusts the scissor and projection shadows that only setter functions update** (`wipe.part.h:369-413`,
  `hud.part.h:311, 580-586`, `divider.part.h:79-89`): correct only while `nw4r::lyt` sets them through function calls.
  A display-list scissor would make the "restore" put back stale values. *Low, Suspected.*
- **Per-frame allocations:**
  - a `std::vector reserve(160)` per shadow draw (`detail_culling.part.h:1355`)
  - vectors per page draw and per wipe draw (`hud.part.h:587`, `wipe.part.h:388`)
  - `std::string::rfind` per control during the countdown
  - `std::filesystem::last_write_time` on the game thread every 60th call (`eight_view_layout.cpp:76-81`)
  - an `optional<string>` copy and a `getenv` every race step (B5)
  - Use static or thread-local scratch buffers instead. *Low.*
- **`GXGetVtxDescv`/`GXGetVtxAttrFmtv` always sync now** (`gx_vertex.cpp:120, 210`): upstream answered these from its
  tracker. Profile whether they are hot. *Low.*

### D. Race logic, determinism and leftover 4-player assumptions

#### D1. The TV director's per-race state is reset only on a step where 8-view is off
- **Severity:** Medium. **Confidence:** Suspected (the code path is Confirmed; the flyover scene may hide it). **Origin:** Fork. ✔
- **Where:**
  - `g_tvSteps`/`g_tvPlayer` (`items.part.h:417-418`) are zeroed only in `EightViewRaceTick` when `!g_state.active`
    (`tv_tower.part.h:398-404`).
  - `ResetPerRaceState` (`per_race_state.part.h:12-38`) does not touch them.
  - The director's whole reset of the event log, leader and shell tracking is gated on `g_tvSteps == 0`
    (`tv_director.part.h:849-878`).
- **Consequence:**
  - If two 8-view races run back to back with no inactive race step in between, race 2 inherits race 1's director
    state. Its end-of-race story cards (`tv_tower.part.h:79`) can credit events from the earlier race, and
    `g_tvEvents` grows across the session.
  - On the menu route, the intro flyover scene runs with 8-view off and probably resets the state. Routes without a
    flyover (boot route, skipped intro) are where this would show.
- **Verify:** run two consecutive 5-player VS races through `MKW_BOOT_SECTION` and look at race 2's "TV story: N events
  logged" line.
- **Fix:** reset `g_tvSteps`/`g_tvPlayer` and call `ClearTvBoard()` in `ResetPerRaceState`. Pull the director's reset
  out into a `ResetTvDirector()`.

#### D2. `Item::Player +564` is permanently rewritten to "screen − 4"
- **Severity:** Medium. **Confidence:** Suspected (not every reader was found). **Origin:** Fork. ✔
- **Where:** `race_input.part.h:44-50`: `Memory::Write32(itemPlayer + 564, screen - 4u); g_itemSoundBank = true;`.
  The value is never put back. The flag is cleared only on a normal return from the three wrappers (`:58-84`).
- **Consequence:**
  - Any other game code that reads +564 sees racers 5–8 as screens 0–3. Screen-specific item effects or sounds could
    go to players 1–4.
  - One guest exception leaves `g_itemSoundBank` set, and from then on every sound is banked as "screen + 4".
- **Fix:** write +564 inside a `ScopedGuestWrite` for the hooked call only, and guard the flag with a scope guard.

#### D3. Mode flags set around guest calls without scope guards
- **Severity:** Low-Medium. **Confidence:** Confirmed. **Origin:** Fork.
- **Where:**
  - `g_hudBuild` (`hud.part.h:131-137`)
  - `g_drawingSharedHud` (`name_balloons.part.h:231-233`)
  - `g_buildingConnect` (`menu_texts.part.h:148-150`)
  - `g_itemSoundBank` (D2)
  - `g_growPowMgr`/`g_growGessoMgr`/`g_growItemWarningMgr` (A1): left set, they grow the next unrelated allocation of
    that size
  - the raw ScreenCount swap in `audio_3d.part.h:181-192`
- **Consequence:** this is the bug class the fork already fixed for `WithScreenCountCapped` on Dec 3. One guest
  exception leaks the scoped behaviour into every later call.
- **Fix:** add a single `ScopedFlag` RAII helper and use it everywhere.

#### D4. Deterministic replay does not record who is human
- **Severity:** Medium (for the replay and determinism tools). **Confidence:** Confirmed. **Origin:** Fork.
- **Where:**
  - `pads.part.h:104-149`: whether a racer is driven by the AI or a pad follows live SDL pad presence
    (`race_input.part.h:424`).
  - `race_determinism.cpp:115-120, 512-516` records inputs only for racers that hold the real controller holder.
  - Solo testing (`boot_race.cpp:115-158`) and `PAD_HLE_SoloPlayer`'s 250 ms wall-clock check (`input/pad.cpp:275-279`)
    also decide who drives.
- **Consequence:** playing a race file back with a different set of pads connected changes who is human. The replay
  then diverges without any error.
- **Fix:** write the human mask for each tick, and the solo settings, into the race file. On playback, force the same
  holders whatever pads are connected.

#### D5. Solo testing is a saved setting that silently makes players 2–8 CPUs, and it is read live
- **Severity:** Medium (risk for real group events). **Confidence:** Confirmed. **Origin:** Fork.
- **Where:**
  - `runtime_config.h:66, 539, 829` (`[eight_player] solo_testing`, saved in Config.toml).
  - `input/pad.cpp:244-260`: read on every call.
  - `boot_race.cpp:115-117, 153-156`: consulted by the `IsCPU` hooks on every logic step.
  - `PAD_HLE_TestPadsActive()` calls `getenv` on every call (`pad.cpp:235`).
- **Consequence:**
  - A setting left on from testing means 7 of 8 players drive nothing at the next event.
  - Toggling it in F10 mid-race hands human karts to the CPU on the spot.
- **Fix:**
  - Latch it per race, as the other race-kept 8-player settings are (`RaceSetting`).
  - Show an on-screen banner while it is on.
  - Do not keep it across launches.
  - Cache the `getenv`.

#### D6. 102 new `MKW_*` environment switches, about 15 of which change gameplay, with no warning when one is set
- **Severity:** Medium-Low. **Confidence:** Confirmed. **Origin:** Fork.
- **Counts:**
  - 105 distinct `MKW_*` names, 3 of them at baseline.
  - 123 added `getenv(` lines.
- **Switches that change gameplay or stability:**
  - `MKW_EXP_GIVE`, `MKW_EXP_POW_FRAME`, `MKW_EXP_ITEM`
  - `MKW_TEST_END_RACE`, `MKW_HUMAN_PLAYERS`, `MKW_SOLO_*`
  - `MKW_EXP_SLOW_*` (busy-waits)
  - `MKW_TEST_NATIVE_CRASH`, `MKW_UNLOCK_ALL`, `MKW_RACE_DETERMINISTIC`
- `EnvOrSetting` (`eight_view_mode.cpp:63-66`) lets the environment override saved settings without logging it.
- **Fix:**
  - Read every switch through one registry that logs each set variable once at startup.
  - Show a title-screen warning when a gameplay switch is set.
  - Have the Launcher strip `MKW_EXP_*` and `MKW_TEST_*` for normal play.

#### D7. No central player-count constant: "players 5–8 are 4 extras" is written out by hand everywhere
- **Severity:** Medium (maintainability; blocks the 12-player goal). **Confidence:** Confirmed. **Origin:** Fork.
- **Counts** (in the eight_view parts and `.cpp` files, and `input/pad.cpp`):
  - 73 `std::array<…, 4>` and 21 `std::array<…, 8>`
  - about 349 lines of ±4 slot arithmetic (`bank = sc - 4`, `screen < 4 || screen > 7`, `chan >= 4 && chan < 8`)
  - about 72 caps at `<= 8`
  - one borrowed `SectionPad` slot shared by every extra pad (`kBorrowedSlot = 4`)
  - a Lakitu holder sized for 4
- **Fix:**
  - Add one header with `kNativeLocals = 4`, `kMaxLocals`, `kExtraLocals` and `kMaxScreens`.
  - Replace the literals with these mechanically before any 12-player work.
  - Replace `screen − 4` with an explicit extra-slot index taken from the `RaceTable`.

#### D8. Hooks whose correctness depends on ordering or on a region-specific constant
- **Severity:** Low-Medium. **Confidence:** Confirmed. **Origin:** Fork.
- **Where:**
  - `reconnect.part.h:475` compares against the USA vtable `0x808C5E10` without region translation, so on PAL it
    always logs `OVERWRITTEN`. Diagnostic only, but misleading.
  - The order of calls inside `Racedata_InitRace` (`screens.part.h:342-352`), `InputManager_Update`
    (`race_input.part.h:446-451`) and the `OnCalc` dispatch (`split_screen_experiment.cpp:456-463`) is load-bearing.
    It is documented only in comments, in files other than the hooks.
  - 455 distinct `0x80xxxxxx` literals (mostly USA addresses in comments) have no machine-checked USA↔PAL table.
  - 205 `REGISTER_NATIVE_*` hooks.
- **Fix:**
  - Route the vtable constant through `MKW_GADDR`.
  - Use one ordered per-step dispatcher.
  - Generate the address pairs from a single table that a test checks.

#### D9. Frame-rate-dependent and wall-clock timers in the remaining places
- **Severity:** Low. **Confidence:** Confirmed. **Origin:** Fork.
- **Where:**
  - `pads.part.h:253`: `++g_pauseWait > 120` counts drawn frames, so the timeout is 2 s at 60 fps and 4 s at 30 fps,
    and auto frame rate changes mid-race.
  - `tv_tower.part.h:448` assumes exactly 60 logic steps per second.
  - `MKW_TEST_PAD_DROP` uses `steady_clock` (`race_input.part.h:293-306`), so headless test results are not
    repeatable.
  - Solo player latching uses `SDL_GetTicks` (D4).
- The race-logic counters (`g_countdownSteps`, `g_tvRaceStep`) are correctly counted in logic steps.

#### D10. Statics that are never reset, and settings that are no longer used
- **Severity:** Low. **Confidence:** Confirmed. **Origin:** Fork.
- **Counts:**
  - 84 function-local statics in the parts.
  - About 70 race-side globals, of which `ResetPerRaceState` covers about 25.
- **Statics that are never reset:**
  - The test-switch frame counters in `items.part.h` (lines 236, 252, 284 and 327) fire only in race 1.
  - `s_done` in `race_input.part.h:279` fires once per process.
  - The `s_logged` caps stop diagnostics after the first race, so a bug in race 3 leaves no log.
- **Unused setting:** `[eight_player] spectator_screens` is documented as no longer read
  (`eight_view_mode.cpp:76-79`), yet it is still parsed and read in `split_screen_experiment.cpp:125`.

### E. Maintainability and structure

#### E1. The `.part.h` pattern: two very large translation units with no seams for tests
- **Severity:** Medium. **Confidence:** Confirmed. **Origin:** Fork.
- **Facts:**
  - 33 `.part.h` files, 16,264 lines.
  - 22 of them are included into `eight_view_mode.cpp` (about 11.1k lines) and 11 into `eight_view_menu.cpp`
    (about 5.6k).
  - None has an include guard.
  - The include order carries meaning (`eight_view_mode.cpp:181`: "later parts use what earlier ones define").
  - 17 `extern "C" PAD_HLE_*` prototypes are copied by hand into the files that use them. A mismatch would get no
    signature check at link time and would be silent UB.
- **Consequence:**
  - All about 70 race globals are visible to and writable by 22 parts, with no owner. That is how the reset gaps in D1
    and D10 arose.
  - One edit rebuilds about 11k lines.
  - The pure logic cannot be unit-tested: race table construction, `ScreensFor`, `PickSpectated`, director scoring,
    colour retinting.
- **Fix:**
  - Move the pure logic into real `.cpp`/`.h` pairs with tests.
  - Put the `PAD_HLE_*` and `EightView*` cross-file API into shared headers.
  - Keep the hooks thin.

---

## 2. Testing gaps

| Gap | Evidence |
| --- | --- |
| ~~CI does not run unit tests on the fork branch~~ *(corrected Dec 6)* | Wrong. `build.yml` runs only on `main` and on pull requests, but every push to `eight-player-split-screen` runs `package.yml`, which calls `recomp-test.yml`. That job runs the Windows host tests (`ctest` on `MKW_PLATFORM_TESTS_ONLY`), a full translate, compile and link of the runtime including all 8-player code, and the GX tests (checked on the Dec 6 13:42 run, which passed). What doesn't run on the fork branch adds nothing: the translator tests (the fork hasn't changed `translator/`) and the Linux and macOS host tests (the fork is Windows-only) |
| **No unit tests for any eight_view code** | `runtime/tests/` has no eight_view, race table, pad routing or picks tests. The code's shape prevents them (E1) |
| **Upstream GX vertex-tracker tests dropped** | C1 |
| **Sanitizers** | Only the ARM audio kernels get ASan/UBSan (macOS job, `build.yml:144-152`). The fork's code never runs under a sanitizer |
| **Static analysis** | None configured: no clang-tidy, `/analyze`, cppcheck or `-Werror`/`/WX` in CMake or CI |
| **Headless checks are local only and search logs for keywords** | `Launcher/Pre-Playtest-Check.ps1` passes a case if the screen count, "ending the race" and the absence of "unmapped guest touch"/"Runtime error"/crash files all line up. Silent corruption (A1, A2, A6) passes. It needs the user's disc, so it cannot run in CI |
| **The 4-player path is never compared** | No check that racers 1–4 (or the base game with 8-view off) behave and render the same before and after a change |

## 3. Proposed automated verification

In rough order of value for the cost.

1. ~~**Run `build.yml` on the fork branch.**~~ Not needed (corrected Dec 6): `package.yml` already runs
   `recomp-test.yml` (the Windows host tests, a full runtime build and the GX tests) on every fork push. Running
   `build.yml` too would only repeat that job and add the translator and non-Windows tests, which don't cover
   anything the fork changed.
2. **Port upstream's `gx_vtx_shadow_tests.cpp` to `GxVtxShadow`** and add cases for C2, nested lists and the list
   cache. These are pure host tests and can run in CI.
3. ~~**Hook-installation self-test.**~~ Not needed: upstream's `TranslatedFunctionRegistry::Finalize` already
   refuses to start on a stale generated dispatch table (`abi_bridge.cpp:389-405`).
4. **Guest heap guard mode (`MKW_GUEST_HEAP_CHECK=1`)** for headless runs:
   - Walk the EGG heaps (block headers and free lists) at scene exit and every N race steps.
   - Put canary words after every allocation the fork grows (A1) and after the ClipInfo pool (A7).
   - Fail on any mismatch.

   This is the most direct detector for the class of bug that sanitizers cannot see, since guest memory is one flat host
   allocation. Add it to `Pre-Playtest-Check.ps1` as a FAIL condition.
5. **Fail on unexpected log lines.** Add an `ERROR`/`OVERWRITTEN`/"was not grown" grep as a FAIL condition in the
   pre-playtest check. Today those lines only reach the log.
6. **AddressSanitizer for the host code.** MSVC `/fsanitize=address` works with C++ on Windows. Build an ASan variant
   of the runtime (no PGO) and run the pre-playtest headless set with it. It catches B2, the B1 exit-time
   use-after-free, and host-array bugs. Expect it to slow things down; use the `-Quick` set.
7. **UBSan via `clang-cl`** on the host-test build, and on a headless boot-race run if the translator output compiles
   under clang (shift, overflow, alignment and enum checks).
8. **ThreadSanitizer** is not available for MSVC. Build aurora's `pad_cache.cpp` plus SDL's dummy joystick driver into
   a Linux or macOS clang test with `-fsanitize=thread`, and stress connect, disconnect, name lookup and rumble from two
   threads (B2, B3). Add an exit-path test that calls `std::exit` with the pad cache running (B1).
9. **Static analysis:** `clang-tidy` with `bugprone-*`, `cert-err58-cpp`, `cppcoreguidelines-pro-type-member-init`,
   `performance-*` and `misc-throw-by-value-catch-by-reference` (it flags A5's destructor), plus MSVC `/analyze` on the
   eight_view files. Start report-only with a baseline file, then fail on new findings.
10. **Deterministic replay in the headless set:** record a 30-second race with `MKW_RACE_DETERMINISTIC` and its race
    file, play it back, and compare a per-step hash of every kart's position, speed, item and lap (`race_determinism`
    already has the hooks). First record the human mask (D4). This catches non-determinism from hook ordering, host
    timers (D9) and stale per-race state (D1, D10). Run two races back to back in one process to cover state carried
    between races.
11. **Differential tests:**
    - (a) **Simulation:** the same seed and inputs with 8-view on (players 5–8 spectated CPUs) and off (plain
      4-player). Racers 1–8 should step identically, because 8-view only changes rendering, audio and HUD. Any
      per-step hash difference is a simulation-side leak of the 8-view hooks (A2, D2).
    - (b) **Image:** golden frame captures (`MKW_CAPTURE_STEPS`/`DIR`) of fixed race steps in the 4×2 and 3×2 layouts,
      compared with a tolerance. Screens 1–4 in 8-view should also match the same viewports at 4 screens with the
      offset applied (C2, C4 layout, wipe and HUD).
    - (c) **GX:** run `MKW_GX_VTX_SHADOW=check` with `DLCACHE=0` and with `DLCACHE=1` across every course in the
      headless set, and fail on any mismatch line (C2, C3).
12. **Region-address table test:** a host test that loads the USA↔PAL pairs and checks each constant used in code
    against the generated binary's symbol map (D8). **Done, Dec 6:** `mkw_region_address_tests`
    (`runtime/tests/region_address_tests.cpp`, a platform test, so CI's host-platform ctest runs it; no disc
    needed, about 3.5 s). It covers PAL, NTSC-U and NTSC-J, using the three function maps in `projects/` (the
    NTSC ones validated against those regions' binaries). It checks that:
    - every hook and guest-call address (779 today) converts to each region and is a function start there (one
      deliberate mid-function hook is listed);
    - every raw `0x80/0x81xxxxxx` literal that differs by region goes through `MKW_GADDR`/`Translate`/`Is`, or
      is listed with its reason (9 today, the D8 vtable among them; a stale entry fails);
    - every comment of the form "PAL 0x… USA 0x…" agrees with the conversion.
    Planted cases (a hook off a function start, a raw USA vtable, a wrong comment pair) all fail it.

### Sim diff status (Dec 6, 2026, evening; the overnight task continues it)

`Launcher/Test-SimDiff.ps1` races the same seeded, all-CPU race with 8-view on (twice, as the control) and
off, and compares a per-tick trace (`MKW_RACE_STATE_TRACE`).

- **The control is deterministic.** On = on2, every run.
- **The first difference.** On and off match exactly for 1,690 ticks. Then racer 6 (a CPU on a spectator
  screen with 8-view on) presses the item button only with 8-view on.
- **First cause, fixed.** Driver animations (USA 0x807BCAD0 and 0x807B7FE4) roll Raceinfo's Seed2 generator,
  which also rolls item boxes and drops. 8-view animates more drivers, so it rolled about 100 extra times.
  The fix is `DriverAnimationRandomScope` (`detail_culling.part.h`): every driver's animation rolls now go to
  a private state. Probabilities are unchanged. Kill switch `MKW_EIGHT_VIEW_DRIVER_RANDOM=0`.
- **Still open.** Even with that fix the divergence remains:
  - The Seed2 generator still differs from tick 713, and the 8-view-off race now draws more (207 distinct
    states against 175 by the end of the race).
  - The third Raceinfo generator, the clock-seeded one created at USA 0x8052DE88 (`Raceinfo::__ct`),
    gets a different 32-bit value written into it during race setup.
  - A scan of the translated code found NO function that writes that generator's state (Raceinfo
    +48/+52/+56/+60) through `Raceinfo::sInstance`. The writer therefore uses `this` (r3) in a Raceinfo
    member function, or receives the Random* (Raceinfo+40) as an argument.

### Sim diff (Dec 7)

The overnight task finished the hunt on the default race. **`Launcher\Test-SimDiff.ps1` now passes on the
default race** (on = on2 = off for all 2,811 racing ticks). Two of the four wider cases still differ.

**What was found**

- **The real cause of tick 1690: spectated CPUs rolled items from the players' odds table.** It was never
  the dice. With every random generator matching, racer 6 still held a Triple Mushroom with 8-view on and a
  single Mushroom with it off.
  - `DriverMgr::IsPlayerComputer` (USA 0x807AEB5C; despite the name, 1 = "has a screen or is a player")
    has two callers. `DriverController::Load` uses it for the full-detail driver. `Item::Player::Init`
    (USA 0x8078E6D4) stores it at Item::Player +25, and `Item::Player::DecideItem` (USA 0x8078FC2C) then
    picks the players' item table instead of the CPUs'.
  - With 8-view on, the spectated CPU racers have screens 4-7 by the time the item code asks, so the game
    itself answers 1 (and our hook forced 1 as well).
  - Found by dumping every racer's Item::Player (584 bytes) per tick in both runs and diffing them.
- **The timer's generator (`8052DE88.0`).** It is not in Raceinfo: it is the Random inside the race timer
  (`RaceTimerMgr` +40, the object at Raceinfo +20). `RaceTimerMgrBase::Reset` (USA 0x8052E1FC) and
  `RaceTimerMgr::Reset` (USA 0x80530D1C) seed it from an inlined `OS::GetTick`, so the determinism hooks on
  `Random::__ct` / `Random::Reset` never saw it. It jitters the race clock's milliseconds each tick.
- **The Seed2 generator (RI2) is clean.** A probe that hooked the four `Random` draw functions and logged
  each caller showed every real RI2 draw is the same with 8-view on and off; the only extra draws are the
  driver animation ones, and those land on the private state as intended. The Dec 6 numbers (175 against
  207 distinct states) compared whole runs of different lengths, so they were not a real difference.
- **The only generators that still draw differently are sound pickers** (`Audio::RandomSoundPicker`, trace
  name `80864D50.n`). Sound only; the test prints them as "random draws first differ" but they do not touch
  the race.
- **The test itself ended the two runs at different ticks.** `MKW_TEST_END_RACE` counts real seconds, and
  the headless run without 8-view runs faster than real time (on ended at tick 2811, off at 6111). After
  that tick one run showed the finish while the other still raced.

**What was fixed (main tree, uncommitted)**

| File | Change |
|---|---|
| `runtime/src/hle/eight_view/detail_culling.part.h` | New hook `ItemPlayer_Init_807976e0` (PAL 0x807976E0). While it runs, `DriverMgr_IsPlayerComputer_807bd5bc` answers 0 for a CPU-type racer on a spectator screen, so it keeps CPU item odds. Player-type racers (pads 5-8 included) keep the game's answer. No kill switch was added. |
| `runtime/src/hle/race_determinism.cpp` | New hooks `RaceTimerMgrBase_Reset_80532d44` and `RaceTimerMgr_Reset_80535864`: with `MKW_RACE_DETERMINISTIC=1` the timer's generator is seeded from a counter of timer resets (its own counter, so other generators' seeds and old race files are unchanged). |
| `Launcher/Test-SimDiff.ps1` | Compares only the ticks before any run leaves stage 2 (the racing itself), and says how many. |

Both runtime changes add hooks, so they need a full LocalBuild. The temporary probes are out of
BuildWorkspace (last full build Dec 7, from the main tree).

**Results per case** (build in `RngProbe`, 2,811 ticks compared each, control on = on2 in all five)

| Case | Result |
|---|---|
| Default race | **Pass** |
| Course 0x05 | **Pass** |
| 6 screens (`MKW_TEST_MENU_PLAYERS=5`) | **Pass**, but see the first open point |
| Course 0x14 | **Differs** at tick 997, racer 5 (a spectated CPU): it changes its input one tick later with 8-view on |
| Balloon battle (boot 2B) | **Differs** at tick 1089, racer 4; the Seed1 generator (RI1) first differs at tick 1069 |

**What remains open**

- **The 6-screen case may not test anything.** Its "off" run had the same tick count and the same sound
  draws as "on", which the other cases never show. `MKW_TEST_MENU_PLAYERS=5` probably turns 8-view on even
  with `MKW_EIGHT_VIEW=0`. Check the log of the off run before trusting this pass.
- **Course 0x14.** No generator differs before tick 997. Racer 5's Item::Player flag word (+12) differs at
  tick 995 (0x02000000 on, 0x04000000 off) and its position from tick 996, so something happens to that
  racer's item or hit state at 995 that depends on 8-view. Next step: the same per-tick Item::Player dump,
  ticks 900-1000, plus a dump of the item objects near racer 5, to see what touches it.
- **Balloon battle.** At tick 1069 the 8-view run makes one extra RI1 draw inside the AI function at USA
  0x8072CAC0 (called from 0x8073D104; it asks `EntityManager::PrepareFromSphere` for collidable things near
  the kart and rolls when one is in range). Racer 2's position differs from tick 1070. Either an extra
  entity is near that kart with 8-view on, or the karts had already drifted apart: the trace compares
  race completion, which is always 0 in battle, so positions are not checked there. Next step: add kart
  positions to the trace (they are at Item::Player +36/+40/+44), then rerun.
- **Not checked on screen.** Whether anything on the spectator screens relied on Item::Player +25 being 1
  for a spectated CPU (the item window's roulette on screens 5-8, for example). Worth a look in the next
  playtest: do screens 5-8 still show a CPU's item roulette.
- **Item luck changes for spectated CPUs** compared with earlier 8-view builds: they now get the CPU odds
  the 4-player game gives them.
- Row 11a in the table above still has the Dec 6 text.

## 4. Prioritized remediation backlog

| # | Item | Findings | Effort | Why now |
| --- | --- | --- | --- | --- |
| P0-1 ✅ Dec 6 | Make size-matched allocation growth fail closed (cap screens or abort 8-view when the grow misses) | A1 | S | Silent heap corruption with no symptom until later |
| P0-2 ✅ Dec 6 | Stop the pad-cache threads before `std::exit`; give detached workers stop flags | B1 | S | A clean reset or exit becomes a crash report |
| ~~P0-3~~ | ~~Hook-installation self-test~~: already done upstream (startup dispatch validation); A2's remaining risk is the inventory, P2-4 | A2 | – | – |
| P0-4 ✅ Dec 6 | Fix `aurora_GetGamepadName` storage and key it by joystick id | B2 | S | Cross-thread use-after-free |
| P1-1 | Bound `HudPlayerId`; plan to move screens 4+ out of guest memory | A3 | S / L | Corrupts cupId today; blocks 12 players |
| P1-2 | Full-size shadow SoundMgr; RAII for every guest swap and restore (`ScopedFlag`, `RestoreMask`) | A4, A5, D2, D3 | M | One exception leaves global game state wrong |
| P1-3 | Restore the reconnect glyph at section exit; clear the font caches | A6 | S | A write into freed guest memory |
| P1-4 | Latch solo testing per race, show a banner, don't keep it across launches | D5 | S | Event-night risk |
| P1-5 | Vertex-state copy: drop on partial-vertex `GXEnd` and invalid types; port upstream's tests | C1, C2 | M | Garbled particles; no regression net |
| ~~P1-6~~ | ~~Run CI on the fork branch~~: already covered by `package.yml` → `recomp-test.yml` (corrected Dec 6) | §2 | – | – |
| P1-7 | Guest heap guard mode, and ERROR lines fail the pre-playtest check | §3.4-5 | M | Detects A1, A2, A7 regressions |
| P2-1 | Reset TV director state in `ResetPerRaceState`; move per-race statics into owned structs | D1, D10 | S | Stale cross-race state |
| P2-2 | One trust policy for both display-list caches | C3 | S | Possible stale replays |
| P2-3 | Record the human mask in race files; build the replay and differential harness | D4, §3.10-11 | M | Unlocks reliable regression testing |
| P2-4 ✅ Dec 6 | Inventory LocalCount-sized allocations: [note 46](46-localcount-inventory.md), 32 functions, no new overflow; one vtable-only getter still open | A2, A8 | M | Finds the next overflow before a playtest does |
| P2-5 | Core placement: registered threads only, re-read the mask, check return values | B4 | S | Placement could make the shared-core slowdown worse |
| P2-6 | SDL event-queue reconcile, or disable unneeded event types | B3 | S | Pads lost after long stalls |
| P2-7 | Env-switch registry, startup log, title warning, Launcher strips test switches | D6 | M | Test switches leaking into play |
| P2-8 | Central player-count constants and a mechanical replacement of the literal 4s and 8s | D7 | M | Prerequisite for 12 players |
| P3 | Staging-buffer count back to 6 (measure first); conditional `quick_check`; `drawsBlocking` reuse; draw-replay invalidation; ClipInfo scratch copy; GrowViewRing heap; per-frame allocations; region vtable constant; frame-counted timeouts; perf sampler unwinding; problem-report naming; LED and HID writes moved to the input thread; split `.part.h` logic into testable units | C4, A7, A8, B5, D8, D9, E1 | S–L each | Robustness and maintainability |

### Status of the P0 fixes (Dec 6, 2026)

- **P0-1 (A1):** POW, Blooper, item-warning and the race-audio managers (`CreateGrown`) now grow **every**
  allocation of the manager's size during its `CreateInstance`, not just the first. The manager is then picked
  from, or checked against, the blocks that were grown. A manager that is still not grown logs an `ERROR` line.
  Remaining gap: if the manager is allocated outside the hooked `operator new`, the overrun cannot be prevented;
  it is only reported.
- **P0-2 (B1):** `aurora_pad_cache_start` registers `aurora_pad_cache_stop` with `atexit`, so both pad-cache threads
  are joined before their `std::thread` destructors run. The state of the detached core-placement, sampler and
  problem-report workers is allocated once and never destroyed. Not exercised at runtime: the headless check stops
  the game from outside, and does not reach `OSResetSystem`.
- **P0-4 (B2):** gamepad names are held in separate allocations, keyed by pointer and instance id, and never moved
  or freed.
- **Check:** ninja build, then a headless `M8` race (PASS). Its log shows `POW`, `Blooper` and `item warnings`:
  "room for 8 screens", and no `ERROR` lines.

### Status of the GX fixes (P1-5, P2-2, C4 draw replay; Dec 6, 2026)

- **C2:** `GxVtxShadow::OnEnd` drops the copy when part of a vertex is still expected (new drop reason
  "partial vertex at end"). `VertexSize` now reports an attribute type outside `GX_NONE..GX_INDEX16`, and the copy is
  dropped where a size is needed: `OnBegin`, a draw command in the gather pipe, and a draw in a display list
  (`DisplayListVertexSize` returns `kInvalidVertexSize`, and `DlVtxShadowVisitor` fails the walk).
- **C1:** `runtime/tests/gx_vtx_shadow_tests.cpp` (`mkw_gx_vtx_shadow_tests`) links `gx_vtx_shadow.cpp` and
  `gx_dl.cpp` unchanged and drives the `GxVtxShadow::On*` hooks. Upstream's cases are ported, including
  `BpOpcodeOnlyCountsWhereTheParserIsIdle` and `AttributeWithAnInvalidTypeNeverEndsThePayloadEarly`. New cases cover
  nested lists (including a self-call that hits the depth limit), the list cache (replay, a rewrite under an unchanged
  generation, a changed vertex size, a failed walk, load-before-draw lists) and lists outside recording.
  - Differs from upstream: there is no FIFO parser in the test. Each case states the worker's tables, decoded with
    the same `GxCpDecode` functions the worker uses.
  - It builds in every configuration, the dependency-free `MKW_PLATFORM_TESTS_ONLY` one included, so CI's host-test
    step runs it. `tests/gx_vtx_shadow_support/` stands in for xxHash and the SDL3-only `aurora_events.h`.
  - Temporarily undoing the C2 and C3 fixes fails 7 checks in 3 cases. All 17 cases pass with them.
  - Also fixed: `gx_vtx_shadow.cpp` only compiled inside the unity build (it used `GxStream` helpers unqualified).
- **C3:** both display-list caches now follow `MKW_GX_DL_DIGEST`. Each `VtxShadowDlEntry` stores an XXH3 digest of
  the list's bytes. A hit with an unchanged write generation must also match the digest, unless
  `MKW_GX_DL_DIGEST=generation`. With `=check`, a list changed under an unchanged generation is logged. Not changed:
  the `cache.clear()` at 32,768 entries.
- **C4, draw replay:** every recorded closure that `draw_replay.cpp` sends to the worker invalidates the copy first.
- **Check:** `ctest` on a `MKW_PLATFORM_TESTS_ONLY` build (31 of 31 pass), then a ninja build and a headless `M8`
  race (PASS, 55 s, no `ERROR` lines in its log).

## 5. Limitations

- **Nothing was built or run.** There is no sanitizer, profiler or runtime evidence. "Confirmed" means the code was
  traced, not that the failure was seen. Per the shared-workspace rules, the build folder was not touched.
- **Guest behaviour was not disassembled.** Several severities (A1, A2, A4, A7, D2, A8 ScreenCount) depend on what the
  recompiled game code reads inside the hooked windows. Settling them needs the generated code or a runtime trace.
- **Hook ordering at the fiber level**, meaning where the guest scheduler can switch fibers inside a hooked call, was
  not assessed. It decides how much the non-RAII swaps matter (A4, B5).
- **Whether `OSResetSystem` and `Exit_801AE58C` are reachable** in normal play (HOME menu) was not confirmed (B1).
- **Not reviewed in depth:**
  - all `menu_*.part.h` files (sampled for constants and statics only)
  - `coin_matrix`/`coin_stacks`
  - most of `tv_director`/`tv_tower`
  - `eight_view_picks.cpp` beyond the reconnect path
  - the translator (`translator/`)
  - aurora's render worker, presentation pacing, texture, EFB-copy and MSAA changes
  - the Linux and macOS builds (the fork targets Windows only)
- **The working tree is uncommitted and moving.** Line numbers are as of Dec 6, 2026.
- **The review used four parallel reviewers.** The lead re-checked the main claims against the source (marked ✔): A1,
  A3, A4, A5, B1, B2, C1, C2, C4 (draw replay, staging buffers), D1, D2 and the CI triggers. The other findings carry
  their reviewer's confidence rating. Upstream code was in scope only where the fork's changes interact with it.
  Pre-existing upstream defects that the fork does not touch were not searched for.
