# 47. Environment switches: inventory and registry design (Dec 6, 2026)

Part of the [8-player research notes](README.md). Audit finding D6 and backlog item P2-7 in
[note 44](44-technical-audit.md).

## Why

The runtime reads **111 `MKW_*` environment switches** (plus 9 `AURORA_*` in the renderer). Each is
read on its own with `getenv`, mostly into a function static, and nothing lists what is set. Some change
the race itself:
- the end-race timer
- forced items and POWs
- human-player limits
- unlocking everything
- solo testing
- deterministic seeds

A test shell that leaks one of these into an event night changes the race, and nobody would see why.
`EnvOrSetting` also lets the environment silently override saved F10 settings.

## Tiers

Every switch belongs to one of five tiers. The full list is below.

| Tier | Meaning | In normal play |
| --- | --- | --- |
| **setting** | Overrides a saved F10 setting for a run (`MKW_EIGHT_VIEW`, `MKW_SOLO_TESTING`, `MKW_FRAMERATE`, ...) | Allowed, logged |
| **kill** | Turns off a default-on fix or optimisation (`=0`), for comparisons and bisecting | Allowed, logged, a warning line |
| **opt-in** | Turns on an experimental path (`MKW_LOD_*`, ...) | Allowed, logged, a warning line |
| **test** | Changes the race for a test: boot section, CPU-driven humans, forced items, test pads, end-race timer, determinism, race files | **Ignored unless `MKW_ALLOW_TEST_SWITCHES=1`** (see below) |
| **diagnostic** | Logging, traces, profiling and checks only | Allowed, logged |

## Design

1. **One registry.** A new header, `runtime/include/env_switches.h`, holds a table of
   `{name, tier, one-line description}` for every switch. Reads go through
   `EnvSwitch::Get("MKW_...")` / `EnvSwitch::On(...)`, which read the value once and cache it. A name
   that isn't in the table fails a debug assert, so a new switch can't be added without being listed.
2. **One startup line per set switch,** for example `[env] MKW_TEST_END_RACE=30 (test)`, and also any
   `MKW_*` variable in the environment that is **not** in the table (a typo or a stale switch). A
   playtest log then always says what was in effect.
3. **Test switches need a key.** Test-tier switches take effect only when `MKW_ALLOW_TEST_SWITCHES=1` is
   also set. Otherwise they are logged as ignored. The headless scripts set the key:
   - `Pre-Playtest-Check.ps1`
   - `Test-SimDiff.ps1`
   - the other `Test-*.ps1`
   - the benchmark scripts

   This is safer than having the Launcher strip variables: the game is often started from a shortcut
   or a Play-*.cmd, which no Launcher step sees.
4. **On-screen warning.** While any kill, opt-in or test switch is in effect, a small top-left line
   lists them, like the solo-testing banner (`settings_overlay.cpp`). Setting overrides and diagnostics
   stay silent apart from the log.
