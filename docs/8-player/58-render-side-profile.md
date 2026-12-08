# 58. Where the render side spends a frame (profile, Dec 8, 2026)

Measurement only: nothing in the game changed. Question: aurora's graphics processing takes 6-7 ms per frame at
8 screens; where does it go, can it get faster, and by which route?

## Short answer

- The render side is two threads. The **FIFO processor** (decodes the GX command stream into draws) uses
  **6.3 ms of CPU per frame**; the **render worker** (replays the draws into Dawn and submits) uses **3.3 ms**.
  The FIFO processor is the one to work on.
- Almost half of the FIFO processor's time (3.0 of 6.3 ms) is copying vertex bytes and building index buffers,
  one tiny primitive at a time: **70,000 primitives a frame**, 30 bytes each on average, merged into 2,100 draws.
- **Nearly all of it is repeated work.** Within one frame, 89% of the draws' vertex streams and 90% of the vertex
  arrays are byte-identical to something already staged that frame (the same model on another screen). Against
  the frame before, 96% of the draws and 100% of the arrays repeat.
- Aurora has no display-list cache: every list is decoded again for every screen, every frame.
- Best route: **reuse across screens and frames** (cache a display list's decoded geometry). Estimated saving
  2.5-3 ms of the 6.3. Parallel streams (stage 5) cut the same stage's wall time by about 4 ms but save no CPU and
  are a much larger change. A direct D3D12/Vulkan path is aimed at the smaller thread and ranks last.

## How it was measured

- Build `RenderProfileTest`: `eight-player-split-screen` tip (`3d620c3`, aurora `dc7921e`) plus the profiling
  switch below, built as MergePlay is (thin LTO, PGO, pipe switches at their defaults: `AURORA_PIPE_FRONT` and
  `AURORA_PIPE_INCREMENTAL` on, `AURORA_PIPE_IDENT` off). Headless M8 race (4 local players, 8 screens, Luigi
  Circuit, 60 fps), 60 s, steady-state windows of 600 frames.
- `AURORA_RENDER_PROFILE` (new, off by default; aurora branch `w/render-profile`, `lib/render_profile.hpp`):
  `1` = exclusive time per category on both threads plus per-frame counters, logged every 600 frames;
  `2` = also hashes every staged vertex array and every draw's vertex stream to count repeats inside the frame
  and against the frame before (that hashing costs about 1 ms a frame and is counted apart).
  The two per-primitive timers are taken for 1 primitive in 16 and scaled, since timing all 70,000 would be a
  tenth of the thread.
- Cross-check: the runtime's sampler (`MKW_PERF_SAMPLE=1`, `MKW_PERF_SAMPLE_THREAD`) on each thread with the profile
  off. It gives 6.33 ms of CPU for the FIFO processor (timers: 6.30) and 3.07 ms for the render worker (timers:
  3.29), so the timers' own cost is small.

## The frame, by thread

| Thread | CPU per frame | Waiting |
|---|---|---|
| game thread (for scale) | 7.9 ms busy | |
| runtime GX worker (for scale) | 4.5-5.1 ms busy | |
| **aurora FIFO processor** | **6.3 ms** | 10.4 ms idle, waiting for commands |
| **aurora render worker** | **3.3 ms** | 10.3 ms idle on its queue, 3.1 ms waiting for the present time |

The stages overlap as a pipeline, so the frame is not their sum: the game thread waits 1.1 ms for the chain at the
end of the frame (`EndFrameSync`). At 8 screens the render side is not what limits the frame today; it becomes the
limit as soon as the game thread gets shorter (draw threads) or at 12 screens.

## FIFO processor: 6.3 ms

*Correction (see the last section): the index build and vertex copy rows are about half timer overhead, and
the decode row is larger by the same amount. The total and the per-draw rows hold.*

| Part | ms per frame | Share | What it is |
|---|---|---|---|
| Command decode and register state | 1.70 | 27% | the decode loop and the BP/XF/CP register handlers: 58,000 BP writes, 16,500 CP writes and 18,100 XF loads (77,700 words) a frame, 3.4 MB of commands |
| Index build | 1.93 | 31% | index buffers for strips, fans and quads, appended per primitive when it merges into the open draw (68,300 merges a frame) |
| Vertex copy | 0.89 | 14% | raw vertex bytes into the staging buffer, per primitive (2.1 MB a frame) |
| Vertex array upload | 0.20 | 3% | indexed arrays into the storage buffer: 4,150 pushes, 3.3 MB a frame |
| **Vertex and index work together** | **3.02** | **48%** | |
| Pipeline config and lookup | 0.48 | 8% | 2,114 draws: 444 keep the pipeline, 87 rebuild the same config, 1,583 go to the front table |
| Render target layout | 0.04 | 1% | |
| Uniform block | 0.50 | 8% | 2,114 blocks of 2.5 KB: 5.4 MB a frame |
| Texture work | 0.27 | 4% | texture cache lookups and hashing for 927 bind rebuilds |
| Bind groups | 0.14 | 2% | |
| Rest of recording a draw | 0.15 | 2% | |

No conversion happens on the CPU: vertices go to the GPU as the game's raw bytes and the shader decodes them. The
"vertex work" is copying and index generation only, and it is expensive because of the primitive count, not the
byte count. The sampler's leaf view says the same: `process` 1.20 ms, `draw_prim` 0.99, `push_gx_draw` 0.68,
`prepare_idx_buffer` 0.44, `fill_uniform` 0.39, and 1.4 ms outside the executable (the C runtime's memcpy into the
staging buffers: 10.8 MB of vertex, array and uniform bytes a frame).

## Render worker: 3.3 ms

| Part | ms per frame | What it is |
|---|---|---|
| Encode | 1.16 | the recorded draws replayed into Dawn's pass encoders: 18 passes, 2,114 draws |
| Finish and submit | 1.39 | `CommandEncoder::Finish` and `Queue::Submit`: Dawn turns its command list into D3D12 |
| End of frame | 0.47 | unmap and remap of the staging buffers, callbacks |
| Present | 0.27 | |
| Waits | 13.4 | queue empty 10.3, waiting for the present time 3.1 |

The sampler puts 2.7 of the 3.1 ms inside Dawn and the driver and 0.4 ms in aurora's own code (`encode_draw` 0.20,
`get_pipeline` 0.13).

