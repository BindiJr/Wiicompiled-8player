# 48. Performance plan: the next savings for 8 screens

Part of the [8-player research notes](README.md). Written Dec 6, 2026 (evening) by the perf-plan worker
(`w/perf-waves`). Research and measurement only: no game or render code changed. Earlier attempts are listed in
[36](36-performance-attempts.md); this page measures where a frame goes **now**, ranks what is left, and ends with
three ready-to-assign worker briefs.

Machine: Ryzen 9 5900X, RTX 4070 SUPER, 240 Hz display. Build: the conductor's `CommitCheck` folder (PGO + thin
LTO, ~`1de5bcb`, the code of `ed2be03` but for the D7 pass and the C4 aurora fixes), copied to
`Programs\WiiCompiled\PerfPlan`. Unless noted: M8 headless race (`MKW_BOOT_SECTION=23`, `--race-players=4
--race-cpu`, pads 5-8 CPU-driven, 8 screens, native 60 fps, Luigi Circuit), `MKW_PERF_STATS=2`, the first
race window dropped.

## Where a frame goes now (8 screens, Dec 6)

Measured with `Launcher\Bench-Race.ps1 -MeasureLog <console.log>` (new this round: it reads the current
`MKW_PERF_STATS=2` lines; 240-frame windows with at least 1,000 draws, first window dropped). All times are ms per
frame, averages over the race windows.

| Run (log) | Windows | Game busy | p95 | EndFrameSync wait | VI idle | GX worker busy | of it frame end | Render worker | fps | Draws |
|---|---|---|---|---|---|---|---|---|---|---|
| Default, run A (`pid53432`) | 19 | 10.19 | 13.74 | 0.99 | 5.83 | 5.93 | 1.02 | 8.43 | 58.9 | 2,290 |
| Default, run B (`pid52392`) | 20 | 8.76 | 10.26 | 1.06 | 6.77 | 5.38 | 1.08 | 7.16 | 60.0 | 2,283 |
| Spectated racers low detail (`MKW_EIGHT_VIEW_SPECTATOR_DETAIL=0`, `pid52632`, right after B) | 20 | 9.33 | 11.21 | 0.81 | 6.42 | 5.35 | 0.82 | 8.00 | 60.0 | 2,273 |
| *(excluded: `pid21904`, PC busy)* | 16 | 17.06 | 20.78 | 1.05 | 3.15 | 8.49 | 1.15 | 10.53 | 47.9 | 2,305 |

Thread CPU time (the `cpu ms/frame` line) follows busy: game 8.8–10.3, GX worker 6.1–6.9.

**What it says:**

- **The game thread is the limit.** Critical path = busy + EndFrameSync ≈ **9.5 + 1.0 ≈ 10.5 ms** of 16.7; about
  6 ms is idle at native 60 on this PC. Everything below is headroom for slower PCs (the TV PC), busy PCs and
  12 players, not for 8 screens on the 5900X.
