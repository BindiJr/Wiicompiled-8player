// 8-player split screen (docs/8-player/06-eight-view-mode.md, 08-eight-controllers.md).
//
// On with the main menu's 5-8 Players buttons (added below) or MKW_EIGHT_VIEW=1. When a multiplayer
// VS race starts (2-4 local players), the screen count is doubled: 2 players get 4 screens, 3 or 4
// players get 8. The extra screens follow the first CPU racers that have no screen; with pads 5-8
// (a 5-8 Players pick, or MKW_EIGHT_VIEW_PADS=1) those racers are driven by extra controllers and
// become local players. Each patch below handles one place the game assumes at most four screens or
// players; see the docs for the evidence behind each one, and 09-audit.md for what is still open.

#include "abi_bridge.h"
#include "hle/input/pad_hle.h"
#include "env_switches.h"
#include "eight_view_pads.h"
#include "eight_view_hud_tune.h"
#include "eight_view_race_table.h"
#include "eight_view_tv_board.h"
#include "guest_abi/guest_region.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "mkw/guest_types.h"
#include "runtime_log.h"

#include <aurora/gfx.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

void ClearHudControls();
// The saved 8-player settings (Config.toml [eight_player]), from split_screen_experiment.cpp: this file
// doesn't include runtime_config.h, which pulls in windows.h and its macros (near, far, ...).
bool EightPlayerSettingSpectatorScreens();
bool EightPlayerSettingSpectatorPads();
bool EightPlayerSettingSixScreen();
bool EightPlayerSettingBattle();
uint32_t EightPlayerSettingHudSize(); // [eight_player] hud_size, percent

namespace {

// Race scenario fields still read raw by coin_matrix.part.h (kPlayerScreen, kPlayerType, kTypeNone, with
// PlayerEntry below); everything else uses mkw/guest_types.h. docs/8-player/27-typed-structs.md.
constexpr uint32_t kPlayerScreen = 0x5;     // s8, -1 when the racer has no screen
constexpr uint32_t kPlayerType = 0x10;      // u32: 0 local, 1 CPU, 5 none
constexpr uint32_t kPlayerCount = 12;
constexpr uint32_t kGameModeVs = 1;
constexpr uint32_t kTypeNone = 5;

// Local player count picked on the main menu's Multiplayer buttons (2-8; 0 = none picked yet).
// 5-8 come from the buttons this mode adds; they start a 4-player race with 8 screens, with
// players 5-N on pads 5-8 (see "Main menu: 5-8 player buttons").
uint32_t g_menuPlayers = 0;
} // namespace
uint32_t EightViewMenuPlayers(); // below: the menu pick, or the test pick MKW_TEST_MENU_PLAYERS
uint32_t EightViewMenuTwelvePlayers(); // main_menu.part.h: the 9-12 Players pick (0 = none)
namespace {

// An 8-player switch: its MKW_EIGHT_VIEW* environment variable when set (test runs; "0" is off),
// else the saved setting (Config.toml [eight_player], the F10 bar's "8 players" menu).
bool EnvOrSetting(const char* name, bool setting) {
    const char* v = EnvSwitches::Get(name);
    return v != nullptr && *v != 0 ? std::strcmp(v, "0") != 0 : setting;
}

// The settings apply from the next race: while a race runs in 8-view (g_state.active) each one keeps
// the value it had when the race was set up. Changing pads or screens mid-race left players 5-8's pads
// unread, so a reconnect screen opened for them could never close (user playtest Dec 3, 2026).
bool RaceSetting(bool& kept, bool now);

bool Enabled() {
    // 2-4 player races use the game's own split screen (user, Dec 6, 2026: "no reason for 4 players to
    // have 8 screens"). MKW_EIGHT_VIEW=1 is kept as a test switch only: the headless checks race 4
    // players plus 4 CPU-driven "players 5-8" with it. [eight_player] spectator_screens is no longer read.
    static bool s_kept = false;
    const bool enabled = RaceSetting(s_kept, EnvOrSetting("MKW_EIGHT_VIEW", false));
    static bool s_logged = false;
    if (enabled && !s_logged) {
        s_logged = true;
        RT_LOGF("eight-view", "enabled: multiplayer VS races get doubled screens\n");
    }
    // The test pick (MKW_TEST_MENU_PLAYERS=5..8) turns the mode on like the menu's 5-8 Players
    // buttons; before, a test boot raced in the plain 4-player split.
    return enabled || g_menuPlayers > kNativeLocals || EightViewMenuPlayers() > kNativeLocals;
}
} // namespace

// Whether the main menu's 5-8 Players buttons turned this mode on (for the frame-rate default in
// split_screen_experiment.cpp).
bool EightViewMenuPicked() {
    // The test pick MKW_TEST_MENU_PLAYERS=5..8 too, so test boots get the same frame-rate default
    // (auto) as the menu's 5-8 Players buttons instead of the game's 30 fps split screen.
    return g_menuPlayers > kNativeLocals || EightViewMenuPlayers() > kNativeLocals;
}

