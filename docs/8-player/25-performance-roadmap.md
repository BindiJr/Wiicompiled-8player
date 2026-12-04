# 25. Performance roadmap

Part of the [8-player research notes](README.md). The order in which to try the ideas from [28](28-wild-performance-ideas.md), based on the measurements in [07](07-profiling.md) and [17](17-performance.md).

**The rule for the order:** cheap and safe first, measure every step, and leave the big rewrites until the easier gains are in. Each phase makes the next one easier to measure or to build.

## Where we stand (Dec 2, 2026)

- **8 players at native 60** just fits on a Ryzen 9 5900X: the game thread is busy ~10–11 ms of the 16.7 ms frame, with ~2.5–3.5 ms spare ([17](17-performance.md)).
- **What limits it:** only the game thread. The GX worker, aurora's render worker and the GPU all have spare time.
  - Drawing ~6.7 ms (about 3 µs per draw, ~2,200 draws)
  - Race logic + scene calc ~2.8 ms
  - Audio ~1.4 ms
  - Waiting for the GX worker mid-frame ~2.5–3 ms
- **Already done:**
  - **Vertex-state copy** (on by default).
  - **30 → 60 frame interpolation:** now costs almost nothing.
  - **Auto frame rate** (native 60 → 30 interpolated to 60 → 30, and back by itself).
  - **Three exact switches, built but off:** display-list following, native HUD sort, deferred light-map copies.

## Phase 0: measure properly (done, Dec 2, 2026)

**Goal:** numbers you can trust on a machine where other sessions build and run games.

- [Launcher/Bench-Race.ps1](../../Launcher/Bench-Race.ps1): an interleaved A/B benchmark of headless boot races, with these safeguards:
  - waits for a quiet machine (no ninja, clang, cmake or other WiiCompiled)
  - flags and repeats runs that something disturbed
  - finds each run's log by process ID
  - prints a table and writes CSVs
- **First use:** the three exact switches, alone and together, at 8P 60 fps.

**Gain:** reliable measurements for every later step.
**Risk:** none.

**What it caught on day one:**
- Other sessions compiled for most of the afternoon (more than 100 compiler processes at a time), and two of the first runs were disturbed.
- Waiting for a quiet machine and redoing disturbed runs was essential: the first batch took over an hour to get clean runs.

### Result: the three exact switches (step 1a)

8P, 60 fps, headless boot race, 2 batches of interleaved runs (5 configurations × 2, then default vs all three × 3), outliers dropped, ms per frame:

| | Default before | Display lists | HUD sort | Deferred copies | **All three** |
| --- | --- | --- | --- | --- | --- |
| Idle | ~3.8 | 4.1 | 3.8 | 3.9 | **~4.3** |
| Mid-frame GX wait | ~2.5 | 0.4 | 2.5 | 2.4 | **0.04** |
| Game busy | ~9.9 | 10.8 | 9.8 | 9.8 | ~10.5 |
| End-of-frame GX wait | ~0.4 | 1.2 | 0.4 | 0.5 | ~1.7 |

- **All three together: about +0.5 ms idle, and the mid-frame wait is essentially gone.** The game thread now waits for the GX worker only at the end of the frame. That makes later gains on the game thread count fully.
- Game busy rises a little (+0.6 ms): the game thread now follows display lists itself instead of waiting.
- **All three are now on by default** (Dec 2, 2026). `MKW_GX_VTX_SHADOW_DL=0`, `MKW_HUD_GROUP_NATIVE=0` or `MKW_GX_COPYTEX_DEFER=0` turns each one off again; `check` modes as before.
- A first build crashed in `ControlGroup::Draw` (a null check missing in the new default path). The benchmark's first run caught it and it's fixed, but the shared native-build held the crashing build for ~5 minutes around 16:53.

## Phase 1: free speed (days, no visual change)

| Step | What | Expected gain | Risk |
| --- | --- | --- | --- |
| 1a | Turn on the exact switches | **+0.5 ms measured; done, on by default** | Low: each checked with 0 mismatches |
| 1b | **PGO + thin LTO** (`-O2` today, no profile) | **Measured: +1.5 ms idle at 8P, +1.0 ms at 4P from PGO; LTO adds +0.55 ms at 8P** (see below; [Build-Pgo.ps1](../../Launcher/Build-Pgo.ps1)) | Low: no behaviour change; build-pipeline work |
| 1c | Inline caches for hot indirect calls (`InvokeIndirectCpu`, 0.34 ms) | ~0.2 ms | Low–medium (translator change) |
| 1d | Thread placement: the hot threads on one CCD, raised priority | **Measured: no gain.** CCD 0 only: +0.07 ms (noise); the first +0.6 was too few runs | – (dropped) |
| 1e | Fast path for the `OSDisableInterrupts`/`OSRestoreInterrupts` hooks (0.38 ms of their own time) | **Measured: no gain** (5.74 vs 5.73 ms idle). The cost is the call volume and the callers' register traffic, not the locked exchange. Reverted | – (dropped) |

**How to measure:** phase 0's script, and the same runs at 4P and in menus (PGO helps everywhere).

