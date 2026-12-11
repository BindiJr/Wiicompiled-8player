# Audit: documentation and repository housekeeping

Repo `D:\mariokart_8_player\Wiicompiled`, branch `eight-player-split-screen` at `f6ef17a1` (Dec 10, 2026, 19:56).
Read-only: nothing was edited, built, checked out or deleted. Marks: **[V]** verified by a command or by reading
the file; **[I]** inferred.

Method limits: every numbered doc's top section was read; the rest was skimmed through headings and status
lines, not read line by line. Switch and file references were checked mechanically for all docs (about 700
switch mentions and 900 file names), not just 40.

---

## Top findings

1. **The root docs describe upstream, not the fork.** [V] `README.md`, `CONTRIBUTING.md`, `THIRD-PARTY-NOTICES.md`,
   `docs/building-macos.md` and `translator/README.md` are byte-identical to merge-base `f46a7bf0`. The README
   never mentions 8 or 12 players, says "Controller assignment for all four ports", and sends readers to
   `patchzyy/Wiicompiled` releases. `AGENTS.md` is one line pointing at `CLAUDE.md`.
2. **The docs index is out of date and wrong in two places.** [V] `docs/8-player/README.md` says docs 70 and 73
   are not on this branch; both are. Docs 70, 73, 74, 75 and 77 exist and have no index row. It says images are
   used by 34, 66, 67; 59, 73 and 74 use them too.
3. **Eleven docs open with a status line that is now false** (says "nothing built" or "off by default" above
   sections recording that it was built or turned on): 18, 22, 38, 39, 55, 57, 59, 66, 73, 74, 77. [V] list in A1.
4. **Only the main branch is pushed.** [V] `mine` holds `eight-player-split-screen` and `upstream-merge-dec5`
   only. All 37 unmerged local branches are local-only, including the only copies of docs 49, 53, 56, 60, 68,
   69, 71 and 78. Two worktrees (`bright-fix`, `racer-outline`) hold aurora commits that exist nowhere else,
   not even in the main checkout's aurora clone.
5. **Housekeeping rules in `CLAUDE.md` are not being followed.** [V] 46 worktrees, 171 local branches (134 merged),
   77 branches with a commit in the last 24 hours, against "at most 2-3 workers" and "delete worktrees once
   merged". About 132 GB sits in sibling and install folders.
6. **No tracked disc image, log or local config.** [V] Biggest tracked files are legitimate or doc images; one
   6.2 MB screenshot is orphaned. `.gitignore` does not cover `*.gcz` or `*.wia`, which the README lists as
   accepted disc formats.

---

# Part A: docs

## A1. Classification of every numbered doc

Classes: **CURRENT** = describes the code now, maintain it. **REFERENCE** = base-game facts. **DESIGN** = not
built. **HISTORY** = plan, log or experiment with a recorded outcome. **OBSOLETE** = misleading if read as current.
Line counts are `wc -l`. "Index" is the status in `docs/8-player/README.md`. Classes are my judgement from the
top section and status lines [I] unless a check is named.

