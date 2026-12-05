// Players 5-8 pick their character, vehicle and drift type in the game's own select screens
// (docs/8-player/15-player-picks.md).
//
// The select pages are wired for 4 players (inline 4-entry fields, SectionParams 4-entry pick arrays,
// 4 menu players), so after players 1-4 finish the drift select, the same three pages run a second
// round as a bank: SectionParams' count and picks, the menu scenario's racer entries and SectionPad
// slots 0-3 are saved (bank 0), slots 0-3 are given pads 5-8's controller holders and the count is
// N - 4 (bank 1), and the game's CharacterSelect -> MultiKartSelect -> MultiDriftSelect run unchanged.
// When bank 1's drift select finishes, its picks are kept, bank 0 is put back, and the picks are
// written into the menu scenario's racers 4..N-1 (the racers screens 5-8 follow and pads 5-8 drive)
// each time a race is set up. Every way out of the round puts bank 0 back: forward (the drift select's
// next page or section), back (the first page's back button), and any section change (main menu,
// disconnect, home menu) through SectionMgr::ExitSection.
//
// Addresses: USA in comments, PAL in hooks (MKW_GADDR / REGISTER_* take PAL).

#include "abi_bridge.h"
#include "guest_abi/guest_region.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "mkw/guest_types.h"
#include "runtime_log.h"

#include <dolphin/pad.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>

uint32_t EightViewMenuPlayers(); // eight_view_mode.cpp: the main menu's 2-8 Players pick (0 = none)
bool EightViewMenuExtraCharacters(std::array<uint32_t, 4>& out); // eight_view_menu.cpp: shared-screen picks
bool EightViewMenuExtraVehicles(std::array<uint32_t, 4>& out);   // eight_view_menu.cpp: likewise, vehicles
bool EightViewMenuHoldDriftNext(CpuContext* ctx, uint32_t kind); // eight_view_menu.cpp: the drift page's way on
bool EightViewMenuDriftShared(uint32_t page);                    // eight_view_menu.cpp: players 5-8 on it
void EightViewCpuPicksAfterExtraPicks(uint32_t racedata);         // eight_view_cpu_picks.cpp: no CPU with their characters
// eight_view_mode.cpp: updates an extra GCNController and its holder for pad 5-8 (padIndex 0-3), as
// the race does each input update; returns the PAD error of the status read (-1: no pad).
int32_t EightViewUpdateExtraController(CpuContext* ctx, uint32_t padIndex, uint32_t controller, uint32_t holder,
                                       uint32_t manager);

