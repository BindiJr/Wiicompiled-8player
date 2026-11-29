# WiiCompiled Code Tour

Nov 28, 2026 · @Mason

## Overview

WiiCompiled turns Mario Kart Wii's PowerPC code into C++ ahead of time, then compiles that C++ together with a hand-written runtime into one native program. Nothing emulates a Wii CPU while you play.

The repo has three parts that matter for reading code:

| Part | Folder | Language | Job |
| --- | --- | --- | --- |
| Translator | `translator/` | C# (.NET 8) | Reads `main.dol` and `StaticR.rel`, decodes PowerPC, emits C++ |
| Runtime | `runtime/` | C++ | Stands in for the Wii: graphics, audio, input, files, OS threads, network |
| Launcher / setup | `Launcher/` | C# + PowerShell | Extracts the disc, runs the translator, drives CMake and Ninja |

Per-region settings live in `projects/mkwii` (PAL), `projects/mkwii-ntsc-u` and `projects/mkwii-ntsc-j`. Each `recomp.yml` pins the input checksums, the memory layout and the entry point. `aurora-main/` is the graphics library, pulled in as a git submodule.

The build runs four steps:

1. `translate-recursive` walks the call graph from the entry point and writes one C++ function per game function.
2. `generate-data-init` writes the game's data sections and `RuntimeConfig.h`.
3. `emit-build-shards` writes the CMake build graph.
4. CMake + Ninja + Clang compile `runtime/` and the generated code into the executable.

&#91;embedded content: build pipeline · disc to native game\]

The translator turns the game's code into C++ once, at install time; the runtime (highlighted) is the hand-written code you edit, and the finished game reads track and texture files from the extracted disc while it runs.

## Where the code lives

Edit the repo at `D:\mariokart_8_player\Wiicompiled`; treat the installed copy as build output. Setup unpacks its own copy of the repo into the install folder and rebuilds there, so changes made only in the install can be replaced by an update or repair.

