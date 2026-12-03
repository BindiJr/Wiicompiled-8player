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