namespace {

// SectionMgr (USA 0x809BD508): +0 current Section (+8 + id * 4: the section's page of that id, or 0),
// +0x34 SectionPad (inline), +0x98 SectionParams.
const uint32_t kSectionMgrPtr = MKW_GADDR(809C1E38);
const uint32_t kRacedataPtr = MKW_GADDR(809BD728);
const uint32_t kInputManagerPtr = MKW_GADDR(809BD70C);
constexpr uint32_t kSectionPad = 0x34;
constexpr uint32_t kSectionParams = 0x98;

// SectionParams (verified in the select pages' code): +292 menu local count (GetLocalPlayerCount),
// +300 characters (CharacterSelect::OnButtonDriverClick), +316 vehicles (MultiKartSelect::OnUpDownClick),
// +340 Miis, +356 drift (MultiDriftSelect::OnButtonClick: 2 for the first button, 1 for the second),
// +372 teams; 4 x u32 each. +392 starts the MiiGroup (not banked).
constexpr uint32_t kSpBankFirst = 292;
constexpr uint32_t kSpBankEnd = 388;
constexpr uint32_t kSpCount = 292;
constexpr uint32_t kSpCharacters = 300;
constexpr uint32_t kSpVehicles = 316;
constexpr uint32_t kSpDrift = 356;

// Racedata: the menu scenario is +0xC10, its 12 racer entries (240 bytes) from +0xC18. The pickers
// write straight into it at pick time: vehicle +8 (MultiKartSelect::OnUpDownClick), character +12
// (CharacterSelect::OnButtonDriverClick), type +16 (CharacterSelect::OnActivate: racers past the
// count become CPUs), Mii from +0x18 (SectionParams::CopyMiisToRacedata). The CPUs' characters
// (USA 0x808241C8, once every player has a character) and vehicles (USA 0x8082A584, once every player
// has a vehicle) are filled in for racers from the count on, also at menu time. Racedata::InitRace
// then copies the menu scenario into the race scenario.
constexpr uint32_t kMenuPlayers = 0xC18;
constexpr uint32_t kPlayerSize = 240;
constexpr uint32_t kRacers = 12;
constexpr uint32_t kPlayerVehicle = 8;
constexpr uint32_t kPlayerCharacter = 12;
constexpr uint32_t kPlayerType = 16;
constexpr uint32_t kTypeCpu = 1;
constexpr uint32_t kMenuGameMode = 0xC10 + 0xB48 + 0x8; // settings.gameMode (1 VS)
constexpr uint32_t kMenuModeFlags = 0xC10 + 0xB48 + 0x28; // settings.modeFlags (0x2 teams)
constexpr uint32_t kGameModeVs = 1;

// SectionPad: 5 slots of 16 bytes from +4 {current id, new id, status, holder}, mask +0x58.
constexpr uint32_t kSlots = 4;
constexpr uint32_t kSlotMask = 0x58;
constexpr uint32_t kGcnTypeId = 0x24;

// Input::Manager: 4 real holders of 236 bytes from +4; RealControllerHolder +192 drift type (u16,
// RealControllerHolder::SetDriftType USA 0x8051CAB8 writes it and passes it on to the controller).
// MultiDriftSelect sets it on the manager's holder of the menu player's index
// (SectionPad::SetDriftType USA 0x805EB3E4), so bank 1's drift select touches players 1-4's holders.
constexpr uint32_t kManagerHolderBase = 4;
constexpr uint32_t kManagerHolders = 4;
constexpr uint32_t kHolderSize = 236;
constexpr uint32_t kHolderDrift = 192;

// Pages (Page +4 id, +1000 next page id, +1004 previous page id; Menu::LoadNextPage* writes the
// target's +1004, Menu::LoadPrevPage goes back to +1004).
constexpr uint32_t kPageId = 4;
constexpr uint32_t kPagePrev = 1004;
constexpr uint32_t kPageCharacterSelect = 107;
constexpr uint32_t kPageKartSelect = 108;      // single-player kart select: where CharacterSelect goes for 1 player
constexpr uint32_t kPageMultiKartSelect = 129;
constexpr uint32_t kPageMultiDriftSelect = 130;

// Extra controllers for the menus (as RaceinfoPlayer_ct in eight_view_mode.cpp builds them for races).
constexpr uint32_t kGcnControllerSize = 176;
constexpr uint32_t kRealHolderSize = 236;
constexpr uint32_t kGcnChannel = 0x9C;

struct Round {
    bool active = false;
    uint32_t count = 0;          // bank 1's player count (N - 4)
    uint32_t sectionParams = 0;
    uint32_t sectionPad = 0;
    uint32_t racedata = 0;
    uint32_t manager = 0;
    uint32_t characterSelect = 0; // its +1004 is rewritten by entering the round from the drift select
    uint32_t characterSelectPrev = 0;
    uint32_t firstPage = 0;       // the round's first page: CharacterSelect, or MultiKartSelect when
                                  // players 5-8 picked their characters with 1-4 (eight_view_menu.cpp)
    std::array<uint8_t, kSpBankEnd - kSpBankFirst> sectionParamsBank0{};
    std::array<uint8_t, kRacers * kPlayerSize> menuPlayersBank0{};
    std::array<uint32_t, kSlots * 4 + 1> sectionPadBank0{}; // slots 0-3, then the mask
    std::array<uint16_t, kManagerHolders> driftBank0{};
    std::array<uint32_t, 4> controller{};
    std::array<uint32_t, 4> holder{};
    std::array<int32_t, 4> padErr{};
};
Round g_round;

// Bank 1's picks, kept after its round for the races that follow (and as the next round's start).
struct Picks {
    bool valid = false;
    uint32_t forPlayers = 0; // the menu pick (5-8) they were made for
    uint32_t count = 0;
    std::array<uint32_t, 4> character{};
    std::array<uint32_t, 4> vehicle{};
    std::array<uint32_t, 4> drift{}; // SectionParams +356 value: 2 first button, 1 second
};
Picks g_picks;

bool IsGuestPointer(uint32_t p) {
    return mkw::IsGuestPointer(p); // MEM1, MEM2 (mkw/guest_types.h)
}

uint32_t SectionMgr() { return Memory::Read32(kSectionMgrPtr); }

uint32_t SectionPage(uint32_t id) {
    const uint32_t mgr = SectionMgr();
    const uint32_t section = IsGuestPointer(mgr) ? Memory::Read32(mgr) : 0;
    return IsGuestPointer(section) ? Memory::Read32(section + 8 + id * 4) : 0;
}

uint32_t PageId(uint32_t page) { return IsGuestPointer(page) ? Memory::Read32(page + kPageId) : 0xFFFFFFFFu; }

uint32_t ExtraPadControllerId(uint32_t padIndex) { return ((1u + padIndex) << 8) | kGcnTypeId; }

void SetHolderDrift(CpuContext* ctx, uint32_t holder, uint32_t type) {
    const CpuContext saved = *ctx;
    ctx->gpr[3] = holder;
    ctx->gpr[4] = type;
    MKW_GUEST_FUNC(80520F2C)(ctx); // RealControllerHolder::SetDriftType
    *ctx = saved;
}

// Builds pad 5-8's controller and holder for the menus. The menu scene's heap refuses allocations once
// the scene is set up (EGG::ExpHeap::Alloc panics "DAME DAME", eggExpHeap.cpp:174), and the round
// starts mid-menu, so they come from the system heap (as RKSystem's own lasting objects do), made once
// per pad 5-8 and kept for every later round.
uint32_t SystemHeapAlloc(CpuContext* ctx, uint32_t size) {
    const CpuContext saved = *ctx;
    MKW_GUEST_FUNC(80008E84)(ctx); // RKSystem::GetStaticInstance
    const uint32_t heap = Memory::Read32(ctx->gpr[3] + 100); // its system heap
    ctx->gpr[3] = size;
    ctx->gpr[4] = 4;
    ctx->gpr[5] = heap;
    MKW_GUEST_FUNC(80229814)(ctx); // EGG::Heap::Alloc
    const uint32_t block = ctx->gpr[3];
    *ctx = saved;
    return IsGuestPointer(block) ? block : 0;
}
std::array<uint32_t, 4> g_madeController{}, g_madeHolder{};

bool MakeMenuController(CpuContext* ctx, uint32_t i) {
    if (g_madeController[i] != 0) {
        g_round.controller[i] = g_madeController[i];
        g_round.holder[i] = g_madeHolder[i];
        g_round.padErr[i] = 0;
        return true;
    }
    const CpuContext saved = *ctx;
    // The system heap current while they're built (their constructors allocate too).
    MKW_GUEST_FUNC(80008E84)(ctx); // RKSystem::GetStaticInstance
    ctx->gpr[3] = Memory::Read32(ctx->gpr[3] + 100); // its system heap
    MKW_GUEST_FUNC(80229D74)(ctx); // EGG::Heap::BecomeCurrentHeap
    const uint32_t previousHeap = ctx->gpr[3];
    const uint32_t controller = SystemHeapAlloc(ctx, kGcnControllerSize);
    const uint32_t holder = SystemHeapAlloc(ctx, kRealHolderSize);
    const auto restoreHeap = [&] {
        ctx->gpr[3] = previousHeap;
        MKW_GUEST_FUNC(80229D74)(ctx); // EGG::Heap::BecomeCurrentHeap (back)
    };
    if (controller == 0 || holder == 0) {
        restoreHeap();
        *ctx = saved;
        return false;
    }
    ctx->gpr[3] = controller;
    MKW_GUEST_FUNC(8051FFD0)(ctx); // GCNController::__ct
    ctx->gpr[3] = holder;
    MKW_GUEST_FUNC(805220BC)(ctx); // RealControllerHolder::__ct
    ctx->gpr[3] = holder;
    ctx->gpr[4] = controller;
    ctx->gpr[5] = 0;
    MKW_GUEST_FUNC(80521554)(ctx); // RealControllerHolder::SetController
    Memory::Write32(holder + 0xC, controller);
    Memory::Write32(controller + kGcnChannel, 0); // the parameters are filled in for channel 0, as for races
    ctx->gpr[3] = holder + 200;
    ctx->gpr[4] = controller;
    MKW_GUEST_FUNC(80522364)(ctx); // Input::ControllerParams::Fill
    ctx->gpr[3] = holder;
    MKW_GUEST_FUNC(80520EBC)(ctx); // ControllerHolder::CreateRumbleController
    Memory::Write32(controller + kGcnChannel, 4u + i);
    restoreHeap();
    *ctx = saved;
    g_round.controller[i] = controller;
    g_round.holder[i] = holder;
    g_madeController[i] = controller;
    g_madeHolder[i] = holder;
    g_round.padErr[i] = 0; // until its first update: no reconnect screen before the pad is read
    return true;
}

// Whether the drift select of players 1-4 should be followed by a round for players 5-8.
bool WantsRound(uint32_t page) {
    const uint32_t players = EightViewMenuPlayers();
    if (players < 5 || players > 8 || PageId(page) != kPageMultiDriftSelect || EightViewMenuDriftShared(page)) {
        return false; // (players 5-8 picked on this drift select with 1-4: no round)
    }
    const uint32_t mgr = SectionMgr();
    const uint32_t racedata = Memory::Read32(kRacedataPtr);
    if (!IsGuestPointer(mgr) || !IsGuestPointer(racedata)) {
        return false;
    }
    const uint32_t gameMode = Memory::Read32(racedata + kMenuGameMode);
    const uint32_t flags = Memory::Read32(racedata + kMenuModeFlags);
    const uint32_t count = Memory::Read32(Memory::Read32(mgr + kSectionParams) + kSpCount);
    if (gameMode != kGameModeVs || (flags & 0x2u) != 0 || count != 4 || !IsGuestPointer(SectionPage(kPageCharacterSelect)) ||
        !IsGuestPointer(SectionPage(kPageMultiKartSelect))) {
        RT_LOGF("eight-view", "picks: no round for players 5-%u (mode %u, flags %X, count %u); they race the CPUs' picks%c",
                players, gameMode, flags, count, 10);
        return false;
    }
    return true;
}

void StartRound(CpuContext* ctx) {
    const uint32_t players = EightViewMenuPlayers();
    Round round;
    round.count = players - 4;
    const uint32_t mgr = SectionMgr();
    round.sectionParams = Memory::Read32(mgr + kSectionParams);
    round.sectionPad = mgr + kSectionPad;
    round.racedata = Memory::Read32(kRacedataPtr);
    round.manager = Memory::Read32(kInputManagerPtr);
    round.characterSelect = SectionPage(kPageCharacterSelect);
    round.characterSelectPrev = Memory::Read32(round.characterSelect + kPagePrev);
    for (uint32_t k = 0; k < round.sectionParamsBank0.size(); ++k) {
        round.sectionParamsBank0[k] = Memory::Read8(round.sectionParams + kSpBankFirst + k);
    }
    for (uint32_t k = 0; k < round.menuPlayersBank0.size(); ++k) {
        round.menuPlayersBank0[k] = Memory::Read8(round.racedata + kMenuPlayers + k);
    }
    for (uint32_t k = 0; k < kSlots * 4; ++k) {
        round.sectionPadBank0[k] = Memory::Read32(round.sectionPad + 4 + k * 4);
    }
    round.sectionPadBank0[kSlots * 4] = Memory::Read32(round.sectionPad + kSlotMask);
    for (uint32_t p = 0; p < kManagerHolders; ++p) {
        round.driftBank0[p] = IsGuestPointer(round.manager)
                                  ? Memory::Read16(round.manager + kManagerHolderBase + p * kHolderSize + kHolderDrift)
                                  : 0;
    }
    g_round = round;
    for (uint32_t i = 0; i < g_round.count; ++i) {
        if (!MakeMenuController(ctx, i)) {
            RT_LOGF("eight-view", "picks: no memory for player %u's menu controller; no round%c", i + 5, 10);
            g_round = {};
            return;
        }
    }
    // Bank 1: the count, and the cursors where players 5-8 left them last time (else where 1-4 are).
    const uint32_t sp = g_round.sectionParams;
    Memory::Write32(sp + kSpCount, g_round.count);
    g_round.firstPage = kPageCharacterSelect;
    if (g_picks.valid && g_picks.forPlayers == players) {
        for (uint32_t i = 0; i < g_round.count; ++i) {
            Memory::Write32(sp + kSpCharacters + i * 4, g_picks.character[i]);
            Memory::Write32(sp + kSpVehicles + i * 4, g_picks.vehicle[i]);
            Memory::Write32(sp + kSpDrift + i * 4, g_picks.drift[i]);
        }
    }
    // Characters already picked on the shared character select: straight to the vehicles, with
    // those characters where the kart select reads them (SectionParams +300, menu racers 0..).
    std::array<uint32_t, 4> chars{};
    if (std::getenv("MKW_TEST_ROUND_FROM_CHARS") == nullptr && EightViewMenuExtraCharacters(chars)) {
        for (uint32_t i = 0; i < g_round.count; ++i) {
            Memory::Write32(sp + kSpCharacters + i * 4, chars[i]);
            Memory::Write32(g_round.racedata + kMenuPlayers + i * kPlayerSize + kPlayerCharacter, chars[i]);
        }
        g_round.firstPage = kPageMultiKartSelect;
        // ... and vehicles picked on the shared vehicle select too: straight to the drift select.
        std::array<uint32_t, 4> karts{};
        if (EightViewMenuExtraVehicles(karts)) {
            for (uint32_t i = 0; i < g_round.count; ++i) {
                Memory::Write32(sp + kSpVehicles + i * 4, karts[i]);
                Memory::Write32(g_round.racedata + kMenuPlayers + i * kPlayerSize + kPlayerVehicle, karts[i]);
            }
            g_round.firstPage = kPageMultiDriftSelect;
        }
    }
    g_round.active = true;
    RT_LOGF("eight-view", "picks: players 5-%u pick now (bank 1: count %u, SectionPad slots 0-%u = pads 5-%u)%c", players,
            g_round.count, g_round.count - 1, players, 10);
}

// Puts bank 0 back (the count, picks, menu scenario racers, SectionPad slots, drift of players 1-4's
// holders, CharacterSelect's previous page).
void RestoreBank0(CpuContext* ctx) {
    Round& r = g_round;
    for (uint32_t k = 0; k < r.sectionParamsBank0.size(); ++k) {
        Memory::Write8(r.sectionParams + kSpBankFirst + k, r.sectionParamsBank0[k]);
    }
    for (uint32_t k = 0; k < r.menuPlayersBank0.size(); ++k) {
        Memory::Write8(r.racedata + kMenuPlayers + k, r.menuPlayersBank0[k]);
    }
    for (uint32_t k = 0; k < kSlots * 4; ++k) {
        Memory::Write32(r.sectionPad + 4 + k * 4, r.sectionPadBank0[k]);
    }
    Memory::Write32(r.sectionPad + kSlotMask, r.sectionPadBank0[kSlots * 4]);
    if (IsGuestPointer(r.manager)) {
        for (uint32_t p = 0; p < kManagerHolders; ++p) {
            const uint32_t holder = r.manager + kManagerHolderBase + p * kHolderSize;
            if (Memory::Read16(holder + kHolderDrift) != r.driftBank0[p]) {
                SetHolderDrift(ctx, holder, r.driftBank0[p]);
            }
        }
    }
    if (IsGuestPointer(r.characterSelect)) {
        Memory::Write32(r.characterSelect + kPagePrev, r.characterSelectPrev);
    }
    g_round = {};
}

// Writes bank 1's picks into the menu scenario's racers 4..N-1 (still CPU type; the race makes them
// local players once it is built).
void WritePicksToMenuScenario(uint32_t racedata, const char* when) {
    if (!g_picks.valid || g_picks.forPlayers != EightViewMenuPlayers() || !IsGuestPointer(racedata)) {
        return;
    }
    // VS and offline battle (the shared pages run in both; battle was left out, so players 5-8 raced
    // the CPUs' characters there).
    const uint32_t gameMode = mkw::Racedata(racedata).Menu().Settings().GameMode().Get();
    if (gameMode != mkw::Settings::kGameModeVs && gameMode != mkw::Settings::kGameModeBattle) {
        return;
    }
    for (uint32_t i = 0; i < g_picks.count; ++i) {
        const uint32_t entry = racedata + kMenuPlayers + (4 + i) * kPlayerSize;
        if (Memory::Read32(entry + kPlayerType) != kTypeCpu) {
            RT_LOGF("eight-view", "picks: racer %u is not a CPU entry (type %u); left as it is%c", 5 + i,
                    Memory::Read32(entry + kPlayerType), 10);
            continue;
        }
        Memory::Write32(entry + kPlayerCharacter, g_picks.character[i]);
        Memory::Write32(entry + kPlayerVehicle, g_picks.vehicle[i]);
    }
    static const char* s_lastWhen = nullptr;
    if (s_lastWhen != when) {
        s_lastWhen = when;
        RT_LOGF("eight-view", "picks: racers 5-%u get players 5-%u's picks (%s)%c", 4 + g_picks.count, 4 + g_picks.count,
                when, 10);
    }
}

void FinishRound(CpuContext* ctx) {
    Picks picks;
    picks.valid = true;
    picks.forPlayers = EightViewMenuPlayers();
    picks.count = g_round.count;
    for (uint32_t i = 0; i < g_round.count; ++i) {
        const uint32_t entry = g_round.racedata + kMenuPlayers + i * kPlayerSize;
        picks.character[i] = Memory::Read32(entry + kPlayerCharacter);
        picks.vehicle[i] = Memory::Read32(entry + kPlayerVehicle);
        picks.drift[i] = Memory::Read32(g_round.sectionParams + kSpDrift + i * 4);
        RT_LOGF("eight-view", "picks: player %u: character %u, vehicle %u, drift %s%c", 5 + i, picks.character[i],
                picks.vehicle[i], picks.drift[i] == 2 ? "first button" : "second button", 10);
    }
    const uint32_t racedata = g_round.racedata;
    RestoreBank0(ctx);
    g_picks = picks;
    WritePicksToMenuScenario(racedata, "after their round");
    EightViewCpuPicksAfterExtraPicks(racedata);
}

void AbortRound(CpuContext* ctx, const char* why) {
    if (!g_round.active) {
        return;
    }
    RestoreBank0(ctx);
    RT_LOGF("eight-view", "picks: players 5-8's round left (%s); bank 0 back%c", why, 10);
}
} // namespace

