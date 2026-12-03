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
- **`-Lto`:** thin LTO on top, ~+0.55 ms more idle at 8P (roadmap step 1b). It makes every link much slower, so it's off by default, and it isn't turned on in Setup yet: its link time and memory on a user's machine haven't been measured.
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
