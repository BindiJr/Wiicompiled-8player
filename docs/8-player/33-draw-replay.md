# 33. Draw replay: draw a model once, send it again for the other screens

Part of the [8-player research notes](README.md). This is option A from [32](32-draw-replay-study.md), chosen Dec 3, 2026. Off by default (`MKW_DRAW_REPLAY`). Code: `runtime/src/hle/draw_replay.cpp`, the tape in `runtime/include/gx_record.h`.

## The idea

At 8 screens a model is drawn ~3.2 times per frame, and the repeats cost ~2.0 ms of the 2.8 ms of model drawing ([32](32-draw-replay-study.md)). The first draw of a model in a frame runs as today and everything it sends to the GX layer is recorded. A later draw of the same model for another screen skips the game's translated draw code and sends the recording again, with that screen's camera data in place of the first screen's.

## Design

**Where.** One wrapper on `nw4r::g3d::DrawResMdlDirectly` (PAL `0x80069000`; one call draws one model's opaque or translucent shapes). Everything happens on the game thread: a replay sends the recording through the same GX entry points the game uses, so the GX worker gets it the usual way and in the same order.

**Key.** A draw is a repeat when an earlier draw in the same frame had the same model (`r3`), opaque and translucent byte code (`r7`, `r8`), replacement (`r9`) and draw mode (`r10`). `r4`–`r6` are the screen's view matrix arrays (position, normal, texture) and are not part of the key. Recordings are dropped at the end of every frame.

**What is recorded (the tape).** While the first draw runs, each GX entry appends one op, in order:

| Op | What it holds | Sent again by |
| --- | --- | --- |
| Gather-pipe write | value and size (1, 2 or 4 bytes) | the same write (`GX_HLE_FIFO_Write8/16/32`), so the vertex-state copy on the game thread follows it too |
| Gather-pipe burst | the bytes | `GX_HLE_FIFO_WriteBurst` |
| GX call | the call exactly as the worker will run it: its run function and its captured arguments (`GxWorker::Submit`'s closure) | recording the same closure again (`GxWorker::SubmitRecorded`) |
| Native entry | which entry point and its arguments, plus the GX call it recorded | calling the entry point again (below) |
| Game load | which of the game's own loaders ran (fog, or one of three texture-matrix loaders), its arguments, and `G3DState` as it was at that moment | calling that loader again (below) |

**Camera data: how each item is swapped.**

| Item | In the first draw | In a replay |
| --- | --- | --- |
| Matrix arrays (`GXSetArray` of the position, normal and texture matrix arrays) | base = the first screen's `r4`/`r5`/`r6` | `GXSetArray` is called with this screen's `r4`/`r5`/`r6`. Display lists that load matrices by index read the array when the worker runs them, so they pick up this screen's matrices by themselves |
| Indexed matrix loads made as GX calls (`GXLoadPosMtxIndx`, `GXLoadNrmMtxIndx3x3`) | resolved on the game thread from the current array | called again, so they resolve from this screen's array |
| Immediate matrix loads (`GXLoadPosMtxImm`, `GXLoadNrmMtxImm`, `GXLoadTexMtxImm`) from an address inside a view matrix array | values from the first screen's array | called again with the same offset in this screen's array |
| Texture matrices (`GXLoadTexMtxImm` of a matrix the game computes on its stack) | computed by one of three loaders: `G3DState::LoadResTexSrt` (PAL `0x80063410`) and the two that `LoadMaterial`'s replacement variant uses (PAL `0x800636C0`, `0x80063870`). Environment and light-map mapping use the camera, plain texture scrolling doesn't | The loaders are wrapped like `LoadFog`: what one sends is marked as one "game load" entry. A replay calls the loader again, so it computes this screen's matrix. A load whose output was the same on other screens in 8 checks and never differed is sent as recorded instead (see "Proving it") |
| … from any other address | values at that address | called again with the same address, read now |
| Lights (`GXLoadLightObjImm`) | the first screen's view-space lights | called again with the same address (G3DState's light objects, which the game fills per screen before drawing) |
| Textures (`GXLoadTexObj`) | the texture object's 32 bytes, read at the call | called again with the same address (it also marks the guest's GX data, which the call does itself). Not camera data, but the entry point has game-thread work of its own |
| Fog (`GXSetFog`, range adjustment) | the first screen's ranges | `G3DState::LoadFog` (PAL `0x80063EE0`) is wrapped: while a tape is open, what it sends is marked as one "fog load" entry. A replay clears the fog cache flag and calls the game's `LoadFog(index)` again, which sends this screen's fog |
| Channel light masks (XF `0x100E`–`0x1011`, written by the game through the gather pipe) | from the light set | as recorded. They follow which lights the set uses, not the camera, once every draw starts from the same cache state (next point) |

**State for the loaders a replay calls.** A loader reads `G3DState` as the draw code left it just before: the GenMode values, the texture and TEV caches, the "call the next display list through GX" byte, and the view-array pointers. A replay skips that draw code, so each game-load entry keeps a copy of `G3DState`'s first block (0x230 bytes) and its 32 bytes of small data, and the replay puts them back before the call, with this screen's view arrays. Without this the loader still sent the right state, but as a `GXCallDisplayList` where the real draw used a call-list command in the gather pipe, which is the kind of difference check mode exists to find.

**How a recording is sent.** At a model's first repeat in a frame the tape is turned into its replay form: runs of gather-pipe writes become one burst each (the worker's parser takes bursts and single writes as the same byte stream), and the ops inside a game load that will be called again are dropped.

**State caching.** g3d skips state the model drawn just before already set (`G3DState`'s caches: textures, TEV, GenMode, shape, current matrix, texture matrices, misc, fog, lights). A recording must hold the model's whole state, or a replay after a different model would miss some. So `G3DState::Invalidate(all)` (PAL `0x80064450`, the game's own function, meant for exactly this: "GX state changed behind your back") runs:
- before every recorded draw, so the tape is complete;
- after every replay, because the game's caches don't know what the replay sent.

That makes recorded first draws send some state they would have skipped. It's redundant state, not different state, so the picture is the same; it costs a little, which the benchmark includes.

**What is never replayed (falls back to the normal draw):**
- Draws sorted by depth (draw mode bit 0 with opaque shapes, bit 1 with translucent ones): the order of the shapes follows the camera.
- A recording holding a GX call that can't be copied (a closure that isn't trivially copyable), or more than one call inside one native entry.
- A model whose checks fail twice (next section): a call list whose address differs per screen, or anything else that differs.
- A model's first draw of the frame, of course, and models drawn only once per frame (those aren't recorded at all).

**Memory.** A tape lives until the end of the frame it was recorded in. It holds values (gather-pipe bytes, call arguments) and guest addresses (display lists, vertex arrays, matrix arrays, light objects). The addresses are read when the entry point is called again or when the worker runs the display list, exactly as for a normal draw at that point in the frame, so nothing has to be kept alive beyond what the game already keeps alive for its own draw of the same model on that screen.

**What the skipped draw code would have written.** A replay skips the translated draw, so anything that code writes to guest memory must not matter afterwards. It writes its stack, `G3DState`'s caches (made invalid after a replay, as above) and the view-array pointers (set at the start of the draw, cleared at its end). Survey mode measures this: it compares all of guest memory before and after sampled draws.

## Proving it

- **Check mode** (`MKW_DRAW_REPLAY=check`): everything is drawn as usual. For every repeat, the replay first runs *dry*: the same replay code, with the GX layer in capture mode, so the entry points are really called (reading this screen's data) but put their output on a second tape instead of sending it. Then the real draw runs from a clean cache and is recorded on a third tape. The two tapes must be equal: same ops in the same order, same gather-pipe bytes, same display lists, same arrays, same GX calls with the same arguments (the matrix, light and fog values included). Mismatches are counted by cause (the first op that differs).
- **Survey mode** (`MKW_DRAW_REPLAY=survey`): check mode, plus a count of every kind of op on the tapes and, for sampled draws, which guest memory outside the stack the draw changed.
- **Replay mode** (`MKW_DRAW_REPLAY=1`) keeps checking: a model's repeats are replayed only after 16 checks passed, and after that every 64th repeat is checked instead of replayed. Each check also compares, load by load, what every texture-matrix load sent for this screen with the recording; that is how a load earns "sent as recorded" (8 times the same, never different). A failed check marks all of the model's loads as camera-dependent and starts its 16 checks again; a second failure means the model is drawn normally from then on. Everything learned is dropped on a frame without model draws (loading, scene changes), since it is keyed by addresses.
- **GX calls sent as raw recordings.** Only `GXSetZCompLoc` (no game-thread work besides recording the call) and, inside loads sent as recorded, `GXLoadTexMtxImm` (the same). Every other entry point the draws use is called again. Survey mode lists them all: gather-pipe writes and bursts, `GXSetArray`, `GXCallDisplayList`, the matrix, light, fog and texture loads, `GXSetZCompLoc`.
- **Pictures and race logic:** [31](31-visual-check.md) (frames identical to the same build without the switch) and deterministic race traces ([29](29-race-replays.md)).

## Results (Dec 3, 2026, PGO + thin LTO build, 8 screens, 60 fps, deterministic boot race)

### What the survey found

One recording (one model, one first draw) holds on average ~75 gather-pipe writes and ~12 bursts, 2 display-list calls, 3 `GXSetArray`, 6–7 indexed matrix loads, 3 texture loads, 5 texture matrices, one fog load, under one light load, and one or two `GXSetZCompLoc`. That is the whole list: no other GX entry point is used by model draws.

Three things had to be added to the first design, each found by check mode:
- **Texture matrices depend on the camera for most models.** With matrices from the stack sent as recorded, 100–150 of ~215 repeats per frame mismatched, always in `GXLoadTexMtxImm`. The game's light-map and environment textures are mapped with the camera's rotation. Hence the three wrapped texture-matrix loaders.
- **The loaders read state the skipped draw code sets** (first seen as "`GXCallDisplayList` vs gather-pipe write": the same display list sent two ways). Hence the saved `G3DState` per game load.
- **`GXLoadTexObj`'s recorded call ends in three padding bytes** that hold whatever was in memory, so the comparison leaves them out; and the model key has to be the model's data pointer (`r3` points at a handle on the stack).

**Guest memory a draw changes** (all of MEM1 and MEM2 compared before and after ~1,000 sampled draws, with the caches invalidated on both sides): only `G3DState`'s own blocks (texture, TEV and shape cache contents at `+0x10`, `+0x30`, `+0x70`–`+0xDF`, `+0x210`; the fog cache's index; the misc cache's value in small data) and the caller's saved link register on the stack. All of it is cache contents behind validity flags that `Invalidate` clears, so a skipped draw leaves nothing a later draw depends on.

### Check mode

| Run (`MKW_DRAW_REPLAY=check`) | Repeats checked per frame | Mismatches | Not checked (depth-sorted, drawn normally) |
| --- | --- | --- | --- |
| Luigi Circuit, 8 screens, ~60 s | 180–260 | **0** | 16–25 draws per frame |
| Course `0x0D`, 8 screens, ~70 s | 100–165 | **0** | 17–24 draws per frame |

Nothing else fell back: no recording held a call that can't be sent again. About 60% of texture-matrix loads earn "sent as recorded"; the other 40% depend on the camera and are called again.

### Replay mode

- **Pictures:** `Launcher/Visual-Check.ps1`, same build with and without `MKW_DRAW_REPLAY=1`, 7 frames from 5 s to 85 s: **all identical (max channel difference 0)** on Luigi Circuit and on course `0x0D`.
- **Race logic:** `MKW_RACE_DETERMINISTIC=1 MKW_RACE_TRACE=1`, off vs on: **traces identical** over 90 race seconds, all 12 racers' place and progress.
- **What is replayed** (Luigi Circuit, per frame, once learned): ~320 model draws, of which ~190 replayed, ~77 recorded first draws, ~28 first draws of models that don't repeat (not recorded), ~20 depth-sorted, ~3 checked instead of replayed. No model was banned.

### Speed

`Launcher/Bench-Race.ps1`, 8 screens at 60 fps, 3 interleaved undisturbed runs each, ms per frame:

| | Default | `MKW_DRAW_REPLAY=1` | Change |
| --- | --- | --- | --- |
| Game thread busy | 10.06 | 9.92 | −0.14 |
| End-of-frame wait for the GX worker | 0.71 | 1.07 | +0.36 |
| Idle (VI wait) | 5.77 | 5.56 | **−0.21** |
| GX worker busy | 6.16 | 6.48 | +0.32 |
| Render worker busy | 6.81 | 6.77 | −0.04 |
| fps | 60 | 60 | |

Runs were tight (busy 9.99–10.15 vs 9.90–9.94; idle 5.73–5.81 vs 5.53–5.62), so the differences are real, and **the net is a small loss: about 0.2 ms less idle per frame**, against the 1–1.5 ms gain [32](32-draw-replay-study.md) expected.

**Why.** The wrapper's own timers and `MKW_DRAW_REPLAY_PROFILE=1` show where it goes (per frame, Luigi Circuit):

| | Draws | ms | µs per draw |
| --- | --- | --- | --- |
| Normal repeat (study, time mode, same day) | ~230 | 2.4–2.8 | ~10.5 |
| Replayed repeat | ~190 | ~1.07 | ~5.6 |
| ‣ camera-dependent texture-matrix loads, called again (~7 per replay) | | ~0.5 | |
| ‣ gather-pipe bursts (~11 per replay) | | ~0.4 | |
| ‣ everything else (arrays, display lists, matrices, textures, lights, fog, state restore) | | ~0.15 | |
| Recorded first draw, compared with a normal first draw | ~77 | +0.3 | +4 |
| Checks (~3 per frame) | | ~0.1 | |

- **A draw is mostly its GX output, not the game's logic.** The study measured how much of the repeats' *time* was repeated work and took the replay's own cost as small. But a replay must still send the same gather-pipe bytes, load the same textures and matrices, and call the camera-dependent texture-matrix loaders. That is about half of what the draw costs. ([25](25-performance-roadmap.md) found the same for the material loaders: the cost is the GX layer, not the translated code.)
- **So the game thread saves ~0.9 ms on repeats and gives ~0.4 ms back** on recording and checks. Bench-Race sees less still (−0.14 ms busy), since every draw now goes through the wrapper and its bookkeeping.
- **The GX worker gets more to do (+0.32 ms).** A recording holds a model's whole state, because it must be right after any other model. A normal draw skips what the model before it set. So recorded first draws and every replay send state the default build never sends, and the worker executes all of it. The end-of-frame wait grows by about that much.

### Verdict

Option A works and is exact: zero mismatches in check mode on two courses, pictures and race traces identical. **It does not make 8-screen drawing faster on this build, so it stays off.** What would have to change for it to pay:
- The worker's extra state would have to go: replays would need tapes recorded *with* g3d's caching, and then they are only valid after the same predecessor, which is rare across screens.
- The two large replay costs are the texture-matrix loaders (a native version of the camera-dependent ones, checked against the game's) and the game-thread parsing of gather-pipe bytes for the vertex-state copy (restore the copy's end state instead). Together perhaps another 0.5 ms of game-thread time, still against +0.3 ms on the worker.

The lasting result is the measurement: **model drawing at 8 screens is bound by the volume of GX commands, not by the game's draw logic.** Skipping the logic (this option) recovers little; only sending less (fewer draws: LODs, culling) or sending it more cheaply (option B: set the renderer's state directly instead of emitting and re-parsing GX commands) can recover the 2 ms.

