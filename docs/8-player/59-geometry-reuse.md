# 59. Reusing geometry across screens and frames in aurora's FIFO processor: design (Dec 8, 2026)

**Status, checked Dec 10, 2026 (doc 79):** Level A is built and in the game (`AURORA_GEOMETRY_REUSE` in aurora's `command_processor.cpp`); the further levels are not. "Design only, no code" below refers to the original design text.

**Update, same day: level A is built as a prototype and it pays (results at the end).** The FIFO processor goes
from 6.70 to 4.57 ms a frame at 8 screens, exact in check mode, pictures identical. The estimate table below was
written on doc 58's first numbers; it is corrected in place.

Design only, no code. Option 1 of [58](58-render-side-profile.md). At 8 screens the FIFO processor spends
3.0 of its 6.3 ms on vertex copies and index buffers, and 89% of draws repeat bytes already staged that frame
(96% against the frame before). This page proposes:

- an exact cache that skips that work for repeats;
- the key it uses and what it stores;
- why the pictures stay identical;
- how it fits with the index-once change (option 2, `w/index-once`, being built now);
- a switchable step plan, each step off by default.

## How a draw is built today (aurora `lib/gx/command_processor.cpp`)

1. The runtime sends the GX command stream; display lists arrive inlined as raw bytes. Aurora never sees a
   display list's address: `CP_CMD_CALL_DL` is ignored.
2. Each draw command (`0x80`-`0xBF`: primitive, vertex format, count, then the vertices) goes to `draw_prim`.
   It does four things:
   - culls empty and fully culled primitives;
   - copies the raw vertex bytes into the frame's vertex staging (`push_verts`);
   - while the state is clean (no register change since the last draw, same vertex format, not lines or
     points), merges the primitive into the open draw;
   - appends the primitive's indices (`prepare_idx_buffer`, strips, fans and quads to triangles) and adds its
     matrix-slot mask for frame interpolation (`extend_interpolation_draw`).
3. A primitive that does not merge opens a draw (`push_gx_draw`). That is where the per-draw state is
   recorded: pipeline, uniform block (camera matrices), textures, the vertex arrays' staged ranges and frame
   interpolation's record.
4. No conversion happens on the CPU: vertex bytes go to the GPU as the game sent them and the shader decodes
   them, with indexed attributes reading the separately staged vertex arrays.
5. Staging (`gfx::push_verts` / `push_indices`) appends to one CPU buffer per frame (the frame packet), which
   is uploaded once at the end of the frame. A `Range` is an offset into it.

So a draw's **geometry** (vertex bytes, index bytes, counts, the interpolation mask) is a pure function of the
draw-command bytes and a little state. Its **state** (pipeline, uniforms, textures, arrays) is not, and differs
per screen. Only the geometry is cached.

## The unit: a draw run

A **draw run** is a maximal sequence of consecutive draw commands in the stream, with no other command in
between. It is bounded by any BP, CP or XF write, `LOAD_INDX`, `INVAL_VTX`, an aurora command, or the end of a
`process()` call. A model's display list is typically a few runs; the profile's 70,000 primitives form about
2,100 runs, the same as the number of draws.

The run's outcome is fully determined by:

- its bytes;
- the vertex size of each vertex format it uses (from the VAT and VCD state);
- the cull mode;
- whether its first primitive merges into a draw left open by the previous run.

## Key: content hash, not guest address

| Choice | For | Against |
|---|---|---|
| **Content hash of the run's bytes** (chosen) | Exact by construction: the same bytes give the same geometry, whoever wrote them and wherever they came from. **Needs no invalidation at all**: guest writes, skinning, EFB copies and texture changes cannot make a hit wrong, because the key is the content. Needs nothing from the runtime. | The run is hashed every time it is seen (cost measured below). |
| Guest address + dirty tracking | No hashing. | Aurora does not see addresses (lists arrive inlined), so it would need a new list-boundary marker from the runtime. Every guest write path (CPU stores, `DCStoreRange`, DMA, the runtime's own list patches) must invalidate, and one missed path draws wrong geometry. The runtime's GX worker already has its own scan cache keyed this way, with exactly this burden. |

**Key** = XXH3-128 of the run's bytes, plus a small state word: the vertex sizes of the formats used (or the
VAT/VCD layout key), the cull mode, and "starts a new draw". The run's length also goes in.

**Hash cost**, measured (standalone XXH3 benchmark, `geometry-reuse/hash-bench.cpp` in the shared notes, this machine, warm cache, 2,145 runs and 2.3 MB a frame as
in doc 58):

| Work | Cost |
|---|---|
| XXH3-128 over each run | 0.07 ms per frame |
| Plus the table lookup and insert | about 0.17 ms per frame |
| Today's per-primitive copy pattern (30 bytes at a time) | 0.13 ms per frame |
| The same bytes as one block per run | 0.05 ms per frame |

Real FIFO bytes are not that warm, so the design budgets **0.2-0.35 ms a frame** for the keys. Doc 58's own
repeat counting cost about 1 ms only because it hashed and looked up every primitive (70,000 calls), not every
run.

Finding a run's end needs a header scan: read each primitive's command and count, then skip `count x vertex
size` bytes. That is about 2 loads per primitive and replaces the much heavier per-primitive work on a hit.

## What is cached

Every hit still goes through `push_gx_draw` for the run's first primitive, so pipeline, uniforms, textures,
arrays and frame interpolation's record are made exactly as today. Only the run's remaining per-primitive
work is replaced.

| Level | Stored per key | On a hit | Lifetime |
|---|---|---|---|
| **A. Within the frame** | the run's vertex range and index range in this frame's staging, its vertex and index counts, its interpolation mask (OR of the merged primitives' masks) | open the draw for the first primitive with the cached ranges and totals: no vertex copy, no index build, no per-primitive merge | until the end of the frame (the ranges are offsets into this frame's buffer) |
| **B. Across frames** | a CPU copy of the run's vertex bytes (as staged, culled primitives left out) and index bytes, plus the same counts and mask | one block push each for vertices and indices, then as A | LRU, evicted after about 120 frames unused, capped by bytes |
| not cached | vertex arrays (see below), uniforms, textures, pipelines | made as today | |

**Vertex arrays are left out on purpose.** Their upload costs 0.20 ms a frame (3.3 MB, already one copy per
array). Hashing 3.3 MB by content costs about as much as the copy. Keying them by host pointer would need
exactly the write tracking ruled out above (skinned and animated arrays change between frames). Revisit only if
a later profile shows the array copy growing.

## Invalidation

With content keys there is nothing to invalidate for correctness:

- **Guest writes, texture changes, EFB copies:** cannot change a hit's result, because the result depends only
  on bytes that are part of the key. Textures and arrays are not cached at all.
- **Level A** forgets everything when the frame packet changes (`gfx::current_frame()`), since its ranges
  point into that frame's buffer.
- **Level B** holds bytes, not ranges, so it never goes stale. It is only trimmed for memory.

## Memory budget

- **Level A:** about 2,100 entries of about 64 bytes, under 0.2 MB, cleared every frame.
- **Level B:** the unique geometry of recent frames. Per frame that is about 1/8 of 2.1 MB of vertices plus its
  indices at 8 screens, all of it at 1 screen, and more while a track streams in.
- **Cap:** 24 MB, with least-recently-used eviction. At the cap a miss simply takes today's path.

## Exactness: why the pictures stay identical

1. **Same bytes in, same geometry out.** The vertex bytes on the GPU are the game's raw bytes. On a hit the draw
   reads bytes equal to the ones it would have staged (the same run, staged earlier). The index bytes are a
   function of the primitive types and counts only, and those are inside the hashed bytes. The counts follow
   the same way.
2. **Everything that varies stays live.** Pipeline, uniforms (camera, lights), textures, vertex-array ranges and
   the vertex-start immediates are recorded by the unchanged `push_gx_draw` for every draw, hit or not.
3. **Only draw boundaries can change, and that doesn't change pixels.** A later run must not merge into a draw
   whose ranges were reused: its ranges are not at the end of staging, which the contiguity `CHECK` enforces.
   The guard is that a merge needs the open draw's vertex range to end at the staging head. That can split
   what today is one merged draw into two draws with identical state. WebGPU keeps primitive order within and
   across draws, and both draws see the same depth, blend and stencil state, so the result is the same pixels.
   Visual-Check proves it per step.
4. **Frame interpolation sees the same record.** The first primitive's record is made as today, and the merged
   primitives' matrix-slot masks are cached and applied once. `extend_interpolation_draw` only ORs slots in, so
   one call with the OR equals many calls.
5. **Collisions.** A 128-bit hash makes a false hit (about 2^-128 per pair of runs) far less likely than a
   hardware memory error. The check mode below compares bytes anyway.

## How it fits with index-once (`w/index-once`)

- **What index-once changes.** It notes each merging primitive as a segment and builds the open draw's indices
  in one piece when the run of draw commands ends. It flushes before any non-draw command and when `process()`
  returns. Its flush points are exactly the run boundaries above, so the two designs share the unit.
- **The geometry cache works one level up and leaves index-once's files alone:**
  - On a **hit**, the run never reaches the per-primitive path, so index-once has nothing to do. The hit first
    calls index-once's flush, so anything pending from the previous run is staged before.
  - On a **miss**, the run takes the normal path (index-once on or off). At the run's end the cache records
    the resulting ranges (level A).
  - **Level B** needs the index bytes once: index-once already holds them in its `built` buffer at the flush.
    The cache asks for a copy there through one small hook, to be agreed with that worker. Without index-once
    they are read back from the frame packet, which is ordinary CPU memory.
- **Order:** index-once lands first (small, local, its own check mode). The geometry cache is built on top of
  it, so neither changes the other's code paths.

## Estimated saving (corrected with doc 58's later numbers; measured values in the results section)

Doc 58's first table put index build at 1.93 ms and vertex copy at 0.89 ms; about half of both was the timers'
own cost, and index-once turned out to be worth 0.2 ms, not 1.0-1.5. From the sampler instead: the per-primitive
path (`process`, `draw_prim`, `prepare_idx_buffer`, the staging copies outside the executable) is 2.5-3.0 ms of
the thread's 6.3-6.7, and 84-89% of it repeats inside the frame.

| Part | Today | With level A (estimate) | Measured with the prototype |
|---|---|---|---|
| Per-primitive path (decode and merge, vertex copy, index build) | 2.5-3.0 ms | -2.2 to -2.6 | see below: -2.1 net |
| Keys (header scan, hash, lookup) | - | +0.25 to +0.4 | hash 0.12 ms (55 ns a run), scan and lookup inside `handle_draw_run` 0.40 ms |
| **Net, FIFO processor** | 6.3-6.7 ms | **-1.8 to -2.3 ms** | **-2.13 ms** (6.70 to 4.57) |
| Staging uploaded | 2.1-2.6 MB of vertex bytes a frame | about -1.8 MB | -1.9 to -2.3 MB |

Level B (across frames) would add the first screen's share: about 13% of the primitives, an estimated further
0.2-0.3 ms. Not built.

## Risks

| Risk | What could happen | Guard |
|---|---|---|
| A merge into a reused draw | contiguity `CHECK` fires (crash) | the staging-head guard on merges; check mode counts splits |
| Merge-into-previous runs | a run that continues the open draw needs its indices rebased | not cached in the first steps (step 0 measures how many there are) |
| State missing from the key | a hit with a different vertex size or cull mode gives wrong geometry | the state word, and check mode compares every hit with the normal path |
| Frame interpolation | a wrong slot mask makes interpolated frames wobble | the mask is part of the cached result; the check mode compares interpolation records; a frame-interpolation Visual-Check |
| Index-once interplay | pending indices staged in the wrong order | the hit flushes index-once first; built after index-once lands |
| Memory (level B) | grows while a track streams in | LRU cap, misses fall back to today's path |
| Gains smaller than estimated | the remaining decode (1.7 ms of register writes) is untouched | step 0 measures the hit rate and the key cost before anything changes |

## Step plan

One switch, `AURORA_GEOMETRY_REUSE`, off by default. Every step is checked with Visual-Check (identical to off)
and M8, and timed with `AURORA_RENDER_PROFILE=1`.

| Step | Switch value | What it does | Done when |
|---|---|---|---|
| 0 | `count` | finds runs and hashes them, counts hits per level, single-draw runs, merge-into-previous runs and key cost; changes nothing | the hit rate and key cost are known for 1, 4 and 8 screens |
| 1 | `1` | level A for runs that start a new draw and make one draw, plus the merge guard | identical pictures, FIFO processor time down |
| 1c | `check` | the normal path runs too; each hit's ranges, counts and mask are compared with it (bytes compared in the frame packet), and mismatches are logged | zero mismatches over M8 and a battle |
| 2 | `1` (wider) | runs that make several draws (vertex count over 65,535, line and point primitives in between); merge-into-previous runs only if step 0 shows they matter | as step 1 |
| 3 | `2` | level B across frames, after index-once lands (index bytes from its flush) | identical; first-screen cost down; memory under the cap |
| later | - | vertex arrays by content, or a persistent GPU geometry buffer instead of re-uploading level-B bytes (needs a second vertex binding, a larger change) | only if a new profile asks for it |

Out of scope here: the game thread, the runtime's own display-list scan cache, and the register decode
(1.7 ms), which differs per screen.

## Prototype results: level A, `AURORA_GEOMETRY_REUSE` (Dec 8, 2026)

**What is built** (aurora branch `w/geometry-reuse`, `lib/gx/command_processor.cpp`; off by default; `1` on,
`check` compares; the switch implies index-once). In the decode loop, a draw command starts a *run*: the
consecutive draw commands of the same vertex format, whole triangle-type primitives only, up to 65,535 vertices,
inside the current buffer. If the run's first primitive would merge into the draw before it, or frame
interpolation is recording, or everything is culled, the usual path runs. Otherwise the run's bytes as they stand
in the stream are hashed (XXH3-128, seeded with format and stride; the same identity aurora's texture cache
uses). First time in the frame: the usual path runs, and if it made exactly one draw, that draw's staged vertex
range, index range and counts are remembered. Again in the same frame: one draw is recorded straight from the
remembered ranges, and nothing may merge into it afterwards (a later run starts its own draw). Steps 0, 1 and 1c
of the plan in one; level B and the wider cases are not built.

**Step (a): does it pay?** Sampler on the FIFO processor (no fine timers), three alternating pairs, headless M8:

| | off | on |
|---|---|---|
| FIFO processor, CPU per frame | 6.57 / 6.80 / 6.72 ms (mean **6.70**) | 4.62 / 4.60 / 4.50 ms (mean **4.57**) |
| game thread's wait at the end of the frame (`EndFrameSync`) | 1.16-1.64 ms | **0.04 ms** |
| runtime GX worker busy | 5.0-5.5 ms | 3.9-4.2 ms |
| game busy | 7.9-8.3 ms | 8.0-8.3 ms |

Per frame with the cache on: 2,119 runs (69,900 primitives, 2.28 MB of commands), **1,903 reused (90% of runs,
87% of primitives, 84% of bytes)**, 216 remembered, 74 runs that would merge into the draw before (left to the
usual path), 0 that made more than one draw. Hashing: 2.28 MB a frame, 55 ns a run, 0.12 ms a frame.

**Step (b): check mode.** 9.3 million runs compared over an M8 race (counts, the vertex bytes, the index bytes of
the usual path against the remembered ones): 0 mismatches.

**Step (c).** Visual-Check off vs on: all 7 captures identical. Pre-Playtest-Check M8: PASS on and off. aurora's
`gx_fifo_tests`: 247 of 247 with the cache off, on and in check mode.

**Step (d): worst frames and memory.** The FIFO processor's busy time per frame (`AURORA_RENDER_PROFILE=3`, three
alternating pairs; this timer includes short waits inside processing, so its level is higher than the sampler's):

| 600-frame window | off: mean / 99th percentile / max | on: mean / 99th percentile / max |
|---|---|---|
| loading and countdown (first window) | 4.3 / 11.0-11.8 / 200-269 ms | 3.2 / 7.2-7.6 / 192-220 ms |
| race start (second window) | 8.5 / 9.9-11.0 / 10.2-11.3 ms | 5.5-5.6 / 6.4-6.5 / 6.7-9.0 ms |
| steady race (later windows) | 7.4-7.7 / 8.6-9.8 / 9.2-15.4 ms | 5.1-5.2 / 5.8-6.7 / 6.2-9.0 ms |

So the slowest 1% of frames gain as much as the average (about 3 ms); the load hitches of 200 ms and more are
something else and stay. Memory: the table holds at most 655 entries in a frame, each two ranges and two counts
(about 60 KB in all); no geometry is copied, the entries point into the frame's own staging buffers and are dropped
when the frame ends.

**Limits of the prototype.**
- Not cached: lines and points, runs with a partial trailing primitive, runs over 65,535 vertices, and runs that
  would merge into the draw before them (74 a frame here). (Frame interpolation was a limit of the first
  version; see the second round below.)
- A reused draw is never merged into, so a frame can have a few more draws than today.
- The identity is a 128-bit hash of the bytes, not a byte compare: the same standard as the texture cache.
- The new code has no PGO profile yet; one track, one mode, one PC, headless.

**Next, if this goes on:** the interpolation mask (needed before it can be on for players who use frame
interpolation), a battle and a 12-screen check run, then level B.

## Second round: frame interpolation, battle, other courses, windowed (Dec 8, 2026)

**Frame interpolation.** The cache no longer steps aside while interpolation records. A reused draw is recorded
from the run's first primitive exactly as the usual path does it (that primitive's count, vertices and a range of
its size: interpolation takes the draw's identity and matrix usage from them), then widened to the whole run. The
matrix slots the merged primitives add (their per-vertex matrix indices) are remembered with the entry and
applied in one step; whether the matrix index is a direct attribute is part of the key.

| Check (interpolation at 120, headless M8) | Result |
|---|---|
| check mode over a race | 9.3 million runs compared, 0 mismatches; interpolation recording in every frame |
| Visual-Check, cache off vs on | all 7 captures identical |
| FIFO processor by the sampler, two pairs | 8.20 / 8.15 ms off, 5.90 / 6.07 ms on: **2.2 ms saved** |
| end-of-frame wait (`EndFrameSync`) | 3.2-3.4 ms off, 1.3-1.4 ms on |
| hit rate | 1,904 of 2,121 runs a frame, as without interpolation |

**Other modes and courses** (check mode, whole run, 0 mismatches each):

| Run | Runs compared | Per frame | Reused |
|---|---|---|---|
| Balloon battle, 8 screens (course 0x20) | 5.7 million | 1,099 runs, 47,000 primitives | 963 (88%) |
| Coconut Mall (0x05) | 5.8 million | 1,415 runs, 96,700 primitives | 1,221 (86%) |
| Koopa Cape (0x0F) | 4.7 million | 1,298 runs, 83,900 primitives | 1,053 (81%) |

Pre-Playtest-Check with the cache on: M8, B8 and C8 PASS; M8 PASS with it off. aurora's `gx_fifo_tests`: 247 of
247 with the cache off, on and in check mode. One windowed (not headless) M8 run with the cache on: 60 fps, no
errors or warnings from aurora in the log, 1,895 of 2,112 runs reused a frame.

**How to turn it on.** Environment variable `AURORA_GEOMETRY_REUSE=1` in the game's process (aurora reads it
once, on the first draw). There is no config-file line for it; the default in code stays off.
`AURORA_GEOMETRY_REUSE=check` runs both paths and logs `geometry reuse check: MISMATCH` if they ever differ.

