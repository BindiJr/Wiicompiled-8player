# Audit: portability and build/dependency complexity (8-player fork)

Read-only audit, Dec 10, 2026. Repo `D:\mariokart_8_player\Wiicompiled`, branch `eight-player-split-screen`
(HEAD f6ef17a1) against upstream merge-base `f46a7bf0`; `aurora-main` (branch `wiicompiled-8player`) against
`ea13f1d`. Nothing was built or run. Each claim is marked **[V]** verified (I read the lines) or **[I]** inferred
(a conclusion from reading, not confirmed by a build).

Fork size: main repo 149 files changed under `runtime/src` + `runtime/include` (+42,893 / -991); aurora 58 files
(+7,858 / -633); 26 new `Launcher/*.ps1`/`.psm1` scripts (+4,311 lines with the modified ones). No file under
`runtime/third_party` was changed by the fork. [V]

Method for part A: every fork-added line (`git diff -U0`) was scanned for Windows APIs, x86 intrinsics and
compiler extensions, then every fork-touched file was scanned again with a preprocessor-aware pass that reports
Windows/x86 identifiers outside an `_WIN32` / x86 guard.

---

## Part A. Portability of fork-added code

### A1. Windows-only API use, by file

Summary: the fork's C++ is consistently guarded. The preprocessor-aware scan found exactly one unguarded
platform-specific construct in all fork-touched files (`draw_replay.cpp`, x86-only). Everything else is inside
`#if defined(_WIN32)` with either a working non-Windows branch or a stub. The cost is not compile breakage, it is
that several fork features silently do nothing off Windows.

| File | Windows / compiler-specific use | Guard | Non-Windows behaviour |
|---|---|---|---|
| `runtime/src/core_placement.cpp` (new, 730 lines) | `<windows.h>`, `<tlhelp32.h>`, `<intrin.h>` (:25-28); `GetProcessAffinityMask`, `GetLogicalProcessorInformationEx` (:121-128), `GetSystemCpuSetInformation` via `GetProcAddress` (:150-157), `CreateToolhelp32Snapshot`/`OpenThread` (:193-209), `SetThreadAffinityMask` (:338, :405), `SetThreadPriority` (:577), `__rdtsc` (:582, :603), `CallNtPowerInformation` via `powrprof.dll` (:555-560), `WideCharToMultiByte` (:636) | Whole file inside `#if defined(_WIN32)` (:23) | **Stub**: `void StartCorePlacement() {}` (:726-728). The call site in `main.cpp:1531-1534` is itself `_WIN32`-only. Feature absent on Linux/macOS. [V] |
| `runtime/src/perf_sampler.cpp` (new, 633 lines) | `SuspendThread`, x64 unwind walk, `CreateWaitableTimerExW`, `CreateToolhelp32Snapshot`, `DuplicateHandle` (:163-615) | `MKW_PERF_SAMPLER_SUPPORTED` = `_WIN32` and x64 (:10-14) | **Stub**: `NoteCurrentThread` no-op (:627-631). Header says "Windows only" (`perf_sampler.h:3`). [V] |
| `runtime/src/problem_report.cpp` (new, 633 lines) | `<windows.h>`, `<shlobj.h>` (:27-28); `_environ` (:41); `localtime_s` (:91); `GetCurrentProcessId` (:106); `SHGetKnownFolderPath(FOLDERID_Desktop)` (:121); `GetModuleFileNameW`, `GlobalMemoryStatusEx` (:201-212); `CreateProcessW` running `tar.exe` to zip (:269-296); `RtlGetVersion` (:433-444); `rundll32 url.dll` / `explorer /select` (:579-584) | Every use in its own `#ifdef _WIN32` | **Working branch** for env (`environ`, :21-24), time, pid, desktop (`$HOME/Desktop`, :129-137), opening the issue page (`xdg-open`, :587-588). **Missing off Windows**: the zip step (:613-617 only on Windows), the exe/RAM facts (:201-212), OS version (`WindowsVersion()` returns "" :446). `xdg-open` does not exist on macOS (should be `open`). `Redact` handles both `USERPROFILE` and `HOME` (:340-348). [V] |
| `runtime/src/glitch_recorder.cpp` (new) | `localtime_s` (:153) | `#if/#else` (:152-156) | Working branch. The `videoUsedMiB` columns (:71) come from aurora's DXGI reading and are 0 elsewhere. [V] |
| `runtime/src/env_switches.cpp` (new) | `_environ`, `_putenv_s` (:16, :249, :294) | `#if/#else` at each (:15-19, :231-235, :248-252, :293-297) | Working branch. [V] |
| `runtime/src/timebase_trace.cpp` (new) | `RtlLookupFunctionEntry` (:57-62) | `#ifdef _WIN32`, no else | Degrades: the key is the raw return address instead of the function start, so one function is logged once per call site. [V] |
| `runtime/src/main.cpp` (modified) | `SetPriorityClass` (:166-186), `timeBeginPeriod` (:193), `MessageBoxA` (:871-877), `GetModuleFileNameA` (:1121), `MiniDumpWriteDump` (:1253-1258) | All inside the existing `#if defined(_WIN32)` blocks (:126-213, :866-886, :1086-1300); calls at :1528-1534 guarded | Non-Windows keeps upstream's POSIX fault handler (:1520-1522). No priority raise, no minidump off Windows. `timeBeginPeriod` is upstream. [V] |
| `runtime/src/hle/vi.cpp` (modified) | `<windows.h>` (:35), blocks at :264, :302; `__llvm_profile_write_file` under `MKW_PGO_GENERATE` (:602-606, :866-870) | Guarded | No blocker seen. [V] |
| `runtime/src/settings_overlay.cpp` (modified) | `GetRawInputDeviceList`, `hid.dll` product string, `CreateFileW` (:1128-1210) | `#if defined(_WIN32)` (:1128, :1164) | `FindUnopenedControllers()` returns an empty list off Windows (the "controller Windows sees but SDL doesn't" warning never shows). [V] |
| `runtime/src/hle/draw_replay.cpp` (new, 1,867 lines) | `__builtin_ia32_rdtsc()` at :364, :367, :823, :826, :1392, :1561, :1674; `__builtin_bswap32` (:881) | **None** | Compiles on x86-64 Linux (clang/gcc builtin). **Does not compile on AArch64** (Linux aarch64 and Apple Silicon, both supported by upstream `runtime/CMakeLists.txt:34-45`). The only unguarded item found. [V for the lines; I for the compile failure] |
| `runtime/src/mods/hook_fingerprints.cpp` (new) | `extern "C" __attribute__((weak)) const uint8_t kData_StaticR[];` (:54), tested against `nullptr` (:84) | None | Fine on COFF (works today) and ELF. On Mach-O an undefined weak reference needs `-U _kData_StaticR` or `-undefined dynamic_lookup` at link time, so test executables that link this file without the data blob would fail to link on macOS. [I] |
| `runtime/src/perf_stats.cpp` (modified) | `__rdtsc()` (:251) | `#if defined(_WIN32)` (:250) | Has a `clock_gettime` branch for thread CPU time (:240-245). [V] |
| `runtime/include/isa/ppc_isa_float.h` (modified, +254) | SSE intrinsics in the new fast paths | `#if defined(__x86_64__)` / `#elif defined(__aarch64__)` (:696-701) | Has an ARM path. [V] |
| `aurora-main/lib/gfx/presentation.cpp` | `<dwmapi.h>`, `<dxgi1_4.h>` (:27-32); `DwmGetCompositionTimingInfo` (:323-330); DXGI `QueryVideoMemoryInfo` (:384-440) | Guarded | `poll_video_memory()` is a no-op off Windows, so the video-memory budget stays 0 (see A4). [V] |
| `aurora-main/lib/input/pad_cache.cpp` (new) | `CoInitializeEx`, `SetThreadPriority` (:26-30, :219-220, :756-760, :794-798) | Guarded | Works without them. [V] |
| `aurora-main/lib/window.cpp` | `SDL_SetWindowsMessageHook`, wndproc wrapping for `AURORA_PUMP_PROFILE` (:695-805) | Guarded | Profile shows fewer columns. [V] |
| `aurora-main/lib/render_profile.hpp` (new) | `<x86intrin.h>`, `__rdtsc` (:15-17, :77-81) | x86 guard, returns 0 otherwise | Profile reads 0 on ARM. [V] |
| `aurora-main/cmake/AuroraSDL3Patches.cmake` (+60) | Text-replace patch of SDL's `src/joystick/windows/SDL_rawinputjoystick.c` | `FATAL_ERROR` if the file or the matched text is missing | Runs against the SDL source tree whatever the host. It pins the fork to the exact SDL revision; an SDL bump that moves those lines fails configure on every platform. [V for the patch; I for "every platform"] |

