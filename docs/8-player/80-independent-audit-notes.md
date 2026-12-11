# Independent audit notes

**Review date:** 2026-12-11

**Reviewed ref:** `w/d3-switches` at `dd590bb3`

**Scope:** Static review of installer filesystem handling, GitHub Actions workflows, and player-count UX/coverage, with emphasis on areas not called out in doc 79.

**Status:** Static review; the filesystem-helper and portable-move ordering fixes are committed, but remain unbuilt and untested.

**Update, 2026-12-10 (branch `w/installer-reparse`, Claude):** findings 1 and 2 are **verified**. The two fix commits
(cherry-picked as e731143a and 7198751b) build, every existing Windows setup self-test still passes (`WiiCompiled.Setup.exe
--self-test`, including setup, repair-adjacent transaction rollback, scratch recovery and portable-move healing), and three
new self-tests with real NTFS junctions pass (`SelfTests.Reparse.cs`): (a) a junction inside a tree pointing at an outside
folder makes delete and copy refuse, with the outside folder untouched and nothing deleted first; (b) a junction cycle is
refused at once, no hang; (c) a moved portable install whose native-build cleanup fails is not recorded as moved, and the
next launch retries and completes once the link is gone. All three fail on the code before the fix (the old delete walked
into the tree before stopping, the cycle hung past 15 s, the move was recorded although cleanup failed). Fail closed is
the intended result; the only callers that could ever see a linked tree are repair's copy of a product `config` folder
(a user-made junction there now stops repair with an error) and portable-move healing (a junctioned `native-build` in a
moved portable install now stops launch with an error until removed); the scratch-space, transaction and runtime-asset
callers work on installer-owned trees only. The 12-player questions below are answered by later work: the Dec 10 course
sweep (all 32 VS courses at 8 and 12 screens and all 10 arenas at 8, heap check on, clean, after the B35 Moonview fix;
doc 40), and, per the conductor, M13 (12 players pick together) and the course page showing all 12 karts.

## Finding 1 — Recursive filesystem helpers do not enforce the no-reparse-point rule

**Priority: Medium; fix committed, verification pending.**

`Launcher/WiiCompiled.Setup.Common/FileSystemUtilities.cs` already has `EnumerateRegularTree` and `RejectReparsePoint`, which reject reparse points before descending. The original `CopyDirectory` and `DeleteDirectoryIfExists` implementations bypassed those checks: they used `SearchOption.AllDirectories`, and the delete path reset attributes on every enumerated path.

Microsoft documents that `SearchOption.AllDirectories` includes reparse points such as symbolic links and mounted drives, and warns that a link loop can make enumeration loop indefinitely: <https://learn.microsoft.com/dotnet/api/system.io.searchoption>.

This is reachable in ordinary installer flows, not only in a test helper:

- `PortableInstallHealing.HealMovedInstall` deletes `Workspace/native-build` when a moved portable install is launched (`PortableInstallHealing.cs:44–46`).
- Transaction and scratch-space recovery also call `DeleteDirectoryIfExists` (`InstallTransaction.cs`, `InstallScratchSpace.cs`).
- `ProductRepairService.PreserveProductConfig` calls `CopyDirectory` on the installed product's `config` folder (`ProductRepairService.cs:706–710`).

Before the fix, a junction or symlink inside one of those trees could make the helper enumerate paths outside the intended tree. In the delete path, attribute normalization could affect files reached through the link; a cycle could stall recovery. In the copy path, linked content could be copied into the destination even though it was outside the declared source tree.

**Implemented in `dd590bb3`:** `CopyDirectory` now validates source and existing destination trees with `EnumerateRegularTree`, rejects overlapping source/destination paths, and refuses reparse points. `DeleteDirectoryIfExists` preflights the tree and deletes entries bottom-up without recursive deletion. `git diff --check` passed. Still needed: build the installer and add/run Windows junction coverage for an outside sentinel tree and a cycle.

**Confidence / limit:** The original traversal behavior is documented API behavior. I did not create a junction or run a reproducer. The current fix is static-reviewed only; it intentionally fails closed on reparse points, which may expose any caller that relies on copying or deleting a linked tree.

## Finding 2 - Portable-move healing can record success before cleanup succeeds

**Priority: Medium; fix committed, verification pending.**

