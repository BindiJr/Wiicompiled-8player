# 5. Experiment: draw every screen twice

Part of the [8-player research notes](README.md).

**History:** this experiment's switches (`MKW_EXP_SCREENS`, `MKW_EXP_DOUBLE_DRAW`) and their code were removed on Dec 3, 2026; 8-view mode replaced them. The commands below no longer work.

**Question:** if the game drew 8 screens instead of 4, would the current rendering pipeline keep up?

**Method:** in a 4-screen race, draw each screen's 3D scene twice, for 8 scene draws per frame, and compare frame times against the normal 4 draws.

Code: [runtime/src/hle/split_screen_experiment.cpp](../../runtime/src/hle/split_screen_experiment.cpp). It does nothing unless the environment variables below are set, so a normal build behaves exactly as before.

## What it hooks

| Hook | PAL | Why |
| --- | --- | --- |
| `RacedataScenario::ComputePlayerCounts` (wrapper) | `0x8052F788` | Overrides the screen count it returns. `RacedataScenario::Init` passes that number to `InitScreens` as the minimum screen count, and `InitScreens` already knows how to fill extra screens with other racers. So **4 screens work with one controller**, or with none when combined with `--race-cpu`. Only applied to the race scenario (Racedata+0x20) |
| `RendererRaceModels::Draw` (wrapper) | `0x805B4488` | The per-screen 3D draw, called once per screen from `ScnMgr::DrawMain`'s list walk. It finds its screen through the list's current node, so calling through a second time redraws the same screen. See [01-split-screen.md](01-split-screen.md) |

## Settings

| Variable | Values | Effect |
| --- | --- | --- |
| `MKW_EXP_SCREENS` | `1`–`4` | Forces the race screen count |
| `MKW_EXP_DOUBLE_DRAW` | `same` | Each 3D screen is drawn twice into the same rectangle. **Use this for timing**: the draw work is doubled and the layout stays the same |
| | `split` | Each 3D screen is drawn twice, once into its left half and once into its right half. **Use this as a visual check** that it's really 8 views. Each view is horizontally squashed because the projection isn't corrected, which is roughly what 8 screens would look like without an aspect fix |
| `MKW_PERF_STATS` | `1` | Existing runtime option ([perf_stats.cpp](../../runtime/src/perf_stats.cpp)). Every 240 frames, logs `busy ms/frame` (avg, median, p95, max): frame time minus the time spent waiting for the 60 Hz pacing |

