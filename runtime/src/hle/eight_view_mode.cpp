// Experimental 8-view split screen (docs/8-player/06-eight-view-mode.md).
//
// Set MKW_EIGHT_VIEW=1. When a multiplayer VS race starts (2-4 local players), the screen count is
// doubled: 2 players get 4 screens, 3 or 4 players get 8. The extra screens spectate the first CPU
// racers that have no screen. Each patch below works around one place the game assumes at most
// four screens; see the doc for the evidence behind each one.

#include "abi_bridge.h"
#include "guest_abi/guest_region.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "runtime_log.h"

#include <algorithm>
#include <array>
#include <map>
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

bool Enabled() {
    static const bool enabled = [] {
        const char* text = std::getenv("MKW_EIGHT_VIEW");
        const bool on = text != nullptr && std::strcmp(text, "0") != 0;
        if (on) {
            RT_LOGF("eight-view", "enabled: multiplayer VS races get doubled screens\n");
        }
        return on;
    }();
    return enabled;
}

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
void ClearExtraPads(); // with the pads 5-8 code below
namespace {

void Deactivate(const char* why) {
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

void Activate() {
    const uint32_t scenario = RaceScenario();
    if (scenario == 0) {
        return;
    }
    const uint32_t screens = Memory::Read8(scenario + kScreenCount);
    const uint32_t locals = Memory::Read8(scenario + kLocalCount);
    const uint32_t gameMode = Memory::Read32(scenario + kGameMode);
    if (gameMode != kGameModeVs || locals < 2 || screens < 2 || screens > 4) {
        RT_LOGF("eight-view", "not applied: gameMode=%u locals=%u screens=%u (needs VS with 2-4 local players)\n",
                gameMode, locals, screens);
        return;
    }
    const uint32_t target = screens == 2 ? 4u : 8u;

    State state;
    state.nativeScreens = screens;
    uint32_t slot = screens;
    // Which CPUs the extra screens follow. By default the first ones in racer order, which start
    // at the back of the grid. MKW_EIGHT_VIEW_SPECTATE=front takes them from the other end of the
    // order instead; a comma-separated list of racer numbers (1-12, e.g. "7,9,10,12") picks them
    // (for testing mid-pack cases such as POW or Lightning).
    std::array<uint32_t, kPlayerCount> order{};
    uint32_t orderCount = 0;
    if (const char* pick = std::getenv("MKW_EIGHT_VIEW_SPECTATE"); pick != nullptr && *pick != '\0') {
        if (std::strcmp(pick, "front") == 0) {
            for (uint32_t i = kPlayerCount; i-- > 0;) {
                order[orderCount++] = i;
            }
        } else {
            for (const char* p = pick; *p != '\0' && orderCount < kPlayerCount;) {
                char* end = nullptr;
                const long n = std::strtol(p, &end, 10);
                if (end == p) {
                    ++p;
                    continue;
                }
                if (n >= 1 && n <= static_cast<long>(kPlayerCount)) {
                    order[orderCount++] = static_cast<uint32_t>(n - 1);
                }
                p = end;
            }
        }
    }
    if (orderCount == 0) {
        for (uint32_t i = 0; i < kPlayerCount; ++i) {
            order[orderCount++] = i;
        }
    }
    for (uint32_t k = 0; k < orderCount && slot < target; ++k) {
        const uint32_t i = order[k];
        const uint32_t player = PlayerEntry(scenario, i);
        if (Memory::Read32(player + kPlayerType) == kTypeNone ||
            static_cast<int8_t>(Memory::Read8(player + kPlayerScreen)) >= 0) {
            continue;
        }
        state.spectated[state.spectatedCount++] = static_cast<uint8_t>(i);
        ++slot;
    }
    if (slot == screens) {
        RT_LOGF("eight-view", "not applied: no racer without a screen to spectate\n");
        return;
    }
    // CalcDimensions has layouts for 1, 2, 3-4 and (ours) 8 screens; pad 5-7 up to the 8-grid.
    state.screens = slot > 4 ? 8u : slot;
    // Only +0x5 changes. +0x7 (the raw count the kart and driver loaders read) keeps its 2-4 value:
    // setting it to 8 crashed DriverController::LoadBones on a table read past its end.
    Memory::Write8(scenario + kScreenCount, static_cast<uint8_t>(state.screens));
    state.active = true;
    g_state = state;
    RT_LOGF("eight-view", "race screens %u -> %u (%u local players, %u spectated CPUs)\n", screens,
            state.screens, locals, state.spectatedCount);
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
extern "C" void Racedata_InitRace_805302c4(CpuContext* ctx) {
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
    MKW_GUEST_NEXT(805549B0)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805549B0, RaceScene_OnExit_805549b0, "RaceScene_OnExit_805549b0");

// Racedata::HandleRaceFinish? reads the race cupId, which hudPlayerIds[4..7] overwrite.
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
    if (g_state.active && screen >= g_state.nativeScreens && screen < g_state.screens) {
        ctx->gpr[3] = 0;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80531FC8, Racedata_IsAutoCameraSlot_80531fc8, "Racedata_IsAutoCameraSlot_80531fc8");

// GameScreen::CalcDimensions(screen, count): add a 4x2 grid for 8 screens.
extern "C" void GameScreen_CalcDimensions_80566e38(CpuContext* ctx) {
    const uint32_t screen = ctx->gpr[3];
    const uint32_t count = ctx->gpr[4];
    if (count != 8) {
        MKW_GUEST_NEXT(80566E38)(ctx);
        return;
    }
    ctx->gpr[4] = 1; // full-screen layout: fills in the TV-mode width and height
    MKW_GUEST_NEXT(80566E38)(ctx);
    const int32_t index = static_cast<int32_t>(Memory::Read32(screen + kScreenIndex));
    if (index < 0 || index >= 8) {
        return;
    }
    const float width = Memory::ReadFloat32(screen + kScreenWidth) / 4.0f;
    const float height = Memory::ReadFloat32(screen + kScreenHeight) / 2.0f;
    Memory::WriteFloat32(screen + kScreenWidth, width);
    Memory::WriteFloat32(screen + kScreenHeight, height);
    Memory::WriteFloat32(screen + kScreenX, width * static_cast<float>(index & 3));
    Memory::WriteFloat32(screen + kScreenY, height * static_cast<float>(index >> 2));
    Memory::Write16(screen + kScreenFlags, static_cast<uint16_t>(Memory::Read16(screen + kScreenFlags) | 1u));
}
REGISTER_NATIVE_WRAPPER_AS(0x80566E38, GameScreen_CalcDimensions_80566e38, "GameScreen_CalcDimensions_80566e38");

namespace {
void ClearHiddenDriverModels();                 // with the full-detail code below
void MakeSpectatorDriverSingle(uint32_t ctrl);  // with the full-detail code below
bool SpectatorDetail();                         // with the full-detail code below
bool HasFullArchive(uint32_t player);           // with the full-detail code below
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
    if (g_state.active && !IsLocalRacer(player)) {
        Memory::Write8(handle + 0x12, 0); // no second (owner-screen) model
        Memory::Write8(handle + 0x11, SpectatorDetail() && IsSpectated(player) && HasFullArchive(player) ? 0 : 1);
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
bool SpectatorDetail() {
    static const bool on = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_KART_DETAIL");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    return on && g_state.active;
}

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
void ClearHiddenDriverModels() { g_hiddenDriverModels.clear(); }
} // namespace

// ArchiveMgr::LoadKartArchive(mgr, playerId, kart, character, ?, kind in r8, ...) (USA 0x8053B900),
// called by RaceScene::OnEnter: kind 0 = full + LOD archives, 2 = "_4" (LOD) only.
// In a race started from the menus the archives are loaded before 8-view is switched on (the race
// scenario only gets its screen count on a later Racedata::InitRace), so the racers it will spectate
// are predicted here with Activate's rule: the first racers in order with no screen, one per extra
// screen (8 screens for 3-4 local players, 4 for 2).
bool WillBeSpectated(uint32_t player) {
    static const bool s_detail = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_KART_DETAIL");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    if (g_state.active || !Enabled() || !s_detail || std::getenv("MKW_EIGHT_VIEW_SPECTATE") != nullptr) {
        return false;
    }
    const uint32_t scenario = RaceScenario();
    if (scenario == 0 || Memory::Read32(scenario + kGameMode) != kGameModeVs) {
        return false;
    }
    const uint32_t locals = Memory::Read8(scenario + kLocalCount);
    if (locals < 2 || locals > 4) {
        return false;
    }
    const uint32_t extra = (locals == 2 ? 4u : 8u) - locals;
    uint32_t taken = 0;
    for (uint32_t i = 0; i < kPlayerCount && taken < extra; ++i) {
        const uint32_t entry = PlayerEntry(scenario, i);
        if (Memory::Read32(entry + kPlayerType) == kTypeNone || Memory::Read32(entry + kPlayerType) == kTypeLocal) {
            continue;
        }
        if (i == player) {
            return true;
        }
        ++taken;
    }
    return false;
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
    if (SpectatorDetail() && IsSpectated(player) && HasFullArchive(player)) {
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
    if (!SpectatorDetail() || !IsSpectated(player)) {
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
        for (uint32_t i = 0; i < used && i < kPlayerCount; ++i) { // the racers' karts only
            const uint32_t addr = g_clipPool + i * kClipStride + kClipFlags;
            const uint32_t flags = Memory::Read32(addr);
            if ((flags & 0x01010101u) != 0x01010101u || (flags & 0x20202020u) != 0) {
                continue;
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
std::array<bool, 4> g_spectatorLakituVisible{};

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
        // ClipInfo, so its shadow is found by where it was allocated: among that Lakitu's own
        // models (between the lowest and highest of them). Shown on its own screen while Lakitu is.
        if ((flags & 8u) != 0 && !g_spectatorLakituModels.empty()) {
            uint32_t lo = 0xFFFFFFFFu, hi = 0;
            for (const auto& [model, owner] : g_spectatorLakituModels) {
                if (owner == static_cast<uint32_t>(index)) {
                    lo = std::min(lo, model);
                    hi = std::max(hi, model);
                }
            }
            {
                if (obj > lo && obj < hi) {
                    hiddenHere = !g_spectatorLakituVisible[static_cast<size_t>(index - 4)];
                    if (!hiddenHere) {
                        // drawn as screen 0: the owner check reads bit 0x10000
                        Memory::Write32(obj + 4, flags | 0x10000u);
                    }
                }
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
constexpr float kCellScale = 0.5f;    // positions: cell width / quadrant width
constexpr float kElementScale = 0.62f; // size of rank, lap and item relative to the 4-player HUD
constexpr float kRankFromLeft = 86.0f;
constexpr float kRankFromRight = 61.0f;
constexpr float kLapFromLeft = 91.0f;
constexpr float kLapFromRight = 66.0f;
constexpr float kItemFromSide = 70.0f;
constexpr float kRankFromBottom = 105.0f;
constexpr float kLapFromBottom = 32.0f;
constexpr float kItemFromTop = 70.0f;

struct HudControl {
    uint32_t ctrl = 0;
    std::string name;  // formatted layout variant or file name ("" if none)
    int32_t owner = -1; // HUD slot whose cell the control belongs in, -1 for shared controls
};

bool g_hudBuild = false;
uint32_t g_hudBuildLocals = 0;
int32_t g_hudBuildSlot = -1; // slot of the per-player control group being built
uint32_t g_hudPage = 0;      // Pages::RaceHUD instance the controls belong to
std::vector<HudControl> g_hudControls;

bool HudForSpectators() { return g_state.active && g_state.screens == 8 && g_state.spectatedCount > 0; }

// The human slot whose layout variant (and so quadrant) a slot's controls use.
uint32_t QuadrantOf(uint32_t slot) {
    return slot < g_state.nativeScreens ? slot : (slot - g_state.nativeScreens) % g_state.nativeScreens;
}

bool IsSlotFormat(const std::string& fmt) { return fmt.size() > 6 && fmt.compare(fmt.size() - 6, 6, "_%d_%d") == 0; }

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
    Memory::Write8(scenario + kLocalCount, static_cast<uint8_t>(g_state.nativeScreens + g_state.spectatedCount));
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
                g_state.nativeScreens + g_state.spectatedCount, g_hudControls.size());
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
    if (!rank && !lap && !item) {
        return;
    }
    const float k = kCellScale;
    const bool leftHalf = (screen & 3u) < 2;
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
    } else {
        x = leftHalf ? left + kItemFromSide * k : right - kItemFromSide * k;
        y = top - kItemFromTop * k;
    }
    Memory::WriteFloat32(pane + kPaneTrans, x);
    Memory::WriteFloat32(pane + kPaneTrans + 4, y);
    // PlaceInCell already scaled the pane by kCellScale; enlarge to kElementScale.
    const float grow = kElementScale / kCellScale;
    Memory::WriteFloat32(pane + kPaneScale, Memory::ReadFloat32(pane + kPaneScale) * grow);
    Memory::WriteFloat32(pane + kPaneScale + 4, Memory::ReadFloat32(pane + kPaneScale + 4) * grow);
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
    const auto cell = [&](uint32_t s) {
        return Rect{-halfW + static_cast<float>(s & 3u) * halfW / 2.0f, (s < 4) ? halfH : 0.0f, halfW / 2.0f, halfH};
    };

    struct Saved {
        uint32_t pane;
        float v[4];
    };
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
        const bool isMap = c.name.rfind("map_", 0) == 0;
        if (c.owner < 0 && !isMap) {
            continue;
        }
        Saved s{pane,
                {Memory::ReadFloat32(pane + kPaneTrans), Memory::ReadFloat32(pane + kPaneTrans + 4),
                 Memory::ReadFloat32(pane + kPaneScale), Memory::ReadFloat32(pane + kPaneScale + 4)}};
        saved.push_back(s);
        if (isMap) {
            ScaleAboutOrigin(pane, kMapScale);
            // Like the rank and lap, the map slides in by animating its "race_null" child (parked
            // 360 units down before the countdown). Shrunk with the map, that parked spot was
            // partly on screen, so its offset keeps the 4-player size.
            const uint32_t slide = FindChildPane(pane, "race_null");
            if (slide != 0) {
                saved.push_back({slide,
                                 {Memory::ReadFloat32(slide + kPaneTrans), Memory::ReadFloat32(slide + kPaneTrans + 4),
                                  Memory::ReadFloat32(slide + kPaneScale),
                                  Memory::ReadFloat32(slide + kPaneScale + 4)}});
                Memory::WriteFloat32(slide + kPaneTrans + 4, Memory::ReadFloat32(slide + kPaneTrans + 4) / kMapScale);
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
                ScaleAboutOrigin(childPane, kMapScale);
            }
        } else {
            const uint32_t owner = static_cast<uint32_t>(c.owner);
            const Rect q = quadrant(QuadrantOf(owner));
            const Rect cl = cell(owner);
            PlaceInCell(pane, q, cl, 0.5f);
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
                const float fx = scaleBefore / scaleAfter * kCellScale;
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
    const uint32_t raceinfo = Memory::Read32(MKW_GADDR(809BD730));
    const uint32_t stage = IsGuestPointer(raceinfo) ? Memory::Read32(raceinfo + 0x28) : 0;
    static uint32_t s_raceFrames = 0;
    s_raceFrames = stage < 2 ? 0 : s_raceFrames + 1;
    constexpr uint32_t kGoFrames = 90;
    const bool countdownRunning = s_raceFrames < kGoFrames;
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
                PlaceInCell(pane, quadrant(static_cast<uint32_t>(from)), cell(screen), 0.5f);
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
        const float cw = vw / 4.0f;
        const float ch = vh / 2.0f;
        GX__SetScissor_80173430(static_cast<uint32_t>(vx + (screen & 3u) * cw + 0.5f),
                                static_cast<uint32_t>(vy + (screen >> 2) * ch + 0.5f), static_cast<uint32_t>(cw + 0.5f),
                                static_cast<uint32_t>(ch + 0.5f));
        drawWith(static_cast<int32_t>(screen));
        if (screen >= g_state.nativeScreens && countdownRunning) {
            drawBorrowedCountdown(screen);
        }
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

// Pages::RaceHUD::GetCtrlRaceBaseCount / InitCtrlRaceBase: size and build the HUD for 8 slots.
extern "C" void RaceHUD_GetCtrlRaceBaseCount_80857b08(CpuContext* ctx) {
    WithHudLocalsRaised(false, [&] { MKW_GUEST_NEXT(80857B08)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x80857B08, RaceHUD_GetCtrlRaceBaseCount_80857b08, "RaceHUD_GetCtrlRaceBaseCount_80857b08");

extern "C" void RaceHUD_InitCtrlRaceBase_80857cc0(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    WithHudLocalsRaised(true, [&] { MKW_GUEST_NEXT(80857CC0)(ctx); });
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
    if (fmt.find("%d") != std::string::npos && ctx->gpr[6] == g_state.nativeScreens + g_state.spectatedCount) {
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
    if (slotFormat && fmt.rfind("CtrlRace", 0) == 0) {
        g_hudBuildSlot = slot;
    }
    if (!g_hudControls.empty() && g_hudControls.back().name.empty()) {
        HudControl& c = g_hudControls.back();
        c.name = name;
        if (slotFormat && fmt.rfind("CtrlRace", 0) == 0) {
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
    return (p >= 0x80000000u && p < 0x81800000u) || (p >= 0x90000000u && p < 0xA0000000u);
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
    // The lines are 1 unit wide (about 2 pixels). A quarter screen out they rasterise darker and
    // wider than the game's line at the exact centre, so the added vertical lines are drawn
    // narrower to look the same. MKW_EIGHT_VIEW_DIVIDER_WIDTH overrides that width.
    static const float s_width = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_DIVIDER_WIDTH");
        return v != nullptr && *v != 0 ? static_cast<float>(std::atof(v)) : 0.7f;
    }();
    const uint32_t tate = FindChildPane(pane, "tate_line");
    const float tateWidth = tate != 0 ? Memory::ReadFloat32(tate + 0x4C) : 0.0f;
    if (tate != 0) {
        Memory::WriteFloat32(tate + 0x4C, s_width);
    }
    const float x = Memory::ReadFloat32(pane + kPaneTrans);
    for (const float dx : {-halfW / 2.0f, halfW / 2.0f}) {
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

// ControlManipulator::GetHudSlotIdColor(slot, outA, outB): the HUD's two player colours (RGBA as
// s16) for slots 0-3 (yellow, blue, red, green); any other slot gets a neutral default. Give
// slots 4-7 the complements of the players above them in the grid: purple, orange, cyan and
// magenta.
// Set while a spectated racer's name balloon is updated: the colour lookup gets the racer's
// screen instead of its racer index (see CtrlRaceNameBalloon_UpdateInfo below).
static int32_t g_colourSlotOverride = -1;

extern "C" void ControlManipulator_GetHudSlotIdColor_805f0440(CpuContext* ctx) {
    if (g_colourSlotOverride >= 0) {
        ctx->gpr[3] = static_cast<uint32_t>(g_colourSlotOverride);
    }
    const uint32_t slot = ctx->gpr[3];
    if (!g_state.active || g_state.screens != 8 || slot < 4 || slot > 7) {
        MKW_GUEST_NEXT(805F0440)(ctx);
        return;
    }
    // Players 5-8 get colours unlike players 1-4's (yellow, blue, pink, green) and each other's,
    // by hue, saturation and brightness, and from the screen above them: purple, brown, teal, silver. Same as the results rows
    // (kSlotRgb).
    static constexpr int16_t kColours[4][2][4] = {
        {{150, 70, 255, 255}, {205, 165, 255, 255}}, // purple (under yellow)
        {{150, 90, 40, 255}, {210, 165, 115, 255}},  // brown (under blue)
        {{0, 190, 160, 255}, {120, 235, 215, 255}},  // teal (under red)
        {{190, 195, 205, 255}, {240, 240, 245, 255}}, // silver (under green)
    };
    const auto& colour = kColours[slot - 4];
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
        MKW_GUEST_NEXT(8060235C)(ctx);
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
        ctx->gpr[3] = kBalloonsPerScreen * (g_state.nativeScreens + g_state.spectatedCount);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x806339F8, VSMultiHUD_GetCtrlRaceNameBalloonCount_806339f8,
                           "VSMultiHUD_GetCtrlRaceNameBalloonCount_806339f8");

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
            if (g_state.spectated[i] == racer) {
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
std::array<bool, 4> g_spectatorFinishShown{};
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
    for (uint32_t i = 0; i < g_state.spectatedCount && i < 4; ++i) {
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
        spectated |= g_state.spectated[i] == racer;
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
        if (g_hudPage == 0) {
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
    if (!g_state.active || g_state.screens != 8) {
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
constexpr uint32_t kLakituScreen = 0x5D;     // u8, screen it is drawn on

uint32_t g_lakituManager = 0; // the game's manager the holder is attached to
uint32_t g_lakituHolder = 0;

bool IsRamPointer(uint32_t p) { return p >= 0x80000000u && p < 0x81800000u; }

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
    std::vector<std::pair<uint32_t, uint32_t>> savedFlags;
    for (uint32_t screen = 0; screen < g_state.screens; ++screen) {
        const uint32_t playerId = Memory::Read8(scenario + kHudPlayerIds + screen);
        const uint32_t address = playerId < kPlayerCount ? KartFlagsAddress(playerId) : 0;
        if (address == 0) {
            continue;
        }
        const uint32_t flags = Memory::Read32(address);
        savedFlags.emplace_back(address, flags);
        const bool local = screen >= g_state.nativeScreens;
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

// Runs fn with the spectated racers' karts flagged local (Lakitu checks its kart's flag).
template <typename Fn>
void WithSpectatorKartsLocal(Fn&& fn) {
    const uint32_t scenario = RaceScenario();
    std::array<std::pair<uint32_t, uint32_t>, 8> saved{};
    uint32_t n = 0;
    for (uint32_t screen = g_state.nativeScreens; scenario != 0 && screen < g_state.screens && n < saved.size();
         ++screen) {
        const uint32_t playerId = Memory::Read8(scenario + kHudPlayerIds + screen);
        const uint32_t address = playerId < kPlayerCount ? KartFlagsAddress(playerId) : 0;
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
    next(ctx);
    if (g_lakituHolder == 0 || manager != g_lakituManager) {
        return;
    }
    const SavedRegs after = SaveRegisters(ctx);
    RestoreRegisters(ctx, before);
    ctx->gpr[3] = g_lakituHolder;
    WithSpectatorKartsLocal([&] { next(ctx); });
    RestoreRegisters(ctx, after);
}
} // namespace

// Lakitu::Manager::Init: CreatePlayers, then each Lakitu's Init (vtable +0xC). The spectator
// Lakitus are made here, right after the game's own (Init's direct call to CreatePlayers is
// bound to the translated function, so a CreatePlayers hook would not see it).
extern "C" void LakituManager_Init_8071e638(CpuContext* ctx) {
    const uint32_t manager = ctx->gpr[3];
    MKW_GUEST_NEXT(8071E638)(ctx);
    g_lakituManager = 0;
    g_lakituHolder = 0;
    g_spectatorLakituModels.clear();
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

// Lakitu::Manager::DoEnableRespawnAction(manager, playerId): Kart::Movement::DoRespawn asks the
// manager to send the Lakitu of the respawning racer. The game's manager only holds the local racers'
// Lakitus, so for a spectated CPU it is the holder that has one.
extern "C" void LakituManager_DoEnableRespawnAction_8071e734(CpuContext* ctx) {
    const uint32_t playerId = ctx->gpr[4];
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
constexpr uint32_t kRaceMgrScreenCount = 0x4C; // u8
constexpr uint32_t kRaceMgrScreenData = 0x84;   // listener matrices and positions, through +0x175
constexpr uint32_t kRaceMgrScreenDataEnd = 0x178;
constexpr uint32_t kCameraArray = 0x18;

uint32_t g_audioRaceMgr = 0;
uint32_t g_shadowSoundMgr = 0;
bool g_extraListenersReady = false;
uint32_t g_extraListeners = 0; // how many of the shadow listeners follow a camera (0 = none)
constexpr uint32_t kRaceMgrPositions = 0x144; // per-screen listener positions (Vec3), read for the pan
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
extern "C" void Audio_RaceMgr_UpdatePlayerMatrix_80711198(CpuContext* ctx) {
    const uint32_t raceMgr = ctx->gpr[3];
    const SavedRegs before = SaveRegisters(ctx);
    MKW_GUEST_NEXT(80711198)(ctx);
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
    std::array<uint32_t, (kRaceMgrScreenDataEnd - kRaceMgrScreenData) / 4> saved{};
    for (uint32_t i = 0; i < saved.size(); ++i) {
        saved[i] = Memory::Read32(raceMgr + kRaceMgrScreenData + i * 4);
    }
    const uint8_t count = Memory::Read8(raceMgr + kRaceMgrScreenCount);
    Memory::Write8(raceMgr + kRaceMgrScreenCount, static_cast<uint8_t>(extra));
    Memory::Write32(cameraMgr + kCameraArray, cameras + 4 * 4);
    Memory::Write32(kSoundMgrPtr, g_shadowSoundMgr);
    RestoreRegisters(ctx, before);
    MKW_GUEST_NEXT(80711198)(ctx);
    for (uint32_t i = 0; i < extra * 3; ++i) { // the spectator cameras' positions, for the pan
        g_extraPositions[i] = Memory::Read32(raceMgr + kRaceMgrPositions + i * 4);
    }
    Memory::Write32(kSoundMgrPtr, soundMgr);
    Memory::Write32(cameraMgr + kCameraArray, cameras);
    Memory::Write8(raceMgr + kRaceMgrScreenCount, count);
    for (uint32_t i = 0; i < saved.size(); ++i) {
        Memory::Write32(raceMgr + kRaceMgrScreenData + i * 4, saved[i]);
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

ListSnapshot RelinkListeners(uint32_t manager, uint32_t soundMgr, const std::array<uint32_t, 4>& chosen) {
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
    for (const uint32_t index : chosen) {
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

// Whether the 8-listener mixing applies to this call: 8 screens, 4 of them human, extra listeners up.
bool FullListenerSet(uint32_t manager, uint32_t soundMgr) {
    return g_state.active && g_state.screens == 8 && g_state.nativeScreens == 4 && g_extraListeners == 4 &&
           !ExtraAudioDisabled() && IsGuestPointer(soundMgr) && manager == soundMgr + kSound3DManager &&
           IsGuestPointer(g_audioRaceMgr) && Memory::Read32(manager + 0xC) == 4;
}

// Stereo placement: screens in the left two columns of the 4x2 grid are heard on the left, the right
// two on the right. MKW_EIGHT_VIEW_AUDIO_SPLIT=0..100 sets how far (percent, default 100: hard left
// and right, as the game itself pans split-screen voice outputs; 0 = centred).
float StereoSplit() {
    static const float split = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_AUDIO_SPLIT");
        const long percent = v != nullptr ? std::strtol(v, nullptr, 10) : 100;
        return static_cast<float>(std::clamp(percent, 0L, 100L)) / 100.0f;
    }();
    return split;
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

    const ListSnapshot snap = RelinkListeners(manager, soundMgr, {4, 5, 6, 7});
    std::array<uint32_t, 12> positions{};
    for (uint32_t w = 0; w < 12; ++w) {
        positions[w] = Memory::Read32(g_audioRaceMgr + kRaceMgrPositions + w * 4);
        Memory::Write32(g_audioRaceMgr + kRaceMgrPositions + w * 4, g_extraPositions[w]);
    }
    RestoreRegisters(ctx, before);
    MKW_GUEST_NEXT(806F6DF4)(ctx); // screens 4-7
    for (uint32_t w = 0; w < 12; ++w) {
        Memory::Write32(g_audioRaceMgr + kRaceMgrPositions + w * 4, positions[w]);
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
    for (uint32_t screen = 0; screen < 8; ++screen) {
        const auto& pass = screen < 4 ? passA : passB;
        const float volume = std::max(0.0f, asFloat(outWord(pass, screen & 3u, 0)));
        const uint32_t side = (screen & 3u) < 2 ? 0u : 1u;
        sum[side] += volume;
        if (volume > loudest[side]) {
            loudest[side] = volume;
            loudestScreen[side] = static_cast<int>(screen);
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
    std::array<uint32_t, 8> order{0, 1, 2, 3, 4, 5, 6, 7};
    std::array<float, 8> distance{};
    for (uint32_t i = 0; i < 8; ++i) {
        distance[i] = ListenerDistanceSq(ListenerAt(soundMgr, i), x, y, z);
    }
    std::partial_sort(order.begin(), order.begin() + 4, order.end(),
                      [&](uint32_t a, uint32_t b) { return distance[a] < distance[b]; });
    if (order[0] < 4 && order[1] < 4 && order[2] < 4 && order[3] < 4) {
        MKW_GUEST_NEXT(8009DA00)(ctx);
        return;
    }
    const ListSnapshot snap = RelinkListeners(manager, soundMgr, {order[0], order[1], order[2], order[3]});
    MKW_GUEST_NEXT(8009DA00)(ctx);
    RestoreListeners(snap);
}
REGISTER_NATIVE_WRAPPER_AS(0x8009DA00, Sound3DManager_GetAmbientPriority_8009da00,
                           "Sound3DManager_GetAmbientPriority_8009da00");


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

// HUD colours of slots 4-7 (same as ControlManipulator_GetHudSlotIdColor).
constexpr int kSlotRgb[4][3] = {{150, 70, 255}, {150, 90, 40}, {0, 190, 160}, {190, 195, 205}};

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

// MainLayout::Draw(mainLayout), called by LayoutUIControl::Draw with the control's MainLayout.
extern "C" void MainLayout_Draw_805e9268(CpuContext* ctx) {
    if (!g_spectatorRows.empty()) {
        const uint32_t ctrl = ctx->gpr[3] - kMainLayoutInCtrl;
        for (const auto& [row, slot] : g_spectatorRows) {
            if (row == ctrl) {
                RecolourResultRow(row, slot);
            }
        }
    }
    if (!g_state.active || g_state.screens != 8 || g_state.nativeScreens < 3 || g_wipeControls.empty()) {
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
    const float cellX = -halfW + static_cast<float>(target & 3u) * halfW / 2.0f;
    const float cellTop = target < 4 ? halfH : 0.0f;
    // The wipe doesn't quite reach the quarter's outer (TV) edge, which in a cell leaves a strip
    // uncovered on one side (about 5% of the cell, more in wider windows), so it is drawn 25% larger about the cell's
    // centre and clipped to the cell with the scissor.
    constexpr float kGrow = 1.25f;
    const float cx = cellX + halfW / 4.0f;
    const float cy = cellTop - halfH / 2.0f;
    const float sx = 0.5f * kGrow; // cell width / quarter width, grown
    const float sy = kGrow;
    const float bx = kGrow * (cellX - 0.5f * quadX) + (1.0f - kGrow) * cx;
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
    const float cw = g_viewportState[2] / 4.0f;
    const float ch = g_viewportState[3] / 2.0f;
    GX__SetScissor_80173430(static_cast<uint32_t>(g_viewportState[0] + (target & 3u) * cw + 0.5f),
                            static_cast<uint32_t>(g_viewportState[1] + (target >> 2) * ch + 0.5f),
                            static_cast<uint32_t>(cw + 0.5f), static_cast<uint32_t>(ch + 0.5f));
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
extern "C" void LayoutUIControl_Draw_8063db84(CpuContext* ctx) {
    const uint32_t ctrl = ctx->gpr[3];
    const SavedRegs regs = SaveRegisters(ctx);
    MKW_GUEST_NEXT(8063DB84)(ctx);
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
        if (QuadrantOf(j) != static_cast<uint32_t>(own)) {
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

extern "C" void OperatorNew_80229dcc(CpuContext* ctx) {
    if (g_growItemWarningMgr && ctx->gpr[3] == kItemWarningMgrSize) {
        g_growItemWarningMgr = false;
        ctx->gpr[3] = kItemWarningMgrSize8;
    }
    const bool pow = GrowPowMgrAllocation(ctx);
    const bool gesso = GrowGessoMgrAllocation(ctx);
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
    if (!g_state.active || g_state.screens != 8 || !IsScreenPannedSound(soundId) || screen >= 8) {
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
    // the inner ones 40% of the way (MKW_EIGHT_VIEW_INNER_PAN overrides the 0.4).
    static const float s_inner = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_INNER_PAN");
        return v != nullptr && *v != 0 ? static_cast<float>(std::atof(v)) : 0.4f;
    }();
    const uint32_t column = screen & 3u;
    const bool left = column < 2;
    const float side = left ? g_panLeft : g_panRight;
    const float target = (column == 0 || column == 3) ? side : side * s_inner;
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
    g_growPowMgr = g_state.active && g_state.screens > 4;
    MKW_GUEST_NEXT(807B1BC0)(ctx);
    g_growPowMgr = false;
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
            show = screen == s && IsGuestPointer(gs) && Memory::Read32(gs) != kGessoIdle &&
                   Memory::Read16(gs + 0xE) < kGessoNoRacer;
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
    g_growGessoMgr = g_state.active && g_state.screens > 4;
    g_gessoModels = {};
    MKW_GUEST_NEXT(807A8F04)(ctx);
    g_growGessoMgr = false;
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
            for (uint32_t r = 0; r < kPlayerCount; ++r) {
                const uint32_t inv = players + r * 0x248u + 0x88u;
                if (Memory::Read32(inv + 8) == 0) {
                    Memory::Write32(inv + 4, static_cast<uint32_t>(item));
                    Memory::Write32(inv + 8, 1u);
                }
            }
        }
    }
    ShowSpectatorFinish(ctx);
    MKW_GUEST_NEXT(807B22F8)(ctx);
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
    if (!g_state.active || !HudForSpectators()) {
        return;
    }
    for (auto it = g_spectatorRows.begin(); it != g_spectatorRows.end(); ++it) {
        if (it->first == row) {
            g_spectatorRows.erase(it);
            break;
        }
    }
    for (uint32_t i = 0; i < g_state.spectatedCount; ++i) {
        if (g_state.spectated[i] == racer) {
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
extern "C" void CtrlRaceResult_Fill_807f5fec(CpuContext* ctx) {
    const uint32_t row = ctx->gpr[3];
    const uint32_t racer = ctx->gpr[5];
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
    g_resultRowGroup =
        g_state.active && HudForSpectators() && IsSpectated(racer) && IsGuestPointer(groups) ? groups + 4 * 0x44 : 0;
    MKW_GUEST_NEXT(807F5D24)(ctx);
    g_resultRowGroup = 0;
    NoteResultRow(row, racer);
}
REGISTER_NATIVE_WRAPPER_AS(0x807F5D24, CtrlRaceResult_SetHighlight_807f5d24, "CtrlRaceResult_SetHighlight_807f5d24");

// AnimationGroup::SetAnimation(group, index, frame) (USA 0x8060B4FC).
extern "C" void AnimationGroup_SetAnimation_8063c91c(CpuContext* ctx) {
    if (g_resultRowGroup != 0 && ctx->gpr[3] == g_resultRowGroup && ctx->gpr[4] >= 4 && ctx->gpr[4] < 8) {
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
    uint32_t holder = 0;
};
std::array<ExtraPad, 4> g_extraPads{};
int32_t g_extraPadUpdating = -1; // extra pad whose controller is being updated
bool g_extraPadsLocal = false;   // racers 5-8 made local players for this race

bool PadsForSpectators() {
    static const bool on = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_PADS");
        return v != nullptr && std::strcmp(v, "0") != 0;
    }();
    return on;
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

void ClearExtraPads() {
    g_extraPads = {};
    g_extraPadsLocal = false;
}

// RaceinfoPlayer::__ct(this, racer, ...) (USA 0x8052F390).
extern "C" void RaceinfoPlayer_ct_80533ed8(CpuContext* ctx) {
    MKW_GUEST_NEXT(80533ED8)(ctx);
    const uint32_t info = ctx->gpr[3];
    if (!g_state.active || !PadsForSpectators() || !IsGuestPointer(info)) {
        return;
    }
    const uint32_t racer = Memory::Read8(info + 8);
    int32_t slot = -1;
    for (uint32_t i = 0; i < g_state.spectatedCount && i < 4; ++i) {
        if (g_state.spectated[i] == racer) {
            slot = static_cast<int32_t>(i);
        }
    }
    if (slot < 0) {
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
    // MKW_EIGHT_VIEW_PADS_CPU=1 (test): the kart keeps its AI holder, so the CPU drives it while the
    // racer still becomes a local player.
    static const bool s_cpu = std::getenv("MKW_EIGHT_VIEW_PADS_CPU") != nullptr;
    if (!s_cpu) {
        Memory::Write32(info + kRaceinfoPlayerHolder, holder);
    }
    g_extraPads[static_cast<size_t>(slot)] = {controller, holder};
    RT_LOGF("eight-view", "pads: racer %u (screen %d) driven by player %d's pad%c", racer + 1, slot + 5, slot + 5, 10);
}
REGISTER_NATIVE_WRAPPER_AS(0x80533ED8, RaceinfoPlayer_ct_80533ed8, "RaceinfoPlayer_ct_80533ed8");

// The status copy GCNController::UpdateImpl asks for (manager, channel, destination).
extern "C" void InputManager_CopyStatus_80524628(CpuContext* ctx) {
    if (g_extraPadUpdating >= 0) {
        const ExtraPad& pad = g_extraPads[static_cast<size_t>(g_extraPadUpdating)];
        if (ctx->gpr[5] == pad.controller + kGcnStatus) {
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
            ctx->gpr[3] = err == 0 ? 0u : (err == -1 ? 2u : 1u);
            return;
        }
    }
    MKW_GUEST_NEXT(80524628)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80524628, InputManager_CopyStatus_80524628, "InputManager_CopyStatus_80524628");

// Input::Manager::Update(manager).
extern "C" void InputManager_Update_805238f0(CpuContext* ctx) {
    const uint32_t manager = ctx->gpr[3];
    MKW_GUEST_NEXT(805238F0)(ctx);
    if (!g_state.active || !PadsForSpectators()) {
        return;
    }
    // Step 4: once the race is built, racers 5-8 become local players (scenario type +0x10 = 0), so
    // the game's checks during the race (items, results, balloons, sounds, ...) treat them as the
    // humans they now are. Not before: building a local racer makes per-player structures that only
    // have room for 4. MKW_EIGHT_VIEW_PADS_LOCAL=0 keeps them CPU-type.
    static const bool s_local = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_PADS_LOCAL");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    if (s_local && !g_extraPadsLocal && IsGuestPointer(g_extraPads[0].holder)) {
        const uint32_t scenario = RaceScenario();
        const uint32_t kartMgr = Memory::Read32(kKartObjectManager);
        const uint32_t karts = IsGuestPointer(kartMgr) ? Memory::Read32(kartMgr + 0x20) : 0;
        for (uint32_t i = 0; scenario != 0 && i < g_state.spectatedCount; ++i) {
            if (!IsGuestPointer(g_extraPads[i].holder)) {
                continue;
            }
            Memory::Write32(PlayerEntry(scenario, g_state.spectated[i]) + kPlayerType, kTypeLocal);
            // The kart's own flags (kart status +0x14, KartObject -> +0 -> +4) were set when it was
            // built as a CPU's: bit 0x1 CPU, bit 0x2 local player. Things like the stick lean before
            // the start only react for a local kart, so the bits are swapped.
            // MKW_EIGHT_VIEW_PADS_KARTLOCAL=0 leaves them.
            static const bool s_kartLocal = [] {
                const char* v = std::getenv("MKW_EIGHT_VIEW_PADS_KARTLOCAL");
                return v == nullptr || std::strcmp(v, "0") != 0;
            }();
            const uint32_t kart = IsGuestPointer(karts) ? Memory::Read32(karts + g_state.spectated[i] * 4) : 0;
            const uint32_t pointers = IsGuestPointer(kart) ? Memory::Read32(kart) : 0;
            const uint32_t status = IsGuestPointer(pointers) ? Memory::Read32(pointers + 4) : 0;
            if (s_kartLocal && IsGuestPointer(status)) {
                const uint32_t flags = Memory::Read32(status + 0x14);
                Memory::Write32(status + 0x14, (flags & ~0x1u) | 0x2u);
                RT_LOGF("eight-view", "pads: racer %u kart flags %08X -> %08X%c", g_state.spectated[i] + 1, flags,
                        Memory::Read32(status + 0x14), 10);
            }
        }
        g_extraPadsLocal = true;
        RT_LOGF("eight-view", "pads: racers 5-8 are local players now%c", 10);
    }
    const CpuContext saved = *ctx;
    for (uint32_t i = 0; i < 4; ++i) {
        const ExtraPad& pad = g_extraPads[i];
        if (!IsGuestPointer(pad.controller) || !IsGuestPointer(pad.holder)) {
            continue;
        }
        const uint32_t channel = Memory::Read32(pad.controller + kGcnChannel);
        Memory::Write32(pad.controller + kGcnChannel, 0);
        g_extraPadUpdating = static_cast<int32_t>(i);
        ctx->gpr[3] = pad.controller;
        MKW_GUEST_FUNC(8051ED14)(ctx); // Input::Controller::Update
        g_extraPadUpdating = -1;
        Memory::Write32(pad.controller + kGcnChannel, channel);
        const uint32_t vtable = Memory::Read32(pad.holder);
        const uint32_t update = IsGuestPointer(vtable) ? Memory::Read32(vtable + 0xC) : 0;
        if (IsGuestPointer(update)) {
            ctx->gpr[3] = pad.holder;
            ctx->gpr[4] = Memory::Read8(manager + 0x4154);
            ctx->gpr[12] = update;
            ctx->ctr = update;
            InvokeIndirectCpu(update, ctx);
        }
    }
    *ctx = saved;
}
REGISTER_NATIVE_WRAPPER_AS(0x805238F0, InputManager_Update_805238f0, "InputManager_Update_805238f0");


// Rumble requests (ControllerHolder::RequestRumble 3/4 args, RequestRumbleByDuration,
// ...NoFaderCheck; USA 0x8051D5C0, 0x8051D658, 0x8051DA5C, 0x8051DB18) for the extra holders of
// players 5-8 are dropped: a Bob-omb's camera shake still reached address 0 through them, and the
// game's rumble only drives ports 1-4 anyway.
namespace {
bool IsExtraHolder(uint32_t holder) {
    for (const ExtraPad& pad : g_extraPads) {
        if (pad.holder != 0 && pad.holder == holder) {
            return true;
        }
    }
    return false;
}
} // namespace
#define EIGHT_VIEW_DROP_RUMBLE(PAL, NAME)                                                                       extern "C" void NAME(CpuContext* ctx) {                                                                        if (IsExtraHolder(ctx->gpr[3])) {                                                                              return;                                                                                                }                                                                                                          MKW_GUEST_NEXT(PAL)(ctx);                                                                              }                                                                                                          REGISTER_NATIVE_WRAPPER_AS(0x##PAL, NAME, #NAME);
EIGHT_VIEW_DROP_RUMBLE(80521A34, ControllerHolder_RequestRumble3_80521a34)
EIGHT_VIEW_DROP_RUMBLE(80521ACC, ControllerHolder_RequestRumble4_80521acc)
EIGHT_VIEW_DROP_RUMBLE(80521ED0, ControllerHolder_RequestRumbleByDuration_80521ed0)
EIGHT_VIEW_DROP_RUMBLE(80521F8C, ControllerHolder_RequestRumbleByDurationNoFader_80521f8c)