| # | Lines | Class | Index said | Notes and checks |
|---|---|---|---|---|
| 01 | 127 | REFERENCE | current reference | |
| 02 | 122 | REFERENCE | current reference | |
| 03 | 77 | REFERENCE | current reference | Also states the fork's 256 MiB MEM2 |
| 04 | 114 | HISTORY | historical | |
| 05 | 112 | HISTORY | historical | Has a history banner. Its code link `split_screen_experiment.cpp` still exists but now holds the split-screen frame-rate code [V] |
| 06 | 234 | OBSOLETE | historical | No banner; top reads as current ("activates with `MKW_EIGHT_VIEW=1`, extra views spectate CPUs"). Names 2 switches that are gone [V]. 11 code comments cite it |
| 07 | 121 | HISTORY | done | |
| 08 | 248 | HISTORY | done, replaced | Names 4 switches that are gone [V]. 13 code comments cite it |
| 09 | 475 | HISTORY | historical | 75 links with `:line` suffixes that resolve nowhere [V]; names 7 removed switches and 2 files that do not exist [V] |
| 10 | 166 | REFERENCE + HISTORY | done? | **Resolved: built.** The inventory half stays true; the bank design is in `eight_view_audio.cpp`, `audio_2d.part.h`, `audio_3d.part.h` [V files exist; design match I] |
| 11 | 72 | CURRENT | current | Updated Dec 9 |
| 12 | 200 | REFERENCE + HISTORY | done? | **Resolved: inventory is reference; the design was overtaken by 39.** [I] |
| 13 | 243 | REFERENCE + HISTORY | done | "Racers 5-8 are CPUs" parts replaced by 16 and 20 |
| 14 | 216 | REFERENCE + HISTORY | done? | **Resolved: same as 12.** The `menu_*` fragments it led to exist [V] |
| 15 | 127 | CURRENT | done | Names `MKW_EIGHT_VIEW_PICKS`, gone [V] |
| 16 | 305 | HISTORY | done | Names 5 removed switches [V] |
| 17 | 330 | HISTORY | historical | Names 5 removed switches and 3 scripts not in the repo [V] |
| 18 | 337 | HISTORY | done | **Top says "Design only, nothing built"; it was built** |
| 19 | 223 | CURRENT | done | `MKW_EIGHT_VIEW_RUMBLE` gone [V] |
| 20 | 567 | REFERENCE (current) | current reference | Names 3 removed switches [V] |
| 21 | 169 | CURRENT | done | |
| 22 | 587 | HISTORY + CURRENT mix | done (parts)? | **Resolved: built past step 3.** Sections dated Dec 2-3 are headed "built". **Top status still says "not been built into the game or playtested"** [V] |
| 23 | 218 | DESIGN (direction) | partly built | |
| 24 | 465 | CURRENT | done | |
| 25 | 403 | HISTORY | historical | Names `g3d_native_material.cpp` and 2 switches that do not exist [V] |
| 26 | 69 | CURRENT | done | |
| 27 | 221 | HISTORY | done | Leftovers live only in user memory, not in the repo |
| 28 | 473 | HISTORY | historical | |
| 29 | 231 | DESIGN | design, not built | 11 code comments cite it (the deterministic-race part exists) |
| 30 | 83 | CURRENT | current | `Train-Pgo.ps1` and `runtime/pgo/*.profdata.gz` exist [V] |
| 31 | 39 | CURRENT | current | Names `MKW_GX_COPYTEX_DEFER`, gone [V] |
| 32 | 109 | HISTORY | done | |
| 33 | 886 | HISTORY (parked) | parked | Code still in tree, off by default [V]. Names 4 switches and 2 scripts that are gone [V] |
| 34 | 123 | CURRENT | done | |
| 35 | 210 | CURRENT | current | |
| 36 | 153 | HISTORY as written; should be CURRENT | current (as of Dec 5) | Stops at Dec 5. Names 2 removed switches [V] |
| 37 | 146 | HISTORY | historical | |
| 38 | 520 | CURRENT (partly built) | partly built? | **Resolved: steps 0-5 done, 6 started, 7-8 open** (its own Progress section, line 503; `race_table.part.h` exists [V]). **Top says "Nothing here is built yet"** |
| 39 | 152 | CURRENT | built? | **Resolved: built.** `Test-ControllerRules.ps1` exists [V]. **Title still says "draft"** |
| 40 | 140 | CURRENT | source of truth | 70 KB in 140 lines; longest line 3,545 characters [V]. Header says "Not scheduled yet ... Newest first", which no longer describes it. Line 12-13 has a dangling sentence fragment |
| 41 | 97 | CURRENT | done? | **Resolved: built** [I: `trigger_feel.cpp`, `Test-TriggerStop.ps1` exist V] |
| 42 | 313 | HISTORY | done for Simple | Top says "Design only, nothing implemented" above a recorded decision |
| 43 | 536 | CURRENT | done | `simple_controls.cpp`, `Test-SimpleControls.ps1` exist [V] |
| 44 | 874 | HISTORY with a live checklist | current as checklist | Status overview dated Dec 6. Baseline it names (`a0f1cf1`) is not today's merge-base (`f46a7bf0`) |
| 45 | 100 | CURRENT | current | |
| 46 | 107 | REFERENCE | current reference | |
| 47 | 231 | CURRENT, lagging | current? | **Resolved: registry is built, the doc's list lags.** `runtime/src/env_switches.cpp` names 166 switches; the doc names 131; 38 registry switches are not in the doc [V] |
| 48 | 248 | HISTORY | current (Dec 6) | Names `half_rate.part.h` and `MKW_EIGHT_VIEW_HALF_RATE`; neither exists [V] |
| 50 | 417 | CURRENT (done) | done? | **Resolved: merged.** `w/float-emu`, `w/float-emu2`, `w/translator-next` are merged; `MKW_FLOAT_FAST_PATHS` is in `ppc_isa_float.h` [V] |
| 51 | 307 | DESIGN | design, PoC only | |
| 52 | 137 | HISTORY | current | Two files share number 52 |
| 52-results | 69 | HISTORY, redundant | done | Says "fold into 52"; 52 already has a Results section (line 106) [V] |
| 55 | 562 | CURRENT, top stale | current | **Top says "Nothing here is on by default"; line 72 is "Defaults since Dec 8"** [V] |
| 57 | 288 | CURRENT, top stale | done | **Top says each setting is off by default; commit `d7112de0` made Glow default to Clean** [V commit message] |
| 58 | 184 | HISTORY | done | |
| 59 | 436 | CURRENT, top stale | done; more levels? | **Resolved: level A built** (`AURORA_GEOMETRY_REUSE` in aurora `command_processor.cpp` [V]); further levels not built [I]. Title and second paragraph say "design only, no code". Also carries bug write-ups B15 and B16 |
| 61 | 72 | HISTORY (parked) | parked | Switch absent from this branch, as it says [V] |
| 62 | 141 | DESIGN (no-go) | design, not built | |
| 63 | 443 | REFERENCE (research) | research | Names 4 switches that live only on unmerged draw-threads branches [V] |
| 64 | 247 | HISTORY (no-go) | parked | Links to `53-draw-threads.md`, not on this branch [V] |
| 65 | 202 | DESIGN (research) | research (adopted?) | **Resolved: no sign it was adopted.** Not cited as a rule in `CLAUDE.md` or doc 40 [V grep; conclusion I] |
| 66 | 572 | CURRENT, top stale | current | **Top says "Research only: nothing here is built"; sections 8-10 record three built milestones** [V] |
| 67 | 155 | CURRENT | done | |
| 70 | 157 | HISTORY (built) | **not indexed; index says missing** | `MKW_VIEW_MATRIX_BATCH` is in the code [V] |
| 72 | 392 | DESIGN | design, not built | Stage 1 tooling now in `controller-bridge/` [V] |
| 73 | 375 | CURRENT (partly built) | **not indexed; index says missing** | Top says "Design only"; section 10 says steps 1-2 done; `hud_layout.part.h` exists [V]. Links to `71-hud-scaling-study.md`, not on this branch |
| 74 | 533 | CURRENT (built) | **not indexed** | Top says "Design only"; section 11 says built Dec 10 |
| 75 | 132 | HISTORY (study) | **not indexed** | |
| 76 | 184 | DESIGN | design, not built | Confirmed: no Buttplug or Intiface code in `runtime/` or `Launcher/` [V] |
| 77 | 369 | CURRENT (built) | **not indexed** | Top says "No code changes yet"; line 339 is "What was built" |

