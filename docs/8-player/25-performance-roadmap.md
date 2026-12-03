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

The next idea is to stop calling the unwinder at all: walk frames from the unwind data directly, reading through a fault-safe copy (`ReadProcessMemory` on our own process). Until then, profile the non-PGO build; the ranking barely differs.

## Phase 5: native g3d (weeks, the root fix for drawing)

Rewrite nw4r::g3d's drawing path natively, piece by piece. It reads the game's own data in guest memory through typed byte-swapping accessors ([27-typed-structs](27-typed-structs.md)) and talks to aurora directly, skipping both the translated code and the GX command recording. Every piece gets a check mode that runs the old and new paths and compares the GX stream and `G3DState`.

1. `LoadMaterial` (1.2 ms at 8P).
2. `DrawResMdlDirectly` (model drawing).
3. `CalcWorld`/`CalcView` (scene matrices).

**Gain:** drawing from ~6.7 ms toward ~1–2 ms.
**Risk:** high, but contained by the piece-by-piece order and the check modes.

**Use the decompiled source as a reference, not as code to ship.** Decompiled Nintendo code is a licensing grey area, and it can't run as-is anyway: it assumes 32-bit big-endian pointers, while here the data lives in guest memory.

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
