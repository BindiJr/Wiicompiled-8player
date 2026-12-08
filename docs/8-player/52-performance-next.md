# 52. Performance: where more headroom can come from (Dec 7, 2026)

A fresh look at everything that could still buy frame time, written after the Dec 7 work: the FIFO pipe
switches (about 0.7 ms of headroom), the game-thread profile (doc 48 on `w/perf-waves`), the native-g3d
no-go (doc 49 on `w/native-g3d`), the float-emulation passes (doc 50 on `w/float-emu` / `w/float-emu2`)
and the draw-replay A/B (doc 33 on `w/replay-loaders`).

## The one fact that shapes everything

The **game thread is the limit**: it runs the game's own code in order, about 9.4 ms of the 16.7 ms frame at
8 screens on the 5900X (busy plus end-of-frame wait). Of that:

| Part | Share | ≈ ms |
|---|---|---|
| 3D models, all screens | 44% | 5.3 |
| Game logic | 18% | 2.1 |
| HUD | 5.6% | 0.7 |
| Effects | 4.4% | 0.5 |
| Sound | ≈4% | 0.5 |
| Frame end | 3% | 0.4 |

Float/paired-single emulation runs through all of it at about 10%. The GPU is mostly idle; the GX worker
(~5-6 ms) and aurora's FIFO processor (~36% of a core) have room. So there are three ways to win: make the
game thread's code cheaper, give it less to do, or split its work across threads.

**The user's rules apply to every idea:** pictures and race behaviour identical (Visual-Check, Test-SimDiff),
and whatever is done to screens 5-8 is done to 1-4. Optimizations take their facts from the code only, never
from stock-game address lists (mod compatibility, doc 51).

## 1. Cheap experiments (hours to a couple of days each) — queued

| # | Idea | Why it might pay | Expected | Risk / catch |
|---|---|---|---|---|
| E1 | **x86-64-v3 build** (MOVBE, BMI2, AVX2), launcher picks v3 or baseline by CPU | Every guest load/store is byte-swapped; MOVBE does load+swap in one instruction, BMI2 helps rotates/masks in translated integer code | A few % across the board (guess) | **No FMA contraction** (`-ffp-contract=off`, check the generated code): fused multiply-add rounds differently from the Wii. Traces must stay identical. Two exes to ship. |
| E2 | **Large pages for guest memory** (MEM1 + MEM2, ~88 MB, 2 MB pages) | Guest accesses scatter across 88 MB; 2 MB pages cut TLB misses by hundreds of times | 2-5% (guess) | Windows needs the "Lock pages in memory" right (one-time setup, the launcher can guide it); falls back to normal pages when absent. |
| E3 | **Function layout by hot path** (symbol ordering file for lld from the sampler/PGO data) | Hot functions packed together: fewer i-cache and i-TLB misses | Small (guess ≤2%) | Build-only change; easy to drop. |

Each needs the identical-trace / Visual-Check / M8 checks and **one quiet night A/B** (Bench-Race now parses
the current log format again, `w/replay-loaders`).

## 2. Make all translated code cheaper (weeks, steady gains)

- **Float emulation, pass 2** (in progress, `w/float-emu2`): "shadow singles", single-precision chains stay
  in float, bit-exact. Paired-single quantized loads/stores (5.6%) next, every GQR type checked at runtime.
- **Guest registers in host registers across calls** (backlog P1, the bigger version): translated functions
  keep the PowerPC register file in a memory block, so values are stored and reloaded around every guest
  call. Keeping them in host registers across calls and inlining small guest functions is likely the largest
  win in this group. Doc 25 saw ~10% host stack spills in one hot function.
- **Constant base registers**: r2/r13 (small-data bases) are fixed for the whole game; folding them as
  constants at translation time removes address arithmetic everywhere. Proven from the code (they are only
  ever set once), not from a stock address list.

## 3. Split the game thread (big projects, the biggest payoff)

- **Draw each screen on its own thread.** At 8 screens the draw phase is 8 nearly independent passes over the
  same world (the 5.3 ms), and 12 cores are mostly idle. With 2-4 draw threads that could drop to about
  1.5-2.5 ms. The hard part: the guest draw code assumes it runs alone (g3d scratch state, the current GX
  state, static buffers). Each draw thread needs its own copy of those guest globals (a thread-local remap of
  specific guest addresses) and its own GX command buffer, merged back in screen order. Our GX layer already
  records commands rather than issuing them, so half the plumbing exists. It's also the route to 12 players.
  **Next step: a design pass only** (which guest globals the draw path writes, measured with a write-watch
  probe over an M8 race; how the per-thread command buffers merge; how the view-matrix rings, doc 40 B9,
  interact).
