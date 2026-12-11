# Audit: memory, audio, CPU/float, runtime core, hooks, regions, translator, installer, tests

Read-only audit of `D:\mariokart_8_player\Wiicompiled`, branch `eight-player-split-screen` at f6ef17a1, against upstream merge-base f46a7bf0.
Scope: everything the fork changed outside the eight_view mod proper, input, GX/rendering and config/settings.

Each claim is marked **[V]** (verified: I read the code or ran a read-only scan) or **[I]** (inferred).
Paths are relative to the repo root. Nothing was edited, built or run.

Whole-fork size for context **[V]**: 376 files, +71,257 / -1,631. In `runtime/src` + `runtime/include`: 91 files added, 58 upstream files modified.

---

## 0. Cross-cutting: upstream files ranked by how invasive the fork's edits are

Measured with `git diff --numstat` and hunk counts **[V]**. Only files in this audit's scope.

| Rank | File | +/- | Hunks | What the edits are |
|---|---|---|---|---|
| 1 | `runtime/src/hle/vi.cpp` | +314/-15 | 17 | Frame pacing, display lock, interpolation; logic inserted inside `VI_HLE_PresentFrame` (109 -> 191 lines) and `AdvanceRetrace` (113 -> 143) |
| 2 | `runtime/src/hle/boot_race.cpp` | +369/-48 | 8 | Test boot extended (sections, human counts, bikes); mostly new blocks, some rewrites of upstream functions |
| 3 | `runtime/src/main.cpp` | +210/-7 | 17 | New helpers dropped into main.cpp (`RaiseWindowsProcessPriority` :160-189, problem report in the fatal path :796-806 and :867-881, `WaitForShaderWarmup` :966-1001, fault-module log :1113-1127); `RuntimeMain` 248 -> 288 lines |
| 4 | `runtime/include/isa/ppc_isa_float.h` | +254 | 4 | Float fast paths and shadow singles; one upstream function split in three (`PpcConvertToDoubleBitsInline`, :1253-1293) |
| 5 | `runtime/src/perf_stats.cpp` | +85/-8 | 10 | Extra counters |
| 6 | `runtime/include/guest_abi/dispatch.h` | +64 | 1 | Indirect call site cache, appended at the end (clean) |
| 7 | `runtime/include/guest_abi/memory_access.h` | +33/-2 | 6 | `*Single` load/store forms |
| 8 | `runtime/src/hle/audio/audio.cpp` | +36/-4 | 4 | `PrefetchAxParamBlocks` + address renames |
| 9 | `runtime/src/ppc_helpers.cpp` | +29 | 1 | Timebase trace and deterministic clock in `PPC_Mftb/Mftbu/ReadTimeBase` |
| 10 | 12 files that are 60-100% pure renames (see finding H1) | ~170 lines | 50+ | `MKW_GADDR(hex)` -> `MKW_ADDR(name)`: no behaviour change |

Small, clean edits **[V]**: `guest_abi/memory.h` (1 line, MEM2 size), `memory.cpp` (2 lines), `fiber_manager.cpp` (renames only), `audio_backend.cpp/.h` (startup hold, 10 lines), `product/base_product.cpp` (name), `guest_versions.inc` (1 line, a real upstream bug fix: `809C21D4` delta `+0xB840` -> `-0x47C0`; worth sending upstream **[I]**).

`runtime/src/guest_flat_memory.cpp` and `projects/*` are **not changed** by the fork **[V]** (`git diff --stat` empty).

---

## 1. Memory and expanded player capacity

