#pragma once

#include <cstdint>

// One answer per race to "which racer is on screen N, and what kind of screen is it"
// (docs/8-player/38-race-screen-table.md). Built once when 8-view activates for a race, never
// written during it, and kept read-only for the screens after the race. Step 0 only builds and
// logs it; MKW_EIGHT_VIEW_TABLECHECK=1 compares it with the older per-question checks.

enum class EightViewScreenKind : uint8_t {
    kNone = 0,     // no such screen this race
    kNativePlayer, // screens 0..nativeScreens-1 owned by a local player (pads 1-4)
    kNativeCpu,    // a native screen the game gave a CPU (3 local players: screen 3)
    kPadPlayer,    // a screen past the native ones, driven by pad 5+padSlot
    kSpectatedCpu, // a screen past the native ones showing a CPU as "player N"
    kTv,           // TV screen: automatic camera, no HUD, no Lakitu, not a player
};

enum EightViewScreenFlag : uint16_t {
    kEvHud = 1u << 0,          // per-player HUD controls, FINISH!, shell targeting
    kEvPlayerColour = 1u << 1, // balloons, minimap cone, results row in the player's colour
    kEvLakitu = 1u << 2,
    kEvChaseCamera = 1u << 3,
    kEvPlayerAudio = 1u << 4,  // music leader, Star/Mega, loud kart, item roulette, item warning
    kEvRaceWaits = 1u << 5,    // the race waits for this racer to finish
    kEvLocalAtBuild = 1u << 6, // set local in the scenario when the race is built (pads 5-8)
    kEvListener = 1u << 7,     // has a 3D listener
};

struct EightViewScreenInfo {
    uint8_t screen = 0;
    int8_t racer = -1;
    EightViewScreenKind kind = EightViewScreenKind::kNone;
    uint16_t flags = 0;
    int8_t spectatorIndex = -1; // screen - nativeScreens for screens past the native ones
    int8_t padSlot = -1;        // 0-3 = pad 5-8, -1 none
    int8_t hudSlot = -1;        // RaceHUD slot, -1 none
    int8_t colourSlot = -1;     // player colour slot, -1 plain
    int8_t bank = -1;           // screen - kNativeLocals for screens 4-7 (index into the mod's kExtraLocals-entry tables); -1 for 8-11
    uint8_t playerNumber = 0;   // 1-8 (9-12 with 12 screens) for player screens, 0 for CPUs and TV
};

// All answer "no 8-view" (false, -1) when no race table is live.
bool EightViewScreenAt(uint32_t screen, EightViewScreenInfo& out);
int32_t EightViewRacerOnScreen(uint32_t screen);
int32_t EightViewScreenOfRacer(uint32_t racer);
bool EightViewScreenHas(uint32_t screen, uint16_t flag);
bool EightViewRacerHas(uint32_t racer, uint16_t flag);
