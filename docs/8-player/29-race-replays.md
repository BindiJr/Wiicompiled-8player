# 29. Race replays, bottom-up: record inputs, re-simulate (Dec 2, 2026)

Part of the [8-player research notes](README.md). It replaces the video-buffer replays of
[23](23-broadcast-philosophy.md) (step D) as the plan. Those are kept in the code, **off by default**
(`MKW_EIGHT_VIEW_TV_REPLAY=1` turns them on).

## Why not video

Two video-buffer designs were built and tested:
1. **The aurora ring:** the whole picture at half size, drawn over the frame. Blurry (a player's view was
   ~270 px wide, stretched 3×), drawn outside the game's frame (so no HUD on top), and it popped in.
2. **In-frame EFB copies:** the cells of up to two "hot" players at full resolution, shown as a HUD picture.
   Sharp and native, but heavy (~186 KB of guest RAM and ~2 MB of GPU memory per copy). With copies only an
   address apart, aurora treated them as overlapping writes and the picture was full of speckles. It only
   covers the players it guessed in advance, and it can only show what was already drawn, from the angle it
   was drawn.

Both are stopgaps. Games with good replays (Age of Empires II, Quake demos, StarCraft, Rocket League saved
replays, and Mario Kart Wii's own ghosts) don't store pictures. They store **inputs** (or network messages),
a few bytes per frame, and let the engine **re-run** the match deterministically. The result has full
quality, any camera and a tiny file, and it can be saved, shared and watched later. That is the base for
everything the broadcast wants: instant replays from any angle, the highlight reel, the film of a race, and
a second-monitor broadcast of a finished race.

## What the game already has (checked in the recompiled code, USA addresses)

| Piece | Where | What it does |
| --- | --- | --- |
| Input recording | `Input::RealControllerHolder::Update` (USA 0x8051D2F4) calls `Input::GhostWriter::WriteFrame` (0x80520A00) when the holder's flag at `+228` is set, with the writer at `+232` | Every frame of a controller's input, compressed into RKG ghost input data (`GhostWriter::CopyToRKGInputsBuffer`, size cap `IsInputsSumSmallEnough`) |
| Ghost file | `GhostData` (`CreateRKG`, `ReadRKG`, `Fill`) | The RKG format: header (course, character, vehicle, drift, time) + inputs |
| Playback as a driver | `RacedataScenario::InitGhostPlayer` (0x8052A3A8) → `Input::Manager::InitGhostController` (0x805200C8) → `Input::GhostController::UpdateImpl` (0x8051C728) | A racer driven by recorded inputs. Racer type 3 is a ghost; the camera code already treats it like a spectated racer |
| A replay race | `Pages::GPReplayHUD`, `GPReplayPause`, `TTReplayPause`, `Racedata::IsTTReplay` (game mode 2 + a replay flag), `Pages::GhostManager::SetupGhostReplay` | The single-player Grand Prix "Watch Replay" and Time Trial replays: the same race re-run through the engine, with the TV cameras |

## Design

### 1. Record every race (cheap, always on)
For every VS race (any player count), give each human racer's `RealControllerHolder` a `GhostWriter`, the
same way Time Trial does for its one player, so the game records their inputs itself. Save alongside:
- **the race settings:** Racedata scenario (course, mode, CC, item mode, lap count, every racer's character,
  vehicle, drift type, type, team);
- **the random seeds** the race uses (items, CPU AI);
- **our own mode:** 8-player layout, players 5–8 pads, and any setting that changes the simulation.

Size: a few KB per human per race. A "race file" can be written to disk at the finish.

### 2. Replay a race by re-running it
Start the same race again from the race file, as the game's own replay races do. Every human racer becomes a
ghost (type 3) driven by their recorded inputs (`InitGhostPlayer` for each, not just one), and the CPUs are
re-simulated from the same seeds. The picture is then whatever we choose:
- **one full screen with the TV director:** the film of the race, any camera (the course's TV cameras, the
  chase camera of anyone, later our own shots);
- or **the same split screen**, as watched live.

### 3. Highlight reel and instant replays
- **Highlight reel:** the event log (doc 23) already marks the moments. Re-run the race and fast-forward
  between them (logic steps without drawing, several per frame), showing only the marked seconds, from the
  best angle.
- **Instant replays during a live race** can't re-run the same race (there is one simulation). The
  bottom-up version is a **state snapshot**: the race state saved every few seconds (Rocket League's
  approach), restored into a second race instance for a few seconds. That is a big step, after 1–2.
  Until then, the live TV shows moments as they happen (the director's job), and replays live in the
  post-race film.

### 4. The second monitor
Two uses, both built on 1–2:
- **Live:** an extra view of the live race (doc 22 lever D) for a second window.
- **After the race:** the re-simulated film on the second monitor (or the main one), while players are in the
  menus.

## Risks to check first

1. **Determinism.** The re-run must match the original frame for frame. The game is deterministic by design
   (ghosts and Grand Prix replays rely on it), but our runtime hooks must be too: anything that reads host
   time, host threads, frame pacing (30/60 fps), or pad state outside the recorded inputs and changes game
   state would desync the replay. Test: record a race, re-run it, compare every racer's position and finish
   time at each lap.
2. **Ghost input cap.** `IsInputsSumSmallEnough`: the RKG input buffer has a fixed size (Time Trial ghosts
   are a few minutes at most). A long battle or a slow race may need a larger buffer.
3. **More than one ghost.** `InitGhostPlayer` is built for Time Trial (one or a few ghosts). Eight ghost-driven
   racers may hit 4-entry tables, like the rest of this mode did.
4. **Items and CPU AI on a re-run.** They must take the same branches. Item rolls depend on positions and RNG;
   both should follow if determinism holds.

## Spike results (Dec 2–3, 2026)

All in `runtime/src/hle/race_determinism.cpp`, all **off by default** (testing switches):

| Switch | What it does |
| --- | --- |
| `MKW_RACE_DETERMINISTIC=1` | Time-seeded random generators get counter seeds: the same race runs the same way |
| `MKW_RACE_RECORD=<file>` | Writes a race file: each race's scenario + every human racer's inputs, per input tick |
| `MKW_RACE_PLAY=<file>` | Plays a race file's inputs back (and checks the scenario) |
| `MKW_RACE_TRACE=1` | (eight_view_mode.cpp) every racer's place and progress once a second, for comparing runs |
| `MKW_RACE_MEMDIFF=1` | Logs which guest memory 1 s and 10 s of racing change |
| `MKW_RACE_REWIND=all\|heaps` | Snapshot at 10 s of race, rewind to it at 20 s, replay the inputs |

### Determinism: found and fixed the one clock read
- **Test:** `MKW_RACE_TRACE=1` logs every racer's place and race progress (`RaceinfoPlayer` +0x20, +0xC) once a
  second of race. The same scripted race (the menu test driver, 5 players, Mushroom Gorge) was run twice and
  the traces were compared.
- **Before:** racers 1–5 matched; the CPUs (6–12) were already apart after 1 s.
- **Cause:** `Random::__ct` with no seed (PAL 0x80555464, USA 0x8054F444) and `Random::Reset` (PAL 0x805554D0,
  USA 0x8054F4B0) seed from the CPU time base (`mftb`). `GameScene::enter` resets one such generator at every race
  start. (How the game's own GP replays deal with it is not checked yet [I].)
- **Fix:** `MKW_RACE_DETERMINISTIC=1` (`runtime/src/hle/race_determinism.cpp`). The game's code still runs;
  each time-seeded generator gets a seed from a counter instead of the clock (the n-th since boot always gets
  the same one). Both functions are in the indirect-dispatch table, so the hook needs a **full LocalBuild**.
- **After:** two 40-second runs match for **all 12 racers, every second**. Nothing else in our runtime (host
  threads, 30/60 fps pacing, the 8-view hooks, the TV director) changed the simulation.

### Recording inputs: the race file's input track
`MKW_RACE_RECORD=<file>` / `MKW_RACE_PLAY=<file>` (same file). The boundary is the one ghosts use: after
`Input::Manager::Update` (players 5–8's holders included), each racer's controller holder
(`RaceinfoPlayer` +72) holds the frame's race input state at +0x28: a vtable, then 20 bytes (buttons, raw
buttons, stick, raw stick, trick, raw trick, flags). Recording saves those 20 bytes for every racer whose holder
is a real controller holder (CPUs and ghosts are re-simulated), keyed by race number, stage and Raceinfo's frame
counter (+0x20), so menu and loading time don't matter. Playback writes them back at the same frame. 33 bytes
per human per frame as written (uncompressed; ~2 KB a second for one player; the game's own RKG
compression would make it a few KB per race).

**Result (Dec 3):** run A drove racer 5 with test-pad presses (accelerate, a hop, a trick) and recorded; run B
left pad 5 idle and played the file back. Both with `MKW_RACE_DETERMINISTIC=1`. **The traces match for all 12
racers over all 40 seconds**: racer 5 reached 1.19 laps in both (0.96 when idle), and every CPU, which reacted
to racer 5, did the same in both. So a race can be recreated from its human inputs alone. This is the core of
replays, the film, and the second-monitor broadcast of a finished race.

**Race file v2 (Dec 3):** `"MKWRACE2"`, then blocks:
- a **race block** per race: race number, `MKW_RACE_DETERMINISTIC`'s seed counter, and the race's whole Racedata
  scenario (0xBF0 bytes: every racer's character, vehicle, type, team; course, mode, CC, laps, seeds);
- an **input block** per human racer per tick: race, tick, stage, racer, 20 bytes.

A tick is one `Input::Manager::Update` from the race's stage 0, so there is exactly one record per racer per
tick. (v1 keyed by Raceinfo's frame counter, which stands still during the intro flyover, giving duplicate
keys.) Playback compares each race's scenario and seed counter with the file and logs the result. Re-tested:
both races of the run "match the recording" (scenario and seed counter), and the 40-second traces are identical
again. 140 KB for two races with one human (uncompressed).

Notes from the test:
- Recording stops when a racer finishes (its holder is no longer a real controller holder after the finish).
  Nothing after the finish needs it.
- Racer types: only racer 5 used a real controller holder (racers 1–4 were CPU-driven by the test boot). A
  test with several human racers, and with players 5–8's holders, is next.
- Test script: scratchpad `rec_play.ps1` (two headless runs of the menu driver, then a trace diff).

### Real time: how big is the race state? (Dec 3)
Live instant replays (show a moment again a few seconds later, while the race goes on, or pause and rewind)
need the race state at an earlier moment: a **snapshot**. In this runtime, all of the game's state is in guest
memory (MEM1 24 MB, MEM2 256 MB). `MKW_RACE_MEMDIFF=1` copies all of it 10 s into a race, then lists the 4 KB pages
that changed 1 s and 10 s later (12 racers, 6-screen 8-view, Mushroom Gorge):

| After | MEM1 changed | MEM2 changed | Ranges |
| --- | --- | --- | --- |
| 1 s | 1,936 KB | 512 KB | 15 + 8 |
| 10 s | 2,348 KB | 780 KB | 14 + 10 |

The set is small and nearly the same after 1 s and after 10 s: **about 3 MB of the 280 MB is the moving part
of a race**. The biggest ranges are in the race heaps (USA run: 0x810E9000–0x81210000, ~1.2 MB;
0x81359000–0x813ED000, ~0.6 MB; MEM2 0x923D4000–0x92458000, ~0.5 MB), plus ~0.3 MB of the program's static
data (0x802A7000–0x80395000: globals, the main thread's stack, OS and audio state). So:
- a snapshot is ~3 MB; one per second for a 10-second rewind buffer is ~30 MB of host memory;
- finding the changed pages by comparison costs a scan of all memory (tens of ms). A real implementation
  copies only the race heaps' used blocks and the known static ranges, or tracks dirty pages.

**What must not be restored:** guest threads run as fibers with host stacks. The main thread is at a known point
(the input update), but the other threads (audio, disc, alarms) are suspended mid-call. Their stacks and their
`OSThread` structs must stay as they are. The same goes for anything a host thread holds (aurora's GPU
caches, the audio mixer). The rewind experiment (`MKW_RACE_REWIND`) restores everything else and checks
whether the race repeats.

#### Rewind experiment (`MKW_RACE_REWIND=all|heaps`)
- A snapshot of all guest memory is taken 10 s into the race.
- At 20 s, every page that changed since is copied back, except:
  - OS low memory;
  - every thread's `OSThread` struct and stack;
  - with `heaps`, also the program's static data.
- The input tick goes back, and the human racers' inputs of those 10 s are played back from memory.
- If the restored memory is the whole race state, seconds 21–30 of the trace repeat seconds 11–20, and the race
  then continues live.

**Result (Dec 3, 12 racers, racer 5 driven by test-pad presses):**
- **`all`: works.** The restore copied back 2,342 KB of MEM1 and 802 KB of MEM2 (30 ms, most of it the
  full-memory comparison) and kept 25 ranges (the threads' structs and stacks, low memory) as they were.
  **Seconds 21–30 equal seconds 11–20 exactly, for all 12 racers.** The race then went on live, past the rewind
  point, to the 40-second end of the test, with no crash or hang. So the guest memory outside the threads is the
  whole race state, and a rewind + re-simulation inside one running game works.
- **`heaps` (static data not restored):** the replayed seconds matched at first (21–23 = 11–13), then the game
  hung. A thread blocked on a wait queue in static data (0x802E8E84) that no longer agreed with the restored
  heaps. The static data is part of the state; restore it too.

Costs, as measured: snapshot = a copy of all guest memory (280 MB, here only once); restore = a scan plus
3 MB of copying. A rolling buffer needs cheaper snapshots: copy only the race heaps' used memory and the
program's static data, or track written pages. Windows' `MEM_WRITE_WATCH` can't be used:
- guest RAM is a file mapping seen through several views (`runtime/src/guest_flat_memory.cpp`), and write
  tracking only works on `VirtualAlloc` memory;
- the runtime already has the other way to track writes: its executable-write guard makes 4 KB pages read-only
  and catches the first write in its fault handler.

The same trick on the race's pages, re-armed at each snapshot, would mark the ~750 pages a second that change,
at one fault each. Watch for writes through the host alias view (`Memory::GetPointer`), which wouldn't
fault.

#### Designs this enables
1. **Rewind and replay ("pause and watch that again"):** restore a snapshot from N seconds ago, re-run with
   the recorded inputs while drawing with a replay camera; deterministic re-simulation arrives back at
   exactly the present, and play continues. Good for the finish (the last seconds, from the TV director's
   best angle, before the results) and for a "replay that" button in the pause menu.
2. **Replay on the TV screen while the others keep racing:** needs a second simulation. With a ~3 MB state,
   the two simulations can share one process by swapping state each frame (live tick, swap in the replay's
   state, replay tick, swap back): ~6 MB of copying and one more logic tick per frame. The hard part is
   drawing: the TV cell must be drawn while the replay state is in, and the GPU must not read guest memory
   after the swap back (the game-thread copy of the GX vertex state, doc 25, helps). Later.
3. **Broadcast delay:** the TV a few seconds behind live, so the director knows what's about to happen
   (it can cut to the blue shell before it's thrown). Same machinery as 2.

### Next steps
1. **The race file:** the input track plus everything needed to start the same race again: the Racedata
   scenario (course, mode, CC, laps, each racer's character, vehicle, type, team, controller), seeds,
   `MKW_RACE_DETERMINISTIC`'s counter start, and our mode settings (8-view, six-screen). Written at the finish.
2. **Boot a race file:** `--replay=<file>` restores the scenario and starts the race straight away (as
   `--race` does), then plays the inputs. The CPUs and items re-simulate.
3. **Watch it:** one full screen with the TV director, or the split screen as played.
4. **Highlight reel:** fast-forward (logic without drawing) between the event log's moments.

## The original spike plan (done above, with the runtime's own recorder instead of a GhostWriter)

1. Record player 1's inputs in a 2-player VS race (one `GhostWriter`).
2. Re-run the race with player 1 as a ghost and player 2 as a ghost too, with the same seeds and settings.
3. Compare positions each second.

If they match, the rest is engineering: N players, race files on disk, the film and the reel. If they don't,
find the non-determinism first; everything else depends on it.
