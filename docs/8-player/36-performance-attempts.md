# 36. Every performance attempt so far

Part of the [8-player research notes](README.md). Written Dec 5, 2026. One list of everything tried for speed, smoothness or stutter, including what failed or was parked. Detail and method are in the linked docs and commits; this page only says what was tried, where it stands and what it measured.

Unless noted: 8 screens at 60 fps, headless boot race on Luigi Circuit, Ryzen 9 5900X + RTX 4070 SUPER. "Idle" is the game thread's spare time per 16.7 ms frame. Run-to-run noise is about ±0.25–0.5 ms, so gains under that are reported as noise.

**Status words:** *on* = shipped and on by default; *opt-in* = shipped, off by default, a setting or switch turns it on; *experiment* = in the code, off, not meant for players; *rejected* = tried and dropped (code removed unless noted); *parked* = idea or design, not built; *in progress* = uncommitted work.

## Game thread / guest code

| What | Status | Measured | Read |
| --- | --- | --- | --- |
| Per-screen culling for screens 5–8 (second `ClipInfoMgr::Update` pass with cameras 5–8) | on | Without it: 38 fps, +7 ms busy, draws 2,260 → 3,150. At 30 fps it cut draws 27% and ~4 ms. The doubled pass costs only 0.045 ms | [07](07-profiling.md), [17](17-performance.md), [25](25-performance-roadmap.md) |
| Un-culling every ClipInfo on screen 0 so the game keeps updating spectated objects | rejected | Halved the frame rate (60 → 30); narrowed to racers' karts and items within a radius | [06](06-eight-view-mode.md), [09](09-audit.md) |
| 60 fps for 3–8 screens (`GameScene::SetFramerate(false)`, `MKW_FRAMERATE=60`) | on (part of auto frame rate) | 4P: 60 locked, ~8.7 ms idle. 8P: 60 locked with culling, 4–6 ms idle (Nov 28) | [07](07-profiling.md) |
| Double-draw experiment (each screen drawn twice, to size 8 screens) | rejected (removed Dec 3; replaced by 8-view mode) | One extra full scene draw ≈ 0.5 ms game thread | [05](05-double-draw-experiment.md) |
| Drawing screens 5–8 every other frame | rejected | Game clears the whole framebuffer and the shared HUD draws over all cells; would need a guest EFB copy (a sync) | [07](07-profiling.md) |
| Ablations: no second Engine3D audio pass, low-detail spectated karts, no spectator shadows | rejected (features kept on) | No measurable gain (59.3–59.5 fps, all within noise) | [17](17-performance.md) |
| Native `ControlGroup::Draw` sort for the HUD (`MKW_HUD_GROUP_NATIVE`) | on (since Dec 2) | ~0.2 ms idle alone; 0 mismatches in 40,000+ calls | [17](17-performance.md), commit 2a9e1e6 |
| Native sound voice update (`Voice::ResetDelta` chain, `MKW_SND_NATIVE_VOICE`) | on | Busy 14.07 → 13.08 ms on a slow morning; 11.63 → 11.27 on a quieter pair. Expect 0.4–1 ms at 8P, some at every player count. 0 mismatches in 2.7 M voices | [25](25-performance-roadmap.md), commit cfdcd19 |
| Fast path for the `OSDisableInterrupts`/`OSRestoreInterrupts` hooks | rejected | 5.74 vs 5.73 ms idle: no gain | [25](25-performance-roadmap.md) step 1e |
| Native g3d material loaders (`LoadResMatPix`, `TevColor`, `Misc`, `MatChan`) with a GX recorder and check mode | rejected (removed Dec 3; archived outside the repo) | Exact (0 mismatches, millions of calls) but no gain: busy 9.79 vs 10.00, then 9.92 vs 10.00. Cost is the GX output, not the logic | [25](25-performance-roadmap.md) phase 5 |
| Material replay across screens (record camera-independent material GX calls once, replay for other screens) | parked (superseded by draw replay) | Estimated ~0.5 ms | [17](17-performance.md), [25](25-performance-roadmap.md) 3b |
| Draw-replay study: how much of model drawing is repeated work | done (measurement, `MKW_DRAW_REPLAY_STUDY`) | Model drawing 2.81 ms, of which repeats 1.99 ms; ~62 of 72 points replayable in principle | [32](32-draw-replay-study.md) |
| Draw replay, option A (`MKW_DRAW_REPLAY=1`): replay a model's recorded GX output for other screens | experiment (off) | Exact (0 mismatches, pictures and traces identical) but a small net loss: idle −0.21 ms; worker +0.32 ms | [33](33-draw-replay.md), commit 1614a37 |
| Draw replay v2 step 1: worker reads a replay's bursts from the recording (`MKW_DRAW_REPLAY_BYREF`) | experiment (inside replay, off) | Game thread −0.2 ms vs v1 (8.53 → 8.33); idle still equal to replay off | [33](33-draw-replay.md), commit de71705 |
| Light maps once per frame instead of per screen | rejected | Exact, but only ~0.1 ms left after deferred copies (was ~0.7 ms on Dec 1) | [32](32-draw-replay-study.md) |
| HUD shared parts drawn once | parked | HUD ~0.8 ms at 8P, mostly picture panes in ~60 layouts; no quick exact fix | [32](32-draw-replay-study.md), [28](28-wild-performance-ideas.md) |
| LOD: keep a human's low-detail kart at any distance (fixes floating drivers, `MKW_LOD_KART_FAR=keep`) | in progress (on by default in the uncommitted `lod_study.cpp`) | ~+12 small draws per frame, ~0.1 ms: not measurable | [34](34-lod-and-distance.md) |
| LOD: hide the driver with its kart (`MKW_LOD_KART_FAR=hide`) | in progress, switch off | ~−0.1 ms, not measurable; racer pops out at 8,000 units | [34](34-lod-and-distance.md) |
| LOD: move detail switches out with resolution (`MKW_LOD_SCALE=k`) | in progress, switch off | One clean run inside default's range; needs a quiet-machine bench | [34](34-lod-and-distance.md) |
| Distance culling on screens 5–8 | parked (visual change, needs OK) | Guess 0.5–1.5 ms | [28](28-wild-performance-ideas.md) B3, [25](25-performance-roadmap.md) 3d |
| No bloom/DOF/lens flare or fewer particles on screens 5–8 | parked (visual) | Guess 1–2 ms (largely gone as a sync cost since deferred copies) | [17](17-performance.md), [28](28-wild-performance-ideas.md) |
| Interlaced screens (half the cells per frame, aurora restores the rest) | parked (visual, high risk) | Up to ~3 ms | [28](28-wild-performance-ideas.md) idea 7 |
| Half-rate work spread across frames (light maps, spectator culling, shadows, minimap) | parked | ~1–1.5 ms guessed | [25](25-performance-roadmap.md) 3a, [28](28-wild-performance-ideas.md) G5 |
| Native leaf functions (matrix kernels, frustum tests) | parked | ~0.1–0.3 ms each | [28](28-wild-performance-ideas.md) idea 10 |
| Native g3d material path setting aurora state directly (option B / phase 5–6, draw-once instancing) | parked | Ceiling ~1.2–1.5 ms game thread + ~1 ms worker; weeks of work | [25](25-performance-roadmap.md), [33](33-draw-replay.md) |
| Native camera-dependent texture-matrix loaders (to make replay pay) | parked | Would remove most of a replay's 0.45 ms | [33](33-draw-replay.md) |
| Screens 5–8 recorded on a second host thread; guest sound thread on its own thread | parked (very high risk; the write census that would decide it isn't done) | Up to ~3 ms / ~1 ms | [28](28-wild-performance-ideas.md) ideas 14–15 |

## GX command stream and GX worker

| What | Status | Measured | Read |
| --- | --- | --- | --- |
| Game-thread copy of the vertex state (`MKW_GX_VTX_SHADOW`), so particle `GXGetVtxDesc` queries don't sync | on | 0 mismatches in 15 M queries; mid-frame wait −0.2–0.4 ms; no frame-time change at 8P (the cheap queries went, the expensive first one stayed) | [17](17-performance.md), commit 8266f51 |
| Vertex copy follows display lists and gather-pipe commands (`MKW_GX_VTX_SHADOW_DL`), plus a per-list cache | on (since Dec 2; opt-in Dec 1) | Mid-frame wait 3.0 → 0.24 ms; +0.8 ms idle in a quiet window; cache cut list walking 1 → 0.35 ms | [17](17-performance.md), [25](25-performance-roadmap.md) |
| Light-map `GXCopyTex` as a worker command (`MKW_GX_COPYTEX_DEFER`) | on (since Dec 2) | ~0.2 ms alone; never needed its safety sync | [17](17-performance.md) |
| The three exact switches above together | on | +0.5 ms idle; mid-frame GX wait 2.5 → 0.04 ms | [25](25-performance-roadmap.md) 1a, commit 2a9e1e6 |
| Cheap gather-pipe write (`MKW_GX_FIFO_FAST`: preallocated buffer, inline gates) | on | +0.13 ms idle, within noise; kept as exact and simpler. The sampler's 0.72 ms in `Write32` was mostly skid | [25](25-performance-roadmap.md) option C, commit 3a7dd81 |
| Fast path for gather-pipe bursts (inline gates, whole-BP skip in the copy's parser) | rejected | Whole path 0.2–0.25 ms; no difference; sampler's 0.5 ms was skid | [33](33-draw-replay.md), commit 7a47636 |
| Layout hash by parts in the display-list scan cache (`MKW_GX_LAYOUT_HASH`) | on | GX worker busy 6.27 → 5.85 ms (−0.42); game thread unchanged | [33](33-draw-replay.md), commit b10cbeb |
| Display-list digest by write generation (`MKW_GX_DL_DIGEST=generation`) | opt-in (off: trusts a different signal, user's call) | GX worker −0.20 ms more; 0 stale skips in 55 M lookups. Dec 8 with the geometry cache on: game thread −0.20 ms as well, 0 stale in 97 M lookups (M8 + battle), Visual-Check identical, SimDiff PASS | [33](33-draw-replay.md), commit b10cbeb |
| Memo for display-list following (vertex sizes, repeated register loads) | rejected, twice | Exact; first try no measurable gain; second (plus direct-mapped table) 67 → 63 ns per list = 0.03 ms | [33](33-draw-replay.md), commit f6197d7 |
| Skip the vertex-layout republish to aurora on the worker | rejected | Exact but skipped 184 of 16 M list draws: the game resets the layout before nearly every shape | [33](33-draw-replay.md) |
| Join the GX worker after the VI wait instead of before | rejected | At most ~0.15 ms could overlap; the 0.55 ms `fifo::drain()` must finish first | [33](33-draw-replay.md) |
| Filtering redundant BP/XF writes in the runtime | rejected | 57% of BP and 84% of XF writes repeat a value, but aurora already drops them with one compare | [33](33-draw-replay.md) |
| Cheaper per-command gather-pipe parse, flat-hash display-list cache | parked (mostly covered by the attempts above) | ~0.3 ms if halved | [28](28-wild-performance-ideas.md) |

## aurora renderer and GPU

| What | Status | Measured | Read |
| --- | --- | --- | --- |
| Larger vertex/index/storage buffers for 8 screens | on (aurora c7149cd) | Correctness: a frame with culling off overran the 2 MiB index buffer | [06](06-eight-view-mode.md), [aurora-buffer-sizes.patch](aurora-buffer-sizes.patch) |
| 30 → 60 frame interpolation for 30 fps races (the dormant aurora path, unlocked) | on as auto's "60i" level, and a setting | First prototype: 60.0 fps but ~8 ms on the GX worker, headroom 15 → 7 ms | [28](28-wild-performance-ideas.md) idea 1, aurora 6c5ec7a |
| ‣ Never read the GPU staging buffer back (uniforms and vertex hashing from CPU copies) | on | Writing in-between uniforms 4.0–4.4 → 0.6 ms; helps every interpolated mode | [28](28-wild-performance-ideas.md) |
| ‣ Third frame slot (`FrameSlotCount` 2 → 3) | on | Removed a 4–5 ms wait for a free slot | [28](28-wild-performance-ideas.md) |
| ‣ Result after both | | 8P 30 → 60 costs ~1 ms of headroom (12.8–15.6 ms idle of 33.3); holds 60 with +8 ms injected load | [28](28-wild-performance-ideas.md) |
| 60 → 120 interpolation at 8P (forced 60 fps game) | doesn't fit | 25 ms frames → 19–20 ms after the fixes | [28](28-wild-performance-ideas.md) |
| 120 fps interpolation (current session) | on as a setting | Reaches 120; ~102 with MSAA 4x, limited by aurora's render thread | not yet documented |
| MSAA 2x/4x/8x (depth resolved for depth copies) and forced 16x anisotropy | opt-in (F10, off by default) | Measured free at 8 screens 60 fps: game busy 8.0–8.5 ms with 4x + anisotropy | aurora 3b330fe, commit 486d2dc |
| XXH3: long seeded hashes reuse a per-thread secret instead of regenerating it (FIFO thread) | on (aurora 52d8158) | Exact; gain within noise (hashing was ~0.6 ms per frame there) | aurora 52d8158 |
| Reuse the cached pipeline when the rebuilt pipeline config is byte-identical | on (aurora 52d8158) | Exact; gain within noise (`populate_pipeline_config` is ~0.57 ms per frame) | aurora 52d8158, [33](33-draw-replay.md) |
| Incremental pipeline-config rebuild in the FIFO thread (only what changed) | parked | – | [33](33-draw-replay.md) |
| Profile of aurora's FIFO processor (the last link before the render worker) | done (measurement) | 6.5 ms per frame; the frame ends when it does, ~1.1 ms after the game thread | [33](33-draw-replay.md) |
| Renderer rewrite (Vulkan/OpenGL), lower resolution per cell, GPU multiview | rejected | GPU and render worker are not the limit; the guest bakes camera matrices into commands | [07](07-profiling.md), [28](28-wild-performance-ideas.md) |

## Shaders and stutter

| What | Status | Measured | Read |
| --- | --- | --- | --- |
| Repair a corrupt pipeline/Dawn cache on open (`PRAGMA quick_check`, move aside, re-merge the seed) | on (aurora 6c5ec7a) | Fixed the intro pop-in: every launch had recompiled every shader since a crashed test | [09](09-audit.md) T4 |
| `[popin]` log: race stage, pipelines queued/built, skipped draws | on (diagnostic) | – | [09](09-audit.md), commit be2f30d |
| Menu character/vehicle pictures skip draws whose shaders are still compiling | on (aurora 77ad886) | Removed 100+ ms stalls on the first view of each model; a copy's first 8 frames still wait | commit 228fcfd |
| Seed pipeline cache grown 1,101 → 2,172 pipelines | on | Covers every character picture, each class's first vehicles, courses played so far | commit 228fcfd |
| "Pre-build all kart shaders" menu sweep (scripted menu navigation) | rejected | Abandoned: the scripted navigation kept getting trapped in the Mii picker; replaced by the two rows above | current session |
| Controller input on its own thread, one SDL event pump per frame | on (aurora 0fda4b2) | Pump was 10–16 ms per frame while the mouse moved; logged 204 s 6-screen race with no frame over 20 ms | commit b9f9ede |
| Controller plug/unplug without game-thread stalls | on (aurora a661eaf) | Stalls 120–225 ms → 15–26 ms | commit 1f77502 |
| Headless test runs get their own cache folder | parked (not found in the code) | – | [28](28-wild-performance-ideas.md) idea 13 |
| Pre-warm each course's pipelines during loading | parked | – | [28](28-wild-performance-ideas.md) idea 13 |

## Threading and scheduling

| What | Status | Measured | Read |
| --- | --- | --- | --- |
| Thread pinning (`MKW_PIN_THREADS=split/siblings`) | rejected (removed Dec 3) | Sharing one core's hyper-threads costs 2.2–3.3 ms; separate cores only ~+0.35 ms, Windows already does it | [17](17-performance.md) |
| Whole game on one CCD, above-normal thread priority | rejected | 5.81 vs 5.74 ms idle: noise | [25](25-performance-roadmap.md) 1d, [28](28-wild-performance-ideas.md) idea 6 |
| Start at above-normal process priority (`MKW_PROCESS_PRIORITY`) | on (as practice, not a fix) | Did not stop busy-PC dips at any priority class | [33](33-draw-replay.md), commit 81d85a7 |
| Core placement: a physical core of its own for each busy thread (`MKW_CORE_PLACEMENT`; four threads since Dec 4 night) | on | Under six background threads: busy 14.76 → 12.07 ms, 54–56 → 59–60 fps. Quiet-PC cost not benchmarked | [33](33-draw-replay.md), commits 3c2dd44, de71705 |
| Faster-reacting core placement (250 ms tick, move at 20%) | parked (bench spoiled) | – | [33](33-draw-replay.md) |

## Build and compiler

| What | Status | Measured | Read |
| --- | --- | --- | --- |
| PGO of the translated code only | superseded | Busy 10.5 → 9.74 ms at 8P, 6.32 → 5.83 at 4P; exe 95.6 → 78.7 MB | [25](25-performance-roadmap.md) 1b |
| PGO of the whole program | on (stored profile, LocalBuild default) | +1.5 ms idle at 8P, +1.0 at 4P; GX worker 10–13% faster. LocalBuild check: +1.36 ms | [25](25-performance-roadmap.md), [30](30-pgo.md), commit 3da225b |
| Thin LTO on top of PGO, with a ThinLTO cache | on (LocalBuild default since Dec 3) | +0.55 ms idle (+0.5–0.9 in a second batch); PGO + LTO ≈ +2.2 ms over plain. Cache: one-file rebuild 67 → 11 s | [25](25-performance-roadmap.md), [30](30-pgo.md), commit 531a69a |
| Repaired `native-build`'s damaged `.ninja_deps` (build speed only) | done | No-op build ~150 s → 0.3 s | [30](30-pgo.md) |
| Translator: where the generated code's time goes (step 4a) | done (measurement) | `ctx` traffic is 54% of statements but ~6% of samples; float emulation 16%, spills 10%, byte-swapped memory 9% | [25](25-performance-roadmap.md) phase 4 |
| Translator improvements: cheaper bit-exact float emulation, less register pressure, call-boundary analysis, indirect-call inline caches (~0.2 ms) | parked | – | [25](25-performance-roadmap.md) phase 4, 1c |
| Large pages for guest memory; `-O3` on hot files | parked (not tried) | – | [28](28-wild-performance-ideas.md) |

## Frame pacing and display

| What | Status | Measured | Read |
| --- | --- | --- | --- |
| Auto frame rate v1 (drop to 30 for the rest of the session) | replaced | One spike made a whole session 30 fps | [07](07-profiling.md), [17](17-performance.md) |
| Auto frame rate that recovers: native 60 → 60i → 30 and back | on (default for 5–8 players) | Drops to 60i under +8 ms load and still presents 60.0; back to native 60 ~10 s after. With 2 cores auto settles on 60i at 59.9 fps; 3 cores hold native 60 | [28](28-wild-performance-ideas.md) idea 5, [25](25-performance-roadmap.md) |
| Even present pacing for native frames | on (aurora ed1805c) | Frames within 1 ms of 16.67 ms: 79% → 96%; within 0.25 ms: 30% → 74% (240 Hz display) | commit 73baba3 |
| VI clock locked to the display's exact refresh (DWM rate) | on | Removes a dropped/repeated refresh every ~19 s on a 239.958 Hz display | commit b9f9ede |
| Late frame start (input lag) | parked | Up to ~10 ms less lag at 30 fps | [28](28-wild-performance-ideas.md) idea 9 |
| Interpolating from the game's real half-step transforms instead of guessing | parked | – | [28](28-wild-performance-ideas.md) |

## Measurement tools

| Tool | What it gives | Read |
| --- | --- | --- |
| `MKW_PERF_STATS=2` + aurora render-worker busy counter | Per-thread ms per frame, waits, draws, fps | [07](07-profiling.md), aurora 3d732c9 |
| Sampler `MKW_PERF_SAMPLE` (+ `_FOCUS`, `_FUNC`, `_THREAD`), link-map naming, PGO-safe stack walk | Inclusive/self time per function on any thread | [17](17-performance.md), [25](25-performance-roadmap.md), [33](33-draw-replay.md) |
| `Bench-Race.ps1` + `Bench-Guard.ps1` | Interleaved A/B runs; waits for and flags a busy or throttled machine | [25](25-performance-roadmap.md), commit 90d8ceb |
| `Visual-Check.ps1`, frame capture, deterministic crowd Miis | Pixel-exact comparison of two builds | [31](31-visual-check.md) |
| Deterministic race traces (`MKW_RACE_DETERMINISTIC`, `MKW_RACE_TRACE`) | Proves race logic unchanged | [29](29-race-replays.md) |
| Check modes on every exact change (`=check`) | Old vs new path compared live | throughout |
| `MKW_EXP_SLOW_MS` (+ `_FROM`/`_TO`) | Injected game-thread load for auto frame rate tests | [07](07-profiling.md), [28](28-wild-performance-ideas.md) |
| `AURORA_PRESENT_TRACE`, `AURORA_PUMP_PROFILE`, `MKW_CORE_PLACEMENT=log` | Per-present log, slow event-pump split, busy threads by name | aurora ed1805c, 0fda4b2; [33](33-draw-replay.md) |
| `MKW_DRAW_REPLAY_STUDY`, `MKW_LOD_STUDY` | Repeated-draw and level-of-detail studies | [32](32-draw-replay-study.md), [34](34-lod-and-distance.md) |

## Biggest wins

1. **PGO + thin LTO:** about +2.2 ms idle per frame at 8P, no behaviour change.
2. **Per-screen culling for screens 5–8:** the difference between 38 fps and a locked 60.
3. **30 → 60 interpolation (60i) and the recovering auto frame rate:** a steady 60 presented even when native 60 doesn't fit, at ~1 ms of headroom.
4. **Native sound voice update:** roughly 0.4–1 ms at 8P, some at every player count.
5. **The three exact GX switches:** +0.5 ms, mid-frame waits gone.
6. **Core placement:** 54–56 → 59–60 fps on a busy PC.
7. **Smoothness fixes:** even present pacing, display-locked VI clock, input thread, menu-picture shader skip and the cache repair.

## What's left

- **aurora's FIFO processor is the last link** (6.5 ms per frame at 8P, finishing ~1.1 ms after the game thread): incremental pipeline-config rebuild and cheaper per-draw work there come first.
- **Send fewer GX commands:** drawing is bound by command volume, not game logic. Options are distance culling or LOD on screens 5–8 (visual, needs your OK) and the native material path (option B, ceiling ~1.2–1.5 ms, weeks).
- **Smaller open items:** commit the LOD study and bench `MKW_LOD_SCALE` on a quiet machine; bench core placement's cost on a quiet PC and the faster tick; give headless runs their own shader cache; pre-warm pipelines at race load; HUD shared parts; translator float emulation.
- **Higher frame rates:** 120 fps with MSAA 4x is limited by aurora's render thread (~102 fps).
