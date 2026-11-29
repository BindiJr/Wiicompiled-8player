# 7. Profiling the 8-view mode

Part of the [8-player research notes](README.md).

The question: the 8-view prototype ([06](06-eight-view-mode.md)) showed 30 fps. Which thread causes it: the game thread, the GX worker, or aurora's render worker / GPU?

**Answer: none of them.** The normal 4-player race runs at 30 fps too. Mario Kart Wii runs 3- and 4-player split-screen at 30 fps by design: the game waits two VI retraces per frame. The 8-view mode keeps that rate, and every thread finishes its work well inside the 33.3 ms frame.

## The tool

`MKW_PERF_STATS=2` (in [perf_stats.cpp](../../runtime/src/perf_stats.cpp)) adds a per-thread line to the existing `busy ms/frame` log every 240 frames:

```
[perf] per frame: wall 33.33 | game busy 15.49, waits: vi 11.61 gx-mid 4.67 gx-end 1.35 aurora 0.02 audio 0.19
       | gx worker busy 11.55 (frame begin 0.01, end 1.43) | render worker busy 8.04 | present 30.0 fps (30.0 new) | draws 4013
```

All values are milliseconds per presented frame, averaged over the window.

| Field | Meaning |
| --- | --- |
| `wall` | Time between presented frames. 16.7 = 60 fps, 33.3 = 30 fps |
| `game busy` | Game thread time not spent waiting: game logic plus GX command recording |
| `vi` | Game thread sleeping until the VI retrace (idle time, the frame's headroom) |
| `gx-mid` | Game thread waiting for the GX worker mid-frame (EFB copies, readbacks: [02](02-per-screen-effects.md)) |
| `gx-end` | Game thread waiting for the GX worker to finish the frame |
| `aurora` | Game thread in `aurora_begin_frame_window` |
| `gx worker busy` | GX worker thread time spent running recorded GX commands. `frame begin` is aurora's frame start on that thread: it blocks when aurora has no free frame slot, so a large value means the render worker or GPU is behind |
| `render worker busy` | aurora's render worker thread time running queue items: WebGPU encoding, submission and present |
| `present` | Presented frames per second from aurora (`new` excludes repeated frames) |
| `draws` | aurora draw calls in the last frame |

Code changes:
- [perf_stats.h](../../runtime/include/perf_stats.h): waits now have a category.
- [gx_worker.cpp](../../runtime/src/hle/gx/gx_worker.cpp) and [gx_frame.cpp](../../runtime/src/hle/gx/gx_frame.cpp): GX worker timers.
- [aurora_events.h](../../runtime/include/aurora_events.h): marks the end-of-frame join.
- aurora's render worker: a busy counter ([aurora-render-worker-busy.patch](aurora-render-worker-busy.patch)). **The runtime needs that patch to link.**

The "culling kept" column below was measured before per-screen culling existed: it kept the game's flags, so screens 4–7 borrowed the culling of screens 0–3. 8-view mode now culls every screen with its own camera ([06](06-eight-view-mode.md)); `MKW_EIGHT_VIEW_CULL=0` turns culling off for comparison.

## Results

Run on Nov 28, 2026: NTSC-U, windowed at 854×480, Luigi Circuit, 4P VS section (`MKW_BOOT_SECTION=27`, `--race-players=4`). The values are steady-state averages over 8–9 windows of 240 frames each. Script: run the game with each setting for 80 seconds and read the `[perf]` lines.

| ms per frame | Native 4P | 8-view | 8-view, culling kept |
| --- | --- | --- | --- |
| Wall (frame time) | 33.3 | 33.3 | 33.3 |
| Game busy | 8.6 | 15.6 | 13.7 |
| Wait: VI (headroom) | 22.8 | 11.7 | 16.3 |
| Wait: GX worker, mid-frame | 1.6 | 4.5 | 2.8 |
| Wait: GX worker, end of frame | 0.2 | 1.2 | 0.3 |
| GX worker busy | 3.4 | 11.3 | 7.2 |
| Render worker busy | 3.7 | 8.2 | 6.7 |
| Draw calls | ~1,100 | ~4,000 | ~2,900 |
| Presented fps | 30 | 30 | 30 |

**How to read it:**

- **30 fps is the game's own rate.** Native 4P spends 22.8 of its 33.3 ms sleeping on the VI retrace. The game asks for one frame every two retraces in 3–4 player races.
- **8 views fit in the 30 fps budget with room to spare.** The game thread is the critical path: busy plus its GX waits comes to about 21 ms of 33.3, leaving about 12 ms of headroom. The GX worker (11 ms) and render worker (8 ms) run in parallel with it and are not limits.
- **The GPU is not a limit either.** `frame begin` stays at 0.01 ms, so aurora always has a free frame slot.
- **Culling is worth about a quarter.** Keeping it cuts draw calls by 27%, GX worker time by 36%, and game-thread time plus waits by about 4 ms per frame. That is the saving proper culling for screens 4–7 would bring ([06, known limitations](06-eight-view-mode.md#known-limitations)).
- **Mid-frame GX syncs are the biggest wait.** At 8 views the game thread waits 4.5 ms for the GX worker mid-frame. Those are the per-screen EFB copies (bloom, depth of field), each of which drains the worker queue. Batching or deferring them is the main threading gain left.

## What it means for the backend question

The renderer is not what limits 8 screens: aurora and the GPU have plenty of slack. An OpenGL or Vulkan rewrite would speed up a part that is already idle half the frame, so it is not worth doing for 8-player.

**Running 8 views at 60 fps is a different matter.** That would need the game thread's part, about 21 ms now, to fit in 16.7 ms. The options, cheapest first:

1. Real culling on all 8 screens: about 4 ms.
2. Fewer mid-frame GX syncs: up to about 4 ms.
3. Speeding up the game's own per-screen work: camera, effects and HUD calculation, all of which grow with the screen count.

## Running it

```powershell
$env:MKW_PERF_STATS = "2"; $env:MKW_EIGHT_VIEW = "1"; $env:MKW_BOOT_SECTION = "27"; & "$env:LOCALAPPDATA\Programs\WiiCompiled\Experiment\WiiCompiled.exe" --race-players=4
```

Add `$env:MKW_EIGHT_VIEW_CULL = "0"` to compare with culling off, or set `MKW_EIGHT_VIEW = "0"` for the native 4P baseline. The first window after boot covers loading and title screens, so skip it.

## 60 fps for 3–4 players (Nov 28, 2026)

**How the game picks 30 fps.** `RaceScene::CreateAndInitInstances` calls `GameScene::SetFramerate(scene, is30)` (PAL `0x8051AF84`) with `is30 = true` for 3–4 screens. That does two things:
- sets the display's retraces per frame (`EGG::AsyncDisplay` +0x8: 2 instead of 1), so a frame is drawn every 33.3 ms;
- sets a flag (+0x69 in a global system struct) that makes `GameScene::calc` run the race logic **twice** per drawn frame, so the race still updates at 60 Hz.

Forcing only the retrace count to 1 draws at 60 fps but keeps two logic steps per frame: the race runs at double speed (`RaceScene::OnCalc` measured at 120 per second). Calling `SetFramerate` with `is30 = false` changes both together: one logic step and one retrace per frame, as in 1–2 player races.

**Setting:** `MKW_FRAMERATE` ([split_screen_experiment.cpp](../../runtime/src/hle/split_screen_experiment.cpp)):

| Value | Behaviour |
| --- | --- |
| `30` (default) | The game's own choice: 30 fps for 3–4 screens |
| `60` | 60 fps (`MKW_FORCE_60FPS=1` still works for this) |
| `auto` | Starts at 60. After 3 s of race, if more than 15% of race steps take longer than 20 ms in two 2-second windows in a row, it calls `SetFramerate(30)` mid-race and stays at 30 for the rest of the session |

At 60 fps every logic step needs its own frame, so a machine that can't keep up makes the race run in slow motion rather than drop frames; that is why auto mode switches to 30 instead of just skipping frames. `MKW_EXP_LOGIC_RATE=1` logs the race logic rate. `MKW_EXP_SLOW_MS=N` adds N ms of busy work per drawn frame to try auto mode on a fast machine: with 9 ms in 8-view it switched to 30 and held 30 fps with 60 Hz logic; without it, it stayed at 60.

**Results** (same setup as above, `MKW_PERF_STATS=2`):

| Case | Presented fps | Race logic | Game busy | GX waits (mid + end) | Idle (VI wait) |
| --- | --- | --- | --- | --- | --- |
| Native 4P, 60 fps | 60, locked | 60 Hz | 6.0 ms | 1.9 ms | 8.7 ms |
| 8-view, 60 fps | 52–60 | ~57 Hz | 10.8 ms | 5.4 ms | ~1 ms |
| 8-view, 60 fps, culling kept | 60, locked | 60 Hz | 8.5 ms | 3.0 ms | 5 ms |
| 8-view, 60 fps, per-screen culling | 60, locked | 60 Hz | 8.2–9.1 ms | 2.6–3.4 ms | 4.3–5.8 ms |

**What it means:**
- 4 players at 60 fps fit with about half the frame to spare. Nothing in the renderer needs to change.
- 8 views at 60 fps are just over budget with culling off. With per-screen culling for all 8 screens (Nov 28, 2026) they hold a locked 60 with 4–6 ms idle per frame, the same as the "culling kept" measurement.
- The remaining large wait is the mid-frame GX sync for per-screen framebuffer copies (bloom, depth of field): 2.6–4.2 ms. That is the same class of problem as the "micro-stall" syncs in console-to-PC translation layers generally: the CPU waits for the GPU-side worker because a copy's result is needed in guest memory. Batching or deferring those copies is the next lever if more headroom is needed.

## Cheaper spectator screens: what was ruled out (Nov 28, 2026)

**Drawing screens 5–8 every other frame** does not work without more renderer work:
- the game clears the whole framebuffer at each display copy, so a screen that is skipped comes out blank instead of keeping its last image;
- the shared HUD layer (minimap, dividers) draws over all eight cells every frame, so drawing it over a stale image would leave trails.

Doing it properly needs a copy of the bottom half kept in a texture and drawn back on skipped frames. That copy is itself a mid-frame sync, so the saving is smaller than it looks. Turning off bloom and depth of field on screens 5–8 is the simpler next lever: those copies are most of the 2.5–3.4 ms mid-frame wait.
