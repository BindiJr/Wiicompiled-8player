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
// The same check runs again at every race setup (Racedata::InitRace, after players 5-N's picks are written
// over racers 4..N-1 once more): the menus' check ran only when players 5-N finished picking, so a CPU re-rolled
// after that (players 1-4 changing character between races, a next race) could keep a player's character; the
// user still saw CPUs matching players 5-8 (Dec 9). If the game's pickers leave a clash, the CPU gets a free
// character of the same weight class (its vehicle stays valid), the game's 12 starting characters first.
// Each race setup logs the verdict ("cpu picks: race setup: ...", Test-CpuPicks.ps1 reads it).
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

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

uint32_t EightViewMenuPlayers(); // eight_view_mode.cpp: the main menu's 2-8 Players pick (0 = none)
uint32_t EightViewPicksPlayers(); // eight_view_picks.cpp: players 1-N with race picks of their own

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

// The game's 12 starting characters (Baby Mario, Baby Peach, Toad, Koopa Troopa, Mario, Luigi, Peach, Yoshi,
// Wario, Waluigi, Donkey Kong, Bowser): always unlocked. The other 12 of ids 0-23 only once unlocked.
constexpr uint32_t kStarters[] = {6, 1, 8, 14, 0, 7, 16, 10, 11, 2, 9, 3};
constexpr uint32_t kCharacters = 24; // ids 0-23; Miis (24+) are never a CPU's

bool Taken(const mkw::RaceScenario& menu, uint32_t character) {
    for (uint32_t r = 0; r < mkw::kRacerCount; ++r) {
        if (menu.Player(r).CharacterId().Get() == character) {
            return true;
        }
    }
    return false;
}

// Last resort when the game's pickers left a clash: each clashing CPU gets a character no racer has, of its
// own character's weight class (so its vehicle still fits), a starter first.
void SwapClashes(CpuContext* ctx, const mkw::RaceScenario& menu, uint32_t players) {
    for (uint32_t guard = 0; guard < mkw::kRacerCount; ++guard) {
        const uint32_t cpu = FirstClash(menu, players);
        if (cpu == mkw::kRacerCount) {
            return;
        }
        const mkw::ScenarioPlayer racer = menu.Player(cpu);
        const uint32_t old = racer.CharacterId().Get();
        const int32_t weight = CallWeight(ctx, MKW_GADDR(8081CD3C), old); // GetCharacterWeightClass
        uint32_t pick = kCharacters;
        for (uint32_t c : kStarters) {
            if (pick == kCharacters && !Taken(menu, c) && CallWeight(ctx, MKW_GADDR(8081CD3C), c) == weight) {
                pick = c;
            }
        }
        for (uint32_t c = 0; c < kCharacters && pick == kCharacters; ++c) {
            if (!Taken(menu, c) && CallWeight(ctx, MKW_GADDR(8081CD3C), c) == weight) {
                pick = c;
            }
        }
        if (pick == kCharacters) {
            RT_LOGF("eight-view", "cpu picks: racer %u keeps character %u (no free one of its weight class)%c", cpu + 1, old, 10);
            return;
        }
        racer.CharacterId().Set(pick);
        RT_LOGF("eight-view", "cpu picks: racer %u's character %u -> %u (still a player's after the game's pickers)%c", cpu + 1,
                old, pick, 10);
    }
}

// Players 1-N with their own picks: 1-8 in a 5-8 player game; in a 9-12 game players 9-N too once their round gave
// them picks (until then they hold CPU picks, and are kept apart from players 1-8's as CPUs are).
uint32_t PickingPlayers() {
    return std::max(EightViewMenuPlayers(), EightViewPicksPlayers());
}

