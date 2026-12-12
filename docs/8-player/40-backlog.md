# 8-player backlog

The one backlog. Open items only, one short row each; full rows, history and finished items are in
[40-backlog-history.md](40-backlog-history.md) (search it by id). Look up your row with grep; don't read the history up front.

## Next up

The conductor keeps this current; the user reorders. Within the 2-3 code-worker limit.

| # | Task | Needs |
|---|---|---|
| 1 | ~~U2~~ merged Dec 12 (9f54eae; 8 screens 8.75 -> 7.88 ms, 12 screens 13.7 -> 12.1 ms). PGO retrain on it: new profile 0.26 ms slower, shipped profile kept. Left: #459's three safety rules (doc 75) | done |
| 2 | ~~D1~~ draw replay default on Dec 12 (abeb02e; 8.24 -> 7.59 ms, `MKW_DRAW_REPLAY=0` kill switch); a bare exe now equals the played build (P14 done) | done |
| 5 | **E2-E4** (set format, presets, organiser panel) once the org has picked its points table and rules; Mii names in the results export | org input |
| 6 | 12 players: clipped vehicle names on 16:9 (doc 85), **M16** team select in battle, **M17**, **M18** | free slot |
| 7 | **G13** "Texture detail: Original / Sharp" setting | the user's answer on the texture sheet |
| 8 | Module split (doc 79 group C), fork README, then mod support (doc 51) | after U2 |

**Performance lane** (its own track): small exact wins under the 0.05 ms rule; nightly PGO (Dec 12 05:15); Q5 named addresses between other work.

## Open items