### Result: PGO of the translated code (step 1b, Dec 2, 2026)

**How it was built:**
- **Two default-off CMake switches** in [PublicProducts.cmake](../../runtime/cmake/PublicProducts.cmake):
  - `MKW_TRANSLATED_PGO_GENERATE=ON` instruments the translated code and links the profile runtime. It also defines `MKW_PGO_GENERATE` for the runtime, so [vi.cpp](../../runtime/src/hle/vi.cpp) writes the counts every 1,800 frames: test runs end with a kill, and the profile is normally written only at exit.
  - `MKW_TRANSLATED_PGO_USE=<file.profdata>` optimizes with the merged profile.
  - Floating-point options are unchanged.
- **Separate build folders** next to native-build (`pgo-gen`, `pgo-use`, and `pgo-base` as the plain baseline), configured with LocalBuild's own `Get-MkwNativeConfigureArguments`. All three are built from the same sources, so the profile is the only difference. A from-scratch build at 8 compile jobs took ~6 minutes.
- **Training:** four headless race scenarios, 2 minutes each (8P at 60, 8P at 60i, native 4P, 8P on another course). The merged profile covers 29,254 functions and is 8 MB.

**Result** (8P and native 4P, both at 60 fps; 3 interleaved runs each, quiet machine):

| ms per frame | 8P base | 8P PGO | 4P base | 4P PGO |
| --- | --- | --- | --- | --- |
| Game thread busy | 10.5 | **9.74** | 6.32 | **5.83** |
| Idle | 4.17 | **4.59** | 9.17 | **9.51** |
| End-of-frame GX wait | 1.85 | 2.23 | 1.11 | 1.25 |
| GX worker busy | 7.7 | 8.0 | 4.0 | 4.1 |

The 8P base column leaves out one outlying run (busy 12.35).

- **The game thread is 7–8% faster at both player counts,** and very steady (PGO runs: 9.73 / 9.73 / 9.76 ms).
- **The exe shrinks from 95.6 to 78.7 MB,** because rarely run code is compiled for size.
- **Idle rises less (+0.4 ms at 8P) because the GX worker is now nearly the limit:** the game thread waits for it at the end of the frame. The GX worker runs runtime and aurora code, which this build didn't profile. Next: PGO for the runtime and aurora too.

### Thin LTO on top of PGO (Dec 3, 2026, night)

Same fresh profile, built once without and once with `-flto=thin`. 8P at 60 fps, 4 interleaved runs each, quiet machine:

| ms per frame | PGO | **PGO + thin LTO** |
| --- | --- | --- |
| Game thread busy | 9.46 | **8.97** |
| GX worker busy | 6.61 | **6.21** |
| Idle | 5.89 | **6.44** |

- **+0.55 ms more idle,** steady across all runs (LTO runs 6.41–6.49).
- **Together with PGO: about +2.2 ms of idle per frame at 8P** over the plain build (≈4.2 → 6.4 ms).
- [Build-Pgo.ps1](../../Launcher/Build-Pgo.ps1) now uses LTO by default (`-NoLto` leaves it out).
- An earlier LTO batch the same night was inconclusive: something outside the benchmark's watch list slowed every run.

### Weaker CPUs: what auto mode does (Dec 3, 2026, night)

The PGO build in auto mode, 8P, with the game restricted to fewer logical CPUs (CPU affinity; same per-core speed as the 5900X):

| CPUs available | Auto settled on | Idle per frame |
| --- | --- | --- |
| 24 logical (all) | native 60 | 5.8 ms (of 16.7) |
| 8 logical (4 cores) | native 60 | 5.0 ms |
| 6 logical (3 cores) | native 60 | 4.1 ms |
| 4 logical (2 cores) | **30 interpolated to 60** (presented 59.9 fps) | 12.1 ms (of 33.3) |

- **Three cores at this speed are enough for native 60 at 8P.** With two, auto drops to 60i within seconds and still presents 60.
- This simulates fewer cores, not slower ones. A slower CPU mostly lowers the idle at every row, so the drop would come earlier.

### Optional PGO build script

[Launcher/Build-Pgo.ps1](../../Launcher/Build-Pgo.ps1) does the whole thing in one command (~13 minutes): instrumented build, 4 training races, optimized build, then a copy with its DLLs and data files to `Programs\WiiCompiled\PgoBuild`. It uses its own build folders (`pgo-gen-all`, `pgo-use-all`), never native-build, and doesn't change LocalBuild. thin LTO is on by default (folder `pgo-use-all-lto`; `-NoLto` leaves it out). Each optimized build folder records the profile it was built with and is rebuilt from scratch when the profile changes: ninja doesn't track the profile file, and thin LTO refuses objects compiled from different profiles (found the same night, when a rebuild after new training failed to link); `-SkipGenerate`/`-SkipTrain` reuse earlier steps.

### Result: PGO for everything (Dec 2, 2026, evening)

Same method, with the whole program instrumented and optimized (runtime, aurora, dependencies), via global `CMAKE_C_FLAGS`/`CMAKE_CXX_FLAGS` in separate build folders (`pgo-gen-all`, `pgo-use-all`). The profile covers 63,982 functions.