// eight_view_menu.cpp: players 5-8 picked character, vehicle and drift on the shared pages, so no
// round of their own: their picks are recorded as a round's would be.
void EightViewPicksSetShared(const std::array<uint32_t, 4>& characters, const std::array<uint32_t, 4>& vehicles,
                             const std::array<uint32_t, 4>& drifts) {
    Picks picks;
    picks.valid = true;
    picks.forPlayers = EightViewMenuPlayers();
    picks.count = picks.forPlayers > 4 ? picks.forPlayers - 4 : 0;
    for (uint32_t i = 0; i < picks.count && i < 4; ++i) {
        picks.character[i] = characters[i];
        picks.vehicle[i] = vehicles[i];
        picks.drift[i] = drifts[i];
        RT_LOGF("eight-view", "picks: player %u: character %u, vehicle %u, drift %s (shared pages)%c", 5 + i,
                characters[i], vehicles[i], drifts[i] == 2 ? "first button" : "second button", 10);
    }
    g_picks = picks;
    WritePicksToMenuScenario(Memory::Read32(kRacedataPtr), "shared pages");
    EightViewCpuPicksAfterExtraPicks(Memory::Read32(kRacedataPtr));
}

// After each SectionPad::Update (boot_race.cpp): during the round, slots 0..N-5 are pads 5-8's, as
// the reconnect code writes slot 4 for races: their holder, their id as current id, and as new id only
// while the pad is there (a missing pad gets the game's reconnect screen).
void EightViewMenuTitlePress(); // eight_view_menu.cpp: any controller can press A on the title screen
void MenuLockAfterSectionPadUpdate(uint32_t sectionPad); // below: a pad 5-8 gone in the menus
void EightViewPicksAfterSectionPadUpdate(uint32_t sectionPad) {
    EightViewMenuTitlePress();
    MenuLockAfterSectionPadUpdate(sectionPad);
    if (!g_round.active || sectionPad != g_round.sectionPad) {
        return;
    }
    for (uint32_t i = 0; i < g_round.count; ++i) {
        const uint32_t slot = sectionPad + 4 + i * 16;
        const uint32_t id = ExtraPadControllerId(i);
        Memory::Write32(slot + 0, id);
        Memory::Write32(slot + 4, g_round.padErr[i] == -1 ? 0u : id);
        Memory::Write32(slot + 8, 0);
        Memory::Write32(slot + 12, g_round.holder[i]);
    }
}

