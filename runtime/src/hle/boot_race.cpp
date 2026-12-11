#include "boot_race.h"

#include "abi_bridge.h"
#include "hle/input/pad_hle.h"
#include "eight_view_counts.h"
#include "env_switches.h"
#include "guest_abi/guest_region.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "mkw/guest_addresses.h"
#include "mkw/guest_types.h"
#include "runtime_log.h"

#include <SDL3/SDL_timer.h>
#include <array>
#include <charconv>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <string>

namespace BootMenu {
bool Requested(); // boot_menu.cpp: MKW_MENU_BOOT
} // namespace BootMenu

namespace {

constexpr std::string_view kOption = "--race";
constexpr uint32_t kLuigiCircuit = 0x08;
constexpr uint32_t kLastRaceCourse = 0x1F;
constexpr uint32_t kFirstArena = 0x20; // battle arenas 0x20-0x29 (Block Plaza first)
constexpr uint32_t kLastArena = 0x29;

// Racedata (menu scenario, copied into the race scenario by Racedata::InitRace)
constexpr uint32_t kPlayerCount = 12;

constexpr uint32_t kSectionPadOffset = 0x34;
constexpr uint32_t kSectionPadNewId = 0x8; // slot 0's new controller id
constexpr uint32_t kGlobalContextOffset = 0x98;      // SectionMgr -> GlobalContext*
constexpr uint32_t kGlobalContextLocalPlayers = 0x124; // u32, set by the multiplayer menus
constexpr uint32_t kFirstGcnControllerId = 0x124;
constexpr uint32_t kSectionP1Vs = 0x20;
// Race sections (the game's own map, Pages::Wipe::OnInit USA 0x8064E9F8 and
// GPVSLeaderboardUpdate::GetNextPage USA 0x8085A2E4): 0x20-0x23 VS for 1-4 players, 0x24-0x27 team VS
// for 1-4 players. After a team VS race the game shows the team totals (TeamVSLeaderboardTotal, page
// 0x32), whose CtrlRaceResultTeam lists each team's racers in 6 slots (+0x174, 20 bytes each). A team
// with 7 or more racers overruns them into the first row control (+0x1F0) and wipes its vtable: the
// game then jumps to address 0 in ControlGroup::InitControls when the page activates.
constexpr uint32_t kSectionFirstTeamVs = 0x24;
constexpr uint32_t kSectionLastTeamVs = 0x27;

enum : uint32_t { kPlayerRealLocal = 0, kPlayerCpu = 1 };
enum : uint32_t { kGameModeVs = 1, kGameModeBattle = 3, kCc50 = 0, kCc150 = 2, kCpuHard = 2, kItemsBalanced = 0 };
constexpr uint32_t kModeFlagTeams = 0x2;     // settings.modeFlags (+0x28)

struct Racer {
    uint32_t character;
    uint32_t kart;
};

// Standard kart matching each character's weight class.
constexpr std::array<Racer, 12> kRacers{{
    {0x00, 0x01}, // Mario
    {0x07, 0x01}, // Luigi
    {0x10, 0x01}, // Peach
    {0x0A, 0x01}, // Yoshi
    {0x0F, 0x01}, // Daisy
    {0x08, 0x00}, // Toad
    {0x06, 0x00}, // Baby Mario
    {0x0E, 0x00}, // Koopa Troopa
    {0x03, 0x02}, // Bowser
    {0x09, 0x02}, // Donkey Kong
    {0x0B, 0x02}, // Wario
    {0x16, 0x02}, // Funky Kong
}};

std::optional<uint32_t> g_course;
bool g_cpuDriven = false;
uint32_t g_localPlayers = 1; // --race-players=N: racers 0..N-1 are local (CPU driven)
bool g_humanFirst = false;    // --race-human: racer 0 keeps the controller, the other locals are CPU driven
int g_battle = -1;            // --race-battle=balloon|coin: 0 Balloon Battle, 1 Coin Runners; -1 VS

// The section the boot races in: 1-player VS, or MKW_BOOT_SECTION (hex), a developer override for
// the multiplayer sections.
// MKW_MENU_BOOT (boot_menu.cpp) boots the multiplayer menus, section 0x54, and walks them from there.
constexpr uint32_t kSectionMultiplayerMenus = 0x54;
uint32_t BootSection() {
    static const uint32_t section = [] {
        const char* text = EnvSwitches::Get("MKW_BOOT_SECTION");
        if (BootMenu::Requested()) {
            return kSectionMultiplayerMenus;
        }
        return text != nullptr ? static_cast<uint32_t>(std::strtoul(text, nullptr, 16)) : kSectionP1Vs;
    }();
    return section;
}

// A team race: battle, or VS booted into a team VS section. Teams alternate blue/red (6 each), as the
// team menu's CPU balance leaves them. With teams off and every racer on team 0, the team totals page
// crashed after the race (see kSectionFirstTeamVs).
bool BootTeams() {
    const uint32_t section = BootSection();
    return g_battle >= 0 || (section >= kSectionFirstTeamVs && section <= kSectionLastTeamVs);
}

// Guest pointers: MEM1 or MEM2 (mkw/guest_types.h; this file checked MEM1 only before Dec 3, 2026).
bool IsRam(uint32_t p) { return mkw::IsGuestPointer(p); }

// Kart::Link (a KartProxy) -> pointers -> parameters: the racer index; -1 if unreadable.
int LinkPlayerId(uint32_t link) {
    const mkw::KartParams params = mkw::KartProxy(link).Pointers().Params();
    return params.Valid() ? params.PlayerIndex().Get() : -1;
}

bool IsHumanRacer(int playerId) { return g_humanFirst && playerId == 0; }

// Kart::Link -> pointers -> status: whether the kart is flagged as a local player's.
bool LinkIsLocal(uint32_t link) {
    const mkw::KartStatus status = mkw::KartProxy(link).Pointers().Status();
    return status.Valid() && status.Flags().Has(mkw::KartStatus::kFlagLocal);
}

// MKW_HUMAN_PLAYERS=N (1-3): in a race started from the menus, only the first N local players drive
// with their controllers; the other local players are driven by the CPU (their screens stay).
int HumanPlayerLimit() {
    if (PAD_HLE_SoloTesting()) {
        return 1;
    }
    static const int limit = [] {
        const char* v = EnvSwitches::Get("MKW_HUMAN_PLAYERS");
        const int n = v != nullptr ? std::atoi(v) : 0;
        if (n >= 1 && n <= 3) {
            RT_LOGF("boot-race", "local players %d and up are driven by the CPU (MKW_HUMAN_PLAYERS=%d)%c", n + 1, n,
                    10);
            return n;
        }
        return 0;
    }();
    return limit;
}

// Whether a racer is driven by the CPU although the game set it up as a local player.
} // namespace
// Whether player 1-12 is a local racer of the race being set up or run (Racedata's race scenario), for
// solo testing's "Drive as player" (input/pad.cpp): a player the race doesn't have falls back to 1.
extern "C" bool EightViewRacePlayerLocal(int32_t player) {
    const mkw::Racedata racedata = mkw::Racedata::Get();
    return player >= 1 && player <= static_cast<int32_t>(kMaxLocals) && racedata.Valid() &&
           racedata.Race().Player(static_cast<uint32_t>(player - 1)).IsLocal();
}

