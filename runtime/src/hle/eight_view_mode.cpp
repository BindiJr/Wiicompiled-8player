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

const uint32_t kRacedataPtr = MKW_GADDR(809BD728);
// Copy of the race screen count written by ScnMgr::InitScn (USA 0x808B0540). It has no entry in
// guest_versions.inc, so derive it from its neighbour: the GameScreen vtable (PAL 0x808B4C20,
// USA 0x808B0570) sits 0x30 above it. ClipInfoMgr_Update checks the value before trusting it.
const uint32_t kGlobalScreenCount = MKW_GADDR(808B4C20) - 0x30u;

// Race scenario (Racedata+0x20) layout.
constexpr uint32_t kRaceScenario = 0x20;
constexpr uint32_t kScreenCount = 0x5;      // u8, also read as Racedata+0x25
constexpr uint32_t kLocalCount = 0x6;       // u8
constexpr uint32_t kPlayers = 0x8;
constexpr uint32_t kPlayerSize = 0xF0;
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

uint32_t Racedata() { return Memory::Read32(kRacedataPtr); }
uint32_t RaceScenario() {
    const uint32_t racedata = Racedata();
    return racedata == 0 ? 0 : racedata + kRaceScenario;
}
uint32_t PlayerEntry(uint32_t scenario, uint32_t index) { return scenario + kPlayers + index * kPlayerSize; }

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
    const uint32_t scenario = RaceScenario();
    return scenario != 0 && (Memory::Read32(scenario + 0xB48 + 0x28) & 0x2u) != 0;
}

bool IsLocalRacer(uint32_t index) {
    const uint32_t scenario = RaceScenario();
    return scenario != 0 && index < kPlayerCount &&
           Memory::Read32(PlayerEntry(scenario, index) + kPlayerType) == kTypeLocal;
}

bool IsGuestPointer(uint32_t p); // with the HUD code below

// Whether a racer is one of the CPUs followed by screens 4-7.
bool IsSpectated(uint32_t player) {
    for (uint32_t i = 0; i < g_state.spectatedCount; ++i) {
        if (g_state.spectated[i] == player) {
            return true;
        }
    }
    return false;
}

// ---- Six-screen layout and the TV screen (docs/8-player/21-six-screen-layout.md) -----------------
// MKW_EIGHT_VIEW_SIX=1 (off by default until playtested): 5 and 6 players race on 6 screens in a 3x2
// grid, and a spare screen (5 players on 6 screens, 7 on 8) is a TV screen: its racer is the one the
// game itself would give a spare screen (the first present racer without one, as for the 3-player
// race's 4th screen), with the game's own automatic camera, no HUD controls and no Lakitu.
bool PadsForSpectators(); // with the pads 5-8 code below
uint32_t PadSlotCount();  // with the pads 5-8 code below

bool SixScreenSwitch() {
    static const bool on = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_SIX");
        const bool set = v != nullptr && *v != '\0' && std::strcmp(v, "0") != 0;
        if (set) {
            RT_LOGF("eight-view", "six-screen layout on: 5-6 players in 3x2, spare screens get the TV camera%c", 10);
        }
        return set;
    }();
    return on;
}

// The race's grid: 4x2 for 8 screens, 3x2 for 6. Screens fill row by row.
uint32_t GridColumns() { return g_state.screens == 6 ? 3u : 4u; }
uint32_t GridColumn(uint32_t screen) { return screen % GridColumns(); }
uint32_t GridRow(uint32_t screen) { return screen / GridColumns(); }
// A cell's width against a 4-player quadrant's (0.5 in 4x2, 2/3 in 3x2).
float CellScale() { return 2.0f / static_cast<float>(GridColumns()); }
// Where column `col` starts (col = GridColumns(): the right edge), in EFB units, across a width of
// `total` starting at `left`. The 4x2 grid's 152-unit cells already fall on whole units; the 3x2
// grid's do not (608 / 3), and the game's whole-unit scissors then left uncovered black strips
// (4 and 7 px at 2560 wide, plus 4 px at the right edge) beside the divider. So 3x2 columns start
// on whole units (203, 202 and 203 wide); MKW_EIGHT_VIEW_SIX_EVEN=1 keeps the old equal cells.
float CellEdge(float left, float total, uint32_t col) {
    static const bool s_even = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_SIX_EVEN");
        return v != nullptr && std::strcmp(v, "0") != 0;
    }();
    const float exact = total * static_cast<float>(col) / static_cast<float>(GridColumns());
    return left + (s_even ? exact : std::floor(exact + 0.5f));
}
// Which side of the screen a column is on: -1 left, 0 middle (3x2's middle column), +1 right.
int ColumnSide(uint32_t screen) {
    const uint32_t cols = GridColumns();
    const uint32_t col = GridColumn(screen);
    if (cols % 2 == 1 && col == cols / 2) {
        return 0;
    }
    return col < cols / 2 ? -1 : 1;
}
// Stereo pan by column, as the per-player sounds are placed: 4x2 -1, -0.4, +0.4, +1; 3x2 -1, 0, +1.
float ColumnPan(uint32_t screen) {
    if (GridColumns() == 3) {
        return static_cast<float>(ColumnSide(screen));
    }
    static constexpr float kPan4[4] = {-1.0f, -0.4f, 0.4f, 1.0f};
    return kPan4[GridColumn(screen) & 3u];
}

// The first TV screen (screens from it to the last are TV screens), or 0xFF when there is none.
uint32_t g_tvFirst = 0xFF;
bool IsTvScreen(uint32_t screen) { return g_state.active && screen >= g_tvFirst && screen < g_state.screens; }
// Whether a spectated racer (index into g_state.spectated) is on a TV screen.
bool IsTvIndex(uint32_t i) { return IsTvScreen(g_state.nativeScreens + i); }
bool IsTvRacer(uint32_t racer) {
    for (uint32_t i = 0; i < g_state.spectatedCount; ++i) {
        if (g_state.spectated[i] == racer && IsTvIndex(i)) {
            return true;
        }
    }
    return false;
}
// HUD slots: one per player screen (the TV screens get none, as the 3-player race's 4th screen).
uint32_t HudSlots() {
    const uint32_t all = g_state.nativeScreens + g_state.spectatedCount;
    return g_tvFirst < all ? g_tvFirst : all;
}

// Runs fn with the race screen count capped at four, for code that sizes fixed four-entry arrays
// from it.
template <typename Fn>
void WithScreenCountCapped(Fn&& fn) {
    const uint32_t scenario = RaceScenario();
    if (!g_state.active || scenario == 0) {
        fn();
        return;
    }
    const uint8_t saved = Memory::Read8(scenario + kScreenCount);
    Memory::Write8(scenario + kScreenCount, 4);
    fn();
    Memory::Write8(scenario + kScreenCount, saved);
}

// Runs fn with the race scenario's real cupId in place of hudPlayerIds[4..7].
template <typename Fn>
void WithRealCupId(Fn&& fn) {
    const uint32_t scenario = RaceScenario();
    if (!g_state.active || scenario == 0) {
        fn();
        return;
    }
    const uint32_t hud = Memory::Read32(scenario + kCupId);
    Memory::Write32(scenario + kCupId, g_state.savedCupId);
    fn();
    Memory::Write32(scenario + kCupId, hud);
}

} // namespace
void ClearExtraPads();     // with the pads 5-8 code below
void ResetPerRaceState();  // at the end of the file: per-race globals pointing into the race heap
void RestoreRacerTypes();  // with the pads 5-8 code below
namespace {

// Called when a race is set up and when the race scene exits: everything this file attached to the
// race scenario is put back. (Per-race globals are cleared by ResetPerRaceState at scene exit.)
void Deactivate(const char* why) {
    RestoreRacerTypes();
    ClearExtraPads();
    if (!g_state.active) {
        return;
    }
    const uint32_t scenario = RaceScenario();
    if (scenario != 0 && g_state.assigned) {
        Memory::Write32(scenario + kCupId, g_state.savedCupId);
        for (uint32_t i = 0; i < g_state.spectatedCount; ++i) {
            Memory::Write8(PlayerEntry(scenario, g_state.spectated[i]) + kPlayerScreen, 0xFF);
        }
    }
    g_state = {};
    g_tvFirst = 0xFF;
    ClearHudControls();
    RT_LOGF("eight-view", "deactivated (%s)\n", why);
}

// Gives the spectated racers their screens. Deferred until the camera manager is built: archive
// loading and kart/driver setup treat any racer with a screen (racer+0x5 or hudPlayerIds) as one
// that has hi-detail data loaded, which these CPUs do not.
void AssignSpectatorScreens() {
    const uint32_t scenario = RaceScenario();
    if (!g_state.active || g_state.assigned || scenario == 0) {
        return;
    }
    g_state.savedCupId = Memory::Read32(scenario + kCupId);
    for (uint32_t i = 0; i < g_state.spectatedCount; ++i) {
        const uint32_t slot = g_state.nativeScreens + i;
        Memory::Write8(PlayerEntry(scenario, g_state.spectated[i]) + kPlayerScreen, static_cast<uint8_t>(slot));
        Memory::Write8(scenario + kHudPlayerIds + slot, g_state.spectated[i]);
    }
    g_state.assigned = true;
    RT_LOGF("eight-view", "assigned screens %u-%u to spectated racers\n", g_state.nativeScreens,
            g_state.nativeScreens + g_state.spectatedCount - 1);
}

// Screens for a VS race with this many local players: the game's 2x2 layout for 2, the 4x2 grid
// for 3 or 4; with MKW_EIGHT_VIEW_SIX, the 3x2 grid for a 5 or 6 player pick (4 local players on the
// menus, players 5-6 on pads 5-6).
uint32_t ScreensFor(uint32_t locals) {
    if (locals == 2) {
        return 4u;
    }
    const uint32_t players = EightViewMenuPlayers();
    if (SixScreenSwitch() && locals == 4 && (players == 5 || players == 6)) {
        return 6u;
    }
    return 8u;
}

// The racers the extra screens follow, in screen order; returns how many (at most `extra`). The one
// rule for both Activate and the archive prediction (WillBeSpectated), which runs before the race
// scenario has its screens. By default the first racers in racer order that are neither local nor
// absent, which start at the back of the grid. MKW_EIGHT_VIEW_SPECTATE=front takes them from the
// other end of the order; a comma-separated list of racer numbers (1-12, e.g. "7,9,10,12") picks
// them (for testing mid-pack cases such as POW or Lightning).
// `screensSet`: the scenario has its screens (Activate), so racers that already have one are passed
// over too; the prediction runs before that and goes by type alone.
uint32_t PickSpectated(uint32_t scenario, uint32_t extra, std::array<uint8_t, kPlayerCount>& out,
                       bool screensSet = true) {
    static const std::vector<uint32_t> s_order = [] {
        std::vector<uint32_t> order;
        if (const char* pick = std::getenv("MKW_EIGHT_VIEW_SPECTATE"); pick != nullptr && *pick != '\0') {
            if (std::strcmp(pick, "front") == 0) {
                for (uint32_t i = kPlayerCount; i-- > 0;) {
                    order.push_back(i);
                }
            } else {
                for (const char* p = pick; *p != '\0' && order.size() < kPlayerCount;) {
                    char* end = nullptr;
                    const long n = std::strtol(p, &end, 10);
                    if (end == p) {
                        ++p;
                        continue;
                    }
                    if (n >= 1 && n <= static_cast<long>(kPlayerCount)) {
                        order.push_back(static_cast<uint32_t>(n - 1));
                    }
                    p = end;
                }
            }
        }
        if (order.empty()) {
            for (uint32_t i = 0; i < kPlayerCount; ++i) {
                order.push_back(i);
            }
        }
        return order;
    }();
    uint32_t count = 0;
    for (const uint32_t i : s_order) {
        if (count >= extra || count >= out.size()) {
            break;
        }
        const uint32_t player = PlayerEntry(scenario, i);
        const uint32_t type = Memory::Read32(player + kPlayerType);
        if (type == kTypeNone || type == kTypeLocal ||
            (screensSet && static_cast<int8_t>(Memory::Read8(player + kPlayerScreen)) >= 0)) {
            continue;
        }
        bool taken = false;
        for (uint32_t k = 0; k < count; ++k) {
            taken |= out[k] == i;
        }
        if (!taken) {
            out[count++] = static_cast<uint8_t>(i);
        }
    }
    return count;
}

void MakeSpectatorsLocalAtBuild(); // with the pads 5-8 code

void Activate() {
    const uint32_t scenario = RaceScenario();
    if (scenario == 0) {
        return;
    }
    const uint32_t screens = Memory::Read8(scenario + kScreenCount);
    const uint32_t locals = Memory::Read8(scenario + kLocalCount);
    const uint32_t gameMode = Memory::Read32(scenario + kGameMode);
    if (!ModeSupported(gameMode) || locals < 2 || screens < 2 || screens > 4) {
        RT_LOGF("eight-view", "not applied: gameMode=%u locals=%u screens=%u (needs VS, or battle with "
                "MKW_EIGHT_VIEW_BATTLE=1, with 2-4 local players)\n",
                gameMode, locals, screens);
        return;
    }
    State state;
    state.nativeScreens = screens;
    state.spectatedCount = PickSpectated(scenario, ScreensFor(screens) - screens, state.spectated);
    const uint32_t slot = screens + state.spectatedCount;
    if (slot == screens) {
        RT_LOGF("eight-view", "not applied: no racer without a screen to spectate\n");
        return;
    }
    // CalcDimensions has layouts for 1, 2, 3-4 and (ours) 6 and 8 screens; pad 5-7 up to the 8-grid
    // (or 5-6 up to the 6-grid when that is the rule's count).
    const uint32_t want = ScreensFor(screens);
    state.screens = slot <= 4 ? slot : (want == 6 && slot <= 6 ? 6u : 8u);
    // Only +0x5 changes. +0x7 (the raw count the kart and driver loaders read) keeps its 2-4 value:
    // setting it to 8 crashed DriverController::LoadBones on a table read past its end.
    Memory::Write8(scenario + kScreenCount, static_cast<uint8_t>(state.screens));
    state.active = true;
    g_state = state;
    // The TV screens: with the six-screen switch, every screen past players 5-N's.
    g_tvFirst = 0xFF;
    if (SixScreenSwitch() && PadsForSpectators()) {
        const uint32_t first = state.nativeScreens + PadSlotCount();
        if (first < state.screens) {
            g_tvFirst = first;
        }
    }
    RT_LOGF("eight-view", "race screens %u -> %u (%u local players, %u spectated CPUs)\n", screens,
            state.screens, locals, state.spectatedCount);
    if (g_tvFirst != 0xFF) {
        RT_LOGF("eight-view", "six-screen: %ux2 grid, screens %u-%u are TV screens (automatic camera, no HUD)%c",
                GridColumns(), g_tvFirst + 1, state.screens, 10);
    } else if (state.screens == 6) {
        RT_LOGF("eight-view", "six-screen: 3x2 grid, no TV screen%c", 10);
    }
    MakeSpectatorsLocalAtBuild();
}

int32_t CurrentScreenIndex(uint32_t renderer) {
    const uint32_t screen = Memory::Read32(renderer + kRendererScreen);
    return screen == 0 ? -1 : static_cast<int32_t>(Memory::Read32(screen + kScreenIndex));
}

// For screens 4-7 the ModelDirector mask bits collide with unrelated flags. Map them onto screen
// 0-3: a model visible on every human screen maps to one it is visible on, a screen-exclusive model
// (a player's own Lakitu, ink, ...) maps to a screen it is hidden on.
uint32_t RemapModelScreen(uint32_t modelDirector, uint32_t screen) {
    const uint32_t bits = (Memory::Read32(modelDirector + kModelScreenMask) >> 16) & 0xFu;
    if (bits == 0xFu) {
        return 0;
    }
    for (uint32_t i = 0; i < 4; ++i) {
        if ((bits & (1u << i)) == 0) {
            return i;
        }
    }
    return screen & 3u;
}

} // namespace

// Racedata::InitRace copies the menu scenario into the race scenario; the race is set up from
// that copy, so this is the last point before RaceScene loads anything.
void EightViewPicksBeforeInitRace(CpuContext* ctx, uint32_t racedata); // eight_view_picks.cpp
extern "C" void Racedata_InitRace_805302c4(CpuContext* ctx) {
    // Players 5-8's character, vehicle (eight_view_picks.cpp) into the menu scenario before it is copied.
    EightViewPicksBeforeInitRace(ctx, ctx->gpr[3]);
    Deactivate("new race");
    MKW_GUEST_NEXT(805302C4)(ctx);
    if (Enabled()) {
        Activate();
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x805302C4, Racedata_InitRace_805302c4, "Racedata_InitRace_805302c4");

void LogRaceEndSettings(const char* when);
void ClearResultRows();
extern "C" void RaceScene_OnExit_805549b0(CpuContext* ctx) {
    LogRaceEndSettings("race scene exit");
    ClearResultRows();
    Deactivate("race scene exit");
    // The race heap is torn down by OnExit, so pointers into it are dropped first. (State that the
    // teardown itself still needs, the spectator Lakitu holder and the 8-warning ItemWarningMgr, is
    // released by their destructor hooks.)
    ResetPerRaceState();
    MKW_GUEST_NEXT(805549B0)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805549B0, RaceScene_OnExit_805549b0, "RaceScene_OnExit_805549b0");

// One log line with the race settings the post-race pages choose from (team mode, cup, the
// screen/player-id table), at race finish and when the race scene exits.
void LogRaceEndSettings(const char* when) {
    const uint32_t scenario = RaceScenario();
    if (!g_state.active || scenario == 0) {
        return;
    }
    const uint32_t settings = scenario + 0xB48;
    RT_LOGF("eight-view", "%s: gameMode %u gameType %u battleType %u modeFlags %08X cupId %08X race# %u "
            "screens %u locals %u hudIds %02X %02X %02X %02X | %02X %02X %02X %02X%c",
            when, Memory::Read32(settings + 0x08), Memory::Read32(settings + 0x0C), Memory::Read32(settings + 0x10),
            Memory::Read32(settings + 0x28), Memory::Read32(settings + 0x20), Memory::Read8(settings + 0x24),
            Memory::Read8(scenario + kScreenCount), Memory::Read8(scenario + kLocalCount),
            Memory::Read8(scenario + kHudPlayerIds + 0), Memory::Read8(scenario + kHudPlayerIds + 1),
            Memory::Read8(scenario + kHudPlayerIds + 2), Memory::Read8(scenario + kHudPlayerIds + 3),
            Memory::Read8(scenario + kHudPlayerIds + 4), Memory::Read8(scenario + kHudPlayerIds + 5),
            Memory::Read8(scenario + kHudPlayerIds + 6), Memory::Read8(scenario + kHudPlayerIds + 7), 10);
}

// Racedata::HandleRaceFinish? reads the race cupId, which hudPlayerIds[4..7] overwrite.
extern "C" void Racedata_HandleRaceFinish_80531f80(CpuContext* ctx) {
    LogRaceEndSettings("race finish");
    WithRealCupId([&] { MKW_GUEST_NEXT(80531F80)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x80531F80, Racedata_HandleRaceFinish_80531f80, "Racedata_HandleRaceFinish_80531f80");

// Racedata helper (MAP name "LoadNextGPTrack", PAL 0x80531FC8), called only by RaceCamera::Update
// with the camera's screen index: it returns 1 ("automatic camera") unless hudPlayerIds[screen] is
// a local racer. The automatic camera is the race-end TV camera that cuts between fixed track
// cameras, so the spectated CPUs on screens 4-7 were often tiny or out of shot. Give them the
// normal chase camera.
extern "C" void Racedata_IsAutoCameraSlot_80531fc8(CpuContext* ctx) {
    const uint32_t screen = ctx->gpr[4] & 0xFFu;
    MKW_GUEST_NEXT(80531FC8)(ctx);
    // A TV screen (MKW_EIGHT_VIEW_SIX) keeps the game's answer: its racer is a CPU, so automatic.
    if (g_state.active && screen >= g_state.nativeScreens && screen < g_state.screens && !IsTvScreen(screen)) {
        ctx->gpr[3] = 0;
    }
    static bool s_tvLogged = false;
    if (IsTvScreen(screen) && !s_tvLogged) {
        s_tvLogged = true;
        RT_LOGF("eight-view", "six-screen: TV screen %u camera: %s%c", screen + 1,
                ctx->gpr[3] != 0 ? "automatic (the game's own)" : "chase (the game said not automatic)", 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80531FC8, Racedata_IsAutoCameraSlot_80531fc8, "Racedata_IsAutoCameraSlot_80531fc8");

// GameScreen::CalcDimensions(screen, count): add a 4x2 grid for 8 screens and (MKW_EIGHT_VIEW_SIX)
// a 3x2 grid for 6.
constexpr float kEfbWidth = 608.0f; // the race EFB's width (its full-screen viewport is 608 x 456)
extern "C" void GameScreen_CalcDimensions_80566e38(CpuContext* ctx) {
    const uint32_t screen = ctx->gpr[3];
    const uint32_t count = ctx->gpr[4];
    const bool six = count == 6 && g_state.active && g_state.screens == 6;
    if (count != 8 && !six) {
        MKW_GUEST_NEXT(80566E38)(ctx);
        return;
    }
    const uint32_t cols = six ? 3u : 4u;
    ctx->gpr[4] = 1; // full-screen layout: fills in the TV-mode width and height
    MKW_GUEST_NEXT(80566E38)(ctx);
    const int32_t index = static_cast<int32_t>(Memory::Read32(screen + kScreenIndex));
    if (index < 0 || index >= static_cast<int32_t>(count)) {
        return;
    }
    const float total = Memory::ReadFloat32(screen + kScreenWidth);
    const float height = Memory::ReadFloat32(screen + kScreenHeight) / 2.0f;
    const uint32_t col = static_cast<uint32_t>(index) % cols;
    // These fields are in the screen canvas (880 wide); the game scales them to the 608-unit EFB,
    // keeping x's fraction but cutting the width to whole units (293.33 -> 202.44 at x, 202 wide).
    // So columns are placed by their EFB edges (CellEdge), converted back with a small margin:
    // x lands just past its edge and the width just over its whole-unit size.
    const float toCanvas = total / kEfbWidth;
    const float left = CellEdge(0.0f, kEfbWidth, col);
    const float right = CellEdge(0.0f, kEfbWidth, col + 1);
    const bool exact = std::floor(left) == left && std::floor(right) == right;
    const float x = exact ? (left + 0.001f) * toCanvas : left * toCanvas;
    Memory::WriteFloat32(screen + kScreenWidth, exact ? (right - left + 0.25f) * toCanvas : (right - left) * toCanvas);
    Memory::WriteFloat32(screen + kScreenHeight, height);
    Memory::WriteFloat32(screen + kScreenX, x);
    Memory::WriteFloat32(screen + kScreenY, height * static_cast<float>(static_cast<uint32_t>(index) / cols));
    Memory::Write16(screen + kScreenFlags, static_cast<uint16_t>(Memory::Read16(screen + kScreenFlags) | 1u));
}
REGISTER_NATIVE_WRAPPER_AS(0x80566E38, GameScreen_CalcDimensions_80566e38, "GameScreen_CalcDimensions_80566e38");

namespace {
void ClearHiddenDriverModels();                 // with the full-detail code below
void MakeSpectatorDriverSingle(uint32_t ctrl);  // with the full-detail code below
bool SpectatorDetail();                         // with the full-detail code below
bool HasFullArchive(uint32_t player);           // with the full-detail code below
bool FullDetailDriver(uint32_t player);         // with the full-detail code below
// For screens 4-7: where the screen check reads a model's camera distance, and the real one.
bool SpectatorDistance(uint32_t md, uint32_t screen, uint32_t& addr, uint32_t& value);
} // namespace

// Kart::Manager::__ct builds every kart and driver. Kart, model and driver setup check "does this
// racer have a screen" in several places (BRRESHandle, DriverController::Load/LoadModels/
// LoadBones, Kart::Part::CreateModelDirectors) and pick hi-detail data that RaceScene::OnEnter only
// loaded for local humans. Build the spectated CPUs as the screenless CPUs they were loaded as, and
// give them their screens back afterwards; cameras follow hudPlayerIds, not this field.
extern "C" void Kart_Manager_ct_8058fb2c(CpuContext* ctx) {
    ClearHiddenDriverModels();
    const uint32_t scenario = RaceScenario();
    if (!g_state.active || scenario == 0) {
        MKW_GUEST_NEXT(8058FB2C)(ctx);
        return;
    }
    // Normally the screens are not assigned yet (see AssignSpectatorScreens); if the camera manager
    // was built first, hide them for the duration.
    const bool assigned = g_state.assigned;
    std::array<uint8_t, kPlayerCount> screens{};
    uint32_t hud = 0;
    if (assigned) {
        for (uint32_t i = 0; i < g_state.spectatedCount; ++i) {
            const uint32_t player = PlayerEntry(scenario, g_state.spectated[i]) + kPlayerScreen;
            screens[i] = Memory::Read8(player);
            Memory::Write8(player, 0xFF);
        }
        hud = Memory::Read32(scenario + kCupId);
        Memory::Write32(scenario + kCupId, g_state.savedCupId);
    }
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(8058FB2C)(ctx); });
    if (assigned) {
        for (uint32_t i = 0; i < g_state.spectatedCount; ++i) {
            Memory::Write8(PlayerEntry(scenario, g_state.spectated[i]) + kPlayerScreen, screens[i]);
        }
        Memory::Write32(scenario + kCupId, hud);
    }
}

// RaceScene::OnEnter loads the kart archives by racer type: local racers get the hi-detail archive
// plus the "_4" one, CPUs only "_4". Spectated CPUs get a camera, and kart/driver setup then
// treats them like screen owners (via the camera link, not just racer+0x5), so load their
// archives as a local racer's. Native screen count for the rest of the LOD choice.
extern "C" void RaceScene_OnEnter_80553c50(CpuContext* ctx) {
    const uint32_t scenario = RaceScenario();
    if (!g_state.active || scenario == 0) {
        MKW_GUEST_NEXT(80553C50)(ctx);
        return;
    }
    std::array<uint32_t, kPlayerCount> types{};
    for (uint32_t i = 0; i < g_state.spectatedCount; ++i) {
        const uint32_t player = PlayerEntry(scenario, g_state.spectated[i]) + kPlayerType;
        types[i] = Memory::Read32(player);
        Memory::Write32(player, kTypeLocal);
    }
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(80553C50)(ctx); });
    for (uint32_t i = 0; i < g_state.spectatedCount; ++i) {
        Memory::Write32(PlayerEntry(scenario, g_state.spectated[i]) + kPlayerType, types[i]);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80553C50, RaceScene_OnEnter_80553c50, "RaceScene_OnEnter_80553c50");

// RaceCameraMgr::__ct makes one camera per screen, following hudPlayerIds[screen].
extern "C" void RaceCameraMgr_ct_805a8468(CpuContext* ctx) {
    AssignSpectatorScreens();
    MKW_GUEST_NEXT(805A8468)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805A8468, RaceCameraMgr_ct_805a8468, "RaceCameraMgr_ct_805a8468");
REGISTER_NATIVE_WRAPPER_AS(0x8058FB2C, Kart_Manager_ct_8058fb2c, "Kart_Manager_ct_8058fb2c");

// DriverController::Load: driver limb setup reads the global screen count too and panicked in
// DriverLimbs::__ct at 8. Load drivers with the global count at four.
extern "C" void DriverController_Load_807c8758(CpuContext* ctx) {
    const uint32_t global = g_state.active ? Memory::Read32(kGlobalScreenCount) : 0;
    const uint32_t ctrl = ctx->gpr[3];
    if (global != g_state.screens || global <= 4) {
        MKW_GUEST_NEXT(807C8758)(ctx);
        MakeSpectatorDriverSingle(ctrl);
        return;
    }
    Memory::Write32(kGlobalScreenCount, 4);
    MKW_GUEST_NEXT(807C8758)(ctx);
    Memory::Write32(kGlobalScreenCount, global);
    MakeSpectatorDriverSingle(ctrl);
}
REGISTER_NATIVE_WRAPPER_AS(0x807C8758, DriverController_Load_807c8758, "DriverController_Load_807c8758");

// Kart::BRRESHandle::__ct(handle, ..., playerId in r6). A screen owner gets two kart models, one
// shown only on its own screen and one on every other screen, toggled with ModelDirector screen
// bits that collide with flag bits above screen 3. Other CPUs get the LOD model only (+0x11). A
// spectated racer gets the single full-detail model drawn on every screen (neither flag, as in
// single player); its full archive is loaded by ArchiveMgr_LoadKartArchive below.
extern "C" void Kart_BRRESHandle_ct_80576b3c(CpuContext* ctx) {
    const uint32_t handle = ctx->gpr[3];
    const uint32_t player = ctx->gpr[6] & 0xFFu;
    MKW_GUEST_NEXT(80576B3C)(ctx);
    // Spectated racers too when they are built as local players (MKW_EXP_LOCAL_AT_BUILD): their
    // screen is hidden while Kart::Manager::__ct runs, so the game picks the LOD body for them.
    if (g_state.active && (!IsLocalRacer(player) || IsSpectated(player))) {
        Memory::Write8(handle + 0x12, 0); // no second (owner-screen) model
        Memory::Write8(handle + 0x11, FullDetailDriver(player) ? 0 : 1);
    }
}

// ---- Full detail for the spectated racers ------------------------------------------------------
// Screens 5-8 follow CPUs, which the game builds in low detail: the "_4" archive only, an LOD
// kart and a low-detail driver. Up close in a chase camera that shows. Four things change that:
//   - ArchiveMgr::LoadKartArchive gets kind 0 (full + LOD) instead of 2 (LOD only) for them;
//   - their kart is the single full-detail model (BRRESHandle above);
//   - DriverMgr::IsPlayerComputer answers "full detail" for them;
//   - the full-detail driver's model pair is made into one model drawn everywhere.
// MKW_EIGHT_VIEW_KART_DETAIL=0 keeps the low-detail setup.
namespace {
bool KartDetailWanted() {
    static const bool on = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_KART_DETAIL");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    return on;
}

bool SpectatorDetail() { return KartDetailWanted() && g_state.active; }

// Low-detail driver models of spectated racers, kept hidden on every screen.
std::vector<uint32_t> g_hiddenDriverModels;

// The archive kind last loaded for each racer (0 = full + LOD, 2 = LOD only, 0xFF = not seen).
// The full-detail setup is only used for a spectated racer whose full archive really was loaded:
// a race started from the menus can load the archives through another path, and building a
// full-detail driver without its data panics in DriverLimbs.
std::array<uint8_t, kPlayerCount> g_archiveKind = [] {
    std::array<uint8_t, kPlayerCount> a{};
    a.fill(0xFF);
    return a;
}();

bool HasFullArchive(uint32_t player) { return player < kPlayerCount && g_archiveKind[player] == 0; }

// The one decision "this spectated racer gets the full-detail kart and driver", used by the kart
// model (BRRESHandle), the driver setup (IsPlayerComputer) and the driver's model pair
// (MakeSpectatorDriverSingle), so the three can't disagree.
bool FullDetailDriver(uint32_t player) { return SpectatorDetail() && IsSpectated(player) && HasFullArchive(player); }
void ClearHiddenDriverModels() { g_hiddenDriverModels.clear(); }
} // namespace

// ArchiveMgr::LoadKartArchive(mgr, playerId, kart, character, ?, kind in r8, ...) (USA 0x8053B900),
// called by RaceScene::OnEnter: kind 0 = full + LOD archives, 2 = "_4" (LOD) only.
// In a race started from the menus the archives are loaded before 8-view is switched on (the race
// scenario only gets its screen count on a later Racedata::InitRace), so the racers it will spectate
// are predicted here with Activate's rule: the first racers in order with no screen, one per extra
// screen (8 screens for 3-4 local players, 4 for 2).
bool WillBeSpectated(uint32_t player) {
    if (g_state.active || !Enabled() || !KartDetailWanted()) {
        return false;
    }
    const uint32_t scenario = RaceScenario();
    if (scenario == 0 || !ModeSupported(Memory::Read32(scenario + kGameMode))) {
        return false;
    }
    const uint32_t locals = Memory::Read8(scenario + kLocalCount);
    if (locals < 2 || locals > 4) {
        return false;
    }
    std::array<uint8_t, kPlayerCount> predicted{};
    const uint32_t count = PickSpectated(scenario, ScreensFor(locals) - locals, predicted, false);
    for (uint32_t i = 0; i < count; ++i) {
        if (predicted[i] == player) {
            return true;
        }
    }
    return false;
}

// The course flyover's racers for pads 5-8: in that pre-8-view scene (camera mode 5, see
// WillBeSpectated), the racer pad 5+i will drive is predicted[i]. Returns that i, or -1.
constexpr uint32_t kCameraMode = 0xB48 + 0xC; // settings.cameraMode: 5 = the course flyover
int32_t FlyoverPadSlot(uint32_t player) {
    // MKW_EIGHT_VIEW_FLYOVER_PADS=0 leaves the flyover's racers 5-8 without pads (no A skip from them).
    static const bool s_on = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_FLYOVER_PADS");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    if (!s_on || g_state.active || !Enabled()) {
        return -1;
    }
    const uint32_t scenario = RaceScenario();
    if (scenario == 0 || !ModeSupported(Memory::Read32(scenario + kGameMode)) ||
        Memory::Read32(scenario + kCameraMode) != 5) {
        return -1;
    }
    const uint32_t locals = Memory::Read8(scenario + kLocalCount);
    if (locals < 2 || locals > 4) {
        return -1;
    }
    std::array<uint8_t, kPlayerCount> predicted{};
    const uint32_t count = PickSpectated(scenario, ScreensFor(locals) - locals, predicted, false);
    for (uint32_t i = 0; i < count && i < 4; ++i) {
        if (predicted[i] == player) {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

extern "C" void ArchiveMgr_LoadKartArchive_80540e3c(CpuContext* ctx) {
    const uint32_t player = ctx->gpr[4];
    if ((SpectatorDetail() && IsSpectated(player)) || WillBeSpectated(player)) {
        ctx->gpr[8] = 0;
    }
    if (!g_state.active && player < kPlayerCount && Enabled()) {
        RT_LOGF("eight-view", "kart archive for racer %u before 8-view: kind %u%s%c", player + 1, ctx->gpr[8],
                WillBeSpectated(player) ? " (will be spectated)" : "", 10);
    }
    if (player < kPlayerCount) {
        g_archiveKind[player] = static_cast<uint8_t>(ctx->gpr[8]);
        if (g_state.active) {
            RT_LOGF("eight-view", "kart archive for racer %u: kind %u%s%c", player + 1, ctx->gpr[8],
                    IsSpectated(player) ? " (spectated)" : "", 10);
        }
    }
    MKW_GUEST_NEXT(80540E3C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80540E3C, ArchiveMgr_LoadKartArchive_80540e3c, "ArchiveMgr_LoadKartArchive_80540e3c");

// DriverMgr::IsPlayerComputer(playerId) (USA 0x807AEB5C; despite the name: 0 = low-detail driver).
// It answers 0 for a CPU-type racer with no screen, and the spectated racers only get their screens
// after the drivers are built. With 0, DriverController::Load sets the driver up for the low-detail
// model (+168) and the full model from the full archive is left unanimated (arms straight out).
extern "C" void DriverMgr_IsPlayerComputer_807bd5bc(CpuContext* ctx) {
    const uint32_t player = ctx->gpr[3];
    MKW_GUEST_NEXT(807BD5BC)(ctx);
    // Also before 8-view is on: a race from the menus first plays the course flyover in a scene
    // built before Activate (screen count 1), with the racers it will spectate already given their
    // full archives (ArchiveMgr_LoadKartArchive, WillBeSpectated). Set up as low-detail there, their
    // full models were drawn unanimated, arms straight out, through the whole flyover (audit T7a,
    // user playtest Dec 1, 2026). MKW_EIGHT_VIEW_FLYOVER_DETAIL=0 leaves that scene's answer.
    static const bool s_flyover = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_FLYOVER_DETAIL");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    const bool flyover = s_flyover && !g_state.active && WillBeSpectated(player) && HasFullArchive(player);
    if (FullDetailDriver(player) || flyover) {
        static std::array<bool, kPlayerCount> s_logged{};
        if (flyover && ctx->gpr[3] == 0 && player < kPlayerCount && !s_logged[player]) {
            s_logged[player] = true;
            RT_LOGF("eight-view", "driver: racer %u set up for full detail before 8-view (course flyover)%c",
                    player + 1, 10);
        }
        ctx->gpr[3] = 1;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x807BD5BC, DriverMgr_IsPlayerComputer_807bd5bc, "DriverMgr_IsPlayerComputer_807bd5bc");

// A full-detail driver comes as a pair of ModelDirectors (DriverController +0xD8 / +0xDC), flagged
// 0x100 (drawn on screens whose bit 0x10000 << screen is set: its owner's) and 0x200 (drawn where
// that bit is clear). Screens 4-7 have no usable bit (it collides with other flags), and three
// places fold or combine per-screen results over screens 0-3, so for a spectated racer the pair is
// turned into one model drawn everywhere: the full model loses 0x100, the low one becomes an
// owner-only model with no owner (see ModelDirector_ScreenCheck).
namespace {
void MakeSpectatorDriverSingle(uint32_t ctrl) {
    const uint32_t link = Memory::Read32(ctrl);
    const uint32_t accessor = IsGuestPointer(link) ? Memory::Read32(link) : 0;
    const uint32_t player = IsGuestPointer(accessor) ? Memory::Read8(accessor + 0x10) : 0xFFu;
    // Only a driver that was set up for full detail (DriverMgr::IsPlayerComputer answered 1): drawing
    // the full model of a driver set up for low detail shows it unanimated, arms straight out. Without
    // full detail the game's own pair stays, and the low-detail model is what screens 5-8 see.
    if (!FullDetailDriver(player)) {
        return;
    }
    for (const uint32_t offset : {0xD8u, 0xDCu}) {
        const uint32_t md = Memory::Read32(ctrl + offset);
        if (!IsGuestPointer(md)) {
            continue;
        }
        const uint32_t flags = Memory::Read32(md + kModelScreenMask);
        if ((flags & 0x100u) != 0) {
            Memory::Write32(md + kModelScreenMask, flags & ~0x300u);
        } else if ((flags & 0x200u) != 0) {
            Memory::Write32(md + kModelScreenMask, (flags & ~0x300u) | 0x100u);
            g_hiddenDriverModels.push_back(md);
        }
    }
}
} // namespace

// ModelDirector screen check (USA 0x80558F74; md in r3, screen in r4, flags at md+4): records in
// the model's per-screen mask whether it is drawn on that screen. For a 0x100 model that is "bit
// 0x10000 << screen is set"; for screens 4-7 that bit is one of the default flags (0x00B00000), so
// a hidden spectator driver model is checked with those bits cleared.
//
// The same check switches full and low detail by camera distance, read from the model's ClipInfo
// at +0x0C + 4 * screen: four floats, so for screens 4-7 it read the culling flags or the next
// ClipInfo, and a model's full and low-detail versions could both be drawn there. For those screens
// the distance from the spectator culling pass is put in that spot for the call.
extern "C" void ModelDirector_ScreenCheck_8055d2f4(CpuContext* ctx) {
    const uint32_t md = ctx->gpr[3];
    const uint32_t screen = ctx->gpr[4];
    uint32_t distanceAddr = 0;
    uint32_t distance = 0;
    uint32_t savedDistance = 0;
    if (g_state.active && screen >= 4 && screen < 8 && SpectatorDistance(md, screen, distanceAddr, distance)) {
        savedDistance = Memory::Read32(distanceAddr);
        Memory::Write32(distanceAddr, distance);
    }
    // Owner bits: no model is owned by screens 4-7 (their "0x10000 << screen" bits are default
    // flags 0x00B00000), so for those screens, and for a hidden spectator driver model on any
    // screen, the check runs with bits 16-23 clear: an owner's model is not drawn, its low-detail
    // stand-in is. (With the default bits read as ownership, a human's kart pair could end up with
    // neither model drawn on screens 4-7: only its shadow showed.)
    const bool hidden = !g_hiddenDriverModels.empty() &&
        std::find(g_hiddenDriverModels.begin(), g_hiddenDriverModels.end(), md) != g_hiddenDriverModels.end();
    const uint32_t flags = Memory::Read32(md + kModelScreenMask);
    const bool clearOwners = hidden || (g_state.active && screen >= 4 && (flags & 0x300u) != 0);
    if (clearOwners) {
        Memory::Write32(md + kModelScreenMask, flags & ~0x00FF0000u);
    }
    MKW_GUEST_NEXT(8055D2F4)(ctx);
    if (clearOwners) {
        Memory::Write32(md + kModelScreenMask, flags);
    }
    if (distanceAddr != 0) {
        Memory::Write32(distanceAddr, savedDistance);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8055D2F4, ModelDirector_ScreenCheck_8055d2f4, "ModelDirector_ScreenCheck_8055d2f4");
REGISTER_NATIVE_WRAPPER_AS(0x80576B3C, Kart_BRRESHandle_ct_80576b3c, "Kart_BRRESHandle_ct_80576b3c");

// ---- Culling for screens 4-7 -------------------------------------------------------------------
// ClipInfoMgr::Update builds one frustum per screen, for the global screen count of screens, into a
// four-entry table (manager +0x1C, 96 bytes each), taking screen i's camera from a camera list
// (PAL 0x809C1868: +4 count, +8 camera array). It then sets each object's ClipInfo flags[screen]
// (u8[4] at ClipInfo +0x20, bit 0 = culled). Neither table has room for screens 4-7.
//
// So Update runs twice: first with the camera list shifted four entries on, which fills slots 0-3
// with screens 4-7's culling, copied into g_spectatorClip; then normally, for screens 0-3. When a
// model is drawn on screen 4-7 (SetDisableDrawScnOptionsFromClipInfo), its saved flag is put in the
// slot the game reads for the duration of the call.
//
// MKW_EIGHT_VIEW_CULL=0 turns this off and clears every culled flag instead (nothing culled), the
// earlier behaviour, for comparison.
namespace {
const uint32_t kCameraList = MKW_GADDR(809C1868);
constexpr uint32_t kCameraListCount = 0x4;
constexpr uint32_t kCameraListArray = 0x8;
constexpr uint32_t kModelClipInfo = 0x44; // ModelDirector -> ClipInfo*

bool CullingDisabled() {
    static const bool off = [] {
        const char* value = std::getenv("MKW_EIGHT_VIEW_CULL");
        return value != nullptr && std::strcmp(value, "0") == 0;
    }();
    return off;
}

uint32_t g_clipPool = 0;
std::vector<std::array<uint8_t, 4>> g_spectatorClip; // per ClipInfo, flags for screens 4-7
std::vector<std::array<uint32_t, 4>> g_spectatorDistance; // per ClipInfo, distances for screens 4-7
constexpr uint32_t kClipDistances = 0x0C; // ClipInfo: f32[4], camera distance per screen
bool g_spectatorClipValid = false;

void ClearCulledFlags(uint32_t pool, uint32_t used) {
    for (uint32_t i = 0; i < used && i < kClipMaxEntries; ++i) {
        const uint32_t flags = pool + i * kClipStride + kClipFlags;
        for (uint32_t s = 0; s < 4; ++s) {
            const uint8_t value = Memory::Read8(flags + s);
            if (value & kClipFlagCulled) {
                Memory::Write8(flags + s, static_cast<uint8_t>(value & ~kClipFlagCulled));
            }
        }
    }
}

} // namespace

// ClipInfos whose screen 0 culled bit was cleared for the spectator screens (see below); screen 0
// itself still doesn't draw them.
std::vector<uint8_t> g_slot0Unculled;
std::vector<uint8_t> g_itemClip; // per ClipInfo: 1 when it belongs to an item object

extern "C" void ClipInfoMgr_Update_80787774(CpuContext* ctx) {
    g_spectatorClipValid = false;
    if (!g_state.active || g_state.screens <= 4) {
        MKW_GUEST_NEXT(80787774)(ctx);
        return;
    }
    const uint32_t manager = ctx->gpr[3];
    const uint32_t global = Memory::Read32(kGlobalScreenCount);
    if (global != g_state.screens) {
        static bool s_warned = false;
        if (!s_warned) {
            s_warned = true;
            RT_LOGF("eight-view", "global screen count reads %u, expected %u; not clamping ClipInfoMgr\n", global,
                    g_state.screens);
        }
        MKW_GUEST_NEXT(80787774)(ctx);
        return;
    }
    const uint32_t cameraCount = Memory::Read32(kCameraList + kCameraListCount);
    const uint32_t cameras = Memory::Read32(kCameraList + kCameraListArray);
    const bool spectatorPass = !CullingDisabled() && cameras != 0 && cameraCount >= g_state.screens;
    Memory::Write32(kGlobalScreenCount, 4);

    if (spectatorPass) {
        Memory::Write32(kCameraList + kCameraListArray, cameras + 4 * 4);
        MKW_GUEST_NEXT(80787774)(ctx);
        Memory::Write32(kCameraList + kCameraListArray, cameras);
        const uint32_t pool = Memory::Read32(manager + kClipPool);
        const uint32_t used = std::min(Memory::Read32(manager + kClipUsed), kClipMaxEntries);
        g_clipPool = pool;
        g_spectatorClip.resize(used);
        g_spectatorDistance.resize(used);
        for (uint32_t i = 0; i < used; ++i) {
            const uint32_t flags = pool + i * kClipStride + kClipFlags;
            const uint32_t distances = pool + i * kClipStride + kClipDistances;
            for (uint32_t s = 0; s < 4; ++s) {
                g_spectatorClip[i][s] = Memory::Read8(flags + s);
                g_spectatorDistance[i][s] = Memory::Read32(distances + s * 4);
            }
        }
        ctx->gpr[3] = manager;
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            RT_LOGF("eight-view", "culling screens 4-7 from cameras 4-7 (%u cameras, %u clip infos)\n", cameraCount,
                    used);
        }
    } else if (!CullingDisabled()) {
        static bool s_warned = false;
        if (!s_warned) {
            s_warned = true;
            RT_LOGF("eight-view", "camera list has %u cameras (array %08X); screens 4-7 not culled\n", cameraCount,
                    cameras);
        }
    }

    MKW_GUEST_NEXT(80787774)(ctx);
    Memory::Write32(kGlobalScreenCount, global);
    g_spectatorClipValid = spectatorPass && g_clipPool != 0;

    // Much of the game skips work for an object culled on all four screens (flags[0..3] all with
    // bit 0): it stops updating its shadow's position, its effects (e.g. the Bullet Bill's puffs)
    // and more, about 40 places. An object only screens 4-7 see is culled on all four, so a
    // spectator's own kart shadow stayed stuck in one spot and effects vanished there. So for an
    // object a spectator screen sees, screen 0's culled bit is cleared: the game keeps it up to
    // date. Screen 0 still doesn't draw it: SetDisableDrawScnOptionsFromClipInfo gets the real bit
    // back for screen 0 (drawing them all off camera halved the frame rate). Killed objects (bit
    // 0x20) are left alone.
    g_slot0Unculled.assign(g_spectatorClip.size(), 0);
    if (g_spectatorClipValid) {
        const uint32_t used = std::min(Memory::Read32(manager + kClipUsed), static_cast<uint32_t>(g_spectatorClip.size()));
        const uint32_t spectators = std::min(g_state.screens - 4u, 4u);
        // The spectated karts' positions (ClipInfo +0 points at its object's live position; the
        // racers' karts are the first 12 ClipInfos).
        // Only the racers on screens 4-7: one on screen 3 (3 local players) is culled by the game.
        std::array<std::array<float, 3>, 4> karts{};
        uint32_t kartCount = 0;
        for (uint32_t k = 0; k < g_state.spectatedCount && kartCount < karts.size(); ++k) {
            if (g_state.nativeScreens + k < 4) {
                continue;
            }
            const uint32_t pos = Memory::Read32(g_clipPool + g_state.spectated[k] * kClipStride);
            if (IsGuestPointer(pos)) {
                karts[kartCount++] = {Memory::ReadFloat32(pos), Memory::ReadFloat32(pos + 4), Memory::ReadFloat32(pos + 8)};
            }
        }
        // Racers' karts, and other objects close to a spectated kart (its held, trailing and dropped
        // items: a shell held behind a screens 5-8 racer was culled on all of slots 0-3 and so never
        // drawn). Not every object a spectator sees: updating all of those halved the frame rate.
        constexpr float kNearSpectated = 2500.0f;
        // Items on the track (bananas, fake item boxes, shells, ...) are kept up to date at any
        // distance: farther than kNearSpectated they popped in late on screens 5-8. They're cheap; a
        // few scenery objects aren't (with no distance limit for everything, Coconut Mall dropped to
        // 30 fps). Item::Manager (PAL 0x809C3618): 15 ObjHolders at +72, 36 bytes each (+4 the
        // objects, +16 their count); an item object's ClipInfo is at +164.
        g_itemClip.assign(used, 0);
        const uint32_t items = Memory::Read32(MKW_GADDR(809C3618));
        for (uint32_t k = 0; IsGuestPointer(items) && k < 15; ++k) {
            const uint32_t holder = items + 72 + k * 36;
            const uint32_t objects = Memory::Read32(holder + 4);
            const uint32_t count = std::min(Memory::Read32(holder + 16), 256u);
            for (uint32_t j = 0; IsGuestPointer(objects) && j < count; ++j) {
                const uint32_t obj = Memory::Read32(objects + j * 4);
                const uint32_t clip = IsGuestPointer(obj) ? Memory::Read32(obj + 164) : 0;
                if (clip >= g_clipPool && (clip - g_clipPool) % kClipStride == 0 &&
                    (clip - g_clipPool) / kClipStride < used) {
                    g_itemClip[(clip - g_clipPool) / kClipStride] = 1;
                }
            }
        }
        static bool s_itemsLogged = false;
        const auto itemCount = std::count(g_itemClip.begin(), g_itemClip.end(), uint8_t{1});
        if (!s_itemsLogged && itemCount > 0) {
            s_itemsLogged = true;
            RT_LOGF("eight-view", "culling: %d item objects kept up to date at any distance for screens 4-7%c",
                    static_cast<int>(itemCount), 10);
        }
        for (uint32_t i = 0; i < used; ++i) {
            const uint32_t addr = g_clipPool + i * kClipStride + kClipFlags;
            const uint32_t flags = Memory::Read32(addr);
            if ((flags & 0x01010101u) != 0x01010101u || (flags & 0x20202020u) != 0) {
                continue;
            }
            if (i >= kPlayerCount && g_itemClip[i] == 0) {
                const uint32_t pos = Memory::Read32(g_clipPool + i * kClipStride);
                if (!IsGuestPointer(pos)) {
                    continue;
                }
                const float x = Memory::ReadFloat32(pos), y = Memory::ReadFloat32(pos + 4), z = Memory::ReadFloat32(pos + 8);
                bool near = false;
                for (uint32_t k = 0; k < kartCount && !near; ++k) {
                    const float dx = x - karts[k][0], dy = y - karts[k][1], dz = z - karts[k][2];
                    near = dx * dx + dy * dy + dz * dz < kNearSpectated * kNearSpectated;
                }
                if (!near) {
                    continue;
                }
            }
            bool seen = false;
            for (uint32_t s = 0; s < spectators; ++s) {
                seen |= (g_spectatorClip[i][s] & kClipFlagCulled) == 0;
            }
            if (seen) {
                Memory::Write8(addr, static_cast<uint8_t>(Memory::Read8(addr) & ~kClipFlagCulled));
                g_slot0Unculled[i] = 1;
            }
        }
    }

    if (!spectatorPass) {
        // No per-screen data for screens 4-7: draw everything everywhere rather than borrow
        // another screen's culling.
        const uint32_t pool = Memory::Read32(manager + kClipPool);
        if (pool != 0) {
            ClearCulledFlags(pool, Memory::Read32(manager + kClipUsed));
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80787774, ClipInfoMgr_Update_80787774, "ClipInfoMgr_Update_80787774");

namespace {
// Index of a ModelDirector's ClipInfo in the saved spectator flags, or -1.
int32_t SpectatorClipIndex(uint32_t modelDirector) {
    if (!g_spectatorClipValid) {
        return -1;
    }
    const uint32_t clip = Memory::Read32(modelDirector + kModelClipInfo);
    if (clip < g_clipPool || (clip - g_clipPool) % kClipStride != 0 ||
        (clip - g_clipPool) / kClipStride >= g_spectatorClip.size()) {
        return -1;
    }
    return static_cast<int32_t>((clip - g_clipPool) / kClipStride);
}

bool SpectatorDistance(uint32_t md, uint32_t screen, uint32_t& addr, uint32_t& value) {
    const int32_t index = SpectatorClipIndex(md);
    if (index < 0 || static_cast<size_t>(index) >= g_spectatorDistance.size() || screen < 4 || screen >= 8) {
        return false;
    }
    addr = Memory::Read32(md + kModelClipInfo) + kClipDistances + screen * 4;
    value = g_spectatorDistance[static_cast<size_t>(index)][screen - 4];
    return true;
}
} // namespace

// The driver's "far from every camera" test. Each frame the DriverController (USA 0x807BC738) sets
// +180 when the nearest camera is farther than its limit (+172), with the nearest taken by this
// helper (USA 0x807838E8, its only caller): the least of the four distances in the driver's ClipInfo
// (+0x0C), screens 0-3's cameras only. A racer on screen 5-8 is near only its own camera, so its
// driver counted as far away: DriverController's trick call (vtable +28, USA 0x807C2E8C, from
// Kart::Trick::Start) does nothing while +180 is set, so its tricks had no trick animation (user
// playtest Nov 30, 2026, with MKW_EXP_LOCAL_AT_BUILD=1). Here screens 4-7's distances from the
// spectator culling pass count too. MKW_EIGHT_VIEW_DRIVER_NEAR=0 leaves the game's answer.
//
// A far driver also skips its animation (+180 is read in several DriverController updates, e.g.
// USA 0x807C3D38), as the game then draws its low-detail stand-in. A spectated racer's driver set
// up as one full model drawn on every screen (MakeSpectatorDriverSingle) has no stand-in: when far
// it was drawn unanimated, arms out, e.g. on screens 5-8 during the course flyover (audit T7a). So
// that driver always counts as near. The caller (USA 0x807BC738) holds the DriverController in r31.
extern "C" void Driver_NearestCameraDistance_80787d18(CpuContext* ctx) {
    const uint32_t clip = ctx->gpr[3];
    const uint32_t driver = ctx->gpr[31];
    MKW_GUEST_NEXT(80787D18)(ctx);
    static const bool s_on = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_DRIVER_NEAR");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    if (!s_on || !g_state.active) {
        return;
    }
    const mkw::DriverController drv(driver);
    if (drv.Valid() && drv.ClipPointer().Get() == clip) {
        const mkw::KartParams params = drv.Pointers().Params();
        const uint32_t player = params.Valid() ? params.PlayerIndex().Get() : 0xFFu;
        if (FullDetailDriver(player)) {
            ctx->fpr[1].d = 0.0;
            return;
        }
    }
    if (g_state.screens <= 4 || !g_spectatorClipValid || clip < g_clipPool ||
        (clip - g_clipPool) % kClipStride != 0) {
        return;
    }
    const size_t index = (clip - g_clipPool) / kClipStride;
    if (index >= g_spectatorDistance.size()) {
        return;
    }
    double nearest = ctx->fpr[1].d;
    for (uint32_t s = 0; s + 4 < g_state.screens && s < 4; ++s) {
        const uint32_t bits = g_spectatorDistance[index][s];
        float distance;
        std::memcpy(&distance, &bits, sizeof(distance));
        if (distance < nearest) {
            nearest = distance;
        }
    }
    ctx->fpr[1].d = nearest;
}
REGISTER_NATIVE_WRAPPER_AS(0x80787D18, Driver_NearestCameraDistance_80787d18, "Driver_NearestCameraDistance_80787d18");

// Runs a ClipInfo-driven visibility call for a hidden spectator driver model with the model
// marked culled on every screen, so the game switches it off like any model out of view.
bool RunCulledIfHiddenDriver(CpuContext* ctx, void (*next)(CpuContext*)) {
    const uint32_t md = ctx->gpr[3];
    if (g_hiddenDriverModels.empty() ||
        std::find(g_hiddenDriverModels.begin(), g_hiddenDriverModels.end(), md) == g_hiddenDriverModels.end()) {
        return false;
    }
    const uint32_t clip = Memory::Read32(md + kModelClipInfo);
    if (!IsGuestPointer(clip)) {
        return false;
    }
    const uint32_t flags = Memory::Read32(clip + kClipFlags);
    Memory::Write32(clip + kClipFlags, flags | 0x01010101u);
    next(ctx);
    Memory::Write32(clip + kClipFlags, flags);
    // Culling alone still left its shadow: a stray kart-and-driver shadow next to the spectated
    // leaders. 0x04000000 is the switch the game itself clears to hide a driver (e.g. when hit);
    // keep it cleared, as the game sets it again when it shows the driver.
    Memory::Write32(md + kModelScreenMask, Memory::Read32(md + kModelScreenMask) & ~0x04000000u);
    return true;
}

// ModelDirector::SetAllScnOptionsFromClipInfo(md) reads flags[0..3] as one word: when the model is
// culled on all four, it turns the model off entirely (no calc, no draw on any screen). A kart only
// the spectator cameras can see would vanish, so treat it as visible while any of screens 4-7 sees it.
extern "C" void ModelDirector_SetAllScnOptionsFromClipInfo_8055d448(CpuContext* ctx) {
    if (RunCulledIfHiddenDriver(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8055D448)(c); })) {
        return;
    }
    const uint32_t md = ctx->gpr[3];
    // A model with per-screen detail switching (flags 0x320) is also turned off when its "don't
    // draw on screen" mask ([md + 0x48] + 4) has screens 0-3 all set, even if screen 4-7 draws it.
    // Then clear screen 0's bit for this decision only (per-screen drawing still uses the real bits).
    if (g_state.active && g_state.screens > 4 && (Memory::Read32(md + kModelScreenMask) & 0x320u) != 0) {
        const uint32_t holder = Memory::Read32(md + 0x48);
        if (IsGuestPointer(holder)) {
            const uint16_t mask = Memory::Read16(holder + 4);
            const uint32_t spectatorBits = ((1u << g_state.screens) - 1u) & 0xF0u;
            if ((mask & 0xFu) == 0xFu && (mask & spectatorBits) != spectatorBits) {
                Memory::Write16(holder + 4, static_cast<uint16_t>(mask & ~1u));
                MKW_GUEST_NEXT(8055D448)(ctx);
                Memory::Write16(holder + 4, mask);
                return;
            }
        }
    }
    const int32_t index = g_state.active ? SpectatorClipIndex(md) : -1;
    if (index < 0) {
        MKW_GUEST_NEXT(8055D448)(ctx);
        return;
    }
    bool seenBySpectator = false;
    for (uint32_t s = 0; s + 4 < g_state.screens && s < 4; ++s) {
        seenBySpectator |= (g_spectatorClip[index][s] & kClipFlagCulled) == 0;
    }
    const uint32_t byte = Memory::Read32(md + kModelClipInfo) + kClipFlags;
    const uint8_t saved = Memory::Read8(byte);
    if (seenBySpectator && (saved & kClipFlagCulled)) {
        Memory::Write8(byte, static_cast<uint8_t>(saved & ~kClipFlagCulled));
        MKW_GUEST_NEXT(8055D448)(ctx);
        Memory::Write8(byte, saved);
        return;
    }
    MKW_GUEST_NEXT(8055D448)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8055D448, ModelDirector_SetAllScnOptionsFromClipInfo_8055d448,
                           "ModelDirector_SetAllScnOptionsFromClipInfo_8055d448");

// ModelDirector::SetDisableDrawScnOptionsFromClipInfo(md, screen) reads flags[screen] of the
// model's ClipInfo; for screens 4-7 hand it the saved flags of the spectator pass.
extern "C" void ModelDirector_SetDisableDrawScnOptionsFromClipInfo_8055d554(CpuContext* ctx) {
    {
        const uint32_t requested = ctx->gpr[4];
        if (g_state.active && requested >= 4) {
            ctx->gpr[4] = requested & 3u; // the ClipInfo has flags for slots 0-3 only
        }
        if (RunCulledIfHiddenDriver(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8055D554)(c); })) {
            return;
        }
        ctx->gpr[4] = requested;
    }
    const uint32_t screen = ctx->gpr[4];
    if (g_state.active && screen == 0 && !g_slot0Unculled.empty()) {
        const int32_t index = SpectatorClipIndex(ctx->gpr[3]);
        if (index >= 0 && static_cast<size_t>(index) < g_slot0Unculled.size() && g_slot0Unculled[static_cast<size_t>(index)]) {
            const uint32_t byte = Memory::Read32(ctx->gpr[3] + kModelClipInfo) + kClipFlags;
            const uint8_t saved = Memory::Read8(byte);
            Memory::Write8(byte, static_cast<uint8_t>(saved | kClipFlagCulled));
            MKW_GUEST_NEXT(8055D554)(ctx);
            Memory::Write8(byte, saved);
            return;
        }
    }
    if (!g_state.active || screen < 4) {
        MKW_GUEST_NEXT(8055D554)(ctx);
        return;
    }
    const uint32_t slot = screen & 3u;
    ctx->gpr[4] = slot;
    // Models with per-screen detail switching (flags 0x320: owner-only/others pairs and distance
    // full/low pairs) also read their "don't draw on screen" mask ([md + 0x48] + 4, bit 1 << screen),
    // which the screen check fills for all 8 screens. Folded to the slot, screen 4-7 used screen
    // 0-3's answer: e.g. a racer far from screen 1's camera got its low-detail model drawn on screen
    // 5 next to the full one. Hand the slot this screen's bit for the call.
    uint32_t maskAddr = 0;
    uint16_t savedMask = 0;
    if ((Memory::Read32(ctx->gpr[3] + kModelScreenMask) & 0x320u) != 0) {
        const uint32_t holder = Memory::Read32(ctx->gpr[3] + 0x48);
        if (IsGuestPointer(holder)) {
            maskAddr = holder + 4;
            savedMask = Memory::Read16(maskAddr);
            const bool hide = (savedMask & (1u << screen)) != 0;
            Memory::Write16(maskAddr, static_cast<uint16_t>(hide ? (savedMask | (1u << slot))
                                                                 : (savedMask & ~(1u << slot))));
        }
    }
    struct RestoreMask {
        uint32_t addr;
        uint16_t value;
        ~RestoreMask() {
            if (addr != 0) {
                Memory::Write16(addr, value);
            }
        }
    } restoreMask{maskAddr, savedMask};
    const int32_t index = SpectatorClipIndex(ctx->gpr[3]);
    if (index < 0) {
        MKW_GUEST_NEXT(8055D554)(ctx);
        return;
    }
    const uint32_t byte = Memory::Read32(ctx->gpr[3] + kModelClipInfo) + kClipFlags + slot;
    const uint8_t saved = Memory::Read8(byte);
    Memory::Write8(byte, g_spectatorClip[index][screen - 4]);
    MKW_GUEST_NEXT(8055D554)(ctx);
    Memory::Write8(byte, saved);
}
REGISTER_NATIVE_WRAPPER_AS(0x8055D554, ModelDirector_SetDisableDrawScnOptionsFromClipInfo_8055d554,
                           "ModelDirector_SetDisableDrawScnOptionsFromClipInfo_8055d554");

// Item::ObjFIB per-screen colour update (unnamed, USA 0x8079ED84), screen index in r4.
extern "C" void ObjFIB_PerScreen_807a7d90(CpuContext* ctx) {
    if (g_state.active && ctx->gpr[4] >= 4) {
        ctx->gpr[4] &= 3u;
    }
    MKW_GUEST_NEXT(807A7D90)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807A7D90, ObjFIB_PerScreen_807a7d90, "ObjFIB_PerScreen_807a7d90");

// Spectator Lakitu models (see "Lakitu for the spectator screens" below): model director -> the
// screen it belongs to, and whether the game currently wants each spectator screen's Lakitu shown.
std::vector<std::pair<uint32_t, uint32_t>> g_spectatorLakituModels;
std::vector<std::pair<uint32_t, uint32_t>> g_spectatorLakituShadows; // shadow ModelDirector -> screen
std::array<bool, 4> g_spectatorLakituVisible{};

bool IsSpectatorLakituShadow(uint32_t shadow, uint32_t screen) {
    for (const auto& [md, owner] : g_spectatorLakituShadows) {
        if (md == shadow && owner == screen) {
            return true;
        }
    }
    return false;
}

// Ghost Valley 2's Boos (object b_teresa, USA ctor 0x80770128): one Boo group per local kart (kart
// status +0x14 bit 0x2), in kart order, so group g follows screen g. The ctor sizes its group pointer
// buffer by racedata +38 (4) and writes past it for a 5th local kart (racers 5-8 built as local
// players). Each Boo's start (USA 0x8076F2AC) sets ModelDirector mask bit 0x10000 << group, never
// cleared: the Boo shows only on its owner's screen. For groups 4-7 those bits are other flags, so
// they're put back and the Boo is shown on its screen here (ModelDirector::UpdateVisibility below).
std::vector<std::pair<uint32_t, uint32_t>> g_booModels; // ModelDirector, screen 4-7

extern "C" void Obj_BTeresa_ct_80753b34(CpuContext* ctx) {
    const uint32_t scenario = RaceScenario();
    uint32_t locals = 0;
    for (uint32_t i = 0; g_state.active && scenario != 0 && i < kPlayerCount; ++i) {
        locals += IsLocalRacer(i) ? 1u : 0u;
    }
    const uint32_t racedata = Racedata();
    const uint8_t count = racedata != 0 ? Memory::Read8(racedata + 38) : 0;
    if (locals <= count || locals > 8) {
        MKW_GUEST_NEXT(80753B34)(ctx);
        return;
    }
    Memory::Write8(racedata + 38, static_cast<uint8_t>(locals));
    MKW_GUEST_NEXT(80753B34)(ctx);
    Memory::Write8(racedata + 38, count);
    RT_LOGF("eight-view", "Boos: groups made for %u local karts (local count %u for the call)%c", locals, locals, 10);
}
REGISTER_NATIVE_WRAPPER_AS(0x80753B34, Obj_BTeresa_ct_80753b34, "Obj_BTeresa_ct_80753b34");

// A Boo's start (this +8 ModelDirector, +192 group = screen). Reached through a vtable: LocalBuild.ps1.
extern "C" void Obj_BTeresaBoo_Start_80752cb8(CpuContext* ctx) {
    const uint32_t boo = ctx->gpr[3];
    const uint32_t screen = Memory::Read32(boo + 192);
    const uint32_t md = Memory::Read32(boo + 8);
    if (!g_state.active || screen < 4 || screen >= 8 || !IsGuestPointer(md)) {
        MKW_GUEST_NEXT(80752CB8)(ctx);
        return;
    }
    const uint32_t before = Memory::Read32(md + kModelScreenMask);
    MKW_GUEST_NEXT(80752CB8)(ctx);
    const uint32_t after = Memory::Read32(md + kModelScreenMask);
    Memory::Write32(md + kModelScreenMask, (after & ~0x00FF0000u) | (before & 0x00FF0000u));
    bool known = false;
    for (const auto& [model, owner] : g_booModels) {
        known |= model == md;
    }
    if (!known) {
        g_booModels.emplace_back(md, screen);
        RT_LOGF("eight-view", "Boos: a Boo started on screen %u (%zu so far)%c", screen + 1, g_booModels.size(), 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80752CB8, Obj_BTeresaBoo_Start_80752cb8, "Obj_BTeresaBoo_Start_80752cb8");

bool PowSpectatorVisibility(uint32_t md, uint32_t screen, bool& show); // with the POW code below
bool GessoSpectatorVisibility(uint32_t md, uint32_t screen, bool& show); // with the Blooper code below

// ModelDirector::UpdateVisibility(md, screen).
extern "C" void ModelDirector_UpdateVisibility_8055cc0c(CpuContext* ctx) {
    {
        bool show = false;
        if (g_state.active && ctx->gpr[4] < 8 &&
            (PowSpectatorVisibility(ctx->gpr[3], ctx->gpr[4], show) ||
             GessoSpectatorVisibility(ctx->gpr[3], ctx->gpr[4], show))) {
            // A screens 4-7 POW block or Blooper squid: on its own screen as the game asked, nowhere else (checked
            // as screen 0 with bit 16 set or clear; see the POW code).
            const uint32_t md = ctx->gpr[3];
            const uint32_t flags = Memory::Read32(md + kModelScreenMask);
            Memory::Write32(md + kModelScreenMask, show ? (flags | 0x10000u) : (flags & ~0x10000u));
            ctx->gpr[4] = 0;
            MKW_GUEST_NEXT(8055CC0C)(ctx);
            Memory::Write32(md + kModelScreenMask, flags);
            return;
        }
    }
    if (g_state.active && ctx->gpr[4] >= 4 && ctx->gpr[4] < 8) {
        const uint32_t md = ctx->gpr[3];
        const uint32_t screen = ctx->gpr[4];
        for (const auto& [model, owner] : g_booModels) {
            if (model != md) {
                continue;
            }
            // A screens 5-8 Boo: on its own screen (checked as screen 0 with bit 16 set), hidden elsewhere.
            const uint32_t flags = Memory::Read32(md + kModelScreenMask);
            Memory::Write32(md + kModelScreenMask, owner == screen ? (flags | 0x10000u) : (flags & ~0x10000u));
            ctx->gpr[4] = 0;
            MKW_GUEST_NEXT(8055CC0C)(ctx);
            Memory::Write32(md + kModelScreenMask, flags);
            return;
        }
        for (const auto& [model, owner] : g_spectatorLakituModels) {
            if (model != md) {
                continue;
            }
            // Its own screen: visible as the game asked (its 4-7 mask bit collides with other flags,
            // so check it as screen 0 with bit 16 set). Any other screen: hidden.
            const uint32_t flags = Memory::Read32(md + kModelScreenMask);
            const bool show = owner == screen && g_spectatorLakituVisible[screen - 4];
            Memory::Write32(md + kModelScreenMask, show ? (flags | 0x10000u) : (flags & ~0x10000u));
            ctx->gpr[4] = 0;
            MKW_GUEST_NEXT(8055CC0C)(ctx);
            Memory::Write32(md + kModelScreenMask, flags);
            return;
        }
        ctx->gpr[4] = RemapModelScreen(md, screen);
    }
    MKW_GUEST_NEXT(8055CC0C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8055CC0C, ModelDirector_UpdateVisibility_8055cc0c, "ModelDirector_UpdateVisibility_8055cc0c");

// nw4r::g3d::ScnRoot::CalcView(root) (USA 0x8006F9B0): computes every model's view matrices for
// the root's current camera (root +0xF4 camera index, cameras of 0x10C bytes from +0xF8), just
// before a screen's 3D is drawn. The root is kept for the spectator shadows below.
namespace {
uint32_t g_viewRoot = 0;
}
extern "C" void ScnRoot_CalcView_8006fa50(CpuContext* ctx) {
    g_viewRoot = ctx->gpr[3];
    MKW_GUEST_NEXT(8006FA50)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8006FA50, ScnRoot_CalcView_8006fa50, "ScnRoot_CalcView_8006fa50");

// ShadowModelsMgr::Draw/Draw2 (USA 0x805ADF48) draw the shadows for the GameScreen being drawn. For
// each shadow ModelDirector in the manager's list (+0x14; ut::List, link offset at +0x1E) the
// screen's shadow is skipped when: the model is owner-only (flag 8) and its bit 0x10000 << screen
// is clear; it is switched off (0x00200000 and 0x04000000 not both set); or its per-screen culled
// bit (u16 at +8, 1 << screen) is set. The game only fills the culled bits for screens 0-3 (bits
// 4-7 were always 0), and for screens 4-7 the owner bit is one of the default flags (0x00B00000).
//
// Screens 4-7 used to be drawn as screen 0, i.e. with player 1's culling and player 1's own
// shadows, so shadows on screens 5-8 came and went with what player 1's camera saw. They are still
// drawn as screen 0, but for the call every shadow that some human screen still sees is drawn
// (its screen 0 culled bit cleared; a shadow culled on all of screens 0-3 isn't updated by the game
// and showed as a shadow sliding about at its old place, so those stay hidden) (the spectator
// culling pass's flags marked ~90% of shadows culled, far more than the game's own culling does for
// screens 0-3, so they aren't used: shadows are drawn with the screen's own camera, and the GPU
// clips what is off screen), and owner-only shadows are marked culled (no model is owned by a
// spectator screen; the owner bits can't be cleared: 0x10000 << 5 is the 0x00200000 "on" switch).
namespace {
constexpr uint32_t kScnObjProcFlags = 0xCC;  // nw4r::g3d::ScnObj: G3dProc steps switched off
constexpr uint32_t kScnObjNoCalcView = 0x8;  // 1 << (G3DPROC_CALC_VIEW - 1)

template <uint32_t Address>
void DrawShadowsWithScreenRemapped(CpuContext* ctx, void (*next)(CpuContext*)) {
    (void)Address;
    const uint32_t registry = MKW_GADDR(809C1830);
    const uint32_t node = g_state.active ? Memory::Read32(registry + 0x18) : 0;
    const uint32_t screen = node != 0 ? Memory::Read32(node + kRendererScreen) : 0;
    const int32_t index = screen != 0 ? static_cast<int32_t>(Memory::Read32(screen + kScreenIndex)) : -1;
    if (index < 4 || index >= 8) {
        next(ctx);
        return;
    }
    // A shadow is drawn with the view matrices of its model (EGG::ScnMdlEx at shadow +0x10, whose
    // nw4r ScnObj is at +0), and the scene only computes those for the shadows of screens 0-3
    // (G3dProc CALC_VIEW from ScnRoot::CalcView). Drawn as screen 0 with those, screens 4-7 got
    // screen 1's shadows: shadows with no kart, sliding with the other camera. So for each shadow
    // drawn here its view is computed first for this screen's camera, the way ScnRoot::CalcView
    // does: Camera::GetCameraMtx (USA 0x8006A6C0) for the root's current camera, then the model's
    // G3dProc(G3DPROC_CALC_VIEW = 4, 0, &cameraMtx) (vtable +0xC). MKW_EIGHT_VIEW_SHADOWS=0 leaves
    // the shadows out on screens 4-7 instead.
    static const bool s_shadowsOff = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_SHADOWS");
        return v != nullptr && std::strcmp(v, "0") == 0;
    }();
    if (s_shadowsOff || !IsGuestPointer(g_viewRoot)) {
        return;
    }
    const uint32_t mgr = ctx->gpr[3];
    const uint32_t offset = Memory::Read16(mgr + 0x14 + 10);
    struct Saved {
        uint32_t obj;
        uint32_t flags;
        uint16_t culled;
    };
    std::vector<Saved> saved;
    saved.reserve(160);
    uint32_t obj = Memory::Read32(mgr + 0x14);
    for (uint32_t k = 0; IsGuestPointer(obj) && k < 512; ++k) {
        const uint32_t flags = Memory::Read32(obj + 4);
        const uint16_t culled = Memory::Read16(obj + 8);
        saved.push_back({obj, flags, culled});
        const uint16_t bit = 1u; // drawn as screen 0 (see below)
        // Owner-only: no model is owned by a spectator screen. Culled on all of screens 0-3: the
        // game doesn't update its position then, so it would be drawn where it last was.
        // Drawn here only if its model is in this screen's view (the spectator culling pass's flags
        // for the model's ClipInfo, shared by a kart's models and shadows): a shadow drawn for a
        // model this screen doesn't show is a shadow with nothing above it. Owner-only shadows
        // never (no model is owned by a spectator screen).
        const int32_t clip = SpectatorClipIndex(obj);
        const bool inView =
            clip >= 0 && (g_spectatorClip[static_cast<size_t>(clip)][static_cast<size_t>(index - 4)] & kClipFlagCulled) == 0;
        bool hiddenHere = (flags & 8u) != 0 || !inView;
        // A kart shadow the game stopped updating (e.g. one of the two a kart has, or while its kart
        // was off every top screen) stays where it last was: a shadow with no kart above it, seen
        // on screens 5-8 as the racers come by (at the start line every lap). The ClipInfo's first
        // field points at the kart's live position, so a kart shadow far from its kart is not drawn.
        if (!hiddenHere && (flags & 0x20u) != 0) {
            const uint32_t clipInfo = Memory::Read32(obj + kModelClipInfo);
            const uint32_t pos = IsGuestPointer(clipInfo) ? Memory::Read32(clipInfo) : 0;
            const uint32_t egg = Memory::Read32(obj + 0x10);
            const uint32_t scn = IsGuestPointer(egg) ? Memory::Read32(egg) : 0;
            if (IsGuestPointer(pos) && IsGuestPointer(scn)) {
                const float dx = Memory::ReadFloat32(scn + 0x3C + 12) - Memory::ReadFloat32(pos);
                const float dz = Memory::ReadFloat32(scn + 0x3C + 44) - Memory::ReadFloat32(pos + 8);
                constexpr float kMaxShadowOffset = 1000.0f;
                hiddenHere = dx * dx + dz * dz > kMaxShadowOffset * kMaxShadowOffset;
            }
        }
        // A spectator screen's own Lakitu: its shadow is owner-only (flag 8) like the human
        // screens' Lakitus, so it was hidden with the other owner-only shadows. Lakitu has no
        // ClipInfo; its shadow is the ModelDirector at Lakitu::Player +0x28, recorded when the
        // spectator Lakitus are made. Shown on its own screen while Lakitu is.
        if ((flags & 8u) != 0 && IsSpectatorLakituShadow(obj, static_cast<uint32_t>(index))) {
            hiddenHere = !g_spectatorLakituVisible[static_cast<size_t>(index - 4)];
            if (!hiddenHere) {
                // drawn as screen 0: the owner check reads bit 0x10000
                Memory::Write32(obj + 4, flags | 0x10000u);
            }
        }
        Memory::Write16(obj + 8, static_cast<uint16_t>(hiddenHere ? (culled | bit) : (culled & ~bit)));
        obj = Memory::Read32(obj + offset + 4);
    }
    // This screen's camera matrix, into scratch space below the guest stack.
    const CpuContext savedCtx = *ctx;
    const uint32_t stack = ctx->gpr[1];
    const uint32_t scratch = (stack - 0x80u) & ~0xFu; // Camera handle at +0, Mtx34 at +0x10
    const uint32_t root = g_viewRoot;
    const uint32_t camera = root + 0xF8u + Memory::Read8(root + 0xF4u) * 0x10Cu;
    Memory::Write32(scratch, camera);
    ctx->gpr[1] = stack - 0x100u;
    ctx->gpr[3] = scratch;
    ctx->gpr[4] = scratch + 0x10u;
    MKW_GUEST_FUNC(8006A760)(ctx); // nw4r::g3d::Camera::GetCameraMtx
    for (const Saved& sv : saved) {
        if (Memory::Read16(sv.obj + 8) & 1u) {
            continue; // not drawn here
        }
        const uint32_t egg = Memory::Read32(sv.obj + 0x10);
        const uint32_t scnObj = IsGuestPointer(egg) ? Memory::Read32(egg) : 0;
        const uint32_t vtable = IsGuestPointer(scnObj) ? Memory::Read32(scnObj) : 0;
        const uint32_t proc = IsGuestPointer(vtable) ? Memory::Read32(vtable + 0xC) : 0;
        if (!IsGuestPointer(proc)) {
            continue;
        }
        ctx->gpr[1] = stack - 0x100u;
        ctx->gpr[3] = scnObj;
        ctx->gpr[4] = 4; // G3DPROC_CALC_VIEW
        ctx->gpr[5] = 0;
        ctx->gpr[6] = scratch + 0x10u;
        ctx->gpr[12] = proc;
        ctx->ctr = proc;
        // G3dProc skips a step whose bit (1 << (step - 1)) is set in the ScnObj's flags (+0xCC);
        // the game sets the CALC_VIEW bit (0x8) on shadows of karts culled for the screen slot it
        // last set up. Those shadows then kept the view of their own screen, where the kart sits
        // in front of the camera, so on screens 5-8 they all showed stacked under that screen's
        // own kart. The bit is cleared for this call.
        const uint32_t scnFlags = Memory::Read32(scnObj + kScnObjProcFlags);
        Memory::Write32(scnObj + kScnObjProcFlags, scnFlags & ~kScnObjNoCalcView);
        InvokeIndirectCpu(proc, ctx);
        Memory::Write32(scnObj + kScnObjProcFlags, scnFlags);
    }
    *ctx = savedCtx;
    // The draw itself keeps per-screen state for four screens, so it still runs as screen 0, with
    // screen 0's culled bit standing in for this screen's.
    Memory::Write32(screen + kScreenIndex, 0);
    next(ctx);
    Memory::Write32(screen + kScreenIndex, static_cast<uint32_t>(index));
    for (const Saved& sv : saved) {
        Memory::Write16(sv.obj + 8, sv.culled);
        Memory::Write32(sv.obj + 4, sv.flags);
    }
}
} // namespace

extern "C" void ShadowModelsMgr_Draw_805b8e70(CpuContext* ctx) {
    DrawShadowsWithScreenRemapped<0x805B8E70>(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(805B8E70)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x805B8E70, ShadowModelsMgr_Draw_805b8e70, "ShadowModelsMgr_Draw_805b8e70");

extern "C" void ShadowModelsMgr_Draw2_805b8f40(CpuContext* ctx) {
    DrawShadowsWithScreenRemapped<0x805B8F40>(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(805B8F40)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x805B8F40, ShadowModelsMgr_Draw2_805b8f40, "ShadowModelsMgr_Draw2_805b8f40");

// Fixed four-entry arrays sized from the race screen count: run their setup with the count capped.
extern "C" void Lakitu_Manager_CreatePlayers_8071e480(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(8071E480)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E480, Lakitu_Manager_CreatePlayers_8071e480, "Lakitu_Manager_CreatePlayers_8071e480");

extern "C" void Item_GessoMgr_ct_807a90a0(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(807A90A0)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x807A90A0, Item_GessoMgr_ct_807a90a0, "Item_GessoMgr_ct_807a90a0");

extern "C" void Item_PowMgr_ct_807b1d18(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(807B1D18)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x807B1D18, Item_PowMgr_ct_807b1d18, "Item_PowMgr_ct_807b1d18");

// Coin Runners coin manager (no MAP names; docs/8-player/24-battle-mode.md). Its init (USA
// 0x8086E778) copies the race screen count to +8100, and the coin builder (USA 0x8086ED74) then
// makes one 2D coin-stack object per screen into a four-entry array at +8104: with 8 screens it
// wrote four pointers past it. Built for 4 screens; screens 5-8 get no 2D coin stack for now.
extern "C" void CoinMgr_Init_8087b4d0(CpuContext* ctx) {
    const uint32_t mgr = ctx->gpr[3];
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(8087B4D0)(ctx); });
    if (g_state.active && IsGuestPointer(mgr) && Memory::Read32(RaceScenario() + kGameMode) == kGameModeBattle) {
        RT_LOGF("eight-view", "coin manager: per-screen 2D coin stacks for %u screens (race has %u)%c",
                Memory::Read8(mgr + 8100), g_state.screens, 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8087B4D0, CoinMgr_Init_8087b4d0, "CoinMgr_Init_8087b4d0");

// Coin object init (USA 0x8086D654) and the per-screen 2D coin stack (USA 0x808843D4) read tables
// indexed by screen count - 1 with four entries: 8 read past them (e.g. a range of 4000 instead of
// 20000). Answered with the 4-screen values.
extern "C" void Coin_Init_8087a3ac(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(8087A3AC)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8087A3AC, Coin_Init_8087a3ac, "Coin_Init_8087a3ac");

extern "C" void CoinStack2D_80888804(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(80888804)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x80888804, CoinStack2D_80888804, "CoinStack2D_80888804");

namespace {
void AllocateExtraListeners(CpuContext* ctx, uint32_t raceMgr); // with the audio code below
} // namespace

extern "C" void Audio_RaceMgr_ct_80710688(CpuContext* ctx) {
    const uint32_t raceMgr = ctx->gpr[3];
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(80710688)(ctx); });
    AllocateExtraListeners(ctx, raceMgr);
}
REGISTER_NATIVE_WRAPPER_AS(0x80710688, Audio_RaceMgr_ct_80710688, "Audio_RaceMgr_ct_80710688");

// ---------------------------------------------------------------------------------------------
// HUD
// ---------------------------------------------------------------------------------------------
// The race HUD for players 1-4 is laid out by the 4-player HUD pages in the quadrants of the full
// screen, not in the GameScreen cells. In the 4x2 layout, each human HUD is redrawn into its own
// cell at half size, in three horizontal bands so it reads like a compact per-cell HUD: the top
// third of the quadrant (item box) at the cell's top, the middle third (countdown, banners)
// centred, the bottom third (lap, position) at the bottom.

extern "C" void GX__SetViewport_801733b4(float l, float t, float w, float h, float nz, float fz);
extern "C" void GX__SetScissor_80173430(uint32_t l, uint32_t t, uint32_t w, uint32_t h);
extern float g_viewportState[6];
extern float g_projectionVector[7];
extern int32_t g_scissorLeft;
extern int32_t g_scissorTop;
extern int32_t g_scissorWidth;
extern int32_t g_scissorHeight;

// ---- Race HUD in the 4x2 grid --------------------------------------------------------------
// The multiplayer VS HUD page has two kinds of layers (found with MKW_EIGHT_VIEW_HUDLOG):
//  - the shared layer 0, drawn full-screen once per frame by RendererRaceUIOrtho. It holds every
//    player's rank, lap, item window and countdown at that player's 4-player quadrant position,
//    plus the minimap;
//  - per-player layers 2-5, drawn by RendererRaceUIScreen with the player's screen as viewport
//    and a projection the game already sizes to that screen. They hold the racer name balloons.
//
// Spectators: the page builds its per-player controls in a loop over the local player count and
// loads each with the layout variant "CtrlRace<Name>_<count>_<slot>". Building with the count
// raised to 8 makes controls for slots 4-7 too; their variant names are rewritten to a human
// slot's (the only variants that exist), and they keep their own HUD slot (+0x190), so they
// show hudPlayerIds[4..7].
//
// Placement: while the shared layer draws, each per-player control's root pane is moved and
// scaled from its quadrant into its own cell, then put back. Controls are never clipped: they
// keep their shape and are scaled uniformly by cell width / quadrant width, anchored to the top
// or bottom edge they were designed against (the middle for the countdown). The minimap is
// scaled down around the screen centre.
namespace {
constexpr uint32_t kCtrlPass = 0x84;     // u32, UIControl draw pass (the Section layer it draws in)
constexpr uint32_t kCtrlRootPane = 0xBC; // nw4r::lyt::Pane*, LayoutUIControl
constexpr uint32_t kPaneTrans = 0x2C;    // vec3
constexpr uint32_t kPaneScale = 0x44;    // vec2
// The minimap is shrunk around the screen centre so it stays off the karts in the middle cells.
// The racer icons on it are child controls (CtrlRace2DMapCharacter) in the map control's own
// group with panes of their own, so they are scaled the same way.
constexpr float kMapScale = 0.55f;
constexpr uint32_t kCtrlChildren = 0x68; // UIControl: ControlGroup of child controls
// Cell layout after Mario Kart 8 Deluxe's 8-player HUD, in 4-player quadrant units before the
// cell scale: the item window at the top and the place at the bottom with the lap counter under
// it, all on the cell's outer side (left for the left half of the screen, right for the right
// half), away from the minimap in the middle. Rank, lap and item are drawn a little larger than
// half size so they stay readable. Margins come from the 4-player layout (rank 86 units from a
// left quadrant's edge and 61 from a right one's, lap 91/66, item window 66).
constexpr float kElementScale = 0.62f; // size of rank, lap and item relative to the 4-player HUD
constexpr float kRankFromLeft = 86.0f;
constexpr float kRankFromRight = 61.0f;
constexpr float kLapFromLeft = 91.0f;
constexpr float kLapFromRight = 66.0f;
constexpr float kItemFromSide = 70.0f;
constexpr float kRankFromBottom = 105.0f;
constexpr float kLapFromBottom = 32.0f;
constexpr float kItemFromTop = 70.0f;
// Battle (no rank or lap): the balloon / coin count (CtrlRacePoint) takes the place's corner, 88
// units from the side as in the 4-player layout (x -350 in a 438-wide quadrant); its "+1 / -1"
// pop-up (BattleAddPoint) sits 142 units further in and 45 up, also as in the 4-player layout.
constexpr float kPointFromSide = 88.0f;
constexpr float kPointFromBottom = 60.0f;
constexpr float kAddPointIn = 142.0f;
constexpr float kAddPointUp = 45.0f;
// Size of rank, lap and item: kElementScale in 4x2, larger in 3x2's wider cells.
constexpr float kElementScaleSix = 0.72f;
float ElementScale() { return GridColumns() == 3 ? kElementScaleSix : kElementScale; }

struct HudControl {
    uint32_t ctrl = 0;
    std::string name;  // formatted layout variant or file name ("" if none)
    int32_t owner = -1; // HUD slot whose cell the control belongs in, -1 for shared controls
};

// The TV timing tower (see BuildTower below): 12 result rows, HudControl owner kTowerOwner.
constexpr uint32_t kTowerRows = 12;
constexpr int32_t kTowerOwner = -2;
uint32_t TowerRow(uint32_t i); // below; 0 when the tower isn't built
uint32_t TowerCaptionRow(uint32_t i); // below; the lower third's rows
uint32_t g_captionSlide = 0xFFFFFFFFu; // race steps since the TV shot began (UpdateTvBoard); slides the caption
std::array<float, 4> g_efbFrame{};     // the whole frame in EFB units (x, y, w, h), from DrawSharedHud
uint32_t TowerReplayScreen();          // below: the control that shows replays, 0 if none
// The tower's motion (LayoutTower): each row's slot (0 = top, fractional while gliding) and opacity.
std::array<float, kTowerRows> g_towerSlot{};
std::array<float, kTowerRows> g_towerFade{};
float TowerSlot(uint32_t i) { return i < kTowerRows ? g_towerSlot[i] : 0.0f; }
float TowerFade(uint32_t i) { return i < kTowerRows ? g_towerFade[i] : 1.0f; }

bool g_hudBuild = false;
uint32_t g_hudBuildLocals = 0;
int32_t g_hudBuildSlot = -1; // slot of the per-player control group being built
uint32_t g_hudPage = 0;      // Pages::RaceHUD instance the controls belong to
std::vector<HudControl> g_hudControls;

bool HudForSpectators() { return g_state.active && g_state.screens > 4 && g_state.spectatedCount > 0; }

// The human slot whose layout variant (and so quadrant) a slot's controls use.
uint32_t QuadrantOf(uint32_t slot) {
    return slot < g_state.nativeScreens ? slot : (slot - g_state.nativeScreens) % g_state.nativeScreens;
}

bool IsSlotFormat(const std::string& fmt) { return fmt.size() > 6 && fmt.compare(fmt.size() - 6, 6, "_%d_%d") == 0; }
// A per-player control's variant name: "CtrlRace<Name>_%d_%d", and battle's "+1 / -1" pop-up
// "BattleAddPoint_%d_%d" (CtrlRaceBattleAddPoint), built in the same per-slot loop.
bool IsPerPlayerFormat(const std::string& fmt) {
    return IsSlotFormat(fmt) && (fmt.rfind("CtrlRace", 0) == 0 || fmt.rfind("BattleAddPoint", 0) == 0);
}

std::string ReadGuestString(uint32_t address, uint32_t max = 48) {
    std::string out;
    for (uint32_t i = 0; i < max; ++i) {
        const char c = static_cast<char>(Memory::Read8(address + i));
        if (c == '\0') {
            break;
        }
        out.push_back(c);
    }
    return out;
}

template <typename Fn>
void WithHudLocalsRaised(bool build, Fn&& fn) {
    const uint32_t scenario = RaceScenario();
    if (!HudForSpectators() || scenario == 0) {
        fn();
        return;
    }
    const uint8_t saved = Memory::Read8(scenario + kLocalCount);
    Memory::Write8(scenario + kLocalCount, static_cast<uint8_t>(HudSlots()));
    if (build) {
        g_hudControls.clear();
        g_hudBuild = true;
        g_hudBuildLocals = saved;
        g_hudBuildSlot = -1;
    }
    fn();
    g_hudBuild = false;
    Memory::Write8(scenario + kLocalCount, saved);
    if (build) {
        RT_LOGF("eight-view", "race HUD built for %u slots (%zu controls)\n",
                HudSlots(), g_hudControls.size());
    }
}

bool g_hudLogNow = false; // MKW_EIGHT_VIEW_HUDLOG: log this frame's placements

struct Rect {
    float x, top, w, h; // layout units, y up: the rect spans [x, x + w] x [top - h, top]
};

// Moves one control from its quadrant into a cell, uniformly scaled by k.
void PlaceInCell(uint32_t pane, const Rect& quad, const Rect& cell, float k) {
    const float x = Memory::ReadFloat32(pane + kPaneTrans);
    const float y = Memory::ReadFloat32(pane + kPaneTrans + 4);
    const float fromTop = quad.top - y;
    float ny;
    if (std::fabs(fromTop - quad.h / 2.0f) < 1.0f) {
        ny = (cell.top - cell.h / 2.0f) + (y - (quad.top - quad.h / 2.0f)) * k; // centred (countdown)
    } else if (fromTop < quad.h / 2.0f) {
        ny = cell.top - fromTop * k; // designed against the top edge (item window)
    } else {
        ny = (cell.top - cell.h) + (y - (quad.top - quad.h)) * k; // bottom edge (rank, lap)
    }
    Memory::WriteFloat32(pane + kPaneTrans, cell.x + (x - quad.x) * k);
    Memory::WriteFloat32(pane + kPaneTrans + 4, ny);
    Memory::WriteFloat32(pane + kPaneScale, Memory::ReadFloat32(pane + kPaneScale) * k);
    Memory::WriteFloat32(pane + kPaneScale + 4, Memory::ReadFloat32(pane + kPaneScale + 4) * k);
}

void ScaleAboutOrigin(uint32_t pane, float k) {
    for (uint32_t off : {kPaneTrans, kPaneTrans + 4u, kPaneScale, kPaneScale + 4u}) {
        Memory::WriteFloat32(pane + off, Memory::ReadFloat32(pane + off) * k);
    }
}

// A direct child of a pane by name (nw4r::lyt::Pane: child list at +0x10 count / +0x14 sentinel,
// a child's node at pane+4, name at +0xBC); 0 if none.
uint32_t FindChildPane(uint32_t pane, const char* name) {
    const uint32_t count = Memory::Read32(pane + 0x10);
    const uint32_t head = pane + 0x14;
    uint32_t node = Memory::Read32(head);
    for (uint32_t i = 0; i < count && i < 64 && node != head && node >= 0x80000000u; ++i) {
        const uint32_t child = node - 4;
        bool match = true;
        for (uint32_t k = 0;; ++k) {
            const char want = name[k];
            if (static_cast<char>(Memory::Read8(child + 0xBC + k)) != want) {
                match = false;
                break;
            }
            if (want == '\0') {
                break;
            }
        }
        if (match) {
            return child;
        }
        node = Memory::Read32(node);
    }
    return 0;
}

// Positions for the rank, lap and item window (see the constants above); other per-player
// controls (the countdown) keep the proportional placement from PlaceInCell.
void PlaceOuterEdge(uint32_t pane, const std::string& name, const Rect& cell, uint32_t screen) {
    const bool rank = name.rfind("CtrlRaceRankNum", 0) == 0;
    const bool lap = name.rfind("CtrlRaceLap", 0) == 0;
    const bool item = name.rfind("CtrlRaceItemWindow", 0) == 0;
    const bool point = name.rfind("CtrlRacePoint", 0) == 0;
    const bool addPoint = name.rfind("BattleAddPoint", 0) == 0;
    if (!rank && !lap && !item && !point && !addPoint) {
        return;
    }
    const float k = CellScale();
    // 4x2: the cell's outer side. 3x2: the left side in every cell (user playtest Dec 1, 2026: the
    // right column should match the others).
    const bool leftHalf = GridColumns() == 3 || ColumnSide(screen) < 0;
    const float left = cell.x;
    const float right = cell.x + cell.w;
    const float top = cell.top;
    const float bottom = cell.top - cell.h;
    float x = 0.0f;
    float y = 0.0f;
    if (rank) {
        x = leftHalf ? left + kRankFromLeft * k : right - kRankFromRight * k;
        y = bottom + kRankFromBottom * k;
    } else if (lap) {
        x = leftHalf ? left + kLapFromLeft * k : right - kLapFromRight * k;
        y = bottom + kLapFromBottom * k;
    } else if (point || addPoint) {
        const float side = kPointFromSide + (addPoint ? kAddPointIn : 0.0f);
        x = leftHalf ? left + side * k : right - side * k;
        y = bottom + (kPointFromBottom + (addPoint ? kAddPointUp : 0.0f)) * k;
    } else {
        x = leftHalf ? left + kItemFromSide * k : right - kItemFromSide * k;
        y = top - kItemFromTop * k;
    }
    Memory::WriteFloat32(pane + kPaneTrans, x);
    Memory::WriteFloat32(pane + kPaneTrans + 4, y);
    // PlaceInCell already scaled the pane by the cell scale; enlarge to the element scale.
    const float grow = ElementScale() / k;
    Memory::WriteFloat32(pane + kPaneScale, Memory::ReadFloat32(pane + kPaneScale) * grow);
    Memory::WriteFloat32(pane + kPaneScale + 4, Memory::ReadFloat32(pane + kPaneScale + 4) * grow);
}

// Race logic steps since the race stage (Raceinfo +0x28: 0 intro, 1 countdown, 2 race, 4 finished)
// reached 2, counted by EightViewRaceTick. "GO!" shows for about 1.5 s (90 steps at 60 Hz logic,
// which the race keeps at both 30 and 60 fps).
uint32_t g_countdownSteps = 0;
constexpr uint32_t kGoSteps = 90;

// A tower row keeps only its left part: position, character face and name (the results row is
// 600 units wide, with the finish time and points on the right). The bar and highlight panes are
// shortened to that part; time and points are hidden. Our own controls, so set every frame.
constexpr float kTowerRowLeft = -305.0f;  // left edge of the row's content (the "position" pane)
// Right end of the trimmed row: past the longest names ("Koopa Troopa", "Donkey Kong"), which the
// centred name pane (x -116.6, 166 wide) lets run to about +48 (user playtest Dec 2, 2026: the bars
// stopped before the text at -20).
constexpr float kTowerRowRight = 60.0f;
constexpr float kTowerLineLeft = -297.9f; // the separator "line" is anchored at its left edge
// The caption title's text box width, in its own units: the caption rows' width (kTowerRowRight -
// kTowerRowLeft at the row scale kc) over the title scale (a row's 34-unit height x 1.4 / the text's 52).
constexpr float kTitleBoxWidth = (60.0f + 305.0f) * 52.0f / (34.0f * 1.4f);
void TrimTowerRow(uint32_t root) {
    const uint32_t row = FindChildPane(root, "ranking_null");
    if (row == 0) {
        return;
    }
    for (const char* name : {"grade", "select_base", "select_gold_01", "select_gold_02", "team_color_c",
                             "hight_light"}) {
        const uint32_t p = FindChildPane(row, name);
        if (p != 0) {
            Memory::WriteFloat32(p + kPaneTrans, (kTowerRowLeft + kTowerRowRight) * 0.5f);
            Memory::WriteFloat32(p + 0x4C, kTowerRowRight - kTowerRowLeft);
        }
    }
    if (const uint32_t line = FindChildPane(row, "line"); line != 0) {
        Memory::WriteFloat32(line + kPaneTrans, kTowerLineLeft);
        Memory::WriteFloat32(line + 0x4C, kTowerRowRight - kTowerLineLeft);
    }
    for (const char* name : {"time", "get_point", "total_score", "total_point", "handle_text"}) {
        const uint32_t p = FindChildPane(row, name);
        if (p != 0) {
            Memory::Write8(p + 0xBB, Memory::Read8(p + 0xBB) & ~0x01u); // not visible
        }
    }
}

// Draws the HUD page's shared layer with every per-player control in its own cell.
void DrawSharedHud(CpuContext* ctx) {
    const uint32_t pass = ctx->gpr[4];
    // Layout extent from the current orthographic projection (x_ndc = v1 * x + v2).
    const float halfW = g_projectionVector[1] != 0.0f ? 1.0f / g_projectionVector[1] : 416.0f;
    const float halfH = g_projectionVector[3] != 0.0f ? 1.0f / g_projectionVector[3] : 228.0f;
    const auto quadrant = [&](uint32_t q) {
        return Rect{(q & 1u) ? 0.0f : -halfW, (q < 2) ? halfH : 0.0f, halfW, halfH};
    };
    const float cellW = 2.0f * halfW / static_cast<float>(GridColumns());
    const auto cell = [&](uint32_t s) {
        return Rect{-halfW + static_cast<float>(GridColumn(s)) * cellW, GridRow(s) == 0 ? halfH : 0.0f, cellW, halfH};
    };
    // The minimap: shrunk around the screen centre, as in Mario Kart 8 Deluxe's split screens (user
    // playtest Dec 1, 2026: not in the TV cell). Smaller in the 3-column layout.
    const float mapScale = GridColumns() == 3 ? 0.5f : kMapScale;
    const auto moveMap = [&](uint32_t p) {
        ScaleAboutOrigin(p, mapScale);
    };

    struct Saved {
        uint32_t pane;
        float v[4];
    };
    // The TV tower's rows keep their layout's spacing (row 1 to row 12), shrunk to a share of the TV
    // cell's height and moved so row 1 sits at a point in the cell. Fractions of the cell, overridable
    // for tuning: MKW_EIGHT_VIEW_TV_TOWER_X / _Y (row 1's root pane) and _H (row 1 to 12).
    const auto towerSetting = [](const char* name, float fallback) {
        const char* v = std::getenv(name);
        return v != nullptr && *v != 0 ? static_cast<float>(std::atof(v)) : fallback;
    };
    // X: the rows' left edge; Y: row 1's top; H: rows 1 to 12, all as fractions of the cell.
    static const float s_towerX = towerSetting("MKW_EIGHT_VIEW_TV_TOWER_X", 0.02f);
    static const float s_towerY = towerSetting("MKW_EIGHT_VIEW_TV_TOWER_Y", 0.05f);
    static const float s_towerH = towerSetting("MKW_EIGHT_VIEW_TV_TOWER_H", 0.64f);
    bool tower = false;
    float towerK = 0.0f, towerX0 = 0.0f, towerY0 = 0.0f, towerAx = 0.0f, towerAy = 0.0f, towerPitch = 0.0f;
    if (TowerRow(0) != 0 && TowerRow(kTowerRows - 1) != 0 && g_tvFirst < g_state.screens) {
        const uint32_t first = Memory::Read32(TowerRow(0) + kCtrlRootPane);
        const uint32_t last = Memory::Read32(TowerRow(kTowerRows - 1) + kCtrlRootPane);
        if (first != 0 && last != 0) {
            towerX0 = Memory::ReadFloat32(first + kPaneTrans);
            towerY0 = Memory::ReadFloat32(first + kPaneTrans + 4);
            const float span = std::fabs(towerY0 - Memory::ReadFloat32(last + kPaneTrans + 4));
            const Rect tv = cell(g_tvFirst);
            // Row 1's root is at the row's centre line; a row is span / 11 tall and, trimmed
            // (TrimTowerRow), starts kTowerRowLeft units left of its root.
            const float pitch = span / static_cast<float>(kTowerRows - 1);
            towerPitch = pitch;
            towerK = span > 1.0f ? tv.h * s_towerH / (span + pitch) : 0.3f;
            towerAx = tv.x + tv.w * s_towerX - kTowerRowLeft * towerK;
            towerAy = tv.top - tv.h * s_towerY - pitch * 0.5f * towerK;
            tower = true;
        }
    }

    std::vector<Saved> saved;
    saved.reserve(g_hudControls.size());
    for (const HudControl& c : g_hudControls) {
        if (Memory::Read32(c.ctrl + kCtrlPass) != pass) {
            continue;
        }
        const uint32_t pane = Memory::Read32(c.ctrl + kCtrlRootPane);
        if (pane == 0) {
            continue;
        }
        if (c.owner == kTowerOwner) {
            if (!tower) {
                continue;
            }
            if (c.name == "replayscreen") {
                const Rect tvc = cell(g_tvFirst);
                saved.push_back({pane,
                                 {Memory::ReadFloat32(pane + kPaneTrans), Memory::ReadFloat32(pane + kPaneTrans + 4),
                                  Memory::ReadFloat32(pane + kPaneScale), Memory::ReadFloat32(pane + kPaneScale + 4)}});
                Memory::WriteFloat32(pane + kPaneTrans, tvc.x + tvc.w * 0.5f);
                Memory::WriteFloat32(pane + kPaneTrans + 4, tvc.top - tvc.h * 0.5f);
                Memory::WriteFloat32(pane + kPaneScale, 1.0f);
                Memory::WriteFloat32(pane + kPaneScale + 4, 1.0f);
                if (const uint32_t row = FindChildPane(pane, "ranking_null"); row != 0) {
                    Memory::WriteFloat32(row + kPaneTrans, 0.0f);
                    Memory::WriteFloat32(row + kPaneTrans + 4, 0.0f);
                    // Only the picture: every other pane of the row is hidden.
                    const uint32_t head = row + 0x14;
                    uint32_t node = Memory::Read32(head);
                    for (uint32_t i = 0; i < Memory::Read32(row + 0x10) && i < 40 && node != head && IsGuestPointer(node); ++i) {
                        const uint32_t child = node - 4;
                        const bool keep = ReadGuestString(child + 0xBC, 16) == "chara_icon_null";
                        Memory::Write8(child + 0xBB, keep ? (Memory::Read8(child + 0xBB) | 1u) : (Memory::Read8(child + 0xBB) & ~1u));
                        node = Memory::Read32(node);
                    }
                    if (const uint32_t iconNull = FindChildPane(row, "chara_icon_null"); iconNull != 0) {
                        Memory::WriteFloat32(iconNull + kPaneTrans, 0.0f);
                        Memory::WriteFloat32(iconNull + kPaneTrans + 4, 0.0f);
                        Memory::WriteFloat32(iconNull + kPaneScale, 1.0f);
                        Memory::WriteFloat32(iconNull + kPaneScale + 4, 1.0f);
                        if (const uint32_t shadow = FindChildPane(iconNull, "chara_icon_sha"); shadow != 0) {
                            Memory::Write8(shadow + 0xBB, Memory::Read8(shadow + 0xBB) & ~1u);
                        }
                        if (const uint32_t icon = FindChildPane(iconNull, "chara_icon"); icon != 0) {
                            Memory::WriteFloat32(icon + kPaneTrans, 0.0f);
                            Memory::WriteFloat32(icon + kPaneTrans + 4, 0.0f);
                            Memory::WriteFloat32(icon + kPaneScale, 1.0f);
                            Memory::WriteFloat32(icon + kPaneScale + 4, 1.0f);
                            Memory::WriteFloat32(icon + 0x4C, tvc.w);
                            Memory::WriteFloat32(icon + 0x50, tvc.h);
                            Memory::Write8(icon + 0xB8, 255);
                        }
                    }
                }
                continue;
            }
            const bool caption0 = c.name == "caption0", caption1 = c.name == "caption1", title = c.name == "title";
            if (caption0 || caption1 || title) {
                // The lower third, bottom left of the TV cell: one row (a solo shot) or two (a fight, ahead
                // first) a little larger than the tower's, the title above them in the LIVE text's style.
                // It slides in from the left over 14 steps, holds, and slides out (g_captionSlide).
                const Rect tvc = cell(g_tvFirst);
                const float pitchUnits = 34.0f;      // a result row's height (rows 1-12 span 374 units)
                const float kc = towerK * 1.25f;     // row scale
                const float rowH = pitchUnits * kc;
                const float margin = tvc.h * 0.04f;
                const bool two = TowerCaptionRow(1) != 0 && Memory::Read8(TowerCaptionRow(1) + 0x80) == 0;
                const float bottom = tvc.top - tvc.h;
                const float row1Y = bottom + margin + rowH * 0.5f;         // the lower row
                const float topRowY = two ? row1Y + rowH : row1Y;           // the upper (or only) row
                const float t = static_cast<float>(g_captionSlide);
                float show = 1.0f;
                if (t < 14.0f) {
                    show = t / 14.0f;
                } else if (t > 284.0f) {
                    show = std::max(0.0f, 1.0f - (t - 284.0f) / 14.0f);
                }
                show = 1.0f - (1.0f - show) * (1.0f - show) * (1.0f - show); // ease out
                const float slide = -(1.0f - show) * tvc.w;
                saved.push_back({pane,
                                 {Memory::ReadFloat32(pane + kPaneTrans), Memory::ReadFloat32(pane + kPaneTrans + 4),
                                  Memory::ReadFloat32(pane + kPaneScale), Memory::ReadFloat32(pane + kPaneScale + 4)}});
                if (title) {
                    constexpr float kTextH = 52.0f; // the LIVE layout's text pane ("menu_text", 220 x 52)
                    const float kt = rowH * 1.4f / kTextH;
                    // Centred over the rows, its text box widened to their width: the LIVE layout's 220
                    // units clipped longer titles ("BIGGEST CO...", user test Dec 2, 2026).
                    const float rowsWidth = (kTowerRowRight - kTowerRowLeft) * kc;
                    if (const uint32_t text = FindChildPane(pane, "menu_text"); text != 0) {
                        Memory::WriteFloat32(text + 0x4C, kTitleBoxWidth); // = rowsWidth / kt
                    }
                    Memory::WriteFloat32(pane + kPaneTrans, tvc.x + margin + rowsWidth * 0.5f + slide);
                    Memory::WriteFloat32(pane + kPaneTrans + 4, topRowY + rowH * 0.5f + kTextH * 0.5f * kt);
                    Memory::WriteFloat32(pane + kPaneScale, kt);
                    Memory::WriteFloat32(pane + kPaneScale + 4, kt);
                } else {
                    Memory::WriteFloat32(pane + kPaneTrans, tvc.x + margin - kTowerRowLeft * kc + slide);
                    Memory::WriteFloat32(pane + kPaneTrans + 4, caption0 ? topRowY : row1Y);
                    Memory::WriteFloat32(pane + kPaneScale, kc);
                    Memory::WriteFloat32(pane + kPaneScale + 4, kc);
                    TrimTowerRow(pane);
                }
                continue;
            }
            if (c.name == "live") {
                // The LIVE graphic (one text pane, "menu_text", 220 x 52 units) sits at the full screen's top
                // left in Live View; here it goes in the TV cell's top-right corner, its height
                // MKW_EIGHT_VIEW_TV_LIVE_SCALE (default 0.1) of the cell's.
                static const float s_liveH = towerSetting("MKW_EIGHT_VIEW_TV_LIVE_SCALE", 0.10f);
                constexpr float kLiveW = 220.0f, kLiveH = 52.0f;
                const Rect tvc = cell(g_tvFirst);
                const float k = tvc.h * s_liveH / kLiveH;
                const float margin = tvc.h * 0.03f;
                saved.push_back({pane,
                                 {Memory::ReadFloat32(pane + kPaneTrans), Memory::ReadFloat32(pane + kPaneTrans + 4),
                                  Memory::ReadFloat32(pane + kPaneScale), Memory::ReadFloat32(pane + kPaneScale + 4)}});
                Memory::WriteFloat32(pane + kPaneTrans, tvc.x + tvc.w - margin - kLiveW * 0.5f * k);
                Memory::WriteFloat32(pane + kPaneTrans + 4, tvc.top - margin - kLiveH * 0.5f * k);
                Memory::WriteFloat32(pane + kPaneScale, k);
                Memory::WriteFloat32(pane + kPaneScale + 4, k);
                continue;
            }
            saved.push_back({pane,
                             {Memory::ReadFloat32(pane + kPaneTrans), Memory::ReadFloat32(pane + kPaneTrans + 4),
                              Memory::ReadFloat32(pane + kPaneScale), Memory::ReadFloat32(pane + kPaneScale + 4)}});
            // Row i (position i + 1) sits in its slot (TowerSlot: glides between slots as the tower
            // collapses to the leaders and the karts in the shot), with its fade as the pane's alpha.
            uint32_t rowIndex = 0;
            while (rowIndex < kTowerRows && TowerRow(rowIndex) != c.ctrl) {
                ++rowIndex;
            }
            Memory::WriteFloat32(pane + kPaneTrans, towerAx + (Memory::ReadFloat32(pane + kPaneTrans) - towerX0) * towerK);
            Memory::WriteFloat32(pane + kPaneTrans + 4, towerAy - TowerSlot(rowIndex) * towerPitch * towerK);
            Memory::Write8(pane + 0xB8, static_cast<uint8_t>(std::lround(TowerFade(rowIndex) * 255.0f)));
            Memory::WriteFloat32(pane + kPaneScale, Memory::ReadFloat32(pane + kPaneScale) * towerK);
            Memory::WriteFloat32(pane + kPaneScale + 4, Memory::ReadFloat32(pane + kPaneScale + 4) * towerK);
            TrimTowerRow(pane);
            continue;
        }
        const bool isMap = c.name.rfind("map_", 0) == 0;
        if (c.owner < 0 && !isMap) {
            continue;
        }
        Saved s{pane,
                {Memory::ReadFloat32(pane + kPaneTrans), Memory::ReadFloat32(pane + kPaneTrans + 4),
                 Memory::ReadFloat32(pane + kPaneScale), Memory::ReadFloat32(pane + kPaneScale + 4)}};
        saved.push_back(s);
        if (isMap) {
            moveMap(pane);
            // Like the rank and lap, the map slides in by animating its "race_null" child (parked
            // 360 units down before the countdown). Shrunk with the map, that parked spot was
            // partly on screen, so its offset keeps the 4-player size.
            const uint32_t slide = FindChildPane(pane, "race_null");
            if (slide != 0) {
                saved.push_back({slide,
                                 {Memory::ReadFloat32(slide + kPaneTrans), Memory::ReadFloat32(slide + kPaneTrans + 4),
                                  Memory::ReadFloat32(slide + kPaneScale),
                                  Memory::ReadFloat32(slide + kPaneScale + 4)}});
                // A little further than the 4-player distance: at the 3x2 size the parked map's top
                // still peeked out at the bottom before the start (user playtest Dec 1, 2026). The
                // slide ends at 0, so only the parked spot and the slide-in path move.
                constexpr float kMapParkExtra = 1.3f;
                Memory::WriteFloat32(slide + kPaneTrans + 4,
                                     Memory::ReadFloat32(slide + kPaneTrans + 4) * kMapParkExtra / mapScale);
            }
            const uint32_t group = c.ctrl + kCtrlChildren;
            const uint32_t data = Memory::Read32(group);
            const uint32_t count = Memory::Read32(group + 0x10);
            for (uint32_t i = 0; data != 0 && i < count && i < 64; ++i) {
                const uint32_t child = Memory::Read32(data + i * 4);
                const uint32_t childPane = child != 0 ? Memory::Read32(child + kCtrlRootPane) : 0;
                if (childPane == 0) {
                    continue;
                }
                saved.push_back({childPane,
                                 {Memory::ReadFloat32(childPane + kPaneTrans),
                                  Memory::ReadFloat32(childPane + kPaneTrans + 4),
                                  Memory::ReadFloat32(childPane + kPaneScale),
                                  Memory::ReadFloat32(childPane + kPaneScale + 4)}});
                // The icons are controls of their own placed in the same layer units as the map, so
                // they are scaled and moved with it. One parked below the screen before the start
                // stays where it is: scaled toward the centre, it peeked out at the bottom (user
                // playtest Dec 1, 2026).
                const float parkedY = Memory::ReadFloat32(childPane + kPaneTrans + 4);
                moveMap(childPane);
                if (parkedY < -halfH) {
                    // Twice as far: at its own distance the icon's highlight cone still showed.
                    Memory::WriteFloat32(childPane + kPaneTrans + 4, parkedY * 2.0f);
                }
            }
        } else {
            const uint32_t owner = static_cast<uint32_t>(c.owner);
            const Rect q = quadrant(QuadrantOf(owner));
            const Rect cl = cell(owner);
            PlaceInCell(pane, q, cl, CellScale());
            PlaceOuterEdge(pane, c.name, cl, owner);
            // The rank, lap and item window slide in and out by animating their "race_null"
            // child (parked 360 units up before the countdown, and for an empty item window).
            // That offset is in the control's own units, so shrinking and moving the control made
            // the parked spot land inside the cell (a small "LAP" at its top during the intro).
            // The vertical offset is scaled so the parked spot clears the cell's top edge by the
            // same margin as it clears the quadrant's in the 4-player layout (the slide in between
            // stays linear); sideways offsets are halved like the cell width.
            constexpr float kParkedSlide = 360.0f;
            const uint32_t slide = FindChildPane(pane, "race_null");
            const float scaleBefore = s.v[2];
            const float scaleAfter = Memory::ReadFloat32(pane + kPaneScale);
            if (slide != 0 && scaleAfter > 0.0f && scaleBefore > 0.0f) {
                saved.push_back({slide,
                                 {Memory::ReadFloat32(slide + kPaneTrans), Memory::ReadFloat32(slide + kPaneTrans + 4),
                                  Memory::ReadFloat32(slide + kPaneScale),
                                  Memory::ReadFloat32(slide + kPaneScale + 4)}});
                const float margin = s.v[1] + kParkedSlide * scaleBefore - q.top; // above the quadrant
                const float yAfter = Memory::ReadFloat32(pane + kPaneTrans + 4);
                const float fy = std::max(0.0f, (cl.top + margin - yAfter) / (kParkedSlide * scaleAfter));
                const float fx = scaleBefore / scaleAfter * CellScale();
                Memory::WriteFloat32(slide + kPaneTrans, Memory::ReadFloat32(slide + kPaneTrans) * fx);
                Memory::WriteFloat32(slide + kPaneTrans + 4, Memory::ReadFloat32(slide + kPaneTrans + 4) * fy);
            }
        }
        if (g_hudLogNow) {
            RT_LOGF("eight-view", "  place %-26s owner %2d hidden %u (%.1f %.1f s %.2f) -> (%.1f %.1f s %.2f) children %u\n",
                    c.name.c_str(), c.owner, Memory::Read8(c.ctrl + 0x80), s.v[0], s.v[1], s.v[2],
                    Memory::ReadFloat32(pane + kPaneTrans), Memory::ReadFloat32(pane + kPaneTrans + 4),
                    Memory::ReadFloat32(pane + kPaneScale), Memory::Read32(c.ctrl + 0x68 + 0x4));
        }
    }
    // Draw the page once per cell, clipped to that cell with only its controls visible, so
    // nothing a control animates outside its own area (the item window parks itself 360 units
    // up when empty, further than a half-height cell) shows up in a neighbour; then once more,
    // unclipped, for the shared controls (minimap).
    const uint32_t page = ctx->gpr[3];
    const float vx = g_viewportState[0];
    const float vy = g_viewportState[1];
    const float vw = g_viewportState[2];
    const float vh = g_viewportState[3];
    g_efbFrame = {vx, vy, vw, vh};
    const int32_t sl = g_scissorLeft, st = g_scissorTop, sw = g_scissorWidth, sh = g_scissorHeight;
    std::vector<uint8_t> hidden(g_hudControls.size());
    for (size_t i = 0; i < g_hudControls.size(); ++i) {
        hidden[i] = Memory::Read8(g_hudControls[i].ctrl + 0x80);
    }
    const auto drawWith = [&](int32_t owner) {
        for (size_t i = 0; i < g_hudControls.size(); ++i) {
            const bool mine = g_hudControls[i].owner == owner;
            Memory::Write8(g_hudControls[i].ctrl + 0x80, mine ? hidden[i] : 1);
        }
        ctx->gpr[3] = page;
        ctx->gpr[4] = pass;
        MKW_GUEST_NEXT(8060235C)(ctx);
    };
    // The countdown (count_*) is only started for the human slots, and it is the same for every
    // racer, so a spectator cell shows the countdown of the human slot whose layout it borrows.
    // Only until "GO!" has gone: the same control later shows that human's FINISH, which the
    // spectator cell below showed too. Raceinfo +0x28: race stage (0 intro, 1 countdown, 2 race,
    // 4 finished); "GO!" shows for about a second after the race stage starts.
    // Counted in race logic steps (EightViewRaceTick), so it lasts the same at 30 and 60 fps.
    const bool countdownRunning = g_countdownSteps < kGoSteps;
    const auto drawBorrowedCountdown = [&](uint32_t screen) {
        const int32_t from = static_cast<int32_t>(QuadrantOf(screen));
        bool any = false;
        for (size_t i = 0; i < g_hudControls.size(); ++i) {
            const HudControl& c = g_hudControls[i];
            const bool borrow = c.owner == from && c.name.rfind("count", 0) == 0 &&
                                Memory::Read32(c.ctrl + kCtrlPass) == pass;
            Memory::Write8(c.ctrl + 0x80, borrow ? hidden[i] : 1);
            if (!borrow) {
                continue;
            }
            const uint32_t pane = Memory::Read32(c.ctrl + kCtrlRootPane);
            for (const Saved& sv : saved) {
                if (sv.pane != pane) {
                    continue;
                }
                Memory::WriteFloat32(pane + kPaneTrans, sv.v[0]);
                Memory::WriteFloat32(pane + kPaneTrans + 4, sv.v[1]);
                Memory::WriteFloat32(pane + kPaneScale, sv.v[2]);
                Memory::WriteFloat32(pane + kPaneScale + 4, sv.v[3]);
                PlaceInCell(pane, quadrant(static_cast<uint32_t>(from)), cell(screen), CellScale());
                PlaceOuterEdge(pane, c.name, cell(screen), screen);
                any = true;
            }
        }
        if (any) {
            ctx->gpr[3] = page;
            ctx->gpr[4] = pass;
            MKW_GUEST_NEXT(8060235C)(ctx);
        }
    };
    for (uint32_t screen = 0; screen < g_state.screens; ++screen) {
        if (IsTvScreen(screen)) {
            continue; // no HUD of its own
        }
        const float cw = vw / static_cast<float>(GridColumns());
        const float ch = vh / 2.0f;
        const float cl = CellEdge(vx, vw, GridColumn(screen));
        GX__SetScissor_80173430(static_cast<uint32_t>(cl + 0.5f),
                                static_cast<uint32_t>(vy + GridRow(screen) * ch + 0.5f),
                                static_cast<uint32_t>(CellEdge(vx, vw, GridColumn(screen) + 1) - cl + 0.5f),
                                static_cast<uint32_t>(ch + 0.5f));
        drawWith(static_cast<int32_t>(screen));
        if (screen >= g_state.nativeScreens && countdownRunning) {
            drawBorrowedCountdown(screen);
        }
    }
    // The TV cell has no HUD of its own; it gets the tower's rows, clipped to the cell.
    if (tower) {
        const float cw = vw / static_cast<float>(GridColumns());
        const float ch = vh / 2.0f;
        const float cl = CellEdge(vx, vw, GridColumn(g_tvFirst));
        GX__SetScissor_80173430(static_cast<uint32_t>(cl + 0.5f),
                                static_cast<uint32_t>(vy + GridRow(g_tvFirst) * ch + 0.5f),
                                static_cast<uint32_t>(CellEdge(vx, vw, GridColumn(g_tvFirst) + 1) - cl + 0.5f),
                                static_cast<uint32_t>(ch + 0.5f));
        drawWith(kTowerOwner);
    }
    GX__SetScissor_80173430(static_cast<uint32_t>(sl), static_cast<uint32_t>(st), static_cast<uint32_t>(sw),
                            static_cast<uint32_t>(sh));
    drawWith(-1);
    for (size_t i = 0; i < g_hudControls.size(); ++i) {
        Memory::Write8(g_hudControls[i].ctrl + 0x80, hidden[i]);
    }
    for (const Saved& s : saved) {
        Memory::WriteFloat32(s.pane + kPaneTrans, s.v[0]);
        Memory::WriteFloat32(s.pane + kPaneTrans + 4, s.v[1]);
        Memory::WriteFloat32(s.pane + kPaneScale, s.v[2]);
        Memory::WriteFloat32(s.pane + kPaneScale + 4, s.v[3]);
    }
}

bool g_drawingSharedHud = false; // inside RendererRaceUIOrtho::Draw with the 8-view HUD active

// MKW_EIGHT_VIEW_HUDLOG=1: once the race has run a while, log every HUD control (developer aid).
void DumpPaneTree(uint32_t pane, int depth) {
    if (pane < 0x80000000u || depth > 5) {
        return;
    }
    std::string name;
    for (uint32_t i = 0; i < 16; ++i) {
        const char c = static_cast<char>(Memory::Read8(pane + 0xBC + i));
        if (c == '\0') {
            break;
        }
        name.push_back(c);
    }
    RT_LOGF("eight-view", "    %*s%-16s vis %u alpha %3u pos %.1f %.1f scale %.2f %.2f size %.0f %.0f\n", depth * 2, "",
            name.c_str(), Memory::Read8(pane + 0xBB) & 1u, Memory::Read8(pane + 0xB8), Memory::ReadFloat32(pane + 0x2C),
            Memory::ReadFloat32(pane + 0x30), Memory::ReadFloat32(pane + 0x44), Memory::ReadFloat32(pane + 0x48),
            Memory::ReadFloat32(pane + 0x4C), Memory::ReadFloat32(pane + 0x50));
    const uint32_t count = Memory::Read32(pane + 0x10);
    const uint32_t head = pane + 0x14;
    uint32_t node = Memory::Read32(head);
    for (uint32_t i = 0; i < count && i < 32 && node != head && node >= 0x80000000u; ++i) {
        DumpPaneTree(node - 4, depth + 1);
        node = Memory::Read32(node);
    }
}

void DumpHudControls() {
    static const bool enabled = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_HUDLOG");
        return v != nullptr && std::strcmp(v, "0") != 0;
    }();
    static uint32_t frames = 0;
    ++frames;
    if (enabled && (frames == 700 || frames == 1000 || frames == 1300)) {
        for (const HudControl& c : g_hudControls) {
            if (c.name.rfind("CtrlRaceItemWindow", 0) == 0 && (c.owner == 1 || c.owner == 5)) {
                RT_LOGF("eight-view", "  item window owner %d (frame %u):\n", c.owner, frames);
                DumpPaneTree(Memory::Read32(c.ctrl + kCtrlRootPane), 0);
            }
        }
    }
    // MKW_EIGHT_VIEW_HUDLOG=1 logs HUD frame 600; a larger number logs that HUD frame instead.
    static const uint32_t logFrame = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_HUDLOG");
        const long n = v != nullptr ? std::strtol(v, nullptr, 10) : 0;
        return n > 1 ? static_cast<uint32_t>(n) : 600u;
    }();
    if (!enabled || frames != logFrame) {
        return;
    }
    g_hudLogNow = true;
    RT_LOGF("eight-view", "hud projection extent %.1f x %.1f\n",
            g_projectionVector[1] != 0.0f ? 1.0f / g_projectionVector[1] : 0.0f,
            g_projectionVector[3] != 0.0f ? 1.0f / g_projectionVector[3] : 0.0f);
    for (size_t i = 0; i < g_hudControls.size(); ++i) {
        const HudControl& c = g_hudControls[i];
        const uint32_t pane = Memory::Read32(c.ctrl + kCtrlRootPane);
        RT_LOGF("eight-view", "  ctrl %2zu %-26s owner %2d pass %u hidden %u pos %.1f %.1f scale %.3f %.3f\n", i,
                c.name.c_str(), c.owner, Memory::Read32(c.ctrl + kCtrlPass), Memory::Read8(c.ctrl + 0x80),
                pane ? Memory::ReadFloat32(pane + kPaneTrans) : 0.0f,
                pane ? Memory::ReadFloat32(pane + kPaneTrans + 4) : 0.0f,
                pane ? Memory::ReadFloat32(pane + kPaneScale) : 0.0f,
                pane ? Memory::ReadFloat32(pane + kPaneScale + 4) : 0.0f);
    }
}
} // namespace

void ResetDivider();

void ClearHudControls() {
    g_hudControls.clear();
    g_hudPage = 0;
    ResetDivider();
}

// ---- TV timing tower: the results screen's rows on the race HUD (docs/8-player/22) ------------
// The game's own standings row, CtrlRaceResult (result/ctrl/ResultVS.brctr in Race.szs: position,
// character face, name, player-coloured highlight), built 12 times on the race HUD page the way
// Pages::GPVSLeaderboardUpdate::OnInit (USA 0x80859D50) builds them on the results page, filled from
// the standings with the game's CtrlRaceResult::Fill / FillName (as its FillRows, USA 0x8085A1C8) and
// drawn shrunk into the TV cell. MKW_EIGHT_VIEW_TV_TOWER=0 leaves it out.
namespace {
constexpr uint32_t kResultRowSize = 408;   // GPVSLeaderboardUpdate::OnInit: new(408)
constexpr uint32_t kResultRowNumber = 372; // u8, 1-based: the row's layout variant (CtrlRaceResult::Load)
constexpr uint32_t kResultRowFlag = 380;   // u8, 0 (as OnInit)
constexpr uint32_t kResultRowTally = 384;  // f32 points count-up (CtrlRaceResult::OnUpdate); 0: none
constexpr uint32_t kResultRowExtra = 404;  // u32, 0 (as OnInit)
constexpr uint32_t kCtrlHidden = 0x80;     // u8, UIControl: not drawn
uint32_t g_towerBase = 0;                  // first control index of the tower in the HUD page, 0 if none
std::array<uint32_t, kTowerRows> g_towerRows{};
std::array<int32_t, kTowerRows> g_towerShown{}; // racer each row was last filled with, -1 none
constexpr uint32_t kLiveSize = 408; // RaceHUD::InitCtrlRaceBase: new(408) for CtrlRaceLive
uint32_t g_liveVtable = 0;          // CtrlRaceLive's vtable when found (LiveVtable), else 0
uint32_t g_towerLive = 0;           // the built CtrlRaceLive control
uint32_t g_replayScreen = 0;        // the result row used as the replay screen
// Replay rings (see "Instant replays" with the TV director): sizes, and the block keying the copies.
constexpr uint32_t kHotSlots = 2;            // players recorded at once
constexpr uint32_t kRingFrames = 70;         // 2.3 s at 30 copies a second
uint32_t g_ringBlock = 0;                    // guest memory for the ring copies, one copy's size per slot
uint32_t g_ringStride = 0;                   // bytes per slot (a copy's GX size: RGBA8 4x4 tiles, 64 bytes each)
uint32_t g_ringSlots = 0;                    // hot players the block holds rings for (kHotSlots, or 1)
constexpr uint32_t kCaptionRows = 2;         // the lower third's rows: the karts in the TV shot
std::array<uint32_t, kCaptionRows> g_captionRows{};
std::array<int32_t, kCaptionRows> g_captionShown{-1, -1}; // racer each was last filled with
uint32_t g_captionTitle = 0;                 // a second CtrlRaceLive: the caption's title text
const char* g_captionTitleText = nullptr;    // the title it shows
const char* const kCaptionTitleKeep = "";    // FillCaption: show the title as it is (set by SetCaptionTitleMessage)

// CtrlRaceLive's vtable has no entry in guest_versions.inc, but it follows CtrlRaceLiveMessage's
// (PAL 0x808D3CC8, USA 0x808D52D8) at +0x54 in both builds read (USA 0x808D532C). Checked before
// use: in PAL and USA alike, CtrlRaceLive's initLayout (vtable +80) sits 0x88 bytes before
// CtrlRaceLiveMessage's (PAL 0x807EFA00 / 0x807EFA88, USA 0x808425DC / 0x80842664).
uint32_t LiveVtable() {
    const uint32_t message = MKW_GADDR(808D3CC8);
    const uint32_t live = message + 0x54;
    const uint32_t messageInit = Memory::Read32(message + 80);
    const uint32_t liveInit = Memory::Read32(live + 80);
    const bool ok = IsGuestPointer(messageInit) && liveInit + 0x88 == messageInit;
    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        RT_LOGF("eight-view", "TV tower: CtrlRaceLive vtable %08X %s (initLayout %08X, message's %08X)%c", live,
                ok ? "found" : "not confirmed, no LIVE graphic", liveInit, messageInit, 10);
    }
    return ok ? live : 0;
}

bool TowerSwitch() {
    static const bool on = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_TV_TOWER");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    return on;
}
bool TowerWanted() { return TowerSwitch() && HudForSpectators() && g_tvFirst < g_state.screens; }

// Our own controls make no sound: CtrlRaceResult::Load gives a row the results screen's sounds (0xDF,
// 0xE0, UIControl::SetSoundIds), which its animations play as the row appears; at the race start the
// tower's rows played them off screen (user playtest Dec 2, 2026). The race HUD's controls have -1.
void Mute(uint32_t control) {
    Memory::Write32(control + 144, 0xFFFFFFFFu);
    Memory::Write32(control + 148, 0xFFFFFFFFu);
}

// A results row (CtrlRaceResult) on the HUD page at index, built as GPVSLeaderboardUpdate::OnInit
// builds one; number (1-12) picks its layout variant. 0 if it couldn't be allocated.
uint32_t NewResultRow(CpuContext* ctx, uint32_t page, uint32_t index, uint32_t number) {
    ctx->gpr[3] = kResultRowSize;
    MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
    const uint32_t row = ctx->gpr[3];
    if (!IsGuestPointer(row)) {
        return 0;
    }
    ctx->gpr[3] = row;
    MKW_GUEST_FUNC(8063D798)(ctx); // LayoutUIControl::__ct
    Memory::Write32(row, MKW_GADDR(808D3EE8)); // CtrlRaceResult vtable
    Memory::Write8(row + kResultRowNumber, static_cast<uint8_t>(number));
    Memory::Write8(row + kResultRowFlag, 0);
    Memory::WriteFloat32(row + kResultRowTally, 0.0f);
    Memory::Write32(row + kResultRowExtra, 0);
    ctx->gpr[3] = page;
    ctx->gpr[4] = index;
    ctx->gpr[5] = row;
    ctx->gpr[6] = 0;
    MKW_GUEST_FUNC(8060246C)(ctx); // Page::AddControl
    const uint32_t load = Memory::Read32(Memory::Read32(row) + 60); // CtrlRaceResult::Load
    ctx->gpr[3] = row;
    ctx->gpr[12] = load;
    ctx->ctr = load;
    InvokeIndirectCpu(load, ctx);
    Mute(row);
    Memory::Write8(row + kCtrlHidden, 1); // shown once it has a racer
    // The results screen places its rows at depth +50; the race HUD's controls sit at -150
    // (UIControl position z: current +0x0C, base +0x24, +0x54), inside the HUD camera's depth
    // range. At +50 nothing of the row was drawn.
    for (const uint32_t z : {0x0Cu, 0x24u, 0x54u}) {
        Memory::WriteFloat32(row + z, -150.0f);
    }
    return row;
}

// The game's "LIVE" graphic from Live View (online spectating), built as RaceHUD::InitCtrlRaceBase
// builds it for bit 0x200 of GetEnabledCtrlRaceBases: new(408), LayoutUIControl::__ct, the
// CtrlRaceLive vtable, Page::AddControl, then its initLayout (vtable +80: loads
// game_image/Live.brctr and sets message 1337, "LIVE"). The caption's title is a second one.
uint32_t NewLiveText(CpuContext* ctx, uint32_t page, uint32_t index) {
    ctx->gpr[3] = kLiveSize;
    MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
    const uint32_t live = ctx->gpr[3];
    if (!IsGuestPointer(live)) {
        return 0;
    }
    ctx->gpr[3] = live;
    MKW_GUEST_FUNC(8063D798)(ctx); // LayoutUIControl::__ct
    Memory::Write32(live, g_liveVtable);
    ctx->gpr[3] = page;
    ctx->gpr[4] = index;
    ctx->gpr[5] = live;
    ctx->gpr[6] = 0;
    MKW_GUEST_FUNC(8060246C)(ctx); // Page::AddControl
    const uint32_t init = Memory::Read32(g_liveVtable + 80);
    ctx->gpr[3] = live;
    ctx->gpr[12] = init;
    ctx->ctr = init;
    InvokeIndirectCpu(init, ctx);
    Mute(live);
    return live;
}

void BuildTower(CpuContext* ctx, uint32_t page) {
    g_towerRows = {};
    g_towerSlot.fill(0.0f);
    g_towerFade.fill(0.0f);
    g_towerShown.fill(-1);
    g_captionRows = {};
    g_captionShown = {-1, -1};
    g_captionTitle = 0;
    g_captionTitleText = nullptr;
    const CpuContext saved = *ctx;
    uint32_t index = g_towerBase;
    uint32_t built = 0;
    for (uint32_t i = 0; i < kTowerRows; ++i) {
        const uint32_t row = NewResultRow(ctx, page, index++, i + 1);
        if (row == 0) {
            break;
        }
        g_towerRows[i] = row;
        g_hudControls.push_back({row, "tower", kTowerOwner});
        ++built;
    }
    // The replay screen: one more result row, of which only the character picture is shown, stretched over
    // the TV cell, its texture pointed at a ring slot during a replay (RunReplay).
    g_ringBlock = 0; // the ring memory is allocated per race, once the frame size is known (AllocateRings)
    g_ringStride = 0;
    g_ringSlots = 0;
    g_replayScreen = NewResultRow(ctx, page, index++, 1);
    if (g_replayScreen != 0) {
        g_hudControls.push_back({g_replayScreen, "replayscreen", kTowerOwner});
        Memory::WriteFloat32(g_replayScreen + 124, 1000.0f); // draw order key (ControlGroup::Draw sorts on it)
    }
    // The lower third: two more rows (the karts in the shot) under a title.
    for (uint32_t i = 0; i < kCaptionRows; ++i) {
        g_captionRows[i] = NewResultRow(ctx, page, index++, 1);
        if (g_captionRows[i] != 0) {
            g_hudControls.push_back({g_captionRows[i], i == 0 ? "caption0" : "caption1", kTowerOwner});
        }
    }
    if (g_liveVtable != 0) {
        g_towerLive = NewLiveText(ctx, page, index++);
        if (g_towerLive != 0) {
            g_hudControls.push_back({g_towerLive, "live", kTowerOwner});
        }
        g_captionTitle = NewLiveText(ctx, page, index++);
        if (g_captionTitle != 0) {
            Memory::Write8(g_captionTitle + kCtrlHidden, 1);
            // Its text box holds 10 characters (the layout sizes it for "LIVE"): room for 40, with the
            // game's own nw4r::lyt::TextBox::AllocStringBuffer(textBox, length) (PAL 0x8007C3A0).
            const uint32_t root = Memory::Read32(g_captionTitle + kCtrlRootPane);
            // Its width is set now too: the text is wrapped to the box's width when it is set, so a box
            // widened only at draw time still broke "BIGGEST COMEBACK" after 10 characters. The width is the
            // caption rows' width in the title's own units (the same value the draw-time placement writes).
            if (const uint32_t text = root != 0 ? FindChildPane(root, "menu_text") : 0; text != 0) {
                ctx->gpr[3] = text;
                ctx->gpr[4] = 40;
                MKW_GUEST_FUNC(8007C3A0)(ctx);
                Memory::WriteFloat32(text + 0x4C, kTitleBoxWidth);
            }
            g_hudControls.push_back({g_captionTitle, "title", kTowerOwner});
        }
    }
    *ctx = saved;
    RT_LOGF("eight-view", "TV tower: %u result rows built on the race HUD (controls %u-%u), LIVE %s, caption %s%c", built,
            g_towerBase, index - 1, g_towerLive != 0 ? "built" : "not built",
            g_captionRows[0] != 0 && g_captionTitle != 0 ? "built" : "partly built", 10);
}
} // namespace

void NoteTowerRow(uint32_t row, uint32_t racer); // with CtrlRaceResult_Fill below

// Fills the tower from the standings: row i shows the racer in position i + 1. A row is refilled
// only when its racer changes (Fill restarts the row's highlight animation).
void FillTower(CpuContext* ctx, const int32_t* racerAt, uint32_t count, bool show) {
    if (g_towerBase == 0 || g_towerRows[0] == 0) {
        return;
    }
    const CpuContext saved = *ctx;
    for (uint32_t i = 0; i < kTowerRows; ++i) {
        const uint32_t row = g_towerRows[i];
        if (row == 0) {
            continue;
        }
        const int32_t racer = i < count ? racerAt[i] : -1;
        Memory::Write8(row + kCtrlHidden, show && racer >= 0 ? 0 : 1);
        if (racer >= 0 && racer == g_towerShown[i]) {
            // Keep the row in the players 5-8 recolour list (it can be cleared between fills).
            NoteTowerRow(row, static_cast<uint32_t>(racer));
        }
        if (racer < 0 || racer == g_towerShown[i]) {
            continue;
        }
        g_towerShown[i] = racer;
        ctx->gpr[3] = row;
        ctx->gpr[4] = i + 1;
        ctx->gpr[5] = static_cast<uint32_t>(racer);
        MKW_GUEST_FUNC(807F5FEC)(ctx); // CtrlRaceResult::Fill(row, position, racer)
        ctx->gpr[3] = row;
        ctx->gpr[4] = static_cast<uint32_t>(racer);
        MKW_GUEST_FUNC(807F52F4)(ctx); // CtrlRaceResult::FillName(row, racer)
    }
    *ctx = saved;
}

uint32_t EightViewCustomMessage(uint32_t styleMessage, const char* text); // eight_view_menu.cpp

// The lower third: the karts in the TV shot (racer -1 for none), ahead first, under a title, shown
// while show is true. Rows are refilled only when their racer or position changes.
void FillCaption(CpuContext* ctx, int32_t racerA, uint32_t posA, int32_t racerB, uint32_t posB, const char* title,
                 bool show) {
    if (g_towerBase == 0 || g_captionRows[0] == 0) {
        return;
    }
    static std::array<uint32_t, kCaptionRows> s_pos{};
    const CpuContext saved = *ctx;
    const int32_t racers[kCaptionRows] = {racerA, racerB};
    const uint32_t positions[kCaptionRows] = {posA, posB};
    for (uint32_t i = 0; i < kCaptionRows; ++i) {
        const uint32_t row = g_captionRows[i];
        if (row == 0) {
            continue;
        }
        const int32_t racer = racers[i];
        Memory::Write8(row + kCtrlHidden, show && racer >= 0 ? 0 : 1);
        if (racer < 0) {
            continue;
        }
        if (racer == g_captionShown[i] && positions[i] == s_pos[i]) {
            NoteTowerRow(row, static_cast<uint32_t>(racer));
            continue;
        }
        g_captionShown[i] = racer;
        s_pos[i] = positions[i];
        ctx->gpr[3] = row;
        ctx->gpr[4] = positions[i];
        ctx->gpr[5] = static_cast<uint32_t>(racer);
        MKW_GUEST_FUNC(807F5FEC)(ctx); // CtrlRaceResult::Fill(row, position, racer)
        ctx->gpr[3] = row;
        ctx->gpr[4] = static_cast<uint32_t>(racer);
        MKW_GUEST_FUNC(807F52F4)(ctx); // CtrlRaceResult::FillName(row, racer)
    }
    if (g_captionTitle != 0) {
        Memory::Write8(g_captionTitle + kCtrlHidden, show && title != nullptr ? 0 : 1);
        if (title != nullptr && title != kCaptionTitleKeep && title != g_captionTitleText) {
            g_captionTitleText = title;
            ctx->gpr[3] = g_captionTitle;
            ctx->gpr[4] = EightViewCustomMessage(1337, title); // in the style of "LIVE"
            ctx->gpr[5] = 0;
            MKW_GUEST_FUNC(8063DDB4)(ctx); // LayoutUIControl::SetMessage
        }
    }
    *ctx = saved;
}

// The tower as a broadcast shows it: compact (positions 1-3, then the karts in the TV shot) most of
// the time; the full order on the grid, in the first 10 s, for 6 s each time the leader starts a lap, and
// after the finish (full). At most the opacity below: a little see-through, quieter than the caption
// (user playtest Dec 2, 2026: twelve solid rows were distracting). MKW_EIGHT_VIEW_TV_TOWER_FULL=1 keeps
// every row.
void LayoutTower(const int32_t* racerAt, uint32_t count, bool show, bool full, int32_t shotA, int32_t shotB) {
    if (g_towerBase == 0 || g_towerRows[0] == 0) {
        return;
    }
    static const bool s_alwaysFull = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_TV_TOWER_FULL");
        return v != nullptr && std::strcmp(v, "0") != 0;
    }();
    static const float s_opacity = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_TV_TOWER_OPACITY");
        return v != nullptr && *v != 0 ? static_cast<float>(std::atof(v)) : 0.82f;
    }();
    // Rows always sit in one seamless stack: each shown row snaps to the next slot, a row that leaves
    // goes at once, and only a row that arrives fades in. (Gliding rows and a gap left them misaligned
    // and unevenly spaced mid-change, and a row fading out overlapped the one fading in; user playtest
    // Dec 2, 2026.)
    constexpr float kFadeInStep = 1.0f / 6.0f;
    full = full || s_alwaysFull;
    float slot = 0.0f;
    for (uint32_t i = 0; i < kTowerRows; ++i) {
        const int32_t racer = i < count ? racerAt[i] : -1;
        const bool want = show && racer >= 0 && (full || i < 3 || racer == shotA || racer == shotB);
        float& fade = g_towerFade[i];
        if (!want) {
            fade = 0.0f;
            Memory::Write8(g_towerRows[i] + kCtrlHidden, 1);
            continue;
        }
        g_towerSlot[i] = slot;
        slot += 1.0f;
        fade = std::min(s_opacity, fade + kFadeInStep);
    }
}

// Sets the caption title to a message id directly (the story card's changing lines).
void SetCaptionTitleMessage(CpuContext* ctx, uint32_t message) {
    if (g_captionTitle == 0) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = g_captionTitle;
    ctx->gpr[4] = message;
    ctx->gpr[5] = 0;
    MKW_GUEST_FUNC(8063DDB4)(ctx); // LayoutUIControl::SetMessage
    *ctx = saved;
    g_captionTitleText = kCaptionTitleKeep;
}

bool EightViewNativeCaption() { return g_towerBase != 0 && g_captionRows[0] != 0 && g_captionTitle != 0; }
bool EightViewNativeTower() { return g_towerBase != 0 && g_towerRows[0] != 0; }
bool EightViewNativeLive() { return g_towerBase != 0 && g_towerLive != 0; }
namespace {
uint32_t TowerRow(uint32_t i) { return EightViewNativeTower() && i < kTowerRows ? g_towerRows[i] : 0; }
uint32_t TowerReplayScreen() { return g_towerBase != 0 ? g_replayScreen : 0; }
uint32_t TowerCaptionRow(uint32_t i) { return g_towerBase != 0 && i < kCaptionRows ? g_captionRows[i] : 0; }
} // namespace

// Pages::RaceHUD::GetCtrlRaceBaseCount / InitCtrlRaceBase: size and build the HUD for 8 slots.
// RaceHUD::OnInit sizes the page's control group with this count, so the tower's rows get room.
extern "C" void RaceHUD_GetCtrlRaceBaseCount_80857b08(CpuContext* ctx) {
    WithHudLocalsRaised(false, [&] { MKW_GUEST_NEXT(80857B08)(ctx); });
    g_towerBase = 0;
    g_towerRows = {};
    g_towerLive = 0;
    g_liveVtable = 0;
    if (TowerWanted()) {
        g_towerBase = ctx->gpr[3];
        g_liveVtable = LiveVtable();
        ctx->gpr[3] += kTowerRows + kCaptionRows + 1 + (g_liveVtable != 0 ? 2u : 0u); // + the replay screen, LIVE, the title
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80857B08, RaceHUD_GetCtrlRaceBaseCount_80857b08, "RaceHUD_GetCtrlRaceBaseCount_80857b08");

extern "C" void RaceHUD_InitCtrlRaceBase_80857cc0(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    WithHudLocalsRaised(true, [&] { MKW_GUEST_NEXT(80857CC0)(ctx); });
    if (g_towerBase != 0) {
        BuildTower(ctx, page);
    }
    g_hudPage = g_hudControls.empty() ? 0 : page;
}
REGISTER_NATIVE_WRAPPER_AS(0x80857CC0, RaceHUD_InitCtrlRaceBase_80857cc0, "RaceHUD_InitCtrlRaceBase_80857cc0");

// Page::AddControl(page, index, control, ...): remember the HUD controls as they are built. Each
// per-player group is added in slot order (rank, lap, item window, countdown x2); a control
// belongs to the slot of the last per-player variant name formatted before it (see snprintf).
extern "C" void Page_AddControl_8060246c(CpuContext* ctx) {
    if (g_hudBuild && ctx->gpr[5] != 0) {
        g_hudControls.push_back({ctx->gpr[5], {}, -1});
    }
    MKW_GUEST_NEXT(8060246C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8060246C, Page_AddControl_8060246c, "Page_AddControl_8060246c");

// snprintf(buf, size, fmt, ...) while the HUD is built. "CtrlRace<Name>_%d_%d" (count, slot)
// names a per-player control's layout variant: slots 4-7 have none of their own, so they get a
// human slot's, and the real player count. Also records names and owning slots.
extern "C" void snprintf_80011938(CpuContext* ctx) {
    if (!g_hudBuild) {
        MKW_GUEST_NEXT(80011938)(ctx);
        return;
    }
    const std::string fmt = ReadGuestString(ctx->gpr[5]);
    const bool slotFormat = IsSlotFormat(fmt);
    int32_t slot = -1;
    // Any count formatted into a variant name ("map_%d", "CtrlRace<Name>_%d_%d", ...) is the
    // raised one; variants only exist for the real player count.
    if (fmt.find("%d") != std::string::npos && ctx->gpr[6] == HudSlots()) {
        ctx->gpr[6] = g_hudBuildLocals;
    }
    if (slotFormat) {
        slot = static_cast<int32_t>(ctx->gpr[7]);
        if (ctx->gpr[7] >= g_state.nativeScreens && ctx->gpr[7] < g_state.screens) {
            ctx->gpr[7] = QuadrantOf(ctx->gpr[7]);
        }
    }
    const uint32_t buffer = ctx->gpr[3];
    MKW_GUEST_NEXT(80011938)(ctx);
    // A "CtrlRace..." variant names a per-player control; the countdown files that follow each
    // group ("count_<n>.brctr") belong to the same slot; any other name is a shared control.
    const std::string name = ReadGuestString(buffer);
    if (IsPerPlayerFormat(fmt)) {
        g_hudBuildSlot = slot;
    }
    if (!g_hudControls.empty() && g_hudControls.back().name.empty()) {
        HudControl& c = g_hudControls.back();
        c.name = name;
        if (IsPerPlayerFormat(fmt)) {
            c.owner = slot;
        } else if (name.rfind("count", 0) == 0) {
            c.owner = g_hudBuildSlot;
        } else {
            c.owner = -1;
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80011938, snprintf_80011938, "snprintf_80011938");

// ---- Split-screen divider lines -------------------------------------------------------------
// The 4-player section draws its "+" divider with a layout control (panes "tate_line", vertical,
// and "yoko_line", horizontal) in a page drawn in the same layer as the HUD. In the 4x2 grid the
// same control is drawn twice more with its root pane shifted a quarter of the screen left and
// right, which adds the two missing vertical lines (the horizontal line just overdraws itself).
namespace {
constexpr uint32_t kGroupData = 0x0;   // ControlGroup: UIControl** controls
constexpr uint32_t kGroupCount = 0x10; // ControlGroup: u32 count
constexpr uint32_t kPageControls = 36; // Page: ControlGroup
constexpr uint32_t kPaneChildCount = 0x10;
constexpr uint32_t kPaneChildHead = 0x14; // ut::LinkList sentinel node; a child's node is pane+4
constexpr uint32_t kPaneName = 0xBC;

bool IsGuestPointer(uint32_t p) {
    return mkw::IsGuestPointer(p); // MEM1, MEM2 (mkw/guest_types.h)
}

bool PaneTreeHasName(uint32_t pane, const char* name, int depth) {
    if (!IsGuestPointer(pane) || depth > 6) {
        return false;
    }
    if (ReadGuestString(pane + kPaneName, 16) == name) {
        return true;
    }
    const uint32_t count = Memory::Read32(pane + kPaneChildCount);
    if (count > 64) {
        return false;
    }
    const uint32_t head = pane + kPaneChildHead;
    uint32_t node = Memory::Read32(head);
    for (uint32_t i = 0; i < count && node != head && IsGuestPointer(node); ++i) {
        if (PaneTreeHasName(node - 4, name, depth + 1)) {
            return true;
        }
        node = Memory::Read32(node);
    }
    return false;
}

uint32_t g_dividerCtrl = 0;   // the partition_line control, once found
uint32_t g_dividerPage = 0;
std::vector<uint32_t> g_dividerSearched; // pages already searched

void FindDivider(uint32_t page) {
    if (g_dividerCtrl != 0 || std::find(g_dividerSearched.begin(), g_dividerSearched.end(), page) != g_dividerSearched.end()) {
        return;
    }
    g_dividerSearched.push_back(page);
    const uint32_t group = page + kPageControls;
    const uint32_t data = Memory::Read32(group + kGroupData);
    const uint32_t count = Memory::Read32(group + kGroupCount);
    if (!IsGuestPointer(data) || count > 256) {
        return;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t ctrl = Memory::Read32(data + i * 4);
        if (!IsGuestPointer(ctrl)) {
            continue;
        }
        const uint32_t root = Memory::Read32(ctrl + kCtrlRootPane);
        if (PaneTreeHasName(root, "tate_line", 0)) {
            g_dividerCtrl = ctrl;
            g_dividerPage = page;
            RT_LOGF("eight-view", "split-screen divider control found (page %08X control %u)\n", page, i);
            return;
        }
    }
}

void DrawExtraDividers(CpuContext* ctx, uint32_t pass) {
    if (g_dividerCtrl == 0 || Memory::Read32(g_dividerCtrl + kCtrlPass) != pass) {
        return;
    }
    const uint32_t pane = Memory::Read32(g_dividerCtrl + kCtrlRootPane);
    if (!IsGuestPointer(pane)) {
        return;
    }
    const float halfW = g_projectionVector[1] != 0.0f ? 1.0f / g_projectionVector[1] : 416.0f;
    // The added lines keep the game's own width (1 unit, 1.5 after the control's scale: about 4 px
    // at 2560 wide), so every border looks like the 4-player cross. They were drawn 0.7 wide
    // before, tuned against the 1-player race section, where the game hides its lines and only a
    // 1 px seam shows. MKW_EIGHT_VIEW_DIVIDER_WIDTH overrides the width (0 or unset: the game's).
    static const float s_width = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_DIVIDER_WIDTH");
        return v != nullptr && *v != 0 ? static_cast<float>(std::atof(v)) : 0.0f;
    }();
    const uint32_t tate = FindChildPane(pane, "tate_line");
    const float tateWidth = tate != 0 ? Memory::ReadFloat32(tate + 0x4C) : 0.0f;
    if (tate != 0 && s_width > 0.0f) {
        Memory::WriteFloat32(tate + 0x4C, s_width);
    }
    const float x = Memory::ReadFloat32(pane + kPaneTrans);
    // Column borders: a quarter of the screen either side of the centre in 4x2; in 3x2 the column
    // edges (CellEdge, in EFB units across the layer's 2 * halfW), whose centre has no border (the
    // game's own centre line is hidden, see Page_Draw).
    const float left = GridColumns() == 3 ? halfW * (2.0f * CellEdge(0.0f, kEfbWidth, 1) / kEfbWidth - 1.0f) : -halfW / 2.0f;
    const float right = GridColumns() == 3 ? halfW * (2.0f * CellEdge(0.0f, kEfbWidth, 2) / kEfbWidth - 1.0f) : halfW / 2.0f;
    for (const float dx : {left, right}) {
        Memory::WriteFloat32(pane + kPaneTrans, x + dx);
        ctx->gpr[3] = g_dividerCtrl;
        ctx->gpr[4] = pass;
        MKW_GUEST_FUNC(8063DB84)(ctx); // LayoutUIControl::Draw
    }
    Memory::WriteFloat32(pane + kPaneTrans, x);
    if (tate != 0) {
        Memory::WriteFloat32(tate + 0x4C, tateWidth);
    }
}
} // namespace

void ResetDivider() {
    g_dividerCtrl = 0;
    g_dividerPage = 0;
    g_dividerSearched.clear();
}

// HUD colours of players 5-8 (GetHudSlotIdColor slots 4-7; two colours, RGBA): unlike players 1-4's
// (yellow, blue, pink, green) and each other's by hue, saturation and brightness. Every player 5-8
// colour comes from here (HUD, results rows, the reconnect icon); docs/8-player/11-player-colours.md.
static constexpr int16_t kExtraHudColours[4][2][4] = {
    {{150, 70, 255, 255}, {205, 165, 255, 255}}, // purple
    {{150, 90, 40, 255}, {210, 165, 115, 255}},  // brown
    {{0, 190, 160, 255}, {120, 235, 215, 255}},  // teal
    {{190, 195, 205, 255}, {240, 240, 245, 255}}, // silver
};

// ControlManipulator::GetHudSlotIdColor(slot, outA, outB): the HUD's two player colours (RGBA as
// s16) for slots 0-3 (yellow, blue, red, green); any other slot gets a neutral default. Slots 4-7
// get kExtraHudColours.
// Set while a spectated racer's name balloon is updated: the colour lookup gets the racer's
// screen instead of its racer index (see CtrlRaceNameBalloon_UpdateInfo below).
static int32_t g_colourSlotOverride = -1;

// Players 5-8's two HUD colours (slot 4-7), for eight_view_menu.cpp's menu cursors.
void EightViewSlotColours(uint32_t slot, int16_t a[4], int16_t b[4]) {
    const auto& colour = kExtraHudColours[(slot - 4u) & 3u];
    for (uint32_t i = 0; i < 4; ++i) {
        a[i] = colour[0][i];
        b[i] = colour[1][i];
    }
}

extern "C" void ControlManipulator_GetHudSlotIdColor_805f0440(CpuContext* ctx) {
    if (g_colourSlotOverride >= 0) {
        ctx->gpr[3] = static_cast<uint32_t>(g_colourSlotOverride);
    }
    const uint32_t slot = ctx->gpr[3];
    // Slots 4-7: players 5-8, in an 8-screen race and in the 5-8 player menus (eight_view_menu.cpp).
    if (!((g_state.active && g_state.screens > 4) || EightViewMenuPlayers() > 4) || slot < 4 || slot > 7) {
        MKW_GUEST_NEXT(805F0440)(ctx);
        return;
    }
    const auto& colour = kExtraHudColours[slot - 4];
    for (uint32_t i = 0; i < 4; ++i) {
        Memory::Write16(ctx->gpr[4] + i * 2, static_cast<uint16_t>(colour[0][i]));
        Memory::Write16(ctx->gpr[5] + i * 2, static_cast<uint16_t>(colour[1][i]));
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x805F0440, ControlManipulator_GetHudSlotIdColor_805f0440,
                           "ControlManipulator_GetHudSlotIdColor_805f0440");

// Page::Draw(page, pass): the HUD page's shared layer is drawn with each control in its cell.
// Incoming-item alerts (CtrlRaceItemBalloon, layout "chase_icon") in a per-player layer: the icon
// pane (+0x190) is placed at the threat's projected position, and its scale is driven by the
// pop/pulse animation, so the alert is shrunk at draw time through its root pane instead: scaled
// by kItemAlertScale and shifted so the icon stays where the game put it.
constexpr float kItemAlertScale = 0.6f;
constexpr float kItemAlertMargin = 40.0f; // half an alert icon, in the alert's own units

void DrawPlayerLayerWithSmallAlerts(CpuContext* ctx) {
    const uint32_t pass = ctx->gpr[4];
    struct Saved {
        uint32_t pane;
        float v[4];
    };
    std::vector<Saved> saved;
    for (const HudControl& c : g_hudControls) {
        if (c.name.rfind("chase_icon", 0) != 0 || Memory::Read32(c.ctrl + kCtrlPass) != pass) {
            continue;
        }
        const uint32_t root = Memory::Read32(c.ctrl + kCtrlRootPane);
        const uint32_t icon = Memory::Read32(c.ctrl + 0x190);
        if (root == 0 || icon == 0) {
            continue;
        }
        Saved sv{root,
                 {Memory::ReadFloat32(root + kPaneTrans), Memory::ReadFloat32(root + kPaneTrans + 4),
                  Memory::ReadFloat32(root + kPaneScale), Memory::ReadFloat32(root + kPaneScale + 4)}};
        saved.push_back(sv);
        const float k = kItemAlertScale;
        const float ix = Memory::ReadFloat32(icon + kPaneTrans) * sv.v[2];
        const float iy = Memory::ReadFloat32(icon + kPaneTrans + 4) * sv.v[3];
        float rx = sv.v[0] + (1.0f - k) * ix;
        float ry = sv.v[1] + (1.0f - k) * iy;
        // Keep the icon inside this layer (the cell): the threat's direction is projected for a
        // 4-player quadrant, so in a half-width cell an item from a wide angle put the alert
        // outside it, heard but not seen. Clamp the icon's centre to the layer's extent less a
        // margin of half an icon.
        const float halfW = g_projectionVector[1] != 0.0f ? 1.0f / std::fabs(g_projectionVector[1]) : 0.0f;
        const float halfH = g_projectionVector[3] != 0.0f ? 1.0f / std::fabs(g_projectionVector[3]) : 0.0f;
        if (halfW > 0.0f && halfH > 0.0f) {
            const float margin = kItemAlertMargin * sv.v[2] * k;
            const float wx = rx + ix * k; // icon centre in layer units
            const float wy = ry + iy * k;
            const float cx = std::clamp(wx, -halfW + margin, halfW - margin);
            const float cy = std::clamp(wy, -halfH + margin, halfH - margin);
            rx += cx - wx;
            ry += cy - wy;
        }
        Memory::WriteFloat32(root + kPaneTrans, rx);
        Memory::WriteFloat32(root + kPaneTrans + 4, ry);
        Memory::WriteFloat32(root + kPaneScale, sv.v[2] * k);
        Memory::WriteFloat32(root + kPaneScale + 4, sv.v[3] * k);
        static const bool s_alertLog = std::getenv("MKW_EIGHT_VIEW_ALERTLOG") != nullptr;
        if (g_hudLogNow || s_alertLog) {
            static uint32_t n = 0;
            if (Memory::Read8(c.ctrl + 0x80) == 0 && ++n % 10 == 1) {
                RT_LOGF("eight-view", "alert pass %u icon (%.1f %.1f) -> (%.1f %.1f) layer %.1f x %.1f%c", pass,
                        sv.v[0] + ix, sv.v[1] + iy, rx + ix * k, ry + iy * k, halfW, halfH, 10);
            }
        }
    }
    MKW_GUEST_NEXT(8060235C)(ctx);
    for (const Saved& sv : saved) {
        Memory::WriteFloat32(sv.pane + kPaneTrans, sv.v[0]);
        Memory::WriteFloat32(sv.pane + kPaneTrans + 4, sv.v[1]);
        Memory::WriteFloat32(sv.pane + kPaneScale, sv.v[2]);
        Memory::WriteFloat32(sv.pane + kPaneScale + 4, sv.v[3]);
    }
}

extern "C" void Page_Draw_8060235c(CpuContext* ctx) {
    if (!g_drawingSharedHud && g_hudPage != 0 && ctx->gpr[3] == g_hudPage) {
        DrawPlayerLayerWithSmallAlerts(ctx);
        return;
    }
    if (g_drawingSharedHud && g_hudPage != 0 && ctx->gpr[3] != g_hudPage) {
        // Another page in the shared layer: the one holding the divider gets two extra lines.
        const uint32_t page = ctx->gpr[3];
        const uint32_t pass = ctx->gpr[4];
        FindDivider(page);
        // 3x2 has no vertical line at the centre: the game's "tate_line" is drawn 0 wide.
        const uint32_t centre = page == g_dividerPage && GridColumns() == 3 && IsGuestPointer(g_dividerCtrl)
                                    ? FindChildPane(Memory::Read32(g_dividerCtrl + kCtrlRootPane), "tate_line")
                                    : 0;
        const float centreWidth = centre != 0 ? Memory::ReadFloat32(centre + 0x4C) : 0.0f;
        if (centre != 0) {
            Memory::WriteFloat32(centre + 0x4C, 0.0f);
        }
        MKW_GUEST_NEXT(8060235C)(ctx);
        if (centre != 0) {
            Memory::WriteFloat32(centre + 0x4C, centreWidth);
        }
        if (page == g_dividerPage) {
            DrawExtraDividers(ctx, pass);
        }
        return;
    }
    if (!g_drawingSharedHud || g_hudPage == 0 || ctx->gpr[3] != g_hudPage) {
        MKW_GUEST_NEXT(8060235C)(ctx);
        return;
    }
    DumpHudControls();
    DrawSharedHud(ctx);
    g_hudLogNow = false;
}
REGISTER_NATIVE_WRAPPER_AS(0x8060235C, Page_Draw_8060235c, "Page_Draw_8060235c");

// ---- Name balloons for the spectated racers --------------------------------------------------
// The HUD keeps one RaceBalloons manager per local slot (page +0x1D4, built for 8 slots above)
// and GetCtrlRaceNameBalloonCount() name balloon controls: control i serves slot i % locals and
// draws in per-player layer 2 + slot. VS multiplayer asks for 4, one per human. Asking for 16 gives
// every slot two, slots 4-7 drawing in layers 6-9; the per-frame update loops over the local count, so it
// runs with the count raised too, and spectator screens draw their own layer.
namespace {
int32_t g_spectatorLayer = -1; // layer RendererRaceUIScreen should draw for a spectator screen
} // namespace

// Name balloons per screen. Multiplayer VS has one per screen (single-player VS has 3), so each
// screen could name only one racer; two give a second name, e.g. for another human player.
constexpr uint32_t kBalloonsPerScreen = 2;

// Pages::VSMultiHUD::GetCtrlRaceNameBalloonCount
extern "C" void VSMultiHUD_GetCtrlRaceNameBalloonCount_806339f8(CpuContext* ctx) {
    MKW_GUEST_NEXT(806339F8)(ctx);
    if (HudForSpectators() && ctx->gpr[3] == g_state.nativeScreens) {
        ctx->gpr[3] = kBalloonsPerScreen * HudSlots();
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x806339F8, VSMultiHUD_GetCtrlRaceNameBalloonCount_806339f8,
                           "VSMultiHUD_GetCtrlRaceNameBalloonCount_806339f8");

// Pages::BattleMultiHUD::GetCtrlRaceNameBalloonCount (USA 0x806029C4): the battle HUD page's count,
// also 4. Same rule as VS.
extern "C" void BattleMultiHUD_GetCtrlRaceNameBalloonCount_80633878(CpuContext* ctx) {
    MKW_GUEST_NEXT(80633878)(ctx);
    if (HudForSpectators() && ctx->gpr[3] == g_state.nativeScreens) {
        ctx->gpr[3] = kBalloonsPerScreen * HudSlots();
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80633878, BattleMultiHUD_GetCtrlRaceNameBalloonCount_80633878,
                           "BattleMultiHUD_GetCtrlRaceNameBalloonCount_80633878");

// Pages::RaceHUD::UpdateRaceBalloons: updates RaceBalloons[0 .. locals).
extern "C" void RaceHUD_UpdateRaceBalloons_80858ae4(CpuContext* ctx) {
    if (g_hudPage == 0) {
        MKW_GUEST_NEXT(80858AE4)(ctx);
        return;
    }
    WithHudLocalsRaised(false, [&] { MKW_GUEST_NEXT(80858AE4)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x80858AE4, RaceHUD_UpdateRaceBalloons_80858ae4, "RaceHUD_UpdateRaceBalloons_80858ae4");

// CtrlRaceNameBalloon::UpdatePosition places the balloon's pane (+0x180) at the racer's projected
// position each frame. Balloons are sized for a 4-player quadrant and long names ran past the
// edge of a cell, so shrink the pane around that anchor point.
constexpr float kBalloonScale = 0.65f;

extern "C" void CtrlRaceNameBalloon_UpdatePosition_807f1094(CpuContext* ctx) {
    const uint32_t balloon = ctx->gpr[3];
    MKW_GUEST_NEXT(807F1094)(ctx);
    if (g_hudPage == 0) {
        return;
    }
    const uint32_t pane = Memory::Read32(balloon + 0x180);
    if (pane != 0) {
        Memory::WriteFloat32(pane + 0x44, kBalloonScale);
        Memory::WriteFloat32(pane + 0x48, kBalloonScale);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x807F1094, CtrlRaceNameBalloon_UpdatePosition_807f1094,
                           "CtrlRaceNameBalloon_UpdatePosition_807f1094");



// CtrlRaceNameBalloon::UpdateInfo(balloon, racer): a local racer's balloon is coloured with its
// player colour (GetHudSlotIdColor(racer index)); CPUs keep the plain balloon. Spectated racers are
// players 5-8 here, so update theirs as a local racer's, coloured by their screen.
extern "C" void CtrlRaceNameBalloon_UpdateInfo_807f0044(CpuContext* ctx) {
    const uint32_t racer = ctx->gpr[4];
    const uint32_t scenario = RaceScenario();
    int32_t screen = -1;
    if (g_hudPage != 0 && scenario != 0) {
        for (uint32_t i = 0; i < g_state.spectatedCount; ++i) {
            if (g_state.spectated[i] == racer && !IsTvIndex(i)) {
                screen = static_cast<int32_t>(g_state.nativeScreens + i);
            }
        }
    }
    if (screen < 0) {
        MKW_GUEST_NEXT(807F0044)(ctx);
        return;
    }
    const uint32_t entry = PlayerEntry(scenario, racer) + kPlayerType;
    const uint32_t type = Memory::Read32(entry);
    Memory::Write32(entry, kTypeLocal);
    g_colourSlotOverride = screen;
    MKW_GUEST_NEXT(807F0044)(ctx);
    g_colourSlotOverride = -1;
    Memory::Write32(entry, type);
}
REGISTER_NATIVE_WRAPPER_AS(0x807F0044, CtrlRaceNameBalloon_UpdateInfo_807f0044, "CtrlRaceNameBalloon_UpdateInfo_807f0044");

// FINISH! for screens 5-8. When a local player finishes, the HUD sets message 1205 ("FINISH!") on
// the first count control of the player's slot and plays its animation 1 (CtrlRaceCount::FadeIn,
// USA 0x807E4670). The HUD only does that for slots 0-3, so for a spectated racer it is done here,
// once, on the first count control of its screen (slots 4-7 have their own count controls).
namespace {
std::array<bool, kPlayerCount> g_spectatorFinishShown{}; // by spectator index
}
void ShowSpectatorFinish(CpuContext* ctx) {
    if (!HudForSpectators() || g_hudControls.empty()) {
        g_spectatorFinishShown = {};
        return;
    }
    const uint32_t raceinfo = Memory::Read32(MKW_GADDR(809BD730));
    const uint32_t players = IsGuestPointer(raceinfo) ? Memory::Read32(raceinfo + 0xC) : 0;
    if (!IsGuestPointer(players)) {
        return;
    }
    for (uint32_t i = 0; i < g_state.spectatedCount && i < g_spectatorFinishShown.size(); ++i) {
        if (IsTvIndex(i)) {
            continue; // no HUD on a TV screen
        }
        const uint32_t info = Memory::Read32(players + g_state.spectated[i] * 4);
        const bool finished = IsGuestPointer(info) && (Memory::Read32(info + 0x38) & 0x2u) != 0;
        if (!finished) {
            g_spectatorFinishShown[i] = false;
            continue;
        }
        if (g_spectatorFinishShown[i]) {
            continue;
        }
        g_spectatorFinishShown[i] = true;
        const int32_t slot = static_cast<int32_t>(g_state.nativeScreens + i);
        for (const HudControl& c : g_hudControls) {
            if (c.owner != slot || c.name.rfind("count", 0) != 0) {
                continue;
            }
            const CpuContext saved = *ctx;
            ctx->gpr[3] = c.ctrl;
            ctx->gpr[4] = 1205; // FINISH!
            ctx->gpr[5] = 0;
            MKW_GUEST_FUNC(8063DDB4)(ctx); // LayoutUIControl::SetMessage
            ctx->gpr[3] = c.ctrl;
            MKW_GUEST_FUNC(807EE3D4)(ctx); // CtrlRaceCount::FadeIn
            *ctx = saved;
            break; // the first count control of the slot
        }
    }
}

// The race's screen count while 8-view is active (8), else 0. For eight_view_audio.cpp, which sizes
// the race audio's per-screen structures when they're created.
uint32_t EightViewScreenCount() {
    return g_state.active ? g_state.screens : 0u;
}

// A screen's stereo pan by grid column (4x2: -1, -0.4, +0.4, +1; 3x2: -1, 0, +1), for eight_view_audio.cpp.
float EightViewColumnPan(uint32_t screen) {
    return ColumnPan(screen);
}

// Whether every spectated racer has finished (Raceinfo +0xC players, +0x38 flag 0x2), for the race
// end check (GMDataVS::CanRaceEnd in boot_race.cpp). True when not in 8-view.
bool EightViewSpectatorsFinished() {
    if (!g_state.active || !g_state.assigned || g_state.spectatedCount == 0) {
        return true;
    }
    const uint32_t raceinfo = Memory::Read32(MKW_GADDR(809BD730));
    const uint32_t players = IsGuestPointer(raceinfo) ? Memory::Read32(raceinfo + 0xC) : 0;
    if (!IsGuestPointer(players)) {
        return true;
    }
    for (uint32_t i = 0; i < g_state.spectatedCount; ++i) {
        if (IsTvIndex(i)) {
            continue; // a TV screen's racer is a CPU: the race doesn't wait for it
        }
        const uint32_t info = Memory::Read32(players + g_state.spectated[i] * 4);
        if (IsGuestPointer(info) && (Memory::Read32(info + 0x38) & 0x2u) == 0) {
            return false;
        }
    }
    return true;
}

// CtrlRace2DMapCharacter::CalculatePosition (USA 0x807E1B20): a racer's minimap icon gets its
// coloured cone (the player highlight, in its HUD colour) only when the racer is a local player
// (race scenario player +0x10 type 0). For a spectated racer the type reads local for the call,
// as for the name balloons; its colour comes from its screen (GetHudSlotIdColor, slots 4-7).
extern "C" void CtrlRace2DMapCharacter_CalculatePosition_807eb3cc(CpuContext* ctx) {
    const uint32_t racer = Memory::Read8(ctx->gpr[3] + 0x1B4);
    const uint32_t scenario = RaceScenario();
    bool spectated = false;
    for (uint32_t i = 0; g_state.active && scenario != 0 && i < g_state.spectatedCount; ++i) {
        spectated |= g_state.spectated[i] == racer && !IsTvIndex(i);
    }
    if (!spectated) {
        MKW_GUEST_NEXT(807EB3CC)(ctx);
        return;
    }
    const uint32_t entry = PlayerEntry(scenario, racer) + kPlayerType;
    const uint32_t type = Memory::Read32(entry);
    Memory::Write32(entry, kTypeLocal);
    MKW_GUEST_NEXT(807EB3CC)(ctx);
    Memory::Write32(entry, type);
}
REGISTER_NATIVE_WRAPPER_AS(0x807EB3CC, CtrlRace2DMapCharacter_CalculatePosition_807eb3cc,
                           "CtrlRace2DMapCharacter_CalculatePosition_807eb3cc");

// Section::Draw(section, layer): RendererRaceUIScreen sends spectator screens to layer 2; send
// them to their own per-player layer instead.
extern "C" void Section_Draw_80622764(CpuContext* ctx) {
    if (g_spectatorLayer >= 0) {
        ctx->gpr[4] = static_cast<uint32_t>(g_spectatorLayer);
    }
    MKW_GUEST_NEXT(80622764)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80622764, Section_Draw_80622764, "Section_Draw_80622764");

// RendererRaceUIScreen::Draw maps screens 0-3 to their per-player layers 2-5 (name balloons) and
// anything else to player 1's. The game sizes each layer's projection to its screen, so human
// screens draw unchanged; spectator screens draw their own layer 6-9 (see Section_Draw above).
extern "C" void RendererRaceUIScreen_Draw_805b41ac(CpuContext* ctx) {
    const int32_t screen = g_state.active ? CurrentScreenIndex(ctx->gpr[3]) : -1;
    if (screen >= 4) {
        if (g_hudPage == 0 || IsTvScreen(static_cast<uint32_t>(screen))) {
            return;
        }
        g_spectatorLayer = 2 + screen;
        MKW_GUEST_NEXT(805B41AC)(ctx);
        g_spectatorLayer = -1;
        return;
    }
    MKW_GUEST_NEXT(805B41AC)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805B41AC, RendererRaceUIScreen_Draw_805b41ac, "RendererRaceUIScreen_Draw_805b41ac");

// RendererRaceUIOrtho::Draw: the full-screen shared layer (Section::Draw(0)).
extern "C" void RendererRaceUIOrtho_Draw_805b42d8(CpuContext* ctx) {
    if (!g_state.active || g_state.screens <= 4) {
        MKW_GUEST_NEXT(805B42D8)(ctx);
        return;
    }
    g_drawingSharedHud = true;
    MKW_GUEST_NEXT(805B42D8)(ctx);
    g_drawingSharedHud = false;
}
REGISTER_NATIVE_WRAPPER_AS(0x805B42D8, RendererRaceUIOrtho_Draw_805b42d8, "RendererRaceUIOrtho_Draw_805b42d8");

// ---- Lakitu for the spectator screens ----------------------------------------------------------
// Lakitu::Manager::CreatePlayers (USA 0x8071A050) loops over the race screens, and for screen i
// makes a Lakitu for the racer hudPlayerIds[i] only when its kart is local (in VS), loading its
// graphics for screen i (Player::LoadGraphics enables model screen bit 16 + i, which
// ModelDirector::UpdateVisibility checks, so a Lakitu only shows on its own screen). The manager is
// a 40-byte object with room for four (players at +0x14, count at +0x24), and its disposer always
// destroys the global instance, so a second real manager cannot be made safely.
//
// Instead the spectated racers' Lakitus live in a bare 40-byte holder: after the game's Init,
// CreatePlayers runs on it with only the spectated karts marked local and each new Lakitu is
// initialised, and the manager calls that just loop over the players (Update, StartCountdownAnm,
// ToggleVisible) run on it too. The holder's
// Lakitus are destroyed through their own virtual destructor just before the real manager's.
namespace {
const uint32_t kKartObjectManager = MKW_GADDR(809C18F8); // KartObjectManager*: +0x20 KartObject*[]
constexpr uint32_t kLakituPlayers = 0x14;
constexpr uint32_t kLakituCount = 0x24;
constexpr uint32_t kLakituManagerSize = 0x28;
constexpr uint32_t kKartLocalFlag = 0x2; // KartObject -> +0 -> +4 -> u32 flags at +0x14
// Lakitu::Player keeps its ModelDirectors (Lakitu, signal board, ...) at +0x4..+0x24, as set up by
// Player::LoadGraphics; +0x28 is its shadow, drawn by ShadowModelsMgr.
constexpr uint32_t kLakituModels = 0x4;
constexpr uint32_t kLakituModelSlots = 9;
constexpr uint32_t kLakituShadow = 0x28; // ModelDirector* of its shadow
constexpr uint32_t kLakituScreen = 0x5D;     // u8, screen it is drawn on

uint32_t g_lakituManager = 0; // the game's manager the holder is attached to
uint32_t g_lakituHolder = 0;

// MEM1 or MEM2: the same check as the rest of the file (a kart or Lakitu in MEM2 was skipped).
bool IsRamPointer(uint32_t p) { return IsGuestPointer(p); }

uint32_t KartFlagsAddress(uint32_t playerId) {
    const uint32_t manager = Memory::Read32(kKartObjectManager);
    if (!IsRamPointer(manager)) {
        return 0;
    }
    const uint32_t karts = Memory::Read32(manager + 0x20);
    const uint32_t kart = IsRamPointer(karts) ? Memory::Read32(karts + playerId * 4) : 0;
    const uint32_t link = IsRamPointer(kart) ? Memory::Read32(kart) : 0;
    const uint32_t settings = IsRamPointer(link) ? Memory::Read32(link + 4) : 0;
    return IsRamPointer(settings) ? settings + 0x14 : 0;
}

struct SavedRegs {
    std::array<uint32_t, 32> gpr;
    uint32_t lr;
    uint32_t cr;
};

SavedRegs SaveRegisters(const CpuContext* ctx) {
    SavedRegs s;
    std::memcpy(s.gpr.data(), ctx->gpr, sizeof(uint32_t) * 32);
    s.lr = ctx->lr;
    s.cr = ctx->cr;
    return s;
}

void RestoreRegisters(CpuContext* ctx, const SavedRegs& s) {
    std::memcpy(ctx->gpr, s.gpr.data(), sizeof(uint32_t) * 32);
    ctx->lr = s.lr;
    ctx->cr = s.cr;
}

void CreateSpectatorLakitus(CpuContext* ctx, uint32_t manager) {
    const uint32_t scenario = RaceScenario();
    if (!HudForSpectators() || !g_state.assigned || scenario == 0) {
        RT_LOGF("eight-view", "Lakitu: spectator screens not ready (assigned %d); none made for them\n",
                g_state.assigned ? 1 : 0);
        return;
    }
    // Which karts count as local while CreatePlayers runs: the spectated racers on screens 4-7 only.
    // The holder has room for four Lakitus; a spectator on screen 3 (3 local players) gets its Lakitu
    // from the game's own manager instead (see LakituManager_Init).
    std::vector<std::pair<uint32_t, uint32_t>> savedFlags;
    for (uint32_t screen = 0; screen < g_state.screens; ++screen) {
        const uint32_t playerId = Memory::Read8(scenario + kHudPlayerIds + screen);
        const uint32_t address = playerId < kPlayerCount ? KartFlagsAddress(playerId) : 0;
        if (address == 0) {
            continue;
        }
        const uint32_t flags = Memory::Read32(address);
        savedFlags.emplace_back(address, flags);
        // A TV screen gets no Lakitu (as the 3-player race's 4th screen: its racer is a CPU).
        const bool local = screen >= 4 && !IsTvScreen(screen);
        Memory::Write32(address, local ? (flags | kKartLocalFlag) : (flags & ~kKartLocalFlag));
    }

    const SavedRegs regs = SaveRegisters(ctx);
    ctx->gpr[3] = kLakituManagerSize;
    MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
    const uint32_t holder = ctx->gpr[3];
    if (IsRamPointer(holder)) {
        for (uint32_t off = 0; off < kLakituManagerSize; off += 4) {
            Memory::Write32(holder + off, Memory::Read32(manager + off));
        }
        for (uint32_t off = kLakituPlayers; off <= kLakituCount; off += 4) {
            Memory::Write32(holder + off, 0);
        }
        ctx->gpr[3] = holder;
        MKW_GUEST_NEXT(8071E480)(ctx); // CreatePlayers
    }
    RestoreRegisters(ctx, regs);
    for (const auto& [address, flags] : savedFlags) {
        Memory::Write32(address, flags);
    }
    if (!IsRamPointer(holder)) {
        RT_LOGF("eight-view", "Lakitu: could not allocate the spectator holder\n");
        return;
    }
    g_lakituManager = manager;
    g_lakituHolder = holder;
    RT_LOGF("eight-view", "Lakitu: %u made for the spectator screens (game made %u)\n",
            Memory::Read32(holder + kLakituCount), Memory::Read32(manager + kLakituCount));
}

// Runs fn with the karts of the spectated racers on screens [first, last) flagged local (Lakitu
// checks its kart's flag). The holder's calls use screens 4-7. The game's manager's calls use the
// spectator screens below 4 (only screen 3, with 3 local players; none otherwise), whose Lakitu the
// game's manager holds.
template <typename Fn>
void WithSpectatorKartsLocal(uint32_t first, uint32_t last, Fn&& fn) {
    const uint32_t scenario = RaceScenario();
    std::array<std::pair<uint32_t, uint32_t>, 8> saved{};
    uint32_t n = 0;
    for (uint32_t screen = std::max(first, g_state.nativeScreens);
         g_state.active && g_state.assigned && scenario != 0 && screen < std::min(last, g_state.screens) &&
         n < saved.size();
         ++screen) {
        const uint32_t playerId = Memory::Read8(scenario + kHudPlayerIds + screen);
        const uint32_t address = playerId < kPlayerCount && !IsTvScreen(screen) ? KartFlagsAddress(playerId) : 0;
        if (address != 0) {
            const uint32_t flags = Memory::Read32(address);
            saved[n++] = {address, flags};
            Memory::Write32(address, flags | kKartLocalFlag);
        }
    }
    fn();
    for (uint32_t i = 0; i < n; ++i) {
        Memory::Write32(saved[i].first, saved[i].second);
    }
}

// Runs a manager call, then the same call with the same arguments on the holder.
void AlsoOnHolder(CpuContext* ctx, void (*next)(CpuContext*)) {
    const uint32_t manager = ctx->gpr[3];
    const SavedRegs before = SaveRegisters(ctx);
    WithSpectatorKartsLocal(0, 4, [&] { next(ctx); });
    if (g_lakituHolder == 0 || manager != g_lakituManager) {
        return;
    }
    const SavedRegs after = SaveRegisters(ctx);
    RestoreRegisters(ctx, before);
    ctx->gpr[3] = g_lakituHolder;
    WithSpectatorKartsLocal(4, 8, [&] { next(ctx); });
    RestoreRegisters(ctx, after);
}
} // namespace

// Lakitu::Manager::Init: CreatePlayers, then each Lakitu's Init (vtable +0xC). The spectator
// Lakitus are made here, right after the game's own (Init's direct call to CreatePlayers is
// bound to the translated function, so a CreatePlayers hook would not see it).
extern "C" void LakituManager_Init_8071e638(CpuContext* ctx) {
    const uint32_t manager = ctx->gpr[3];
    // A spectator on screen 3 (3 local players) has a slot of its own in the game's manager (room for
    // four), so the game makes its Lakitu there: its kart counts as local for the call.
    WithSpectatorKartsLocal(0, 4, [&] { MKW_GUEST_NEXT(8071E638)(ctx); });
    g_lakituManager = 0;
    g_lakituHolder = 0;
    g_spectatorLakituModels.clear();
    g_spectatorLakituShadows.clear();
    static const bool disabled = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_LAKITU");
        return v != nullptr && std::strcmp(v, "0") == 0;
    }();
    if (!g_state.active || disabled) {
        return;
    }
    CreateSpectatorLakitus(ctx, manager);
    if (g_lakituHolder == 0) {
        return;
    }
    const SavedRegs regs = SaveRegisters(ctx);
    const uint32_t count = std::min(Memory::Read32(g_lakituHolder + kLakituCount), 4u);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t player = Memory::Read32(g_lakituHolder + kLakituPlayers + i * 4);
        const uint32_t vtable = IsRamPointer(player) ? Memory::Read32(player) : 0;
        if (!IsRamPointer(vtable)) {
            continue;
        }
        ctx->gpr[3] = player;
        InvokeIndirectCpu(Memory::Read32(vtable + 0xC), ctx);
        const uint32_t screen = Memory::Read8(player + kLakituScreen);
        for (uint32_t m = 0; screen >= 4 && screen < 8 && m < kLakituModelSlots; ++m) {
            const uint32_t md = Memory::Read32(player + kLakituModels + m * 4);
            if (IsRamPointer(md)) {
                g_spectatorLakituModels.emplace_back(md, screen);
            }
        }
        const uint32_t shadow = Memory::Read32(player + kLakituShadow);
        if (screen >= 4 && screen < 8 && IsRamPointer(shadow)) {
            g_spectatorLakituShadows.emplace_back(shadow, screen);
        }
    }
    g_spectatorLakituVisible.fill(true);
    RestoreRegisters(ctx, regs);
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E638, LakituManager_Init_8071e638, "LakituManager_Init_8071e638");

extern "C" void LakituManager_Update_8071e6c0(CpuContext* ctx) {
    AlsoOnHolder(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8071E6C0)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E6C0, LakituManager_Update_8071e6c0, "LakituManager_Update_8071e6c0");

// ToggleVisible(manager, playerId, visible): the race cameras show or hide each camera target's
// Lakitu. For the spectator Lakitus the screen bit it toggles collides with other flags, so the
// wanted state is remembered here and applied in ModelDirector::UpdateVisibility.
extern "C" void LakituManager_ToggleVisible_8071e7ac(CpuContext* ctx) {
    const uint32_t playerId = ctx->gpr[4];
    const bool visible = (ctx->gpr[5] & 0xFF) != 0;
    const uint32_t scenario = RaceScenario();
    for (uint32_t screen = g_state.nativeScreens; g_lakituHolder != 0 && scenario != 0 && screen < g_state.screens;
         ++screen) {
        if (Memory::Read8(scenario + kHudPlayerIds + screen) == playerId && screen - 4 < 4) {
            g_spectatorLakituVisible[screen - 4] = visible;
        }
    }
    AlsoOnHolder(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8071E7AC)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E7AC, LakituManager_ToggleVisible_8071e7ac, "LakituManager_ToggleVisible_8071e7ac");

extern "C" void LakituManager_StartCountdownAnm_8071e8a4(CpuContext* ctx) {
    AlsoOnHolder(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8071E8A4)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E8A4, LakituManager_StartCountdownAnm_8071e8a4,
                           "LakituManager_StartCountdownAnm_8071e8a4");

// The TV's race event log (docs/8-player/23): what happened, to whom, when; defined with the TV director.
enum TvEventType : uint32_t { kTvPass = 1, kTvLeadChange, kTvBlueShell, kTvBlueShellHit, kTvFall, kTvComeback, kTvDuel, kTvItem };
void EightViewTvEvent(uint32_t type, int32_t a, int32_t b);
// The game's GX copy functions as the runtime runs them (gx_copy.cpp: GX worker ordering included).
extern "C" void GX__SetTexCopySrc_8016f478(uint32_t l, uint32_t t, uint32_t w, uint32_t h);
extern "C" void GX__SetTexCopyDst_8016f4dc(uint32_t w, uint32_t h, uint32_t f, uint32_t m);
extern "C" void GX__CopyTex_8016fd74(uint32_t da, uint32_t c);
uint32_t EightViewDynamicMessage(uint32_t slot, uint32_t styleMessage, const char* text); // eight_view_menu.cpp

// Lakitu::Manager::DoEnableRespawnAction(manager, playerId): Kart::Movement::DoRespawn asks the
// manager to send the Lakitu of the respawning racer. The game's manager only holds the local racers'
// Lakitus, so for a spectated CPU it is the holder that has one.
extern "C" void LakituManager_DoEnableRespawnAction_8071e734(CpuContext* ctx) {
    const uint32_t playerId = ctx->gpr[4];
    EightViewTvEvent(kTvFall, static_cast<int32_t>(playerId), -1);
    AlsoOnHolder(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8071E734)(c); });
    static const bool s_log = std::getenv("MKW_EIGHT_VIEW_LAKITULOG") != nullptr;
    if (!s_log || g_lakituHolder == 0) {
        return;
    }
    // The respawn action flag is a byte at +5 of the object at Player +0x1FC.
    const uint32_t count = std::min(Memory::Read32(g_lakituHolder + kLakituCount), 4u);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t player = Memory::Read32(g_lakituHolder + kLakituPlayers + i * 4);
        const uint32_t action = IsRamPointer(player) ? Memory::Read32(player + 0x1FC) : 0;
        if (IsRamPointer(action) && Memory::Read8(action + 5) != 0) {
            RT_LOGF("eight-view", "Lakitu: spectator Lakitu %u (screen %u) sent for racer %u%c", i,
                    Memory::Read8(player + kLakituScreen), playerId, 10);
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E734, LakituManager_DoEnableRespawnAction_8071e734,
                           "LakituManager_DoEnableRespawnAction_8071e734");

// Lakitu::Manager::SetSignal (unnamed, USA 0x8071A4DC; r4 = lamp step): the race start code lights
// the start lamps on every Lakitu's signal board through this, playing animation r4 of the board.
extern "C" void LakituManager_SetSignal_8071e90c(CpuContext* ctx) {
    AlsoOnHolder(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8071E90C)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E90C, LakituManager_SetSignal_8071e90c, "LakituManager_SetSignal_8071e90c");

// Lakitu::Manager::__dt: destroy the holder's Lakitus (virtual dtor at vtable +8, delete = 1) first.
extern "C" void LakituManager_Destroy_8071e390(CpuContext* ctx) {
    const uint32_t manager = ctx->gpr[3];
    if (g_lakituHolder != 0 && manager == g_lakituManager) {
        const uint32_t holder = g_lakituHolder;
        g_lakituHolder = 0;
        g_lakituManager = 0;
        const SavedRegs regs = SaveRegisters(ctx);
        const uint32_t count = std::min(Memory::Read32(holder + kLakituCount), 4u);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t player = Memory::Read32(holder + kLakituPlayers + i * 4);
            const uint32_t vtable = IsRamPointer(player) ? Memory::Read32(player) : 0;
            if (!IsRamPointer(vtable)) {
                continue;
            }
            ctx->gpr[3] = player;
            ctx->gpr[4] = 1;
            InvokeIndirectCpu(Memory::Read32(vtable + 8), ctx);
            Memory::Write32(holder + kLakituPlayers + i * 4, 0);
        }
        ctx->gpr[3] = holder;
        MKW_GUEST_FUNC(80229E14)(ctx); // operator delete
        RestoreRegisters(ctx, regs);
        g_spectatorLakituModels.clear();
        g_spectatorLakituShadows.clear();
        RT_LOGF("eight-view", "Lakitu: %u spectator Lakitus destroyed%c", count, 10);
    }
    MKW_GUEST_NEXT(8071E390)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E390, LakituManager_Destroy_8071e390, "LakituManager_Destroy_8071e390");

// ---- 3D audio listeners for screens 4-7 --------------------------------------------------------
// The race audio puts one nw4r::snd::Sound3DListener at each screen's camera
// (Audio::RaceMgr::UpdatePlayerMatrix, USA 0x807096F4), in a fixed array of four in the sound
// manager (+0x6E4, 88 bytes each, linked into the nw4r Sound3DManager at +0x6BC). The game's 3D
// engine (Audio::Engine3D::UpdateAmbientParam, USA 0x806F296C) walks that list with no bound and
// gives each listener one of a sound's four voice outputs, so the list must never hold more than four.
//
// So four more listeners follow cameras 4-7, kept outside the list: UpdatePlayerMatrix runs a second
// time with the camera array shifted four entries on and the sound manager pointer aimed at a
// shadow block whose listener array is the extra four (RaceMgr's own per-screen arrays are saved
// and restored around it). The extra listeners are then heard through the mixing hook below
// (Audio_Engine3D_UpdateAmbientParam), which runs the engine once per group of four listeners and
// folds the eight results into left and right.
// MKW_EIGHT_VIEW_AUDIO=0 turns it off (audio follows screens 0-3 only).
namespace {
const uint32_t kSoundMgrPtr = MKW_GADDR(809C2898);
const uint32_t kRaceCameraMgrPtr = MKW_GADDR(809C19B8); // +0x18: camera array, one per screen
constexpr uint32_t kSoundListeners = 0x6E4;
constexpr uint32_t kSound3DManager = 0x6BC; // nw4r::snd::Sound3DManager: +0xC count, +0x10 list sentinel
constexpr uint32_t kSoundMgrParam = 0x8BC;  // a float UpdatePlayerMatrix reads from the sound manager
// Only the listener array and that float are read through the sound manager pointer, so the extra
// listeners live in a small block, and the "shadow" manager address is the block minus 0x6E4.
constexpr uint32_t kListenerBlockSize = 0x1E0;
constexpr uint32_t kListenerSize = 88;
constexpr uint32_t kListenerLink = 80; // ut::Link: +0 next, +4 prev
// Audio::RaceMgr's screen count, listener data and positions: mkw::audio::RaceMgr (mkw/guest_types.h).
constexpr uint32_t kCameraArray = 0x18;

uint32_t g_audioRaceMgr = 0;
uint32_t g_shadowSoundMgr = 0;
bool g_extraListenersReady = false;
uint32_t g_extraListeners = 0; // how many of the shadow listeners follow a camera (0 = none)
std::array<uint32_t, 12> g_extraPositions{};  // the same for screens 4-7

bool ExtraAudioDisabled() {
    static const bool off = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_AUDIO");
        return v != nullptr && std::strcmp(v, "0") == 0;
    }();
    return off;
}

uint32_t ExtraListener(uint32_t i) { return g_shadowSoundMgr + kSoundListeners + i * kListenerSize; }

// Called right after Audio::RaceMgr::__ct, while the race heap takes allocations normally (not
// from the per-frame update, where the game's heap refuses them).
void AllocateExtraListeners(CpuContext* ctx, uint32_t raceMgr) {
    g_audioRaceMgr = 0;
    g_shadowSoundMgr = 0;
    g_extraListenersReady = false;
    if (!g_state.active || g_state.screens <= 4 || ExtraAudioDisabled()) {
        return;
    }
    const SavedRegs regs = SaveRegisters(ctx);
    ctx->gpr[3] = kListenerBlockSize;
    MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
    const uint32_t block = ctx->gpr[3];
    RestoreRegisters(ctx, regs);
    if (!IsGuestPointer(block)) {
        RT_LOGF("eight-view", "audio: could not allocate the extra listeners%c", 10);
        return;
    }
    g_shadowSoundMgr = block - kSoundListeners;
    g_audioRaceMgr = raceMgr;
}

// Distance squared from a listener to a world position: the listener holds its camera's view matrix.
float ListenerDistanceSq(uint32_t listener, float x, float y, float z) {
    float d = 0.0f;
    for (uint32_t row = 0; row < 3; ++row) {
        const uint32_t m = listener + row * 16;
        const float v = Memory::ReadFloat32(m) * x + Memory::ReadFloat32(m + 4) * y + Memory::ReadFloat32(m + 8) * z +
                        Memory::ReadFloat32(m + 12);
        d += v * v;
    }
    return d;
}
} // namespace

// Audio::RaceMgr::UpdatePlayerMatrix(raceMgr).
// The finish voice's conditions for each racer (PlayGoalVoice, USA 0x808608BC: CharacterActor +1791 != 0,
// +1788 == 0, +1786 != 0, +1785 == 0, kart status +0xC without 0x80000 / 0x8000000; the finish timer in
// CharacterActor::Update also needs kart status +0x8 bit 0x1 and +1748 past 120), logged when the racer
// finishes and 150 frames later (racers 5-8 had no finish line; Dec 1, 2026 playtest).
void LogFinishVoices() {
    static std::array<int32_t, 8> s_after{-1, -1, -1, -1, -1, -1, -1, -1};
    static std::array<bool, 8> s_finished{};
    const uint32_t raceinfo = Memory::Read32(MKW_GADDR(809BD730));
    const uint32_t players = IsGuestPointer(raceinfo) ? Memory::Read32(raceinfo + 0xC) : 0;
    const uint32_t voices = Memory::Read32(MKW_GADDR(809C4740));
    const uint32_t kartMgr = Memory::Read32(kKartObjectManager);
    const uint32_t karts = IsGuestPointer(kartMgr) ? Memory::Read32(kartMgr + 0x20) : 0;
    if (!IsGuestPointer(players) || !IsGuestPointer(voices) || !IsGuestPointer(karts)) {
        return;
    }
    for (uint32_t r = 0; r < 8; ++r) {
        const uint32_t info = Memory::Read32(players + r * 4);
        const bool finished = IsGuestPointer(info) && (Memory::Read32(info + 0x38) & 0x2u) != 0;
        if (!finished) {
            s_finished[r] = false;
            s_after[r] = -1;
            continue;
        }
        bool log = false;
        if (!s_finished[r]) {
            s_finished[r] = true;
            s_after[r] = 150;
            log = true;
        } else if (s_after[r] > 0 && --s_after[r] == 0) {
            log = true;
        }
        if (!log) {
            continue;
        }
        const uint32_t actor = Memory::Read32(voices + 16364 + r * 4);
        const uint32_t kart = Memory::Read32(karts + r * 4);
        const uint32_t pointers = IsGuestPointer(kart) ? Memory::Read32(kart) : 0;
        const uint32_t status = IsGuestPointer(pointers) ? Memory::Read32(pointers + 4) : 0;
        if (!IsGuestPointer(actor) || !IsGuestPointer(status)) {
            continue;
        }
        RT_LOGF("eight-view",
                "finish voice: racer %u %s: place %u; lines %08X %08X %08X; actor +1785 %u +1786 %u +1788 %u +1791 %u +1773 %d +1748 %u; "
                "kart +0x8 %08X +0xC %08X +0x14 %08X%c",
                r + 1, s_after[r] == 0 ? "later" : "finished", Memory::Read8(info + 0x20), Memory::Read32(actor + 320),
                Memory::Read32(actor + 324), Memory::Read32(actor + 328), Memory::Read8(actor + 1785),
                Memory::Read8(actor + 1786), Memory::Read8(actor + 1788), Memory::Read8(actor + 1791),
                static_cast<int8_t>(Memory::Read8(actor + 1773)), Memory::Read32(actor + 1748),
                Memory::Read32(status + 0x8), Memory::Read32(status + 0xC), Memory::Read32(status + 0x14), 10);
    }
}

extern "C" void Audio_RaceMgr_UpdatePlayerMatrix_80711198(CpuContext* ctx) {
    const uint32_t raceMgr = ctx->gpr[3];
    const SavedRegs before = SaveRegisters(ctx);
    MKW_GUEST_NEXT(80711198)(ctx);
    if (g_state.active) {
        LogFinishVoices();
    }
    g_extraListeners = 0;
    if (!g_state.active || g_state.screens <= 4 || ExtraAudioDisabled()) {
        return;
    }
    const uint32_t soundMgr = Memory::Read32(kSoundMgrPtr);
    const uint32_t cameraMgr = Memory::Read32(kRaceCameraMgrPtr);
    const uint32_t cameras = IsGuestPointer(cameraMgr) ? Memory::Read32(cameraMgr + kCameraArray) : 0;
    const uint32_t extra = std::min(g_state.screens - 4, 4u);
    if (!IsGuestPointer(soundMgr) || !IsGuestPointer(cameras)) {
        return;
    }
    for (uint32_t i = 0; i < extra; ++i) {
        if (!IsGuestPointer(Memory::Read32(cameras + (4 + i) * 4))) {
            static bool s_warned = false;
            if (!s_warned) {
                s_warned = true;
                RT_LOGF("eight-view", "audio: no camera for screen %u; screens 4-7 get no listener%c", 4 + i, 10);
            }
            return;
        }
    }
    const SavedRegs after = SaveRegisters(ctx);
    if (raceMgr != g_audioRaceMgr || g_shadowSoundMgr == 0) {
        return;
    }
    if (!g_extraListenersReady) { // copies of listeners 0-3 (their settings), not linked into any list
        for (uint32_t i = 0; i < 4; ++i) {
            for (uint32_t off = 0; off < kListenerSize; off += 4) {
                Memory::Write32(ExtraListener(i) + off, Memory::Read32(soundMgr + kSoundListeners + i * kListenerSize + off));
            }
            Memory::Write32(ExtraListener(i) + kListenerLink, 0);
            Memory::Write32(ExtraListener(i) + kListenerLink + 4, 0);
        }
        g_extraListenersReady = true;
        RT_LOGF("eight-view", "audio: %u extra 3D listeners for screens 4-%u%c", extra, 3 + extra, 10);
    }
    Memory::Write32(g_shadowSoundMgr + kSoundMgrParam, Memory::Read32(soundMgr + kSoundMgrParam));

    // Second pass over cameras 4.. into the shadow listeners; RaceMgr's per-screen data is put back.
    const mkw::audio::RaceMgr mgr(raceMgr);
    std::array<uint32_t, (mkw::audio::RaceMgr::kScreenDataEnd - mkw::audio::RaceMgr::kScreenDataBegin) / 4> saved{};
    for (uint32_t i = 0; i < saved.size(); ++i) {
        saved[i] = mgr.ScreenDataWord(i).Get();
    }
    const uint8_t count = mgr.ScreenCount().Get();
    mgr.ScreenCount().Set(static_cast<uint8_t>(extra));
    Memory::Write32(cameraMgr + kCameraArray, cameras + 4 * 4);
    Memory::Write32(kSoundMgrPtr, g_shadowSoundMgr);
    RestoreRegisters(ctx, before);
    MKW_GUEST_NEXT(80711198)(ctx);
    for (uint32_t i = 0; i < extra * 3; ++i) { // the spectator cameras' positions, for the pan
        g_extraPositions[i] = mgr.PositionWord(i).Get();
    }
    Memory::Write32(kSoundMgrPtr, soundMgr);
    Memory::Write32(cameraMgr + kCameraArray, cameras);
    mgr.ScreenCount().Set(count);
    for (uint32_t i = 0; i < saved.size(); ++i) {
        mgr.ScreenDataWord(i).Set(saved[i]);
    }
    RestoreRegisters(ctx, after);
    g_extraListeners = extra;
}
REGISTER_NATIVE_WRAPPER_AS(0x80711198, Audio_RaceMgr_UpdatePlayerMatrix_80711198,
                           "Audio_RaceMgr_UpdatePlayerMatrix_80711198");

namespace {
// Listener list surgery shared by the mixing and priority hooks. The nw4r Sound3DManager's listener
// list (+0xC count, +0x10 sentinel; a listener's node at +0x50) normally holds the four screen
// listeners. For one engine call it can be pointed at four other listeners, then put back.
struct ListSnapshot {
    uint32_t manager = 0;
    std::array<uint32_t, 8> nodes{};
    std::array<std::pair<uint32_t, uint32_t>, 9> links{};
    uint32_t count = 0;
};

uint32_t ListenerAt(uint32_t soundMgr, uint32_t index) {
    return index < 4 ? soundMgr + kSoundListeners + index * kListenerSize : ExtraListener(index - 4);
}

ListSnapshot RelinkListeners(uint32_t manager, uint32_t soundMgr, const uint32_t* chosen, uint32_t chosenCount) {
    ListSnapshot snap;
    snap.manager = manager;
    snap.count = 4 + g_extraListeners;
    const uint32_t sentinel = manager + 0x10;
    for (uint32_t i = 0; i < snap.count; ++i) {
        snap.nodes[i] = ListenerAt(soundMgr, i) + kListenerLink;
        snap.links[i] = {Memory::Read32(snap.nodes[i]), Memory::Read32(snap.nodes[i] + 4)};
    }
    snap.links[8] = {Memory::Read32(sentinel), Memory::Read32(sentinel + 4)};
    uint32_t prev = sentinel;
    for (uint32_t c = 0; c < chosenCount; ++c) {
        const uint32_t index = chosen[c];
        const uint32_t node = ListenerAt(soundMgr, index) + kListenerLink;
        Memory::Write32(prev, node);
        Memory::Write32(node + 4, prev);
        prev = node;
    }
    Memory::Write32(prev, sentinel);
    Memory::Write32(sentinel + 4, prev);
    return snap;
}

void RestoreListeners(const ListSnapshot& snap) {
    for (uint32_t i = 0; i < snap.count; ++i) {
        Memory::Write32(snap.nodes[i], snap.links[i].first);
        Memory::Write32(snap.nodes[i] + 4, snap.links[i].second);
    }
    Memory::Write32(snap.manager + 0x10, snap.links[8].first);
    Memory::Write32(snap.manager + 0x14, snap.links[8].second);
}

// Whether the 8-listener mixing applies to this call: 8 screens, extra listeners up. Listeners 0-3
// follow screens 0-3 whoever is on them (with 3 local players, screen 3 is a spectator's), so the
// fold works by screen, not by who is human.
bool FullListenerSet(uint32_t manager, uint32_t soundMgr) {
    return g_state.active && g_state.screens > 4 && g_extraListeners == g_state.screens - 4 &&
           !ExtraAudioDisabled() && IsGuestPointer(soundMgr) && manager == soundMgr + kSound3DManager &&
           IsGuestPointer(g_audioRaceMgr) && Memory::Read32(manager + 0xC) == 4;
}

// Stereo placement: screens in the left two columns of the 4x2 grid are heard on the left, the right
// two on the right, hard left and right, as the game itself pans split-screen voice outputs.
float StereoSplit() {
    return 1.0f;
}

constexpr uint32_t kAmbientVoiceOuts = 0x1C; // SoundAmbientParam: 4 voice outputs of 24 bytes
constexpr uint32_t kVoiceOutSize = 24;       // +0 volume, +4 pitch, +8 pan, ...
constexpr uint32_t kAmbientSize = kAmbientVoiceOuts + 4 * kVoiceOutSize;

// MKW_EIGHT_VIEW_AUDIOLOG=1 (developer aid): every 2000 sound updates, how many were heard by a
// spectator screen's listener, and how many only by one (silent with the game's four listeners).
uint32_t g_audioCalls = 0;
uint32_t g_audioSpectatorHeard = 0;
uint32_t g_audioSpectatorOnly = 0;
} // namespace

// Audio::Engine3D::UpdateAmbientParam(engine, sound3DManager, actorParam (+0: position), soundId,
// updateFlags, ambientParam). The engine gives each listener in the list one voice output, and the
// race's split-screen setup hard-pans voice output k to its screen's side; outputs on one side add up.
//
// With 8 screens the engine runs twice: once for listeners 0-3 (screens 0-3), once with the list
// pointed at the extra listeners and RaceMgr's per-slot positions (read for the pan and Doppler)
// swapped for the spectator cameras' (screens 4-7). The 8 results are folded into two outputs: left
// (screens in columns 1-2: volumes summed, capped at 1, pitch and the other fields from the loudest)
// and right (columns 3-4). The other two outputs are silenced. Every listener is heard and the
// engine never sees more than four.
extern "C" void Audio_Engine3D_UpdateAmbientParam_806f6df4(CpuContext* ctx) {
    const uint32_t manager = ctx->gpr[4];
    const uint32_t ambient = ctx->gpr[8];
    const uint32_t soundMgr = Memory::Read32(kSoundMgrPtr);
    if (!FullListenerSet(manager, soundMgr) || !IsGuestPointer(ambient)) {
        MKW_GUEST_NEXT(806F6DF4)(ctx);
        return;
    }
    const SavedRegs before = SaveRegisters(ctx);
    std::array<uint32_t, kAmbientSize / 4> passA{};
    std::array<uint32_t, kAmbientSize / 4> passB{};
    std::array<uint32_t, kAmbientSize / 4> input{};
    for (uint32_t w = 0; w < input.size(); ++w) {
        input[w] = Memory::Read32(ambient + w * 4);
    }

    MKW_GUEST_NEXT(806F6DF4)(ctx); // screens 0-3
    const SavedRegs after = SaveRegisters(ctx);
    for (uint32_t w = 0; w < passA.size(); ++w) {
        passA[w] = Memory::Read32(ambient + w * 4);
        Memory::Write32(ambient + w * 4, input[w]); // the engine may read what it is given
    }

    static constexpr uint32_t kExtraListenerIds[4] = {4, 5, 6, 7}; // as many as there are extra screens
    const ListSnapshot snap = RelinkListeners(manager, soundMgr, kExtraListenerIds, g_extraListeners);
    const mkw::audio::RaceMgr mgr(g_audioRaceMgr);
    std::array<uint32_t, mkw::audio::RaceMgr::kPositionWords> positions{};
    for (uint32_t w = 0; w < positions.size(); ++w) {
        positions[w] = mgr.PositionWord(w).Get();
        mgr.PositionWord(w).Set(g_extraPositions[w]);
    }
    RestoreRegisters(ctx, before);
    MKW_GUEST_NEXT(806F6DF4)(ctx); // screens 4-7
    for (uint32_t w = 0; w < positions.size(); ++w) {
        mgr.PositionWord(w).Set(positions[w]);
    }
    RestoreListeners(snap);
    for (uint32_t w = 0; w < passB.size(); ++w) {
        passB[w] = Memory::Read32(ambient + w * 4);
    }
    RestoreRegisters(ctx, after);

    // Fold the 8 voice outputs into left and right.
    const auto outWord = [&](const std::array<uint32_t, kAmbientSize / 4>& pass, uint32_t slot, uint32_t field) {
        return pass[(kAmbientVoiceOuts + slot * kVoiceOutSize) / 4 + field];
    };
    const auto asFloat = [](uint32_t bits) {
        float f;
        std::memcpy(&f, &bits, 4);
        return f;
    };
    float sum[2] = {0.0f, 0.0f};
    float loudest[2] = {-1.0f, -1.0f};
    int loudestScreen[2] = {-1, -1};
    float maxA = 0.0f;
    float maxB = 0.0f;
    for (uint32_t screen = 0; screen < g_state.screens; ++screen) {
        const auto& pass = screen < 4 ? passA : passB;
        const float volume = std::max(0.0f, asFloat(outWord(pass, screen & 3u, 0)));
        // By grid column: left half left, right half right; 3x2's middle column is heard on both.
        const int columnSide = ColumnSide(screen);
        for (uint32_t side = 0; side < 2; ++side) {
            if ((side == 0 && columnSide > 0) || (side == 1 && columnSide < 0)) {
                continue;
            }
            sum[side] += volume;
            if (volume > loudest[side]) {
                loudest[side] = volume;
                loudestScreen[side] = static_cast<int>(screen);
            }
        }
        (screen < 4 ? maxA : maxB) = std::max(screen < 4 ? maxA : maxB, volume);
    }
    // The fields before the voice outputs (overall volume, pitch, ...) from the louder pass.
    const auto& header = maxB > maxA ? passB : passA;
    for (uint32_t w = 0; w < kAmbientVoiceOuts / 4; ++w) {
        Memory::Write32(ambient + w * 4, header[w]);
    }
    const float split = StereoSplit();
    for (uint32_t slot = 0; slot < 4; ++slot) {
        const uint32_t side = slot & 1u; // slots 0, 2 left; 1, 3 right
        const int screen = loudestScreen[side];
        const auto& pass = screen < 4 ? passA : passB;
        const uint32_t from = static_cast<uint32_t>(screen) & 3u;
        const uint32_t base = ambient + kAmbientVoiceOuts + slot * kVoiceOutSize;
        for (uint32_t field = 0; field < kVoiceOutSize / 4; ++field) {
            Memory::Write32(base + field * 4, outWord(pass, from, field));
        }
        Memory::WriteFloat32(base + 0, slot < 2 ? std::min(1.0f, sum[side]) : 0.0f);
        Memory::WriteFloat32(base + 8, (side == 0 ? -1.0f : 1.0f) * split);
    }

    static const bool s_log = std::getenv("MKW_EIGHT_VIEW_AUDIOLOG") != nullptr;
    if (s_log) {
        if (maxB > 0.001f) {
            ++g_audioSpectatorHeard;
            if (maxA <= 0.001f) {
                ++g_audioSpectatorOnly;
            }
        }
        if (++g_audioCalls % 2000 == 0) {
            RT_LOGF("eight-view", "audio: of the last 2000 sound updates %u reached a spectator listener, %u only one%c",
                    g_audioSpectatorHeard, g_audioSpectatorOnly, 10);
            g_audioSpectatorHeard = 0;
            g_audioSpectatorOnly = 0;
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x806F6DF4, Audio_Engine3D_UpdateAmbientParam_806f6df4,
                           "Audio_Engine3D_UpdateAmbientParam_806f6df4");

// nw4r::snd::Sound3DManager::detail_GetAmbientPriority(manager, actorParam (+0: position), soundId).
// When voices run short, a sound's priority drops with its distance to the nearest listener. Answer
// it for the nearest four listeners out of all eight, so sounds near a spectator screen keep theirs.
extern "C" void Sound3DManager_GetAmbientPriority_8009da00(CpuContext* ctx) {
    const uint32_t manager = ctx->gpr[3];
    const uint32_t actor = ctx->gpr[4];
    const uint32_t soundMgr = Memory::Read32(kSoundMgrPtr);
    if (!FullListenerSet(manager, soundMgr) || !IsGuestPointer(actor)) {
        MKW_GUEST_NEXT(8009DA00)(ctx);
        return;
    }
    const float x = Memory::ReadFloat32(actor);
    const float y = Memory::ReadFloat32(actor + 4);
    const float z = Memory::ReadFloat32(actor + 8);
    const uint32_t listeners = 4 + g_extraListeners; // 8, or 6 in the 3x2 layout
    std::array<uint32_t, 8> order{0, 1, 2, 3, 4, 5, 6, 7};
    std::array<float, 8> distance{};
    for (uint32_t i = 0; i < listeners; ++i) {
        distance[i] = ListenerDistanceSq(ListenerAt(soundMgr, i), x, y, z);
    }
    std::partial_sort(order.begin(), order.begin() + 4, order.begin() + listeners,
                      [&](uint32_t a, uint32_t b) { return distance[a] < distance[b]; });
    if (order[0] < 4 && order[1] < 4 && order[2] < 4 && order[3] < 4) {
        MKW_GUEST_NEXT(8009DA00)(ctx);
        return;
    }
    const ListSnapshot snap = RelinkListeners(manager, soundMgr, order.data(), 4);
    MKW_GUEST_NEXT(8009DA00)(ctx);
    RestoreListeners(snap);
}
REGISTER_NATIVE_WRAPPER_AS(0x8009DA00, Sound3DManager_GetAmbientPriority_8009da00,
                           "Sound3DManager_GetAmbientPriority_8009da00");

// ---- Sound budget for screens 4-7 ----------------------------------------------------------------
// Audio::RaceMgr::SortAndToggleActors (USA 0x8070B0B4) ranks the race's sound actors by distance
// and mutes those past each kind's budget (LinkedRaceActor::Toggle, USA 0x806FBFCC, sets the actor's
// +29). An actor's distance is the shortest (x + y + z) distance from its position (vtable +20) to the
// listener positions at RaceMgr +0x144, for the screen count at +0x4C: screens 0-3 only. So a sound
// heard only on screens 4-7 ranked as far away and was muted: player 5's own voice (CharacterActor
// +148 +29 = +177 was 1, so the trick voice, USA 0x808621F8, gave up; user playtest Nov 30, 2026) and
// likely its drift sound.
//
// While it runs, each position getter's caller gets the true shortest distance: the getter hook
// finds the nearest of all the listeners (screens 4-7's from g_extraPositions) and writes it into
// every slot the sort reads, so the sort's own "least of the slots" is that distance. The slots are
// put back when the sort returns. MKW_EIGHT_VIEW_AUDIO_BUDGET=0 turns it off.
namespace {
uint32_t g_budgetRaceMgr = 0; // set while SortAndToggleActors runs
std::array<uint32_t, 12> g_budgetSlots{};
uint32_t g_budgetCount = 0;

bool AudioBudgetOn() {
    static const bool on = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_AUDIO_BUDGET");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    return on;
}

float SlotFloat(const std::array<uint32_t, 12>& slots, uint32_t i) {
    float f;
    std::memcpy(&f, &slots[i], sizeof(f));
    return f;
}

void AfterActorPosition(CpuContext* ctx) {
    const uint32_t pos = ctx->gpr[3];
    if (g_budgetRaceMgr == 0 || g_extraListeners == 0 || !IsGuestPointer(pos)) {
        return;
    }
    const float x = Memory::ReadFloat32(pos), y = Memory::ReadFloat32(pos + 4), z = Memory::ReadFloat32(pos + 8);
    auto distance = [&](const std::array<uint32_t, 12>& slots, uint32_t i) {
        return std::fabs(SlotFloat(slots, i * 3) - x) + std::fabs(SlotFloat(slots, i * 3 + 1) - y) +
               std::fabs(SlotFloat(slots, i * 3 + 2) - z);
    };
    const std::array<uint32_t, 12>* bestSet = &g_budgetSlots;
    uint32_t best = 0;
    float bestDistance = distance(g_budgetSlots, 0);
    for (uint32_t i = 1; i < g_budgetCount; ++i) {
        if (const float d = distance(g_budgetSlots, i); d < bestDistance) {
            bestDistance = d;
            best = i;
        }
    }
    for (uint32_t i = 0; i < g_extraListeners; ++i) {
        if (const float d = distance(g_extraPositions, i); d < bestDistance) {
            bestDistance = d;
            bestSet = &g_extraPositions;
            best = i;
        }
    }
    const mkw::audio::RaceMgr raceMgr(g_budgetRaceMgr);
    for (uint32_t i = 0; i < g_budgetCount; ++i) {
        for (uint32_t c = 0; c < 3; ++c) {
            raceMgr.PositionWord(i * 3 + c).Set((*bestSet)[best * 3 + c]);
        }
    }
}

// The budget's sizes. After ranking, the sort keeps the first N actors of each kind and mutes the
// rest, N read from a table of bytes indexed by the screen count (RaceMgr +0x4C), one row per kind
// (USA 0x8089D488; the sort loads it with `lis r31` / `addi r31` near its start). For 4 screens:
//   +68  karts (KartActor, kind 5/6)         5 = each player's kart + 1
//   +76  voices (CharacterActor, kind 4)     6 = each player's voice + 2
//   +84 / +92 / +100 (other kinds)           6 / 4 / 2, shared, not one per player
// With 8 screens, 8 karts and 8 voices sit next to a camera, more than the 5 and 6 places: which
// ones lose changes each ranking, so players' voices (tricks, drifts, hits) and karts' sounds came
// and went (trick log, Dec 1, 2026 playtest: racer 6's voice muted at each of its 3 tricks,
// racers 1-8's voices muted and back 11-35 times each). While the sort runs on 8 screens, the
// 4-screen bytes of the two per-player rows hold the same rule for 8 players (+4 each: 9 and 10).
// MKW_EIGHT_VIEW_AUDIO_BUDGET_SIZE=0 turns it off.
constexpr uint8_t kBudgetKart4 = 5;  // the game's byte for 4 screens
constexpr uint8_t kBudgetVoice4 = 6; // the game's byte for 4 screens
constexpr uint8_t kBudgetExtraPlayers = 4;
constexpr uint32_t kBudgetListSlots = 12; // each kind's ranking list on the sort's stack

bool AudioBudgetSizeOn() {
    static const bool on = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_AUDIO_BUDGET_SIZE");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    return on;
}

// The table's address, decoded once from the sort's own instructions; 0 if they don't match.
uint32_t BudgetTable() {
    static const uint32_t table = [] {
        const uint32_t sort = GuestRegion::Translate(0x80712B58u);
        for (uint32_t i = 0; i < 16; ++i) {
            const uint32_t lis = Memory::Read32(sort + i * 4);
            if ((lis & 0xFFFF0000u) != 0x3FE00000u) { // lis r31, hi
                continue;
            }
            for (uint32_t j = i + 1; j < i + 6; ++j) {
                const uint32_t addi = Memory::Read32(sort + j * 4);
                if ((addi & 0xFFFF0000u) == 0x3BFF0000u) { // addi r31, r31, lo
                    const uint32_t t = (lis << 16) + static_cast<uint32_t>(static_cast<int16_t>(addi & 0xFFFFu));
                    const mkw::audio::BudgetTable sizes(t);
                    if (sizes.Valid() && sizes.KartSize(4).Get() == kBudgetKart4 &&
                        sizes.VoiceSize(4).Get() == kBudgetVoice4) {
                        RT_LOGF("eight-view", "audio: sound budget sizes at %08X%c", t, 10);
                        return t;
                    }
                    break;
                }
            }
        }
        RT_LOGF("eight-view", "audio: sound budget sizes not found; 8-player sizes off%c", 10);
        return 0u;
    }();
    return table;
}
} // namespace

extern "C" void Audio_RaceMgr_SortAndToggleActors_80712b58(CpuContext* ctx) {
    const uint32_t raceMgr = ctx->gpr[3];
    if (!AudioBudgetOn() || !g_state.active || g_extraListeners == 0 || raceMgr != g_audioRaceMgr) {
        MKW_GUEST_NEXT(80712B58)(ctx);
        return;
    }
    const mkw::audio::RaceMgr mgr(raceMgr);
    g_budgetCount = std::min<uint32_t>(mgr.ScreenCount().Get(), mkw::audio::RaceMgr::kListenerSlots);
    for (uint32_t i = 0; i < mkw::audio::RaceMgr::kPositionWords; ++i) {
        g_budgetSlots[i] = mgr.PositionWord(i).Get();
    }
    g_budgetRaceMgr = g_budgetCount > 0 ? raceMgr : 0;
    // The two per-player sizes for this screen count, one more place for each screen 5-8 player.
    const uint32_t table = AudioBudgetSizeOn() && g_budgetCount == 4 ? BudgetTable() : 0;
    const mkw::audio::BudgetTable sizes(table);
    const auto kartByte = sizes.KartSize(g_budgetCount);
    const auto voiceByte = sizes.VoiceSize(g_budgetCount);
    const uint8_t kartSize = table ? kartByte.Get() : 0;
    const uint8_t voiceSize = table ? voiceByte.Get() : 0;
    if (table != 0) {
        const uint32_t extra = std::min<uint32_t>(g_extraListeners, kBudgetExtraPlayers);
        kartByte.Set(static_cast<uint8_t>(std::min<uint32_t>(kartSize + extra, kBudgetListSlots)));
        voiceByte.Set(static_cast<uint8_t>(std::min<uint32_t>(voiceSize + extra, kBudgetListSlots)));
    }
    MKW_GUEST_NEXT(80712B58)(ctx);
    if (table != 0) {
        kartByte.Set(kartSize);
        voiceByte.Set(voiceSize);
    }
    g_budgetRaceMgr = 0;
    for (uint32_t i = 0; i < mkw::audio::RaceMgr::kPositionWords; ++i) {
        mgr.PositionWord(i).Set(g_budgetSlots[i]);
    }
    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        const uint32_t extra = std::min<uint32_t>(g_extraListeners, kBudgetExtraPlayers);
        if (table != 0) {
            RT_LOGF("eight-view", "audio: sound budget ranks by the nearest of %u listeners; keeps %u karts and %u voices%c",
                    g_budgetCount + g_extraListeners, std::min<uint32_t>(kartSize + extra, kBudgetListSlots),
                    std::min<uint32_t>(voiceSize + extra, kBudgetListSlots), 10);
        } else {
            RT_LOGF("eight-view", "audio: sound budget ranks by the nearest of %u listeners; the game's 4-screen sizes%c",
                    g_budgetCount + g_extraListeners, 10);
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80712B58, Audio_RaceMgr_SortAndToggleActors_80712b58,
                           "Audio_RaceMgr_SortAndToggleActors_80712b58");

// The sort's position getters (vtable +20 of the actors it ranks).
extern "C" void Audio_RaceActor_GetPosition_80702668(CpuContext* ctx) {
    MKW_GUEST_NEXT(80702668)(ctx);
    AfterActorPosition(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80702668, Audio_RaceActor_GetPosition_80702668, "Audio_RaceActor_GetPosition_80702668");
extern "C" void Audio_RaceActor_GetPosition_80701760(CpuContext* ctx) {
    MKW_GUEST_NEXT(80701760)(ctx);
    AfterActorPosition(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80701760, Audio_RaceActor_GetPosition_80701760, "Audio_RaceActor_GetPosition_80701760");
extern "C" void Audio_LinkedRaceActor_GetKartPosition_807029cc(CpuContext* ctx) {
    MKW_GUEST_NEXT(807029CC)(ctx);
    AfterActorPosition(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807029CC, Audio_LinkedRaceActor_GetKartPosition_807029cc,
                           "Audio_LinkedRaceActor_GetKartPosition_807029cc");
extern "C" void Audio_LinkedRaceActor_GetObjectPosition_807029d4(CpuContext* ctx) {
    MKW_GUEST_NEXT(807029D4)(ctx);
    AfterActorPosition(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807029D4, Audio_LinkedRaceActor_GetObjectPosition_807029d4,
                           "Audio_LinkedRaceActor_GetObjectPosition_807029d4");
extern "C" void Audio_GessoActor_GetPosition_80705394(CpuContext* ctx) {
    MKW_GUEST_NEXT(80705394)(ctx);
    AfterActorPosition(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80705394, Audio_GessoActor_GetPosition_80705394, "Audio_GessoActor_GetPosition_80705394");
extern "C" void Audio_ItemActor_GetPosition_807056f4(CpuContext* ctx) {
    MKW_GUEST_NEXT(807056F4)(ctx);
    AfterActorPosition(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807056F4, Audio_ItemActor_GetPosition_807056f4, "Audio_ItemActor_GetPosition_807056f4");


// ---- Out-of-bounds wipe ------------------------------------------------------------------------
// When a racer goes out of bounds (Kart::Link::StartOobWipe) its screen closes and opens with a
// black blinds wipe. The wipes are their own page (Pages::Wipe): one WipeControl per human screen
// (screen index at +0x174), whose layout covers that screen's quarter of the TV in the game's 2x2
// grid. In 8-view mode that quarter is two cells, so one racer's fall blacked out a neighbour too.
//
// The quarter comes from the child panes (the control's root pane sits at the origin), and the
// layout is animated and its matrices recomputed inside LayoutUIControl::Draw, just before
// MainLayout::Draw (USA 0x805D2B7C). So the fix is in MainLayout::Draw: for a wipe control, every
// pane's global matrix (+0x84) is mapped from the quarter onto the screen's cell (half the width,
// the same height) for the draw, and put back after it.
namespace {
constexpr uint32_t kWipeScreen = 0x174;
constexpr uint32_t kMainLayoutInCtrl = 0xA8; // LayoutUIControl -> MainLayout
constexpr uint32_t kPaneGlobalMtx = 0x84;    // nw4r::lyt::Pane: Mtx34 global matrix

std::vector<std::pair<uint32_t, uint32_t>> g_wipeControls; // control, screen
int32_t g_wipeTarget = -1;   // while a wipe control is redrawn for a spectator screen: that screen
bool g_wipeRedrawing = false; // WipeControl::OnUpdate calls made for the redraw leave the list alone

void CollectPanes(uint32_t pane, int depth, std::vector<uint32_t>& out) {
    if (!IsGuestPointer(pane) || depth > 8 || out.size() > 512) {
        return;
    }
    out.push_back(pane);
    const uint32_t count = Memory::Read32(pane + kPaneChildCount);
    if (count > 64) {
        return;
    }
    const uint32_t head = pane + kPaneChildHead;
    uint32_t node = Memory::Read32(head);
    for (uint32_t i = 0; i < count && node != head && IsGuestPointer(node); ++i) {
        CollectPanes(node - 4, depth + 1, out);
        node = Memory::Read32(node);
    }
}
} // namespace

// WipeControl::OnUpdate reads the racer's out-of-bounds wipe from its Kart::Link (KartObject ->
// +0 -> +4): +0x90 state (0 = wiping, -1 = none) and +0x98 progress (0-1, AnimationGroup::PlayAnimationAtPercent).
// Test switch MKW_EXP_WIPE_FRAME=<0-1> shows every screen's wipe (or MKW_EXP_WIPE_SCREEN's) at that progress, for checking where it is drawn without falling off.
void RunWipeUpdate(CpuContext* ctx) {
    static const float s_frame = [] {
        const char* v = std::getenv("MKW_EXP_WIPE_FRAME");
        return v != nullptr && *v != 0 ? static_cast<float>(std::atof(v)) : -1.0f;
    }();
    // MKW_EXP_WIPE_SCREEN=<1-8> limits it to that screen's racer, like a real fall.
    static const long s_only = [] {
        const char* v = std::getenv("MKW_EXP_WIPE_SCREEN");
        return v != nullptr ? std::strtol(v, nullptr, 10) : 0L;
    }();
    uint32_t link = 0;
    const uint32_t forScreen = Memory::Read32(ctx->gpr[3] + kWipeScreen) & 0xFFu;
    if (s_frame >= 0.0f && (s_only <= 0 || forScreen + 1 == static_cast<uint32_t>(s_only))) {
        const uint32_t screen = forScreen;
        const uint32_t racedata = Memory::Read32(MKW_GADDR(809BD728));
        const uint32_t mgr = Memory::Read32(kKartObjectManager);
        if (IsGuestPointer(racedata) && IsGuestPointer(mgr) && screen < 8) {
            const int8_t racer = static_cast<int8_t>(Memory::Read8(racedata + 0xB84 + screen));
            const uint32_t list = Memory::Read32(mgr + 0x20);
            const uint32_t obj = racer >= 0 && IsGuestPointer(list) ? Memory::Read32(list + racer * 4) : 0;
            const uint32_t a = IsGuestPointer(obj) ? Memory::Read32(obj) : 0;
            link = IsGuestPointer(a) ? Memory::Read32(a + 4) : 0;
        }
    }
    if (!IsGuestPointer(link)) {
        MKW_GUEST_NEXT(80651D8C)(ctx);
        return;
    }
    const uint32_t state = Memory::Read32(link + 0x90);
    const uint32_t frame = Memory::Read32(link + 0x98);
    Memory::Write32(link + 0x90, 0);
    Memory::WriteFloat32(link + 0x98, s_frame);
    MKW_GUEST_NEXT(80651D8C)(ctx);
    Memory::Write32(link + 0x90, state);
    Memory::Write32(link + 0x98, frame);
}

// WipeControl::OnUpdate: remember which controls are wipes, and for which screen.
extern "C" void WipeControl_OnUpdate_80651d8c(CpuContext* ctx) {
    const uint32_t ctrl = ctx->gpr[3];
    RunWipeUpdate(ctx);
    if (g_wipeRedrawing) {
        return;
    }
    const uint32_t screen = Memory::Read32(ctrl + kWipeScreen);
    for (auto& [c, s] : g_wipeControls) {
        if (c == ctrl) {
            s = screen;
            return;
        }
    }
    if (g_wipeControls.size() < 16) {
        g_wipeControls.emplace_back(ctrl, screen);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80651D8C, WipeControl_OnUpdate_80651d8c, "WipeControl_OnUpdate_80651d8c");

// Results rows of players 5-8: their row runs player 1's highlight animation (CtrlRaceResult_Fill),
// and just before it is drawn every material colour that differs from a plain CPU row's (the
// highlight's colours) is given the hue and saturation of the player's HUD colour, keeping its
// brightness: purple, brown, teal and silver like their HUD (ControlManipulator_GetHudSlotIdColor).
namespace {
// Rows filled for spectated racers (row -> HUD slot 4-7), and one plain (CPU) row to compare with
// (set by CtrlRaceResult_Fill below).
std::vector<std::pair<uint32_t, uint32_t>> g_spectatorRows;
uint32_t g_plainRow = 0;
std::array<uint32_t, 4> g_humanRows{}; // rows of the local players on screens 0-3
} // namespace
void ClearResultRows() {
    g_spectatorRows.clear();
    g_plainRow = 0;
    g_humanRows = {};
}
namespace {
constexpr uint32_t kPaneMaterial = 0x28;  // nw4r::lyt::Pane: Material*
constexpr uint32_t kMatTevColours = 0x10; // nw4r::lyt::Material: 3 x GXColorS10 (s16 RGBA)
constexpr uint32_t kMatKColours = 0x28;   // 4 x GXColor (u8 RGBA)

// HUD colours of slots 4-7 (the first of kExtraHudColours' two).
constexpr int kSlotRgb[4][3] = {
    {kExtraHudColours[0][0][0], kExtraHudColours[0][0][1], kExtraHudColours[0][0][2]},
    {kExtraHudColours[1][0][0], kExtraHudColours[1][0][1], kExtraHudColours[1][0][2]},
    {kExtraHudColours[2][0][0], kExtraHudColours[2][0][1], kExtraHudColours[2][0][2]},
    {kExtraHudColours[3][0][0], kExtraHudColours[3][0][1], kExtraHudColours[3][0][2]},
};

void RgbToHsv(float r, float g, float b, float& h, float& sat, float& v) {
    const float mx = std::max({r, g, b});
    const float mn = std::min({r, g, b});
    v = mx;
    const float d = mx - mn;
    sat = mx > 0.0f ? d / mx : 0.0f;
    if (d <= 0.0f) {
        h = 0.0f;
    } else if (mx == r) {
        h = std::fmod((g - b) / d, 6.0f);
    } else if (mx == g) {
        h = (b - r) / d + 2.0f;
    } else {
        h = (r - g) / d + 4.0f;
    }
    if (h < 0.0f) {
        h += 6.0f;
    }
}

void HsvToRgb(float h, float sat, float v, float& r, float& g, float& b) {
    const float c = v * sat;
    const float x = c * (1.0f - std::fabs(std::fmod(h, 2.0f) - 1.0f));
    const float m = v - c;
    float rr = 0, gg = 0, bb = 0;
    if (h < 1) { rr = c; gg = x; } else if (h < 2) { rr = x; gg = c; } else if (h < 3) { gg = c; bb = x; }
    else if (h < 4) { gg = x; bb = c; } else if (h < 5) { rr = x; bb = c; } else { rr = c; bb = x; }
    r = rr + m;
    g = gg + m;
    b = bb + m;
}

// Gives (r, g, b) the slot colour's hue, and its saturation and brightness scaled by the slot
// colour's (so the gradient keeps its shape, and grey or dark slot colours come out grey or dark).
void Retint(float& r, float& g, float& b, int slot) {
    float h, sat, v, th, ts, tv;
    RgbToHsv(r, g, b, h, sat, v);
    if (sat < 0.15f) {
        return; // white, black, grey: leave
    }
    RgbToHsv(static_cast<float>(kSlotRgb[slot][0]), static_cast<float>(kSlotRgb[slot][1]),
             static_cast<float>(kSlotRgb[slot][2]), th, ts, tv);
    HsvToRgb(th, sat * ts, v * (tv / 255.0f), r, g, b);
}

// Offset of a pane's vertex (or, for a TextBox, text) colours, found from which GetVtxColor its
// vtable holds: Picture +0xD8, TextBox +0xDC, Window +0xE8; 0 for other panes.
uint32_t VtxColourOffset(uint32_t pane) {
    const uint32_t vtable = Memory::Read32(pane);
    if (!IsGuestPointer(vtable)) {
        return 0;
    }
    for (uint32_t i = 0; i < 48; ++i) {
        const uint32_t fn = Memory::Read32(vtable + i * 4);
        if (fn == MKW_GADDR(8007B180)) return 0xD8;
        if (fn == MKW_GADDR(8007B7B0)) return 0xDC;
        if (fn == MKW_GADDR(8007D110)) return 0xE8;
    }
    return 0;
}

// One colour field (3 RGB components) in four rows: the spectated row, two human rows of different
// colours and a plain row. Fields the highlight doesn't touch are left; fields every highlight sets
// the same (gold frame, white text) are copied; player-colour fields get the slot's hue.
struct ColourField {
    bool s16; // GXColorS10 (s16 RGBA) or GXColor (u8 RGBA)
    uint32_t addr[4]; // row, human A, human B, plain
};

int ReadComp(const ColourField& f, int row, uint32_t k) {
    return f.s16 ? static_cast<int16_t>(Memory::Read16(f.addr[row] + k * 2)) : Memory::Read8(f.addr[row] + k);
}

void WriteComp(const ColourField& f, uint32_t k, int value) {
    if (f.s16) {
        Memory::Write16(f.addr[0] + k * 2, static_cast<uint16_t>(static_cast<int16_t>(value)));
    } else {
        Memory::Write8(f.addr[0] + k, static_cast<uint8_t>(std::clamp(value, 0, 255)));
    }
}

void RecolourField(const ColourField& f, int slot) {
    bool aPlain = true, bPlain = true, ab = true;
    for (uint32_t k = 0; k < 4; ++k) {
        aPlain = aPlain && ReadComp(f, 1, k) == ReadComp(f, 3, k);
        bPlain = bPlain && ReadComp(f, 2, k) == ReadComp(f, 3, k);
        ab = ab && ReadComp(f, 1, k) == ReadComp(f, 2, k);
    }
    if (aPlain && bPlain) {
        return;
    }
    if (ab) {
        for (uint32_t k = 0; k < 4; ++k) {
            WriteComp(f, k, ReadComp(f, 1, k));
        }
        return;
    }
    float rgb[3];
    for (uint32_t k = 0; k < 3; ++k) {
        rgb[k] = static_cast<float>(std::clamp(ReadComp(f, 1, k), 0, 255));
    }
    Retint(rgb[0], rgb[1], rgb[2], slot);
    for (uint32_t k = 0; k < 3; ++k) {
        WriteComp(f, k, static_cast<int>(std::lround(rgb[k])));
    }
    WriteComp(f, 3, ReadComp(f, 1, 3));
}

void RecolourResultRow(uint32_t row, uint32_t slot) {
    if (slot < 4 || slot >= 8 || !IsGuestPointer(g_plainRow)) {
        return;
    }
    uint32_t humanA = 0, humanB = 0;
    for (const uint32_t h : g_humanRows) {
        if (!IsGuestPointer(h)) {
            continue;
        }
        if (humanA == 0) {
            humanA = h;
        } else if (humanB == 0) {
            humanB = h;
        }
    }
    if (humanA == 0 || humanB == 0) {
        return;
    }
    std::array<std::vector<uint32_t>, 4> panes;
    const uint32_t rows[4] = {row, humanA, humanB, g_plainRow};
    for (int r = 0; r < 4; ++r) {
        CollectPanes(Memory::Read32(rows[r] + kCtrlRootPane), 0, panes[static_cast<size_t>(r)]);
    }
    const size_t n = panes[0].size();
    if (panes[1].size() != n || panes[2].size() != n || panes[3].size() != n) {
        return;
    }
    const int s = static_cast<int>(slot - 4);
    for (size_t i = 0; i < n; ++i) {
        uint32_t mats[4];
        bool ok = true;
        for (int r = 0; r < 4; ++r) {
            mats[r] = Memory::Read32(panes[static_cast<size_t>(r)][i] + kPaneMaterial);
            ok = ok && IsGuestPointer(mats[r]);
        }
        if (ok && mats[0] != mats[3]) {
            for (uint32_t c = 0; c < 3; ++c) {
                ColourField f{true, {}};
                for (int r = 0; r < 4; ++r) f.addr[r] = mats[r] + kMatTevColours + c * 8;
                RecolourField(f, s);
            }
            for (uint32_t c = 0; c < 4; ++c) {
                ColourField f{false, {}};
                for (int r = 0; r < 4; ++r) f.addr[r] = mats[r] + kMatKColours + c * 4;
                RecolourField(f, s);
            }
        }
        // Panes only highlighted rows show (the gold frame): visibility and alpha as the human rows have them.
        {
            const uint32_t pa = panes[1][i], pb = panes[2][i], pp = panes[3][i], pr = panes[0][i];
            const uint8_t va = Memory::Read8(pa + 0xBB) & 1u, vb = Memory::Read8(pb + 0xBB) & 1u, vp = Memory::Read8(pp + 0xBB) & 1u;
            if (va == vb && va != vp) {
                Memory::Write8(pr + 0xBB, static_cast<uint8_t>((Memory::Read8(pr + 0xBB) & ~1u) | va));
            }
            const uint8_t aa = Memory::Read8(pa + 0xB8), ab = Memory::Read8(pb + 0xB8), ap = Memory::Read8(pp + 0xB8);
            if (aa == ab && aa != ap) {
                Memory::Write8(pr + 0xB8, aa);
            }
        }
        const uint32_t vtx = VtxColourOffset(panes[0][i]);
        if (vtx != 0) {
            for (uint32_t c = 0; c < 4; ++c) {
                ColourField f{false, {}};
                for (int r = 0; r < 4; ++r) f.addr[r] = panes[static_cast<size_t>(r)][i] + vtx + c * 4;
                RecolourField(f, s);
            }
        }
    }
}
} // namespace

// For eight_view_menu.cpp (players 5-8's menu boxes recoloured like the results rows).
void EightViewRetint(float& r, float& g, float& b, int extraSlot) {
    if (extraSlot >= 0 && extraSlot < 4) {
        Retint(r, g, b, extraSlot);
    }
}
void EightViewCollectPanes(uint32_t root, std::vector<uint32_t>& out) {
    CollectPanes(root, 0, out);
}
uint32_t EightViewVtxColourOffset(uint32_t pane) {
    return VtxColourOffset(pane);
}

void EightViewMenuBeforeLayoutDraw(uint32_t control); // eight_view_menu.cpp
// MainLayout::Draw(mainLayout), called by LayoutUIControl::Draw with the control's MainLayout.
extern "C" void MainLayout_Draw_805e9268(CpuContext* ctx) {
    EightViewMenuBeforeLayoutDraw(ctx->gpr[3] - kMainLayoutInCtrl); // players 5-8's menu boxes
    if (!g_spectatorRows.empty()) {
        const uint32_t ctrl = ctx->gpr[3] - kMainLayoutInCtrl;
        for (const auto& [row, slot] : g_spectatorRows) {
            if (row == ctrl) {
                RecolourResultRow(row, slot);
            }
        }
    }
    if (!g_state.active || g_state.screens <= 4 || g_state.nativeScreens < 3 || g_wipeControls.empty()) {
        MKW_GUEST_NEXT(805E9268)(ctx);
        return;
    }
    const uint32_t ctrl = ctx->gpr[3] - kMainLayoutInCtrl;
    uint32_t screen = 0xFFFFFFFFu;
    for (const auto& [c, s] : g_wipeControls) {
        if (c == ctrl) {
            screen = s;
        }
    }
    const uint32_t root = Memory::Read32(ctrl + kCtrlRootPane);
    if (screen >= 4 || screen >= g_state.nativeScreens || !IsGuestPointer(root)) {
        MKW_GUEST_NEXT(805E9268)(ctx);
        return;
    }
    const float halfW = g_projectionVector[1] != 0.0f ? 1.0f / g_projectionVector[1] : 416.0f;
    const float halfH = g_projectionVector[3] != 0.0f ? 1.0f / g_projectionVector[3] : 228.0f;
    const float quadX = (screen & 1u) ? 0.0f : -halfW;
    const float quadTop = (screen < 2) ? halfH : 0.0f;
    const uint32_t target = g_wipeTarget >= 0 ? static_cast<uint32_t>(g_wipeTarget) : screen;
    const float cellW = 2.0f * halfW / static_cast<float>(GridColumns());
    const float cellX = -halfW + static_cast<float>(GridColumn(target)) * cellW;
    const float cellTop = GridRow(target) == 0 ? halfH : 0.0f;
    // The wipe doesn't quite reach the quarter's outer (TV) edge, which in a cell leaves a strip
    // uncovered on one side (about 5% of the cell, more in wider windows), so it is drawn 25% larger about the cell's
    // centre and clipped to the cell with the scissor.
    constexpr float kGrow = 1.25f;
    const float cx = cellX + cellW / 2.0f;
    const float cy = cellTop - halfH / 2.0f;
    const float sx = CellScale() * kGrow; // cell width / quarter width, grown
    const float sy = kGrow;
    const float bx = kGrow * (cellX - CellScale() * quadX) + (1.0f - kGrow) * cx;
    const float by = kGrow * (cellTop - quadTop) + (1.0f - kGrow) * cy;

    std::vector<uint32_t> panes;
    CollectPanes(root, 0, panes);
    std::vector<std::array<uint32_t, 12>> saved(panes.size());
    for (size_t i = 0; i < panes.size(); ++i) {
        const uint32_t m = panes[i] + kPaneGlobalMtx;
        for (uint32_t k = 0; k < 12; ++k) {
            saved[i][k] = Memory::Read32(m + k * 4);
        }
        for (uint32_t k = 0; k < 4; ++k) { // rows 0 (x) and 1 (y) scaled, then offset
            Memory::WriteFloat32(m + k * 4, Memory::ReadFloat32(m + k * 4) * sx);
            Memory::WriteFloat32(m + 16 + k * 4, Memory::ReadFloat32(m + 16 + k * 4) * sy);
        }
        Memory::WriteFloat32(m + 12, Memory::ReadFloat32(m + 12) + bx);
        Memory::WriteFloat32(m + 28, Memory::ReadFloat32(m + 28) + by); // row 1 translation
    }
    const int32_t sl = g_scissorLeft, st = g_scissorTop, sw = g_scissorWidth, sh = g_scissorHeight;
    const float cw = g_viewportState[2] / static_cast<float>(GridColumns());
    const float ch = g_viewportState[3] / 2.0f;
    const float cl = CellEdge(g_viewportState[0], g_viewportState[2], GridColumn(target));
    GX__SetScissor_80173430(static_cast<uint32_t>(cl + 0.5f),
                            static_cast<uint32_t>(g_viewportState[1] + GridRow(target) * ch + 0.5f),
                            static_cast<uint32_t>(CellEdge(g_viewportState[0], g_viewportState[2], GridColumn(target) + 1) - cl + 0.5f),
                            static_cast<uint32_t>(ch + 0.5f));
    MKW_GUEST_NEXT(805E9268)(ctx);
    GX__SetScissor_80173430(static_cast<uint32_t>(sl), static_cast<uint32_t>(st), static_cast<uint32_t>(sw),
                            static_cast<uint32_t>(sh));
    for (size_t i = 0; i < panes.size(); ++i) {
        for (uint32_t k = 0; k < 12; ++k) {
            Memory::Write32(panes[i] + kPaneGlobalMtx + k * 4, saved[i][k]);
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x805E9268, MainLayout_Draw_805e9268, "MainLayout_Draw_805e9268");

// LayoutUIControl::Draw(control, pass). After a wipe control draws for its own screen, it is drawn
// again for each spectator screen that borrows its layout: a wipe holds no state of its own (its
// update sets the animation from the racer's out-of-bounds progress, Kart +0x90/+0x98), so the
// control is pointed at the spectator screen (+0x174; the spectator screens' HUD player ids are set
// in the race scenario), updated, drawn into that screen's cell, then pointed back and updated again.
void EightViewMenuBeforeControlDraw(uint32_t control); // eight_view_menu.cpp
void EightViewMenuAfterControlDraw(uint32_t control);  // eight_view_menu.cpp
extern "C" void LayoutUIControl_Draw_8063db84(CpuContext* ctx) {
    const uint32_t ctrl = ctx->gpr[3];
    EightViewMenuBeforeControlDraw(ctrl); // players 5-8's menu model controls
    const SavedRegs regs = SaveRegisters(ctx);
    MKW_GUEST_NEXT(8063DB84)(ctx);
    EightViewMenuAfterControlDraw(ctrl);
    if (g_wipeRedrawing || !HudForSpectators() || g_state.nativeScreens < 3) {
        return;
    }
    int32_t own = -1;
    for (const auto& [c, screen] : g_wipeControls) {
        if (c == ctrl) {
            own = static_cast<int32_t>(screen);
        }
    }
    if (own < 0 || own >= static_cast<int32_t>(g_state.nativeScreens)) {
        return;
    }
    const SavedRegs after = SaveRegisters(ctx);
    g_wipeRedrawing = true;
    for (uint32_t j = g_state.nativeScreens; j < g_state.screens; ++j) {
        if (QuadrantOf(j) != static_cast<uint32_t>(own) || IsTvScreen(j)) {
            continue;
        }
        Memory::Write32(ctrl + kWipeScreen, j);
        RestoreRegisters(ctx, regs);
        RunWipeUpdate(ctx); // WipeControl::OnUpdate for the spectated racer
        g_wipeTarget = static_cast<int32_t>(j);
        RestoreRegisters(ctx, regs);
        MKW_GUEST_NEXT(8063DB84)(ctx);
        g_wipeTarget = -1;
    }
    Memory::Write32(ctrl + kWipeScreen, static_cast<uint32_t>(own));
    RestoreRegisters(ctx, regs);
    RunWipeUpdate(ctx); // back to its own racer
    g_wipeRedrawing = false;
    RestoreRegisters(ctx, after);
}
REGISTER_NATIVE_WRAPPER_AS(0x8063DB84, LayoutUIControl_Draw_8063db84, "LayoutUIControl_Draw_8063db84");



// ---- Item warning sounds for 8 screens --------------------------------------------------------
// Audio::ItemWarningMgr (the "item incoming" warning) keeps one 12-byte ItemWarning per screen, a
// fixed array of four at +0x14 (each: +0 u8 screen, -1 when unused; +8 nw4r SoundHandle). Its Init
// takes the race's screen count and sets up one warning per screen, and GetItemWarning(screen) has
// no bound, so with 8 screens warnings 4-7 lived past the end of the 68-byte object: their sound
// handles were attached to sounds from inside whatever the heap put next, and those sounds later
// read and cleared "their" handle there (memory corruption; seen as bad pointers in SeqSound).
//
// So while CreateInstance runs its allocation grows to eight warnings, the four extra ones are
// constructed like the game's (ItemWarning::ItemWarning: screen -1, no sound), and the manager's
// destructor, which destroys four, first destroys the extra four (detaching their sounds).
namespace {
constexpr uint32_t kItemWarnings = 0x14;
constexpr uint32_t kItemWarningSize = 12;
constexpr uint32_t kItemWarningMgrSize = 68; // what CreateInstance allocates: 4 warnings
constexpr uint32_t kItemWarningMgrSize8 = kItemWarnings + 8 * kItemWarningSize;
bool g_growItemWarningMgr = false;
uint32_t g_itemWarningMgr8 = 0; // the instance that has eight warnings
} // namespace

// operator new: only changes the ItemWarningMgr allocation, while CreateInstance runs.
bool GrowPowMgrAllocation(CpuContext* ctx); // with the POW code below
void PowMgrAllocated(uint32_t mgr);         // with the POW code below
bool GrowGessoMgrAllocation(CpuContext* ctx); // with the Blooper code below
void GessoMgrAllocated(uint32_t mgr);
void EightViewAudioGrowAllocation(CpuContext* ctx); // eight_view_audio.cpp

extern "C" void OperatorNew_80229dcc(CpuContext* ctx) {
    if (g_growItemWarningMgr && ctx->gpr[3] == kItemWarningMgrSize) {
        g_growItemWarningMgr = false;
        ctx->gpr[3] = kItemWarningMgrSize8;
    }
    const bool pow = GrowPowMgrAllocation(ctx);
    const bool gesso = GrowGessoMgrAllocation(ctx);
    EightViewAudioGrowAllocation(ctx); // eight_view_audio.cpp: race audio managers for 8 screens
    MKW_GUEST_NEXT(80229DCC)(ctx);
    if (pow) {
        PowMgrAllocated(ctx->gpr[3]);
    }
    if (gesso) {
        GessoMgrAllocated(ctx->gpr[3]);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80229DCC, OperatorNew_80229dcc, "OperatorNew_80229dcc");

// Audio::ItemWarningMgr::CreateInstance (USA 0x80714148): returns the instance, made on first call.
extern "C" void ItemWarningMgr_CreateInstance_806f7ee8(CpuContext* ctx) {
    const bool grow = g_state.active && g_state.screens > 4;
    g_growItemWarningMgr = grow;
    MKW_GUEST_NEXT(806F7EE8)(ctx);
    const bool grown = grow && !g_growItemWarningMgr; // the allocation happened and was grown
    g_growItemWarningMgr = false;
    const uint32_t mgr = ctx->gpr[3];
    if (!grown || !IsGuestPointer(mgr)) {
        return;
    }
    for (uint32_t i = 4; i < 8; ++i) {
        const uint32_t warning = mgr + kItemWarnings + i * kItemWarningSize;
        Memory::Write8(warning, 0xFF);
        Memory::Write32(warning + 8, 0);
    }
    g_itemWarningMgr8 = mgr;
    RT_LOGF("eight-view", "item warnings: room for 8 screens%c", 10);
}
REGISTER_NATIVE_WRAPPER_AS(0x806F7EE8, ItemWarningMgr_CreateInstance_806f7ee8,
                           "ItemWarningMgr_CreateInstance_806f7ee8");

// Audio::ItemWarningMgr::Init(mgr, count) (USA 0x807143E8): sets up warnings 0..count-1 (+16 = count),
// each with its screen and hudPlayerIds[screen]'s kart. The count is race audio's screen count, kept at
// 4 (Audio::RaceMgr +76), so warnings 4-7 stayed at screen -1 and players 5-8 never heard an item
// coming. The grown manager is set up for every screen.
extern "C" void ItemWarningMgr_Init_806f8188(CpuContext* ctx) {
    if (g_state.active && g_state.assigned && ctx->gpr[3] != 0 && ctx->gpr[3] == g_itemWarningMgr8 && ctx->gpr[4] < g_state.screens) {
        ctx->gpr[4] = g_state.screens;
        RT_LOGF("eight-view", "item warnings: set up for %u screens%c", g_state.screens, 10);
    }
    MKW_GUEST_NEXT(806F8188)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806F8188, ItemWarningMgr_Init_806f8188, "ItemWarningMgr_Init_806f8188");

// Audio::ItemWarningMgr::~ItemWarningMgr(mgr, flags) (USA 0x8071430C).
extern "C" void ItemWarningMgr_dt_806f80ac(CpuContext* ctx) {
    const uint32_t mgr = ctx->gpr[3];
    if (mgr != 0 && mgr == g_itemWarningMgr8) {
        g_itemWarningMgr8 = 0;
        const SavedRegs regs = SaveRegisters(ctx);
        for (uint32_t i = 4; i < 8; ++i) {
            ctx->gpr[3] = mgr + kItemWarnings + i * kItemWarningSize;
            ctx->gpr[4] = 0; // destroy only, no delete
            MKW_GUEST_FUNC(806F7F70)(ctx); // ItemWarning::~ItemWarning (detaches its sound)
        }
        RestoreRegisters(ctx, regs);
    }
    MKW_GUEST_NEXT(806F80AC)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806F80AC, ItemWarningMgr_dt_806f80ac, "ItemWarningMgr_dt_806f80ac");



// ---- Stereo placement of per-player 2D sounds --------------------------------------------------
// Audio::RSARPlayer::PlaySound(player, soundId, screen) (USA 0x8070CED8) plays the non-3D sounds a
// player hears on their own screen (ids 116, 218, 227-230). With 2-4 audio screens it pans them by
// screen for the 2x2 layout: screens 0 and 2 to one side, 1 and 3 to the other (BasicSound::SetPan,
// float at sound +0xA8; the sound is the one in the RSAR player's handle at +0xC). In the 4x2 grid
// screen 1 is in the left half and screen 2 in the right, and screens 4-7 got no pan at all. After
// the call the pan is set by the screen's column instead, graded so each column has its own place:
// columns 1 and 4 fully left and right (the values the game itself used for screens 0 and 1),
// columns 2 and 3 40% of the way.
namespace {
const uint32_t kRsarPlayer = MKW_GADDR(809C2820); // Audio::RSARPlayer state; +0xC: SoundHandle
constexpr uint32_t kSoundPan = 0xA8;
float g_panLeft = -1.0f;  // learned from a screen 0 sound
float g_panRight = 1.0f;  // learned from a screen 1 sound

bool IsScreenPannedSound(uint32_t id) { return id == 116 || id == 218 || (id >= 227 && id <= 230); }
} // namespace

extern "C" void Audio_RSARPlayer_PlaySound_8071497c(CpuContext* ctx) {
    const uint32_t soundId = ctx->gpr[4];
    const uint32_t screen = ctx->gpr[5];
    MKW_GUEST_NEXT(8071497C)(ctx);
    if (!g_state.active || g_state.screens <= 4 || !IsScreenPannedSound(soundId) || screen >= g_state.screens) {
        return;
    }
    const uint32_t sound = Memory::Read32(kRsarPlayer + 0xC);
    if (!IsGuestPointer(sound)) {
        return;
    }
    const float pan = Memory::ReadFloat32(sound + kSoundPan);
    if (screen == 0 && pan != 0.0f) {
        g_panLeft = pan;
    } else if (screen == 1 && pan != 0.0f) {
        g_panRight = pan; // the game puts screen 1 on the right (2x2)
    }
    // Graded by column so each screen has its own place: the outer columns fully left and right,
    // the inner ones 40% of the way.
    constexpr float s_inner = 0.4f;
    // In 3x2: the outer columns fully left and right, the middle one centred.
    const int columnSide = ColumnSide(screen);
    const bool left = columnSide < 0;
    const float side = left ? g_panLeft : g_panRight;
    const bool outer = GridColumn(screen) == 0 || GridColumn(screen) == GridColumns() - 1;
    const float target = columnSide == 0 ? 0.0f : outer ? side : side * s_inner;
    Memory::WriteFloat32(sound + kSoundPan, target);
    static const bool s_log = std::getenv("MKW_EIGHT_VIEW_AUDIOLOG") != nullptr;
    static uint32_t s_logged = 0;
    if (s_log && s_logged < 40) {
        ++s_logged;
        RT_LOGF("eight-view", "audio: 2D sound %u on screen %u: pan %.2f -> %.2f%c", soundId, screen + 1, pan,
                target, 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8071497C, Audio_RSARPlayer_PlaySound_8071497c, "Audio_RSARPlayer_PlaySound_8071497c");


// ---- POW blocks for 8 screens ------------------------------------------------------------------
// Item::PowMgr (40 bytes: +0 timer, +4 screen count, +8 user, +9.. per-racer hit flags, +0x18 one
// PowScreen* per screen) is made by PowMgr::CreateInstance (USA 0x807D9614), which has the
// constructor inlined and takes the race's screen count: with 8 screens it built 8 PowScreens and
// wrote pointers 5-8 past the end of the 40-byte object, over the next heap block's header. So
// while CreateInstance runs, its allocation grows to hold 8 (PowMgr::__ct, capped to 4 above, is
// not what the race calls).
//
// Each PowScreen (+0 ModelDirector of the falling POW block, +4 screen) is placed from its screen's
// camera and shown with the ModelDirector screen bit 0x10000 << screen, set and cleared by
// PowMgr::Init, PowMgr::AnimateModel and PowScreen::UpdateModel. For screens 4-7 that bit is one of
// the default flags (0x00B00000 for screens 4, 5 and 7), so it can't be read back as a request,
// and the hooks put it back after each call. Whether a screen's block is up is in its PowScreen
// instead: +8 holds the racer it was shown for (AnimateModel, for each racer hit), and 12 once it
// is hidden again (UpdateModel, Init). ModelDirector::UpdateVisibility shows a screens 4-7 block
// on its own screen only while that holds a racer.
namespace {
constexpr uint32_t kPowMgrSize = 40;
constexpr uint32_t kPowScreens = 0x18;
constexpr uint32_t kPowMgrSize8 = kPowScreens + 8 * 4;
bool g_growPowMgr = false;
uint32_t g_powMgr8 = 0;                // the PowMgr with room for 8 screens
std::array<uint32_t, 4> g_powModels{};  // screens 4-7: the POW block's ModelDirector
constexpr uint32_t kPowNoRacer = 12;    // PowScreen +8 when its block is hidden
std::array<bool, 4> g_powDefaultBit{};  // screens 4-7: the flag bit's value before any call

uint32_t PowScreenAt(uint32_t screen) {
    return IsGuestPointer(g_powMgr8) && screen < Memory::Read32(g_powMgr8 + 4) && screen < 8
               ? Memory::Read32(g_powMgr8 + kPowScreens + screen * 4)
               : 0;
}

// Puts the screens 4-7 blocks' screen bits back to their default flag values (those bits are
// default ModelDirector flags for screens 4-7, so the game's own writes to them are undone).
void RestorePowSpectatorBits() {
    for (uint32_t s = 4; s < 8; ++s) {
        const uint32_t md = g_powModels[s - 4];
        if (!IsGuestPointer(md)) {
            continue;
        }
        const uint32_t bit = 0x10000u << s;
        const uint32_t flags = Memory::Read32(md + kModelScreenMask);
        Memory::Write32(md + kModelScreenMask, g_powDefaultBit[s - 4] ? (flags | bit) : (flags & ~bit));
    }
}

} // namespace

bool GrowPowMgrAllocation(CpuContext* ctx) {
    if (g_growPowMgr && ctx->gpr[3] == kPowMgrSize) {
        g_growPowMgr = false;
        ctx->gpr[3] = kPowMgrSize8;
        return true;
    }
    return false;
}

void PowMgrAllocated(uint32_t mgr) { g_powMgr8 = mgr; }

// Item::PowMgr::CreateInstance (USA 0x807D9614).
extern "C" void Item_PowMgr_CreateInstance_807b1bc0(CpuContext* ctx) {
    g_powMgr8 = 0;
    g_powModels = {};
    const bool grow = g_state.active && g_state.screens > 4;
    g_growPowMgr = grow;
    MKW_GUEST_NEXT(807B1BC0)(ctx);
    g_growPowMgr = false;
    // The grown block must be the manager: its screen count (+4) is the race's. Anything else means
    // the allocation that grew wasn't the manager's, and the manager overruns its 40 bytes.
    if (grow && (g_powMgr8 == 0 || Memory::Read32(g_powMgr8 + 4) != g_state.screens)) {
        RT_LOGF("eight-view", "POW: ERROR: the manager's allocation was not grown (block %08X); screens 5-8 get no POW%c",
                g_powMgr8, 10);
        g_powMgr8 = 0;
    }
    for (uint32_t s = 4; s < 8; ++s) {
        const uint32_t screen = PowScreenAt(s);
        const uint32_t md = IsGuestPointer(screen) ? Memory::Read32(screen) : 0;
        if (IsGuestPointer(md)) {
            g_powModels[s - 4] = md;
            g_powDefaultBit[s - 4] = (Memory::Read32(md + kModelScreenMask) & (0x10000u << s)) != 0;
        }
    }
    if (g_powMgr8 != 0) {
        RT_LOGF("eight-view", "POW: room for %u screens%c", Memory::Read32(g_powMgr8 + 4), 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x807B1BC0, Item_PowMgr_CreateInstance_807b1bc0, "Item_PowMgr_CreateInstance_807b1bc0");

// Item::PowMgr::Init (USA 0x807D96FC), Item::PowMgr::AnimateModel (USA 0x807D9940) and
// Item::PowScreen::UpdateModel (USA 0x807DA430) set or clear the block's screen bit.
extern "C" void Item_PowMgr_Init_807b1ca8(CpuContext* ctx) {
    MKW_GUEST_NEXT(807B1CA8)(ctx);
    RestorePowSpectatorBits();
}
REGISTER_NATIVE_WRAPPER_AS(0x807B1CA8, Item_PowMgr_Init_807b1ca8, "Item_PowMgr_Init_807b1ca8");

extern "C" void Item_PowMgr_AnimateModel_807b1eec(CpuContext* ctx) {
    MKW_GUEST_NEXT(807B1EEC)(ctx);
    RestorePowSpectatorBits();
}
REGISTER_NATIVE_WRAPPER_AS(0x807B1EEC, Item_PowMgr_AnimateModel_807b1eec, "Item_PowMgr_AnimateModel_807b1eec");

extern "C" void Item_PowScreen_UpdateModel_807b29dc(CpuContext* ctx) {
    MKW_GUEST_NEXT(807B29DC)(ctx);
    RestorePowSpectatorBits();
}
REGISTER_NATIVE_WRAPPER_AS(0x807B29DC, Item_PowScreen_UpdateModel_807b29dc, "Item_PowScreen_UpdateModel_807b29dc");

// For ModelDirector::UpdateVisibility: whether md is a screens 4-7 POW block, and if so whether it
// shows on this screen.
bool PowSpectatorVisibility(uint32_t md, uint32_t screen, bool& show) {
    for (uint32_t s = 4; s < 8; ++s) {
        if (g_powModels[s - 4] != 0 && g_powModels[s - 4] == md) {
            const uint32_t ps = PowScreenAt(s);
            show = screen == s && IsGuestPointer(ps) && Memory::Read32(ps + 8) < kPowNoRacer;
            return true;
        }
    }
    return false;
}

// ---- Bloopers for 8 screens --------------------------------------------------------------------
// Item::GessoMgr (84 bytes: +0 screen count, +4 user, +8 active, +0x44 one GessoScreen* per
// screen) is made by GessoMgr::CreateInstance (USA 0x807D5CC4), which allocates room for 4
// screens but builds one GessoScreen per race screen: with 8 screens it wrote pointers 5-8 past
// the end of the object. So while CreateInstance runs, its allocation grows to hold 8.
//
// Each GessoScreen (+0 state: 3 idle, 0 starting, 1 flying; +4 ModelDirector of the squid; +8
// screen; +0xE racer it flies for, 12 = none) is shown on its screen with the ModelDirector bit
// 0x10000 << screen, which UseBlooper and GessoScreen::UpdateModel set and clear. For screens 4-7
// the visibility check is folded onto screens 0-3, and three of those bits are default flags, so
// as with the POW block the bits are put back to their defaults after the game's calls and
// ModelDirector::UpdateVisibility shows a screens 4-7 squid on its own screen while it flies for a
// racer.
namespace {
constexpr uint32_t kGessoMgrSize = 84;
constexpr uint32_t kGessoScreens = 0x44;
constexpr uint32_t kGessoMgrSize8 = kGessoScreens + 8 * 4;
constexpr uint32_t kGessoIdle = 3;
constexpr uint16_t kGessoNoRacer = 12;
bool g_growGessoMgr = false;
uint32_t g_gessoMgr8 = 0;
std::array<uint32_t, 4> g_gessoModels{};  // screens 4-7: the squid's ModelDirector
std::array<bool, 4> g_gessoDefaultBit{};  // screens 4-7: the flag bit's value when created

uint32_t GessoScreenAt(uint32_t screen) {
    return IsGuestPointer(g_gessoMgr8) && screen < Memory::Read32(g_gessoMgr8) && screen < 8
               ? Memory::Read32(g_gessoMgr8 + kGessoScreens + screen * 4)
               : 0;
}

void RestoreGessoSpectatorBits() {
    for (uint32_t s = 4; s < 8; ++s) {
        const uint32_t md = g_gessoModels[s - 4];
        if (!IsGuestPointer(md)) {
            continue;
        }
        const uint32_t bit = 0x10000u << s;
        const uint32_t flags = Memory::Read32(md + kModelScreenMask);
        Memory::Write32(md + kModelScreenMask, g_gessoDefaultBit[s - 4] ? (flags | bit) : (flags & ~bit));
    }
}
} // namespace

// For ModelDirector::UpdateVisibility: whether md is a screens 4-7 squid, and if so whether it
// shows on this screen.
bool GessoSpectatorVisibility(uint32_t md, uint32_t screen, bool& show) {
    for (uint32_t s = 4; s < 8; ++s) {
        if (g_gessoModels[s - 4] != 0 && g_gessoModels[s - 4] == md) {
            const uint32_t gs = GessoScreenAt(s);
            // Phase 0 (starting: the squid rises over the user, before it is sent at anyone; +0xE is
            // still 12 then) shows too, as UseBlooper sets every screen's bit for it.
            const uint32_t state = IsGuestPointer(gs) ? Memory::Read32(gs) : kGessoIdle;
            show = screen == s && state != kGessoIdle && (state == 0 || Memory::Read16(gs + 0xE) < kGessoNoRacer);
            return true;
        }
    }
    return false;
}

// Item::Player::UseBlooper (USA 0x807D4F74) and Item::GessoScreen::UpdateModel (USA 0x807D5510)
// set or clear the squid's screen bit.
extern "C" void Item_Player_UseBlooper_807a81b4(CpuContext* ctx) {
    MKW_GUEST_NEXT(807A81B4)(ctx);
    RestoreGessoSpectatorBits();
}
REGISTER_NATIVE_WRAPPER_AS(0x807A81B4, Item_Player_UseBlooper_807a81b4, "Item_Player_UseBlooper_807a81b4");

extern "C" void Item_GessoScreen_UpdateModel_807a8750(CpuContext* ctx) {
    MKW_GUEST_NEXT(807A8750)(ctx);
    RestoreGessoSpectatorBits();
}
REGISTER_NATIVE_WRAPPER_AS(0x807A8750, Item_GessoScreen_UpdateModel_807a8750, "Item_GessoScreen_UpdateModel_807a8750");

bool GrowGessoMgrAllocation(CpuContext* ctx) {
    if (g_growGessoMgr && ctx->gpr[3] == kGessoMgrSize) {
        g_growGessoMgr = false;
        ctx->gpr[3] = kGessoMgrSize8;
        return true;
    }
    return false;
}

void GessoMgrAllocated(uint32_t mgr) { g_gessoMgr8 = mgr; }

// Item::GessoMgr::CreateInstance (USA 0x807D5CC4).
extern "C" void Item_GessoMgr_CreateInstance_807a8f04(CpuContext* ctx) {
    g_gessoMgr8 = 0;
    const bool grow = g_state.active && g_state.screens > 4;
    g_growGessoMgr = grow;
    g_gessoModels = {};
    MKW_GUEST_NEXT(807A8F04)(ctx);
    g_growGessoMgr = false;
    // As for the POW manager: the grown block must be the manager (screen count at +0).
    if (grow && (g_gessoMgr8 == 0 || Memory::Read32(g_gessoMgr8) != g_state.screens)) {
        RT_LOGF("eight-view", "Blooper: ERROR: the manager's allocation was not grown (block %08X)%c", g_gessoMgr8, 10);
        g_gessoMgr8 = 0;
    }
    for (uint32_t s = 4; s < 8; ++s) {
        const uint32_t gs = GessoScreenAt(s);
        const uint32_t md = IsGuestPointer(gs) ? Memory::Read32(gs + 4) : 0;
        if (IsGuestPointer(md)) {
            g_gessoModels[s - 4] = md;
            g_gessoDefaultBit[s - 4] = (Memory::Read32(md + kModelScreenMask) & (0x10000u << s)) != 0;
        }
    }
    if (g_gessoMgr8 != 0) {
        RT_LOGF("eight-view", "Blooper: room for %u screens%c", Memory::Read32(g_gessoMgr8), 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x807A8F04, Item_GessoMgr_CreateInstance_807a8f04, "Item_GessoMgr_CreateInstance_807a8f04");

// Test switch: MKW_EXP_POW_FRAME=<n> deploys a POW from racer 1 at PowMgr update n, then every 600
// updates (PowMgr::DeployPow, USA 0x807D9808), to check the POW blocks without waiting for one.
extern "C" void PowMgr_Update_807b22f8(CpuContext* ctx) {
    static const long at = [] {
        const char* v = std::getenv("MKW_EXP_POW_FRAME");
        return v != nullptr ? std::strtol(v, nullptr, 10) : 0L;
    }();
    static long frames = 0;
    if (at > 0 && ++frames >= at && (frames - at) % 600 == 0) {
        const SavedRegs regs = SaveRegisters(ctx);
        const uint32_t mgr = ctx->gpr[3];
        ctx->gpr[4] = 0;
        MKW_GUEST_FUNC(807B1DB4)(ctx);
        RestoreRegisters(ctx, regs);
        ctx->gpr[3] = mgr;
        RT_LOGF("eight-view", "test: POW deployed by racer 1%c", 10);
    }
    // Test switch: MKW_EXP_THUNDER_SCREEN=<1-8> makes the racer on that screen strike lightning
    // (Item::ObjThunder::ApplyToPlayers, USA 0x807A91C0) at update 700, then every 600 updates.
    static const long thunderScreen = [] {
        const char* v = std::getenv("MKW_EXP_THUNDER_SCREEN");
        return v != nullptr ? std::strtol(v, nullptr, 10) : 0L;
    }();
    static long thunderFrames = 0;
    if (thunderScreen >= 1 && thunderScreen <= 8 && ++thunderFrames >= 700 && (thunderFrames - 700) % 600 == 0) {
        const uint32_t racedata = Memory::Read32(MKW_GADDR(809BD728));
        const int8_t racer = IsGuestPointer(racedata)
                                 ? static_cast<int8_t>(Memory::Read8(racedata + 0xB84 + static_cast<uint32_t>(thunderScreen - 1)))
                                 : -1;
        if (racer >= 0) {
            const SavedRegs regs = SaveRegisters(ctx);
            const uint32_t self = ctx->gpr[3];
            ctx->gpr[3] = static_cast<uint32_t>(racer);
            MKW_GUEST_FUNC(807B7C20)(ctx);
            RestoreRegisters(ctx, regs);
            ctx->gpr[3] = self;
            RT_LOGF("eight-view", "test: lightning from screen %ld (racer %d)%c", thunderScreen, racer + 1, 10);
        }
    }
    // Test switch: MKW_EXP_ITEM=<bullet|blooper|mega>:<screen 1-8> makes the racer on that screen use
    // a Bullet Bill, Blooper or Mega Mushroom (Item::Player::ActivateMega, USA 0x8078F6A8) at update 1000, then every 600 updates (Item::Player::UseBullet, USA
    // 0x807D68BC; UseBlooper, USA 0x807D4F74; Item::Player = ItemDirector +0x14 [racer], 0x248
    // bytes each). The item count (+0x88 +8) is set to 1 first, as the use takes one away.
    static const std::pair<int, long> testItem = [] {
        const char* v = std::getenv("MKW_EXP_ITEM");
        if (v == nullptr) {
            return std::pair<int, long>{0, 0};
        }
        const std::string text(v);
        const size_t colon = text.find(':');
        const std::string kind = text.substr(0, colon);
        const long screen = colon != std::string::npos ? std::strtol(text.c_str() + colon + 1, nullptr, 10) : 0;
        return std::pair<int, long>{kind == "bullet" ? 1 : kind == "blooper" ? 2 : kind == "mega" ? 3 : 0, screen};
    }();
    static long itemFrames = 0;
    if (testItem.first != 0 && testItem.second >= 1 && testItem.second <= 8 && ++itemFrames >= 1000 &&
        (itemFrames - 1000) % 600 == 0) {
        const uint32_t racedata = Memory::Read32(MKW_GADDR(809BD728));
        const uint32_t director = Memory::Read32(MKW_GADDR(809C3618));
        const int8_t racer = IsGuestPointer(racedata)
                                 ? static_cast<int8_t>(Memory::Read8(racedata + 0xB84 + static_cast<uint32_t>(testItem.second - 1)))
                                 : -1;
        const uint32_t players = IsGuestPointer(director) ? Memory::Read32(director + 0x14) : 0;
        if (racer >= 0 && IsGuestPointer(players)) {
            const uint32_t player = players + static_cast<uint32_t>(racer) * 0x248u;
            Memory::Write32(player + 0x88 + 8, 1);
            const SavedRegs regs = SaveRegisters(ctx);
            const uint32_t self = ctx->gpr[3];
            ctx->gpr[3] = player;
            if (testItem.first == 1) {
                MKW_GUEST_FUNC(807A9AFC)(ctx);
            } else if (testItem.first == 2) {
                MKW_GUEST_FUNC(807A81B4)(ctx);
            } else {
                MKW_GUEST_FUNC(807986B4)(ctx); // Item::Player::ActivateMega
            }
            RestoreRegisters(ctx, regs);
            ctx->gpr[3] = self;
            RT_LOGF("eight-view", "test: %s used by screen %ld (racer %d)%c", testItem.first == 1 ? "bullet" : testItem.first == 2 ? "blooper" : "mega",
                    testItem.second, racer + 1, 10);
        }
    }
    // Test switch: MKW_EXP_GIVE=<item id>[,<item id>...] puts an item in every racer's empty
    // inventory (Item::Player +0x88: +4 item, +8 count) at update 900, then every 300 updates,
    // cycling through the list (2 banana, 3 fake item box, 12 Blooper, 17 triple red shells, 18 triple
    // bananas); the CPUs use them themselves.
    static const std::vector<long> giveItems = [] {
        std::vector<long> items;
        const char* v = std::getenv("MKW_EXP_GIVE");
        while (v != nullptr && *v != 0) {
            char* end = nullptr;
            items.push_back(std::strtol(v, &end, 10));
            v = (end != nullptr && *end == ',') ? end + 1 : nullptr;
        }
        return items;
    }();
    static long giveFrames = 0;
    if (!giveItems.empty() && ++giveFrames >= 900 && (giveFrames - 900) % 300 == 0) {
        const long item = giveItems[static_cast<size_t>((giveFrames - 900) / 300) % giveItems.size()];
        const uint32_t director = Memory::Read32(MKW_GADDR(809C3618));
        const uint32_t players = IsGuestPointer(director) ? Memory::Read32(director + 0x14) : 0;
        if (IsGuestPointer(players)) {
            // A count of 1 for every item: a triple then holds one shell or banana. Giving triples their
            // real count (3, or through Item::PlayerInventory::SetItem, USA 0x807ADEE0) froze the game.
            static const bool s_pad5Hold = std::getenv("MKW_EXP_PAD5_HOLD") != nullptr;
            // Only as many as the game itself would hand out: the roulette's own check,
            // Item::Manager::IsThereCapacityForItem(item) (USA 0x80790BDC), counts the objects out plus the
            // items already held (so each give here is seen by the next). Past it, firing one makes
            // Item::ObjHolder::Spawn (USA 0x8078CDF8) loop forever: blue shells (1 pooled object) froze every
            // race with MKW_EXP_GIVE=7, 4 players too (docs/8-player/06-eight-view-mode.md, Dec 2, 2026).
            const auto hasRoom = [ctx](long it) {
                const SavedRegs regs = SaveRegisters(ctx);
                ctx->gpr[3] = static_cast<uint32_t>(it);
                MKW_GUEST_FUNC(80799BE8)(ctx); // Item::Manager::IsThereCapacityForItem
                const bool room = (ctx->gpr[3] & 0xFFu) != 0;
                RestoreRegisters(ctx, regs);
                return room;
            };
            for (uint32_t r = 0; r < kPlayerCount; ++r) {
                const uint32_t inv = players + r * 0x248u + 0x88u;
                // With the pad 5 test switch, racer 5's item is replaced even when it has one.
                if ((Memory::Read32(inv + 8) == 0 || (s_pad5Hold && r == 4)) && hasRoom(item)) {
                    Memory::Write32(inv + 4, static_cast<uint32_t>(item));
                    Memory::Write32(inv + 8, 1u);
                }
            }
        }
    }
    MKW_GUEST_NEXT(807B22F8)(ctx);
}

// Test switch MKW_TEST_END_RACE, for checking what happens between races without racing to the
// finish: F9 (settings_overlay.cpp) ends the race for everyone, as if all the players had finished
// (GMDataVS::CanRaceEnd answers yes, boot_race.cpp); the standings are the order at that moment.
// A number instead of 1 also ends it by itself that many seconds after GO (headless tests).
namespace {
std::atomic<bool> g_endRaceRequested{false};

const char* TestEndRaceSetting() {
    static const char* v = std::getenv("MKW_TEST_END_RACE");
    return (v != nullptr && std::strcmp(v, "0") != 0) ? v : nullptr;
}
} // namespace

void EightViewRequestEndRace() {
    if (TestEndRaceSetting() != nullptr && !g_endRaceRequested.exchange(true)) {
        RT_LOGF("eight-view", "test: ending the race (MKW_TEST_END_RACE)%c", 10);
    }
}

bool EightViewEndRaceRequested() {
    return g_endRaceRequested.load();
}

// Audio::RaceMgr +41, the number of local players still racing (u8). SetKartSound (USA 0x8070BCB0)
// counts only the 4 karts it can list, but KartActor::UpdateLapSounds (USA 0x807048AC) takes one off
// for every local kart (+224) that finishes. With more than 4 local racers it went 4 -> 0 -> 255.
// Its reader, KartActor::PlayEngineSound (USA 0x80705BC0), mixes the engines for 2, 3 or 4 players
// still racing and as solo otherwise. Kept at the number of local racers still racing, at most 4.
namespace {
void KeepAudioPlayersRacing() {
    const uint32_t raceinfo = Memory::Read32(MKW_GADDR(809BD730));
    const uint32_t players = IsGuestPointer(raceinfo) ? Memory::Read32(raceinfo + 0xC) : 0;
    if (!IsGuestPointer(g_audioRaceMgr) || !IsGuestPointer(players)) {
        return;
    }
    uint32_t locals = 0;
    uint32_t racing = 0;
    for (uint32_t r = 0; r < kPlayerCount; ++r) {
        const uint32_t info = Memory::Read32(players + r * 4);
        if (!IsLocalRacer(r) || !IsGuestPointer(info)) {
            continue;
        }
        ++locals;
        racing += (Memory::Read32(info + 0x38) & 0x2u) == 0 ? 1u : 0u;
    }
    if (locals > 4) {
        Memory::Write8(g_audioRaceMgr + 41, static_cast<uint8_t>(std::min(racing, 4u)));
    }
}

// The TV screen's racer, as the 3-player race's 4th screen does it. The game builds three extra TV
// cameras for that screen, one per human (hudPlayerIds[0..2]), and every 600 frames switches the
// screen to the next one (USA 0x8059E3F8, run from Kart::Manager::Update; set up by RaceCameraMgr::
// __ct only when 3 local players race on 4 screens). Each runs its own automatic camera
// (AutoCameraMoverRace), which follows the kart RaceCamera::Update reloads every frame from the
// camera's racer index (+0x9C). So here: the TV screen's one camera gets the next player's racer
// index every 600 race steps (10 s), starting with player 1, the same order as the game's.
uint32_t g_tvSteps = 0;
uint32_t g_tvPlayer = 0;
constexpr uint32_t kTvSwitchSteps = 600;
constexpr uint32_t kRaceCameraPlayer = 0x9C; // s8

// ---- TV director (docs/8-player/22-tv-director-ideas.md, ideas 1-3) --------------------------
// Instead of a fixed 10 s rotation, the TV screen follows the most interesting racer: the closest
// fight for a position that has a human in it (following the kart behind, so the course camera
// usually shows both), with an airtime bonus so every human is shown regularly. Only the camera's
// racer index changes, as in the rotation; the game's automatic camera picks the shots.
// Off until playtested (the plain rotation runs instead); MKW_EIGHT_VIEW_TV_DIRECTOR=1 turns it on.
constexpr uint32_t kInfoCompletion = 0xC; // f32: lap (s16 +0x24) + lap fraction; written by
                                          // RaceinfoPlayer::Update (USA 0x805307BC)
constexpr uint32_t kInfoPosition = 0x20;  // u8, 1 = first
constexpr uint32_t kInfoFlags = 0x38;     // bit 0x2 finished
constexpr uint32_t kTvMinShot = 240;      // 4 s: no cut sooner
constexpr uint32_t kTvMaxShot = 900;      // 15 s: then cut to the next-best racer
constexpr float kTvBattleGap = 0.03f;     // lap fraction; about 1 s on a 40 s lap
constexpr float kTvBattleWeight = 2.0f;   // a gap of 0 scores 2 (4 when both karts are humans')
constexpr float kTvAirtimeSteps = 2700.0f; // 45 s off screen = airtime bonus 1
constexpr float kTvAirtimeMax = 3.0f;
constexpr float kTvMargin = 0.5f;         // a new racer must beat the current one by this much

bool TvDirectorOn() {
    static const bool on = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_TV_DIRECTOR");
        return v != nullptr && std::strcmp(v, "0") != 0;
    }();
    return on;
}

struct TvShot {
    int32_t racer = -1;  // the kart the camera follows
    int32_t human = -1;  // the human shown (the racer, or the human it is fighting)
    int32_t rival = -1;  // the other kart of the fight, -1 for a solo shot
    float gap = 0.0f;
    float score = -1.0f;
    const char* story = nullptr; // caption title for this shot (an event or a storyline), nullptr: by kind
    uint8_t tier = 0;            // what may interrupt it (see the arbitration in DirectTvCamera)
    uint32_t until = 0;          // a moment's end (g_tvRaceStep); after it the shot counts as a story shot
};

int32_t g_tvCaptionRival = -1;                    // the fight partner of the director's last cut
const char* g_tvTitleHint = nullptr;              // the caption title of the director's last cut, if any
int32_t g_tvTitleHintRacer = -1;                  // ...for this racer's shot
// Cut on action and storylines (docs/8-player/22, "the next round"): positions last step, positions once a
// second for the last 20 s, and the times two humans swapped places.
constexpr uint32_t kStorySample = 60;
constexpr uint32_t kStorySamples = 20;
constexpr uint32_t kEventsFrom = 600;      // positions churn in the first 10 s: no events before
constexpr uint32_t kEventMinShot = 120;    // a new leader or a pass between humans cuts after 2 s of shot
constexpr uint32_t kEventMinShotCpu = 240; // any other overtake waits for the normal 4 s (packs swap constantly)
constexpr uint32_t kDuelWindow = 1800;     // DUEL: two humans swapped places twice in 30 s
constexpr uint32_t kComebackPlaces = 3;    // COMEBACK: a human up 3 places in 20 s
constexpr float kRunawayGap = 0.12f;       // RUNAWAY: a human leader 0.12 lap clear (about 5 s)
std::array<uint8_t, kPlayerCount> g_tvPrevPosition{};
std::array<std::array<uint8_t, kStorySamples>, kPlayerCount> g_tvPosHistory{};
uint32_t g_tvHistoryCount = 0;
struct TvSwap {
    int32_t a, b;
    uint32_t step;
};
std::vector<TvSwap> g_tvSwaps;
// The race event log: every event the director sees (not only the ones it cuts to), for the story card at the
// finish and, later, replays and the highlight reel (docs/8-player/23).
struct TvEvent {
    uint32_t step;
    uint32_t type;
    int32_t a, b;
};
std::vector<TvEvent> g_tvEvents;
std::array<uint8_t, kPlayerCount> g_tvWorstPos{}; // each racer's worst place after the first 10 s
int32_t g_tvLastLeader = -1;
// BLUE SHELL: Item::Manager (PAL 0x809C3618) keeps one ObjHolder per item object kind (15 at +72, 36 bytes
// each: +4 the objects, +20 how many are out); holder 5 is the blue shell (one pooled object; checked with
// MKW_EXP_GIVE=7, Dec 2, 2026). While one flies the TV follows the kart nearest to it, so the shot hops up
// the field with the shell to the leader; after it is gone the leader is held for the hit.
constexpr uint32_t kBlueShellHolder = 5;
constexpr uint32_t kBlueShellHop = 45;     // re-pick the kart nearest the shell at most every 0.75 s
constexpr uint32_t kBlueShellAfter = 150;  // hold on the leader 2.5 s after the shell is gone
bool g_blueShellOn = false;
int32_t g_blueShellFollow = -1;
uint32_t g_blueShellPicked = 0;
uint32_t g_blueShellAfterUntil = 0;
// THE PACK: a wide look at the biggest group (the middle kart of it, so the course cameras frame several
// karts), when nothing better is on, about every 25 s.
constexpr float kPackGap = 0.02f;          // a gap wider than this (lap fraction) splits groups
constexpr uint32_t kPackMinKarts = 4;
constexpr uint32_t kPackEvery = 1500;
uint32_t g_tvLastPack = 0;
// Acts (docs/8-player/23, principle 3): 1 = the leader's first lap (wide, settled), 2 = the middle, 3 = the
// leader's final lap (only fights that change the humans' order; a FINAL LAP cut to the leader when it
// starts), and the closing stretch of act 3 (the leader 85% round the last lap: hold, cut only for a new
// leader).
uint32_t g_tvAct = 0;
constexpr uint32_t kAct1MinShot = 300;     // 5 s
constexpr uint32_t kAct1PackEvery = 600;   // a pack shot every 10 s in lap 1
constexpr float kAct1PackScore = 3.0f;
constexpr uint32_t kClosingMinShot = 900;  // 15 s: in the closing stretch nothing but a new leader cuts
constexpr float kClosingFrom = 0.85f;      // lap fraction of the final lap
// Threats (docs/8-player/23, principle 2: show the audience the danger first): a fight where the kart behind
// holds something that will hit the kart ahead scores higher, and its caption title is the weapon. Held
// items: Item::Manager (PAL 0x809C3618) +0x14 Item::Player per racer, 0x248 bytes each; +0x88 the inventory
// (+4 item, +8 count; the MKW_EXP_GIVE test switch). Item ids: 1 red shell, 17 triple red shells, 9 star,
// 11 Mega Mushroom, 15 Bullet Bill.
constexpr float kThreatBonus = 1.5f;
const char* ThreatTitle(uint32_t item) {
    switch (item) {
    case 1:
    case 17:
        return "RED SHELL";
    case 9:
        return "STAR";
    case 11:
        return "MEGA";
    case 15:
        return "BULLET";
    default:
        return nullptr;
    }
}
uint32_t g_tvRaceStep = 0;                        // steps since the race stage began
// Instant replays (docs/8-player/23, step D), made inside the game's own frame: at the end of each frame
// (just before the display copy) the cells of up to two "hot" players are copied out of the EFB with the
// game's own GX copy (full rendering resolution; aurora keeps EFB copies on the GPU, keyed by their
// destination address) into a ring per player. A replay is a picture in the TV cell's HUD whose texture
// points at the ring slot of the moment shown, so the caption draws over it like the rest of the HUD.
// Hot players: the players most likely to have a moment the TV is not showing (a close fight, a weapon
// behind them, the lead under attack, a blue shell on its way); only they are recorded, and only while hot.
// A moment for a player the TV was already on plays out live, with no replay.
// MKW_EIGHT_VIEW_TV_REPLAY=0 turns it off.
constexpr uint32_t kReplayDelay = 30;        // steps from the moment to the replay
constexpr uint32_t kReplayBefore = 90;       // the replay starts 1.5 s before the moment...
constexpr uint32_t kReplayLength = 120;      // ...and runs 2 s, at real speed
constexpr uint32_t kReplayCooldown = 900;    // at most one replay every 15 s
constexpr uint32_t kCopyEverySteps = 2;      // 30 copies a second
constexpr uint32_t kHotHold = 180;           // a hot player stays recorded at least 3 s
struct HotRing {
    int32_t racer = -1;
    uint32_t since = 0;                      // g_tvRaceStep it became hot
    uint32_t head = 0, count = 0;
    std::array<uint32_t, kRingFrames> step{}; // g_tvRaceStep of each copy
    uint32_t w = 0, h = 0;                   // copy size (EFB units)
};
std::array<HotRing, kHotSlots> g_hot;
void UpdateHotRings(const std::array<float, kPlayerCount>& risk, const std::array<bool, kPlayerCount>& human,
                    uint32_t step);
uint32_t g_lastCopyStep = 0xFFFFFFFFu;
struct ReplayPlan {
    bool pending = false;
    uint32_t moment = 0; // g_tvRaceStep of the moment
    int32_t racer = -1;
    int32_t slot = -1;   // the hot ring it plays from
    uint32_t endedAt = 0;
};
ReplayPlan g_replay;
// Off by default (MKW_EIGHT_VIEW_TV_REPLAY=1 turns it on): a video buffer is the stopgap; replays are to be
// re-simulated from recorded inputs, the game's own ghost/replay system (docs/8-player/29).
bool ReplaySwitch() {
    static const bool on = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_TV_REPLAY");
        return v != nullptr && std::strcmp(v, "0") != 0;
    }();
    return on;
}
void RecordTvEvent(uint32_t type, int32_t a, int32_t b);
void MaybeScheduleReplay(uint32_t type, int32_t a, int32_t b, uint32_t step);
void RecordTvEvent(uint32_t type, int32_t a, int32_t b) {
    if (g_tvEvents.size() < 2000) {
        g_tvEvents.push_back({g_tvRaceStep, type, a, b});
    }
    MaybeScheduleReplay(type, a, b, g_tvRaceStep);
}
uint32_t g_tvShotStart = 0;                       // g_tvRaceStep when the current shot began
TvShot g_tvShot;
// The arbitration (user, Dec 3: decide which points of interest win over each other; stick to a choice, but be
// open to changing it). Tiers: 3 must-show (blue shell, new leader, final lap), 2 moment (item uses, passes with
// a human), 1 story (fights, storylines, threats, the pack), 0 filler (airtime, fallback).
constexpr uint8_t kTierFiller = 0, kTierStory = 1, kTierMoment = 2, kTierMust = 3;
constexpr uint32_t kMomentHold = 240;       // a pass is a moment for 4 s, then an ordinary shot
constexpr float kCommitStart = 2.0f;        // the margin a challenger needs at the min shot...
constexpr float kCommitEnd = 0.25f;         // ...falling to this at the max shot
constexpr float kMomentOverride = 1.5f;     // a moment interrupts another moment only at 1.5x its score...
constexpr uint32_t kMomentOverrideAge = 180; // ...and after 3 s of it
constexpr uint32_t kReturnCooldown = 360;   // 6 s before a story/filler shot may go back to the racer just left
int32_t g_tvLeftRacer = -1;
uint32_t g_tvLeftAt = 0;
bool g_tvFinalLapPending = false;
// Item moments (user playtest, Dec 3: "which items should be interesting enough for the camera to switch to"):
// a racer using a big item is a cut, and the shot is held while the item lasts. Use = the inventory count going
// down (Item::Player +0x88: +4 item, +8 count). Item ids: 1 red shell, 6 Bob-omb, 8 Lightning, 9 Star,
// 11 Mega Mushroom, 12 Blooper, 13 POW, 15 Bullet Bill, 17 triple red shells. Lightning takes everyone else's
// items, so counts that drop right after one are not uses.
struct TvItemMoment {
    int32_t racer = -1;  // the kart to follow
    int32_t rival = -1;
    const char* title = nullptr;
    float score = 0.0f;
    uint32_t until = 0;  // g_tvRaceStep the moment ends
};
TvItemMoment g_tvItem;
std::array<uint32_t, kPlayerCount> g_tvItemId{};
std::array<uint32_t, kPlayerCount> g_tvItemCount{};
uint32_t g_tvLightningAt = 0;
constexpr uint32_t kLightningEcho = 90; // 1.5 s of item losses after a Lightning are not uses
// Robustness (user playtest, Dec 3: the TV sat on one bumped human for minutes): a racer that has not moved
// for 3 s scores less, the max shot always applies (longer in the closing stretch), and when no human shot is
// left there is a fallback ladder: any fight still racing (CPUs too), the best-placed racing kart, any kart.
std::array<std::array<float, 4>, kPlayerCount> g_tvCompHistory{}; // completion once a second, last 4 s
uint32_t g_tvCompCount = 0;
constexpr float kStillLaps = 0.004f;        // less than this in 3 s: not moving (about 0.15 s of normal racing)
constexpr float kStillPenalty = 1.0f;
constexpr uint32_t kClosingMaxShot = 1800;  // 30 s: even the closing stretch cuts away from a held shot
std::array<uint32_t, kPlayerCount> g_tvLastSeen{}; // g_tvRaceStep when each human was last shown

void WriteTvRacer(uint32_t cameras, uint32_t racer) {
    for (uint32_t screen = g_tvFirst; screen < g_state.screens; ++screen) {
        const uint32_t camera = Memory::Read32(cameras + screen * 4);
        if (IsGuestPointer(camera) && racer < kPlayerCount) {
            Memory::Write8(camera + kRaceCameraPlayer, static_cast<uint8_t>(racer));
        }
    }
}

// Picks the shot for this step and cuts to it when the shot rules allow. Returns false while the
// race stage hasn't begun (the caller then keeps player 1 on screen, as the rotation does).
bool DirectTvCamera(uint32_t scenario, uint32_t cameras, uint32_t players) {
    const uint32_t raceinfo = Memory::Read32(MKW_GADDR(809BD730));
    const uint32_t stage = IsGuestPointer(raceinfo) ? Memory::Read32(raceinfo + 0x28) : 0;
    const uint32_t array = IsGuestPointer(raceinfo) ? Memory::Read32(raceinfo + 0xC) : 0;
    if (stage != 2 || !IsGuestPointer(array)) {
        return stage > 2; // after the race: leave the last shot alone
    }
    const uint32_t step = g_tvRaceStep++;

    std::array<bool, kPlayerCount> human{};
    for (uint32_t i = 0; i < players; ++i) {
        const uint8_t racer = Memory::Read8(scenario + kHudPlayerIds + i);
        if (racer < kPlayerCount) {
            human[racer] = true;
        }
    }
    std::array<float, kPlayerCount> completion{};
    std::array<bool, kPlayerCount> racing{};
    std::array<int32_t, kPlayerCount + 1> atPosition;
    atPosition.fill(-1);
    for (uint32_t r = 0; r < kPlayerCount; ++r) {
        const uint32_t info = Memory::Read32(array + r * 4);
        if (!IsGuestPointer(info)) {
            continue;
        }
        const uint8_t position = Memory::Read8(info + kInfoPosition);
        if (position == 0 || position > kPlayerCount || atPosition[position] >= 0) {
            continue;
        }
        atPosition[position] = static_cast<int32_t>(r);
        completion[r] = Memory::ReadFloat32(info + kInfoCompletion);
        racing[r] = (Memory::Read32(info + kInfoFlags) & 0x2u) == 0 && std::isfinite(completion[r]);
    }
    // The human(s) of the current shot count as seen.
    for (const int32_t r : {g_tvShot.racer, g_tvShot.rival}) {
        if (r >= 0 && human[r]) {
            g_tvLastSeen[r] = step;
        }
    }
    const auto airtime = [&](int32_t r) {
        if (r < 0 || !human[r]) {
            return 0.0f;
        }
        return std::min(static_cast<float>(step - g_tvLastSeen[r]) / kTvAirtimeSteps, kTvAirtimeMax);
    };

    // The act, from the leader's race completion (lap + fraction, 1.x on the first lap) and the lap count
    // (settings.lapCount, racedata scenario +0xB48 +0x25 [I]; 0 when unknown: always act 2).
    const uint8_t lapCount = Memory::Read8(scenario + 0xB48 + 0x25);
    const float leadCompletion = atPosition[1] >= 0 ? completion[atPosition[1]] : 0.0f;
    const uint32_t act = lapCount == 0 || lapCount > 9 ? 2u
                         : leadCompletion < 2.0f       ? 1u
                         : leadCompletion >= lapCount  ? 3u
                                                       : 2u;
    // The closing stretch: the leader's last 15% of the race, until the leader crosses the line (then the race
    // goes on for the others with the normal rules; it used to stay "closing" for good).
    const bool closing = act == 3 && atPosition[1] >= 0 && racing[atPosition[1]] && leadCompletion >= lapCount + kClosingFrom;
    std::array<const char*, kPlayerCount> threat{};
    {
        const uint32_t items = Memory::Read32(MKW_GADDR(809C3618));
        const uint32_t itemPlayers = IsGuestPointer(items) ? Memory::Read32(items + 0x14) : 0;
        for (uint32_t r = 0; IsGuestPointer(itemPlayers) && r < kPlayerCount; ++r) {
            const uint32_t player = itemPlayers + r * 0x248u;
            if (Memory::Read32(player + 0x88 + 8) > 0) {
                threat[r] = ThreatTitle(Memory::Read32(player + 0x88 + 4));
            }
        }
    }
    // Movement: progress over the last 3 s (sampled once a second).
    if (step % 60 == 0) {
        for (uint32_t r = 0; r < kPlayerCount; ++r) {
            g_tvCompHistory[r][g_tvCompCount % 4] = completion[r];
        }
        ++g_tvCompCount;
    }
    std::array<bool, kPlayerCount> still{};
    if (g_tvCompCount >= 4) {
        for (uint32_t r = 0; r < kPlayerCount; ++r) {
            const float then = g_tvCompHistory[r][g_tvCompCount % 4]; // the oldest of the four samples
            still[r] = racing[r] && completion[r] - then < kStillLaps;
        }
    }
    // Item uses.
    {
        const uint32_t items = Memory::Read32(MKW_GADDR(809C3618));
        const uint32_t itemPlayers = IsGuestPointer(items) ? Memory::Read32(items + 0x14) : 0;
        int32_t topHuman = -1;
        for (uint32_t p = 1; p <= kPlayerCount; ++p) {
            const int32_t r = atPosition[p];
            if (r >= 0 && human[r] && racing[r]) {
                topHuman = r;
                break;
            }
        }
        for (uint32_t r = 0; IsGuestPointer(itemPlayers) && r < kPlayerCount; ++r) {
            const uint32_t player = itemPlayers + r * 0x248u;
            const uint32_t id = Memory::Read32(player + 0x88 + 4), count = Memory::Read32(player + 0x88 + 8);
            const uint32_t wasId = g_tvItemId[r], wasCount = g_tvItemCount[r];
            g_tvItemId[r] = id;
            g_tvItemCount[r] = count;
            if (!racing[r] || wasCount == 0 || count >= wasCount || step < 60) {
                continue;
            }
            if (wasId != 8 && step - g_tvLightningAt < kLightningEcho) {
                continue; // lost to a Lightning, not used
            }
            const int32_t me = static_cast<int32_t>(r);
            uint32_t place = 0;
            for (uint32_t q = 1; q <= kPlayerCount; ++q) {
                place = atPosition[q] == static_cast<int32_t>(r) ? q : place;
            }
            const int32_t ahead = place > 1 ? atPosition[place - 1] : -1;
            const bool humanNear = human[r] || (ahead >= 0 && human[ahead]);
            TvItemMoment m;
            switch (wasId) {
            case 15: // Bullet Bill: ride along as it carves through the field
                m = {me, -1, "BULLET", human[r] ? 6.0f : 3.5f, step + 420};
                break;
            case 11: // Mega Mushroom
                m = {me, -1, "MEGA", human[r] ? 5.5f : 3.5f, step + 480};
                break;
            case 9: // Star
                m = {me, -1, "STAR", human[r] ? 5.0f : 3.0f, step + 420};
                break;
            case 8: // Lightning: the user if human, else the best-placed human (shrunk)
                g_tvLightningAt = step;
                m = {human[r] ? me : topHuman, -1, "LIGHTNING", 5.0f, step + 240};
                break;
            case 12: // Blooper
            case 13: // POW
                m = {human[r] ? me : topHuman, -1, wasId == 12 ? "BLOOPER" : "POW", 3.0f, step + 180};
                break;
            case 1:
            case 17: // a red shell at the kart ahead: watch the target
                if (humanNear && ahead >= 0) {
                    m = {ahead, me, "RED SHELL", 4.0f, step + 150};
                }
                break;
            case 6: // Bob-omb
                if (humanNear) {
                    m = {me, ahead, "BOB-OMB", 2.5f, step + 150};
                }
                break;
            default:
                break;
            }
            if (m.racer >= 0 && (step >= g_tvItem.until || m.score > g_tvItem.score)) {
                g_tvItem = m;
                RecordTvEvent(kTvItem, me, static_cast<int32_t>(wasId));
            }
        }
    }
    const bool finalLapStarts = act == 3 && g_tvAct == 2;
    if (finalLapStarts) {
        g_tvFinalLapPending = true; // cut once the current shot is 1 s old (not 0.3 s after another cut)
    }
    if (act != g_tvAct) {
        RT_LOGF("eight-view", "TV director (%.1f s): act %u%c", step / 60.0f, act, 10);
        g_tvAct = act;
    }

    // Hot players for the replay rings: risk of a moment the TV may not be showing.
    {
        std::array<float, kPlayerCount> risk{};
        for (uint32_t p = 2; p <= kPlayerCount; ++p) {
            const int32_t behind = atPosition[p], ahead = atPosition[p - 1];
            if (behind < 0 || ahead < 0 || !racing[behind] || !racing[ahead]) {
                continue;
            }
            const float gap = completion[ahead] - completion[behind];
            if (gap < 0.0f || gap >= kTvBattleGap) {
                continue;
            }
            risk[behind] += 1.0f;
            risk[ahead] += 1.0f + (threat[behind] != nullptr ? 1.5f : 0.0f) + (p - 1 == 1 ? 1.0f : 0.0f);
        }
        if (g_blueShellOn && atPosition[1] >= 0) {
            risk[atPosition[1]] += 3.0f;
        }
        UpdateHotRings(risk, human, step);
    }

    // Events: an overtake is a kart up a place with the kart it passed right behind it (the two swapped);
    // NEW LEADER when it is for first. Only with a human in it.
    std::array<uint8_t, kPlayerCount> pos{};
    for (uint32_t p = 1; p <= kPlayerCount; ++p) {
        if (atPosition[p] >= 0) {
            pos[atPosition[p]] = static_cast<uint8_t>(p);
        }
    }
    int32_t eventRacer = -1, eventRival = -1;
    const char* eventTitle = nullptr;
    for (uint32_t r = 0; r < kPlayerCount; ++r) {
        const uint8_t was = g_tvPrevPosition[r], now = pos[r];
        if (step < kEventsFrom || !racing[r] || was == 0 || now == 0 || now >= was || now >= kPlayerCount) {
            continue;
        }
        const int32_t passed = atPosition[now + 1];
        if (passed < 0 || g_tvPrevPosition[passed] != now || (!human[r] && !human[passed])) {
            continue;
        }
        const bool lead = now == 1;
        RecordTvEvent(kTvPass, static_cast<int32_t>(r), passed);
        if (human[r] && human[passed]) {
            g_tvSwaps.push_back({std::min(static_cast<int32_t>(r), passed), std::max(static_cast<int32_t>(r), passed), step});
        }
        if (eventTitle == nullptr || lead) {
            eventRacer = static_cast<int32_t>(r);
            eventRival = passed;
            eventTitle = lead ? "NEW LEADER" : "OVERTAKE";
        }
    }
    g_tvPrevPosition = pos;
    // Lead changes (any racer), and each racer's worst place, after the first 10 s.
    if (step >= kEventsFrom) {
        if (atPosition[1] >= 0 && g_tvLastLeader >= 0 && atPosition[1] != g_tvLastLeader) {
            RecordTvEvent(kTvLeadChange, atPosition[1], g_tvLastLeader);
        }
        for (uint32_t r = 0; r < kPlayerCount; ++r) {
            g_tvWorstPos[r] = std::max(g_tvWorstPos[r], pos[r]);
        }
    }
    g_tvLastLeader = atPosition[1];
    if (step % kStorySample == 0) {
        for (uint32_t r = 0; r < kPlayerCount; ++r) {
            g_tvPosHistory[r][g_tvHistoryCount % kStorySamples] = pos[r];
        }
        ++g_tvHistoryCount;
    }
    while (!g_tvSwaps.empty() && step - g_tvSwaps.front().step > kDuelWindow) {
        g_tvSwaps.erase(g_tvSwaps.begin());
    }
    // Storylines: they raise a shot's score while they last and name its caption.
    const auto comeback = [&](int32_t r) {
        if (r < 0 || !human[r] || g_tvHistoryCount < kStorySamples / 2 || pos[r] == 0) {
            return false;
        }
        const uint8_t then = g_tvPosHistory[r][g_tvHistoryCount >= kStorySamples ? g_tvHistoryCount % kStorySamples : 0];
        return then != 0 && then >= pos[r] + kComebackPlaces;
    };
    const auto duel = [&](int32_t a, int32_t b) {
        if (a < 0 || b < 0 || !human[a] || !human[b]) {
            return false;
        }
        uint32_t n = 0;
        for (const TvSwap& sw : g_tvSwaps) {
            n += sw.a == std::min(a, b) && sw.b == std::max(a, b) ? 1u : 0u;
        }
        return n >= 2;
    };
    const int32_t leader = atPosition[1], second = atPosition[2];
    const bool runaway = leader >= 0 && second >= 0 && human[leader] && racing[leader] &&
                         completion[leader] - completion[second] > kRunawayGap;

    // Candidates: every fight (kart behind within kTvBattleGap of the kart ahead, a human in it),
    // and every human alone. Best overall, best excluding the current racer, and the current racer's.
    TvShot best, other, current;
    const auto consider = [&](const TvShot& shot) {
        if (shot.score > best.score) {
            best = shot;
        }
        if (shot.racer != g_tvShot.racer && shot.score > other.score) {
            other = shot;
        }
        if (shot.racer == g_tvShot.racer && shot.score > current.score) {
            current = shot;
        }
    };
    for (uint32_t p = 2; p <= kPlayerCount; ++p) {
        const int32_t behind = atPosition[p], ahead = atPosition[p - 1];
        if (behind < 0 || ahead < 0 || !racing[behind] || !racing[ahead] || (!human[behind] && !human[ahead])) {
            continue;
        }
        const float gap = completion[ahead] - completion[behind];
        if (gap < 0.0f || gap >= kTvBattleGap) {
            continue;
        }
        float battle = (1.0f - gap / kTvBattleGap) * kTvBattleWeight * (human[behind] && human[ahead] ? 2.0f : 1.0f);
        if (act == 3) {
            battle *= human[behind] && human[ahead] ? 1.5f : 0.6f; // the final lap: the humans' order
        }
        if (still[behind] && still[ahead]) {
            battle *= 0.3f; // two parked karts are not a fight
        }
        TvShot shot{behind, human[behind] ? behind : ahead, ahead, gap, battle + std::max(airtime(behind), airtime(ahead))};
        shot.tier = kTierStory;
        if (threat[behind] != nullptr) {
            shot.score += kThreatBonus;
            shot.story = threat[behind];
        }
        if (duel(behind, ahead)) {
            shot.score += 2.0f;
            shot.story = "DUEL";
        } else if (comeback(behind)) {
            shot.score += 1.5f;
            shot.story = "COMEBACK";
        }
        consider(shot);
    }
    for (uint32_t r = 0; r < kPlayerCount; ++r) {
        if (human[r] && racing[r]) {
            TvShot shot{static_cast<int32_t>(r), static_cast<int32_t>(r), -1, 0.0f,
                        airtime(static_cast<int32_t>(r)) - (still[r] ? kStillPenalty : 0.0f)};
            if (comeback(static_cast<int32_t>(r))) {
                shot.score += 1.5f;
                shot.story = "COMEBACK";
            } else if (runaway && act != 3 && static_cast<int32_t>(r) == leader) {
                shot.score += 0.8f;
                shot.story = "RUNAWAY";
            }
            shot.tier = shot.story != nullptr ? kTierStory : kTierFiller;
            consider(shot);
        }
    }

    const uint32_t age = step - g_tvShotStart;
    // The blue shell: the kart nearest to it (ClipInfo +0 points at an object's live position; karts are
    // the first 12 ClipInfos, the shell's own is at +164 of its object, its position also at +0x44).
    TvShot shellShot;
    {
        const uint32_t items = Memory::Read32(MKW_GADDR(809C3618));
        const uint32_t holder = IsGuestPointer(items) ? items + 72 + kBlueShellHolder * 36 : 0;
        const bool flying = holder != 0 && Memory::Read32(holder + 20) > 0;
        const int32_t leaderNow = atPosition[1];
        if (flying) {
            const uint32_t objects = Memory::Read32(holder + 4);
            const uint32_t obj = IsGuestPointer(objects) ? Memory::Read32(objects) : 0;
            uint32_t shellPos = 0;
            if (IsGuestPointer(obj)) {
                const uint32_t clip = Memory::Read32(obj + 164);
                shellPos = IsGuestPointer(clip) && IsGuestPointer(Memory::Read32(clip)) ? Memory::Read32(clip) : obj + 0x44;
            }
            if (!g_blueShellOn) {
                g_blueShellOn = true;
                g_blueShellFollow = -1;
                RT_LOGF("eight-view", "TV director (%.1f s): BLUE SHELL out%c", step / 60.0f, 10);
                RecordTvEvent(kTvBlueShell, -1, -1);
            }
            if (shellPos != 0 && g_clipPool != 0 && (g_blueShellFollow < 0 || step - g_blueShellPicked >= kBlueShellHop)) {
                const float sx = Memory::ReadFloat32(shellPos), sy = Memory::ReadFloat32(shellPos + 4),
                            sz = Memory::ReadFloat32(shellPos + 8);
                float bestDist = 1e30f;
                int32_t nearest = -1;
                for (uint32_t r = 0; r < kPlayerCount; ++r) {
                    const uint32_t kp = racing[r] ? Memory::Read32(g_clipPool + r * kClipStride) : 0;
                    if (!IsGuestPointer(kp)) {
                        continue;
                    }
                    const float dx = Memory::ReadFloat32(kp) - sx, dy = Memory::ReadFloat32(kp + 4) - sy,
                                dz = Memory::ReadFloat32(kp + 8) - sz;
                    const float d = dx * dx + dy * dy + dz * dz;
                    if (d < bestDist) {
                        bestDist = d;
                        nearest = static_cast<int32_t>(r);
                    }
                }
                if (nearest >= 0) {
                    g_blueShellFollow = nearest;
                    g_blueShellPicked = step;
                }
            }
            if (g_blueShellFollow >= 0) {
                shellShot = {g_blueShellFollow, g_blueShellFollow, leaderNow != g_blueShellFollow ? leaderNow : -1, 0.0f, 100.0f,
                             "BLUE SHELL"};
            }
        } else if (g_blueShellOn) {
            g_blueShellOn = false;
            g_blueShellAfterUntil = step + kBlueShellAfter;
            RecordTvEvent(kTvBlueShellHit, leaderNow, -1);
        }
        if (!flying && step < g_blueShellAfterUntil && leaderNow >= 0) {
            shellShot = {leaderNow, leaderNow, -1, 0.0f, 100.0f, "BLUE SHELL"};
        }
    }
    // THE PACK: the middle kart of the biggest group (groups split where the gap is wider than kPackGap).
    TvShot packShot;
    {
        uint32_t bestSize = 0, bestFrom = 0, from = 1;
        for (uint32_t p = 2; p <= kPlayerCount + 1; ++p) {
            const bool split = p > kPlayerCount || atPosition[p] < 0 || atPosition[p - 1] < 0 || !racing[atPosition[p]] ||
                               completion[atPosition[p - 1]] - completion[atPosition[p]] > kPackGap;
            if (split) {
                if (p - from > bestSize) {
                    bestSize = p - from;
                    bestFrom = from;
                }
                from = p;
            }
        }
        const uint32_t packEvery = act == 1 ? kAct1PackEvery : kPackEvery;
        if (act != 3 && bestSize >= kPackMinKarts && step - g_tvLastPack >= packEvery) {
            const int32_t middle = atPosition[bestFrom + bestSize / 2];
            if (middle >= 0) {
                packShot = {middle, -1, -1, 0.0f, act == 1 ? kAct1PackScore : 2.5f, "THE PACK", kTierStory};
            }
        }
    }

    // The fallback ladder, used only when no other shot exists at the max shot: the closest fight still racing
    // (any karts), else the best-placed racing kart, else the best-placed kart at all (the winner, after the finish).
    TvShot fallback;
    {
        for (uint32_t p = 2; p <= kPlayerCount; ++p) {
            const int32_t behind = atPosition[p], ahead = atPosition[p - 1];
            if (behind < 0 || ahead < 0 || !racing[behind] || !racing[ahead] || behind == g_tvShot.racer) {
                continue;
            }
            const float gap = completion[ahead] - completion[behind];
            const float score = 0.3f - std::max(gap, 0.0f) - (still[behind] ? 0.2f : 0.0f);
            if (gap >= 0.0f && score > fallback.score) {
                fallback = {behind, -1, ahead, gap, score, nullptr};
            }
        }
        for (uint32_t p = 1; fallback.racer < 0 && p <= kPlayerCount; ++p) {
            const int32_t r = atPosition[p];
            if (r >= 0 && r != g_tvShot.racer && racing[r]) {
                fallback = {r, -1, -1, 0.0f, 0.1f, nullptr};
            }
        }
        for (uint32_t pass = 0; pass < 2 && fallback.racer < 0; ++pass) {
            for (uint32_t p = 1; fallback.racer < 0 && p <= kPlayerCount; ++p) {
                const int32_t r = atPosition[p];
                if (r >= 0 && r != g_tvShot.racer && (pass == 1 || r != g_tvLeftRacer)) {
                    fallback = {r, -1, -1, 0.0f, 0.05f, nullptr};
                }
            }
        }
    }
    // The item moment, while it lasts.
    TvShot itemShot;
    if (g_tvItem.racer >= 0 && step < g_tvItem.until && g_tvItem.racer < static_cast<int32_t>(kPlayerCount)) {
        itemShot = {g_tvItem.racer, human[g_tvItem.racer] ? g_tvItem.racer : g_tvItem.rival, g_tvItem.rival, 0.0f,
                    g_tvItem.score, g_tvItem.title, kTierMoment, g_tvItem.until};
    }
    const uint32_t maxShot = closing ? kClosingMaxShot : kTvMaxShot;
    const uint32_t minShot = act == 1 ? kAct1MinShot : closing ? kClosingMinShot : kTvMinShot;
    if (packShot.racer >= 0 && packShot.score > best.score) {
        best = packShot;
    }

    // The pass of this step, as a candidate.
    if (eventRacer >= 0 && std::strcmp(eventTitle, "OVERTAKE") == 0 && duel(eventRacer, eventRival)) {
        eventTitle = "DUEL"; // a pass between two humans who keep trading places is their duel
    }
    // The two karts on screen swapped: no cut (the shot already shows it), just the caption's word.
    const bool sameFight = eventRacer >= 0 && eventRacer == g_tvShot.rival && eventRival == g_tvShot.racer;
    if (sameFight) {
        g_tvTitleHint = eventTitle;
        g_tvTitleHintRacer = g_tvShot.racer;
    }
    TvShot passShot;
    uint32_t passMinAge = kEventMinShot;
    if (eventRacer >= 0 && !sameFight && eventRacer != g_tvShot.racer) {
        const bool newLeader = std::strcmp(eventTitle, "NEW LEADER") == 0;
        const bool important = std::strcmp(eventTitle, "OVERTAKE") != 0 || (human[eventRacer] && human[eventRival]);
        passMinAge = important ? kEventMinShot : kEventMinShotCpu;
        if (!closing || newLeader) {
            passShot = {eventRacer, human[eventRacer] ? eventRacer : eventRival, eventRival, 0.0f, newLeader ? 99.0f : important ? 6.0f : 4.0f,
                        eventTitle, newLeader ? kTierMust : kTierMoment, step + kMomentHold};
        }
    }

    // ---- Arbitration ----
    // The current shot's standing: its tier until its moment ends (then a story shot), and its score now (the
    // best candidate on the same kart; an item moment on it holds while the item lasts).
    if (itemShot.racer >= 0 && itemShot.racer == g_tvShot.racer) {
        current = itemShot;
    }
    const bool momentLive = g_tvShot.until == 0 || step < g_tvShot.until;
    const uint8_t curTier = g_tvShot.tier >= kTierMoment && !momentLive ? kTierStory : g_tvShot.tier;
    // (A shot with no candidate on its kart any more, e.g. a fallback shot of a finished kart, keeps its own score.)
    const float curScore = std::max(current.racer >= 0 ? current.score : g_tvShot.score, curTier >= kTierMoment ? g_tvShot.score : -1.0f);
    // A story or filler challenger needs the min shot and a margin over the current score that shrinks as the
    // shot ages: the director commits to a choice, and is more and more open to change.
    const float t = age <= minShot ? 0.0f
                    : std::min(1.0f, static_cast<float>(age - minShot) / static_cast<float>(maxShot > minShot ? maxShot - minShot : 1));
    const float margin = kCommitStart + (kCommitEnd - kCommitStart) * t;
    const bool coolingDown = [&](int32_t r) { return r == g_tvLeftRacer && step - g_tvLeftAt < kReturnCooldown; }(best.racer);
    // A moment (or must-show) challenger: the item moment or this step's pass, the higher scoring.
    TvShot moment = itemShot.racer >= 0 && itemShot.racer != g_tvShot.racer ? itemShot : TvShot{};
    uint32_t momentMinAge = kEventMinShot;
    if (passShot.racer >= 0 && (passShot.tier > moment.tier || passShot.score > moment.score || moment.racer < 0)) {
        moment = passShot;
        momentMinAge = passMinAge;
    }
    if (moment.racer >= 0 && closing && moment.tier < kTierMust && !(moment.story == itemShot.story && pos[moment.racer] <= 2)) {
        moment = TvShot{}; // the closing stretch: only a new leader, or an item at the front
    }
    const bool momentWins =
        moment.racer >= 0 &&
        (moment.tier > curTier ? age >= (moment.tier == kTierMust ? 60u : momentMinAge)
                               : moment.tier == curTier && age >= kMomentOverrideAge && moment.score >= curScore * kMomentOverride);

    TvShot next;
    if (shellShot.racer >= 0) {
        // The blue shell is must-show and beats everything; a new kart nearest to it is a new shot.
        if (shellShot.racer != g_tvShot.racer || g_tvShot.story == nullptr || std::strcmp(g_tvShot.story, "BLUE SHELL") != 0) {
            next = shellShot;
            next.tier = kTierMust;
        } else {
            g_tvShot.rival = shellShot.rival; // same kart near the shell: keep the shot as it is
            return true;
        }
    } else if (g_tvShot.racer < 0) {
        next = best.racer >= 0 ? best : fallback;
    } else if (g_tvFinalLapPending && age >= 60 && atPosition[1] >= 0) {
        g_tvFinalLapPending = false;
        // The final lap begins: the leader, captioned FINAL LAP.
        next = {atPosition[1], atPosition[1], -1, 0.0f, 99.0f, "FINAL LAP", kTierMust, step + kMomentHold};
    } else if (momentWins) {
        next = moment;
    } else if (age >= maxShot) {
        // Never hold one shot for good: the best other shot, else the fallback ladder (the other humans finished
        // or idle, or the race stalled).
        next = other.racer >= 0 && (fallback.racer < 0 || other.score >= fallback.score) ? other : fallback;
    } else if (curTier <= kTierStory && age >= minShot && best.racer >= 0 && best.racer != g_tvShot.racer && !coolingDown &&
               best.score > curScore + margin) {
        next = best;
    }
    if (next.racer < 0) {
        if (current.racer >= 0) {
            const TvShot held = g_tvShot;
            g_tvShot = current; // same kart; its fight partner may have changed
            if (momentLive && held.tier >= kTierMoment) {
                g_tvShot.tier = held.tier; // a moment stays a moment until it ends
                g_tvShot.until = held.until;
                g_tvShot.story = held.story;
                g_tvShot.score = std::max(current.score, held.score);
            }
        }
        return true;
    }
    if (g_tvShot.racer >= 0 && g_tvShot.racer != next.racer) {
        g_tvLeftRacer = g_tvShot.racer;
        g_tvLeftAt = step;
    }
    g_tvShot = next;
    g_tvShotStart = step;
    g_tvCaptionRival = next.rival; // for the lower third (UpdateTvBoard)
    g_tvTitleHint = next.story;
    g_tvTitleHintRacer = next.racer;
    if (next.story != nullptr && std::strcmp(next.story, "COMEBACK") == 0) {
        RecordTvEvent(kTvComeback, next.racer, -1);
    } else if (next.story != nullptr && std::strcmp(next.story, "DUEL") == 0) {
        RecordTvEvent(kTvDuel, next.racer, next.rival);
    }
    if (next.story != nullptr && std::strcmp(next.story, "THE PACK") == 0) {
        g_tvLastPack = step;
    }
    WriteTvRacer(cameras, static_cast<uint32_t>(next.racer));
    static uint32_t s_logged = 0;
    static const uint32_t s_logLimit = std::getenv("MKW_RACE_TRACE") != nullptr ? 100000u : 80u;
    if (s_logged < s_logLimit) {
        ++s_logged;
        uint32_t playerNumber = 0;
        for (uint32_t i = 0; i < players; ++i) {
            if (Memory::Read8(scenario + kHudPlayerIds + i) == static_cast<uint32_t>(next.human)) {
                playerNumber = i + 1;
            }
        }
        if (next.story != nullptr) {
            RT_LOGF("eight-view", "TV director (%.1f s): %s, racer %d with racer %d, player %u, score %.2f%c", step / 60.0f,
                    next.story, next.racer + 1, next.rival + 1, playerNumber, next.score, 10);
        } else if (next.rival >= 0) {
            RT_LOGF("eight-view", "TV director (%.1f s): racer %d, fight for P%u with racer %d (gap %.3f lap), player %u, score %.2f%c",
                    step / 60.0f, next.racer + 1, static_cast<unsigned>(Memory::Read8(Memory::Read32(array + next.rival * 4) + kInfoPosition)),
                    next.rival + 1, next.gap, playerNumber, next.score, 10);
        } else if (next.human < 0 && next.racer >= 0) {
            RT_LOGF("eight-view", "TV director (%.1f s): fallback, racer %d (no human shot left), score %.2f%c", step / 60.0f,
                    next.racer + 1, next.score, 10);
        } else {
            RT_LOGF("eight-view", "TV director (%.1f s): player %u (racer %d), airtime, score %.2f%c", step / 60.0f,
                    playerNumber, next.racer + 1, next.score, 10);
        }
    }
    return true;
}

void RotateTvCamera() {
    if (g_tvFirst >= g_state.screens || !g_state.assigned) {
        return;
    }
    const uint32_t scenario = RaceScenario();
    const uint32_t mgr = Memory::Read32(kRaceCameraMgrPtr);
    const uint32_t cameras = IsGuestPointer(mgr) ? Memory::Read32(mgr + kCameraArray) : 0;
    const uint32_t players = HudSlots();
    if (scenario == 0 || !IsGuestPointer(cameras) || players == 0) {
        return;
    }
    if (TvDirectorOn()) {
        if (g_tvSteps == 0) {
            g_tvRaceStep = 0;
            g_tvShotStart = 0;
            g_tvShot = TvShot{};
            g_tvLastSeen.fill(0);
            g_tvTitleHint = nullptr;
            g_tvTitleHintRacer = -1;
            g_tvPrevPosition = {};
            g_tvPosHistory = {};
            g_tvHistoryCount = 0;
            g_tvSwaps.clear();
            g_tvEvents.clear();
            g_replay = {};
            g_tvWorstPos = {};
            g_tvLastLeader = -1;
            g_blueShellOn = false;
            g_blueShellFollow = -1;
            g_blueShellAfterUntil = 0;
            g_tvLastPack = 0;
            g_tvAct = 0;
            g_tvItem = {};
            g_tvItemId = {};
            g_tvItemCount = {};
            g_tvLightningAt = 0;
            g_tvCompHistory = {};
            g_tvCompCount = 0;
            g_tvLeftRacer = -1;
            g_tvLeftAt = 0;
            g_tvFinalLapPending = false;
        }
        if (g_tvSteps == 0 || !DirectTvCamera(scenario, cameras, players)) {
            // Before the race stage: player 1, as the game's rotation starts.
            WriteTvRacer(cameras, Memory::Read8(scenario + kHudPlayerIds));
        }
        ++g_tvSteps;
        return;
    }
    const bool start = g_tvSteps == 0;
    if (!start && g_tvSteps % kTvSwitchSteps != 0) {
        ++g_tvSteps;
        return;
    }
    if (!start) {
        g_tvPlayer = (g_tvPlayer + 1) % players;
    }
    ++g_tvSteps;
    const uint8_t racer = Memory::Read8(scenario + kHudPlayerIds + g_tvPlayer);
    for (uint32_t screen = g_tvFirst; screen < g_state.screens; ++screen) {
        const uint32_t camera = Memory::Read32(cameras + screen * 4);
        if (IsGuestPointer(camera) && racer < kPlayerCount) {
            Memory::Write8(camera + kRaceCameraPlayer, racer);
        }
    }
    static uint32_t s_logged = 0;
    if (s_logged < 6) {
        ++s_logged;
        RT_LOGF("eight-view", "six-screen: TV screen now follows player %u (racer %u)%c", g_tvPlayer + 1, racer + 1, 10);
    }
}

// ---- TV timing tower and lower third (docs/8-player/22, idea 5) ----------------------------------
// Read-only: a snapshot of the standings for settings_overlay.cpp to draw over the TV cell.
std::mutex g_tvBoardMutex;
EightViewTvBoard g_tvBoard;
bool g_tvBoardValid = false;
std::array<float, kPlayerCount> g_tvSpeed{};          // laps per step, smoothed
std::array<float, kPlayerCount> g_tvPrevCompletion{};
int32_t g_tvBoardRacer = -1;                          // the racer the caption was made for
int32_t g_tvShotRival = -1;                           // its fight partner, -1 for a solo shot
uint32_t g_tvCaptionSteps = 0;
char g_tvTitle[48] = {};
char g_tvSubtitle[64] = {};
uint8_t g_tvCaptionPlayer = 0;
constexpr uint32_t kSettingsLapCount = 0xB48 + 0x25; // u8 settings.lapCount [I] (community layout;
                                                     // hudPlayerIds +0x1C and cupId +0x20 match it)
constexpr uint32_t kInfoLap = 0x24;                  // s16, 1 on the first lap (see kInfoCompletion)

const char* CharacterCode(uint32_t id) {
    static constexpr const char* kCodes[24] = {"MAR", "BPC", "WAL", "BOW", "BDS", "DRY", "BMA", "LUI",
                                               "TOA", "DK",  "YOS", "WAR", "BLU", "TTE", "KOO", "DAI",
                                               "PEA", "BIR", "DID", "KBO", "BJR", "DBW", "FUN", "ROS"};
    return id < 24 ? kCodes[id] : (id < 48 ? "MII" : "---");
}

const char* Ordinal(uint32_t n) {
    static constexpr const char* kOrdinals[13] = {"", "1ST", "2ND", "3RD", "4TH", "5TH", "6TH",
                                                  "7TH", "8TH", "9TH", "10TH", "11TH", "12TH"};
    return n <= 12 ? kOrdinals[n] : "";
}

void ClearTvBoard() {
    std::lock_guard<std::mutex> lock(g_tvBoardMutex);
    g_tvBoardValid = false;
    g_tvBoardRacer = -1;
    g_tvShotRival = -1;
    g_tvCaptionRival = -1;
    g_tvSpeed.fill(0.0f);
    g_tvPrevCompletion.fill(0.0f);
}


// The story of the race, told by the TV cell when the race is over: a few cards in the caption's style, each
// a title over the player it is about (their results row): lead changes, the biggest comeback, the most
// passes, the blue shells, the most falls, and the winner last. Built from the event log once, at the finish.
// Titles are at most 10 characters: the game's text drawing for this layout's pane stops there (its own
// limit, sized for "LIVE"; neither the nw4r text buffer nor the box width is it, checked Dec 2, 2026).
struct StoryItem {
    char text[32];
    int32_t racer;
};
std::vector<StoryItem> g_storyItems;
bool g_storyBuilt = false;
uint32_t g_storySteps = 0;
uint32_t g_storyShown = 0xFFFFFFFFu;
constexpr uint32_t kStoryCardSteps = 120; // 2 s a card: the race HUD stays only ~4 s after the finish
constexpr size_t kStoryCards = 3;

bool RunStoryCard(CpuContext* ctx, uint32_t stage, const EightViewTvBoard& board,
                  const std::array<int32_t, kPlayerCount>& rowOf) {
    if (stage < 4 || !EightViewNativeCaption()) {
        g_storyBuilt = false;
        g_storyItems.clear();
        g_storySteps = 0;
        g_storyShown = 0xFFFFFFFFu;
        return false;
    }
    const auto human = [&](int32_t r) {
        return r >= 0 && r < static_cast<int32_t>(kPlayerCount) && rowOf[r] >= 0 && board.row[rowOf[r]].player != 0;
    };
    const auto place = [&](int32_t r) { return r >= 0 && rowOf[r] >= 0 ? board.row[rowOf[r]].position : 0u; };
    if (!g_storyBuilt) {
        g_storyBuilt = true;
        std::array<uint32_t, kPlayerCount> passes{}, falls{}, hits{};
        uint32_t leadChanges = 0, blueShells = 0;
        for (const TvEvent& e : g_tvEvents) {
            if (e.type == kTvLeadChange) {
                ++leadChanges;
            } else if (e.type == kTvBlueShell) {
                ++blueShells;
            } else if (e.a >= 0 && e.a < static_cast<int32_t>(kPlayerCount)) {
                passes[e.a] += e.type == kTvPass ? 1u : 0u;
                falls[e.a] += e.type == kTvFall ? 1u : 0u;
                hits[e.a] += e.type == kTvBlueShellHit ? 1u : 0u;
            }
        }
        const auto add = [&](const char* text, int32_t racer) {
            StoryItem item{};
            std::snprintf(item.text, sizeof(item.text), "%s", text);
            item.racer = racer;
            g_storyItems.push_back(item);
        };
        const auto bestHuman = [&](const std::function<int32_t(int32_t)>& value, int32_t atLeast) {
            int32_t best = -1, bestValue = atLeast - 1;
            for (int32_t r = 0; r < static_cast<int32_t>(kPlayerCount); ++r) {
                if (human(r) && value(r) > bestValue) {
                    bestValue = value(r);
                    best = r;
                }
            }
            return best;
        };
        char text[32];
        const int32_t comeback = bestHuman([&](int32_t r) {
            return g_tvWorstPos[r] != 0 && place(r) != 0 ? static_cast<int32_t>(g_tvWorstPos[r]) - static_cast<int32_t>(place(r)) : 0;
        }, 3);
        if (comeback >= 0) {
            add("COMEBACK", comeback);
        }
        const int32_t passer = bestHuman([&](int32_t r) { return static_cast<int32_t>(passes[r]); }, 3);
        if (passer >= 0) {
            add("TOP PASSER", passer);
        }
        if (blueShells > 0) {
            std::snprintf(text, sizeof(text), "SHELLS x%u", blueShells);
            add(text, bestHuman([&](int32_t r) { return static_cast<int32_t>(hits[r]); }, 1));
        }
        if (leadChanges > 1) {
            std::snprintf(text, sizeof(text), "LEADS x%u", leadChanges);
            add(text, -1);
        }
        const int32_t faller = bestHuman([&](int32_t r) { return static_cast<int32_t>(falls[r]); }, 2);
        if (faller >= 0) {
            add("MOST FALLS", faller);
        }
        if (g_storyItems.size() > kStoryCards) {
            g_storyItems.resize(kStoryCards);
        }
        for (const StoryItem& item : g_storyItems) {
            if (item.racer >= 0) {
                RT_LOGF("eight-view", "TV story: %s, racer %d%c", item.text, item.racer + 1, 10);
            } else {
                RT_LOGF("eight-view", "TV story: %s%c", item.text, 10);
            }
        }
        RT_LOGF("eight-view", "TV story: %zu events logged%c", g_tvEvents.size(), 10);
    }
    if (g_storyItems.empty()) {
        return false;
    }
    // One card at a time; the last one stays.
    const uint32_t index = std::min<uint32_t>(g_storySteps / kStoryCardSteps, static_cast<uint32_t>(g_storyItems.size()) - 1);
    const bool last = index + 1 == g_storyItems.size();
    const uint32_t local = last && g_storySteps >= index * kStoryCardSteps + 100 ? 100 : g_storySteps - index * kStoryCardSteps;
    ++g_storySteps;
    const StoryItem& item = g_storyItems[index];
    if (index != g_storyShown) {
        g_storyShown = index;
        SetCaptionTitleMessage(ctx, EightViewDynamicMessage(0, 1337, item.text));
    }
    g_captionSlide = local;
    FillCaption(ctx, item.racer, place(item.racer), -1, 0, kCaptionTitleKeep, true);
    return true;
}

// Which events earn a replay: a blue shell landing on a player, a player taking the lead, a player falling.
bool IsHumanRacer(int32_t racer) {
    const uint32_t scenario = RaceScenario();
    if (scenario == 0 || racer < 0 || racer >= static_cast<int32_t>(kPlayerCount)) {
        return false;
    }
    for (uint32_t i = 0; i < HudSlots(); ++i) {
        if (Memory::Read8(scenario + kHudPlayerIds + i) == static_cast<uint32_t>(racer)) {
            return true;
        }
    }
    return false;
}
void MaybeScheduleReplay(uint32_t type, int32_t a, int32_t b, uint32_t step) {
    if (!ReplaySwitch() || g_replay.pending || (g_replay.endedAt != 0 && step < g_replay.endedAt + kReplayCooldown) ||
        TowerReplayScreen() == 0) {
        return;
    }
    int32_t racer = -1;
    if (type == kTvBlueShellHit && IsHumanRacer(a)) {
        racer = a;
    } else if (type == kTvLeadChange && (IsHumanRacer(a) || IsHumanRacer(b))) {
        racer = IsHumanRacer(a) ? a : b;
    } else if (type == kTvFall && IsHumanRacer(a)) {
        racer = a;
    }
    if (racer < 0) {
        return;
    }
    // A replay shows what live coverage missed: none when the TV was already on that player (e.g. the blue
    // shell it chased up the field, which played out live; user, Dec 2, 2026).
    if (g_tvShot.racer == racer || g_tvShot.rival == racer) {
        RT_LOGF("eight-view", "TV replay: none for racer %d, the TV showed it live%c", racer + 1, 10);
        return;
    }
    // Only from a ring that holds the whole replay (recorded since before the replay's first frame).
    int32_t slot = -1;
    for (uint32_t i = 0; i < kHotSlots; ++i) {
        if (g_hot[i].racer == racer && g_hot[i].count > 0 && g_hot[i].since + kReplayBefore <= step) {
            slot = static_cast<int32_t>(i);
        }
    }
    if (slot < 0) {
        RT_LOGF("eight-view", "TV replay: none for racer %d, not recorded%c", racer + 1, 10);
        return;
    }
    g_replay.pending = true;
    g_replay.moment = step;
    g_replay.racer = racer;
    g_replay.slot = slot;
    RT_LOGF("eight-view", "TV replay: scheduled for racer %d (event %u) at %.1f s, ring %d%c", racer + 1, type,
            step / 60.0f, slot, 10);
}

// Keeps up to kHotSlots players recorded: the riskiest players with a screen of their own; a hot player
// stays at least kHotHold steps, and the ring a pending replay plays from is never reassigned.
void UpdateHotRings(const std::array<float, kPlayerCount>& risk, const std::array<bool, kPlayerCount>& human,
                    uint32_t step) {
    const uint32_t scenario = RaceScenario();
    const auto hasScreen = [&](int32_t r) {
        if (scenario == 0 || r < 0) {
            return false;
        }
        const int8_t own = static_cast<int8_t>(Memory::Read8(PlayerEntry(scenario, static_cast<uint32_t>(r)) + kPlayerScreen));
        return own >= 0 && static_cast<uint32_t>(own) < g_state.screens && !IsTvScreen(static_cast<uint32_t>(own));
    };
    for (uint32_t i = 0; i < kHotSlots; ++i) {
        HotRing& ring = g_hot[i];
        const bool locked = g_replay.pending && g_replay.slot == static_cast<int32_t>(i);
        if (ring.racer >= 0 && !locked && step - ring.since >= kHotHold && risk[ring.racer] <= 0.0f) {
            ring = HotRing{};
        }
    }
    for (uint32_t i = 0; i < g_ringSlots; ++i) {
        if (g_hot[i].racer >= 0) {
            continue;
        }
        int32_t best = -1;
        for (int32_t r = 0; r < static_cast<int32_t>(kPlayerCount); ++r) {
            bool taken = false;
            for (const HotRing& other : g_hot) {
                taken = taken || other.racer == r;
            }
            if (!taken && human[r] && risk[r] > 0.0f && hasScreen(r) && (best < 0 || risk[r] > risk[best])) {
                best = r;
            }
        }
        if (best >= 0) {
            g_hot[i] = HotRing{};
            g_hot[i].racer = best;
            g_hot[i].since = step;
        }
    }
}

// The ring memory: each slot is a copy's full GX size, so no two copies overlap (with only an address apart,
// aurora treated the copies as writes into each other's memory and the replay was full of speckles; user
// test, Dec 2, 2026). Two players' rings, or one when the heap is short.
void AllocateRings(CpuContext* ctx) {
    if (!ReplaySwitch() || g_ringBlock != 0 || g_efbFrame[2] <= 0.0f || g_towerBase == 0) {
        return;
    }
    const uint32_t w = static_cast<uint32_t>(g_efbFrame[2] / static_cast<float>(GridColumns())) & ~1u;
    const uint32_t h = static_cast<uint32_t>(g_efbFrame[3] / 2.0f) & ~1u;
    g_ringStride = (((w + 3) / 4) * ((h + 3) / 4) * 64 + 31) & ~31u;
    const CpuContext saved = *ctx;
    for (uint32_t slots = kHotSlots; slots >= 1 && g_ringBlock == 0; --slots) {
        ctx->gpr[3] = slots * kRingFrames * g_ringStride;
        MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
        if (IsGuestPointer(ctx->gpr[3])) {
            g_ringBlock = ctx->gpr[3];
            g_ringSlots = slots;
        }
    }
    *ctx = saved;
    RT_LOGF("eight-view", "TV replay: ring memory %s (%u player%s x %u copies of %ux%u, %u KB)%c",
            g_ringBlock != 0 ? "allocated" : "not available", g_ringSlots, g_ringSlots == 1 ? "" : "s", kRingFrames, w, h,
            g_ringSlots * kRingFrames * g_ringStride / 1024, 10);
}

// Runs a scheduled replay; true while it is on screen (the caller then shows the REPLAY caption). The
// replay screen control (TowerReplayScreen) shows the ring slot of the moment being replayed.
bool RunReplay(uint32_t stage) {
    const uint32_t screenCtrl = TowerReplayScreen();
    const auto hideScreen = [&] {
        if (screenCtrl != 0) {
            Memory::Write8(screenCtrl + 0x80, 1);
        }
    };
    if (!ReplaySwitch() || g_tvFirst >= g_state.screens || stage < 2 || stage >= 4) {
        if (stage >= 4 || stage < 1) {
            g_replay = {};
            g_hot = {};
        }
        hideScreen();
        return false;
    }
    if (!g_replay.pending || screenCtrl == 0) {
        hideScreen();
        return false;
    }
    const uint32_t now = g_tvRaceStep;
    if (now < g_replay.moment + kReplayDelay) {
        hideScreen();
        return false;
    }
    const uint32_t k = now - (g_replay.moment + kReplayDelay);
    const HotRing& ring = g_hot[static_cast<uint32_t>(g_replay.slot)];
    if (k >= kReplayLength || ring.racer != g_replay.racer) {
        hideScreen();
        g_replay.pending = false;
        g_replay.endedAt = now;
        return false;
    }
    // The newest copy taken at or before the moment shown (real speed: shown = moment - before + k).
    const uint32_t shown = g_replay.moment - kReplayBefore + k;
    int32_t pick = -1;
    for (uint32_t back = 0; back < ring.count; ++back) {
        const uint32_t i = (ring.head + kRingFrames - 1 - back) % kRingFrames;
        if (ring.step[i] <= shown) {
            pick = static_cast<int32_t>(i);
            break;
        }
    }
    if (pick < 0 || ring.w == 0) {
        hideScreen();
        return true; // keep the caption; nothing older is held
    }
    // Point the screen's picture at that copy: nw4r::lyt::TexMap (Material +64): +0 image, +8/+10 width/
    // height, +24 bits (format in the top 4 bits; GX_TF_RGBA8 = 6, no mipmap).
    const uint32_t root = Memory::Read32(screenCtrl + kCtrlRootPane);
    const uint32_t row = root != 0 ? FindChildPane(root, "ranking_null") : 0;
    const uint32_t iconNull = row != 0 ? FindChildPane(row, "chara_icon_null") : 0;
    const uint32_t icon = iconNull != 0 ? FindChildPane(iconNull, "chara_icon") : 0;
    const uint32_t material = icon != 0 ? Memory::Read32(icon + kPaneMaterial) : 0;
    const uint32_t texMap = IsGuestPointer(material) ? Memory::Read32(material + 64) : 0;
    if (!IsGuestPointer(texMap)) {
        hideScreen();
        return true;
    }
    Memory::Write32(texMap + 0, g_ringBlock + (static_cast<uint32_t>(g_replay.slot) * kRingFrames + static_cast<uint32_t>(pick)) * g_ringStride);
    Memory::Write16(texMap + 8, static_cast<uint16_t>(ring.w));
    Memory::Write16(texMap + 10, static_cast<uint16_t>(ring.h));
    Memory::Write32(texMap + 24, (Memory::Read32(texMap + 24) & 0x07FFFFFFu) | (6u << 28));
    Memory::Write8(screenCtrl + 0x80, 0);
    g_captionSlide = k;
    return true;
}

void UpdateTvBoard(CpuContext* ctx) {
    const uint32_t scenario = RaceScenario();
    const uint32_t raceinfo = Memory::Read32(MKW_GADDR(809BD730));
    const uint32_t stage = IsGuestPointer(raceinfo) ? Memory::Read32(raceinfo + 0x28) : 0;
    const uint32_t array = IsGuestPointer(raceinfo) ? Memory::Read32(raceinfo + 0xC) : 0;
    const uint32_t mgr = Memory::Read32(kRaceCameraMgrPtr);
    const uint32_t cameras = IsGuestPointer(mgr) ? Memory::Read32(mgr + kCameraArray) : 0;
    const uint32_t players = HudSlots();
    if (g_tvFirst >= g_state.screens || !g_state.assigned || scenario == 0 || !IsGuestPointer(array) ||
        !IsGuestPointer(cameras) || players == 0 || stage < 1) {
        RunReplay(0); // no race on: stop capturing, free the replay buffer
        std::lock_guard<std::mutex> lock(g_tvBoardMutex);
        g_tvBoardValid = false;
        return;
    }
    EightViewTvBoard board;
    const uint32_t tv = g_tvFirst;
    const float cols = static_cast<float>(GridColumns());
    board.cellX = static_cast<float>(GridColumn(tv)) / cols;
    board.cellY = static_cast<float>(GridRow(tv)) * 0.5f;
    board.cellW = 1.0f / cols;
    board.cellH = 0.5f;
    board.stage = stage;
    const uint32_t camera = Memory::Read32(cameras + tv * 4);
    const int32_t tvRacer = IsGuestPointer(camera) ? static_cast<int8_t>(Memory::Read8(camera + kRaceCameraPlayer)) : -1;

    const auto playerOf = [&](uint32_t racer) -> uint8_t {
        for (uint32_t i = 0; i < players; ++i) {
            if (Memory::Read8(scenario + kHudPlayerIds + i) == racer) {
                return static_cast<uint8_t>(i + 1);
            }
        }
        return 0;
    };
    struct Entry {
        uint32_t racer;
        uint8_t position;
        float completion;
        bool finished;
        uint32_t lap;
    };
    std::array<Entry, kPlayerCount> entries{};
    std::array<int32_t, kPlayerCount> rowOf;
    rowOf.fill(-1);
    uint32_t count = 0;
    for (uint32_t r = 0; r < kPlayerCount; ++r) {
        const uint32_t info = Memory::Read32(array + r * 4);
        if (!IsGuestPointer(info) || Memory::Read32(PlayerEntry(scenario, r) + kPlayerType) == kTypeNone) {
            continue;
        }
        const uint8_t position = Memory::Read8(info + kInfoPosition);
        const float completion = Memory::ReadFloat32(info + kInfoCompletion);
        if (position == 0 || position > kPlayerCount || !std::isfinite(completion)) {
            continue;
        }
        const bool finished = (Memory::Read32(info + kInfoFlags) & 0x2u) != 0;
        if (stage == 2 && !finished) {
            const float delta = completion - g_tvPrevCompletion[r];
            if (delta >= 0.0f && delta < 0.01f) {
                g_tvSpeed[r] = g_tvSpeed[r] == 0.0f ? delta : g_tvSpeed[r] * 0.97f + delta * 0.03f;
            }
        }
        g_tvPrevCompletion[r] = completion;
        const int16_t lap = static_cast<int16_t>(Memory::Read16(info + kInfoLap));
        entries[count++] = {r, position, completion, finished, lap > 0 ? static_cast<uint32_t>(lap) : 0u};
    }
    std::sort(entries.begin(), entries.begin() + count,
              [](const Entry& a, const Entry& b) { return a.position < b.position; });
    std::array<int32_t, kPlayerCount> racerAt;
    racerAt.fill(-1);
    for (uint32_t i = 0; i < count; ++i) {
        racerAt[i] = static_cast<int32_t>(entries[i].racer);
    }
    FillTower(ctx, racerAt.data(), count, stage >= 1);
    board.nativeTower = EightViewNativeTower();
    board.nativeLive = EightViewNativeLive();
    const uint8_t lapCount = Memory::Read8(scenario + kSettingsLapCount);
    board.laps = lapCount >= 1 && lapCount <= 99 ? lapCount : 0;
    board.rows = count;
    for (uint32_t i = 0; i < count; ++i) {
        const Entry& e = entries[i];
        EightViewTvBoardRow& row = board.row[i];
        rowOf[e.racer] = static_cast<int32_t>(i);
        row.position = e.position;
        row.player = playerOf(e.racer);
        std::snprintf(row.character, sizeof(row.character), "%s",
                      CharacterCode(Memory::Read32(PlayerEntry(scenario, e.racer) + 0xC)));
        row.finished = e.finished;
        row.onTv = static_cast<int32_t>(e.racer) == tvRacer;
        if (i == 0) {
            board.lap = board.laps != 0 ? std::min(e.lap, board.laps) : e.lap;
            continue;
        }
        const float gap = entries[i - 1].completion - e.completion;
        if (gap >= 1.0f) {
            row.lapsBehind = static_cast<uint8_t>(std::min(gap, 99.0f));
        } else if (gap >= 0.0f && g_tvSpeed[e.racer] > 1e-6f) {
            row.interval = std::min(gap / g_tvSpeed[e.racer] / 60.0f, 99.9f);
        }
    }

    // Lower third: a new caption whenever the TV screen's racer changes; its text follows the race
    // (positions, gap) while it is shown.
    if (tvRacer != g_tvBoardRacer && tvRacer >= 0 && tvRacer < static_cast<int32_t>(kPlayerCount) && rowOf[tvRacer] >= 0) {
        g_tvBoardRacer = tvRacer;
        g_tvCaptionSteps = 0;
        g_tvShotRival = g_tvCaptionRival;
        g_tvCaptionRival = -1;
    } else if (stage == 2 || stage == 4) {
        g_tvCaptionSteps = std::min(g_tvCaptionSteps + 1, 0x7FFFFFFFu);
    }
    if (g_tvBoardRacer >= 0 && g_tvBoardRacer < static_cast<int32_t>(kPlayerCount) && rowOf[g_tvBoardRacer] >= 0) {
        const int32_t shown = g_tvBoardRacer;
        const auto label = [&](int32_t racer, char* out, size_t size) {
            const EightViewTvBoardRow& row = board.row[rowOf[racer]];
            if (row.player != 0) {
                std::snprintf(out, size, "P%u %s", row.player, row.character);
            } else {
                std::snprintf(out, size, "%s", row.character);
            }
        };
        char me[16], them[16];
        label(shown, me, sizeof(me));
        const EightViewTvBoardRow& mine = board.row[rowOf[shown]];
        const int32_t rival = g_tvShotRival;
        if (rival >= 0 && rival < static_cast<int32_t>(kPlayerCount) && rowOf[rival] >= 0) {
            const EightViewTvBoardRow& theirs = board.row[rowOf[rival]];
            label(rival, them, sizeof(them));
            const bool behind = mine.position > theirs.position;
            std::snprintf(g_tvTitle, sizeof(g_tvTitle), "BATTLE FOR %s", Ordinal(std::min(mine.position, theirs.position)));
            const float gap = behind ? mine.interval : theirs.interval;
            const char* verb = behind ? "CHASING" : "AHEAD OF";
            if (gap >= 0.0f) {
                std::snprintf(g_tvSubtitle, sizeof(g_tvSubtitle), "%s %s %s  %.1fs", me, verb, them, gap);
            } else {
                std::snprintf(g_tvSubtitle, sizeof(g_tvSubtitle), "%s %s %s", me, verb, them);
            }
            g_tvCaptionPlayer = mine.player != 0 ? mine.player : theirs.player;
        } else {
            std::snprintf(g_tvTitle, sizeof(g_tvTitle), "%s", me);
            const bool finalLap = board.laps != 0 && entries[rowOf[shown]].lap == board.laps;
            std::snprintf(g_tvSubtitle, sizeof(g_tvSubtitle), "%s%s%s", mine.position == 1 ? "LEADING" : "RUNNING ",
                          mine.position == 1 ? "" : Ordinal(mine.position), finalLap ? "  -  FINAL LAP" : "");
            g_tvCaptionPlayer = mine.player;
        }
    }
    // The game-made lower third (FillCaption): the karts in the shot, ahead first, under a title.
    {
        int32_t a = -1, b = -1;
        uint32_t posA = 0, posB = 0;
        const char* title = nullptr;
        const int32_t shown = g_tvBoardRacer;
        if (shown >= 0 && shown < static_cast<int32_t>(kPlayerCount) && rowOf[shown] >= 0) {
            const EightViewTvBoardRow& mine = board.row[rowOf[shown]];
            const int32_t rival = g_tvShotRival;
            if (rival >= 0 && rival < static_cast<int32_t>(kPlayerCount) && rowOf[rival] >= 0) {
                const EightViewTvBoardRow& theirs = board.row[rowOf[rival]];
                const bool behind = mine.position > theirs.position;
                a = behind ? rival : shown;
                b = behind ? shown : rival;
                posA = std::min(mine.position, theirs.position);
                posB = std::max(mine.position, theirs.position);
                title = g_tvTitleHint != nullptr && g_tvTitleHintRacer == shown ? g_tvTitleHint : "BATTLE";
            } else {
                a = shown;
                posA = mine.position;
                const bool finalLap = board.laps != 0 && entries[rowOf[shown]].lap == board.laps;
                title = finalLap                                              ? "FINAL LAP"
                        : g_tvTitleHint != nullptr && g_tvTitleHintRacer == shown ? g_tvTitleHint
                        : mine.position == 1                                      ? "LEADER"
                                                                                  : "ON BOARD";
            }
        }
        constexpr uint32_t kCaptionShownSteps = 14 + 270 + 14; // slide in, hold, slide out (as the overlay's)
        // THE PACK is about the group, not a kart: its title alone.
        const bool pack = title != nullptr && std::strcmp(title, "THE PACK") == 0;
        if (pack) {
            a = -1;
            b = -1;
        }
        const bool show = (a >= 0 || pack) && stage >= 2 && g_tvCaptionSteps < kCaptionShownSteps;
        g_captionSlide = g_tvCaptionSteps;
        AllocateRings(ctx);
        if (RunReplay(stage)) {
            if (g_towerLive != 0) {
                Memory::Write8(g_towerLive + 0x80, 1);
            }
            for (uint32_t i = 0; i < kTowerRows; ++i) {
                if (g_towerRows[i] != 0) {
                    Memory::Write8(g_towerRows[i] + 0x80, 1);
                }
            }
            const int32_t r = g_replay.racer;
            const uint32_t place = r >= 0 && rowOf[r] >= 0 ? board.row[rowOf[r]].position : 0u;
            FillCaption(ctx, place != 0 ? r : -1, place, -1, 0, "REPLAY", true);
        } else if (!RunStoryCard(ctx, stage, board, rowOf)) {
            FillCaption(ctx, a, posA, b, posB, title, show);
        }
        // Full tower: grid and countdown, the first 10 s, 6 s from each new lap of the leader, the finish.
        static uint32_t s_leaderLap = 0, s_fullUntil = 0, s_steps = 0;
        s_steps = stage >= 2 ? s_steps + 1 : 0;
        const uint32_t leaderLap = count > 0 ? entries[0].lap : 0;
        if (stage < 2) {
            s_leaderLap = leaderLap;
            s_fullUntil = 600;
        } else if (leaderLap > s_leaderLap) {
            s_leaderLap = leaderLap;
            s_fullUntil = s_steps + 360;
        }
        const bool full = stage < 2 || stage >= 4 || s_steps < s_fullUntil;
        LayoutTower(racerAt.data(), count, stage >= 1, full, a, b);
        board.nativeCaption = EightViewNativeCaption();
    }
    std::snprintf(board.title, sizeof(board.title), "%s", g_tvTitle);
    std::snprintf(board.subtitle, sizeof(board.subtitle), "%s", g_tvSubtitle);
    board.captionPlayer = g_tvCaptionPlayer;
    board.captionSteps = g_tvCaptionSteps;
    std::lock_guard<std::mutex> lock(g_tvBoardMutex);
    g_tvBoard = board;
    g_tvBoardValid = true;
}
} // namespace

// Just before the game's display copy (gx_copy.cpp GX__CopyDisp): the hot players' cells, copied out of
// the finished frame into their rings, 30 times a second.
void EightViewBeforeDisplayCopy() {
    if (!g_state.active || g_ringBlock == 0 || g_efbFrame[2] <= 0.0f || g_tvRaceStep == g_lastCopyStep ||
        (g_lastCopyStep != 0xFFFFFFFFu && g_tvRaceStep - g_lastCopyStep < kCopyEverySteps && g_tvRaceStep > g_lastCopyStep)) {
        return;
    }
    const uint32_t scenario = RaceScenario();
    if (scenario == 0) {
        return;
    }
    g_lastCopyStep = g_tvRaceStep;
    const float cw = g_efbFrame[2] / static_cast<float>(GridColumns());
    const float ch = g_efbFrame[3] / 2.0f;
    for (uint32_t i = 0; i < g_ringSlots; ++i) {
        HotRing& ring = g_hot[i];
        if (ring.racer < 0) {
            continue;
        }
        const int8_t screen = static_cast<int8_t>(Memory::Read8(PlayerEntry(scenario, static_cast<uint32_t>(ring.racer)) + kPlayerScreen));
        if (screen < 0 || static_cast<uint32_t>(screen) >= g_state.screens) {
            continue;
        }
        // EFB copy rectangles are on even coordinates and sizes.
        const uint32_t x = static_cast<uint32_t>(g_efbFrame[0] + GridColumn(static_cast<uint32_t>(screen)) * cw) & ~1u;
        const uint32_t y = static_cast<uint32_t>(g_efbFrame[1] + GridRow(static_cast<uint32_t>(screen)) * ch) & ~1u;
        const uint32_t w = static_cast<uint32_t>(cw) & ~1u;
        const uint32_t h = static_cast<uint32_t>(ch) & ~1u;
        if (w == 0 || h == 0 || ((w + 3) / 4) * ((h + 3) / 4) * 64 > g_ringStride) {
            continue;
        }
        const uint32_t dest = g_ringBlock + (i * kRingFrames + ring.head) * g_ringStride;
        GX__SetTexCopySrc_8016f478(x, y, w, h);
        GX__SetTexCopyDst_8016f4dc(w, h, 6 /* GX_TF_RGBA8 */, 0);
        GX__CopyTex_8016fd74(dest, 0);
        ring.w = w;
        ring.h = h;
        ring.step[ring.head] = g_tvRaceStep;
        ring.head = (ring.head + 1) % kRingFrames;
        ring.count = std::min(ring.count + 1, kRingFrames);
    }
}

void EightViewTvEvent(uint32_t type, int32_t a, int32_t b) {
    if (g_state.active && g_tvFirst < g_state.screens) {
        RecordTvEvent(type, a, b);
    }
}

bool EightViewGetTvBoard(EightViewTvBoard& out) {
    std::lock_guard<std::mutex> lock(g_tvBoardMutex);
    if (!g_tvBoardValid || !g_state.active) {
        return false;
    }
    out = g_tvBoard;
    return true;
}

// Once per race logic step, after RaceScene::OnCalc (called from split_screen_experiment.cpp's
// OnCalc hook): the per-step work of this file, in this order.
void EightViewRaceTick(CpuContext* ctx) {
    if (!g_state.active) {
        g_countdownSteps = 0;
        g_tvSteps = 0;
        g_tvPlayer = 0;
        ClearTvBoard();
        RunReplay(0);
        return;
    }
    RotateTvCamera();
    UpdateTvBoard(ctx);
    // Determinism test (docs/8-player/29): MKW_RACE_TRACE=1 logs every racer's place and race progress
    // once a second of race, to compare two runs of the same race.
    {
        static const bool s_trace = std::getenv("MKW_RACE_TRACE") != nullptr;
        static uint32_t s_steps = 0;
        const uint32_t raceinfo = Memory::Read32(MKW_GADDR(809BD730));
        const uint32_t raceStage = IsGuestPointer(raceinfo) ? Memory::Read32(raceinfo + 0x28) : 0;
        s_steps = raceStage == 2 ? s_steps + 1 : 0;
        if (s_trace && raceStage == 2 && s_steps % 60 == 0) {
            const uint32_t players = Memory::Read32(raceinfo + 0xC);
            std::string line;
            for (uint32_t r = 0; IsGuestPointer(players) && r < kPlayerCount; ++r) {
                const uint32_t info = Memory::Read32(players + r * 4);
                if (!IsGuestPointer(info)) {
                    continue;
                }
                char b[24];
                std::snprintf(b, sizeof(b), " %u:%u/%.4f", r + 1, Memory::Read8(info + 0x20), Memory::ReadFloat32(info + 0xC));
                line += b;
            }
            RT_LOGF("eight-view", "trace %u s:%s%c", s_steps / 60, line.c_str(), 10);
        }
    }
    const uint32_t raceinfo = Memory::Read32(MKW_GADDR(809BD730));
    const uint32_t stage = IsGuestPointer(raceinfo) ? Memory::Read32(raceinfo + 0x28) : 0;
    g_countdownSteps = stage < 2 ? 0 : std::min(g_countdownSteps + 1, 0x7FFFFFFFu);
    static const uint32_t s_autoEndSeconds = TestEndRaceSetting() != nullptr
        ? static_cast<uint32_t>(std::strtoul(TestEndRaceSetting(), nullptr, 10)) : 0u;
    if (s_autoEndSeconds > 1 && g_countdownSteps == s_autoEndSeconds * 60) {
        EightViewRequestEndRace();
    }
    // The game only asks GMDataVS::CanRaceEnd when a racer finishes, so the request finishes everyone
    // still racing, with the routine the game uses to finish the CPUs once the players are done
    // (USA 0x80530184, PAL 0x80534CCC: sets the last lap and calls RaceinfoPlayer::EndRace with finish
    // type 5). Their time is the race time so far (Timer: +4 u16 minutes, +6 u8 seconds, +8 u16 ms).
    static bool s_finishedAll = false;
    if (!EightViewEndRaceRequested()) {
        s_finishedAll = false;
    } else if (!s_finishedAll && stage >= 2 && IsGuestPointer(raceinfo)) {
        s_finishedAll = true;
        const uint32_t players = Memory::Read32(raceinfo + 0xC);
        const CpuContext saved = *ctx;
        const uint32_t timer = (ctx->gpr[1] - 0x100u) & ~0xFu;
        const uint32_t ms = g_countdownSteps * 1000u / 60u;
        uint32_t finished = 0;
        for (uint32_t r = 0; IsGuestPointer(players) && r < kPlayerCount; ++r) {
            const uint32_t info = Memory::Read32(players + r * 4);
            if (!IsGuestPointer(info) || (Memory::Read32(info + 0x38) & 0x2u) != 0) {
                continue;
            }
            ctx->gpr[1] = timer - 0x80u;
            ctx->gpr[3] = timer;
            MKW_GUEST_FUNC(8051C374)(ctx); // Timer::__ct
            Memory::Write16(timer + 4, static_cast<uint16_t>(ms / 60000u));
            Memory::Write8(timer + 6, static_cast<uint8_t>((ms / 1000u) % 60u));
            Memory::Write16(timer + 8, static_cast<uint16_t>(ms % 1000u + r)); // distinct times
            ctx->gpr[3] = info;
            ctx->gpr[4] = timer;
            MKW_GUEST_FUNC(80534CCC)(ctx); // finish this racer
            ++finished;
        }
        *ctx = saved;
        RT_LOGF("eight-view", "test: finished %u racers (MKW_TEST_END_RACE)%c", finished, 10);
    }
    ShowSpectatorFinish(ctx);
    KeepAudioPlayersRacing();
}
REGISTER_NATIVE_WRAPPER_AS(0x807B22F8, PowMgr_Update_807b22f8, "PowMgr_Update_807b22f8");



// ---- Results rows for players 5-8 --------------------------------------------------------------
// CtrlRaceResult::Fill(row, ?, racer) (USA 0x807EB9C4) colours a row by setting the row's animation
// group 4 (LayoutUIControl +0x98: groups of 0x44 bytes) to the racer's screen index: animations 0-3
// are players 1-4's colours, 4 the plain row (CPUs), 5 and 6 the team colours. The spectated
// racers' screens 4-7 asked for animations 4-7 (plain, team red, team blue, none). While Fill runs
// for a spectated racer's row, a request of 4-7 for that group becomes the colour of the screen
// above (screen - 4).
namespace {
uint32_t g_resultRowGroup = 0; // the row's animation group 4 while CtrlRaceResult::Fill runs


void NoteResultRow(uint32_t row, uint32_t racer) {
    // Team rows are the game's red/blue (animations 5/6): no player colour to repaint.
    if (!g_state.active || !HudForSpectators() || TeamsOn()) {
        return;
    }
    for (auto it = g_spectatorRows.begin(); it != g_spectatorRows.end(); ++it) {
        if (it->first == row) {
            g_spectatorRows.erase(it);
            break;
        }
    }
    for (uint32_t i = 0; i < g_state.spectatedCount; ++i) {
        if (g_state.spectated[i] == racer && !IsTvIndex(i)) {
            g_spectatorRows.emplace_back(row, g_state.nativeScreens + i);
            return;
        }
    }
    if (!IsLocalRacer(racer)) {
        g_plainRow = row;
        return;
    }
    const uint32_t scenario = RaceScenario();
    const int8_t screen = scenario != 0 ? static_cast<int8_t>(Memory::Read8(PlayerEntry(scenario, racer) + kPlayerScreen)) : -1;
    if (screen >= 0 && screen < 4) {
        g_humanRows[static_cast<size_t>(screen)] = row;
    }
}
}
void NoteTowerRow(uint32_t row, uint32_t racer) { NoteResultRow(row, racer); }

// A TV screen's racer is a CPU: its row must be a plain one, but the game colours a row by the racer's
// screen (+0x5). Runs fn with that racer's screen hidden (-1), as the screenless CPU it is.
template <typename Fn>
void WithTvRacerScreenless(uint32_t racer, Fn&& fn) {
    const uint32_t scenario = RaceScenario();
    if (scenario == 0 || !IsTvRacer(racer)) {
        fn();
        return;
    }
    const uint32_t addr = PlayerEntry(scenario, racer) + kPlayerScreen;
    const uint8_t screen = Memory::Read8(addr);
    Memory::Write8(addr, 0xFF);
    fn();
    Memory::Write8(addr, screen);
}

extern "C" void CtrlRaceResult_Fill_807f5fec(CpuContext* ctx) {
    const uint32_t row = ctx->gpr[3];
    const uint32_t racer = ctx->gpr[5];
    if (IsTvRacer(racer)) {
        WithTvRacerScreenless(racer, [&] { MKW_GUEST_NEXT(807F5FEC)(ctx); });
        NoteResultRow(row, racer);
        return;
    }
    const uint32_t groups = Memory::Read32(row + 0x98);
    // Only for the spectated racers' rows: animation 4 is also the plain (no highlight) row.
    g_resultRowGroup =
        g_state.active && HudForSpectators() && IsSpectated(racer) && IsGuestPointer(groups) ? groups + 4 * 0x44 : 0;
    // Local players' rows also get the moving highlight (group 2 animation 1); the spectated racers
    // are CPU-type, so their type reads local for the call, like for the name balloons.
    const uint32_t scenario = RaceScenario();
    const uint32_t typeAddr = g_resultRowGroup != 0 && scenario != 0 ? PlayerEntry(scenario, racer) + kPlayerType : 0;
    const uint32_t type = typeAddr != 0 ? Memory::Read32(typeAddr) : 0;
    if (typeAddr != 0) {
        Memory::Write32(typeAddr, kTypeLocal);
    }
    MKW_GUEST_NEXT(807F5FEC)(ctx);
    if (typeAddr != 0) {
        Memory::Write32(typeAddr, type);
    }
    g_resultRowGroup = 0;
    NoteResultRow(row, racer);
}
REGISTER_NATIVE_WRAPPER_AS(0x807F5FEC, CtrlRaceResult_Fill_807f5fec, "CtrlRaceResult_Fill_807f5fec");

// CtrlRaceResult (USA 0x807EB6FC; row in r3, racer in r4) sets the same highlight animation from the
// racer's screen for the VS standings after a race (total points), so its rows get the same
// treatment as CtrlRaceResult::Fill's.
extern "C" void CtrlRaceResult_SetHighlight_807f5d24(CpuContext* ctx) {
    const uint32_t row = ctx->gpr[3];
    const uint32_t racer = ctx->gpr[4] & 0xFFu;
    const uint32_t groups = Memory::Read32(row + 0x98);
    g_resultRowGroup = g_state.active && HudForSpectators() && IsSpectated(racer) && !IsTvRacer(racer) &&
                               IsGuestPointer(groups)
                           ? groups + 4 * 0x44
                           : 0;
    WithTvRacerScreenless(racer, [&] { MKW_GUEST_NEXT(807F5D24)(ctx); });
    g_resultRowGroup = 0;
    NoteResultRow(row, racer);
}
REGISTER_NATIVE_WRAPPER_AS(0x807F5D24, CtrlRaceResult_SetHighlight_807f5d24, "CtrlRaceResult_SetHighlight_807f5d24");

// AnimationGroup::SetAnimation(group, index, frame) (USA 0x8060B4FC).
extern "C" void AnimationGroup_SetAnimation_8063c91c(CpuContext* ctx) {
    // With teams, Fill asks for 5/6 (team red/blue) for every racer: that is the row's colour, keep it.
    if (g_resultRowGroup != 0 && ctx->gpr[3] == g_resultRowGroup && ctx->gpr[4] >= 4 && ctx->gpr[4] < 8 &&
        !TeamsOn()) {
        ctx->gpr[4] -= 4;
    }
    MKW_GUEST_NEXT(8063C91C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8063C91C, AnimationGroup_SetAnimation_8063c91c, "AnimationGroup_SetAnimation_8063c91c");


// ---- Star and Mega music for screens 5-8 ------------------------------------------------------------
// Audio::RaceMgr::IsAPlayerInMega / IsAPlayerInStar / IsAPlayerSquishedOrSmall (USA 0x80709CFC,
// 0x80709C88, 0x80709BC4) decide the item music (Audio::ItemAlterationMgr): each loops over the
// local players' kart actors (RaceMgr +0x18, count at +0x28) and reads the kart status (+0xC bit
// 0x8000 Mega, +0x8 bit 0x80000000 Star, +0xC bit 0x80 squished or small). A spectated racer's Mega
// or Star changed nothing, so the screens 5-8 racers are checked too (kart status = KartObject
// -> +0 -> +4).
namespace {
bool SpectatedKartStatus(uint32_t offset, uint32_t mask) {
    if (!g_state.active || g_state.spectatedCount == 0) {
        return false;
    }
    const uint32_t mgr = Memory::Read32(kKartObjectManager);
    const uint32_t list = IsGuestPointer(mgr) ? Memory::Read32(mgr + 0x20) : 0;
    if (!IsGuestPointer(list)) {
        return false;
    }
    for (uint32_t i = 0; i < g_state.spectatedCount; ++i) {
        const uint32_t kart = Memory::Read32(list + g_state.spectated[i] * 4);
        const uint32_t pointers = IsGuestPointer(kart) ? Memory::Read32(kart) : 0;
        const uint32_t status = IsGuestPointer(pointers) ? Memory::Read32(pointers + 4) : 0;
        if (IsGuestPointer(status) && (Memory::Read32(status + offset) & mask) != 0) {
            return true;
        }
    }
    return false;
}
} // namespace

extern "C" void AudioRaceMgr_IsAPlayerInMega_807117a0(CpuContext* ctx) {
    MKW_GUEST_NEXT(807117A0)(ctx);
    if (ctx->gpr[3] == 0 && SpectatedKartStatus(0xC, 0x8000u)) {
        ctx->gpr[3] = 1;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x807117A0, AudioRaceMgr_IsAPlayerInMega_807117a0, "AudioRaceMgr_IsAPlayerInMega_807117a0");

extern "C" void AudioRaceMgr_IsAPlayerInStar_8071172c(CpuContext* ctx) {
    MKW_GUEST_NEXT(8071172C)(ctx);
    if (ctx->gpr[3] == 0 && SpectatedKartStatus(0x8, 0x80000000u)) {
        ctx->gpr[3] = 1;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8071172C, AudioRaceMgr_IsAPlayerInStar_8071172c, "AudioRaceMgr_IsAPlayerInStar_8071172c");

extern "C" void AudioRaceMgr_IsAPlayerSquishedOrSmall_80711668(CpuContext* ctx) {
    MKW_GUEST_NEXT(80711668)(ctx);
    if (ctx->gpr[3] == 0 && SpectatedKartStatus(0xC, 0x80u)) {
        ctx->gpr[3] = 1;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80711668, AudioRaceMgr_IsAPlayerSquishedOrSmall_80711668,
                           "AudioRaceMgr_IsAPlayerSquishedOrSmall_80711668");


// Audio::KartActor::SetNonLocalVolumeAndPriority (USA 0x80705468) turns down the volume and priority
// of every kart sound (engine, bumps, drifts, ...) for a kart that isn't a local player's (actor
// +0xE0 = 0, set when the actor is linked, before the spectated racers get their screens). On a
// spectator screen that kart is the one being followed, so for a spectated racer's actor it runs as
// a local player's for the call. (The actor isn't made local outright: its screen index, +0xB3, is
// passed on to sound tables sized for 4 players.)
extern "C" void AudioKartActor_SetNonLocalVolumeAndPriority_8070be0c(CpuContext* ctx) {
    const uint32_t actor = ctx->gpr[3];
    bool spectated = false;
    if (g_state.active && g_state.spectatedCount > 0 && Memory::Read8(actor + 0xE0) == 0) {
        const uint32_t link = Memory::Read32(actor + 0xDC);
        const uint32_t a = IsGuestPointer(link) ? Memory::Read32(link) : 0;
        const uint32_t b = IsGuestPointer(a) ? Memory::Read32(a) : 0;
        spectated = IsGuestPointer(b) && IsSpectated(Memory::Read8(b + 0x10));
    }
    if (!spectated) {
        MKW_GUEST_NEXT(8070BE0C)(ctx);
        return;
    }
    Memory::Write8(actor + 0xE0, 1);
    MKW_GUEST_NEXT(8070BE0C)(ctx);
    Memory::Write8(actor + 0xE0, 0);
}
REGISTER_NATIVE_WRAPPER_AS(0x8070BE0C, AudioKartActor_SetNonLocalVolumeAndPriority_8070be0c,
                           "AudioKartActor_SetNonLocalVolumeAndPriority_8070be0c");


// ---- Sound start statistics (diagnostic) ---------------------------------------------------------
// MKW_AUDIO_STATS=1: every nw4r::snd::SoundArchivePlayer::SetupSoundImpl (USA 0x800A1780; player,
// handle, sound id, start info) is counted by its result (0 = started; otherwise the reason it
// didn't, e.g. low priority when the voice or player limits are full), and every ~10 s the log gets
// the counts and the sound ids that most often failed. For comparing 8-view with a 4-player race.
namespace {
struct SoundStats {
    uint32_t started = 0;
    std::map<uint32_t, uint32_t> failedByResult;
    std::map<uint32_t, uint32_t> failedById;
    std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
};
SoundStats g_soundStats;
}
extern "C" void SoundArchivePlayer_SetupSoundImpl_800a1820(CpuContext* ctx) {
    static const bool s_on = std::getenv("MKW_AUDIO_STATS") != nullptr;
    const uint32_t soundId = ctx->gpr[5];
    MKW_GUEST_NEXT(800A1820)(ctx);
    if (!s_on) {
        return;
    }
    const uint32_t result = ctx->gpr[3];
    if (result == 0) {
        ++g_soundStats.started;
    } else {
        ++g_soundStats.failedByResult[result];
        ++g_soundStats.failedById[soundId];
    }
    const auto now = std::chrono::steady_clock::now();
    if (now - g_soundStats.last >= std::chrono::seconds(10)) {
        uint32_t failed = 0;
        std::string reasons;
        for (const auto& [r, n] : g_soundStats.failedByResult) {
            failed += n;
            reasons += " r" + std::to_string(r) + "=" + std::to_string(n);
        }
        std::vector<std::pair<uint32_t, uint32_t>> ids(g_soundStats.failedById.begin(), g_soundStats.failedById.end());
        std::sort(ids.begin(), ids.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        std::string top;
        for (size_t i = 0; i < ids.size() && i < 8; ++i) {
            top += " " + std::to_string(ids[i].first) + "x" + std::to_string(ids[i].second);
        }
        RT_LOGF("audio-stats", "%s: %u started, %u failed (%s ) top failed ids:%s%c", g_state.active ? "8-view" : "normal",
                g_soundStats.started, failed, reasons.c_str(), top.c_str(), 10);
        g_soundStats = {};
        g_soundStats.last = now;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x800A1820, SoundArchivePlayer_SetupSoundImpl_800a1820, "SoundArchivePlayer_SetupSoundImpl_800a1820");


// ---- Pads 5-8 drive the spectated racers (MKW_EIGHT_VIEW_PADS=1) --------------------------------
// A racer's kart reads its input from the controller holder in its RaceinfoPlayer (+0x48):
// RaceinfoPlayer::__ct (USA 0x8052F390) points it at one of Input::Manager's 4 real holders for a
// racer with a controller channel, or at an AI holder for a CPU. For each spectated racer an extra
// Input::GCNController (176 bytes, __ct USA 0x8051BB5C) and Input::RealControllerHolder (236 bytes,
// __ct USA 0x8051DC48, SetController USA 0x8051D0E0) are built and put in +0x48, so the kart follows
// pad 5-8 instead of the CPU (which keeps driving its own AI holder, unread).
//
// Per frame, after Input::Manager::Update (USA 0x8051F47C), each extra controller is updated
// (Input::Controller::Update, USA 0x8051A8A0) and then its holder (vtable +0xC, with the manager's
// flag byte +0x4154), as the manager does for its own. GCNController::UpdateImpl skips channels above
// 3 and copies its channel's status from the manager (USA 0x805201B4) into its +0x90, so during the
// update the controller reports channel 0 and that copy is answered with pad 5-8's status.
extern "C" int32_t PAD_HLE_WriteExtraStatus(uint32_t extra, uint32_t guestStatus); // input/pad.cpp
namespace {
constexpr uint32_t kGcnControllerSize = 176;
constexpr uint32_t kRealHolderSize = 236;
constexpr uint32_t kGcnChannel = 0x9C;
constexpr uint32_t kGcnStatus = 0x90;
constexpr uint32_t kRaceinfoPlayerHolder = 0x48;
struct ExtraPad {
    uint32_t controller = 0;
    uint32_t holder = 0;    // the pad's RealControllerHolder
    uint32_t info = 0;      // the racer's RaceinfoPlayer (+0x48: the holder its kart reads)
    uint32_t aiHolder = 0;  // the racer's own AI holder (Input::Manager +948 + racer * 384)
    uint32_t racer = 0;
    bool finished = false;  // past the line: the CPU drives it from now on, as for players 1-4
    bool onPad = true;      // whose holder +0x48 holds now: the pad's, or the AI's (no pad yet this race)
    bool hadPad = false;    // a pad has been there this race
    bool disconnected = false;   // that pad dropped out (the race was paused for it)
    bool pauseAsked = false;     // paused with the pause menu (no SectionPad slot to borrow)
    uint32_t flagsBeforeCpu = 0; // the kart's flags before it was made a CPU, put back if a pad turns up
};
std::array<ExtraPad, 4> g_extraPads{};
} // namespace

// Audio::RaceRSARPlayer::LoadCharacterGroups (USA 0x8070E6CC): for each kart it loads the character's
// voice bank, and for a local kart (status +0x14 bit 0x2) three more (USA 0x80862094(character, 0..2)):
// the finish lines among them. Racers 5-8 are still CPU-built here, so their finish line had no sound
// data and failed to start every frame (Dec 1, 2026 log: racers 5-6 +1785 stayed 0 with valid line
// ids). The pad-driven racers' karts count as local just for this call. MKW_EIGHT_VIEW_PADS_VOICE=0
// leaves it. Only with MKW_EXP_LOCAL_AT_BUILD=0: built as local players, racers 5-8 get the banks
// from the game itself when the race scene loads them again after the menu route's restart
// (checked Dec 1, 2026: their finish lines start with this off; docs/8-player/20-local-parity.md).
namespace {
bool LocalAtBuild(); // with the pads 5-8 code below
}
extern "C" void Audio_RaceRSARPlayer_LoadCharacterGroups_80716170(CpuContext* ctx) {
    static const bool s_off = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_PADS_VOICE");
        return LocalAtBuild() || (v != nullptr && std::strcmp(v, "0") == 0);
    }();
    std::array<std::pair<uint32_t, uint32_t>, 4> changed{};
    uint32_t count = 0;
    const uint32_t kartMgr = Memory::Read32(MKW_GADDR(809C18F8));
    const uint32_t karts = IsGuestPointer(kartMgr) ? Memory::Read32(kartMgr + 0x20) : 0;
    // Which racers: players 5-N of the menus' 5-8 player pick are racers 4..N-1 (the pads come later,
    // in the race scene: this runs first, in the course flyover's scene).
    const uint32_t players = EightViewMenuPlayers();
    for (uint32_t racer = 4; !s_off && IsGuestPointer(karts) && players > 4 && racer < players && racer < 8; ++racer) {
        const uint32_t kart = Memory::Read32(karts + racer * 4);
        const uint32_t pointers = IsGuestPointer(kart) ? Memory::Read32(kart) : 0;
        const uint32_t status = IsGuestPointer(pointers) ? Memory::Read32(pointers + 4) : 0;
        if (!IsGuestPointer(status)) {
            continue;
        }
        const uint32_t flags = Memory::Read32(status + 0x14);
        if ((flags & 0x2u) == 0) {
            changed[count++] = {status, flags};
            Memory::Write32(status + 0x14, flags | 0x2u);
        }
    }
    MKW_GUEST_NEXT(80716170)(ctx);
    for (uint32_t k = 0; k < count; ++k) {
        Memory::Write32(changed[k].first + 0x14, changed[k].second);
    }
    RT_LOGF("eight-view", "audio: character sound banks loaded; %u pad-driven racers 5-8 got their player banks%c",
            count, 10);
}
REGISTER_NATIVE_WRAPPER_AS(0x80716170, Audio_RaceRSARPlayer_LoadCharacterGroups_80716170,
                           "Audio_RaceRSARPlayer_LoadCharacterGroups_80716170");

namespace {
constexpr uint16_t kPadStart = 0x1000;     // PADStatus button bit
std::array<bool, 4> g_extraStartHeld{};    // pad 5-8's Start was down last update
int g_extraPausePending = 0; // updates left for the HUD to pause after a pad 5-8 Start press (expires while paused)
int32_t g_extraPausePad = -1; // the pad 5-8 whose Start press it was
int32_t g_extraPadUpdating = -1; // extra pad whose controller is being updated
uint32_t g_extraPadUpdatingController = 0; // that controller (a race's, or a menu's: eight_view_picks.cpp)
int32_t g_extraPadErr = 0;       // PAD error of the status just copied for it (0 = a pad is there)
// Racers made local players for this race, with the scenario type they had, put back at race end.
std::array<std::pair<uint8_t, uint32_t>, 4> g_madeLocal{};
uint32_t g_madeLocalCount = 0;

uint32_t AiHolderFor(uint32_t racer) {
    const uint32_t manager = Memory::Read32(MKW_GADDR(809BD70C)); // Input::Manager
    return IsGuestPointer(manager) ? manager + 948 + racer * 384 : 0;
}

bool PadsForSpectators() {
    static const bool on = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_PADS");
        return v != nullptr && std::strcmp(v, "0") != 0;
    }();
    return on || g_menuPlayers > 4 || EightViewMenuPlayers() > 4;
}

// How many of the spectated screens get a pad: players 5-N for a menu pick of N, else all four.
uint32_t PadSlotCount() {
    // The menu pick, or the test pick MKW_TEST_MENU_PLAYERS=5..8 (EightViewMenuPlayers answers both).
    const uint32_t players = EightViewMenuPlayers();
    return players > 4 ? players - 4 : 4u;
}
} // namespace

// Whether a racer is driven by one of pads 5-8 (for boot_race.cpp's CPU-driving test modes).
bool EightViewPadDriven(uint32_t racer) {
    // Test switch: MKW_EIGHT_VIEW_PADS_CPU=1 lets the CPU-driving test modes drive racers 5-8 too
    // (still local players), so items and the like can be checked without pads.
    static const bool s_cpu = std::getenv("MKW_EIGHT_VIEW_PADS_CPU") != nullptr;
    if (!g_state.active || !PadsForSpectators() || s_cpu) {
        return false;
    }
    for (uint32_t i = 0; i < g_state.spectatedCount && i < 4; ++i) {
        if (g_state.spectated[i] == racer && IsGuestPointer(g_extraPads[i].holder)) {
            return true;
        }
    }
    return false;
}

// Whether a pads 5-8 racer is driven by the CPU for now because its pad isn't there (see
// UpdateExtraPadDriver). Its kart is a local player's, so boot_race.cpp's IsCPU hooks report it as
// a CPU for the AI to steer it, as they do for the CPU-driven test modes.
namespace {
// Who drives a pads 5-8 racer, decided each input update from whether its pad is there:
//  - a pad is there: the player, through the pad's holder;
//  - no pad yet this race (F10 "None", a saved pad that isn't connected, fewer pads than players):
//    the racer is a CPU, exactly as the spectated CPUs are without pads mode: the AI holder in
//    +0x48 and the kart's CPU flag (kart status +0x14 bit 0x1, not the local bit 0x2). Nothing is
//    faked per call: the game sees one consistent CPU. If a pad turns up, the player takes over;
//  - the pad dropped out mid-race: as in the base game, the race pauses and the kart waits for its
//    player (no CPU takeover); the pad picks up again when it reconnects.
void UpdateExtraPadDriver(ExtraPad& pad, bool padThere) {
    if (pad.finished || !IsGuestPointer(pad.info) || !IsGuestPointer(pad.aiHolder)) {
        return;
    }
    const uint32_t flagsAddr = KartFlagsAddress(pad.racer);
    if (padThere) {
        if (!pad.onPad) {
            pad.onPad = true;
            Memory::Write32(pad.info + kRaceinfoPlayerHolder, pad.holder);
            if (flagsAddr != 0 && pad.flagsBeforeCpu != 0) {
                Memory::Write32(flagsAddr, pad.flagsBeforeCpu);
            }
            RT_LOGF("eight-view", "pads: a pad turned up for racer %u; the player drives it now%c", pad.racer + 1, 10);
        }
        if (pad.disconnected) {
            RT_LOGF("eight-view", "pads: racer %u's pad is back%c", pad.racer + 1, 10);
        }
        pad.hadPad = true;
        pad.disconnected = false;
        pad.pauseAsked = false;
        return;
    }
    if (pad.hadPad) {
        if (!pad.disconnected) {
            pad.disconnected = true; // the reconnect screen asks for it (EightViewAfterSectionPadUpdate)
            RT_LOGF("eight-view", "pads: racer %u's pad disconnected%c", pad.racer + 1, 10);
        }
        return;
    }
    if (pad.onPad) {
        pad.onPad = false;
        Memory::Write32(pad.info + kRaceinfoPlayerHolder, pad.aiHolder);
        if (flagsAddr != 0) {
            pad.flagsBeforeCpu = Memory::Read32(flagsAddr);
            Memory::Write32(flagsAddr, (pad.flagsBeforeCpu & ~0x2u) | 0x1u);
        }
        RT_LOGF("eight-view", "pads: racer %u has no pad; it races as a CPU%c", pad.racer + 1, 10);
    }
}
} // namespace

// The reconnect screen for pads 5-8.
//
// The base game's "reconnect the controller" screen (Pages::RecognizePad) works from SectionPad, the
// section's list of 5 controller slots (SectionMgr +0x34). Slot i (+4 + i * 16) is {current id,
// new id, status, holder}; +0x58 is a mask of the slots in use, copied each SectionPad::Update from the
// top page's input manager. A slot is fine when its status is 0, its current id isn't 0 and the new id
// (recomputed each update from the holder's controller) equals it. Every frame the page asks
// SectionPad::GetFirstDeactivatedPad for the first slot in the mask that isn't fine; when there is one,
// it pauses the race and asks for that slot's controller until the slot is fine again.
//
// Pads 5-8 never joined in the menus, so they have no slot. A local race uses slots 0-3; slot 4 is
// for the menus' extra controller and isn't in a race page's mask. A pad 5-8 that drops out borrows
// it: after each SectionPad::Update the slot is written as that pad's (its holder, its controller id
// as current id, and as new id only while the pad is there) and its bit added to the mask. The game
// then shows its own reconnect screen for it, and closes it when the pad is back. The slot keeps that
// pad until another pad 5-8 drops out while it's there, and is put back at the end of the race.
namespace {
constexpr uint32_t kSectionPadSlots = 4;      // SectionPad +4: 5 slots of 16 bytes
constexpr uint32_t kSectionPadMask = 0x58;    // slots in use
constexpr uint32_t kBorrowedSlot = 4;
constexpr uint32_t kGcnTypeId = 0x24;         // SectionPad::CalculateID's code for a GameCube controller
int32_t g_slotPad = -1;                       // the pad 5-8 holding the borrowed slot
int32_t g_pauseSlotPad = -1;                  // the pad 5-8 that opened the pause menu (menu player 5)
bool g_pauseMenuSeen = false;                 // its pause menu has been up
uint32_t g_pauseWait = 0;                     // updates waited for it to come up
uint32_t g_slotSectionPad = 0;                // the SectionPad it was borrowed from
std::array<uint32_t, 4> g_slotSaved{};        // the slot as it was

uint32_t BorrowedSlotAddress(uint32_t sectionPad) {
    return sectionPad + kSectionPadSlots + kBorrowedSlot * 16;
}

// The id the borrowed slot carries for pad 5-8 (index 0-3): a GameCube controller's id
// ((channel + 1) << 8 | 0x24, SectionPad::CalculateID) for channel 0-3. The reconnect icon is drawn
// from it: message 9502's escape 0x14 takes the slot's colour set (slots 0-3 player colours, slot 4
// the white set) and, from the id, the bar for that type and channel. With channel 0-3 the white
// GameCube bars 1-4 are picked, which hold players 5-8's grids (MakeIndicatorGrids). (Channel 4-7
// has no bar: "???".) The id is only compared with itself (current and new id of slot 4).
uint32_t ExtraPadControllerId(uint32_t padIndex) {
    return ((1u + padIndex) << 8) | kGcnTypeId;
}

} // namespace

// The pad 5-8 (0-3) holding SectionPad slot 4 (reconnect screen, pause menu), or -1; for
// eight_view_menu.cpp's reconnect window colours.
int32_t EightViewBorrowedSlotPad() {
    return g_slotPad;
}

namespace {
void ReturnBorrowedSlot() {
    if (g_slotPad >= 0 && IsGuestPointer(g_slotSectionPad)) {
        const uint32_t slot = BorrowedSlotAddress(g_slotSectionPad);
        for (uint32_t k = 0; k < 4; ++k) {
            Memory::Write32(slot + k * 4, g_slotSaved[k]);
        }
    }
    g_slotPad = -1;
    g_slotSectionPad = 0;
    g_pauseSlotPad = -1;
    g_pauseMenuSeen = false;
    g_pauseWait = 0;
}

// The section's top page (SectionMgr +0 -> Section: +852 page stack, +892 its depth).
uint32_t TopPage() {
    const uint32_t sectionMgr = Memory::Read32(MKW_GADDR(809C1E38));
    const uint32_t section = IsGuestPointer(sectionMgr) ? Memory::Read32(sectionMgr) : 0;
    if (!IsGuestPointer(section)) {
        return 0;
    }
    const uint32_t depth = Memory::Read32(section + 892);
    return depth >= 1 && depth <= 10 ? Memory::Read32(section + 852 + (depth - 1) * 4) : 0;
}
} // namespace


void EightViewAfterSectionPadUpdate(CpuContext* ctx, uint32_t sectionPad) {
    if (!g_state.active || !PadsForSpectators() || !IsGuestPointer(sectionPad)) {
        return;
    }
    const uint32_t slot = BorrowedSlotAddress(sectionPad);
    const bool holderDisconnected = g_slotPad >= 0 && g_extraPads[static_cast<size_t>(g_slotPad)].disconnected;
    if (!holderDisconnected) {
        for (uint32_t i = 0; i < g_extraPads.size(); ++i) {
            ExtraPad& pad = g_extraPads[i];
            if (!pad.disconnected || pad.finished || static_cast<int32_t>(i) == g_slotPad) {
                continue;
            }
            if (g_slotPad < 0) {
                if ((Memory::Read32(sectionPad + kSectionPadMask) & (1u << kBorrowedSlot)) != 0) {
                    // The slot is someone's: fall back to pausing the race.
                    static bool s_logged = false;
                    if (!s_logged) {
                        s_logged = true;
                        RT_LOGF("eight-view", "pads: SectionPad slot %u is in use; pausing instead%c", kBorrowedSlot, 10);
                    }
                    if (!pad.pauseAsked) {
                        pad.pauseAsked = true;
                        g_extraPausePending = 3;
                    }
                    return;
                }
                for (uint32_t k = 0; k < 4; ++k) {
                    g_slotSaved[k] = Memory::Read32(slot + k * 4);
                }
                g_slotSectionPad = sectionPad;
            }
            g_slotPad = static_cast<int32_t>(i);
            RT_LOGF("eight-view", "pads: racer %u's pad takes SectionPad slot %u for the reconnect screen%c",
                    pad.racer + 1, kBorrowedSlot, 10);
            break;
        }
    }
    // The pause menu from pads 5-8 (RaceHUD_BeforeControlUpdate): the pad that opened it holds the slot
    // while it is up, so it works the menu as menu player 5 (ControlsManipulatorManager reads player
    // i's input from SectionPad slot i's holder). A pad waiting to be reconnected comes first.
    if (g_pauseSlotPad >= 0) {
        const uint32_t top = TopPage();
        if (top != 0 && top != g_hudPage) {
            g_pauseMenuSeen = true;
        } else if (g_pauseMenuSeen || ++g_pauseWait > 120) { // back to the race
            const bool reconnecting = g_slotPad >= 0 && g_extraPads[static_cast<size_t>(g_slotPad)].disconnected;
            if (!reconnecting) {
                ReturnBorrowedSlot();
            }
            g_pauseSlotPad = -1;
            g_pauseMenuSeen = false;
            g_pauseWait = 0;
        }
    }
    if (g_pauseSlotPad >= 0 && (g_slotPad < 0 || !g_extraPads[static_cast<size_t>(g_slotPad)].disconnected)) {
        if (g_slotPad < 0) {
            for (uint32_t k = 0; k < 4; ++k) {
                g_slotSaved[k] = Memory::Read32(slot + k * 4);
            }
            g_slotSectionPad = sectionPad;
        }
        g_slotPad = g_pauseSlotPad;
    }
    if (g_slotPad < 0) {
        return;
    }
    const ExtraPad& pad = g_extraPads[static_cast<size_t>(g_slotPad)];
    const uint32_t id = ExtraPadControllerId(static_cast<uint32_t>(g_slotPad));
    Memory::Write32(slot + 0, id);
    Memory::Write32(slot + 4, pad.disconnected ? 0u : id);
    Memory::Write32(slot + 8, 0);
    Memory::Write32(slot + 12, pad.holder);
    Memory::Write32(sectionPad + kSectionPadMask, Memory::Read32(sectionPad + kSectionPadMask) | (1u << kBorrowedSlot));
}

// ---- The reconnect screen's icon for 8 players ---------------------------------------------------
// The reconnect window (PadControl, the page's +68) shows which controller to reconnect as one
// character of indicator_font.brfnt (message 9502, escape 0x14, text pane "text_set_p"): a bar of 4
// lights, lit for the controller's port 1-4, in one of five colour sets (orange, blue, salmon, lime,
// white). Ports 5-8 have none, so pads 5-8 showed "???".
//
// In an 8-player race the icon is a 4x2 grid instead: players 1-4 on the top row, 5-8 on the bottom,
// the player's cell lit, in the player's HUD colour (GetHudSlotIdColor). The 8 grids are made from the
// font's own pixels when the font is loaded (ResFont::SetResource), in place of its white set (codes
// 0xF128-0xF12F, glyphs 35-42), the colour for a player past 4, which local play never shows: the top
// half of a player-1 bar over the bottom half of another (sharing the middle line), lit cells from
// the 4 player-1 bars, unlit ones from the darkest of them, and the frame recoloured with the
// player's HUD colour, keeping the art's shading. The cyan light keeps its colour.
namespace {
constexpr uint32_t kFontCellW = 89, kFontCellH = 50, kFontCellsPerSheet = 11, kFontSheetW = 1024;
constexpr uint32_t kFontSheetSize = 0x20000;
constexpr uint32_t kIndicatorPlayer1 = 3; // glyphs 3-6: player 1's (orange) Wii Remote bars, light 1-4
constexpr uint32_t kIndicatorGrid = 35;   // glyphs 35-42 (codes 0xF128-0xF12F): the grids of players 1-8
constexpr uint16_t kIndicatorGridCode = 0xF128;
constexpr uint32_t kBarTop = 18;          // the bar's first row in its cell; the bar is 31 rows

struct Texel {
    float r, g, b, a;
};
std::vector<std::pair<uint32_t, uint32_t>> g_patchedFonts; // indicator font files given their grids, and their sheets

// Players 1-4's reconnect icon is the bar the game picks from their slot's colour and controller (a
// glyph also used in the menus), so while their reconnect screen is up that glyph holds their grid,
// copied from the grids made above, and is put back afterwards (RestoreSwappedGlyph).
uint32_t TexelAddress(uint32_t sheets, uint32_t glyph, uint32_t x, uint32_t y); // below

struct SwappedGlyph {
    uint32_t sheets = 0;
    uint32_t glyph = 0;
    std::vector<uint16_t> saved;
};
SwappedGlyph g_swappedGlyph;

void CopyGlyph(uint32_t sheets, uint32_t from, uint32_t to) {
    for (uint32_t y = 0; y < kFontCellH; ++y) {
        for (uint32_t x = 0; x < kFontCellW; ++x) {
            Memory::Write16(TexelAddress(sheets, to, x, y), Memory::Read16(TexelAddress(sheets, from, x, y)));
        }
    }
}

void RestoreSwappedGlyph() {
    SwappedGlyph& g = g_swappedGlyph;
    if (g.sheets != 0 && g.saved.size() == kFontCellW * kFontCellH) {
        for (uint32_t y = 0; y < kFontCellH; ++y) {
            for (uint32_t x = 0; x < kFontCellW; ++x) {
                Memory::Write16(TexelAddress(g.sheets, g.glyph, x, y), g.saved[y * kFontCellW + x]);
            }
        }
    }
    g = {};
}

void ShowGridOnGlyph(uint32_t sheets, uint32_t glyph, uint32_t player) {
    SwappedGlyph& g = g_swappedGlyph;
    if (g.sheets != sheets || g.glyph != glyph) {
        RestoreSwappedGlyph();
        g.sheets = sheets;
        g.glyph = glyph;
        g.saved.resize(kFontCellW * kFontCellH);
        for (uint32_t y = 0; y < kFontCellH; ++y) {
            for (uint32_t x = 0; x < kFontCellW; ++x) {
                g.saved[y * kFontCellW + x] = Memory::Read16(TexelAddress(sheets, glyph, x, y));
            }
        }
    }
    CopyGlyph(sheets, kIndicatorGrid + player, glyph);
}

uint32_t TexelAddress(uint32_t sheets, uint32_t glyph, uint32_t x, uint32_t y) {
    const uint32_t sheet = sheets + (glyph / kFontCellsPerSheet) * kFontSheetSize;
    const uint32_t px = (glyph % kFontCellsPerSheet) * (kFontCellW + 1) + x; // cells are 1 px apart
    // RGB5A3 in 4x4 tiles, 2 bytes a texel.
    return sheet + ((((y / 4) * (kFontSheetW / 4) + px / 4) * 16) + (y % 4) * 4 + px % 4) * 2;
}

Texel ReadTexel(uint32_t sheets, uint32_t glyph, uint32_t x, uint32_t y) {
    const uint16_t v = Memory::Read16(TexelAddress(sheets, glyph, x, y));
    if (v & 0x8000u) {
        return {((v >> 10) & 31) * 255.0f / 31, ((v >> 5) & 31) * 255.0f / 31, (v & 31) * 255.0f / 31, 255.0f};
    }
    return {((v >> 8) & 15) * 17.0f, ((v >> 4) & 15) * 17.0f, (v & 15) * 17.0f, ((v >> 12) & 7) * 255.0f / 7};
}

void WriteTexel(uint32_t sheets, uint32_t glyph, uint32_t x, uint32_t y, const Texel& t) {
    auto c = [](float v, int bits) {
        return static_cast<uint32_t>(std::clamp(v, 0.0f, 255.0f) * static_cast<float>((1 << bits) - 1) / 255.0f + 0.5f);
    };
    const uint16_t v = t.a >= 224.0f
        ? static_cast<uint16_t>(0x8000u | (c(t.r, 5) << 10) | (c(t.g, 5) << 5) | c(t.b, 5))
        : static_cast<uint16_t>((c(t.a, 3) << 12) | (c(t.r, 4) << 8) | (c(t.g, 4) << 4) | c(t.b, 4));
    Memory::Write16(TexelAddress(sheets, glyph, x, y), v);
}

void MakeIndicatorGrids(CpuContext* /*ctx*/, uint32_t sheets) {
    std::vector<Texel> lit[4];
    std::vector<Texel> unlit(kFontCellW * kFontCellH);
    for (uint32_t l = 0; l < 4; ++l) {
        lit[l].resize(kFontCellW * kFontCellH);
        for (uint32_t y = 0; y < kFontCellH; ++y) {
            for (uint32_t x = 0; x < kFontCellW; ++x) {
                lit[l][y * kFontCellW + x] = ReadTexel(sheets, kIndicatorPlayer1 + l, x, y);
            }
        }
    }
    auto lum = [](const Texel& t) { return t.r * 3 + t.g * 6 + t.b; };
    for (size_t i = 0; i < unlit.size(); ++i) {
        unlit[i] = lit[0][i];
        for (uint32_t l = 1; l < 4; ++l) {
            if (lum(lit[l][i]) < lum(unlit[i])) {
                unlit[i] = lit[l][i];
            }
        }
    }
    for (uint32_t player = 0; player < 8; ++player) {
        const std::vector<Texel>& top = player < 4 ? lit[player] : unlit;
        const std::vector<Texel>& bottom = player >= 4 ? lit[player - 4] : unlit;
        for (uint32_t y = 0; y < kFontCellH; ++y) {
            // Rows 0-23: the bar's rows 1-24 (top line and cells); rows 24-49: its rows 5-30 (cells,
            // bottom line and shadow), so the halves share one middle line.
            const bool upper = y < 24;
            const uint32_t srcY = kBarTop + (upper ? 1 + y : 5 + (y - 24));
            for (uint32_t x = 0; x < kFontCellW; ++x) {
                Texel t = (upper ? top : bottom)[srcY * kFontCellW + x];
                float h, sat, v;
                RgbToHsv(t.r, t.g, t.b, h, sat, v);
                const bool light = h > 2.4f && h < 4.5f; // the cyan light keeps its colour
                // The frame is white, like the outline of the controller art next to it (the box
                // around it already has the player's colour).
                if (sat >= 0.15f && !light) {
                    t.r = t.g = t.b = std::max({t.r, t.g, t.b});
                }
                WriteTexel(sheets, kIndicatorGrid + player, x, y, t);
            }
        }
    }
}
} // namespace

// The font is the layout's (fnl1 "indicator_font.brfnt", loaded from Font.szs with the layout), and
// its loading functions are reached through generated indirect dispatch, so it can't be patched as it
// loads. It is patched the first time a reconnect screen of an 8-player race is drawn, through the
// text pane's font (TextBox +0xE4 ResFont*, whose +0x10 is the font file); recognised by its glyph
// block: 89 x 50 cells, 4 sheets of 0x20000 in RGB5A3. A font file is patched once.
namespace {
uint32_t PatchIndicatorFont(CpuContext* ctx, uint32_t file) {
    const uint32_t glyphs = file + 0x30; // TGLP
    const uint32_t magic = Memory::Read32(file); // "RFNT", or "RFNU" once ResFont::SetResource has relocated it
    if ((magic != 0x52464E54u && magic != 0x52464E55u) || Memory::Read32(glyphs) != 0x54474C50u ||
        Memory::Read8(glyphs + 8) != kFontCellW || Memory::Read8(glyphs + 9) != kFontCellH ||
        Memory::Read32(glyphs + 12) != kFontSheetSize || Memory::Read16(glyphs + 16) != 4 ||
        Memory::Read16(glyphs + 18) != 5) {
        return 0;
    }
    uint32_t sheets = Memory::Read32(glyphs + 28);
    if (sheets < 0x80000000u) {
        sheets += file; // still a file offset
    }
    if (!IsGuestPointer(sheets)) {
        return 0;
    }
    MakeIndicatorGrids(ctx, sheets);
    RT_LOGF("eight-view", "indicator font: 8-player reconnect icons made at %08X%c", sheets, 10);
    return sheets;
}
} // namespace

// The reconnect screen of an 8-player race: the page sets its icon through PadControl::SetPadID ->
// UpdateFromParams -> LayoutUIControl::SetMessage(window, 9502), when it opens and when the pad is
// back. The game draws the icon itself from the slot (see ExtraPadControllerId), so all this does is
// make the grids in the window's font the first time (LayoutUIControl_SetMessage below). (The window
// keeps its message and formats it at each draw, and string arguments are drawn in the main font, so
// the icon can't be swapped as text.) Pages::RecognizePad holds the SectionPad slot it asks for
// (+1200) and that slot's controller id (+1208), and its window (PadControl, at +68) the id too
// (+376): slots 0-3 are players 1-4, the borrowed slot 4 is the pad 5-8 holding it. For players 1-4
// the bar the game picks gets their grid while the screen is up (ShowGridOnGlyph); it is put back
// when another is needed and at the end of the race, as the menus use the same bars.
namespace {
void SetReconnectIcon(CpuContext* ctx, uint32_t page) {
    if (!g_state.active || g_state.screens <= 4 || !IsGuestPointer(page)) {
        return;
    }
    const uint32_t control = page + 68;
    const uint32_t slot = Memory::Read32(page + 1200);
    const uint32_t id = Memory::Read32(page + 1208);
    if (slot > kBorrowedSlot || id == 0 || Memory::Read32(control + 376) != id) {
        return;
    }
    uint32_t player = slot;
    if (slot == kBorrowedSlot) {
        if (g_slotPad < 0) {
            return;
        }
        player = 4u + static_cast<uint32_t>(g_slotPad);
    }
    // The grids are made in the window's font the first time (its text pane "text_set_p").
    std::vector<uint32_t> panes;
    CollectPanes(Memory::Read32(control + kCtrlRootPane), 0, panes);
    for (uint32_t pane : panes) {
        if (ReadGuestString(pane + kPaneName, 16) != "text_set_p") {
            continue;
        }
        const uint32_t font = Memory::Read32(pane + 0xE4); // TextBox: const ut::Font*
        const uint32_t file = IsGuestPointer(font) ? Memory::Read32(font + 0x10) : 0;
        if (!IsGuestPointer(file)) {
            return;
        }
        uint32_t sheets = 0;
        for (const auto& f : g_patchedFonts) {
            if (f.first == file) {
                sheets = f.second;
            }
        }
        if (sheets == 0) {
            sheets = PatchIndicatorFont(ctx, file);
            if (sheets == 0) {
                return; // not the font expected: keep the game's icon
            }
            g_patchedFonts.emplace_back(file, sheets);
        }
        if (slot < kBorrowedSlot) {
            // The glyph the game picks (message 9502, escape 0x14): colour set 0xF108 + 8 * slot, bar
            // 0-3 for a Wii Remote on channel 0-3 (id & 0xFF0 = 0x110..0x410), 4-7 for a GameCube
            // controller (0x120..0x420); the font's code table maps 0xF108 + n to glyph 3 + n.
            const uint32_t type = id & 0xF0u;
            const uint32_t channel = ((id >> 8) & 0xFu) - 1u;
            if ((type != 0x10u && type != 0x20u) || channel > 3) {
                return;
            }
            const uint32_t bar = (type == 0x20u ? 4u : 0u) + channel;
            ShowGridOnGlyph(sheets, 3u + 8u * slot + bar, player);
        }
        break;
    }
    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        RT_LOGF("eight-view", "reconnect screen: player %u's grid icon%c", player + 1, 10);
    }
}

} // namespace

// For eight_view_menu.cpp (the connect screen's boxes show the same grids): makes the grids in the
// indicator font of a PadControl's "text_set_p" pane, as for the reconnect window. Returns the
// first grid's character code (players 1-8: + 0-7), or 0 when the font isn't the one expected.
uint16_t EightViewIndicatorGrids(CpuContext* ctx, uint32_t control) {
    std::vector<uint32_t> panes;
    CollectPanes(Memory::Read32(control + kCtrlRootPane), 0, panes);
    for (uint32_t pane : panes) {
        if (ReadGuestString(pane + kPaneName, 16) != "text_set_p") {
            continue;
        }
        const uint32_t font = Memory::Read32(pane + 0xE4); // TextBox: const ut::Font*
        const uint32_t file = IsGuestPointer(font) ? Memory::Read32(font + 0x10) : 0;
        if (!IsGuestPointer(file)) {
            return 0;
        }
        for (const auto& f : g_patchedFonts) {
            if (f.first == file) {
                return kIndicatorGridCode;
            }
        }
        const uint32_t sheets = PatchIndicatorFont(ctx, file);
        if (sheets == 0) {
            return 0;
        }
        g_patchedFonts.emplace_back(file, sheets);
        return kIndicatorGridCode;
    }
    return 0;
}

void EightViewMenuAfterPadIcon(CpuContext* ctx, uint32_t control); // eight_view_menu.cpp
void NoteMultiplayerMessage(uint32_t control, uint32_t message); // main menu code below
// LayoutUIControl::SetMessage(control, message, info): the reconnect window's icon is message 9502;
// in an 8-player race the grid replaces it right after (SetReconnectIcon). Needs the build shards
// generated with this hook (LocalBuild.ps1), as the function is also reached by indirect dispatch.
extern "C" void LayoutUIControl_SetMessage_8063ddb4(CpuContext* ctx) {
    const uint32_t control = ctx->gpr[3];
    const uint32_t message = ctx->gpr[4];
    NoteMultiplayerMessage(control, message);
    MKW_GUEST_NEXT(8063DDB4)(ctx);
    if (message == 9502 && g_state.active && IsGuestPointer(control)) {
        SetReconnectIcon(ctx, control - 68);
    }
    if (message == 9502) {
        EightViewMenuAfterPadIcon(ctx, control); // eight_view_menu.cpp: the connect screen's grids
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8063DDB4, LayoutUIControl_SetMessage_8063ddb4, "LayoutUIControl_SetMessage_8063ddb4");

extern "C" void PAD_HLE_StopExtraMotors(); // pad.cpp

void ClearExtraPads() {
    // Their holders aren't updated any more, so their rumble can't stop itself (19-rumble.md).
    PAD_HLE_StopExtraMotors();
    ReturnBorrowedSlot();
    RestoreSwappedGlyph();
    g_extraPads = {};
    g_extraPausePending = 0;
    g_extraStartHeld = {};
}

// Racers 5-8 (pads mode) are local players from the start of the race build, with their screens 4-7
// and hudPlayerIds[4..7] set right after Racedata::InitRace (docs/8-player/16-build-as-local-plan.md).
// The local count (+38) stays as InitRace computed it (4). Everything the game decides at build from
// "local" and "screen" is then its own decision; what that overran or got wrong for racers 5-8 is listed
// in docs/8-player/20-local-parity.md. On by default; MKW_EXP_LOCAL_AT_BUILD=0 builds them as CPUs
// (still driven by their pads), the way it was before.
namespace {
bool LocalAtBuild() {
    static const bool on = [] {
        const char* v = std::getenv("MKW_EXP_LOCAL_AT_BUILD");
        return v == nullptr || std::strcmp(v, "0") != 0; // on by default
    }();
    return on;
}

void MakeSpectatorsLocalAtBuild() {
    if (!LocalAtBuild() || !g_state.active || !PadsForSpectators()) {
        return;
    }
    const uint32_t scenario = RaceScenario();
    if (scenario == 0) {
        return;
    }
    AssignSpectatorScreens();
    for (uint32_t i = 0; i < g_state.spectatedCount && i < PadSlotCount(); ++i) {
        const uint8_t racer = g_state.spectated[i];
        const uint32_t typeAddr = PlayerEntry(scenario, racer) + kPlayerType;
        if (g_madeLocalCount < g_madeLocal.size()) {
            g_madeLocal[g_madeLocalCount++] = {racer, Memory::Read32(typeAddr)};
        }
        Memory::Write32(typeAddr, kTypeLocal);
    }
    RT_LOGF("eight-view", "local at build: racers on screens %u-%u are local players from the start (local count %u)%c",
            g_state.nativeScreens, g_state.nativeScreens + g_state.spectatedCount - 1,
            Memory::Read8(scenario + kLocalCount), 10);
}
} // namespace

// The AI's view of racers 5-8 under MKW_EXP_LOCAL_AT_BUILD. The AI keeps state for at most 4 local
// players (racedata +38, which stays 4): its race sub-object [AI::Manager +132] has a 12-slot CPU
// table at +232 (count +376) and a 4-slot local table at +328 (count +380), 8-byte entries, filled by
// USA 0x807315EC (from AI::Manager::AddKartAIController) according to KartAIController::IsCPU. As
// local players, racers 5-8 went into the local table; the 5th entry landed on the helper pointer at
// +360, and AI::Manager::Init then called slot +24 of a CPUDrivingRace object through it (pc 0,
// lr 0x80731C70, menu route). Init also sizes its CPU work from (racer count - racedata +38).
// So in the AI's tables they stay CPU racers, as they always were (IsRealLocal false, and filed in the
// CPU table by the hook below). That fits both tables and Init's count. Their kart is still driven by their pad (the kart and input are local);
// their AI controller drives it only after the finish (RaceinfoPlayer_EndRace gives it the AI holder).
// Which racers: the ones MakeSpectatorsLocalAtBuild made local (g_madeLocal), while still local. Their
// screen field (+0x5) can't be used: it reads -1 again by the time the AI tables are filled.
namespace {
bool AiSeesAsCpu(uint32_t controller) {
    if (!LocalAtBuild() || !IsGuestPointer(controller)) {
        return false;
    }
    const uint32_t link = Memory::Read32(controller);
    const uint32_t pointers = IsGuestPointer(link) ? Memory::Read32(link) : 0;
    const uint32_t scenario = RaceScenario();
    if (!IsGuestPointer(pointers) || scenario == 0) {
        return false;
    }
    const uint8_t racer = Memory::Read8(pointers + 16);
    if (racer >= kPlayerCount || Memory::Read32(PlayerEntry(scenario, racer) + kPlayerType) != kTypeLocal) {
        return false;
    }
    for (uint32_t i = 0; i < g_madeLocalCount; ++i) {
        if (g_madeLocal[i].first == racer) {
            return true;
        }
    }
    return false;
}
} // namespace

// KartAIController::IsRealLocal (PAL 0x80726290, USA 0x80721E60). Callers: AI::Manager::
// AddKartAIController, AiHolder_getBestPreviousScore and three AI routines (USA 0x8073DE08,
// 0x8073DEEC, 0x8073ED1C). Reached through indirect dispatch: needs LocalBuild.ps1.
extern "C" void KartAIController_IsRealLocal_80726290(CpuContext* ctx) {
    const uint32_t controller = ctx->gpr[3];
    MKW_GUEST_NEXT(80726290)(ctx);
    if (ctx->gpr[3] != 0 && AiSeesAsCpu(controller)) {
        ctx->gpr[3] = 0;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80726290, KartAIController_IsRealLocal_80726290, "KartAIController_IsRealLocal_80726290");

// The AI race sub-object's table fill (PAL 0x807414B8, USA 0x807315EC; called by AI::Manager::
// AddKartAIController for every kart). It files the controller by KartAIController::IsCPU, which reads
// the race scenario type. For racers 5-8 it runs with their type set to CPU and put straight back, so
// they go into the CPU table. Only this call sees the swap: IsCPU itself isn't changed, because
// IsCPU = true elsewhere (AI::Player pre-race, boot_race.cpp's CPU-driving test modes, which hook
// IsCPU) means "the AI drives this kart", and racers 5-8 are pad-driven. Needs LocalBuild.ps1.
extern "C" void AI_RaceTables_Add_807414B8(CpuContext* ctx) {
    const uint32_t controller = ctx->gpr[4];
    if (!AiSeesAsCpu(controller)) {
        MKW_GUEST_NEXT(807414B8)(ctx);
        return;
    }
    // IsCPU (USA 0x80721E1C) reads the race scenario's type live (racedata +0x38 + racer * 0xF0),
    // not the kart status, so the swap is what it sees.
    const uint32_t tables = ctx->gpr[3];
    const uint32_t pointers = Memory::Read32(Memory::Read32(controller));
    const uint8_t racer = Memory::Read8(pointers + 16);
    const uint32_t typeAddr = PlayerEntry(RaceScenario(), racer) + kPlayerType;
    const uint32_t cpuBefore = Memory::Read32(tables + 376);
    Memory::Write32(typeAddr, kTypeCpu);
    MKW_GUEST_NEXT(807414B8)(ctx);
    Memory::Write32(typeAddr, kTypeLocal);
    RT_LOGF("eight-view", "AI tables: racer %u filed in the %s table (cpu %u, local %u)%c", racer + 1u,
            Memory::Read32(tables + 376) > cpuBefore ? "CPU" : "LOCAL", Memory::Read32(tables + 376),
            Memory::Read32(tables + 380), 10);
}
REGISTER_NATIVE_WRAPPER_AS(0x807414B8, AI_RaceTables_Add_807414B8, "AI_RaceTables_Add_807414B8");

// AI::Manager::Init (PAL 0x80739328): one line per race start with the AI race
// sub-object's table counts and the helper at +360 (USA vtable 0x808C5E10 when intact), to check the
// IsCPU fix above on the menu route. Logs only; needs LocalBuild.ps1.
extern "C" void AI_Manager_Init_80739328(CpuContext* ctx) {
    const uint32_t manager = ctx->gpr[3];
    if (g_state.active && IsGuestPointer(manager)) {
        const uint32_t race = Memory::Read32(manager + 132);
        if (IsGuestPointer(race)) {
            const uint32_t helper = Memory::Read32(race + 360);
            const uint32_t vtable = IsGuestPointer(helper) ? Memory::Read32(helper) : 0;
            RT_LOGF("eight-view", "AI init: cpu table %u, local table %u, helper +360 vtable %08X (%s)%c",
                    Memory::Read32(race + 376), Memory::Read32(race + 380), vtable,
                    vtable == 0x808C5E10u ? "intact" : "OVERWRITTEN", 10);
        }
    }
    MKW_GUEST_NEXT(80739328)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80739328, AI_Manager_Init_80739328, "AI_Manager_Init_80739328");


// Racers 5-8 were made local players for the race (MakeSpectatorsLocalAtBuild); the race scenario
// keeps that until the next Racedata::InitRace copies the menu scenario over it, so anything that
// reads it after the race (results, standings) would see local players without a screen. Put the
// CPU type back.
void RestoreRacerTypes() {
    const uint32_t scenario = RaceScenario();
    for (uint32_t i = 0; scenario != 0 && i < g_madeLocalCount; ++i) {
        Memory::Write32(PlayerEntry(scenario, g_madeLocal[i].first) + kPlayerType, g_madeLocal[i].second);
    }
    g_madeLocalCount = 0;
}

// Pause from pads 5-8. Pages::RaceHUD pauses through an input action on pads 1-4 only
// (InitActions), calling RaceHUD::OnPause(page, player) (USA 0x80834F2C), which checks the race can
// be paused and opens the pause page; `player` is stored in the pause page (+68) as the one who
// paused. A Start press on pad 5-8 calls it here, in the HUD's own update
// (RaceHUD::BeforeControlUpdate, USA 0x8083525C), as menu player 5: the pad holds SectionPad slot 4
// while the menu is up (EightViewAfterSectionPadUpdate) and the menu takes 5 players
// (RaceMenu_OnActivate). While a pad is waiting to be reconnected (it holds slot 4), it pauses as
// player 1 instead, and the menu is worked from pads 1-4.
extern "C" void RaceHUD_BeforeControlUpdate_80856cec(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(80856CEC)(ctx);
    if (g_extraPausePending <= 0) {
        return;
    }
    g_extraPausePending = 0;
    if (!g_state.active || g_hudPage == 0 || page != g_hudPage) {
        return;
    }
    const bool slotFree = g_slotPad < 0 || !g_extraPads[static_cast<size_t>(g_slotPad)].disconnected;
    const bool asPlayer5 = slotFree && g_extraPausePad >= 0;
    if (asPlayer5) { // before OnPause: the pause page may activate (RaceMenu_OnActivate) within it
        g_pauseSlotPad = g_extraPausePad;
        g_pauseMenuSeen = false;
        g_pauseWait = 0;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = page;
    ctx->gpr[4] = asPlayer5 ? kBorrowedSlot : 0u;
    MKW_GUEST_FUNC(808569BC)(ctx); // RaceHUD::OnPause
    *ctx = saved;
    RT_LOGF("eight-view", "pads: Start on pad %d paused the race (menu player %u)%c", g_extraPausePad + 5,
            asPlayer5 ? 5u : 1u, 10);
    g_extraPausePad = -1;
}
REGISTER_NATIVE_WRAPPER_AS(0x80856CEC, RaceHUD_BeforeControlUpdate_80856cec, "RaceHUD_BeforeControlUpdate_80856cec");

// Pages::RaceMenu::OnActivate(page): sets the menu's players from the race's local player count
// (Racedata +38): mask (1 << count) - 1 into its ControlsManipulatorManager (+284), and the cursor of
// the player who paused (+68). A pause from pads 5-8 is player 5 (index 4), so the count reads 5 for
// the call; the menu then takes players 1-5. Needs the build shards generated with this hook
// (LocalBuild.ps1): the function is reached through indirect dispatch.
extern "C" void RaceMenu_OnActivate_80859a2c(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    const uint32_t racedata = Memory::Read32(MKW_GADDR(809BD728));
    const bool player5 = g_state.active && g_pauseSlotPad >= 0 && IsGuestPointer(page) &&
        Memory::Read32(page + 68) == kBorrowedSlot && IsGuestPointer(racedata);
    const uint8_t count = player5 ? Memory::Read8(racedata + 38) : 0;
    if (player5 && count < 5) {
        Memory::Write8(racedata + 38, 5);
    }
    MKW_GUEST_NEXT(80859A2C)(ctx);
    if (player5 && count < 5) {
        Memory::Write8(racedata + 38, count);
    }
    if (player5) {
        const uint32_t manager = page + 284; // ControlsManipulatorManager: +4 / +8 the players
        RT_LOGF("eight-view", "pads: pause menu for menu player 5 (players %02X)%c", Memory::Read32(manager + 4), 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80859A2C, RaceMenu_OnActivate_80859a2c, "RaceMenu_OnActivate_80859a2c");

// ---- Item sounds for racers 5-8 ------------------------------------------------------------------
// Item::Player +564 is the racer's screen, copied from the race scenario in Item::Player::Init (USA
// 0x8078E6D4), before racers 5-8 have screens (-1). The item roulette and item-get sounds go through
// Audio::RSARPlayer (USA 0x8070DBA4 and its vtable), only when +564 < 4 (unsigned): in
// Item::Player::Update (USA 0x8078E91C) and two helpers (USA 0x8078F1D8, 0x8078F200). Banked per
// call: for a racer on screen 4-7, +564 holds screen - 4 (so the game's own checks pass), and while
// one of these runs for it EightViewItemSoundBank() is true, which the RSARPlayer hooks in
// eight_view_audio.cpp read as "screen + 4".
namespace {
bool g_itemSoundBank = false;

// Item::Player +24: the racer. Returns whether the call is for a racer on screen 4-7, after setting
// its +564 to its bank index.
bool EnterItemSoundBank(uint32_t itemPlayer) {
    if (!g_state.active || g_state.screens <= 4 || !IsGuestPointer(itemPlayer) || g_itemSoundBank) {
        return false;
    }
    const uint32_t scenario = RaceScenario();
    if (scenario == 0) {
        return false;
    }
    const uint8_t screen = Memory::Read8(PlayerEntry(scenario, Memory::Read8(itemPlayer + 24)) + kPlayerScreen);
    if (screen < 4 || screen > 7) {
        return false;
    }
    Memory::Write32(itemPlayer + 564, screen - 4u);
    g_itemSoundBank = true;
    return true;
}
} // namespace

bool EightViewItemSoundBank() {
    return g_itemSoundBank;
}

extern "C" void ItemPlayer_Update_80797928(CpuContext* ctx) {
    const bool bank = EnterItemSoundBank(ctx->gpr[3]);
    MKW_GUEST_NEXT(80797928)(ctx);
    if (bank) {
        g_itemSoundBank = false;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80797928, ItemPlayer_Update_80797928, "ItemPlayer_Update_80797928");

extern "C" void ItemPlayer_Sound_807981e4(CpuContext* ctx) {
    const bool bank = EnterItemSoundBank(ctx->gpr[3]);
    MKW_GUEST_NEXT(807981E4)(ctx);
    if (bank) {
        g_itemSoundBank = false;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x807981E4, ItemPlayer_Sound_807981e4, "ItemPlayer_Sound_807981e4");

extern "C" void ItemPlayer_Sound_8079820c(CpuContext* ctx) {
    const bool bank = EnterItemSoundBank(ctx->gpr[3]);
    MKW_GUEST_NEXT(8079820C)(ctx);
    if (bank) {
        g_itemSoundBank = false;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8079820C, ItemPlayer_Sound_8079820c, "ItemPlayer_Sound_8079820c");

// RaceinfoPlayer::EndRace (USA 0x8052FCAC): when a racer finishes, the game hands its kart to the
// CPU by pointing +0x48 at its AI holder (Input::Manager +948 + racer * 384), but only for a racer
// with a controller channel (scenario player +0x6 != -1). Racers 5-8 have none (they were set up as
// CPUs), so they kept their pad and stopped after the line. Their kart gets the AI holder here, as
// players 1-4's do.
extern "C" void RaceinfoPlayer_EndRace_805347f4(CpuContext* ctx) {
    const uint32_t info = ctx->gpr[3];
    MKW_GUEST_NEXT(805347F4)(ctx);
    if (!g_state.active || !PadsForSpectators() || !IsGuestPointer(info)) {
        return;
    }
    for (ExtraPad& pad : g_extraPads) {
        if (pad.info != info || !IsGuestPointer(pad.holder) || pad.finished) {
            continue;
        }
        // Whether the pad or (with no pad there) the AI was driving, the AI drives from here on.
        pad.finished = true;
        if (IsGuestPointer(pad.aiHolder)) {
            Memory::Write32(info + kRaceinfoPlayerHolder, pad.aiHolder);
        }
        RT_LOGF("eight-view", "pads: racer %u finished; the CPU drives it now%c", pad.racer + 1, 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x805347F4, RaceinfoPlayer_EndRace_805347f4, "RaceinfoPlayer_EndRace_805347f4");

void EightViewPicksApplyDrift(CpuContext* ctx, uint32_t holder, uint32_t slot); // eight_view_picks.cpp
// RaceinfoPlayer::__ct(this, racer, ...) (USA 0x8052F390).
extern "C" void RaceinfoPlayer_ct_80533ed8(CpuContext* ctx) {
    MKW_GUEST_NEXT(80533ED8)(ctx);
    const uint32_t info = ctx->gpr[3];
    if (!PadsForSpectators() || !IsGuestPointer(info)) {
        return;
    }
    const uint32_t racer = Memory::Read8(info + 8);
    int32_t slot = -1;
    // The course flyover (a race from the menus) is its own scene, built before 8-view is on. Its
    // racers for pads 5-8 get their pads too, so the game's own "a player pressed A: skip the
    // flyover" check (Raceinfo::Update, USA 0x8052E66C, over every racer's +0x48 holder) hears
    // players 5-8 as it hears players 1-4 (audit T7b). Their karts don't move in that scene.
    const bool flyover = !g_state.active;
    if (flyover) {
        slot = FlyoverPadSlot(racer);
    }
    for (uint32_t i = 0; !flyover && i < g_state.spectatedCount && i < 4; ++i) {
        if (g_state.spectated[i] == racer) {
            slot = static_cast<int32_t>(i);
        }
    }
    if (slot < 0 || static_cast<uint32_t>(slot) >= PadSlotCount()) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = kGcnControllerSize;
    MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
    const uint32_t controller = ctx->gpr[3];
    ctx->gpr[3] = kRealHolderSize;
    MKW_GUEST_FUNC(80229DCC)(ctx);
    const uint32_t holder = ctx->gpr[3];
    if (!IsGuestPointer(controller) || !IsGuestPointer(holder)) {
        *ctx = saved;
        RT_LOGF("eight-view", "pads: no memory for player %d's controller%c", slot + 5, 10);
        return;
    }
    ctx->gpr[3] = controller;
    MKW_GUEST_FUNC(8051FFD0)(ctx); // GCNController::__ct
    Memory::Write32(controller + kGcnChannel, 4u + static_cast<uint32_t>(slot));
    ctx->gpr[3] = holder;
    MKW_GUEST_FUNC(805220BC)(ctx); // RealControllerHolder::__ct
    ctx->gpr[3] = holder;
    ctx->gpr[4] = controller;
    ctx->gpr[5] = 0;
    MKW_GUEST_FUNC(80521554)(ctx); // RealControllerHolder::SetController
    // As Input::Manager::InitControllerHolders does for its own holders: +0xC = the controller, and
    // the holder's controller parameters (+0xC8; stick handling for the controller type) filled in
    // with Input::ControllerParams::Fill (USA 0x8051DEF0). Without them the stick was read with
    // default parameters and the karts couldn't hold a straight line. Then PrepareForRace (USA
    // 0x8051D4BC) as for a race.
    // The parameters are looked up per controller channel in a 4-entry table, so they're filled in
    // with the controller reporting channel 0 (channel 4-7 read past the table: the karts oversteered,
    // stick 8/7, and pulled to one side).
    Memory::Write32(holder + 0xC, controller);
    Memory::Write32(controller + kGcnChannel, 0);
    ctx->gpr[3] = holder + 200;
    ctx->gpr[4] = controller;
    MKW_GUEST_FUNC(80522364)(ctx); // Input::ControllerParams::Fill
    ctx->gpr[3] = holder;
    MKW_GUEST_FUNC(80521930)(ctx); // RealControllerHolder::PrepareForRace
    // The rumble parts (+0x20, +0x24; ControllerHolder::CreateRumbleController, USA 0x8051CA48), which
    // the game's own holders have: without them a Bob-omb's camera shake asking the pad to rumble
    // jumped to address 0.
    ctx->gpr[3] = holder;
    MKW_GUEST_FUNC(80520EBC)(ctx); // ControllerHolder::CreateRumbleController
    Memory::Write32(controller + kGcnChannel, 4u + static_cast<uint32_t>(slot));
    *ctx = saved;
    EightViewPicksApplyDrift(ctx, holder, static_cast<uint32_t>(slot)); // the drift type player 5+slot picked
    // MKW_EIGHT_VIEW_PADS_CPU=1 (test): the kart keeps its AI holder, so the CPU drives it while the
    // racer still becomes a local player.
    static const bool s_cpu = std::getenv("MKW_EIGHT_VIEW_PADS_CPU") != nullptr;
    if (!s_cpu) {
        Memory::Write32(info + kRaceinfoPlayerHolder, holder);
    }
    ExtraPad& pad = g_extraPads[static_cast<size_t>(slot)];
    pad = {};
    pad.controller = controller;
    pad.holder = holder;
    pad.info = s_cpu ? 0 : info; // the CPU test mode leaves +0x48 to the AI
    pad.aiHolder = AiHolderFor(racer);
    pad.racer = racer;
    if (flyover) {
        RT_LOGF("eight-view", "pads: racer %u has extra pad %d for the course flyover (player %d's pad in F10)%c",
                racer + 1, slot + 1, slot + 5, 10);
        return;
    }
    RT_LOGF("eight-view", "pads: racer %u (screen %u) driven by extra pad %d (player %d's pad in F10)%c", racer + 1,
            g_state.nativeScreens + static_cast<uint32_t>(slot) + 1, slot + 1, slot + 5, 10);
}
REGISTER_NATIVE_WRAPPER_AS(0x80533ED8, RaceinfoPlayer_ct_80533ed8, "RaceinfoPlayer_ct_80533ed8");

// The status copy GCNController::UpdateImpl asks for (manager, channel, destination).
extern "C" void InputManager_CopyStatus_80524628(CpuContext* ctx) {
    if (g_extraPadUpdating >= 0) {
        if (ctx->gpr[5] == g_extraPadUpdatingController + kGcnStatus) {
            // Same path as ports 1-4: Input::Manager::Update runs the game's PAD::Clamp (USA
            // 0x801AE73C, mode 2) on its 4 statuses after PADRead. Here it runs on a 4-status scratch
            // buffer below the guest stack holding this pad's status, then the result is copied over.
            const uint32_t dest = ctx->gpr[5];
            const uint32_t scratch = (ctx->gpr[1] - 0x100u) & ~0xFu;
            const int32_t err = PAD_HLE_WriteExtraStatus(static_cast<uint32_t>(g_extraPadUpdating), scratch);
            for (uint32_t k = 1; k < 4; ++k) {
                for (uint32_t b = 0; b < 12; b += 4) {
                    Memory::Write32(scratch + k * 12 + b, 0);
                }
                Memory::Write8(scratch + k * 12 + 10, 0xFF); // no controller
            }
            const CpuContext saved = *ctx;
            ctx->gpr[1] = scratch - 0x80u;
            ctx->gpr[3] = scratch;
            ctx->gpr[4] = 2;
            MKW_GUEST_FUNC(801AE7DC)(ctx); // PAD::Clamp
            *ctx = saved;
            for (uint32_t b = 0; b < 12; b += 4) {
                Memory::Write32(dest + b, Memory::Read32(scratch + b));
            }
            // The copy's result as the game's own (Input::Manager::CopyPADStatus, USA 0x805201B4): 0 ok,
            // 2 no controller (PAD error -1; GCNController::UpdateImpl then clears its connected byte
            // +80), 1 any other error.
            g_extraPadErr = err;
            ctx->gpr[3] = err == 0 ? 0u : (err == -1 ? 2u : 1u);
            return;
        }
    }
    MKW_GUEST_NEXT(80524628)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80524628, InputManager_CopyStatus_80524628, "InputManager_CopyStatus_80524628");

// Test switch MKW_TEST_PAD_DROP=N: pad 5 reads as plugged in until N seconds into the race (logic
// steps after GO), then as unplugged for 8 s (real time), to check the reconnect screen without
// unplugging a pad (and without one: a headless run may have none).
bool TestPadDropped(uint32_t pad);
bool TestPadThere(uint32_t pad, bool there) {
    static const bool s_on = std::getenv("MKW_TEST_PAD_DROP") != nullptr;
    return s_on && pad == 0 ? !TestPadDropped(pad) : there;
}

// Test switch MKW_TEST_PAD_START=N: pad 5 presses Start N seconds into the race (the pause menu as
// menu player 5).
bool TestPadStart(uint32_t pad) {
    static const uint32_t s_after = [] {
        const char* v = std::getenv("MKW_TEST_PAD_START");
        return v != nullptr ? static_cast<uint32_t>(std::strtoul(v, nullptr, 10)) : 0u;
    }();
    static bool s_done = false;
    if (s_after == 0 || pad != 0 || s_done || g_countdownSteps < s_after * 60) {
        return false;
    }
    s_done = true;
    RT_LOGF("eight-view", "test: pad 5 presses Start (MKW_TEST_PAD_START)%c", 10);
    return true;
}

bool TestPadDropped(uint32_t pad) {
    static const uint32_t s_after = [] {
        const char* v = std::getenv("MKW_TEST_PAD_DROP");
        return v != nullptr ? static_cast<uint32_t>(std::strtoul(v, nullptr, 10)) : 0u;
    }();
    static std::chrono::steady_clock::time_point s_since{};
    static bool s_started = false;
    if (s_after == 0 || pad != 0) {
        return false;
    }
    if (!s_started) {
        if (g_countdownSteps < s_after * 60) {
            return false;
        }
        s_started = true;
        s_since = std::chrono::steady_clock::now();
        RT_LOGF("eight-view", "test: pad 5 unplugged for 8 s (MKW_TEST_PAD_DROP)%c", 10);
    }
    return std::chrono::steady_clock::now() - s_since < std::chrono::seconds(8);
}


// Updates an extra controller and its holder for pad 5-8 (padIndex 0-3) the way the race loop below
// does, for controllers made outside races (players 5-8's select screens, eight_view_picks.cpp).
// Returns the PAD error of the status read (-1: no pad).
int32_t EightViewUpdateExtraController(CpuContext* ctx, uint32_t padIndex, uint32_t controller, uint32_t holder,
                                       uint32_t manager) {
    if (!IsGuestPointer(controller) || !IsGuestPointer(holder) || padIndex >= 4) {
        return -1;
    }
    const CpuContext saved = *ctx;
    const uint32_t channel = Memory::Read32(controller + kGcnChannel);
    Memory::Write32(controller + kGcnChannel, 0);
    g_extraPadUpdating = static_cast<int32_t>(padIndex);
    g_extraPadUpdatingController = controller;
    g_extraPadErr = -1;
    ctx->gpr[3] = controller;
    MKW_GUEST_FUNC(8051ED14)(ctx); // Input::Controller::Update
    g_extraPadUpdating = -1;
    g_extraPadUpdatingController = 0;
    Memory::Write32(controller + kGcnChannel, channel);
    const int32_t err = g_extraPadErr;
    const uint32_t vtable = Memory::Read32(holder);
    const uint32_t update = IsGuestPointer(vtable) ? Memory::Read32(vtable + 0xC) : 0;
    if (IsGuestPointer(update)) {
        ctx->gpr[3] = holder;
        ctx->gpr[4] = Memory::Read8(manager + 0x4154);
        ctx->gpr[12] = update;
        ctx->ctr = update;
        InvokeIndirectCpu(update, ctx);
    }
    *ctx = saved;
    return err;
}

void EightViewPicksAfterInputUpdate(CpuContext* ctx, uint32_t manager); // eight_view_picks.cpp
// Input::Manager::Update(manager).
namespace {
// Extra pad i's controller update (Input::Controller::Update), as Input::Manager::Update does for its
// own: reporting channel 0 meanwhile, with the status copy answered with pad 5+i's (see
// InputManager_CopyStatus). Leaves g_extraPadErr = that pad's PAD error (-1: none there).
void UpdateExtraController(CpuContext* ctx, uint32_t i) {
    const ExtraPad& pad = g_extraPads[i];
    const uint32_t channel = Memory::Read32(pad.controller + kGcnChannel);
    Memory::Write32(pad.controller + kGcnChannel, 0);
    g_extraPadUpdating = static_cast<int32_t>(i);
    g_extraPadUpdatingController = pad.controller;
    g_extraPadErr = -1;
    ctx->gpr[3] = pad.controller;
    MKW_GUEST_FUNC(8051ED14)(ctx); // Input::Controller::Update
    g_extraPadUpdating = -1;
    g_extraPadUpdatingController = 0;
    Memory::Write32(pad.controller + kGcnChannel, channel);
}

// Then its holder's (vtable +0xC, with the manager's flag byte +0x4154).
void UpdateExtraHolder(CpuContext* ctx, uint32_t manager, uint32_t i) {
    const uint32_t holder = g_extraPads[i].holder;
    const uint32_t vtable = Memory::Read32(holder);
    const uint32_t update = IsGuestPointer(vtable) ? Memory::Read32(vtable + 0xC) : 0;
    if (IsGuestPointer(update)) {
        ctx->gpr[3] = holder;
        ctx->gpr[4] = Memory::Read8(manager + 0x4154);
        ctx->gpr[12] = update;
        ctx->ctr = update;
        InvokeIndirectCpu(update, ctx);
    }
}

void UpdateExtraPadInput(CpuContext* ctx, uint32_t manager, uint32_t i) {
    UpdateExtraController(ctx, i);
    UpdateExtraHolder(ctx, manager, i);
}
} // namespace

namespace {
void InputManagerUpdateBody(CpuContext* ctx) {
    const uint32_t manager = ctx->gpr[3];
    MKW_GUEST_NEXT(805238F0)(ctx);
    EightViewPicksAfterInputUpdate(ctx, manager); // players 5-8's select screens
    if (!PadsForSpectators()) {
        return;
    }
    // Before 8-view is on, the only extra pads are the course flyover's (RaceinfoPlayer_ct): their
    // controllers and holders are updated, so A can skip the flyover, and nothing else (no driver
    // switching, no pause: the flyover has neither).
    const bool flyover = !g_state.active;
    if (flyover) {
        const CpuContext saved = *ctx;
        for (uint32_t i = 0; i < 4; ++i) {
            const ExtraPad& pad = g_extraPads[i];
            if (IsGuestPointer(pad.controller) && IsGuestPointer(pad.holder)) {
                UpdateExtraPadInput(ctx, manager, i);
            }
        }
        *ctx = saved;
        return;
    }
    // Racers 5-8 are local players from the race build (MakeSpectatorsLocalAtBuild): the game itself
    // sets their kart flags, voice (CharacterActor::Link: +1786, +1773, +1785, finish lines) and kart
    // sounds (KartActor::Link: +179, +224). The after-the-build flip that patched those for CPU-built
    // racers is gone (docs/8-player/20-local-parity.md). With MKW_EXP_LOCAL_AT_BUILD=0 they stay
    // CPU-type racers driven by their pads.
    if (g_extraPausePending > 0) {
        --g_extraPausePending;
    }
    const CpuContext saved = *ctx;
    for (uint32_t i = 0; i < 4; ++i) {
        const ExtraPad& pad = g_extraPads[i];
        if (!IsGuestPointer(pad.controller) || !IsGuestPointer(pad.holder)) {
            continue;
        }
        UpdateExtraController(ctx, i);
        // No pad for this player from the start: the racer is a CPU, so a missing player can't leave
        // a kart on the grid and the race waiting for it forever. A pad that drops out mid-race pauses
        // the race instead, as in the base game (see UpdateExtraPadDriver).
        // Only "no controller" counts: other errors (not ready, transfer) are momentary.
        UpdateExtraPadDriver(g_extraPads[i], TestPadThere(i, g_extraPadErr != -1));
        // Start pauses the race, as on pads 1-4 (opened in the HUD's own update, see below).
        const bool start = (Memory::Read16(pad.controller + kGcnStatus) & kPadStart) != 0 || TestPadStart(i);
        if (start && !g_extraStartHeld[i]) {
            g_extraPausePending = 3;
            g_extraPausePad = static_cast<int32_t>(i);
        }
        g_extraStartHeld[i] = start;
        UpdateExtraHolder(ctx, manager, i);
    }
    *ctx = saved;
}
} // namespace

void RaceInputsAfterInputUpdate(uint32_t manager); // race_determinism.cpp: record / play back racers' inputs
extern "C" void InputManager_Update_805238f0(CpuContext* ctx) {
    const uint32_t manager = ctx->gpr[3];
    InputManagerUpdateBody(ctx);
    RaceInputsAfterInputUpdate(manager); // after every holder, players 5-8's included
}
REGISTER_NATIVE_WRAPPER_AS(0x805238F0, InputManager_Update_805238f0, "InputManager_Update_805238f0");


// Rumble for players 5-8 (docs/8-player/19-rumble.md). The game's own rumble code runs on their
// holders as on players 1-4's: ControllerHolder::RequestRumble picks the pattern, the holder's
// RumbleController (+0x20, +0x24) plays it in the holder update, and the controller's
// GCNController::ActivateRumble ends in PAD::ControlMotor with its channel 4-7, which pad.cpp sends to
// that player's pad. Nothing here changes a request.
//
// Guard: an earlier build reached address 0 from a Bob-omb's camera shake through these holders (cause
// never caught). So a request on an extra holder's rumble part only goes ahead when the holder is
// whole: its controller (+4) is the pad's GCNController and both rumble parts are there. Otherwise it
// is dropped and logged once, with the caller. Both request entries are covered
// (Input::RumbleController::Request(KRMEntry), USA 0x80521500, and Request(float), USA 0x80521600,
// which ControllerHolder::RequestRumble and RequestRumbleByDuration call directly).
// MKW_EIGHT_VIEW_RUMBLE=0 drops every players 5-8 rumble request, as before.
namespace {
// The extra pad whose holder owns this RumbleController, or null.
const ExtraPad* ExtraRumbleOwner(uint32_t rumble) {
    for (const ExtraPad& pad : g_extraPads) {
        if (IsGuestPointer(pad.holder) &&
            (Memory::Read32(pad.holder + 0x20) == rumble || Memory::Read32(pad.holder + 0x24) == rumble)) {
            return &pad;
        }
    }
    return nullptr;
}

// True when the request may go ahead.
bool ExtraRumbleAllowed(CpuContext* ctx, const char* entry) {
    const ExtraPad* pad = ExtraRumbleOwner(ctx->gpr[3]);
    if (pad == nullptr) {
        return true; // not players 5-8's
    }
    static const bool s_on = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_RUMBLE");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    if (!s_on) {
        return false;
    }
    const uint32_t controller = Memory::Read32(pad->holder + 4);
    const uint32_t vtable = IsGuestPointer(controller) ? Memory::Read32(controller) : 0;
    const bool whole = controller == pad->controller && IsGuestPointer(vtable) &&
                       IsGuestPointer(Memory::Read32(pad->holder + 0x20)) &&
                       IsGuestPointer(Memory::Read32(pad->holder + 0x24));
    if (!whole) {
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            RT_LOGF("eight-view",
                    "rumble: dropped a %s request for racer %u (holder %08X, controller +4 %08X, expected %08X, "
                    "vtable %08X, parts %08X/%08X, LR %08X)%c",
                    entry, pad->racer + 1, pad->holder, controller, pad->controller, vtable,
                    Memory::Read32(pad->holder + 0x20), Memory::Read32(pad->holder + 0x24),
                    static_cast<uint32_t>(ctx->lr), 10);
        }
        return false;
    }
    return true;
}
} // namespace
extern "C" void RumbleController_RequestEntry_80525974(CpuContext* ctx) {
    if (!ExtraRumbleAllowed(ctx, "pattern")) {
        ctx->gpr[3] = 0; // no rumble started (RequestRumble then leaves the holder's pattern as it was)
        return;
    }
    MKW_GUEST_NEXT(80525974)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80525974, RumbleController_RequestEntry_80525974, "RumbleController_RequestEntry_80525974");
extern "C" void RumbleController_Request_80525a74(CpuContext* ctx) {
    if (!ExtraRumbleAllowed(ctx, "strength")) {
        ctx->gpr[3] = 0;
        return;
    }
    MKW_GUEST_NEXT(80525A74)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80525A74, RumbleController_Request_80525a74, "RumbleController_Request_80525a74");

// Main menu: 5-8 player buttons.
//
// The main menu (Pages::MainMenu) builds its Multiplayer box in CreateControl(page, 1) (USA
// 0x80830F6C): a control group (page +1732 + 372) of three PushButtons, loaded from Title.szs
// button/ctrl/TopMenuMulti.brctr with the variants ButtonMulti2P/3P/4P (button ids 1-3, kept at
// page +3220 + 4 * id). OnButtonClick (USA 0x80831AF8) turns id 1-3 into a local player count of
// id + 1 (MainMenu::ResetSectionParamsAndRacedataScenario1) and goes to the multiplayer section
// (0x54). This adds a "5-8 Players" button to the box, which turns the four buttons into 5-8 Players
// (ids 8-11, which the game's own handler ignores), built the way the 4P button is. Clicking one runs the
// 4P click (4 players join as usual) and records the pick, which turns this mode on for the race
// with players 5-N on pads 5-8. Their text is the 4P text ("4", a size tag, "Players") with the
// digit changed, given out under message ids the BMG lookups below answer.
namespace {
constexpr uint32_t kMainMenuGroups = 1732;
constexpr uint32_t kMainMenuGroupSize = 372;
constexpr uint32_t kMainMenuButtons = 3220; // button pointers by id
constexpr uint32_t kPushButtonWrapper = 24; // the PushButton inside its 620-byte allocation
constexpr uint32_t kPushButtonSize = 620;
constexpr uint32_t kPushButtonId = 576;
constexpr uint32_t kFirstExtraButtonId = 8;
constexpr uint32_t kFourPlayersMessage = 0x900;
constexpr uint32_t kExtraMessageBase = 0x00EE0000; // + player count
constexpr uint32_t kSyntheticIndex = 0x40000000;   // | (index of the 4P text << 4) | player count

bool g_buildingMulti = false;
std::array<uint32_t, 6> g_multiLoadArgs{}; // PushButton::Load r4-r9 of the last Multiplayer button
bool g_multiLoadSeen = false;
uint32_t g_multiCropName = 0;
std::array<double, 4> g_multiCrop{};
bool g_multiCropSeen = false;
uint32_t g_extraTextBuffer = 0; // 10 x 256 bytes in the system heap: 4 button texts, 4 instructions, the 5-8 button's text and instruction
int32_t g_lastExtraButton = -1;    // 5-8 player button last clicked (0-3), to select it again
uint32_t g_instructionPlayers = 0; // while the instruction line is set for a 5-8 player button
constexpr uint32_t kSyntheticInstruction = 0x20000000; // with kSyntheticIndex: instruction text
constexpr uint32_t kExtraTextSlot = 256;
std::array<uint32_t, 4> g_extraButtons{}; // this page's 5-8 player buttons
uint32_t g_extraButtonsPage = 0;

// The in-box layout:
// the Multiplayer box holds four buttons, 2, 3, 4 Players and "5-8 Players". Clicking 5-8 turns the
// same four buttons into 5, 6, 7 and 8 Players (their ids and texts change; nothing is hidden or
// added, so moving between them stays the game's own); B turns them back.
constexpr uint32_t kMoreButtonId = 12;
constexpr uint32_t kMorePlayers = 9; // the "player count" that stands for the 5-8 button's texts
bool g_moreMode = false;
std::array<uint32_t, 4> g_boxButtons{};    // 2P, 3P, 4P (the game's) and 5-8 (ours)
std::array<uint32_t, 3> g_gameMessages{};  // the 2P, 3P, 4P buttons' own texts
std::vector<std::pair<uint32_t, uint32_t>> g_multiMessages; // (control, message) set while building
uint32_t g_extraButtonsFourP = 0;
uint32_t g_extraButtonsThreeP = 0;
} // namespace

// PushButton::Load(button, dir, ctrl, variant, playerFlags, ...): remember the Multiplayer buttons'.
extern "C" void PushButton_Load_805bd518(CpuContext* ctx) {
    if (g_buildingMulti) {
        for (uint32_t i = 0; i < g_multiLoadArgs.size(); ++i) {
            g_multiLoadArgs[i] = ctx->gpr[4 + i];
        }
        g_multiLoadSeen = true;
    }
    MKW_GUEST_NEXT(805BD518)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805BD518, PushButton_Load_805bd518, "PushButton_Load_805bd518");

// LayoutUIControl::CropMovie(control, pane, 4 floats): the part of the menu movie a button shows.
extern "C" void LayoutUIControl_CropMovie_8063e5c4(CpuContext* ctx) {
    if (g_buildingMulti) {
        g_multiCropName = ctx->gpr[4];
        for (uint32_t i = 0; i < 4; ++i) {
            g_multiCrop[i] = ctx->fpr[1 + i].d;
        }
        g_multiCropSeen = true;
    }
    MKW_GUEST_NEXT(8063E5C4)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8063E5C4, LayoutUIControl_CropMovie_8063e5c4, "LayoutUIControl_CropMovie_8063e5c4");

// UIControl::InitControlGroup(group, count): room for the four extra buttons in the Multiplayer group.
extern "C" void UIControl_InitControlGroup_8063d268(CpuContext* ctx) {
    if (g_buildingMulti && ctx->gpr[4] == 3) {
        ctx->gpr[4] = 4;
    }
    MKW_GUEST_NEXT(8063D268)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8063D268, UIControl_InitControlGroup_8063d268, "UIControl_InitControlGroup_8063d268");

namespace {
// A control's position (UIControl): +0x4 its own (translation x, y, z, scale x, y) relative to its
// parent, +0x1C the same in screen terms (parent applied), worked out when the button is loaded, so
// both are set. The 4P button gives the parent's offset and scale.
constexpr uint32_t kControlPos = 0x4;
constexpr uint32_t kControlScreenPos = 0x1C;

// A control's own place and size, and its screen place and size from its parent's (taken from a
// reference control with the same parent).
void SetControlPlace(uint32_t button, float x, float y, float sx, float sy, float parentX, float parentY,
                     float parentScale) {
    Memory::WriteFloat32(button + kControlPos, x);
    Memory::WriteFloat32(button + kControlPos + 4, y);
    Memory::WriteFloat32(button + kControlPos + 0xC, sx);
    Memory::WriteFloat32(button + kControlPos + 0x10, sy);
    Memory::WriteFloat32(button + kControlScreenPos, parentX + x * parentScale);
    Memory::WriteFloat32(button + kControlScreenPos + 4, parentY + y * parentScale);
    Memory::WriteFloat32(button + kControlScreenPos + 0xC, sx * parentScale);
    Memory::WriteFloat32(button + kControlScreenPos + 0x10, sy * parentScale);
}

// The four box buttons side by side where the game's three were: the same total width, each at
// 3/4 of its size (uniform, so the text and the movie in it keep their shape), centred on the 3P
// button's place.
void PlaceBoxButtons(uint32_t twoP, uint32_t threeP, uint32_t fourP, uint32_t more) {
    const float x3 = Memory::ReadFloat32(threeP + kControlPos);
    const float y3 = Memory::ReadFloat32(threeP + kControlPos + 4);
    const float sx = Memory::ReadFloat32(threeP + kControlPos + 0xC);
    const float sy = Memory::ReadFloat32(threeP + kControlPos + 0x10);
    const float step = Memory::ReadFloat32(fourP + kControlPos) - x3;
    if (!(sx > 0.0f) || !(step > 0.0f)) {
        return;
    }
    const float parentScale = Memory::ReadFloat32(threeP + kControlScreenPos + 0xC) / sx;
    const float parentX = Memory::ReadFloat32(threeP + kControlScreenPos) - x3 * parentScale;
    const float parentY = Memory::ReadFloat32(threeP + kControlScreenPos + 4) - y3 * parentScale;
    constexpr float k = 0.75f;
    const uint32_t buttons[4] = {twoP, threeP, fourP, more};
    for (uint32_t i = 0; i < 4; ++i) {
        const float x = x3 + (static_cast<float>(i) - 1.5f) * step * k;
        SetControlPlace(buttons[i], x, y3, sx * k, sy * k, parentX, parentY, parentScale);
    }
}

// Moves player 1's cursor to a button with PushButton::Select (USA 0x805B5EA0, PAL 0x805BDB44): it
// leaves a request in the menu input manager (button +432, per player +168), which moves the cursor
// on its next update and deselects the old button the usual way. (The page's select call, vtable
// +120, lights the new button directly and left the old one lit too.)
void MoveCursorTo(CpuContext* ctx, uint32_t button) {
    if (!IsGuestPointer(button) || !IsGuestPointer(Memory::Read32(button + 432))) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = button;
    ctx->gpr[4] = 0; // player 1
    MKW_GUEST_FUNC(805BDB44)(ctx); // PushButton::Select
    *ctx = saved;
}

// Turns the box's four buttons into 5-8 Players (on) or back into 2, 3, 4 and 5-8 Players.
void SetMoreMode(CpuContext* ctx, bool on) {
    for (const uint32_t b : g_boxButtons) {
        if (!IsGuestPointer(b)) {
            return;
        }
    }
    g_moreMode = on;
    const CpuContext saved = *ctx;
    for (uint32_t k = 0; k < 4; ++k) {
        const uint32_t button = g_boxButtons[k];
        const uint32_t id = on ? kFirstExtraButtonId + k : (k < 3 ? k + 1 : kMoreButtonId);
        const uint32_t message = on ? kExtraMessageBase + 5 + k
                                    : (k < 3 ? g_gameMessages[k] : kExtraMessageBase + kMorePlayers);
        Memory::Write32(button + kPushButtonId, id);
        ctx->gpr[3] = button;
        ctx->gpr[4] = message;
        ctx->gpr[5] = 0;
        MKW_GUEST_FUNC(8063DDB4)(ctx); // LayoutUIControl::SetMessage
    }
    *ctx = saved;
}
} // namespace

void NoteMultiplayerMessage(uint32_t control, uint32_t message) {
    if (g_buildingMulti) {
        g_multiMessages.emplace_back(control, message);
    }
}

// Pages::MainMenu::CreateControl(page, group index).
extern "C" void MainMenu_CreateControl_80850580(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    const uint32_t which = ctx->gpr[4];
    if (which != 1) {
        MKW_GUEST_NEXT(80850580)(ctx);
        return;
    }
    g_buildingMulti = true;
    g_multiLoadSeen = false;
    g_multiCropSeen = false;
    g_multiMessages.clear();
    g_moreMode = false;
    g_boxButtons = {};
    MKW_GUEST_NEXT(80850580)(ctx);
    g_buildingMulti = false;
    const uint32_t fourP = Memory::Read32(page + kMainMenuButtons + 3 * 4);
    const uint32_t threeP = Memory::Read32(page + kMainMenuButtons + 2 * 4);
    if (!g_multiLoadSeen || !IsGuestPointer(fourP) || !IsGuestPointer(threeP)) {
        RT_LOGF("eight-view", "menu: 5-8 player buttons not added (no 4P button)%c", 10);
        return;
    }
    const uint32_t fourPWrapper = fourP - kPushButtonWrapper;
    const uint32_t group = page + kMainMenuGroups + kMainMenuGroupSize;
    const CpuContext saved = *ctx;
    for (uint32_t k = 0; k < 1u; ++k) {
        ctx->gpr[3] = kPushButtonSize;
        MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
        const uint32_t wrapper = ctx->gpr[3];
        if (!IsGuestPointer(wrapper)) {
            break;
        }
        const uint32_t button = wrapper + kPushButtonWrapper;
        Memory::Write32(wrapper, Memory::Read32(fourPWrapper));
        Memory::Write8(wrapper + 12, 0);
        Memory::Write32(wrapper + 16, 0);
        ctx->gpr[3] = button;
        MKW_GUEST_FUNC(805BD3A8)(ctx); // PushButton::__ct
        Memory::Write32(wrapper, Memory::Read32(fourPWrapper));
        Memory::Write32(button, Memory::Read32(fourP));
        ctx->gpr[3] = group;
        ctx->gpr[4] = 3 + k;
        ctx->gpr[5] = button;
        MKW_GUEST_FUNC(8063D278)(ctx); // UIControl::AddControl
        ctx->gpr[3] = button;
        for (uint32_t i = 0; i < g_multiLoadArgs.size(); ++i) {
            ctx->gpr[4 + i] = g_multiLoadArgs[i];
        }
        MKW_GUEST_FUNC(805BD518)(ctx); // PushButton::Load (as the 4P button)
        ctx->gpr[3] = page;
        ctx->gpr[4] = button;
        const uint32_t setup = Memory::Read32(Memory::Read32(page) + 140);
        ctx->ctr = setup;
        InvokeIndirectCpu(setup, ctx); // the page's button setup, as for its own
        Memory::Write32(button + kPushButtonId, kMoreButtonId);
        if (g_multiCropSeen) {
            ctx->gpr[3] = button;
            ctx->gpr[4] = g_multiCropName;
            for (uint32_t i = 0; i < 4; ++i) {
                ctx->fpr[1 + i].d = g_multiCrop[i];
            }
            MKW_GUEST_FUNC(8063E5C4)(ctx); // LayoutUIControl::CropMovie
        }
        ctx->gpr[3] = button;
        ctx->gpr[4] = kExtraMessageBase + kMorePlayers;
        ctx->gpr[5] = 0;
        MKW_GUEST_FUNC(8063DDB4)(ctx); // LayoutUIControl::SetMessage
        g_boxButtons[3] = button;
    }
    g_extraButtonsPage = page;
    g_extraButtonsFourP = fourP;
    g_extraButtonsThreeP = threeP;
    if (IsGuestPointer(g_boxButtons[3])) {
        const uint32_t twoP = Memory::Read32(page + kMainMenuButtons + 1 * 4);
        g_boxButtons[0] = twoP;
        g_boxButtons[1] = threeP;
        g_boxButtons[2] = fourP;
        // Their own texts, to put back after 5-8 mode (the 4P text is message 0x900; the others
        // are taken from what the page set while building, else the two before it).
        for (uint32_t k = 0; k < 3; ++k) {
            g_gameMessages[k] = kFourPlayersMessage - (2 - k);
            for (const auto& [control, message] : g_multiMessages) {
                if (control == g_boxButtons[k]) {
                    g_gameMessages[k] = message;
                }
            }
        }
        g_extraButtons = g_boxButtons; // in 5-8 mode they are the 5, 6, 7, 8 Players buttons
        PlaceBoxButtons(twoP, threeP, fourP, g_boxButtons[3]);
        // Back from a 5-8 player race: the box opens in 5-8 mode (MainMenu::OnActivate then
        // selects the button last clicked).
        if (g_lastExtraButton >= 0 && g_menuPlayers >= 5) {
            SetMoreMode(ctx, true);
        }
    }
    *ctx = saved;
    RT_LOGF("eight-view", "menu: added the 5-8 player %s (2P/3P/4P texts %X %X %X)%c",
            "button in the Multiplayer box", g_gameMessages[0], g_gameMessages[1],
            g_gameMessages[2], 10);
}
REGISTER_NATIVE_WRAPPER_AS(0x80850580, MainMenu_CreateControl_80850580, "MainMenu_CreateControl_80850580");

// Pages::MainMenu::OnButtonClick(page, button, ...): record the player count; 5-8 click as 4P.
extern "C" void MainMenu_OnButtonClick_8085110c(CpuContext* ctx) {
    const uint32_t button = ctx->gpr[4];
    const uint32_t id = IsGuestPointer(button) ? Memory::Read32(button + kPushButtonId) : 0;
    if (id == kMoreButtonId) {
        // 5-8 Players: the box's buttons become 5, 6, 7 and 8 Players, the cursor on 5.
        SetMoreMode(ctx, true);
        MoveCursorTo(ctx, g_boxButtons[0]);
        RT_LOGF("eight-view", "menu: 5-8 Players opened%c", 10);
        return;
    }
    if (id >= kFirstExtraButtonId && id < kFirstExtraButtonId + 4) {
        g_menuPlayers = 5 + (id - kFirstExtraButtonId);
        g_lastExtraButton = static_cast<int32_t>(id - kFirstExtraButtonId);
        RT_LOGF("eight-view", "menu: %u players picked (4 on the menus, %u on pads 5-8)%c", g_menuPlayers,
                g_menuPlayers - 4, 10);
        Memory::Write32(button + kPushButtonId, 3);
        MKW_GUEST_NEXT(8085110C)(ctx);
        Memory::Write32(button + kPushButtonId, id);
        return;
    }
    g_menuPlayers = id >= 1 && id <= 3 ? id + 1 : 0;
    g_lastExtraButton = -1;
    MKW_GUEST_NEXT(8085110C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8085110C, MainMenu_OnButtonClick_8085110c, "MainMenu_OnButtonClick_8085110c");

// eight_view_menu.cpp's custom menu texts: each answers for its own ids and indexes first.
bool EightViewMenuGetMsgId(CpuContext* ctx);
bool EightViewMenuGetMessageById(CpuContext* ctx);
bool EightViewMenuGetFontIndex(CpuContext* ctx);

// BMGHolder::GetMsgId(holder, message id) -> index: the extra buttons' ids get an index that
// carries the 4P text's index and the player count.
extern "C" void BMGHolder_GetMsgId_805f8c88(CpuContext* ctx) {
    if (EightViewMenuGetMsgId(ctx)) {
        return;
    }
    const uint32_t message = ctx->gpr[4];
    if (g_instructionPlayers != 0) {
        // The instruction line of a 5-8 player button: the 4P button's line is looked up; its index
        // is kept for the text attributes and the text is replaced.
        MKW_GUEST_NEXT(805F8C88)(ctx);
        const int32_t index = static_cast<int32_t>(ctx->gpr[3]);
        if (index >= 0) {
            ctx->gpr[3] = kSyntheticIndex | kSyntheticInstruction | (static_cast<uint32_t>(index) << 4) | g_instructionPlayers;
        }
        return;
    }
    if (message < kExtraMessageBase + 5 || message > kExtraMessageBase + kMorePlayers) {
        MKW_GUEST_NEXT(805F8C88)(ctx);
        return;
    }
    ctx->gpr[4] = kFourPlayersMessage;
    MKW_GUEST_NEXT(805F8C88)(ctx);
    const int32_t index = static_cast<int32_t>(ctx->gpr[3]);
    ctx->gpr[3] = index < 0 ? 0xFFFFFFFFu
                            : kSyntheticIndex | (static_cast<uint32_t>(index) << 4) | (message - kExtraMessageBase);
}
REGISTER_NATIVE_WRAPPER_AS(0x805F8C88, BMGHolder_GetMsgId_805f8c88, "BMGHolder_GetMsgId_805f8c88");

// BMGHolder::GetMessageById(holder, index) -> text: the 4P text with its digit changed.
extern "C" void BMGHolder_GetMessageById_805f8cf0(CpuContext* ctx) {
    if (EightViewMenuGetMessageById(ctx)) {
        return;
    }
    const uint32_t index = ctx->gpr[4];
    if ((index & 0xC0000000u) != kSyntheticIndex) {
        MKW_GUEST_NEXT(805F8CF0)(ctx);
        return;
    }
    const uint32_t players = index & 0xFu;
    const bool instruction = (index & kSyntheticInstruction) != 0;
    ctx->gpr[4] = (index & 0x0FFFFFF0u) >> 4;
    MKW_GUEST_NEXT(805F8CF0)(ctx);
    const uint32_t text = ctx->gpr[3];
    if (!IsGuestPointer(text) || players < 5 || players > kMorePlayers) {
        return;
    }
    if (g_extraTextBuffer == 0) {
        const CpuContext saved = *ctx;
        MKW_GUEST_FUNC(80008E84)(ctx); // RKSystem::GetStaticInstance
        const uint32_t heap = Memory::Read32(ctx->gpr[3] + 100); // system heap
        ctx->gpr[3] = 10 * kExtraTextSlot; // 4 button texts, 4 instructions, the 5-8 button's two
        ctx->gpr[4] = 4;
        ctx->gpr[5] = heap;
        MKW_GUEST_FUNC(80229814)(ctx); // EGG::Heap::Alloc
        g_extraTextBuffer = IsGuestPointer(ctx->gpr[3]) ? ctx->gpr[3] : 0;
        *ctx = saved;
        if (g_extraTextBuffer == 0) {
            return;
        }
    }
    if (instruction) {
        char line[128];
        if (players == kMorePlayers) {
            std::snprintf(line, sizeof(line), "Race with 5 to 8 players. Players 5-8 use extra controllers.");
        } else if (players == 5) {
            std::snprintf(line, sizeof(line), "Race with 5 players. Player 5 uses an extra controller.");
        } else {
            std::snprintf(line, sizeof(line), "Race with %u players. Players 5-%u use extra controllers.", players, players);
        }
        const uint32_t out = g_extraTextBuffer + (players == kMorePlayers ? 9 : 4 + players - 5) * kExtraTextSlot;
        uint32_t i = 0;
        for (; line[i] != 0; ++i) {
            Memory::Write16(out + i * 2, static_cast<uint16_t>(line[i]));
        }
        Memory::Write16(out + i * 2, 0);
        ctx->gpr[3] = out;
        return;
    }
    const uint32_t out = g_extraTextBuffer + (players == kMorePlayers ? 8 : players - 5) * kExtraTextSlot;
    // Copy up to the terminating 0; a tag (0x1A, then its length in bytes in the next unit's high
    // byte) is copied whole, as its parameters can hold zeros. The leading '4' becomes the player
    // count ("5-8" for the 5-8 Players button).
    uint32_t i = 0;
    uint32_t o = 0;
    while (i < 31 && o < 120) {
        const uint16_t c = Memory::Read16(text + i * 2);
        if (c == 0) {
            break;
        }
        uint32_t units = 1;
        if (c == 0x1A) {
            units = std::max<uint32_t>(2u, (Memory::Read16(text + i * 2 + 2) >> 8) / 2u);
        }
        for (uint32_t u = 0; u < units && i < 31; ++u, ++i) {
            const uint16_t v = Memory::Read16(text + i * 2);
            if (i == 0 && v == '4' && players == kMorePlayers) {
                Memory::Write16(out + o++ * 2, '5');
                Memory::Write16(out + o++ * 2, '-');
                Memory::Write16(out + o++ * 2, '8');
            } else {
                Memory::Write16(out + o++ * 2, i == 0 && v == '4' ? static_cast<uint16_t>('0' + players) : v);
            }
        }
    }
    Memory::Write16(out + o * 2, 0);
    ctx->gpr[3] = out;
}
REGISTER_NATIVE_WRAPPER_AS(0x805F8CF0, BMGHolder_GetMessageById_805f8cf0, "BMGHolder_GetMessageById_805f8cf0");

// BMGHolder::GetFontIndex(holder, index): the 4P text's attributes.
extern "C" void BMGHolder_GetFontIndex_805f8d2c(CpuContext* ctx) {
    if (EightViewMenuGetFontIndex(ctx)) {
        return;
    }
    const uint32_t index = ctx->gpr[4];
    if ((index & 0xC0000000u) == kSyntheticIndex) {
        ctx->gpr[4] = (index & 0x0FFFFFF0u) >> 4;
    }
    MKW_GUEST_NEXT(805F8D2C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805F8D2C, BMGHolder_GetFontIndex_805f8d2c, "BMGHolder_GetFontIndex_805f8d2c");


// Pages::MainMenu::OnExternalButtonSelect(page, button, ...): the instruction line for a button,
// from a table by button id (ids 8-11 would read past it). A 5-8 player button gets the 4P button's
// line with its own text (see BMGHolder::GetMsgId above).
extern "C" void MainMenu_OnExternalButtonSelect_8085151c(CpuContext* ctx) {
    const uint32_t button = ctx->gpr[4];
    const uint32_t id = IsGuestPointer(button) ? Memory::Read32(button + kPushButtonId) : 0;
    if ((id < kFirstExtraButtonId || id >= kFirstExtraButtonId + 4) && id != kMoreButtonId) {
        MKW_GUEST_NEXT(8085151C)(ctx);
        return;
    }
    g_instructionPlayers = id == kMoreButtonId ? kMorePlayers : 5 + (id - kFirstExtraButtonId);
    Memory::Write32(button + kPushButtonId, 3);
    MKW_GUEST_NEXT(8085151C)(ctx);
    Memory::Write32(button + kPushButtonId, id);
    g_instructionPlayers = 0;
}
REGISTER_NATIVE_WRAPPER_AS(0x8085151C, MainMenu_OnExternalButtonSelect_8085151c, "MainMenu_OnExternalButtonSelect_8085151c");

// Pages::MainMenu::OnActivate(page): it selects the button last clicked, by the id the click stored
// (the 4P id for a 5-8 player button, which clicks as 4P). Select the 5-8 player button instead,
// with the page's own select call (vtable +120, as OnActivate uses).
extern "C" void MainMenu_OnActivate_80850db0(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(80850DB0)(ctx);
    if (g_lastExtraButton < 0 || page != g_extraButtonsPage || g_menuPlayers < 5) {
        return;
    }
    const uint32_t button = g_extraButtons[static_cast<uint32_t>(g_lastExtraButton)];
    if (!IsGuestPointer(button)) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = page;
    ctx->gpr[4] = button;
    const uint32_t select = Memory::Read32(Memory::Read32(page) + 120);
    ctx->ctr = select;
    InvokeIndirectCpu(select, ctx);
    *ctx = saved;
}
REGISTER_NATIVE_WRAPPER_AS(0x80850DB0, MainMenu_OnActivate_80850db0, "MainMenu_OnActivate_80850db0");

// Pages::MainMenu::OnBackPress(page, ...) (USA 0x80832098): in 5-8 mode, B turns the box's buttons
// back into 2, 3, 4 and 5-8 Players (with 5-8 selected) instead of leaving the main menu.
extern "C" void MainMenu_OnBackPress_808516ac(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    if (g_moreMode && page == g_extraButtonsPage) {
        SetMoreMode(ctx, false);
        MoveCursorTo(ctx, g_boxButtons[3]); // back on 5-8 Players
        RT_LOGF("eight-view", "menu: back from 5-8 Players%c", 10);
        return;
    }
    MKW_GUEST_NEXT(808516AC)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x808516AC, MainMenu_OnBackPress_808516ac, "MainMenu_OnBackPress_808516ac");

// ---- Per-race state ----------------------------------------------------------------------------
// Pointers into the race heap and per-race lists, dropped when the race scene exits so that nothing
// from one race (freed managers, controls at addresses the next race reuses) is read in the next.
// The spectator Lakitu holder and the 8-warning ItemWarningMgr are not here: the race teardown
// still needs them, and their destructor hooks release them.
void EightViewAudioReset(); // eight_view_audio.cpp
void ResetPerRaceState() {
    g_endRaceRequested = false;
    EightViewAudioReset();
    g_spectatorClipValid = false;
    g_clipPool = 0;
    g_spectatorClip.clear();
    g_spectatorDistance.clear();
    g_slot0Unculled.clear();
    g_itemClip.clear();
    g_wipeControls.clear();
    g_wipeTarget = -1;
    g_powMgr8 = 0;
    g_powModels = {};
    g_gessoMgr8 = 0;
    g_gessoModels = {};
    g_audioRaceMgr = 0;
    g_shadowSoundMgr = 0;
    g_extraListenersReady = false;
    g_extraListeners = 0;
    g_spectatorFinishShown = {};
    g_countdownSteps = 0;
    g_booModels.clear();
    // (Not g_archiveKind: it describes what ArchiveMgr loaded, which a menu race keeps across its
    // scene restart; wiping it here made the restarted race build T-posed drivers.)
}
