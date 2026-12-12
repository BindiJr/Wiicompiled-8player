# 35. Installing the 8-player fork (Dec 4, 2026)

Part of the [8-player research notes](README.md). How other people install the fork, using the project's own
setup under a separate product identity. No new installer was written.

## 1. What the setup ships

`Launcher/Build-Installer.ps1` makes one file, `Launcher/dist/WiiCompiled12P-Setup.exe`: the .NET setup host
(`Launcher/WiiCompiled.Setup.Windows`) with a zip payload appended (trailer `MKWCPAY1`, offset, length). The payload
holds only tools and source code:

| Payload folder | Contents |
| --- | --- |
| `Toolkit\` | llvm-mingw (x86_64 only, debuggers and other targets pruned), portable CMake and Ninja, the self-contained translator (`Translator\Translator.Cli.exe`), `nodtool.exe` (disc extraction), the Visual C++ runtime DLLs |
| `BuildWorkspace\` | `runtime\` sources (with the shipped `assets\`: bootstrap tree, `dsp_coef.bin`, initial pipeline cache), `aurora-main\` sources (minus `extern\`), `projects\<release>\recomp.yml` for each supported disc, `LocalBuild.ps1`, `NativeBuildFlags.ps1`, and `Dependencies\` (pinned third-party sources plus `native_prebuilt`, the precompiled aurora/third-party/runtime archives built from those same sources) |
| `host\` | a copy of the setup host, installed as `WiiCompiled-Setup.exe` |
| `licenses\` | third-party licenses |
| `payload-manifest.json`, `payload-inventory.json` | content identities and every file's size and SHA-256 |

On the player's PC the setup reads their own disc image (`nodtool`), checks `main.dol`/`StaticR.rel` against the pins
in `recomp.yml`, translates the game code to C++ there (`Translator.Cli`), and compiles and links it with the shipped
toolchain (`LocalBuild.ps1`). The translated game, the game files (`GameAssets\`) and the generated sources only ever
exist on the player's PC.

`Launcher/Test-PayloadBoundary.ps1` enforces that the payload has no disc images or extensions (`.iso`, `.wbfs`,
`.rvz`, `.dol`, `.rel`, `.pul`, ...), no `WiiCompiled.exe`/`RetroRewind.exe`, no generated translation files, no
`GameAssets\`, `Assets\` or `generated\` folders, and no object files or libraries outside the compiler and the pinned
dependencies. It runs inside every `Build-Installer.ps1` (step 4/6) and fails the build otherwise.

The 8-player code is part of `runtime\` (and the aurora changes are part of `aurora-main\`), so the fork's setup
ships it as source like everything else; no extra step is needed.

### aurora

`Build-Installer.ps1` copies whatever is checked out at `aurora-main\` (the submodule, which for the fork is
`BindiJr/aurora-wiicompiled`, branch `wiicompiled-8player`) into `BuildWorkspace\aurora-main`, and
`Prepare-NativePrebuilt.ps1` compiles the precompiled aurora archives from that same checkout. The precompiled
package records an `AuroraSourceFingerprint`; a package built from another aurora commit is treated as stale and
rebuilt, so the setup can't ship aurora archives that disagree with the shipped aurora sources. Before building a
setup: `git submodule update --init` and check that `aurora-main` is at the commit the main repo records.

## 2. Product identity

The fork installs beside an ordinary WiiCompiled install and never touches it:

| | Upstream WiiCompiled | 8-player fork |
| --- | --- | --- |
| Name (Add/Remove Programs, window title, F10 bar) | WiiCompiled | WiiCompiled 12-Player |
| Default install folder | `%LOCALAPPDATA%\Programs\WiiCompiled` | `%LOCALAPPDATA%\Programs\WiiCompiled12P` |
| Data, config, NAND, caches, logs | `%LOCALAPPDATA%\WiiCompiled` | `%LOCALAPPDATA%\WiiCompiled12P` |
| Uninstall key | `HKCU\...\Uninstall\WiiCompiled` | `HKCU\...\Uninstall\WiiCompiled12P` |
| Shortcut (desktop, Start menu) | `wiicompiled (base) (beta).lnk` | `WiiCompiled 12-Player.lnk` (a first install creates both and removes `WiiCompiled 8P.lnk`; an upgrade replaces an old-name one where it stands; a portable install creates none) |

**Old names (before Dec 11, 2026).** Up to 0.9.7-8p.1 the product was "WiiCompiled 8P": install folder
`Programs\WiiCompiled8P`, data folder `%LOCALAPPDATA%\WiiCompiled8P`, uninstall key `WiiCompiled8P`. An ordinary
install by a newer setup moves these once (`LegacyMigration.cs`): a folder moves only when the old one exists and
the new one does not (never a merge); the moved install's state adopts the new path and its native build cache is
dropped; the old uninstall entry and shortcuts are replaced. If that install then fails, the data folder is moved
back so the old game still finds its settings. The game moves the data folder itself at startup when it runs
before setup has (`MigrateLegacyApplicationData` in `runtime_config.h`); if the folder is in use it keeps using
the old one for that run. Portable installs are not touched.

| Setup file | `WiiCompiled-Setup.exe` | `WiiCompiled12P-Setup.exe` |
| Setup logs (`%TEMP%`) | `WiiCompiled-setup.log` | `WiiCompiled12P-setup.log` |
| Version | `0.9.5` | `0.9.5-8p.1` |
| Releases | patchzyy/Wiicompiled, found by Wheel Wizard | `BindiJr/Wiicompiled-8player` releases |
| Double-click the setup | "install through Wheel Wizard" | asks for the disc image and installs |

Where each one lives:

- `Launcher/WiiCompiled.Setup.Common/ProductIdentity.cs`: the names above, in one place.
- `runtime/include/runtime_config.h`: `kApplicationDirectoryName = "WiiCompiled12P"`, the runtime's data folder
  (Config.toml, NAND, `Cache\`, `Logs\`, controller database, `eight_view_layout.txt`; aurora's user and cache paths
  are set from it in `main.cpp`). `Launcher/Test-PinnedFacts.ps1` fails the build if it and
  `ProductIdentity.ApplicationDataDirectoryName` disagree: setup writes the disc path (`dvd_root`) into that
  folder's Config.toml.
- `runtime/src/product/base_product.cpp`: the display name `WiiCompiled 12-Player` (window title, startup screen, F10 bar).
- `runtime/src/hle/eight_view_layout.cpp`: now reads `eight_view_layout.txt` from the data folder above (it read
  `%LOCALAPPDATA%\WiiCompiled` directly).
- `Launcher/WiiCompiled.Setup.Windows/InteractiveInstall.cs`: the double-click path. It asks for the disc image (drag
  it onto the window), then runs the same `--silent --game <image>` install Wheel Wizard would, into the default
  folder. Everything else (another folder, `--portable`, Retro Rewind) stays on the command line.
- `Launcher/Directory.Build.props`: the version.

Unchanged on purpose: the payload layout and the installed copy's name `WiiCompiled-Setup.exe` (payload identities
hash these paths), the game executable's name `WiiCompiled.exe`, and the Linux/macOS setups.

### Updates

1. You push a change, bump `<Version>` (`0.9.5-8p.1` to `0.9.5-8p.2`) and push the tag `v0.9.5-8p.2` to `mine`. The
   workflow builds `WiiCompiled12P-Setup.exe` and publishes the release (section 5).
2. The next time a player starts the game from the shortcut, the launcher (`UpdateCheck.cs`) asks GitHub for the
   latest release (`api.github.com/repos/BindiJr/Wiicompiled-8player/releases/latest`, 4-second timeout). If it is
   newer than the installed setup, the launcher passes its version and download page to the game
   (`WIICOMPILED_UPDATE_AVAILABLE`, `WIICOMPILED_UPDATE_URL`) and the game shows it in its own UI, the way the rest
   of WiiCompiled's UI works (`runtime/src/update_notice.cpp`), never in a Windows dialog:
   - a toast in the bottom-right corner, styled like the F8 problem-report notice: "Update 0.9.6-8p.2 available /
     F10 > Update 0.9.6-8p.2". It appears once the startup screen has gone and no race is running (the title
     screen or a menu; `RaceScene::OnCalc` marks race time), fades out by itself after about seven seconds, takes
     no input, and is shown once per version (`update-notice-shown.txt` in the data folder);
   - an "Update 0.9.6-8p.2" item in the F10 bar, the one way to act on it: it opens the download page.
   Nothing blocks and nothing is downloaded or installed by itself. Offline, an unreadable answer or a private
   repository mean no notice. A game started any other way (dev builds, test folders) never gets the variables, so
   it never shows the notice. Setting `WIICOMPILED_NO_UPDATE_CHECK=1` turns the check off. (Until Dec 5, 2026 this
   was a Yes/No Windows dialog before the game started.)
3. The player runs the new setup. It sees the existing install, says it is updating, and offers the disc image it used
   last time (`setup-disc-image.txt` in the data folder): Enter to use it. The setup still checks that disc every time
   (that is how it knows which release's inputs to expect), but it reuses the game files it already extracted, and the
   toolchain when that didn't change. It translates and compiles again from the new sources, a few minutes.
4. The update is the setup's own transactional one (the same Wheel Wizard drives): an interrupted update leaves the
   previous version working. Settings and saves in `%LOCALAPPDATA%\WiiCompiled12P` stay.

Versions compare as the upstream base first, then the series (`12p` is newer than `8p`; the product was renamed from "WiiCompiled 8P" to "WiiCompiled 12-Player" on Dec 11, 2026, moving its folders and uninstall key from `WiiCompiled8P` to `WiiCompiled12P`), then the fork number (`0.9.6-8p.1` is newer than `0.9.5-8p.7`, `0.9.7-12p.1` is newer than `0.9.7-8p.9`); the
self-test "Update version order" covers this.

### What this means for the dev builds on this PC

Every build of this branch, including the dev builds in `%LOCALAPPDATA%\Programs\WiiCompiled\BuildWorkspace`, uses
`%LOCALAPPDATA%\WiiCompiled12P` once this change is merged. That folder doesn't have the dev setup's Config.toml, so a
dev build would start without `dvd_root`, controller bindings, the 8-player settings or the NAND (unlocks). Copy them
once, with every game closed:

```powershell
robocopy "$env:LOCALAPPDATA\WiiCompiled" "$env:LOCALAPPDATA\WiiCompiled12P" /E /XD Logs Cache
```

`Launcher/Bench-Race.ps1` reads logs from `WiiCompiled12P\Logs` now. If an installed 8P product is also on the PC, it
and the dev builds share `WiiCompiled12P` and its `dvd_root` points at whichever installed last; both are the same game
data, so either works.

## 3. Building the setup

```powershell
git submodule update --init
.\Launcher\Build-Installer.ps1
```

Windows PowerShell 5.1 works. It needs .NET 8 SDK and Visual Studio's C++ redistributable files (found with
`vswhere`, or pass `-VcRuntimeDirectory`). The portable tools and pinned dependencies download into
`Launcher\artifacts\` on the first run (copying them from another checkout's `Launcher\artifacts` saves the
downloads). The first run after a runtime or aurora change rebuilds `native_prebuilt` (step 0/6). Output:
`Launcher\dist\WiiCompiled12P-Setup.exe`.

On this PC several sessions share `%LOCALAPPDATA%\Programs\WiiCompiled\BuildWorkspace`. The setup build doesn't use
that folder, but it loads every core for a while, so take `BUILD_LOCK.txt` for its duration anyway (benchmarks wait
for no compiler to be running).

## 4. Test install (Dec 4, 2026)

On the user's PC, with `--silent --game <NTSC-U .wbfs> --install-dir D:\mariokart_8_player\8p-install-test\WiiCompiled12P`
(the call Wheel Wizard and the double-click path make), from `WiiCompiled12P-Setup.exe` 0.9.5-8p.1 (277 MiB).

| Check | Result |
| --- | --- |
| `Test-PayloadBoundary.ps1` | passed: no game executable, disc image, game input, generated shard or generated data in the payload; licenses and target runtimes present (17,250 files) |
| Native dependency audit, payload inventory | passed |
| A modified disc (`Mario Kart Wii (USA) (En,Fr,Es).iso` in the user's games folder, Wiimmfi-patched) | refused, as designed: `main.dol`/`StaticR.rel` don't match the pinned clean revision |
| Clean NTSC-U disc | installed: game files extracted, translated, compiled with PGO and thin LTO, published |
| Add/Remove Programs | "WiiCompiled 12-Player", 0.9.5-8p.1, link to the fork's releases |
| Shortcuts | "WiiCompiled 12-Player" on the desktop and in the Start menu, `--launch-base` from the 8P folder |
| Data | Config.toml, NAND, Cache, Logs all in `%LOCALAPPDATA%\WiiCompiled12P`; `dvd_root` = the 8P install's `GameAssets\DATA` |
| Launch through the shortcut | boots; window title "WiiCompiled 12-Player"; log "WiiCompiled 0.9.5-8p.1"; no update box (the fork had no releases yet) |
| 5-8 Players menu and a race | the user played it: works |
| Existing install (`%LOCALAPPDATA%\Programs\WiiCompiled`) | `install-state.json`, `toolkit-state.json` and `WiiCompiled-Setup.exe` byte-identical to before; its uninstall entry, shortcut and `dvd_root` unchanged |

On this 12-core PC the setup built in 7 minutes (step 0 included) and the install took a few minutes. It is a
first install's worst case to plan for: extraction, translation and a full PGO + LTO compile.

The first two attempts found three gaps between the dev build folder and what is committed. A clean checkout could
not build the game; the dev builds never noticed because their folder was hand-patched and already existed:

1. **PGO on a fresh install.** `LocalBuild.ps1` unpacks the PGO profile into `native-build\pgo`, then, finding no CMake
   cache in a new build folder, deleted the folder, profile included; the compiler then failed on the missing profile.
   It now keeps `pgo` when it clears a build folder.
2. **aurora's render-worker busy counter** (`aurora_get_render_worker_busy_ns`, used by `perf_stats.cpp`) was only
   ever applied by hand from `aurora-render-worker-busy.patch`; the link failed. Committed to the aurora fork (`3d732c9`).
3. **aurora's 8-screen buffer sizes** (16/8/16 MiB vertex/index/storage instead of 5/2/8) were likewise only applied
   by hand from `aurora-buffer-sizes.patch`: a clean build linked, but with the upstream sizes. Committed (`c7149cd`).
   Both `.patch` files in this folder are now history; the dev folder's aurora and the fork match.

To catch the next one early, GitHub builds the setup from a clean checkout on every push (section 5).

## 5. A GitHub release on the fork

`.github/workflows/package.yml`:

- **Every push to `eight-player-split-screen`** (docs-only pushes excepted) builds `WiiCompiled12P-Setup.exe` from a clean
  checkout and runs the synthetic recompilation test (no game needed). Nothing is published; the setup is kept as a
  workflow artifact. A red build means a clean checkout no longer builds: fix it before anything else lands on top.
- **A `v*` tag** does the same, checks the tag against `Launcher/Directory.Build.props`, and publishes a release with
  that one file.
- The Linux and macOS jobs only run when started by hand (`workflow_dispatch`): their builds of this week's
  Windows-only input and display code are untested.
- The toolchain and dependency downloads are cached between runs (`actions/cache`, keyed on the two Prepare scripts).

Done on Dec 4, 2026, with the user's go-ahead:

1. **History.** Checked the fork-only commits of both repositories: no game files, captures, personal paths or
   tokens. The author email was the user's personal address on all 92 of them; the history was rewritten to the
   GitHub noreply address (same files and dates; the IDs changed, e.g. `135aa20` became `228fcfd`), and both
   repositories commit with that address from now on.
2. **Both repositories are public** (`BindiJr/Wiicompiled-8player` and `BindiJr/aurora-wiicompiled`), so releases are
   downloadable and CI can check out the submodule without a token. aurora is MIT-licensed, like upstream.
3. **Actions** is allowed on the fork, default workflow permissions read-only (the release job asks for
   `contents: write` itself). The default branch is `eight-player-split-screen`.

For each release:

1. **Tags.** `v<version>` where `<version>` equals `<Version>` in `Launcher/Directory.Build.props`, e.g.
   `v0.9.5-8p.1`; the release job refuses a tag that doesn't match. The `-8p.N` suffix keeps the fork's tags apart
   from upstream's (`v0.9.5`), so a fetch of upstream tags can't publish a fork release by accident, and the upstream
   base version stays visible. Bump the `N` for each fork release; when merging a newer upstream, take its version
   and restart at `-8p.1`.
2. **Push the branch and the tag to `mine`** only (never `origin`): the release is built from the tagged commit.
3. **Code signing.** The setup isn't signed (neither is upstream's). Windows SmartScreen shows "Windows protected your
   PC" on the first run of a downloaded copy; players click "More info", then "Run anyway". The release notes should
   say so.

Wheel Wizard only knows upstream's releases, so it won't install or update the fork. The longer-term alternative is
upstreaming 8-player mode into patchzyy's project, which would make it a Wheel Wizard install like any other.
