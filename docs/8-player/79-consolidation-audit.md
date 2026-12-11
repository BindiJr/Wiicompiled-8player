# 79. Consolidation audit: smaller, cleaner, easier to port (Dec 10, 2026)

**Status:** current. An audit and a plan; no code was changed for it. It follows doc 44 (the Dec 6 safety audit)
and gives backlog rows Q3, Q4, Q5 and P14 their concrete steps.

**Method.** Read-only. Seven reviewers each read one area of the fork against the upstream merge-bases
(`f46a7bf0` for the main repo, `ea13f1d` for aurora). Their full reports, with file and line for every claim,
are the appendices in [`79-consolidation-audit/`](79-consolidation-audit/). Each claim there is marked as read in
the code, counted by a script, or inferred. Nothing was built, run or timed for this audit; section 1 says which
baseline numbers are measured and which are still missing.

| Appendix | Area |
|---|---|
| [a](79-consolidation-audit/a-eight-view.md) | The 8/12-player mod code (`eight_view*`), boot and determinism files |
| [b](79-consolidation-audit/b-input.md) | Controllers, player assignment, rumble (runtime and aurora) |
| [c](79-consolidation-audit/c-rendering.md) | GX, aurora's fork changes, graphics options, render-side experiments |
| [d](79-consolidation-audit/d-config-switches.md) | Config.toml, the 210 environment switches, F10 menu, diagnostics |
| [e](79-consolidation-audit/e-portability-build.md) | Portability, CMake, build and test scripts, CI |
| [f](79-consolidation-audit/f-core-audio-translator-installer.md) | Memory, audio, float emulation, hooks, translator, installer |
| [g](79-consolidation-audit/g-docs.md) | Documentation |

## 0. Verdict in one page

The fork is in better shape than its speed of growth suggests in three ways, and worse in four.

**Better than expected**
- Most of the fork is new files, not edits smeared through upstream. Vendored code is untouched.
- Platform code is guarded. A scan of every fork-touched file found one unguarded construct (item P1 below).
  No new libraries, no GPU-vendor checks, no include-case problems.
- The validation tools are real and worth keeping: check modes, SimDiff, the view check, the heap check,
  Visual-Check, the perf guard.

**Worse than expected**
1. **Two bugs in the 12-player input path**, found on the way (section 2). Fix these before any cleanup.
2. **The build the user plays is not the build the code defaults to.** The merge, remote-build and PGO scripts
   all switch on three options (`AURORA_GEOMETRY_REUSE=1`, `MKW_GX_DL_DIGEST=generation`, `MKW_DRAW_REPLAY=1`).
   A bare executable runs a different, less tested path.
3. **There is no interface layer.** 209 function prototypes are typed by hand into source files (21 of them in two
   to four places), 225 mutable globals are shared by the race unit's fragments, and half of all guest memory
   accesses in the mod use a bare number instead of the named structs that already exist.
4. **Experiments and studies ship.** About 2,700 lines of study and probe code and about 19 of their hooks are
   compiled into every build, and 210 environment switches exist where the docs list 116.

The mod's design itself (one race table, one grid table, a count header) is sound. Most of the complexity is
unfinished migrations: each time a better mechanism was added, the old one stayed. Finishing those migrations is
most of the work below.

## 1. Baselines (Dec 10, 2026, main repo `f6ef17a1`, aurora `7a6030b`)

