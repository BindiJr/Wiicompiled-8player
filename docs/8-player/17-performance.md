# 17. Performance at 8 players

Part of the [8-player research notes](README.md). Follows [07-profiling.md](07-profiling.md).

The question: what costs the most when 8 screens are drawn, and why does auto frame rate sometimes drop to 30 fps in playtests?

**Short answer:**
- **The single biggest 8-player cost is a GX worker sync in the particle renderer.** Before every particle emitter is drawn, `nw4r::ef::DrawStrategyImpl::SetupGP` asks GX for the current vertex descriptor and formats (6 queries). Each query waited for the GX worker to run everything queued so far. With 8 screens the game thread spent about 4.3 ms of a 16.7 ms frame under those queries; at native 4P about 2.1 ms.
- **First fix, done: a game-thread copy of the vertex state.** It answers 99% of those queries without waiting and is exact (0 mismatches in 15 M checked queries). But the gain is small: about 0.4 ms less GX wait per frame, and no measurable frame-time change at 8P ([A/B](#ab-the-vertex-state-copy)). The queries it removed were the cheap ones. The expensive wait is the first query after a model's display list, which still has to sync, and it still costs about 2.7 ms per frame at 8P. Removing that needs the copy to follow display lists too (opportunity 1 below).
- **The 8-view hooks themselves are cheap.** The largest one on the game thread (`ModelDirector::SetDisableDrawScnOptionsFromClipInfo`) is about 0.3% of the game thread.
- **The extra 8-player cost is almost all drawing.** Race logic (`GameScene::calc`) barely grows. The draw side grows by about 3.5 ms per frame: particles (mostly the sync above), translucent and opaque model passes for 4 more cameras.
- **The renderer and GPU are not limits** (as in [07](07-profiling.md)): aurora never waits for a free frame, render worker ~5 ms, GX worker ~7 ms per frame.
- **Other programs matter more than expected.** On this machine 8 views at 60 fps had about 2 ms of idle per frame before the fix. A clang build or a second game instance on the same CPU easily pushes over 20 ms steps, and auto mode then switches to 30 fps **for the rest of the session**. Several of the first benchmark runs here were spoiled exactly that way.

## Tools

### Sampling profiler (`MKW_PERF_SAMPLE`)

[perf_sampler.cpp](../../runtime/src/perf_sampler.cpp) (new, Windows x64). `MKW_PERF_SAMPLE=1` starts a thread that suspends the game thread and the GX worker about 1000 times a second, walks their stacks with the x64 unwind tables, and counts every function on them. Frames are named from the runtime's function registry: translated guest functions by their `func_<USA address>` name, runtime hooks by their registration name (marked `(hook)`). Every `MKW_PERF_SAMPLE_WINDOW` seconds (default 30) after `MKW_PERF_SAMPLE_DELAY` (default 40, to skip boot) it logs:

```
[perf] sampler: thread game, 30 s, 19024 samples (0 failed) | leaf: game code/hooks 47.5%, runtime 12.2%, os/wait 39.4%, other modules 0.9%
[perf]   inclusive (named):
[perf]      29.8%  297.73 ms/s  func_8023C78C
...
[perf]   self (innermost named frame, exe code only):
```

- `inclusive`: share of samples with the function anywhere on the stack. Includes time the thread spent blocked below it (a sync, a sleep), which is what makes the GX syncs stand out.
- `self`: samples running code in the executable, charged to the innermost named frame (runtime code without a registry name is charged to the hook or guest function that called it).
- `MKW_PERF_SAMPLE_TOP` sets the list length (default 40; use 200 to see the 8-view hooks).
- Off by default, and nothing runs when it is off. Overhead when on: about 0.3 ms of game-thread time per frame.

The executable has no symbol table, so names are `func_XXXXXXXX`. Map them with `projects/mkwii-ntsc-u/MAP.txt`; the script used here (`sym.py`, a dozen lines) replaces `func_XXXXXXXX [XXXXXXXX]` with the MAP name. Two GX hooks share code with their neighbours after linking (identical code folding), so a hook name can occasionally be its twin: `GX__GetVtxDesc` really is `GXGetVtxDesc` here (checked in the generated code of `SetupGP`).

### Benchmark setup

All runs: NTSC-U, headless, Luigi Circuit, `MKW_BOOT_SECTION=27 --race-players=4 --race-cpu` (fixed seeds), `MKW_PERF_STATS=2`, 110 s per run, race windows only (the first race window is dropped). "8P" means `MKW_EIGHT_VIEW=1 MKW_EIGHT_VIEW_PADS=1 MKW_EIGHT_VIEW_PADS_CPU=1`: 8 screens, racers 5–8 local players driven by the CPU (the playtest setup without the pads). "8P spectator" is `MKW_EIGHT_VIEW=1` alone. `MKW_FRAMERATE=60` forces 60 fps so the budget is 16.7 ms. Machine: Ryzen 9 5900X, RTX 4070 SUPER, window config 2560×1369 (headless still renders, hidden).

Runs only start after the machine has been free of other game instances, ninja and clang for 30 s, and a sampler records whether any appeared during the run. Runs with company were discarded.

A headless run's numbers stand in for a windowed run: aurora renders the same frames into a hidden window. GPU time is not measured directly, but aurora's "frame begin" wait stayed at 0.0–0.8 ms, so the GPU was never what the frame waited on.

## Baseline (before the fix)

ms per frame, averaged over ~24 race windows of 240 frames:

| ms per frame | Native 4P, 60 fps | 8P, 60 fps |
| --- | --- | --- |
| Wall (frame time) | 16.74 | 16.89 |
| Game thread busy | 6.52 | 10.57 |
| busy, 95th percentile window | 8.21 | 13.20 |
| Wait: VI (idle, headroom) | 8.25 | 2.48 |
| Wait: GX worker mid-frame | 1.62 | 3.31 |
| Wait: GX worker end of frame | 0.30 | 0.39 |
| GX worker busy | 3.45 | 6.87 |
| Render worker busy | 2.82 | 4.72 |
| Presented fps | 60.0 | 59.1 |
| Draw calls | ~1,100 | ~2,260 |

8P at 60 fps just fits on this machine (59 fps, 2.5 ms idle). That is a thin margin: a background compile, or a slower CPU, pushes frames past 20 ms.

### Where the 8-player extra goes (game thread, from the sampler)

Inclusive ms per frame, native 4P vs 8P (both 60 fps, before the fix):

| Function | 4P | 8P | +8P |
| --- | --- | --- | --- |
| `GameScene::draw` (all drawing) | 6.0 | 9.6 | +3.6 |
| ‣ `EGG::EffectManager::Draw` (particles) | 2.3 | 4.5 | +2.2 |
| ‣‣ `DrawStrategyImpl::SetupGP` → `GXGetVtxDesc` (worker sync) | 2.1 | 4.3 | +2.2 |
| ‣ `nw4r::g3d::ScnRoot::DrawXlu` (translucent pass, includes particles) | 2.6 | 4.9 | +2.4 |
| `GameScene::calc` (race logic, 2 steps → 1 at 60 fps) | 3.7 | 3.2 | ~0 |
| Largest 8-view hook (`SetDisableDrawScnOptionsFromClipInfo`) | – | 0.06 | |

The sync wait under `GXGetVtxDesc` is most of the "GX worker, mid-frame" wait in the table above. [07](07-profiling.md) put that wait down to framebuffer copies (bloom, depth of field); the sampler shows those copies are a small part of it.

### Ablations (8P, before the fix)

What turning each 8-view feature off would save. These runs came later in a busy batch and some were disturbed (the low-detail run came out *slower* than full detail, which cannot be right), so only the large effect is trustworthy; the clean repeats are in the A/B batch below.

| Switch | Effect |
| --- | --- |
| `MKW_EIGHT_VIEW_CULL=0` (no per-screen culling) | 38 fps, game busy +7 ms, draw calls 2,260 → 3,150. Culling is essential |
| `MKW_EIGHT_VIEW_AUDIO=0` (no second Engine3D pass) | no measurable change |
| `MKW_EIGHT_VIEW_SHADOWS=0`, `MKW_EIGHT_VIEW_KART_DETAIL=0` | no measurable gain (within noise) |

## The fix: a game-thread copy of the vertex state

**What the particle code does.** `nw4r::ef::DrawStrategyImpl::SetupGP` (USA `0x8003CAC0`) calls `GXGetVtxDesc` for POS, NRM and TEX0 and `GXGetVtxAttrFmt` for the same three in format 0, then `GXBegin(GX_TRIANGLESTRIP, GX_VTXFMT0, 8)` and writes 8 vertices to the gather pipe **in whatever layout those queries returned**. So the answers have to be exact: a wrong layout would corrupt the command stream. At 8 screens this runs about 700–1,100 times per frame.

**Why it was slow.** The runtime's `GXGetVtxDesc` / `GXGetVtxAttrFmt` (in [gx_vertex.cpp](../../runtime/src/hle/gx/gx_vertex.cpp)) answered from the GX worker's state, so each call first waited for the worker to run every command queued so far (`GX_SYNC_INLINE`). The worker state can differ from what the game thread last set, because display lists and raw gather-pipe bytes also load the vertex descriptor and format registers.

**The copy.** [gx_vtx_shadow.cpp](../../runtime/src/hle/gx/gx_vtx_shadow.cpp) keeps the vertex descriptor and all 8 vertex formats on the game thread:
- It is filled from the worker's state whenever a query does sync.
- It follows `GXSetVtxDesc`, `GXSetVtxDescv`, `GXClearVtxDesc`, `GXSetVtxAttrFmt` and `GXSetVtxAttrFmtv` as the game thread records them (the worker replays the same calls in the same order).
- It becomes invalid on anything else that can change that state on the worker: `GXCallDisplayList`, gather-pipe bytes other than the vertex data of an open `GXBegin` (the copy knows the vertex size, so it counts those bytes off), `GXDrawSphere`, display-list recording, and any inline (synced) GX work on the game thread.
- A query answers from the copy when it is valid, and syncs as before when not.

About 99% of queries are now answered from the copy; the rest sync, as before.

**Checking it.** `MKW_GX_VTX_SHADOW=check` keeps the old behaviour (every query syncs) and compares the copy with the worker's state at every query, including the full descriptor and all 8 formats, logging any `MISMATCH`. Results: **0 mismatches** in about 15 million checked queries:

| Run (check mode) | Queries | Answerable from the copy | Mismatches |
| --- | --- | --- | --- |
| 8P, Luigi Circuit | 1.6 M | 98.7% | 0 |
| 8P, Grumble Volcano | 6.4 M | 99.3% | 0 |
| 8P, Rainbow Road | 3.6 M | 98.9% | 0 |
| 8P spectator, Luigi Circuit | 3.4 M | 98.8% | 0 |
| Native 4P, Luigi Circuit | 1.4 M | 98.6% | 0 |

`MKW_GX_VTX_SHADOW=0` turns the copy off. Nothing is drawn differently: the answers are the same, only the waiting goes away.

## A/B: the vertex-state copy

Dec 1, 2026, same setup, runs interleaved (off, on, off, on), each value the mean of 2 runs of ~24 race windows. "Off" is `MKW_GX_VTX_SHADOW=0`.

| ms per frame | 8P off | 8P on | Native 4P off | Native 4P on |
| --- | --- | --- | --- | --- |
| Wall | 17.13 | 17.24 | 16.67 | 16.67 |
| Game thread busy | 10.70 | 11.19 | 6.88 | 6.58 |
| Wait: GX worker, mid-frame | 3.05 | 2.67 | 1.54 | 1.38 |
| Wait: GX worker, end of frame | 0.70 | 0.74 | 0.51 | 0.47 |
| Wait: VI (idle) | 2.55 | 2.49 | 7.71 | 8.21 |
| GX worker busy | 7.02 | 7.12 | 3.68 | 3.52 |
| Presented fps | 58.3 | 58.6 | 60.0 | 60.0 |

- The mid-frame GX wait drops by 0.2–0.4 ms. At 4P that shows up as 0.5 ms more idle time; at 8P the frame time doesn't change measurably (run-to-run noise here is about ±0.5 ms).
- **Why so little:** a sync costs whatever the worker still has queued. The first query after a model is drawn waits for that model's display lists to run; the next five queries, and the next emitters' queries until another model is drawn, found an empty queue and were nearly free. The copy removed those cheap ones. Each model display list in between makes the copy invalid (a display list can load the vertex registers), so the expensive first query still syncs.
- The profile after the fix confirms it: `GXGetVtxDesc` is still about 15% of the 8P game thread (2.7 ms per frame, was 4.3), now from far fewer calls.

The copy stays on: it is exact, slightly helps 4P, and it is the base for opportunity 1.

### Opportunity 1 tried (Dec 1, 2026): the copy follows display lists and gather-pipe commands

**What changed** ([gx_vtx_shadow.cpp](../../runtime/src/hle/gx/gx_vtx_shadow.cpp), [gx_dl.cpp](../../runtime/src/hle/gx/gx_dl.cpp), [gx_cp_decode.h](../../runtime/src/hle/gx/gx_cp_decode.h)):
- **Display lists:** `GXCallDisplayList` walks the list on the game thread with the worker's own `WalkDisplayList` and applies its CP vertex-register loads to the copy. The decoders (`DecodeVcdLo/Hi`, `DecodeVatA/B/C`) are now shared by the worker and the copy, so both decode every write identically.
- **Gather-pipe commands:** after a primitive's vertices, the copy reads the following bytes with the worker's command framing: draw commands start a new primitive, CP loads go into the copy, BP/XF/indexed loads are skipped, call-display-list commands (0x40, which the game writes inline, e.g. under USA `0x8004F920`) are walked like `GXCallDisplayList`. Anything else still drops the copy.
- **Neutral syncs:** `GXCopyTex`, `GXGetTexObjAll`, `GXGetTexObjLODAll` and `GXDrawDone` sync with the worker but don't change vertex state, so they keep the copy (`KeepThroughNextInline`).

**How the remaining misses were found:** check mode now counts each miss by the reason the copy was last dropped, and for synced scopes by the hook that opened them. In turn: gather-pipe bytes past a primitive (a 1-byte command after the vertices), then `GXCopyTex` (87%) and `GXGetTexObjLODAll`, then call-display-list commands in the gather pipe, then `GXDrawDone`.

**Correctness:** in check mode every query after the first was answered from the copy, 0 mismatches, about 14 M queries (Luigi Circuit, Grumble Volcano, Rainbow Road at 8P; 8P spectator; native 4P).

**Timing** (same setup, interleaved, quiet window; "on" = `MKW_GX_VTX_SHADOW_DL=1`, mean of the runs):

| ms per frame | 8P off (2 runs) | 8P on (4 runs) | 4P off (2) | 4P on (2) |
| --- | --- | --- | --- | --- |
| Game thread busy | 10.75 | 12.14 | 6.86 | 7.34 |
| Wait: GX worker, mid-frame | 3.00 | 0.24 | 1.53 | 0.16 |
| Wait: GX worker, end of frame | 0.49 | 0.94 | 0.39 | 1.74 |
| Wait: VI (idle) | 2.68 | 3.47 | 7.95 | 7.40 |
| Presented fps | 59.2 | 59.2 | 59.5 | 60.0 |

- The mid-frame wait is gone, but the game thread's busy time rose by about 1.4 ms at 8P: walking every display list on the game thread costs about as much as the waits it removed. The profile puts ~1 ms per frame under the call-display-list writer and ~0.25 ms under `ResShp::CallPrePrimitiveDisplayList`.
- Net at 8P: ~0.8 ms more idle per frame; fps unchanged within noise. At 4P: no gain.
- So the display-list following stays **opt-in** (`MKW_GX_VTX_SHADOW_DL=1`). The gather-pipe parsing and the neutral syncs are on by default; they only run while the copy is valid, which without display-list following is rare.

**Tried next (Dec 1, 2026): a cache per display list.** `FollowDisplayListInVtxShadow` ([gx_dl.cpp](../../runtime/src/hle/gx/gx_dl.cpp)) keeps each list's CP writes, reused while the list's guest-write generation and the vertex sizes of the formats it draws with are unchanged (lists that load vertex registers before drawing, or call nested lists, are walked every time; `MKW_GX_VTX_SHADOW_DLCACHE=0` turns it off). Check mode: 0 mismatches (Luigi Circuit, Grumble Volcano). Timing, 8P at 60 fps, 2 runs each:

| ms per frame | Copy off | Following, no cache | Following + cache |
| --- | --- | --- | --- |
| Game thread busy | 10.54 | 12.28 | 12.11 |
| Wait: GX mid-frame | 2.86 | 0.22 | 0.38 |
| Wait: VI (idle) | 2.89 | 3.21 | 3.39 |
| fps | 59.3 | 59.4 | 59.5 |

The cache cuts the walking (the call-display-list writer's own time drops from ~1 ms to ~0.35 ms per frame) but the busy time stays ~1.6 ms above "off". **The profile shows why: unchanged game code runs slower** once the game thread no longer waits for the worker. Per frame, `func_800637D0` 0.18 → 0.30 ms, `ControlGroup::Draw` 0.21 → 0.28, `G3DState::LoadResMatChan` 0.18 → 0.27 (copy-only profile vs following + cache). That pattern, every function 15–60% slower, points at the two threads now running at the same time on shared CPU resources: hyper-thread siblings of one core, or the shared L3 cache. Before, the game thread slept while the worker ran.

**Next experiment, if wanted:** pin the game thread and the GX worker to different physical cores (and away from aurora's render worker) and repeat this comparison. If sharing a core is the cause, the overlap the copy creates should then turn into real idle time. Until then, display-list following stays opt-in: it is exact but doesn't speed up the frame.

### Thread pinning (Dec 1, 2026, quiet window 13:12–13:45)

`MKW_PIN_THREADS` in [perf_sampler.cpp](../../runtime/src/perf_sampler.cpp) (experiment only, removed Dec 3, 2026 after this result): `split` puts the game thread and the GX worker on two different physical cores, `siblings` on the two hyper-threads of one core. 8P at 60 fps, 2 runs each, "on" = display-list following + cache:

| ms per frame | off, unpinned | on, unpinned | off, split | on, split | off, siblings | on, siblings |
| --- | --- | --- | --- | --- | --- | --- |
| Game thread busy | 10.11 | 10.64 | 9.45 | 10.35 | 12.29 | 13.97 |
| Wait: GX mid-frame | 2.80 | 0.42 | 2.81 | 0.31 | 2.55 | 0.25 |
| Wait: GX end of frame | 0.34 | 1.22 | 0.53 | 1.79 | 0.12 | 0.14 |
| Wait: VI (idle) | 3.47 | 4.28 | 3.82 | 4.15 | 1.72 | 2.14 |

- **Core sharing is real:** forcing both threads onto one core's hyper-threads costs the game thread 2.2–3.3 ms per frame.
- **But Windows already avoids it** most of the time: pinning to separate cores gains only ~0.35 ms idle with the copy off, and nothing with it on (the worker, alone on its core, finishes later: end-of-frame wait 1.8 ms). Pinning isn't worth shipping.
- **In this quiet window the display-list following gives a steady +0.8 ms idle per frame** (3.47 → 4.28 ms, both runs), with the busy time only +0.5 ms. The earlier batches' +1.6 ms busy was probably partly disturbance from other processes. It is exact in check mode; it could be turned on by default for ~0.8 ms at 8P.

### Where the game thread's time goes at 8P (by subsystem)

From the sampled profile (8P, 60 fps, display-list following on; inclusive ms per frame, top-level subsystems only, so they don't overlap):

| Subsystem | ms/frame | Main parts |
| --- | --- | --- |
| Opaque models | ~4.0 | `ScnRoot::DrawOpa` → `DrawResMdlDirectly` 3.5 (of which `g3d::detail::LoadMaterial` 1.4) |
| Translucent models + particles | ~1.5 | `ScnRoot::DrawXlu`, of which particles (`EffectManager::Draw`) 0.9 |
| Light maps and their EFB copies | ~0.8 | `EGG::LightMap::SendToGPU` 0.65, `LightTexture::CopyFromEFB` 0.57 (overlap) |
| HUD / UI drawing | ~1.2 | `Section::Draw` (8 HUD cells): `RendererRaceUIOrtho::Draw` 0.8, `MainLayout::Draw` 0.43 |
| Race logic | ~1.4 | `RaceScene::OnCalc`: `Kart::Manager::Update` 0.8 |
| Scene calc (world/view matrices, culling) | ~0.9 | `ScnMgr::CalcAll`: `CalcWorld` 0.43, `CalcView` 0.37 |
| Effects calc | ~0.5 | `Effects::Mgr::Update`, `EffectManager::CalcEffect` |
| Audio | ~1.3 | AX mix callbacks 1.0, `Audio::Manager::Calc` 0.24 |
| UI logic | ~0.3 | `MainLayout::Update` |
| End-of-frame sync | ~0.35 | `GXDrawDone` |

**Top targets:**
1. **Opaque model drawing (~4 ms), especially material setup (`LoadMaterial`, 1.4 ms).** This is the part that grows with the screen count (each model is drawn once per screen that sees it). The leads: the runtime's per-call cost of the GX hooks that materials use (each records a command for the worker), and cheaper culling or level of detail for distant karts on screens 5–8.
2. **HUD drawing (~1.2 ms for 8 cells).** Per-cell layout drawing repeats work that is the same in every cell (the shared minimap and dividers): a candidate for drawing shared parts once.
3. **Audio (~1.3 ms).** Mostly the AX mixing callbacks, not the 8-view second Engine3D pass (that ablation showed no cost). Lower priority.

### What grows with the screen count (4P vs 8P profile pair, Dec 1, 2026)

Same setup, both at a locked 60 fps, display-list following on, 400-row sampled lists (`bucket.py` in the session scratchpad: inclusive ms per frame of each subsystem's root function). Game thread busy: 6.4 ms at 4P, 10.8 ms at 8P.

| ms per frame | 4P | 8P | 8P / 4P |
| --- | --- | --- | --- |
| **All drawing** (`GameScene::draw`) | 3.00 | 6.66 | 2.2 |
| Opaque models (`ScnRoot::DrawOpa`) | 1.41 | 2.99 | 2.1 |
| ‣ of which material setup (`g3d::detail::LoadMaterial`) | 0.54 | 1.17 | 2.2 |
| Translucent models + particles (`ScnRoot::DrawXlu`) | 0.47 | 1.13 | 2.4 |
| ‣ of which particles | 0.28 | 0.74 | 2.6 |
| Light maps (`DrawBeforeCalcView`, includes their EFB copies) | 0.38 | 0.72 | 1.9 |
| HUD / UI drawing (`Section::Draw`) | 0.37 | 0.89 | 2.4 |
| Shadows | 0.08 | 0.15 | 1.9 |
| **All calc** (`GameScene::calc`) | 2.15 | 2.82 | 1.3 |
| Race logic (`RaceScene::OnCalc`) | 1.23 | 1.45 | 1.2 |
| Scene calc (world/view matrices) | 0.59 | 0.91 | 1.5 |
| Audio (AX callback) | 1.38 | 1.38 | 1.0 |

- **Drawing doubles with the screen count** (+3.7 ms), calc barely moves (+0.7 ms), audio not at all. Of the drawing growth: opaque models +1.6, translucent + particles +0.7, HUD +0.5, light maps +0.3.
- **HUD control drawing grows far faster than the screen count:** `ControlGroup::Draw`'s own time is 0.02 ms at 4P and 0.23 ms at 8P (×11). Worth a look: it suggests every HUD cell walks controls it doesn't draw.
- **Light-map EFB copies sync with the worker:** `GXCopyTex` under `EGG::LightTexture::CopyFromEFB` is 0.54 ms per frame at 8P, mostly waiting.
- **About 23% of the 8P game thread (~2.5 ms) is runtime code** without registry names (GX hook internals, command recording, memory helpers). The executable has no symbol table; a link map (one build with `-Wl,-Map`) would name them. These are runtime code we can change, unlike the translated game code.

### Naming the runtime code (link map, Dec 1, 2026)

The runtime has no symbol table, so the sampler showed ~2.5 ms of game-thread time per frame at 8P as `exe+0x…`. Re-linking the existing objects with `-Wl,-Map` into a separate folder (no change to the shared build) and matching the sampler's addresses against the map (`mapsym.py` in the session scratchpad) names them. Game thread, 8P, display-list following on, ms per frame:

| Runtime function | ms/frame | What it is |
| --- | --- | --- |
| `FollowDisplayListInVtxShadow` | 0.42 | the vertex-state copy following display lists (cache included) |
| `InvokeIndirectCpu` | 0.34 | dispatch of guest indirect calls (virtual calls, function pointers) |
| `GxVtxShadow::FeedFifo` | 0.31 | the copy parsing gather-pipe commands |
| `FifoWrite`, `GxWorker::FifoWrite` | 0.24 | gather-pipe writes recorded for the worker |
| `GxWorker::WaitForTail`, `Reserve` | 0.20 | worker queue: space and syncs |
| `GxCpDecode::DecodeVtxCpRegWrite` | 0.09 | the copy decoding vertex register loads |

So ~0.85 ms of the copy's own cost is visible here. That's why its net gain is only ~0.8 ms, and why it can still be trimmed: the per-byte gather-pipe parse and the display-list lookups are the candidates. On the GX worker thread, 1.7 ms per frame is its own loop (`GxWorker::WorkerMain`) and ~0.5 ms is publishing vertex state to aurora (`ApplyAuroraVtxAttrFmt`/`VtxDesc`).

### HUD: `ControlGroup::Draw` sorts on every call (switch ready, off by default)

**Cause:** `ControlGroup::Draw` (USA `0x805B9FB4`, PAL `0x805C2948`) selection-sorts its control array by depth (float at control `+0x7C`, strict less-than, swap) on every call, then calls each control's `Draw(pass)` (vtable `+0x14`). That's O(n²) in translated code. 8-view's `DrawSharedHud` draws the race HUD page 9 times per pass (once per cell with the other cells' controls hidden, then once for the shared minimap), each time with all 8 players' controls in the group. Its own time: 0.02 ms per frame at 4P, 0.23 ms at 8P.

**Change:** [hud_control_group.cpp](../../runtime/src/hle/hud_control_group.cpp), `MKW_HUD_GROUP_NATIVE=1`: the same selection sort and the same draw loop done natively (same comparisons, same swaps written back to the array, same `Draw` calls in the same order with a 32-byte stack frame like the game's). `MKW_HUD_GROUP_NATIVE=check` runs the game's function and compares the order it leaves with the native sort's prediction. **Check: 0 mismatches** over 40,000+ calls at 8P and at native 4P. The function is in the indirect-dispatch table, so this needed a full `LocalBuild.ps1` (done Dec 1, 13:59, output to a test folder).

### Light-map copies as worker commands (switch ready, off by default)

**Cause:** `GXCopyTex` syncs with the GX worker and copies on the game thread. At 8P that's 0.54 ms per frame under `EGG::LightTexture::CopyFromEFB`, mostly waiting.

**Change:** [gx_copy.cpp](../../runtime/src/hle/gx/gx_copy.cpp), `MKW_GX_COPYTEX_DEFER=1`: the flush, copy source and copy are recorded for the worker in queue order. The destination is still registered on the game thread at the same point. The one ordering that could differ, game code writing a copy's destination while the copy is still queued, is made exact: `InvalidateEfbCopyDestinationsForRange` syncs with the worker first when a write overlaps a pending copy. `MKW_GX_COPYTEX_DEFER=check` logs each time that sync is needed. **Check: never needed** in an 8P race (0 events); draw counts unchanged.

### Timing of the two switches (Dec 1, 2026, 14:30–14:47, quiet)

8P at 60 fps, display-list following off (default), 2 runs each, interleaved, ms per frame:

| | Default | `MKW_HUD_GROUP_NATIVE=1` | `MKW_GX_COPYTEX_DEFER=1` | Both |
| --- | --- | --- | --- | --- |
| Game thread busy | 9.93 | 9.83 | 9.99 | 9.92 |
| Wait: GX mid-frame | 2.53 | 2.47 | 2.31 | 2.38 |
| Wait: VI (idle) | 3.54 | 3.76 | 3.73 | 3.58 |
| fps | 59.9 | 60.0 | 59.5 | 59.9 |

- Each switch alone gains about **0.2 ms** of idle per frame, the HUD one from less game-thread work, the copy one from less mid-frame waiting. Both together measured +0.05 ms. Run-to-run spread here is about ±0.25 ms, so none of these is clearly above noise.
- The copy switch saved less than its 0.54 ms profile cost because the waiting doesn't disappear: the worker still has to do that work, and the next sync (or the end of the frame) waits for it instead.
- **Verdict:** both are exact and safe to turn on, but they're small. Not worth switching on for speed alone. The HUD one is the cleaner of the two (less work, not moved work).

### Proposal: first optimisation for opaque model drawing (not implemented)

**Where material setup's 1.17 ms goes at 8P:** spread over many pieces: `LoadResTexSrt` 0.25 (texture matrices), `LoadResMatChan` 0.22 (lighting channels; its `LightSetting::ApplyViewMtx` part 0.18 depends on the camera), `LoadResTev` 0.16, `LoadResTexObj` 0.11, `LoadResMatTexCoordGen` 0.09, the material display-list calls, and `LoadMaterial`'s own code. No single piece is worth more than 0.25 ms, so the lever is not making one of them faster but **not repeating them per screen**.

**What to change:** each frame, every visible model's materials are loaded once per screen that sees it, up to 8 times, and most of that output doesn't depend on the screen. Hook `nw4r::g3d::detail::LoadMaterial` and, for the camera-independent parts (texture objects, TEV, texture-coordinate generation, and texture SRTs without environment or projection mapping), record the GX calls the first screen's load issues, keyed by material, model instance and frame. Then replay that recording for screens 2–8 instead of running the guest code. Camera-dependent parts (env-mapped texture matrices, `ApplyViewMtx` light directions) keep running per screen.

**Expected saving:** the camera-independent share is about 0.6–0.7 ms of the 1.17 ms at 8P. With 7 of 8 loads replayed, roughly **0.5 ms per frame at 8P** (~0.2 ms at 4P). Modest: this is the first step, not a big lever.

**Risks:** `LoadMaterial` also updates g3d's own "current state" globals (`G3DState`), which later calls compare against to skip redundant GX calls. A replay must leave those globals exactly as the guest code would. That's the main thing to get right.

**How to check it's exact:** a check mode, like the vertex-state copy's: run the real guest load and the replay side by side for screens 2–8, compare the GX call stream (function and arguments) and the `G3DState` globals afterwards, and log any difference. Run it on the 3 courses × 8P/4P, as for the copy, then time it.

**Cheaper things to look at first, from the same data:**
1. The HUD `ControlGroup::Draw` ×11 growth: likely a simple per-cell loop issue, ~0.2 ms.
2. Making light-map `GXCopyTex` a recorded worker command instead of a sync: ~0.3–0.5 ms, exact by construction if nothing on the game thread reads the copy back. The runtime comment says these copies stay GPU-only.
3. Naming the ~2.5 ms of runtime code with a link map, to find runtime overheads that grow with the draw count.

**Original idea, for reference:** cache each display list's effect (its CP vertex writes) keyed by address, size, guest-write generation and the vertex sizes it was walked with. Most lists are the same every frame and on every screen, so a hit would cost a lookup instead of a walk. Expected: most of the 1.4 ms back, i.e. ~1.5–2 ms more idle per frame at 8P.

## Auto frame rate and the 30 fps drops

Auto mode ([split_screen_experiment.cpp](../../runtime/src/hle/split_screen_experiment.cpp)) measures the time between race steps; when more than 15% of steps take over 20 ms in two 2-second windows in a row, it switches to 30 fps and **stays there for the session** (later races start at 30 too).

- On an idle machine, 8P in auto mode stayed at 60 fps for the whole race (before the fix: 58.8 fps average, 1.8 ms idle per frame).
- The 30 fps switch is therefore most likely triggered by load spikes rather than steady cost: other processes on the CPU (builds, headless tests by the Claude sessions working in this folder, a second game instance), or heavy moments (many particles: item hits, explosions; with each emitter costing a sync before the fix, particle-heavy moments were also the frames most likely to miss).
- Inside the game, particle-heavy frames are the likeliest spikes, because every model drawn between emitters costs a full worker sync. Opportunity 1 targets exactly that.
- On this machine 8P has only ~2.5 ms of idle per frame at 60 fps, so a CPU a little slower than a Ryzen 9 5900X, or a busy background, is enough to tip auto mode to 30.

## Opportunities, ranked

| # | Opportunity | Expected gain (8P, 60 fps) | Risk | Status |
| --- | --- | --- | --- | --- |
| – | Vertex-state copy for the cheap repeat queries | 0.2–0.4 ms GX wait | Low: exact, checked over 15 M queries | **Done**, on by default |
| 1 | Let the copy follow display lists: walk each `GXCallDisplayList` on the game thread (or reuse the display-list scan cache) and apply its vertex-descriptor/format register loads to the copy, so it stays valid across model draws. That removes the remaining expensive particle syncs | up to ~2.7 ms of game-thread waiting; the worker's work then overlaps the game thread instead of blocking it | Medium: a second display-list parser that must match the worker's; check mode catches any disagreement | Proposed, next |
| 2 | Auto frame rate: don't make one bad stretch permanent (e.g. retry 60 fps after a while, or require a longer bad stretch); and don't build or run tests while playtesting | Removes most spurious 30 fps sessions | Low code risk, but it changes when the frame rate switches (gameplay-visible): **needs your OK** | Proposed |
| 3 | Other mid-frame syncs: `GXCopyTex` (bloom, depth of field per screen) and texture-object readbacks | under ~0.5 ms (the rest of the mid-frame wait) | Medium: needs copies resolved on the worker without the guest waiting | Proposed |
| 4 | Translucent/opaque pass cost for screens 5–8 (4 more cameras): cheaper culling pass for screens 4–7 (today `ClipInfoMgr::Update` runs twice) | ~0.5 ms | Medium | Proposed |
| 5 | Lower per-screen effects on screens 5–8 (no bloom/DOF copies, fewer particles) | 1–2 ms | Low code risk, but **visual change: needs your OK** | Proposed |

Not worth it: the clean repeats (with the copy on) show the second Engine3D audio pass, the full-detail spectated karts and the shadow recalculation for screens 5–8 cost nothing measurable (all 59.3–59.5 fps, game busy 10.2–10.5 ms vs 10.7–11.2 ms, within noise). Per-screen culling is essential (without it: 38 fps).

| 8P, copy on, 60 fps | fps | Game busy | Idle |
| --- | --- | --- | --- |
| Everything on | 58.6 | 11.2 | 2.5 |
| `MKW_EIGHT_VIEW_AUDIO=0` | 59.3 | 10.4 | 2.9 |
| `MKW_EIGHT_VIEW_KART_DETAIL=0` | 59.5 | 10.2 | 3.0 |
| `MKW_EIGHT_VIEW_SHADOWS=0` | 59.5 | 10.5 | 2.9 |
| Auto frame rate (`MKW_FRAMERATE` unset) | 59.2, stayed at 60 | 10.7 | 2.7 |

## Reproducing

```powershell
$env:MKW_EIGHT_VIEW = "1"; $env:MKW_EIGHT_VIEW_PADS = "1"; $env:MKW_EIGHT_VIEW_PADS_CPU = "1"; $env:MKW_FRAMERATE = "60"; $env:MKW_PERF_STATS = "2"; $env:MKW_PERF_SAMPLE = "1"; $env:MKW_BOOT_SECTION = "27"; & "$env:LOCALAPPDATA\Programs\WiiCompiled\Experiment\WiiCompiled.exe" --race-players=4 --race-cpu --headless
```

Add `$env:MKW_GX_VTX_SHADOW = "0"` for the old syncing path, or `"check"` to verify the copy. Logs: `%LOCALAPPDATA%\WiiCompiled\Logs\<run>\console.log`.
