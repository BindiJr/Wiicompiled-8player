# 8. Eight controllers (plan, Nov 29, 2026)

Part of the [8-player research notes](README.md). Goal: screens 5–8 driven by players with their own
pads instead of spectated CPUs, chosen from the game's own multiplayer menu.

## What the player sees

- Main menu → Multiplayer: the 2/3/4 Players buttons are unchanged; four new buttons, **5, 6, 7 and 8
  Players**, sit in a 2x2 grid right of the box (done Nov 30, 2026, see "Step 5" below). (The first plan
  repurposed "3"/"4"; the user asked for new buttons instead.)
- F10: the controller rows go from 4 to 8 (players 5–8 get a pad like players 1–4).

## How input reaches a kart today

```
SDL gamepad ──aurora PAD (4 ports)──► PADRead HLE (pad.cpp) ──► guest PADStatus[4]
   ──► Input::GCNController (reads its channel) ──► RealControllerHolder (4, in Input::Manager)
   ──► RaceinfoPlayer +0x48 (controller holder*) ──► Kart::Link::GetControllerHolder ──► kart
```

CPU racers (including today's spectated racers 5–8) have an `Input::AIControllerHolder` at
RaceinfoPlayer `+0x48` instead.

## Steps

1. **Pads 5–8 on the PC side.** Aurora maps SDL gamepads to 4 ports (`PADGetIndexForPort`,
   `PADGetSDLGamepadForIndex`). The runtime takes the next 4 connected gamepads that aren't on
   ports 1–4 and builds a `PADStatus` for each itself (same GameCube layout and Xbox label-matched
   defaults as ports 1–4). Nothing changes in aurora or in the guest's `PADRead` buffer.
2. **F10 rows 5–8.** `kControllerPortCount` 4 → 8, the per-port binding arrays, the `a_1`…`right_4`
   config key parser (single digit, so 5–8 still fit), and the F10 player rows.
3. **Game-side holders for racers 5–8.** At race start, for each of racers 5–8: build an extra
   `Input::RealControllerHolder` (`__ct` USA `0x8051DC48`) with an `Input::GCNController` on channel
   4–7, and put it in the RaceinfoPlayer `+0x48` in place of the AI holder. `GCNController::UpdateImpl`
   (USA `0x805201B0`) reads its channel out of the 4-record `PADRead` buffer, so for channels 4–7 a
   hook hands it the runtime's status from step 1.
4. **Make racers 5–8 real players.** Player type local (scenario `+0x10` = 0) instead of CPU, so the
   kart, HUD, items, Lakitu, results and camera treat them like players 1–4. Much of the 8-view code
   already fakes this per call (name balloons, minimap, results); with real local types those
   overrides become unnecessary. Watch for 4-entry local arrays this exposes.
5. **Menu.** New 5-8 Players buttons on the main menu (see "Step 5"). The join screen
   (`SectionPad`, "press A") then needs 8 pads to join, or players 5–8 join automatically from the
   runtime's pads 5–8.
6. **Testing.** Without 8 pads: a runtime switch that feeds pads 5–8 from pad 1 (or a scripted
   input) so each step can be checked alone.

Steps 1–2 can be done and tested without touching the game. Step 3 is the first that drives a kart.

## Step 3 done (Nov 29, 2026)

With `MKW_EIGHT_VIEW_PADS=1`, racers 5–8 are driven by pads 5–8 (`eight_view_mode.cpp`, "Pads 5-8 drive the
spectated racers"): after `RaceinfoPlayer::__ct` each spectated racer gets an extra `GCNController` and
`RealControllerHolder` (operator new, then `__ct` and `SetController`) in its `+0x48`; after
`Input::Manager::Update` each extra controller is updated with its channel reading 0, and the status copy it
asks for (USA `0x805201B4`) is answered with `PAD_HLE_WriteExtraStatus`; then its holder's update (vtable
`+0xC`) runs. Checked: with no pads 5–8 the four bottom karts stay on the grid; with
`MKW_EXTRA_PADS_FROM_PORT1=1` they copy player 1's inputs. The game still treats those racers as CPUs
everywhere else (step 4).

## Step 4: racers 5–8 as local players, identical input (Nov 29, 2026)

- Once the race is built (first `Input::Manager::Update` with the extra holders made), racers 5–8 get
  scenario type local (`+0x10` = 0); `MKW_EIGHT_VIEW_PADS_LOCAL=0` keeps them CPU-type. Not earlier: building a
  local racer makes per-player structures with room for 4.
- The test modes that CPU-drive local players (`--race-cpu`, `--race-human`, `MKW_HUMAN_PLAYERS`) skip racers on
  pads 5–8 (`EightViewPadDriven`), or they'd be put back on rails.
- Identical input to pads 1–4, checked frame by frame (player 5 copying player 1: same status bytes and steering
  value):
  - stick: aurora's rule (axis to −1..1, hard cut inside the 8000 dead zone, no rescale, ×127);
  - the game's own `PAD::Clamp` (USA `0x801AE73C`, mode 2), as `Input::Manager::Update` runs it on ports 1–4,
    on a 4-status scratch buffer below the guest stack;
  - the holder's `ControllerParams::Fill` (USA `0x8051DEF0`) and `PrepareForRace` as the manager does for its own,
    with the controller reporting channel 0 (the parameters are a 4-entry per-channel table; channel 4–7 read
    past it: oversteer to 8/7 and a pull to one side).

- The karts of racers 5–8 were built as CPUs' (kart status `+0x14`: bit `0x1` CPU, `0x2` local player); the bits
  are swapped when the racers become local, which gives them the stick lean before the start (confirmed in play).
  `MKW_EIGHT_VIEW_PADS_KARTLOCAL=0` leaves them.

- Rumble: the extra holders get their rumble parts (`ControllerHolder::CreateRumbleController`, USA
  `0x8051CA48`); without them a Bob-omb's camera shake (`RaceCameraMgr::ApplyShaking` → `RequestRumble`) jumped
  to address 0. That still crashed with a pad on player 5, so rumble requests for the extra holders
  are now dropped at `Input::RumbleController::Request` (USA `0x80521600`): the game's rumble only drives ports 1–4
  anyway. (Hooking `ControllerHolder::RequestRumble` itself stopped the game at start: "stale generated indirect
  dispatch winner", as those are also called through vtables.) In the CPU test mode (`MKW_EIGHT_VIEW_PADS_CPU`) a
  Bob-omb's shake logs an nw4r "Object not valid" warning dump for racers 5–8 (local with an AI holder); the race
  goes on.
- A controller that drops out and reconnects mid-race is picked up again (player 5's pad came back after the pads
  briefly disconnected). The thunder cloud draws on screen 5 (an earlier report didn't reproduce).
- F10: players 5-8's pads were first picked in separate rows (Automatic, None, a controller), saved as
  `[controller] player5_controller` … `player8_controller`. Replaced on Dec 5, 2026 by aurora's player slots 5-8
  (see "One input path for all 8 players" below); those keys are no longer read.
- Testing with humans on 1–4: the direct boot (`--race-players`) wires one controller and CPU-drives the rest;
  use the menu route (join with all pads) with `MKW_EIGHT_VIEW_PADS=1`.

- Pads 5–8 read A/B/X/Y by printed label (`SDL_GetGamepadButtonLabel`), so a Nintendo pad matches an Xbox pad.
  (Since Dec 5, 2026 through the same label-matched race defaults as ports 1–4, `ApplyLabelMatchedRaceDefaults`.)
- Test switch `MKW_EIGHT_VIEW_PADS_CPU=1`: racers 5–8 still become local players but keep their AI holder, so the
  CPU drives them (for checking items and such without pads).

- **After the finish line (fixed Nov 30, 2026):** `RaceinfoPlayer::EndRace` (USA `0x8052FCAC`) hands a finished
  racer's kart to the CPU by pointing `+0x48` at its AI holder (Input::Manager `+948 + racer × 384`), but only when
  the racer has a controller channel (scenario player `+0x6` ≠ −1). Racers 5–8 have none, so they kept their pad
  and stopped after the line. A hook after `EndRace` does the same for them. Checked by ending racer 5's race
  early (a temporary switch): its holder became the AI holder and the CPU steered it back onto the track.
- **Frame rate for menu races (fixed Nov 30, 2026):** the 60 fps default (auto mode) was tied to `MKW_EIGHT_VIEW`,
  so a race started from the 5–8 Players buttons without it ran at the game's 30 fps for 3–4 screens. A menu pick
  now gets auto mode too (`split_screen_experiment.cpp`). This was the likely cause of tricks feeling harder on
  screens 5–8 (reported with a Switch Pro Controller on player 5). Tricks on pads 5–8 take the same path as on
  1–4: the GameCube controller marks a newly pressed d-pad direction (current status against its own previous
  status at `+0xA8`), and `Kart::Trick::UpdateNext` reads it from the holder in `+0x48`. Nothing there is
  per-channel or limited to players 1–4. Motion tricks (`motion_trick.cpp`) only cover ports 1–4; they are off in
  the config.
- **Pause from pads 5–8 (Nov 30, 2026):** `Pages::RaceHUD` pauses through an input action on pads 1–4 only. A
  Start press on pad 5–8 now calls `RaceHUD::OnPause(page, 0)` (USA `0x80834F2C`) from the HUD's own
  `BeforeControlUpdate` (USA `0x8083525C`), as player 1 (the pause page keeps the pausing player at `+68`). The
  pause menu is then worked from pads 1–4, as pads 5–8 aren't part of the game's menu input. A press made while
  paused expires after 3 input updates, so it doesn't pause again on resume. Checked: the race paused.
- **Small-ramp tricks on screens 5–8, likely the bike (Nov 30, 2026):** in the user's log player 5 (a
  CPU-picked bike) never left the ground at a small Moo Moo Meadows bump, with status `+8` bit 0x100000
  set during the early presses (inferred: wheelie). Kart physics are chosen per vehicle kind and game
  mode only (`Kart::Sub::Init`, USA `0x8058F524`), not per player. With everyone on bikes
  (`MKW_EXP_BOOT_BIKES=1`) and racers 1–8 pressing trick every frame (`MKW_EXP_TRICK_MASH=1`), racers
  5–8 got as many trickable takeoffs and trick starts as 1–4 (3–5 each). So: bike behaviour (an early
  press on the ground starts a wheelie), with players 5–8 always on the CPU's vehicle. The fix is a
  character and vehicle pick for players 5–8.
- **Tricks harder on screens 5–8 (reported Nov 30, 2026):** off a small trick ramp near the start of Moo
  Moo Meadows; the boost-ramp trick at the end works; both d-pad up and R tried. Checked so far:
  - In a CPU race on Moo Moo Meadows (racers 5–8 local, AI holders) racers 5–8 start tricks like the others, so
    the kart side handles them.
  - With identical scripted presses on port 1 and pad 5 (`MKW_EXTRA_PADS_FROM_PORT1` now mirrors port 1's final
    status, test scripts included), racer 1's and racer 5's holders hand the kart the same trick value on the
    same input update.
  - The one known difference left: the controller (Xbox pads on 1–4, a Switch Pro Controller on 5). To try:
    the Pro Controller on port 1, an Xbox pad on player 5.
  - `MKW_EXP_TRICK_LOG=1` logs every racer's trick press (as the kart reads it), every trick start, and,
    while a press is buffered, what `Kart::Trick::TryStart` checks (kart status `+0x14`, `+0x8`, `+0x4`, the
    floor's trickable bits).
  - `MKW_EXP_SWAP_PAD1_PAD5=1` swaps player 1's and player 5's controllers for one session (nothing saved).
    With it, an Xbox pad on player 5 still struggled and the Pro Controller (8BitDo) on player 1 was fine: it
    follows the screen, not the controller. The log from that run: player 5's presses reached the kart (17)
    but only one trick started.
- **Item pop-in on screens 5–8 (fixed Nov 30, 2026):** bananas and fake item boxes on the track only showed
  when the screen's racer was close. Objects that only screens 5–8 see are culled on all four game slots, and
  the game then skips their updates; only objects within 2500 units of a screen 5–8 racer were brought back.
  Item objects (Item::Manager PAL `0x809C3618`: 15 ObjHolders at `+72`, 36 bytes each, objects at `+4`, count
  at `+16`; an object's ClipInfo at `+164`) are now brought back at any distance; other objects keep the
  radius. With no limit for every object, Coconut Mall dropped to 30 fps; items alone hold 60.
- **Controller (dis)connects stall the game (fixed Nov 30, 2026):** `aurora_update` (the SDL event pump) runs
  on the game thread. Timed inside aurora while controllers connected mid-game: `SDL_UpdateJoysticks` took
  110–220 ms, several frames in a row per controller, and opening the Switch Pro Controller (`add_controller`,
  `SDL_OpenGamepad`) another 164 ms. SDL runs every joystick driver's `Detect` with its joystick lock held; a
  standalone probe timed the Windows enumerations: DirectInput `EnumDevices` 110 ms each, HID, raw input and
  XInput under 5 ms. So SDL's DirectInput backend is now off by default (`main.cpp`). All five pads (four
  Xbox, a Switch Pro / 8BitDo) are still found, and two mid-game reconnects afterwards logged no stall. This
  was what made auto mode switch to 30 fps. Left: the Switch Pro Controller's own open handshake (~160 ms,
  once per connect). `[events] slow event pump` lines in the log time every pump longer than a frame, with
  the controller events it handled.
  - **For pads that need DirectInput:** F10 > Controls > "Older controllers (DirectInput)" (`[controller]
    directinput`, applied at the next launch; the environment variable `SDL_JOYSTICK_DIRECTINPUT` still wins).
    Every 3 s the overlay compares Windows' raw-input list of HID gamepads and joysticks (usage page 1, usage
    4/5; well under 1 ms) with the joysticks SDL opened. One SDL didn't open (Valve devices and Wii Remotes
    left out, as SDL ignores them on purpose) is named in F10 and logged, and the startup screen says "A
    controller wasn't recognised: see Controls in F10".
  - Also seen while timing: `SDL_PollEvent` took 10–20 ms on mouse-motion events, but only in scripted
    screenshot runs (the script pins, moves and screen-captures the window); none in a real play session.