// After Input::Manager::Update (eight_view_mode.cpp): the menu controllers read pads 5-8.
void MenuLockAfterInputUpdate(CpuContext* ctx, uint32_t manager); // below
void EightViewPicksAfterInputUpdate(CpuContext* ctx, uint32_t manager) {
    MenuLockAfterInputUpdate(ctx, manager);
    if (!g_round.active) {
        return;
    }
    for (uint32_t i = 0; i < g_round.count; ++i) {
        g_round.padErr[i] = EightViewUpdateExtraController(ctx, i, g_round.controller[i], g_round.holder[i], manager);
    }
}

// ---- A pad 5-8 that goes away in the 8-player menus ---------------------------------------------
// In the menus the game locks up for a player 1-4 whose controller goes away: every page asks
// SectionPad::GetFirstDeactivatedPad each frame and shows Pages::RecognizePad ("reconnect the
// controller") until the slot is fine again (see eight_view/pads.part.h, "The reconnect screen for
// pads 5-8"). Players 5-8 drive the shared select pages from pads 5-8 directly and have no slot, so
// nothing stopped when one went away. As in a race, the pad borrows SectionPad slot 4 (the menus'
// extra controller, not used by a local multiplayer menu): after each SectionPad::Update the slot is
// written as that pad's (a menu controller and holder for it, its id as current id, and as new id only
// while the pad is there) and its bit added to the mask, so the game shows its own reconnect screen
// for it, with player 5+i's grid as the icon (the white set's GameCube bar i, eight_view_mode.cpp).
// From the player's join on the connect screen until the race (whose own reconnect code takes over).
// While the window is up, a spare controller (on no port and no other player's) that presses A
// becomes the player's, as the window asks ("Please press the A Button"): a pad that died for good
// doesn't hold everyone up. Not while players 5-8's own round (bank 1) is up: there slots 0-3 are
// their pads already.
bool EightViewMenuExtraJoined(uint32_t i);           // eight_view_menu.cpp
bool EightViewRaceActive();                          // eight_view_mode.cpp
extern "C" bool PAD_HLE_ExtraStatus(uint32_t extra, PADStatus* status); // input/pad.cpp: pad 5-8
extern "C" bool PAD_HLE_ControllerAHeld(uint32_t index);                // input/pad.cpp
extern "C" int32_t PAD_HLE_GetExtraPadIndex(uint32_t extra);           // input/pad.cpp
extern "C" void PAD_HLE_SetExtraPadChoice(uint32_t extra, int32_t choice); // input/pad.cpp
extern "C" bool PAD_HLE_TestPadsActive();                               // input/pad.cpp
void MenuLockTakeSpareController(uint32_t i); // below
namespace {
constexpr uint32_t kLockSlot = 4;
constexpr uint32_t kSectionPadMask = 0x58;
constexpr uint32_t kMissingUpdates = 6; // a pad gone this many input updates in a row (not a one-read blip)
struct MenuLock {
    int32_t pad = -1;            // the pad 5-8 (0-3) holding slot 4, or -1
    uint32_t sectionPad = 0;     // the SectionPad it was borrowed from
    std::array<uint32_t, 4> saved{}; // slot 4 as it was
    uint32_t backFor = 0;        // updates the pad has been back (the slot is let go after a few)
    std::array<uint32_t, 4> missing{}; // input updates each pad 5-8 has been gone
};
MenuLock g_lock;

uint32_t MenuTopPage() {
    const uint32_t mgr = SectionMgr();
    const uint32_t section = IsGuestPointer(mgr) ? Memory::Read32(mgr) : 0;
    if (!IsGuestPointer(section)) {
        return 0;
    }
    const uint32_t depth = Memory::Read32(section + 892); // Section: +852 page stack, +892 its depth
    return depth >= 1 && depth <= 10 ? Memory::Read32(section + 852 + (depth - 1) * 4) : 0;
}

bool ExtraPadThere(uint32_t i) {
    PADStatus status{};
    return PAD_HLE_ExtraStatus(i, &status) && status.err == PAD_ERR_NONE;
}
} // namespace

