# Audit: configuration, environment switches, settings menu, diagnostics

Read-only audit of `D:\mariokart_8_player\Wiicompiled` at HEAD `f6ef17a1` (branch `eight-player-split-screen`), aurora-main at `7a6030b`. Nothing was edited, built or run. Date: Dec 10, 2026.

**How claims are marked.** *Verified* = read in the code or produced by a grep/script over the tree (scripts are in this scratchpad: `inv.py`, `table.py`, `cfg.py`, `incl.py`, `funcs.py`). *Inferred* = a conclusion drawn from that evidence that was not executed or that depends on intent (for example "nobody uses this any more").

**Limits of the method.**
- "No script names it" means no file under `Launcher/` contains the name. `Pre-Playtest-Check.ps1 -Switch` and `MKW_CHECK_SWITCHES` pass arbitrary switches through, and session scratchpad scripts are not in the repo, so a switch can still be in use by hand. Every "obsolete candidate" needs a yes from the conductor before removal.
- File sizes differ from the brief: `runtime_config.h` is 1,652 lines (brief: 1,470), `settings_overlay.cpp` 3,629 (3,435), `main.cpp` 1,804 (1,644). The tree moved since the brief was written.
- `race_determinism.cpp` and `pipeline_popin_log.cpp` are in `runtime/src/hle/`, not `runtime/src/`.
- Nothing was timed. "Cost when off" is read from the code (what runs per frame), not measured.

---

## 1. Switch inventory (machine-checked)

Produced by grepping every `"MKW_*"`, `"AURORA_*"`, `"WIICOMPILED_*"` string literal in `runtime/src`, `runtime/include`, `runtime/tests`, `runtime/game`, `translator/` and `aurora-main/` (without `extern/`), plus every `getenv` / `SDL_getenv` / `GetEnvironmentVariable` / `EnvSwitches::Get` call, then joining with the `kSwitches` table in `runtime/src/env_switches.cpp:32-198`, with doc 47 and with the names found in `Launcher/` scripts.

### 1.1 Headline numbers (all verified)

| | Count |
|---|---|
| Entries in the registry (`env_switches.cpp` `kSwitches`) | **165** (Setting 12, Kill 31, OptIn 15, Test 68, Diagnostic 39) |
| `MKW_*` switches read in the runtime | 166 (the 165 plus `MKW_ALLOW_TEST_SWITCHES`) |
| `AURORA_*` switches read in aurora-main | **41**, every one added by the fork (all 41 appear in `git diff ea13f1d HEAD`), none registered |
| `WIICOMPILED_*` read by the runtime | 3 (`DISCORD_JOIN` upstream; `UPDATE_AVAILABLE`, `UPDATE_URL`) |
| Read sites using `EnvSwitches::Get` | 192 call sites |
| Read sites using raw `std::getenv` for a registered `MKW_*` name | 4 sites, 3 switches (see 1.3) |
| Registered but never read | 0 |
| Doc 47's own numbers | headline "111 `MKW_*` plus 9 `AURORA_*`"; its tier table sums to 116; backlog Q3 says "125 listed on Dec 9" |
| Switches that existed in upstream at the merge-base | 4: `MKW_DUMP_FST`, `MKW_FRAME_TRACE`, `MKW_PERF_STATS`, `WIICOMPILED_DISCORD_JOIN` |

So the fork added about 203 environment switches in roughly two weeks (first fork commit Nov 29; 749 commits since the merge-base).

### 1.2 Comparison with doc 47

**Registered in code, missing from doc 47 (38, verified):**
`MKW_BLOOM_STRENGTH`, `MKW_BLOOM_TRACE`, `MKW_CAPTURE_DRIFT_PAGE`, `MKW_DRAW_REPLAY_NATIVE`, `MKW_EIGHT_VIEW_ALERT_SCALE`, `MKW_EIGHT_VIEW_CAMERA`, `MKW_EIGHT_VIEW_CAMERALOG`, `MKW_EIGHT_VIEW_CULL_VIEW`, `MKW_EIGHT_VIEW_HUD_LAP_TOP`, `MKW_EIGHT_VIEW_HUD_ROW`, `MKW_EIGHT_VIEW_HUD_SOLVER`, `MKW_EIGHT_VIEW_ITEM_PARITY`, `MKW_EIGHT_VIEW_TV_GRAPHICS`, `MKW_EIGHT_VIEW_WIDE_GRIDS`, `MKW_LIGHT_ICONS`, `MKW_MENU_INTERPOLATION`, `MKW_MODS_DIR`, `MKW_NIGHT_RACER_LIGHTING`, `MKW_SHADER_WARMUP_WAIT`, `MKW_SIMPLE_LOG`, `MKW_SIMPLE_RT_TRICK`, `MKW_TEST_ALERT_MEASURE`, `MKW_TEST_CPU_CLASH`, `MKW_TEST_FAST`, `MKW_TEST_LIVE_VIDEO`, `MKW_TEST_POW`, `MKW_TEST_RESOLUTION`, `MKW_TEST_RESULTS_PAGES`, `MKW_TEST_SIMPLE`, `MKW_TEST_SIMPLE_RESETUP`, `MKW_TEST_STICK`, `MKW_TEST_TRIGGER`, `MKW_TWELVE_BATTLE`, `MKW_TWELVE_LAKITU`, `MKW_TWELVE_NO_PICKS`, `MKW_TWELVE_PICK_ROUND`, `MKW_TWELVE_TEN`, `MKW_WIPE_TWELVE_FIX`.

**All 41 `AURORA_*` switches are missing from doc 47** (it says "plus 9" and lists none).

**In doc 47 but gone from the code:** none. Every switch the doc's table names still exists. (Its "Read at" line numbers are stale, for example `core_placement.cpp:488` is now `:685`.)

**Read in code but not registered (verified):**
- `MKW_ALLOW_TEST_SWITCHES` (by design: `env_switches.cpp:258`).
- All 41 `AURORA_*`. `EnvSwitches::MkwVariables()` only looks at names starting with `MKW_` (`env_switches.cpp:240`), so an `AURORA_*` variable is never logged at start-up, never shown in the on-screen "switches in effect" line, never caught as a typo, and the two `AURORA_TEST_*` ones are outside the test-switch gate.
- `AURORA_FORCE_ANISO` is also read by the runtime itself, with raw `getenv` (`main.cpp:1609`).
- `WIICOMPILED_UPDATE_AVAILABLE`, `WIICOMPILED_UPDATE_URL`, `WIICOMPILED_DISCORD_JOIN` (launcher-to-game protocol, fine as they are).

