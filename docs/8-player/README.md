# 8-player research notes

Notes for reading the current code before attempting an 8-local-player split-screen mod. Each section says how a part works today, where it lives (runtime files, and game functions by PAL address and `MAP.txt` name), and what assumes 4 players.

| Section | Covers |
| --- | --- |
| [1. Split-screen](01-split-screen.md) | How the screen count is chosen, how the per-screen renderer list is built and walked each frame, screen layouts, HUD, and every 4-player limit found so far |
| [2. Per-screen effects](02-per-screen-effects.md) | Bloom, depth of field, lens flare, shadows and other framebuffer-copy effects, plus how the runtime and aurora handle those copies |
| [3. Memory and heaps](03-memory.md) | MEM1/MEM2 sizes, the OS arena, and how the game sizes its race heaps |
| [4. Input](04-input.md) | The 4-port limits in aurora, the runtime and the game's input classes |
| [5. Double-draw experiment](05-double-draw-experiment.md) | How to measure whether the rendering pipeline can handle 8 screens |
| [6. Experimental 8-view mode](06-eight-view-mode.md) | A playable prototype: 2–4 player VS races get doubled screens, with spectator views of CPUs; every patch and its reason |
| [7. Profiling](07-profiling.md) | Per-thread frame timing (`MKW_PERF_STATS=2`): why the prototype runs at 30 fps and how much headroom 8 views leave |
| [8. Eight controllers](08-eight-controllers.md) | Players 5–8 on their own pads; 5–8 Players buttons on the main menu |
| [10. Race audio inventory](10-audio-inventory.md) | Every per-screen audio structure, what 8-view covers, and a two-bank design |
| [20. Local parity](20-local-parity.md) | Racers 5–8 built as local players (the default): every game reader of the local/screen state, its status, and what was fixed or retired |
| [21. Six-screen layout](21-six-screen-layout.md) | On by default (`[eight_player] six_screen` / `MKW_EIGHT_VIEW_SIX=0` turns it off): 5–6 players in a 3×2 grid; a spare screen (5 or 7 players) gets the game's automatic TV camera |
| [23. Broadcast philosophy](23-broadcast-philosophy.md) | Rethinking sports-broadcast conventions for Mario Kart: who watches, dramatic irony, three acts, replays and the film of the race, a second monitor; roadmap |
| [29. Race replays](29-race-replays.md) | Replays bottom-up: record every player's inputs (the game's own ghost writer), re-run the race (its ghost and replay modes); why video buffers were dropped; plan and risks |
| [22. TV director ideas](22-tv-director-ideas.md) | Design ideas, ranked: choosing the TV screen's racer like a sports broadcast (battles, final lap, blue shell, captions) |
| [28. Wild performance ideas](28-wild-performance-ideas.md) | Brainstorm, ranked: 30 → 60 frame interpolation (prototyped and optimized), auto frame rate (built), PGO, culling, native g3d, threads |
| [24. Battle mode](24-battle-mode.md) | Design note: what Balloon Battle and Coin Runners need for 5–8 players (coin manager overrun, battle HUD, teams, menus), hook points and order of work |
| [25. Performance roadmap](25-performance-roadmap.md) | The order to try performance work in: measure, free speed, fallback quality, less repeated work, translator, native g3d, then draw-once or a core per screen |
| [26. CPU character picks](26-cpu-character-picks.md) | How the game picks CPU characters and vehicles, why CPUs could get players 5-8's characters, and the fix: the game's own pickers run again with the real player count |
| [27. Typed game structures](27-typed-structs.md) | Plan for reading game structures through typed accessors instead of raw offsets (`runtime/src/hle/mkw/guest_types.h`; not used by the 8-player code yet) |

## Conventions