bool EightViewPadDriven(uint32_t racer); // eight_view_mode.cpp
bool EightViewAiDriven(uint32_t racer);  // eight_view_mode.cpp: a pads 5-8 racer with no pad
namespace {

bool CpuDrivesLocal(uint32_t link) {
    const int playerId = LinkPlayerId(link);
    // Racers 5-8 on pads 5-8 (8-view, MKW_EIGHT_VIEW_PADS) are local but keep their pads. (One with
    // no pad is made a real CPU by eight_view_mode.cpp, kart flag included, so it needs nothing here.)
    if (playerId >= 0 && EightViewPadDriven(static_cast<uint32_t>(playerId))) {
        return false;
    }
    if (g_cpuDriven) {
        return !IsHumanRacer(playerId);
    }
    // Solo testing: the one human is the solo player (F10 "Drive as player", 1-8); every other local
    // player is driven by the CPU, player 1 too when the solo player is someone else.
    if (PAD_HLE_SoloTesting()) {
        return playerId >= 0 && playerId != PAD_HLE_SoloPlayer() - 1 && LinkIsLocal(link);
    }
    const int limit = HumanPlayerLimit();
    return limit > 0 && playerId >= limit && LinkIsLocal(link);
}

uint32_t ParseCourse(std::string_view text) {
    int base = 10;
    if (text.starts_with("0x") || text.starts_with("0X")) {
        text.remove_prefix(2);
        base = 16;
    }
    uint32_t course = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), course, base);
    if (text.empty() || ec != std::errc{} || end != text.data() + text.size() || course > kLastArena) {
        throw std::invalid_argument("--race expects a race course id from 0 to 0x1F (0x20-0x29: battle arenas)");
    }
    return course;
}

