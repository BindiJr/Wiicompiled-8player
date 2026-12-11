# How Claude sessions work on this project

This is the WiiCompiled 8-player fork (branch `eight-player-split-screen`, pushed to `mine`). The game is
built from many Claude sessions at once. These rules exist because sharing one uncommitted checkout cost
whole days to build-lock queues, re-merges, stashed work and swept-in commits. Read this before your first
edit. Project memory (`MEMORY.md`) has the detailed build and test rules; this file is the workflow.

## Roles

| Role | Who | Owns | Does not |
|---|---|---|---|
| **User** | the director | priorities, playtest verdicts, "ship it" | sort out sessions, files or merges |
| **Conductor** | one long-lived session (the rendering session today) | the backlog (doc 40), assigning tasks, merging, committing, pushing, combined playtest builds, **all reporting to the user** | big feature work itself |
| **Worker** | at most 2-3 at a time | one task, on its own branch in its own worktree | commit to `eight-player-split-screen` (except the small merges below), push, message the user (except when blocked) |
| **Reviewer** | the audit session, when asked | reading a worker's branch before merge | edit the code it reviews |

If you are not sure which you are: a session started in `.claude/worktrees/...` is a worker; the conductor
says so in its brief. Anyone else in the main checkout should ask the conductor before editing.

## Workers: your own copy

- Work in your own worktree and branch, named `w/<task>` (for example `w/tv-overlay`). In the worktree run
  `git submodule update --init aurora-main` and make a matching aurora branch `w/<task>` if you touch aurora.
- **Commit early and often on your branch.** Small commits; the work is safe from the start. Never leave a
  finished step uncommitted.
- **Build in your own workspace copy** (for example `D:\mariokart_8_player\<task>-ws`), not the shared
  `BuildWorkspace`. The shared one belongs to the conductor. Follow the build and test rules in memory
  (full LocalBuild after a new dispatch hook, never run `native-build\WiiCompiled.exe`).
- **Test games: timing alone; pass/fail up to 2** (Dec 9, 2026, T2). Pass/fail checks (Pre-Playtest-Check,
  Test-ControllerRules, Test-StaleView, Test-SimDiff, Visual-Check, Test-CoinMatrix) take a slot from
  `Launcher/Test-Slot.ps1`: at most 2 machine-wide, each in its own fresh copy, never two games in one folder.
  `Pre-Playtest-Check.ps1 -Parallel 2` runs two cases at once. Timing measurements (benchmarks, frame times) use
  `Enter-TestSlot -Kind Timing` and run alone: no other game, no build. A game started outside these scripts makes
  both kinds wait. Pass playtest switches with `-Switch` or `MKW_CHECK_SWITCHES`; any other `MKW_*`/`AURORA_*` in the
  shell is dropped. Pass/fail checks can also go to the second PC with `Launcher\Remote-Check.ps1`.
- **Graphics changes follow doc 78** (Dec 10, 2026): extend the game's own math and data, keep "Original"
  pixel-identical, and no new graphics default without the course matrix and pictures the user has seen:
  `.\Launcher\Look-Matrix.ps1 -ExeDir <build> [-Switch NAME=VALUE] [-Config video.key=value]` (compares with
  MergePlay; on Mark: `Remote-Build.ps1 -Name w-<task> -Script Look-Matrix.ps1 -Env @{ MKW_LOOK_SWITCHES = '...' }`).
- Stay inside the files your brief gives you. Need one outside it? Ask the conductor first.
- Done = the check in your brief passes. Run that check, not the full set.
- **Fail fast.** One relevant check plus M8, then hand off. Time-box building a new test or reproduction to about
  20 minutes; past that, hand the fix off marked "not verified, please playtest". Reach a state with a test switch
  at boot, not by scripting menus. The user's playtest is the real test.
- **Small merges you do yourself** (Dec 9, 2026): a change that only touches `docs/**` or test scripts and test
  cases (no game code, no aurora, no build scripts) you merge into `eight-player-split-screen` yourself with
  `Launcher\Merge-Branch.ps1 -Branch w/<task> -NoBuild`, after its one quick check. The script holds a
  machine-wide merge lock, so it waits if the conductor is merging. Then tell the conductor in one line. Anything
  else goes through the conductor.
- **Ask each other directly.** A small question for another worker (who owns a function, which order two calls
  go in) goes straight to that worker's session. Decisions about files or scope still go through the conductor.

## The brief (conductor to worker)

Every task starts with these five lines and nothing vaguer:

1. **Goal:** what changes in the game, in one sentence.
2. **Files it owns:** others stay out.
3. **Done means:** the exact check, e.g. `Pre-Playtest-Check -Only M8` plus one named test.
4. **Out of scope:** what not to touch.
5. **Hand-off:** branch `w/<task>` plus the report below.

## Shared files: one owner at a time

- Files everyone touches (`settings_overlay.cpp`, `input/pad.cpp`, `eight_view_counts.h`, the `menu_*` parts,
  `main.cpp`) are given to **one worker per round**. The conductor names the owner in the brief.
- Mechanical sweeps across many files (like the D7 player-count pass) run **alone, right after a merge**,
  with no other worker running.

## Merge cycle (conductor)

1. A worker reports done; its branch is committed.
2. Optional: the reviewer reads the branch diff.
3. + 4. `Launcher\Merge-Branch.ps1 -Branch w/<task>` does both in one step: merges aurora first, then the main
   repo, builds a test copy, runs the quick check (`-Checks`, default M8,B8,M12) and updates the **playtest build**
   (MergePlay) only if it passes, then prints one result line. Hand the build to the user straight away.
5. After the user's OK: the full check (`Launcher/Pre-Playtest-Check.ps1`), push both repos to `mine`
   (aurora first), archive the worker session, delete its build folder and worktree.

Commit only as the noreply address; push only to `mine` (origin's push URL is disabled on purpose).

## Reports: short, fixed format

**Worker to conductor** (one message, when done or blocked):
```
Done: <task> on branch w/<name> (commits abc123..def456)
Game change: <one line, or "none, internal">
Checks: <e.g. M8 pass, ControllerRules 4/4>
Risks / not tested: <one line>
```

**Conductor to user** (at most once per merge, or when something is needed):
```
New in the playtest build: <bullets of things the user would notice in the game>
Needs you: <one decision, or "nothing">
Next up: <1-2 tasks>
```
Plain words, no jargon unless the user asks for detail. Workers don't send progress relays to the user.

## Limits and housekeeping

- At most 2-3 working sessions at once. Queue new work in doc 40 instead of starting more.
- Archive finished sessions the same day; delete their build folders and worktrees once merged.
- Doc 40 (`docs/8-player/40-backlog.md`) is the one backlog. User playtest feedback goes there through the conductor.
- The `.claude/hooks/guard.py` hook blocks the commands that hurt other sessions (see below). If it blocks you,
  don't work around it; ask the conductor.

## What the guard hook blocks

- `git reset --hard`, `git clean -f`, `git stash` (except `list`/`show`), and discarding the whole tree
  (`git checkout -- .`, `git restore .`) anywhere.
- Switching branches (`git switch`, `git checkout <branch>`) in the **main checkout**: every session shares it.
- `git push` to `origin`, and any force push.
- Starting `native-build\WiiCompiled.exe` directly (copy it to your own test folder first).

## Transition (Dec 6, 2026)

The main checkout still holds the last shared-tree work (switch conversion, D7 second pass, A8/B5/C4). The
conductor commits those in order first. New tasks after that follow the worktree rules above.