No use found in fork-added lines of: named mutexes in C++ (the named mutexes are in PowerShell, see A5), registry
calls, `__declspec`, MSVC-only pragmas, `_MSC_VER`. `near`/`far` macro leakage from `windows.h` is a known
problem in this tree: `core_placement.cpp:722-724` `#undef`s them "for unity builds", and
`eight_view_mode.cpp:40-47` re-declares five settings functions by hand to avoid including `runtime_config.h`
"which pulls in windows.h and its macros". [V]

### A2. Hardcoded paths, case sensitivity

- **C++ and CMake: clean.** No drive letter, user name or `%LOCALAPPDATA%` in code other than comments
  (`eight_view_layout.cpp:10`) and the sample text in `runtime_config.h:385-388` (upstream style). Paths are built
  with `std::filesystem`. `runtime_config.h:159` sets `kApplicationDirectoryName = "WiiCompiled8P"`; the
  non-Windows data directory branch exists (`runtime_config.h:302-312`, XDG / `~/.local/share`). [V]
- **Include case: no hazards.** A script resolved every quoted `#include` in `runtime/src`, `runtime/include`,
  `runtime/tests`, `runtime/game`, `aurora-main/lib|include|tests` (1,266 files) against the on-disk names with
  exact case: 0 mismatches, 0 backslash includes. [V]
- **Scripts: machine-specific defaults in 9 of the fork's scripts.** [V]
  - `D:\mariokart_8_player\...`: `Build-Playtest.ps1:20-21`, `Merge-Branch.ps1:89` and `:114`,
    `Nightly-Pgo.ps1:25, :29-33, :92`, `Night-Timing.ps1:18`, `Test-Platform.ps1:12`.
  - `C:\mkw\...` (the second PC's layout): `Remote-Build.ps1:48-49, :70-90, :109-127`, `Remote-Check.ps1:59-81`,
    `Course-Sweep.ps1:17`.
  - `mason@Mark` and `~\.ssh\id_ed25519_testpc`: `Remote-Build.ps1:21-22`, `Remote-Check.ps1:20-21`.
  - A git identity and a commit trailer: `Merge-Branch.ps1:23-24` (the noreply address, and
    `Co-Authored-By: Claude Opus 5.5`, which is stale against the trailer sessions use now).
  - `Merge-Branch.ps1:114` copies from the literal `D:\mariokart_8_player\mkw-playtest-out` while
    `Build-Playtest.ps1:21` takes that folder as `-OutDir`: the two only agree at the default.
  - `%LOCALAPPDATA%\Programs\WiiCompiled` (the *upstream* install root, not `WiiCompiled8P`) is the root for
    Toolkit, BuildWorkspace, MergePlay, TestRuns and TestSlots in `Test-Slot.ps1:28`, `Build-Playtest.ps1:29`,
    `Build-Pgo.ps1:24`, `Train-Pgo.ps1:26`, `Nightly-Pgo.ps1:53`, `Test-Platform.ps1:11`; but
    `Remote-Build.ps1:86` looks for ccache under `Programs\WiiCompiled8P`. Two roots for the same kind of thing.
- **Linux setup identity not carried over.** The fork's `ProductIdentity.cs` (new) names the data folder
  `WiiCompiled8P` and `RuntimeConfiguration.cs:26` uses it, but `WiiCompiled.Setup.Linux/Program.cs:371-410` and
  `Models.cs:7` still keep install state under `~/.local/share/WiiCompiled/...`, the same folder an upstream
  install uses. The side-by-side rule the Windows setup has is not in place on Linux. [V for the lines; I for the
  collision]

### A3. CPU, memory and type assumptions

- **Core placement** (`core_placement.cpp`): assumes a single processor group (`:122`, returns off otherwise),
  uses only cores of the highest efficiency class (`:129-138`, so P-cores on hybrid CPUs), only cores with two
  hyper-threads (`:142`), and needs at least 5 of them (`:171`, `kMaxHot + 1`). Outside that it turns itself off
  with a log line (`:693-697`). Bit masks are 64-bit (`:161`, `:612`). The diagnostic at `:562` steps `cpu += 2`
  ("one of each core's two"), which assumes logical CPUs are numbered in SMT pairs; that is only in the log line.
  It finds its threads by name (`:48-49`: "GX worker", "Aurora FIFO processor", "Aurora render worker",
  "Main thread"), a string coupling to aurora's thread names with no compile-time link. Tuned and measured on one
  CPU (Ryzen 9 5900X, comments at `:81`, `:97`). [V]
- **Thread counts**: no fork-added `hardware_concurrency` logic in the runtime; aurora's uses
  (`pipeline_cache.cpp:1228, :1264`, `frame_interpolation.cpp:105`) clamp sensibly. [V]
- **Guest memory**: the fork doubled MEM2 from 128 to 256 MiB (`guest_abi/memory.h:15`) and widened one check in
  `memory.cpp` to `0xA0000000`. Fork-added code still hardcodes the old 64 MiB end `0x94000000` in four places:
  `hle/gx/gx_bloom.cpp:79` and `:211`, `hle/pipeline_popin_log.cpp:25`, `hle/split_screen_experiment.cpp:471`,
  although `mkw/guest_types.h:60-66` has the one `IsGuestPointer` meant to replace such copies. A guest object
  allocated above `0x94000000` fails those four checks. [V for the lines; I for the consequence]
- **Page size**: `race_determinism.cpp:431, :549` use `kPage = 4096` only as a compare granularity for memory
  diffs, not as the OS page size. Not a hazard. [V]
- **AVX2 / x86-64-v3**: the baseline is upstream's (`RuntimeLibrary.cmake:18-20`, `MKW_X86_CPU_PROFILE` default
  `v3`, startup check in `host_cpu_baseline.cpp`). The fork adds no new ISA requirement. `Build-Pgo.ps1:51` and
  `Train-Pgo.ps1:66` hardcode `-DMKW_X86_CPU_PROFILE=v3`, and the committed profile
  `runtime/pgo/mkwii-ntsc-u.profdata.gz` is for one region's translation only (LocalBuild falls back to no PGO for
  other discs, `LocalBuild.ps1:578-579`). [V]
