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