- **RT brakes while drifting (reported Nov 29, 2026, to look at later):** happens on pads 1–4 too (8BitDo Ultimate,
  Xbox Series X), so it's not the pads 5–8 code. `GCNController::UpdateImpl` (USA `0x8051BD3C`) turns analog L/R past
  150/255 into the digital L/R bits; R and B are the same "hop/drift" action, which brakes only when accelerate isn't
  held. Candidates: accelerate dropping for a moment, or a half-pressed trigger flickering around 150. Dec 6, 2026: triggers now press only at the click on non-GameCube pads ([41-controller-layout.md](41-controller-layout.md)).

## Step 5: 5-8 Players buttons (Nov 30, 2026)

The player count isn't a separate page: it is the main menu's Multiplayer box (`Pages::MainMenu`, Title.szs
`button/ctrl/TopMenuMulti.brctr`, variants `ButtonMulti2P/3P/4P`, button ids 1-3). `OnButtonClick` (USA
`0x80831AF8`) gives id 1-3 a local count of id + 1 (`ResetSectionParamsAndRacedataScenario1`) and opens the
multiplayer section (0x54), whose first page is the controller registration for that many players. (The
`PlayerNumSelect.brctr` in Title.szs is not referenced by the code.)

What the runtime adds (`eight_view_mode.cpp`, "Main menu: 5-8 player buttons"):