**Registered but read around the registry (verified, a real gap):** `MKW_GLOW` (`runtime_config.h:1346`, `settings_overlay.cpp:2134`), `MKW_NIGHT_RACER_LIGHTING` (`runtime_config.h:1385`, `:1404`) and `MKW_TEST_RESOLUTION` (`runtime_config.h:1170`) use raw `std::getenv`. All three are Test tier. They are first read from static initializers in `settings_overlay.cpp` (`g_resolutionScale` line 115, `g_bloomStrength` 190, `g_nightRacerLighting` 205, `g_bloomRacerMask` 207), which run before `main`, so before `EnvSwitches::Apply` (`main.cpp:1526`) removes test switches from the environment. `GlowOverride()` caches its answer in a function static. *Inferred consequence (not run):* in a windowed game without `MKW_ALLOW_TEST_SWITCHES`, the log says "IGNORED" for `MKW_GLOW` while the glow override is in fact applied; `MKW_NIGHT_RACER_LIGHTING` and `MKW_TEST_RESOLUTION` are half applied (the menu's cached value took the override, later reads see the saved setting). This is exactly the event-night leak the registry was built to stop (doc 47 "Why").

**Tier errors in the registry (verified against the read site):**

| Switch | Registered as | What the code does |
|---|---|---|
| `MKW_EIGHT_VIEW_COINMATRIX` | Kill | opt-in: only `=1` turns it on (`coin_matrix.part.h:40-43`). A test scenario, so it should be Test |
| `MKW_SND_NATIVE_VOICE` | OptIn | default is native; `=0` goes back to translated (`snd_voice_native.cpp:55-59`). A kill switch |
| `MKW_EIGHT_VIEW_HUD_SOLVER` | Test | default on, `=0` off (`hud_layout.part.h:309-312`). A kill switch, and being Test tier it is silently dropped in windowed play |
| `MKW_LOD_SCALE_CULL` | OptIn | default on (`lod_study.cpp:91-93`); only matters with `MKW_LOD_SCALE` |
| `MKW_CORE_PLACEMENT`, `MKW_PROCESS_PRIORITY`, `MKW_TRIGGER_CLICK`, `MKW_EIGHT_VIEW_CAMERA` | Setting | no Config.toml key and no F10 control exists for any of them; they are env-only overrides of default-on behaviour |

The tier matters: Kill/OptIn/Test show the on-screen warning, Setting and Diagnostic do not, and Test is dropped outside `--headless`.

**Stale names in the other docs (verified):** 55 `MKW_*`/`AURORA_*` names appear somewhere under `docs/` but nowhere in code or scripts, for example `MKW_GX_COPYTEX_DEFER` (5 docs; doc 36 still describes it as a live switch, "on since Dec 2"), `MKW_PIN_THREADS` (3), `MKW_EIGHT_VIEW_PADS_LOCAL` (3), `MKW_EXP_TRICK_LOG` (5), `MKW_SND_NATIVE_LOOPS`, `AURORA_PIPE_STATS`. So switches do get retired, but only the code remembers.

### 1.3 Classes and totals

Classes: **S** supported user setting, **D** developer diagnostic, **K** compatibility kill-switch, **E** active experiment, **T** test harness hook, **O** obsolete candidate for removal.

| Class | Count |
|---|---|
| Supported user setting (S) | 13 |
| Developer diagnostic (D) | 42 |
| Compatibility kill-switch (K) | 32 |
| Active experiment (E) | 12 |
| Test harness hook (T) | 79 |
| Obsolete candidate (O) | 32 |
| **Total** | **210** |

The class of each switch is my assignment (start from the registry tier, then corrected by reading the read site; every Kill and OptIn read site was read, Test and Diagnostic defaults are taken from the tier). The "Default" column is verified for K/E/O rows and inferred from the tier for T/D rows.

Other facts about the classes (verified by the join):
- 31 of the 79 test hooks are named by no Launcher script (manual use only).
- 10 of the 42 diagnostics are named by a script.
- Only 5 of the 32 kill switches are named by a script (`MKW_CORE_PLACEMENT`, `MKW_EIGHT_VIEW_DRIVER_RINGS`, `MKW_GX_VTX_SHADOW_DL`, `MKW_TRIGGER_CLICK`, `AURORA_INTERP_REPLAY_TASKS`).
- Three opt-in switches are effectively the shipped configuration already: `Merge-Branch.ps1:96`, `Remote-Build.ps1:104`, `Train-Pgo.ps1:105` and the PGO profile `runtime/pgo/mkwii-ntsc-u.json:15-18` all set `AURORA_GEOMETRY_REUSE=1`, `MKW_GX_DL_DIGEST=generation`, `MKW_DRAW_REPLAY=1`. The checks and the PGO training run with them; a player who starts the exe without them runs a path that is neither checked nor profile-trained. This is P14's point, and it is the highest-value retirement: make the first two the default (P14 names them), keep `=0`/`=check`.

### 1.4 Full table

| Switch | Read at | Default | Registered (tier) | Config.toml key / F10 | In doc 47 | Launcher scripts naming it | Class | Note / evidence |
|---|---|---|---|---|---|---|---|---|
| `MKW_AUDIO_STATS` | src/hle/eight_view/results_music.part.h:392; src/hle/eight_view/results_music.part.h:549 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_AX_PB_PREFETCH` | src/hle/audio/audio.cpp:32 | on (=0 turns off) | yes (Kill) | - | yes | - | O | default-on prefetch, no check mode, no script, 2 doc mentions (inferred: no reported problem) |
| `MKW_BLOOM_STRENGTH` | src/hle/gx/gx_bloom.cpp:91 | unset = no effect | yes (Test) | [video] bloom_strength; F10 Glow | NO | Pre-Playtest-Check.ps1 | T |  |
| `MKW_BLOOM_TRACE` | src/hle/gx/gx_bloom.cpp:42 | off | yes (Diagnostic) | - | NO | - | D |  |
| `MKW_BOOT_SECTION` | src/hle/boot_race.cpp:88; src/hle/boot_race.cpp:360 | unset = no effect | yes (Test) | - | yes | Bench-Race.ps1, Build-Pgo.ps1, Capture-ItemHud.ps1, Night-Timing.ps1, Perf-Guard.ps1, Pre-Playtest-Check.ps1, Test-CoinMatrix.ps1, Test-ControllerRules.ps1, Test-SimDiff.ps1, Train-Pgo.ps1, Visual-Check.ps1 | T |  |
| `MKW_CAPTURE_DIR` | src/frame_capture.cpp:53; src/frame_capture.cpp:76; src/frame_capture.cpp:112 (+3 more) | "captures" | yes (Diagnostic) | - | yes | Capture-ItemHud.ps1, Pre-Playtest-Check.ps1, Remote-Build.ps1, Remote-Check.ps1, Visual-Check.ps1 | D |  |
| `MKW_CAPTURE_DRIFT_PAGE` | src/hle/eight_view/menu_drift_select.part.h:436 | off | yes (Diagnostic) | - | NO | - | O | one-off capture trigger; not in doc 47, 1 doc mention, no script |
| `MKW_CAPTURE_FRAMES` | src/frame_capture.cpp:131 | off | yes (Diagnostic) | - | yes | Pre-Playtest-Check.ps1 | D |  |
| `MKW_CAPTURE_STEPS` | src/frame_capture.cpp:34 | off | yes (Diagnostic) | - | yes | Capture-ItemHud.ps1, Pre-Playtest-Check.ps1, Remote-Build.ps1, Remote-Check.ps1, Visual-Check.ps1 | D |  |
| `MKW_CORE_PLACEMENT` | src/core_placement.cpp:685 | on (flat/log/0 variants) | yes (Setting) | - | yes | Bench-Race.ps1, Perf-Guard.ps1, Train-Pgo.ps1 | K | registered as setting, but no Config.toml key or F10 control: an env-only override of a default-on feature |
| `MKW_DRAW_REPLAY` | src/hle/draw_replay.cpp:96 | off (=1, =check ...) | yes (OptIn) | - | yes | Merge-Branch.ps1, Remote-Build.ps1, Train-Pgo.ps1 | E |  |
| `MKW_DRAW_REPLAY_BYREF` | src/hle/draw_replay.cpp:762 | on (=0 turns off) | yes (Kill) | - | yes | - | E | kill switch inside the opt-in draw-replay experiment |
| `MKW_DRAW_REPLAY_NATIVE` | src/hle/draw_replay.cpp:597 | on (=0 turns off) | yes (Kill) | - | NO | - | E | kill switch inside the opt-in draw-replay experiment |
| `MKW_DRAW_REPLAY_PROFILE` | src/hle/draw_replay.cpp:358 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_DRAW_REPLAY_STUDY` | src/hle/draw_replay_study.cpp:46 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_DUMP_FST` | src/hle/storage/dvd.cpp:747 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_EIGHT_VIEW` | src/hle/eight_view_mode.cpp:85 | unset = no effect | yes (Test) | - | yes | Bench-Race.ps1, Build-Pgo.ps1, Capture-ItemHud.ps1, Night-Timing.ps1, Perf-Guard.ps1, Pre-Playtest-Check.ps1, Test-CoinMatrix.ps1, Test-ControllerRules.ps1, Test-SimDiff.ps1, Test-Slot.ps1, Test-TriggerStop.ps1, Train-Pgo.ps1, Visual-Check.ps1 | T |  |
| `MKW_EIGHT_VIEW_ALERTLOG` | src/hle/eight_view/divider.part.h:329 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_EIGHT_VIEW_ALERT_SCALE` | src/hle/eight_view/divider.part.h:242 | on (=0 turns off) | yes (Kill) | - | NO | - | O | =0 restores "the fixed size from before" (divider.part.h:240); not in doc 47, no doc mentions it, no script |
| `MKW_EIGHT_VIEW_AUDIOLOG` | src/hle/eight_view/audio_2d.part.h:205; src/hle/eight_view/audio_3d.part.h:448 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_EIGHT_VIEW_BATTLE` | src/settings_overlay.cpp:1797; src/hle/eight_view_mode.cpp:154 | the saved setting | yes (Setting) | [eight_player] battle; F10 Players | yes | Pre-Playtest-Check.ps1, Test-CoinMatrix.ps1 | S |  |
| `MKW_EIGHT_VIEW_CAMERA` | src/hle/eight_view/screens.part.h:804 | full (fov / off) | yes (Setting) | - | NO | - | K | registered as setting, but no Config.toml key or F10 control: an env-only override of a default-on feature |
| `MKW_EIGHT_VIEW_CAMERALOG` | src/hle/eight_view/detail_culling.part.h:549; src/hle/eight_view/detail_culling.part.h:611 | off | yes (Diagnostic) | - | NO | - | D |  |
| `MKW_EIGHT_VIEW_COINMATRIX` | src/hle/eight_view/coin_matrix.part.h:40 | off (=1 on) | yes (Kill) | - | yes | Pre-Playtest-Check.ps1, Test-CoinMatrix.ps1 | T | MIS-TIERED: registered Kill, code is opt-in (=1 turns on, coin_matrix.part.h:40); test scenario for Test-CoinMatrix.ps1 |
| `MKW_EIGHT_VIEW_CULL` | src/hle/eight_view/detail_culling.part.h:497 | on (=0 turns off) | yes (Kill) | - | yes | - | K |  |
| `MKW_EIGHT_VIEW_CULL_VIEW` | src/hle/eight_view/detail_culling.part.h:605 | off | yes (OptIn) | - | NO | Night-Timing.ps1 | E |  |
| `MKW_EIGHT_VIEW_DRIVER_NEAR` | src/hle/eight_view/detail_culling.part.h:909 | on (=0 turns off) | yes (Kill) | - | yes | - | K |  |
| `MKW_EIGHT_VIEW_DRIVER_RANDOM` | src/hle/eight_view/detail_culling.part.h:967 | on (=0 turns off) | yes (Kill) | - | yes | - | K |  |
| `MKW_EIGHT_VIEW_DRIVER_RINGS` | src/hle/eight_view/detail_culling.part.h:1562 | on (=0 turns off) | yes (Kill) | - | yes | Test-StaleView.ps1 | K |  |
| `MKW_EIGHT_VIEW_HUDLOG` | src/hle/eight_view/hud.part.h:665; src/hle/eight_view/hud.part.h:892; src/hle/eight_view/hud.part.h:913 (+1 more) | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_EIGHT_VIEW_HUD_LAP_TOP` | src/hle/eight_view/hud_layout.part.h:247 | unset = no effect | yes (Test) | - | NO | - | O | layout "tried Dec 9-10", user chose the base-game layout Dec 10 (hud_layout.part.h:240-244); no script |
| `MKW_EIGHT_VIEW_HUD_ROW` | src/hle/eight_view/hud_layout.part.h:254 | unset = no effect | yes (Test) | - | NO | - | O | as HUD_LAP_TOP: rejected alternative layout |
| `MKW_EIGHT_VIEW_HUD_SOLVER` | src/hle/eight_view/hud_layout.part.h:309 | on (=0 off) | yes (Test) | - | NO | - | K | MIS-TIERED: registered Test, code is default-on with =0 off (hud_layout.part.h:309) |
| `MKW_EIGHT_VIEW_ITEM_PARITY` | src/hle/eight_view/detail_culling.part.h:213 | on (=0 turns off) | yes (Kill) | - | NO | - | K |  |
| `MKW_EIGHT_VIEW_ITEM_SOUND_BANK` | src/hle/eight_view/race_input.part.h:43 | on (=0 turns off) | yes (Kill) | - | yes | - | K |  |
| `MKW_EIGHT_VIEW_LAKITULOG` | src/hle/eight_view/lakitu.part.h:490 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_EIGHT_VIEW_NOTES` | src/hle/eight_view_menu.cpp:184 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_EIGHT_VIEW_PADS` | src/hle/eight_view/pads.part.h:61 | unset = no effect | yes (Test) | - | yes | Bench-Race.ps1, Build-Pgo.ps1, Capture-ItemHud.ps1, Night-Timing.ps1, Perf-Guard.ps1, Pre-Playtest-Check.ps1, Test-CoinMatrix.ps1, Test-Slot.ps1, Train-Pgo.ps1, Visual-Check.ps1 | T |  |
| `MKW_EIGHT_VIEW_PADS_CPU` | src/hle/eight_view/pads.part.h:83; src/hle/eight_view/race_input.part.h:336 | unset = no effect | yes (Test) | - | yes | Bench-Race.ps1, Build-Pgo.ps1, Capture-ItemHud.ps1, Night-Timing.ps1, Perf-Guard.ps1, Pre-Playtest-Check.ps1, Test-CoinMatrix.ps1, Train-Pgo.ps1, Visual-Check.ps1 | T |  |
| `MKW_EIGHT_VIEW_SHARED_KARTS` | src/hle/eight_view/menu_drift_select.part.h:472; src/hle/eight_view/menu_drift_select.part.h:473; src/hle/eight_view/menu_kart_select.part.h:713 (+1 more) | on (=0 turns off) | yes (Kill) | - | yes | - | O | default-on menu page since before Dec 6 (doc 47 table); no script; =0 keeps an older per-player page path alive (inferred) |
| `MKW_EIGHT_VIEW_SHARED_TEAMS` | src/hle/eight_view/menu_team_select.part.h:53; src/hle/eight_view/menu_team_select.part.h:54 | on (=0 turns off) | yes (Kill) | - | yes | - | O | as SHARED_KARTS |
| `MKW_EIGHT_VIEW_SIX` | src/settings_overlay.cpp:1794; src/hle/eight_view/screens.part.h:19 | the saved setting | yes (Setting) | [eight_player] six_screen; F10 Players | yes | - | S |  |
| `MKW_EIGHT_VIEW_SPECTATE` | src/hle/eight_view/screens.part.h:417 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_EIGHT_VIEW_SPECTATOR_DETAIL` | src/hle/eight_view/detail_culling.part.h:20 | on (=0 turns off) | yes (Kill) | - | yes | - | K |  |
| `MKW_EIGHT_VIEW_TABLECHECK` | src/hle/eight_view/race_table.part.h:157 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_EIGHT_VIEW_TV_DIRECTOR` | src/hle/eight_view/tv_director.part.h:23 | on (=0 turns off) | yes (Kill) | - | yes | - | K |  |
| `MKW_EIGHT_VIEW_TV_GRAPHICS` | src/hle/eight_view/tv_tower_rows.part.h:50 | off | yes (OptIn) | - | NO | - | E |  |
| `MKW_EIGHT_VIEW_TV_LIVE_SCALE` | src/hle/eight_view/hud.part.h:549 | 0.10 | yes (OptIn) | - | yes | - | O | tuning knob of the TV graphics that are off by default since Dec 9; no script |
| `MKW_EIGHT_VIEW_TV_TOWER` | src/hle/eight_view/tv_tower_rows.part.h:57 | on (=0 turns off) | yes (Kill) | - | yes | - | O | kill switch that only acts when MKW_EIGHT_VIEW_TV_GRAPHICS=1 (tv_tower_rows.part.h:57); TV graphics off by default since Dec 9 |
| `MKW_EIGHT_VIEW_WIDE_GRIDS` | src/hle/eight_view/screens.part.h:106 | on (=0 turns off) | yes (Kill) | - | NO | - | K |  |
| `MKW_EXP_BOOT_BIKES` | src/hle/boot_race.cpp:200 | unset = no effect | yes (Test) | - | yes | Test-SimpleControls.ps1 | T |  |
| `MKW_EXP_GIVE` | src/hle/eight_view/items.part.h:381 | unset = no effect | yes (Test) | - | yes | Capture-ItemHud.ps1 | T |  |
| `MKW_EXP_ITEM` | src/hle/eight_view/items.part.h:337 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_EXP_KART_FLAGS` | src/hle/kart_flags_probe.cpp:32 | unset = no effect | yes (Test) | - | yes | - | O | research probe for the Simple controls (doc 43), which shipped; whole file kart_flags_probe.cpp (104 lines) exists for it; no script |
| `MKW_EXP_LOGIC_RATE` | src/hle/split_screen_experiment.cpp:563 | unset = no effect | yes (Test) | - | yes | - | O | one-off log of race steps per second; MKW_PERF_STATS covers it; no script (inferred) |
| `MKW_EXP_PAD1_SCRIPT` | src/hle/input/pad.cpp:447 | unset = no effect | yes (Test) | - | yes | Pre-Playtest-Check.ps1 | T |  |
| `MKW_EXP_PAD5_HOLD` | src/hle/eight_view/items.part.h:396; src/hle/input/pad.cpp:745 | unset = no effect | yes (Test) | - | yes | - | O | as EXP_SWAP_PAD1_PAD5; no script (inferred) |
| `MKW_EXP_PAD_HOLD_A` | src/hle/input/pad.cpp:434 | unset = no effect | yes (Test) | - | yes | Test-SimpleControls.ps1 | T |  |
| `MKW_EXP_POW_FRAME` | src/hle/eight_view/items.part.h:273 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_EXP_RUMBLE_LOG` | src/hle/input/pad.cpp:717 | unset = no effect | yes (Test) | - | yes | - | O | one-off rumble trace; no script (inferred) |
| `MKW_EXP_SLOW_FROM` | src/hle/split_screen_experiment.cpp:395 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_EXP_SLOW_MS` | src/hle/split_screen_experiment.cpp:409 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_EXP_SLOW_TO` | src/hle/split_screen_experiment.cpp:399 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_EXP_SWAP_PAD1_PAD5` | src/hle/input/pad.cpp:636 | unset = no effect | yes (Test) | - | yes | - | O | bring-up aid from before real pads 5-8 / MKW_TEST_PADS existed; no script (inferred) |
| `MKW_EXP_THUNDER_SCREEN` | src/hle/eight_view/items.part.h:313 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_EXP_WIPE_FRAME` | src/hle/eight_view/wipe.part.h:50 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_EXP_WIPE_SCREEN` | src/hle/eight_view/wipe.part.h:55 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_EXTRA_PADS_FROM_PORT1` | src/hle/input/pad.cpp:758 | unset = no effect | yes (Test) | - | yes | - | O | as EXP_SWAP_PAD1_PAD5; no script (inferred) |
| `MKW_FRAMERATE` | src/hle/split_screen_experiment.cpp:106 | the saved setting | yes (Setting) | [video] split_screen_frame_rate; F10 Frame rate | yes | Bench-Race.ps1, Build-Pgo.ps1, Night-Timing.ps1, Perf-Guard.ps1, Pre-Playtest-Check.ps1, Train-Pgo.ps1, Visual-Check.ps1 | S |  |
| `MKW_FRAMERATE_SWITCH_AT_FRAME_END` | src/hle/split_screen_experiment.cpp:334 | on (=0 turns off) | yes (Kill) | - | yes | - | K |  |
| `MKW_FRAME_INTERPOLATION` | src/settings_overlay.cpp:3172 | the saved setting | yes (Setting) | [video] frame_interpolation_fps; F10 Frame rate | yes | - | S |  |
| `MKW_FRAME_PACE_EARLY` | src/hle/vi.cpp:643 | off (1 adaptive, >=2 fixed ms) | yes (OptIn) | - | yes | - | E |  |
| `MKW_FRAME_TRACE` | src/perf_stats.cpp:143 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_GLITCH_DARK_FRAMES` | src/glitch_recorder.cpp:261 | on (=0 turns off) | yes (Kill) | - | yes | - | K |  |
| `MKW_GLITCH_RECORDER` | src/glitch_recorder.cpp:115; src/glitch_recorder.cpp:449 | on (=0 off; N>1 = test dump at frame N) | yes (Kill) | F7 dumps it | yes | - | K |  |
| `MKW_GLOW` | src/settings_overlay.cpp:2134; include/runtime_config.h:1346 | unset = no effect | yes (Test); READ WITH RAW getenv | [video] bloom_strength + bloom_soft_threshold + bloom_modern_blur + disabled_post_processing_paths; F10 Glow | yes | Pre-Playtest-Check.ps1 | T |  |
| `MKW_GUEST_HEAP_CHECK` | src/hle/eight_view/heap_check.part.h:38 | off | yes (Diagnostic) | - | yes | Pre-Playtest-Check.ps1 | D |  |
| `MKW_GX_DL_DIGEST` | src/hle/gx/gx_dl.cpp:941 | always digest (generation / check) | yes (OptIn) | - | yes | Merge-Branch.ps1, Remote-Build.ps1, Train-Pgo.ps1 | E |  |
| `MKW_GX_FIFO_FAST` | src/hle/gx/gx_stubs.cpp:35 | on (=0 turns off) | yes (Kill) | - | yes | - | O | default on since Dec 2 (doc 36: "kept as exact and simpler", gain within noise); no check mode; no script sets it |
| `MKW_GX_LAYOUT_HASH` | src/hle/gx/gx_dl.cpp:555 | by parts (full / check) | yes (Kill) | - | yes | - | K |  |
| `MKW_GX_VTX_SHADOW` | src/hle/gx/gx_vtx_shadow.cpp:31 | on (=0, =check) | yes (Kill) | - | yes | - | K |  |
| `MKW_GX_VTX_SHADOW_DL` | src/hle/gx/gx_vtx_shadow.cpp:475 | on (=0 turns off) | yes (Kill) | - | yes | Bench-Race.ps1, Visual-Check.ps1 | K |  |
| `MKW_GX_VTX_SHADOW_DLCACHE` | src/hle/gx/gx_dl.cpp:973 | on (=0 turns off) | yes (Kill) | - | yes | - | O | same as _FAST; no script; MKW_GX_VTX_SHADOW_DL=0 already disables the path it caches |
| `MKW_GX_VTX_SHADOW_FAST` | src/hle/gx/gx_vtx_shadow.cpp:301 | on (=0 turns off) | yes (Kill) | - | yes | - | O | sub-switch of the vertex-state copy, on since Dec 2 (doc 36); no script; parent MKW_GX_VTX_SHADOW keeps =0/check |
| `MKW_GX_VTX_SHADOW_INLINE` | src/hle/gx/gx_vtx_shadow.cpp:418 | on (=0 turns off) | yes (Kill) | - | yes | - | O | same as _FAST; no script; parent switch keeps =0/check |
| `MKW_HUD_GROUP_NATIVE` | src/hle/hud_control_group.cpp:38 | native (=0, =check) | yes (Kill) | - | yes | - | K |  |
| `MKW_HUD_SIZE` | src/settings_overlay.cpp:1765; src/hle/eight_view/hud.part.h:74 | the saved setting | yes (Setting) | [eight_player] hud_size; F10 Players | yes | - | S |  |
| `MKW_HUMAN_PLAYERS` | src/hle/boot_race.cpp:131 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_LIGHT_ICONS` | src/hle/eight_view/menu_connect.part.h:38; src/hle/eight_view/reconnect.part.h:28 | square (=round) | yes (OptIn) | - | NO | - | O | alternative icon set (=round); no doc, no script (inferred: a decided look) |
| `MKW_LOD_KART_FAR` | src/hle/lod_study.cpp:338; src/hle/eight_view/detail_culling.part.h:2484 | keep (=hide) | yes (OptIn) | - | yes | - | O | =hide variant: doc 36 "not measurable; racer pops out"; the default (keep) is the shipped fix; no script |
| `MKW_LOD_SCALE` | src/hle/lod_study.cpp:76 | 1.0 | yes (OptIn) | - | yes | - | O | doc 36 (Dec 5): "in progress, switch off", effect not measurable; no script since (inferred parked) |
| `MKW_LOD_SCALE_CULL` | src/hle/lod_study.cpp:91 | on (only matters with MKW_LOD_SCALE) | yes (OptIn) | - | yes | - | E | sub-switch of MKW_LOD_SCALE; default on (registered OptIn) |
| `MKW_LOD_STUDY` | src/hle/lod_study.cpp:63 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_LOD_STUDY_DIR` | src/hle/lod_study.cpp:99 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_MENU_BOOT` | src/hle/boot_menu.cpp:117; src/hle/eight_view/menu_texts.part.h:613; src/env_switches.cpp:290 | unset = no effect | yes (Test) | - | yes | Pre-Playtest-Check.ps1 | T |  |
| `MKW_MENU_INTERPOLATION` | src/hle/split_screen_experiment.cpp:474 | unset = no effect | yes (Test) | - | NO | - | T |  |
| `MKW_MENU_RULES` | src/hle/boot_menu.cpp:128 | unset = no effect | yes (Test) | - | yes | Pre-Playtest-Check.ps1 | T |  |
| `MKW_MODS_DIR` | src/hle/storage/riivolution.cpp:141; src/mods/mods_dir.cpp:51 | off | yes (OptIn) | - | NO | - | S | user-facing (mods folder / F10 checkbox) |
| `MKW_NIGHT_RACER_LIGHTING` | include/runtime_config.h:1385; include/runtime_config.h:1404 | unset = no effect | yes (Test); READ WITH RAW getenv | [video] night_racer_lighting (+ bloom_racer_mask); F10 Picture | NO | - | T |  |
| `MKW_PACE_TRACE` | src/hle/vi.cpp:230 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_PAD_HEALTH` | src/hle/input/pad_health.cpp:115 | off | yes (Diagnostic) | F10 Controllers checkbox (not saved) | yes | - | D |  |
| `MKW_PAD_WIRELESS_FRIENDLY` | src/hle/input/pad_health.cpp:119 | off | yes (OptIn) | F10 Controllers checkbox | yes | - | S | user-facing (mods folder / F10 checkbox) |
| `MKW_PERF_SAMPLE` | src/perf_sampler.cpp:79 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_PERF_SAMPLE_DELAY` | src/perf_sampler.cpp:484 | 40 s | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_PERF_SAMPLE_FOCUS` | src/perf_sampler.cpp:309 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_PERF_SAMPLE_FUNC` | src/perf_sampler.cpp:64 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_PERF_SAMPLE_THREAD` | src/perf_sampler.cpp:532 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_PERF_SAMPLE_TOP` | src/perf_sampler.cpp:423 | 40 | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_PERF_SAMPLE_WINDOW` | src/perf_sampler.cpp:485 | 30 s | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_PERF_STATS` | src/perf_stats.cpp:85; src/hle/split_screen_experiment.cpp:306; src/hle/vi.cpp:921 | off | yes (Diagnostic) | - | yes | Bench-Race.ps1 | D |  |
| `MKW_PROCESS_PRIORITY` | src/main.cpp:168 | above normal | yes (Setting) | - | yes | - | K | registered as setting, but no Config.toml key or F10 control: an env-only override of a default-on feature |
| `MKW_RACE_DETERMINISTIC` | src/hle/deterministic_clock.cpp:29; src/hle/race_determinism.cpp:34 | unset = no effect | yes (Test) | - | yes | Capture-ItemHud.ps1, Perf-Guard.ps1, Pre-Playtest-Check.ps1, Test-SimDiff.ps1, Visual-Check.ps1 | T |  |
| `MKW_RACE_MEMDIFF` | src/hle/race_determinism.cpp:460 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_RACE_PLAY` | src/hle/race_determinism.cpp:337 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_RACE_RECORD` | src/hle/race_determinism.cpp:330 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_RACE_REWIND` | src/hle/race_determinism.cpp:513 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_RACE_STATE_TRACE` | src/hle/race_determinism.cpp:77; src/hle/race_determinism.cpp:668 | off | yes (Diagnostic) | - | yes | Test-SimDiff.ps1 | D |  |
| `MKW_RACE_TRACE` | src/hle/eight_view/tv_director.part.h:830; src/hle/eight_view/tv_tower.part.h:415 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_SHADER_WARMUP_WAIT` | src/main.cpp:966; src/settings_overlay.cpp:3493 | on (=0 turns off) | yes (Kill) | - | NO | - | K |  |
| `MKW_SIMPLE_LOG` | src/hle/input/simple_controls.cpp:45 | off | yes (Diagnostic) | - | NO | Test-SimpleControls.ps1 | D |  |
| `MKW_SIMPLE_RT_TRICK` | src/hle/input/simple_controls.cpp:261 | off | yes (OptIn) | - | NO | Test-SimpleControls.ps1 | E |  |
| `MKW_SND_NATIVE_VOICE` | src/hle/audio/snd_voice_native.cpp:55 | native (=0 translated, =check) | yes (OptIn) | - | yes | - | K | MIS-TIERED: registered OptIn, code default is Native (=0 translated, =check; snd_voice_native.cpp:55) |
| `MKW_SOLO_PLAYER` | src/settings_overlay.cpp:1844; src/hle/input/pad.cpp:342 | the saved setting | yes (Setting) | [eight_player] solo_player; F10 Testing | yes | - | S |  |
| `MKW_SOLO_TESTING` | src/settings_overlay.cpp:1820; src/hle/input/pad.cpp:291; src/hle/input/pad.cpp:314 (+4 more) | the saved setting | yes (Setting) | [eight_player] solo_testing; F10 Testing | yes | Pre-Playtest-Check.ps1 | S |  |
| `MKW_TEST_ALERT_MEASURE` | src/hle/eight_view/divider.part.h:309 | off | yes (Diagnostic) | - | NO | Capture-ItemHud.ps1 | D |  |
| `MKW_TEST_CPU_CLASH` | src/hle/eight_view_cpu_picks.cpp:208 | unset = no effect | yes (Test) | - | NO | Pre-Playtest-Check.ps1 | T |  |
| `MKW_TEST_END_RACE` | src/hle/eight_view/items.part.h:432 | unset = no effect | yes (Test) | - | yes | Capture-ItemHud.ps1, Pre-Playtest-Check.ps1, Test-CoinMatrix.ps1, Test-SimDiff.ps1 | T |  |
| `MKW_TEST_FAST` | src/hle/vi.cpp:173 | unset = no effect | yes (Test) | - | NO | Pre-Playtest-Check.ps1 | T |  |
| `MKW_TEST_FRAMERATE_FLIP` | src/hle/split_screen_experiment.cpp:372 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_TEST_HEAP_OVERRUN` | src/hle/eight_view/heap_check.part.h:235 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_TEST_HOLD` | src/hle/input/trigger_feel.cpp:91 | unset = no effect | yes (Test) | - | yes | Test-TriggerStop.ps1 | T |  |
| `MKW_TEST_JUMP_PAGE` | src/hle/eight_view/menu_kart_select.part.h:422; src/hle/eight_view/menu_texts.part.h:760 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_TEST_KART_DIFF` | src/hle/eight_view/menu_kart_select.part.h:747 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_TEST_LIVE_VIDEO` | src/settings_overlay.cpp:3570 | unset = no effect | yes (Test) | drives F10 msaa / per-pixel live changes | NO | - | T |  |
| `MKW_TEST_MENU_PLAYERS` | src/hle/eight_view_mode.cpp:111; src/hle/eight_view/main_menu.part.h:565; src/hle/eight_view/menu_texts.part.h:130 (+1 more) | unset = no effect | yes (Test) | - | yes | Capture-ItemHud.ps1, Pre-Playtest-Check.ps1, Test-CoinMatrix.ps1, Test-ControllerRules.ps1, Test-SimDiff.ps1 | T |  |
| `MKW_TEST_NATIVE_CRASH` | src/main.cpp:1291 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_TEST_NO_POSE` | src/hle/eight_view/menu_character_select.part.h:491 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_TEST_NO_VOICE` | src/hle/eight_view/menu_character_select.part.h:472 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_TEST_PADS` | src/hle/eight_view_cpu_picks.cpp:177; src/hle/eight_view_picks.cpp:834; src/hle/eight_view_picks.cpp:857 (+3 more) | unset = no effect | yes (Test) | - | yes | Pre-Playtest-Check.ps1, Test-ControllerRules.ps1, Test-SimpleControls.ps1, Test-Slot.ps1, Test-TriggerStop.ps1 | T |  |
| `MKW_TEST_PAD_DROP` | src/hle/eight_view/race_input.part.h:404; src/hle/eight_view/race_input.part.h:412; src/hle/eight_view/race_input.part.h:434 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_TEST_PAD_START` | src/hle/eight_view/race_input.part.h:420 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_TEST_POW` | src/hle/eight_view/items.part.h:290 | unset = no effect | yes (Test) | - | NO | Capture-ItemHud.ps1 | T |  |
| `MKW_TEST_RESOLUTION` | include/runtime_config.h:1170 | unset = no effect | yes (Test); READ WITH RAW getenv | [video] resolution_multiplier; F10 Picture | NO | - | T |  |
| `MKW_TEST_RESULTS_PAGES` | src/hle/eight_view/results_music.part.h:69 | unset = no effect | yes (Test) | - | NO | Pre-Playtest-Check.ps1 | T |  |
| `MKW_TEST_ROUND_FROM_CHARS` | src/hle/eight_view_picks.cpp:389 | unset = no effect | yes (Test) | - | yes | - | T |  |
| `MKW_TEST_SIMPLE` | src/hle/input/simple_controls.cpp:197 | unset = no effect | yes (Test) | - | NO | Test-SimpleControls.ps1 | T |  |
| `MKW_TEST_SIMPLE_RESETUP` | src/hle/eight_view/race_input.part.h:256 | unset = no effect | yes (Test) | - | NO | Test-SimpleControls.ps1 | T |  |
| `MKW_TEST_SOUNDLOG` | src/hle/eight_view/menu_team_select.part.h:595 | off | yes (Diagnostic) | - | yes | - | O | one-off log in the team-select page; 1 doc mention, no script (inferred) |
| `MKW_TEST_STALE_VIEW` | src/hle/eight_view/detail_culling.part.h:1373 | unset = no effect | yes (Test) | - | yes | Test-StaleView.ps1 | T |  |
| `MKW_TEST_STICK` | src/hle/input/simple_controls.cpp:249 | unset = no effect | yes (Test) | - | NO | Test-SimpleControls.ps1 | T |  |
| `MKW_TEST_TRIGGER` | src/hle/input/simple_controls.cpp:250 | unset = no effect | yes (Test) | - | NO | Test-SimpleControls.ps1 | T |  |
| `MKW_TEST_TRIGGER_LOG` | src/hle/input/trigger_feel.cpp:206 | off | yes (Diagnostic) | - | yes | Test-TriggerStop.ps1 | D |  |
| `MKW_TIMEBASE_TRACE` | src/timebase_trace.cpp:23 | off | yes (Diagnostic) | - | yes | - | D |  |
| `MKW_TRIGGER_CLICK` | src/hle/input/trigger_feel.cpp:65 | on (=0 off) | yes (Setting) | - | yes | Test-TriggerStop.ps1 | K | registered as setting, but no Config.toml key or F10 control: an env-only override of a default-on feature |
| `MKW_TWELVE_BATTLE` | src/hle/eight_view/screens.part.h:37 | unset = no effect | yes (Test) | - | NO | - | T |  |
| `MKW_TWELVE_LAKITU` | src/hle/eight_view/lakitu.part.h:206 | unset = no effect | yes (Test) | - | NO | - | T |  |
| `MKW_TWELVE_NO_PICKS` | src/hle/eight_view_picks.cpp:299 | unset = no effect | yes (Test) | - | NO | - | T |  |
| `MKW_TWELVE_PICK_ROUND` | src/hle/eight_view_menu.cpp:126 | unset = no effect | yes (Test) | - | NO | Pre-Playtest-Check.ps1 | T |  |
| `MKW_TWELVE_TEN` | src/hle/eight_view/screens.part.h:379 | unset = no effect | yes (Test) | - | NO | - | T |  |
| `MKW_TWELVE_VIEW` | src/hle/eight_view/screens.part.h:54 | unset = no effect | yes (Test) | - | yes | Capture-ItemHud.ps1, Night-Timing.ps1, Pre-Playtest-Check.ps1 | T |  |
| `MKW_UNLOCK_ALL` | src/settings_overlay.cpp:1805; src/hle/unlock_all.cpp:31 | the saved setting | yes (Setting) | [game] unlock_all; F10 Players | yes | - | S |  |
| `MKW_VIEW_CHECK` | src/hle/eight_view/detail_culling.part.h:1354 | off | yes (Diagnostic) | - | yes | Test-StaleView.ps1 | D |  |
| `MKW_VIEW_MATRIX_BATCH` | src/hle/eight_view/detail_culling.part.h:1686 | off (=1, =check) | yes (OptIn) | - | yes | Night-Timing.ps1 | E |  |
| `MKW_VI_DISPLAY_LOCK` | src/hle/vi.cpp:190 | on (=0 turns off) | yes (Kill) | - | yes | - | K |  |
| `MKW_WIPE_TWELVE_FIX` | src/hle/eight_view/wipe.part.h:562 | on (=0 turns off) | yes (Kill) | - | NO | - | O | code comment: "the old way, for before/after pictures" (wipe.part.h:560); no doc, no script |
| `MKW_ALLOW_TEST_SWITCHES` | src/env_switches.cpp:258; src/problem_report.cpp:53 | unset | no (the key itself, read by Apply) | - | yes | Test-ControllerRules.ps1 | T |  |
| `AURORA_ASSUME_FAST_DISPLAY` | aurora-main/lib/gfx/presentation.cpp:310 | off / unset | NO (registry only knows MKW_*) | - | NO | - | T |  |
| `AURORA_BLOOM_MODERN` | aurora-main/lib/gx/bloom.cpp:61 | off / unset | NO (registry only knows MKW_*) | [video] bloom_modern_blur; F10 Glow > Advanced | NO | Pre-Playtest-Check.ps1 | T |  |
| `AURORA_BLOOM_RACER_MASK` | aurora-main/lib/webgpu/gpu.cpp:457 | off / unset | NO (registry only knows MKW_*) | [video] bloom_racer_mask; F10 Glow > Advanced | NO | Pre-Playtest-Check.ps1 | T |  |
| `AURORA_BLOOM_SOFT` | aurora-main/lib/gx/bloom.cpp:57 | off / unset | NO (registry only knows MKW_*) | [video] bloom_soft_threshold; F10 Glow > Advanced | NO | Pre-Playtest-Check.ps1 | T |  |
| `AURORA_BRIGHTNESS_PROBE` | aurora-main/lib/aurora.cpp:678 | on (=0 off) | NO (registry only knows MKW_*) | - | NO | - | K |  |
| `AURORA_CAPTURE_PRESENTED` | aurora-main/lib/aurora.cpp:1058 | off / unset | NO (registry only knows MKW_*) | - | NO | - | T |  |
| `AURORA_CAPTURE_SLOTS` | aurora-main/lib/aurora.cpp:925 | off / unset | NO (registry only knows MKW_*) | - | NO | Pre-Playtest-Check.ps1 | T |  |
| `AURORA_DEVICE_LOCK` | aurora-main/lib/webgpu/gpu.cpp:1162 | on (=0 off) | NO (registry only knows MKW_*) | - | NO | - | K |  |
| `AURORA_FORCE_ANISO` | aurora-main/lib/gfx/texture.cpp:26; runtime/src/main.cpp:1609 | off / unset | NO (registry only knows MKW_*) | [video] force_anisotropy; F10 Picture | NO | - | O | duplicates [video] force_anisotropy, which is default true since Dec 8 (runtime_config.h:1431); read twice (main.cpp:1609, aurora texture.cpp:26); no script |
| `AURORA_GEOMETRY_REUSE` | aurora-main/lib/gx/command_processor.cpp:260 | off (=1, =check) | NO (registry only knows MKW_*) | - | NO | Merge-Branch.ps1, Remote-Build.ps1, Train-Pgo.ps1 | E |  |
| `AURORA_GPU_TIMING` | aurora-main/lib/webgpu/gpu.cpp:1147; aurora-main/lib/webgpu/gpu_prof.cpp:184 | off / unset | NO (registry only knows MKW_*) | - | NO | - | D |  |
| `AURORA_INDEX_ONCE` | aurora-main/lib/gx/command_processor.cpp:203 | off (=1, =check; forced on by GEOMETRY_REUSE) | NO (registry only knows MKW_*) | - | NO | - | O | forced on whenever AURORA_GEOMETRY_REUSE is on (command_processor.cpp:202); standalone mode has no user once reuse is the default |
| `AURORA_INPUT_THREAD` | aurora-main/lib/input/pad_cache.cpp:835 | on (=0 off) | NO (registry only knows MKW_*) | - | NO | - | K |  |
| `AURORA_INTERP_REPLAY_TASKS` | aurora-main/lib/gfx/encoding.cpp:84 | on (=0 off) | NO (registry only knows MKW_*) | - | NO | Pre-Playtest-Check.ps1 | K |  |
| `AURORA_KEY_LIGHT` | aurora-main/lib/gx/bloom.cpp:884 | off / unset | NO (registry only knows MKW_*) | via night_racer_lighting presets | NO | Pre-Playtest-Check.ps1 | T |  |
| `AURORA_LIGHTMAP_GAIN` | aurora-main/lib/gx/bloom.cpp:723 | off / unset | NO (registry only knows MKW_*) | via night_racer_lighting presets | NO | Pre-Playtest-Check.ps1 | T |  |
| `AURORA_LIGHTMAP_MODE` | aurora-main/lib/gx/bloom.cpp:720 | off / unset | NO (registry only knows MKW_*) | via night_racer_lighting presets | NO | Pre-Playtest-Check.ps1 | T |  |
| `AURORA_LIGHTMAP_PIXEL` | aurora-main/lib/gx/gx.cpp:571 | off / unset | NO (registry only knows MKW_*) | via [video] night_racer_lighting presets | NO | Pre-Playtest-Check.ps1 | T |  |
| `AURORA_LIGHTMAP_RIM` | aurora-main/lib/gx/bloom.cpp:726 | off / unset | NO (registry only knows MKW_*) | - | NO | - | O | tuning knob from the G7 night-lighting search, presets are now fixed; no script |
| `AURORA_LIGHTMAP_SOFT` | aurora-main/lib/gx/bloom.cpp:733 | off / unset | NO (registry only knows MKW_*) | via night_racer_lighting presets | NO | Pre-Playtest-Check.ps1 | T |  |
| `AURORA_LIGHTMAP_TRACE` | aurora-main/lib/gx/bloom.cpp:740 | off / unset | NO (registry only knows MKW_*) | - | NO | - | D |  |
| `AURORA_MSAA` | aurora-main/lib/aurora.cpp:286 | off / unset | NO (registry only knows MKW_*) | [video] msaa; F10 Picture | NO | - | T |  |
| `AURORA_PER_PIXEL_LIGHTING` | aurora-main/lib/gx/gx.cpp:531 | off / unset | NO (registry only knows MKW_*) | [video] per_pixel_lighting; F10 Picture | NO | - | O | env duplicate of [video] per_pixel_lighting (F10); no script |
| `AURORA_PIPE_FRONT` | aurora-main/lib/gx/command_processor.cpp:1030 | on (=0, =check) | NO (registry only knows MKW_*) | - | NO | - | K |  |
| `AURORA_PIPE_IDENT` | aurora-main/lib/gx/command_processor.cpp:1039 | off (=1, =check) | NO (registry only knows MKW_*) | - | NO | - | E |  |
| `AURORA_PIPE_INCREMENTAL` | aurora-main/lib/gx/command_processor.cpp:947 | on (=0, =check) | NO (registry only knows MKW_*) | - | NO | - | K |  |
| `AURORA_PRESENT_AREA` | aurora-main/lib/aurora.cpp:300 | auto (0 never, 1 always) | NO (registry only knows MKW_*) | - | NO | - | K |  |
| `AURORA_PRESENT_TRACE` | aurora-main/lib/aurora.cpp:829 | off / unset | NO (registry only knows MKW_*) | - | NO | - | D |  |
| `AURORA_PUMP_PROFILE` | aurora-main/lib/window.cpp:742 | off / unset | NO (registry only knows MKW_*) | - | NO | - | D |  |
| `AURORA_RENDER_PROFILE` | aurora-main/lib/render_profile.hpp:59 | off / unset | NO (registry only knows MKW_*) | - | NO | - | D |  |
| `AURORA_SHADOW_SOFT` | aurora-main/lib/gx/gx.cpp:590 | off / unset | NO (registry only knows MKW_*) | [video] shadow_soft_edges; F10 Shadows | NO | - | O | env duplicate of [video] shadow_soft_edges (F10); no doc, no script |
| `AURORA_SKIP_ADDITIVE` | aurora-main/lib/gx/command_processor.cpp:811 | off / unset | NO (registry only knows MKW_*) | - | NO | Pre-Playtest-Check.ps1 | T |  |
| `AURORA_SKIP_BLEND` | aurora-main/lib/gx/command_processor.cpp:846 | off / unset | NO (registry only knows MKW_*) | - | NO | Pre-Playtest-Check.ps1 | T |  |
| `AURORA_TEST_BINDGROUP_STRESS` | aurora-main/lib/webgpu/gpu.cpp:890 | off / unset | NO (registry only knows MKW_*) | - | NO | - | T |  |
| `AURORA_TEST_BLACK_PRESENT` | aurora-main/lib/aurora.cpp:687 | off / unset | NO (registry only knows MKW_*) | - | NO | - | T |  |
| `AURORA_TRACE_ADDITIVE` | aurora-main/lib/gx/command_processor.cpp:816 | off / unset | NO (registry only knows MKW_*) | - | NO | - | O | one-off draw trace from the glow/bloom investigation (doc 57); no script |
| `AURORA_TRACE_DSTALPHA` | aurora-main/lib/gx/command_processor.cpp:861 | off / unset | NO (registry only knows MKW_*) | - | NO | - | O | as TRACE_ADDITIVE |
| `AURORA_UNIFORM_FIXED_MIB` | aurora-main/lib/gfx/frame.cpp:497 | off / unset | NO (registry only knows MKW_*) | - | NO | - | T |  |
| `AURORA_UNIFORM_MIN_MIB` | aurora-main/lib/gfx/frame.cpp:490 | off / unset | NO (registry only knows MKW_*) | - | NO | - | T |  |
| `AURORA_UNIFORM_SHRINK` | aurora-main/lib/gfx/frame.cpp:525 | off / unset | NO (registry only knows MKW_*) | - | NO | - | O | "testing, the old rule" (frame.cpp:523); no doc, no script |
| `AURORA_WARMUP_THREADS` | aurora-main/lib/gfx/pipeline_cache.cpp:1231 | computed from core count | NO (registry only knows MKW_*) | - | NO | - | K |  |
| `WIICOMPILED_DISCORD_JOIN` | runtime/src/discord_presence.cpp:47,59 (upstream) | unset | NO | - | NO | - | S | launcher-to-game protocol, not a user switch |
| `WIICOMPILED_UPDATE_AVAILABLE` | runtime/src/update_notice.cpp:43 (set by the Setup app, UpdateCheck.cs) | unset | NO | - | NO | - | S | launcher-to-game protocol, not a user switch |
| `WIICOMPILED_UPDATE_URL` | runtime/src/update_notice.cpp:44 (set by the Setup app) | unset | NO | - | NO | - | S | launcher-to-game protocol, not a user switch |

Totals (210 switches): supported user setting 13, developer diagnostic 42, compatibility kill-switch 32, active experiment 12, test harness hook 79, obsolete candidate 32

### 1.5 Launcher scripts and the runtime switches they name (verified)

| Script | Runtime switches it names |
|---|---|
| Bench-Race.ps1 | 8: MKW_BOOT_SECTION, MKW_CORE_PLACEMENT, MKW_EIGHT_VIEW, MKW_EIGHT_VIEW_PADS, MKW_EIGHT_VIEW_PADS_CPU, MKW_FRAMERATE, MKW_GX_VTX_SHADOW_DL, MKW_PERF_STATS |
| Build-Pgo.ps1 | 5: MKW_BOOT_SECTION, MKW_EIGHT_VIEW, MKW_EIGHT_VIEW_PADS, MKW_EIGHT_VIEW_PADS_CPU, MKW_FRAMERATE |
| Capture-ItemHud.ps1 | 13: MKW_BOOT_SECTION, MKW_CAPTURE_DIR, MKW_CAPTURE_STEPS, MKW_EIGHT_VIEW, MKW_EIGHT_VIEW_PADS, MKW_EIGHT_VIEW_PADS_CPU, MKW_EXP_GIVE, MKW_RACE_DETERMINISTIC, MKW_TEST_ALERT_MEASURE, MKW_TEST_END_RACE, MKW_TEST_MENU_PLAYERS, MKW_TEST_POW, MKW_TWELVE_VIEW |
| Merge-Branch.ps1 | 3: AURORA_GEOMETRY_REUSE, MKW_DRAW_REPLAY, MKW_GX_DL_DIGEST |
| Night-Timing.ps1 | 8: MKW_BOOT_SECTION, MKW_EIGHT_VIEW, MKW_EIGHT_VIEW_CULL_VIEW, MKW_EIGHT_VIEW_PADS, MKW_EIGHT_VIEW_PADS_CPU, MKW_FRAMERATE, MKW_TWELVE_VIEW, MKW_VIEW_MATRIX_BATCH |
| Perf-Guard.ps1 | 7: MKW_BOOT_SECTION, MKW_CORE_PLACEMENT, MKW_EIGHT_VIEW, MKW_EIGHT_VIEW_PADS, MKW_EIGHT_VIEW_PADS_CPU, MKW_FRAMERATE, MKW_RACE_DETERMINISTIC |
| Pre-Playtest-Check.ps1 | 38: AURORA_BLOOM_MODERN, AURORA_BLOOM_RACER_MASK, AURORA_BLOOM_SOFT, AURORA_CAPTURE_SLOTS, AURORA_INTERP_REPLAY_TASKS, AURORA_KEY_LIGHT, AURORA_LIGHTMAP_GAIN, AURORA_LIGHTMAP_MODE, AURORA_LIGHTMAP_PIXEL, AURORA_LIGHTMAP_SOFT, AURORA_SKIP_ADDITIVE, AURORA_SKIP_BLEND, MKW_BLOOM_STRENGTH, MKW_BOOT_SECTION, MKW_CAPTURE_DIR, MKW_CAPTURE_FRAMES, MKW_CAPTURE_STEPS, MKW_EIGHT_VIEW, MKW_EIGHT_VIEW_BATTLE, MKW_EIGHT_VIEW_COINMATRIX, MKW_EIGHT_VIEW_PADS, MKW_EIGHT_VIEW_PADS_CPU, MKW_EXP_PAD1_SCRIPT, MKW_FRAMERATE, MKW_GLOW, MKW_GUEST_HEAP_CHECK, MKW_MENU_BOOT, MKW_MENU_RULES, MKW_RACE_DETERMINISTIC, MKW_SOLO_TESTING, MKW_TEST_CPU_CLASH, MKW_TEST_END_RACE, MKW_TEST_FAST, MKW_TEST_MENU_PLAYERS, MKW_TEST_PADS, MKW_TEST_RESULTS_PAGES, MKW_TWELVE_PICK_ROUND, MKW_TWELVE_VIEW |
| Remote-Build.ps1 | 5: AURORA_GEOMETRY_REUSE, MKW_CAPTURE_DIR, MKW_CAPTURE_STEPS, MKW_DRAW_REPLAY, MKW_GX_DL_DIGEST |
| Remote-Check.ps1 | 2: MKW_CAPTURE_DIR, MKW_CAPTURE_STEPS |
| Test-CoinMatrix.ps1 | 8: MKW_BOOT_SECTION, MKW_EIGHT_VIEW, MKW_EIGHT_VIEW_BATTLE, MKW_EIGHT_VIEW_COINMATRIX, MKW_EIGHT_VIEW_PADS, MKW_EIGHT_VIEW_PADS_CPU, MKW_TEST_END_RACE, MKW_TEST_MENU_PLAYERS |
| Test-ControllerRules.ps1 | 5: MKW_ALLOW_TEST_SWITCHES, MKW_BOOT_SECTION, MKW_EIGHT_VIEW, MKW_TEST_MENU_PLAYERS, MKW_TEST_PADS |
| Test-SimDiff.ps1 | 6: MKW_BOOT_SECTION, MKW_EIGHT_VIEW, MKW_RACE_DETERMINISTIC, MKW_RACE_STATE_TRACE, MKW_TEST_END_RACE, MKW_TEST_MENU_PLAYERS |
| Test-SimpleControls.ps1 | 9: MKW_EXP_BOOT_BIKES, MKW_EXP_PAD_HOLD_A, MKW_SIMPLE_LOG, MKW_SIMPLE_RT_TRICK, MKW_TEST_PADS, MKW_TEST_SIMPLE, MKW_TEST_SIMPLE_RESETUP, MKW_TEST_STICK, MKW_TEST_TRIGGER |
| Test-Slot.ps1 | 3: MKW_EIGHT_VIEW, MKW_EIGHT_VIEW_PADS, MKW_TEST_PADS |
| Test-StaleView.ps1 | 3: MKW_EIGHT_VIEW_DRIVER_RINGS, MKW_TEST_STALE_VIEW, MKW_VIEW_CHECK |
| Test-TriggerStop.ps1 | 5: MKW_EIGHT_VIEW, MKW_TEST_HOLD, MKW_TEST_PADS, MKW_TEST_TRIGGER_LOG, MKW_TRIGGER_CLICK |
| Train-Pgo.ps1 | 9: AURORA_GEOMETRY_REUSE, MKW_BOOT_SECTION, MKW_CORE_PLACEMENT, MKW_DRAW_REPLAY, MKW_EIGHT_VIEW, MKW_EIGHT_VIEW_PADS, MKW_EIGHT_VIEW_PADS_CPU, MKW_FRAMERATE, MKW_GX_DL_DIGEST |
| Visual-Check.ps1 | 9: MKW_BOOT_SECTION, MKW_CAPTURE_DIR, MKW_CAPTURE_STEPS, MKW_EIGHT_VIEW, MKW_EIGHT_VIEW_PADS, MKW_EIGHT_VIEW_PADS_CPU, MKW_FRAMERATE, MKW_GX_VTX_SHADOW_DL, MKW_RACE_DETERMINISTIC |

Script-only variables (not read by the game): `MKW_CHECK_SWITCHES`, `MKW_CHECK_COURSE`, `MKW_CHECK_WINDOW` (Pre-Playtest-Check, Merge-Branch, Remote-Build), `MKW_LOOK_*` (look matrix), `MKW_COMPILER_CACHE` (LocalBuild), `MKW_SYNC_MODE/DIRS/WRITTEN` (build-cache.sh), `WIICOMPILED_NO_UPDATE_CHECK`, `WIICOMPILED_SKIP_PC_CHECKS` (Setup app), `WIICOMPILED_TRANSLATOR_ACCESS_LOG` (translator). `Test-Slot.ps1:311` strips every `MKW_*` and `AURORA_*` from the shell before a test game starts, which is the only place `AURORA_*` is policed.

### 1.6 Other environment reads (verified, all fine)

OS and platform variables only: `HOME`, `XDG_DATA_HOME`, `XDG_RUNTIME_DIR`, `TMPDIR`/`TMP`/`TEMP`, `APPDATA`, `USERPROFILE` (`runtime_config.h:305,308`, `discord_presence.cpp:348-357`, `problem_report.cpp:130,340-351`, `input_bindings.cpp:257`, `host_platform.cpp:76`, aurora `DolphinCardPath.cpp:120`), and Steam's `SteamGameId`/`SteamAppId`/`SteamClientLaunch` (`steam_input_layout.cpp:113`).

---

## 2. Obsolete candidates: evidence

The 32 rows marked **O** in the table carry their evidence in the last column. Grouped by how strong the case is:

**Strong (the code or a doc says the question is settled) - 13**
- `MKW_EIGHT_VIEW_HUD_LAP_TOP`, `MKW_EIGHT_VIEW_HUD_ROW`: alternative HUD layouts "tried Dec 9-10"; the user picked the base-game layout on Dec 10 (`hud_layout.part.h:240-244`).
- `MKW_WIPE_TWELVE_FIX`: "the old way, for before/after pictures" (`wipe.part.h:560`).
- `MKW_EIGHT_VIEW_ALERT_SCALE`: "the fixed size from before" (`divider.part.h:240`); in no doc.
- `MKW_EIGHT_VIEW_TV_TOWER`, `MKW_EIGHT_VIEW_TV_LIVE_SCALE`: only act when `MKW_EIGHT_VIEW_TV_GRAPHICS=1`; the TV graphics are off by default since Dec 9 (`tv_tower_rows.part.h:45-47`). One switch (`TV_GRAPHICS`) is enough for a parked feature.
- `MKW_GX_FIFO_FAST`, `MKW_GX_VTX_SHADOW_FAST`, `MKW_GX_VTX_SHADOW_INLINE`, `MKW_GX_VTX_SHADOW_DLCACHE`: sub-switches of optimisations on by default since Dec 2 (doc 36), no check mode of their own, named by no script. The parent switches `MKW_GX_VTX_SHADOW` (=0, =check) and `MKW_GX_VTX_SHADOW_DL` stay.
- `AURORA_FORCE_ANISO`: `[video] force_anisotropy` is default true since Dec 8 (`runtime_config.h:1430`), so the env only matters for someone who saved `false`; read in two places.
- `AURORA_INDEX_ONCE`: forced on by `AURORA_GEOMETRY_REUSE` (`command_processor.cpp:202`); pointless once reuse is the default.
- `MKW_EXP_KART_FLAGS`: research probe for the Simple controls, which shipped; removes a whole file (`hle/kart_flags_probe.cpp`, 104 lines).

**Medium (one-off aids, named by no script, few or no doc mentions) - 12** *(inferred: intent not confirmed)*
`MKW_EXP_SWAP_PAD1_PAD5`, `MKW_EXP_PAD5_HOLD`, `MKW_EXTRA_PADS_FROM_PORT1` (pad bring-up from before `MKW_TEST_PADS` and solo testing), `MKW_EXP_RUMBLE_LOG`, `MKW_EXP_LOGIC_RATE`, `MKW_CAPTURE_DRIFT_PAGE`, `MKW_TEST_SOUNDLOG`, `MKW_LIGHT_ICONS`, `AURORA_TRACE_ADDITIVE`, `AURORA_TRACE_DSTALPHA`, `AURORA_LIGHTMAP_RIM`, `AURORA_UNIFORM_SHRINK`.

**Needs a decision (default-on for a while, old path still in the code) - 7** *(inferred)*
`MKW_AX_PB_PREFETCH`, `MKW_EIGHT_VIEW_SHARED_KARTS`, `MKW_EIGHT_VIEW_SHARED_TEAMS` (the `=0` side keeps an older menu path alive), `MKW_LOD_SCALE`, `MKW_LOD_KART_FAR` (the `hide` variant; doc 36 of Dec 5: "not measurable"), `AURORA_PER_PIXEL_LIGHTING`, `AURORA_SHADOW_SOFT` (env duplicates of F10 settings).

**Not candidates, on purpose:** every switch with a `=check` mode (`MKW_GX_VTX_SHADOW`, `MKW_HUD_GROUP_NATIVE`, `MKW_SND_NATIVE_VOICE`, `MKW_GX_LAYOUT_HASH`, `MKW_GX_DL_DIGEST`, `MKW_VIEW_MATRIX_BATCH`, `AURORA_PIPE_*`, `AURORA_GEOMETRY_REUSE`) is validation infrastructure: the old path is what the check compares against. The four SimDiff bisect switches (`MKW_EIGHT_VIEW_DRIVER_NEAR`, `_DRIVER_RANDOM`, `_ITEM_SOUND_BANK`, `_SPECTATOR_DETAIL`) stay too; note their comments cite `Launcher/Test-SimDiff.ps1`, which does not name them (verified).

**Promote, then demote to kill switch (P14):** `AURORA_GEOMETRY_REUSE`, `MKW_GX_DL_DIGEST=generation`; later `MKW_DRAW_REPLAY` (doc 36 still calls it a small net loss on its own, so that one needs fresh numbers first).

---

## 3. Compile-time switches

Fork-added preprocessor conditions in `runtime/` and `translator/` (from `git diff f46a7bf0 HEAD`, added `#if` lines; verified):

| Macro / option | Where | Values across build configurations |
|---|---|---|
| `MKW_FLOAT_FAST_PATHS` | `runtime/include/isa/ppc_isa_float.h:221-232, 1303` | **Always 1.** No CMake file, script or preset sets it to 0 (grep over `*.cmake`, `CMakeLists.txt`, `*.ps1`, `*.sh`, `*.yml`: no match). `runtime/tests/ppc_float_fast_path_tests.cpp:18` says the test is built "once more with `-DMKW_FLOAT_FAST_PATHS=0`", but no target does that, so the `=0` reference forms are never compiled by anything in the repo. Either add that second test target (it is validation, cheap) or drop the macro. |
| `--no-shadow-singles` (translator option) | `translator/src/Translator.Cli/Program.cs:105` | Always off in builds: no Launcher script passes it (verified by grep). Same situation as above. |
| `MKW_PGO_GENERATE` | `runtime/cmake/PublicProducts.cmake:101`, `hle/vi.cpp:602,866` | 0 in normal builds, 1 only in PGO training builds (`MKW_TRANSLATED_PGO_GENERATE=ON`). Real. |
| `MKW_TRANSLATED_PGO_GENERATE`, `MKW_TRANSLATED_PGO_USE` (CMake) | `runtime/CMakeLists.txt` | Vary (LocalBuild, Build-Pgo). Real. |
| `MKW_GX_WORKER_TESTING` | `hle/gx/gx_worker.cpp` (8 sites), defined in `runtime/tests/gx_worker_tests.cpp:1` | Test target only. Real. |
| `MKW_PERF_SAMPLER_SUPPORTED` | `perf_sampler.cpp:11,14` | Defined in the file itself for Windows x64; a platform guard under another name. Could be the platform test directly. |
| `MKW_SETUP_VERSION`, `MKW_HAS_BUILD_STAMP`, `MKW_BUILD_STAMP`, `MKW_STAMP_SOURCE` | `runtime/game/setup_version.cpp`, `runtime/cmake/BuildStamp.cmake` | Vary by who builds (release vs local). Real. |
| `MKW_BUILD_PLATFORM_TESTS`, `MKW_X86_CPU_PROFILE`, `MKW_TRANSLATED_COMPILE_JOBS` | LocalBuild arguments | Build plumbing, not features. |

Everything else the fork added is a platform guard (`_WIN32` 24 times, `__APPLE__` 3, architecture 3). In aurora-main the fork added only platform guards and uses of existing `TRACY_ENABLE` / `AURORA_ENABLE_GX`. **So compile-time feature switching is not a problem here: two always-the-same switches, both float-emulation kill switches whose "off" side nothing builds.** The fork's feature switching is almost entirely run-time environment variables.

---

## 4. Config.toml

### 4.1 Where it lives

Everything is in `runtime/include/runtime_config.h` (header-only, `namespace RuntimeConfigFile`): the struct `RuntimeUserConfig` (lines 38-140), path discovery and portable mode (147-317), the default file text (`EnsureConfigFile`, 324-390), parsing (`ParseConfigDocument`, 452-649), in-place rewriting of one key that keeps the user's comments (`UpdateSettingText` / `WriteSettingFile` / `WriteSetting`, 697-765), then one `SetX` per key (771-1118) and one getter per key (1121-1560), and `LogLoadedConfig` (1565-1650).

### 4.2 Sections and keys (verified by `cfg.py`)

73 keys parsed: `[video]` 36, `[controller]` 13 fixed keys plus the patterns `expr_*`, `player<N>_controller`, `<button>_<port>`, `[audio]` 9, `[eight_player]` 7, `[paths]` 4, `[discord]` 2, `[game]` 1, `[network]` 1. 58 have a setter (the F10 menu can write them); 15 are hand-edit only (`graphics_api`, `gx_worker`, `debug_options`, `texture_replacements`, `texture_dumps`, `steam_input_override`, `steam_input_app_id`, `network.enabled`, `discord.*`, the four paths, legacy `force_16_9`). 50 keys are upstream's; **23 are the fork's**: `video.split_screen_frame_rate`, `msaa`, `force_anisotropy`, `per_pixel_lighting`, `shadow_soft_edges`, `shadow_fade`, `shadow_wall_fade`, `bloom_strength`, `bloom_soft_threshold`, `bloom_modern_blur`, `racer_light`, `night_racer_lighting`, `bloom_racer_mask`; `eight_player.*` (7); `game.unlock_all`; `controller.directinput`, `right_bumper_trick`.

| Section | Key | Parsed at (runtime_config.h) | Written by setter at | In the generated default file | Origin |
|---|---|---|---|---|---|
| controller | rumble | 463 | 1036 | - | upstream |
| controller | motion_trick | 464 | 1045 | - | upstream |
| controller | motion_trick_sensitivity | 465 | 1054 | - | upstream |
| audio | mute_key | 468 | 1063 | - | upstream |
| video | widescreen | 507 | 1145 | true | upstream |
| video | force_aspect | 508 | 1146 | false | upstream |
| video | force_16_9 | 511 | hand-edit only | - | upstream |
| video | window_x | 517 | 792 | - | upstream |
| video | window_y | 518 | 793 | - | upstream |
| video | window_width | 519 | 784 | - | upstream |
| video | window_height | 522 | 785 | - | upstream |
| video | resolution_multiplier | 525 | 775 | 0 | upstream |
| video | graphics_api | 529 | hand-edit only | "auto" | upstream |
| video | display_mode | 537 | 823 | "windowed" | upstream |
| video | split_screen_frame_rate | 541 | 810 | - | FORK |
| video | frame_interpolation_fps | 545 | 802 | 0 | upstream |
| video | metalfx_spatial_upscaling | 550 | 815 | - | upstream |
| video | skip_unready_pipelines | 551 | 828 | true | upstream |
| video | vsync | 552 | 833 | false | upstream |
| video | msaa | 553 | 841 | 4 | FORK |
| video | force_anisotropy | 557 | 905 | - | FORK |
| video | per_pixel_lighting | 558 | 900 | - | FORK |
| video | shadow_soft_edges | 559 | 895 | - | FORK |
| video | shadow_fade | 560 | 890 | - | FORK |
| video | shadow_wall_fade | 561 | 846 | - | FORK |
| video | bloom_strength | 562 | 854 | - | FORK |
| video | bloom_soft_threshold | 565 | 859 | - | FORK |
| video | bloom_modern_blur | 566 | 864 | - | FORK |
| video | racer_light | 567 | 885 | - | FORK |
| video | night_racer_lighting | 570 | 877 | - | FORK |
| video | bloom_racer_mask | 573 | 869 | - | FORK |
| video | gx_worker | 574 | hand-edit only | true | upstream |
| video | disable_copy_filter | 575 | 910 | true | upstream |
| video | show_fps | 576 | 915 | true | upstream |
| eight_player | spectator_screens | 577 | 920 | - | FORK |
| eight_player | spectator_pads | 578 | 925 | - | FORK |
| eight_player | six_screen | 579 | 930 | - | FORK |
| eight_player | battle | 580 | 935 | - | FORK |
| eight_player | solo_testing | 581 | 953 | - | FORK |
| eight_player | solo_player | 582 | 948 | - | FORK |
| eight_player | hud_size | 585 | 943 | - | FORK |
| game | unlock_all | 588 | 958 | - | FORK |
| video | debug_overlay | 589 | 963 | - | upstream |
| video | debug_options | 590 | hand-edit only | - | upstream |
| video | late_tick_start | 591 | 968 | - | upstream |
| video | texture_replacements | 592 | hand-edit only | false | upstream |
| video | texture_dumps | 593 | hand-edit only | false | upstream |
| video | disabled_post_processing_paths | 594 | 975 | - | upstream |
| audio | volume | 603 | 1071 | 1.0 | upstream |
| audio | music_volume | 604 | 1079 | 1.0 | upstream |
| audio | sound_effects_volume | 605 | 1087 | 1.0 | upstream |
| audio | ui_volume | 606 | 1095 | 1.0 | upstream |
| audio | voices_volume | 607 | 1103 | 1.0 | upstream |
| audio | muted | 608 | 1108 | false | upstream |
| audio | mix_worker | 609 | 1113 | true | upstream |
| audio | attenuate_music_when_media_plays | 611 | 1118 | false | upstream |
| controller | wii_remotes | 612 | 1225 | - | upstream |
| controller | directinput | 613 | 1237 | - | FORK |
| controller | right_bumper_trick | 614 | 1249 | - | FORK |
| controller | wii_auto_pair | 615 | 1271 | - | upstream |
| controller | wii_sensor_bar | 616 | 1281 | - | upstream |
| controller | wii_ir_sensitivity | 619 | 1290 | - | upstream |
| controller | wii_speaker_volume | 622 | 1299 | - | upstream |
| controller | wii_rumble | 625 | 1308 | - | upstream |
| controller | steam_input_override | 626 | hand-edit only | false | upstream |
| controller | steam_input_app_id | 627 | hand-edit only | (commented) 480 | upstream |
| network | enabled | 630 | hand-edit only | true | upstream |
| discord | enabled | 631 | hand-edit only | true | upstream |
| discord | client_id | 632 | hand-edit only | (commented) "123456789012345678" | upstream |
| paths | nand_root | 634 | hand-edit only | (commented) "D:\\\\WiiNand" | upstream |
| paths | dvd_root | 635 | hand-edit only | (commented) "D:\\\\MarioKartWii\\\\DATA" | upstream |
| paths | retro_rewind_root | 636 | hand-edit only | (commented) "D:\\\\RetroRewind\\\\RetroRewind6" | upstream |
| paths | overlay_roots | 644 | hand-edit only | (commented) ["D:\\\\RetroRewind"] | upstream |

### 4.3 Defaults: defined in up to three places, and they disagree (verified)

1. The text of a freshly generated file (`EnsureConfigFile`), 32 keys.
2. The getter's default argument (`inline uint32_t Msaa(uint32_t fallback = 1)`).
3. The argument at the call site (`RuntimeConfigFile::ShadowFade(false)`, `BloomStrength(100u)`, `NightRacerLighting(1u)` ... in `settings_overlay.cpp:113-223` and elsewhere).

Example of a disagreement: a new file is written with `msaa = 4` (`runtime_config.h:339`) while the getter's fallback is 1 (`:1311`), so a player whose file predates the key, or who deletes the line, gets no anti-aliasing while a new install gets 4x. Same shape for `resolution_multiplier` (file: 0 = Auto; fallback: 1.0). Whether that is intended is not written down anywhere.

### 4.4 Validation and migration (verified)

- Validation is inline in the parser, one `if` per key (range checks at 465, 526-555, 561-571, 584, 594, 620-626), with the same check repeated in the setter (`SetMsaa` 836-842, `SetBloomStrength` 849-855 ...) for the keys that have `IsSupported*` helpers or not. An out-of-range value is silently ignored (the key reads as unset); only `graphics_api` logs.
- Migration is hand-written per key and lives in three different places: at parse time (`force_16_9` to `force_aspect`, 509-516, with a write-back in `MigrateLegacyForceAspect` 1140-1149); inside getters (`racer_light` to `night_racer_lighting` to `bloom_racer_mask`, a three-step chain in `NightRacerLighting` 1383-1394 and `BloomRacerMask` 1400-1415; `bloom_strength = 0` and `disabled_post_processing_paths` both meaning Glow Off, 1499-1507); and in the menu (`CurrentGlow` / `SetGlow`, `settings_overlay.cpp:1945-2000`). There is no config version number.
- Environment overrides are mixed into the getters for three keys (`MKW_GLOW`, `MKW_NIGHT_RACER_LIGHTING`, `MKW_TEST_RESOLUTION`; see 1.2), and into game code through `EnvOrSetting` for others.

### 4.5 Dead config code (verified by grep)

- `[eight_player] spectator_screens` and `spectator_pads`: struct fields (`runtime_config.h:73-74`), parser lines (577-578), getters (1450-1455), setters (918-926), forwarders `EightPlayerSettingSpectatorScreens/Pads` (declared `eight_view_mode.cpp:43-44`, defined `split_screen_experiment.cpp:63-64`). Nothing calls any of them; `eight_view_mode.cpp:83` says "spectator_screens is no longer read".
- `RacerLight()` and `SetRacerLight()` (1417, 880): no caller. The `racer_light` field and parser line must stay for the migration; the accessor pair can go.
- `ControllerButton()` / `SetControllerButton()` (690, 978): no caller outside the header (upstream code; leave, or it becomes a merge conflict).
- The 12 button names exist twice: `buttonKeys` (455-457) and `kControllerButtonKeys` (686-688).

### 4.6 How many places to add one setting

Traced for `shadow_fade` and `six_screen` (verified by grep):

| # | Place | Example |
|---|---|---|
| 1 | struct field | `runtime_config.h:57` |
| 2 | parser line (+ validation) | `:560` |
| 3 | setter | `:888` |
| 4 | getter (default no. 1) | `:1423` |
| 5 | default file text (optional) | `:330-388` |
| 6 | `LogLoadedConfig` (optional) | `:1565-1650` |
| 7 | menu mirror global, initialised from the getter (default no. 2) | `settings_overlay.cpp:209` |
| 8 | menu apply function | `:2029` |
| 9 | menu widget | `:2235` |
| 10 | consumer in game code (default no. 3) | `detail_culling.part.h:2138` |
| 11-12 | for 8-player keys: a forwarder declared in one .cpp and defined in another | `eight_view_mode.cpp:45`, `split_screen_experiment.cpp:65` |
| 13 | for keys with an env override: a registry row and an `EnvOrSetting` call | `env_switches.cpp`, `screens.part.h:19` |
| 14 | docs 47 / 77 | |

So **7 code places for a plain setting, up to 13 for an 8-player one with an override**, in 3 to 5 files.

The forwarders (11-12) exist "for eight_view_mode.cpp (which doesn't include runtime_config.h)" (`split_screen_experiment.cpp:62`). That reason no longer holds: `eight_view/detail_culling.part.h:6` includes `runtime_config.h` and is part of the `eight_view_mode.cpp` unit (`eight_view_mode.cpp:209`). The eight forwarders can be deleted with no compile-time cost.

### 4.7 "One table entry per setting": realistic for the storage half, not for the menu

**Why not everything.** The F10 widgets are not uniform: hints, greying with a reason, presets that span four keys (Glow), apply-now vs apply-at-next-start, live requests applied between frames (`ApplyLiveVideoChanges`). Generating that from a table would need a small UI framework, and it would be new behaviour to verify. The controller arrays, the expression map, the paths and the migrations are not table-shaped either. And `runtime_config.h` is upstream's file (1,234 of its 1,652 lines; 4 upstream commits to it since Nov 15, and upstream was merged on Dec 8 and Dec 10), so rewriting upstream's 50 keys into a table buys a merge conflict on every upstream change.

**Smallest change that gets most of it (proposal):** a fork-only X-macro list for the fork's 23 scalar keys, expanded in the four places of the existing header.

```cpp
// runtime/include/runtime_config_fork.def  (one row per fork setting)
//      type      field                 section         key                  default  valid(v)
MKW_SETTING(bool,     shadowFade,           "video",        "shadow_fade",        false,   true)
MKW_SETTING(uint32_t, msaa,                 "video",        "msaa",               1u,      v==1||v==2||v==4||v==8)
MKW_SETTING(uint32_t, eightPlayerHudSize,   "eight_player", "hud_size",           100u,    IsSupportedHudSize(v))
...
```

`runtime_config.h` then includes the `.def` four times (struct fields; parser; `X()` getter; `SetX()` setter that validates, writes and updates), each a 3-line `#define`. Effects:
- places 1-4 become one row; the default and the validation exist once (the getter loses its `fallback` parameter for these keys, which removes default no. 3 at the call sites);
- upstream's part of the header is untouched except four `#include` lines, so merges stay easy;
- the menu's mirror globals (place 7) can go for plain keys: the menu reads `RuntimeConfigFile::X()` and calls `SetX()`. That is a separate, optional step.

Result: **one row + one widget (+ the consumer)** instead of 7. Behaviour-preserving if the row's default equals today's getter fallback; the check is a config round-trip unit test (there is already a `ParseConfig(std::istream&)` entry point that makes this testable without a game).

Not covered, stays hand-written: the Glow/night-lighting migration chain, `force_16_9`, controller keys, paths. About 190 of the fork's 431 added lines in the header would go (inferred estimate: 23 keys x roughly 8 lines).

---

## 5. settings_overlay.cpp

3,629 lines, 116 functions, about 60 file-scope `g_` variables; upstream's version is 2,162 lines, the fork added 1,643 and removed 176. Backlog Q4 already asks for a split "one file per settings page" (and says 2,910 lines; it has grown 700 since).

### 5.1 Responsibilities found in the one file (verified by reading the function list)

| # | Responsibility | Lines (approx.) | Origin |
|---|---|---|---|
| a | Mirror state of every setting (`g_*`), some with side effects in static initializers that call `aurora_set_*` before `main` (176-215) | 110-300 | both |
| b | Resolution and interpolation policy (`RecommendedResolutionScale`, `EffectiveInterpolationFps`, `LimitResolutionForFrameRate`, `SetRaceInterpolationOverride`) | 290-400, 3623 | both |
| c | Controller defaults applied to pads (`ApplyLabelMatchedRaceDefaults`, `ApplyTypeDeadZones`, `ApplyConfiguredMappings`) - not UI at all, runs every frame from `Draw` | 400-640 | both |
| d | Controllers page: Wii Remote setup, rebind prompt, keyboard, expressions, rumble, motion trick, gamepad mapping (151 lines), player rows | 640-1640 | mostly upstream |
| e | Windows HID enumeration for "unopened controllers" (`HidProductName`, `FindUnopenedControllers`) | 1128-1255 | fork |
| f | Audio page | 1641-1723 | upstream |
| g | Players page | 1750-1806 | fork |
| h | Testing page (126 lines) | 1808-1939 | fork |
| i | Picture page (`DrawPictureSettings`, **221 lines**, the largest function) with the Glow and Shadows preset logic | 1941-2298 | fork-heavy |
| j | Frame rate page (111 lines) | 2302-2412 | fork-heavy |
| k | Banners and notices: solo testing and switches-in-effect, problem report | 2417-2462 | fork |
| l | The whole FPS / debug overlay (`namespace debug_overlay`, graphs and statistics) | 2464-2886 | upstream |
| m | Start-up screen, shader compile status, boot shader state, exit and restart prompts | 2888-3008 | both |
| n | Top bar (93 lines), cursor auto-hide, input blocking, event handling (F-keys), `InitializeRuntimeSettings` | 3010-3280 | both |
| o | The TV score board for the 8-player TV screen (`DrawTvBoard`, 141 lines) - game HUD, not settings | 3285-3436 | fork |
| p | Live video changes applied between frames, and a test schedule for them (`ApplyLiveVideoChanges`, `RunLiveVideoTestSchedule`, `MKW_TEST_LIVE_VIDEO`) | 3478-3612 | fork |

Largest functions: `DrawPictureSettings` 221, `DrawGamepadMapping` 151, `DrawTvBoard` 141, `DrawTestingSettings` 126, `DrawFrameRateSettings` 111, `DrawTopBar` 93, `DrawWiiRemoteSetup` 81, `DrawFpsOverlay` 69, `ApplyLiveVideoChanges` 66, `DrawAudioSettings` 65.

### 5.2 Proposed split

Ordered so that each step is a pure move and the first steps touch only fork code (no upstream merge cost).

| Step | New file | Takes | Depends on | Risk |
|---|---|---|---|---|
| 1 | `hle/eight_view_tv_board_draw.cpp` (or into the existing `eight_view_tv_board` unit) | (o) `DrawTvBoard`, `TvPlayerColour` | ImGui, `eight_view_tv_board.h`; called from `Draw` | Very low. Fork-only code, no shared state with the menu |
| 2 | `settings_live_video.cpp` | (p) live MSAA / per-pixel-lighting requests and the test schedule | two atomics (`g_liveMsaaRequest`, `g_livePerPixelLightingRequest`), aurora | Low. Fork-only. The atomics become the file's interface |
| 3 | `unopened_controllers_win.cpp` | (e) HID enumeration | Windows SDK only; returns a list to the Controllers page | Low. Fork-only, removes `<Windows.h>` from the big file's fork part |
| 4 | `settings_page_testing.cpp`, `settings_page_players.cpp` | (g), (h) | config setters, `PAD_HLE_*`, `EnvSwitches` | Low. Fork-only pages, almost no mirror globals |
| 5 | `settings_page_picture.cpp`, `settings_page_framerate.cpp` | (i), (j) plus the Glow/Shadows helpers and (b) | the video mirror globals (about 25), `Hint`, `DependentCheckbox` | Medium. These pages own most of the `g_*` state; the static-initializer side effects (176-215) must keep their order relative to aurora start-up. Do it after the config table (4.7), when most mirrors can be deleted instead of shared |
| 6 | `settings_widgets.h` | `Hint`, `DependentCheckbox`, `PushMenuTextWrap`, `SectionHeader`, `Legend` | ImGui | Low; needed by step 4 already (do it first in practice) |
| 7 | leave in `settings_overlay.cpp` | (c), (d), (f), (l), (m), (n): upstream's controllers page, audio page, debug overlay, top bar, events, init | | Splitting upstream's 2,000 lines is where the merge cost is; upstream touched this file 3 times since Nov 15. Not worth it now |

After steps 1-6 the file is back to roughly upstream's size (about 2,300 lines) and contains almost only upstream code, which also makes future upstream merges of it easier, not harder. Steps 1-4 and 6 move about 600 lines and can be one mechanical sweep; step 5 moves about 600 more.

A shared private header (`settings_overlay_internal.h`) is needed for what the pages share: `g_topBarVisible`, the widgets, `SetResolutionScale`, `ApplyInterpolationFps`. Keep it small; the anonymous namespace becomes a named internal namespace.

One real hazard to keep in mind (verified): the menu is drawn on one thread and "the render worker replays a frozen copy" (`settings_overlay.cpp:3439`), while several `g_*` are read from game code through accessor functions. A split must not change which thread writes what; moving functions between files does not, but replacing mirror globals with direct config reads (step 5) changes read timing and needs a check.

---

## 6. main.cpp and runtime_config.h

### 6.1 main.cpp (1,804 lines; 1,601 are upstream's, the fork added 210)

Responsibilities (verified from the function list): log directory and pruning (252-297); a stdout/stderr transcript pipe with its own pump threads (300-631); host stack traces and symbolisation (637-831); fatal pop-ups and missing-guest-target reporting (845-941); shader warm-up wait screen (965-1000, fork); Windows SEH logging and fatal reporting (1095-1277); POSIX fault and abort handlers (1307-1431); atexit/terminate handlers (1447-1509); process priority (165-188, fork); the native crash test (`MKW_TEST_NATIVE_CRASH`, fork); and `RuntimeMain` (1512-1799, 288 lines).

It is a crash-and-logging file with `main` at the bottom. The clean split would be `crash_handlers.cpp` + `process_transcript.cpp` + `main.cpp`, but 89% of it is upstream's and that split should be offered upstream, not done in the fork. **What the fork can move out without merge cost is its own 210 lines:** `WaitForShaderWarmup` (belongs with the start-up screen code), `RaiseWindowsProcessPriority` (belongs in `core_placement.cpp`, which is the other "scheduling" piece), `StartNativeCrashTest` (a test hook). `main.cpp` also carries ad hoc forward declarations instead of headers (13 between it and `settings_overlay.cpp`; upstream's overlay had 1).

