# Bridge-to-game integration: proposed path

## Scope

First target is WiiCompiled on Windows. This is not a system-wide adapter for
every Windows game. The goal is to make supported Bluetooth controllers usable
through the game's existing controller assignment and input paths, without
installing a Windows Bluetooth or virtual-gamepad driver.

## What the runtime currently does

The inspected runtime uses SDL 3 gamepads through Aurora's pad cache. In
`runtime/src/hle/input/pad.cpp`, `PADRead`/`PADReadSlots` obtain controller
state for player slots; the HLE translates those states into the game's
`PADStatus` format. The same area routes GameCube-style motor commands to the
selected SDL gamepad. `runtime/src/hle/eight_view_pads.cpp` also uses SDL
gamepad identity for controller presence and join-button handling.

This gives the bridge a plausible integration seam: provide controller
instances to the existing SDL/Aurora input path, then let the existing player
assignment, mappings, and game input code consume them. Exact capacity and
assignment behavior must be checked against the current game branch before
implementation; this worktree is a separate snapshot and no game files were
changed.

## Preferred architecture to prototype

1. Pico firmware terminates Bluetooth with Bluepad32 and sends normalized
   frames over USB CDC.
2. A bridge manager inside the WiiCompiled process reads all configured Pico
   serial ports. A worker thread per port decodes frames and publishes the
   latest state to a queue; SDL/controller changes happen on the runtime's
   normal input thread.
3. Each connected Bluetooth address becomes one in-process SDL virtual
   gamepad. The bridge manager retains the address as identity and the
   `(module ID, local handle)` only for routing packets and rumble commands.
4. The game continues to see ordinary SDL gamepads and can use its existing
   player assignment and input mapping behavior.
5. When the game requests rumble for a virtual gamepad, the manager maps that
   request back to the owning Pico handle and sends a `RUMBLE` frame.

SDL 3 documents application-created virtual joysticks through
[`SDL_AttachVirtualJoystick`](https://wiki.libsdl.org/SDL3/SDL_AttachVirtualJoystick)
and input updates through `SDL_SetJoystickVirtualAxis` and
`SDL_SetJoystickVirtualButton`. Its virtual joystick description includes a
rumble callback. This API is process-local: it gives this game SDL devices; it
does not make virtual gamepads appear to unrelated Windows programs. That is a
good fit for the first WiiCompiled prototype and avoids a system-wide virtual
controller driver.

## Things to prove before game integration

- **Pinned SDL and Aurora behavior:** confirm the SDL version in the active
  Aurora submodule has the virtual joystick API, and that Aurora's pad cache
  discovers and opens virtual gamepads just like physical ones. The submodule
  is not initialized in this worktree, so this has not been verified here.
- **Controller count and player slots:** confirm the current branch's actual
  maximum and how new SDL devices appear in the existing join/assignment flow.
  The bridge must not assume that a 16-device radio design means the game
  currently exposes 16 player slots.
- **Canonical mapping:** the current bridge protocol says `buttons u32` but
  does not yet specify the meaning of each bit, or fully define stick range,
  axis direction, and trigger normalization. Freeze a canonical button/axis
  mapping before firmware begins emitting state frames. Map Bluepad32's
  controller-specific reports into that mapping on the Pico.
- **Rumble and reconnects:** retain Bluetooth-address identity when a
  controller moves between radios; stop rumble and detach the old virtual pad
  on disconnect; reconnect without silently changing a saved player assignment.
- **Controller feature scope:** Stage 1 carries buttons, sticks, triggers, and
  battery only. Motion sensors, touchpads, and controller-specific features
  need protocol additions if the game will depend on them.
- **Latency and staleness:** consume the newest state once per game input
  update, rather than queueing every old state. Mark a controller disconnected
  after link loss; never leave its last button state stuck down.

## Fallback

If Aurora's device cache cannot consume SDL virtual gamepads, the fallback is a
bridge-specific controller source in the runtime that produces the same
normalized state before the `PADStatus` conversion. That touches the game input
path and should wait until its current owner is clear. A system-wide virtual
gamepad driver is a later option only if support for unrelated Windows games
becomes a requirement.

## First end-to-end milestone

With one Pico and one controller: pair, read state, create one in-process
virtual gamepad, assign it through the normal game flow, drive one race, and
route one rumble request back to that controller. Add multiple controllers and
modules only after that path works.