| ms per frame | 8P base | 8P PGO translated | **8P PGO everything** | 4P base | **4P PGO everything** |
| --- | --- | --- | --- | --- | --- |
| Game thread busy | 10.46 | 9.77 | **9.5–9.7** | 6.93 | **6.33** |
| End-of-frame GX wait | 1.87 | 2.17 | **1.3** | 1.18 | **0.79** |
| GX worker busy | 7.7 | 7.9 | **6.8–6.9** | 4.29 | **3.74** |
| Idle | 4.19 | 4.61 | **5.5–5.8** | 8.48 | **9.48** |

8P: 3 interleaved runs per build plus 3 more of PGO everything; 4P: 2 interleaved runs.

- **PGO everything: +1.5 ms idle at 8P, +1.0 ms at 4P.** The game thread is ~8–9% faster and the GX worker ~10–13% faster, so the game thread no longer waits longer at the end of the frame.
- It's the largest single gain measured on this machine so far, with no behaviour change: same code, same floating-point options, only the compiler's layout, inlining and branch choices differ.
- The exe is 75.7 MB (95.6 MB without PGO).
- **A false alarm along the way:** two runs looked like hangs. The benchmark script had matched old log folders from earlier sessions that happened to reuse the same process ID. Fixed: it now takes only a log folder created after the run started. Some of the earlier outliers in the switch batches were probably the same thing.

**To make it the normal build:** LocalBuild would need a training step (instrumented build + a few headless races + merge), or a profile file kept with the sources and refreshed now and then. clang ignores functions whose code changed since the profile (and warns), so a slightly stale profile is safe, just less effective. That's a build-pipeline decision for you.

## Phase 2: make the fallback look as good as it runs (days)

Auto mode falls back to 30 interpolated to 60 whenever native 60 doesn't fit, so its artifacts are what players will notice.

| Step | What | Why |
| --- | --- | --- |
| 2a | Debug tint: colour draws by matched, repeated or new | Find artifacts in seconds instead of frame by frame |
| 2b | Game-event resets: respawn, look-back, camera cuts, Bullet Bill, Mega/Mini | Stops the interpolator blending across a jump (the worst artifact) |
| 2c | Stable draw IDs from the game object (ModelDirector or kart pointer) | Identical models (karts, bananas) can no longer swap partners |

**Risk:** low; all of it is inside the interpolation path.

## Phase 3: stop doing work twice (a week or two)