### 6.2 runtime_config.h

- Header-only, pulls in `<toml.hpp>`, `<filesystem>`, `<fstream>`, `<iostream>`, `<sstream>`, `<map>`, `<mutex>` and `<windows.h>` + `<shlobj.h>` into every includer (lines 3-36).
- **Includers (verified with `incl.py`, a transitive include-graph walk over `runtime/`):** 29 files include it directly (25 .cpp, 4 headers: `aurora_events.h`, `nand_path.h`, `hle/storage/nand_internal.h`, `eight_view/detail_culling.part.h`). Through those, **50 of the 137 translation units under `runtime/src` (62 of 186 counting tests and `runtime/game`) recompile when it changes.** The generated translated code does not include it (`mkw_pch.h` has no includers under `runtime/` and does not pull it in), so the bulk of the build is not affected; the cost is those 50 hand-written units plus the LTO link. For comparison `env_switches.h` reaches 39 units and `settings_overlay.h` 33.
- `aurora_events.h` including both `runtime_config.h` and `settings_overlay.h` is the main multiplier.
- Unrelated things in the header: UTF-8 path helpers; executable-directory discovery; portable-mode detection (`portable.txt` search); application-data directory per OS; the default file text; the TOML parser glue; the in-place TOML rewriter; ~60 setters; ~70 getters; three environment-variable overrides; three config migrations; path resolution rules (`ResolveRelativeTo`); start-up logging.

