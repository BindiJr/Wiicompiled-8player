# Stick dead zones

Dec 6, 2026. How the stick reaches the game, what the game does with it, and the default dead zone
each pad type gets.

## What the game does with the stick (read from the translated code, USA addresses)

1. **`Input::Manager` calls `PADRead`, then the SDK's `PAD::Clamp`** (`0x801AE73C`) with mode 2, the
   circle clamp with margin. The table is at `0x80252AB8`: trigger min 30 / max 180, stick min 15 /
   max 72 / xy 47, C-stick min 15 / max 59 / xy 37, circle radius 62 (stick) and 50 (C stick).
   `func_801AE538` then does:
   - Per axis, anything with `|x| < 15` reads 0, and 15 is taken off the rest. This is a 15-unit,
     cross-shaped dead zone, and it does not jump.
   - The stick is held to a circle of radius 62 (C stick: 50).

   Players 5-8 go through the same clamp (`race_input.part.h`, `InputManager_CopyStatus_80524628`).
2. **`GCNController::UpdateImpl`** (`0x8051BD3C`) turns each main-stick axis into a step:
   `step = trunc((62 + v) * K)`. `K = 14/124` is set by `0x8051EC3C`. The step (0-14, 7 = centred)
   is the ghost's raw stick, and the kart steers by `(step - 7) / 7`. So race steering has **15
   levels**, set only by the step. The C stick is just `v / 50` (no steps).

What this means:
- **Full lock needs `v = 62`, which is about ±77 raw** (15 + 62). That is a real GameCube stick's
  range: Melee also treats ±80 as full. Aurora sends ±127 at full tilt, so **every pad hit full
  lock at about 61% of its travel**.
- **The game's 15 stacked on our zone.** With the new rescaled zone, that would have added another
  ~12% of travel before anything moved.
- **Steps are lopsided.** `trunc` steps left one unit past centre, but right only 9 units past it.
  Today (24% per-axis cut, ±127): right goes 7 → 8 at 25% tilt, but left jumps 7 → 5 at the same
  point.
- **A full diagonal gives step 11 or 3** (4/7 steering), because of the circle. That is the same
  on a real GameCube and on Wii, so it is kept. "Full lock" means full sideways.

## What we send now

1. **Aurora, `adapter.cpp`, `apply_radial_dead_zone`.** A scaled radial dead zone with an outer edge.
   - Inside the zone the stick reads centred.
   - Past it, the distance is rescaled so the zone's edge reads 0 and 95% of travel already reads
     full (`kStickOuterZone = 0.05`). A stick that tops out a little short still reaches full.
   - Direction is kept. Test pads and scripts (virtual status) are skipped, and `useDeadzones =
     false` turns it off.
   - It replaces the old per-axis cut in the bindings. That cut jumped from 0 to the zone's edge and
     zeroed the small axis of a diagonal.
2. **Runtime, `pad.cpp`, `GameMainStickAxis` / `GameSubstickAxis`, in `WritePadStatus`.** This is the
   one place every player's status (1-8) is written for the game.
   - Each main-stick axis `u` (−1…1) goes to the step nearest it, `7 + round(7u)`, the same on both
     sides.
   - It sends the value in the middle of that step's range, plus the game's 15. Steps 1-13 sit at
     ±28, 37, 46, 55, 64, 73, and step 14 / 0 at ±77. The game's dead zone is cancelled and only
     ours is left. Centre is sent as 0.
   - The C stick is sent as `15 + |u| × 50`.
   - Test pads only press buttons, so their sticks (0) are unchanged.

A probe ran this code (adapter and pad.cpp functions, compiled as they are) through the game's clamp
and step math, transcribed from the translated code:

| Zone | First step, right / left | Full lock, right / left |
|---|---|---|
| 6% (Switch Pro) | 12.8% / 12.8% | 88.4% / 88.4% |
| 8% (PlayStation) | 14.5% / 14.5% | 88.5% / 88.5% |
| 18% (others) | 23.8% / 23.8% | 89.3% / 89.3% |
| Before (24% cut, ±127) | 25% / 25% (left jumps 2 steps) | 61% / 61% |

More probe results:
- A pad that tops out at 95% still gets steps 14 and 0.
- Rest noise of (0.05, 0.05) stays at step 7.
- A full diagonal gives 11/11, as on GameCube.

## Defaults by pad type

`runtime/src/settings_overlay.cpp`, `ApplyTypeDeadZones`, called from `ApplyConfiguredMappings`
whenever a pad lands on a port (all 8 players). Our zone is now the only one. The first step comes
1/14 of the remaining travel past it, so steering starts at about zone + 6%, and noise inside that
band never steers.

| Pad (SDL type) | Zone (main and C stick) | Steering starts at |
|---|---|---|
| Switch Pro, 8BitDo in Switch mode (057e:2009) | 2000 (~6%) | ~12.8% |
| DualShock 4 / DualSense / PS3 | 2600 (~8%) | ~14.5% |
| Xbox, GameCube adapter and NSO GC pad (057e:0337/2073), Joy-Cons, unknown | 5900 (~18%) | ~23.8%, the same as before |

Why these values:
- Xbox, GameCube and unknown pads keep today's ~24% starting point. Microsoft's XInput figure is
  24%, and worn Xbox sticks drift.
- Switch Pro and PlayStation start where a tighter or less worn stick can: ~12-15%.

**A saved zone is kept.** Zones live in each pad model's `.controller` file in UserData (aurora
`pad.cpp`, per name+vid+pid). A pad still on a default value (aurora's 8000, the first test build's
3900, or one of the above) gets its type's value. Any other value counts as the user's and stays.
There is no F10 control for stick dead zones yet.

## Left to check

- **In-game with real pads.** The probe uses a transcription of the game code, not the running
  game. Before trusting the step numbers fully, confirm them with a headless run that logs
  `RaceInputState::RawStickX` (`guest_types.h`) for a scripted ramp.
- **Feel of the values.** Does a kart creep with the stick released (raise that type's zone), and
  does a Switch Pro or 8BitDo now feel right?
- **Menus.** Menus read the same clamped stick. Their thresholds weren't measured, but at ±77 they
  get what a GameCube pad gives them.
