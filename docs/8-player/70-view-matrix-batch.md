# 70. View matrices for all screens in one pass (doc 60 option 8)

Dec 9, 2026. Branch `w/view-matrix-batch`. Switch `MKW_VIEW_MATRIX_BATCH` (1 / check / unset = off).

## Short version

- The brief was: compute every screen's view matrices in one vectorized native pass instead of once per screen
  through the game's code. **That pass is not worth building, and it cannot be exact as briefed.** The matrix
  multiplications are 0.02 ms of the frame; the rest of the game's `CalcView` is a tree walk with per-screen
  inputs that only exist once the screen before has been drawn.
- The largest single cost in the pool is **our own stale-view check** (the hook's native code): 0.2 ms a frame,
  more than doc 60 measured (0.13). About a third of it is walking the same linked lists of models 8 times a frame (1,226 entries a screen in M8); the rest is the per-model check itself.
- What is built: the check walks the model lists **once a frame for all screens** and keeps the list; the other
  screens read only each model's flags. The per-model check is the same code. Result: exact (0 mismatches in check mode, same simulation, same pictures), and the hook gets about **0.06 to 0.1 ms a frame** cheaper by the sampler. A quiet re-run of the game-busy pairs gave a mean of 0.07 ms less, in two of three pairs.

## Where the time goes

One sampled headless M8 race (8 screens, `AURORA_GEOMETRY_REUSE=1`, `MKW_PERF_SAMPLE=1` with the focus option on
the functions below, two 30 s windows that agree within 10%; the PC was not quiet, so treat the numbers as
+-10%). ms per frame at 60 fps:

| Piece | ms/frame |
|---|---|
| `ScnRoot::CalcView` hook, all 8 screens, inclusive | 0.52 |
| ‣ the hook's own native code (the stale-view check, doc 46 B9) | 0.19 to 0.22 |
| ‣ the game's `ScnRoot::CalcView` (USA 0x8006F9B0, all of it in the tree walk 0x8006F240) | 0.31 |
| ‣ ‣ `ScnMdlSimple` CALC_VIEW (USA 0x800710C0), inclusive | 0.24 |
| ‣ ‣ ‣ the per-model kernel (USA 0x80066A00), inclusive | 0.19 |
| ‣ ‣ ‣ ‣ its own code (the per-node loop: billboards, flags, normal matrices) | 0.07 to 0.08 |
| ‣ ‣ ‣ ‣ USA 0x800664E0 | 0.03 to 0.04 |
| ‣ ‣ ‣ ‣ runtime helpers (cache-line and paired-single stores) | 0.03 |
| ‣ ‣ ‣ ‣ **`PSMTXConcatArray` (USA 0x80199D90): view x world for every node** | **0.022** |
| ‣ ‣ ‣ ‣ USA 0x8019A020, `PSMTXConcat` | 0.014, 0.009 |
| ‣ ‣ ‣ a per-model callback (USA 0x800B17D0) | 0.03 |

The matrix products, the part a vectorized pass would replace, are **0.03 ms** (`PSMTXConcatArray` plus the
single concats). They are already compiled to SSE: the translator's paired-single helpers
(`PPC_PsMuls0Inline`, `PPC_PsMadds0Inline`, ... in `runtime/include/isa/ppc_isa_float.h`) work on `__m128d`
pairs, so the translated `PSMTXConcatArray` is close to what a hand-written native one would be. A native version
could save the big-endian loads and stores, perhaps 0.01 ms.

## Why one pass over all screens is not exact for the game's side

`ScnMgr::DrawModelsImpl` (USA 0x8055E228) runs this for each screen, in order:

1. the screen's camera object's virtual at vtable +0x3C (sets the current camera),
2. a list of objects at `ScnMgr`+112, each called at vtable +52 with the screen index,
3. the ModelDirector visibility loops, which switch each model's CALC_VIEW, gather and draw steps on or off
   **for this screen** (ScnObj flags +0xCC),
4. `ScnRoot::CalcView`, which walks the tree and runs CALC_VIEW only for the models step 3 left on,
5. the draws.

and inside CALC_VIEW (`ScnMdlSimple`, USA 0x800710C0):

- the model's view ring moves to its next slot first (`current = (current + 1) % count`, +257/+256), so which
  slot a screen's matrices land in depends on how many screens computed that model before;
- per-model callbacks run before and after (they may read or change the model);
- the kernel is chosen per model (three kernels: USA 0x80066A00, 0x80066D30, 0x800671D0) and calls a billboard
  function through a table per node.

So the inputs of screen N's matrices (which models, which ring slot, what the callbacks did) are only known
after steps 1-3 for screen N, which run after screen N-1 was drawn. A pass at screen 1 that computes all 8
screens would have to predict them and then check the prediction per screen; checking costs about as much as
the 0.03 ms it could save. Replacing the tree walk and the kernel themselves with native code (the other 0.28
ms) is a different and much larger job: three kernels of 600 to 1000 translated lines each, a billboard table,
callbacks into game code, all bit-exact. Estimated gain if all of it were native: 0.1 to 0.15 ms. Not started.

## What is built: the stale-view check's model list, once a frame

The check (`ViewCheckAfterCalcView` in `runtime/src/hle/eight_view/detail_culling.part.h`) runs after every
screen's `CalcView`. For each model the screen draws it compares the model's view matrix with camera x world,
counts view-ring use, and repairs a model that was left with another screen's view. To find the models it
walked both ModelDirector lists (+88, +100) of every race `ScnMgr`, per screen: for each director two
`EGG::ScnMdlEx` pointers, each dereferenced to its `ScnObj`, then the flags. About 26 models are drawn per screen
in M8; the lists hold many more, and the walk is pointer chasing.

With `MKW_VIEW_MATRIX_BATCH=1` the first screen of a frame does the walk once and keeps (director, sub-model,
ScnObj) in a host-side array. Every screen then goes through the array and reads only each ScnObj's flags (which
do change per screen). Everything done per model is the same lambda in both modes, so the result can differ only
if the lists change between two screens of one frame.

