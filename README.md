<img width="4190" height="1232" alt="wiicomplogofinalfinalfinalev2MADEBY_INKWRECK_plzcredit" src="https://github.com/user-attachments/assets/df7a3f2e-5336-479a-b4c0-968dd578726d" />

# WiiCompiled 12-Player: Mario Kart Wii with up to 12 local players

> It's slop! Every last bit of it is slop! But it's the kind of slop that lets you play 12-player split-screen
> Mario Kart Wii. I don't know the first thing about programming, so I can't vouch for the code, but it works on my
> setup and at my events. If it misbehaves or you know how to make it run better, let me know and I'll serve up
> more slop. Happy gaming. Handing you over to my slop agent now: caveat emptor.
>
> — BindiJr, senior slop consultant

*From here on, written by the AI that built it.*

This is a fork of [WiiCompiled](https://github.com/patchzyy/Wiicompiled), the native PC port of Mario Kart Wii.
The fork adds local split-screen for 5 to 12 players on one PC and one display, each player on their own screen
and their own controller. It was built for game nights with a room full of people.

<p align="center">
  <img width="892" height="456" alt="A 12-player race: twelve screens in a 4x3 grid, each with its own place and item box" src="https://github.com/user-attachments/assets/47d148f7-b215-443d-85e8-60a6ec3c21da" />
</p>
<!-- The picture is a GitHub attachment, not a file in the repository (no game pictures are kept here). -->

> [!IMPORTANT]
> There is no Nintendo code and no game data in this repository or its releases. You need your own disc image of
> Mario Kart Wii; the setup builds the game from it on your PC.

## What works today

- **5 to 12 players** in VS races, Balloon Battle and Coin Runners, started from the game's own multiplayer menu
  ("5-8 Players" and "9-12 Players" next to 2, 3 and 4).
- **Grids that fit the player count:** 3x2 for 5-6 players, 4x2 for 7-8, 3x3 for 9, 4x3 for 10-12.
- **A "TV" screen in the spare cell** at 5, 7 and 11 players (two of them at 10): a camera that cuts between the
  action on its own.
- **Every player picks** their own character, vehicle and drift type, on shared pick pages.
- **Per-player HUD, sound, rumble and item effects** on every screen (place, lap, item box, Blooper ink, POW,
  Lakitu, name tags).
- **Up to 12 controllers** (Xbox, DualSense, Switch Pro and similar pads), assigned in the F10 bar. A "Modern"
  control scheme can be picked next to the game's own on the drift page.
- **Frame rate "Auto"** in split-screen: 60 fps while the PC keeps up, otherwise the game runs at 30 and is
  smoothed to 60.
- **F10** opens the settings bar (Picture, Frame rate, Players, Controllers, Audio). **F12** saves a screenshot,
  **F8** writes a problem report.
- 1 to 4 players is the base game as upstream WiiCompiled runs it.

## Good to know

- **Latest release:** [v0.9.7-12p.1](https://github.com/BindiJr/Wiicompiled-8player/releases/tag/v0.9.7-12p.1) (Dec 11, 2026), with 5 to 12 players.
- **Grand Prix and Time Trials** are 1 player and **online** is 1 to 2 players on one PC, as in the original
  game. The extra players are for VS races, Balloon Battle and Coin Runners.

## What doesn't work yet

- **Teams with 9 to 12 players** are new and little played. One known flaw: 12-player Coin Runners can sometimes
  show a stray team marker.
- **Windows only.** The Linux and macOS notes further down are upstream's and have not been tried with the fork.
- **Retro Rewind** has not been tested with the fork.
- **GameCube adapters and Wii Remotes** have not been checked beyond 4 players.

Smaller known issues are on the [players page](docs/8-player/players.md#known-issues).

## Install

1. Download `WiiCompiled12P-Setup.exe` from
   [this repository's releases](https://github.com/BindiJr/Wiicompiled-8player/releases). Windows may warn about it
   because the setup is not signed.
2. Run it and choose your own Mario Kart Wii disc image. It translates and compiles the game on your PC, which
   takes a while and needs about 20 GB free while it works.
3. Start **WiiCompiled 12-Player**, connect the controllers, and pick "5-8 Players" or "9-12 Players" in the multiplayer
   menu.

It installs beside an ordinary WiiCompiled (`%LOCALAPPDATA%\Programs\WiiCompiled12P`, data in
`%LOCALAPPDATA%\WiiCompiled12P`) and does not touch it. The mod was called "WiiCompiled 8P" until Dec 11, 2026; the
setup moves an install made under that name, with its settings and saves, to the new folders. Wheel Wizard installs upstream, not this fork.

## Requirements

- Windows 10 or 11, 64-bit.
- Upstream's minimums (below) are for one screen. Drawing 8 to 12 screens costs several times as much; there is no
  measured minimum for 12 players yet. "Auto" frame rate falls back to 30 on a PC that can't hold 60.
- A clean disc image you dumped yourself. The fork is developed and tested on the NTSC-U disc (`RMCE01`); PAL and
  NTSC-J are built the same way but have had no recorded install test.
- One controller per player.

## More

- **Players:** [how to play, settings and known issues](docs/8-player/players.md).
- **Developers:** [how the code is laid out, building and testing](docs/8-player/developers.md), and the
  [research notes](docs/8-player/README.md) behind it. Open work is in the [backlog](docs/8-player/40-backlog.md).
- **Problems with the 5 to 12 player parts** belong in
  [this repository's issues](https://github.com/BindiJr/Wiicompiled-8player/issues), not upstream's.

## Credit

Everything that makes the game run on a PC at all is [WiiCompiled](https://github.com/patchzyy/Wiicompiled) by
patchzyy and its contributors, on top of [aurora](https://github.com/encounter/aurora). The fork merges upstream
regularly and keeps its graphics changes in a fork of aurora
([BindiJr/aurora-wiicompiled](https://github.com/BindiJr/aurora-wiicompiled), branch `wiicompiled-8player`). The
fork's code was written by AI coding agents (Claude, with some Codex) directed by BindiJr. Same license as
upstream: GPLv3.

---

<h1 align="center">Upstream's README: WiiCompiled</h1>

Everything below is the base project's own README, kept as upstream wrote it. Where it and the part above
disagree (platforms, installing, Wheel Wizard), the part above is right for this fork.

<p align="center">
  <a href="https://github.com/patchzyy/Wiicompiled/releases"><img alt="Windows 10 / 11, x64" src="https://img.shields.io/badge/Windows-10%20%2F%2011%20%C2%B7%20x64-0078D4"></a>
</p>
<p align="center">
  <a href="#building-from-source"><img alt="PowerPC static recompilation" src="https://img.shields.io/badge/PowerPC-static%20recompilation-FF9F0A"></a>
  <a href="#retro-rewind"><img alt="Retro Rewind supported" src="https://img.shields.io/badge/Retro%20Rewind-supported-FF375F"></a>
  <a href="https://github.com/TeamWheelWizard/WheelWizard/releases"><img alt="Install with Wheel Wizard" src="https://img.shields.io/badge/install%20with-Wheel%20Wizard-8B5CF6"></a>
  <a href="https://github.com/patchzyy/Wiicompiled/releases"><img alt="Total downloads" src="https://img.shields.io/github/downloads/patchzyy/Wiicompiled/total?color=00B8D9&amp;logo=github"></a>
  <a href="LICENSE"><img alt="License: GPLv3" src="https://img.shields.io/badge/license-GPLv3-2EA44F?logo=gnu&amp;logoColor=white"></a>
</p>

A native PC port of Mario Kart Wii, made with static recompilation.

There's no emulator in the loop, no interpreter, no JIT, no PowerPC
anywhere at runtime.

> [!IMPORTANT]
> There is no Nintendo code, no assets and no game data anywhere in this project or its releases.
> You need your own legally dumped copy of the PAL, NTSC-U, or NTSC-J version of the game. Setup only ships the
> toolchain, the translation runs on your machine against your disc image, and nothing ever gets
> uploaded.

[What is a github, I just want to play](https://github.com/TeamWheelWizard/WheelWizard/releases/latest)

---

## What it does

**Unlocked framerate with interpolation.** 
The original game is hard-locked to 60 fps. The runtime can generate interpolated frames in between, so on a
120/144 Hz monitor things genuinely look smoother.

> [!WARNING]
> Interpolation is experimental right now and will show artifacts in specific scenarios.

**Any aspect ratio you want.** 
Drag the window bigger, wider, whatever, the camera adjusts
live.

**Native rendering via aurora.** 
The graphics layer is built on
[aurora](https://github.com/encounter/aurora). Aurora is a source-level GameCube & Wii compatibility layer.

**High internal resolution.** 
Play at several times the console's resolution.

**Music ducking.** 
Start playing something else, Spotify, a YouTube video, and
the game automatically mutes its own music until the other audio stops. Optional, if you'd
rather it didn't. Windows uses system media controls and Linux uses MPRIS players.
On macOS 14.2 or later, this detects other apps with active audio output and excludes
the game's own audio. Apps that keep an output stream running silently can keep
game music muted even when nothing is audible.

**An in-game settings bar.** 
Press **F10** while the game window has focus:
- Internal resolution
- FPS counter
- MetalFX spatial upscaling on supported macOS GPUs
- Controller assignment for all four ports
- Full per-controller button mapping, including the bumpers
- Dolphin-syntax input expressions and GCPadNew.ini import
- Controller vibration on/off
- Volume, instant mute, and the music ducking toggle

Everything you change is saved to `Config.toml` on the spot and restored next launch.

**Dolphin-compatible input expressions.** 
Each GameCube control can carry an expression in Dolphin's input syntax, with the same operators
and the same functions.
A Dolphin `GCPadNew.ini` can be imported directly from the F10 bar.

**Vibration toggle.** 
Force feedback can be turned off for every port at once.
The official Wii U / Switch GameCube adapter (WUP-028) works too; as with Dolphin, on Windows the
adapter must be switched to the WinUSB driver once (Zadig).

**Real Wii Remotes over Bluetooth.**
Pair a Wii Remote with Windows (Settings > Bluetooth > Add device, press 1+2 or SYNC, leave the
PIN empty)

Known limitations of the Wii Remote path:
- No IR pointer yet: menus are navigated with the D-pad and A (the game treats the remote as
  pointing away from the screen).
- Battery level is not reported to the game and the remote's speaker is not implemented.
- Only the Wii Remote's own accelerometer is calibrated; the Nunchuk's uses SDL's fixed zero point.
- The Classic Controller's L/R triggers reach the game as digital (full pull on click): SDL does not
  expose their analog travel.
- Turn the Wii Remote support off in that menu if you use a Mayflash DolphinBar, which already
  presents the remote as a regular gamepad.

## Requirements

- Windows 10 or 11, 64-bit
- GPU: GTX 1650 / RX 6400 / Arc A310 or higher
- CPU: Intel Core i5-8400 / AMD Ryzen 5 2600 (4c/6c, ~3.5GHz+) or higher
- About 20 GB of free disk space during installation (Final game size ~5 GB)
- macOS 12 (Monterey) or later on Apple Silicon (`arm64`) or Intel (`x86_64-v3`); pre-Haswell Intel CPUs are unsupported
- On macOS, a Metal-capable GPU and Apple Xcode Command Line Tools (Setup opens Apple's installer when they are missing)
- A clean, unmodified **PAL `RMCP01`**, **NTSC-U `RMCE01`**, or **NTSC-J `RMCJ01`** disc image of Mario Kart Wii, dumped by you. ISO, GCM,
  GCZ, CISO, WBFS, WIA and RVZ are accepted.

> [!NOTE]
> GPU/CPU minimums are set by driver support and D3D12/Vulkan feature requirements, not by the game's actual demands.

Only the clean PAL, NTSC-U, and NTSC-J revisions will work. Anything else (NTSC-K, patched executables) is rejected outright.

> [!NOTE]
> Nobody here will tell you where to get the game. Dumping your own disc is on you, and links to
> game files won't be provided or tolerated.

## Installing

For an easy experience, use [Wheel Wizard](https://github.com/TeamWheelWizard/WheelWizard). Pick your clean PAL `RMCP01`, NTSC-U `RMCE01`, or NTSC-J `RMCJ01`
image under Settings, turn on **WiiCompiled (beta)**, and hit install from the Home page.
Wheel Wizard downloads the setup tool from this repo and walks you through install, updates and
launching. The backend itself is deliberately command-line only, Wheel Wizard is a wrapper around it.

### macOS

Download `WiiCompiled-Setup.pkg` from this repository's Releases page and open it. The universal
package selects the appropriate bundled tools for the host architecture, supporting both Apple Silicon (`arm64`)
and Intel (`x86_64`) Macs. It installs **WiiCompiled Setup** in Applications; open that app, choose
your clean PAL `RMCP01`, NTSC-U `RMCE01`, or NTSC-J `RMCJ01` disc image, and select either the base game or Retro Rewind. For Retro Rewind, choose the `RetroRewind6` folder
or its parent folder.

Setup verifies and extracts the image locally, then translates and compiles the native app on your
Mac. On a first run it may ask macOS to install Xcode Command Line Tools; complete Apple's installer,
then open Setup again. When the build completes, Setup asks for administrator approval once to install
`WiiCompiled.app` (and, if selected, `RetroRewind.app`) in `/Applications`.

Setup opens Terminal while it works, so the extraction and build progress—and any error that needs
reporting—remain visible.

> [!CAUTION]
> Only take builds from this repository's
> [Releases](https://github.com/patchzyy/Wiicompiled/releases) page. If someone's sharing an
> installer through Discord or some random download site, don't touch it!!

## A note on related projects

WiiCompiled, Wheel Wizard, Retro rewind and other related projects are developed
**independently** and each has its **own** contribution rules and all have their own
rules. What applies here does not automatically apply there,
and vice versa. Check each project's own CONTRIBUTING and README files.

## Retro Rewind

[Retro Rewind](https://wiki.tockdom.com/wiki/Retro_Rewind), ZPL's Mario Kart Wii mod distribution,
can be built as its **own static profile**: instead of applying `Code.pul` as runtime patches,
the Kamek/Pulsar code is statically translated together with the base game into a separate native
executable.

Wheel Wizard drives this too.

## Building from source

Owning the game is still required even if you compile everything yourself.

You'll need: .NET 8 SDK, CMake, Ninja, and LLVM/Clang (the shipped build uses LLVM-MinGW targeting
`x86-64-v3`).

Build the translator:

```powershell
dotnet build translator/Translator.sln -c Release
```

The default test suite needs no binaries and no host C++ compiler, so you can hack on the
translator without any game data around.

For everything beyond that, feeding in your own `main.dol`/`StaticR.rel`, running the
translation, generating the manifest and build graph, and compiling, see [`translator/README.md`](translator/README.md).

For a step-by-step guide on compiling both WiiCompiled and Retro Rewind from source on macOS (Apple Silicon), see the [macOS Build Guide](docs/building-macos.md).

## FAQ

**Is this an emulator?**
No. Everything is compiled to native code before you ever press play. At runtime there's nothing
emulating a Wii CPU or GPU.

**Do you provide the game?**
No. Don't ask. Nothing in this repo or any release contains Nintendo code or assets.

**Why does setup take so long?**
Because we **don't** ship the translated binary, most other recomp projects do, but we
don't want to risk it right now, setup has to run a static recompiler over the whole game
and then throw a C++ compiler at the result. It's a **one-time cost** on your machine.

**Which game version works?**
Clean PAL `RMCP01`, NTSC-U `RMCE01`, and NTSC-J `RMCJ01`. NTSC-K `RMCK01` and modified executables are **rejected**. Translating
them against the wrong manifest would give you a subtly broken game that's miserable to debug for us.

**Can I recompile other GameCube/Wii games with it?**
The translator itself handles DOLs and RELs generically, see
`projects/examples/generic-dol.yml`. The catch is that a *playable* port also needs a runtime:
audio, input, GX, everything the game touches.

**The game crashed / stopped with an error.**
Errors are deliberately loud instead of quietly swallowed. Send a report along with the run log
from `%LOCALAPPDATA%\WiiCompiled\Logs`.

**Will you fix original bugs?**
Not in the base game, behavior identical to real hardware is the goal. Only report things where this port differs
from the original game. As for Retro Rewind, some base-game behavior **is** patched, so if it differs from the
base game, that's normal. If Retro Rewind behavior differs between Dolphin/Wii and WiiCompiled, open an issue on GitHub.

**How accurate are the physics?**
100% - this is proven by in-game ghosts. Since ghosts are replay files based on inputs rather
than tracked positions, matching ghosts prove the physics match across Dolphin/Wii/WiiCompiled.

**Is it done?**
Not fully. The game is in a state where everything should be playable and the physics do match
100% with the original game, but compatibility, rendering, networking and performance are all
actively being worked on. If you do find an issue, we strongly encourage you to open one on
GitHub so we can take a look at it.

## AI usage
AI coding tools were used during development of this project. 
All translated output is verified against real hardware behavior and most importantly, physics accuracy is proven synced across Wii, Dolphin, and WiiCompiled (see FAQ). 

## Credits
- **inkwreck** - making the logo
- **[aurora](https://github.com/encounter/aurora)** - the GX rendering/windowing backend this
  project's whole graphics layer sits on. MIT licensed.
- **[Dawn](https://dawn.googlesource.com/dawn)** - Google's WebGPU implementation, powering
  aurora's Direct3D, Vulkan and OpenGL backends.
- **[Dolphin Emulator](https://github.com/dolphin-emu/dolphin)** - an invaluable reference for Wii
  hardware behavior during development, plus the source of the free DSP coefficient ROM and the
  unmodified default WiiConnect24 bootstrap tree bundled with the runtime.
- **[Retro Rewind](https://wiki.tockdom.com/wiki/Retro_Rewind)** by ZPL and team - the mod
  distribution this project supports.
- **[Wheel Wizard](https://github.com/TeamWheelWizard/WheelWizard)** - the mod manager this
  project integrates with as a launch backend.
- Everyone in the static recompilation community.

Bundled third-party components and their licenses live in
[`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md).


## License

WiiCompiled is free software: you can redistribute it and/or modify it under the terms of the
[GNU General Public License, version 3](LICENSE) as published by the Free Software Foundation.

WiiCompiled is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without
even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
General Public License for more details.

Any mkwii distribution making use of WiiCompiled must be licensed under GPL v3.0 or a more permissable license

Not affiliated with, endorsed by, or associated with Nintendo. Mario Kart Wii is a trademark of
Nintendo. No Nintendo intellectual property is contained in, distributed with, or obtainable
through this project.
