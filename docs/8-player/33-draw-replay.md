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

## Tools left in place

- `MKW_DRAW_REPLAY=check|survey|1` and `MKW_DRAW_REPLAY_PROFILE=1` (`runtime/src/hle/draw_replay.cpp`; off by default; USA build only). Wrappers: `DrawResMdlDirectly` (moved here from the study, which is now called from it), `G3DState::LoadFog`, and the three texture-matrix loaders. All are in the indirect-dispatch table, so changing the set needs a full LocalBuild.
- The tape in `runtime/include/gx_record.h`: a replayable recording of everything a stretch of game code sends to the GX layer, with a dry-run mode (`TapeScope` in capture mode: entry points run and record, nothing is sent). `GxWorker::SubmitRecorded` sends a recorded call again. Option B's check modes can use both.
- Off, the cost is one thread-local test in `GxWorker::Submit` and in the gather-pipe write path (as for the study's recorder) and the wrappers' forwarding call.
