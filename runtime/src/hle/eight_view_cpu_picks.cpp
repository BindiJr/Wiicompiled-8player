// The CPUs' characters and vehicles in a 5-8 player race (docs/8-player/26-cpu-character-picks.md).
//
// The game picks the CPUs' characters at menu time, in CharacterSelect (USA 0x808241C8, once every
// menu player has a character): for racers from the menu player count (SectionParams +292) to the
// racer count, a random unlocked character that no earlier racer has, keeping the three weight classes
// even. KartSelect (USA 0x8082A584) then gives each CPU-type racer from the count on a random vehicle
// of its character's weight class (karts / bikes as the VS settings allow).
//
// In the 5-8 Players modes the menus run with a count of 4, so the CPUs are picked for racers 4..11
// avoiding players 1-4's characters only. Players 5-N's picks are then written over racers 4..N-1
// (eight_view_picks.cpp), and the CPUs left in racers N..11 may have their characters.
//
// The fix gives the game's own pickers the real player count: once players 5-N's picks are in the menu
// scenario, if a CPU has a player's character, both pickers run again with SectionParams' count at N
// (racers N..11, avoiding every player's character and with the weight classes even over all 12), and
// the count goes back to 4. MKW_EIGHT_VIEW_CPU_PICKS=0 turns it off.
//
// Addresses: USA in comments, PAL in calls (MKW_GUEST_FUNC takes PAL).

#include "abi_bridge.h"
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

const uint32_t kSectionMgrPtr = MKW_GADDR(809C1E38);
constexpr uint32_t kSectionParams = 0x98;
constexpr uint32_t kSpCount = 292;

// Racedata's menu scenario: 12 racers of 240 bytes from +0xC18 (vehicle +8, character +12, type +16).
constexpr uint32_t kMenuPlayers = 0xC18;
constexpr uint32_t kPlayerSize = 240;
constexpr uint32_t kRacers = 12;
constexpr uint32_t kPlayerVehicle = 8;
constexpr uint32_t kPlayerCharacter = 12;
constexpr uint32_t kPlayerType = 16;
constexpr uint32_t kTypeCpu = 1;
constexpr uint32_t kMenuGameMode = 0xC10 + 0xB48 + 0x8;
constexpr uint32_t kMenuModeFlags = 0xC10 + 0xB48 + 0x28;
constexpr uint32_t kGameModeVs = 1;

bool IsGuestPointer(uint32_t p) {
    return mkw::IsGuestPointer(p); // MEM1, MEM2 (mkw/guest_types.h)
}

uint32_t Character(uint32_t racedata, uint32_t racer) {
    return Memory::Read32(racedata + kMenuPlayers + racer * kPlayerSize + kPlayerCharacter);
}

// The first CPU racer (players..11) with a character one of racers 0..players-1 has, or kRacers.
uint32_t FirstClash(uint32_t racedata, uint32_t players) {
    for (uint32_t cpu = players; cpu < kRacers; ++cpu) {
        if (Memory::Read32(racedata + kMenuPlayers + cpu * kPlayerSize + kPlayerType) != kTypeCpu) {
            continue;
        }
        for (uint32_t p = 0; p < players; ++p) {
            if (Character(racedata, cpu) == Character(racedata, p)) {
                return cpu;
            }
        }
    }
    return kRacers;
}

void LogRacers(uint32_t racedata, const char* when) {
    char line[160];
    int at = 0;
    for (uint32_t r = 0; r < kRacers && at < static_cast<int>(sizeof(line)) - 12; ++r) {
        const uint32_t entry = racedata + kMenuPlayers + r * kPlayerSize;
        at += std::snprintf(line + at, sizeof(line) - at, " %u/%u", Memory::Read32(entry + kPlayerCharacter),
                            Memory::Read32(entry + kPlayerVehicle));
    }
    RT_LOGF("eight-view", "cpu picks: %s (racers 1-12 character/vehicle):%s%c", when, line, 10);
}

void AfterExtraPicks(uint32_t racedata) {
    static const bool s_off = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_CPU_PICKS");
        return v != nullptr && std::strcmp(v, "0") == 0;
    }();
    const uint32_t players = EightViewMenuPlayers();
    const uint32_t mgr = Memory::Read32(kSectionMgrPtr);
    if (players < 5 || players > 8 || !IsGuestPointer(racedata) || !IsGuestPointer(mgr) ||
        Memory::Read32(racedata + kMenuGameMode) != kGameModeVs || (Memory::Read32(racedata + kMenuModeFlags) & 0x2u) != 0) {
        return;
    }
    const uint32_t params = Memory::Read32(mgr + kSectionParams);
    if (!IsGuestPointer(params) || Memory::Read32(params + kSpCount) != 4) {
        return;
    }
    const uint32_t clash = FirstClash(racedata, players);
    if (clash == kRacers) {
        return;
    }
    LogRacers(racedata, s_off ? "CPU has a player's character (MKW_EIGHT_VIEW_CPU_PICKS=0: kept)" : "CPU has a player's character");
    if (s_off) {
        return;
    }
    CpuContext* ctx = TryGetCpuContext();
    if (ctx == nullptr) {
        return;
    }
    const CpuContext saved = *ctx;
    Memory::Write32(params + kSpCount, players);
    MKW_GUEST_FUNC(8083EC28)(ctx); // CharacterSelect: the CPUs' characters (USA 0x808241C8)
    *ctx = saved;
    MKW_GUEST_FUNC(8084745C)(ctx); // KartSelect: the CPUs' vehicles (USA 0x8082A584)
    *ctx = saved;
    Memory::Write32(params + kSpCount, 4);
    LogRacers(racedata, "picked again with the player count");
}
} // namespace eight_view_cpu_picks

// eight_view_picks.cpp, at menu time, after players 5-N's picks are written into the menu scenario's
// racers 4..N-1 (bank 0 back, SectionParams' count 4).
void EightViewCpuPicksAfterExtraPicks(uint32_t racedata) {
    eight_view_cpu_picks::AfterExtraPicks(racedata);
}