## How much is repeated

| Per frame | Total | Already staged this frame | Also staged the frame before |
|---|---|---|---|
| Draws (vertex streams) | 2,114 draws, 2.11 MB | 1,888 draws (89%), 1.78 MB (84%) | 2,037 draws (96%), 2.10 MB (99.6%) |
| Vertex arrays | 4,150 pushes, 3.26 MB | 3,750 pushes (90%), 2.80 MB (86%) | 4,150 pushes (100%), 3.26 MB (100%) |

With 8 screens drawing the same world, 7 of 8 would be the ceiling (87.5%); the measured 84-90% is that ceiling.
What differs per screen is the uniform block (camera matrices), not the geometry.

**Aurora's display-list cache saves nothing because there is none.** A display list arrives as raw bytes and
goes through the same decode, copy and index build as immediate drawing, every time. The runtime's GX worker has a
scan cache of its own in front of aurora (index bounds per list); it is not part of the render side and was not
measured here.

## Options, ranked

| # | Option | What it saves | Estimate | Cost and risk |
|---|---|---|---|---|
| 1 | **Reuse decoded geometry across screens and frames.** Cache, per display list and vertex layout, the merged vertex bytes and the finished index buffer; a repeat inside the frame points its draw at the ranges already staged, a repeat from an earlier frame copies two blocks instead of walking the primitives. The same for vertex arrays (keep the staged range per array content for the frame). | most of index build, vertex copy and array upload for 84-90% of the geometry, the per-primitive share of decode, and about 4.5 MB a frame of staging upload | **2.5-3.0 ms of the 6.3** (2.4 from the vertex and index rows at 87%, the rest from decode) | medium: one file (`command_processor.cpp`) plus a list-boundary marker from `GXCallDisplayList`; must stay byte-exact with frame interpolation, which reads the vertex stream; check mode like the pipe switches |
| 2 | **Build the index buffer once per draw** instead of appending per merged primitive (write the pattern straight into staging when the draw closes). | most of index build for the geometry option 1 does not cover; all of it if option 1 is not done | 1.0-1.5 ms alone; about 0.2 ms on top of option 1 | small, local; a good first step that option 1 can build on |
| 3 | **Per-screen parallel streams (stage 5).** One FIFO processor per screen (or per pair), merged in order. | no CPU; the stage's wall time | 6.3 ms down to about 2 ms with 4 streams, before merge cost | large: the GX state, the draw cache and the recorder are process-wide; staging buffers and pass assembly per stream. Worth it only once the render side limits the frame, and option 1 shrinks what there is to split |
| 4 | **Split the uniform block** into the part that changes per draw and the part a material keeps. | part of uniform build and 3-4 MB a frame of upload | 0.2-0.3 ms | medium: shader layout change, every pipeline affected |
| 5 | **Direct D3D12/Vulkan for the hot path** (bypass Dawn for encode and submit). | part of encode and of Finish/Submit | at most 1.2-1.5 ms, on the thread that has 13 ms of slack | very large, per-backend, loses Dawn's portability; not justified by these numbers |

*Option 2 was built and measured: 0.2 ms (last section).* Recommended order as first written: 2, then 1. Together they take the FIFO processor from 6.3 ms to roughly 3.3-3.8 ms, which also
halves what stage 5 would have to parallelise. Option 5 should stay off the list unless a later profile shows the
render worker on the critical path.

## Limits of this profile