- **x86-only without an ARM path**: `draw_replay.cpp` rdtsc (A1). Everything else is guarded. [V]
- **Type punning / unaligned access**: one `*reinterpret_cast<const DWORD64*>` in `perf_sampler.cpp:207`
  (Windows x64 stack walk, by nature). The fork's guest access goes through `Memory::Read*/Write*` and
  `guest_types.h` accessors. No new endianness helper; `draw_replay.cpp:881` uses `__builtin_bswap32` instead of
  the existing `isa/big_endian.h` helpers. [V]
- **Signed overflow / UB**: not surveyed line by line; note that the runtime compiles with `-ffast-math -w`
  (`RuntimeLibrary.cmake:38`, upstream), so the compiler reports nothing about fork code. [V for the flag]

### A4. GPU, driver and backend assumptions

- **Video memory budget is DXGI-only.** `aurora-main/lib/gfx/presentation.cpp:384-440` reads it from
  `IDXGIAdapter3::QueryVideoMemoryInfo`; `lib/gfx/frame.cpp:523-534` then gives uniform staging memory back only
  when usage is over 90% of that budget. Off Windows the budget is 0, `overNinety` is false (`budget != 0`), and
  the range never shrinks (except with `AURORA_UNIFORM_SHRINK=1`). On macOS (unified memory) or Linux that is a
  behaviour difference nobody has tested. [V for the code; I for the effect]
- **Bug-report text assumes D3D12 wording**: `problem_report.cpp:460-470` parses aurora's "Driver: D3D12 driver
  version" line; harmless elsewhere (the string is just passed through). [V]
- **Shipped pipeline cache**: `runtime/assets/pipeline/initial_pipeline_cache.db` grew from 4.6 MB to 9.0 MB in
  the fork (binary in git). It was generated on the Windows/D3D12 development machine; whether its entries are
  useful on Vulkan/Metal is unknown. [V for the size; I for the rest]
- No vendor-ID or driver-version branches were added by the fork. [V, by scan of added lines]

### A5. Build and test scripts

Upstream has shell twins for the build path only: `local-build.sh`, `build-cache.sh`, `build-appimage.sh`,
`Prepare-NativePrebuilt.sh`, `prepare-portable-tools.sh`, `local-build-macos.command`, plus two `.sh` self-tests.
The fork changed none of them (`git diff --stat` over `Launcher/*.sh`, `*.command`, `macos/`,
`WiiCompiled.Setup.Linux` is empty). [V]

Fork-added scripts, none with a `.sh` equivalent:

| Script | Purpose | Needed to build? | Needed to test? |
|---|---|---|---|
| `LocalBuild.ps1` (modified, +288) | Build; fork added `-Dev`/`-Release`, PGO, thin LTO, ccache, translator-from-source | **Yes on Windows.** `local-build.sh` builds without PGO/LTO/ccache (doc 30 line 39 says so) | - |
| `Build-Playtest.ps1` | Snapshot + build + copy to MergePlay | Convenience (robocopy, `cmd /c`) | - |
| `Merge-Branch.ps1` | Merge + build + check + MergePlay | Workflow | - |
| `Build-Pgo.ps1`, `Train-Pgo.ps1`, `Nightly-Pgo.ps1` | PGO cycle / refresh the committed profile | Only to refresh the profile | - |
| `Remote-Build.ps1`, `Remote-Check.ps1` | Second PC over SSH | Convenience | Convenience |
| `Test-Slot.ps1` | Shared library: slots, test copies, game start/stop | - | **Yes**: every game check dot-sources it |
| `Pre-Playtest-Check.ps1` | The game check set (M8, B8, M12, ...) | - | **Yes**: this is the fork's functional test suite |
| `Test-ControllerRules`, `Test-CoinMatrix`, `Test-SimDiff`, `Test-StaleView`, `Test-SimpleControls`, `Test-TriggerStop`, `Visual-Check` | Named game checks | - | Yes, per feature |
| `Test-Platform.ps1` | Host unit tests locally | - | Yes (thin wrapper over cmake/ctest; the same three commands work in a shell) |
| `Bench-Race`, `Bench-Guard`, `BenchGuard.psm1`, `Perf-Guard`, `Night-Timing`, `Course-Sweep`, `Capture-ItemHud` | Timing and captures | - | Performance work only |
| `Scan-LocalCount.py` | Source scan | - | Portable already |