// The pad 5-8 (0-3) holding SectionPad slot 4 for the menu reconnect screen, or -1 (for the reconnect
// window's colour and icon, eight_view_mode.cpp / eight_view_menu.cpp).
int32_t EightViewMenuLockPad() {
    return g_lock.pad;
}

void MenuLockRelease(const char* why) {
    if (g_lock.pad >= 0 && IsGuestPointer(g_lock.sectionPad)) {
        const uint32_t slot = g_lock.sectionPad + 4 + kLockSlot * 16;
        for (uint32_t k = 0; k < 4; ++k) {
            Memory::Write32(slot + k * 4, g_lock.saved[k]);
        }
        RT_LOGF("eight-view", "menu: player %u's pad lets go of SectionPad slot %u (%s)%c", 5 + g_lock.pad, kLockSlot, why, 10);
    }
    g_lock.pad = -1;
    g_lock.sectionPad = 0;
    g_lock.backFor = 0;
}

void MenuLockAfterInputUpdate(CpuContext* ctx, uint32_t manager) {
    const uint32_t players = EightViewMenuPlayers();
    if (players < 5 || players > 8 || g_round.active || EightViewRaceActive()) {
        g_lock.missing = {};
        if (g_lock.pad >= 0) {
            MenuLockRelease(g_round.active ? "players 5-8's round" : "race");
        }
        return;
    }
    // (The connect screen too: there the game waits for players 1-4 the same way, and a player 5-8
    // who joined keeps their place, as the user's playtest of Dec 5, 2026 asked.)
    for (uint32_t i = 0; i < 4; ++i) {
        const bool watched = i < players - 4 && EightViewMenuExtraJoined(i);
        if (!watched || ExtraPadThere(i)) {
            g_lock.missing[i] = 0;
        } else if (g_lock.missing[i] < kMissingUpdates) {
            ++g_lock.missing[i];
        }
    }
    if (g_lock.pad < 0) {
        for (uint32_t i = 0; i < players - 4; ++i) {
            if (g_lock.missing[i] >= kMissingUpdates && MakeMenuController(ctx, i)) {
                g_lock.pad = static_cast<int32_t>(i);
                g_lock.backFor = 0;
                RT_LOGF("eight-view", "menu: player %u's pad went away; the game waits for it (SectionPad slot %u)%c", 5 + i,
                        kLockSlot, 10);
                break;
            }
        }
    }
    if (g_lock.pad < 0) {
        return;
    }
    const uint32_t i = static_cast<uint32_t>(g_lock.pad);
    // Its holder reads the pad (the reconnect screen takes the reconnected pad's presses).
    EightViewUpdateExtraController(ctx, i, g_madeController[i], g_madeHolder[i], manager);
    if (g_lock.missing[i] == 0) {
        if (g_lock.backFor == 0) {
            RT_LOGF("eight-view", "menu: player %u's pad is back%c", 5 + i, 10);
        }
        // Fine for a few updates (the reconnect screen closes), then the slot goes back.
        if (++g_lock.backFor > 30) {
            MenuLockRelease("pad back");
        }
    } else {
        g_lock.backFor = 0;
        MenuLockTakeSpareController(i);
    }
}