// True when the check could run (a 5-N player VS / battle with a 4-player menu count).
bool AfterExtraPicks(uint32_t racedata, CpuContext* given) {
    const uint32_t players = PickingPlayers();
    const mkw::RaceScenario menu = mkw::Racedata(racedata).Menu();
    const mkw::SectionParams params = mkw::SectionParams::Get();
    if (players <= kNativeLocals || players > kMaxLocals || !menu.Valid() || !params.Valid()) {
        return false;
    }
    // VS (team VS too) and offline battle: the modes with players 5-8 on the select pages. Both pickers
    // are the ones the game runs in all of them (from CharacterSelect and MultiKartSelect), so they pick
    // as they would for that mode; teams are given later (MultiTeamSelect::AssignCPUTeams).
    const uint32_t gameMode = menu.Settings().GameMode().Get();
    if (gameMode != mkw::Settings::kGameModeVs && gameMode != mkw::Settings::kGameModeBattle) {
        return false;
    }
    if (params.MenuPlayerCount().Get() != kNativeLocals) {
        return false;
    }
    if (FirstClash(menu, players) == mkw::kRacerCount) {
        if (EnvSwitches::Get("MKW_TEST_PADS") != nullptr) {
            LogRacers(menu, "no CPU has a player's character"); // (test: the check ran in this mode)
        }
        return true;
    }
    LogRacers(menu, "CPU has a player's character");
    CpuContext* ctx = given != nullptr ? given : TryGetCpuContext();
    if (ctx == nullptr) {
        return true;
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
    SwapClashes(ctx, menu, players);
    return true;
}

bool g_checkedThisRace = false; // AtRaceSetup's check ran for the race being set up

void AtRaceSetup(CpuContext* ctx, uint32_t racedata) {
    g_checkedThisRace = false;
    // Test (MKW_TEST_CPU_CLASH=1): the first CPU gets player 5's character first, so the check has a clash to fix.
    if (EnvSwitches::Get("MKW_TEST_CPU_CLASH") != nullptr) {
        const mkw::RaceScenario menu = mkw::Racedata(racedata).Menu();
        const uint32_t players = PickingPlayers();
        if (menu.Valid() && players > kNativeLocals && players < mkw::kRacerCount && menu.Player(players).IsCpu()) {
            // (its vehicle too: a character with a vehicle of another weight class has no kart file; and the menu
            // count of a 5-8 player game's menus, 4, which a race booted straight from MKW_BOOT_SECTION doesn't have)
            if (mkw::SectionParams::Get().Valid()) {
                mkw::SectionParams::Get().MenuPlayerCount().Set(kNativeLocals);
            }
            menu.Player(players).CharacterId().Set(menu.Player(kNativeLocals).CharacterId().Get());
            menu.Player(players).KartId().Set(menu.Player(kNativeLocals).KartId().Get());
            RT_LOGF("eight-view", "cpu picks: test: racer %u given player 5's character%c", players + 1, 10);
        }
    }
    if (!AfterExtraPicks(racedata, ctx)) {
        return;
    }
    g_checkedThisRace = true;
    const mkw::RaceScenario menu = mkw::Racedata(racedata).Menu();
    const uint32_t players = PickingPlayers();
    const uint32_t cpu = FirstClash(menu, players);
    if (cpu == mkw::kRacerCount) {
        RT_LOGF("eight-view", "cpu picks: race setup: no CPU has a character of players 1-%u%c", players, 10);
    } else {
        RT_LOGF("eight-view", "cpu picks: race setup: CPU racer %u still has a player's character (%u)%c", cpu + 1,
                menu.Player(cpu).CharacterId().Get(), 10);
        LogRacers(menu, "race setup");
    }
}

// After InitRace copied the menu scenario into the race's: the race's own racers, in case anything in InitRace
// changed a CPU after the check (logged only; nothing found to fix there so far).
void AfterInitRace(uint32_t racedata) {
    if (!g_checkedThisRace) {
        return;
    }
    g_checkedThisRace = false;
    const mkw::RaceScenario race = mkw::Racedata(racedata).Race();
    if (!race.Valid()) {
        return;
    }
    const uint32_t cpu = FirstClash(race, PickingPlayers());
    if (cpu != mkw::kRacerCount) {
        RT_LOGF("eight-view", "cpu picks: race: CPU racer %u has a player's character (%u) after InitRace%c", cpu + 1,
                race.Player(cpu).CharacterId().Get(), 10);
        LogRacers(race, "race");
    }
}
} // namespace eight_view_cpu_picks

// eight_view_picks.cpp, at menu time, after players 5-N's picks are written into the menu scenario's
// racers 4..N-1 (bank 0 back, SectionParams' count 4).
void EightViewCpuPicksAfterExtraPicks(uint32_t racedata) {
    eight_view_cpu_picks::AfterExtraPicks(racedata, nullptr);
}

// eight_view_picks.cpp, at Racedata::InitRace, after players 5-N's picks are written over the menu scenario again.
void EightViewCpuPicksAtRaceSetup(CpuContext* ctx, uint32_t racedata) {
    eight_view_cpu_picks::AtRaceSetup(ctx, racedata);
}

// eight_view/screens.part.h, right after Racedata::InitRace.
void EightViewCpuPicksAfterInitRace(uint32_t racedata) {
    eight_view_cpu_picks::AfterInitRace(racedata);
}
