# For developers

The entry point for reading or changing the fork's code. It is short on purpose and points at the pages that
hold the detail.

## What you are looking at

- **Upstream:** [WiiCompiled](https://github.com/patchzyy/Wiicompiled) translates Mario Kart Wii's PowerPC code to
  C++ ahead of time (`translator/`) and compiles it with a runtime (`runtime/`) and a graphics layer
  (`aurora-main/`, a submodule) into one native program. See [upstream's code tour](../WiiCompiled%20Code%20Tour.md).
- **The fork:** adds 5 to 12 local players. It does this by hooking the game's own functions by address and
  extending what they do, not by rewriting the game. The game's tables are 4 players wide almost everywhere; most
  of the fork is giving players 5 to 12 what the game gives players 1 to 4 (a screen, a camera, a HUD, sound,
  input, picks, item effects).
- **Branch:** `eight-player-split-screen` is the fork's main branch. Upstream is merged into it regularly.
- **How it was written:** by AI coding agents, many sessions in parallel, directed by one person who playtests.
  That shows: the notes are long, and some are history. [`CLAUDE.md`](../../CLAUDE.md) is the workflow those
  sessions follow.

## Where the code is

| What | Where |
|---|---|
| The mod's main unit | `runtime/src/hle/eight_view_mode.cpp`, which includes the fragments in `runtime/src/hle/eight_view/*.part.h` (one topic per file: screens, HUD, items, culling, shadows, menus, TV director, and so on) |
| Player and screen counts | `runtime/src/hle/eight_view_counts.h` (use these, not literal 4, 8 or 12) |
| Which racer is on which screen, and what kind of screen | the race table: `eight_view_race_table.h`, `eight_view/race_table.part.h` ([doc 38](38-race-screen-table.md)) |
| Typed views of the game's structures | `runtime/src/hle/mkw/guest_types.h` ([doc 27](27-typed-structs.md)) |
| Input for players 5 to 12 | `runtime/src/hle/input/pad.cpp`, `eight_view_pads.cpp`, `eight_view/pads.part.h`, `race_input.part.h` ([doc 39](39-controller-rules.md)) |
| Menus for 5 to 12 players | `eight_view_menu.cpp`, `eight_view_picks.cpp`, `eight_view/menu_*.part.h`, `main_menu.part.h` |
| The F10 settings bar | `runtime/src/settings_overlay.cpp` |
| Environment switches | `runtime/src/env_switches.cpp`, listed in [doc 47](47-env-switches.md) |
| Graphics layer | `aurora-main/` (fork: `BindiJr/aurora-wiicompiled`, branch `wiicompiled-8player`) |

A hook looks like this: a C function named after the game function, registered by its PAL address, that calls the
game's own code with `MKW_GUEST_NEXT`:

```cpp
extern "C" void Item_PowMgr_ct_807b1d18(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(807B1D18)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x807B1D18, Item_PowMgr_ct_807b1d18, "Item_PowMgr_ct_807b1d18");
```

Addresses are PAL; `MKW_GADDR` converts them for the disc you built from. Adding or removing a hook needs a full
build.

The longer map (the screen interface, the HUD, the input path, aurora, the translator) is in
[the docs index](README.md#how-the-812-player-code-fits-together).

## Building and testing

[Doc 84](84-build-and-test.md) is the one page: what you need, the build command, the rules that bite, and the
checks. In short:

```powershell
git submodule update --init aurora-main
```

```powershell
.\Launcher\Build-Playtest.ps1 -Target MyTest -Workspace D:\some\folder-ws -OutDir D:\some\folder-out
```

```powershell
.\Launcher\Pre-Playtest-Check.ps1 -ExeDir "$env:LOCALAPPDATA\Programs\WiiCompiled\MyTest" -Only M8,M12
```

You need your own disc image and an installed WiiCompiled 12-Player for its toolkit. Windows only; nobody has built the
fork on Linux or macOS.

## Reading the notes

`docs/8-player/` holds about 90 numbered notes. [The index](README.md) says which are current and which are
history. The ones worth reading first:

- [38](38-race-screen-table.md): the race table, the one answer to "who is on this screen".
- [20](20-local-parity.md): every place the game reads "local player" or "screen", and what the fork did there.
- [66](66-twelve-player-plan.md): how 8 became 12.
- [78](78-graphics-principles.md): the rule for graphics changes (the game's own look stays the default).
- [40](40-backlog.md): open work.
- [79](79-consolidation-audit.md) and [80](80-independent-audit-notes.md): what an audit found untidy.

## Taking code from the fork, or sending code to it

- Upstream comes first: where upstream and the fork built the same thing, the fork takes upstream's unless its own
  measures better.
- Most of the fork depends on the race table and the counts header, so single fragments are hard to lift on their
  own. The self-contained pieces are the ones outside `eight_view/`: the frame-rate "Auto" mode
  (`split_screen_experiment.cpp`), F12 screenshots (`frame_capture.cpp`), the environment switch table, and the
  headless check scripts in `Launcher/`.
- Issues and pull requests for the 5 to 12 player parts go to
  [this repository](https://github.com/BindiJr/Wiicompiled-8player), not upstream.
  [`CONTRIBUTING.md`](../../CONTRIBUTING.md) is upstream's and applies to pull requests sent there.
- License: GPLv3, as upstream.
