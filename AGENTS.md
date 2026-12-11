Read CLAUDE.md first; follow its worker and worktree rules.

Codex specifically:
- Work only in your own worktree on your own branch, named `codex/<task>` (for example
  `git worktree add D:\mariokart_8_player\codex-<task> -b codex/<task> eight-player-split-screen`).
- Never commit in another session's worktree or branch (`w/*`, `claude/*`, `.claude/worktrees/*`), and never in the
  main checkout `D:\mariokart_8_player\Wiicompiled`.
- Don't merge or push; leave the branch for the conductor. Say in your final message what you built and tested
  and what you didn't.
