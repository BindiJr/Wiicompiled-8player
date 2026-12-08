#pragma once
// "Simple" controls (docs/8-player/42-controller-layout-proposals.md section 0, 43-simple-controls-research.md):
// a per-player input scheme, picked on the drift page in place of Automatic. The game itself always runs
// Manual drift; only what the buttons send changes, in the PAD read (pad.cpp), for players 1-8:
// - RT (GC R) and RB (GC Z): hop / drift. With MKW_SIMPLE_RT_TRICK=1 (round 6, off by default) every hop also
//   sends the trick press, and on a trick ramp or in the trick window that press is the trick alone.
// - Tricks (round 7): a flick of the left stick (centre to past 70 % in a few steps) is the trick press in its
//   direction: at once on a trick surface or in the air's trick window, on the road when the stick comes straight
//   back (so a held steer never tricks). The game's own trick buffer decides. The stick still steers.
//   Round 8: on the ground the direction (the stick's at the flick's peak) is held and sent at takeoff, so a bike's
//   up stays up; an opposite flick soon after is a wind-up if held longer, else a rebound and ignored.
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
