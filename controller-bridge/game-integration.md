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
   normal input thread. Bluepad32's raw Pico API and BTstack are not
   thread-safe: callbacks run on the BTstack thread and should return quickly,
   so firmware callbacks must copy state into a queue rather than perform
   blocking USB writes or logging. See the
   [Bluepad32 raw API threading notes](https://bluepad32.readthedocs.io/en/stable/programmers_guide_raw/).
3. Each connected Bluetooth address becomes one in-process SDL virtual
   gamepad. The bridge manager retains the address as identity and the
   `(module ID, local handle)` only for routing packets and rumble commands.
   SDL virtual devices have no physical serial/path, while this runtime's
   reconnect rules use a sure serial/path match. Stable identity therefore
   needs a small Aurora API hook associating the virtual SDL instance with the
   bridge's Bluetooth address; without that hook, reconnecting across modules
   may look like a new controller.
4. The game continues to see ordinary SDL gamepads and can use its existing
   player assignment and input mapping behavior.
5. When the game requests rumble for a virtual gamepad, the manager maps that
   request back to the owning Pico handle and sends a `RUMBLE` frame.

## Pairing flow

Pairing and assigning a player are separate operations. Pairing creates a
Bluetooth bond between one controller and one selected Pico; the game then
assigns that connected device to a player slot using its normal join flow.
The `PLAYER` protocol command is only an LED/index hint, not the slot
assignment itself.

1. A PC UI action starts pairing. The future enclosure button should report a
   request to the PC; it should not directly start scans on every radio.
2. The coordinator chooses one online Pico with free capacity and sends it a
   timed `PAIRING` command. Other modules stay out of discovery during that
   window.
3. The user puts the controller into its own pairing mode. The selected Pico
   emits `PAD_UP`; the host stores its address-to-module relationship and
   stops that pairing window.
4. The runtime offers the controller through the ordinary join flow. On
   timeout or module error, the UI reports that pairing did not complete and
   can try the next eligible Pico.

For the first box prototype, a GPIO on one designated Pico can report the
physical button to the host over a new `PAIR_REQUEST` event. The host remains
the coordinator and decides which radio scans. The built-in BOOTSEL button is
not a normal application GPIO; use a dedicated pin. Bluetooth bonds should
survive Pico restart, but persistence on the Pico Bluepad32 platform still
needs an actual reboot test.

The earlier project study, [doc 72](../docs/8-player/72-controller-bridge-study.md),
has the fuller route comparison and game-side file map. SDL 3 documents
application-created virtual joysticks through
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
- **Canonical mapping:** define the button-bit and axis conventions in the
  protocol spec before firmware begins emitting state frames. Map Bluepad32's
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
