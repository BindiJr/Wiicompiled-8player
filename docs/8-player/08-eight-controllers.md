# 8. Eight controllers (plan, Nov 29, 2026)

Part of the [8-player research notes](README.md). Goal: screens 5–8 driven by players with their own
pads instead of spectated CPUs, chosen from the game's own multiplayer menu.

## What the player sees

- Multiplayer → VS: the player-count choice keeps its look, but **"3 players" starts a 4-player race**
  and **"4 players" starts an 8-player race** (8-view mode with 8 local players). 2 players is unchanged.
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
5. **Menu.** Player-count menu: "3" → 4 locals, "4" → 8 locals (8-view on). The join screen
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
- F10: "Players 5-8 (8-player mode)" rows pick each player's pad: Automatic (the next controller no other player
  uses), None, or a controller. Not saved between launches yet (the config has 4 ports).
- Testing with humans on 1–4: the direct boot (`--race-players`) wires one controller and CPU-drives the rest;
  use the menu route (join with all pads) with `MKW_EIGHT_VIEW_PADS=1`.

- Pads 5–8 read A/B/X/Y by printed label (`SDL_GetGamepadButtonLabel`), so a Nintendo pad matches an Xbox pad.
- Test switch `MKW_EIGHT_VIEW_PADS_CPU=1`: racers 5–8 still become local players but keep their AI holder, so the
  CPU drives them (for checking items and such without pads).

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
  ok, 1 no controller, 2 other error). Plan: extra controllers report channel 0 during their update,
  and a hook on `0x805201B4` fills their `+0x90` from `PAD_HLE_ExtraStatus` instead.
- **Per frame:** `Input::Manager::UpdateControllers` (`0x8051F374`) updates the manager's own
  holders; the extra holders need `RealControllerHolder::Update` (`0x8051D2F4`) called alongside.
