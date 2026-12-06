# 4. Input: where the 4-port limit lives

Part of the [8-player research notes](README.md).

Input has a 4-player limit in three separate layers. All three need extending for 8 local players, and they can be done independently of rendering.

```
host device (SDL gamepad / real Wii Remote)
   │
   ▼
aurora  PADRead / WPAD backend        ← PAD_CHANMAX = 4, WPAD_MAX_CONTROLLERS = 4
   │
   ▼
runtime pad.cpp / bluetooth HLE       ← writes 4 PADStatus records, 4 remote slots
   │  (+ InputBindings, MotionTrick, Config.toml [controller] a_1..right_4)
   ▼
guest memory
   │
   ▼
game Input::Manager / ControllerHolder ← game-side arrays sized for 4 local players
   │
   ▼
RacedataPlayer controller channel → kart
```

## Layer 1: aurora (the SDK replacement)

Aurora provides the Nintendo SDK input functions (`PADRead`, `WPAD*`, `KPAD*`).

| What | Where | Value |
| --- | --- | --- |
| GameCube channel count | `aurora-main/include/dolphin/pad.h:17` | `PAD_CHANMAX 4` |
| GameCube controller count | `aurora-main/include/dolphin/pad.h:28` | `PAD_MAX_CONTROLLERS 4` |
| Wii Remote count | `aurora-main/include/revolution/wpad.h:17` | `WPAD_MAX_CONTROLLERS 4` |
| PAD implementation | `aurora-main/lib/dolphin/pad/pad.cpp` | maps SDL gamepads to the 4 ports |
| WPAD / KPAD | `aurora-main/lib/revolution/wpad/backend.cpp`, `lib/revolution/kpad.cpp` | |

`aurora-main/` is a submodule and is empty in this checkout. The paths above are from the setup's copy at `%LOCALAPPDATA%\Programs\WiiCompiled\BuildWorkspace\aurora-main\`. Run `git submodule update --init --recursive` to get it in the repo.

**Why it matters:** these constants are baked into the SDK's ABI. The game passes a buffer for exactly 4 `PADStatus` records to `PADRead`. So raising `PAD_CHANMAX` alone isn't enough: the game would need a larger buffer too (see layer 3).

## Layer 2: the runtime

| What | Where | Notes |
| --- | --- | --- |
| `PADRead` override | [pad.cpp:121](../../runtime/src/hle/input/pad.cpp) (`PAD__Read_HLE`, PAL `0x801AF44C`) | Reads `PAD_CHANMAX` statuses from aurora, applies bindings and motion tricks, then writes them back-to-back into the guest buffer |
| Trigger fix-up loop | [pad.cpp:32](../../runtime/src/hle/input/pad.cpp) `FillTriggersHeldByButtons` | Loops over `PAD_CHANMAX` |
| Button remapping | [input_bindings.cpp:174](../../runtime/src/input_bindings.cpp) `InputBindings::Apply(PADStatus*)` | Takes the 4-entry status array |
| Per-port bindings in config | [runtime_config.h:742](../../runtime/include/runtime_config.h) `kControllerPortCount = 4` | Keys `a_1` … `right_4` under `[controller]` in `Config.toml` |
| Per-port binding storage | [runtime_config.h:99](../../runtime/include/runtime_config.h) `controllerPortButtons` | `std::array<…, 4>` |
| Config parsing | [runtime_config.h:439](../../runtime/include/runtime_config.h) | Port is parsed from a single digit (`'1'`…`'4'`), so `_10`+ would also need a parser change |
| F10 controller assignment | [settings_overlay.cpp:123](../../runtime/src/settings_overlay.cpp) and every `PAD_MAX_CONTROLLERS` loop in that file | `static_assert` ties the config count to `PAD_MAX_CONTROLLERS` |
| Emulated Bluetooth (Wii Remotes) | [bt_controller.h:21](../../runtime/include/bluetooth/bt_controller.h) `kRemoteSlots = 4` | Loops in `bt_controller.cpp` |
| Real Wii Remote host | [wiimote_host.cpp](../../runtime/src/wiimote/wiimote_host.cpp) | Slot-based API, sized by the BT controller |

## Layer 3: the game

These are game functions (names from [`projects/mkwii/MAP.txt`](../../projects/mkwii/MAP.txt), PAL addresses, which is what the runtime hook macros take).

