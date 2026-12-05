# Overnight report, Dec 5, 2026 (rendering/audio session)

Nothing in this report was committed except the CI test fix (`d56d8c9`), which you approved. Everything else is in
the working tree or in separate folders, waiting for your decision.

## Decisions waiting on you

1. **Upstream merge.** Upstream (patchzyy) has 7 new commits:
   - late tick start to cut input lag (worth a try for the Bluetooth lag);
   - frame pacing fixes and a debug overlay;
   - raphnet adapter triggers, Discord invites, a faster fresh install;
   - a translator speed-up;
   - aurora speed-ups in the same draw path I was optimizing.

   The merge is resolved and staged, **not committed**, in a separate worktree:
   - main repo: `D:\mariokart_8_player\wt-upstream-merge`, branch `upstream-merge-dec5`;
   - aurora: the same branch in its `aurora-main`.

   Where it was tested:
   - It was fully built, with re-translation by the merged translator, in `D:\mariokart_8_player\mkw-merge-ws`.
   - It passed an 8-screen test race with no errors. The test copy is in `%LOCALAPPDATA%\Programs\WiiCompiled\MergeTest`.
   - Not measured for speed yet: that build has no profile-guided or link-time optimization.

   Choices made during the merge that you should confirm:
   - **Vertex-state copy:** kept our version and dropped upstream's simpler one, including its 513-line test file.
     Upstream's handles display lists up to 4 KB; ours follows ~6,850 lists per frame.
   - **Copy registration:** took upstream's `gx_copy.cpp`. Ours had a race with the guest-RAM write notifications.
     This removes the `MKW_GX_COPYTEX_DEFER` switch, which docs 17, 25 and 31 still mention.
   - **Display-list digest:** skipping the digest by write generation stays opt-in for us; upstream made it the
     default.
   - **Late tick start:** skipped while the game draws every other retrace (30 fps split screen). Upstream's check
     would count every such frame as missed.
   - **Aurora present pacing:** took upstream's present deadlines, so `AURORA_PRESENT_PACING=0` is gone.

2. **Commit tonight's fixes?** These are built and tested headless, but not played:

   | Fix | Files |
   |---|---|
   | Victory screen: results rows cleared on every section exit (they could recolour an unrelated menu control later) | `eight_view_picks.cpp` |
   | Audio: the TV screen's CPU is no longer treated as a player (music leader, Star/Mega music, loud engine, item roulette); six-screen races no longer read the cup id as racers | `screens.part.h` (`EightViewIsPlayerScreen`), `eight_view_audio.cpp`, `results_music.part.h` |
   | **Kart sounds on 8 screens:** the kart sound player allows 9 at once instead of 5 (see below) | `results_music.part.h` |
   | Sharper-textures toggle applies to every texture at once; `AURORA_FORCE_ANISO` works again; effective MSAA/anisotropy logged | aurora `texture.cpp`, `aurora.cpp`; `main.cpp` |
   | Startup: the window is shown after graphics setup; `startup:` timing lines in the log | aurora `aurora.cpp`, `gfx/frame.cpp`; `main.cpp`, `settings_overlay.cpp`, `system_bridge.h` |
   | Post-race sound trace: `MKW_AUDIO_STATS=race-end` (off unless set) | `results_music.part.h` |

   Other sessions' uncommitted work is in the same files: `screens.part.h`, `main.cpp`, `settings_overlay.cpp`,
   `eight_view_picks.cpp` and aurora `aurora.cpp`. I'd commit only my hunks, as last time.

## What was found

### The post-race sounds on the bottom screens: likely found and fixed

- **Method:** a new trace logs every sound the game starts from the first finish until the post-race screens are
  gone.
- **The churn:** in a 3-minute headless 8-player race, the held kart sounds 303 and 304 failed to start about 35,000
  times and restarted about 7,300 times. A 4-player race had about 45 restarts.
- **The cause:** the game's kart sound player allows 5 at once, which is one kart per player of a 4-player race plus
  one. Our 8-screen sound budget keeps 9 karts audible, so the 9 fought over 5 places.