**Found on the way, not part of this change:** with frame interpolation at 240 and 8 screens, a headless M8 race
stops with `ByteBuffer overflow: 25166688 bytes requested, mapped capacity 25165824` (a 24 MB staging buffer).
It happens with the cache off as well, so it is in the base. Interpolation at 120 is fine.

**Still open:** lines and points, runs over 65,535 vertices and runs that would merge into the draw before them
take the usual path; across-frame reuse is not built; no PGO profile for the new code; 12 screens not run.

## Addendum: the black Honeycoupe (backlog B16, Dec 8, 2026)

**Verdict: not the geometry cache and not the texture reuse rule. Reproduced and fixed.** The 1-player vehicle
list's kart pictures are captured once and kept. In menus those small captures were allowed to skip draws whose
shader was still compiling (the F10 setting "Skip draws while shaders compile", on by default). A kart whose
shader was not built yet was captured without its body and wheels and stayed a black silhouette until the
screen was entered again.

| Before (empty shader cache, skipping on) | After the fix, same run |
|---|---|
| *(picture removed from the repo: before, `b16-cold-shader-cache-before.jpg`)* | *(picture removed from the repo: after, `b16-cold-shader-cache-after.jpg`)* |

**Why the first verdict here was wrong.** The first round of this addendum blamed Dry Bowser's stock colours.
The user's screenshot then showed Rosalina, with a flat black Honeycoupe (wheels included). The first round
also could not have hit the bug: headless test boots turn shader skipping off (`main.cpp`, `BootRace::Requested`),
and the test folder had a warm shader cache.

