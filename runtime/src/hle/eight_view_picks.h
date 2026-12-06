// Players 5-8's picks: one store for the shared select pages (eight_view_menu.cpp's character,
// vehicle, drift and team parts) and players 5-8's own round (eight_view_picks.cpp), which owns it
// (docs/8-player/15-player-picks.md, "One picks store").
//
// For each player 5-8 and each pick it keeps:
// - the value last picked, where the page's cursor starts next time, as SectionParams keeps players
//   1-4's: kept across sections, forgotten when the player count changes or every pad is reset
//   (SectionPad::ResetAllPads: the title screen, or the controller screen's Reset);
// - whether it is picked on this pass through the pages: cleared when the page shows again (as the
//   game's own players pick again) and at every section change.
// What the races use (racers 5-8's characters, vehicles, drift) is taken from it once all three are
// picked (after the shared drift select, or the round).
#pragma once

#include "eight_view_counts.h"

#include <array>
#include <cstdint>

enum class ExtraPick : uint32_t {
    kCharacter = 0,
    kVehicle,
    kDrift, // the SectionParams value: mkw::SectionParams::kDriftFirstButton / kDriftSecondButton
    kTeam,  // 0 or 1, as mkw::ScenarioPlayer::Team()
    kCount
};

// Player 5+i's last pick of `what`, or -1 before their first.
int32_t EightViewPickLast(ExtraPick what, uint32_t i);
// Whether player 5+i has picked `what` on this pass.
bool EightViewPickDone(ExtraPick what, uint32_t i);
// Whether every player 5-N has picked `what` on this pass; `out` (if given) gets their picks.
bool EightViewPicksAllDone(ExtraPick what, std::array<uint32_t, kExtraLocals>* out = nullptr);
// Player 5+i picks `value` (A) / takes the pick back (B, the value stays their start).
void EightViewPickSet(ExtraPick what, uint32_t i, uint32_t value);
void EightViewPickUndo(ExtraPick what, uint32_t i);
// The page for `what` shows again: everyone picks it again.
void EightViewPicksNewPass(ExtraPick what);
// Everything forgotten (all pads reset).
void EightViewPicksReset(const char* why);
// Racers 5-N's characters and vehicles (either may be null), once players 5-N have picked all three
// for a race: for the menus between races, which don't show the select pages.
bool EightViewPicksForRace(std::array<uint32_t, kExtraLocals>* characters, std::array<uint32_t, kExtraLocals>* vehicles);
