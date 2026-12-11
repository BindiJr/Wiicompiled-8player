# How Claude sessions work on this project

This is the WiiCompiled 8-player fork (branch `eight-player-split-screen`, pushed to `mine`), aiming at 12 local
players for the user's gaming-org events, with performance as its own track. Many sessions work at once; these
rules exist because sharing one checkout once cost whole days. Project memory (`MEMORY.md`) holds the details.

## Roles

| Role | Who | Owns |
|---|---|---|
| **User** | the director | priorities, playtest verdicts, look and feel, "ship it" |
| **Conductor** | one long-lived session | doc 40 (backlog), assigning files, merging, pushing, MergePlay (the playtest build) |
| **Second lead** | the state-of-the-mod session | reviews, judging stuck work, small self-contained fixes (tells the conductor which files it takes) |
| **Worker** | 2-3 at a time | one task, on its own `w/<task>` branch in its own worktree |

**The user talks to whoever is doing the work.** Feedback on a worker's task goes straight to that worker, who
acts on it and answers the user directly; the conductor is not a relay. The conductor hears about it in the
worker's report. Decisions about files, scope or merging still go through the conductor.

A session started in `.claude/worktrees/...` is a worker. Anyone else in the main checkout asks the conductor before
editing.

## Workers

- Own worktree and branch `w/<task>`; `git submodule update --init aurora-main`, and an aurora branch `w/<task>` if
  you touch aurora. Commit early and often; never leave a finished step uncommitted.
- Build in your own workspace (e.g. `D:\mariokart_8_player\<task>-ws`; a new one needs `Assets\` copied and a
  `Dependencies` junction, doc 84). Full LocalBuild after adding or removing a hook. Never run
  `native-build\WiiCompiled.exe`.
- **Test games:** pass/fail checks take a slot from `Launcher/Test-Slot.ps1` (2 at a time machine-wide); timing runs
  alone. Use Mark (`Remote-Check.ps1`, `Remote-Build.ps1`) when this PC is busy, the user is playing, or a quiet
  window is on.
- **Look things up, don't read up front:** grep for your backlog row, function, switch or doc section; don't read
  whole docs, doc 40 or the doc index at the start.
- Stay in the files your brief gives you; ask the conductor for more.
- **Fail fast.** One relevant check, then hand off. Reach a state with a boot switch, not scripted menus. If a new
  test or reproduction isn't working after about 20 minutes, hand off marked "not verified, please playtest". The
  user's playtest is the real test.
- **Graphics** follow doc 78: extend the game's own math and data, keep "Original" pixel-identical, no new default
  without the course matrix (`Launcher\Look-Matrix.ps1`) and pictures the user has seen.
- **Docs-only or test-script-only changes** you merge yourself: `Launcher\Merge-Branch.ps1 -Branch w/<task> -NoBuild`,
  then one line to the conductor. Pick the next free doc number from `docs/8-player/README.md`.
- Ask other workers directly about their code.

**Report when done or blocked** (to the conductor): branch and commits, what changes in the game, which checks
passed, what isn't tested. Short.

## Briefs

A brief says: the goal, the files the worker owns, what "done" means (the check), what's out of scope, and the
branch name. Nothing vaguer.

## Shared files

Files everyone touches (`settings_overlay.cpp`, `input/pad.cpp`, `eight_view_counts.h`, the `menu_*` parts,
`main.cpp`, aurora's `lib/aurora.cpp`) have one owner per round, named by the conductor. Mechanical sweeps across
many files run alone, right after a merge.

## Merging (conductor)

`Launcher\Merge-Branch.ps1 -Branch w/<task>` merges aurora first, then main, builds, runs the checks (`-Checks`,
default M8,B8,M12; on Mark unless `-Local`), and updates MergePlay only if they pass. **Read every check result
before pushing.** Then push both repos to `mine` (aurora first) and tell the user what they'll notice, in plain
words. The full check set runs before tagged releases.

Commit only as the noreply address; push only to `mine`. The history was rewritten on Dec 11, 2026: never merge,
cherry-pick or reset to a commit from before main `365c3fb6`.

## Limits

- 2-3 working sessions at once; queue the rest in doc 40 (`docs/8-player/40-backlog.md`, the one backlog).
- Never start or close the user's game. Archive finished sessions and delete their worktrees and build folders once
  merged (with the user's OK).
- `.claude/hooks/guard.py` blocks: `git reset --hard`, `git clean -f`, `git stash` (except list/show), discarding the
  whole tree, switching branches in the main checkout, pushing to `origin`, any force push, and running
  `native-build\WiiCompiled.exe`. If it blocks you, ask the conductor; don't work around it.