**Repro** (branch `w/honeycoupe`, headless, scripted pad from the title screen: Single Player, Grand Prix,
150cc, Rosalina, vehicle screen; frames saved with `MKW_CAPTURE_FRAMES`):

- A local, uncommitted one-line override kept shader skipping on in the test boot, and the test folder's shader
  caches (`UserData\Cache`, `initial_pipeline_cache.db`) were removed.
- First entry: Offroader, Piranha Prowler and Honeycoupe are black silhouettes and stay black (checked 200
  frames later). The log shows about 300 skipped draws while 92 pipelines are built.
- Second entry in the same run: all twelve are right. That is what the user saw.
- **Geometry cache off: the same three black karts.** So the cache is not involved. Check mode over the warm
  runs: 2,198,147 reused draws compared, 0 mismatches.
- The user's PC had a mostly warm cache, so only one kart's shader was new: hence one black kart, seen once.

**Fix** (`runtime/src/hle/pipeline_popin_log.cpp`): small captures always wait for compiling shaders, in menus
as in races. The menu exception came with the pop-in work, on the belief that menu pictures are redrawn every
frame; the vehicle list's are not. Aurora already waits for a capture's first 8 frames
(`GXFrameBuffer.cpp`, `CopyWarmupFrames`), which did not cover this case. Aurora is unchanged.