## Sizing option B before building it (Dec 3, 2026, late)

The question after the result above: if drawing is bound by the volume of GX commands, how much would option B ([25](25-performance-roadmap.md) phase 5: a native material path that sets the renderer's state directly) remove, and is anything cheaper in the way first? Measured on the same build, 8 screens at 60 fps, Luigi Circuit.

**Method.** A relink of the build's objects with a link map (as in [17](17-performance.md)), sampled with `MKW_PERF_SAMPLE=1` on the game thread and the GX worker, runtime functions named from the map. The worker's two largest entries were single optimised functions the sampler can't see into, so they were split with temporary time-stamp timers in `gx_worker.cpp` and `gx_dl.cpp` (not kept).

**GX worker (about 6–7.5 ms busy per frame; the timers add a little):**

| What the worker does | ms per frame |
| --- | --- |
| Display-list calls (4,300–6,300 per frame, most of them call-list commands inside the gather pipe) | **4.7** |
| ‣ looking the list up and scanning it (host pointer, layout hash, write generation, scan-cache probe, replaying its vertex register writes) | **2.4** |
| ‣ publishing vertex descriptor, formats and arrays to aurora for the list | 1.0 |
| ‣ aurora's own `GXCallDisplayList` (the draw itself) | **0.6** |
| ‣ the rest (lists without draws, state sync after the call) | 0.7 |
| Gather-pipe parsing other than display lists (BP/XF/CP state: materials, matrices) | ~1.5–2 |
| Other recorded GX calls (texture loads 0.3, matrix loads, setters) | ~1 |

**Game thread, GX layer only (all sources: models, particles, HUD):**

| Runtime function | ms per frame |
| --- | --- |
| `GxVtxShadow::OnFifoWrite` (the vertex-state copy parsing every gather-pipe write, byte by byte) | **1.1** |
| `GX_HLE_FIFO_Write32/8`, `OnFifoBurst` | 0.35 |
| GX entry points' own code (display lists, matrix and texture loads, arrays) | ~0.5 |
| Call trampolines, worker queue | ~0.25 |

Model drawing as a whole is 3.6 ms on the game thread in this profile (`DrawResMdlDirectly`, inclusive; the sampler inflates it), 1.7 ms of it `LoadMaterial`.

**What that says about option B:**
- B replaces material loading: the game-thread material emission and its share of the copy's parsing, and the worker's parsing of that state. Ceiling: about **1.2–1.5 ms on the game thread** (most of `LoadMaterial`; the camera-dependent matrices and lights still have to be computed) and about **1 ms on the worker**. For weeks of work.
- B does not touch the largest item on either thread. On the worker that is display lists, and there **the bookkeeping around the draw (3.4 ms) is five times the draw itself (0.6 ms)**. On the game thread it is the vertex-state copy's parse (1.1 ms), which exists only so particle code can ask for the vertex layout without waiting for the worker.

**Cheaper exact targets this turned up (days each, runtime code only, existing check modes apply):**
1. **Display-list lookup and scan on the worker (2.4 ms):** the same few hundred lists are called every frame on every screen. A direct hit path keyed by list address and size that skips the per-call layout hash, generation lookup and state capture when nothing they cover has changed would remove most of it. Then the 1.0 ms of publishing vertex state, most of which repeats the state already published for the previous list.
2. **The vertex-state copy's gather-pipe parse on the game thread (1.1 ms by the sampler; confirm with an A/B, as [25](25-performance-roadmap.md) warns for small hot functions):** it walks every byte through a command state machine. Handling whole writes (a 4-byte write inside an XF payload is skipped in one step) and whole register commands at once is the same result; `MKW_GX_VTX_SHADOW=check` already proves that copy exact.

Worker time only shows up as idle while the game thread waits for it (0.7–1.0 ms at the end of each frame today), so target 1 is worth up to that on this machine and more on CPUs where the worker is the slower thread. Target 2 is game-thread time directly.

**Recommendation:** do targets 1 and 2 before B, then measure again. If B is still wanted after that, its ceiling is the ~1.2–1.5 ms of material loading on the game thread, and `LoadResTev` and `LoadResMatChan` are still the places to start.

## Acting on the sizing (Dec 4, 2026, night)

A finer set of temporary timers split the two targets further (8 screens, ms per frame; ~6,850 display-list calls per frame, about half of them lists that draw):

| GX worker, per display-list call | ms | ns per call |
| --- | --- | --- |
| before the cache lookup (host pointer, **layout hash**, write generation) | 0.85 | 124 |
| the lookup (`Probe`: map find, **hash of the list's bytes**, recency update) | 0.68 | 99 |
| applying a cached result (copies, state capture, replaying its register writes) | 0.96 | 260 (drawing lists only) |
| publishing vertex descriptor, formats and arrays to aurora | 0.93 | 252 (drawing lists only) |
| aurora's `GXCallDisplayList` | 0.45 | 122 |

| Game thread | ms |
| --- | --- |
| `GxVtxShadow::OnFifoWrite`/`OnFifoBurst`, all of it (40,700 calls) | ~1.2 with the timer's own cost, which is about half of it |
| ‣ of which following display lists (`FollowDisplayListInVtxShadow`, 6,850 calls, 88 ns each) | 0.6 |

So on the game thread the byte-by-byte parse is small after all; the cost is following display lists, spread over a cache lookup, a vertex-size computation and replaying register writes. The sampler's 1.1 ms for `OnFifoWrite` was mostly that, plus skid.

**Built:**

1. **Layout hash by parts** (`gx_dl.cpp`, on by default; `MKW_GX_LAYOUT_HASH=full` is the old way, `=check` verifies). The scan cache's key includes a hash of the whole vertex layout (26 descriptor entries and 8 × 26 format entries), recomputed in full whenever the layout was dirty, which a model's lists make it before nearly every draw. Now each part (the descriptor, each format row) keeps its own hash next to a copy of what it held; only parts whose content changed are hashed again, and the parts are folded together. The value still depends only on the current content.
   - Check: 5.5 million hashes on Luigi Circuit and 3 million on course `0x0D`, **0 with a stale part**.
   - Speed (3 interleaved clean runs each): **GX worker busy 6.27 → 5.85 ms (−0.42 ms)**. Game thread busy 10.09 vs 10.16 and idle 5.71 vs 5.65: unchanged within noise.
2. **List digest by write generation** (`gx_dl_cache.h`, `MKW_GX_DL_DIGEST=generation`, **off by default**; `=check` verifies). A cached record whose stream is the list itself was validated by hashing the list's bytes on every call. Records with a flattened stream already skip that while the list's memory write generation is unchanged; the switch gives source-stream records the same rule.
   - Check: 34 million lookups on Luigi Circuit and 21 million on course `0x0D`, **0 stale skips**.
   - Off by default because it trusts a different signal than before (cache-flush and DMA notifications rather than the bytes), which is a decision for the user rather than a pure refactoring.
   - **Re-measured Dec 8 with the geometry cache on** (main 2be2077, `AURORA_GEOMETRY_REUSE=1`, headless M8, branch `w/dl-generation`; no code change was needed). Since audit C3 the game thread's vertex-state copy hashes each list too, so the switch now saves game-thread time as well:
     - Speed, three alternating pairs: **game thread busy 8.91 -> 8.71 ms (-0.20 ms)**; runs 8.79 / 9.12 / 8.83 off, 8.77 / 8.58 / 8.78 on. GX worker busy 4.04 -> 3.90 ms (-0.14 ms). The sampler agrees: XXH3 leaves the game thread's profile (0.8% of samples) and `FollowDisplayListInVtxShadow` drops from 2.5% to 2.2%, about 0.17 ms together.
     - Check mode (`=check`): 53 million lookups in an M8 race and 44 million in a balloon battle, **0 stale skips**; no "changed under an unchanged write generation" line from the game thread's copy.
     - `Visual-Check` on vs off: 7 of 7 identical. `Test-SimDiff`: PASS. `Pre-Playtest-Check -Only M8,B8` with the switch on: PASS.
     - What it still rests on: a list rewritten in place without a cache flush or DMA notification would not be seen. The game's own code always flushes. A mod that builds display lists without flushing would be the case to test with `=check`.
     - Left over: the follow path is still 2.2% of game-thread samples (0.36 ms) for the cache lookup and replaying the cached register writes.
   - Speed (3 interleaved clean runs each, three configurations in one benchmark): GX worker busy 6.22 ms with the old layout hash, 5.76 with the new one, **5.56 with this switch too (−0.20 ms)**. Game thread busy 10.04 / 10.06 / 10.18 and idle 5.83 / 5.85 / 5.79: unchanged.

**Proof (Dec 4, morning, on the benchmarked build):** `Visual-Check.ps1`, 8 screens, 7 frames per run, baseline `MKW_GX_LAYOUT_HASH=full`:

| Run | Luigi Circuit | Course `0x0D` |
| --- | --- | --- |
| default (hash by parts) | all identical | all identical |
| `MKW_GX_DL_DIGEST=generation` | all identical | all identical |
| digest switch and `MKW_DRAW_REPLAY=1` | all identical | not run |

Deterministic race traces (`MKW_RACE_TRACE=1`, Luigi Circuit) with the old hash, the default and the digest switch are identical line for line over the seconds each run covered (84, 80 and 78 race seconds; the runs stop on wall-clock time). A first attempt at these runs during the night failed on a mis-quoted baseline path and proved nothing; these are the rerun.

The proven build is in `%LOCALAPPDATA%\Programs\WiiCompiled\Morning` with a `WHATS-NEW.txt`.

**What the benchmark taught about the worker:** saving worker time does not raise idle on this machine. The end-of-frame wait (0.7 ms) is not the worker catching up on a backlog; it is the worker's own frame-end work (`GxWorkerEndFrame`), which the game thread waits out in `EndAuroraFrame` so the next frame's game code can't overwrite memory the worker still reads. Worker savings are real headroom for CPUs where the worker is the slower thread, and they are what would let the frame end sooner if that join moved.

**Ideas not built:**
- **Join the worker after the VI wait instead of before it.** `EndAuroraFrame` submits the frame end and waits for it; the pacing sleep to the retrace boundary follows. If the wait for the worker came after the pacing sleep, the 0.7 ms would overlap with idle instead of adding to the frame: about 0.7 ms more headroom in every mode, same pictures. It needs care (whatever runs during the pacing wait must not touch memory the worker reads) and lives in `vi.cpp`, which the rendering session has open. Not built.
  - **Measured and dropped (Dec 4, 2026, rendering session).** Moving the join after the pacing sleep alone gains nothing: the next frame's `BeginAuroraFrame` syncs with the worker anyway, so the next frame starts at the same moment and only the "idle" figure would grow. The real version would let the next frame's game logic overlap the worker's frame end, but temporary timers in aurora's `end_frame_gx` (8 screens, 60 fps) showed the 0.72 ms end-of-frame wait is 0.55 ms of `gx::fifo::drain()`. That drain still reads guest memory (textures, and vertex data the game rewrites every frame), so it must finish before the next frame's logic runs. Everything after it (fifo/texture end, `gfx::finish`, handing the frame to aurora's render worker, which presents on its own thread) is ~0.01 ms. At most ~0.15 ms could overlap; not worth the risk.
- **Cheaper display-list following on the game thread (0.6 ms):** memoise each format's vertex size until the descriptor or that format really changes (the decoders already report changes), and store a list's net effect (the decoded descriptor and format rows) instead of replaying its register writes. Perhaps 0.2–0.3 ms; below what Bench-Race resolves, so it needs the timers to prove. Not built.
- **Applying a cached scan result (0.96 ms) and publishing vertex state (0.93 ms) on the worker:** both repeat work for consecutive lists with the same layout. Worker time only, see above.

## Cheaper display-list following on the game thread (Dec 4, 2026)

The game thread keeps its own copy of the vertex descriptor and formats (`gx_vtx_shadow.cpp`) and follows every display list in it: about 6,850 lists per frame at 8 screens, 0.6 ms. Two pieces of that were repeated work, now remembered (`MKW_GX_VTX_SHADOW_MEMO=0` turns the memo off, `=check` verifies every use):

- **Vertex size per format.** Sizing a format walks all 26 attributes. It was done for every immediate-mode `GXBegin`, every draw command in the gather pipe and every format a cached list uses. The size is now kept until the descriptor or that format's row really changes (the decoders report changes; the setters clear it).
- **Repeated register loads.** Each vertex register (descriptor low/high, format A/B/C per format) overwrites a fixed set of fields that no other register touches. The copy remembers the last value decoded from each one; loading the same value again, with no setter having touched those fields in between, is skipped.
- A list's remembered writes now hold only the registers that touch the copy (array bases and strides were stored and stepped over on every reuse).

Check: 14 million memo uses on Luigi Circuit and 8 million on course `0x0D`, **0 wrong**; the copy's own check (`MKW_GX_VTX_SHADOW=check`, against the worker's state) shows 0 mismatches on both with the memo on.