Totals: 72 numbered files, 18,693 lines [V].

## A2. Duplication, contradiction and stale references

### Clusters

| Topic | Docs | Different answers found | Single current doc | The others become |
|---|---|---|---|---|
| Performance | 07, 17, 25, 28, 36, 48, 52 (x2), 58, 59, plus 30, 32, 33, 50, 61, 62, 64, 70, 75 | Game-thread busy time: 10-11 ms (25), 9.4 ms (52), about 8.3 ms (40, row P9). What limits a frame: "only the game thread" (25) against "three threads are now balanced" (52, line 90). FIFO processor: 6.3 ms (58), 6.70 then 4.57 ms (59) [V all] | **36**, brought up to Dec 10. It already has the right shape (one table of every attempt and its state). Add one "where a frame goes now" paragraph | 07, 17, 25, 28, 32, 48, 52, 52-results, 58, 61, 64, 70, 75 are history. 30, 50, 59 stay as feature notes. 33 is history once P14 retires the code |
| Input | 04, 08, 12, 39, 41, 42, 43, 45, plus 19, 72, 76 | 04 and 08 describe a 4-port limit and a plan that 39 replaced. 12's design predates 39. 42 says "nothing implemented" | **39** for who is which player; **41** (layout), **43** (Modern scheme), **45** (dead zones) as its three feature notes | 04, 08, 42 are history. 12 is reference. 72 and 76 are designs |
| Audits | 09, 44, plus 46, 47 | 09's findings are tracked in 44. 44's status table stops at Dec 6. Open items are also in doc 40's Q rows, so open debt has two homes | **40** for what is open. 44 keeps the findings as written | 09 and 44 are history. Move 44's still-open rows into 40 |
| HUD and menus | 14, 15, 18, 38, 67, 71 (missing), 73, 74, 77 | Index says HUD studies 71 and 73 are off-branch; 73 is here and partly built. 18, 73, 74 and 77 all open with "design only" | **73** for HUD layout, **74** for window shapes and grids, **38** for the race table, **77** for the F10 menu | 14 is reference. 18 is history |
| Graphics | 55, 57, 77, 34, 78 (missing) | 55 and 57 say every setting is off by default. 77 and commit `d7112de0` say Glow defaults to Clean and the menu was regrouped. 55 itself has a "Defaults since Dec 8" section | **77** for what each setting is and its default. 55 and 57 keep the how and why | Fix the two top lines. 78 (graphics principles, on `w/look-matrix`) is the rule in user memory and is not on this branch |
| 12 players | 66, 46, 72, 74, user memory | 66's top says nothing is built. Counts are also restated in the index | **66** | 46 is reference, 72 is design |

