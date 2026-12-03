# 31. Visual check: same race, same pictures

Part of the [8-player research notes](README.md). Before any change to how frames are drawn ([25](25-performance-roadmap.md) phases 5 and 6, [28](28-wild-performance-ideas.md)), we need a way to prove a build draws the same pictures as the one before, without checking by eye. Race logic already has one: deterministic race traces ([29](29-race-replays.md)). This is the same thing for the picture.

## How it works

- **Capture** (`runtime/src/frame_capture.cpp`, aurora `aurora_capture_next_frame`): `MKW_CAPTURE_STEPS=300,900,...` saves the frame drawn after those race logic steps (RaceScene updates since boot, 60 per second) as a 24-bit BMP in `MKW_CAPTURE_DIR`. aurora copies the frame's present source (the image that goes to the window, before upscaling; no ImGui overlay) into a buffer in that frame's own command encoder, waits for the GPU once, and writes the file. Off and free without `MKW_CAPTURE_STEPS`.
- **Same race every time:** `MKW_RACE_DETERMINISTIC=1` (seeded random generators, [29](29-race-replays.md)) and `MKW_FRAMERATE=60` (one logic step per drawn frame, so a step number names one frame).
- **Runner and comparison** (`Launcher/Visual-Check.ps1`): plays a headless boot race with captures (8 screens by default, `-Scenario 4p` for the game's own 4-player split screen, `-Race 0x0D` for another course, `-ExtraEnv` for switches), then compares each step with a baseline folder pixel by pixel. A step that differs gets a `-diff.bmp`: unchanged pixels dimmed, changed ones red. Exit code 0 only when every step is identical.

```powershell
.\Launcher\Visual-Check.ps1 -Exe "$env:LOCALAPPDATA\Programs\WiiCompiled\TestA\WiiCompiled.exe" -OutDir C:\vc\before
.\Launcher\Visual-Check.ps1 -Exe "$env:LOCALAPPDATA\Programs\WiiCompiled\TestB\WiiCompiled.exe" -OutDir C:\vc\after -Baseline C:\vc\before
```

A run takes about two minutes (boot, loading, ~85 s of race). Captures are 2432×1182 at this machine's settings, 8.6 MB each; the resolution follows the window and `resolution_multiplier` settings, so compare runs made with the same settings.

## Is it deterministic?

**Yes, after one fix.** Two runs of the same build at first differed in 0.04–0.35% of pixels, always in the same place: the Mii spectators in the stands had different clothes and faces. Race logic was identical (traces matched); only the crowd differed.

**Cause:** the crowd Miis are picked by RFL's random Mii functions and set up by `MiiHeadsModel::Init`, which read the time base directly (`mftb`), not through the game's `Random` class that `MKW_RACE_DETERMINISTIC` seeds. Found with a new debugging switch, `MKW_TIMEBASE_TRACE=1` (`runtime/src/timebase_trace.cpp`): it logs every distinct guest function that reads the clock (`OSGetTime` by its caller, `mftb` by the translated function it's in), once each.

**Fix** (`runtime/src/hle/deterministic_clock.cpp`): only with `MKW_RACE_DETERMINISTIC=1`, and only while `MiiHeadsModel::Init` (PAL `0x807DC048`) or one of the four RFL middle-DB random functions (PAL `0x800C99B0`, `0x800C9B00`, `0x800CA520`, `0x800CA660`) runs, `mftb`/`mftbu` return a clock made from the function's address and its call count. It still advances on every read, so nothing waiting on it can hang. Normal play is unaffected: the switch is off, and so is every other clock reader.

**After the fix:** two runs of the same build, 7 frames each from 5 s to 85 s of an 8-screen race on Luigi Circuit: **all identical, max channel difference 0.**

Other clock readers the trace found during boot and the race are timing code (sound frame processing, AX output, VI/display frequency, Bluetooth/WPAD, thread exits, race timers) plus `Random::__ct`/`Reset` and `RacedataScenario::InitRng`, which `MKW_RACE_DETERMINISTIC` already covers. If a future course or mode shows a run-to-run difference, run with `MKW_TIMEBASE_TRACE=1` and look for a new reader.

## Checked so far

- **The GX speed-ups are pixel-exact:** with display-list following, the native HUD sort, deferred EFB copies and the fast FIFO path all turned off (`MKW_GX_VTX_SHADOW_DL=0 MKW_HUD_GROUP_NATIVE=0 MKW_GX_COPYTEX_DEFER=0 MKW_GX_FIFO_FAST=0`), all 7 frames are identical to the defaults.
- **It catches small changes:** the same race captured one step later (frames 301, 901, …) compared with frames 300, 900, …: every step flagged, 8.6% of pixels during the countdown, 85–94% while racing.

## Limits

- One course and the 8-screen layout by default; add `-Scenario 4p` and `-Race` runs to cover more.
- Frames are compared after the present-source copy, so the window-upscaling step and the ImGui overlay aren't covered.
- Exact equality is the bar. A change that's meant to alter the picture (a different filter, say) will show up as differences; use `-Tolerance` or look at the diff images.