- Same cold run with the fix: 0 skipped draws on the vehicle screen, all twelve pictures right.
- Visual-Check against the build before the fix (same settings): 7 of 7 frames identical. M8: PASS.
  (The tested build also carried the inactive test override; the committed code does not.)
- Cost: a hitch the first time a model's shaders are built, with a cold shader cache only. Not measured.
- A narrower fix (wait only on the vehicle list, keep skipping for the big rotating model) would need aurora to
  tell kept captures from per-frame ones.

**Dry Bowser's Honeycoupe** is dark in the game's own art. In every correct run it is a textured black car with
grey wheels, red seats and highlights, unlike the bug's flat silhouette:

*(picture removed from the repo: Dry Bowser's vehicle list, `b16-dry-bowser-honeycoupe.jpg`)*

It was not compared against the raw texture file from the disc.

**The texture reuse rule** (`gx_objects.cpp`, `ValidatedLoad`: an upload is reused while the texture's 32-byte
header is unchanged; new pixels at the same address are noticed only after a cache flush or a disc read) was
the suspect in between. Nine entries with eight different heavy drivers showed no stale texture, and the bug
above explains the report in full, so it was left alone.

**New test switch:** `MKW_CAPTURE_FRAMES=900,960,...` saves those drawn frames (counted from game start) to
`MKW_CAPTURE_DIR` as `frame-000900.bmp`. `MKW_CAPTURE_STEPS` counts race steps, so it cannot capture menus.
Headless notes: booting straight into the 1-player sections (`MKW_BOOT_SECTION=48` or `49`) hangs; boot the
title section (`3F`) and press through with `MKW_EXP_PAD1_SCRIPT`.

## B15: interpolation at 240 overflowed the uniform staging range (fixed Dec 8, 2026)

**Cause.** The overflow above was aurora's per-frame *uniform* range (24 MiB of the mapped staging buffer).
Frame interpolation stages one uniform copy per slot for most draws (3 slots at 240, 1 at 120). Copies were
budgeted against a fixed 2 MiB reserve, so they could fill the range before the frame's own last draws were
recorded; the next own draw then asked for more than the range held and aurora aborted. Cache on or off alike.

**Fix (aurora `w/interp-240`): the range starts at 24 MiB and grows only when a frame needs it.**
- A frame that drops interpolation copies, or uses over 3/4 of the range, asks for more (24 MiB steps, cap
  160 MiB so the whole staging buffer stays under WebGPU's default 256 MiB). Before the next frame aurora drains
  the render worker, waits until every staging buffer is mapped again (then no frame or staging slot is in use),
  and makes the five staging buffers, the GPU uniform buffer and its bind group anew. Bind groups made elsewhere
  from the old buffer are cached by descriptor, so the new buffer gets new ones and the old ones expire. The
  runtime never touches the uniform buffer. Uniforms now sit last in each staging buffer, so the other ranges keep
  fixed offsets.
- The copy budget also keeps free what the last frame's own draws still need, so the frame that runs out loses
  interpolation on its last draws (logged once: `interpolation: uniform staging full`) instead of aborting.
- Log lines (aurora::gfx): `uniform staging grown A -> B MiB before frame N: stall X ms (drain, make, map)`, and
  `staging peak (MiB used of capacity)` for all five ranges whenever a peak grows by 1 MiB, uniforms split into
  own draws and interpolation copies.
- An earlier version of this fix simply set 80 MiB from the start; the conductor turned it down because every
  player, also 1 player without interpolation, would have paid ~336 MiB more.

**Measured (headless, Dec 8-9).**

| Run | Before (24 MiB fixed) | After (grows) |
|---|---|---|
| M8 at 240, cache off | abort, `ByteBuffer overflow` | PASS; grew 24 -> 48 (frame 369) -> 72 (frame 668); peak 39.4 MiB (own 7.04, copies 32.43) |
| M8 at 240, cache on | abort, `ByteBuffer overflow` | PASS, twice: once 24 -> 48 -> 72, once 24 -> 48 only |
| M8, B8 at normal settings | | PASS |
| Visual-Check (before vs after build) | | 7 of 7 identical, twice |
| 1 player (saved settings, and at 240) | uniforms peak 4.0 of 24 MiB | no growth, peak 4.0 of 24; staging buffers 88 MiB x 5 as before |
| 1 player, peak private memory | 1,520 / 1,526 / 1,537 MiB | 1,525 / 1,540 / 1,523 MiB (noise) |

No run at 80 MiB fixed or with growth dropped copies after growing. With the 80 MiB version the exact peak was
40.24 MiB (own 7.20, copies 33.04). Other ranges at that peak: verts 3.0 of 16, indices 2.0 of 8, storage 5.3 of
16, texture upload 12.5 of 24.

**Cost of growing: one stall per step at race start.** Timed: 188 ms (drain 17, making the buffers 171, map 0)
for 24 -> 48; untimed steps took 145-750 ms on a PC busy with other builds. The making part is new buffers of
112-136 MiB x 5 plus the GPU buffer. Players at 240 with 5+ screens see one or two hitches when the first such
race starts, then never again that session. If that is too visible, the next step would be growing to the
expected size in one step (from screen count and slot count), or growing one staging buffer per frame.

**Headroom.** 8 screens at 240 settle at 72 MiB (peak 40). 12 screens at 240 should peak near 60 MiB and settle
at 96. 8 screens at 5 slots (300 Hz and up) about 62 MiB, also 96. 12 screens at 5 slots (~90) would settle at
120. All under the 160 cap. Not run: 12 screens, windowed play at 240.

### B15 v3: size the range while the race loads (Dec 9, 2026)

v2's growth stalls (150-750 ms) fell inside the first seconds of the race. v3 sets the size up front instead:

- **Target.** `(4 + 0.45 x screens + 1.38 x screens x slots) x 1.3` MiB, rounded up to 8 MiB, clamped to
  24..160. Slots = interpolation rate / 60 - 1 (3 at 240, 1 at 120, 0 off). Coefficients from the measured
  peaks: own draws ~4 MiB + 0.45 per screen, copies ~1.38 MiB per screen per slot; 30% margin. 1 screen or no
  interpolation always gives 24 MiB (unchanged). 8 screens at 240: 56 MiB. 12 at 240: 80. 8 at 5 slots: 88. 12
  at 5 slots: 120.
- **When.** The runtime tells aurora the screen count in the existing `Racedata_InitRace` wrapper
  (`runtime/src/hle/eight_view/screens.part.h`, new `aurora_set_view_count`); changing the interpolation setting
  (`aurora_set_frame_interpolation_fps`) also recomputes. The resize runs before the next frame, which during
  race loading is invisible. The range also shrinks back (e.g. to 24 MiB after a 1-player race).
- **Safety net kept.** Growth on demand (now when a frame uses over 7/8 of the range) and dropping interpolation
  on the frame that runs out both stay; neither fired in any v3 run.
- **Logs (aurora::gfx).** `uniform staging: N screens, interpolation F -> T MiB (C MiB now)`, then `uniform
  staging sized for the race A -> B MiB before frame N: stall ...`. After the first interpolated frame of an
  8-screen race: `race frame times, 600 frames from frame X: median, longest, over 20 ms, stalls (20 ms over the
  median); uniform resizes in the window: R`. aurora::gx::interp logs `interpolation at F fps is [not] recording
  (display refresh period ...)` when that changes.
- **Test switch `AURORA_ASSUME_FAST_DISPLAY=1`.** Interpolation only records when the display refreshes faster
  than the game's frames. While the monitor sleeps, SDL reports 60 Hz, and every 240 run after 23:23 on Dec 8
  staged no copies at all (old and new builds alike). The switch keeps recording on for headless checks.

**Measured (headless, Dec 9, with `AURORA_ASSUME_FAST_DISPLAY=1` for the 240 runs).**

| Run | Result |
|---|---|
| M8 at 240, cache off | PASS; 24 -> 56 MiB before frame 356 (stall 116 ms, loading); race: median 33.3 ms, longest 43.0, 0 stalls, 0 resizes; peak 39.4 of 56 (own 7.04, copies 32.43) |
| M8 at 240, cache on | PASS; 24 -> 56 before frame 356 (116 ms); race: median 16.7 ms, longest 33.3, 0 stalls, 0 resizes; peak 27.2 of 56 |
| 1 player, saved settings | uniforms 4.0 of 24; peak private 1,591 (base) vs 1,595 MiB (v3) |
| 1 player at 240 | stays 24 MiB, peak 5.2 (copies 3.65) |
| M8, B8 at normal settings | PASS (stayed 24 MiB) |
| Visual-Check, base 8db4d44 vs v3 | 7 of 7 identical |

The 33 ms median with the cache off is 8 screens of interpolation rendered headless on a 60 Hz path, the same
in every frame; it is load, not a hitch. Not run: 12 screens, windowed play at 240 on an awake 240 Hz monitor.