### Instructions that contradict each other

| Where | Says | Against | Mark |
|---|---|---|---|
| `CONTRIBUTING.md` | PR descriptions must be written by you, not generated | The fork is written and committed by AI sessions with a co-author line; no PRs are used | V |
| `CONTRIBUTING.md`, `README.md` FAQ | Behaviour identical to real hardware is the goal; original behaviour is not changed | The fork adds players 5-12, new control schemes, changed glow defaults | V |
| `README.md` | Build with `dotnet build translator/Translator.sln`, then `translator/README.md` | Fork builds with `Launcher/LocalBuild.ps1`, PGO by default (doc 30); the rule that table hooks need a full build is only in `docs/8-player/README.md` and user memory | V |
| `README.md` | Take builds only from `patchzyy/Wiicompiled` releases | Fork ships its own setup under another identity (doc 35) | V |
| `README.md` badge | macOS 14+ | Same file, Requirements: macOS 12 or later. `docs/building-macos.md`: macOS 14 | V (upstream's own inconsistency) |
| `CLAUDE.md` | Merge quick check is M8, B8, M12 (matches `Merge-Branch.ps1` [V]) | `docs/8-player/README.md`: `-Quick` is M8, B8, C8 (matches `Pre-Playtest-Check.ps1` [V]). Both true, but two different "quick" sets | V |
| `docs/8-player/README.md` | Lists 11 check cases | `Pre-Playtest-Check.ps1` has 28 (adds M9-M11, B12, NOCPU, NOCPU12, SOLO12, TEAM12, CPUPICK, RECONNECT2, seven MB* cases) | V |
| `CLAUDE.md` | "A session started in `.claude/worktrees/...` is a worker" | 22 of 46 worktrees live directly under `D:\mariokart_8_player\` | V |
| `CLAUDE.md` | At most 2-3 working sessions; archive and delete worktrees the same day | 46 worktrees; 77 branches with commits in 24 h | V |
| `CLAUDE.md` "Transition (Dec 6)" | Main checkout still holds uncommitted shared-tree work | Main checkout is clean | V |
| `CLAUDE.md` | Test rules dated "Dec 9, 2026, T2" refer to memory for build rules | Those rules (full build after a new dispatch hook, speed-up acceptance rule, portable hand-off builds) are in a per-user memory folder, not in the repo | V |
| `docs/8-player/README.md` | "about 34 fragments" | 35 `.part.h` files | V |
| `docs/8-player/README.md` | Doc 60 is on `w/native-audio-loops` (via doc 64) | It is on both `w/gt-profile` and `w/native-audio-loops` | V |

### Stale references (mechanical check of every numbered doc)

Switches named in docs that no longer exist anywhere in `runtime/`, `Launcher/`, `translator/` or aurora [V]:

- 05: `MKW_EXP_DOUBLE_DRAW`, `MKW_EXP_SCREENS` (doc says so)
- 06, 09, 17: `MKW_EIGHT_VIEW_KART_DETAIL`; 06: `MKW_EIGHT_VIEW_LAKITU`
- 08, 09, 20: `MKW_EIGHT_VIEW_PADS_LOCAL`, `MKW_EIGHT_VIEW_PADS_KARTLOCAL`; 20: `MKW_EIGHT_VIEW_PADS_VOICE`
- 08, 09, 12, 16, 43: `MKW_EXP_TRICK_LOG`; 08: `MKW_EXP_TRICK_MASH`
- 09, 16: `MKW_EIGHT_VIEW_AUDIO_BUDGET`, `MKW_EIGHT_VIEW_FLYOVER_DETAIL`; 09: `..._AUDIO_BUDGET_SIZE`, `..._FLYOVER_PADS`; 16: `MKW_EXP_FLYOVER_LOG`, `MKW_TEST_AI_DUMP`
- 15: `MKW_EIGHT_VIEW_PICKS`; 18: `MKW_EIGHT_VIEW_MENU_GRID`; 19: `MKW_EIGHT_VIEW_RUMBLE`; 26: `MKW_EIGHT_VIEW_CPU_PICKS` (doc says removed)
- 17: `MKW_EIGHT_VIEW_AUDIO`, `MKW_EIGHT_VIEW_SHADOWS`; 17, 28, 36: `MKW_PIN_THREADS`; 17, 25, 31, 36, 37: `MKW_GX_COPYTEX_DEFER`
- 22: `MKW_EIGHT_VIEW_TV_TOWER_FULL`, `MKW_EIGHT_VIEW_TV_TOWER_X`
- 25: `MKW_G3D_NATIVE_MATERIAL`; 33: `AURORA_GX_DIRTY_STATS`, `AURORA_PIPE_STATS`, `AURORA_REG_STATS`, `MKW_GX_VTX_SHADOW_MEMO`
- 37: `AURORA_PRESENT_PACING`; 48: `MKW_EIGHT_VIEW_HALF_RATE`; 50: `MKW_PERF_SAMPLE_RIPFILE`; 55: `AURORA_SHADOW_PROBE`
- 40 (the backlog): `MKW_EFFECT_CALC_EARLY`, `MKW_SND_NATIVE_LOOPS`; 61: `MKW_MUTEX_FASTPATH`; 63, 65: `MKW_DRAW_THREADS*`, `MKW_PARTICLE_AXIS_PER_SCREEN`, `MKW_TEST_VISUAL_CHAOS`; 64: `MKW_ALT_TRANSLATION`. These live on unmerged branches [V for `MKW_SND_NATIVE_LOOPS`, `MKW_MUTEX_FASTPATH`; I for the rest]

Files named in docs that are not in the repo [V]: `eight_view_test.cpp`, `pad_test.cpp` (09); `g3d_native_material.cpp` (25);
`half_rate.part.h` (48); `draw_threads_probe.part.h` (64); `func_8072BF08.cpp` (46, generated code); and 22 throwaway
scripts (`bucket.py`, `mapsym.py`, `sym.py`, `hunt.py`, `battle_drive.ps1`, `rec_play.ps1`, `night_exp.ps1`,
`night_recheck.ps1`, `combined_build.ps1`, `platform_tests.ps1`, `gfx_perf_m8.ps1`, `hash-bench.cpp`, `chainshare.py`,
`classify.py`, `float_share.py`, `mnem.py`, `pair.ps1`, `capture.ps1`, `cells.py`, `choose.py`, `shapes.py`,
`btstack_config.h`). Several docs point to a "shared session notes" folder (`D:\mariokart_8_player\session-notes`,
1.34 GB, outside the repo) for data.

Broken markdown links inside `docs/8-player/` [V]: 75 line-suffixed links in 09; `53-draw-threads.md` from 64;
`71-hud-scaling-study.md` from 73.

Docs cited but missing here, and where they are [V]:

| Doc | Cited on this branch | Lives on (all local-only, unpushed) |
|---|---|---|
| 49 native g3d | 1 doc mention | `w/native-g3d` |
| 53 draw threads | 74 doc mentions | `w/draw-threads`, `w/stage3-effects`, `w/stage3-private` (three diverging copies) |
| 54 | 0 | not found on any local branch |
| 56 layout determinism | 1 | `w/layout-bug` |
| 60 game-thread profile | 18 | `w/gt-profile`, `w/native-audio-loops` |
| 68 | 0 | **Number used twice:** `68-controller-bridge-study.md` on `w/controller-bridge-study` and `68-native-g3d-2.md` on `w/native-g3d-2` |
| 69 native KCL | 0 | `w/native-kcl` |
| 71 HUD scaling study | 24 docs, 5 code comments | `w/hud-scaling-study` |
| 78 graphics principles | 1 | `w/look-matrix` |

Also: `36-hdr-output.md` exists on `w/hdr-output`, a second doc numbered 36. Doc 70 on main is
`70-view-matrix-batch.md`; the index's "68-71" claim does not match that.

## A3. Does each topic have one concise authoritative doc?

| Topic | Closest existing | Verdict |
|---|---|---|
| Project architecture | `docs/8-player/README.md` section "How the 8/12-player code fits together" (fork); `docs/WiiCompiled Code Tour.md` (base project) | Two halves, both good. No single doc. The Code Tour is dated Nov 28, has a personal handle and the local path `D:\mariokart_8_player\Wiicompiled` in a public file [V] |
| Build instructions, Windows | `translator/README.md` (upstream manual steps); doc 30 (PGO); doc 35 (installer) | **None for the fork.** How to run `LocalBuild.ps1`, own workspace copy, full build against ninja-only build: spread over `CLAUDE.md`, the index and user memory |
| Build, Linux and macOS | `docs/building-macos.md` (upstream) | **Fork state undocumented.** Fork CI (`branch-checks.yml`) runs on Windows only; `build.yml`, with the Linux and macOS jobs, triggers on `main` only [V]. Whether the fork builds elsewhere is untested [I] |
| Feature boundaries | The index's code map; `CLAUDE.md` "Shared files" | **None.** No table of feature to files to what it may touch |
| Platform requirements | `README.md` Requirements (upstream) | **None for 8-12 players.** Test machine (Ryzen 9 5900X, RTX 4070 SUPER) appears in 36, 48 |
| Performance and correctness testing | The index's "The checks" list; `CLAUDE.md` test-slot rule; doc 31 | **Partial.** Script list is stale (11 of 28 cases). Acceptance rules (0.05 ms rule, check-mode clean, pixel-identical Original) are only in user memory |
| Known technical debt | Doc 40 Q rows; doc 44 | **Split in two**, plus typed-struct leftovers only in user memory |
| Contribution guidelines | `CONTRIBUTING.md` (upstream); `CLAUDE.md` (sessions) | **Contradictory pair**, see A2 |

## A4. Proposed layout

Small version: one new folder, one index rewrite, eleven top-line fixes. No rewrites.

```
docs/8-player/
  README.md        index: one row per number, with path and status; resolves "doc NN"
  40-backlog.md    stays
  NN-*.md          current, reference and design docs stay where they are
  history/         plans, logs, experiments, superseded audits
  images/  73-proto/  51-mod-support-poc/   stay
```

| Old path | New location | Status to mark |
|---|---|---|
| 01, 02, 03, 46 | stay | reference |
| 10, 12, 13, 14, 20, 63 | stay | reference (design parts superseded; one line at top) |
| 11, 15, 19, 21, 24, 26, 30, 31, 34, 35, 39, 41, 43, 45, 47, 50, 67 | stay | current |
| 36 | stay | current; becomes the one performance ledger |
| 38, 55, 57, 59, 66, 73, 74, 77 | stay | current; fix the false top line |
| 40 | stay | current |
| 23, 29, 51, 62, 65, 72, 76 | stay | design, not built |
| 04, 05, 06, 07, 08, 09, 16, 17, 18, 25, 27, 28, 32, 37, 42, 48, 52, 58, 61, 64, 70, 75 | `history/` | history |
| 52-performance-next-results | `history/`, or delete after confirming 52's Results section covers it | history, redundant |
| 22 | stay; move nothing | fix the top status; it is half feature note, half idea log |
| 33 | stay until backlog P14 retires the code, then `history/` | parked |
| 44 | stay until its open rows are in doc 40, then `history/` | checklist |
| `aurora-*.patch` | `history/` | see A5 |
| 49, 53, 56, 60, 69, 71, 78 | land from their branches (docs-only merges) into `history/` or the current set | 68 needs one of its two docs renumbered before landing, which is allowed because neither is on main yet |

Numbers stay. Nothing is renumbered.

**Links.** Counts [V]:

- Code comments in `runtime/` cite docs 203 times in 75 files; `Launcher/` 38 times in 23 files; `translator/` 4;
  `.github/` 2; aurora 41. In `runtime/` plus `Launcher/`, 144 are path-style (`docs/8-player/NN-name`) and 95 are
  bare "doc NN".
- Of the path-style ones, 70 point at docs in the history set above (most at 08, 06, 33, 09, 25).
- Inside `docs/8-player/`: 382 markdown links between docs (229 of them to the history set) and 341 bare "doc NN".

Two ways to move without breaking them:

1. **Stubs (recommended).** Leave a two-line file at each old path: title plus "Moved to `history/NN-name.md`
   (status)". Every code comment, markdown link and outside link keeps working, no code is touched, and the stub
   itself tells a reader the doc is history. Cost: 23 small files.
2. **Sweep.** `git mv` and rewrite the 70 code references and 229 doc links in one mechanical pass, run alone
   right after a merge as `CLAUDE.md` requires for sweeps. Touches about 40 source files for comments only.

Either way, make the index the resolver for bare "doc NN" and ask new code comments to cite "doc NN", which
survives any move.

## A5. Non-doc items in `docs/`

**Images:** 45 files, 23,692,116 bytes of the 25,488,779 bytes in `docs/` [V].

| Image | Bytes | Used by |
|---|---|---|
| `34-far-kart-step1500.png` | 60,575 | 34 |
| `34-far-kart-step2400.png` | 65,464 | 34 |
| `34-scale3-step1500.png` | 57,809 | 34 |
| `34-scale3-step2400.png` | 62,264 | **orphan** |
| `66-grid-9.png` | 1,122,668 | 66 |
| `66-grid-10.png` | 1,118,138 | 66 |
| `66-grid-10x.png` | 1,131,847 | 66 |
| `66-grid-11.png` | 1,117,087 | 66 |
| `66-m12-first-race.png` | 6,208,364 | **orphan** (largest file in `docs/`) |
| `67-base4-confirm.png` | 167,695 | 67 |
| `67-base4-join.png` | 63,350 | 67 |
| `67-characters8-colours.png` | 338,872 | 67 |
| `67-cols8-confirm.png` | 151,570 | 67 |
| `67-cols8-join.png` | 114,457 | 67 |
| `67-frame-texture.png` | 3,536 | 67 |
| `67-hud8-after.png` | 1,839,769 | 67 |
| `67-hud8-before.png` | 1,714,437 | 67 |
| `67-mock12-block.png` | 101,861 | 67 |
| `67-mock8-block.png` | 110,643 | 67 |
| `67-mock8-columns.png` | 105,239 | 67 |
| `67-ours8-confirm.png` | 152,051 | 67 |
| `67-ours8-join.png` | 115,043 | 67 |
| `67-results8-after.png` | 1,258,943 | 67 |
| `67-results8-before.png` | 1,202,393 | 67 |
| `67-twelve-confirm.png` | 288,879 | 67 |
| `67-twelve-icon.png` | 321,967 | 67 |
| `67-twelve-join.png` | 266,920 | 67 |
| `73-solver-boxes-on-12.jpg` | 234,367 | 73 |
| `74-camera-12p-before-after.jpg` | 212,774 | 74 |
| `74-camera-8p-001500.jpg` | 494,018 | 74 |
| `74-camera-8p-002400.jpg` | 354,625 | **orphan** |
| `74-camera-8p-before-after.jpg` | 200,543 | 74 |
| `74-menus.jpg` | 217,903 | 74 |
| `74-mk8dx-8player-reference.jpg` | 131,293 | 74 |
| `74-race-1p.jpg` | 293,121 | 74 |
| `74-race-4p.jpg` | 337,255 | 74 |
| `74-race-6p.jpg` | 351,309 | 74 |
| `74-race-8p.jpg` | 348,780 | 74 |
| `74-race-12p.jpg` | 376,148 | 74 |
| `74-wide-8.jpg` | 173,870 | 74 |
| `74-wide-9-4.jpg` | 166,463 | 74 |
| `74-wide-12.jpg` | 178,117 | 74 |
| `b16-cold-shader-cache-before.jpg` | 119,433 | 59 |
| `b16-cold-shader-cache-after.jpg` | 125,440 | 59 |
| `b16-dry-bowser-honeycoupe.jpg` | 114,816 | 59 |

Three orphans, 6,625,253 bytes. No image is referenced from outside `docs/8-player/` [V].

Two things to decide, both [I]: nearly every image is a screenshot of the game, and `74-mk8dx-8player-reference.jpg`
is by its name a picture of a different commercial game. The upstream README and CONTRIBUTING say no game assets
anywhere in the project, and this repo is public. Screenshots are not game data files, but this is the owner's
call. Also, the eight PNGs over 1 MB could be JPEGs at about a tenth of the size.

**Patches:** `aurora-buffer-sizes.patch` (20 lines), `aurora-render-worker-busy.patch` (39 lines). The index calls
them "kept for reference". Aurora is now the fork's own submodule, so these are history [I: not checked whether
their content is already in aurora].

**Proto scripts:** `73-proto/` (6 Python files, 344 lines; doc 73 calls them throwaway) and `51-mod-support-poc/`
(`build-poc.ps1`, `patch.py`). Both referenced by their docs. Keep with the docs.

---


(Part B, the branch, worktree and disk lists, is machine-specific and is kept outside the repo.)