| Location | What it holds | Safe to edit? |
| --- | --- | --- |
| `D:\mariokart_8_player\Wiicompiled\` | Your git checkout: translator, runtime, launcher, project files | Yes. Changes are tracked by git |
| `%LOCALAPPDATA%\Programs\WiiCompiled\BuildWorkspace\` | Setup's copy of the repo plus build caches | Only for experiments. Updates replace `runtime\` and the rest |
| `BuildWorkspace\generated\build_shards\base_common\` | Translated game code: 72 `shard_*.cpp` files (about 190 MB), functions named `func_<address>` | Read only in practice. Any re-translation overwrites it |
| `BuildWorkspace\Assets\` | Extracted `main.dol` and `StaticR.rel` | No. They must stay byte-identical to the clean disc |
| `BuildWorkspace\native-build\` | Compiler output | No |
| `%LOCALAPPDATA%\WiiCompiled\` | Runtime app data: run logs (`Logs\`), controller database, certificates | Read logs here when something crashes. `Config.toml` holds your settings and is rewritten by the F10 bar |

The build caches (`generated`, `build`, `native-build`, `Assets`, `PulsarPacks`) are kept across updates so rebuilds are faster. They are still regenerated whenever their inputs change.

The generated code comes from Nintendo's game, so keep it to yourself: don't commit or share it. `.gitignore` already excludes `generated/` and `Assets/`.

## Translator tour

The translator is a compiler: PowerPC machine code in, C++ out. You only need to read it if you want to change how code is converted or how mods are merged in; gameplay changes happen elsewhere.

Start at `translator/src/Translator.Cli/Program.cs`, which defines every command (`info`, `translate-recursive`, `generate-data-init`, `emit-build-shards`, `translate-mod`, and others). `TranslationProjectConfig.cs` beside it reads `recomp.yml`. The real work is in `translator/src/Translator.Core/`, roughly in pipeline order:

| Folder | What it does |
| --- | --- |
| `Parsing/` (`Dol`, `Rel`, `Kamek`) | Reads the game's executable formats and Kamek/Pulsar `Code.pul` mod files |
| `Loading/` | Builds the guest memory image; `FunctionMap.cs` reads `MAP.txt` |
| `Disassembly/` | Decodes PowerPC instructions (`PpcDecoder*.cs`), finds jump tables |
| `Lifting/` | Turns instructions into an intermediate form (`PpcLifter*.cs`, including paired-single floats) |
| `Ir/`, `Analysis/`, `Representation/` | Data flow, SSA, register liveness, type guesses used to simplify output |
| `Translation/` | Per-function translation and optimisations such as leaf inlining |
| `CodeGen/` | Writes the C++ (`CxxLinearCodeGenerator.*.cs`) |
| `Build/` | Splits output into build shards and writes the CMake graph |
| `Mods/` | Mod support: Kamek patch planning, overlay functions, data patches, Retro Rewind specifics in `Mods/Mkwii/` |

Mods are translated statically, not patched in at runtime. `translate-mod` reads a `Code.pul`, works out which game functions it hooks or replaces (`KamekPatchPlanner.cs`, `ModFunctionDiscovery.cs`), and emits overlay C++ that the runtime prefers over the base function at the same address.

Tests live in `translator/tests/Translator.Tests/` and need no game files.

## Runtime tour

The runtime is the most readable code in the project and the best place to start. It replaces the Wii's hardware and system libraries, and it can also replace or wrap individual game functions in plain C++.

Entry point: `runtime/src/main.cpp` (window, config, logging, boot). Most Wii-specific code sits under `runtime/src/hle/` ("high-level emulation" of Nintendo's libraries):

| Area | Where | Notes |
| --- | --- | --- |
| Graphics (GX) | `runtime/src/hle/gx/` | Translates the Wii's GX calls to aurora: textures (`gx_texture.cpp`), shading stages (`gx_tev.cpp`), lighting, vertices, frame output |
| Widescreen / camera | `runtime/src/dynamic_aspect.cpp` | Live aspect-ratio adjustment |
| Audio | `runtime/src/hle/audio/`, `runtime/src/audio_backend.cpp` | Wii AX mixer and effects; `music_attenuation.cpp` is the music ducking |
| Controllers | `runtime/src/hle/input/pad.cpp`, `input_bindings.cpp`, `input_expr.cpp` | GameCube pad ports, button mapping, Dolphin-style input expressions |
| Wii Remotes | `runtime/src/wiimote/`, `runtime/src/hle/bluetooth/` | Bluetooth remotes and extensions, motion tricks |
| Disc files | `runtime/src/hle/storage/dvd.cpp` | Reads from the extracted DATA folder (`files/`, `sys/`) |
| Riivolution | `runtime/src/hle/storage/riivolution.cpp` | File-replacement mods (ported from Dolphin) |
| Saves | `runtime/src/hle/storage/nand_*.cpp` | The Wii's internal storage, saves included |
| OS | `runtime/src/hle/os/` | Threads, alarms, timers, message queues |
| Network | `runtime/src/hle/net/` | Sockets and SSL for online play |
| F10 settings bar | `runtime/src/settings_overlay.cpp` | About 1,750 lines; the in-game menu |
| Mod loading | `runtime/src/recomp_mod_loader.cpp` | Registers mod overlays, Riivolution options and overlay folders |
| Products | `runtime/src/product/` | Base game versus Retro Rewind build differences |

### Hooking game functions from C++

The runtime can take over any game function by address. `runtime/include/abi_bridge.h` defines the macros:

- `REGISTER_NATIVE_FUNCTION_AS(addr, fn, name)` replaces the game function at `addr` with your C++ function.
- `REGISTER_NATIVE_WRAPPER_AS(...)` wraps it; call `MKW_GUEST_NEXT(addr)(ctx)` to run the original (or a mod's version of it).
- `REGISTER_NATIVE_REPLACEMENT_AS(...)` takes the address over even from mods.
- `MKW_GUEST_FUNC(addr)(ctx)` calls any game function from C++ (`runtime/include/guest_function_imports.h`).

Addresses are always PAL addresses; the runtime converts them for NTSC-U and NTSC-J builds. Arguments and return values travel in `ctx->gpr[3]`, `ctx->gpr[4]` and so on, following the PowerPC calling convention. Game memory is read and written with `Memory::Read32`, `Memory::Write8` and similar.

`runtime/src/hle/boot_race.cpp` is the best worked example. It adds a `--race` flag that boots straight into a race. It also makes the local racer CPU-driven by wrapping `KartAIController::IsCPU` and `RacedataScenario::InitScreens`.

## Generated game code

The translated game logic is readable enough to learn how a function behaves, but not to edit by hand. Use it to find what to hook, then put your change in the runtime or a mod.

**Find a function by name.** Use the map for your region: for your USA install that is `projects/mkwii-ntsc-u/MAP.txt` (29,422 addresses, about 19,900 named, such as `808151a4 Objects::Itembox::OnCollision`). `projects/mkwii/MAP.txt` is the PAL version, and its addresses differ. Search the map for a class or feature (`Kart::`, `Item`, `Race`, `Section`), note the address, then search `BuildWorkspace\generated\build_shards\base_common\` for `func_` plus the address in capitals (for example `func_808151A4`). `generated\build_shards\base_common_shard_map.json` lists the address each shard starts at.

**Reading a translated function:**

- It works on a `CpuContext* ctx` that holds the Wii's registers: `ctx->gpr[n]` for integers and pointers, floating-point registers alongside.
- Arguments arrive in `gpr[3]` upward; the return value goes back in `gpr[3]` (or the first float register).
- Pointers are Wii addresses (`0x80…`), so memory access goes through the runtime's memory helpers rather than plain C++ pointers.
- Calls to other game functions appear by address, so keep `MAP.txt` open to name them.

**Caveats:**

- Addresses differ between regions. Your generated code uses NTSC-U addresses, but the runtime's hook macros (`REGISTER_NATIVE_*`, `MKW_GUEST_FUNC`) take PAL addresses and convert them. Look up a function's PAL address in `projects/mkwii/MAP.txt` when writing a hook.
- Edits are lost on the next re-translation (update, repair, clean build).
- The code is derived from Nintendo's binary. Fine to study locally, not to share.

For deeper context on what a named function does, the Mario Kart Wii decompilation and Tockdom wiki communities document much of the game's structure.

## Modding paths

Pick the route by what you are changing: files need no rebuild, game logic needs a rebuild, and editing generated code is a dead end.

| Goal | Route | Rebuild? | Start here |
| --- | --- | --- | --- |
| Swap tracks, textures, models, text, music | Riivolution overlay folder | No | `overlay_roots` under `[paths]` in `Config.toml`; `runtime/src/hle/storage/riivolution.cpp` |
| Change gameplay with your own C++ | Native hook in the runtime | Yes | `runtime/include/abi_bridge.h`, `runtime/src/hle/boot_race.cpp` |
| Use an existing Pulsar/Kamek mod pack | Static mod translation (`translate-mod`) | Yes | `profiles:` in `projects/mkwii*/recomp.yml`, `translator/src/Translator.Core/Mods/` |
| Change menus, controls, rendering, audio | Runtime source | Yes | The runtime tour table above |
| Change a game function's translated C++ | Edit `generated/build_shards` | Yes, and lost on re-translation | Avoid: use a native hook instead |

**File mods.** `Config.toml` accepts `overlay_roots = ["D:\\MyMod"]`. Folders listed there are layered over the disc's files, and Riivolution XML in the overlay's `xml` folder is read. Riivolution `<memory>` patches are ignored and macros are not supported; code changes have to go through the translator.

**Native hooks.** This is the most direct way to change behaviour. Pick a function from `MAP.txt`, register a wrapper at its PAL address, call `MKW_GUEST_NEXT` to run the original, and adjust registers or memory before or after. Prefer wrappers over full replacements so mods at the same address still run.

**Pulsar packs.** Retro Rewind is the only profile set up today, and each region has its own: `projects/mkwii-ntsc-u/recomp.yml` defines it for your USA disc (`requires_game_id: RMCE01`). A different pack would need a new profile there, pointing at its `Code.pul` and pack folder. Expect to debug: the translator handles the Kamek patch types Retro Rewind uses, and another pack may use others.

## Rebuilding and testing

The tests need no game files, so run them first; a full rebuild needs your clean disc and the bundled toolchain from an install.

**Tests:**

```powershell
dotnet test translator/Translator.sln -c Release
```

Runtime tests are C++ files in `runtime/tests/` (graphics, audio, input, saves, config) and are built through CMake with the runtime.

**Full rebuild after changing runtime or translator code.** Setup's own build script is `Launcher/LocalBuild.ps1`. It takes the workspace (repo copy), the toolkit (bundled translator, CMake, Ninja, LLVM-MinGW), a profile (`base`, `retro-rewind` or `both`) and an output folder. After a successful install those live at:

- Workspace: `%LOCALAPPDATA%\Programs\WiiCompiled\BuildWorkspace`
- Toolkit: `%LOCALAPPDATA%\Programs\WiiCompiled\Toolkit`

The simplest loop is to copy your changed files from the repo into `BuildWorkspace`, run `LocalBuild.ps1` against it, and keep the repo as the source of truth. The script reuses cached translation and build output when inputs haven't changed, so a runtime-only change recompiles far less than the first install.

To build entirely from the repo instead, you need .NET 8, CMake 3.25+, Ninja and LLVM-MinGW on your PATH, plus `git submodule update --init --recursive` for `aurora-main`. See `translator/README.md` for the four commands.

The install has succeeded on this PC (from the WBFS copy), so both folders exist. The edit-and-rebuild loop itself hasn't been run yet.

## Suggested reading order

Read from the outside in: project files first, then the runtime hooks, and the translator last.

1. `README.md` and `translator/README.md` for the big picture.
2. `projects/mkwii-ntsc-u/recomp.yml` to see what one region's build is pinned to.
3. `runtime/include/abi_bridge.h` and `runtime/include/guest_function_imports.h` for how C++ hooks game functions.
4. `runtime/src/hle/boot_race.cpp`, a short, complete hook example.
5. `runtime/src/hle/input/pad.cpp` (156 lines) for how controller ports reach the game.
6. `runtime/src/settings_overlay.cpp` for the F10 bar, if you want to add a setting.
7. `runtime/src/hle/storage/riivolution.cpp` and `recomp_mod_loader.cpp` for how mods are layered.
8. `translator/src/Translator.Cli/Program.cs`, then `Translator.Core/Mods/`, only if you want to change translation.

**Starter exercises:**

- [ ] Search `MAP.txt` for `Kart::` and `Item` and pick three functions that look interesting.
- [ ] Find those functions (func\_ + address) in BuildWorkspace\\generated\\build\_shards\\base\_common`\` and read the translated code.
- [ ] Trace how `--race` in `boot_race.cpp` boots straight into a race.
- [ ] Make a test overlay folder with one replaced file and add it to `overlay_roots`.
- [ ] Write a wrapper hook that only logs (`RT_LOGF`) each time a chosen function runs, rebuild, and check the log in `%LOCALAPPDATA%\WiiCompiled\Logs`.