So the build can be done on Linux with upstream's `local-build.sh`, but **the fork's whole game-level test suite
is PowerShell on Windows**: `Test-Slot.ps1` is built on `Global\` named mutexes (`:36-38`), `Get-Process
WiiCompiled`, `%LOCALAPPDATA%`, and robocopy-style copies. There is no way to run M8/B8/M12 on Linux today. [V]

Local state the scripts assume:

- Toolkit at `%LOCALAPPDATA%\Programs\WiiCompiled\Toolkit` (llvm-mingw with `clang-22.exe`, CMake, Ninja,
  Translator): `Build-Pgo.ps1:36-41`, `Train-Pgo.ps1:48-52`, `Test-Platform.ps1:11`, `LocalBuild.ps1:313`. A
  second toolkit copy `D:\mariokart_8_player\mkw-merge-toolkit` through `$env:COMBINED_TOOLKIT`
  (`Merge-Branch.ps1:89`, `Build-Playtest.ps1:35`).
- ccache at one of four places (`LocalBuild.ps1:295-298`), store beside the exe, 40 GB cap (`:321`).
- A build workspace seeded by the installer (`Assets`, `Dependencies`, `generated`, `projects`), which
  `Build-Playtest.ps1` only refreshes (`:69-76`); `Nightly-Pgo.ps1:92` copies Assets from `mkw-merge-ws`.
- Data files from an installed `Experiment` or `Base` folder (`Train-Pgo.ps1:90-97`), shader cache from
  `MergePlay` (`-ShaderCacheFrom` default in six scripts).
- A second PC reachable as `mason@Mark` with an SSH key, a clone at `C:\mkw\Wiicompiled`, a workspace `C:\mkw\ws`,
  a toolkit `C:\mkw\toolkit`, and two scheduled tasks `MkwCheck1`/`MkwCheck2` in a logged-in desktop session
  (`Remote-Check.ps1:62-81`, `Remote-Build.ps1:113-127`).

Documented? Partly. `docs/8-player/40-backlog.md` mentions ccache, `C:\mkw`, the nightly PGO and Test-Slot.
**Not in the repo at all** (grep over `docs`, `README.md`, `CONTRIBUTING.md`, `AGENTS.md`, `CLAUDE.md`):
`MkwCheck` (the scheduled tasks; no script registers them either), `COMBINED_TOOLKIT` / `mkw-merge-toolkit`,
`id_ed25519_testpc`. `Remote-Check.ps1:1` points to "doc 75 / memory second-pc-mark" for the second PC, but doc 75
is `75-vtx-shadow-459-study.md`; the setup lives only in a session's private memory. A new machine (or a new
contributor) cannot reproduce the second PC from the repository. [V]

### A6. Would the branch build on Linux? Does CI cover it?

Blockers and risks identified by reading (nothing was built):

1. **AArch64 only: `draw_replay.cpp` uses `__builtin_ia32_rdtsc` unguarded** (7 sites, A1). Blocks Linux aarch64
   and Apple Silicon; x86-64 Linux is unaffected. Fix is a 5-line helper like `aurora-main/lib/render_profile.hpp:76-82`.
   [V lines / I failure]
2. **The fork's new unit test needs the aurora submodule in the "dependency-free" configuration.**
   `PlatformTests.cmake:258-276` builds `mkw_gx_vtx_shadow_tests` unconditionally, from `gx_vtx_shadow.cpp` and
   `gx_dl.cpp`, which include `gx_internal.h`, which includes `<dolphin/gx/*.h>` and `<aurora/aurora.h>`
   (`gx_internal.h:13-27, :52`) from `aurora-main/include` (`PlatformTests.cmake:269`). The fork's own Windows job
   checks out submodules (`branch-checks.yml:33`), but upstream's Linux/macOS job does not
   (`build.yml:59-61`, no `submodules:`). On a pull request that job would fail to compile this test.
   [V for the files; I for the failure]
3. **macOS: weak undefined `kData_StaticR`** (`hook_fingerprints.cpp:54`) may not link in targets without the data
   blob. [I]
4. **Missing-include risk.** The fork has only ever been compiled with llvm-mingw + libc++ and with
   `windows.h` in most unity groups; libstdc++ on Linux is stricter about transitive includes. With 45 new `.cpp`
   files and `-w`, some "works because another header pulled it in" cases are likely. [I]
5. **No PGO / thin LTO on Linux.** They are injected by `LocalBuild.ps1:599-636` through `CMAKE_CXX_FLAGS`, not
   by CMake, so `local-build.sh` produces a slower build of the same code. Not a blocker. [V]
6. **Prebuilt aurora.** `local-build.sh:529-530` can take a prebuilt aurora package; an upstream package would
   not contain the fork's aurora changes. The fingerprint check should reject it (`RuntimeLibrary.cmake:139-178`
   does this for the runtime archive); I did not trace the aurora side to the end. [I]
7. **Features that silently do nothing**: core placement, perf sampler, process priority, minidumps, report zip,
   unopened-controller warning, video-memory budget (A1, A4). Not build blockers; they are the list of what a
   Linux port would be missing.

CI:

- `branch-checks.yml` (fork, new): on pushes to `eight-player-split-screen`, **Windows only**: host-platform
  unit tests and the translator tests (`:26-88`). [V]
- `package.yml` (modified): on those pushes builds only the Windows installer; the fork added
  `if: github.event_name == 'workflow_dispatch'` to the Linux AppImage and macOS jobs (`:46`, `:122`) and dropped
  them from the release job's `needs` and asset list. The file says why: "the fork's input and display code has
  only been tested on Windows". [V]
- `build.yml` (upstream, unchanged) has the Linux/macOS platform tests (`:50-75`) and a macOS arm64 job, but
  triggers only on pushes to `main` and on pull requests (`:3-7`). The fork works by direct merges to its branch.
  **So nothing builds or tests the fork branch on Linux or macOS**, not even the dependency-free unit tests. [V]
- The submodule URL is `BindiJr/aurora-wiicompiled` (`.gitmodules`), noted in project memory as private; CI
  checks it out with `persist-credentials: false`. If it is private, `branch-checks.yml` and `package.yml` depend
  on a token I did not find in the workflow. [I, not checked against GitHub]

---

## Part B. Build and dependency complexity

### B7. CMake

Fork-added options and definitions (all in the main repo; aurora's CMake change is three source-list lines in
`aurora_core.cmake`/`aurora_gx.cmake` plus the SDL patch):

| Name | Where | Value in practice |
|---|---|---|
| `MKW_STAMP_SOURCE` (cache path) | `CMakeLists.txt:78`, `cmake/BuildStamp.cmake` | Default; redirected by a `build-stamp-source.txt` file in copied workspaces |
| `MKW_HAS_BUILD_STAMP=1` | `PublicProducts.cmake:128-129`, on `setup_version.cpp` only | Set whenever `MKW_SETUP_VERSION` is empty, i.e. every dev build. `local-build.sh:504` always passes `MKW_SETUP_VERSION`, so Linux builds never get the stamp |
| `MKW_TRANSLATED_PGO_GENERATE` (option) | `PublicProducts.cmake:45` | ON only in `Build-Pgo.ps1:52` / `Train-Pgo.ps1:67` |
| `MKW_TRANSLATED_PGO_USE` (cache file) | `PublicProducts.cmake:46` | **Always empty in normal builds**: `LocalBuild.ps1:631` passes `-DMKW_TRANSLATED_PGO_USE=` and puts the profile into `CMAKE_CXX_FLAGS` instead. Only `Build-Pgo.ps1:75` (kept "for experiments") sets it |
| `MKW_PGO_GENERATE=1` | `PublicProducts.cmake:100-101` on `mkw_runtime_common` | Only when the runtime is compiled from source; not applied with the prebuilt runtime archive (`:92-96`), where `vi.cpp`'s periodic profile dump would be missing |
| `MKW_FLOAT_FAST_PATHS` | `ppc_isa_float.h:221-222`, default 1 | **No build script or CMake file ever sets it**: always 1. A kill switch reachable only by hand-editing a command line (the two tests that exercise `=0` are not registered, see B11) |
| `MKW_PERF_SAMPLER_SUPPORTED` | `perf_sampler.cpp:10-12` | Derived, fine |

Findings:

- **Two PGO mechanisms.** CMake's per-target `MKW_TRANSLATED_PGO_USE` (translated shards only) and
  `LocalBuild.ps1`'s global `CMAKE_C/CXX_FLAGS` (everything, including aurora and third-party code built in the
  tree). The comment at `LocalBuild.ps1:626-630` records that using both broke ccache. The CMake option is now
  dead weight outside `Build-Pgo.ps1`. Because the real mechanism lives in a PowerShell script, CMake alone (and
  therefore Linux/macOS, IDEs, CI's platform job) cannot reproduce the shipped build. [V]
- **Sources are globbed**: `file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS "src/*.cpp")` (`CMakeLists.txt:359`,
  upstream). That is why the fork added 45 `.cpp` files without touching a source list. Side effect: study and
  probe code is always compiled into the shipped product: `hle/draw_replay_study.cpp` (505 lines),
  `hle/lod_study.cpp` (422), `hle/kart_flags_probe.cpp` (104), `hle/split_screen_experiment.cpp` (590),
  `hle/pipeline_popin_log.cpp`, `timebase_trace.cpp`, `perf_sampler.cpp` (633). There is no "diagnostics off"
  build. [V]
- **Unity build** (`RuntimeLibrary.cmake:109-127`, upstream): groups `gx_bridge`, `network_ios`, `guest_system`,
  `diagnostics`, and 8 buckets chosen by a hash of the file name. Fork files land in arbitrary buckets, so which
  files share a translation unit (and each other's macros and anonymous-namespace names) changes whenever a file
  is added or renamed. The two workarounds already in the tree (`core_placement.cpp:722-724`,
  `eight_view_mode.cpp:40-47`) are symptoms. Unity + `windows.h` in a 1,652-line config header is the root. [V]
- **PCH** (`include/mkw_pch.h`): `ppc_runtime.h`, `abi_bridge.h`, `memory.h`. The fork changed three headers
  under it: `guest_abi/memory.h`, `guest_abi/memory_access.h` (+35), `isa/ppc_isa_float.h` (+254). A change to any
  of them rebuilds the PCH, all 118 of 140 runtime `.cpp` files that reach them, and every translated shard. [V
  for the counts; I that shards include them, from the header comment "common headers used by generated
  functions"]
- **Translated shards** (upstream design, `PublicProducts.cmake:40-90, :160-200`): the translator writes
  `generated/build_shards/shards.cmake`; CMake includes that one manifest; shards compile with
  `-O2 -fno-slp-vectorize -mllvm -hot-cold-split=true -w` plus the PPC FP options, in a Ninja job pool sized from
  RAM by `LocalBuild.ps1:271-275`. The fork changed the translator's code generator (9 files, +557) and the
  runtime headers the generated code calls, so translator and runtime must be built from the same commit;
  `LocalBuild.ps1` (fork) now publishes the translator from source keyed by a source hash, and `local-build.sh`
  also builds it from source (`:291-294`). Consistent. [V]
- **Inconsistent flags between product and tests**: the product compiles `gx_dl.cpp`/`gx_vtx_shadow.cpp` with
  `-O3 -ffast-math -march=x86-64-v3` in a unity group with a PCH (`RuntimeLibrary.cmake:38-47`);
  `mkw_gx_vtx_shadow_tests` compiles the same files with default flags, no unity, a stand-in `xxhash.h` (FNV-1a
  instead of XXH3) and a stand-in `aurora_events.h` (`PlatformTests.cmake:258-276`,
  `tests/gx_vtx_shadow_support/`). The test proves the logic, not the shipped object code. Tests use
  `TARGET_PC=1` and `AURORA`; the runtime target defines bare `TARGET_PC`. [V]
- **Tests are off in the developer loop**: `LocalBuild.ps1:640` passes `-DMKW_BUILD_PLATFORM_TESTS=OFF`. Unit
  tests only build through `Test-Platform.ps1` or CI. [V]
- **`-w`** on the runtime and translated code (`RuntimeLibrary.cmake:38`, `PublicProducts.cmake:57`, upstream):
  43k lines of fork code have never been compiled with warnings on. [V]
- `BuildStamp.cmake` runs `git rev-parse` and `git status` on every build (custom target, `PublicProducts.cmake:118-124`);
  it rewrites the header only on change. Cheap, but one more thing that needs git on the build machine and reads
  a path outside the workspace. [V]

### B8. Header coupling

Counts are from an include graph of `runtime/src`, `runtime/include`, `runtime/game` (140 `.cpp`, 161 headers):
"reach" = `.cpp` files that include the header directly or through other headers.

| # | Fork-touched header | Reach (.cpp) | Direct includers | Fork change | A change forces |
|---|---|---|---|---|---|
| 1 | `include/guest_abi/memory.h` | 118 | 5 | 1 line (MEM2 size) | PCH + nearly everything + all shards |
| 2 | `include/isa/ppc_isa_float.h` (1,453 lines) | 118 | 4 | +254 | same |
| 3 | `include/guest_abi/memory_access.h` (832) | 118 | 2 | +35 | same |
| 4 | `include/guest_abi/guest_versions.inc` | 92 | 1 | 2 lines | 92 files |
| 5 | `include/system_bridge.h` | 85 | 13 | +7 | 85 files |
| 6 | `include/guest_abi/dispatch.h` (719) | 78 | 2 | +64 | 78 files |
| 7 | `include/runtime_config.h` (1,652) | 50 | 27 | +444 | 50 files, incl. every GX file |
| 8 | `include/env_switches.h` (37, new) | 37 | 37 | new | 37 files (small, stable API) |
| 9 | `src/hle/mkw/guest_addresses.h` (214, new) | 34 | 18 | new | 34 files |
| 10 | `include/perf_stats.h` | 32 | 9 | +11 | 32 files |
| 11 | `include/gx_worker.h` / `gx_record.h` (new, 266) | 29 | 10 / 7 | +71 / new | 29 files |
| 12 | `include/aurora_events.h` | 24 | 6 | +34 | 24 files |
| 13 | `src/hle/mkw/guest_types.h` (1,316, new) | 13 | 13 | new | 13 files, see below |

**`runtime/include/runtime_config.h`** (now 1,652 lines; the fork added 444, about 37%):

- Header-only: 179 `inline` definitions, the TOML reader and writer, path logic, 59 setters. It includes
  `<toml.hpp>`, `<fstream>`, `<iostream>`, `<sstream>`, `<filesystem>`, `<map>`, `<mutex>` and, on Windows,
  `<windows.h>` + `<shlobj.h>` (`:3-36`). Every one of the 50 files that reach it parses all of that. [V]
- It reaches the whole GX layer by accident: `aurora_events.h:6` includes it, and `gx_internal.h:8` includes
  `aurora_events.h`. So adding one F10 option recompiles all of `hle/gx/*`. This chain is upstream's; the fork
  added to both ends (more options, more GX files). [V]
- Fork-added option logic lives in the header as inline functions that call `std::getenv` on each call
  (`NightRacerLighting` `:1386-1390`, `BloomRacerMask` `:1407-1409`) and mix saved settings, old-config mapping
  and test overrides (`GlowOverride` `:1343-1358`). That is behaviour, not declarations; it belongs in a `.cpp`.
  It also bypasses the fork's own `EnvSwitches::Get` (207 uses elsewhere, 28 raw `getenv` calls left). [V]
- The cost is visible in the code: `eight_view_mode.cpp:40-47` declares
  `EightPlayerSettingSpectatorScreens()` and four more by hand "because this file doesn't include
  runtime_config.h, which pulls in windows.h and its macros", with the real bodies in
  `split_screen_experiment.cpp`. [V]
- Easy wins, in order: (1) split into `runtime_config_fwd.h` (the `RuntimeUserConfig` struct at `:38-140` and
  plain getter declarations, no toml, no windows.h) and `runtime_config.cpp` (file I/O, setters, toml); (2) stop
  including it from `aurora_events.h`, which needs only a few getters; (3) move the fork's preset logic (glow,
  night lighting, racer mask) into a small `video_presets.cpp`. Step 2 alone takes the GX layer out of the
  rebuild set. [I]

**`runtime/src/hle/mkw/guest_types.h`** (1,316 lines, 64 struct/class views, new):

- Light on includes (`guest_region.h`, `guest_addresses.h`, `memory.h`, `<stdexcept>`, `<string>`,
  `<type_traits>`; `:29-37`). No platform headers. As a header it is well behaved. [V]
- It has 13 direct includers, but two of them are the giants: `eight_view_mode.cpp` includes 24 `.part.h` files
  and `eight_view_menu.cpp` 11, together 20,493 lines of part files (largest `detail_culling.part.h`, 2,545
  lines). The parts are not headers; they are one translation unit cut into files. Any edit to any part, or to
  `guest_types.h`, recompiles the whole of that unit (and, with unity on, its bucket-mates). This is the fork's
  real build-time hot spot, and it is also why two workers cannot build-test changes to different parts
  independently. [V for the structure; I for the timing]
- `guest_types.h` mixes every subsystem's views (race, items, audio, UI pages, cameras) in one file; a new field
  for the HUD recompiles audio and input users. Splitting by its existing sections (`page`, `audio`, kart,
  race) would be mechanical. `<stdexcept>` and `<string>` look unneeded for a header whose accessors are
  `noexcept` one-liners (`:44-51`). [I]

**Hand-written prototypes instead of headers.** 128 free-function prototypes are declared locally inside `.cpp`
files in `runtime/src` (top: `eight_view_picks.cpp` 19, `eight_view_menu.cpp` 15, `settings_overlay.cpp` 11,
`input/pad.cpp` 10, `vi.cpp` 9). 29 function names are declared in more than one file, 21 of them in two or more
`.cpp`/`.part.h` files, for example `EightViewMenuPlayers` in four (`eight_view_cpu_picks.cpp:42`,
`eight_view_menu.cpp:34`, `eight_view_mode.cpp:64`, `eight_view_picks.cpp:42`) and
`EightViewPicksRoundActive` four times across three part files. A signature change compiles cleanly and fails at
link time, or worse links with a mismatched signature when only the return type differs. One
`eight_view_api.h` would remove most of them. [V]

### B9. Third-party

- `runtime/third_party` (429 files, all upstream, untouched by the fork): `cryptopp` 408 files, `libco` 14,
  `pugixml` 4, `toml11` 3. [V]
- Runtime also fetches mbedTLS (`CMakeLists.txt:186-187`, pinned in `cmake/MbedTLSPin.cmake`). Two crypto
  libraries (Crypto++ and mbedTLS) is upstream's choice; Crypto++ is built with `CRYPTOPP_DISABLE_ASM`
  (`CMakeLists.txt:118`). Not fork-made, but 95% of the vendored file count. [V]
- Aurora's dependencies (`aurora-main/extern/CMakeLists.txt`, `cmake/*Provider.cmake`, all upstream pins): Dawn,
  SDL3, abseil 20240722, xxHash 0.8.4, fmt 12.1.0, zlib-ng 2.3.3, libpng 1.6.58, FreeType 2.14.3, SQLite 3.51.3,
  zstd 1.5.7, Dear ImGui 1.91.9b-docking, libusb, nod, Tracy 0.14.1, RmlUi (off). No library is vendored in both
  runtime and aurora. [V]
- **Fork additions**: no new library. Three things touch the dependency surface:
  1. The SDL source patch (`aurora-main/cmake/AuroraSDL3Patches.cmake`, +60): a text-replace against a pinned
     SDL revision, hard-failing if the text moved. Any prebuilt SDL (the Windows flags use
     `AURORA_SDL3_PROVIDER=vendor`, `NativeBuildFlags.ps1:217`) must be built from the patched tree, or the fix is
     silently absent. [V patch / I risk]
  2. A second, fake xxHash: `runtime/tests/gx_vtx_shadow_support/xxhash.h` defines `XXH3_64bits` as FNV-1a for
     one test. A deliberate stand-in, but tests that compare digests against product-made data would disagree.
     [V]
  3. Runtime DLL loading by name at run time instead of linking: `dxgi.dll`, `dwmapi.dll` (aurora
     `presentation.cpp:326, :390`), `powrprof.dll`, `kernel32` CPU-set functions (`core_placement.cpp:150-157,
     :555`), `hid.dll` (`settings_overlay.cpp:1130+`). Keeps the link line unchanged; also means these never show
     up in `Test-NativeDependencies.ps1`. [V]
- Binary files in git added or grown by the fork: `runtime/pgo/mkwii-ntsc-u.profdata.gz` (each retrain adds
  about 2.4 MB of history, `Train-Pgo.ps1:12`) and `initial_pipeline_cache.db` (+4.4 MB). [V]

### B10. Launcher script duplication

There **is** shared code, three pieces:

- `NativeBuildFlags.ps1` (upstream, dot-sourced by 7 scripts): configure arguments, fingerprints.
- `Test-Slot.ps1` (fork, dot-sourced by 8): slots, `New-TestCopy`, `Start-TestGame`, `Stop-TestGame`,
  clean environment, run-folder lookup.
- `BenchGuard.psm1` (fork, imported by 2).

What is still copied:

1. **Game launch + environment save/restore outside Test-Slot**: `Bench-Race.ps1`, `Test-SimpleControls.ps1`,
   `Test-TriggerStop.ps1`, `Train-Pgo.ps1`, `Build-Pgo.ps1` each have their own `Start-Process` /
   `SetEnvironmentVariable` / `Stop-Process` loop. `Train-Pgo.ps1:119-131` and `Build-Pgo.ps1:133-142` are the
   same nine lines. These games are "foreign" to the slot system, so by CLAUDE.md's rule they make every other
   check wait, and they do not get the clean `MKW_*` environment that `Start-TestGame` gives. [V]
2. **`Build-Pgo.ps1` and `Train-Pgo.ps1` are two copies of one pipeline** (instrumented configure, training
   races, `llvm-profdata merge`). They have already drifted: Train adds the playtest switches
   (`AURORA_GEOMETRY_REUSE`, `MKW_GX_DL_DIGEST`, `MKW_DRAW_REPLAY`, `MKW_CORE_PLACEMENT=flat`, `Train-Pgo.ps1:106`)
   and Build does not (`:124`). Build-Pgo's own header says it "remains for experiments". [V]
3. **The playtest switch set is written three times**: `Merge-Branch.ps1:95`, `Train-Pgo.ps1:106`, and the
   launcher `.cmd` the comment there refers to. A fourth default-on switch has to be added in each. [V]
4. **Second-PC job block**: `Remote-Check.ps1:59-81` and `Remote-Build.ps1:109-127` are the same slot/job/wait
   script (the comment at `Remote-Build.ps1:101` says "same as Remote-Check.ps1"); `function Remote` is defined
   in both with different transports (`-EncodedCommand` vs a copied file, because of the 8,000-character limit
   found later). [V]
5. **Toolkit and root paths** rebuilt by hand in `Build-Pgo`, `Train-Pgo`, `Build-Playtest`, `Nightly-Pgo`,
   `Test-Platform`, `Remote-Build` (A2). [V]
6. **Log lookup**: `Test-Slot.ps1` has `Find-TestRunFolder`; `Test-SimpleControls.ps1:194` (`Find-RunFolder`),
   `Test-TriggerStop.ps1:53`, `Bench-Race.ps1:62` build their own lists of log roots (and disagree on whether
   `WiiCompiled\Logs` is one of them). [V]
7. **Small helpers**: `Get-Median` in `Bench-Race.ps1` and `Perf-Guard.ps1`; "wait until nobody plays from this
   folder" in `Build-Playtest.ps1:116-120` and `Merge-Branch.ps1:113`; `-ShaderCacheFrom` default repeated in six
   scripts. [V]
8. **Fast-path build logic lives only in `Build-Playtest.ps1:85-109`** (hook-list comparison to decide ninja vs
   full build). `Remote-Build.ps1` always runs a full `LocalBuild`. The rule "a new dispatch hook needs a full
   build" is therefore encoded once in a script and once in people's memory. [V]

What should move into a module (suggest one `Launcher/MkwDev.psm1`, or grow `Test-Slot.ps1`):

- `Get-MkwDevPaths` (install root, toolkit, workspace, play folder, second-PC root) reading one small settings
  file (per machine, untracked) instead of literals: removes every `D:\` and `C:\mkw` literal.
- `Get-PlaytestSwitches` (the default-on switch set).
- `Invoke-TrainingRaces` (used by Train-Pgo; delete Build-Pgo or make it call Train-Pgo).
- `Invoke-RemoteJob` (the MkwCheck slot block).
- `Start-TestGame` adoption in the five scripts of item 1 (with `-Kind Timing` for benches).
- `Wait-FolderNotInUse`, `Get-Median`, `Find-TestRunFolder` (already there; delete the copies).

### B11. Tests

- **`runtime/tests`** (upstream framework: plain executables + `ctest`, registered in
  `cmake/PlatformTests.cmake`, 43 `add_test` entries). Covers host-platform contracts: fibers/contexts, host
  files, NAND paths/saves/settings, runtime config parse and I/O, PPC float/CR/paired-single semantics, AX mix
  kernels, GX worker/FIFO/display-list cache/texture binding/copies, pad triggers, motion trick, network receive,
  U8 archives, system bridge, Discord protocol, controller mapping rules. Run by: CI `build.yml` (Linux, macOS
  x2; main and PRs only), `recomp-test.yml`, the fork's `branch-checks.yml` (Windows), and locally
  `Launcher/Test-Platform.ps1`. [V]
- **`translator/tests`** (xUnit, 110 files, about 770 `[Fact]`/`[Theory]` methods): code generation shapes,
  register residency, known-single FPR, fused loads, native index. Run by `dotnet test` in `build.yml` and
  `branch-checks.yml`. The fork added `IndirectCallCacheCodeGenTests.cs`, `ShadowSinglesTestScope.cs` and
  extended `KnownSingleFprCodeGenTests.cs` (+167) for its own generator changes. Good coverage of the riskiest
  fork change (float emulation). [V]
- **Fork unit tests in the runtime**:
  - `region_address_tests.cpp` (335 lines, registered `PlatformTests.cmake:148-152`): every hook address converts
    to NTSC-U/NTSC-J and is a function start; raw region-specific literals are flagged. Valuable and cheap. [V]
  - `hook_fingerprint_tests.cpp` (188, registered `:155-168`): fingerprints, `MKW_MODS_DIR`, env switches. [V]
  - `gx_vtx_shadow_tests.cpp` (rewritten, +1,060/-475, registered `:258-276`): vertex-state shadow and
    display-list cache. [V]
  - `runtime_config_tests.cpp` (+17). [V]
  - **`ppc_float_fast_path_tests.cpp` (208) and `ppc_float_shadow_single_tests.cpp` (335) are not registered
    anywhere.** The file header says so: "Not registered in PlatformTests.cmake (outside the float-emu task's
    files); build and run by hand" (`ppc_float_fast_path_tests.cpp:15-18`). They are the bit-for-bit proof for
    the fork's change to how every translated float load/store behaves, and nothing runs them: not CI, not
    `Test-Platform.ps1`. Their exhaustive 2^32 sweep is long, but a reduced registered variant would keep the
    proof alive. [V]
  - `guest_types_check.cpp` (238 lines, 26 `static_assert`s) is compiled into the runtime: compile-time layout
    checks for the typed views. [V]
- **No unit tests** for the 8-view code itself (`eight_view_*`, 20k lines of parts), `simple_controls`,
  `trigger_feel`, `pad_health`, `core_placement`, `problem_report`, `glitch_recorder`, `draw_replay`,
  `race_determinism`, `gx_bloom`, `update_notice`, `frame_capture`: a grep of `runtime/tests` for those names
  finds only one stub file. Their testing is the PowerShell game checks (`Pre-Playtest-Check.ps1` cases M8, B8,
  M12, ...; `Test-ControllerRules`, `Test-CoinMatrix`, `Test-SimDiff`, `Visual-Check`), which need a game disc,
  a GPU, Windows, and 45-180 s per case (`Pre-Playtest-Check.ps1:55`), and which no CI runs. Pure-logic pieces
  that could be unit-tested without a game: `eight_view_layout.cpp` (screen rectangles for 5-12 players),
  the HUD layout solver, `simple_controls` mapping, `trigger_feel` curves, the pad-assignment rules,
  `problem_report`'s `Redact` and URL builder, `env_switches` tiers (partly covered). [V for the absence; I for
  the candidates]
- `WiiCompiled.Setup.Windows/SelfTests.cs` (modified) holds the installer's self-tests, run by the setup exe.
  [V]

---

## Ranked findings (benefit / risk)

1. **No CI for the fork on Linux/macOS, and the fork disabled the Linux/macOS package jobs** (A6). Cheapest high
   value fix: add `ubuntu-24.04` (and one macOS) to `branch-checks.yml`'s platform-test job with submodules
   checked out. It builds no game, needs no disc, and would catch items 2-4 below for free. Low risk.
2. **`draw_replay.cpp` rdtsc unguarded**: the one compile blocker found for AArch64 (Linux arm64, Apple Silicon).
   Five-line fix. Low risk.
3. **`mkw_gx_vtx_shadow_tests` needs the aurora submodule in the "dependency-free" test configuration**; upstream's
   PR job does not check it out. Either guard the test on `EXISTS aurora-main/include` or check out submodules.
   Low risk.
4. **Two float-emulation proof tests are not registered** (`ppc_float_fast_path_tests.cpp`,
   `ppc_float_shadow_single_tests.cpp`). Register a reduced sweep. Low risk, protects the fork's most delicate
   change.
5. **`runtime_config.h` (1,652 lines, toml + windows.h, header-only) reaches 50 of 140 files, including all of GX
   through `aurora_events.h`**; workarounds already exist in the tree. Removing the include from
   `aurora_events.h` is the small first step; the split into declarations + `.cpp` is the real one. Medium risk
   (shared file; one owner, alone, after a merge).
6. **`eight_view_mode.cpp` / `eight_view_menu.cpp` are two translation units of 20k lines of `.part.h`**, with 128
   hand-written prototypes around them (21 names declared in two or more files). An `eight_view_api.h` is low
   risk and removes link-time surprises; turning parts into real `.cpp` files is larger and should wait for a
   quiet round.
7. **PGO/LTO/ccache live in `LocalBuild.ps1`, not CMake; two PGO mechanisms; `Build-Pgo.ps1` is a drifted copy
   of `Train-Pgo.ps1`.** Delete or reduce `Build-Pgo.ps1`; move the flag assembly into a CMake option so any
   platform can make the shipped build. Medium benefit, low-medium risk.
8. **Machine-specific literals in 9 scripts and an undocumented second PC** (`D:\mariokart_8_player`, `C:\mkw`,
   `mason@Mark`, `MkwCheck1/2` tasks that no script creates, stale "doc 75" pointer). One per-machine settings
   file plus a setup doc. Low risk.
9. **Five scripts start games outside `Test-Slot.ps1`** (Bench-Race, Test-SimpleControls, Test-TriggerStop,
   Train-Pgo, Build-Pgo), so they block other checks and inherit the caller's `MKW_*` environment. Adopt
   `Start-TestGame`. Low risk.
10. **Silent feature gaps and stale constants off the happy path**: seven Windows-only features with no-op stubs
    (A1/A6 item 7), DXGI-only memory budget driving uniform-buffer shrink (A4), four fork-added pointer checks
    still using the old MEM2 end `0x94000000` after MEM2 was doubled (A3), Linux setup state not renamed to
    `WiiCompiled8P` (A2). None blocks a build; each is a behaviour difference waiting for the first non-Windows
    or large-heap run.

Not found (looked for, absent): wrong-case includes, backslash includes, hardcoded paths in C++/CMake, new
third-party libraries, fork edits to vendored code, registry use, MSVC-only pragmas, new ISA requirements.