| Measure | Value | How |
|---|---|---|
| Handwritten code the fork adds | +51,106 / -1,513 lines in 230 files | `git diff --numstat f46a7bf0`, code files, no vendored code, no docs |
| ... of which runtime `src` + `include` | +42,893 / -991 in 149 files (91 new) | same |
| ... runtime tests / translator / scripts / installer | +1,821 / +867 / +4,295 / +602 | same |
| aurora fork | +7,898 / -633 in 60 files, 100 commits | `git diff --shortstat ea13f1d` |
| Docs the fork adds | +19,020 lines in 72 files | same |
| Runtime source files at HEAD | 137 `.cpp`, 68 `.h`/`.inc` in `src`; 91 headers in `include` | `git ls-files` |
| Largest fork files | `detail_culling.part.h` 2,545; `draw_replay.cpp` 1,867; `settings_overlay.cpp` 3,629 (1,643 ours); `guest_types.h` 1,316; `screens.part.h` 1,228 | line counts |
| Largest fork functions | `DirectTvCamera` 603; `push_gx_draw` (aurora) 537, was 151; `SimpleControls::ApplyPort` 519; `DrawSharedHud` 454 | brace matching |
| Mod code (`eight_view*`) | 35 fragments, 20,493 lines, two translation units, 259 file-scope mutable globals | appendix a |
| Hooks | about 250 added by the fork; 832 hooked addresses in all | appendix f |
| Environment switches | 210 (165 `MKW_*` registered, 41 `AURORA_*` unregistered, 3 `WIICOMPILED_*`) | appendix d |
| Config.toml keys | 73 (23 added by the fork) | appendix d |
| Executable | 72.7 MB (MergePlay, release build) | file size |
| Build times | cold release 485 s, cold dev 423 s; warm full 74-86 s; one-line change 20 s (dev, ninja) | doc 40, T3 and T4 |
| Game thread at 8 screens | 8.94 ms per frame (one pair, nightly PGO dry run, Dec 10) | `nightly-pgo\RESULT.txt` |
| Full check set | 15 cases, 9.8 min with `-Parallel 2` | doc 40, T2 |

**Not measured yet:** memory use, and a proper timed baseline (at least 3 clean pairs with Perf-Guard). Both need
the PC to itself, so they wait for a quiet slot. They must be taken before step C1 or any later step in section
4, not before the steps in groups A and B, which cannot change generated code paths in a way timing would see.

**A trap for every file split.** The build is profile-guided, and the profile identifies file-local functions by
file name. Moving such a function to a new file makes the compiler ignore its profile entry until the next
retrain. So: after each code-moving step, retrain the profile (`Train-Pgo.ps1`) before judging its speed, or the
step will look like a regression that is not one.

## 2. Bugs found on the way (not cleanup; for the input and 12-player owners)

| # | What | Where | State |
|---|---|---|---|
| X1 | **Rumble for players 9-12.** Player 9's rumble goes to player 5's pad (index 4 still means the old swap test). Players 10-12 write past the end of a 5-entry table. | `input/pad.cpp:664-715` | checked in the code |
| X2 | A scene change resets only four of the "pad missing" counters, so players 9-12 can read as present for a few updates. Possible false reconnect screen. | `eight_view_pads.cpp:186` | code read; effect inferred |
| X3 | Four pointer checks still use the old end of MEM2 (`0x94000000`) after MEM2 was doubled. A race object above it reads as "no race", which turns interpolation off. | `split_screen_experiment.cpp:471`, `pipeline_popin_log.cpp:25`, `gx_bloom.cpp:79,211` | code read; effect inferred |
| X4 | Three test overrides (`MKW_GLOW`, `MKW_NIGHT_RACER_LIGHTING`, `MKW_TEST_RESOLUTION`) are read before the switch gate runs, so the log says "ignored" while they apply. | `runtime_config.h:1170-1404`, `settings_overlay.cpp:115-207` | code read; not run |
| X5 | `boot_race.cpp:149` still has `player <= 8`; looks missed by the 12-player pass. | | inferred |
| X6 | The hook fingerprint table misses 15 current hooks and its test does not notice. | `mods/hook_fingerprints_ntsc_u.inc` | counted |
| X7 | Unbounded caches in the soft-shadow code. | aurora `shadow_soft.cpp:53-54` | code read |

Also at risk, outside the code: 37 unmerged branches exist only on this PC (with the only copies of docs 49, 53,
56, 60, 68, 69, 71 and 78), and two worktrees hold aurora commits that are on no remote.

## 3. Findings by theme

### 3.1 Unfinished migrations (the main source of complexity)