- `MainMenu::CreateControl(page, 1)` (USA `0x80830F6C`): the Multiplayer group gets 7 slots instead of 3
  (`UIControl::InitControlGroup`), and four more PushButtons are built like the 4P one (its `PushButton::Load`
  arguments and movie crop are recorded during the call), with ids 8-11, which the game's handlers otherwise
  ignore. They are placed in a 2x2 grid right of the box at 0.62 size: a control's position is at `+0x4`
  (relative to the parent: x, y, z, scale x, y) and `+0x1C` (on screen, worked out at load), so both are written.
  The grid sits in the widescreen space; on a 4:3 picture it would be off screen.
- Texts: the buttons use message ids `0xEE0005`-`0xEE0008`. `BMGHolder::GetMsgId` answers them with an index
  that carries the 4P text's own index; `GetMessageById` returns the 4P text ("4", a size tag, "Players") with the
  digit changed, from a buffer in the system heap; `GetFontIndex` gives the 4P text's attributes. The instruction
  line (`OnExternalButtonSelect`, which reads a table by button id) runs as the 4P button with its text replaced:
  "Race with N players. Players 5-N use extra controllers."
- Clicking 5-8 runs the 4P click (4 players register on the menus as usual) and records the count. The count turns
  8-view on for the next VS races (`Enabled()`), with pads for players 5 to N (`PadSlotCount()`); the other bottom
  screens keep following CPUs. Clicking 2-4, Single Player or WFC clears it. `MKW_EIGHT_VIEW=1` still turns 8-view
  on for any multiplayer VS race as before.