void SetUpMenuScenario(uint32_t course) {
    const mkw::Racedata racedata = mkw::Racedata::Get();
    if (!racedata.Valid()) {
        throw std::runtime_error("--race: Racedata does not exist yet at SectionMgr::Init");
    }
    const mkw::RaceScenario scenario = racedata.Menu();
    for (uint32_t i = 0; i < kRacers.size(); ++i) {
        const mkw::ScenarioPlayer player = scenario.Player(i);
        // MKW_EXP_BOOT_BIKES=1 (test): each racer on the standard bike of its weight class (karts
        // 0x00-0x02 are the standard karts S/M/L, 0x12-0x14 the standard bikes).
        static const bool s_bikes = EnvSwitches::Get("MKW_EXP_BOOT_BIKES") != nullptr;
        player.KartId().Set(kRacers[i].kart + (s_bikes ? 0x12u : 0u));
        player.CharacterId().Set(kRacers[i].character);
        player.PlayerType().Set(i < g_localPlayers ? kPlayerRealLocal : kPlayerCpu);
        // Battle is always a team battle (team VS too when booted into a team VS section): alternate
        // blue/red, as the team menu's CPU balance does.
        player.Team().Set(BootTeams() ? i % 2 : 0);
    }
    const mkw::Settings settings = scenario.Settings();
    settings.CourseId().Set(course);
    const bool battle = g_battle >= 0;
    // Battle: 50cc (BattleModeSelect writes engine class 0), gameMode 3, battleType, teams on.
    settings.EngineClass().Set(battle ? kCc50 : kCc150);
    settings.GameMode().Set(battle ? kGameModeBattle : kGameModeVs);
    settings.GameType().Set(0);
    settings.BattleType().Set(battle ? static_cast<uint32_t>(g_battle) : 0u);
    settings.CpuMode().Set(kCpuHard);
    settings.ItemMode().Set(kItemsBalanced);
    settings.RaceNumber().Set(0);
    settings.LapCount().Set(3);
    settings.ModeFlags().Set(BootTeams() ? kModeFlagTeams : 0u);
}

// Input::Manager: real controller holders at +4 (236 bytes each), GameCube controllers at +0x3BA0
// (176 bytes each). Each frame SectionPad::Update asks a slot's holder which controller it has and
// recomputes the slot's id from it ((port + 1) << 8 | 0x24 for a GameCube pad); the slot stays live
// only while that matches. Joining from the menus attaches the controller that pressed A to the
// holder (Input::Manager::ConnectController, USA 0x8051FA48). The boot skips the menus and the
// holders are reset when the race section starts, so the attach is done in SectionPad::Update.
constexpr uint32_t kGcnControllers = 0x3BA0;
constexpr uint32_t kHolderController = 8; // the controller SectionPad reads the id from

bool AttachesController() { return g_course.has_value() && (!g_cpuDriven || g_humanFirst); }

// Attaches GameCube port 1 to holder 0 the way ConnectController does, if it is not attached.
void AttachFirstGcnController(CpuContext* ctx) {
    const uint32_t inputMgr = Memory::Read32(MKW_ADDR(kInputManagerInstance));
    if (!IsRam(inputMgr)) {
        return;
    }
    const uint32_t holder = inputMgr + 4;
    const uint32_t controller = inputMgr + kGcnControllers;
    if (Memory::Read32(holder + kHolderController) == controller) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = holder;
    ctx->gpr[4] = controller;
    ctx->gpr[5] = 0;
    MKW_GUEST_FUNC(80521554)(ctx); // RealControllerHolder::SetController
    Memory::Write32(holder + 12, Memory::Read32(holder + 4));
    ctx->gpr[3] = holder + 200;
    ctx->gpr[4] = Memory::Read32(holder + 4);
    MKW_GUEST_FUNC(80522364)(ctx);
    *ctx = saved;
    static bool logged = false;
    if (!logged) {
        logged = true;
        RT_LOGF("boot-race", "GameCube port 1 attached to player 1 (controller %08X, wanted %08X)%c",
                Memory::Read32(holder + kHolderController), controller, 10);
    }
}

} // namespace