// A spare controller's A press while player 5+i's reconnect window is up: that controller is theirs.
void MenuLockTakeSpareController(uint32_t i) {
    static std::array<bool, 16> s_a{};
    if (PAD_HLE_TestPadsActive()) {
        return; // (test pads 5-8 are players 5-8's, whatever is picked)
    }
    const uint32_t count = std::min<uint32_t>(PADCount(), static_cast<uint32_t>(s_a.size()));
    for (uint32_t c = 0; c < count; ++c) {
        const bool a = PAD_HLE_ControllerAHeld(c);
        const bool pressed = a && !s_a[c];
        s_a[c] = a;
        if (!pressed) {
            continue;
        }
        bool taken = false;
        for (uint32_t port = 0; port < PAD_CHANMAX; ++port) {
            taken |= PADGetIndexForPort(port) == static_cast<int32_t>(c);
        }
        for (uint32_t e = 0; e < 4; ++e) {
            taken |= PAD_HLE_GetExtraPadIndex(e) == static_cast<int32_t>(c);
        }
        if (taken) {
            continue;
        }
        PAD_HLE_SetExtraPadChoice(i, static_cast<int32_t>(c));
        RT_LOGF("eight-view", "menu: controller %u pressed A; it is player %u's now%c", c + 1, 5 + i, 10);
        return;
    }
}