| Question | Mechanisms today | Should be |
|---|---|---|
| Which racer is on screen N | five | the race table |
| Is this slot a human | about ten; two HUD checks disagree (`hud.part.h:141` vs `race_table.part.h:212`) | the race table's flags |
| Rumble | ports 1-4 through the game's call; 5-12 through a separate path that predates aurora's 12-port support | one 12-slot path (also fixes X1) |
| Which pad is which player | coded once for pads with a port, again for pads without | one assignment function |
| Test pads | three systems; nine `MKW_*` overrides inside the production pad read; three copies of the button-name parser | one test-pad source feeding the normal path |
| Guest addresses | `MKW_GADDR` and `MKW_ADDR` (rename half done: 138 old uses left, and 12 upstream files carry rename-only diffs) | one macro; revert the rename in upstream files |
| Guest struct access | `guest_types.h` exists, yet 572 of 1,182 reads and writes in the mod use a bare offset; `guest_addresses.h` is used by no fragment | the typed structs (Q5) |
| Reading a switch | about 100 hand-written parse blocks, five meanings of "on"; 49 sites treat `=0` as on | typed readers on the registry |
| A setting's default | up to three places, and they disagree (new file `msaa = 4`, getter fallback 1) | one table for the fork's 23 keys |
| Graphics options into aurora | each one has a setter and an `AURORA_*` override read inside aurora; four setters are in no public header | one options struct, set by the runtime |
| Growing a game allocation | five implementations chained in the operator-new hook | one registry |
| Extra-player menu pages | four pages re-type the same group, picked, hold and strings code | one page record |
| Pick "round" (the old second selection round) | still about 500 lines and 26 guards, reachable only through two switches no script sets | decision D2 |

### 3.2 Experiments, studies and dead code still compiled

| Item | Lines | Verdict |
|---|---|---|
| `draw_replay.cpp` + `gx_record.h` + taps in 9 GX files + a branch in every worker submit | about 2,200 | **Decision D1.** Not parked in practice: three scripts turn it on. Either it becomes the default or it goes. |
| `draw_replay_study.cpp` | 505 | Remove, after moving its two production hooks (racer-lighting marks) to `gx_bloom.cpp` |
| `lod_study.cpp`, `kart_flags_probe.cpp` | 526 | Remove |
| `race_determinism.cpp`, `deterministic_clock`, `boot_menu.cpp` | about 1,300 | **Keep** (they are the tests), behind a build option so event builds do not register their hooks |
| aurora `AURORA_PIPE_IDENT`, a second pipeline lookup, off by default | about 250 | Adopt or delete (decision D1b); draw-skip diagnostics beside it can go |
| Dead code in the mod | about 130 | Remove: two empty functions called around every UI control draw, the swapped-glyph chain, unused tables and getters (list in appendix a, 4.1) |
| Dead code in input | about 250 | Remove: `g_ownRefs`, port-preference records, POW probe, retired RT-trick variant (appendix b) |
| Dead config: `spectator_screens/pads`, `RacerLight`, eight forwarders | small | Remove |
| Always-on tracing left from bring-up: `LogFinishVoices` every frame, 170 lines of sound tracing in a hot hook, a dozen "first N" logs | about 300 | Put behind a switch or remove |
| `split_screen_experiment.cpp` | 590 | **Keep and rename.** It is the shipping frame-rate controller and owns the race tick hook. |

No `#if 0` or commented-out blocks were found, and only two TODO-style notes remain in the runtime.

### 3.3 Switches (210)

| Class | Count | Action |
|---|---|---|
| Supported user setting | 13 | Four have no config key or F10 control: give them one or reclassify |
| Developer diagnostic | 42 | Keep |
| Compatibility kill switch | 32 | Keep; every one with a `=check` mode is validation and stays |
| Active experiment | 12 | Keep until decided |
| Test harness hook | 79 | Keep; move out of production functions where they sit in hot paths |
| Obsolete candidate | 32 | 13 strong (remove now), 12 medium (confirm, then remove), 7 need a decision |

