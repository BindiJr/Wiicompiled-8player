"""PreToolUse guard for Bash and PowerShell calls (see CLAUDE.md, "What the guard hook blocks").

Reads the hook JSON on stdin. Exit 2 with a reason on stderr blocks the call; exit 0 lets it run.
Any error in this script lets the call run (it must never wedge a session).
"""
import json
import os
import re
import subprocess
import sys


def is_main_checkout(cwd):
    """True when cwd is the shared main checkout, not a linked worktree."""
    try:
        out = subprocess.run(
            ["git", "-C", cwd, "rev-parse", "--git-dir", "--git-common-dir"],
            capture_output=True, text=True, timeout=5,
        ).stdout.split()
        if len(out) != 2:
            return False
        git_dir = os.path.normcase(os.path.abspath(os.path.join(cwd, out[0])))
        common = os.path.normcase(os.path.abspath(os.path.join(cwd, out[1])))
        return git_dir == common
    except Exception:
        return False


def segments(command):
    # Split compound commands on ; && || | and newlines. Good enough for a guard.
    return [s.strip() for s in re.split(r"&&|\|\||[;|\n]", command) if s.strip()]


def git_args(seg):
    """Return the arguments after `git <global options>` or None if seg isn't a git call."""
    m = re.match(r"^(?:&\s*)?(?:\S*[\\/])?git(?:\.exe)?\s+(.*)$", seg)
    if not m:
        return None
    toks = m.group(1).split()
    i = 0
    while i < len(toks) and toks[i].startswith("-"):
        i += 2 if toks[i] in ("-C", "-c") else 1  # skip global options like -C dir, -c k=v
    return toks[i:]


def check(command, cwd):
    if re.search(r"native-build[\\/]+WiiCompiled\.exe", command, re.I) and not re.search(
        r"\b(copy|cp|robocopy|xcopy|Copy-Item|Test-Path|Get-Item|Get-ChildItem|ls|dir|stat)\b", command, re.I
    ):
        return ("Don't start native-build\\WiiCompiled.exe directly: a running copy locks the exe and breaks "
                "everyone's link. Copy it (with its DLLs and dsp_coef.bin) to your own test folder first.")

    main = None
    for seg in segments(command):
        a = git_args(seg)
        if not a:
            continue
        sub, rest = a[0], a[1:]
        if sub == "reset" and "--hard" in rest:
            return "git reset --hard is blocked: it throws away other sessions' uncommitted work."
        if sub == "clean" and ("--force" in rest or any(
                t.startswith("-") and not t.startswith("--") and "f" in t for t in rest)):
            return "git clean -f is blocked: it deletes other sessions' new files."
        if sub == "stash" and (not rest or rest[0] not in ("list", "show")):
            return "git stash is blocked: stashing hides other sessions' work. Commit on your own branch instead."
        if sub in ("checkout", "restore"):
            paths = rest[rest.index("--") + 1:] if "--" in rest else [t for t in rest if not t.startswith("-")]
            if any(p in (".", "./", ":/", "*") for p in paths) or (sub == "restore" and not paths):
                return f"git {sub} of the whole tree is blocked: it discards other sessions' changes."
        if sub == "push":
            if any(t in ("-f", "--force", "--force-with-lease") or t.startswith("--force") or
                   (t.startswith("+") and len(t) > 1) for t in rest):
                return "Force push is blocked. Ask the user."
            if "origin" in rest:
                return "Push to origin is blocked: this fork pushes only to `mine` (aurora first)."
        if sub in ("switch", "checkout"):
            if sub == "checkout" and "--" in rest:
                continue
            if sub == "checkout":
                args = [t for t in rest if not t.startswith("-")]
                # `git checkout <file>` restores a file; anything that isn't an existing path is a branch or ref.
                if args and all(os.path.exists(os.path.join(cwd, t)) for t in args) and "-b" not in rest and "-B" not in rest:
                    continue
            if main is None:
                main = is_main_checkout(cwd)
            if main:
                return (f"git {sub} to another branch is blocked in the main checkout: every session shares it. "
                        "Work in your own worktree instead (see CLAUDE.md).")
    return None


def main():
    try:
        data = json.load(sys.stdin)
        command = (data.get("tool_input") or {}).get("command") or ""
        cwd = data.get("cwd") or os.getcwd()
        reason = check(command, cwd)
    except Exception:
        return 0
    if reason:
        print(reason + " (blocked by .claude/hooks/guard.py; see CLAUDE.md)", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