| Step | What | Expected gain | Risk |
| --- | --- | --- | --- |
| 3a | **Half-rate work spread across frames:** light maps, spectator culling, shadows, the second 3D sound pass, the minimap | ~1–1.5 ms | Medium: each needs a by-eye check |
| 3b | Material replay across screens ([17](17-performance.md#proposal-first-optimisation-for-opaque-model-drawing-not-implemented)) | ~0.5 ms | Medium: `G3DState` must match exactly (check mode) |
| 3c | Light maps once per frame instead of per screen | ~0.3 ms | Low code risk, possibly visible |
| 3d | Distance culling on screens 5–8 (visual: needs your OK) | ~0.5–1.5 ms | Low code risk, possible pop-in |

## Phase 4: a better translator (weeks, helps everything)

The biggest gain that doesn't change what anyone sees. It speeds up all translated code, including menus and 1–4 players.

| Step | What | Notes |
| --- | --- | --- |
| 4a | Measure first: how much time goes into guest stack loads and stores, byte swaps and condition-flag emulation | The sampler plus the link-map naming from [17](17-performance.md) |
| 4b | **Keep stack variables in registers:** values in non-escaping guest stack slots become C++ locals | Usually the largest win in static recompilers |
| 4c | ~~Paired singles as SIMD~~: **already done** (`PpcPairVec` in [ppc_isa_float.h](../../runtime/include/isa/ppc_isa_float.h)). What costs is the exactness work around it: NaN resolution per lane, the non-IEEE flush mode, single-precision rounding. Cheaper fast paths (for example skipping NaN resolution when both inputs are ordinary numbers) must stay bit-exact | The matrix-heavy code: scene calc, particles, kart physics |
| 4d | Devirtualize and inline hot callees with the profile from 1b | |

**Gain:** plausibly 1.5–2× on translated code.
**Risk:** translator work, but each function can be checked against the old output.

### Step 4a result: where the generated code's statements go (Dec 2, 2026, night)

Statements in the generated C++ of the 13 hottest game functions in the profile below (g3d material setup and drawing, `PSMTXConcat`, the sound mixer's `Voice::CalcMixParam`, layout `Material::SetupGX`, particle billboards), ~10,200 statements in all:

| What a statement does | Share |
| --- | --- |
| **Reads or writes `ctx->` (the CPU context struct)** | **44%** |
| Guest memory other than the stack frame | 11% |
| The guest stack frame (resolved once per function) | 5% |
| Condition-register emulation | 1.6% |
| Everything else (the actual arithmetic, control flow) | ~38% |

- **The dominant overhead is moving registers in and out of the context around calls,** not stack traffic. Before each call the caller writes its live registers to `ctx`; after it, it reloads every register the callee might have written.
- **The translator already narrows those reloads** to the callee's possible writes (`ResidencyBoundarySync`, a transitive union in [CxxLinearCodeGenerator.RegisterResidency.cs](../../translator/src/Translator.Core/CodeGen/CxxLinearCodeGenerator.RegisterResidency.cs)).
- **The gap:** a callee that saves and restores r28–r31 (or f14–f31) in its prologue and epilogue counts as writing them. So callers reload them after every call. For example, `LoadMaterial` reloads ~15 registers after a call, including r28–r31.

**Second look, the whole program (same night):** across all 4.4 million translated statements, 54% touch `ctx`, over 96,836 call sites. Reloads of non-volatile registers after calls are only ~7% of statements (5% in the hot functions), about 3.4 per call site. Many of the other reloads are dead (overwritten before use), and clang already deletes those; the stores before calls it can't remove. So the "net effect" analysis would remove real but cheap loads (L1 hits): probably a few percent, not the 1.5–2× hoped for. **Measured where the cycles go inside a hot function (same night):** a new sampler option, `MKW_PERF_SAMPLE_FUNC=<guest address>`, histograms the sample addresses inside one function. Lined up with `llvm-objdump` and classified by the instruction before each hit (a sample usually lands just after the slow instruction). For `0x80064F30`, a large g3d material function, 1,288 samples:

| Kind of instruction | Share of the function's samples |
| --- | --- |
| Float/SIMD: PowerPC float and paired-single emulation, rounding helpers | 16% |
| Host stack spills: register pressure in a very large function | 10% |
| Guest memory with byte swaps (`movbe`/`bswap`) | 9% |
| Other guest memory loads and stores | 7% |
| CPU-context (`ctx`) loads and stores | 6% |
| Integer and other | 5% |

The top 80 addresses cover 53% of its samples. **No single overhead dominates.** The context traffic that is 50% of statements is only ~6% of samples here. Float emulation and register pressure matter as much or more, so the translator targets in order of evidence are:
1. cheaper but still bit-exact float emulation (4c: the SIMD is already there; the NaN, flush and rounding handling is what costs);
2. less register pressure (smaller emitted functions, fewer live locals);
3. only then the call-boundary analysis.

### Tonight's profile (non-PGO build, 8P at 60 fps)

**Game thread, own time, ms per frame:**
- g3d's per-shape display-list setup 0.46
- the display-list writer at `0x8004F920` 0.32
- `LoadResMatChan` 0.25
- **the `OSDisableInterrupts`/`OSRestoreInterrupts` hooks 0.38 together**
- `PSMTXConcat` 0.17
- `LoadResTexSrt` 0.16
- the sound mixer's `Voice::CalcMixParam` 0.15
- the native HUD draw 0.14

**Game thread, inclusive:**
- opaque models 3.9 (material setup 1.45)
- race logic 1.9
- translucent models + particles 1.4
- AX audio callbacks 1.3
- scene calc 1.2
- HUD 1.1
- **the doubled spectator culling (`ClipInfoMgr::Update`) only 0.045**, so it's crossed off.

**GX worker:** 3.7 of its ~7 ms is replaying display lists (`GXCallDisplayList` on the worker), the lever if the worker becomes the limit.

**The sampler now works on PGO builds** (fixed Dec 3, ~03:25). Its stack walk used to fault inside Windows' `RtlVirtualUnwind` on PGO-built code, which took the game down (only with `MKW_PERF_SAMPLE=1`). The cause: a garbage frame near the top of a stack whose unwind data reserves a large frame. The walker now adds up each frame's size from its unwind codes (pushes and allocations, following chained unwind data from PGO's hot/cold splitting) and stops if the frame would extend past the stack region. Also kept: a bounds check on the frame register.

### Profile of the PGO + LTO build (Dec 3, 2026)

8P at 60 fps. Per frame, inclusive:
- all drawing 5.3 ms (7.9 in the plain build)
- race calc 2.6 ms (3.7)
- opaque models 2.5 ms, material setup 1.0 ms
- **audio (`__AXOutAiCallback`) 1.55 ms**
- scene calc 0.84 ms
- HUD 0.72 ms

Self time (LTO inlines callees, so this includes their inlined helpers):

| Function | ms per frame |
| --- | --- |
| **`nw4r::snd::AxVoice::ResetDelta`** | **0.73** |
| g3d `0x800637D0` | 0.45 |
| **`nw4r::snd::AxVoiceParamBlock::SetVoiceMix`** | **0.44** |
| g3d `0x80064F30` | 0.41 |
| `LoadMaterial` | 0.40 |

**The next concrete target is the sound library's voice update.** The voice manager calls `Voice::ResetDelta` for every voice each 3 ms audio frame. It goes through `AxVoice::ResetDelta` into `SetVoiceMix`, which copies 23 16-bit mix values into the voice's parameter block, builds a bit mask of the non-zero outputs and sets two dirty flags, between interrupt disable and restore. A native version (exact; checked against the translated one by comparing the bytes it writes) could save maybe ~0.5 ms at every player count. **It needs a full `LocalBuild.ps1`:** all three functions (USA `0x800AB350`, `0x8008A650`, `0x8008BF40`) are in the indirect-dispatch table. So it waits for a time when regenerating the shared build is fine.

**Done (Dec 4, 2026, rendering session): native voice update, on by default.** [snd_voice_native.cpp](../../runtime/src/hle/audio/snd_voice_native.cpp) replaces `Voice::ResetDelta` (PAL `0x800AB3F0`) and with it the whole chain below it (`AxVoice::ResetDelta` and its `SetVoiceMix` call; `SetVoiceMix`'s other caller stays translated). Same reads and writes in the same order; the 48-byte mix array lives on the host stack instead of the guest's, and each AxVoice takes one interrupt disable/restore pair instead of three nested ones (the inner pairs run with interrupts already off, where both hooks change nothing). `MKW_SND_NATIVE_VOICE=0` brings back the translated chain, `=check` runs both from the same state and compares every written field and the interrupt flag.
- **Check** (8 screens): 800,000 calls, 2.7 million AxVoices, **0 mismatches**.
- **Race traces** (`MKW_RACE_DETERMINISTIC=1 MKW_RACE_TRACE=1`, translated vs native): identical over all 103 race seconds, all 12 racers.
- **Speed** (`Bench-Race.ps1`, 8P at 60 fps, 3 interleaved runs each, ms per frame): game thread busy **14.07 → 13.08 (−1.0)**, idle 2.11 → 2.68, fps 56.6 → 58.0. Native was ahead in every pair. The machine was slower than usual that morning (last night's 00:27 build measured 12.4 ms busy instead of its 10.0), so the absolute numbers are high; a single later pair on a quieter machine gave 11.63 → 11.27. Expect roughly 0.4–1 ms at 8P, and a share of it at every player count, since sound runs in every mode.
- Why this rewrite paid when the native material loaders didn't: their cost was the GX output a native version still has to send; this chain's cost was the call overhead itself (three translated calls, register spills to the context and six interrupt hooks per AxVoice, ~130 `Voice::ResetDelta` calls per frame), which the native loop removes.

The next idea is to stop calling the unwinder at all: walk frames from the unwind data directly, reading through a fault-safe copy (`ReadProcessMemory` on our own process). Until then, profile the non-PGO build; the ranking barely differs.

## Phase 5: native g3d (weeks, the root fix for drawing)

Rewrite nw4r::g3d's drawing path natively, piece by piece. It reads the game's own data in guest memory through typed byte-swapping accessors ([27-typed-structs](27-typed-structs.md)) and talks to aurora directly, skipping both the translated code and the GX command recording. Every piece gets a check mode that runs the old and new paths and compares the GX stream and `G3DState`.

1. `LoadMaterial` (1.2 ms at 8P).
2. `DrawResMdlDirectly` (model drawing).
3. `CalcWorld`/`CalcView` (scene matrices).

**Gain:** drawing from ~6.7 ms toward ~1–2 ms.
**Risk:** high, but contained by the piece-by-piece order and the check modes.

**Use the decompiled source as a reference, not as code to ship.** Decompiled Nintendo code is a licensing grey area, and it can't run as-is anyway: it assumes 32-bit big-endian pointers, while here the data lives in guest memory.

### Step 1 started: native material loaders (Dec 3, 2026)

**Approach.** `nw4r::g3d::detail::LoadMaterial` (USA `0x80064A90`, ~1,500 lines of translated code) calls about a dozen `G3DState::LoadRes*` loaders. Rather than replace `LoadMaterial` in one piece, its loaders become native one at a time: `LoadMaterial` stays translated and calls whichever loaders are native. Each new one gets the same check mode, so the method scales to the heavy ones. Behaviour was read from the translated code; the decompilation was used only for names.

**Infrastructure: a GX recorder** (`gx_record.h`, removed with the loaders, see below). The loaders reach the GX layer through gather-pipe writes (`GX_HLE_FIFO_Write8/16/32/Float`, `GX_HLE_FIFO_WriteBurst`), `GXCallDisplayList`, and a few setters. While a recording is open on the game thread, each of those appends an entry (FIFO data byte by byte, so equal bytes compare equal however they were split into writes):
- *Record*: append and emit as usual, for what the original sends.
- *Capture*: append and don't emit, for what a native version would send, without sending it.

**Native so far** (`g3d_native_material.cpp`, `MKW_G3D_NATIVE_MATERIAL=1`, off by default and since removed, see below; USA build only, other regions keep the translated loaders):

| Loader | What it does |
| --- | --- |
| `G3DState::LoadResMatPix` (PAL `0x80062860`) | If the cached pixel state is pending (`G3DState` +8: bit 2 set, low bits == 2): two BP writes built from `G3DState` bytes +0..+3 and a small-data table, then flag bit 0. Clears the small-data "sync" byte and calls the material's 32-byte display list, through `GXCallDisplayList` if the byte was set, else as an inline call-list command |
| `G3DState::LoadResMatTevColor` (PAL `0x80062910`) | The same with the 128-byte TEV colour display list |
| `G3DState::LoadResMatMisc` (PAL `0x80062050`) | Compares the material's z-compare location with a small-data cache; on a change updates it, calls `GXSetZCompLoc` and sets the sync byte |
| `G3DState::LoadResMatChan` (PAL `0x80062C50`, added Dec 3 afternoon) | The two lighting channels as XF writes: ambient and material colours (channel 0's material colour multiplied by a per-model colour scale with the game's own single-precision rounding: int-to-double bias, `fmuls`, `fadds`, `fctiwz`, constants read from `r2`-relative data), the channel controls with the light masks inserted, zeroed channel-1 controls when there's one channel, and the pending GenMode flush (BP GenMode plus XF channel and texgen counts). One of the two heavy loaders (1,291 lines translated, ~0.22 ms per frame at 8P) |

All four are in the indirect-dispatch table, so adding each needed a full LocalBuild (done Dec 3).

**Still translated (fall back by construction):** `LoadResGenMode`, `LoadResTev`, `LoadResMatIndMtxAndScale` (both), `LoadResMatTexCoordGen`, `LoadResTexSrt` (927 lines, 7 calls into matrix code), `LoadResTexObj`, `LoadResTlutObj`, and `LoadMaterial`'s own orchestration.

**Check mode** (`MKW_G3D_NATIVE_MATERIAL=check`): for every call, the native loader runs first with its GX output captured and its guest-memory writes collected (not applied). Then the original runs with its GX output recorded. The two streams must be equal, and guest memory after the original must equal the state before plus the native writes. That's checked over the whole `G3DState` block (0x100 bytes) and a 96-byte small-data window holding the sync byte and the misc cache. `r3` must also match. First mismatches are logged with the first differing word.
- The first run caught a real bug: `LoadResMatPix` mismatched on 1–3% of calls (the native version skipped the two BP writes). The pending test was inverted, bit 2 clear instead of set. `LoadResMatTevColor` had the same code but matched because `LoadResMatPix` always runs before it and sets bit 0, so neither version entered that block there.
- After the fix: **0 mismatches** in every run:

| Run (check mode) | Calls per loader | Mismatches |
| --- | --- | --- |
| 8P Luigi Circuit | 2.6 M | 0 |
| 8P Rainbow Road | 1.4 M | 0 |
| 8P Grumble Volcano | 4.85 M | 0 |
| Native 4P Luigi Circuit | 3.45 M | 0 |

With `LoadResMatChan` added (all four loaders checked together, PGO build):

| Run (check mode) | Calls per loader | Mismatches |
| --- | --- | --- |
| 8P Luigi Circuit | 2.6 M | 0 |
| 8P Rainbow Road | 1.15 M | 0 |
| 8P Grumble Volcano | 3.6 M | 0 |
| Native 4P Luigi Circuit | 3.25 M | 0 |

**Behaviour:** `MKW_RACE_DETERMINISTIC=1 MKW_RACE_TRACE=1`, 8P, switch off vs on: **traces identical**, all 12 racers' place and progress, over all 96 race seconds (three loaders). With `LoadResMatChan` too: identical over the 43 seconds both runs reached (another session's build slowed the native run).

**Speed** (`Bench-Race.ps1`, 8P at 60 fps, PGO build, 2 interleaved undisturbed runs each, ms per frame):

| | Off | Native |
| --- | --- | --- |
| Game thread busy | 9.79 | 10.00 (runs: 9.69, 10.30) |
| Idle (VI wait) | 5.64 | 5.45 |
| fps | 60.0 | 59.9 |

No measurable gain: the difference is within run-to-run spread. That was expected, since these three loaders are small and their cost was mostly the call itself. The gain in step 1 has to come from `LoadResTexSrt`, `LoadResMatChan` and `LoadResTev`, now that the harness exists. One caveat for later: the native loaders are built without the PGO profile's knowledge of them (it was trained before they existed), while the translated ones they replace were profiled; retrain after the big loaders are native.

**Speed with `LoadResMatChan` native too** (3 interleaved runs each, quiet, PGO build, ms per frame): off busy 9.92 / idle 5.57; native busy 10.00 / idle 5.49. Still no gain, though `LoadResMatChan` was ~0.22 ms of the profile.

**What this says about phase 5:** the translated code is already compiled C++ (with PGO), so rewriting a loader's logic natively doesn't make it meaningfully faster. A loader's cost is mostly its GX output: every byte goes through `GX_HLE_FIFO_Write*` → the runtime's FIFO recording for the worker → the worker's FIFO parser → aurora. A native loader makes exactly the same calls. The gain phase 5 promised ("talks to aurora directly, skipping both the translated code and the GX command recording") comes from **skipping the GX encoding and decoding**, not from replacing the translated logic. So the next step should change what a loader emits, not only who runs it:
- **Option A, batched writes:** a native loader builds its whole XF/BP output in one buffer and sends it as one `GX_HLE_FIFO_WriteBurst` (one call instead of ~40 for `LoadResMatChan`). Small change, same bytes; the check mode still applies because the recorder compares bytes. Saves the per-call overhead only.
- **Option B, state, not commands:** a native material path that sets aurora's state directly (TEV, channels, texture matrices) and tells the worker's state mirror, skipping the XF/BP encoding and the worker's FIFO parsing. This is the real phase 5 and needs a different check (compare the worker/aurora state after the material, not the byte stream).
- Before either: measure where `LoadResMatChan`'s ~0.22 ms actually goes (the guest code itself vs `GX_HLE_FIFO_Write*` and below), using the link-map sampler (17-performance.md), to size A against B.

**Where the material time goes (measured Dec 3, 8P at 60 fps, quiet machine).** The sampler now has `MKW_PERF_SAMPLE_FOCUS=<name>[,...]`, which splits a function's inclusive time by its direct callee ([perf_sampler.cpp](../../runtime/src/perf_sampler.cpp)). Runtime functions are named from a link-map relink, as in 17-performance.md. `LoadMaterial` is **1.22 ms per frame**; its own code is only 0.06 ms:

| `LoadMaterial` callee | ms/frame | Of which GX output | Of which game logic |
| --- | --- | --- | --- |
| `LoadResMatChan` | 0.26 | 69% (FIFO writes, 0.16 ms) | 31% |
| `LoadResTexSrt` | 0.25 | ~13% (`GXLoadTexMtxImm`) | 55% own code + matrix helpers (`PSMTXConcat`, …) |
| `LoadResTev` | 0.15 | 89% (`ResTev::CallDisplayList` 0.085 ms + FIFO 0.045 ms) | 11% |
| `LoadResMatTevColor`, `LoadResMatPix`, `LoadResMatMisc` | 0.25 together | mostly their display-list calls | small |
| `LoadResMatTexCoordGen` | 0.08 | | |
| `LoadResTexObj` | 0.08 | 48% (`GXLoadTexObj`) | 52% |
| `LoadResTlutObj`, `LoadFog`, others | ~0.07 | | |

So about half of `LoadMaterial` is the GX layer (gather-pipe writes, display-list calls, GX hooks), and only ~0.35–0.4 ms is game logic that a native rewrite could speed up.

**The bigger find: the gather-pipe write itself.** On the game thread, `GX_HLE_FIFO_Write32` alone is **0.72 ms per frame** of its own time at 8P (plus `Write8` 0.11, `WriteFloat` 0.05, `Write16` 0.03), across all game code: materials, particles, immediate-mode drawing. It's the most expensive runtime function on the game thread. Every 1–4 byte write goes through a thread-local recorder check, `ShouldDefer` (an atomic and two thread-locals), an out-of-line `EnsureAuroraFrameForFifo`, an out-of-line `GxVtxShadow::OnFifoWrite`, and an out-of-line `GxWorker::FifoWrite` that grows a `std::vector` by 5 bytes (zero-filling them), copies the value and checks the flush size ([gx_stubs.cpp](../../runtime/src/hle/gx/gx_stubs.cpp), [gx_worker.cpp](../../runtime/src/hle/gx/gx_worker.cpp)).

**Revised plan, by expected gain:**
- **Option C (new, first): make the gather-pipe write cheap.** One fast path: a single check for "recording for the worker, nothing special active", then append straight into a preallocated buffer (pointer bump, no `vector::resize`, no zero-fill), with the frame-begin and vertex-copy checks reduced to inline flag tests. Exact by construction: the same bytes with the same size tags reach the worker. Expected: a good part of the ~0.9 ms per frame at 8P, in every mode and every player count.
- Option A (batched writes per loader) mostly falls out of C: a burst of 40 small writes costs little once each write is a pointer bump.
- Option B (native material path setting aurora state directly) remains the large structural gain, but is weeks of work; a native rewrite of the remaining loaders' logic alone would win at most ~0.35 ms.

**Option C tried (Dec 3): a cheap gather-pipe write.** [gx_stubs.cpp](../../runtime/src/hle/gx/gx_stubs.cpp) / [gx_worker.h](../../runtime/include/gx_worker.h), `MKW_GX_FIFO_FAST` (on; `0` = the old path):
- The worker's pending FIFO bytes are a preallocated 64 KiB buffer with a cursor instead of a growing `std::vector` (same tag + value layout, same 8 KiB flush threshold; a burst larger than the buffer gets a record of its own after flushing what's buffered).
- The common case is inline: append is a bounds check and a pointer bump, `EnsureAuroraFrameForFifo` is called only while no frame is active (the only time it does anything), and the vertex-state copy's FIFO hook only while the copy is valid (`GxVtxShadow::g_copyValid`, set where the copy is filled or dropped; the hook is a no-op otherwise).
- **Exact:** the worker gets the same bytes. Checked with the vertex-copy check mode (3.2 M queries, 0 mismatches, which exercises the gated hook) and `MKW_RACE_DETERMINISTIC` traces, old vs fast: identical over 94 s.
- **Speed** (8P at 60 fps, 3 interleaved runs each, quiet, ms per frame): old busy 10.45 / end-of-frame wait 0.87 / idle 5.24 / GX worker 6.52; fast busy 10.48 / 0.69 / **5.37** / 6.32. The game thread's own time didn't drop; idle rose ~0.13 ms, within run-to-run spread.
- **So the 0.72 ms the sampler put in `GX_HLE_FIFO_Write32` was not the checks and the vector growth.** It's most likely the irreducible part: hundreds of thousands of calls out of translated code per second, the stores into the buffer, and sampling skid around the atomic load (a suspended thread's instruction pointer tends to land just after a costly instruction). Lesson: a sampler's "self" time in a tiny hot function overstates what a rewrite of that function can win. Confirm with an A/B before building on it.
- Kept on: exact, slightly helpful, and the kill switch restores the old path.

**Where that leaves phase 5:** the cheap levers are spent. Translated logic is already fast, and per-write overhead is already small. What remains is the volume: the game emits its GX state as hundreds of thousands of tiny writes per frame at 8P. Only option B (a native material and draw path that sets aurora's state directly, instead of emitting and then re-parsing GX commands) removes that volume. It's the weeks-long piece, best started with `LoadResTev`, where display-list calls are 89% of the time.

**Removed from the tree (Dec 3, 2026).** The native loaders and the GX recorder were exact but gave no measurable gain, so they're no longer in the sources: unused off-by-default code is only upkeep. None of it was ever committed, so it's kept outside the repository in the shared session notes (`archived-g3d-native-material/`: `g3d_native_material.cpp`, `gx_record.h`, and a patch with the recorder's hooks in `gx_stubs.cpp`, `gx_fifo.cpp`, `gx_dl.cpp` and `gx_pixel.cpp`). Option B would start from them. Putting the loader hooks back needs a full LocalBuild (dispatch-table functions).

**Groundwork for the rendering decision (Dec 3, 2026, evening).** Two new pieces before any rendering change:
- [31-visual-check.md](31-visual-check.md): `Launcher/Visual-Check.ps1` captures frames of a deterministic race and compares two builds pixel by pixel. Same build twice: identical, after making the crowd Miis deterministic too.
- [32-draw-replay-study.md](32-draw-replay-study.md): at 8 screens, model drawing is 2.8 ms per frame, 2.0 ms of it repeats of a model already drawn for another screen. About 62 of those 72 points differ only in camera data (matrices, lights, fog) or state caching. That makes "per-model command replay" (~1–1.5 ms at 8P, ~1 week) an alternative or a first step to this phase's option B. The trade-off is written up there; the choice is open.

**Sized before building (Dec 3, 2026, late):** [33-draw-replay.md](33-draw-replay.md) built option A (exact, no net gain) and then measured what option B could remove: about 1.2–1.5 ms on the game thread and ~1 ms on the GX worker. It also found two cheaper exact targets that B doesn't touch: the worker's display-list lookup and scan (2.4 ms, against 0.6 ms for the draw itself) and the vertex-state copy's gather-pipe parse on the game thread (~1.1 ms). Those come first.

**If phase 5 is picked up again, next in order:** `LoadResTexSrt` (the other heavy one, ~0.25 ms at 8P; its 7 calls into matrix code need to be native or called through), `LoadResTev` (~0.16 ms), `LoadResTexObj` (~0.11 ms), then the small ones (`LoadResMatTexCoordGen`, `LoadResGenMode`: no GX output, only `G3DState` writes, so widen the compared memory to its fields). Each new setter a native version calls needs a recorder entry first (as `GXSetZCompLoc` has).

## Phase 6: build on native g3d (weeks)

Two ways to stop paying for 8 screens, and they combine:

| | Draw once, instanced per screen | Each screen drawn on its own core |
| --- | --- | --- |
| Idea | One instanced draw per model; the shader applies each screen's camera and clips to its cell | Every screen records its own command list in parallel; the GX worker plays them in order |
| CPU work | Becomes about 1× instead of 8× | Stays 8×, spread over 8 cores (same frame, so no added latency) |
| Game-thread gain | Most of the ~3.7 ms drawing growth from 4 → 8 screens | Drawing ~6.7 → ~1 ms; logic and audio stay serial (≈2× overall) |
| Hard part | Per-screen fog, light directions, visibility bits, EFB-copy effects | Thread safety of everything the draw touches (easy in native code, a minefield in translated code) |

**A good split:** instancing for the world, per-core for what stays per screen (HUD, effects).

**Why not a custom Vulkan renderer:** the renderer and GPU aren't the limit ([07](07-profiling.md)); the time goes before anything reaches them. aurora on WebGPU can do the instancing with a shader trick. Vulkan's multiview or viewport index would only make the GPU half a little neater.

## Not on the roadmap

- **Running translated guest code on several threads:** one fixed memory map plus cooperative threading means data races. Only worth a look after the cheap write census from [28](28-wild-performance-ideas.md) (idea 14).
- **Run-ahead, multi-process rendering, lower resolution per screen:** too expensive, or they target the wrong limit.

## Before any of it ships

Several changes live in `aurora-main`, a third-party submodule: interpolation, frame slots, the staging-buffer read fix. They stay local edits until aurora is forked properly (MIT licence, keep the credits). After that, the staging-buffer read fix is worth offering upstream as a small PR.