The 13 strong ones and their evidence are in appendix d, section 2. Other faults: aurora's 41 switches are
invisible to the registry (no log line, no test gate); four switches are in the wrong tier; doc 47 lists 116.
Compile-time switches are not a problem: two are always the same value (`MKW_FLOAT_FAST_PATHS`,
`--no-shadow-singles`).

### 3.4 Large files: where the seams are

Ranked by benefit. "Lines" are today's. Full plans with line ranges are in the appendices.

| # | File | Lines | Holds | Split into | Risk |
|---|---|---|---|---|---|
| 1 | The mod's 35 `.part.h` fragments | 20,493 | everything, as two units sharing globals | 13 modules (appendix a, section 2): `ev_util`, `ev_api.h`, `ev_core`, `ev_grid`, `ev_models`, `ev_culling`, `ev_hud`, `ev_tv`, `ev_race_objects`, `ev_race_audio`, `ev_results`, `ev_input`, `ev_menu` (3 files) | low for the leaves, high for culling |
| 2 | `detail_culling.part.h` | 2,545 | ten jobs: spectator detail, item parity, culling, animation dice, stale-view check, shadow fade, coin piles, audio | `ev_models` and `ev_culling`; last, as a pure move | high (37 hooks, hottest code, SimDiff-sensitive) |
| 3 | aurora `command_processor.cpp` | +1,160 in 24 hunks | upstream's processor plus our geometry cache and pipeline resolve | two new files; upstream diff falls to about +150 | medium (hot path; timing run) |
| 4 | `settings_overlay.cpp` | 3,629 | upstream's menu (about 2,000) plus our pages, TV board, live-video apply, HID scan, widgets, default layouts and dead zones | move about 600 fork-only lines to 4-5 files; leave upstream's part alone | low |
| 5 | `runtime_config.h` | 1,652 | every setting, toml, fstream, `windows.h`, header-only; recompiles 50 of 137 files, all of GX included | a small declarations header plus a `.cpp`; fork keys in their own file | medium (wide, mechanical) |
| 6 | aurora `aurora.cpp`, `window.cpp`, `presentation.cpp`, `gpu.cpp` | about 800 of ours | capture, brightness probe, present trace, pump profile, DWM/DXGI, racer mask as blocks inside upstream files | new files, pure moves | low |
| 7 | `draw_replay.cpp` | 1,867 | depends on D1 | | |

