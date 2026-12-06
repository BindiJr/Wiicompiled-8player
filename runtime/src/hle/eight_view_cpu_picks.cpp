// The CPUs' characters and vehicles in a 5-8 player race (docs/8-player/26-cpu-character-picks.md).
//
// The game picks the CPUs' characters at menu time, in CharacterSelect (USA 0x808241C8, once every
// menu player has a character): for racers from the menu player count (SectionParams +292) to the
// racer count, a random unlocked character that no earlier racer has, keeping the three weight classes
// even. KartSelect (USA 0x8082A584) then gives each CPU-type racer from the count on a random vehicle
// of its character's weight class (karts / bikes as the VS settings allow).
//
// In the 5-8 Players modes (VS, team VS and battle) the menus run with a count of 4, so the CPUs are picked for racers 4..11
// avoiding players 1-4's characters only. Players 5-N's picks are then written over racers 4..N-1
// (eight_view_picks.cpp), and the CPUs left in racers N..11 may have their characters.
//
// The fix gives the game's own pickers the real player count: once players 5-N's picks are in the menu
// scenario, if a CPU has a player's character, both pickers run again with SectionParams' count at N
// (racers N..11, avoiding every player's character and with the weight classes even over all 12), and
// the count goes back to 4.
//
// Addresses: USA in comments, PAL in calls (MKW_GUEST_FUNC takes PAL).

#include "abi_bridge.h"
#include "eight_view_counts.h"
#include "env_switches.h"
#include "guest_abi/guest_region.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "mkw/guest_types.h"
#include "runtime_log.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

uint32_t EightViewMenuPlayers(); // eight_view_mode.cpp: the main menu's 2-8 Players pick (0 = none)

namespace eight_view_cpu_picks {

// The first CPU racer (players..11) with a character one of racers 0..players-1 has, or kRacerCount.
uint32_t FirstClash(const mkw::RaceScenario& menu, uint32_t players) {
    for (uint32_t cpu = players; cpu < mkw::kRacerCount; ++cpu) {
        if (!menu.Player(cpu).IsCpu()) {
            continue;
        }
        for (uint32_t p = 0; p < players; ++p) {
            if (menu.Player(cpu).CharacterId().Get() == menu.Player(p).CharacterId().Get()) {
                return cpu;
            }
        }
    }
    return mkw::kRacerCount;
}

void LogRacers(const mkw::RaceScenario& menu, const char* when) {
    char line[160];
    int at = 0;
    for (uint32_t r = 0; r < mkw::kRacerCount && at < static_cast<int>(sizeof(line)) - 12; ++r) {
        at += std::snprintf(line + at, sizeof(line) - at, " %u/%u", menu.Player(r).CharacterId().Get(),
                            menu.Player(r).KartId().Get());
    }
    RT_LOGF("eight-view", "cpu picks: %s (racers 1-12 character/vehicle):%s%c", when, line, 10);
}

// Battle allows only karts 0-2 and bikes 18-20 (MultiKartSelect::FillPossibleKarts, USA 0x8082D520). Run
// here, outside the vehicle page, the CPUs' vehicle picker gave battle CPUs race vehicles (10, 17, 14 in a
// battle menu run, Dec 5, 2026); the game's own run of it from the vehicle page gives battle ones. So in
// battle a CPU's vehicle outside that set becomes the battle kart (or bike) of its character's weight class.
int32_t CallWeight(CpuContext* ctx, uint32_t fn, uint32_t id) {
    const CpuContext saved = *ctx;
    ctx->gpr[3] = id;
    ctx->gpr[12] = fn;
    ctx->ctr = fn;
    InvokeIndirectCpu(fn, ctx);
    const int32_t r = static_cast<int32_t>(ctx->gpr[3]);
    *ctx = saved;
    return r;
}

void KeepBattleVehicles(CpuContext* ctx, const mkw::RaceScenario& menu, uint32_t players) {
    for (uint32_t r = players; r < mkw::kRacerCount; ++r) {
        const mkw::ScenarioPlayer racer = menu.Player(r);
        const uint32_t vehicle = racer.KartId().Get();
        if (!racer.IsCpu() || vehicle <= 2 || (vehicle >= 18 && vehicle <= 20)) {
            continue;
        }
        const int32_t weight = CallWeight(ctx, MKW_GADDR(8081CD3C), racer.CharacterId().Get()); // GetCharacterWeightClass
        const uint32_t first = vehicle >= 18 ? 18u : 0u; // a bike stays a bike
        for (uint32_t k = first; k < first + 3; ++k) {
            if (CallWeight(ctx, MKW_GADDR(8081CB70), k) == weight) { // GetKartWeightClass
                RT_LOGF("eight-view", "cpu picks: racer %u's vehicle %u -> %u (battle)%c", r + 1, vehicle, k, 10);
                racer.KartId().Set(k);
                break;
            }
        }
    }
}

void AfterExtraPicks(uint32_t racedata) {
    const uint32_t players = EightViewMenuPlayers();
    const mkw::RaceScenario menu = mkw::Racedata(racedata).Menu();
    const mkw::SectionParams params = mkw::SectionParams::Get();
    if (players <= kNativeLocals || players > kMaxLocals || !menu.Valid() || !params.Valid()) {
        return;
    }
    // VS (team VS too) and offline battle: the modes with players 5-8 on the select pages. Both pickers
    // are the ones the game runs in all of them (from CharacterSelect and MultiKartSelect), so they pick
    // as they would for that mode; teams are given later (MultiTeamSelect::AssignCPUTeams).
    const uint32_t gameMode = menu.Settings().GameMode().Get();
    if (gameMode != mkw::Settings::kGameModeVs && gameMode != mkw::Settings::kGameModeBattle) {
        return;
    }
    if (params.MenuPlayerCount().Get() != kNativeLocals) {
        return;
    }
    if (FirstClash(menu, players) == mkw::kRacerCount) {
        if (EnvSwitches::Get("MKW_TEST_PADS") != nullptr) {
            LogRacers(menu, "no CPU has a player's character"); // (test: the check ran in this mode)
        }
        return;
    }
    LogRacers(menu, "CPU has a player's character");
    CpuContext* ctx = TryGetCpuContext();
    if (ctx == nullptr) {
        return;
    }
    {
        const mkw::ScopedGuestWrite<uint32_t> count(params.MenuPlayerCount(), players);
        const CpuContext saved = *ctx;
        MKW_GUEST_FUNC(8083EC28)(ctx); // CharacterSelect: the CPUs' characters (USA 0x808241C8)
        *ctx = saved;
        MKW_GUEST_FUNC(8084745C)(ctx); // KartSelect: the CPUs' vehicles (USA 0x8082A584)
        *ctx = saved;
    }
    if (gameMode == mkw::Settings::kGameModeBattle) {
        KeepBattleVehicles(ctx, menu, players);
    }
    LogRacers(menu, "picked again with the player count");
}
} // namespace eight_view_cpu_picks

// eight_view_picks.cpp, at menu time, after players 5-N's picks are written into the menu scenario's
// racers 4..N-1 (bank 0 back, SectionParams' count 4).
void EightViewCpuPicksAfterExtraPicks(uint32_t racedata) {
    eight_view_cpu_picks::AfterExtraPicks(racedata);
}