void MenuLockAfterSectionPadUpdate(uint32_t sectionPad) {
    if (g_lock.pad < 0 || !IsGuestPointer(sectionPad)) {
        return;
    }
    const uint32_t i = static_cast<uint32_t>(g_lock.pad);
    const uint32_t slot = sectionPad + 4 + kLockSlot * 16;
    if (g_lock.sectionPad != sectionPad) {
        if (g_lock.sectionPad != 0) {
            MenuLockRelease("another SectionPad");
            return;
        }
        if ((Memory::Read32(sectionPad + kSectionPadMask) & (1u << kLockSlot)) != 0) {
            static bool s_logged = false;
            if (!s_logged) {
                s_logged = true;
                RT_LOGF("eight-view", "menu: SectionPad slot %u is in use; no reconnect screen for players 5-8%c", kLockSlot, 10);
            }
            return;
        }
        for (uint32_t k = 0; k < 4; ++k) {
            g_lock.saved[k] = Memory::Read32(slot + k * 4);
        }
        g_lock.sectionPad = sectionPad;
    }
    const uint32_t id = ExtraPadControllerId(i);
    Memory::Write32(slot + 0, id);
    Memory::Write32(slot + 4, g_lock.missing[i] == 0 ? id : 0u);
    Memory::Write32(slot + 8, 0);
    Memory::Write32(slot + 12, g_madeHolder[i]);
    Memory::Write32(sectionPad + kSectionPadMask, Memory::Read32(sectionPad + kSectionPadMask) | (1u << kLockSlot));
}

// Racedata::InitRace (eight_view_mode.cpp, before the menu scenario is copied).
void EightViewPicksBeforeInitRace(CpuContext* ctx, uint32_t racedata) {
    AbortRound(ctx, "race set up");
    WritePicksToMenuScenario(racedata, "race setup");
}

// RaceinfoPlayer_ct (eight_view_mode.cpp): the drift type player 5+slot picked, for their race holder.
void EightViewPicksApplyDrift(CpuContext* ctx, uint32_t holder, uint32_t slot) {
    if (!g_picks.valid || g_picks.forPlayers != EightViewMenuPlayers() || slot >= g_picks.count) {
        return;
    }
    // MultiDriftSelect passes SectionPad::SetDriftType 1 for its first button (SectionParams 2), 0 for
    // its second (SectionParams 1).
    SetHolderDrift(ctx, holder, g_picks.drift[slot] == 2 ? 1u : 0u);
}