Speed: **no gain that can be measured.** Temporary timers (removed again), three interleaved pairs of 85-second runs, memo off against on:

| | memo off | memo on |
| --- | --- | --- |
| following one display list | 82–99 ns, typically 87 | 77–119 ns, typically 85 |
| the copy's gather-pipe and `GXBegin` hooks, per call (about 15 ns of it is the timer) | 26–37 ns | 23–40 ns |
| those hooks per display list followed | 159–220 ns | 154–207 ns |

Run-to-run spread (the third "off" run is as fast as the "on" runs) is as large as the difference. At best the memo saves about 20 ns per list, 0.1 ms per frame; it may save nothing. So the vertex sizing and the repeated decodes were not where the 88 ns per list goes: what is left is the write-generation lookup for the list's memory and the hash-map lookup of its record, which both run on every call. `Bench-Race.ps1` could not be used: the machine measured about 2.4 ms slower per frame on Dec 4 than the night before for the same exe, cause unknown.

The memo was exact but unproven as a speed-up, so it was **removed again** (there is no `MKW_GX_VTX_SHADOW_MEMO` switch in the code); pictures and traces were not run for it. This section is the record of what was tried.

**Second attempt (Dec 4, later):** the memo again, plus the per-list record kept in a direct-mapped table of small fixed-size slots instead of a hash map with a heap block per list (aimed at the lookup, which the first attempt left as the suspect). Timed in one exe, three interleaved pairs on a quiet machine: following one display list takes **67 ns the old way (63–72) and 63 ns the new way (61–67)**, timer included. The 4 ns is consistent but is 0.03 ms per frame at 6,850 lists. So the lookup was not the cost either: the function is at its floor (a handful of checks, one table read, a few compares), and the only way left to save its 0.3–0.4 ms is to make fewer calls, which is option B's territory. Not shipped, and removed again like the first attempt.