- **The fix:** with 9 places, the failures dropped to 0 and the restarts to about 380.
- **Not fixed yet:**
  - Sounds 549, 339 and 469 still fail more often than in a 4-player race. They're on other sound players, and I
    haven't identified what they are.
  - Racer 8 in quick-start races (a CPU Mii) has no finish voice lines (`FFFFFFFF`).
- **To confirm in your next playtest:** whether the bottom screens' engines and post-race sounds now sound right.

### Startup "not responding" on the TV PC: not reproducible here

| | Empty cache | Warm cache |
|---|---|---|
| Graphics ready | 1.4 s | 0.6 s |
| First frame | 2.9 s | 2.0 s |
| "Compiling shaders" screen gone | 34 s | 2 s |

- A visible window, checked every half second, never showed "not responding", in either the old or the new build.
- So the TV PC's freeze is specific to that machine: a slower CPU or drive, its graphics driver, or Defender scanning.
- The window now appears only after graphics setup, and the new `startup:` log lines will show which step is slow
  there. Run the new build on it and press F8, or send its logs.

### GitHub CI: fixed and pushed (`d56d8c9`)

- Draw replay v2 added a GX worker call that the `gx_fifo_tests` program didn't stub, so it failed to link.
- Four stubs fixed it; all 237 GX tests pass locally.
- The earlier copy-test failures had already been fixed by `831c1de`.

### Reviews (read-only), and where each went

**Upstream standard.** Compared with patchzyy's code, the gaps are:
- ~90 `MKW_*` environment switches against upstream's 4, ~35 of them experiment or test switches in shipping hooks;
- study code compiled into the game;
- no new tests;
- 19 unity "part" files with 64 hand-written cross-file declarations;
- log tags that don't follow `runtime_log.h`;
- raw guest offsets in the newest menu code;
- comments that narrate history.

A proposed split into upstreamable PRs: pipeline-cache recovery, problem reports, MSAA/anisotropy, the native sound
voice, core placement, 3–4-player frame-rate modes, and the GX items upstream doesn't have.

**Controllers → sent to the picks session.**
- Players 5–8 go through a separate copy of the input path that knows only the default mapping. F10 rebinds,
  per-controller dead zones, motion tricks and keyboard input don't reach them.
- Saved pads are identified by hash order, which can swap them.
- Xbox pads can land on ports 1–4 without anyone asking.
- A dead pad on the player-count screen locks everyone out.
- There are three definitions of "pad present".

**Menus → sent to the picks session.**
- Each select screen handles players 5–8 differently: stick feel, B, sounds. The kart screen plays player 1's sounds
  for them.
- In battle and team VS a CPU can take a 5–8 player's character.
- Picks have two sources of truth.

**In-race HUD and audio.**
- There are about 6 definitions of "player".
- The audio parts are fixed tonight; the rest is a consolidation plan: one player/screen table built when the race
  starts.

**Rendering.**
- Screen-cell geometry is computed in 6 places.
- Two adaptive frame-rate controllers can disagree.
- Three answers to "is 8-player mode on".
- The model-detail default was in an untracked file. The LOD session was asked to commit it; that waits for your OK.

### Test artifacts, not bugs

- **A 1-player race crash:** only when a test switch forces the 4-player team-VS section with one racer. That can't
  happen from the menus.
- **The game's own camera-shake warning** (`arithmetic.h:627`) appears early in some runs; it isn't tied to 8-player
  mode.

### Housekeeping

- Test runs that crashed wrote problem reports to your desktop; I deleted mine.
- Early in the night my cleanup also deleted one or two reports made by other sessions' test crashes. Their full logs
  are still in the Logs folder.

## Other sessions overnight

- **Draw replay:**
  - Two exact shortcuts in the GX command reader, with the reading step down from 0.13 to 0.04 ms per frame.
  - The texture-matrix idea was dropped (only 0.33 ms, spread thin).
  - Long timing runs were under way.
  - See doc 33.
- **LOD:** asked to move the decided "keep" default into committed code.
- **Picks:** has the controller and menu findings.
- **The full performance list** is in doc 36.
