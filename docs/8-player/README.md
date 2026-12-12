# WiiCompiled 12-Player docs: start here

The fork is WiiCompiled with 8 local players (12 is the goal), each on its own screen. These docs were written
by many sessions over about two weeks, so some are history. This page says which are current.

- **New here?** [For players](players.md) (how to play, settings, known issues) and
  [for developers](developers.md) (where the code is, building, which notes to read first). The numbered notes
  below are the detail behind those two pages.
- **Next release:** [draft release notes](release-notes-draft.md).
- **What to do next:** [40 backlog](40-backlog.md), the one list of open work.
- **Where 12 players stands:** [66](66-twelve-player-plan.md) (plan, plus built milestones in sections 8 and 9).
- **How to build and test:** [84](84-build-and-test.md).
- **How sessions work:** `CLAUDE.md` in the repo root.

**Status words:** *current* = still describes the code; *done* = built and finished, read for the why;
*historical* = a record of a step or an old plan; *replaced by N*; *design, not built* = nothing in the code yet;
*parked* = tried or studied and set aside; **?** = I could not tell from the doc's top and doc 40.

Docs numbered 49, 53, 54, 56, 60, 68, 69, 71 and 78 are cited by other docs but are not on this branch (they live on
their own `w/` branches, for example 53 on `w/draw-threads`, 71 on the HUD study branch, 78 on `w/look-matrix`). Numbers are
not reused or renumbered.

## Docs