**Why Dec 4 morning measured slower:** background load. The same exe gave 9.4 ms busy and 6.5 ms idle on a quiet machine, and 11.3 ms busy with six busy background threads (the CPU's boost falls from about 118% to 108% of base clock, and the rest is contention). The first two runs per setting suggested high process priority protects against this (normal: one run at 53 fps; high: both at 60), but more runs did not bear that out: with six busy threads, 60 fps was held in 2 of 7 runs at normal, 2 of 4 at high and 3 of 4 at above normal, and one round dipped to 52-54 fps at all three back to back. Priority cannot stop background work sharing physical cores with the game's threads (suspected cause, not tested). The game now starts at above-normal priority as ordinary practice (`MKW_PROCESS_PRIORITY=normal|above|high`, `runtime/src/main.cpp`; pictures and trace identical on and off), not as a fix for this. `Bench-Race.ps1` now refuses to measure on a busy machine.

## Game-thread profile on the current build (Dec 4, 2026, afternoon)

`MKW_PERF_SAMPLE=1`, 8 screens at 60 fps, Luigi Circuit, two 30 s windows, build of `81d85a7` plus other sessions' uncommitted work. The sampler inflates everything (busy 10.4-12.5 ms in these runs), so read the shares, not the absolute values.

- **Same ranking as [17](17-performance.md) and [25](25-performance-roadmap.md), and still flat.** Per frame, inclusive: all drawing ~8.4 ms (opaque models 4.1, of which `DrawResMdlDirectly` 3.5 and `LoadMaterial` 1.65; translucent 1.55, of which particles 1.0; HUD 1.05), race and scene calc 3.35, per-screen visibility and view update (`ScnMgr::UpdateScnRoot`) 1.0, sound about 1.3. No function other than the two below holds more than 0.3 ms of its own time.
- **New lead: the two texture-matrix loaders of the replacement material variant** (USA `0x800637D0` and `0x80063620`, called from `0x80064F30`) are the two largest self-time entries on the game thread: about 0.6 and 0.4 ms per frame inclusive, 1.0 ms together. `MKW_PERF_SAMPLE_FOCUS` splits them by direct callee: one unnamed runtime helper (`exe+0x79570` in that build) takes 38% of the first and 73% of the second, **about 0.5 ms per frame**; their own code is 0.16 and 0.06 ms.
- **The helper is `GX_HLE_FIFO_WriteBurst`** (read from the generated code, not from a link map: it is the only out-of-line runtime call `0x80063620` makes). Both loaders send a 15-byte burst of three BP commands per texture coordinate (inlined leaf `0x800605D0`, the texture-coordinate scale). Per burst the game thread checks the recorder, calls `ShouldDefer` and `EnsureAuroraFrameForFifo` out of line, walks the 15 bytes one at a time through the vertex-state copy's command parser (BP commands change nothing there), and copies them to the worker's buffer. The single-write path got inline gates for the first three on Dec 3 ([25](25-performance-roadmap.md), option C); the burst path did not.
- **Timed and dropped (same afternoon).** Temporary time-stamp timers around the burst path, one exe, switchable: about 3,700 bursts per frame of 14 bytes each, 180-270 ticks per burst the old way and about 229 with inline gates and whole-BP-command skipping in the copy's parser (timer included; one run each, on a machine that was not quiet). That is **0.2-0.25 ms per frame for the whole path, timer included, and no measurable difference between the two versions**. The sampler's 0.5 ms was skid, as with `GX_HLE_FIFO_Write32` in [25](25-performance-roadmap.md). The fast path was removed again; nothing was kept.
- **What the profile leaves:** no cheap exact target on the game thread. The time is spread over the volume of draws, so what remains is sending fewer of them (LODs and culling, [34](34-lod-and-distance.md)) or the native material path (weeks, ceiling about 1.2-1.5 ms).

## Busy PC: a core of its own for each busy thread (Dec 4, 2026, evening)

**Cause, measured.** The dips on a busy PC come from sharing a physical core. Same exe, six busy background threads, 8 screens at 60 fps, 90-second runs:

| Background threads | Runs | Game thread busy (ms) | fps |
|---|---|---|---|
| placed by Windows anywhere | 5 | 10.8 – 17.1 | 51.5 – 60.0 (dips in 2 of 5) |
| kept on cores 6-11, game on cores 0-5 | 4 | 10.1 – 10.3 | 59.98 – 60.00 |
| none | 2 | 8.8 – 8.9 | 60.00 |

With the load on other cores the game thread is steady. The 1.3 ms that remains against a quiet PC is the CPU's lower boost clock under load (108% of base against 120%), which nothing in the game can change.

**The fix** ([core_placement.cpp](../../runtime/src/core_placement.cpp), on by default, `MKW_CORE_PLACEMENT=0` turns it off, `=log` logs every move). A watcher thread wakes once a second. It finds the threads of the process that used at least a quarter of a logical CPU in that second (at most four: in a race these are the game thread, the GX worker, aurora's FIFO processor and aurora's render worker; three until later the same night, which left the render worker out), and gives each a physical core of its own, both hyper-threads of it. It moves a thread when other work on its core reaches 30% of a logical CPU and a core under 12% busy is free. A thread that goes quiet for three seconds gets the whole process mask back. It only acts on CPUs with at least four hyper-threaded cores in one processor group, uses only the fastest core class on hybrid CPUs, and stays inside the process's own affinity mask.

**Exact:** it changes where threads run, never what they compute. Visual check 7 of 7 frames identical and race trace identical (123 lines), off against on.

**Measured under the same six free background threads, 4 interleaved runs each:**

| | Game thread busy (ms) | Render worker (ms) | fps |
|---|---|---|---|
| off | 13.5 – 16.2 (mean 14.76) | 10.48 | 54.2 – 56.4 |
| on | 11.2 – 13.0 (mean 12.07) | 8.16 | 58.9 – 59.9 |

Better in every run, but not yet the steady 60 of the "kept apart" test: Windows still puts background threads on a chosen core's second hyper-thread, and the watcher only notices at its next tick.

**Not benchmarked yet** (shipped on reasoning; on the overnight list):
- Cost on a quiet PC. Expected none: the Dec 1 pinning test in [17](17-performance.md) found separate cores neutral to slightly positive.
- A faster-reacting variant (250 ms tick, move at 20%). One attempt at this benchmark was spoiled by a build and by the PC being in use.

## Skipping the vertex-layout republish on the GX worker: built, exact, useless, removed (Dec 4, 2026, evening)

The second of the two worker items from "Acting on the sizing": before every drawing display list the worker publishes the vertex descriptor and the list's attribute formats to aurora (0.93 ms per frame together with the arrays). The note there said this "repeats work for consecutive lists with the same layout". It does not.

**What was built.** A skip of the two publish loops when it is certain they would write nothing: same format selection as last time, HLE layout unchanged (`vtxStateGeneration`), and nothing else has written aurora's descriptor or formats since (a new counter bumped by the direct GX entry points in `gx_vertex.cpp`, by `PublishAuroraVtxState`, and after any list that can carry its own layout writes). With a check mode that ran the loops anyway and counted skips that would have missed a write.

**Result.** Exact: visual check 7 of 7 identical and race traces identical on Luigi Circuit and course `0x0D`, check mode 0 wrong in 16 million and 7 million list draws. But it **skipped 184 of 16 million** on one course and none on the other.

**Why** (miss reasons counted over 12 million list draws):

| What changed since the list before | Share |
|---|---|
| the HLE layout itself (a real descriptor or format change) | 35% |
| only aurora's copy: the game called `GXSetVtxDesc`/`GXSetVtxAttrFmt` again, or the list before carried its own layout writes | 50% |
| only the format row the list uses | 15% |

The game sets up the vertex layout again before practically every shape, so there is no run of lists with an untouched layout to skip. The loops also write little: 9.6 million aurora writes in those 12 million calls, under one per call. Their cost is walking 25 attributes twice, not the writes.

**Removed again** (the patch is not kept in the tree). What could still be saved here is small: a publish that compares only the attributes that were touched since the last list would cut the two walks, perhaps 0.3 ms of worker time, in code where a mistake corrupts geometry. Not worth it while the worker has spare time.

## Draw replay v2, step 1: the worker reads a repeat's bytes from the recording (Dec 4, 2026, night)

**Idea.** A replay still pushed the recording's gather-pipe bytes through the game thread: each burst was copied into the worker's record and walked byte by byte by the vertex-state copy's parser (0.36-0.39 ms per frame, ~1,950 bursts of ~38 bytes). The bytes already lie in the recording, which lives until the frame ends.

**What was built** (`draw_replay.cpp`, `GX_HLE_FIFO_WriteBurstByRef` in `gx_fifo.cpp`; inside `MKW_DRAW_REPLAY=1`, `MKW_DRAW_REPLAY_BYREF=0` gives the old path):
- When a recording is compiled, every burst is read as GX commands. If all of a recording's bursts are whole commands of the kinds a model draw sends (so each starts at a command boundary), they are all marked "by reference", with a list of the commands in each that the vertex-state copy has to see: CP register loads and display-list calls.
- A replay submits one small worker call per such burst that runs the worker's own burst parser on the recording's bytes, and feeds the copy only the listed commands. BP, XF and indexed XF loads never touched the copy.
- Before the next frame can compile into the same memory, `DrawReplayEndFrame` waits for the worker if any reference is outstanding.

**How much it covers:** all of them. 1,949 bursts per frame by reference, none copied, no recording with a partial command.

**Exact:** vertex-state copy check (`MKW_GX_VTX_SHADOW=check`) 0 mismatches in 2.6 million queries; visual check 7 of 7 identical, replay off against on, on Luigi Circuit and course `0x0D`; race traces identical on `0x0D` (123 lines).

**Speed** (8 screens, 60 fps, quiet machine, 3 interleaved runs each, last 16 windows of each run, ms per frame):

| | Off | v1 (`BYREF=0`) | v2 |
|---|---|---|---|
| Game thread busy | 8.62 | 8.53 | **8.33** |
| End-of-frame wait for the GX worker | 1.07 | 1.36 | 1.43 |
| Idle (VI wait) | 6.91 | 6.72 | 6.83 |
| GX worker busy | 5.32 | 5.71 | 5.80 |

(Bench-Race printed no numbers for this run: its summary had 0 windows per run although the logs were complete. The table is computed from the nine logs directly. Not looked into.)

- **Step 1 takes 0.2 ms off the game thread** (v1 to v2; v2 was the lowest in all three rounds: 8.39 / 8.29 / 8.32 against 8.49 / 8.51 / 8.59 and 8.79 / 8.62 / 8.45).
- **Replay as a whole is still not a gain:** 0.3 ms less game-thread time, but idle is the same as off, because the end-of-frame wait grows by about the same amount. The worker does 0.4-0.5 ms more with replay on (whole state per recording, as before).
- **The end-of-frame wait is the worker's own frame-end step, not a backlog.** The stats line splits the worker's time: "end" is 0.9-1.4 ms per frame and matches the game thread's wait almost exactly (1.24 against 1.22 in one window). So a frame is finished at busy + that step, about 9.7 ms with replay off, and what the game thread saves before it does not shorten it.

**What a replay costs now** (its own timers, per frame, ~175-185 replays): texture-matrix loads called again 0.45 ms, gather pipe 0.29 ms, everything else 0.13 ms. A replayed draw is about 5 µs. A plain first draw of a model that doesn't repeat is about 5.5 µs in the same build, and a recorded first draw about 11 µs. The 10.5 µs per normal repeat that [32](32-draw-replay-study.md) measured included the study's own instrumentation; this benchmark puts the real saving per repeat far lower.

**Where that leaves replay.** Native camera-dependent texture matrices would remove most of the 0.45 ms. Replay would then be about 0.7 ms ahead on the game thread and 0.4-0.5 ms behind on the worker. It only pays if the worker's extra goes too, which means recordings that don't carry the whole state. Not built. Replay stays off by default.

## The chain behind the game thread, and a first profile of aurora's FIFO processor (Dec 4, 2026, night)

**Four threads in a row make a frame:** game thread → GX worker (runtime; turns the recorded GX calls into aurora GX calls, which write aurora's own command stream) → **aurora's FIFO processor** (aurora's command processor; turns that stream into recorded draws) → aurora's render worker (encodes and presents). `aurora_end_frame_gx` on the GX worker blocks in `gx::fifo::drain()` until the FIFO processor has caught up (read from the code by the rendering session). That wait is the GX worker's "end" time and the game thread's end-of-frame wait.

**So the frame is finished when the FIFO processor is.** Its time had never been measured: it is not in the stats line. Share of one CPU per thread at 8 screens, from thread cycle counts (`MKW_CORE_PLACEMENT=log` now lists the busy threads by name every ten seconds):

| Thread | Share of a CPU | ms per 16.7 ms frame |
|---|---|---|
| Main thread (game) | 51% | 8.5 |
| **Aurora FIFO processor** | **39%** | **6.5** |
| GX worker | 35% | 5.8 |
| Aurora render worker | 25% | 4.2 |

**First profile** (`MKW_PERF_SAMPLE_THREAD=<text>` makes the sampler attach to a thread by its description; names from a link-map relink as in [17](17-performance.md); self time, ms per frame, replay off):

| FIFO processor function | ms per frame |
|---|---|
| `aurora::gx::fifo::process` (the command loop, register handlers inlined) | 1.23 |
| `aurora::gx::fifo::draw_prim` | 1.01 |
| `aurora::gx::fifo::handle_draw_unmerged` | 0.86 |
| XXH3 hashing (`hashLong_64b_withSeed` 0.47, `hashLong_128b` 0.08, `update` 0.05) | 0.60 |
| `aurora::gx::build_uniform` | 0.21 |
| `aurora::gx::build_shader_info` | 0.11 |
| `texture::resolve_static_texture`, `evict_texture_object` | 0.12 |
| Other modules (C runtime copies, Dawn) | about 1.6 |

About 2,400 draws per frame, so `draw_prim` plus `handle_draw_unmerged` is about 0.8 µs per draw and hashing 0.25 µs per draw.

**What this changes.** Work that only shortens the game thread does not shorten the frame while the FIFO processor finishes about 1.1 ms after it. The exact targets with the most direct effect are now in aurora's command processor: the per-draw hashing (hash only what changed since the last draw), the two draw functions, and the command loop. That is the rendering session's code; the raw and named profiles are in the shared notes (`aurora-fifo-thread-profile-dec4.txt`).

## Redundant state writes reaching aurora (Dec 4, 2026, night)

**Whose backlog is the end-of-frame wait?** The FIFO processor's alone. The game thread's wait and the GX worker's frame-end step are the same length (1.22 against 1.24 ms in one window), so the GX worker has already caught up when the game thread reaches the end of the frame. Less work for the GX worker would not shorten the frame today. Less work for the FIFO processor does, by up to about 1.1 ms; then the game thread is the limit again.

**Count** (temporary counters at every place the runtime hands register state to aurora: `GXApplyBPReg` and the buffers given to `GXCallDisplayList`; a shadow of the BP registers and XF memory; 8 screens, per frame; one run, not kept in the tree):

| Per frame | Writes | Same value as the register already had |
|---|---|---|
| BP register writes | 41,038 | 23,265 (57%) |
| XF register packets | 8,901 | 7,520 (84%) |
| CP register writes | 6,505 | not compared |
| Indexed XF loads | 474 | |
| Buffers handed over | 11,998 (3.0 MB, mostly draw lists) | |

The BP registers written most: `0xFE` (the write mask) 8,216 per frame; the TEV colour registers `0xE2`-`0xE7` 12,360 together, where the game writes each "blue/green" register three times as the hardware asks, so 4,635 are back-to-back repeats; `0xF6` 1,281; `0x40`-`0x42` and `0xE0` 773 each, almost all repeats.

**Caveat:** "same value" is not always "can be dropped". The mask register `0xFE` applies to the next write only, so a repeat of it is not redundant by itself, and registers that trigger an action (EFB copy, texture and TLUT loads, draw-done) must always run. The count is an upper bound.

**What it means: less than it looks.** About 59,000 commands a frame reach the FIFO processor, and a third to a half of them change nothing. But aurora already drops them at dispatch (confirmed by the rendering session): `handle_bp` in `regs.cpp` compares with a register cache and returns before calling the handler or setting a dirty bit when the value is unchanged, the CP and XF paths do the same, the `0xFE` mask is applied first, and action registers always run. So a repeat costs one compare and never forces a pipeline rebuild. My reading of `bp_tev_reg` ("stores without comparing") was of code that only runs on real changes.

**Where the per-draw time is instead** (the rendering session's profile): real material changes between draws. `populate_pipeline_config` rebuilds the whole configuration after any pipeline-dirty bit, 0.57 ms per frame. It has added an exact "rebuilt configuration is byte-identical: reuse the pipeline" check, which skips the hash, the lookup and `build_shader_info`. The next step there would be rebuilding only what changed; parked for now.

Filtering repeats in the runtime is not worth doing: it would mean rewriting the game's display lists on the way through, to save a compare per command.

## Sound: the voice blocks bounce between two cores; fetch them back in one batch (Dec 5, 2026)

**Result: the audio callback is about 0.37 ms per frame cheaper, exact, on by default (`MKW_AX_PB_PREFETCH=0` turns it off). Correction from the whole-frame benchmark the same night (section "Whole-frame benchmark of the Dec 5 changes"): the game thread's busy time per frame did not change measurably, so this is not frame headroom.**

A fresh game-thread profile showed the earlier sound candidates are small now that `Voice::ResetDelta` is native: `SeqTrack::UpdateChannelParam` 0.03 ms per frame, `NotifyVoiceUpdate` 0.02. What is left sits in two SDK functions under `__AXOutNewFrame`: `__AXServiceVPB` 0.48 ms per frame of its own time and `__AXSyncPBs` 0.16. They copy each voice's changed settings into its 320-byte DSP parameter block, once per 3 ms audio frame.

Their translated code is already straight-line loads and stores, so a native rewrite had little to win. Sampling inside `__AXServiceVPB` (`MKW_PERF_SAMPLE_FUNC=801271B8`, then a disassembly of the mapped build) put two thirds of its time right after two loads: the first read of the block's state word (+16) and of its volume word (+122). Those are cache misses. The cause is the mix worker thread (`ax_mix.cpp`): it reads and writes every active block on its own core, so each audio frame the game thread has to pull every block back, one line after another, each waiting on the one before.

The change is in `runtime/src/hle/audio/audio.cpp`: right after the game thread joins the mix worker, `PrefetchAxParamBlocks` asks for the whole block array (`__AXPB`, `__AXMaxVoices` blocks, about 480 cache lines) with write intent. The transfers then overlap instead of running in series. A prefetch changes no state and cannot fault.

| Sampler, 30 s windows, ms per frame | off | on |
|---|---|---|
| `__AXOutAiCallback`, inclusive (3 runs each) | 0.81, 0.84, 0.71 | 0.48, 0.36, 0.43 |
| `__AXServiceVPB`, own time | 0.50, 0.52, 0.44 | 0.20, 0.18, 0.20 |
| Game thread not waiting (runs 2 and 3) | 59.9%, 59.1% | 55.6%, 58.0% |

Run 1 with it on was disturbed by something else on the PC (drawing 30% slower than every other run), so its whole-thread share is left out. Pictures identical on both courses in `Visual-Check.ps1` (7 of 7 each), race traces identical (123 of 123 lines).

Not measured: whole-frame numbers from `Bench-Race.ps1`, and whether the same batch fetch would pay on the mix worker's side when it takes the blocks the other way. The game thread is not the limit on frame time today (the command processor is), so this shows as game-thread headroom, not as a shorter frame.

## Game-thread hand-off paths, night of Dec 5, 2026 (uncommitted)

After the sound result, the same question for the graphics hand-off: does the game thread wait on memory the GX worker's core holds? Sampler on the game thread, runtime functions named from a mapped relink, three clean off/on pairs each unless noted.

**Kept (exact, small): two shortcuts in the vertex-state copy's gather-pipe parser** (`gx_vtx_shadow.cpp`, `gx_vtx_shadow.h`, `gx_stubs.cpp`; test stub in `runtime/tests/gx_runtime_test_stubs.cpp`).
- *Whole commands in bursts* (`MKW_GX_VTX_SHADOW_FAST=0` = old path): when a burst starts at a command boundary, BP, CP, XF and indexed loads are framed in one step instead of byte by byte. `OnFifoBurst` 0.14, 0.12, 0.14 ms per frame off against 0.05, 0.04, 0.03 on.
- *Vertex data inline* (`MKW_GX_VTX_SHADOW_INLINE=0` = old path): the "this write is vertex data of the open primitive" case runs inline in the gather-pipe write path, with no call. `OnFifoWrite` 0.80, 0.79, 0.76 off against 0.69, 0.72, 0.71 on.
- Together about 0.17 ms per frame at the function level; too small to see in the whole thread's busy time (run-to-run spread is 0.3 ms). Exact: vertex-state copy check 0 mismatches in 2.6 and 3.4 million queries, pictures identical on both courses (7 of 7), race traces identical (124 lines), both switches off against on.

**Tried and removed (no gain seen):**
- *Fetching the GX worker's ring ahead of the write position* (prefetch with write intent 4 KB ahead in `GxWorker::detail::Reserve`). No difference in the clean runs: `Reserve` stayed at 0.02 to 0.04 ms, time in other modules (the copy) unchanged. Sequential writes are already handled by the hardware.
- *Shortcut for the opcode byte and the 32-bit word of a register load written singly.* `OnFifoWrite` 0.62 with it against 0.67 and 0.84 without, inside the spread.
- Patch of both: scratchpad `clean/ring_prefetch_and_write_shortcut.patch`. Half of that round's runs were spoiled by other work on the PC.

**What the 0.7 ms in `OnFifoWrite` is.** The symbol covers 10 KB of host code: the parser and the display-list follower are inlined into it. Neither single register loads nor vertex data moved it by more than 0.1 ms, so most of it is the display-list following already measured above (about 6,850 lists per frame at 63 to 67 ns, at its floor). Fewer lists is the only way left there.

**Texture-matrix loaders: not worth a native rewrite.** The two largest "own time" guest functions in the game-thread profile are the texture-matrix loaders (USA `0x800637D0` 0.49 ms per frame, `0x80063620` 0.30). That figure counts the runtime code they call (gather-pipe writes, the parser above). Samples that land in their own host code: 257 and 135 in 30 s, which is 0.22 and 0.11 ms per frame, spread flat over tens of kilobytes of code (the top spot holds 14 of 257 samples). No cache-miss spot like the sound functions had. A bit-exact native version of about 1,500 translated lines would win perhaps 0.15 to 0.2 ms. Not built.

## Whole-frame benchmark of the Dec 5 changes (night of Dec 5, uncommitted)

Six settings in one exe (`ShadowRing` test folder), five interleaved rounds, headless 8-screen race, 85 s per run, per run the median of the 11 stats windows after warm-up. Other sessions ran tests on the PC during the night, so treat 0.1 ms as the resolution. Game thread busy, ms per frame:

| Setting | Median | The five runs |
|---|---|---|
| Everything on (default) | 8.90 | 11.31, 8.87, 8.77, 11.37, 8.90 |
| Sound batch fetch off (`MKW_AX_PB_PREFETCH=0`) | 8.82 | 8.87, 8.82, 8.81, 8.66, 8.84 |
| Parser shortcuts off (`MKW_GX_VTX_SHADOW_FAST=0`, `_INLINE=0`) | 8.73 | 8.68, 9.00, 8.73, 8.84, 8.68 |
| Core placement off (`MKW_CORE_PLACEMENT=0`) | 8.55 | 8.52, 8.55, 8.59, 8.46, 8.58 |
| Priority normal | 8.83 | 8.78, 8.88, 8.86, 8.67, 8.83 |
| Priority high | 8.81 | 8.87, 8.81, 8.88, 8.53, 8.69 |

- **The sound batch fetch does not show in the game thread's busy time** (8.82 off against 8.77 to 8.90 on). The sampler's saving in the audio callback is real (0.79 to 0.42 ms per frame, three pairs), but it does not shorten the busy part of the frame by anything this benchmark can see. Likely reason, not verified: much of the audio work runs from the scheduler's idle loop while the game thread waits for the next retrace, and that time was idle already. The earlier "0.35 to 0.45 ms off the game thread" is the callback's time, not frame headroom.
- **The parser shortcuts do not show either**, as expected for 0.17 ms at the function level.
- **Priority class makes no difference** on a mostly quiet PC (the busy-PC question stays "not settled").
- **Core placement costs about 0.3 ms on a quiet PC**: off is the lowest in all five rounds (8.46 to 8.59 against 8.77 to 8.90). Cause found, see the next section.
- Two default runs at 11.3 ms (GX worker 7.1 to 7.4 ms, end-of-frame wait 0.05) are a different state from every other run. Both were the first run of their round. Not explained; other sessions' work on the PC is the first suspect, a bad placement the second.

## Core placement picked the slower half of the processor (night of Dec 5, uncommitted)

With `MKW_CORE_PLACEMENT=log` on the quiet PC, the four busy threads were given cores 7, 8, 9 and 11 of the Ryzen 9 5900X: all in its second half. The rule was "the emptiest free core". On this processor the cores are not equal: Windows ranks them, the preferred cores that reach the highest clock are in the first half, and each half has its own last-level cache. Background activity sits on the preferred cores, so "emptiest" steered the game away from them.

Changed in `runtime/src/core_placement.cpp`: each core now carries Windows' rank (`SchedulingClass` from `GetSystemCpuSetInformation`) and its last-level cache. A free core is chosen by: same cache as the threads already placed, then highest rank, then emptiest. `MKW_CORE_PLACEMENT=flat` gives the old rule; `=log` also lists every core's rank and cache.

**Status (Dec 5, late morning): builds and runs; not benchmarked, and not yet seen on a quiet PC.** The first version did not compile (the toolchain's headers do not declare `GetSystemCpuSetInformation` at this build's target Windows version; it is now looked up by name). That copy sat in the shared build folder from 03:36 to 08:53 on Dec 5 and failed every build there in that time. One logged run of the fixed version: Windows ranks the first half's cores 6 to 10 (cache 0) and the second half's 0 to 5 (cache 12), which confirms the cause. In that run another session's build was using the PC, the first-half cores did not count as free, and the threads went to cores 5, 6, 7 and 8 (the best-ranked free ones, across both halves). So the rule does what it says, but the quiet-PC case it was written for has not been observed. Still owed: the off / `flat` / ranked benchmark on a quiet PC, and a look at whether a thread placed on a second-half core should move when a first-half core frees up (it stays put today).

## The command processor's pipeline work per draw (Dec 5, 2026; committed opt-in as aurora `1a15477` on Dec 6)

The command processor ("Aurora FIFO processor" thread) limits the frame. Temporary counters in `push_gx_draw` (`AURORA_PIPE_STATS=1`; since removed from the file and kept as a patch for counter builds, scratchpad `clean/aurora_pipe_stats.patch`) show what its pipeline work is made of, per 1.2 million draws of an 8-screen race:

| | Luigi Circuit | Course `0x0D` |
|---|---|---|
| Draws whose pipeline is still valid | 19 to 20% | 6 to 8% |
| Config rebuilt and found identical (reused) | 3 to 4% | 6 to 9% |
| Config really different (rebuilt) | 76 to 78% | 83 to 88% |
| Distinct configs among about 1 million rebuilt draws | 121 to 126 | 102 to 130 |

Cost per draw, averaged over all draws, in clock cycles (with the old code): rebuilding the config about 1,280; copy and compare about 175; what follows a real change (`build_shader_info` and the pipeline lookup) about 1,400. The lookup is expensive because `find_pipeline` hashes the 2,772-byte config twice, copies it twice (once into a `std::function`) and takes the cache's lock twice, every time.

### 1. Rebuild only the parts whose registers changed (built, exact, measured once)

- Each register that sets `DirtyPipeline` now also names the part of the config it can change (`PipeSection` in `gx.hpp`, a `sections` field in the register tables in `regs.cpp`, collected in `GXState::pipeSections`): vertex layout, TEV and indirect stages, or channels and texgens. Scalar fields (depth, blend, fog type, alpha compare and so on) are rebuilt every time. A register not classified rebuilds everything, as before.
- `populate_pipeline_config_sections` (`gx.cpp`) rebuilds the named parts on top of the cached config; `populate_pipeline_config` is the same code with every part selected.
- Off by default until its gain is measured (aurora `1a15477`, Dec 6): `AURORA_PIPE_INCREMENTAL=1` turns it on; `=check` runs both on every draw, compares the 2,772 bytes, logs mismatches and uses the whole rebuild.
- **Exact:** 0 mismatches in more than 20 million checked draws over both courses; `Visual-Check.ps1` identical on both (7 of 7); race traces identical (126 and 127 lines).
- **Speed:** rebuilding the config falls from about 1,280 to 610 cycles per draw, all pipeline work from about 3,080 to 2,550. The thread's share of a core, from the core-placement log, four off/on pairs of 95 s runs: 42.7 / 39.4, 43.0 / 40.2, 45.5 / 51.8, 43.0 / 42.6 percent. Pairs 1 and 2 say about 0.5 ms per frame; pair 3 was spoiled (one of my own builds ran during it); pair 4 shows no difference. **Not settled**: the cycle counts say the work is less, the thread-level gain is unproven until the night run.
- The upstream merge does not touch this code.

### 2. A table in front of the pipeline lookup (built, check mode clean in one run, counters only; timing owed)

With about 120 configs in use, a simulated direct-mapped table of the rebuilt configs would hit 59% of the time at 16 slots, 73% at 64, 85 to 88% at 256 and 97 to 98% at 1,024, on both courses.

- `push_gx_draw` keeps 2,048 slots keyed by a hash of the config. A slot is used only when the layout key, the blocking flag and the whole config compare equal; then the stored `ShaderInfo` and pipeline ref are reused, and `build_shader_info` and `find_pipeline` are skipped.
- A slot is filled only when `find_pipeline` reports the pipeline compiled (new overload with a `settled` result in `pipeline_cache.cpp`): from then on a repeat of the call does nothing but return the same ref. The cache's new generation counter (bumped when it forgets pipelines) and the frame counter guard the rest.
- Off by default until it has been built, checked and measured: `AURORA_PIPE_FRONT=1` turns it on; `=check` looks up and also does the full work, compares and logs.
- `tests/gx_test_stubs.cpp` has stubs for the new functions; the tests have not been built.
- **First version, no gain:** it hashed and compared the whole 2,772-byte config per lookup. Counters (one daytime run): the work after a real change stayed at about 1,700 cycles per draw, and copy-and-compare rose from about 175 to about 1,000, probably cache pressure from 2.7 KB entries.
- **Revised:** three quarters of a config are TEV stages past the stage count, which `populate_pipeline_config` leaves at their defaults. The table now hashes and compares only the bytes up to the last used stage and from the stage count to the end. Check mode also compares the whole config.
- **Counters with the revision** (one daytime race, Luigi Circuit, same exe, table off against on, cycles per draw over all draws): the work after a real change about 2,000 against about 400; all pipeline work about 2,950 against about 1,150. At about 2,300 draws per frame that would be about 1 ms per frame on the command processor's thread. Cycle counts from an instrumented build, one run each: the thread-level number comes from the night run.
- Check mode: 8 million table hits compared against the full work, 0 mismatches (first version, one race). The revision's check runs in the night script.

**Owed, night of Dec 5** (scratchpad `night_exp.ps1`, deterministic races, randomized order per round): check modes, pictures and traces on both courses; off / part 1 / parts 1+2 over seven rounds (thread share, end-of-frame wait, game busy median, p95 and max); counters with the table off and on; and the core-placement comparison (off, old rule, ranked) at 1, 4 and 8 screens, quiet and with background load.

### 3. Repeated register writes: what they cost is not known yet (design notes, nothing built)

57% of BP writes and 84% of XF packets repeat the value already set (section "Redundant state writes reaching aurora"). The command processor already drops them at dispatch, so the question is only what reading and comparing them costs it.

- From the code: a repeated BP write is one byte read, a switch, a 32-bit read and `handle_bp`'s mask, table load and compare. A repeated matrix-memory packet is a per-word compare in `copy_xf_data`. My estimate from instruction counts is 0.1 to 0.3 ms per frame for all of them; the profile's 1.23 ms of own time in `fifo::process` cannot be split by command kind, so this is a guess.
- **Measurement prepared for the night of Dec 5:** `AURORA_REG_STATS=1` (a patch kept outside the working tree, scratchpad `clean/aurora_reg_stats.patch`, applied only for its own test build and removed again) counts BP, CP, XF register and XF memory writes, changed and unchanged, with cycles and bytes for each, and cycles per `process()` call.
- **If the cost is real, where a filter could sit:** on the GX worker, which sees every byte in order and has spare time, with its own copy of the register values. It may drop a write only when its copy is known to equal what aurora holds. That means the copy must be marked unknown whenever bytes go to aurora that the worker does not parse itself (display lists handed over as a block, aurora's own GX calls on the worker), and must mirror aurora's rules: the `0xFE` mask register applies to the next BP write only, and registers aurora always handles (EFB copy, TLUT load, array bases) are never dropped.
- **How it would be proven:** a check mode in aurora that counts writes which changed state although the worker's filter would have dropped them; any count above zero is a bug. Plus pictures and traces.
- Decision waits for the numbers. If repeats cost under about 0.2 ms, this is not worth a filter that can change pixels when it is wrong.

## Night of Dec 5 to 6: results

One script (scratchpad `night_exp.ps1`), deterministic 8-screen races unless noted, 90 s runs, order randomized in every round, warm-up runs after the build. 01:00 to 03:02 on a PC with nothing else running.

### Ranked core placement (`c28d046`) is a regression: about 3 ms per frame at 8 screens on a quiet PC

| 8 screens, game busy median, ms | Placement off | Old rule (`flat`) | Ranked |
|---|---|---|---|
| Quiet PC | 8.27, 8.23, 8.21 | 8.52, 8.13, 8.51 | 11.82, 8.36, 11.40 |
| Six spinning background threads | 9.57, 9.64, 9.61 (p95 12.8, min 58.9 fps) | 9.24, 9.21, 9.18 (p95 10.0) | 9.30, 9.18, 9.35 (p95 10.2) |

- All 21 runs of the pipeline timing below also ran with ranked placement, and 17 of them were slow in the same way. Together: **20 of 24 quiet ranked runs slow, 0 of 6 quiet runs with placement off or `flat`.**
- A slow run is a distinct state, not a spread: game busy 11.3 to 12.9 ms against 8.0 to 8.5, end-of-frame wait 0.05 ms against about 1.0, GX worker 9.4 ms of CPU per frame against 5.7, command processor 47 to 53% of a core against 35 to 42%.
- **Cause, from the placement log of every run:** in each slow run the four threads sit under both of the processor's cache groups (for example cores 2 and 5 in the first half with cores 7 and 8 in the second). In each fast run they share one. The ranked rule places the first thread while the fast cores are still busy from start-up, then pulls later threads toward the fast half. The four threads hand data down a chain, so a split is expensive. The old rule kept them together by accident: the emptiest cores are all in the second half.
- At 4 screens the three settings do not differ (4.6 to 4.7 ms quiet, 5.2 loaded). With background load at 8 screens, `flat` and ranked both cut the p95 from 12.8 to about 10 ms against placement off.
- **Fixed the morning of Dec 6:** `flat` is the default again; `MKW_CORE_PLACEMENT=ranked` or `rankedlog` selects the ranked rule. `MKW_CORE_PLACEMENT=group` (or `grouplog`) is a first version of the real fix, written and syntax-checked, never built or run: six seconds after start it limits the busy threads, together, to the cache group with the faster cores, using Windows CPU sets instead of one fixed core each; it moves the whole group when other work leaves its cache less than a core's worth of room per busy thread plus half a core for three seconds and another cache has at least one core more free. On a processor with one last-level cache it falls back to the default rule. It stays opt-in unless it beats the default under load without losing on a quiet PC.
- The quiet-PC cost of `flat` against no placement is still there (8.5 against 8.2 ms).

### 1-screen runs: my script crashed the game 19 times

`--race-players=1` with `MKW_BOOT_SECTION=27` (team VS) crashes at boot. Every 1-screen run did, and each crash wrote a problem-report folder to the Desktop (`WiiCompiled-report-20261206-01*` and `-02*`). No 1-screen numbers exist. The script needs the single-player boot section; whether the game should refuse that combination instead of crashing is a separate question.

### The pipeline changes: exact; speed needs a rerun in the fast state

- **Exact:** `AURORA_PIPE_INCREMENTAL=check` and `AURORA_PIPE_FRONT=check` together, 0 mismatches in 14 million config checks and 10 million table hits over both courses; `Visual-Check.ps1` identical on both; race traces identical (134 lines each).
- **Counters** (instrumented build, table off against on, cycles per draw over all draws): all pipeline work 2,320 to 2,410 against 1,030 to 1,080 on Luigi Circuit and 2,760 to 2,830 against 1,380 to 1,430 on course `0x0D`. The work after a real pipeline change falls from about 1,650 to 380 and from about 1,860 to 430.
- **Thread timing:** only 4 of the 21 runs were in the fast state, because of the placement problem above. Those four: command processor 42.4% of a core with both changes off, 39.6% with part 1, 35.2% and 37.8% with both; end-of-frame wait 1.59, 1.06, 0.41 and 0.86 ms. Among the 17 slow-state runs: 49.1%, 47.3%, 47.4% (medians). The direction agrees with the counters; the size is not established.
- **Owed:** the same three-way comparison with `MKW_CORE_PLACEMENT=flat`, six rounds.

## Night of Dec 6 to 7: the recheck

One script (scratchpad `night_recheck.ps1`), 01:00 to 02:53 on a PC with nothing else running. Deterministic 8-screen races unless noted, 90 s runs, order randomized in every round, warm-up runs first. Every switch was set explicitly in every run. Figures are medians over the rounds; the range of the single runs is in brackets.

### The pipeline switches: about 0.7 ms of frame headroom

Own build of aurora `1a15477` with main `a15b539`, `MKW_CORE_PLACEMENT=flat`, seven rounds.

| 8 screens, quiet PC | Both off | Part 1 (`AURORA_PIPE_INCREMENTAL=1`) | Parts 1 and 2 (also `AURORA_PIPE_FRONT=1`) |
|---|---|---|---|
| Command processor thread, share of a core | 42.0% (41.2 to 43.2) | 40.0% (39.6 to 42.6) | **36.0%** (35.2 to 36.4) |
| End-of-frame wait, ms | 0.74 (0.61 to 1.06) | 0.48 (0.39 to 0.85) | **0.05** (0.04 to 0.08) |
| Game busy, median ms | 9.06 | 9.00 | 9.02 |
| Game busy, p95 ms | 9.90 | 9.73 | 9.89 |
| GX worker, CPU ms | 6.31 | 6.26 | 6.28 |

- **The command processor does about 1.0 ms less per frame with both on** (6 points of a core at 60 fps). The seven "both" runs and the seven "off" runs do not overlap.
- **The game no longer waits at the end of the frame.** Busy plus wait falls from 9.80 to 9.07 ms: about 0.7 ms of headroom. Game busy itself does not change.
- Part 1 alone is a third of it (2 points, wait down 0.26 ms). The earlier daytime "about 0.5 ms" for part 1 was too high.
- With the wait gone, the frame's limit at 8 screens on this PC is the game thread alone. Work the GX worker or the command processor gains from a game-thread saving (draw replay's extra state) no longer costs frame time while they stay under it.
- The defaults flip on `w/fifo-pipe` (doc [48](48-performance-plan.md), brief 1).

### Core placement: `group` is no better than `flat`; every mode can still start slow on a quiet PC

Playtest build #18 (a private copy), five rounds, game busy.

| 8 screens | Off | `flat` (default) | `ranked` | `group` |
|---|---|---|---|---|
| Quiet PC, median ms | 8.42 | 8.38 | 8.57 | 8.43 |
| Quiet PC, slow runs of 5 | 0 | 1 (10.96) | 1 (11.64) | 1 (11.82) |
| Six background threads, median ms | 9.84 | 9.55 | 9.56 | 9.55 |
| Six background threads, p95 ms | 12.66 | 10.98 | 10.68 | 10.64 |

- **Under load any placement beats none:** about 0.3 ms at the median and 1.7 to 2.0 ms at the p95. `flat`, `ranked` and `group` are within run variance of each other. No win for `group`; it stays opt-in.
- **On a quiet PC each placement mode had one slow run in five** (11 to 12 ms, the state described above: end-of-frame wait 0.05 ms, GX worker 8.7 to 9.4 ms of CPU). Placement off had none, here or the night before (0 of 8 in all).
- **The cause is not only the cache split.** The slow `flat` and `ranked` runs had the chain under both caches, but the slow `group` run had all its threads under one. Two chain threads on the two halves of one physical core would fit (`group` limits threads to a cache, not to a core each). Not looked into. Not settled.
- One screen: 2.46 to 2.52 ms in every mode. The 1-screen runs use boot section `0x20` now and no longer crash.
- `flat` stays the default. What it buys under load is measured; what it costs is a slow start about one time in five on a quiet PC, which still holds 60 fps here.

## Replay without the game's per-shape code (Dec 7, 2026, branch `w/replay-loaders`)

**What the three "texture-matrix loaders" really are.** Reading their translated code (USA addresses):

| Loader | What it does | Depends on the camera |
|---|---|---|
| A: `G3DState::LoadResTexSrt` (`0x80063370`) | a material's texture matrices, from its scale, rotation and offset | only where a texture matrix has a mapping mode (camera, light, projection) |
| B (`0x80063620`) | texture scales and GenMode, then the material's display list | no |
| C (`0x800637D0`) | **the per-shape matrix code:** the shape's current position and normal matrix, its environment-map texture matrices, texture scales and GenMode, then the shape's display list | always: it loads the shape's position matrix from the screen's array |

So what a replay "called again" about 1,400 times per frame was loader C, once per shape, each time with a 592-byte `G3DState` restore. Check mode's new per-loader lines show it: C "differs at `GXLoadPosMtxIndx`" for every shape, A and B "same as recorded".

**What was built** (`draw_replay.cpp`; `MKW_DRAW_REPLAY_NATIVE=0` is the old path):
- **Loader C is no longer called in a replay.** Its recorded output is sent op by op. Matrix loads from a view matrix array are made again from this screen's array, as for the rest of the tape. Each environment-map matrix (a `GXLoadTexMtxImm` of a 3x4 the game builds on its stack) is made again by `LoadEnvMtx`: the shape's 3x3 from this screen's normal array, or without a normal array the inverse transpose of its position matrix. The inverse is `nw4r::math::MTX34InvTranspose` as the translator emits it, the same helper calls in the same order.
- A load C that holds a position or normal matrix the caller computed on the stack is still called as before, and so is every load of a model whose check failed.
- **Fix: a camera-mapped texture matrix is never sent as recorded.** A load was trusted after 8 equal outputs. On the start grid all cameras look the same way, so a camera-mapped load could be trusted wrongly; check mode found it on course `0x0D` (2 mismatches). Whether a material's texture matrices use the camera or a light is now read from its data (`TexSrtUsesCamera`). This costs about 70 loader A calls per frame on Luigi Circuit that were sent as recorded before.
- **Fix: a replay no longer drops the game thread's vertex-state copy.** Since audit C4, every recorded GX call a replay sent dropped the copy, and the next `GXGetVtxDesc` (the particle code) waited for the GX worker: about 15 waits and 1.4 to 1.9 ms of waiting per frame with replay on. Only calls recorded in `gx_vertex.cpp` change what the copy holds; the copy is now dropped only for those.

**Exact:**
- `MKW_DRAW_REPLAY=check`, 8 screens, about 75 s each: 0 mismatches on Luigi Circuit and courses `0x0D`, `0x02`, `0x14`, `0x1A` (190 to 290 checked repeats per frame).
- `MKW_GX_VTX_SHADOW=check` with replay on: 3.2 million queries, 0 mismatches, the copy dropped once.
- `Visual-Check.ps1`, replay on against off: 7 of 7 identical on Luigi Circuit and on `0x0D`.
- `Pre-Playtest-Check -Only M8`: pass.
- `Test-SimDiff` (default race) fails on this build and the same way on the branch head without these changes (8-view on and off draw different random numbers from tick 0). It runs with replay off. Not from this work.

**Speed: not benchmarked.** Single daytime runs for diagnosis only, Luigi Circuit, 8 screens:
- The wrapper's own timers: a replayed draw about 1.4 µs against 2.6 with the loaders called (212 replays per frame: 0.30 against 0.54 ms). The loader calls were 0.275 ms per frame; the indexed matrix loads and environment matrices that replace them are 0.075.
- Game-thread sampler (`MKW_PERF_SAMPLE=1`, two 30 s windows each, after both fixes), share of samples under `ScnRoot::DrawOpa` plus `DrawXlu`: replay off 24.0 and 24.3%; replay with the loaders called 23.7 and 23.8%; replay native **21.5 and 21.1%**. The draw wrapper itself: 16.1 and 15.9% with the loaders called, 13.3 and 13.0% native. At doc 48's scale (1% is about 0.12 ms) that is about 0.35 ms per frame off model drawing. The sampler slows the game thread, so the night run decides.
- The extra work replay gives the GX worker (whole state per recording) no longer costs frame time while the end-of-frame wait is near zero, which the pipe switches achieve (above).

**What is left in a replay frame** (wrapper timers, per frame): 52 to 65 recorded first draws at about 11 µs against 5 for a plain draw (0.3 to 0.4 ms of overhead: the full state after `Invalidate`, the tape, 13 load marks per draw); 3 to 4 checks (0.12 ms); about 230 fog loads still call the game's `LoadFog` (0.02 ms). The recorded first draw is the next thing to cut.

**Night A/B for the conductor to schedule** (my build; replay off, replay with the loaders called, replay native; alternating; quiet-machine guard on):

```powershell
D:\mariokart_8_player\wt-replay-loaders\Launcher\Bench-Race.ps1 -Exe D:\mariokart_8_player\replay-out\New\WiiCompiled.exe -Runs 5 -OutDir D:\mariokart_8_player\replay-out\bench -Configs ([ordered]@{ off = @{}; called = @{ MKW_DRAW_REPLAY = '1'; MKW_DRAW_REPLAY_NATIVE = '0' }; native = @{ MKW_DRAW_REPLAY = '1' } })
```

About 30 minutes. Read game busy, its p95, the end-of-frame wait and GX worker busy. Replay is worth turning on by default only if "native" beats "off" on busy plus wait by more than the spread of the runs; within it, report no win. For the full picture run it again on a build with the pipe switches on (after `w/fifo-pipe` merges).

## The replay A/B: the game thread is faster, the frame is not (Dec 7, 2026)

Run by day on the user's word, 16:30 to 17:27, build `3fc28a1` (the `New` folder under `replay-out`), 8 screens, 90 s per run, the first 40 s of race dropped, order shuffled per round, each run after a quiet check (whole PC under 10% CPU for 20 s, no build, no other game; no run was tagged not quiet). Check mismatches: 0 in 23 runs. Placement was the old rule, so some starts were slow starts (next section); those are left out of the first table.

**Part A, pipe switches off, five rounds.** Median and range of the four fast-state runs of each, ms per frame:

| | Game busy | End-of-frame wait | Busy + wait | Idle | GX worker busy |
|---|---|---|---|---|---|
| Replay off | 9.42 (9.11 to 9.80) | 0.83 | 10.26 (10.22 to 10.32) | 6.13 | 5.2 |
| Old replay (`MKW_DRAW_REPLAY_NATIVE=0`) | 8.99 (8.85 to 9.10) | 1.34 | 10.33 (10.16 to 10.52) | 5.81 | 6.0 |
| Native replay | 8.56 (8.28 to 8.66) | 1.71 | 10.26 (9.82 to 10.51) | 6.08 | 6.1 |

With all five runs, slow starts included, the busy medians are 9.56, 9.05 and 8.60.

**Part B, both pipe switches on, four rounds.** Usable runs only:

| | Game busy | End-of-frame wait | Busy + wait | Idle |
|---|---|---|---|---|
| Replay off (2 runs) | 9.08, 9.12 | 0.15, 0.15 | 9.23, 9.27 | 7.11, 6.89 |
| Native replay (3 runs) | 9.11, 8.72, 8.54 | 0.56, 0.82, 0.83 | 9.67, 9.54, 9.37 | 6.65, 6.77, 6.92 |

**Reading.**

- Native replay takes 0.86 ms off the game thread (the ranges do not overlap), about twice what the old replay did. That part worked.
- The frame is no shorter. Busy plus the end-of-frame wait is 10.26 with and without replay, and idle time is the same. The time moved from the game thread into waiting for the GX worker.
- The GX worker's busy time goes up by about 1 ms with replay (5.2 to 6.1). That is a wait, not work: see "Replay round 2" below.
- With the pipe switches on replay is no better either, and possibly 0.2 to 0.3 ms worse on busy plus wait. Two and three runs: not settled.
- So replay stays off. No win on the critical path.

**Runs left out.** Five slow starts (off round 2, old round 3, native round 4, pipe native round 1, pipe off round 2). Pipe off round 3 (17:15): another session's build started during it, the frame rate dipped to 44. Three part B runs started 17:22 to 17:26, inside the window another session reported a build for (17:20 to 17:35), after the quiet check had held the script for five minutes; their windows are tight and in line with the rest, so they are kept (pipe native rounds 3 and 4, pipe off round 4).

## Replay round 2: the extra GX worker time is a wait for the FIFO processor (Dec 7, 2026)

**Question.** In the A/B above the GX worker's busy time rose by about 1 ms with replay. Where does it go, and can replay be made cheaper for the worker?

**Answer: the worker does no extra work. No-go for making replay cheaper on the worker; the limit is aurora's FIFO processor.**

The worker's busy time has a part of its own in the stats line: the time inside aurora's end of frame (`GxWorkerEndFrame`, which calls `aurora_end_frame_gx`; that drains the FIFO, so it waits until the FIFO processor has finished the frame's commands). Split that way, from the 17 fast-state A/B runs and two sampler runs (ms per frame):

| | Worker busy | of it: aurora frame end | the rest (its own work) |
|---|---|---|---|
| Replay off, pipe switches off (4 runs) | 5.03 to 5.40 | 0.56 to 1.19 | 4.21 to 4.47 |
| Native replay, pipe switches off (4 runs) | 5.97 to 6.82 | 1.59 to 1.91 | 4.13 to 4.91 |
| Replay off, pipe switches on (2 runs + sampler run) | 4.44 to 5.13 | 0.14 to 0.16 | 4.30 to 4.97 |
| Native replay, pipe switches on (3 runs + sampler run) | 5.09 to 5.79 | 0.68 to 0.89 | 4.25 to 4.90 |

- The worker's own work is the same with and without replay (about 4.2 to 4.9). Its CPU time per frame is even slightly lower with replay (6.3 against 6.7 in the sampler runs).
- All of the rise is the wait at the end of the frame. It is the same time the game thread sees as its end-of-frame wait.
- So the chain is: the game thread finishes earlier with replay, the GX worker keeps up, and both then wait for the FIFO processor, which has the same commands to get through as before and finishes when it did before. With the pipe switches on and replay off the three already finish within 0.15 ms of each other. Any time taken off the game thread's drawing beyond that 0.15 ms shows up as waiting, whatever saves it.

**What replay adds on the FIFO processor.** Sampler, pipe switches on, one run each (so sizes are rough): the FIFO processor's code in the exe takes about 0.4 ms per frame more with replay, in two places: `push_gx_draw` (0.11 to 0.32) and `resolve_sampled_textures` (0.15 to 0.27). Its time in other modules (the graphics library) was lower by about as much in that run, and its total share of a CPU was the same (34.5%), so whether the frame's tail really grows by this is not settled; the A/B's part B (busy plus wait 9.25 against 9.37 to 9.67) points the same way.

Why those two: a replayed draw sends its whole recorded material state every time (texture loads, TEV and blend registers), where the game's own code skips state that the previous draw already set. Aurora marks its texture bindings and its pipeline state dirty on every such write, even when the value is the one already loaded, and then does the work again per draw: `resolve_sampled_textures` plus `build_bind_groups`, and in `push_gx_draw` the rebuild-and-compare of the pipeline config (`aurora-main/lib/gx/command_processor.cpp`).

**What would have to change for replay to pay.**

1. The FIFO processor has to get faster or start earlier by about as much as replay saves (0.9 ms), or its work has to be split over threads. Until then replay can gain at most the 0.15 ms of slack.
2. Cheap and useful with or without replay: in aurora, do not mark textures or pipeline state dirty when a write repeats the value already loaded (doc 33's "Repeated register writes" note). That is in `command_processor.cpp` and `gx.cpp`, which `w/fifo-pipe` owns; nothing was changed there.
3. Further out: let the FIFO processor reuse its own result for a replayed burst (the bytes are the same every frame), so replay saves time on that thread too. A design job in aurora.

Nothing was built in this round. Replay stays off.

## Slow starts: the GX worker under the other cache (Dec 7, 2026, branch `w/replay-loaders`)

**The open point.** On a quiet PC about one 8-screen start in five ran the whole race 2.5 to 3.5 ms per frame slower (game busy about 11.5 ms instead of 8.4), with every placement mode (night of Dec 6 to 7).

**What the slow runs have in common.** Read from that night's logs (`MKW_CORE_PLACEMENT=log` names each thread and the core it was given). The Ryzen 9 5900X has two last-level caches, six cores under each ("cache 0" and "cache 12" in the log).

| Runs | Where the threads ended up | Game busy (median) | CPU per frame: game / GX worker |
|---|---|---|---|
| 19 quiet starts, pipe test | all four under cache 12 | 8.91 to 9.30 | 9.1 / 6.3 |
| 2 quiet starts, pipe test | render worker alone under cache 0, the other three under cache 12 | 8.84, 8.84 | 9.0 / 6.2 |
| slow start, default rule (02:06) | game thread and FIFO processor under cache 12, **GX worker under cache 0** | 10.96 | 11.1 / 8.7 |
| slow start, `ranked` (01:56) | game thread and FIFO processor under cache 0, **GX worker under cache 12** | 11.64 | 11.8 / 9.3 |
| slow start, `group` (02:02) | all four limited to cache 12 with CPU sets, after the group moved there from cache 0 | 11.86 | 11.9 / 9.4 |

- In both slow starts where each thread had a fixed core, the GX worker sat under the other cache than the game thread. The game thread fills the command tape and the vertex data, the GX worker reads them straight away; across two caches every such line is fetched from the other half of the processor. Both threads then burn more CPU for the same work (game +35%, GX worker +50%), which is exactly the slow state's signature. The end-of-frame wait drops to 0.05 ms because the game thread itself is the slower one.
- **Confirmed on Dec 7 by the 23 starts of the replay A/B** (old rule, logs name every thread's core): all 5 slow starts had the GX worker under the other cache than the game thread; none of the 17 undisturbed fast starts did.
- The FIFO processor under the other cache is harmless (5 fast starts), and so is the render worker (9 fast starts, plus the two above). So it is the game thread and the GX worker that must share a cache.
- The slow state lasts the whole race: every window of a slow run is slow (10.6 to 12.4), none of a fast run is. It is decided in the first seconds, when the threads get their cores.
- The `group` slow start is not explained by this: its four threads were limited to one cache. Windows CPU sets are a preference, not a guarantee, and that log could not show where the threads really ran. The new log lines (below) can.
- Why one in five: the default rule takes "the emptiest free core" with no regard for the cache. A core where one of our own not-yet-placed threads happens to run looks busy, so the next thread is sent elsewhere, sometimes to the other cache. `ranked` has a same-cache preference and fell into the same hole for the same reason.
- With placement off (10 starts, 5 quiet and 5 loaded) no start was slow. Priority, timer resolution and core parking are compared in the count below.

**The fix** (`runtime/src/core_placement.cpp`, built, on by default in this branch; `MKW_CORE_PLACEMENT=any` or `anylog` is the old rule; see "The playtest of Dec 7" below for the names). The placed threads are kept under one cache, the game thread's:

- a thread that gets a core gets one under that cache when one is free there;
- a thread that ended up under the other cache is moved over as soon as a core under the home cache is free (once the others are pinned, usually the next second);
- if a stray finds no room for three seconds and another cache has room for all placed threads, the whole set moves there.

It only applies to processors with more than one last-level cache; `group` and `ranked` keep their own rules. Changes where threads run, nothing they compute.

**What is checked.** One 8-screen start on the new build: the FIFO processor first landed under cache 0, was moved over two seconds later, and the log then reads "one cache" for the rest of the race. `Pre-Playtest-Check -Only M8` passes.

**The count: 40 starts, old rule against the new one** (Dec 7, 17:40 to 18:25, by day on the user's word; 8 screens, 60 s each, alternating, the `Slow` build under `replay-out`). Other sessions' builds ran the whole time (other programs used about two logical CPUs' worth in every run), so every run is marked disturbed and the absolute numbers are about 0.4 ms higher than on a quiet PC. The slow state is seven times larger than that.

| Rule | Where the threads were | Starts | Game busy, median (range) | Busy + end-of-frame wait | Idle |
|---|---|---|---|---|---|
| old (`flatlog`) | GX worker away from the game thread | **9** | 12.62 (12.06 to 12.68) | 12.7 | 3.6 |
| old (`flatlog`) | GX worker with the game thread, render worker or FIFO processor away | 11 | 9.28 (9.22 to 9.38) | 10.33 | 6.07 |
| new (default) | all four under one cache | 20 | 9.66 (9.51 to 9.74, one at 11.99) | 10.35 | 6.07 |

- **Slow starts: 9 of 20 with the old rule, 0 of 20 with the new one.** Every slow start had the GX worker under the other cache; no start with the GX worker at home was slow.
- The one new-rule start at 11.99 is not the slow state: other programs used 4.7 logical CPUs during it (2.0 in the others), its windows run from 10.0 to 17.4, and its threads were under one cache.
- The fast state costs nothing: busy plus wait and idle time are the same as the old rule's fast starts. The game thread itself reads 0.4 ms busier with all four under one cache than with the render worker away, and waits that much less at the end of the frame. Whether sending the render worker to the other cache on purpose would shorten the frame is not shown by these numbers (same busy plus wait) and was not tried.
- The slow state held for the whole race in every slow start (lowest window 11.4, highest 14.2).
- Same in all 40 starts, fast or slow, so ruled out as causes: no parked CPUs, timer resolution 1.00 ms, process priority above normal, all four threads at normal priority. The clock per core that Windows reports was the nominal 3701 MHz always; it says nothing on this processor.
- Nine of 20 is more than the "one in five" of the quiet nights: with builds running on the preferred cores the emptiest-core rule splits the threads more often.

### The playtest of Dec 7: `flat` now means the new rule; what the slow race start was

The user's evening playtest ("races start at 40 fps and feel slowed down") ran with `MKW_CORE_PLACEMENT=flat`, which the playtest launchers pass. `flat` was the name of the old rule from the days it was the default, so those games never got the fix. Changed: **`flat` and `flatlog` now mean the default, the keep-together rule; the old rule is `any` / `anylog`.** Checked: a headless 8-screen race with `flat` logs "placed threads kept under one cache", and with `flatlog` "one cache".

The slowness itself was not placement and not the frame-rate fallback misjudging (`runtime/src/hle/split_screen_experiment.cpp`). From that game's log: for about 50 seconds after the first race started, the game thread used 25 to 30 ms of CPU per drawn frame and the GX worker 13 to 17 ms, 2.5 to 3 times the normal figures, while other sessions were compiling. Native 60 could not hold (every frame late, p90 24 to 27 ms), so auto dropped to 30 after the usual 5 to 8 seconds, which is the slow motion the user saw. At 30 a frame still took 27 to 35 ms (one draw of all screens plus two logic steps), so the prediction for 60, 22 to 30 ms, was right. When the load ended the 30 fps work fell to 18 ms, auto went back to 60 ten seconds later, and frames then took 12.7, 11.4, 9.6 and 9.1 ms.

- One change to the fallback: it tries 60 again after 6 calm seconds instead of 10. A failed try still costs the growing wait, so this cannot make it flap.
- On a quiet PC a headless 8-screen race in auto mode stays at native 60 from the first frame (busy 9 to 11 ms, no "[exp] frame rate" line after the start), so the start-up frames alone do not trigger a drop and the drop rule is unchanged.
- The stack dump in that log (a Thwomp calling `Object::GetClipInfo` for a screen above the fourth) is printed once per distinct warning already (`runtime/src/hle/os/os_report.cpp`). The warning itself is an 8-screen bug in the object clip code, filed in the backlog by the conductor.
- M8 passes on this build.

**New in the log** (`MKW_CORE_PLACEMENT=log`, every ten seconds):

```
core placement: where: 'GX worker' cache 12 mask 0x3000 prio 0 42% | 'Aurora FIFO processor' cache 12 mask 0xc0000 prio 0 47% | 'Aurora render worker' cache 12 mask 0x30000 prio 0 30% | 'Main thread' cache 12 mask 0xc00000 prio 0 60% | one cache
core placement: busy cpus: cache 0: cpu0 11% cpu3 22% | cache 12: cpu12 40% cpu14 32% cpu16 32% cpu19 47% cpu22 57%
core placement: state: parked cpus none | MHz per core 3701 ... (limit 3701 of 3701) | timer 1.00 ms | priority class 0x8000
```

The first line ends in `SPLIT over caches` when the placed threads are not under one cache. `busy cpus` lists every logical CPU that did work in the last second, ours and everybody else's.

**Bench-Race reads the logs again.** `Launcher/Bench-Race.ps1` parsed a perf line format that no longer exists and returned nothing. It now reads the current block (busy median and p95, the waits, CPU per thread, the per-frame line) and still reads old logs. New: per run the lowest and highest window (does the speed hold?), the last `where:` line and how often the log saw a split; in the summary the median, lowest and highest run and every run's busy; `-KeepDisturbed` runs each start once without waiting for a quiet PC and keeps disturbed runs, marked. The count of slow starts:

```powershell
D:\mariokart_8_player\wt-replay-loaders\Launcher\Bench-Race.ps1 -Exe D:\mariokart_8_player\replay-out\Slow\WiiCompiled.exe -Runs 20 -Seconds 60 -SkipWindows 3 -KeepDisturbed -OutDir D:\mariokart_8_player\replay-out\slowstart -Configs ([ordered]@{ old = @{ MKW_CORE_PLACEMENT = 'anylog' }; together = @{ MKW_CORE_PLACEMENT = 'log' } })
```

(The count itself ran with `flatlog`, which named the old rule until the evening of Dec 7.)

## Repeated writes reaching the command processor: already filtered (Dec 7, 2026, fifo-pipe worker)

Question (doc 48 brief): does the command processor mark state dirty, and redo texture or pipeline work, when a BP/XF register or a texture load repeats the value already loaded? Answer: almost never. Nothing was built; the counters below were a temporary probe (`AURORA_GX_DIRTY_STATS`, not kept).

**Method.** Each command that sets a dirty bit (DirtyTextures, DirtyPipeline, DirtyUniform) was tagged with its source (BP/CP/XF register, XF memory, or aurora command). At the next draw the probe asked whether the follow-on work found anything: did the texture bind group come out the same, did the rebuilt pipeline config come out byte-identical. M8 at 8 screens, 6 million draws each, draw replay off and on.

| 6M draws | replay off | replay on |
|---|---|---|
| Textures re-resolved | 2,873,340 | 2,871,561 |
| ... same bind group as before | 197,292 (6.9%) | 195,992 (6.8%) |
| Pipeline dirty | 4,831,311 | 4,887,473 |
| ... config unchanged | 180,775 (3.7%) | 235,634 (4.8%) |

- The same-texture cases come almost all from `LOAD_TEXOBJ` (aurora command 0x30): a real field change in the texture object that resolves to the same texture handle. The register shadow cannot see that, so this is not a repeated write.
- The same-config cases come mostly from XF `0x103f` (numTexGens) being written with another value and back, and, with replay on, about 55k more from BP `0x00` (genMode). The incremental rebuild and the front table already make those cheap (the config compare finds them).
- Uniform buffer: rebuilt on 5,999,776 of 6M draws, every one caused by a real change: XF matrix memory 3.09M (`copy_xf_data` already compares word by word), BP `0x30` (TEX size/scale) 1.39M, BP `0xE2` (TEV colour) 0.85M, pipeline path 0.32M, the rest small. Replay on: the same within 1%.
- Why so little waste: `handle_bp`, `handle_cp` and the XF register path compare with a shadow and return before any dirty bit; XF matrix and light memory compare old against new; `LOAD_TEXOBJ`, `LOAD_TLUT` and array bases compare too. The two places that do not compare (`LOAD_TEX_POINTER`, `LOAD_TLUT_POINTER`) do not show up among the texture sources in either run.
- **Vertex arrays** are the one repeated cost found: 12.3M array uploads, 10.1 GB, in each run (replay off and on agree within 0.1%); 2.9M of them (524 MB, 5% of the bytes) upload the same pointer and size again in the same frame, because the array base moved away and back. Skipping them is exact only if the guest memory was not written in between, so it belongs to the write-tracking task (stop re-hashing unchanged memory), not here.

**Verdict:** no exact skip worth building at this layer; the premise of the brief does not hold. The re-uploaded arrays go to the next task.

## Hashing on the command processor after the pipe switches: closed lead (Dec 7, 2026, fifo-pipe worker)

Question: stop re-hashing vertex arrays, display lists and textures whose guest memory was not written since the last hash (doc 33's Dec 4 profile showed 0.6 ms of XXH3). Answer: not worth building; nothing was built.

**Measured:** one 8-screen race on the current default build (`AURORA_PIPE_INCREMENTAL` and `AURORA_PIPE_FRONT` on), sampler on the FIFO processor (`MKW_PERF_SAMPLE_THREAD=Aurora FIFO processor`), runtime code named from a link-map relink. Second 30 s window, ms per frame (sampler-inflated):

| XXH3 on the FIFO processor | ms per frame |
|---|---|
| `XXH3_hashLong_128b_default`: texture content hashing | 0.11 |
| `XXH3_hashLong_64b_withSeed` (seed 0): the front table's key over about 1 KB of config | 0.10 |
| `hashLong_64b_withSecret`, finalize, other | 0.03 |
| **Total** (Dec 4: 0.60) | **0.24** |

- Most of Dec 4's 0.47 ms was `find_pipeline` hashing the 2.7 KB config; the front table now skips that lookup.
- Textures already skip the hash while the runtime's write generation for their memory is unchanged (`source_unchanged` in `texture.cpp`, fed by `gx_guest_write.h`). What is left is new texture objects and re-validations after another write landed in the same 64 KB granule.
- Aurora hashes neither display lists (the runtime's `gx_dl_cache` does, on the GX worker; `MKW_GX_DL_DIGEST`) nor vertex arrays (copied, not hashed). Same-frame array re-uploads are about 0.2 MB per frame, about 0.02 ms of copying.
- The frame does not wait on this thread: EndFrameSync was 0.06 ms in this run (0.09 in the night A/B above). Trimming 0.1 ms here would not shorten the frame.

**Closed.** Reopen only if the FIFO processor becomes the critical path again (EndFrameSync well above 0.1 ms); the first step then is a counter splitting texture hashes into new objects and re-validations.

## Perf guard: is a build slower than the one it replaces? (Dec 7, 2026, branch `w/perf-guard`)

`Launcher/Perf-Guard.ps1` compares two build folders before a push. It runs them as alternating headless 8-screen races through `Bench-Race.ps1` (placement log on), leaves out the runs that say nothing about the build, and prints a verdict.

```powershell
.\Launcher\Perf-Guard.ps1 -Base <folder of the last pushed build> -Candidate <folder of the build to push> -OutDir <folder for the results>
```

About 20 minutes with the defaults (6 rounds, 90 s per run). Never point it at `native-build` or at a build someone is playing: copy the build first.

- **Compared** (median over each build's clean runs, ms per frame): game busy, busy plus end-of-frame wait, GX worker busy, game busy p95. Idle is printed too.
- **Left out:** runs beside busy programs (Bench-Race's quiet-machine guard: other programs over half a logical CPU, one program over a quarter, or the CPU clock held down), and slow starts, read from the placement log (GX worker under another last-level cache than the game thread). Each left-out run is listed with the reason.
- **Threshold:** from the measured spread, per number: 2.5 standard errors of the difference of two medians, taken from the runs' median absolute deviation, and never under 0.15 ms (`-MinMs`). On today's data that gave 0.15 to 0.40 ms for game busy.
- **Verdict:** `OK`, or `REGRESSION:` with each number that got slower, by how much, and its threshold; `NOT ENOUGH CLEAN RUNS` when a build has fewer than 4 (`-MinRuns`). Exit code 0, 1, 2. When a thread got slower but busy plus wait did not, it says so: on this PC the three threads finish together, so time can move between them without the frame getting longer, and it still matters on a slower PC.
- `-FromCsv <runs.csv> -BaseName <a> -CandidateName <b>` judges saved Bench-Race runs again without running anything. `-WaitForQuiet` makes every run wait for a quiet PC instead of dropping busy runs afterwards.
- The result is also written to `perf-guard.txt` next to `runs.csv`.

Tried on saved runs of Dec 7: the function-order A/B gives `OK` (game busy +0.06 against a threshold of 0.40); the 40-start count, with the nine slow starts found and left out, flags game busy +0.37 for the keep-together rule with busy plus wait unchanged (the render worker under the same cache: see "The count" above).

## Replay's own overhead (Dec 9, 2026, branch `w/replay-overhead`)

Replay is now on in the user's launcher, so its own bookkeeping is paid every frame. This pass makes that bookkeeping cheaper without changing anything a replay sends. Luigi Circuit, 8 screens, headless, `AURORA_GEOMETRY_REUSE=1 MKW_GX_DL_DIGEST=generation MKW_DRAW_REPLAY=1` throughout.

**Result: game busy 8.13 ms before, 7.90 ms after (about 0.23 ms a frame).** Four alternating pairs of the base build (`f219a54`) and this branch, 10:04 to 10:19 on a quiet PC (under 3% CPU before every run, no other game or build):

| | Game busy, four runs | Mean | End-of-frame wait | Busy + wait | GX worker busy |
|---|---|---|---|---|---|
| Before | 8.070, 8.150, 8.168, 8.133 | 8.130 | 0.093 | 8.22 | 4.20 |
| After | 7.915, 7.887, 7.892, 7.911 | 7.901 | 0.176 | 8.08 | 4.14 |

The runs of the two builds do not overlap. The game thread now reaches the end of the frame a little before the GX worker has finished, so about 0.08 ms of the gain turns into waiting there: the frame as a whole (busy plus wait) is about 0.15 ms shorter.

**Where the recorded first draw's time goes** was measured first, with two test-only modes on the same build (since removed): the models that would be recorded drawn as usual, and drawn as usual after `Invalidate`.

| First draw of a model that is recorded (70 a frame) | Each | Per frame |
|---|---|---|
| Drawn as usual | 6.8 microseconds | 0.48 ms |
| After `Invalidate` (the whole state is sent again), no tape | 8.3 | 0.58 |
| Recorded, before this pass | 10.6 | 0.74 |
| Recorded, now | 9.7 | 0.68 |

So the "11 against 5 microseconds" above compared different models (single runs here, so the last digit is rough): the real overhead of a recorded draw was about 3.8 microseconds (0.27 ms a frame), of which 1.5 is the state the game's caches would have skipped and 2.3 was the tape. Compiling the tape at the first repeat, which had no timer of its own, is another 0.11 ms a frame.

**What changed** (all in `draw_replay.cpp`, one line in `gx_record.h`):

- One table lookup per draw. A model's state now also says where this frame's recording of it is; the per-frame map (a heap block per model per frame) is gone.
- The wrapper's timers read the time-stamp counter; they were two clock reads per draw.
- A recorded GX call is no longer hashed byte by byte. Nothing read the hash (the bytes follow it on the tape).
- The record of every texture-matrix load is in one open table instead of a hash map with a heap block per load, and one lookup answers both questions asked of it. It is looked up about 1,800 times a frame.
- Compiling a tape gathers a burst's bytes with word stores instead of one `push_back` per byte.
- A check writes a difference out in words only when it is logged. Every check compares the model's texture-matrix loads too, and the ones that follow the camera differ every time (22 a frame); each of those built several strings for a counter in the report.
- The report line has a new entry, "of which compile": tape compiles per frame and their time (inside "replayed" and "check ok").

The wrapper's own timers, per frame, last report of a run:

| | Before | After |
|---|---|---|
| First draws recorded (70.1) | 0.743 ms | 0.683 |
| First draws drawn as usual (32.8) | 0.182 | 0.180 |
| Replayed (200.6), with the tape compiles | 0.723 | 0.703 |
| Checked (3.3) | 0.116 | 0.061 |
| Sorted by depth (18.6) | 0.058 | 0.058 |
| Sum | 1.82 | 1.69 |

The rest of the 0.23 ms is outside these timers (the timers themselves, the per-frame map).

**Exact:**

- `MKW_DRAW_REPLAY=check`, 106 s race: about 1.5 million checked repeats (201 a frame), 0 mismatches.
- `Visual-Check.ps1`, the base build against this one, both with the three switches: 7 of 7 identical.
- `Test-SimDiff` with the three switches: PASS over 2,811 ticks.
- `Pre-Playtest-Check -Only M8,B8` with the three switches: both pass.

**Tried and not kept** (same build, switched by test-only variables, since removed):

- *Joining gather-pipe writes into bursts as they are recorded.* A compile went from 1.5 to 1.3 microseconds (0.014 ms a frame) and the recorded draw did not change. Single writes are a small part of a tape: more than half of its 1,030 words is the saved G3DState of the loads that are called again (3.7 per recording, 148 words each). Not worth a change of the tape's format.
- *Not recording a model that had only one repeat in its last frame* (about 19 of the 70). By per-model timers such a model takes 10.2 to 10.7 microseconds recorded and replayed once against 8.7 to 9.1 drawn twice as usual, so the rule should save 0.02 to 0.04 ms; the frame totals of runs with and without it did not show that (1.68 against 1.66 ms in the wrapper). Inside the noise, so left out.

The same per-model timers show where replay's gain is made: about eight models are drawn in all eight screens (the course and other large ones), and they take 149 microseconds each a frame drawn as usual against 83 recorded and replayed. Models with two to four repeats gain 1 to 4 microseconds each.

**What is left of replay's own cost** (per frame): the state sent again after `Invalidate` in recorded draws (about 0.1 ms), the tape and its load marks (about 0.1), compiling (0.1), checks (0.06, one repeat in 64). A replay itself is 3.0 microseconds (0.6 ms a frame), nearly all of it the GX layer's own work for what it sends. None of these has a cheap cut left that I found; the first would need a recorded draw that keeps the game's caches, which is a change to what makes a replay exact.

## Tools left in place

- `MKW_DRAW_REPLAY=check|survey|1` and `MKW_DRAW_REPLAY_PROFILE=1` (`runtime/src/hle/draw_replay.cpp`; off by default; USA build only). Wrappers: `DrawResMdlDirectly` (moved here from the study, which is now called from it), `G3DState::LoadFog`, and the three texture-matrix loaders. All are in the indirect-dispatch table, so changing the set needs a full LocalBuild.
- The tape in `runtime/include/gx_record.h`: a replayable recording of everything a stretch of game code sends to the GX layer, with a dry-run mode (`TapeScope` in capture mode: entry points run and record, nothing is sent). `GxWorker::SubmitRecorded` sends a recorded call again. Option B's check modes can use both.
- Off, the cost is one thread-local test in `GxWorker::Submit` and in the gather-pipe write path (as for the study's recorder) and the wrappers' forwarding call.