- **PAL addresses** (from [`projects/mkwii/MAP.txt`](../../projects/mkwii/MAP.txt)) are what the runtime's hook macros (`REGISTER_NATIVE_WRAPPER_AS`, `MKW_GUEST_FUNC`) take. The runtime converts them for USA and Japanese builds.
- **USA addresses** match the generated code in `%LOCALAPPDATA%\Programs\WiiCompiled\BuildWorkspace\generated\build_shards\base_common\` for a USA install: search for `func_<ADDRESS IN CAPITALS>`. Calls appear as `InvokeDirectCpu<0x…u>` or `MKW_STATIC_TRANSLATED_CALL(0x…u, …)`.
- **[V]** = checked in the generated or runtime code. **[I]** = inferred from symbol names, neighbouring functions or address offsets. Treat [I] items as leads to confirm.
- `aurora-main/` is a git submodule and is empty until you run `git submodule update --init --recursive`. Until then, read it in the setup's copy at `BuildWorkspace\aurora-main\`.
- The generated code is derived from Nintendo's binary. Read it locally; don't commit or share it. These notes only cite names and addresses.

## The short version

- **Rendering:** the GX/aurora layer doesn't care how many screens there are. The 4-screen limit is in game code: `ComputePlayerCounts`, `CalcDimensions`, `hudPlayerIds[4]` and the HUD layer mapping.
- **Effects** that copy the framebuffer per screen are the riskiest part to scale, both for correctness (copy sizes, the 32 depth-probe limit) and for speed (each copy drains the GX worker thread).
- **Memory:** race heaps grow with the space available, and MEM2 can be raised from 128 to 256 MiB.
- **Input:** 4 ports are hard-coded in three layers. GameCube-style pads are the easier route to 8 than Wii Remotes.
- **Run the experiment first.** It tells you whether performance work is needed before any of the above.
- **Performance:** 8 views fit inside the game's 30 fps split-screen budget with about 12 ms to spare; the renderer is not the limit ([07](07-profiling.md)).

## Removed switches (Dec 3, 2026)

Older notes still mention these as history. Finished investigations: `MKW_EXP_FLYOVER_LOG`, `MKW_EXP_TRICK_LOG`, `MKW_EXP_TRICK_MASH`, `MKW_PIN_THREADS`. Replaced experiments and old spellings: `MKW_EXP_SCREENS`, `MKW_EXP_DOUBLE_DRAW`, `MKW_FORCE_60FPS` (use `MKW_FRAMERATE=60`). Options not chosen: `MKW_EIGHT_VIEW_MAP_IN_TV`, `MKW_EIGHT_VIEW_MENU_GRID`, `MKW_EIGHT_VIEW_GRID_COLOUR`. Tuning knobs now fixed values: `MKW_EIGHT_VIEW_MAP_SCALE`, `MKW_EIGHT_VIEW_AUDIO_SPLIT`, `MKW_EIGHT_VIEW_INNER_PAN`, `MKW_EIGHT_VIEW_CONNECT_GRID`, `MKW_EIGHT_VIEW_MODEL_PAIR`, `MKW_EIGHT_VIEW_NAME_DY`.

**Second round (Dec 3, 2026)**, off switches for fixes confirmed in playtests, and leftovers from the first round:
`MKW_EXP_LOCAL_AT_BUILD` (racers 5–8 are always built as local players; its CPU fallback and `MKW_EIGHT_VIEW_PADS_VOICE`
went with it), `MKW_EIGHT_VIEW_AUDIO`, `_AUDIO_BUDGET`, `_AUDIO_BUDGET_SIZE`, `_AUDIO_GROW`, `_AUDIO_AMBIENCE`,
`_AUDIO_KART` (with its dead stage-2 code), `_CPU_PICKS`, `_PICKS`, `_DRIVER_NEAR`, `_FLYOVER_DETAIL`, `_FLYOVER_PADS`,
`_KART_DETAIL`, `_KART_LAYOUT`, `_LAKITU`, `_MENU_MODELS`, `_RUMBLE`, `_SHADOWS`, `_HIDE_PAIRING`, `_SIX_EVEN`,
`_DIVIDER_WIDTH`, and `MKW_EXP_PAD5_RECORD`/`_REPLAY` (replaced by `MKW_RACE_RECORD`/`MKW_RACE_PLAY`).
TV (Dec 3): `MKW_EIGHT_VIEW_TV_REPLAY` and the video-buffer replay behind it (replays are re-simulated from recorded
inputs, [29](29-race-replays.md)), and the tower knobs `MKW_EIGHT_VIEW_TV_TOWER_X`, `_Y`, `_H`, `_OPACITY` (now fixed
at 0.02, 0.05, 0.64, 0.82) and `_FULL`.

## Settings (Dec 3, 2026)

The 8-player options are saved in `Config.toml` under `[eight_player]` and shown in the F10 bar's **8 players** menu.
They apply from the next race. Each one's environment variable, when set, wins over the saved value (test runs).

| Setting | Default | Variable | What it does |
| --- | --- | --- | --- |
| `six_screen` | on | `MKW_EIGHT_VIEW_SIX` | 5-6 players race on a 3x2 grid; with 5 the spare screen is a TV view |
| `battle` | on | `MKW_EIGHT_VIEW_BATTLE` | Balloon Battle and Coin Runners for 5-8 players (on by default since Dec 5; `0` turns it off) |
| `spectator_screens` | off | `MKW_EIGHT_VIEW` | 2-4 player VS races get extra screens following CPUs (not needed for a 5-8 Players pick) |
| `spectator_pads` | off | `MKW_EIGHT_VIEW_PADS` | pads 5-8 drive those racers (on by itself after a 5-8 Players pick) |

## Code layout (Dec 3, 2026)

`eight_view_mode.cpp` and `eight_view_menu.cpp` were split by topic into parts in `runtime/src/hle/eight_view/`. Each
`*.part.h` is included once, in order, at the end of its main file, so the compiler still sees one translation unit
with the same code (checked by comparing the preprocessed output before and after). Edit the part for your topic;
shared state and helpers stay at the top of the main file. Parts are not standalone headers: never include them
anywhere else. Turning a part into its own `.cpp` (with the shared declarations in a header and a named namespace,
because the runtime is built in unity batches) can be done one part at a time later.

| Main file | Parts |
| --- | --- |
| `eight_view_mode.cpp` (state, scenario helpers, activation) | `screens` (six-screen layout, TV screen), `detail_culling`, `hud`, `tv_tower_rows`, `divider`, `name_balloons`, `lakitu`, `audio_3d` (listeners, sound budget), `wipe`, `audio_2d` (item warnings, stereo placement), `items` (POW, Bloopers), `tv_director`, `tv_tower`, `results_music`, `pads`, `reconnect`, `race_input` (item sounds, finish handover, pads 5-8 input, rumble), `main_menu`, `per_race_state` |
| `eight_view_menu.cpp` (menu state and helpers) | `menu_texts`, `menu_box_colours`, `menu_texts_bmg`, `menu_connect`, `menu_character_select`, `menu_models`, `menu_kart_select`, `menu_drift_select`, `menu_team_select`, `menu_course_select` |