| # | Title | What it is | Status |
|---|---|---|---|
| [01](01-split-screen.md) | Split-screen | How the game picks screen count, builds its per-screen renderer list and draws it; every 4-player limit | current (base-game reference) |
| [02](02-per-screen-effects.md) | Per-screen effects and EFB copies | Bloom, DoF, shadows and other framebuffer-copy effects, per screen | current reference |
| [03](03-memory.md) | Memory and heaps | MEM1/MEM2 sizes, how race heaps are sized | current reference |
| [04](04-input.md) | Input: the 4-port limit | The three layers (aurora, runtime, game classes) that had 4 ports | historical (the limits were lifted; see 12) |
| [05](05-double-draw-experiment.md) | Draw every screen twice | Experiment to size 8 screens; code removed Dec 3 | historical, replaced by 06 |
| [06](06-eight-view-mode.md) | Experimental 8-view mode | The first playable 8-screen prototype and its patches | historical (the mode is now the real code, see overview) |
| [07](07-profiling.md) | Profiling the 8-view mode | Per-thread timing; why races run at 30 fps by design | done (numbers superseded by 17, 48) |
| [08](08-eight-controllers.md) | Eight controllers | Plan for players 5-8 on their own pads | done, replaced by 12, 20, 39 |
| [09](09-audit.md) | Best-practices audit (Nov 30) | Read-only review with lettered findings | historical; findings tracked in 44 |
| [10](10-audio-inventory.md) | Race audio inventory | Every per-screen audio structure and a two-bank design | done (bank design built: `eight_view_audio.cpp`, `audio_2d/3d.part.h`); the inventory stays as reference |
| [11](11-player-colours.md) | Player colours | Where each player's colour is defined and drawn | current |
| [12](12-input-inventory.md) | Input inventory and design | Every place input keeps per-player state, one design | reference for the inventory; the design was overtaken by 39 |
| [13](13-race-state-inventory.md) | Race state inventory | Scenario, Raceinfo, karts, items, cameras per player | done; the "racers 5-8 are CPUs" parts are replaced by 16, 20 |
| [14](14-ui-inventory.md) | UI inventory | Pages, HUD, pause, results, selects per player or slot | reference for the inventory; the design was built (`menu_*` fragments) |
| [15](15-player-picks.md) | Picks for players 5-8 | Character, vehicle, drift picks store and second round | done |
| [16](16-build-as-local-plan.md) | Build racers 5-8 as local players | The plan; now the only path since Dec 3 | done |
| [17](17-performance.md) | Performance at 8 players | What costs most at 8 screens, GX copy fix | historical (Dec 1-3 numbers; see 48, 52) |
| [18](18-menu-flow.md) | Menu flow for 5-8 players | Design for the main-menu to race flow | done (built; the second-round part is marked superseded in the doc) |
| [19](19-rumble.md) | Rumble for players 5-8 | Design and what was built (option C) | done |
| [20](20-local-parity.md) | Local parity of every reader | Every game reader of local/screen state, fixed or retired | current reference |
| [21](21-six-screen-layout.md) | Six-screen layout and TV screen | 3x2 grid, spare TV screen for 5 or 7 players; on by default | done |
| [22](22-tv-director-ideas.md) | TV director | Ideas and the built camera director and tower | done (director and tower built, past step 3) |
| [23](23-broadcast-philosophy.md) | A broadcast from first principles | What the TV screen is for; steps A and C built | partly built; direction note |
| [24](24-battle-mode.md) | Battle mode with 5-8 players | Balloon Battle and Coin Runners; on by default since Dec 5 | done (first steps); see 40 B1b |
| [25](25-performance-roadmap.md) | Performance roadmap | Ordered plan from doc 28's ideas | historical (Dec 2); see 36, 48 |
| [26](26-cpu-character-picks.md) | CPU picks with 5-8 players | CPUs may no longer copy players 5-8's characters | done |
| [27](27-typed-structs.md) | Typed game structures | Plan and log for replacing raw offsets | done, leftovers in memory notes (some constants still raw) |
| [28](28-wild-performance-ideas.md) | Wild performance ideas | Brainstorm of every speed idea | historical brainstorm |
| [29](29-race-replays.md) | Race replays by re-simulation | Record inputs, re-run the race; replaces video replays | design, not built |
| [30](30-pgo.md) | PGO as the normal build | Stored profile, every build is PGO | current |
| [31](31-visual-check.md) | Visual check | Same race, same pictures: capture and compare | current (`Launcher/Visual-Check.ps1`) |
| [32](32-draw-replay-study.md) | Draw-replay study | Measurement of repeated drawing at 8 screens | done (led to 33) |
| [33](33-draw-replay.md) | Draw replay | Draw a model once, replay GX output; exact but no net gain; off by default | parked (candidate for retirement, 40 P14) |
| [34](34-lod-and-distance.md) | LOD and distance hiding | The floating drivers; option A "keep" on by default | done |
| [35](35-installer.md) | Installing the fork | How others install it, under a separate identity | current |
| [36](36-performance-attempts.md) | Every performance attempt | One list: on, opt-in, experiment, rejected, parked | current (as of Dec 5; later work is in 48, 52, 58, 59) |
| [37](37-overnight-dec5.md) | Overnight report, Dec 5 | Decisions waiting on the user that night | historical |
| [38](38-race-screen-table.md) | One race screen table | Design: one answer to "which racer is on screen N"; cases for the checks | partly built: steps 0-5 done, 6 started, 7-8 open |
| [39](39-controller-rules.md) | Controller rules | One model of which pad is which player; tested by `Test-ControllerRules` | **current**, built; the doc for which pad is which player |
| [40](40-backlog.md) | Backlog | The one list of open work, by id (B, P, G, T, H, C, Q) | **current, the source of truth** |
| [40 history](40-backlog-history.md) | Backlog history | Every backlog row in full, finished items, the old Next up list; search by id | reference |
| [41](41-controller-layout.md) | Controller layout | Base game's GameCube controls on every pad | done |
| [42](42-controller-layout-proposals.md) | Optional controller layouts | Proposal; Simple (now "Modern") scheme decided | done for Simple; presets still open (40 B11) |
| [43](43-simple-controls-research.md) | "Simple" controls research | MK8-style scheme; built Dec 6 (section 8) | done |
| [44](44-technical-audit.md) | Independent technical audit | Read-only audit with fix list (P0-P2) | current as a checklist; some items fixed, see its status column |
| [45](45-dead-zones.md) | Stick dead zones | How the stick reaches the game, default dead zones per pad | current |
| [46](46-localcount-inventory.md) | Local player count readers | Every game code place that reads the count | current reference (for 12) |
| [47](47-env-switches.md) | Environment switches | Inventory and registry of `MKW_*` switches | current, but its list lags: 210 switches exist, it names 116 (doc 79 appendix d has the full table) |
| [48](48-performance-plan.md) | Performance plan | Where a frame goes now, ranked ideas, worker briefs | current (Dec 6); partly acted on |
| [50](50-float-emulation.md) | Float emulation | Cheaper PowerPC float emulation, bit for bit | done (merged) |
| [51](51-mod-support.md) | Mod support by re-translation | Plan for mods; proof of concept in `51-mod-support-poc/` | design, proof of concept only |
| [52](52-performance-next.md) | Performance: more headroom | Where more frame time can come from | current; results in the next row |
| [52](52-performance-next-results.md) | Results of the three cheap experiments | Outcomes: one already in, one parked, one no win | done (meant to fold into 52) |
| [55](55-graphics.md) | Graphics improvements | Six candidates checked; settings added, all off by default | current |
| [57](57-bloom.md) | Bloom | How the game draws it; three gentler settings | done |
| [58](58-render-side-profile.md) | Render side profile | Where aurora's frame time goes | done (led to 59) |
| [59](59-geometry-reuse.md) | Geometry reuse in aurora | Design plus built level A (FIFO 6.70 to 4.57 ms) | done (level A built; further levels not built) |
| [61](61-mutex-fast-path.md) | Lock fast path | Exact but under the noise; shelved Dec 8 | parked (branch `w/mutex-fastpath`) |
| [62](62-sound-on-its-own-thread.md) | Sound on its own thread | Research; measurement open (40 P8) | design, not built |
| [63](63-draw-phase-untangle.md) | Making the draw phase read-only | What the draw phase writes besides draw data | research; feeds 40 P9, P11 |
| [64](64-parallel-karts.md) | Parallel kart updates | Speculate and check; verdict no-go | parked (re-measure is 40 P12) |
| [65](65-visual-only-rule.md) | A looser exactness rule | Race identical, visual state may differ | research (not adopted as a rule) |
| [66](66-twelve-player-plan.md) | Twelve local players | The plan; sections 8-9 record milestones 1 and 2 | **current**, the 12-player plan |
| [67](67-connect-menu-study.md) | Controller-connect screen | Matching the base game's look; layout B decided and built | done |
| [70](70-view-matrix-batch.md) | View matrices in one batch | Computing every screen's view matrices together; built (`MKW_VIEW_MATRIX_BATCH`) | historical (built) |
| [72](72-controller-bridge-study.md) | Wireless controller bridge | Study for 12 wireless pads (40 C1); no code or hardware | design, not built |
| [73](73-hud-layout-solver.md) | HUD layout rule | Measure, anchor, prioritise, solve per cell (backlog H2) | partly built (steps 1-2; `hud_layout.part.h`) |
| [74](74-aspect-ratios.md) | Window and display shapes | Grids, field of view, HUD and menus at every aspect ratio | **current**, built Dec 10 (its section 11) |
| [75](75-vtx-shadow-459-study.md) | Vertex shadow and upstream #459 | Study for the upstream merge decision | historical (study) |
| [76](76-race-haptics.md) | Race haptics | Native rumble, drift charge and graded race outcomes through Intiface | design, not built |
| [77](77-settings-audit.md) | Settings audit | Every F10 and Config.toml option, the clashes, and the reorganized menu | **current**, built Dec 10; the doc for settings |
| [79](79-consolidation-audit.md) | Consolidation audit | Read-only audit of size, duplication, switches, portability, build and docs, with a ranked plan; seven detailed reports in `79-consolidation-audit/` | **current** (Dec 10); plan in its section 4, backlog Q8 and Q9 |
| [80](80-independent-audit-notes.md) | Independent audit notes | Installer file handling, workflow pinning, 12-player coverage questions | done (findings 1-3 fixed and verified) |
| [81](81-eight-players-3x3-vs-4x2.md) | 8 players: 4x2 or 3x3 with a TV screen | Cell sizes, views and frame times; test switch `MKW_EIGHT_VIEW_EIGHT_3X3` | study; 4x2 stays the default |
| [82](82-hd-remaster.md) | HD remaster pass | What high resolution reveals, ranked, with proposed fixes | study (backlog G13) |
| [83](83-two-player-side-by-side.md) | 2 players side by side | Tall halves, the game's 2P HUD mirrored, shared minimap on the divider; switch `MKW_TWO_PLAYER_VERTICAL` | test switch, off by default |
| [84](84-build-and-test.md) | Building and testing the fork | What you need, how a build is made, the rules that bite, every check | **current** |
| [86](86-second-window-study.md) | Second window: a mirror of the game image | Codex study: texture ownership, surface lifecycle, pacing traps, the first prototype brief | study; prototype queued (backlog L4) |
| [87](87-blue-shell-camera-study.md) | Following the blue shell itself | Codex study: what the TV camera does with a blue shell today, the game's target getter, a first experiment | study; target reading built, the follow camera is not |
| [88](88-broadcast-camera-review.md) | Broadcast camera review | Codex review of the TV director and tower against the code, with an order of work | review; three findings fixed Dec 11, the rest open |
| [89](89-shell-camera-hooks.md) | Blue and red shell camera hooks | Codex study: where a camera pose could be installed, shell states, red shell launch; check script in `research/` | study (static evidence; target layout confirmed at run time) |
| [90](90-mii-audit.md) | Miis and players 5-12 | Audit of the Mii pick, storage, card figures and race setup; test cases MII8 / MII12 | audit; report not reproduced, one guard added |
| [91](91-dual-display.md) | Players split across two displays | Double-wide race image, left half on the player window, right half on the mirror window; pictures, timing, what is untested; switch `MKW_DUAL_DISPLAY` | prototype, off by default (backlog L5) |
| [92](92-two-screen-menus.md) | Menus for two TVs | How the base game builds its multiplayer menus, the flow and mockups for two TVs (How many screens?, Screen Settings, per-TV pick pages with the other TV's strip, waiting), what is new, open questions; pictures in `92-two-screen-menus/` | design, not built (doc 91 is the race split) |
| [93](93-event-mode-study.md) | Running a Mario Kart local with this mod | Study: how competitive MK is run (formats, points, rulesets, start.gg, Smash locals), what the game gives at 12, the event-mode plan E0-E9, legal and hardware risks | study; nothing built, [org] decisions open |
| [94](94-results-export.md) | Results export (E1) | CSV and table-maker text in the Results folder after every finished race; files, offsets, checks | built (w/results-export) |

Other files here: `aurora-buffer-sizes.patch` and `aurora-render-worker-busy.patch` (aurora patches kept for
reference), `51-mod-support-poc/` (proof-of-concept scripts for doc 51), no `images/` folder: game screenshots are kept out of the repo since Dec 10, 2026 (docs name the picture that was there).

## How the 8/12-player code fits together

**The unity build.** Nearly all the mod lives in `runtime/src/hle/eight_view_mode.cpp`. It `#include`s about 34
fragments from `runtime/src/hle/eight_view/*.part.h` (screens, race table, hud, pads, race_input, lakitu, items,
coin stacks, the `menu_*` pages, the TV director and tower, and so on), so they compile as one unit and share
state in `g_state`. Other files stand alone: `eight_view_menu.cpp`, `eight_view_picks.cpp`,
`eight_view_cpu_picks.cpp`, `eight_view_audio.cpp`, `eight_view_layout.cpp`, `eight_view_pads.cpp`. Edit
one fragment and the whole unit rebuilds (backlog Q4 wants it split).

**The screen interface (doc 66, section 8).** Counts are in `runtime/src/hle/eight_view_counts.h`: `kNativeLocals`
4, `kMaxLocals` 12, `kBankedScreens` 8, `kMaxScreens` 12. "Which racer is on screen N" is `ScreenRacerAt(screen)`.
"What kind of screen" comes from the race table. The grid is the `kGrids` table in `eight_view/screens.part.h`
(`GridFor(count)`: 6 is 3x2, 8 is 4x2, 12 is 4x3). Where a screen sits is `CellInLayer` for the HUD layer, plus
`CellInViewport` and `ScissorToCell` for the game's viewport. Use these, not literal 4s and 8s.

**The race table.** `eight_view_race_table.h` and `eight_view/race_table.part.h` hold one table per race, built when
8-view starts and not written during it. Each screen has a kind (native player, native CPU, pad player, spectated CPU,
TV) and feature flags (HUD, Lakitu, listener, and so on), read with `RaceTableLive().At(s)` and `FlagsFor`.
Design and the list of disagreements it replaced: doc 38.

**The HUD.** `eight_view/hud.part.h` builds the game's own HUD controls for each screen and places them with
hand-tuned constants. Scaling and layout studies are docs 71 and 73 (not on this branch); the work is backlog H1 and
H2. Name balloons, coin stacks and the TV tower are separate fragments.

**The input path.** Pads 1-4 go through the game's `PADRead`; pads 5-8 are extra holders. `runtime/src/hle/input/pad.cpp`
copies pad state into the guest, `eight_view_pads.cpp` and `eight_view/pads.part.h` own pads 5-8 and their rumble,
`eight_view/race_input.part.h` and `reconnect.part.h` feed them into the race and the reconnect window. Which pad is
which player is doc 39. Schemes (Modern, Classic) are `input/simple_controls.cpp`; the wireless-bridge idea for 12 is
doc 72.

**Aurora's role.** `aurora-main` is a git submodule (the private fork `BindiJr/aurora-wiicompiled`, branch
`wiicompiled-8player`). It is the graphics and platform layer: it takes the game's GX commands and draws them (the FIFO
processor in docs 58 and 59), and reads gamepads. Commit aurora changes first, then the main repo. In a fresh
worktree run `git submodule update --init aurora-main`.