### 1.1 What the fork added
- MEM2 128 -> 256 MiB: one constant, `runtime/include/guest_abi/memory.h:15` **[V]**. Crash-dump bound `runtime/src/memory.cpp:372` (0x94000000 -> 0xA0000000) **[V]**.
- `runtime/src/hle/eight_view/heap_check.part.h` (253 lines, new): expanded-heap walker behind `MKW_GUEST_HEAP_CHECK` **[V]**.
- `runtime/src/hle/eight_view/lakitu.part.h:55-177`: heap free-space helpers, `SceneMem2Heap`, `Mem2ModelScope` RAII (builds Lakitu banks in the scene's MEM2 heap) **[V]**.
- `runtime/src/hle/eight_view/per_race_state.part.h` (69 lines): `ResetPerRaceState` clears ~30 globals; `AllocateDistanceScratch` **[V]**.
- Localized: yes. Almost all new files; upstream edits are 3 lines.

### 1.2 Duplication, overlap, dead code
- **M1. Guest-pointer range check exists in 4+ forms, two of them stale [V].**
  - Canonical: `mkw::IsGuestPointer`, `runtime/src/hle/mkw/guest_types.h:65-71` (derived from `Memory::kMem*`).
  - Hand-written copy: `IsRam`, `runtime/src/hle/eight_view_audio.cpp:47` (literals 0x81800000 / 0xA0000000; same range today).
  - Wrapper: `IsRam`, `runtime/src/hle/boot_race.cpp:106`. Local copies: `eight_view_menu.cpp:65`, `eight_view_picks.cpp:208`.
  - **Stale 128 MiB bound (0x94000000)**: `runtime/src/hle/split_screen_experiment.cpp:471`, `runtime/src/hle/pipeline_popin_log.cpp:25`, `runtime/src/hle/gx/gx_bloom.cpp:79` and `:211`. A Raceinfo pointer above 0x94000000 would read as "no race" in `InRace()`, which switches race interpolation off. Latent bug if the race heap ever lands in the upper half of MEM2 **[I]**.
- **M2. Expanded-heap knowledge written twice [V].** `"EXPH"` signature, free-list offset 0x3C, 200000-block cap, `MEM::FindContainHeap` call and the free-list sum all appear in both `heap_check.part.h:27-52, 207-211` and `lakitu.part.h:57-72`.
- **M3. "Allocate N bytes on the guest heap, keep registers" is open-coded [V].** `MKW_GUEST_FUNC(80229DCC)` (operator new) appears 21 times in 15 files; in scope: `eight_view_audio.cpp:268-272`, `audio_3d.part.h:60-64`, `per_race_state.part.h:59-63`, `lakitu.part.h:126-128`. Two different register-save idioms are used: `SavedRegs` (GPR + LR + CR only, `lakitu.part.h:36-53`) and a full `CpuContext saved = *ctx` copy (`eight_view_audio.cpp:268, 400`).
- **M4. Five separate "grow this operator-new while X runs" mechanisms, chained in one hook [V].** `OperatorNew_80229dcc` (`audio_2d.part.h:58-84`) asks five independent arm/record pairs on every guest allocation: ItemWarningMgr (`audio_2d.part.h:25-45`, struct `GrownBlocks`), POW (`items.part.h:29-64`), Blooper (`items.part.h:153-217`), race audio (`eight_view_audio.cpp:57-66, 121-134`, struct `Grow`, a second copy of `GrownBlocks`), per-screen object (`screens.part.h:1070-1080`).
- **M5. Doc drift [V].** `docs/8-player/03-memory.md:40` notes the translator's `GuestAddressWindowEnd = 0x94000000` (`translator/src/Translator.Core/CodeGen/CxxLinearCodeGenerator.Expressions.cs:69`) was left at the old bound on purpose; `03-memory.md:74-77` still lists "does the extra MEM2 reach the race heaps" as unknown while `lakitu.part.h:209-216` now relies on measured MEM1/MEM2 numbers.

### 1.3 Hardcoded constants
- 0x94000000 / 0xA0000000 / 0x81800000 literals as in M1 **[V]**.
- `runtime/src/hle/draw_replay.cpp:1342-1343`: local `kMem2Size = 0x04000000` (64 MiB) shadows the name of `Memory::kMem2Size` with a different value **[V]**. `screens.part.h:835` scans "the first 64 MB of MEM2" by literal **[V]**. `system_bridge.cpp:441` tries three literal sizes **[V]**.
- `guest_flat_memory.cpp:399` alias mask `0x0FFFFFFF` and `ax_memory.cpp:136` `kMem2Size - 1` need `kMem2Size` to be a power of two no larger than 256 MiB; the doc says so (`03-memory.md:36-37`) but there is **no `static_assert`** in `memory.h`, `ax_internal.h`, `ax_memory.cpp` or `guest_flat_memory.cpp` **[V]** (grep).
- Heap-layout numbers repeated as literals: `scene + 3224`, `heap + 28`, vtable `+36` (`lakitu.part.h:80-86`) **[V]**.
- Single home: `guest_abi/memory.h` for ranges (already there), `mkw/guest_types.h` for an `ExpHeap` view.

### 1.4 Global state and ownership
- ~30 file-scope globals reset by hand in `ResetPerRaceState` (`per_race_state.part.h:12-50`) **[V]**. A new per-race global that is not added to this list silently carries a dangling race-heap pointer into the next race. Two are deliberately excluded and released by destructor hooks (`:9-10`); `g_mem2ModelAllocator` / `g_mem2ModelAllocatorHeap` (`lakitu.part.h:119-120`) are not in the list either; they are reset in a second place, `lakitu.part.h:370-371` **[V]**. So per-race reset is split over at least three sites (the list, destructor hooks, the Lakitu code).
- All of it is game-thread only **[I]**; nothing documents or asserts that.

### 1.5 Long functions
- `CheckExpHeap` ~100 lines with a 30-line diagnostic dump nested four levels deep (`heap_check.part.h:90-125`) **[V]**. `CreateSpectatorLakitus` 128 lines (`lakitu.part.h:191`) **[V]**.

### 1.6 UB / unsafe
- `heap_check.part.h:96-103`: the "block below" search re-walks both lists reading `c + 0x0C` with no bounds check on `c`; on an already-corrupt heap this can throw `Memory::AccessViolation` out of a diagnostic **[V code, I consequence]**. Test-only path.
- `heap_check.part.h:241`: `Memory::Read32(g_powMgr8 - kBlockHeader + 4)` assumes no alignment padding before the block header (test switch only) **[V]**.
- No strict-aliasing or alignment problems seen: all guest access goes through `Memory::Read*/Write*` **[V]**.

### 1.7 Top simplifications
| # | Change | Benefit | Risk | Effort |
|---|---|---|---|---|
| 1 | Replace every hand-written range check with `mkw::IsGuestPointer`; add `static_assert(is power of two && <= 256 MiB)` next to `kMem2Size` | Removes a latent bug (M1) and 6 copies | Very low; `IsRam` is identical today, the 0x94000000 sites become correct | S |
| 2 | One `GuestHeap` helper (`mkw::ExpHeap` view + `GuestNew(ctx, size)` + one register-save type) used by heap_check, lakitu, audio, per_race_state | ~80 lines less, one place for heap layout | Low | S-M |
| 3 | One "grow allocation" registry: `ScopedGrow{from, to}` and a single lookup in the operator-new hook | Replaces 5 mechanisms; cheaper hot path (operator new) | Low-medium: must keep "every same-size allocation in the call grows" rule | M |

---

## 2. Audio

### 2.1 What the fork added
- `runtime/src/hle/eight_view_audio.cpp` (588 lines, new, own TU): grown SoundTriggerMgr/EchoMgr, guard words, ambience shadows, leading-player params, item roulette sound. 11 hooks **[V]**.
- `eight_view/audio_3d.part.h` (694): extra 3D listeners per bank, listener-list relinking, stereo fold, sound budget. 10 hooks **[V]**.
- `eight_view/audio_2d.part.h` (214): ItemWarningMgr growth, the operator-new hook, 2D pan. 5 hooks **[V]**.
- `eight_view/results_music.part.h` (591): results rows, test capture, team AI count, Star/Mega music, sound statistics, kart sound player count. 11 hooks **[V]**.
- `hle/audio/snd_voice_native.cpp` (302, new): native `Voice::ResetDelta`, default on, with translated and check modes **[V]**.
- Upstream audio edits are tiny: `audio.cpp` prefetch (`:23-49`, `:472`), address renames in `ax_mix.cpp`, `ax_internal.h`, `ax_effects.cpp` **[V]**.
- Localized: yes, apart from the renames.

### 2.2 Duplication, overlap, dead code
- **A1. The "bank" idea is implemented three times with three allocation/copy/swap routines [V]:** ambience shadows (`eight_view_audio.cpp:208-285`), shadow sound managers (`audio_3d.part.h:36-76`), Lakitu holders (`lakitu.part.h:25-30`). Each allocates a block with operator new, word-copies the game object, and swaps a pointer or argument for one call.
- **A2. Two pan rules for the same grid [V].** `EightViewColumnPan` (used at `eight_view_audio.cpp:407, 560` and `audio_3d.part.h:413`) versus `audio_2d.part.h:189-204`, which "learns" `g_panLeft/g_panRight` from the game and applies its own `s_inner = 0.4`. `StereoSplit()` (`audio_3d.part.h:316-318`) always returns 1.0: a dead parameter.
- **A3. Same game facts as raw offsets in several places [V].** `kSoundPan` is defined twice (`eight_view_audio.cpp:206` = 168, `audio_2d.part.h:169` = 0xA8). Raceinfo player `+0x38 & 2` ("finished") is open-coded at `eight_view_audio.cpp:522`, `audio_3d.part.h:109`, `results_music.part.h:430`. `eight_view_audio.cpp:443-468` uses raw `raceMgr + 60/62/63` while `audio_3d.part.h` uses the typed `mkw::audio::RaceMgr`. Raceinfo's address is `MKW_ADDR(kRaceinfoInstance)` in 3 places and raw `MKW_GADDR(809BD730)` in 4 files.
- **A4. Native and translated paths both kept [V].** `snd_voice_native.cpp:51-68, 150-285`: 135 of 302 lines are the check mode. Same pattern in `hle/hud_control_group.cpp` (native by default, `:36`), whose header comment still says "off by default" (`:1`, `:10-11`) **[V: stale comment]**.
- **A5. Always-on diagnostics in hot hooks [V].**
  - `LogFinishVoices` (`audio_3d.part.h:96-142`) runs every frame whenever 8-view is active (`:148-150`), with no switch: a leftover from the Dec 1 playtest investigation.
  - `SoundArchivePlayer_SetupSoundImpl_800a1820` (`results_music.part.h:548-590`) carries two diagnostic modes (~170 lines, `:373-503`, with `std::map` globals) around one functional line (`UpdateKartSoundPlayer`).
  - `RaceMgr_Calc_80710ca0` (`eight_view_audio.cpp:573-588`) checks guard words every frame in release play.
- **A6. Stale header [V].** `eight_view_audio.cpp:8-19` describes "Stage 1" limits ("volume changes for screens 4-7 are dropped", "no echo of their own yet") that the Stage 3 code below (`:183-423`) partly replaced.
- **A7. Six identical one-line wrappers [V]:** `audio_3d.part.h:662-693` (`MKW_GUEST_NEXT` + `AfterActorPosition`).
- **A8. `results_music.part.h` is a grab-bag [V]:** results UI rows, a screenshot test driver (`:58-112`), AI team counts, music and sound diagnostics in one file named for two of them.

### 2.3 Hardcoded constants
- Sound ids 116, 218, 226-230, 303, 304 (`audio_2d.part.h:173`, comments in `eight_view_audio.cpp:475`, `results_music.part.h:508`) **[V]**.
- Sizes: 24 / 256 / 400 / 60 / 116 / 28 / 88 / 0x8BC / 68 / 12 / 92 (`eight_view_audio.cpp:68-80, 198-206`, `audio_3d.part.h:22-32`, `audio_2d.part.h:18-20`, `results_music.part.h:448, 531`) **[V]**. Named locally, not shared with `mkw/guest_types.h`.
- Racer count as literal `12`: `eight_view_audio.cpp:451, 521`, `results_music.part.h:251, 428`, though `mkw::kRacerCount` exists (`guest_types.h:270`) **[V]**.
- `results_music.part.h:581` uses `kMaxLocals` (12) as a "top N" list length: a player-count constant used for an unrelated purpose **[V]**.
- `audio.cpp:42-44`: `count > 128`, `320u` bytes per parameter block **[V]**.
- Pan weights -1 / -0.4 / +0.4 / +1 are in `ColumnPan` and again as `s_inner` in `audio_2d.part.h:197` **[V]**.

### 2.4 Global state and ownership
- `eight_view_audio.cpp`: `g_grow` (:66), `g_guarded` (:88), `g_ambienceMgr`, `g_ambienceShadows` (:208-209), `g_itemFlags` (:488); reset through `EightViewAudioReset` (:142-147) **[V]**.
- `audio_3d.part.h`: `g_audioRaceMgr`, `g_shadowSoundMgrs`, `g_extraListenersReady`, `g_extraListeners`, `g_extraPositions` (:36-41), `g_budgetRaceMgr`, `g_budgetSlots`, `g_budgetCount` (:518-520) **[V]**. `g_extraPositions` is not cleared in `ResetPerRaceState` **[V]**; harmless while `g_extraListeners` is 0 **[I]**.
- `audio_2d.part.h`: `g_panLeft/g_panRight` (:170-171) persist for the process **[V]**.
- `results_music.part.h:515`: `g_kartSoundsPlayer` holds a guest pointer into the archive player's array and is written back when 8-view ends (`:523`); valid only if that array outlives races **[I]**.
- Function-local statics with dynamic allocation in hooks: `s_seen` map (`results_music.part.h:460`), `g_soundStats` (`:385`) **[V]**.
- Guest blocks allocated from the race heap are never freed by the mod; they die with the heap **[I from comments at eight_view_audio.cpp:136-137]**.
- Thread: all hooks run on the game thread **[I]**; `PrefetchAxParamBlocks` runs on the game thread after the mix worker join (`audio.cpp:471-472`) **[V]**.

### 2.5 Long functions
- `Audio_Engine3D_UpdateAmbientParam_806f6df4`: 123 lines (`audio_3d.part.h:342-464`) **[V]**. `Audio_RaceMgr_UpdatePlayerMatrix_80711198`: 86 lines, with a mis-indented loop body (`:193-226`) **[V]**. Upstream `Audio_HLE_Tick` grew by 1 line only **[V]**.

### 2.6 UB / unsafe
- `audio_3d.part.h:437-439`: when no screen was loudest on a side, `screen` is -1 and `static_cast<uint32_t>(screen) % kNativeLocals` evaluates to 3; the code then copies slot 3 of pass 0 and overwrites its volume with 0. Defined, but accidental; should use `BankSlot` behind a `screen >= 0` test **[V]**.
- `audio_3d.part.h:450`: `std::max_element(bankMax.begin() + 1, bankMax.end())` is fine only because `kBanks >= 2` (true: 3) **[V]**.
- `eight_view_audio.cpp:419`: `panned / sum` is safe because `volume > 0` implies `sum > 0` **[V]**.
- Float reinterpretation is done with `memcpy` (`audio_3d.part.h:397-401, 523-527`): correct **[V]**.
- `snd_voice_native.cpp`: uses `FlatRead/FlatWrite` (unchecked) on guest pointers taken from the voice; the translated original had the same exposure **[V code, I equivalence]**.

### 2.7 Top simplifications
| # | Change | Benefit | Risk | Effort |
|---|---|---|---|---|
| 1 | Gate `LogFinishVoices` behind `MKW_EIGHT_VIEW_AUDIOLOG`; move the two sound-trace modes out of the SetupSoundImpl hook into a diagnostics file | Less per-frame work, ~220 lines out of the play path | Very low (log output only) | S |
| 2 | Typed views for Ambience, Listener, RSAR player, SoundPlayer in `mkw/guest_types.h`; one `kSoundPan`; one "racer finished" accessor; one pan function | Removes ~40 magic offsets and A2/A3 duplicates | Low; pan unification must keep today's values exactly | M |
| 3 | A small `BankedCopy` helper (allocate, copy, per-call swap) shared by ambience, listeners and Lakitu; a macro for the six position wrappers | ~100 lines less, one bank pattern | Medium (audio regressions are hard to hear in tests) | M |
| 4 | After a soak period, drop the translated/check modes of `snd_voice_native.cpp` and `hud_control_group.cpp`, or move check mode into a shared "native vs translated" harness | ~250 lines, 2 switches | Low, but loses the A/B tool | S |

---

## 3. CPU/float emulation and runtime core

### 3.1 What the fork added
- `runtime/include/isa/ppc_isa_float.h` (+254): `MKW_FLOAT_FAST_PATHS` (:219-223), input-side test in `PpcForceSingleValueInline` (:230-259), shadow-single helpers (:643-821), split of the lfs widening (:1253-1310) **[V]**.
- `runtime/include/guest_abi/memory_access.h`: `ReadResolvedSingle`, `WriteResolvedSingle`, `FlatReadSingle`, `FlatWriteSingle`, `FlatWriteRamSingle` **[V]**.
- `runtime/include/guest_abi/dispatch.h:657-719`: per-site indirect call cache **[V]**.
- `runtime/src/ppc_helpers.cpp:439-481`: timebase trace and deterministic clock **[V]**.
- `runtime/src/core_placement.cpp` (730, new, Windows only; a no-op stub elsewhere, :726-730) **[V]**.
- `runtime/src/env_switches.cpp/.h` (327 + 37, new): table of 165 switches with tiers; 198 `EnvSwitches::Get` call sites **[V]**.
- New support files: `problem_report.cpp` (633), `perf_sampler.cpp` (633, Windows x64 only), `glitch_recorder.cpp` (462), `frame_capture.cpp` (174), `update_notice.cpp` (157), `timebase_trace.cpp` (72), `mods/*` (hook fingerprints, mods folder) **[V]**.
- `fiber_manager.cpp`: renames only **[V]**.

### 3.2 Duplication, overlap, parked code
- **C1. Reference and fast forms both compiled [V].** `MKW_FLOAT_FAST_PATHS=0` keeps the old `PpcForceSingleValueInline` and widening (`ppc_isa_float.h:249-258, 1307-1309`); the translator keeps `--no-shadow-singles` and `--no-indirect-call-cache`. Three kill switches for paths that are now default.
- **C2. `InvokeIndirectCpuFill` and `InvokeIndirectJumpFill` are the same 12 lines twice, as are the two `*Cached` functions** (`dispatch.h:669-719`), differing only in the slow-path callee **[V]**.
- **C3. `core_placement.cpp` holds four placement policies [V]:** default "together" (`g_together`, :90), "any", "ranked" (`g_ranked`, :98, measured ~3 ms slower, :94-97) and "group" (`g_group`, :103, "opt-in until measured", :99-102). `GroupTick` (:281-335) and the ranked branch of `FindFreeCore` exist only for the opt-in modes. Legacy values `flat`/`flatlog` are still parsed (:86-89).
- **C4. Diagnostic and study files compiled into the shipping exe with hooks always registered [V]:** `hle/draw_replay_study.cpp` (505 lines, 4 hooks, "measurement only"), `hle/lod_study.cpp` (422, 2 hooks, "developer switches only"), `hle/kart_flags_probe.cpp` (104), `timebase_trace.cpp`, `hle/race_determinism.cpp` (848, 4 hooks incl. `Random::__ct`), `hle/deterministic_clock.cpp` (5 hooks), `hle/boot_menu.cpp` (385, test boot), `hle/hud_control_group.cpp`. About 19 hooks serve off-by-default switches. Each hooked function is called through its wrapper on every call, and a hook also keeps the function out of translator inlining (`unlock_all.cpp` header says so) **[V comment, I cost]**.
- **C5. `split_screen_experiment.cpp` is misnamed [V]:** its header says the experiment is history; it now holds the shipping split-screen frame-rate logic (590 lines) and calls the kart-flags probe.
- **C6. Switch-reading boilerplate [V]:** `static const bool x = [] { const char* v = EnvSwitches::Get("..."); return v && strcmp(v, "1") == 0; }();` appears about 52 times, plus 28 `!= nullptr` one-liners, with inconsistent truthiness ("set at all" vs "== 1" vs "first char is 0"). Three raw `std::getenv("MKW_*")` remain outside the table code: `main.cpp:1609` (`AURORA_FORCE_ANISO`), `settings_overlay.cpp:2134` (`MKW_GLOW`).
- **C7. Hot-path additions [V]:** `PPC_Mftb`, `PPC_Mftbu`, `PPC_ReadTimeBase` now call two out-of-line functions per read (`ppc_helpers.cpp:444-449`); both return early when off (`timebase_trace.cpp:50-52`, `deterministic_clock.cpp:72-75`). Cost is small but nonzero **[I]**.

### 3.3 Hardcoded constants
- `core_placement.cpp:45-56, 93, 106-107`: thresholds (0.25, 0.10, 0.30, 0.12, tick 1000 ms) and thread names as wide-string literals that must match `gx_worker.cpp` and aurora's thread names (`:48-49`) **[V]**. A rename on either side silently disables placement for that thread **[I]**.
- `ppc_isa_float.h:229, 687`: `0x1.000004p-126`, `0x1p-100f` (documented) **[V]**.
- `deterministic_clock.cpp:76`: `t_clock += 1000` **[V]**.

### 3.4 Global state and ownership
- Convention used throughout the new core files: globals created with `*new T` and never destroyed, to avoid static-destruction order problems (`core_placement.cpp:116-117`, `env_switches.cpp:224`, `problem_report.cpp:64-71`, `perf_sampler.cpp:72-75, 120, 300-301`, `race_determinism.cpp:72, 98`) **[V]**. Consistent, but undocumented as a rule.
- `core_placement.cpp`: ~15 plain globals (:79-117) owned by the single watcher thread; only `g_stop` is atomic **[V]**. Safe while one watcher exists **[I]**.
- `env_switches.cpp`: `Apply` mutates the process environment (`_putenv_s`, :250, :294) at start-up, then snapshots values that are never freed (:303-306) **[V]**. `Get` before `Apply` falls back to `getenv` with one log line (:312-318) **[V]**.
- `IndirectCallSiteCache` (`dispatch.h:665-667`): one `std::atomic` pointer per call site (about 13,000 sites per the comment), written from any guest-running thread; relies on the dispatch table being immutable after `Finalize` **[V comment, I correctness]**.

### 3.5 Long functions
- `RuntimeMain` 288 lines (was 248) `main.cpp:1512` **[V]**; `VI_HLE_PresentFrame` 191 (was 109) `vi.cpp:803` **[V]**; `AdvanceRetrace` 143 (was 113) `vi.cpp:360` **[V]**; `CaptureStack` 133 `perf_sampler.cpp:163` **[V]**; `Watch` ~108 `core_placement.cpp:576` **[V]**; `GuestTypesCompileCheck` 159 `mkw/guest_types_check.cpp:78` (static checks) **[V]**.

### 3.6 UB / unsafe / portability
- `ppc_isa_float.h:698-709`: GCC/Clang inline asm for x86-64 and AArch64, with a plain bit-cast fallback elsewhere. The comment explains the bit cast is *wrong* under DAZ with LLVM (`:691-694`); so on any other architecture the fallback is knowingly unsafe **[V]**. Portability risk for new targets.
- `ppc_isa_float.h:671-673`: correctness of the shadow add/sub argument assumes round-to-nearest; stated, not asserted **[V]**.
- `audio.cpp:46`, `ppc_helpers.cpp:444`: `__builtin_prefetch`, `__builtin_return_address` (GCC/Clang only; the project builds with clang **[I]**).
- `perf_sampler.cpp:207, 227, 252`: hand-written x64 unwinder reading `DWORD64`/`uint16_t` through `reinterpret_cast` from a copied stack and unwind data; Windows x64 only, alignment is fine there **[V]**.
- `core_placement.cpp:127-159`: `reinterpret_cast` over byte buffers for Windows variable-length structs; standard Windows practice **[V]**.
- `main.cpp:892`: `g_startupClockStart` is a namespace-scope dynamic initializer used as "process start" **[V]**.

### 3.7 Top simplifications
| # | Change | Benefit | Risk | Effort |
|---|---|---|---|---|
| 1 | Move study/diagnostic files (`draw_replay_study`, `lod_study`, `kart_flags_probe`, `timebase_trace`, `race_determinism`, `deterministic_clock`, `boot_menu`, test parts of `boot_race`) behind one CMake option `MKW_DEV_TOOLS` (ON for test builds) | ~2,700 lines and ~19 hooks out of the event build; smaller hook surface for upstream merges | Low for players; test scripts need the dev build. Removing hooks changes translator inlining, so needs a full LocalBuild and a timing check | M |
| 2 | `EnvSwitches::Flag(name, default)` / `Int(name)` / `Is(name, "value")` helpers; migrate the ~80 boilerplate sites | ~250 lines, one truthiness rule | Low if each site's current rule is preserved by the chosen helper | M |
| 3 | Cut `core_placement.cpp` to the default policy; delete ranked/group/any and the legacy names | ~250 lines, 3 fewer modes to keep working | Low (the others are opt-in and one measured worse) | S |
| 4 | Template the two `InvokeIndirect*Fill/Cached` pairs; rename `split_screen_experiment.cpp` to what it is | Small, removes a trap for readers | Very low | S |
| 5 | Move main.cpp's new helpers (`RaiseWindowsProcessPriority`, `WaitForShaderWarmup`, problem-report glue) into their own files, leaving one call each | Upstream merges of main.cpp touch 5 lines instead of 210 | Very low | S |

---

## 4. Hook registration, fingerprints, regions

### 4.1 Count and mechanisms [V, by script over runtime/src]
| Macro | Upstream f46a7bf0 | Fork HEAD | Added |
|---|---|---|---|
| `PPC_NATIVE_OVERRIDE` / `_VOID` (typed replacement; `hle_stubs.h:48-54`) | 347 | 347 | 0 |
| `REGISTER_NATIVE_FUNCTION` (`abi_bridge.h:166`) | 16 | 16 | 0 |
| `REGISTER_NATIVE_FUNCTION_AS` (`abi_bridge.h:169`) | 12 | 15 | 3 |
| `REGISTER_NATIVE_WRAPPER_AS` (`abi_bridge.h:173`) | 1 | 248 | **247** |
| `REGISTER_NATIVE_REPLACEMENT_AS` (`abi_bridge.h:176`) | 1 | 1 | 0 |
| `REGISTER_TRANSLATED_FUNCTION` | 1 | 1 | 0 |

- The fork added about **250 line-level registrations** plus a few more through four fork macros that expand to registrations (`EIGHT_VIEW_COURSE_INIT`, `EIGHT_VIEW_COURSE_LAYOUT`, `EIGHT_VIEW_NOTE_BANKED` in `menu_course_select.part.h:153, 168, 241`; `EIGHT_VIEW_VEHICLE_BANKED` in `menu_kart_select.part.h:776`). Distinct hooked addresses at HEAD: 832 **[V]**.
- **There is effectively one runtime mechanism.** All macros build an `AbiTrampoline` static that registers in `TranslatedFunctionRegistry` (`abi_bridge.h:140-176`). `WRAPPER_AS` and `REPLACEMENT_AS` are both plain aliases of `REGISTER_NATIVE_FUNCTION_AS` (`:173, :176`); the difference exists only as text the translator reads (`NativeModOverlay.Wrapper`, `HookFingerprintEmitter.cs:99`) **[V]**. The fork did not invent a second runtime path. Good.
- **Two ways to reach the original:** `MKW_GUEST_NEXT(pal)` (mod overlay, then base; 353 uses) and `MKW_GUEST_FUNC(pal)` (base only; 204 uses over 118 distinct functions) (`guest_function_imports.h:23-33`) **[V]**. Nothing checks that a function registered as a *wrapper* actually calls `MKW_GUEST_NEXT` for its own address.
- **Not hooks, but the same effect:** fork code is also reached by direct calls placed inside other hooks (for example the operator-new hook fanning out to five features, `audio_2d.part.h:58-83`), and by temporary writes to guest data and DOL tables around a call (`mkw::ScopedGuestWrite`, e.g. `audio_3d.part.h:216-219, 631-638`) **[V]**.
- Largest hook holders: `detail_culling.part.h` 30, `screens.part.h` 17, `menu_course_select.part.h` 14, `menu_texts.part.h` 12, `eight_view_audio.cpp` 11, `results_music.part.h` 11 **[V]**.

### 4.2 Problems
- **H1. The named-address migration is half done and smeared through upstream files [V].** `MKW_ADDR(name)` (`mkw/guest_addresses.h:214`, 154 named constants) has 136 uses; upstream's `MKW_GADDR(hex)` still has 138 (was 186). Twelve upstream files carry diffs that are 60-100% pure renames: `system_bridge.cpp` (37 of 38 added lines), `task_thread.cpp` (23/23), `os/os_internal.h` (19/20), `storage/dvd.cpp` (17/28), `storage/nand_isfs.cpp` (15/15), `audio/ax_internal.h` (14/14), `fiber_manager.cpp` (10/10), `os/os_thread.cpp`, `os/os_interrupt.cpp`, `os/os_init.cpp`, `audio/ax_mix.cpp`, `audio/ax_effects.cpp`. Meanwhile fork-only files still use raw `MKW_GADDR` (`menu_kart_select.part.h` 10, `audio_3d.part.h` 4, `eight_view_cpu_picks.cpp` 5, ...). So upstream merges pay for a rename that the fork's own code has not finished.
- **H2. The committed fingerprint table is stale and covers one region [V].** `mods/hook_fingerprints_ntsc_u.inc` has 817 rows; 15 hooks registered at HEAD are missing (e.g. `801AE7DC` boot_menu.cpp, `8021CCC0` gx_bloom.cpp, `80229DF0`/`80531F70`/`806F0AD8`/`8078E1B0` screens.part.h, `80532D44`/`80535864` race_determinism.cpp, four in detail_culling.part.h, two in menu_drift_select.part.h). `hook_fingerprints_pal.inc` and `_ntsc_j.inc` are empty (1 line each). The unit test checks only that the table is sorted and sane (`runtime/tests/hook_fingerprint_tests.cpp:107-126`), not that it matches the registrations. The table is regenerated by hand (`translator emit-hook-fingerprints`).
- **H3. "8-player hook" is decided by file path [V].** `HookFingerprintEmitter.cs:98`: `source.Contains("eight_view")`. Fork hooks in `boot_race.cpp`, `race_determinism.cpp`, `unlock_all.cpp`, `snd_voice_native.cpp`, `draw_replay*.cpp`, `gx_bloom.cpp` are reported as "runtime hook". 207 of 817 rows are flagged.
- **H4. REL load addresses duplicated [V].** `hook_fingerprints.cpp:39-41` hardcodes `0x805102E0 / 0x8050BF60 / 0x8050FC60` with a comment pointing at `projects/*/recomp.yml`. `kMaxRelImageBytes = 0x01000000` (`:50`).
- **H5. Each hook states its address three times and its name twice [V]:** function name suffix, `REGISTER_*` argument, `MKW_GUEST_NEXT` argument, plus the pretty-name string (e.g. `eight_view_audio.cpp:150-163`). My scan found no suffix/address or name/string mismatches today **[V]**, but nothing but convention prevents one. Comments cite USA addresses while code uses PAL ones (e.g. `eight_view_audio.cpp:149` "USA 0x80710548" above `_80718414`).
- **H6. Three independent text parsers of hook registrations [V for two, I for the third]:** the translator's `RuntimeNativeIndexBuilder` (C#), `runtime/tests/region_address_tests.cpp:217-222` (C++ `std::regex`), and per `guest_addresses.h:11-12` the translator's `GuestAddressTableTests`. The C++ regex `REGISTER_[A-Z_]+\(\s*0x...` does not see `PPC_NATIVE_OVERRIDE(801B0220, ...)` (no `0x`) or the four `EIGHT_VIEW_*` macros **[V regex, I coverage gap]**.
- **H7. Region-specific leftovers allowed by exception [V].** `region_address_tests.cpp:60-65` whitelists a USA vtable literal in `reconnect.part.h` (compared only on NTSC-U) and two "unused template identity" literals in `detail_culling.part.h`.
- **H8. `hook_fingerprints.cpp:58-63`** contains an empty anonymous namespace (leftover) **[V]**. `RunStartupCheck` wraps lambdas in `std::function` for a one-shot check (fine).

### 4.3 Top simplifications
| # | Change | Benefit | Risk | Effort |
|---|---|---|---|---|
| 1 | Decide the rename policy: either revert `MKW_ADDR` renames in upstream-owned files (keep `MKW_ADDR` for fork files only) or finish and upstream it | Removes ~170 lines of merge-conflict surface in 12 files with zero behaviour change | None at runtime (both resolve to the same constant) | S |
| 2 | Generate the fingerprint `.inc` files in the build (or add a test that fails when registrations and table differ); generate all three regions or delete the empty ones | Ends the stale table (H2) | Low; needs clean images for PAL/J in the build environment | M |
| 3 | One macro `MKW_HOOK(pal, Name) { ... MKW_NEXT(ctx) ... }` that derives the function name, the string and the "next" address from one token | Removes triple repetition across ~250 hooks; makes wrapper-without-next impossible | Medium: the translator parses registrations as text, so the parser and the region test must learn the new spelling together | M-L |
| 4 | Mark fork hooks explicitly (macro argument or a file list) instead of `Contains("eight_view")` | Correct conflict reports | Low | S |

---

## 5. Translator (about 560 lines)

### 5.1 What the fork added [V]
- New: `Translator.Cli/HookFingerprintEmitter.cs` (178), `CodeGen/CxxLinearCodeGenerator.IndirectCallCache.cs` (38).
- Edited: `CxxLinearCodeGenerator.KnownSingleFpr.cs` (+115, shadow singles), `.EmitInstruction.cs` (+112), `.Inlines.cs` (+34), `.cs` (+24), `.RegisterResidency.cs`, `.LeafRegisterCache.cs` (+7 each), `Program.cs` (+59).
- Tests: `KnownSingleFprCodeGenTests.cs` (+167), `IndirectCallCacheCodeGenTests.cs` (92, new), `ShadowSinglesTestScope.cs` (27, new), small edits in 6 others.
- Localized: the two new files are clean; shadow singles are threaded through five partial-class files of the upstream generator (moderately invasive).

### 5.2 Findings
- **T1. Process-wide mutable static settings plus thread-static test overrides [V].** `ShadowSinglesEnabled` / `ShadowSinglesOverride` (`KnownSingleFpr.cs:331-337`), `IndirectCallCacheEnabled` / `IndirectCallCacheOverride` (`IndirectCallCache.cs:17-23`), and thread-static `_ctxShadowFprMask` set and restored by hand around one call (`CxxLinearCodeGenerator.cs:702-713`). Set from `Program.cs:105-107`.
- **T2. Helper names derived by string replacement [V].** `Replace("Inline", "ToSingleInline")` (`Inlines.cs:218, 223`) and `Replace("Float32", "Single")` (`KnownSingleFpr.cs`, `SingleLoadHelper`/`SingleStoreHelper`, which are two identical functions). A helper renamed in `ppc_isa_float.h` or `memory_access.h` breaks only at C++ compile time of generated code.
- **T3. FNV-1a implemented twice [V]:** `HookFingerprintEmitter.cs:29-38` and `mods/hook_fingerprints_core.cpp:9-16`; the offline `--compare` parser (`:146-160`) re-parses the generated `.inc` by `Split(',')`.
- **T4. Stale constant [V]:** `GuestAddressWindowEnd = 0x94000000` (`Expressions.cs:69`), cosmetic per doc 03.
- (Checked and fine: build outputs under `translator/src/*/bin` are git-ignored **[V]**.)

### 5.3 Top simplifications
| # | Change | Benefit | Risk | Effort |
|---|---|---|---|---|
| 1 | Pass a `CodeGenOptions` record into the generator instead of statics + thread-static overrides | Removes hidden state and the test scope class | Low-medium (touches generator construction) | M |
| 2 | A table mapping each double helper to its single form (instead of `Replace`) | Fails at translator test time, not at game compile time | Low | S |
| 3 | If C1's kill switches are retired, delete `--no-shadow-singles` / `--no-indirect-call-cache` and the double-form test scope | Fewer paths to test | Low; loses A/B | S |

---

## 6. Installer

### 6.1 What the fork added [V]
- New: `Launcher/WiiCompiled.Setup.Windows/PcChecks.cs` (278), `InteractiveInstall.cs` (132), `UpdateCheck.cs` (80), `Launcher/WiiCompiled.Setup.Common/ProductIdentity.cs` (32).
- Edited (small): `Program.cs` (+22), `GameLaunchService.cs` (+16), `CommandLine.cs`, `ConsoleCommands.cs`, `ShellIntegration.cs`, `UninstallService.cs`, `SelfTests.cs` (+30), `RuntimeConfiguration.cs` (1 line), `Build-Installer.ps1` (output name), `Directory.Build.props` (version).
- Localized: yes; upstream edits mostly replace literals with `ProductIdentity` constants.

### 6.2 Findings
- **I1. Product identity is still spread over three languages [V].** `ProductIdentity.cs:11-25` (C#), `runtime/include/runtime_config.h:159` `kApplicationDirectoryName` and `runtime/src/product/base_product.cpp:8` (C++), and at least six PowerShell scripts with the literal `WiiCompiled8P` (`Bench-Race.ps1:62`, `Remote-Build.ps1:86`, `Test-SimpleControls.ps1:194`, `Test-Slot.ps1:212-239`, `Test-TriggerStop.ps1:53`, `Build-Installer.ps1:462`). Inside the installer itself the string is still literal at `ConsoleCommands.cs:185, 277`, `InteractiveInstall.cs:46, 57`, `UninstallService.cs:12`, `UpdateCheck.cs:41`. The C# comment says the C++ value "must equal" it (`ProductIdentity.cs:17-19`); nothing checks that.
- **I2. Version looks lower than upstream's at the merge-base [V].** `Launcher/Directory.Build.props:4` is `0.9.6-8p.4`; upstream f46a7bf0 has `0.9.7`. `UpdateCheck.IsNewer` compares the base version first (`UpdateCheck.cs:58-63`), and `docs/8-player/35-installer.md:103` describes the same rule. Whether the lower base is intended was not determined **[I]**. The doc's examples still say 0.9.5 (`35-installer.md:55, 80, 141`).
- **I3. Every launch now waits [V].** `GameLaunchService` calls `PcChecks.ConfirmBeforeLaunch` (a 700 ms CPU sample, `PcChecks.cs:31, 163`) and then `UpdateCheck.NewerReleaseVersion` (blocking HTTP, 4 s timeout, `UpdateCheck.cs:40`), one after the other. Behaviour, not a bug; they could run concurrently.
- **I4. Sync-over-async** (`GetAwaiter().GetResult()`, `UpdateCheck.cs:43-45`) inside a method that already returns `Task` (`GameLaunchService` returns `Task.FromResult`) **[V]**.
- **I5. Overlapping "is this PC busy" logic [V].** `PcChecks.cs` (busy programs, power plan, overlays) in the launcher and `core_placement.cpp:485-575` `LogState` (power info via `CallNtPowerInformation`, CPU sets, timer resolution) in the runtime look at the same machine state with separate code and report to different places.
- **I6. Bare `catch { }` blocks** (`PcChecks.cs:107-110, 142-146, 157, 176`) are deliberate ("must never keep the game from starting") but also hide programming errors **[V]**.
- **I7. Win32 constants as local literals** (`PcChecks.cs:95-98`: 0x3, 0x30, 0x10000, 0x40000; 2, 7) and hardcoded power-plan GUIDs (`:43-44`) and overlay process names (`:35-41`) **[V]**. Windows-only by design.

### 6.3 Top simplifications
| # | Change | Benefit | Risk | Effort |
|---|---|---|---|---|
| 1 | One generated identity file (name, data folder, version) consumed by C#, CMake and the PowerShell scripts; replace the remaining literals | Ends I1; a rename becomes one edit | Low | S-M |
| 2 | Run the PC check sample and the update check concurrently, and make the launch path properly async | Up to ~0.7 s faster start, simpler code | Low | S |
| 3 | Update doc 35's version examples and state the base-version rule next to `Directory.Build.props` | Prevents a wrong "newer" comparison after the next upstream merge | None | S |

---

## 7. Fork-added unit tests (runtime/tests)

### 7.1 What exists [V]
| File | Lines | Registered in CTest? |
|---|---|---|
| `region_address_tests.cpp` | 335 | Yes (`runtime/cmake/PlatformTests.cmake:149-152`) |
| `hook_fingerprint_tests.cpp` | 188 | Yes (`:155-168`) |
| `ppc_float_fast_path_tests.cpp` | 208 | **No** (header says "build and run by hand", `:14-17`) |
| `ppc_float_shadow_single_tests.cpp` | 335 | **No** (header `:18-20`) |
| `gx_vtx_shadow_tests.cpp` (+ support) | 1060 | Yes (other reviewer's area) |

### 7.2 Findings
- **U1. The two exhaustive float tests that justify "bit-exact" for the fast paths and shadow singles are not built or run by anything [V].** They protect the highest-risk change in this area (every single-precision op in the game).
- **U2. Verbatim copies of production code inside tests [V]:** `LegacyNarrow` (`ppc_float_shadow_single_tests.cpp:41`, copy of `ConvertPpcDoubleToSingleBits`), `LegacyWiden` and `LegacyForceSingle` (`ppc_float_fast_path_tests.cpp:35, 69`). Intended as frozen references, but the header's own `#else` branch under `MKW_FLOAT_FAST_PATHS=0` is the same reference kept a second time.
- **U3. `region_address_tests.cpp` is a source-text linter written in C++ with `std::regex`** (`:217-222`), with a whitelist (`:60-65`); it overlaps the translator's own address checks (H6) **[V, I for overlap extent]**.
- **U4. `hook_fingerprint_tests` links `env_switches.cpp` and `mods_dir.cpp` and toml11** (`PlatformTests.cmake:155-163`) for a test of a hash-compare function **[V]**; and it does not detect H2.
- **U5. No unit tests at all for:** `core_placement.cpp`, `env_switches.cpp` (table order is checked only at run time, `env_switches.cpp:282-286`), `snd_voice_native.cpp` (check mode in-game only), heap check, audio hooks **[V by file list]**.

### 7.3 Top simplifications
| # | Change | Benefit | Risk | Effort |
|---|---|---|---|---|
| 1 | Register the two float tests in `PlatformTests.cmake` (a reduced sweep by default, the 2^32 sweep behind a label) | The bit-exactness claim is enforced on every change to the float header | None to the game; CI time | S |
| 2 | Make `kSwitches` order a `static_assert`/constexpr check; add a registrations-vs-table check to the fingerprint test | Two run-time log checks become build failures | None | S |
| 3 | Fold the region linter into the translator's existing registration index (one parser) | One parser instead of three | Low-medium | M |

---

## 8. Top findings ranked by benefit / risk

1. **Stale MEM2 bound 0x94000000 in live code** (`split_screen_experiment.cpp:471`, `pipeline_popin_log.cpp:25`, `gx_bloom.cpp:79, 211`) after MEM2 went to 256 MiB; fix by using `mkw::IsGuestPointer` everywhere and asserting the power-of-two rule. **[V]** S, very low risk.
2. **`MKW_GADDR` -> `MKW_ADDR` rename is half done and makes 12 upstream files conflict for no behaviour change.** Pick a policy. **[V]** S, no runtime risk.
3. **Hook fingerprint table is stale (15 hooks missing) and empty for PAL and NTSC-J; no test notices.** Generate it or test it. **[V]** M, low risk.
4. **Exhaustive float tests are not registered in CTest.** **[V]** S, no risk.
5. **Study/diagnostic code ships in the event build with ~19 always-registered hooks** (~2,700 lines). Put behind a build option. **[V lines/hooks, I cost]** M, low risk, needs a full build + timing check.
6. **Per-frame diagnostics with no switch** (`LogFinishVoices`, sound-trace code in the SetupSoundImpl hook). **[V]** S, very low risk.
7. **Five "grow allocation" mechanisms chained in the operator-new hook; heap helpers duplicated between heap_check and lakitu.** One registry, one `GuestHeap` helper. **[V]** M, low-medium risk.
8. **~250 hooks each repeat the address three times; wrapper vs replacement is a naming convention only.** One hook macro. **[V]** M-L, medium risk (translator parses the text).
9. **Env-switch boilerplate (~80 sites, inconsistent truthiness) and `core_placement.cpp`'s three unused policies.** Helpers + deletion. **[V]** M + S, low risk.
10. **Product identity and version spread over C#, C++ and PowerShell; version base (0.9.6) below upstream's (0.9.7).** One generated identity file; confirm the version rule. **[V facts, I intent]** S-M, low risk.

Also worth sending upstream as-is: the `guest_versions.inc` range fix (`809C21D4`), the fault-module line in the SEH report (`main.cpp:1113-1127`).

## 9. What was not checked
- I did not build, run tests or run the game; "no behaviour change" statements for proposals are reasoning from the code, not measurements.
- `vi.cpp`, `boot_race.cpp`, `perf_stats.cpp`, `problem_report.cpp`, `glitch_recorder.cpp`, `perf_sampler.cpp` and `race_determinism.cpp` were surveyed (headers, hunks, function sizes, cast greps), not read line by line.
- The translator's `EmitInstruction.cs` changes (+112) and the translator tests were read only through the diff summary.
- `InteractiveInstall.cs` and `SelfTests.cs` were not read.
- Function lengths come from a brace-matching script; counts of registrations from regex scans. Both can miss unusual formatting.
