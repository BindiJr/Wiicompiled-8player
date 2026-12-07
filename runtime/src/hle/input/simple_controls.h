#pragma once
// "Simple" controls (docs/8-player/42-controller-layout-proposals.md section 0, 43-simple-controls-research.md):
// a per-player input scheme, picked on the drift page in place of Automatic. The game itself always runs
// Manual drift; only what the buttons send changes, in the PAD read (pad.cpp), for players 1-8:
// - RT (GC R) and RB (GC Z): hop / drift, and every hop also sends the trick press (D-pad, direction from the
//   left stick), so the game's own 14-frame trick buffer tricks off a ramp right after the press. On a trick
//   ramp or in the trick window in the air, that press is sent as the trick alone, and still drifts on landing
//   if held.
// - B always brakes (A is cleared while it's held). LB uses the item like LT.
// - Bikes (variant B, "lean"): the stick up is the wheelie. A flick up starts one; held up, it's sent again
//   whenever it ends (the game's 3 s limit, a bump, a hop). A flick down or steering hard ends it. Nothing
//   starts a wheelie on its own. D-pad up still works.
// Manual players' input is not touched.

#include <cstdint>

#include <dolphin/pad.h>

namespace SimpleControls {

// Race setup (RaceinfoPlayer_ct in eight_view/race_input.part.h): port 0-7 (players 1-8) drives racer,
// with Simple on or off. Racer 0's setup clears the previous race's ports.
void SetPortRacer(uint32_t port, uint32_t racer, bool simple, bool bike);
// Forgets every port (a new race is being set up).
void ClearPorts();
// Whether the player on port 0-7 races with Simple controls (test switch MKW_TEST_SIMPLE included).
bool TestForcesSimple(uint32_t port);

// The PAD read (pad.cpp): applies Simple to the 8 statuses (ports 1-4, then players 5-8's slots) once
// per read, after the bindings and the trigger click, before they reach the game.
void Apply(PADStatus* statuses);
// Test switches MKW_TEST_STICK / MKW_TEST_TRIGGER (simple_controls.cpp), in the PAD read before the trigger click.
void ApplyTestInput(PADStatus* statuses);

} // namespace SimpleControls

// MKW_SIMPLE_LOG is on (a line per Simple action).
bool SimpleLogOn();
