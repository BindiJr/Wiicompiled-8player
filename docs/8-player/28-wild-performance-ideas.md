# 28. Wild performance ideas for 8 screens

Part of the [8-player research notes](README.md). Builds on [07-profiling.md](07-profiling.md) and [17-performance.md](17-performance.md).

A brainstorm, written for fun and on purpose a bit scattered: every idea that could make 8-player faster, smoother or quicker to respond, from "flip a switch" to "research project". Each idea says where in the code it would go, what it could gain (from the measured profile where there is one), what could break and how to test it. Nothing here is implemented. Ideas that change what the player sees are marked **visual: needs your OK**.

Inspiration: a Skyrim mod that turned on the engine's own dormant multithreaded physics path and fixed what broke, for ~2x under load. The closest thing found here isn't a thread at all. It's **aurora's frame interpolation, which already exists and switches itself off at 30 fps** (idea 1).

## Where the time goes (recap)

From [17](17-performance.md), 8P on a Ryzen 9 5900X, ms per frame:

| | 8P at 30 fps (the game's own rate) | 8P at 60 fps |
| --- | --- | --- |
| Frame budget | 33.3 | 16.7 |
| Game thread busy | ~15.6 | ~10–11 |
| Game thread waiting on the GX worker | ~5.7 | ~3 |
| Idle (headroom) | ~11.7 | ~2.5–3.5 |
| GX worker busy / render worker busy | 11.3 / 8.2 | 7 / 4.7 |

- **The game thread is the critical path.** The GX worker, the render worker and the GPU all have slack. A faster renderer or GPU changes nothing.
- **At 60 fps, 8P barely fits** (2.5–3.5 ms idle). A background compile, a slower CPU or a busy moment tips auto mode to 30 for the rest of the session.
- **What grows with the screen count is drawing** (3.0 → 6.7 ms at 60 fps): opaque models +1.6, translucent + particles +0.7, HUD +0.5, light maps +0.3. Race logic and audio barely grow.
- **Fixed costs that don't grow but still count:** audio's guest callbacks ~1.0–1.4 ms, race logic ~1.4 ms, scene calc ~0.9 ms.

So there are four ways to win: **don't draw as often** (frame-rate tricks), **draw less per screen**, **stop repeating per-screen work**, and **make the code that runs faster** (compiler, native rewrites, threads). Smoothness and latency are separate problems from raw speed, and they get their own section.

## Ranked

Gain is for 8P. "Risk" covers both how likely it is to break something and how much work it is.

| # | Idea | Gain | Risk | Kind |
| --- | --- | --- | --- | --- |
| 1 | **30 → 60 fps by frame interpolation** (aurora's existing path, unlocked for 30 fps games) | Prototype runs: 8P presents a steady 60.0 fps with ~13–15 ms headroom, about the same as plain 30 fps | Medium: interpolation artifacts; not yet checked by eye | Dormant path, **prototyped + optimized** |
| 2 | **Profile-guided optimization (PGO)** | **Measured: +1.5 ms idle at 8P, +1.0 ms at 4P** (whole program; [25](25-performance-roadmap.md)) | Low: no behaviour change, longer builds | Compiler, **prototyped** |
| 3 | **Distance culling on screens 5–8** (draw nothing small beyond X metres on spectator cells) | ~0.5–1.5 ms (unmeasured) | Low code risk; **visual: needs your OK** | Draw less |
| 4 | **Turn on the switches that are already exact** (display-list following, HUD sort, deferred light-map copies) | +0.5 ms idle together; mid-frame GX wait gone | Low: each checked with 0 mismatches | **On by default** (Dec 2; see [25](25-performance-roadmap.md)) |
| 5 | **Auto frame rate that recovers** (native 60 → 60i → 30, and back) | Removes sessions stuck at 30; tested: drops under load, returns to native 60 by itself | Low; gameplay-visible (OK'd) | Pacing, **built** |
| 6 | **Keep the hot threads on one CCD + raise their priority** | 0–0.5 ms, plus fewer spikes when other programs run | Low; easy to undo | Host |
| 7 | **Interlaced screens at 60 fps** (half the cells drawn each frame, the others kept by aurora) | Up to ~3 ms | High: shared HUD layer, per-screen effects; **visual: needs your OK** | Draw less often |
| 8 | **Material replay across screens** (from 17) | ~0.5 ms | Medium: must match `G3DState` exactly | Caching |
| 9 | **Late frame start** (start each frame as late as is safe, so input is fresher) | Lower input lag, not more fps: up to ~10 ms at 30 fps | Medium: a wrong estimate costs a frame | Latency |
| 10 | **Native rewrites of hot leaf functions** (matrix kernels, culling tests, parts of `LoadMaterial`) | ~0.1–0.3 ms each | Low–medium, each needs a check mode | Native |
| 11 | **Indirect-call inline caches** | ~0.2 ms | Low–medium (translator change) | Native |
| 12 | **Share light maps between screens** | ~0.3 ms | Low code risk; **visual: needs your OK** | Caching |
| 13 | **Pipeline pre-warm and a separate cache for test runs** | No fps, but no first-race pop-in or hitches | Low | Stutter |
| 14 | **Record screens 5–8 on a second host thread** (the true Skyrim-style idea) | Up to ~3 ms | Very high: research project | Threads |
| 15 | **Run the guest sound thread on its own host thread** | Up to ~1 ms | Very high | Threads |

**Suggested order:** 1 (the biggest lever, and fully switchable), then 2 (free speed everywhere), then 3 and 4, then 5. Start 14 only with the cheap measurement described there, which tells whether it can work at all.

---

## A. Frame rate and pacing: draw less often

### 1. 30 → 60 fps by frame interpolation (the dormant path)

**What exists.** aurora has a frame interpolation system ([frame_interpolation.hpp](../../aurora-main/lib/gx/frame_interpolation.hpp), [.cpp](../../aurora-main/lib/gx/frame_interpolation.cpp)) behind the F10 option "Race frame interpolation (experimental)" ([settings_overlay.cpp](../../runtime/src/settings_overlay.cpp)). It generates in-between frames by re-staging each perspective draw's uniform block with interpolated transforms. Draws are matched across frames by geometry, material and **viewport** (`viewportIdentity`, frame_interpolation.cpp:1457), so split screen is already handled: each cell's draws only match draws in the same cell.

**Why it's off at 8P.** It's built for a 60 Hz game going to 120/180 Hz:
- `maximum_interpolation_samples()` (frame_interpolation.cpp:279) computes the slot count as `targetFps / 60 - 1`.
- The VI pacer ([vi.cpp](../../runtime/src/hle/vi.cpp) ~551–558) reports a frame as "kept up" only when at most 1 retrace passed during it (`aurora_report_producer_paced(retracesElapsed <= 1)`). At 30 fps every frame spans 2 retraces by design, so every frame counts as late, and aurora seals it without in-between frames.
- The present schedule's interval is one retrace (16.7 ms), not the 33.3 ms a 30 fps frame lasts.

So at the game's own 30 fps for 3–8 screens, interpolation never runs.

**The change.**
- In vi.cpp, use the game's retraces per frame (`EGG::AsyncDisplay` +0x8, which `GameScene::SetFramerate` sets to 2 at 30 fps; see [07](07-profiling.md#60-fps-for-34-players-nov-28-2026)): "kept up" means `retracesElapsed <= retracesPerFrame`, and the schedule interval is `retraceInterval × retracesPerFrame`.
- In aurora, compute the slots from that guest frame interval: `targetFps × interval − 1`, so 30 → 60 gives 1 in-between frame (and 30 → 120 gives 3).
- Add a "60 (interpolated)" target to the F10 list, or make it the 8P default once it's good.

**Gain.** 8P presents at 60 fps while the game runs at 30: busy ~15.6 of 33.3 ms, so ~11 ms headroom stays. That's more headroom than any other idea here, and it turns the "60 fps barely fits" problem into "60 fps easily fits". The race logic still runs at 60 Hz (two steps per drawn frame), so steering and physics are unchanged.

**What could break.**
- Interpolation artifacts: particles, items that spawn or vanish, the Lakitu, camera cuts (respawn, finish), and draws whose geometry changes every frame. The system already falls back to duplicating a draw it can't match, so the worst case is that object moving at 30 fps.
- At 30 fps the gap between real frames is twice as long, so mistakes are twice as large. The guard `kMaximumTranslationPerFrame = 1500` and the quaternion limit are tuned for 60 Hz pairs and may need doubling.
- Latency: an interpolated frame shows a pose between the last two real frames, so the image is up to half a frame (~17 ms) behind. Pair with idea 9.
- The render worker does the extra encoding. It has ~25 ms of slack at 30 fps, so that's fine.
- The HUD (2D, orthographic) isn't interpolated. Timers and position numbers update at 30 Hz, which is what the game shows today anyway.

**How to test.** `aurora_get_frame_interpolation_diagnostics` already reports match rates. Run 8P on Luigi Circuit, Grumble Volcano and Rainbow Road at 30 → 60. Check the match rate per frame and the presented fps (`MKW_PERF_STATS=2`), and look at fast moments: a mushroom, a respawn, a camera cut at the finish. Compare by eye with true 60 fps (`MKW_FRAMERATE=60`).

#### Prototype (Dec 1, 2026)

**Built and running** (not committed; the aurora part is a local edit, like the other aurora changes).

What changed:
- **aurora** ([frame_interpolation.cpp](../../aurora-main/lib/gx/frame_interpolation.cpp), [.hpp](../../aurora-main/lib/gx/frame_interpolation.hpp), [gfx.h](../../aurora-main/include/aurora/gfx.h), [presentation.cpp](../../aurora-main/lib/gfx/presentation.cpp)):
  - New `aurora_set_frame_interpolation_source_fps(30|60)`. The slot count is now target ÷ source − 1, and 60 is a valid target.
  - The configured target only takes effect while it's above the source rate, so a 60 target costs nothing in 60 fps races (no recording).
  - `aurora_get_frame_interpolation_fps` returns the configured target.
- **[split_screen_experiment.cpp](../../runtime/src/hle/split_screen_experiment.cpp):**
  - The `GameScene::SetFramerate` hook remembers the retraces per frame the game ends up with (`GameRetracesPerFrame()`). The display pointer it writes has no PAL mapping in the region table, so the hook is the source rather than guest memory.
  - With the 60 target picked and no `MKW_FRAMERATE`, 8-player keeps the game's 30 fps instead of auto.
- **[vi.cpp](../../runtime/src/hle/vi.cpp):**
  - Tells aurora the guest rate.
  - "Kept up" means at most retraces-per-frame retraces elapsed.
  - The present schedule spans the whole guest frame: the in-between frame goes out at the anchor, the real one a retrace later.
  - Consecutive slot groups can't overlap: an anchor closer than one guest frame to the last one moves to one guest frame after it. At 60 fps that's the same rule as before.
  - With `MKW_PERF_STATS`, an `interpolation:` line every 240 frames.
- **[settings_overlay.cpp](../../runtime/src/settings_overlay.cpp):** F10 "Race frame interpolation" gets "60 FPS (30 fps races)". `MKW_FRAME_INTERPOLATION=60|120|180` overrides the saved choice for one run (test switch).

**Results** (headless, 8P, Luigi Circuit, `MKW_FRAMERATE=30`, same build, steady-state windows, ms per frame):

| | Interpolation off | 30 → 60 interpolated | 30 → 60, +8 ms game load (`MKW_EXP_SLOW_MS=8`) |
| --- | --- | --- | --- |
| Presented fps | 30.0 | **60.0** | 56–60 |
| Game thread busy | 13.8–14.6 | 13.6–14.0 | 22 |
| Wait: GX worker, end of frame | 1.3–2.1 | 8.6–11.4 | 8–9 |
| Idle (VI wait) | 14.4–15.5 | 5.6–8.3 | 0.1–0.8 |
| GX worker busy | 7.5–8.6 | 16–19 | 15–17 |
| Draws matched to the previous frame | – | 97–99% | 97–99% |
| Frames sealed without the in-between frame | – | ~1% (mostly at race start) | ~15% |

- **It works:** 8 screens present at a steady 60.0 fps while the game runs at 30, and almost every draw finds its partner in the previous frame.
- **The cost is on the GX worker, and the game thread waits for it.** Timers in aurora's end of frame (temporary, removed again) put it at ~5 ms in `finalize_frame_interpolation` (matching ~2,200 draws to the previous frame, then interpolating their matrices) plus ~3 ms more in the final drain and finish (recording each draw's transforms). The game thread waits for that at the end of each frame, so headroom drops from ~15 to ~7 ms.
- **The +8 ms test shows that's real lost headroom:** the end-of-frame wait doesn't shrink when the game gets slower, so frames start to miss.
- **Same cost at 60 → 120:** the 8P 60 fps budget can't absorb ~8 ms. With a forced 60 fps game rate, 8P at 120 ran at 25 ms frames. The 60 fps path is unchanged by this prototype, so this is most likely how it already was. Not compared directly: the old build has no test switch for interpolation.
- **Not checked:** how it looks (headless only), input lag, and the windowed or exclusive fullscreen paths.

#### Optimized (Dec 1, 2026, later the same evening)

Phase timers through the interpolation code (temporary, removed again) showed where the ~8 ms really went. Matching was only ~0.4 ms. Per frame at 8P:

| Step (GX worker) | Before | After |
| --- | --- | --- |
| Writing the in-between uniform blocks | **4.0–4.4** | 0.6 |
| Recording each draw's transforms | 0.85 | 1.3–1.5 |
| Matching draws to the previous frame | 0.4–0.5 | 0.3–0.5 |
| Preparing matrix pairs | 0.5 | 0.5 |
| Index maps at frame begin | 0.5 | 0.3–0.5 |

**Fix 1: never read the GPU staging buffer back.** Each in-between uniform block started as a copy of the draw's own block, read from the frame's mapped staging buffer. That memory is meant to be written by the CPU and read by the GPU (on D3D12 an upload heap, write-combined), and reading it back is very slow. The per-draw vertex hashing (`pn_mtx_usage`, `draw_geometry_signature`) read vertices from it too. Now:
- `build_uniform` keeps its block in ordinary memory (`last_built_uniform()`, [shader_info.cpp](../../aurora-main/lib/gx/shader_info.cpp)).
- `record_interpolation_draw` copies it into a per-frame CPU buffer (`s_sourceUniforms`, [frame_interpolation.cpp](../../aurora-main/lib/gx/frame_interpolation.cpp)), and the in-between blocks are filled from that.
- `push_gx_draw` hashes the vertices from the command stream they were just copied from ([command_processor.cpp](../../aurora-main/lib/gx/command_processor.cpp)).
- Same bytes, so nothing renders differently.

**Fix 2: a third frame slot** ([frame.hpp](../../aurora-main/lib/gfx/frame.hpp), `FrameSlotCount` 2 → 3; staging buffers stay at 5). With interpolation the render worker holds a frame until its real frame is presented, one retrace after the in-between one. After fix 1 the GX worker waited ~4–5 ms at the start of the next frame for a free slot. A slot is a command list, not one of the ~88 MB staging buffers.

**Results** (same setup as above, ms per frame):

| | Interpolation off | 30 → 60, first prototype | 30 → 60, optimized | Optimized, +8 ms game load |
| --- | --- | --- | --- | --- |
| Presented fps | 30.0 | 60.0 | **60.0** | **60.0** |
| Idle (VI wait) | 14.4–15.5 | 5.6–8.3 | **12.8–15.6** | 4.9–5.7 |
| Wait: GX worker, end of frame | 1.3–2.1 | 8.6–11.4 | 2.6–3.4 | 2.9–3.3 |
| Wait: GX worker, mid-frame | 2.4–2.6 | 2.6–2.9 | 2.6–3.0 | 2.8 |
| GX worker busy | 7.5–8.6 | 16–19 | 8.7–11.0 | 9.5–10.5 |
| Frames without their in-between frame | – | ~1% | <1% | ~4% (was ~15%) |

- **8P at 30 → 60 now costs almost nothing:** the headroom is within ~1 ms of interpolation off.
- With 8 ms of extra game load it still holds 60.0 fps with ~5 ms to spare.
- **No regression in 8P at 60 fps with interpolation off:** 60.0 fps, 2.9–4.2 ms idle, as in [17](17-performance.md).
- **60 → 120 at 8P (forced 60 fps game rate)** improved from 25 ms frames to 19–20 ms, but still doesn't fit 16.7 ms; 8P at a true 60 fps has no room for it.
- **Fix 1 helps every interpolated mode,** including 1–2 player races at 120/180. It's a good candidate to offer upstream once aurora is forked.

**Still not checked:** how it looks (headless only), input lag, the windowed and exclusive fullscreen paths, other courses.

**Next steps:** check by eye (items, respawns, the Lakitu, camera cuts at the finish, the shared HUD). Then consider making "60 FPS (30 fps races)" the default for 5–8 players instead of auto.

**Try it** (headless, or drop `--headless` to watch):

```powershell
$env:MKW_EIGHT_VIEW = "1"; $env:MKW_EIGHT_VIEW_PADS = "1"; $env:MKW_EIGHT_VIEW_PADS_CPU = "1"; $env:MKW_FRAMERATE = "30"; $env:MKW_FRAME_INTERPOLATION = "60"; $env:MKW_PERF_STATS = "2"; $env:MKW_BOOT_SECTION = "27"; & "$env:LOCALAPPDATA\Programs\WiiCompiled\InterpTest\WiiCompiled.exe" --race-players=4 --race-cpu
```

**Better version, later:** the game really does compute the in-between pose. At 30 fps, `GameScene::calc` runs race step 1, then step 2, then draws. The in-between frame could use step 1's real transforms instead of a guess: after step 1, run only `ScnMgr::CalcAll` (world and view matrices, ~0.9 ms) and keep the matrices. That's much more work, so only try it if guessing looks bad.

### 5. Auto frame rate that recovers

Already proposed in [17](17-performance.md#opportunities-ranked) (#2). Until Dec 2, one bad stretch put the whole session at 30 fps for good. Now **built** (Dec 2, 2026; you OK'd it), together with idea 1 as the middle step.

#### How it works

[split_screen_experiment.cpp](../../runtime/src/hle/split_screen_experiment.cpp), "Frame rate for races drawn at 30 fps". Three levels for races the game draws at 30 fps (3+ screens), best first:

| Level | What it is |
| --- | --- |
| Native 60 | One logic step and one retrace per frame |
| 60i | The game's 30 fps, shown at 60 by frame interpolation (idea 1) |
| 30 | The game's 30 fps as is |

- **The setting:** F10 "Split-screen frame rate (3+ screens)": Auto, Native 60, 60 (30 interpolated), 30 (game default). It's saved as `video.split_screen_frame_rate` (`auto`, `60`, `60i`, `30`).
  - `MKW_FRAMERATE=auto|60|60i|30` wins over the saved choice.
  - Without a choice, 5–8 player races use Auto, and 3–4 player races keep the game's 30, as before.
  - A change in F10 takes effect mid-race.
- **What it measures:** each frame's work, meaning the time between two presents minus the game thread's idle time. `SleepPreciselyUntil` in [vi.cpp](../../runtime/src/hle/vi.cpp) counts that idle time per thread. It's judged in 1-second windows, after 3 s of race.
- **Down quickly:** from native 60, one window with more than 40% of frames late (over 16.7 ms), or two in a row with more than 15%, drops to 60i. At native 60 a late frame slows the race down, so this has to be quick. From 60i, three windows in a row with more than 25% late (over 33.3 ms) drop to 30.
- **Up carefully:** it tries native 60 again after 10 calm windows in a row (at most one late frame each) whose *predicted* native-60 work (p90) is ≤ 16.0 ms.
  - The prediction is the 30 fps work minus D: 5 ms at first, then learned from each try. The last 30 fps window before a try and the first native-60 window after it see the same conditions.
  - It's a difference, not a ratio, because extra load (another program, a busy track moment) adds the same milliseconds at both rates.
  - From 30, it goes to 60i once there's 6 ms to spare for the interpolation.
- **Backoff:** going back down within 20 s of a step up counts as a failed try. The wait before the next try grows 10 s → 30 s → 2 min → 5 min, and resets after 2 minutes held at native 60.
- **Between races:** the next race starts at the level the last one ended at.
- **What you see:** each switch is logged (`[exp] frame rate: <level> (<reason>)`). With `MKW_PERF_STATS`, a status line every 10 windows below native 60 gives the p90, the prediction, the calm streak and when the next try is allowed. The FPS overlay shows "Split screen: <level> (auto)".
- **Interpolation:** the controller sets it for the race through `SetRaceInterpolationOverride` ([settings_overlay.cpp](../../runtime/src/settings_overlay.cpp)): at least 60 at 60i, off at 30, the user's own choice at native 60. The F10 interpolation list is back to Off/120/180; "60 FPS (30 fps races)" became the 60i frame rate setting. The old entry could never be saved anyway: the config only accepts 0/120/180.
- **Test switches:** `MKW_EXP_SLOW_MS=N`, now limited to a stretch with `MKW_EXP_SLOW_FROM`/`MKW_EXP_SLOW_TO` (seconds after race logic starts).

#### Tested (Dec 2, 2026)

Headless, 8P, Luigi Circuit, auto, 8 ms of extra game-thread load from 20 s to 50 s of race, quiet machine:
1. **Native 60** (59.9–60.0 fps, ~2.5–3 ms idle) until the load starts.
2. **Drops to 60i** at the first loaded window ("100% of frames over 16.7 ms, p90 work 25.3 ms").
3. **Holds 60.0 fps presented under the load** (game busy ~21 ms, ~5.5 ms idle) and doesn't try native 60 while the prediction says it can't fit (23–25 ms).
4. **Back to native 60 by itself** about 10 s after the load ends ("30 fps work 19.1 ms − 5.0 predicts 14.1 ms at 60"). It holds there for the rest of the run (59–60 fps).

Fixed `60i`: 60.0 fps presented, 14 ms idle. Fixed `60` with the same load: the race runs in slow motion at ~44 fps, the case auto now avoids.

Lessons from the first tries:
- **Zero-late-frame "calm" windows were too strict:** 60i drops an in-between frame about every 10 s, which kept resetting the streak. Now at most one late frame per window.
- **A ratio model (60 work = 30 work × r) tried native 60 while the load was still on,** because the ratio learned before the load was too low. The additive model fixes that.
- **Two runs blew up to 9–20 fps and fell to plain 30:** another session was compiling, or another game instance was running, at the same time. Auto came back to native 60 by itself once that stopped, which is exactly what playtests during builds need.

**Not checked:** a real slow PC, long sessions (many races), windowed play by eye, and how the mid-race switch feels. A switch changes the logic step pattern; the race speed stays right.

### 7. Interlaced screens at 60 fps

[07](07-profiling.md#cheaper-spectator-screens-what-was-ruled-out-nov-28-2026) ruled out drawing screens 5–8 every other frame because the game clears the whole framebuffer and the shared HUD layer draws over everything, and keeping the old image needed a guest EFB copy (a sync). **That copy doesn't have to be a guest copy.** aurora could keep each cell's last image in a host-side texture and draw it back for cells the game didn't draw this frame. That happens entirely on the render worker, with no game-thread sync.

- **Where:** the 8-view draw loop decides per frame which cells draw (e.g. even cells on even frames). Skipped cells: skip their scene draw (the renderer node for that screen) but keep the HUD. aurora: a per-viewport "restore last image" pass before the HUD layer.
- **Gain:** half of the 8P drawing cost (~6.7 ms at 60 fps) is ~3 ms.
- **What breaks:** per-screen post effects that read the frame (bloom, DOF, lens flare) on a restored cell; particle emitters whose draw-time state advances; the shared HUD drawing over a restored image (fine if the restore happens first). Each cell moves at 30 Hz, which is **visual: needs your OK**. Combined with idea 1, the restored cells could be interpolated instead of repeated.
- **Test:** check by eye with fast motion, then [17](17-performance.md)'s benchmark setup.

### 9. Late frame start (input lag, not fps)

At 30 fps the game thread idles ~12 ms per frame **after** it has drawn. Input was read at the start of the frame, so the picture is ~12 ms staler than it needs to be. Emulators call the fix "frame delay": wait first, then read input and run the frame just in time for the deadline.

- **Where:** `VIWaitForRetrace` / the pacing in [vi.cpp](../../runtime/src/hle/vi.cpp) (`PaceToRetraceBoundary`): wake the guest `X` ms after the retrace instead of at it, where `X` = budget − (95th percentile busy time + margin). The game reads its pads at the start of its frame, after this wait.
- **Gain:** up to ~10 ms less input lag at 30 fps, ~2 ms at 8P 60 fps. No fps change.
- **What breaks:** a spike longer than the margin misses the deadline and costs a whole frame, so `X` must adapt (back off quickly on a miss). Check first that the game polls its pads after the wait rather than from a VI callback.
- **Test:** count missed retraces with and without (perf stats). Latency: a high-speed camera, or log timestamps from pad read to present.

### Present pacing on non-60 Hz displays

The VI timer runs at exactly 16.666 ms, the display at whatever it is. On a 59.94 Hz TV that's one repeated or dropped frame about every 16 seconds; on 144 Hz, 60 fps frames land on 2 or 3 refreshes unevenly (judder). Options: match the VI interval to the measured display refresh when it's within 0.5% of 60, and suggest VRR (G-Sync/FreeSync) for high-refresh monitors. Small, but it's a "why does it feel off" kind of fix. Where: `IntervalForFormat` and the present schedule in vi.cpp, `select_present_mode` in [gpu.cpp](../../aurora-main/lib/webgpu/gpu.cpp).

---

## B. Draw less per screen

### 3. Distance culling on screens 5–8

The spectator culling pass already saves every object's camera distance per screen 4–7 (`g_spectatorDistance` in [eight_view_mode.cpp](../../runtime/src/hle/eight_view_mode.cpp), "Culling for screens 4-7"), but only the culled bit is used. In `SetDisableDrawScnOptionsFromClipInfo`, also treat as culled anything other than racers' karts and items farther than a limit (scaled by the object's size, if the ClipInfo has its radius).

- **Gain:** opaque models (~3 ms at 8P 60 fps) and their materials scale with drawn objects. Spectator cells are small (a quarter of a quarter screen), so distant scenery objects are a few pixels. Guess 0.5–1.5 ms; measure with draw counts first.
- **What breaks:** pop-in on screens 5–8. The course model itself must stay. **Visual: needs your OK**; a setting with a distance slider is the friendly version.
- **Test:** draw calls and busy time at several limits, by eye on Coconut Mall (many objects) and Rainbow Road (long sight lines).

### Other "less per spectator cell" switches (all **visual: needs your OK**)

- **No bloom, DOF or lens flare on screens 5–8.** Most of what's left of the mid-frame GX wait is these per-screen EFB copies ([02](02-per-screen-effects.md), [07](07-profiling.md)). [17](17-performance.md) ranked it 1–2 ms. At cell size the effect is barely visible.
- **Fewer particles on screens 5–8:** skip emitters below a screen-size threshold in `EffectManager::Draw`, or every other emitter. Particles are 0.74 ms at 8P.
- **Low-detail kart models for far karts on spectator cells.** The game already does this for CPUs (the `_4` archives); spectated racers get full detail, which [17](17-performance.md) found costs nothing measurable. So not worth it.
- **Lower resolution per cell:** saves GPU time only, and the GPU isn't a limit. **Not worth it.**

---

## C. Stop repeating per-screen work (8 cameras see the same world)

### 8. Material replay across screens

Proposed in detail in [17](17-performance.md#proposal-first-optimisation-for-opaque-model-drawing-not-implemented): record the camera-independent GX calls of `nw4r::g3d::detail::LoadMaterial` on the first screen that loads a material in a frame, replay them for the other screens. ~0.5 ms. The hard part is leaving g3d's `G3DState` "current state" globals exactly as the guest would.

**Wilder sibling: a GX command cache per model.** Most of what a model's draw emits is the same on every screen except the matrices (`GXLoadPosMtxImm`, `GXLoadNrmMtxImm`) and the viewport. Record the whole command stream of `DrawResMdlDirectly` for screen 0, then for screens 1–7 replay it with only the matrix loads patched. Gain: most of the opaque pass for 7 of 8 screens (~2 ms). Risk: high; anything the draw reads that differs per screen (fog per screen, light setting view matrices `ApplyViewMtx`, per-screen model visibility bits) silently becomes wrong. Same check-mode approach as the vertex copy: run both, compare the streams.

### 12. Share light maps between screens

`EGG::LightMap::SendToGPU` and `LightTexture::CopyFromEFB` are ~0.72 ms at 8P and almost double from 4P. If the light textures don't depend on the camera (check: they are drawn in `DrawBeforeCalcView`, and the light directions may be in view space), make them once per frame. If they do depend on the camera, screens 5–8 could reuse the human screen above them. **Visual if camera-dependent: needs your OK.** Gain ~0.3 ms.

### HUD shared parts

[17](17-performance.md) found the HUD drawing grows ×2.4 and `ControlGroup::Draw` ×11. The native sort switch (`MKW_HUD_GROUP_NATIVE=1`) is done. Next: `DrawSharedHud` draws the race HUD page 9 times per pass with the other cells' controls hidden. Draw each control once, in its own cell, in a single pass instead. ~0.3–0.5 ms, medium risk (draw order between cells must stay the same where they overlap: the minimap, dividers).

---

## D. Make the code itself faster (helps every player count)

### 2. Profile-guided optimization (PGO)

The translated game code is built at `-O2` without PGO or LTO ([PublicProducts.cmake](../../runtime/cmake/PublicProducts.cmake): `-O2 -fno-fast-math -ffp-contract=off -fno-slp-vectorize -mllvm -hot-cold-split=true`). It's a huge amount of mechanically generated C++ with many branches the compiler can't predict and functions it doesn't know are hot. That's what PGO is for.

- **How:** one build with `-fprofile-instr-generate` for the translated objects, play a few 8P and 4P races on several courses (or run the headless benchmark from [17](17-performance.md#reproducing)), merge with `llvm-profdata`, then build with `-fprofile-instr-use`. Keep the FP options exactly as they are: PGO changes layout, inlining and branch order, not floating-point semantics.
- **Gain:** typical PGO gains on branchy code are 5–15%. The game thread is ~10–11 ms busy at 8P 60 fps, so ~0.5–1.5 ms; also helps 1–4P, menus and the GX worker (if the runtime and aurora get it too).
- **What could break:** nothing visible if the FP flags are kept; the risk is in the build. Builds take longer, the profile goes stale when the translator's output changes (clang warns and ignores mismatched functions), and it touches the shared build workspace, so it needs the build lock and a separate output folder. Try it outside the shared build first.
- **Test:** [17](17-performance.md)'s interleaved A/B, plus the usual race and menu smoke tests.

Cheaper relatives to try in the same experiment: thin LTO on the translated objects, and `-O3` for the hottest translated files only.

### 10. Native rewrites of hot leaf functions

The HUD sort ([hud_control_group.cpp](../../runtime/src/hle/hud_control_group.cpp)) showed the pattern: a translated guest function rewritten natively, with a `check` mode that runs both and compares. Candidates from the self-time profile:
- **Matrix kernels:** `MTX::PSMTXConcat` / `PSMTXConcatArray` (USA `0x80199CC4`), `g3d::detail::dcc::CalcWorldMtx_*` (`0x8006B080`…), which run under `CalcWorld` (0.43 ms) and `CalcView` (0.37 ms). Translated paired-single code is slow; native SSE/AVX is fast. Must reproduce the PPC single-precision rounding exactly (or a check mode will show mismatches); that's the main risk.
- **Culling tests:** the frustum tests inside `ClipInfoMgr::Update`, which 8-view runs twice per frame. Better still, one native pass that tests all 8 frustums per object instead of two guest passes of 4. Measure its cost first (it isn't in 17's tables).
- **Parts of `LoadMaterial`:** `LoadResTexSrt` 0.25 ms, `LoadResMatChan` 0.22.

Each ~0.1–0.3 ms. Note the memory rule: hooks on functions in the indirect-dispatch table need a full `LocalBuild.ps1`.

### 11. Indirect-call inline caches

`InvokeIndirectCpu` (dispatch of guest virtual calls and function pointers) is 0.34 ms per frame at 8P ([17](17-performance.md#naming-the-runtime-code-link-map-dec-1-2026)). Each call checks options, then looks the target up in a table ([dispatch.h](../../runtime/include/guest_abi/dispatch.h) ~635). Most call sites always call the same one or two targets (g3d's virtual `Draw`, `Calc`). A per-call-site cache in the translated code (`if (target == cachedTarget) cachedEntry(ctx); else slow path`) is what JITs do. ~0.2 ms; translator change, low–medium risk.

### Runtime overheads the link map named

From [17](17-performance.md): the vertex-state copy's own parsing (`FollowDisplayListInVtxShadow` 0.42, `FeedFifo` 0.31), gather-pipe recording (`FifoWrite` 0.24). The per-byte gather-pipe parse could become a per-command parse with a lookup table of command sizes; the display-list cache could key by address in a flat hash. ~0.3 ms if halved.

---

## E. More host threads (the Skyrim idea)

What makes this hard here, found while reading the code:
- **Every guest thread runs on one host thread.** Guest threads are fibers switched at explicit yield points ([fiber_manager.h](../../runtime/include/fiber_manager.h)), matching the Wii's single CPU. Guest code has no locks to speak of, because on the Wii it never needed them.
- **One guest memory, at one fixed address.** Translated code accesses guest memory at `kFlatGuestBase + address` ([guest_flat_memory.h](../../runtime/include/guest_flat_memory.h)). Two host threads running guest code see the same memory; there's no way to give one thread its own copy of a global.
- **The game has no dormant threaded path.** It was written for one core. The nearest thing is `EGG::TaskThread` (used for loading), not rendering. The truly dormant paths found are aurora's interpolation (idea 1) and the game's own 3–4 player reductions (low-detail CPU karts, 30 fps), which 8P already uses.

What is already threaded: GX command execution (the GX worker), WebGPU encoding (aurora's render worker), and the AX audio mix (a mix worker in [ax_mix.cpp](../../runtime/src/hle/audio/ax_mix.cpp)).

### 14. Record screens 5–8 on a second host thread

Drawing a screen is mostly *reading* the scene and *writing* GX commands. If screens 4–7's draw ran on a second host thread, recording into its own GX command buffer that the GX worker plays after screens 0–3's, the drawing cost could nearly halve (~3 ms at 60 fps).

What it would need:
- Its own guest stack and `CpuContext` (easy).
- Its own GX recording ring; the GX worker plays ring A then ring B in screen order (moderate: the GX hooks are runtime code).
- **No shared guest writes during drawing**, which is the problem: g3d's `G3DState` current-state globals, `G3DState`'s matrix cache, the ef draw state, the 8-view hooks' own globals (`g_spectatorClip` swaps), EFB copies and their destination registry. A per-thread copy is impossible with one fixed memory base, so each written global would need moving behind a per-thread pointer by a hook.

**The cheap first step (a measurement, not a change):** a write census. The guest view already uses page protections for traps ([guest_flat_memory.h](../../runtime/include/guest_flat_memory.h)). During one frame's draw of screen 5, write-protect all guest data pages, log every page (and the function) that writes, then unprotect. If the list is a handful of globals, the idea is alive; if it's hundreds of places, it's dead. A day of work to know.

Risk: very high. Bugs would be data races: rare, timing-dependent, hard to reproduce.

### 15. Run the guest sound thread on its own host thread

Audio's guest-side work (the AX callbacks, ~1.0–1.4 ms at every player count) runs as a guest fiber on the game thread. If the sound thread ran concurrently, that time would leave the critical path. But nw4r::snd shares data with the game thread (sound handles, the 3D listeners that 8-view adds) and protects it with `OSDisableInterrupts`, which on one core is a lock and here is a no-op. Making that a real lock across host threads is possible (hook `OSDisableInterrupts`/`OSRestoreInterrupts` to take a mutex while the sound thread is running) but every place the game relies on cooperative switching becomes suspect. Very high risk for ~1 ms. A native rewrite of the hottest guest AX voice-update functions (idea 10 style) is the safer way at the same time.

### Smaller parallel pieces

Native code a hook calls can use host threads freely, as long as it doesn't run guest code. So once idea 10 makes the culling tests or the matrix kernels native, they can also be split across 2–4 threads (8 frustums × ~500 objects, or ~100 models' matrices). Only worth it if they turn out larger than ~0.5 ms; thread wake-up costs ~10–50 µs per batch.

### 6. Keep the hot threads on one CCD and raise their priority

The 5900X has two CCDs (6 cores each, each with its own 32 MB L3). The game thread, the GX worker and the render worker share a lot of data (the command ring, aurora's state). If Windows puts them on different CCDs, every hand-over crosses the Infinity Fabric. [17](17-performance.md#thread-pinning-dec-1-2026)'s pinning test (`MKW_PIN_THREADS`) compared "different cores" with "same core's hyper-threads", but not "same CCD" with "different CCDs".

- **Try:** a `ccd` mode for `MKW_PIN_THREADS` (removed Dec 3, 2026; in git history before then): game thread, GX worker, render worker and audio mix on separate physical cores of CCD 0. Separately: register the game thread and the GX worker with MMCSS (`AvSetMmThreadCharacteristics("Games")`) or raise them to above-normal priority. Nothing in the runtime sets thread priorities today.
- **Gain:** unknown, probably 0–0.5 ms; the bigger win could be fewer spikes when other programs (builds, tests) run, which is what keeps tipping auto mode to 30.
- **Risk:** low; machine-specific (Intel hybrid CPUs need the P-cores instead). Keep it a setting.
- **Measured (Dec 3, 2026): no gain.** With the whole game limited to CCD 0 (process affinity, via the benchmark script's `AFFINITY`), idle was 5.81 vs 5.74 ms, within noise. Above-normal priority made no difference either. Dropped; see [25](25-performance-roadmap.md).

---

## F. Stutter and hitches (spikes, not averages)

### 13. Pipeline pre-warm and a separate cache for test runs

The intro pop-in session found every shader recompiling on every launch because both renderer caches had been corrupted by a crashed headless run; aurora now repairs a damaged cache. Two follow-ups:
- **Headless runs get their own cache folder** (`main.cpp`): test runs by Claude sessions can't corrupt the player's cache again.
- **Pre-warm during loading:** at race load, compile every pipeline the cache already knows for that course (or a shipped list per course), while the loading screen is up. First races then never drop draws or hitch on a compile.

### Other spike sources

- **Item-heavy moments** (explosions, Blue Shell, lightning on 8 screens) produce the most particle emitters. Idea 4's display-list following removes the per-emitter worker syncs, which hit hardest exactly then.
- **Garbage at race start** (heap allocations in loading code) and the first use of each sound: not looked at.

---

## G. Going all the way: what limits the frame, and the extreme answers

Written in the spirit of the people who hand-optimize N64 games until they run several times faster: start from what limits the frame, then attack each limit at its root. Nothing here is implemented; these are directions, with rough gains.

### What limits the frame

At 8P native 60 the game thread is the only critical path. The GX worker, aurora's render worker and the GPU all have spare time ([17](17-performance.md)).

| Game thread, 8P, 60 fps | ms per frame |
| --- | --- |
| Drawing: translated nw4r code plus GX command recording | ~6.7 |
| Race logic + scene calc | ~2.8 |
| Audio (the game's own sound code) | ~1.4 |
| Waiting for the GX worker mid-frame | ~2.5–3 |
| Spare | ~3 |

**The number to obsess over: about 3 µs of game-thread time per draw** (6.7 ms for ~2,200 draws). A native PC engine spends roughly 0.1–0.5 µs issuing a draw. Each draw is then handled again on the GX worker (replayed into aurora) and on the render worker (encoded for WebGPU).

Three root causes:
1. **The renderer was built for at most 4 screens.** Every screen redraws the whole world: each model, material, light map and HUD layer up to 8 times. Drawing grew 2.2× from 4 to 8 screens.
2. **Translated code is slow.** PowerPC turned into C++ means byte-swapped memory access, guest stack frames in guest memory, emulated condition flags, paired singles done one float at a time, `-O2` with no profile, and indirect calls through a lookup table.
3. **Each GX call goes through three systems:** game → recorded command → GX worker → aurora state → WebGPU. Plus the mid-frame syncs.

### G1. Draw the world once for all screens (attacks cause 1)

A kart seen on 6 screens costs 6 full CPU draws today. Instead:
- Record each model once, with the camera kept as a parameter.
- Issue it as one instanced draw, one instance per screen that sees it. The vertex shader applies that screen's camera and maps the result into its cell of the 4×2 grid, and a per-cell clip in the shader replaces the per-screen viewport and scissor (WebGPU has no viewport arrays).
- GPU work stays 8× (the GPU is idle anyway); CPU work becomes roughly 1×.

**Gain:** most of the ~3.7 ms that drawing grows from 4 to 8 screens. In theory 8P would cost about what 2–3 screens do.
**Needs:** G2, or a recorder that can separate the camera matrices from everything else in the command stream.
**Risk:** very high: per-screen fog, light directions in view space, per-screen visibility bits, EFB-copy effects.

### G2. A native nw4r::g3d draw path (attacks causes 2 and 3)

Most drawing time is in nw4r::g3d (`DrawResMdlDirectly`, `LoadMaterial`, `CalcWorld`/`CalcView`), a well-understood library with public decompilations.
- Rewrite that path natively: read the game's own model data from guest memory and talk to aurora directly, skipping both the translated code and the GX command recording.
- Same pattern as the native HUD sort ([hud_control_group.cpp](../../runtime/src/hle/hud_control_group.cpp)), with a check mode that runs both and compares the GX stream and the `G3DState` globals.

**Gain:** drawing from ~6.7 ms toward ~1–2 ms, and less GX worker work. It also makes G1 straightforward, because native code knows which matrix is the camera.
**Risk:** large surface. Every material feature, every g3d state cache, and the game's hooks into g3d (ModelDirector, 8-view culling) have to match.

### G3. A better translator (attacks cause 2, helps every player count and the menus)

- **Keep stack variables in registers:** much translated code saves and reloads values through the guest stack in guest memory, with byte swaps. Where the translator can prove a stack slot never escapes, it can keep it in a C++ local the compiler holds in a register. In other static recompilers this is one of the largest wins.
- **SIMD for paired singles:** PowerPC's two-floats-at-once math maps directly onto SSE. Results must stay bit-exact, so the same rounding, and no fused multiply-add where PowerPC rounds separately. The matrix-heavy code (CalcWorld/View, particles, kart physics) benefits most.
- **PGO + thin LTO + inlining hot callees** (idea 2 above): an estimated 5–15%.
- **Devirtualize hot indirect calls** (idea 11): per-call-site caches; g3d's virtual `Draw`/`Calc` almost always hit the same few targets.

**Gain:** plausibly 1.5–2× on translated code overall.
**Risk:** translator work, but each function can be checked against the old output, and the changes are mechanical.

### G4. Don't redo what didn't change (attacks cause 1)

- **Command cache per model:** static course geometry records the same commands every frame. Replay them with only the matrices patched, like D3D bundles (see "Wilder sibling" in section C).
- **Material replay across screens** ([17](17-performance.md#proposal-first-optimisation-for-opaque-model-drawing-not-implemented)).
- **Light maps once per frame,** not per screen (idea 12).

### G5. Spread work across frames

Not everything needs 60 Hz:
- light maps and their EFB copies
- culling for spectator screens (reuse last frame's flags, with a margin)
- shadow updates
- the second 3D sound listener pass
- the minimap

Run them at 30 Hz, half of them on even frames and half on odd, so the cost spreads evenly.

**Gain:** maybe 1–1.5 ms, with nothing visible if chosen carefully.
**Risk:** medium; each one needs a check that half-rate isn't visible.

### G6. Remove every remaining sync

Display-list following and deferred light-map copies are already built and exact (section D and [17](17-performance.md)). With every sync gone, the game thread never waits for the worker, and a frame costs max(game, worker) instead of roughly their sum. Measured alone these gained little, because something else was the limit. After G2/G3 they'd matter much more.

### G7. Low-level host tricks

- **Large pages for guest memory:** translated code accesses a 4 GB space through 4 KB pages, so it likely misses in the CPU's address-translation cache (TLB) often. 2 MB pages could give a few percent. Needs the Windows "lock pages in memory" privilege. Measure TLB misses first (AMD uProf).
- **Keep the hot threads on one CCD** (one 6-core chiplet of the 5900X), at raised priority (idea 6).
- **Lay out hot guest objects together:** they're scattered across the heap. Very risky, because it changes allocator behaviour.

### Skipped even at this level

- **Truly parallel guest threads:** one fixed memory map plus cooperative threading invites data races (section E).
- **A GPU or renderer rewrite:** the GPU isn't the limit.
- **Run-ahead:** needs whole-game snapshots every frame.

### The bet

- **The extreme path that pays off most:** G2 (native g3d), then G1 (draw once, instanced per screen), with G3 (translator) running alongside. Together, 8 screens could plausibly cost what 4 screens cost today, with native 60 and real headroom on mid-range CPUs. Weeks of work, not an evening.
- **The best value for effort:** G3 + G5. No visual risk, and both help at every player count.

---

## Ruled out or not worth it

- **A faster renderer, OpenGL/Vulkan rewrite, lower resolution per cell:** the GPU and render worker aren't the limit ([07](07-profiling.md)).
- **Run-ahead (emulator style):** needs save states of the whole game each frame. Far too expensive.
- **Several processes rendering from a shared memory snapshot:** Windows has no fork, and copy-on-write views don't give a frozen snapshot.
- **GPU multiview / one draw for 8 viewports:** the guest bakes each camera's matrices into the commands it records, so there's no single draw to multiply.
- **Turning off the second Engine3D audio pass, full-detail spectated karts, or spectator shadows:** measured at no gain in [17](17-performance.md).
- **Turning off per-screen culling:** costs 7 ms; culling is essential.

## Testing any of these

Use [17](17-performance.md)'s benchmark setup: headless, `MKW_BOOT_SECTION=27 --race-players=4 --race-cpu`, `MKW_PERF_STATS=2`, the sampler (`MKW_PERF_SAMPLE=1`), interleaved runs, a quiet machine (no clang, ninja or other game instances; run-to-run noise is ±0.25–0.5 ms). Changes that must be exact get a `check` mode that runs the old and the new path and logs mismatches, like the vertex-state copy. Shared-workspace rules apply: take `BUILD_LOCK.txt`, never run from `native-build`, full `LocalBuild.ps1` for hooks on indirect-dispatch functions, and never deploy or benchmark while the Experiment build is open.