namespace BootRace {

bool ParseArgument(std::string_view arg) {
    if (arg.starts_with("--race-players=")) {
        const std::string_view count = arg.substr(std::string_view("--race-players=").size());
        if (count.size() != 1 || count[0] < '1' || count[0] > '4') {
            throw std::invalid_argument("--race-players expects 1 to 4");
        }
        g_localPlayers = static_cast<uint32_t>(count[0] - '0');
        // Only one controller is registered at boot, so extra local racers are CPU driven.
        g_cpuDriven = true;
        if (!g_course) {
            g_course = kLuigiCircuit;
        }
        return true;
    }
    // --race-battle=balloon|coin (test): boot into an offline battle instead of VS, on Block Plaza
    // unless --race=<0x20-0x29> names an arena. Give the battle section with MKW_BOOT_SECTION.
    if (arg.starts_with("--race-battle")) {
        const std::string_view kind = arg.substr(std::string_view("--race-battle").size());
        if (kind.empty() || kind == "=balloon") {
            g_battle = 0;
        } else if (kind == "=coin") {
            g_battle = 1;
        } else {
            throw std::invalid_argument("--race-battle expects balloon or coin");
        }
        if (!g_course || *g_course < kFirstArena) {
            g_course = kFirstArena;
        }
        return true;
    }
    if (arg == "--race-human") {
        g_humanFirst = true;
        return true;
    }
    if (arg == "--race-cpu") {
        g_cpuDriven = true;
        if (!g_course) {
            g_course = kLuigiCircuit;
        }
        return true;
    }
    if (!arg.starts_with(kOption)) {
        return false;
    }
    const std::string_view rest = arg.substr(kOption.size());
    if (rest.empty()) {
        g_course = kLuigiCircuit;
    } else if (rest.front() == '=') {
        g_course = ParseCourse(rest.substr(1));
    } else {
        return false;
    }
    return true;
}

bool Requested() {
    return g_course.has_value();
}

} // namespace BootRace

// ArgumentParser::parse, picks the boot section in SectionMgr::Init.
extern "C" void ArgumentParser_Parse_805b9344(CpuContext* ctx) {
    static bool consumed = false;
    if (!g_course || consumed) {
        MKW_GUEST_FUNC(805B9344)(ctx);
        return;
    }
    consumed = true;
    SetUpMenuScenario(*g_course);

    if (!g_cpuDriven || g_humanFirst) {
        const uint32_t sectionMgr = Memory::Read32(MKW_ADDR(kSectionMgrInstance));
        if (sectionMgr == 0) {
            throw std::runtime_error("--race: SectionMgr instance is not set at SectionMgr::Init");
        }
        ctx->gpr[3] = sectionMgr + kSectionPadOffset;
        ctx->gpr[4] = 0;
        ctx->gpr[5] = kFirstGcnControllerId;
        MKW_GUEST_FUNC(8061B490)(ctx); // SectionPad::SetID: the slot's current controller id
        // A slot is {current id, new id, status, controller holder}. SectionPad::GetControllerHolder
        // only hands out the holder when the current and new ids match (as after joining from the
        // menus), so set the new id too; without it the racer has no controller ("communication
        // with the controller has been interrupted").
        Memory::Write32(sectionMgr + kSectionPadOffset + kSectionPadNewId, kFirstGcnControllerId);
    }

    RT_LOGF("boot-race", "booting into %s with %u local racer(s) on course 0x%02X%s\n",
            g_battle < 0 ? "VS" : g_battle == 0 ? "Balloon Battle" : "Coin Runners", g_localPlayers, *g_course,
            !g_cpuDriven ? "" : g_humanFirst ? " (racer 1 on the controller, the rest CPU driven)" : " (CPU driven)");
    const uint32_t section = BootSection();
    if (BootMenu::Requested()) {
        RT_LOGF("boot-race", "menu boot (MKW_MENU_BOOT): the multiplayer menus, section 0x%02X%c", section, 10);
    } else if (EnvSwitches::Get("MKW_BOOT_SECTION") != nullptr) {
        RT_LOGF("boot-race", "boot section overridden to 0x%02X%s\n", section,
                g_battle < 0 && BootTeams() ? " (team VS: teams on, racers alternate blue/red; 0x23 is 4-player VS)"
                                            : "");
    }
    ctx->gpr[3] = section;
}
REGISTER_NATIVE_FUNCTION_AS(0x805B9344, ArgumentParser_Parse_805b9344, "ArgumentParser_Parse_805b9344");