`MKW_VIEW_MATRIX_BATCH=check` keeps the old walk per screen as the one that is used, and compares it entry by
entry with the frame's kept list; a screen whose walk differs is counted and logged
(`[view-check] MKW_VIEW_MATRIX_BATCH check: ...`).

The switch does not write guest memory and does not change any matrix: the game's own `CalcView` is untouched.
The only guest writes of the check are its repairs (a CALC_VIEW call for a stale model), which are the same in
both modes.

### Thread safety and the stage-3 crash

The M8 crash of doc 53 stage 3 was in this check: several draw threads ran it at once and its `std::map` of ring
use broke. Stage 3 is parked on `w/stage3-effects`, which carries the fix (a2afac5: one screen at a time behind a
mutex, frame and ring accounting left out on draw threads). This branch is cut from `eight-player-split-screen`,
where there are no draw threads, so that fix is not merged here (it names `AltDispatch::t_drawView`, which does
not exist on this branch). Both change `ViewCheckAfterCalcView`; whoever merges stage 3 later keeps the mutex at
the top of the function and builds the frame's list only on the game thread (inside the existing
`index <= g_lastViewScreen` block). The kept list is one more piece of state that mutex must cover.

## Checks and timing

Build: `w/view-matrix-batch` at 5332cfc, full LocalBuild (base-branch translator), test folder `ViewBatchTest`.
All runs headless M8 unless named, one game at a time, Dec 9 2026 early morning.

| Check | Result |
|---|---|
| Check mode (`MKW_VIEW_MATRIX_BATCH=check`), one 150 s M8 race | 52,800 screen checks, 64,732,800 list entries compared, **0 mismatches**; 0 stale views |
| `Test-SimDiff` with the switch on | PASS: on = off over 2811 ticks (control on = on2) |
| `Visual-Check`, on against an off baseline | all 5 frames identical (max channel difference 0) |
| `Pre-Playtest-Check -Only M8,B8`, switch on | M8 PASS, B8 PASS |
| `Pre-Playtest-Check -Only M8,B8`, switch off | M8 PASS, B8 PASS |

Sampler (`MKW_PERF_SAMPLE_FOCUS` on the hook, ms per second of race; divide by 60 for ms a frame):

| Run | Hook inclusive, off | Hook inclusive, on | Game code inside (`func_8006F9B0`), off / on |
|---|---|---|---|
| 1 | 30.33 | 26.51 | 18.03 / 18.06 |
| 2 | 29.80 | 23.94 | 18.41 / 15.99 |

Run 1 is the clean reading: the game's part is unchanged and the hook's own part drops by 3.8 ms/s, which is
**0.06 ms a frame**. Run 2 shows 0.1 ms, but 0.04 of that is the game's own part moving, which the switch does not
touch, so that is noise. The hook's own code is still about 0.14 ms a frame with the switch on: the per-model
check (flags, view slot, nearest-screen search) is now the larger part.

Game-thread busy, 3 alternating off/on pairs, 80 s each, `AURORA_GEOMETRY_REUSE=1`. **Not a quiet slot:** the
quiet wait gave up after 15 minutes because another worker's build (cmake) was running, so disturbed runs were
kept. Treat these as rough; the minimum of each row is the least disturbed run.

| Config | Busy per run, ms (median frame) | Median | Min |
|---|---|---|---|
| off | 18.05, 12.86, 9.78 | 12.86 | 9.78 |
| on | 16.10, 9.74, 9.54 | 9.74 | 9.54 |

The medians differ by 3 ms, which is the other build, not this change. The pairs need a re-run in a quiet slot
before the switch is judged against the 0.05 ms rule; the sampler number above is the better estimate for now.

### Quiet re-run (Dec 9 2026, 06:10 to 06:28)

Same build, same settings, 3 alternating off/on pairs, 80 s each, only undisturbed runs counted (the tool
threw away and repeated runs that overlapped a build).

| Pair | off, ms | on, ms | on minus off |
|---|---|---|---|
| 1 | 9.75 | 9.58 | -0.17 |
| 2 | 9.78 | 9.63 | -0.15 |
| 3 | 9.46 | 9.56 | +0.10 |
| median | 9.75 | 9.58 | -0.17 |
| mean | 9.66 | 9.59 | -0.07 |

Two of three pairs are faster with the switch on and one is slower; the off runs alone spread over 0.32 ms.
The mean (0.07 ms) agrees with the sampler (0.06 ms), but three pairs do not show it in every pair, so by the
0.05 ms rule (3 or more timed pairs) this is **likely a small win, not yet shown**. More pairs would settle it.

## Not done

- A native tree walk and kernels for `CalcView` (above): the only way to get at the game's 0.31 ms.
- The lights per view (`DrawBeforeCalcView`, `LightSetting::ApplyViewMtx`, 0.19 ms in doc 60): not looked at.