// The main menu's player-count pick (2-8; 0 = none yet), for eight_view_picks.cpp.
uint32_t EightViewMenuPlayers() {
    // Test switch MKW_TEST_MENU_PLAYERS=5..8: the menus behave as after that pick (for booting
    // straight into a menu section with MKW_BOOT_SECTION). 9..12 is a 9-12 Players pick: 8 on the
    // menus (EightViewMenuTwelvePlayers, main_menu.part.h, has the count).
    static const uint32_t s_test = [] {
        const char* v = EnvSwitches::Get("MKW_TEST_MENU_PLAYERS");
        const uint32_t n = v != nullptr ? static_cast<uint32_t>(std::strtoul(v, nullptr, 10)) : 0u;
        return n > kEightLocals && n <= kMaxLocals ? kEightLocals : (n > kNativeLocals && n <= kEightLocals ? n : 0u);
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

bool RaceSetting(bool& kept, bool now) {
    if (!g_state.active) {
        kept = now;
    }
    return kept;
}

// The race scenario (mkw/guest_types.h). Scenario() is the typed view; RaceScenario() and PlayerEntry()
// give the same addresses for the parts not moved onto the typed layer yet
// (docs/8-player/27-typed-structs.md). RaceScenario() is 0 when the Racedata global isn't a guest pointer.
mkw::RaceScenario Scenario() { return mkw::Racedata::Get().Race(); }
uint32_t RaceScenario() { return Scenario().Address(); }
uint32_t PlayerEntry(uint32_t scenario, uint32_t index) { return mkw::RaceScenario(scenario).Player(index).Address(); }

// settings.modeFlags bit 0x2: teams (team VS, every battle). RacedataScenario::AreTeamsEnabled (USA
// 0x8052C3C4). With teams the game colours results rows, HUD, balloons and minimap by team.
// Offline battle (gameMode 3, Balloon Battle and Coin Runners) gets the 8-player screens with the
// [eight_player] battle setting (on by default since the team menu is done, Dec 5 2026); battle = false
// or MKW_EIGHT_VIEW_BATTLE=0 turns it off.
// docs/8-player/24-battle-mode.md.
constexpr uint32_t kGameModeBattle = 3;
bool BattleSwitch() {
    static bool s_kept = false;
    return RaceSetting(s_kept, EnvOrSetting("MKW_EIGHT_VIEW_BATTLE", EightPlayerSettingBattle()));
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

// Scratch storage for draw hooks that run every frame (audit C4): the hook's vector keeps its capacity
// between calls instead of allocating each time. A nested or interleaved call of the same hook (none
// is expected; guest code can switch fibers) gets a vector of its own. Tag: a type local to the hook.
template <typename T, typename Tag>
class ScratchVector {
public:
    ScratchVector() : m_nested(s_depth++ > 0) { Get().clear(); }
    ~ScratchVector() { --s_depth; }
    ScratchVector(const ScratchVector&) = delete;
    ScratchVector& operator=(const ScratchVector&) = delete;
    std::vector<T>& Get() { return m_nested ? m_own : s_shared; }

private:
    static inline thread_local std::vector<T> s_shared;
    static inline thread_local int s_depth = 0;
    bool m_nested;
    std::vector<T> m_own;
};

// The rest of the 8-player mode, split by topic on Dec 3, 2026 (docs/8-player/README.md, "Code layout").
// The parts are compiled here, in this order, as one translation unit: they share this file's state
// and helpers, and later parts use what earlier ones define.
#include "eight_view/race_table.part.h"
#include "eight_view/screens.part.h"
#include "eight_view/coin_matrix.part.h"
#include "eight_view/detail_culling.part.h"
#include "eight_view/hud.part.h"
#include "eight_view/hud_layout.part.h"
#include "eight_view/coin_stacks.part.h"
#include "eight_view/tv_tower_rows.part.h"
#include "eight_view/divider.part.h"
#include "eight_view/name_balloons.part.h"
#include "eight_view/lakitu.part.h"
#include "eight_view/audio_3d.part.h"
#include "eight_view/wipe.part.h"
#include "eight_view/audio_2d.part.h"
#include "eight_view/items.part.h"
#include "eight_view/heap_check.part.h"
#include "eight_view/tv_director.part.h"
#include "eight_view/tv_tower.part.h"
#include "eight_view/results_music.part.h"
#include "eight_view/pads.part.h"
#include "eight_view/reconnect.part.h"
#include "eight_view/race_input.part.h"
#include "eight_view/main_menu.part.h"
#include "eight_view/per_race_state.part.h"

// F10's live HUD tuning (eight_view_hud_tune.h).
EightViewHudTuning* EightViewHudTune() { return &g_hudTune; }
void EightViewHudTuneReset() { g_hudTune = MakeHudTune(); }
