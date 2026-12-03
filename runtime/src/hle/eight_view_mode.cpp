// 8-player split screen (docs/8-player/06-eight-view-mode.md, 08-eight-controllers.md).
//
// On with the main menu's 5-8 Players buttons (added below) or MKW_EIGHT_VIEW=1. When a multiplayer
// VS race starts (2-4 local players), the screen count is doubled: 2 players get 4 screens, 3 or 4
// players get 8. The extra screens follow the first CPU racers that have no screen; with pads 5-8
// (a 5-8 Players pick, or MKW_EIGHT_VIEW_PADS=1) those racers are driven by extra controllers and
// become local players. Each patch below handles one place the game assumes at most four screens or
// players; see the docs for the evidence behind each one, and 09-audit.md for what is still open.

#include "abi_bridge.h"
#include "eight_view_tv_board.h"
#include "guest_abi/guest_region.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "mkw/guest_types.h"
#include "runtime_log.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <mutex>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

void ClearHudControls();

namespace {

// Copy of the race screen count written by ScnMgr::InitScn (USA 0x808B0540). It has no entry in
// guest_versions.inc, so derive it from its neighbour: the GameScreen vtable (PAL 0x808B4C20,
// USA 0x808B0570) sits 0x30 above it. ClipInfoMgr_Update checks the value before trusting it.
const uint32_t kGlobalScreenCount = MKW_GADDR(808B4C20) - 0x30u;

// Race scenario (Racedata+0x20) fields still read raw by parts not yet on mkw/guest_types.h
// (docs/8-player/27-typed-structs.md).
constexpr uint32_t kScreenCount = 0x5;      // u8, also read as Racedata+0x25
constexpr uint32_t kLocalCount = 0x6;       // u8
constexpr uint32_t kPlayerScreen = 0x5;     // s8, -1 when the racer has no screen
constexpr uint32_t kPlayerType = 0x10;      // u32: 0 local, 1 CPU, 5 none
constexpr uint32_t kGameMode = 0xB48 + 0x8; // settings.gameMode
constexpr uint32_t kHudPlayerIds = 0xB64;   // u8[4]; [4..7] overlap settings.cupId
constexpr uint32_t kCupId = 0xB68;          // u32
constexpr uint32_t kPlayerCount = 12;
constexpr uint32_t kGameModeVs = 1;
constexpr uint32_t kTypeLocal = 0;
constexpr uint32_t kTypeCpu = 1;
constexpr uint32_t kTypeNone = 5;

// Renderer node and GameScreen fields (docs/8-player/01-split-screen.md).
constexpr uint32_t kRendererScreen = 0x10;
constexpr uint32_t kScreenIndex = 0x68;
constexpr uint32_t kScreenWidth = 0x08;
constexpr uint32_t kScreenHeight = 0x0C;
constexpr uint32_t kScreenX = 0x40;
constexpr uint32_t kScreenY = 0x44;
constexpr uint32_t kScreenFlags = 0x34;

// ClipInfoMgr: +0x10 ClipInfo pool (0x24 bytes each), +0x18 used count; per-screen flags u8[4] at +0x20.
constexpr uint32_t kClipPool = 0x10;
constexpr uint32_t kClipUsed = 0x18;
constexpr uint32_t kClipStride = 0x24;
constexpr uint32_t kClipFlags = 0x20;
constexpr uint32_t kClipMaxEntries = 512;
constexpr uint32_t kClipFlagCulled = 0x01;

// ModelDirector main screen mask: bit (16 + screen) in the u32 at +4.
constexpr uint32_t kModelScreenMask = 0x4;

// Local player count picked on the main menu's Multiplayer buttons (2-8; 0 = none picked yet).
// 5-8 come from the buttons this mode adds; they start a 4-player race with 8 screens, with
// players 5-N on pads 5-8 (see "Main menu: 5-8 player buttons").
uint32_t g_menuPlayers = 0;
} // namespace
uint32_t EightViewMenuPlayers(); // below: the menu pick, or the test pick MKW_TEST_MENU_PLAYERS
namespace {

bool Enabled() {
    static const bool enabled = [] {
        const char* text = std::getenv("MKW_EIGHT_VIEW");
        const bool on = text != nullptr && std::strcmp(text, "0") != 0;
        if (on) {
            RT_LOGF("eight-view", "enabled: multiplayer VS races get doubled screens\n");
        }
        return on;
    }();
    // The test pick (MKW_TEST_MENU_PLAYERS=5..8) turns the mode on like the menu's 5-8 Players
    // buttons; before, a test boot raced in the plain 4-player split.
    return enabled || g_menuPlayers > 4 || EightViewMenuPlayers() > 4;
}
} // namespace