**The translator.** `translator/` turns the Wii DOL into C++ (`translate-recursive`, `generate-data-init`,
`emit-build-shards`); the runtime in `runtime/` and the generated code compile into one executable. The mod hooks
game functions by address (PAL addresses from `projects/mkwii/MAP.txt`). Hooks on functions the game calls through a
table need a full build, not a ninja-only one. The build is `Launcher/LocalBuild.ps1`, profile-guided (doc 30); mods are
doc 51.

**The checks, in `Launcher/`.**
- `Pre-Playtest-Check.ps1`: headless races, PASS/FAIL per case. The main ones: M8 (8 screens), M12 (12), M6TV and
  M8TV (TV screen), M2 and M3, B6 and B8 (battle), C8 and C8M (Coin Runners, coin-pile grid), SOLO (through the
  menus); the script holds the full list (28 cases on Dec 10).
  `-Quick` runs M8, B8, C8. The cases come from doc 38 section 4.
- `Test-ControllerRules.ps1`: scripted virtual pads against doc 39's rules.
- `Test-StaleView.ps1`: a model drawn with a view made for another screen (backlog B9).
- `Test-SimDiff.ps1`: the same seeded race three times; proves the screens do not change the race itself.
- `Visual-Check.ps1`: frame capture and compare against a baseline (doc 31).

**The backlog.** [Doc 40](40-backlog.md) is the one list. The conductor keeps it; workers grep it for their row instead of reading it whole.