`PortableInstallHealing.HealMovedInstall` previously wrote the new install location to `install-state.json` before deleting the location-bound `native-build` directory. With the new fail-closed `DeleteDirectoryIfExists`, a reparse point in that tree makes cleanup throw after the state has already been updated. On the next launch, the recorded location matches, so healing returns early and never retries removal of the stale CMake cache.

**Implemented in the current branch:** Delete the stale cache before writing the new location. If cleanup fails, the old location remains recorded and the next launch retries healing. If the later state write fails, the next launch can harmlessly retry after the cache is gone. This ordering change is statically reviewed but not built or exercised.

## Finding 3 - Workflow action references are mutable tags

**Priority: Low; supply-chain hardening.**

The workflows reference actions by version tags, for example `actions/checkout@v7`, `actions/setup-dotnet@v6`, `actions/cache@v5`, `actions/upload-artifact@v7`, and `actions/download-artifact@v8` in `.github/workflows/*.yml`. GitHub states that a full commit SHA is the immutable way to pin an action; tags can be moved or deleted: <https://docs.github.com/en/actions/reference/security/secure-use#using-third-party-actions>.

This matters most in `package.yml`'s `release` job, which grants `contents: write` and uses checkout and artifact-download actions before publishing a release. There is no evidence in this review that any referenced tag is compromised; this is a preventive hardening gap.

**Suggested fix:** Pin action references to verified full commit SHAs, or adopt GitHub's workflow dependency lockfile where available. Configure Dependabot/Renovate to propose reviewed updates so pinning does not leave actions stale. The workflow already keeps `contents: write` scoped to the release job; retain that boundary.

## Recommended follow-up order

1. Build the installer and add/run Windows junction coverage for the shared copy/delete helpers. Audit every `DeleteDirectoryIfExists` call site because transaction recovery can touch multiple destinations. The code change is committed; verification is still pending.
2. Pin workflow actions and automate update proposals; prioritize the release workflow's write-token job.
3. Re-run the relevant setup/repair/portable-move self-tests and the normal installer build after the code fix.


## Product and verification assumptions worth challenging

These are design questions, not confirmed defects.

### Is 4x2 the right default for eight players on ordinary displays?

Doc 74's own measurements say an 8-player 4x2 grid on 16:9 gives each cell a 0.89 width/height ratio and about 50 degrees of horizontal field of view; at 32:9 it becomes a 16:9 cell. The existing 9-cell 3x3 grid gives 16:9 cells and about 86 degrees horizontally on a 16:9 output. That suggests a useful opt-in comparison: eight player cameras plus a ninth TV/director cell on 16:9, versus the current eight-camera 4x2; retain 4x2 as the obvious ultrawide layout. The 3x3 option spends one extra camera and reduces each cell's pixel area, so screenshots and frame-time measurements should decide whether the wider view is actually easier to race in. This is not a claim that it will be better; the existing doc 74 capture matrix is the right starting point.

### What does a passing 12-player check actually establish?

`Pre-Playtest-Check.ps1`'s M12 case uses the normal four-local boot race plus the twelve-screen switch; its own comment describes screens 9-12 following CPUs. SOLO12 is the separate menu-path test for twelve picked players, and drives a race on `0x0D` (documented as Rainbow Road in doc 06). Neither establishes coverage across all courses. The backlog already records B33, a 12-player Toad's Factory crash, so a green M12/SOLO12 result must not be read as “12-player ready on every track.” Before making that release claim, either run and keep results for a 12-player course sweep, or publish a clearly defined supported-course list and a blocker policy for crashes. The expensive sweep could be tiered: all courses boot/create the race; a smaller representative set runs to finish and checks memory/teardown.

## Review boundary

This pass was static. It did not reproduce the junction behavior, exercise the 8+TV layout, or run the course sweep. The filesystem and portable-move ordering changes are committed but not built or tested; the remaining issues and questions above should be verified before being treated as resolved or as release blockers.

### Do players 9-12 get a complete pick-to-race confirmation?

Doc 66 section 10 records that players 9-12 now pick in their own round, but the course page still displays karts only for players 1-8. The race-start checks prove that picks reach racers; they do not tell players 9-12 that their choices were retained. Before calling the 12-player menu flow finished, either extend the course-page preview to the second bank (the doc estimates this needs another menu model bank), or provide a clear selected-kart summary. This is a confidence and parity issue, not a claim that race setup loses those picks.