// --race-cpu hands the local racer to the CPU driver while it keeps its camera and HUD.

// RacedataScenario::InitScreens; local racers keep no real controller channel.
extern "C" void RacedataScenario_InitScreens_8052f4e8(CpuContext* ctx) {
    if (!g_cpuDriven) {
        MKW_GUEST_NEXT(8052F4E8)(ctx);
        return;
    }
    const mkw::RaceScenario scenario(ctx->gpr[3]);
    std::array<int8_t, kPlayerCount> channels{};
    for (uint32_t i = 0; i < kPlayerCount; ++i) {
        channels[i] = scenario.Player(i).ControllerChannel().Get();
    }
    MKW_GUEST_NEXT(8052F4E8)(ctx);
    for (uint32_t i = 0; i < kPlayerCount; ++i) {
        const mkw::ScenarioPlayer player = scenario.Player(i);
        if (player.PlayerType().Get() == kPlayerRealLocal && !IsHumanRacer(static_cast<int>(i))) {
            player.ControllerChannel().Set(channels[i]);
        }
    }
    for (uint32_t i = 0; i < g_localPlayers; ++i) {
        const mkw::ScenarioPlayer player = scenario.Player(i);
        RT_LOGF("boot-race", "racer %u: type %u, controller channel %u%s%c", i + 1, player.PlayerType().Get(),
                static_cast<uint8_t>(player.ControllerChannel().Get()),
                IsHumanRacer(static_cast<int>(i)) ? " (on the controller)" : "", 10);
    }
    // The multiplayer menus record the local player count in the global context (+0x124). The
    // race name balloons read it: with more than one local player a human racer is labelled with
    // its character's name, otherwise with its Mii's name. A direct boot has no Miis, so set it.
    const uint32_t sectionMgr = Memory::Read32(MKW_ADDR(kSectionMgrInstance));
    const uint32_t globalContext = sectionMgr != 0 ? Memory::Read32(sectionMgr + kGlobalContextOffset) : 0;
    if (globalContext != 0 && g_localPlayers > 1) {
        Memory::Write32(globalContext + kGlobalContextLocalPlayers, g_localPlayers);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8052F4E8, RacedataScenario_InitScreens_8052f4e8, "RacedataScenario_InitScreens_8052f4e8");

// KartAIController::IsCPU (+4: the racer's Kart::Link)
extern "C" void KartAIController_IsCPU_8072624c(CpuContext* ctx) {
    const uint32_t self = ctx->gpr[3];
    MKW_GUEST_FUNC(8072624C)(ctx);
    // A pads 5-8 racer with no pad races as a CPU (eight_view_mode.cpp, audit A3). Its kart flag says
    // CPU already, but this reads the scenario type (local), and the AI steers only what this calls a CPU.
    const int racer = LinkPlayerId(Memory::Read32(self + 4));
    if (CpuDrivesLocal(Memory::Read32(self + 4)) ||
        (racer >= 0 && EightViewAiDriven(static_cast<uint32_t>(racer)))) {
        ctx->gpr[3] = 1;
    }
}
REGISTER_NATIVE_FUNCTION_AS(0x8072624C, KartAIController_IsCPU_8072624c, "KartAIController_IsCPU_8072624c");

// Kart::Link::IsCPU; bit 0 marks a CPU racer, bit 1 the local one.
extern "C" void KartLink_IsCPU_80590664(CpuContext* ctx) {
    const uint32_t link = ctx->gpr[3];
    MKW_GUEST_FUNC(80590664)(ctx);
    if (CpuDrivesLocal(link)) {
        ctx->gpr[3] = ctx->gpr[0] & 3;
    }
}
REGISTER_NATIVE_FUNCTION_AS(0x80590664, KartLink_IsCPU_80590664, "KartLink_IsCPU_80590664");

// RacedataScenario::InitRNG; fixed seeds keep --race-cpu runs repeatable for benchmarking.
extern "C" void RacedataScenario_InitRng_8052f924(CpuContext* ctx) {
    const uint32_t scenario = ctx->gpr[3];
    MKW_GUEST_FUNC(8052F924)(ctx);
    if (g_cpuDriven) {
        const mkw::Settings settings = mkw::RaceScenario(scenario).Settings();
        settings.Seed1().Set(0x74A1B095u);
        settings.Seed2().Set(0x1234567u);
    }
}
REGISTER_NATIVE_FUNCTION_AS(0x8052F924, RacedataScenario_InitRng_8052f924, "RacedataScenario_InitRng_8052f924");

// SectionPad::GetFirstDeactivatedPad; a CPU driven racer needs no controller. (Not when MKW_TEST_PADS
// unplugs a pad, to test the reconnect screens: that needs the game's own check.) A pad 5-12 that dropped out and holds
// slot 4 still gets its reconnect window (MKW_TEST_PAD_DROP, case DROP12).
bool EightViewRaceReconnectWanted(); // eight_view_mode.cpp (pads.part.h)
extern "C" void SectionPad_GetFirstDeactivatedPad_8061b9bc(CpuContext* ctx) {
    MKW_GUEST_FUNC(8061B9BC)(ctx);
    static const bool s_unplugTest = PAD_HLE_TestPadsUnplug();
    if (g_cpuDriven && !s_unplugTest) {
        ctx->gpr[3] = EightViewRaceReconnectWanted() ? 4u : static_cast<uint32_t>(-1);
    }
}
REGISTER_NATIVE_FUNCTION_AS(0x8061B9BC, SectionPad_GetFirstDeactivatedPad_8061b9bc,
                            "SectionPad_GetFirstDeactivatedPad_8061b9bc");



void EightViewAfterSectionPadUpdate(CpuContext* ctx, uint32_t sectionPad); // eight_view_mode.cpp: the reconnect screen
void EightViewPicksAfterSectionPadUpdate(uint32_t sectionPad); // eight_view_picks.cpp: players 5-8's select screens

// When the game finds a controller slot fine or not (SectionPad slots 0-4 in the mask, +0x58: {current
// id, new id, status, holder} at +4 + i*16; fine = status 0, an id, new id == current id), in ms on SDL's
// clock like the pad logs: the reconnect screen opens for the first slot that isn't.
void LogSectionPadSlots(uint32_t pad) {
    static std::array<int8_t, 5> s_fine{};
    const uint32_t mask = Memory::Read32(pad + 0x58);
    for (uint32_t i = 0; i < s_fine.size(); ++i) {
        const uint32_t slot = pad + 4 + i * 16;
        const uint32_t current = Memory::Read32(slot);
        const bool fine = Memory::Read32(slot + 8) == 0 && current != 0 && Memory::Read32(slot + 4) == current;
        const int8_t state = (mask & (1u << i)) == 0 ? 0 : (fine ? 1 : 2);
        if (state != s_fine[i] && (state == 2 || s_fine[i] == 2)) {
            RT_LOGF("pads", "controller slot %u %s at %llu ms (id %08X new %08X status %u)%c", i + 1,
                    state == 2 ? "not fine (reconnect)" : "fine again", static_cast<unsigned long long>(SDL_GetTicks()),
                    current, Memory::Read32(slot + 4), Memory::Read32(slot + 8), 10);
        }
        s_fine[i] = state;
    }
}

// SectionPad::Update; see AttachFirstGcnController.
extern "C" void SectionPad_Update_8061af20(CpuContext* ctx) {
    const uint32_t pad = ctx->gpr[3];
    if (AttachesController() && Memory::Read32(pad + 4) == kFirstGcnControllerId) {
        AttachFirstGcnController(ctx);
    }
    MKW_GUEST_FUNC(8061AF20)(ctx);
    LogSectionPadSlots(pad);
    EightViewAfterSectionPadUpdate(ctx, pad);
    EightViewPicksAfterSectionPadUpdate(pad);
}
REGISTER_NATIVE_FUNCTION_AS(0x8061AF20, SectionPad_Update_8061af20, "SectionPad_Update_8061af20");

// Test switch MKW_TEST_SKIP_INTRO=1 (pass/fail checks only, with --race=; never in a normal boot): the course's
// opening is cut short. Raceinfo::Update (USA 0x8052E66C) in the intro stage (+0x28 == 0) counts its frames at +0x1E
// and then, by the race's game type (Racedata +0xB74):
//   - 5, the course flyover before a race from the menus (~16 s in MBRESULTS): after 60 frames it checks every
//     local racer's pad for a new A press and sets +0x2C; set here at that point, as if player 1 had pressed A.
//   - otherwise (the race scene; ~3 s in a boot race): it moves to the countdown once +0x2E (the opening pan's done
//     byte) is set; set here from the intro's second frame on.
// Either way the game's own path runs from there (the flyover's skip, the pan's end).
extern "C" void Raceinfo_Update_805331b4(CpuContext* ctx) {
    static const bool skip = [] {
        const char* v = EnvSwitches::Get("MKW_TEST_SKIP_INTRO");
        return v != nullptr && std::strcmp(v, "1") == 0;
    }();
    const uint32_t raceinfo = ctx->gpr[3];
    const uint32_t racedata = mkw::Racedata::Get().Address();
    if (skip && BootRace::Requested() && IsRam(raceinfo) && IsRam(racedata) && Memory::Read32(raceinfo + 0x28) == 0) {
        const uint32_t frames = Memory::Read16(raceinfo + 0x1E);
        const bool flyover = Memory::Read32(racedata + 0xB74) == 5;
        const uint32_t flag = flyover ? 0x2C : 0x2E;
        if (frames >= (flyover ? 61u : 1u) && Memory::Read8(raceinfo + flag) == 0) {
            Memory::Write8(raceinfo + flag, 1);
            RT_LOGF("boot-race", "test: %s skipped at intro frame %u (MKW_TEST_SKIP_INTRO)%c",
                    flyover ? "course flyover" : "opening pan", frames, 10);
        }
    }
    MKW_GUEST_NEXT(805331B4)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805331B4, Raceinfo_Update_805331b4, "Raceinfo_Update_805331b4");

// GMDataVS::CanRaceEnd() (USA 0x8053150C): a VS race ends once every local player has finished.
// With MKW_HUMAN_PLAYERS=N the local players from N+1 on are driven by the CPU, so the race (and
// the results screen) would wait for them; it ends once the first N have finished instead.
// Raceinfo (USA 0x809B8F70): +0xC RaceinfoPlayer* per racer, +0x38 flags, 0x2 = finished.
bool EightViewSpectatorsFinished(); // eight_view_mode.cpp
bool EightViewEndRaceRequested();   // eight_view_mode.cpp: test switch MKW_TEST_END_RACE

extern "C" void GMDataVS_CanRaceEnd_80536054(CpuContext* ctx) {
    MKW_GUEST_NEXT(80536054)(ctx);
    if (EightViewEndRaceRequested()) {
        ctx->gpr[3] = 1;
        return;
    }
    // The race ends once its humans have finished: with solo testing the solo player (HUD slot = player
    // number - 1 for players 1-4; as player 5-8 every player counts, as without the switch, so the race
    // waits for the solo player on screens 5-8), with MKW_HUMAN_PLAYERS=N the first N.
    const int soloPlayer = PAD_HLE_SoloTesting() ? PAD_HLE_SoloPlayer() : 0;
    const int firstHuman = soloPlayer >= 1 && soloPlayer <= 4 ? soloPlayer - 1 : 0;
    const int limit = soloPlayer >= 5 ? 0 : soloPlayer >= 1 ? soloPlayer : HumanPlayerLimit();
    if (limit <= 0) {
        // With 8 screens the race waits for the spectated racers (screens 5-8) too, like it does
        // for every local player.
        if (ctx->gpr[3] != 0 && !EightViewSpectatorsFinished()) {
            ctx->gpr[3] = 0;
        }
        return;
    }
    if (ctx->gpr[3] != 0) {
        return;
    }
    const mkw::Racedata racedata = mkw::Racedata::Get();
    const mkw::Raceinfo raceinfo = mkw::Raceinfo::Get();
    if (!racedata.Valid() || !raceinfo.Valid() || raceinfo.PlayersArray() == 0) {
        return;
    }
    const mkw::Settings settings = racedata.Race().Settings();
    for (int slot = firstHuman; slot < limit; ++slot) {
        const int8_t racer = settings.HudPlayerId(static_cast<uint32_t>(slot)).Get();
        if (racer < 0) {
            continue;
        }
        const mkw::RaceinfoPlayer info = raceinfo.Player(static_cast<uint32_t>(racer));
        if (!info.Valid() || !info.Finished()) {
            return;
        }
    }
    ctx->gpr[3] = 1;
}
REGISTER_NATIVE_WRAPPER_AS(0x80536054, GMDataVS_CanRaceEnd_80536054, "GMDataVS_CanRaceEnd_80536054");