- Checked with a scripted pad (`MKW_EXP_PAD1_SCRIPT`, in `pad.cpp`: `<read>:<button>,...` presses port 1's button
  for 6 reads): the buttons draw and are reachable with the stick/D-pad, the instruction line shows, and 8 Players
  opens the 4-player controller registration. A full race through the menus needs 4 real pads (not yet tested).
- Back on the main menu, the 5-8 button last clicked is selected again (`MainMenu::OnActivate`, USA `0x8083179C`,
  selects by the stored id, which is the 4P id; the page's select call, vtable `+120`, then picks ours).
- Navigation follows the game's nearest-button rule (Right from 6 can land on 8).

## One input path for all 8 players (Dec 5, 2026)

Players 5-8 had their own copy of the input path (`BuildStatus` / `AxisToStick` in `hle/input/pad.cpp`: the default
layout only, a fixed dead zone, no F10 rebinds, expressions, keyboard, motion tricks or per-controller settings) and
their own way of remembering a pad (`<guid>#<n>`, whose `n` followed aurora's hash-map order, so two pads of one model
could swap). Now they are aurora's player slots 5-8:

- **aurora** (`include/dolphin/pad.h`): `PAD_MAX_CONTROLLERS` is 8 (player slots), `PAD_CHANMAX` stays 4 (the
  console's ports, which `PADRead` reads). `PADReadSlots(first, count, status)` reads any slots the way `PADRead`
  reads a port. Port memory (`controller_ports.dat`, still version 4: the 4 port records and device trailer as before,
  then a count and records for slots 5-8, which older builds stop before), keyboard bindings (`keyboard_bindings.dat`, 8 records; an older 4-record file
  keeps defaults for 5-8), mappings and `PADSetPortForIndex` / `PADGetIndexForPort` / `PADClearPort` all take slots
  0-7. A fifth connected controller takes a free slot 5-8 by itself, as the first four take ports 1-4.
- **Sticky pads:** `apply_port_preferences` breaks ties between equally good matches in favour of the controller
  already on that port, so a plug or unplug no longer swaps two pads of one model.
  `ensure_player_index` takes SDL's starting port (an Xbox pad's XInput slot) only when it is free.
- **Runtime** (`PAD__Read_HLE`): ports 1-4 and slots 5-8 are read together and go through the same steps
  (`FillTriggersHeldByButtons`, `InputBindings::Apply`, `MotionTrick::Apply`, 8 entries each); slots 5-8 are kept
  for `PAD_HLE_ExtraStatus`. Player 5+i's pad is `PADGetIndexForPort(4 + i)`. Rumble goes through
  `PADControlMotorForIndex`, which now loads the controller's mapping (its rumble intensity).
- **F10:** eight rows of the same kind (`DrawPlayerRow`), each with the mapping, keyboard, expression and motion
  pages; the config keys are `a_1` … `right_8` (`kControllerPortCount` 8) and `expr_1_*` … `expr_8_*`.
- **One lifecycle** (`hle/eight_view_pads.{h,cpp}`, `EightViewPads`): one "pad present" rule (gone after 6 input
  updates in a row without it) for the race, the menus' reconnect screen and the connect screen; one A-press
  tracker keyed by SDL instance (connect screen, title screen, a spare pad taking over a lost player); one lender of
  SectionPad slot 4 (race reconnect screen and pause menu, menu reconnect screen); one reset at a section change.

## Findings for step 3 (USA addresses)

- **Which holder a racer gets:** `RaceinfoPlayer::__ct` (`0x8052F390`) reads the racer's controller
  channel (scenario player `+0x6`). Channel 0–3: `+0x48` = Input::Manager `+4 + channel × 236` (the
  4 `RealControllerHolder`s). No channel (-1): the AI holder at Input::Manager `+948 + racer × 384`.
  A channel of 4–7 would point into the AI holders, so racers 5–8 need holders of their own, put in
  `+0x48` after the constructor runs.
- **Input::Manager layout:** real holders at `+4` (236 bytes each), AI holders at `+948` (384 each),
  Wii controllers at `+5920` (2336 each), GameCube controllers at `+15264` (176 each), pad statuses
  at `+16672` (12 bytes each, error byte at `+10`). `InitControllerHolders` (`0x8051FE64`) binds
  holder N to its controller with `RealControllerHolder::SetController` (`0x8051D0E0`, `r5` = 0).
- **GameCube controller:** `GCNController::__ct` (`0x8051BB5C`), `Init` (`0x8051BCA4`).
  `UpdateImpl` (`0x8051BD3C`) reads its channel at `+0x9C`, skips channels above 3, and copies the
  channel's status into its `+0x90` with USA `0x805201B4` (manager, channel, destination; returns 0
  ok, 2 no controller, 1 other error). Plan: extra controllers report channel 0 during their update,
  and a hook on `0x805201B4` fills their `+0x90` from `PAD_HLE_ExtraStatus` instead.
- **Per frame:** `Input::Manager::UpdateControllers` (`0x8051F374`) updates the manager's own
  holders; the extra holders need `RealControllerHolder::Update` (`0x8051D2F4`) called alongside.