Not worth splitting: `guest_types.h` (large but one job, light includes), `main.cpp` (89% upstream; only our 210
lines should move), `Program.cs` and the translator (upstream's).

**One fact that changes Q4.** The runtime already unity-builds by hashed bucket
(`runtime/cmake/RuntimeLibrary.cmake:104-127`). A fragment turned into a `.cpp` lands in a bucket chosen by its
file name, so file-local names can collide and rebuilds do not get smaller. Q4 needs an explicit unity group
for `hle/eight_view*` first.

### 3.5 Boundaries

| Boundary asked for | Today | Smallest change |
|---|---|---|
| Platform vs game logic | Good in C++. The gap is the scripts: PGO, LTO and the compiler cache live in `LocalBuild.ps1`, so `local-build.sh` cannot make the shipped build | Move those flags into CMake options |
| Rendering mechanism vs enhancement policy | Mixed. aurora identifies the game's bloom by texture-copy order and "racer" by a texgen pattern, threaded through eight files; it reads 41 switches itself | One options struct with one setter; the runtime parses the environment; game-specific detection in one aurora file |
| Input acquisition vs assignment vs gameplay | aurora's side is clean and locked. In the runtime they mix: assignment policy sits in `menu_texts.part.h`, default layouts and dead zones in the F10 file, GameCube/Switch detection in 7 places | `hle/input/pad_hle.h` (the missing header), one assignment function, one device quirk table |
| Configuration vs implementation | Adding one setting touches 7 to 13 places | A table for the fork's 23 keys (storage half only; the F10 half stays hand-written) |
| Diagnostics vs production | Check modes are well separated. Studies and test overrides are not | A build option for study and test hooks; test pads as a source, not as branches in the pad read |
| Our changes vs upstream | Good in the runtime except `vi.cpp` (+314), `boot_race.cpp` (+369) and the rename noise; poor in four aurora files | Rows 3 and 6 above; revert the rename-only diffs |

### 3.6 Portability (for Linux and Steam Deck later)

| # | Finding | Size |
|---|---|---|
| P1 | `__builtin_ia32_rdtsc` unguarded at 7 sites in `draw_replay.cpp`: fine on x86-64, will not compile on ARM | S (or gone with D1) |
| P2 | **No CI for the fork off Windows.** We turned the Linux and macOS jobs into manual runs. Whether the fork compiles on Linux is unknown; missing includes are likely across 45 new files | S to add a Linux build of the platform tests; then fix what it finds |
| P3 | The GX shadow test needs the aurora submodule in the "dependency-free" test configuration | S |
| P4 | Seven Windows-only features are silent no-ops elsewhere (core placement, sampler, priority, minidump, report zip, controller warning, video-memory budget). Acceptable; list them in the platform doc | doc only |
| P5 | Game-level tests are PowerShell with Windows named mutexes; five scripts still start games outside the slot system | M, later; not needed to build |
| P6 | Machine-specific values in 9 scripts (`D:\mariokart_8_player`, `C:\mkw`, the second PC's name and key, a git identity); the scheduled tasks they need are created by no script and described in no doc | S: one per-machine settings file |
| P7 | The Switch lights thread takes a pad from SDL before checking its HID path opens; under Linux's driver the lights would stay off | S, when Linux work starts |
| P8 | The inline-assembly float fallback is knowingly x86-only | note only |

No hardcoded paths in C++ or CMake, no new CPU instruction requirements, no topology assumptions outside
`core_placement.cpp` (which is Windows-only and opt-out).

### 3.7 Build and tests

- The two exhaustive float tests that prove bit-exactness are in no CMake target; they are run by hand.
- No unit tests exist for the mod, input feel, core placement or the problem report. The proposed `ev_core` and
  `ev_grid` modules are pure functions of plain data and become testable once split out.
- `Build-Pgo.ps1` is a drifted copy of `Train-Pgo.ps1`.
- The product name `WiiCompiled8P` is a literal in C#, C++ and six scripts. `Directory.Build.props` says
  `0.9.6-8p.4` while upstream is at `0.9.7`, and the update check compares the base version first.
- Each hook repeats its address three times and its name twice. No mismatch today. A single macro would fix it
  but the translator parses that text, so it is a larger change than it looks; leave it.

### 3.8 Docs

- The root docs (`README.md`, `CONTRIBUTING.md`, the macOS guide, the translator README) are upstream's, word for
  word. The README says four players and points at upstream's releases. `CONTRIBUTING.md` contradicts how this
  fork is built.
- Eleven docs open with a status line that their own later sections contradict (18, 22, 38, 39, 55, 57, 59, 66,
  73, 74, 77). About 45 switches and 28 files named in docs no longer exist.
- Three different game-thread times are quoted as current (docs 25, 52, 40). Two "quick" check sets. The index
  lists 11 check cases; the script has 28.
- Missing: fork build instructions, the Linux/macOS state, feature boundaries, hardware needs for 8-12 players.
  The acceptance rules for speedups live only in session memory.
- Plan (appendix g, A4): one `history/` folder for 23 docs with a two-line stub left at each old path (code
  cites docs 241 times, so no code edits); doc 36 as the one performance ledger, 39 for input, 77 for settings,
  40 for open debt; fix the eleven status lines; one short architecture page and one build-and-test page.

### 3.9 Where we over- and under-built

**Over-built:** a switch for nearly every decision, including sub-switches of switches; five allocation-growing
mechanisms; three test-pad systems; draw replay's recording layer threaded through nine files for a feature that
measures as no net gain alone; three core-placement policies, one measured slower; an "extra = player - 4" API
layer that caused bugs X1 and X2 when 4 became 8.

**Under-built:** headers (there are none between the mod's files); a typed switch reader; one place for a
setting's default; per-race reset (seven functions in six fragments plus one lazy reset); unit tests for the
pure logic; a build option that separates event builds from test builds; CI off Windows.

## 4. Plan, in order

Benefit and risk are for the project as a whole. Effort: S under a day, M one to three days, L a week or more.
Every code step is its own branch and commit, built in its own workspace, and merged by the conductor.

### Group A: no behaviour change possible, or docs only

| Step | What | Benefit | Risk | Effort | Check |
|---|---|---|---|---|---|
| A1 | Fix bugs X1-X5 | correctness at 12 players | low | S | Test-ControllerRules, M12; rumble by hand |
| A2 | Push or bundle the 37 local-only branches and the two aurora worktrees' commits | no lost work | none | S | conductor |
| A3 | Docs: index rows, eleven status lines, `history/` folder with stubs, fork README section | readers stop being misled | none | S-M | links resolve |
| A4 | Shared headers: `hle/input/pad_hle.h` and `ev_api.h`; delete the 209 hand-typed prototypes | a wrong prototype becomes a compile error | none at run time | S | compiles, M8 |
| A5 | Register the two float proof tests in CTest; fix the fingerprint table and its test | proofs run on every push | none | S | CI |
| A6 | Linux build of the platform tests in CI (manual trigger first) | finds portability breaks as they happen | none | S | CI |

### Group B: deletions, low risk

| Step | What | Lines | Risk | Check |
|---|---|---|---|---|
| B1 | Dead code in the mod, input and config (3.2) | about 400 | low | M8, SOLO, ControllerRules |
| B2 | The 13 strong obsolete switches with their code; `kart_flags_probe.cpp`, `lod_study.cpp` | about 700 | low | quick set |
| B3 | `draw_replay_study.cpp` after moving its two production hooks | about 470 | low-medium | Visual-Check (racer lighting) |
| B4 | Bring-up tracing behind a switch or removed | about 300 | low | M8 |
| B5 | Finish or revert the `MKW_GADDR` rename; restore upstream's spelling in upstream files | diff noise | none | compiles |
| B6 | P14: make `AURORA_GEOMETRY_REUSE` and `MKW_GX_DL_DIGEST=generation` the defaults (kill switches and check modes stay) | bare exe = played build | low; needs the timed baseline first | full set, Perf-Guard |

### Group C: restructuring, one at a time, each alone after a merge

| Step | What | Risk | Check |
|---|---|---|---|
| C1 | Timed and memory baseline; PGO retrain procedure agreed | none | Perf-Guard, 3+ pairs |
| C2 | Typed switch readers on the registry; aurora switches registered; doc 47 generated (Q3) | low-medium | full set |
| C3 | `ev_util` and the explicit unity group for the mod (Q4 step 0) | low | full build, M8, B8 |
| C4 | `settings_overlay.cpp`: fork-only pages and tools out; quirk table for pads | low | SOLO, by hand |
| C5 | One rumble path, one assignment function, test pads as a source | medium | ControllerRules, playtest with real pads |
| C6 | `ev_core` + `ev_grid` with unit tests; `g_state` read-only outside; reset registry | medium | full set, SimDiff |
| C7 | Remaining mod modules, leaf first: tv, input, race objects, audio, results, hud, menus | medium | per module (appendix a, 2.5) |
| C8 | aurora: options struct; fork blocks into new files; geometry cache and pipeline resolve out of `push_gx_draw` | medium | Visual-Check, Perf-Guard |
| C9 | `runtime_config.h` split; fork settings table | medium | full set; old Config.toml files still load |
| C10 | `detail_culling` split, pure move | high | SimDiff, StaleView, Perf-Guard after retrain |
| C11 | Study and test hooks behind a build option; PGO/LTO flags into CMake | medium | full build both ways |

Expected result of A to C: about 4,000 to 6,000 fewer lines without a feature lost (2,200 of that is D1 if draw
replay goes), no file over about 1,500 lines of ours, one mechanism per row of 3.1, and upstream merges that
touch about a third of the lines they do now.

## 5. Decisions for the user

| # | Decision | Recommendation |
|---|---|---|
| D1 | **Draw replay: default or delete?** It is 2,200 lines woven through GX, off in code, on in the played build, last measured as no net gain alone. | Measure once more with the other two options on (Perf-Guard, replay on vs off). Keep and make default only if it pays 0.05 ms or more; otherwise delete. |
| D1b | `AURORA_PIPE_IDENT` (second pipeline lookup, off by default) | Same rule |
| D2 | **The old pick "round"** (`MKW_EIGHT_VIEW_SHARED_KARTS=0`, `MKW_TWELVE_PICK_ROUND=1`): about 500 lines | Delete once M13 (12 players pick together) is settled |
| D3 | Seven default-on switches whose old path is still in the code (appendix d, section 2, "needs a decision") | Remove the old paths that have no check mode |
| D4 | Screenshots of the game, and one image of another commercial game, are in the public repo whose README says no game assets | **Decided Dec 10: remove and purge.** Step 1 done (merge `356c2c84`: 45 files out, links replaced). Step 2, the history purge, is prepared and not pushed: section 7 |
| D5 | Who runs this: the steps above are worker tasks under the conductor, and groups B and C each need shared files | One consolidation worker at a time, in the gaps the conductor names |

## 6. Limits of this audit

- Nothing was built or run. Effects marked "inferred" in the appendices are read from code, not observed.
- `vi.cpp`, `boot_race.cpp`, `perf_sampler.cpp`, `problem_report.cpp` and `race_determinism.cpp` were surveyed,
  not read line by line. The translator and installer were checked only where the fork changed them.
- "No script uses this switch" covers `Launcher/` only. `-Switch` and `MKW_CHECK_SWITCHES` can pass anything,
  so confirm each removal with the conductor.
- Function lengths and several counts come from scripts and can miss unusual formatting.
- Whether the fork compiles on Linux is unknown until step A6 runs.

## 7. History purge of the pictures (D4 step 2): done Dec 11, 2026

**Done Dec 11, 2026, about 13:45.** Rerun in `D:\mariokart_8_player\purge-mirror-dec11` from main 67f7cd5d (rewritten tip 365c3fb6, same tree; 1,163 commits before and after; no picture path in any branch or tag). The user force-pushed the 2 branches and 6 tags below and deleted the Dependabot branch (built on the old history; PR #1 closed). Afterwards, without touching any files: every local branch and worktree, the 9 detached worktrees included (matched by author date and subject), moved to its rewritten twin with mixed resets; refs/remote-build, refs/backup and the temporary refs deleted; reflogs expired and `git gc --prune=now`: no picture blob left on this PC (pack 74 to 21 MiB). Mark's clone fetched the new history, its remote-build and stale dev refs dropped and cleaned the same way (35 to 16 MiB). Backup of the whole old history: `%USERPROFILE%\mkw-backups\2026-12-11\wiicompiled-all.bundle` (verified). Still open: ask GitHub Support to garbage-collect the repository (old commits stay reachable by id and through PR #1 until then); the two purge-mirror folders still hold the old objects (delete with the user's OK).

### As prepared (Dec 10)

**State (Dec 10, 2026).** A rewritten copy of the whole repository is in `D:\mariokart_8_player\purge-mirror`
(a mirror clone, outside every checkout). In it, every branch and tag has `docs/8-player/images/` removed from
every commit. Nothing was pushed and no checkout here was touched.

How it was made (git's own `filter-branch`; no extra tool installed):

```
git clone --mirror D:\mariokart_8_player\Wiicompiled D:\mariokart_8_player\purge-mirror
cd D:\mariokart_8_player\purge-mirror
git filter-branch --index-filter "git rm -r -q --cached --ignore-unmatch docs/8-player/images" --tag-name-filter cat -- --branches --tags
```

Checked on the copy:

| Check | Result |
|---|---|
| Tip of `eight-player-split-screen` (cloned at `356c2c84`, rewritten as `e5403bb5`) | same tree, byte for byte (`fd329395`): step 1 had already removed the files, so the tip's content does not change |
| Commits on that branch | 1,005 before, 1,005 after |
| The 50 picture blobs that ever lived under that path (23.5 MB) | none reachable from any rewritten branch or tag |
| Paths under `docs/8-player/images` in any rewritten branch or tag | none |
| Upstream's commits | unchanged (upstream never had the folder), so the fork still shares its history with upstream |
| Size of a clone of the rewritten branches and tags | 20.1 MiB (the mirror with everything was 55.8 MiB; that figure also held old backup refs) |
| Other pictures in history | only upstream's own UI art (`runtime/assets/touch`, aurora's logo) |

**The copy is already stale.** The main branch has moved since the clone. The rewrite takes about a minute, so
run the three commands above again right before pushing (delete the old `purge-mirror` first) and repeat the
checks. No session may merge between that rerun and the push.

**The push (the user runs it; forced pushes are blocked for sessions on purpose).** From `purge-mirror`, push
these refs, which are the branches and tags that exist on `mine` today, to
`https://github.com/BindiJr/Wiicompiled-8player.git` with git's force option:

```
refs/heads/eight-player-split-screen refs/heads/upstream-merge-dec5
refs/tags/beta-2026-12-09 refs/tags/beta-2026-12-09b
refs/tags/v0.9.6-8p.1 refs/tags/v0.9.6-8p.2 refs/tags/v0.9.6-8p.3 refs/tags/v0.9.6-8p.4
```

That is: `git push`, then the force flag, then the URL, then the eight refs above on one line.

What it does and does not do:

- It replaces those two branches and six tags on GitHub with the rewritten ones. Every fork commit after the first
  picture was added gets a new id; the contents are otherwise the same.
- **It cannot be undone from GitHub's side.** The backup bundles of Dec 10 (`%USERPROFILE%\mkw-backups\2026-12-10`)
  hold the old history.
- GitHub keeps the old commits reachable by their id (and in any fork or clone someone already made) until it
  collects them. To have them removed for good, ask GitHub Support to run garbage collection on the repository
  after the push. Release pages keep working: they follow the tag name.
- aurora (`BindiJr/aurora-wiicompiled`) is not affected; it never held these files.

**What every clone and worktree here needs afterwards.** The old and new histories do not merge: merging an old
branch into the new main would bring every picture back.

1. Stop all sessions. Commit or set aside every uncommitted change (two worktrees had some on Dec 10:
   `interp-strobe`, `wt-ci-check`).
2. The mirror rewrote every local branch under its own name, so each one has a rewritten twin. In the main
   checkout: `git fetch D:\mariokart_8_player\purge-mirror "+refs/heads/*:refs/rewritten/*"`.
3. Point each branch at its twin: in the main checkout and in each worktree, a hard reset to
   `refs/rewritten/<its branch>`. The files on disk do not change apart from the pictures folder disappearing on
   branches that still had it. The guard hook blocks hard resets for sessions, so the user runs this, or
   re-creates the worktrees instead (remove the worktree, delete the branch, add it again from
   `refs/rewritten/<branch>`).
4. Worktrees on a detached commit (8 on Dec 10) have no twin: re-create them from the rewritten branch they came
   from, or drop them.
5. The second PC's clone (`C:\mkw\Wiicompiled`) and the event PC: clone again, or fetch and reset the same way.
6. Delete `refs/rewritten/*`, the old `refs/original/*` and `refs/backup/*`, then `git gc --prune=now`, so the
   old blobs leave this PC too. Keep the backup bundles until a playtest build has been made from the new history.
7. Branches that exist only here and were never pushed (37 on Dec 10) are rewritten by the same step; nothing
   special is needed for them.