| Id | Item | Area | Latest |
|---|---|---|---|
| X7 | **A portable install rewrites the account's "WiiCompiled 8P" shortcuts.** `--portable` setup still creates the Desktop and Start Menu shortcuts on a first install (InstallerEngine.cs:716; only the uninstall entry is skipped), pointing them at the portable folder. Portable installs should not touch shortcuts. Found Dec 11 on Mark during release testing; shortcuts restored. | Installer | Queued Dec 11, 2026. |
| B1 | TV screen for the 3-player race's 4th screen | TV director | Changes the Dec 5 decision "screen 4 of a 3-player race follows the base game: free camera, no HUD" (doc 38, X8). The race table already marks it `kNativeCpu`; the TV kind/flags would be the switch. |
| B2 | Join sound: the ascending notes sound bad with 8 players | Menus / audio | `MenuNotePattern` in `eight_view_menu.cpp`, `MKW_EIGHT_VIEW_NOTES` switch for trying patterns by ear. |
| B3 | TV screen UI too loud | TV director / tower | `tv_tower.part.h`, `tv_tower_rows.part.h`, `tv_director.part.h`. |
| B4 | A random purple box appears on the TV screen | TV screen | Find what it is (a players 5-8 colour, purple = slot 4's HUD colour, suggests a HUD element or a result row tinted for the wrong slot). |
| B5 | Connect-screen icon consistency | Menus | `menu_connect.part.h` (controller icon, message 9502). |
| B6 | Colour the Wii Remote in that icon | Menus | Same place; follow the box colour like the rest of the icon. |
| B7 | F10 option: vertical 2-player split | Rendering / layout | A screen-layout option for 2-player races; keep the game's layout as default. |
| B8 | Controller schemes (decided Dec 6, doc 42 section 0): | Controls / menus | Bindings for Manual-Modern; code for Simple's trick timing and auto-gas. Implementation after the base-game layout fix lands. |
| B9 | A second copy of a players 5-8 driver drawn on another screen's kart | Rendering / culling | ... x world (given this screen's view when it matches another screen's). Headless check: `Launcher/Test-StaleView.ps1` (rings5: wraps with the old rings; fixed: 9-view rings, no wraps, and the `MKW_TEST_STALE_VIEW=8:3` fault caught). |
| B10 | GameCube pads through Mayflash adapters, checked for 8 players | Controls | User, Dec 6, 2026: "a task for another day". Needs the user's adapters for hands-on testing. |
| B11 | Controller layout presets (Classic / Modern / Custom), MK8-style | Controls / menus | After the Simple controls design pass (round 5) settles. |
| B12 | 1-player drift page shows pre-rendered pictures for Automatic / Manual | Menus | User, Dec 7, 2026: "we'll need a different eventual method for replacing that". The 8-player page's blank labels (same playtest) went to the Simple controls worker in round 8. |
| P1 | Translator: fewer host stack spills / register pressure | Performance / translator | ... (`--no-indirect-call-cache`): -0.08 ms median / -0.12 ms mean game busy at 8 screens, 4 clean night pairs. Merged via `w/translator-src` (U1). Left for later: condition-register fields (4%), the runtime's mutex lock/unlock (~6%). |
| P2 | Draw replay: cheaper recorded first draw | Performance / draw replay | After the slow-start hunt; only if tonight's (Dec 8 01:30) A/B shows replay close to paying. |
| B13 | Thwomp asks for ClipInfo of screens 5-8 | Rendering / objects | Seen in the Dec 7 playtest log (`MergePlay ... pid66332`, line ~1064). |
| T3 | Compiler cache for builds | Tooling | ... races don't pay the compile. Clean environment includes a fresh UserData per check: Visual-Check on a copy holding the user's settings (Auto, 4x MSAA, per-pixel lighting) differs from itself by 0.003-0.016% of pixels (Dec 9). |
| T5 | Boot straight into any menu page | Tooling | ... players 9-12 pick but their racers stay type 5 (`eight_view_picks.cpp` FillEmptyPlayerRacers, kept at 8 on Dec 9 because filling 9-12 crashed before they had picks). A game fix for the 12-player owner; the case is the check. |
| T6 | Headless fast-forward for pass/fail tests | Tooling | ... need a long race), then skipping the course intro in test boots; fast mode only reached ~1.4x on M8 (a frame costs nearly the whole 60 Hz budget on Mark), so draw skipping would be the only way past that. Parked Dec 10, 2026. |
| T7 | Live tuning panel for visual work | Tooling | ... players > Race HUD size > "HUD tuning (debug, not saved)": solver margin share, least margin, gap share, compact lap size and each grid's element size, live, with "Copy values" and "Reset". Camera and cell-size sliders not done. |
| T8 | Fewer hand-offs through the conductor | Process | Queued Dec 9, 2026 (user: "Yeah queue those sure"). Needs the user's OK on the CLAUDE.md wording. |
| T9 | Boot hang, seen once on the second PC | Tooling / boot | Seen once; not investigated. |
| G1 | Real shadows for karts, drivers and items (doc 55 on `w/gfx-audit`, 147d8a4) | Graphics | User asked to consider it (Dec 8, 2026). Worker's verdict: its own project after soft edges and fading are in and playtested. |
| P6 | PGO retrain after the upstream #452 merge | Performance / build | B14 turned out not to be a bug, so this can go ahead. |
| X1 | Optional external haptics (Buttplug.io / Intiface Central) | Controls / haptics | ... build as an F10 setting hidden behind an advanced/developer features switch (off by default, nothing visible until that switch is on). No network code runs until it's enabled. Start from aurora's rumble dispatch. Low priority. |
| G3 | Anti-aliasing for what MSAA misses (research, low priority) | Graphics | Asked Dec 8, 2026 (user, curious). |
| P7 | Fresh game-thread profile with the geometry cache on (measurement only) | Performance | ... done (doc 60). Option 6, the lock fast path, was built and is exact but saves only 0.03 ms; shelved on `w/mutex-fastpath` (doc 61). The sampler overstates very short, very frequent hooks, so only on/off frame-time pairs count. |
| P8 | Measure the whole sound path once (doc 62) | Performance | Queued Dec 8, 2026 (user), after the current playtest. About an hour, measurement only. |
| P9 | Measure how much of the game thread is the draw phase (measurement only) | Performance | Queued Dec 8, 2026 (user). About a day; next to P8, in a quiet window. |
| P10 | Re-check native sound loops under the new acceptance rule | Performance | **Parked Dec 11, 2026: no measurable gain.** 5 clean off/on pairs on Mark (alone, 8 screens, 75 s): game thread 7.87 vs 7.85 ms, about -0.01 ms (pairs -0.04 to +0.02), under the 0.05 ms bar. Check mode clean. Code stays on `w/native-audio-loops-r` (rebased on main 0a4cdde), not merged. Numbers in the history row. |
| P11 | Stage 3 retry with per-screen particle state | Performance (research) | Queued Dec 9, 2026 (user). Next free slot after the current three workers. |
| P13 | PGO retrain in the nightly job | Performance / build | ... 01:15, action `powershell.exe -NoProfile -ExecutionPolicy Bypass -File D:\mariokart_8_player\Wiicompiled\Launcher\Nightly-Pgo.ps1`, "Stop the task if it runs longer than 4 hours". Every couple of weeks is enough (see above). |
| P14 | Switch retirement pass | Maintenance | Queued Dec 9, 2026 (user), for tonight once the current workers have reported. |
| T2 | 12 players, milestone 2: main-menu "9-12 players" entry | 12 players / menus | Queued Dec 9, 2026 (user), after w/twelve-m1 merges. In progress Dec 9 on `w/twelve-menus` (layout-design session). |
| H1 | Race HUD scaling (doc 71) | 12 players / HUD | ... through the existing AddControl/snprintf hooks (no new hook), and each player's place, lap and item window is scaled about its screen's corner while the page draws; 4P Visual-Check at 100% identical, 140% checked in a 4P capture. |
| H2 | HUD layout rule (doc 73 on `w/hud-layout-study`) | 12 players / HUD | ... resolution and window shape (Hor+ widths, odd aspect ratios, resized windows); include FINISH! and other centred pop-ups (placed from the cell centre, not the 4P quadrant mapping); captures at several window shapes in the check. |
| C1 | Controller connectivity for 12 wireless players | Input / events | ... out at once). Player lights were already written once per change, and input is already read before effects go out. Both off by default; checked headless only (no real pads on Mark): needs a playtest with wireless pads (step 3). |
| B21 | CPUs still sometimes share a character with players 5-8 | Race setup / 12 players | Given to `w/twelve-m3` step (b2) Dec 9 (same files): avoidance for players 1-12 plus a check over several seeds. |
| B22 | FINISH! sits too low for the four players on the left at 8 players | HUD | ... every cell); user, Dec 9: "Might have just been the case at a different resolution idk, rather in our new hud shit we can make sure we are doing things cleanly in a way that scales well at different resolutions". Folded into H2. |
| B23 | Last-place auto-finish missing for players 5-8 | Race rules | Given to `w/no-cpu-vs` Dec 9 as its second task: extend to every local player (5-12), headless check with a slow player 5-8, check battle and Coin Runners too. |
| B28 | Culling frustum twice the view's angle | Performance / culling | **On in the playtest build Dec 11** (launcher and the merge checks' switch list; M8, M12, B12 pass with it on): 0.3 ms less per frame at 8 screens, 0.4-0.65 ms at 12, all 8 pairs agree; pictures identical. **Default on in the code since 33fc79d** (Dec 11); `MKW_EIGHT_VIEW_CULL_VIEW=0` turns it off. |
| B29 | 2 players side by side from 21:9 | Window shape / HUD | Deferred from `w/camera-grids` (needs H2's per-cell HUD). |
| M16 | Team select at 9-12 players, versus race and battle | 12 players | Queued Dec 11, 2026 (user, via the 12-player worker), after the pick pages are settled. |
| M17 | Stray team marker in 12-player Coin Runners | 12 players | Queued Dec 11, 2026. Not investigated. |
| M18 | "Check Teams" lists only players 1-4 | 12 players | Queued Dec 11, 2026. May predate the card pages. |
| G6 | Bloom makes night tracks look bizarre | Graphics | Dec 10: options with captures for the user to pick (shared notes `night-readability/`). Recommendation: new bloom + `racer_light = 5` (mask + soft). Next: user picks; then a menu entry. |
| G4 | MSAA and per-pixel lighting apply live; aspect ratio at the next load | Graphics / settings | Asked Dec 9, 2026 (user). In progress on `w/live-video-settings` (built on `w/auto-res`), merges with it. |
| G5 | Native HDR output (Dawn/D3D12), parked | Graphics | Parked. Rebase onto current main before any further work. |
| Q2 | GitHub checks on our branch | Maintenance / auditability | Queued Dec 9, 2026 (user: "Queue all of it"). After T3 + T2. |
| Q3 | Switch table | Maintenance / auditability | Queued Dec 9, 2026 (user: "Queue all of it"). Right after P14. |
| Q4 | Split the giant files | Maintenance | Queued Dec 9, 2026 (user: "Queue all of it"). After the 12-player menus and live video settings merge (both touch these files). |
| Q5 | Name the game's addresses | Maintenance / portability | ... region_address_tests checks the table's rows convert to NTSC-U/J (w/ci-fix). Left: recomp_mod_loader.cpp (patch ranges, skipped), host_cpu_baseline.cpp (CPUID leaves, not addresses), gx/vi/menu/HUD/camera files of other owners. |
| Q6 | Docs index | Docs | Queued Dec 9, 2026 (user: "Queue all of it"). Started Dec 9 on `w/docs-index`. |
| Q7 | TODO/HACK triage | Maintenance | Queued Dec 9, 2026 (user: "Queue all of it"). Low priority, pairs well with Q4. |
| U1 | Upstream merge, Dec 9 | Upstream | ... **#459 studied Dec 10 ([75](75-vtx-shadow-459-study.md)):** keep our vertex-state copy, port upstream's three correctness rules (+ optionally its fixed-size list cache, after a timing pair); resolve #459's conflicts as ours. |
| U2 | Upstream merge, Dec 10 afternoon: | Upstream | Queued Dec 10 (user: "Sure queue it that way"), translator worker after w/translator-src lands; timing in the quiet window; PGO retrain after. |
| P16 | Cull with each cell's real view (B28, `MKW_EIGHT_VIEW_CULL_VIEW=1`, branch `w/cull-view`): timing pairs | Performance / culling | **On in the playtest build Dec 11** (launcher and the merge checks' switch list; M8, M12, B12 pass with it on): 0.3 ms less per frame at 8 screens, 0.4-0.65 ms at 12, all 8 pairs agree; pictures identical. **Default on in the code since 33fc79d** (Dec 11); `MKW_EIGHT_VIEW_CULL_VIEW=0` turns it off. |
| G8 | Rim light for night racers (study, after the event) | Graphics / event readability | Queued Dec 10, 2026 (user: "Sure queue it up"), after the event; G7's soft cap (Balanced) is the near-term fix. |
| G9 | Atmosphere study: per-course colour grading and fog (optional look) | Graphics / look | Queued Dec 10, 2026 (user: "Sure go for it"), after G7 (Balanced racer lighting). |
| G10 | Selective bloom for course light sources (night courses) | Graphics / look | Parked Dec 10, 2026, after G9. Contact shadows / AO: parked (low value in small 8-12 cells, costs GPU time; maybe 1-4 players later). |
| G12 | Small look extras: | Graphics / look | Queued Dec 10, 2026, after G9. Later: boost/Star light splashes on the player's kart (event-driven, after the event). Contact AO stays parked. |
| G13 | HD remaster pass: fix what high resolution reveals | Graphics / faithful | Queued Dec 10, 2026 (user: "Sure go for it"), after G11, ahead of G9 (atmosphere). |
| L2 | Compare 3x3 (8 players + a TV screen) against 4x2 for 8 players on 16:9 | Layout / event readability | Queued Dec 10, 2026, study only. |
| L4 | Second window: a mirror of the game image | Event (broadcast screen) | **Done Dec 12** (ef0d50a, aurora 4d43f84): `MKW_MIRROR_WINDOW=1`, off by default; flat pacing at 8 screens, about 0.4 ms on the render worker; not yet tried on a real second display. |
| P3 | Cheap build/system experiments E1-E3 (doc 52): | Performance | Queued Dec 7, 2026; starts after the slow-start count, one night A/B each. |
| P4 | Per-screen draw threads, design pass only (doc 52 section 3) | Performance / 12 players | Queued Dec 7, 2026, after P3. Biggest payoff, biggest risk. |
| P5 | Draw replay round 2: | Performance / draw replay | Replaces P2 (the first-draw cost is not the limit, doc 33 A/B Dec 7). |
| Q8 | Bugs found by the consolidation audit (doc 79 section 2) | Input / 12 players | Group A merged in `f287fea0`: X1, X2, X3, X5 fixed; M8/M12/SOLO12 pass and ControllerRules 4/4. X4 remains. Rumble still needs a real-pad feel check. |
| Q9 | Consolidation plan (doc 79 section 4) | Maintenance | ... translator; Pre-Playtest-Check M8, M12, and SOLO12 passed Dec 10. Keep the shared-kart/team old pick path until M13 works; Aurora setting aliases need a separate compatibility pass. D1, D2 and a clean timed baseline remain open. |
| Q11 | Typed-structs leftovers (doc 27 "Progress") | Code health | Moved here from memory Dec 11, 2026. User: do it "when it is pertinent", not dropped. |
| L5 | Players split across two displays (one double-wide image, half the players per TV) | Event (two TVs) | **Prototype merged Dec 12** (fec1c6b, one map per display 06256ed), `MKW_DUAL_DISPLAY=1`, doc 91. 60 fps at Auto resolution, 33 fps at x4. Left: a real second display, 9-11 players' empty cells all on the right TV, battle/Coin Runners, the event PC's GPU. |
| L6 | Two-screen menus: screen count, Screen 1/2 assignment in the team-select style, per-screen pick pages with a strip for the other screen | Event (two TVs) | Design study and mockups started Dec 12 (session two-screen-menus, doc 92); build only after the user has judged the mockups. |
| E0 | 12-player VS solid: awards with 9-12 checked, any 12-player results bug fixed, a 12-race set played start to end | Event mode (doc 93) | Needs a playtest. |
| E1 | Results export: CSV and table-maker text per race, in a Results folder | Event mode (doc 93, 94) | **Done Dec 12** (41c3f10), on by default, `MKW_RESULTS_EXPORT=0` off. Left: Mii names in the rows (then tags), a playtest of a multi-race set, battle points vs the battle page. Found: 8 racers use 15-11-8-6-4-2-1-0. |
| E2 | Set format: race count up to 12, points table choice, tie rule | Event mode (doc 93) | Needs the org's table and tie rule. |
| E3 | Ruleset presets on the rules page, a file copied between PCs | Event mode (doc 93) | Needs the org's standard rules. |
| E4 | TO panel in F10: standings, void/restart race, end set, tags, resume after a crash | Event mode (doc 93) | Needs the org's pause rule; touches settings_overlay (shared file). |
| E5 | Quick setup: checklist, assign controllers by pressing | Event mode (doc 93) | Touches pads and F10 shared files: conductor assigns. |
| E6 | Heats: spreadsheet template first, then an in-game page | Event mode (doc 93) | Needs the org's heat size and advancement. |
| E7 | Team VS at 9-12 players | Event mode (doc 93) | Same work as M16, M18. |
| E8 | Spectator view: TV camera on the mirror window, standings between races | Event mode (doc 93) | After L4's own view; doc 22. |
| E9 | Controller bridges | Event mode (doc 93) | Doc 72; ESP32 boards arriving for a comparison with the Pico. |

## Done or closed (full rows in the history file)

T1, T2, T4, B14, B15, B16, B17, G2, P12, L1, M12, B18, B19, B20, B24, B25, B26, B27, B33, M13, B32, B31, B30, Q1, P15, G11, Q10.

## Tracked elsewhere

Race table steps 6-8 (doc 38), menu player table, Mii picks for players 5-8 (`parked/mii-voices`).