5. **Problem reports** include the list of set switches (`problem_report.cpp` already collects the
   run's log).

## Order of work

1. Add the registry with the table below, and route `EnvOrSetting` and the 4 setting overrides through
   it. No behaviour change.
2. Move the test-tier reads behind `MKW_ALLOW_TEST_SWITCHES`, and add the key to the Launcher test
   scripts in the same change.
3. Add the banner and the startup log.
4. Convert the remaining direct `getenv` reads file by file. This is mechanical, and best done right
   after a commit, when the tree is quiet.

Steps 1-4 are done (Dec 6, 2026). Step 4 changed 53 files: every `std::getenv("MKW_...")` outside
`env_switches.cpp` is now `EnvSwitches::Get("MKW_...")`. `Get` gives the same answer `getenv` did, from a
snapshot taken at the end of `Apply`, so a test switch `Apply` dropped stays dropped. A read of a name not
in the table, or a read before `Apply`, is logged once ("env: ... is read but not in the switch table",
"env: ... read before EnvSwitches::Apply") and falls back to `getenv`. Three reads used to run before
`Apply` and were moved after it: the `MKW_TEST_NATIVE_CRASH` thread (`main.cpp StartNativeCrashTest`),
the `MKW_FRAME_INTERPOLATION` override (now applied in `InitializeRuntimeSettings`), and
`MKW_GX_VTX_SHADOW_INLINE` (now read in `GX__Init`, not in a static initializer).

Tier changes in step 4: `MKW_FRAME_INTERPOLATION` kill -> setting (it picks a mode, it doesn't turn a
fix off); `MKW_EIGHT_VIEW` and `MKW_EIGHT_VIEW_PADS` setting -> test (players turn 8-view on in the
settings overlay; only the `--headless` Launcher scripts set these, and headless runs allow test
switches); `MKW_TEST_SOUNDLOG` and `MKW_TEST_TRIGGER_LOG` test -> diagnostic (they only log).

## Switch inventory (Dec 6, 2026)

The tier is taken from the name where it is clear (`MKW_TEST_*`, `MKW_EXP_*`, `*LOG`, `*TRACE`, ...),
otherwise assigned by hand from where the switch is read. "Read at" is the first place that reads it.

| Tier | Count |
| --- | --- |
| setting | 10 |
| kill | 29 |
| opt-in | 9 |
| test | 42 |
| diagnostic | 31 |

| Switch | Tier | Used by Launcher scripts | Read at |
| --- | --- | --- | --- |
| `MKW_CORE_PLACEMENT` | setting |  | `runtime/src/core_placement.cpp:685` (on by default, threads kept under one cache; `flat` is an old name for that default; `0` off) |
| `MKW_EIGHT_VIEW` | test | yes | `runtime/src/hle/eight_view_mode.cpp:79` |
| `MKW_EIGHT_VIEW_BATTLE` | setting | yes | `runtime/src/hle/eight_view_mode.cpp:150` (on by default with the F10 setting; `0` gives the game's 4-screen battle) |
| `MKW_EIGHT_VIEW_PADS` | test | yes | `runtime/src/hle/eight_view/pads.part.h:61` |
| `MKW_EIGHT_VIEW_SIX` | setting |  | `runtime/src/settings_overlay.cpp:1597` |
| `MKW_FRAMERATE` | setting | yes | `runtime/src/hle/split_screen_experiment.cpp:103` |
| `MKW_HUD_SIZE` | setting |  | `runtime/src/hle/eight_view/hud.part.h` |
| `MKW_PROCESS_PRIORITY` | setting |  | `runtime/src/main.cpp:166` |
| `MKW_SOLO_PLAYER` | setting |  | `runtime/src/settings_overlay.cpp:1634` |
| `MKW_SOLO_TESTING` | setting | yes | `runtime/src/settings_overlay.cpp:1607` |
| `MKW_TRIGGER_CLICK` | setting | yes | `runtime/src/hle/input/trigger_feel.cpp:64` |
| `MKW_DRAW_REPLAY_BYREF` | kill |  | `runtime/src/hle/draw_replay.cpp:484` |
| `MKW_EIGHT_VIEW_COINMATRIX` | kill | yes | `runtime/src/hle/eight_view/coin_matrix.part.h:40` |
| `MKW_EIGHT_VIEW_CULL` | kill |  | `runtime/src/hle/eight_view/detail_culling.part.h` |
| `MKW_EIGHT_VIEW_CULL_VIEW` | kill |  | `runtime/src/hle/eight_view/detail_culling.part.h` (0 = draw what the game's own wide culling keeps; on by default since Dec 11, 2026: each cell draws only what is in its real view, doc 40 P16) |
| `MKW_EIGHT_VIEW_DRIVER_NEAR` | kill |  | `runtime/src/hle/eight_view/detail_culling.part.h` |
| `MKW_EIGHT_VIEW_DRIVER_RANDOM` | kill |  | `runtime/src/hle/eight_view/driver_random.part.h` |
| `MKW_EIGHT_VIEW_DRIVER_RINGS` | kill | yes | `runtime/src/hle/eight_view/stale_view.part.h` |
| `MKW_EIGHT_VIEW_ITEM_SOUND_BANK` | kill |  | `runtime/src/hle/eight_view/race_input.part.h:43` |
| `MKW_EIGHT_VIEW_SHARED_KARTS` | kill |  | `runtime/src/hle/eight_view/menu_drift_select.part.h:306` |
| `MKW_EIGHT_VIEW_SHARED_TEAMS` | kill |  | `runtime/src/hle/eight_view/menu_team_select.part.h:53` |
| `MKW_EIGHT_VIEW_SPECTATOR_DETAIL` | kill |  | `runtime/src/hle/eight_view/spectator_detail.part.h` |
| `MKW_EIGHT_VIEW_TV_DIRECTOR` | kill |  | `runtime/src/hle/eight_view/tv_director.part.h:23` |
| `MKW_FRAME_INTERPOLATION` | setting |  | `runtime/src/settings_overlay.cpp:117` |
| `MKW_FRAMERATE_SWITCH_AT_FRAME_END` | kill |  | `runtime/src/hle/split_screen_experiment.cpp` (0 = a 60 <-> 30 switch is made right after the race step again, B36) |
| `MKW_GLITCH_DARK_FRAMES` | kill |  | `runtime/src/glitch_recorder.cpp` (0 = no dark-frame detection: a short black flash is logged as "[glitch] dark frame" and the recorder dumps itself) |
| `MKW_GLITCH_RECORDER` | kill |  | `runtime/src/glitch_recorder.cpp:86` (0 = no flight recorder; F7 dumps the last 1800 frames to `UserData\Logs\glitch-<date>-<time>.csv`) |
| `MKW_GLOW` | test |  | `runtime/include/runtime_config.h` (off, original, soft, clean, or game = original without the racer mask: the F10 Glow choice for the run, not saved; doc 77) |
| `MKW_GX_FIFO_FAST` | kill |  | `runtime/src/hle/gx/gx_stubs.cpp:34` |
| `MKW_GX_LAYOUT_HASH` | kill |  | `runtime/src/hle/gx/gx_dl.cpp:554` |
| `MKW_GX_VTX_SHADOW` | kill | yes | `runtime/src/hle/gx/gx_vtx_shadow.cpp:25` |
| `MKW_GX_VTX_SHADOW_DL` | kill | yes | `runtime/src/hle/gx/gx_vtx_shadow.cpp:449` |
| `MKW_GX_VTX_SHADOW_DLCACHE` | kill |  | `runtime/src/hle/gx/gx_dl.cpp:948` |
| `MKW_GX_VTX_SHADOW_FAST` | kill |  | `runtime/src/hle/gx/gx_vtx_shadow.cpp:274` |
| `MKW_GX_VTX_SHADOW_INLINE` | kill |  | `runtime/src/hle/gx/gx_vtx_shadow.cpp:392` |
| `MKW_HUD_GROUP_NATIVE` | kill |  | `runtime/src/hle/hud_control_group.cpp:37` |
| `MKW_VIEW_MATRIX_BATCH` | opt-in |  | `runtime/src/hle/eight_view/stale_view.part.h` (doc 70) |
| `MKW_VI_DISPLAY_LOCK` | kill |  | `runtime/src/hle/vi.cpp:169` |
| `MKW_DRAW_REPLAY` | kill |  | `runtime/src/hle/draw_replay.cpp:96` (default on since D1, Dec 12, 2026: about 0.66 ms less game time per frame at 8 screens; `0` turns it off; `check` and `survey` compare instead of replaying) |
| `MKW_GX_DL_DIGEST` | kill |  | `runtime/src/hle/gx/gx_dl.cpp:942` (default `generation` since P14, Dec 12, 2026: unchanged display lists are not hashed; `0` hashes every call as before; `check` counts stale skips) |
| `MKW_LOD_KART_FAR` | kill |  | `runtime/src/hle/eight_view/far_karts.part.h` |
| `MKW_EXTRA_MIIS` | kill |  | `runtime/src/hle/eight_view/menu_character_select.part.h` (0 = the Mii buttons are for players 1-4 only, as before doc 90) |
| `MKW_PICK_CARDS` | kill |  | `runtime/src/hle/eight_view_layout.cpp` (0 = the pick pages' older per-page layouts instead of the one card grid) |
| `MKW_DRIFT_SIDE_BY_SIDE` | kill |  | `runtime/src/hle/eight_view/menu_drift_select.part.h` (with the cards: `stacked` = Modern over Classic instead of side by side; with MKW_PICK_CARDS=0: `old` = side by side past 8 players only) |
| `MKW_WIPE_TWELVE_FIX` | kill |  | `runtime/src/hle/eight_view/wipe.part.h` (0 = screens 9-12 update their wipe from players 1-8's HUD ids again) |
| `MKW_TWELVE_BATTLE` | kill | yes | `runtime/src/hle/eight_view/screens.part.h` (`TwelveBattleCapped`). Since Dec 11, 2026 a 9-12 player battle has 12 screens; `=0` puts the 8-screen cap back (players 9-12 sit out). Before that it was a test switch and `=1` meant 12 screens |
| `MKW_RESULTS_EXPORT` | kill |  | `runtime/src/hle/results_export.cpp` (0 = no Results folder files after each race; doc 94) |
| `MKW_PAD_WIRELESS_FRIENDLY` | opt-in |  | `runtime/src/hle/input/pad_health.cpp` |
| `MKW_SND_NATIVE_VOICE` | opt-in |  | `runtime/src/hle/audio/snd_voice_native.cpp:54` |
| `MKW_BOOT_SECTION` | test | yes | `runtime/src/hle/boot_race.cpp:80` |
| `MKW_EIGHT_VIEW_PADS_CPU` | test | yes | `runtime/src/hle/eight_view/pads.part.h:78` |
| `MKW_EIGHT_VIEW_SPECTATE` | test |  | `runtime/src/hle/eight_view/screens.part.h:203` |
| `MKW_EXP_BOOT_BIKES` | test |  | `runtime/src/hle/boot_race.cpp:189` |
| `MKW_EXP_GIVE` | test |  | `runtime/src/hle/eight_view/items.part.h:349` |
| `MKW_EXP_ITEM` | test |  | `runtime/src/hle/eight_view/items.part.h:304` |
| `MKW_EXP_LOGIC_RATE` | test |  | `runtime/src/hle/split_screen_experiment.cpp:454` |
| `MKW_EXP_PAD1_SCRIPT` | test | yes | `runtime/src/hle/input/pad.cpp:437` |
| `MKW_EXP_PAD5_HOLD` | test |  | `runtime/src/hle/eight_view/items.part.h:364` |
| `MKW_EXP_PAD_HOLD_A` | test |  | `runtime/src/hle/input/pad.cpp:424` |
| `MKW_EXP_POW_FRAME` | test |  | `runtime/src/hle/eight_view/items.part.h:263` |
| `MKW_EXP_RUMBLE_LOG` | test |  | `runtime/src/hle/input/pad.cpp:698` |
| `MKW_EXP_SLOW_FROM` | test |  | `runtime/src/hle/split_screen_experiment.cpp:354` |
| `MKW_EXP_SLOW_MS` | test |  | `runtime/src/hle/split_screen_experiment.cpp:368` |
| `MKW_EXP_SLOW_TO` | test |  | `runtime/src/hle/split_screen_experiment.cpp:358` |
| `MKW_EXP_SWAP_PAD1_PAD5` | test |  | `runtime/src/hle/input/pad.cpp:623` |
| `MKW_EXP_THUNDER_SCREEN` | test |  | `runtime/src/hle/eight_view/items.part.h:279` |
| `MKW_EXP_WIPE_FRAME` | test |  | `runtime/src/hle/eight_view/wipe.part.h:49` |
| `MKW_EXP_WIPE_SCREEN` | test |  | `runtime/src/hle/eight_view/wipe.part.h:54` |
| `MKW_EXTRA_PADS_FROM_PORT1` | test |  | `runtime/src/hle/input/pad.cpp:739` |
| `MKW_HUMAN_PLAYERS` | test |  | `runtime/src/hle/boot_race.cpp:120` |
| `MKW_MENU_BOOT` | test | yes | `runtime/src/hle/boot_menu.cpp` (T5: boot the multiplayer menus and walk them to a page; implies `MKW_SOLO_TESTING=1`. Pages: `connect`, `characters`, `karts`, `rules`, `cups`, `race`, `results`, and for previews (doc 92) `vsbattle`, `mode`, `teams`, `checkteams`, `drift`, `courses` or `page:<id>`: port 1 stops there, the stand-ins' picks made) |
| `MKW_MENU_LAYOUT_DATA` | opt-in | no | `runtime/src/hle/eight_view/menu_layout_data.cpp` (doc 92 section 7: the menus load our own control files from the menu archives when they are there; build them with `tools/ui-assets/build_ui_assets.py` into a folder `MKW_MODS_DIR` loads. Prototype: players 5-12's team buttons from `TeamSelect_12.brctr`) |
| `MKW_MENU_RULES` | test | yes | `runtime/src/hle/boot_menu.cpp` (the license's VS rules for `MKW_MENU_BOOT`: `cpu=none,cc=150,items=frantic,vehicles=all,courses=choose,course=0x0D`) |
| `MKW_MIRROR_WINDOW` | opt-in | no | `aurora-main/lib/mirror.cpp` (L4, doc 86: a second desktop window showing the native game image for an audience; `1` = Mailbox, else Immediate; or `mailbox`, `immediate`, `fifo` by name. Close or minimize it alone; no settings menu yet) |
| `MKW_RACE_DETERMINISTIC` | test | yes | `runtime/src/hle/deterministic_clock.cpp:27` |
| `MKW_RACE_PLAY` | test |  | `runtime/src/hle/race_determinism.cpp:297` |
| `MKW_RACE_RECORD` | test |  | `runtime/src/hle/race_determinism.cpp:290` |
| `MKW_RACE_REWIND` | test |  | `runtime/src/hle/race_determinism.cpp:474` |
| `MKW_TEST_FRAMERATE_FLIP` | test |  | `runtime/src/hle/split_screen_experiment.cpp` (N = flip native 60 / 30 interpolated every N race steps) |
| `MKW_TEST_END_RACE` | test | yes | `runtime/src/hle/eight_view/items.part.h:399` |
| `MKW_TEST_EXTRA_MII` | test |  | `runtime/src/hle/eight_view/menu_character_select.part.h` (N = player 5 starts the character select choosing Mii N, so a test pad's A picks it; doc 90) |
| `MKW_TEST_HUD_POPUP` | test |  | `runtime/src/hle/eight_view/hud_layout.part.h` (the battle "+1 / -1" pop-up stays shown once it has popped, for pictures) |
| `MKW_TEST_HEAP_OVERRUN` | test |  | `runtime/src/hle/eight_view/heap_check.part.h:189` |
| `MKW_TEST_HOLD` | test | yes | `runtime/src/hle/input/trigger_feel.cpp:90` |
| `MKW_TEST_JUMP_PAGE` | test |  | `runtime/src/hle/eight_view/menu_kart_select.part.h:410` |
| `MKW_TEST_KART_DIFF` | test |  | `runtime/src/hle/eight_view/menu_kart_select.part.h:724` |
| `MKW_TEST_MENU_PLAYERS` | test | yes | `runtime/src/hle/eight_view_mode.cpp:104` |
| `MKW_TEST_NATIVE_CRASH` | test |  | `runtime/src/main.cpp:1235` |
| `MKW_TEST_NO_POSE` | test |  | `runtime/src/hle/eight_view/menu_character_select.part.h:475` |
| `MKW_TEST_NO_VOICE` | test |  | `runtime/src/hle/eight_view/menu_character_select.part.h:456` |
| `MKW_TEST_PADS` | test | yes | `runtime/src/hle/eight_view_cpu_picks.cpp:113` |
| `MKW_TEST_PAD_DROP` | test |  | `runtime/src/hle/eight_view/race_input.part.h:272` |
| `MKW_TEST_PAD_START` | test |  | `runtime/src/hle/eight_view/race_input.part.h:280` |
| `MKW_TEST_ROUND_FROM_CHARS` | test |  | `runtime/src/hle/eight_view_picks.cpp:316` |
| `MKW_TEST_SKIP_INTRO` | test | yes | `runtime/src/hle/boot_race.cpp:493` (1 = with --race=, the opening pan / menu flyover skipped the game's own way; Pre-Playtest-Check race cases) |
| `MKW_TEST_SOUNDLOG` | diagnostic |  | `runtime/src/hle/eight_view/menu_team_select.part.h:591` |
| `MKW_TEST_STALE_VIEW` | test | yes | `runtime/src/hle/eight_view/stale_view.part.h` |
| `MKW_TWELVE_VIEW` | test |  | `runtime/src/hle/eight_view/screens.part.h:36` (12 screens in 4x3, doc 66 section 7) |
| `MKW_TEST_TRIGGER_LOG` | diagnostic | yes | `runtime/src/hle/input/trigger_feel.cpp:205` |
| `MKW_UNLOCK_ALL` | setting |  | `runtime/src/settings_overlay.cpp:1672` |
| `MKW_AUDIO_STATS` | diagnostic |  | `runtime/src/hle/eight_view/results_music.part.h:325` |
| `MKW_CAPTURE_DIR` | diagnostic | yes | `runtime/src/frame_capture.cpp:52` |
| `MKW_CAPTURE_FRAMES` | diagnostic |  | `runtime/src/frame_capture.cpp:103` |
| `MKW_CAPTURE_STEPS` | diagnostic | yes | `runtime/src/frame_capture.cpp:33` |
| `MKW_DRAW_REPLAY_PROFILE` | diagnostic |  | `runtime/src/hle/draw_replay.cpp:277` |
| `MKW_DRAW_REPLAY_STUDY` | diagnostic |  | `runtime/src/hle/draw_replay_study.cpp:45` |
| `MKW_DUAL_DISPLAY` | opt-in | no | `runtime/src/hle/eight_view/screens.part.h` (`DualDisplay`) and `aurora-main/lib/mirror.cpp` (L5, doc 91: `1` splits a 5-12 player race across two displays: the race renders double-wide, the player window shows screens 1 to N/2, the mirror window (opened by this switch) the rest. Menus stay one image on both. Not in the settings menu) |
| `MKW_DUMP_FST` | diagnostic |  | `runtime/src/hle/storage/dvd.cpp:743` |
| `MKW_EIGHT_VIEW_ALERTLOG` | diagnostic |  | `runtime/src/hle/eight_view/divider.part.h:203` |
| `MKW_EIGHT_VIEW_AUDIOLOG` | diagnostic |  | `runtime/src/hle/eight_view/audio_2d.part.h:194` |
| `MKW_EIGHT_VIEW_HUDLOG` | diagnostic |  | `runtime/src/hle/eight_view/hud.part.h:703` |
| `MKW_EIGHT_VIEW_LAKITULOG` | diagnostic |  | `runtime/src/hle/eight_view/lakitu.part.h:235` |
| `MKW_EIGHT_VIEW_NOTES` | diagnostic |  | `runtime/src/hle/eight_view_menu.cpp:141` |
| `MKW_EIGHT_VIEW_TABLECHECK` | diagnostic |  | `runtime/src/hle/eight_view/race_table.part.h:152` |
| `MKW_FRAME_PACE_EARLY` | opt-in |  | `runtime/src/hle/vi.cpp` (1 = 30 fps races present a few ms after the retrace, by what the renderer needs; a number from 2 = fixed ms; P17, not measured on a real display yet) |
| `MKW_VEHICLE_GRID` | opt-in |  | `runtime/src/hle/eight_view/menu_kart_select.part.h` (1 = the vehicle select as a grid across the middle; only with MKW_PICK_CARDS=0; names missing under some boxes) |
| `MKW_PACE_TRACE` | diagnostic |  | `runtime/src/hle/vi.cpp` (N = for N frames of a 30 fps race, where the game thread slept and when it handed over; plus late presents per second) |
| `MKW_FRAME_TRACE` | diagnostic |  | `runtime/src/perf_stats.cpp:142` |
| `MKW_GUEST_HEAP_CHECK` | diagnostic | yes | `runtime/src/hle/eight_view/heap_check.part.h:38` |
| `MKW_LOD_STUDY` | diagnostic |  | `runtime/src/hle/lod_study.cpp:62` |
| `MKW_LOD_STUDY_DIR` | diagnostic |  | `runtime/src/hle/lod_study.cpp:98` |
| `MKW_PAD_HEALTH` | diagnostic |  | `runtime/src/hle/input/pad_health.cpp` |
| `MKW_PERF_SAMPLE` | diagnostic |  | `runtime/src/perf_sampler.cpp:78` |
| `MKW_PERF_SAMPLE_DELAY` | diagnostic |  | `runtime/src/perf_sampler.cpp:446` |
| `MKW_PERF_SAMPLE_FOCUS` | diagnostic |  | `runtime/src/perf_sampler.cpp:273` |
| `MKW_PERF_SAMPLE_FUNC` | diagnostic |  | `runtime/src/perf_sampler.cpp:63` |
| `MKW_PERF_SAMPLE_THREAD` | diagnostic |  | `runtime/src/perf_sampler.cpp:494` |
| `MKW_PERF_SAMPLE_TOP` | diagnostic |  | `runtime/src/perf_sampler.cpp:387` |
| `MKW_PERF_SAMPLE_WINDOW` | diagnostic |  | `runtime/src/perf_sampler.cpp:447` |
| `MKW_PERF_STATS` | diagnostic | yes | `runtime/src/perf_stats.cpp:84` |
| `MKW_RACE_MEMDIFF` | diagnostic |  | `runtime/src/hle/race_determinism.cpp:420` |
| `MKW_RACE_STATE_TRACE` | diagnostic | yes | `runtime/src/hle/race_determinism.cpp:74` |
| `MKW_RACE_TRACE` | diagnostic |  | `runtime/src/hle/eight_view/tv_director.part.h:809` |
| `MKW_TEXTURE_DETAIL` | test |  | `runtime/include/runtime_config.h` (original or sharp: the F10 Texture detail choice for the run, not saved; doc 82) |
| `MKW_TIMEBASE_TRACE` | diagnostic |  | `runtime/src/timebase_trace.cpp:22` |
| `MKW_VIEW_CHECK` | diagnostic | yes | `runtime/src/hle/eight_view/stale_view.part.h` |

## Build-time switches (not environment variables)

Some kill switches change the generated code, so they are set when the game is built, not when it runs. (Our float passes 1 and 2 and their switches, `-DMKW_FLOAT_FAST_PATHS=0` and `--no-shadow-singles`, were replaced on Dec 10 by upstream #461's single-precision forms, which have no switch; doc 50.)

| Switch | Turns off | Where |
| --- | --- | --- |
| `--no-indirect-call-cache` (translator option on `translate-recursive` / `translate-mod`) | the indirect call site inline caches (doc 50, "Translator: the next win") | `translator/src/Translator.Cli/Program.cs`, `CxxLinearCodeGenerator.IndirectCallCache.cs` |