| Symbol | PAL address | Role |
| --- | --- | --- |
| `Input::Manager::__ct` | `0x805232F0` | Builds the controller holder arrays with `__construct_array`. The array count passed there is one of the 4-player limits (inferred; check the arguments in the generated code) |
| `Input::Manager::UpdateControllers` | `0x805237E8` | Per-frame update of every holder |
| `Input::RealControllerHolder::Update` | `0x80521768` | One holder per local player |
| `Input::RealControllerHolder::SetController` | `0x80521554` | Binds a physical controller to a holder |
| `Input::GCNController::UpdateImpl` | `0x805201B0` | Reads its channel out of the `PADRead` buffer |
| `Input::WiiController::UpdateImpl` | `0x8051FC84` | Wii Remote / Nunchuk / Classic |
| `Input::GhostController::*` | `0x80520730`… | Ghost replays, separate from local players |
| `SectionPad::GetFirstDeactivatedPad` | `0x8061B9BC` | Menu-side "who pressed start" tracking |
| `RacedataScenario::InitScreens` | `0x8052F4E8` | Assigns each local racer its controller channel |

The racer → controller link is a byte at offset `0x6` of each 0xF0-byte racer entry in the race scenario. [boot_race.cpp](../../runtime/src/hle/boot_race.cpp) documents those offsets and is a working example of hooking `InitScreens`.

## What 8 players would need

1. A larger guest-side status buffer, or a second `PADRead`-style call for ports 5–8. Since the game only allocates 4 records, the simplest route is likely runtime-side: keep ports 5–8 in runtime memory and feed them to new game-side holders through a hook, rather than changing aurora's ABI.
2. `kControllerPortCount` → 8, the `controllerPortButtons` array, the single-digit config key parser, and the F10 menu loops.
3. Game-side: 8 `RealControllerHolder`s, 8 controller channels in `InitScreens`, and the menu flow for joining players (`SectionPad`).
4. Wii Remotes: `kRemoteSlots` and the emulated Bluetooth stack assume 4. GameCube-style pads (any SDL gamepad) are the easier path for ports 5–8.

## Xbox pad layout (Nov 29, 2026)

How the game reads a GameCube pad in a race (`Input::GCNController::UpdateImpl`, USA `0x8051BD3C`):

| GameCube button | Race action |
| --- | --- |
| A | Accelerate |
| B **or** R (digital, or analog R past 150/255) | Brake / drift (the same flag: hold A and press either to drift) |
| L (digital, or analog L past 150/255) | Item |
| X **or** Z | Look behind |
| D-pad up | Trick |

Aurora's default Xbox mapping copies the GameCube's button positions (GC B sits left of A), so Xbox X was brake/drift and Xbox B was look behind, and tricks were on the D-pad only. The runtime now gives a pad a label-matched layout when nothing is configured for its port ([settings_overlay.cpp](../../runtime/src/settings_overlay.cpp), `ApplyLabelMatchedRaceDefaults`). Since Dec 3, 2026 this covers every pad, not only Xbox ones (see "Switch-style pads" below):

| Xbox | GameCube | Race action |
| --- | --- | --- |
| A | A | Accelerate |
| B | B | Brake / drift |
| RT (at the click since Dec 6) | R | Brake / drift |
| LT (at the click since Dec 6) | L | Item |
| X | X | Look behind |
| RB (View, Dec 3-6) | Z | Look behind |
| D-pad up (and RB, Dec 3-6) | Up | Trick |
| Y | Y | (nothing in a race) |

Since Dec 6, 2026 the default is the base game's layout (Z on RB, triggers press at the click) and RB tricks are an option: see [41-controller-layout.md](41-controller-layout.md). Any binding set in the F10 menu (`[controller]` in the config) for that port replaces the whole layout. The log says `port N: <name> (vid, pid, type), label-matched race layout: A right, B bottom` (for a Switch-style pad; `A bottom, B right` for Xbox) when it applies.

### Switch-style pads (8BitDo in Switch mode), Dec 3, 2026

Report: an 8BitDo pad that pairs as a Switch Pro Controller sometimes didn't get its Switch layout (A right, B bottom).

- What SDL reports is the same every run: all 340 logged runs with it say `'Nintendo Switch Pro Controller' (vid 057e, pid 2009, type 7)` (SDL's HIDAPI Switch driver, face style `bayx`: the right button is labelled A, the bottom one B). A second 8BitDo paired as `8BitDo Ultimate Controller` (2dc8:6007) never reached the game in those logs.
- The difference came from which player the pad landed on. Players 5-8 and the 8-player connect screen read A/B/X/Y by printed label (`BuildStatus`), but ports 1-4 used aurora's Switch Pro table, which goes by position (GC A = the bottom button, the one labelled B). Only Xbox pads got the label-matched preset on ports 1-4. In 113 of the 340 runs the pad started on a port 1-4 (positional, A and B swapped), in 160 it was player 5-8 (label-matched). Which one depends on connection order and the saved port preferences (aurora's controller order is a hash map's, so it shifts as pads come and go).
- Fix: one rule for both paths, `PAD_HLE_LabelFaceButton` (pad.cpp): the face button carrying the letter, or the Xbox position for pads without letters (PlayStation; before, pads 5-8 lost A/B/X/Y entirely on those). Ports 1-4 use it for every pad except GameCube pads (adapter, NSO GameCube controller) and single sideways Joy-Cons, which keep aurora's layout.