- One track, one mode (M8 race, Luigi Circuit), one machine (Ryzen 5900X, D3D12), headless. Battle and the
  heavier tracks will move the numbers, not the shape.
- The race's first seconds are heavier (decode up to 4 ms while the track streams in); the tables use the steady
  windows.
- The 1.4 ms the FIFO processor spends outside the executable is attributed to memcpy by size, not by symbol:
  the sampler does not name other modules.
- The estimates for the options are arithmetic on these measurements, not experiments.

## Files

- aurora branch `w/render-profile`: `lib/render_profile.hpp` (new), scopes and counters in
  `lib/gx/command_processor.cpp`, `lib/gx/fifo.cpp`, `lib/gfx/render_worker.cpp`, `lib/gfx/frame.cpp`,
  `lib/gfx/recording.cpp`, `lib/aurora.cpp`. Off unless `AURORA_RENDER_PROFILE` is set.
- Logs and the symbolizer script: the worker's scratch folder (`stage1\rp-prof1.log`, `rp-prof2.log`,
  `rp2-fifo.log`, `rp2-render.log`, `render\sym.py`).

## Option 2 tried: `AURORA_INDEX_ONCE` (Dec 8, 2026). Exact, but worth 0.2 ms, not 1.0-1.5

**What it does** (aurora branch `w/index-once`, `lib/gx/command_processor.cpp`; off by default; `1` on, `check`
compares): a primitive that merges into the open draw is noted as a segment (type, first vertex, count) instead
of building and staging its indices on the spot. The draw's indices are built and staged in one piece when the
run of draw commands ends: before any other command is handled, before a draw that does not merge, and when
`process()` returns. Nothing else stages indices or reads the open draw in between, so the index bytes, their
place in the staging buffer and the draw's ranges are the ones the per-primitive path produces.

**Checks** (build `IndexOnceTest`: tip `7678915` plus the change, thin LTO and PGO):

- `check` mode over an M8 race: 6.6 million draws, 0 mismatches.
- Visual-Check, switch off vs `AURORA_INDEX_ONCE=1`: all 7 captures identical.
- Pre-Playtest-Check M8: PASS with the switch on and off.
- aurora's `gx_fifo_tests`: 247 of 247 pass with the switch off, on and in check mode.

**Timing** (headless M8, three alternating pairs, last steady window of each run, `AURORA_RENDER_PROFILE=1`):

| | off | on |
|---|---|---|
| FIFO processor, total | 6.47 ms (6.47-6.48) | **6.25 ms** (6.21-6.29) |
| index work as the profile reports it | 2.03 (per primitive, sampled) | 1.39 (per primitive, sampled) + 0.61 (per draw, timed in full) |

The sampler without timers (two pairs) puts the FIFO processor at 6.65-6.75 ms off and 6.38-6.67 ms on. So the
saving is real and repeatable but small: **about 0.2 ms a frame, 3.5% of the thread**. What goes away is the
per-primitive call into the staging buffer (the time outside the executable drops from 8.5% to 6% of the thread);
building the indices themselves costs the same either way.

**Why the estimate was wrong, and what it changes above.** The profile timed the per-primitive steps for 1
primitive in 16 and scaled up. Each of those steps takes about 20 ns, and so does the pair of timestamp reads
around it, so the "index build 1.93 ms" and "vertex copy 0.89 ms" rows were about half timer. The per-draw flush,
timed in full, is the honest figure for index building: **0.6 ms**. Two more facts the counters show now: only
77 KB of indices are staged per frame (about 38,000 indices for 68,000 merged primitives), because most merged
primitives are plain triangle lists that need no indices at all. The thread's total and the rows timed per draw
(pipeline, uniform, textures, bind groups) were not affected; the missing time belongs to "command decode and
register state", which is therefore larger than its row says. The sampler's leaf view is the better guide for
the per-primitive path: `process` 1.0-1.2 ms, `draw_prim` 0.75-1.2 ms, `prepare_idx_buffer` 0.45 ms.

**What it means for the options.** Option 2 is done and is not worth turning on by itself. The repeat counts are
unaffected by the timer problem (they are counts, not times), so option 1 still stands, and its saving is better
stated from the sampler: the per-primitive path (`process`, `draw_prim`, `prepare_idx_buffer`, the staging copies)
is 2.5-3.0 ms of the thread, and 84-89% of it repeats inside the frame, which gives **about 2.2-2.6 ms** if a
repeated display list costs almost nothing. That number should be confirmed with a prototype's own check mode
before more is built on it.

## Option 1 tried as a prototype: it pays (Dec 8, 2026)

`AURORA_GEOMETRY_REUSE` (aurora branch `w/geometry-reuse`, off by default): within-frame reuse of staged geometry.
FIFO processor 6.70 ms to 4.57 ms a frame by the sampler over three pairs, 90% of runs reused, check mode 0
mismatches, Visual-Check identical. Details in [59](59-geometry-reuse.md).