// Menu::LoadNextPageById(page, id, button) (USA 0x8081F828).
extern "C" void Menu_LoadNextPageById_80837720(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    if (EightViewMenuHoldDriftNext(ctx, 0)) {
        return; // players 5-8 are still picking their drift on this page (eight_view_menu.cpp)
    }
    if (std::getenv("MKW_TEST_PADS") != nullptr) {
        RT_LOGF("eight-view", "test: Menu_LoadNextPageById_80837720 from page %u to %u (round %d)%c", PageId(page), ctx->gpr[4],
                g_round.active ? 1 : 0, 10);
    }
    if (!g_round.active && WantsRound(page)) {
        StartRound(ctx);
        if (g_round.active) {
            ctx->gpr[4] = g_round.firstPage;
        }
    } else if (g_round.active && PageId(page) == kPageMultiDriftSelect) {
        FinishRound(ctx);
    }
    MKW_GUEST_NEXT(80837720)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80837720, Menu_LoadNextPageById_80837720, "Menu_LoadNextPageById_80837720");

// Menu::ChangeSectionById(page, section, button) (USA 0x8081FF48): the drift select's way on when the
// courses are random or in order. Players 1-4's: to players 5-8's character select instead.
extern "C" void Menu_ChangeSectionById_80837e40(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    if (EightViewMenuHoldDriftNext(ctx, 1)) {
        return; // players 5-8 are still picking their drift on this page (eight_view_menu.cpp)
    }
    if (std::getenv("MKW_TEST_PADS") != nullptr) {
        RT_LOGF("eight-view", "test: Menu_ChangeSectionById_80837e40 from page %u to %u (round %d)%c", PageId(page), ctx->gpr[4],
                g_round.active ? 1 : 0, 10);
    }
    if (!g_round.active && WantsRound(page)) {
        StartRound(ctx);
        if (g_round.active) {
            ctx->gpr[4] = g_round.firstPage;
            MKW_GUEST_NEXT(80837720)(ctx); // Menu::LoadNextPageById(page, CharacterSelect, button)
            return;
        }
    } else if (g_round.active && PageId(page) == kPageMultiDriftSelect) {
        FinishRound(ctx);
    }
    MKW_GUEST_NEXT(80837E40)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80837E40, Menu_ChangeSectionById_80837e40, "Menu_ChangeSectionById_80837e40");

// Menu::LoadPrevPage(page, button) (USA 0x8081FC54): back out of players 5-8's character select goes
// back to players 1-4's drift select, with bank 0.
extern "C" void Menu_LoadPrevPage_80837b4c(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    const bool leaving = g_round.active && PageId(page) == g_round.firstPage;
    MKW_GUEST_NEXT(80837B4C)(ctx);
    if (leaving) {
        AbortRound(ctx, "back to players 1-4's drift select");
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80837B4C, Menu_LoadPrevPage_80837b4c, "Menu_LoadPrevPage_80837b4c");

// Menu::LoadNextPageWithDelayById(page, id, delay) (USA 0x8081F724): CharacterSelect goes to the
// single-player kart select for 1 player, which this section doesn't have; a 5-player round uses the
// multiplayer one.
bool EightViewMenuHoldCharacterNext(CpuContext* ctx); // eight_view_menu.cpp
extern "C" void Menu_LoadNextPageWithDelayById_8083761c(CpuContext* ctx) {
    if (EightViewMenuHoldCharacterNext(ctx)) {
        return; // players 5-8 are still picking their characters
    }
    if (g_round.active && PageId(ctx->gpr[3]) == kPageCharacterSelect && ctx->gpr[4] == kPageKartSelect &&
        !IsGuestPointer(SectionPage(kPageKartSelect))) {
        ctx->gpr[4] = kPageMultiKartSelect;
    }
    MKW_GUEST_NEXT(8083761C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8083761C, Menu_LoadNextPageWithDelayById_8083761c,
                           "Menu_LoadNextPageWithDelayById_8083761c");

// SectionMgr::ExitSection (USA 0x80604304): every section change (main menu, disconnects, the race).
void EightViewMenuSectionExit(); // eight_view_menu.cpp
void EightViewRestoreReconnectGlyph(); // eight_view_mode.cpp: a menu reconnect screen's grid icon
void ClearResultRows(); // wipe.part.h: results rows recoloured for players 5-8
extern "C" void SectionMgr_ExitSection_8063519c(CpuContext* ctx) {
    AbortRound(ctx, "section exit");
    MenuLockRelease("section exit");
    EightViewRestoreReconnectGlyph();
    EightViewMenuSectionExit();
    // The standings and victory pages live in this section's heap: forget their rows before it goes.
    ClearResultRows();
    MKW_GUEST_NEXT(8063519C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8063519C, SectionMgr_ExitSection_8063519c, "SectionMgr_ExitSection_8063519c");

// CtrlMenuCharacterSelect::OnMiiButtonClick (USA 0x807DD7F0): the Mii slots (SectionParams +340, the
// MiiGroup) aren't banked, so players 5-8 can't pick a Mii.
extern "C" void CtrlMenuCharacterSelect_OnMiiButtonClick_807e3880(CpuContext* ctx) {
    if (g_round.active) {
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            RT_LOGF("eight-view", "picks: Mii characters are for players 1-4 only%c", 10);
        }
        return;
    }
    MKW_GUEST_NEXT(807E3880)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807E3880, CtrlMenuCharacterSelect_OnMiiButtonClick_807e3880,
                           "CtrlMenuCharacterSelect_OnMiiButtonClick_807e3880");

bool EightViewPicksRoundActive() {
    return g_round.active;
}