- **Overlap logic and drawing (pipelining).** Draw frame N from a copy-on-write snapshot of guest memory
  (Windows `FILE_MAP_COPY` views) while frame N+1's logic runs. That roughly halves the critical path, but
  adds one frame (~16 ms) of input latency, so it could only ever be an option, never the default.
- **Sound mixing on its own thread**: ~0.5 ms that has nothing to do with drawing.

## 4. Less work, identical picture

- **Draw replay, round 2**: native replay saves the game thread 0.86 ms, but the GX worker grows by ~1 ms
  (5.2 to 6.2) and the game thread waits for it instead. Find what the worker does extra per replayed draw.
- **Batched view matrices**: every model computes its view matrices once per screen; doing all 8 screens in
  one vectorized pass.
- **Conservative occlusion culling**: skip objects certainly behind track walls, so the picture stays
  identical, applied to all screens equally.

## The safe track (user, Dec 7)

Performance work continues only where it can't hurt stability:
1. **No-risk work**: a regression guard (night benchmark of each candidate build against the last pushed one),
   event-PC checks in the launcher (background CPU hogs, power plan, overlays), measuring the slowest event PC,
   profiling and design studies.
2. **One exact, switchable change in flight at a time**: identical pictures and races, off by default, on in
   playtest builds first, default only after several clean playtests, kill switch kept. First one: the FIFO
   processor hashes only data written since its last hash.
3. **Risky projects stay research** (per-screen draw threads, pipelining the frame end, parallel aurora
   streams) until a real target needs them: 12 players, or an event PC that can't hold 60.

## Caveat found Dec 7: three threads are now balanced

Draw replay round 2 (doc 33 on `w/replay-loaders`, d3d79c0) showed that with the FIFO pipe switches on, the
**game thread, the GX worker and aurora's FIFO processor all finish within ~0.15 ms of each other**. The GX
worker's own work is 4.2-4.9 ms with or without replay; the rest of its "busy" time is waiting in frame end
for the FIFO processor. So **any game-thread saving larger than ~0.15 ms turns into waiting** unless the FIFO
processor also gets faster. Native replay's 0.86 ms vanished this way, and the same applies to the float
passes and to per-screen draw threads.

Consequences for the order below:
- The **FIFO processor is now co-limit** and the next lever: skip the dirty marking when a register or texture
  write repeats the loaded value (replay re-sends whole material state; also useful without replay), then
  look at splitting or pipelining its work.
- Game-thread savings still count on slower PCs where the balance differs, but on the 5900X they need FIFO
  processor savings next to them to show.

## Results (Dec 7)

- **E3, hot-path function order: no win, not kept.** lld already sorts by the PGO call graph (64% of sampled
  game-thread time sits in the first 2 MiB of code). An order file putting 1,845 sampled functions first gave
  game busy 9.98 vs 9.97 ms and busy+wait 10.54 vs 10.55 over 6 clean alternating rounds at 8 screens (spread
  ~0.3 ms). Pictures and race traces identical. The PC wasn't quiet: a software updater and the NVIDIA overlay
  used ~0.8 CPU each all day, which also explains today's numbers running ~0.4 ms above the quiet nights.
  Details: `docs/8-player/52-performance-next-results.md` on `w/perf-cheap` (7bcd9aa).

## Ruled out or parked

- **E2, large pages: parked (user, Dec 7).** Each PC needs the "Lock pages in memory" right, and guest RAM
  relies on 4 KiB protection, so only part of it could use large pages. Kept as a later option (backlog P3b).
- **E1, x86-64-v3: already in the product.** LocalBuild compiles with -march=x86-64-v3 (v2 fallback, startup
  CPU check), MOVBE and BMI in use, `-ffp-contract=off`; the FMAs present are the PowerPC's own fused
  multiply-adds, emulated on purpose.

- Lower detail or half-rate updates on screens 5-8 (the user's equal-screens rule; doc 48).
- Hand-written native rewrites of hot functions (tried twice: Dec 3 loaders, Dec 7 native-g3d; the translated
  code is already PGO-compiled C++).
- The GPU side (not the limit); the PGO retrain (Dec 7, no gain).
- Distance culling on 5-8 stays listed as an option the user dislikes.

## Order

1. Now, after the slow-start count: E1, E2, E3 (one worker, one night A/B each).
2. After the float passes: guest registers across calls.
3. Design pass (no code) for per-screen draw threads.
4. Draw replay round 2 when the worker's extra cost is understood.

The unsolved problem first, as always: the slow-start fix (keep the GX worker under the game thread's cache)
is being counted now (40 starts, `w/replay-loaders`).