// Whether the main menu's 5-8 Players buttons turned this mode on (for the frame-rate default in
// split_screen_experiment.cpp).
bool EightViewMenuPicked() {
    // The test pick MKW_TEST_MENU_PLAYERS=5..8 too, so test boots get the same frame-rate default
    // (auto) as the menu's 5-8 Players buttons instead of the game's 30 fps split screen.
    return g_menuPlayers > 4 || EightViewMenuPlayers() > 4;
}

// The main menu's player-count pick (2-8; 0 = none yet), for eight_view_picks.cpp.
uint32_t EightViewMenuPlayers() {
    // Test switch MKW_TEST_MENU_PLAYERS=5..8: the menus behave as after that pick (for booting
    // straight into a menu section with MKW_BOOT_SECTION).
    static const uint32_t s_test = [] {
        const char* v = std::getenv("MKW_TEST_MENU_PLAYERS");
        const uint32_t n = v != nullptr ? static_cast<uint32_t>(std::strtoul(v, nullptr, 10)) : 0u;
        return n >= 5 && n <= 8 ? n : 0u;
    }();
    return g_menuPlayers != 0 ? g_menuPlayers : s_test;
}

namespace {

struct State {
    bool active = false;
    bool assigned = false; // spectated racers' screens and hudPlayerIds[4..7] written
    uint32_t nativeScreens = 0;
    uint32_t screens = 0;
    uint32_t savedCupId = 0;
    std::array<uint8_t, kPlayerCount> spectated{}; // racers given a screen by this mode
    uint32_t spectatedCount = 0;
};
State g_state;

// The race scenario (mkw/guest_types.h). Scenario() is the typed view; Racedata(), RaceScenario() and
// PlayerEntry() give the same addresses for the parts not moved onto the typed layer yet
// (docs/8-player/27-typed-structs.md). Racedata() and RaceScenario() are 0 when the global isn't a
// guest pointer.
mkw::RaceScenario Scenario() { return mkw::Racedata::Get().Race(); }
uint32_t Racedata() { return mkw::Racedata::Get().Address(); }
uint32_t RaceScenario() { return Scenario().Address(); }
uint32_t PlayerEntry(uint32_t scenario, uint32_t index) { return mkw::RaceScenario(scenario).Player(index).Address(); }

// settings.modeFlags bit 0x2: teams (team VS, every battle). RacedataScenario::AreTeamsEnabled (USA
// 0x8052C3C4). With teams the game colours results rows, HUD, balloons and minimap by team.
// MKW_EIGHT_VIEW_BATTLE=1 (off by default until playtested): offline battle (gameMode 3, Balloon
// Battle and Coin Runners) gets the 8-player screens too. docs/8-player/24-battle-mode.md.
constexpr uint32_t kGameModeBattle = 3;
bool BattleSwitch() {
    static const bool on = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_BATTLE");
        return v != nullptr && std::strcmp(v, "0") != 0;
    }();
    return on;
}
// The race modes the 8-player screens apply to: VS, and offline battle with the switch.
bool ModeSupported(uint32_t gameMode) {
    return gameMode == kGameModeVs || (gameMode == kGameModeBattle && BattleSwitch());
}

bool TeamsOn() {
    const mkw::RaceScenario scenario = Scenario();
    return scenario.Valid() && scenario.Settings().ModeFlags().Has(mkw::Settings::kModeFlagTeams);
}

bool IsLocalRacer(uint32_t index) {
    const mkw::RaceScenario scenario = Scenario();
    return scenario.Valid() && index < kPlayerCount && scenario.Player(index).IsLocal();
}

using mkw::IsGuestPointer; // MEM1 or MEM2 (mkw/guest_types.h)

// Whether a racer is one of the CPUs followed by screens 4-7.
bool IsSpectated(uint32_t player) {
    for (uint32_t i = 0; i < g_state.spectatedCount; ++i) {
        if (g_state.spectated[i] == player) {
            return true;
        }
    }
    return false;
}
} // namespace

// The rest of the 8-player mode, split by topic on Dec 3, 2026 (docs/8-player/README.md, "Code layout").
// The parts are compiled here, in this order, as one translation unit: they share this file's state
// and helpers, and later parts use what earlier ones define.
#include "eight_view/screens.part.h"
#include "eight_view/detail_culling.part.h"
#include "eight_view/hud.part.h"
#include "eight_view/tv_tower_rows.part.h"
#include "eight_view/divider.part.h"
#include "eight_view/name_balloons.part.h"
#include "eight_view/lakitu.part.h"
#include "eight_view/audio_3d.part.h"
#include "eight_view/wipe.part.h"
#include "eight_view/audio_2d.part.h"
#include "eight_view/items.part.h"
#include "eight_view/tv_director.part.h"
#include "eight_view/tv_tower.part.h"
#include "eight_view/results_music.part.h"
#include "eight_view/pads.part.h"
#include "eight_view/reconnect.part.h"
#include "eight_view/race_input.part.h"
#include "eight_view/main_menu.part.h"
#include "eight_view/per_race_state.part.h"