What could move out (in order of value for the fork):
1. The fork's keys into the `.def` table (4.7). Shrinks the fork's footprint in an upstream file.
2. The env overrides (`MKW_GLOW`, `MKW_NIGHT_RACER_LIGHTING`, `MKW_TEST_RESOLUTION`) out of the getters and behind `EnvSwitches::Get`, applied after `Apply`. This also fixes the gate bypass in 1.2. It requires the menu's static initializers (115, 190, 205, 207) to stop reading them before `main`, which is the same change the registry's step 4 already made for `MKW_FRAME_INTERPOLATION` (`settings_overlay.cpp:3172`).
3. Out-of-line bodies: a `runtime_config.cpp` holding parse/write/paths, with the header reduced to the struct and declarations, would cut the include weight for 50 units and stop most changes from recompiling them. This is upstream's design to change; worth proposing upstream, risky to carry as a fork patch.

---

## 7. Diagnostics

| Subsystem | File(s), size | What it protects / gives | On in normal play | Cost when off | Verdict |
|---|---|---|---|---|---|
| Perf stats | `perf_stats.cpp` 421 (upstream 344) | per-thread ms/frame, waits, fps; feeds the FPS overlay and benchmarks (`Bench-Race`) | counters always (overlay uses them); log only with `MKW_PERF_STATS` | a few atomics per frame (verified: `Level()` static) | **Keep** |
| Perf sampler | `perf_sampler.cpp` 633 | function-level profile of any thread, PGO-safe unwinding | no (`MKW_PERF_SAMPLE`) | none: no thread started (inferred from the gate at :79) | **Keep**, already isolated |
| Glitch recorder | `glitch_recorder.cpp` 462 | 30 s flight recorder for "it flickered", F7 dump; dark-frame detection | **yes, always** (`=0` off) | n/a; when on: one row of plain values per frame, no allocation (its header comment; not measured) | **Keep** |
| Problem report | `problem_report.cpp` 633 | F8 / crash: logs + config zipped to the desktop; lists test switches left set | yes (on demand) | none until used | **Keep**, already isolated |
| Core placement | `core_placement.cpp` 730 | not a diagnostic: keeps busy threads on their own cores; `=log` variant is the diagnostic | yes | n/a | **Keep** (a feature) |
| Frame capture | `frame_capture.cpp` 174 | pixel-exact Visual-Check, menu captures, POW bursts | no (`MKW_CAPTURE_*`) | "one check per step and per frame" (:9) | **Keep** |
| Determinism / SimDiff | `hle/race_determinism.cpp` 848, `hle/deterministic_clock.cpp` 109 | deterministic seeds and clock, state trace, record/play/rewind, memdiff; `Test-SimDiff` | no | hooks on `Random::__ct/Reset` and two timer resets are always installed (:119-168) and test a static bool (inferred negligible) | **Keep**. Record/Play/Rewind (`MKW_RACE_RECORD/PLAY/REWIND`) are named by no script: confirm they still work or mark them unmaintained |
| View check | in `eight_view/detail_culling.part.h` 1330-1470 | catches the B9 class (a model drawn with another screen's view); `Test-StaleView` | no (`MKW_VIEW_CHECK`) | static bool per call | **Keep but isolate**: it sits in the middle of a 2,500-line culling file |
| Guest heap check | `eight_view/heap_check.part.h` 253 | heap-block corruption from grown game objects (audit A1/A2); in Pre-Playtest-Check | no (`MKW_GUEST_HEAP_CHECK`) | tick called from `tv_tower.part.h:409` and at race exit (`screens.part.h:641`) | **Keep**; its tick should not hang off the TV tower code |
| Guest type checks | `hle/mkw/guest_types_check.cpp` 238 | compile-time offset asserts + `CheckIndex` | compile time | none | **Keep** |
| Pad health | `hle/input/pad_health.cpp` 174 | controller report rate, gaps, near-disconnects; F10 view | no (env or F10 box) | one enabled-check per frame | **Keep** |
| Pipeline pop-in log | `hle/pipeline_popin_log.cpp` 64 | `[popin]` lines while shaders compile (audit T4) | **yes, every presented frame** | quiet when nothing compiles | **Keep but fix the name**: the file also holds a behaviour fix for B16 (`aurora_set_small_copies_wait_for_pipelines(true)`, :28-37). A fix living in a "log" file is how it gets deleted by a cleanup |
| Timebase trace | `timebase_trace.cpp` 72 | who reads the clock (determinism hunts) | no | static bool in `OSGetTime` and `mftb` paths | **Keep** |
| Draw-replay study | `hle/draw_replay_study.cpp` 505 | the measurement behind doc 32 | no | wraps nothing unless set | **Keep but isolate** or archive: the study is done (doc 36: "done (measurement)"); it is 505 lines kept for one finished question |
| LOD study | `hle/lod_study.cpp` 422 | doc 34 measurements + `MKW_LOD_SCALE`, `KART_FAR=hide` experiments | no | `LodStudyAfterScnRoot` is called from the always-on ScnRoot hook | **Decide**: experiments parked since Dec 5 (inferred); the shipped fix is elsewhere |
| Kart flags probe | `hle/kart_flags_probe.cpp` 104 | research for Simple controls | no | called once per race step, static bool | **Remove** (candidate, see section 2) |
| HUD / alert / audio / camera / Lakitu logs | `MKW_EIGHT_VIEW_HUDLOG`, `_ALERTLOG`, `_AUDIOLOG`, `_CAMERALOG`, `_LAKITULOG`, `_NOTES`, `_TABLECHECK`, `MKW_AUDIO_STATS`, `MKW_BLOOM_TRACE`, `MKW_PACE_TRACE`, `MKW_SIMPLE_LOG`, `MKW_TEST_TRIGGER_LOG` | feature-specific traces | no | static bool each | **Keep**, they are cheap; HUDLOG (7 docs) and RACE_TRACE (8 docs) are clearly in use. The rest are fine as long as each is in the switch table with one line saying what it prints |
| aurora: `AURORA_GPU_TIMING`, `_RENDER_PROFILE`, `_PRESENT_TRACE`, `_PUMP_PROFILE` | aurora-main | GPU and render-thread timing, present log | no | static checks | **Keep** (profiling); register them |
| aurora: brightness probe | `aurora.cpp:675` | feeds the glitch recorder's dark-frame detection | **yes** (`AURORA_BRIGHTNESS_PROBE=0` off) | not measured | **Keep** |

### 7.1 Temporary debug logging that became permanent (verified examples)

The fork logs through `RT_LOGF("eight-view", ...)` 278 times. Many are unconditional "first N times" traces left from bringing a feature up:
- `menu_texts_bmg.part.h:19-23`: "menu: custom text %u looked up" (first 4).
- `name_balloons.part.h:345-350`: "shell targeting icon: ..." (first 6).
- `screens.part.h:1222-1226`: "battle end: racer %u placed beside ..." (first 4).
- `tv_director.part.h:918-922`: "six-screen: TV screen now follows player ..." (first 6).
- `tv_director.part.h:829-831`: the TV director's story log, first 80 lines in every race session, 100,000 with `MKW_RACE_TRACE`.
- `tv_tower_rows.part.h:36-40`: "TV tower: CtrlRaceLive vtable ..." once, for a feature that is off by default.
- `trigger_feel.cpp:67`, `pad_health.cpp:116,120`: start-up lines through raw `fprintf(stderr, "[pad] ...")` instead of `RT_LOGF`.

These are cheap, and a playtest log that says what happened is valuable, so this is not a "delete them all" finding. The problem is that there is no rule: 13 `s_logged` counters with limits 4, 6, 6, 80 picked by hand. A one-line helper (`RT_LOG_FIRST(n, tag, ...)`) would make them uniform and greppable, and the bring-up ones for settled features (first three above) can simply go.

For the bugs named in the brief:
- **B9**: the stale-view check (`detail_culling.part.h:1330-1470`) is switch-gated (`MKW_VIEW_CHECK`) and has a regression script (`Test-StaleView.ps1`) with an injection switch (`MKW_TEST_STALE_VIEW`). That is validation infrastructure, not leftover logging. Keep.
- **B16**: no leftover trace; the fix itself is in `pipeline_popin_log.cpp` (see the table).
- **B14**: no code references it (grep: only `Test-Slot.ps1:312`). Nothing left behind.

---

## 8. Several mechanisms for the same thing

1. **Reading a switch: four ways.** `EnvSwitches::Get` (192 sites); raw `std::getenv` for registered names (4 sites, bypassing the test gate; 1.2); raw `getenv`/`SDL_getenv` for all 41 `AURORA_*`; and six private wrappers: `EnvOrSetting` (`eight_view_mode.cpp:70`), `SwitchOn` (`pad_health.cpp`), `EnvInt` (`perf_sampler.cpp`), `towerSetting` (`hud.part.h:549`), `ParseTestInputs` (`simple_controls.cpp:249`), `env_on` (aurora `bloom.cpp:53`).
2. **Parsing a switch: no shared helper.** About 100 hand-written `static const bool s_x = [] { const char* v = EnvSwitches::Get(...); return ...; }();` blocks with at least five different meanings of "on": set to anything, even `0` (49 sites test `!= nullptr` only); not `"0"` (47 `strcmp(v, "0")` sites); first character is `'0'`/`'1'` (9 sites); exactly `"1"`; numeric (38 `atoi`/`strto*`). So `MKW_EXP_BOOT_BIKES=0` turns bikes on, while `MKW_GX_FIFO_FAST=0` turns the fast path off. The registry has the names and tiers but not the type or default, which is why the doc (Q3) cannot be generated and why mis-tiering went unnoticed. **Proposal:** add `type` (flag / kill / enum / int / path) and a one-line description to the `Entry` struct and give `EnvSwitches` typed readers (`On(name)`, `Off(name)`, `Int(name, default)`, `Is(name, "check")`). Then doc 47's table is generated from the registry at start-up or by a script (Q3 done by construction), and each ~6-line lambda becomes one line. Behaviour-preserving only if each call keeps its current meaning, so the type must be assigned per switch from the existing read site, not by rule; the 49 presence-only switches should stay "any value" until someone decides otherwise.
3. **One setting, up to four stores.** `RuntimeUserConfig` optional field; a mirror `g_*` in `settings_overlay.cpp` (about 60 file-scope variables); an atomic inside aurora (`sSoftThreshold`, `sModernBlur`, `sRacerMaskOn`, `sPerPixelLighting`, `sPixelLightMaps`, `sRadius`); and a per-race latched copy in game code (`RaceSetting(s_kept, ...)`). Plus an env override at one or two of those levels: for bloom soft threshold the value can come from `[video] bloom_soft_threshold`, `MKW_GLOW`, or `AURORA_BLOOM_SOFT`, combined with OR in aurora (`bloom.cpp:57-58`), so the F10 box can show "off" while the env has it on.
4. **Two override layers for the same look settings**: `MKW_GLOW` / `MKW_BLOOM_STRENGTH` / `MKW_NIGHT_RACER_LIGHTING` in the runtime and `AURORA_BLOOM_SOFT` / `_MODERN` / `_RACER_MASK` / `_LIGHTMAP_*` / `_KEY_LIGHT` in aurora; `Pre-Playtest-Check.ps1` uses both sets.
5. **Settings reaching game code: three routes.** Direct `RuntimeConfigFile::X()` (for example `detail_culling.part.h:2138`); forwarders defined in an unrelated file (`split_screen_experiment.cpp:63-71`, eight of them, two dead); accessor functions exported from the menu (`SetRaceInterpolationOverride`, `PAD_HLE_SoloTestingSetting`).
6. **Declarations: headers vs ad hoc.** 128 free-function forward declarations sit inside `.cpp` files under `runtime/src` (regex count, approximate), for example `void GlitchRecorderEvent(const char*, ...); // glitch_recorder.cpp` repeated in `vi.cpp:612` and `split_screen_experiment.cpp:74`. A signature change compiles and fails at link time, or worse links with the wrong arguments for `extern "C"`-style names. The glitch recorder, frame capture, pop-in log and heap check each deserve a 10-line header.
7. **Logging: five paths.** `RT_LOGF(tag, ...)` (546 uses, 462 added by the fork), `RT_LOG(tag) <<` (259), raw `std::cerr` (85), `std::cout` (35), raw `fprintf(stderr, "[tag] ...")` (26, 11 added by the fork). All end up in the same transcript, so this is consistency, not correctness. The fork's own code is nearly all `RT_LOGF`; the 11 raw `fprintf` additions are the outliers.
8. **Defaults: three places** (4.3). **Validation: parser and setter** (4.4). **Button key list: twice** (4.5).
9. **Docs as a second registry.** Doc 47 (116 rows) and the registry (165) are maintained by hand in parallel and have drifted by 38 + 41 switches in four days. Any hand-kept table will drift again; generate it (item 2).

---

## 9. Ranked recommendations (benefit / risk)

1. **Route the three raw-`getenv` test switches through the registry** (`MKW_GLOW`, `MKW_NIGHT_RACER_LIGHTING`, `MKW_TEST_RESOLUTION`). Closes an event-night leak; small. *Verified code path, inferred effect.*
2. **Promote `AURORA_GEOMETRY_REUSE` and `MKW_GX_DL_DIGEST=generation` to defaults (P14).** Today every check, every playtest build and the PGO profile run with them and the bare exe does not. *Verified.*
3. **Give the registry a type, default and description per switch, and typed readers; generate doc 47 from it (Q3).** Removes ~100 hand-rolled parse blocks and five meanings of "on". Medium effort, mechanical, must keep each switch's current meaning.
4. **Register `AURORA_*`** (41 unlisted switches, two of them test hooks). Either extend `MkwVariables()` to the `AURORA_` prefix (log + warning line + test gate) without touching aurora, which is a 10-line change, or pass values into aurora through setters.
5. **Fix the four tier errors** (COINMATRIX, SND_NATIVE_VOICE, HUD_SOLVER, LOD_SCALE_CULL) and re-tier the four env-only "settings". Trivial.
6. **Remove the 13 strong obsolete candidates** and the dead config code (spectator_screens/pads chain, `RacerLight` accessors, 8 forwarders). Small, low risk, deletes one file.
7. **Fork settings table (`runtime_config_fork.def`)**: 7 places per setting down to 2, single default, no upstream conflict. Medium.
8. **Split the fork-only parts out of `settings_overlay.cpp`** (steps 1-4 and 6 of 5.2): about 600 lines, pure moves, lets two workers edit at once (Q4). Low risk.
9. **Headers for the diagnostics' entry points** instead of 128 ad hoc declarations; move the B16 fix out of the "log" file; move the heap-check tick out of the TV tower.
10. **Decide the parked experiments**: LOD study (422 lines), draw-replay study (505), TV graphics family, the 12 medium obsolete candidates, and whether the `MKW_FLOAT_FAST_PATHS=0` / `--no-shadow-singles` reference paths get a test target or go.