Logs go to `%LOCALAPPDATA%\WiiCompiled\Logs\` (one folder per run). Lines are tagged `split-exp` and `perf`.

## Building

Adding a native hook isn't just a runtime recompile. The translator reads the runtime's `REGISTER_NATIVE_*` lines ([RuntimeNativeIndex.cs](../../translator/src/Translator.Core/RuntimeNativeIndex.cs)). Translated code that calls a hooked function directly, as `RacedataScenario::Init` calls `ComputePlayerCounts`, only goes through the hook once it has been re-translated. The setup's `LocalBuild.ps1` takes care of this, but expect a longer build than a runtime-only change.

1. Copy the changed runtime files into the setup workspace (`%LOCALAPPDATA%\Programs\WiiCompiled\BuildWorkspace\runtime\…`, same relative paths).
2. Run `LocalBuild.ps1` into a separate output folder, so the launcher's `Base` install stays untouched:

   ```powershell
   $P = "$env:LOCALAPPDATA\Programs\WiiCompiled"; & "$P\BuildWorkspace\LocalBuild.ps1" -Workspace "$P\BuildWorkspace" -Toolkit "$P\Toolkit" -Profile base -OutputDirectory "$P\Experiment" -NativeToolchainFingerprint (Get-Content "$P\BuildWorkspace\native-build\toolchain-provenance.json" -Raw | ConvertFrom-Json).NativeToolchainFingerprint
   ```

   - Passing the recorded `-NativeToolchainFingerprint` keeps the incremental native build. Without it, the script deletes `native-build` and recompiles everything.
   - Leaving out `-TranslationFingerprint` makes it re-translate, which a new native hook needs. The re-translation is incremental: only shards whose output changed get recompiled.

## Running

Use `--race-cpu` so every run is identical: Luigi Circuit, CPU-driven racers and fixed random seeds ([boot_race.cpp](../../runtime/src/hle/boot_race.cpp)). With `MKW_EXP_SCREENS=4`, all four screens follow CPU racers, so no controllers are needed.

Run each case in a fresh PowerShell window, so the variables from one case don't carry into the next:

**A. 4 screens, normal (baseline)**

```powershell
$env:MKW_PERF_STATS = "1"; $env:MKW_EXP_SCREENS = "4"; & "$env:LOCALAPPDATA\Programs\WiiCompiled\Experiment\WiiCompiled.exe" --race-cpu
```

**B. 4 screens drawn twice (8 scene draws)**

```powershell
$env:MKW_PERF_STATS = "1"; $env:MKW_EXP_SCREENS = "4"; $env:MKW_EXP_DOUBLE_DRAW = "same"; & "$env:LOCALAPPDATA\Programs\WiiCompiled\Experiment\WiiCompiled.exe" --race-cpu
```

**C. Visual check (8 visible views)**

```powershell
$env:MKW_EXP_SCREENS = "4"; $env:MKW_EXP_DOUBLE_DRAW = "split"; & "$env:LOCALAPPDATA\Programs\WiiCompiled\Experiment\WiiCompiled.exe" --race-cpu
```

Useful extras: a 1-screen baseline (`MKW_EXP_SCREENS=1`), and repeating A and B at a higher internal resolution from the F10 bar to see whether the GPU starts to matter.

Let each run go for at least 30 seconds, so you get several 240-frame `perf` lines from the actual race and not just the countdown.

## Reading the results

| What you see | What it means |
| --- | --- |
| B's busy ms/frame stays under ~16.6 ms | 8 scene draws fit in a 60 fps frame on this PC. The rendering pipeline is fine and the real work is game logic (see docs 1–4) |
| B is close to 2× A | Cost scales linearly with draws. The next step is finding which part dominates (see below) |
| B is far above 2× A | Something per draw is unusually expensive. A likely suspect is the `GX_SYNC_INLINE` in `GXCopyTex`, which runs once per screen copy ([02-per-screen-effects.md](02-per-screen-effects.md)) |

To see which thread is busy, watch per-thread CPU in Task Manager's Details tab (add the Threads column), or use a sampling profiler such as Superluminal, VTune or Windows Performance Recorder. The threads to compare are the game thread, the GX worker (`gx_worker.cpp`) and aurora's render thread. You can also turn the GX worker off with `gx_worker = false` under `[video]` in `Config.toml`, to see how much the worker thread is buying you.

## What the experiment doesn't measure

- **Per-camera CPU work for 4 extra players.** Both draws reuse the same camera and culling (`ScnMgr::Calc` and `ClipInfoMgr::UpdateScreenInfo` run once per real screen), so a real 8-player race costs more CPU than case B.
- **Extra karts, items and physics.** Same number of racers.
- **HUD.** Only the 3D renderer is doubled. Wrap `RendererRaceUIScreen::Draw` (PAL `0x805B41AC`) too if you want to include it.
- **Battle and game mode 11** use other renderer classes (PAL `0x805B48AC`, `0x805B450C`) and aren't hooked.
- **Repeated effects.** The second pass also repeats the screen's `TextureHolder::CopyFromEFB` copy and the last-screen flag. That's realistic for cost, but translucent effects get blended twice in `same` mode, so the picture will look slightly off.

## First results (Nov 28, 2026, headless, `--race-cpu`, MEM2 256 MiB)

**Both hooks are reached.** `ComputePlayerCounts` only runs on the *menu* scenario (Racedata+0xC10), which `Racedata::InitRace` later copies into the race scenario, so the hook accepts either one.

**Forcing 4 screens from a 1-player boot crashes** while the race loads:
- First an unmapped read at `0x01800014` from `nw4r::g3d::ResDic::Get`, under `Kart::BRRESHandle::LoadKartBRRES` → `Kart::Player::Init`.
- Then a game panic in `DriverLimbs::__ct` (via `DriverController::Load` ← `Kart::Player::CreateModel`).

The kart loader asks for a model file the loaded archive doesn't contain. Most likely the multiplayer model set is chosen when the section's archives load, earlier than this override. Cases A–C therefore need a real multiplayer boot. Two possible routes:
- Boot into the 2P–4P VS section rather than the 1P one (`kSectionP1Vs` in boot_race.cpp).
- Also make the archive loading (`ArchiveMgr::InitAllkartArchivesLoaders`, PAL `805422cc`) see the forced count.

**1 screen, drawn twice:** this case works. Game-thread busy time per frame, averaged over the 240-frame windows from the race:

| Case | busy ms/frame (avg) | p95 |
| --- | --- | --- |
| 1 screen | ~4.4–5.0 | ~5.7–6.1 |
| 1 screen, 3D drawn twice | ~4.8–5.5 | ~5.5–6.5 |

So one extra full scene draw costs roughly **0.5 ms** on the game thread on this PC, about 10% of the frame's busy time. If that scales linearly, 7 extra draws would add about 3.5 ms, well inside a 16.6 ms frame. Caveats: this is headless (no window present), one run per case, and it doesn't include extra cameras, karts or HUDs.

**Still unchecked:** whether `split` mode visibly splits the view. That relies on the GameScreen dirty bit (+0x34 bit 0) and needs a windowed run to see.