- **EndFrameSync is ~1 ms on a calm PC**, not the ~2 ms of an earlier run here while other programs ran. It equals the
  GX worker's frame end, i.e. the aurora FIFO processor's backlog at the join (doc 33's 0.55 ms `fifo::drain()` plus
  what's queued). Even removing it entirely is worth at most ~1 ms.
- **Spectated-racer detail costs nothing measurable** (9.33 vs 8.76–10.19, inside the noise of two default runs), which
  agrees with the Dec 2 ablation in [36](36-performance-attempts.md). Dropped as a lead.
- **Run-to-run noise is large** (busy 8.76 vs 10.19 for the same build). Any lead under ~0.5 ms needs a night A/B
  with `Bench-Race.ps1`'s quiet-machine check, alternating configs.

**Not measured this round:** the planned quiet A/B and the sampler runs (FIFO processor and game thread) waited 90
minutes for a quiet PC and never started: a game was running. They are on the night list at the end. The FIFO
processor profile used below is doc 33's (Dec 4): `fifo::process` 1.23, `draw_prim` 1.01, `handle_draw_unmerged`
0.86, XXH3 0.60, `build_uniform` 0.21, `build_shader_info` 0.11 ms, ~6.5 ms per frame in all. Game-thread split
from [17](17-performance.md)/[32](32-draw-replay-study.md): drawing ~6.7 ms of busy, of which model drawing 2.81
(repeats for other screens 1.99) and the HUD ~0.8.

## How a frame is put together (what limits it)

Four threads hand a frame down a chain ([33](33-draw-replay.md), "The chain behind the game thread"):

1. **game thread**: translated game code; records GX calls;
2. **GX worker**: turns them into aurora GX calls (aurora's command stream);
3. **aurora FIFO processor** (aurora's command processor): turns the stream into recorded draws, pipeline lookups;
4. **aurora render worker**: encodes and presents on its own.

At the end of every frame the game thread **joins** the GX worker (`EndAuroraFrame`, the `EndFrameSync` wait), and
the GX worker's frame end (`aurora_end_frame_gx`) blocks in `gx::fifo::drain()` until the FIFO processor has caught
up. The drain still reads guest memory (display lists, vertex arrays, textures), which is why the join exists.
So the game thread's critical path is **busy + EndFrameSync**; `VI` is idle (pacing to the retrace) and is the
headroom. A saving counts as frame headroom only if it shortens one of those two.

## The leads, ranked

Ranked by expected **critical-path** ms (game busy + EndFrameSync) against effort and risk. "Exact" means the
picture and traces must stay identical (checked with `Visual-Check.ps1`); "visual" changes what players see and
needs the user's OK. Estimates are guesses unless the source column says measured.

**Rule: every screen is treated the same (the user, Dec 7).** A saving that changes what players see, or how often
something updates, must apply to all screens equally. Nothing applies to screens 5–8 only. In the user's words: "if
we do something to the bottom also needs to be done to the top." Leads 3 and 4 below break this rule as written.

| # | Lead | Source | Expected saving | Effort | Risk | What confirms it |
|---|---|---|---|---|---|---|
| 1 | **aurora FIFO processor: turn on `AURORA_PIPE_INCREMENTAL` + `AURORA_PIPE_FRONT` by default, then KZ2-03** (pipeline identity from per-block versions) | aurora 1a15477 counters (pipeline work per draw 2,320–2,410 → 1,030–1,080 cycles); draw-replay session | FIFO thread 0.3–0.6 + 0.1–0.3; critical path up to ~0.5 (EndFrameSync is ~1) | S then M | Low: both are exact with `check` modes | Tonight's recheck (off / part 1 / both); then `Bench-Race` EndFrameSync and GX frame end down, `check` mode 0 mismatches |
| 2 | **PGO retrain** | `runtime/pgo/mkwii-ntsc-u.json` trained Dec 3 from ba1b836; 49 runtime/aurora commits since, edited functions lost their profile | 0.2–0.5 across game, GX worker and FIFO threads | S (a night run of `Train-Pgo.ps1`) | Low | Night A/B: old profile vs new, same commit |
| 3 | **Half-rate work for screens 5–8** (spectator shadows, minimap, effect updates every other frame) | [25](25-performance-roadmap.md) 3a, [28](28-wild-performance-ideas.md) G5 | 0.5–1.5 guessed; spectator culling itself is only 0.045 (measured), light maps ~0.1 (measured), so it rests on shadows/effects | M | **User dislikes: makes screens 5–8 worse than 1–4.** Only an all-screens version could be considered | Done as a study (`w/half-rate`): no piece on screens 5–8 costs 0.2 ms or more, so there is nothing to save |
| 4 | Distance culling on screens 5–8 | [28](28-wild-performance-ideas.md) B3 | 0.5–1.5 guessed | M | **User dislikes: makes screens 5–8 worse than 1–4.** Kept as an option only; only a version for all screens equally could be considered | Draw count and busy A/B with a distance switch |
| 5 | Pipelined frame end (copy what `fifo::drain()` reads, let the next frame start) | [33](33-draw-replay.md) | ≤ ~1 (all of EndFrameSync), less once lead 1 lands | L | High: guest-memory races | Only worth it if EndFrameSync stays ≥1 ms after lead 1 |
| 6 | Repeated register writes filtered in aurora | draw-replay session | ≤0.3 ceiling | S–M | Low | FIFO sampler; the runtime version was rejected ([36](36-performance-attempts.md)) |
| 7 | Native camera-dependent texture-matrix loaders (makes draw replay pay) | [33](33-draw-replay.md) | 0.15–0.2 alone; with replay v2 maybe 0.5 | M | Low (exact) | Draw-replay session's call; it owns this |
| 8 | HUD shared parts drawn once | [32](32-draw-replay-study.md) | ≤0.8 ceiling | L | Medium | No exact design yet |
| 9 | Native leaf functions (matrix kernels, frustum tests) | [28](28-wild-performance-ideas.md) idea 10 | 0.1–0.3 each | S each | Low | Sampler self-time list; the native loaders of Dec 3 gave nothing, so check first |
| 10 | Native g3d material path / translator G3 | [25](25-performance-roadmap.md), [33](33-draw-replay.md) | 1.2–1.5 game + ~1 worker ceiling | weeks | High | Not this round |
| 11 | Core placement `group` mode | draw-replay session | ? (flat is the measured winner; ranked costs ~3 ms when it splits the chain over the two cache groups) | — | — | Tonight's recheck; owned by the draw-replay session |

**Closed, don't rank again:** spectated-racer detail (measured twice, nothing), GXGetVtx sync (~0), staging buffer
count (FrameSlot 0.07), per-frame allocations (tiny), the sound prefetch, game-thread `OnFifoWrite` (at its floor),
draw replay v1/v2 as they stand (no net gain), light maps once per frame (~0.1).

## Game-thread profile (Dec 7)

**How it was measured:**
- **Races:** M8 headless races on `PgoOld`: the `eight-player-split-screen` head 2886e00 with the shipping (Dec 3) profile.
- **Sampler:** `MKW_PERF_SAMPLE=1` at 1,000 Hz with a 30 s window; the game thread registers itself, so no
  `_THREAD` switch is needed.
- **Names** come from `projects/mkwii-ntsc-u/MAP.txt`.
- **Runs used:** the tables average run 1 (one window) and run 2 (two windows), about 58,000 samples.
- **Run 3 was dropped from the averages.** Its shares agreed, but the user's game (Muck) used about 3 CPUs during
  it. It was used only for the focus splits.

**How loaded the PC was** (other programs' CPU during each sample window):
- run 1: 144% of a CPU, including another test game (41%) and a build (13%);
- run 2: 141%, mostly the Claude app (79%);
- run 3: 404%, with Muck 325%.

**Why shares, not ms:** sampling slows the game thread. Busy was 11.5 and 15.6 ms with the sampler against ~8.4
without it, and run 2 fell to 54 fps. So the tables give each function's **share of game-thread samples**, and the
ms figures are scaled. About **79% of samples are work**: busy plus the end-of-frame wait, ≈9.4 ms unsampled. The
other ~20% is host idle, which shows on the guest sound thread's stack inside
`SelectThread`/`OSReceiveMessage`. So **1% ≈ 0.12 ms per frame**.

### Where the frame goes (grouped, inclusive)

| Group | Share | ≈ ms/frame | Notes |
|---|---|---|---|
| **Drawing** (`EGG::SceneManager::draw`) | 50.2% | 6.0 | |
| ‣ 3D models (`RendererRaceModels::Draw`, all screens) | 43.9% | 5.3 | doc 32: repeats for other screens ≈ 2 ms of this |
| ‣ ‣ opaque (`ScnRoot::DrawOpa`) | 28.2% | 3.4 | per-shape draw loop `func_80064F30` 24.3%; `LoadMaterial` 11.1% |
| ‣ ‣ translucent (`ScnRoot::DrawXlu`) | 7.3% | 0.9 | includes effects drawn as scene procs |
| ‣ ‣ scene procs (`ScnRoot::G3dProc`) | 6.6% | 0.8 | |
| ‣ effects (`nw4r::ef::EffectSystem::Draw`, inside the above) | 4.4% | 0.5 | stripes/trails `DrawTubeSegment`, billboards |
| ‣ HUD (`Section::Draw`; `ControlGroup::Draw` 5.3%) | 5.6% | 0.7 | doc 32 said ~0.8 |
| ‣ frame end (`EGG::AsyncDisplay::endRender`, `GXCopyDisp`) | 3.0% | 0.4 | includes the join's wait |
| **Game logic** (`EGG::SceneManager::calc`) | 17.9% | 2.1 | |
| ‣ race (`RaceScene::OnCalc`; `Kart::Manager::Update` 4.9%) | 8.6% | 1.0 | karts, collision (`KCLController`), items |
| ‣ scene graph (`ScnMgr::CalcAll`; `UpdateScnRoot` 5.8%) | 6.2% | 0.7 | world matrices, view calc, per-screen culling |
| **Sound frame** (`SoundThread::FrameProcess` minus its message wait) | ≈4% | ≈0.5 | voices, sequence tracks, mutexes |
| Runtime code under all of the above (GX recording, hooks) | ≈20% of leaves | ≈2.4 | already spread across the rows above |

### Top 30 by self time (innermost named function; mean of 3 windows)

| # | Share | Function |
|---|---|---|
| 1 | 5.87% | `func_800637D0` (unnamed g3d, next to the `G3DState` loaders; inclusive 7.9%) |
| 2 | 3.37% | `func_80063620` (unnamed g3d, same area) |
| 3 | 1.77% | `nw4r::g3d::G3DState::LoadResMatChan` |
| 4 | 1.73% | `func_80064F30` (g3d per-shape draw loop, inclusive 24.3%) |
| 5 | 1.30% | `ScnRoot::CalcView` (hook) |
| 6 | 1.27% | `nw4r::snd::detail::VoiceManager::NotifyVoiceUpdate` |
| 7 | 1.13% | `G3DState::LoadResTexSrt` |
| 8 | 1.13% | `GXCallDisplayList` (hook) |
| 9 | 1.00% | `PSMTXConcat` |
| 10 | 1.00% | `G3DState::LoadResMatTevColor` |
| 11 | 0.93% | `nw4r::snd::detail::SeqTrack::UpdateChannelParam` |
| 12 | 0.83% | `nw4r::g3d::DrawResMdlLoop` |
| 13 | 0.83% | `G3DState::LoadResMatPix` |
| 14 | 0.83% | `G3DState::LoadResMatTexCoordGen` |
| 15 | 0.80% | `GXLoadPosMtxIndx` (hook) |
| 16 | 0.80% | `nw4r::ef::DrawStripeStrategy::DrawTubeSegment` |
| 17 | 0.73% | `nw4r::g3d::ScnGroup::DefG3dProcScnGroup` |
| 18 | 0.73% | `func_80066A00` (unnamed g3d) |
| 19 | 0.70% | `nw4r::snd::detail::Voice::CalcMixParam` |
| 20 | 0.70% | `ControlGroup::Draw` (hook) |
| 21 | 0.70% | `nw4r::g3d::detail::LoadMaterial` |
| 22 | 0.67% | `nw4r::g3d::LightSetting::ApplyViewMtx` |
| 23 | 0.67% | `GXLoadTexMtxImm` (hook) |
| 24 | 0.63% | `ScnMgr::DrawModelsImpl` |
| 25 | 0.60% | `OSUnlockMutex` (hook) |
| 26 | 0.57% | `OSLockMutex` (hook) |
| 27 | 0.57% | `G3DState::LoadResTev` |
| 28 | 0.53% | `nw4r::ef::DrawBillboardStrategy::DrawNormalBillboard` |
| 29 | 0.53% | `GXLoadTexObj` (hook) |
| 30 | 0.47% | `func_800681B0` (unnamed g3d) |

The self list is flat:
- No function outside g3d's two unnamed helpers passes 2%.
- The `G3DState::LoadResMat*` loaders together are ~7.5% (≈0.9 ms), and `func_800637D0` + `func_80063620` another
  ~9% (≈1.1 ms).
- That is what drawing a model costs per screen, mostly GX output. The native loaders of Dec 3 matched it exactly
  and gained nothing ([36](36-performance-attempts.md)).

### What it changes in the ranking (equal-screens rule applied)

The game thread spends **≈5.3 of its ≈9.4 ms drawing 3D models**, at about the same cost per screen. Everything else
is small: game logic 2.1 ms, HUD 0.7, effects 0.5, sound 0.5. Re-ranked leads 2–10:

| New # | Lead (old #) | Pool it can reach (measured above) | Verdict |
|---|---|---|---|
| 1 | Native g3d material/shape path (10) | opaque draw 3.4 + translucent 0.9; material loads ≈2 ms | The only lead aimed at the biggest pool. The Dec 3 native loaders show that faster logic alone gains nothing; it pays only if it sets aurora state directly and skips the GX output. Weeks of work, all screens alike |
| 2 | Draw replay + native texture-matrix loaders (7) | repeats ≈2 ms of the 5.3 | Same pool from the replay side; owned by the draw-replay session, parked until the texture-matrix loaders exist |
| 3 | HUD shared parts drawn once (8) | 0.7 ms | Ceiling now measured lower (0.7, not 0.8); no exact design yet |
| 4 | Native leaf functions (9) | `PSMTXConcat`, `CalcView`, `ApplyViewMtx`, `VEC3TransformNormal`: ≈3.4% ≈ 0.4 ms | Small; only worth it if a native version is ≥2× faster (check one first) |
| 5 | Sound frame (new) | ≈0.5 ms | Native voice already shipped; the rest is spread thin. Low priority |
| 6 | Distance culling (4) | part of 5.3 ms | **User dislikes** as a 5–8-only change; an all-screens version changes screens 1–4 too, so it's an option only |
| — | Half-rate on 5–8 (3) | — | **Withdrawn** (equal-screens rule; nothing ≥0.2 ms found) |
| — | PGO retrain (2) | — | **Measured Dec 7: no gain** (idle −0.2 ms with the new profile); the Dec 3 profile stays |
| — | Pipelined frame end (5), aurora register filter (6) | FIFO-thread work, not game thread | Unchanged; they follow brief 1's results |

**Bottom line:** past the FIFO work in brief 1, the next real saving on the game thread is in how g3d's model draws
become GX output. Nothing quick is left there: the cheap leads each reach 0.5 ms or less.

## Three ready-to-assign briefs

### Brief 1: aurora FIFO processor (pipe switches on, then KZ2-03)

1. **Goal:** the aurora FIFO processor does less work per draw, so the game waits less at the end of every frame
   (`EndFrameSync`), with identical pictures.
2. **Files it owns:** `aurora-main/lib/gx/command_processor.cpp`, `aurora-main/lib/gx/gx.cpp`,
   `aurora-main/lib/gx/pipeline.cpp` (aurora branch `w/fifo-pipe`).
3. **Done means:** after tonight's recheck shows "both" no slower: both switches default on (env `0` turns them off);
   `AURORA_PIPE_INCREMENTAL=check` and `AURORA_PIPE_FRONT=check` report 0 mismatches over an M8 race;
   `Visual-Check.ps1` identical; `Bench-Race.ps1` at night, 3+ runs each, default vs off: EndFrameSync and GX
   frame end lower, busy not higher. Then KZ2-03 the same way, behind its own switch.
4. **Out of scope:** runtime GX worker and game-thread code; the draw-replay session's replay work; core placement;
   frame pacing.
5. **Hand-off:** branch `w/fifo-pipe` (main repo submodule bump plus the aurora branch) and the worker report.

### Brief 2: PGO retrain

1. **Goal:** the shipped build's profile matches today's code, so the functions edited since Dec 3 get their
   profile-guided layout back.
2. **Files it owns:** `runtime/pgo/mkwii-ntsc-u.json` and the training run's own workspace copy
   (`D:\mariokart_8_player\pgo-ws`); `Launcher\Train-Pgo.ps1` only if it fails to run.
3. **Done means:** `Train-Pgo.ps1` run at night on a quiet PC from the current `eight-player-split-screen` head;
   a night `Bench-Race.ps1` A/B, same commit, old profile vs new, 3+ alternating runs each at 8 screens and 4:
   busy and EndFrameSync not higher, the new one taken only if it is; `Pre-Playtest-Check -Only M8` passes.
4. **Out of scope:** any code change; changing compiler or LTO settings; daytime benchmarks.
5. **Hand-off:** branch `w/pgo-retrain` with the new profile and the A/B table in the commit message, plus the
   worker report.

### Brief 3: half-rate spectator work on screens 5–8

> **Withdrawn (Dec 7).** This brief breaks the rule that every screen is treated the same (the user dislikes changes
> that make screens 5–8 worse than 1–4). Its study, on `w/half-rate`, also found no piece on screens 5–8 costing 0.2 ms
> or more. It's kept below as a record only.

1. **Goal:** screens 5–8 update their slow-changing parts (spectator shadows, minimap, effect updates) every other
   frame, saving game-thread time, behind an off-by-default switch until the user OKs the look.
2. **Files it owns:** a new `runtime/src/hle/eight_view/half_rate.part.h`, its include in `runtime/src/hle/eight_view_mode.cpp`,
   and one `MKW_EIGHT_VIEW_HALF_RATE` entry in `runtime/src/env_switches.cpp`.
3. **Done means:** step 1, one game-thread sampler run (`MKW_PERF_SAMPLE=1`, `MKW_PERF_SAMPLE_THREAD=` the game
   thread) names which pieces cost ≥0.2 ms on screens 5–8, written into doc 48; step 2, only those go half-rate;
   `Pre-Playtest-Check -Only M8` passes with the switch on and off; a night `Bench-Race.ps1` A/B shows busy down
   by more than the noise (≥0.5 ms); a capture (`MKW_CAPTURE_STEPS`) of screens 5–8 with the switch on goes to the
   conductor for the user's look.
4. **Out of scope:** screens 1–4; the HUD; culling (`detail_culling.part.h`); distance culling; changing defaults.
5. **Hand-off:** branch `w/half-rate` plus the worker report, with the sampler table and the capture path.

## Night list (needs a quiet PC)

- Tonight's draw-replay recheck (01:00, about 2h15): placement off/flat/group, pipe switches off/part 1/both. Brief 1
  starts from its numbers.
- The A/B this round could not run (`Bench-Race.ps1`, `-Runs 3`, configs default and spectators-low) to firm up the
  table above, plus two sampler runs: `MKW_PERF_SAMPLE_THREAD=Aurora FIFO processor` (refresh doc 33's Dec 4
  profile) and the game thread (feeds brief 3).
- Brief 2's training and A/B.
