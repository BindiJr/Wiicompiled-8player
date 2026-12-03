# 30. Profile-guided optimisation as the normal build

Part of the [8-player research notes](README.md). Follows [25-performance-roadmap.md](25-performance-roadmap.md) step 1b, where PGO measured +1.5 ms of idle per frame at 8 players and +1.0 ms at 4 players.

**In short:** the profile now lives with the sources, gzipped (`runtime/pgo/<project>.profdata.gz`, ~2.4 MB), and `LocalBuild.ps1` uses it by default. Every build is a PGO build, including the one Setup runs on a user's machine, with no training at install time. `Launcher/Train-Pgo.ps1` refreshes the profile.

## Why a stored profile, not training at install

Training inside LocalBuild would mean, on every user's machine: an extra instrumented build (~6+ minutes), 4 headless races (~8 minutes), then the optimised build. That's roughly 15–25 minutes more install time, with the game running hidden during Setup (so a GPU driver problem fails the install), and a slightly different executable on every machine. A profile stored with the sources costs nothing at install and gives everyone the same build.

## How LocalBuild uses it

- **Default:** if `runtime\pgo\<project>.profdata.gz` exists for the disc's translation project (e.g. `mkwii-ntsc-u`), LocalBuild compiles everything with `-fprofile-instr-use` (C and C++, runtime, aurora and translated code). Warnings about functions missing from the profile or changed since it was trained are silenced: such functions are simply compiled without profile data.
- **Rebuilds:** the profile is unpacked (.NET `GZipStream`, built into Windows PowerShell 5.1, no extra tools) into `native-build\pgo\<project>-<first 16 hex of the unpacked profile's SHA-256>.profdata`, and that path goes into the compile flags. A new profile therefore changes the flags, and CMake/Ninja recompile everything once. An unchanged profile rebuilds nothing. (Ninja can't see the profile file itself as an input.)
- **`-NoPgo`:** a plain build. Switching between PGO and plain costs one full rebuild each way, so in the shared workspace leave it on.
- **Ninja-only builds** in `native-build` keep whatever LocalBuild configured last, so after one PGO LocalBuild they are PGO builds too.
- **Thin LTO, on by default since Dec 3, 2026 (user's decision):** +0.5 to +0.9 ms more idle at 8P (see "Thin LTO" below), in the shared workspace and in Setup alike. `-NoLto` leaves it out (switching either way recompiles everything once). An LTO build keeps a ThinLTO cache (`<build folder>\thinlto-cache`, capped at 8 GB, entries dropped after a week), which brings a one-file rebuild from ~70 s to ~11 s.
- **No profile for the disc's project** (e.g. PAL or Japanese, see Limits): LocalBuild prints a line and builds plain. It never fails over a missing profile.
- LocalBuild prints which profile it used and how many days ago it was trained (from `runtime\pgo\<project>.json`).

## Retraining

`Launcher\Train-Pgo.ps1 -SourceTree D:\mariokart_8_player\Wiicompiled`:
1. an instrumented build of the BuildWorkspace's sources in `BuildWorkspace\pgo-gen-all` (never `native-build`);
2. 4 headless boot races of 110 s each in a scratch copy (`Programs\WiiCompiled\PgoTrain`): 8 screens at 60 fps, 8 screens interpolated (`MKW_FRAMERATE=60i`), native 4 players, 8 screens on Rainbow Road;
3. the merged profile and its provenance (`TrainedUtc`, source commit, compiler, races, SHA-256) written to `BuildWorkspace\runtime\pgo` and to the repository's `runtime\pgo`.

**When:** only after bigger changes: a translator update, a large runtime rework, or when a benchmark shows the PGO build losing ground. Not routinely: every retrain adds ~2.4 MB to git history. Take `BUILD_LOCK.txt` and run it while no game or benchmark is running. Then run LocalBuild (it recompiles once) and commit the new `.profdata.gz` and `.json` together.

**Staleness is harmless:** a function whose code changed since training just loses its profile data. The speed-up fades gradually; nothing breaks.

## What the profile contains

Function names, a hash of each function's control flow, and execution counts (54,126 functions in the current profile). The game's translated functions appear only as names made from their addresses (`func_8…`), the same addresses `projects/mkwii-ntsc-u/MAP.txt` already lists. No game code, data or assets. Size: ~13 MB unpacked, ~2.4 MB gzipped as stored. Gzip was chosen over Git LFS or keeping the file outside git: nothing extra to install for users or sessions, and at ~2.4 MB per retrain a few retrains a year stay small.

## Limits

- Trained on the US version (`mkwii-ntsc-u`). PAL and Japanese builds find no profile for their project and build plain. **To add one:** generate the BuildWorkspace from that disc (Setup, or LocalBuild with it), take `BUILD_LOCK.txt`, then run `Launcher\Train-Pgo.ps1 -Project mkwii -SourceTree <repo>` for PAL (`-Project mkwii-ntsc-j` for Japan). Profiles can't be shared between regions: the game's functions are named by their addresses, which differ per region.
- Linux and macOS builds (`local-build.sh`, `local-build-macos.command`) are unchanged.
- An installer built with a precompiled runtime/aurora package links those archives as they were compiled (without the profile); only the code compiled on the user's machine is profile-optimised.

## Measured

Dec 3, 2026, `Launcher/Bench-Race.ps1` (interleaved, runs disturbed by a build left out), 8 players at 60 fps, Luigi Circuit. "Plain" is the shared build as it was just before the first PGO LocalBuild; "PGO" is LocalBuild's new default, without LTO:

| ms per frame | Plain (1 undisturbed run) | PGO (2 runs) |
| --- | --- | --- |
| Game thread busy | 10.52 | 9.63 |
| Wait: GX end of frame | 1.55 | 1.10 |
| Idle (VI wait) | 4.46 | **5.82** |
| GX worker busy | 7.34 | 6.50 |
| fps | 60.0 | 60.0 |

**+1.36 ms of idle per frame at 8 players**, in line with the +1.5 ms measured in roadmap step 1b. Only one plain run escaped the other sessions' builds, so take the exact figure as indicative.

## Thin LTO (Dec 3, 2026, afternoon)

**Speed.** `Bench-Race.ps1`, 8 players at 60 fps, 2 interleaved undisturbed runs each. "PGO" is the Experiment exe of 14:51 (LocalBuild default); "PGO + LTO" is `Build-Pgo.ps1 -SkipGenerate -SkipTrain` from the same profile and the workspace sources of ~16:00:

| ms per frame | PGO | **PGO + thin LTO** |
| --- | --- | --- |
| Game thread busy | 10.10 (10.46 / 9.73) | **9.34** (9.41 / 9.27) |
| Wait: GX end of frame | 1.19 | 1.02 |
| Idle (VI wait) | 5.27 (4.86 / 5.68) | **6.22** (6.17 / 6.27) |
| GX worker busy | 6.78 | 6.04 |

**+0.5 to +0.9 ms of idle at 8P** (against the better and the mean PGO run), the same as the +0.55 ms in roadmap step 1b. Both builds stayed at native 60. Since 16:24 the user's Experiment folder runs the PGO + LTO build (backup `WiiCompiled.exe.bak-1624`).

**Build time.** One translation unit touched (`hle/unlock_all.cpp`, no content change), then `ninja WiiCompiled`; each twice, the machine otherwise quiet except for two headless games of another session at the start:

| One-file rebuild | Time |
| --- | --- |
| PGO + LTO, no cache | 67 s, 71 s |
| **PGO + LTO, ThinLTO cache** | **10.9 s, 11.0 s** |
| First link after adding the cache (fills it) | ~74 s once |
| For comparison: PGO without LTO (`native-build`) | 16.3 s, 15.9 s |

- Without the cache, lld redoes code generation for the whole program at every link, which is where "LTO makes every link much slower" came from. With `--thinlto-cache-dir` it redoes only the modules whose summary changed. The cache held 592 files, 105 MB.
- Both `Build-Pgo.ps1` and `LocalBuild.ps1` (unless `-NoLto`) pass `-Wl,--thinlto-cache-dir=<build>/thinlto-cache -Wl,--thinlto-cache-policy=cache_size_bytes=8g:prune_after=168h` (lld 22.1.8 from llvm-mingw supports both for MinGW). Changing linker flags only relinks; nothing recompiles.
- With the cache, a one-file LTO rebuild is no slower than one without LTO: lld's link of the whole non-LTO program takes about as long as the cached LTO link.
- **A side find: `native-build` was recompiling ~830 objects on every build** (abseil, libusb, SDL, zstd, libpng, the precompiled headers...), ~150 s even with nothing changed. Its `.ninja_deps` had a damaged record (`ninja: warning: premature end of file; recovering` on every build), so ninja never read back any dependency record written after it, from about Nov 28 on. Repaired Dec 3, 16:55 with `ninja -C native-build -t recompact` plus one full build (the damaged file is kept as `.ninja_deps.bak-damaged`). Since then a no-op build takes 0.3 s and a one-file rebuild 16 s. If the warning shows up again, recompact again, holding `BUILD_LOCK.txt`.
- **An uncached LTO link** (cache cleared, one file touched): 84 s in all, of which the link ~65 s, with lld peaking at **1.17 GB** of memory, on the 5900X's 24 threads. lld runs one code-generation thread per core, so a smaller machine uses less memory and takes proportionally longer. This is what Setup's one-off build would add.
- **LocalBuild's default since Dec 3, 2026 (the user's decision):** with the cache, the per-build cost that kept it off is gone for small changes. Switching cost one full recompile of `native-build` (its objects are now bitcode). Setup's one-off build gets about a minute longer on a 12-core machine (more on fewer cores), with about 1.2 GB for the linker. `LocalBuild.ps1 -NoLto` gives the previous PGO-only build.
