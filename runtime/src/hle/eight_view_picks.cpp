// Players 5-8 pick their character, vehicle and drift type in the game's own select screens
// (docs/8-player/15-player-picks.md), and this file keeps those picks (eight_view_picks.h).
//
// The usual way: players 5-8 pick on the same pages as players 1-4 (the shared pages, eight_view_menu.cpp),
// which record each pick here. The older way, still used when MKW_EIGHT_VIEW_SHARED_KARTS=0: the select
// pages are wired for 4 players (inline 4-entry fields, SectionParams 4-entry pick arrays, 4 menu
// players), so after players 1-4 finish the drift select, the same three pages run a second round as a
// bank: SectionParams' count and picks, the menu scenario's racer entries and SectionPad
// slots 0-3 are saved (bank 0), slots 0-3 are given pads 5-8's controller holders and the count is
// N - 4 (bank 1), and the game's CharacterSelect -> MultiKartSelect -> MultiDriftSelect run unchanged.
// When bank 1's drift select finishes, its picks are kept, bank 0 is put back, and the picks are
// written into the menu scenario's racers 4..N-1 (the racers screens 5-8 follow and pads 5-8 drive)
// each time a race is set up. Every way out of the round puts bank 0 back: forward (the drift select's
// next page or section), back (the first page's back button), and any section change (main menu,
// disconnect, home menu) through SectionMgr::ExitSection.
//
// A 9-12 player game (docs/8-player/66 section 10): players 1-8 pick on the shared pages, then players 9-N pick in
// a round of their own the same way (bank 1 = players 9-N on SectionPad slots 0..N-9, pads 9-N), from the shared
// drift select's way on. Their picks are kept after players 5-8's (picks index 4..N-5) and written into racers 8..N-1.
//
// Addresses: USA in comments, PAL in hooks (MKW_GADDR / REGISTER_* take PAL).

#include "eight_view_picks.h"
#include "hle/input/pad_hle.h"
#include "env_switches.h"

#include "abi_bridge.h"
#include "eight_view_pads.h"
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
uint32_t EightViewMenuTwelvePlayers(); // main_menu.part.h: the 9-12 Players pick (0 = none)
bool EightViewMenuTwelveShared();      // eight_view_menu.cpp: players 9-N pick on the shared pages (no round)
bool EightViewMenuHoldDriftNext(CpuContext* ctx, uint32_t kind); // eight_view_menu.cpp: the drift page's way on
bool EightViewMenuDriftShared(uint32_t page);                    // eight_view_menu.cpp: players 5-8 on it
void EightViewMenuHideExtrasForRound(bool hide);                  // eight_view_menu.cpp: players 5-8's, in a 9-12 round
void EightViewSlotColours(uint32_t slot, int16_t a[4], int16_t b[4]); // eight_view_mode.cpp: player 5-12's two colours
void EightViewCpuPicksAfterExtraPicks(uint32_t racedata);         // eight_view_cpu_picks.cpp: no CPU with their characters
void EightViewCpuPicksAtRaceSetup(CpuContext* ctx, uint32_t racedata); // the same, at each race setup
// eight_view_mode.cpp: updates an extra GCNController and its holder for pad 5-8 (padIndex 0-3), as
// the race does each input update; returns the PAD error of the status read (-1: no pad).
int32_t EightViewUpdateExtraController(CpuContext* ctx, uint32_t padIndex, uint32_t controller, uint32_t holder,
                                       uint32_t manager);

namespace {

// SectionMgr (USA 0x809BD508): +0 current Section (+8 + id * 4: the section's page of that id, or 0),
// +0x34 SectionPad (inline), +0x98 SectionParams.
const uint32_t kRacedataPtr = MKW_GADDR(809BD728);
const uint32_t kInputManagerPtr = MKW_GADDR(809BD70C);
constexpr uint32_t kSectionPad = 0x34;
constexpr uint32_t kSectionParams = 0x98;

// SectionParams (mkw::SectionParams): +292 menu local count, +300 characters, +316 vehicles, +340 Miis,
// +356 drift, +372 teams; 4 x u32 each. The round banks +292 up to the MiiGroup at +392 (not banked).
constexpr uint32_t kSpBankFirst = 292;
constexpr uint32_t kSpBankEnd = 388;

// Racedata's menu scenario (mkw::Racedata::Menu()): its 12 racers. The pickers write straight into it
// at pick time: vehicle (MultiKartSelect::OnUpDownClick), character (CharacterSelect::OnButtonDriverClick),
// type (CharacterSelect::OnActivate: racers past the count become CPUs), Mii (SectionParams::
// CopyMiisToRacedata). The CPUs' characters (USA 0x808241C8, once every player has a character) and
// vehicles (USA 0x8082A584, once every player has a vehicle) are filled in for racers from the count
// on, also at menu time. Racedata::InitRace then copies the menu scenario into the race scenario.
constexpr uint32_t kMenuRacersBytes = mkw::kRacerCount * mkw::ScenarioPlayer::kSize;
uint32_t MenuRacersAddress(uint32_t racedata) { return mkw::Racedata(racedata).Menu().Player(0).Address(); }
mkw::ScenarioPlayer MenuRacer(uint32_t racedata, uint32_t racer) { return mkw::Racedata(racedata).Menu().Player(racer); }

// SectionPad: 5 slots of 16 bytes from +4 {current id, new id, status, holder}, mask +0x58.
constexpr uint32_t kSlots = 4;
constexpr uint32_t kSlotMask = 0x58;

// Input::Manager: 4 real holders of 236 bytes from +4; RealControllerHolder +192 drift type (u16,
// RealControllerHolder::SetDriftType USA 0x8051CAB8 writes it and passes it on to the controller).
// MultiDriftSelect sets it on the manager's holder of the menu player's index
// (SectionPad::SetDriftType USA 0x805EB3E4), so bank 1's drift select touches players 1-4's holders.
constexpr uint32_t kManagerHolderBase = 4;
constexpr uint32_t kManagerHolders = 4;
constexpr uint32_t kHolderSize = 236;
constexpr uint32_t kHolderDrift = 192;

// Pages (Page +4 id, +1000 next page id, +1004 previous page id; Menu::LoadNextPage* writes the
// target's +1004, Menu::LoadPrevPage goes back to +1004). Ids: mkw::page.
constexpr uint32_t kPageId = 4;
constexpr uint32_t kPagePrev = 1004;

// Extra controllers for the menus (as RaceinfoPlayer_ct in eight_view_mode.cpp builds them for races).
constexpr uint32_t kGcnControllerSize = 176;
constexpr uint32_t kRealHolderSize = 236;
constexpr uint32_t kGcnChannel = 0x9C;

// The menus' player colour table (PAL 0x80895CC0; UpDownControl::Update and the other select pages colour players 1-4's
// boxes and cursors from it): per player 24 bytes, colour A, colour B and the single colour S, each s16 RGBA. A 9-12
// player game's round for players 9-N gives entries 0..N-9 players 9-N's colours (A, B from their HUD colours, S = A
// with the entry's own alpha) and puts the table back when the round ends.
constexpr uint32_t kMenuColourEntry = 24;
std::array<uint8_t, kMenuColourEntry * kNativeLocals> g_menuColoursSaved{};
bool g_menuColoursSwapped = false;
void SwapMenuColours(uint32_t first, uint32_t count) {
    const uint32_t table = MKW_GADDR(80895CC0);
    if (!g_menuColoursSwapped) {
        for (uint32_t k = 0; k < g_menuColoursSaved.size(); ++k) {
            g_menuColoursSaved[k] = Memory::Read8(table + k);
        }
        g_menuColoursSwapped = true;
    }
    for (uint32_t i = 0; i < count && i < kNativeLocals; ++i) {
        int16_t a[4], b[4];
        EightViewSlotColours(kNativeLocals + first + i, a, b);
        const uint32_t entry = table + i * kMenuColourEntry;
        const uint16_t alphaS = Memory::Read16(entry + 16 + 6);
        for (uint32_t k = 0; k < 4; ++k) {
            Memory::Write16(entry + k * 2, static_cast<uint16_t>(a[k]));
            Memory::Write16(entry + 8 + k * 2, static_cast<uint16_t>(b[k]));
            Memory::Write16(entry + 16 + k * 2, k < 3 ? static_cast<uint16_t>(a[k]) : alphaS);
        }
    }
    RT_LOGF("eight-view", "picks: menu colours 1-%u are players %u-%u's for the round%c", count, kNativeLocals + first + 1,
            kNativeLocals + first + count, 10);
}
void RestoreMenuColours() {
    if (!g_menuColoursSwapped) {
        return;
    }
    const uint32_t table = MKW_GADDR(80895CC0);
    for (uint32_t k = 0; k < g_menuColoursSaved.size(); ++k) {
        Memory::Write8(table + k, g_menuColoursSaved[k]);
    }
    g_menuColoursSwapped = false;
}

struct Round {
    bool active = false;
    uint32_t first = 0;          // the round's first extra player: 0 (players 5-N), 4 (a 9-12 game's players 9-N)
    uint32_t count = 0;          // bank 1's player count (N - 4, or N - 8)
    uint32_t sectionParams = 0;
    uint32_t sectionPad = 0;
    uint32_t racedata = 0;
    uint32_t manager = 0;
    uint32_t characterSelect = 0; // its +1004 is rewritten by entering the round from the drift select
    uint32_t characterSelectPrev = 0;
    uint32_t firstPage = 0;       // the round's first page: CharacterSelect, or MultiKartSelect when
                                  // players 5-8 picked their characters with 1-4 (eight_view_menu.cpp)
    std::array<uint8_t, kSpBankEnd - kSpBankFirst> sectionParamsBank0{};
    std::array<uint8_t, kMenuRacersBytes> menuPlayersBank0{};
    std::array<uint32_t, kSlots * 4 + 1> sectionPadBank0{}; // slots 0-3, then the mask
    std::array<uint16_t, kManagerHolders> driftBank0{};
    std::array<uint32_t, kExtraLocals> controller{};
    std::array<uint32_t, kExtraLocals> holder{};
    std::array<int32_t, kExtraLocals> padErr{};
};
Round g_round;

// Players 5-8's picks (eight_view_picks.h): the shared pages' and the round's, for the pages' starts
// and for the races that follow.
constexpr uint32_t kPickKinds = static_cast<uint32_t>(ExtraPick::kCount);
struct Picks {
    uint32_t forPlayers = 0; // the menu pick (5-8) they were made for; another pick forgets them
    std::array<std::array<int32_t, kExtraLocals>, kPickKinds> last{}; // the last picks (-1 none), the pages' starts
    std::array<std::array<bool, kExtraLocals>, kPickKinds> done{};    // picked on this pass through the pages
    // Racers 5-N's, once character, vehicle and drift are all picked (after the drift select).
    bool valid = false;
    uint32_t count = 0;
    std::array<uint32_t, kExtraLocals> character{};
    std::array<uint32_t, kExtraLocals> vehicle{};
    std::array<uint32_t, kExtraLocals> drift{}; // SectionParams drift value: 2 first button, 1 second
};
Picks FreshPicks(uint32_t players) {
    Picks p;
    p.forPlayers = players;
    for (auto& kind : p.last) {
        kind.fill(-1);
    }
    return p;
}
Picks g_picks = FreshPicks(0);

// The store for the current player pick: forgotten when the main menu's pick changes.
Picks& Store() {
    // (a 9-12 player game picking on the shared pages: all its players' picks; with the round: players 5-8's here)
    const uint32_t players = EightViewMenuTwelveShared() ? EightViewMenuTwelvePlayers() : EightViewMenuPlayers();
    if (g_picks.forPlayers != players) {
        if (g_picks.forPlayers != 0 && players != 0) {
            RT_LOGF("eight-view", "picks: %u players now (were %u); players 5-8's picks forgotten%c", players,
                    g_picks.forPlayers, 10);
        }
        g_picks = FreshPicks(players);
    }
    return g_picks;
}
uint32_t StorePlayers() {
    const uint32_t players = Store().forPlayers;
    return players > kNativeLocals && players <= kMaxLocals ? players - kNativeLocals : 0;
}

bool IsGuestPointer(uint32_t p) {
    return mkw::IsGuestPointer(p); // MEM1, MEM2 (mkw/guest_types.h)
}

uint32_t SectionMgr() { return mkw::SectionMgr::Get().Address(); }

uint32_t SectionPage(uint32_t id) { return mkw::SectionMgr::Get().Section().Page(id); }

uint32_t PageId(uint32_t page) { return IsGuestPointer(page) ? Memory::Read32(page + kPageId) : 0xFFFFFFFFu; }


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
std::array<uint32_t, kExtraLocals> g_madeController{}, g_madeHolder{};

// Round slot `i` (bank 1's player i+1) gets extra player `extra`'s (pad 5+extra) controller.
bool MakeMenuController(CpuContext* ctx, uint32_t i, uint32_t extra) {
    if (g_madeController[extra] != 0) {
        g_round.controller[i] = g_madeController[extra];
        g_round.holder[i] = g_madeHolder[extra];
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
    Memory::Write32(controller + kGcnChannel, kNativeLocals + extra);
    restoreHeap();
    *ctx = saved;
    g_round.controller[i] = controller;
    g_round.holder[i] = holder;
    g_madeController[extra] = controller;
    g_madeHolder[extra] = holder;
    g_round.padErr[i] = 0; // until its first update: no reconnect screen before the pad is read
    return true;
}

// A 9-12 player game's players 9-N, after players 1-8 picked on the shared pages (0 otherwise).
uint32_t TwelveRoundPlayers() {
    const uint32_t twelve = EightViewMenuTwelvePlayers();
    if (EightViewMenuTwelveShared() || twelve <= kEightLocals || twelve > kMaxLocals || EnvSwitches::Get("MKW_TWELVE_NO_PICKS") != nullptr) {
        return 0;
    }
    return twelve - kEightLocals;
}

// Whether the drift select should be followed by a round: players 5-8's after players 1-4's drift select (the
// older way), or a 9-12 player game's players 9-N's after the shared drift select (players 1-8's).
bool WantsRound(uint32_t page) {
    const uint32_t players = EightViewMenuPlayers();
    if (players <= kNativeLocals || players > kMaxLocals || PageId(page) != mkw::page::kMultiDriftSelect) {
        return false;
    }
    if (EightViewMenuDriftShared(page) && TwelveRoundPlayers() == 0) {
        return false; // (players 5-8 picked on this drift select with 1-4: no round)
    }
    const mkw::RaceScenario menu = mkw::Racedata::Get().Menu();
    const mkw::SectionParams params = mkw::SectionParams::Get();
    if (!menu.Valid() || !params.Valid()) {
        return false;
    }
    const uint32_t gameMode = menu.Settings().GameMode().Get();
    const uint32_t flags = menu.Settings().ModeFlags().Get();
    const uint32_t count = params.MenuPlayerCount().Get();
    // Team VS: a 9-12 player game's round for players 9-N runs as in plain VS (character, vehicle, drift; then the
    // drift page's own way on, the team page, where the game's team assignment places them as before). The older
    // players 5-8 round stays plain VS only.
    const bool twelveRound = EightViewMenuDriftShared(page) && TwelveRoundPlayers() > 0;
    const bool teams = (flags & mkw::Settings::kModeFlagTeams) != 0;
    if (gameMode != mkw::Settings::kGameModeVs || (teams && !twelveRound) || count != kNativeLocals ||
        !IsGuestPointer(SectionPage(mkw::page::kCharacterSelect)) || !IsGuestPointer(SectionPage(mkw::page::kMultiKartSelect))) {
        RT_LOGF("eight-view", "picks: no round for players %u-%u (mode %u, flags %X, count %u); they race the CPUs' picks%c",
                EightViewMenuDriftShared(page) ? kEightLocals + 1 : kNativeLocals + 1,
                EightViewMenuDriftShared(page) ? EightViewMenuTwelvePlayers() : players, gameMode, flags, count, 10);
        return false;
    }
    return true;
}

void StartRound(CpuContext* ctx, bool twelve) {
    const uint32_t players = EightViewMenuPlayers();
    Round round;
    round.first = twelve ? kEightLocals - kNativeLocals : 0u;
    round.count = twelve ? TwelveRoundPlayers() : players - kNativeLocals;
    const uint32_t mgr = SectionMgr();
    round.sectionParams = Memory::Read32(mgr + kSectionParams);
    round.sectionPad = mgr + kSectionPad;
    round.racedata = Memory::Read32(kRacedataPtr);
    round.manager = Memory::Read32(kInputManagerPtr);
    round.characterSelect = SectionPage(mkw::page::kCharacterSelect);
    round.characterSelectPrev = Memory::Read32(round.characterSelect + kPagePrev);
    for (uint32_t k = 0; k < round.sectionParamsBank0.size(); ++k) {
        round.sectionParamsBank0[k] = Memory::Read8(round.sectionParams + kSpBankFirst + k);
    }
    const uint32_t racers = MenuRacersAddress(round.racedata);
    for (uint32_t k = 0; k < round.menuPlayersBank0.size(); ++k) {
        round.menuPlayersBank0[k] = Memory::Read8(racers + k);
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
        if (!MakeMenuController(ctx, i, g_round.first + i)) {
            RT_LOGF("eight-view", "picks: no memory for player %u's menu controller; no round%c", g_round.first + i + kNativeLocals + 1, 10);
            g_round = {};
            return;
        }
    }
    // Bank 1: the count, and the cursors where players 5-8 left them last time (else where 1-4 are).
    const mkw::SectionParams sp(g_round.sectionParams);
    sp.MenuPlayerCount().Set(g_round.count);
    g_round.firstPage = mkw::page::kCharacterSelect;
    for (uint32_t i = 0; i < g_round.count; ++i) {
        const int32_t character = EightViewPickLast(ExtraPick::kCharacter, g_round.first + i);
        const int32_t vehicle = EightViewPickLast(ExtraPick::kVehicle, g_round.first + i);
        const int32_t drift = EightViewPickLast(ExtraPick::kDrift, g_round.first + i);
        if (character >= 0) sp.Character(i).Set(static_cast<uint32_t>(character));
        if (vehicle >= 0) sp.Vehicle(i).Set(static_cast<uint32_t>(vehicle));
        if (drift >= 0) sp.Drift(i).Set(static_cast<uint32_t>(drift));
    }
    // Characters already picked on the shared character select: straight to the vehicles, with
    // those characters where the kart select reads them (SectionParams, menu racers 0..).
    std::array<uint32_t, kExtraLocals> chars{};
    if (!twelve && EnvSwitches::Get("MKW_TEST_ROUND_FROM_CHARS") == nullptr && EightViewPicksAllDone(ExtraPick::kCharacter, &chars)) {
        for (uint32_t i = 0; i < g_round.count; ++i) {
            sp.Character(i).Set(chars[i]);
            MenuRacer(g_round.racedata, i).CharacterId().Set(chars[i]);
        }
        g_round.firstPage = mkw::page::kMultiKartSelect;
        // ... and vehicles picked on the shared vehicle select too: straight to the drift select.
        std::array<uint32_t, kExtraLocals> karts{};
        if (EightViewPicksAllDone(ExtraPick::kVehicle, &karts)) {
            for (uint32_t i = 0; i < g_round.count; ++i) {
                sp.Vehicle(i).Set(karts[i]);
                MenuRacer(g_round.racedata, i).KartId().Set(karts[i]);
            }
            g_round.firstPage = mkw::page::kMultiDriftSelect;
        }
    }
    g_round.active = true;
    if (twelve) {
        EightViewMenuHideExtrasForRound(true); // players 5-8's boxes and tags from the shared pages
        SwapMenuColours(g_round.first, g_round.count); // the round's boxes and cursors in players 9-N's colours
    }
    const uint32_t from = kNativeLocals + g_round.first + 1, to = kNativeLocals + g_round.first + g_round.count;
    RT_LOGF("eight-view", "picks: players %u-%u pick now (bank 1: count %u, SectionPad slots 0-%u = pads %u-%u)%c", from, to,
            g_round.count, g_round.count - 1, from, to, 10);
}

// Puts bank 0 back (the count, picks, menu scenario racers, SectionPad slots, drift of players 1-4's
// holders, CharacterSelect's previous page).
void RestoreBank0(CpuContext* ctx) {
    Round& r = g_round;
    if (r.first > 0) {
        EightViewMenuHideExtrasForRound(false);
        RestoreMenuColours();
    }
    for (uint32_t k = 0; k < r.sectionParamsBank0.size(); ++k) {
        Memory::Write8(r.sectionParams + kSpBankFirst + k, r.sectionParamsBank0[k]);
    }
    const uint32_t racers = MenuRacersAddress(r.racedata);
    for (uint32_t k = 0; k < r.menuPlayersBank0.size(); ++k) {
        Memory::Write8(racers + k, r.menuPlayersBank0[k]);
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

// Writes players 5-N's race picks into the menu scenario's racers 4..N-1 (still CPU type; the race
// makes them local players once it is built).
void WritePicksToMenuScenario(uint32_t racedata, const char* when) {
    const Picks& picks = Store();
    if (!picks.valid || !IsGuestPointer(racedata)) {
        return;
    }
    // VS and offline battle (the shared pages run in both; battle was left out, so players 5-8 raced
    // the CPUs' characters there).
    const mkw::RaceScenario menu = mkw::Racedata(racedata).Menu();
    const uint32_t gameMode = menu.Settings().GameMode().Get();
    if (gameMode != mkw::Settings::kGameModeVs && gameMode != mkw::Settings::kGameModeBattle) {
        return;
    }
    for (uint32_t i = 0; i < picks.count; ++i) {
        const mkw::ScenarioPlayer racer = menu.Player(kNativeLocals + i);
        if (!racer.IsCpu()) {
            RT_LOGF("eight-view", "picks: racer %u is not a CPU entry (type %u); left as it is%c", kNativeLocals + 1 + i,
                    racer.PlayerType().Get(), 10);
            continue;
        }
        racer.CharacterId().Set(picks.character[i]);
        racer.KartId().Set(picks.vehicle[i]);
    }
    // Players 5-12's Miis into their racers, by the game's own copy (SectionParams::CopyMiisToRacedata, USA
    // 0x805CDBFC: Mii store slot r -> menu racer r, all 12, empty slots skipped; it runs for players 1-4 on each
    // of their picks).
    bool anyMii = false;
    for (uint32_t i = 0; i < picks.count; ++i) {
        anyMii = anyMii || picks.character[i] >= 24;
    }
    if (anyMii) {
        CpuContext* ctx = TryGetCpuContext();
        const mkw::SectionParams params = mkw::SectionParams::Get();
        if (ctx != nullptr && params.Valid()) {
            const CpuContext saved = *ctx;
            ctx->gpr[3] = params.Address();
            MKW_GUEST_FUNC(805E39D8)(ctx);
            *ctx = saved;
        }
    }
    static const char* s_lastWhen = nullptr;
    if (s_lastWhen != when) {
        s_lastWhen = when;
        RT_LOGF("eight-view", "picks: racers 5-%u get players 5-%u's picks (%s)%c", kNativeLocals + picks.count, kNativeLocals + picks.count,
                when, 10);
    }
}

// Player 5+i's Mii in the game's Mii store: slot 4+i of the MiiGroup at SectionParams +392 (+4 the Mii* array, +40
// its capacity, 12), valid byte at Mii +164.
bool ExtraMiiLoaded(uint32_t i) {
    const mkw::SectionParams params = mkw::SectionParams::Get();
    if (!params.Valid()) {
        return false;
    }
    const uint32_t group = params.Address() + 392;
    const uint32_t slots = Memory::Read32(group + 4);
    if (!IsGuestPointer(slots) || Memory::Read32(group + 40) <= kNativeLocals + i) {
        return false;
    }
    const uint32_t mii = Memory::Read32(slots + (kNativeLocals + i) * 4);
    return IsGuestPointer(mii) && Memory::Read8(mii + 164) != 0;
}
// Miis among players 1-4 (their SectionParams characters) and players 5..4+i (their race picks so far).
uint32_t MiisBefore(const Picks& picks, uint32_t i) {
    uint32_t n = 0;
    const mkw::SectionParams params = mkw::SectionParams::Get();
    for (uint32_t p = 0; params.Valid() && p < kNativeLocals; ++p) {
        n += params.Character(p).Get() >= 24 ? 1u : 0u;
    }
    for (uint32_t k = 0; k < i; ++k) {
        n += picks.character[k] >= 24 ? 1u : 0u;
    }
    return n;
}

// Players 5+first .. 5+first+n-1's race picks (all of players 5-N's when n is 0), and each as their last pick (their
// start next time). The race picks then run to them: a 9-12 game's players 9-N (first 4) after players 5-8's.
void SetRacePicks(const std::array<uint32_t, kExtraLocals>& characters, const std::array<uint32_t, kExtraLocals>& vehicles,
                  const std::array<uint32_t, kExtraLocals>& drifts, const char* how, uint32_t first = 0, uint32_t n = 0) {
    Picks& picks = Store();
    picks.valid = true;
    const uint32_t end = std::min<uint32_t>(first + (n != 0 ? n : StorePlayers()), kExtraLocals);
    picks.count = end;
    for (uint32_t i = first; i < end; ++i) {
        picks.character[i] = characters[i];
        // A Mii id (24+) for players 5-12 (doc 90): fine when the player's Mii is loaded in the game's Mii store (slot
        // 5-12 of the MiiGroup at SectionParams +392; the character select's chooser put it there), and the game has
        // four Miis at most (its Mii voice table's size). A Mii id with no Mii crashes the race build or stops it
        // loading (forced in a test build, Dec 11, 2026), so otherwise the player races the starter of the Mii's
        // weight class: the vehicle picked still fits, and the log says so.
        if (picks.character[i] >= 24) {
            const uint32_t id = picks.character[i];
            const bool loaded = ExtraMiiLoaded(i);
            const uint32_t before = MiisBefore(picks, i);
            if (!loaded || before >= 4) {
                static constexpr uint32_t kStandIn[3] = {6, 0, 11}; // Baby Mario, Mario, Wario
                const uint32_t weight = id < 42 ? (id - 24) / 6 : id == 43 ? 0u : id == 44 ? 2u : 1u;
                picks.character[i] = kStandIn[weight];
                RT_LOGF("eight-view", "picks: player %u had Mii character %u; races as character %u (%s)%c", kNativeLocals + 1 + i, id,
                        picks.character[i], loaded ? "four Miis in the game already" : "no Mii loaded for them", 10);
            }
        }
        picks.vehicle[i] = vehicles[i];
        picks.drift[i] = drifts[i];
        picks.last[static_cast<uint32_t>(ExtraPick::kCharacter)][i] = static_cast<int32_t>(picks.character[i]);
        picks.last[static_cast<uint32_t>(ExtraPick::kVehicle)][i] = static_cast<int32_t>(vehicles[i]);
        picks.last[static_cast<uint32_t>(ExtraPick::kDrift)][i] = static_cast<int32_t>(drifts[i]);
        RT_LOGF("eight-view", "picks: player %u: character %u, vehicle %u, drift %s (%s)%c", kNativeLocals + 1 + i, picks.character[i],
                vehicles[i], drifts[i] == mkw::SectionParams::kDriftFirstButton ? "first button" : "second button", how, 10);
    }
}

void FinishRound(CpuContext* ctx) {
    std::array<uint32_t, kExtraLocals> characters{}, vehicles{}, drifts{};
    const mkw::SectionParams sp(g_round.sectionParams);
    const uint32_t first = g_round.first, count = g_round.count;
    for (uint32_t i = 0; i < count; ++i) {
        const mkw::ScenarioPlayer racer = MenuRacer(g_round.racedata, i);
        characters[first + i] = racer.CharacterId().Get();
        vehicles[first + i] = racer.KartId().Get();
        drifts[first + i] = sp.Drift(i).Get();
    }
    const uint32_t racedata = g_round.racedata;
    RestoreBank0(ctx);
    SetRacePicks(characters, vehicles, drifts, "their round", first, count);
    WritePicksToMenuScenario(racedata, "after their round");
    EightViewCpuPicksAfterExtraPicks(racedata);
}

void AbortRound(CpuContext* ctx, const char* why) {
    if (!g_round.active) {
        return;
    }
    const uint32_t from = kNativeLocals + g_round.first + 1, to = kNativeLocals + g_round.first + g_round.count;
    RestoreBank0(ctx);
    RT_LOGF("eight-view", "picks: players %u-%u's round left (%s); bank 0 back%c", from, to, why, 10);
}
} // namespace

// ---- The picks store (eight_view_picks.h) ------------------------------------------------------
int32_t EightViewPickLast(ExtraPick what, uint32_t i) {
    return i < kExtraLocals ? Store().last[static_cast<uint32_t>(what)][i] : -1;
}

bool EightViewPickDone(ExtraPick what, uint32_t i) {
    return i < kExtraLocals && Store().done[static_cast<uint32_t>(what)][i];
}

bool EightViewPicksAllDone(ExtraPick what, std::array<uint32_t, kExtraLocals>* out) {
    const uint32_t players = StorePlayers();
    if (players == 0) {
        return false;
    }
    const Picks& picks = Store();
    const uint32_t k = static_cast<uint32_t>(what);
    for (uint32_t i = 0; i < players; ++i) {
        if (!picks.done[k][i] || picks.last[k][i] < 0) {
            return false;
        }
        if (out != nullptr) {
            (*out)[i] = static_cast<uint32_t>(picks.last[k][i]);
        }
    }
    return true;
}

void EightViewPickSet(ExtraPick what, uint32_t i, uint32_t value) {
    if (i >= kExtraLocals) {
        return;
    }
    Picks& picks = Store();
    picks.last[static_cast<uint32_t>(what)][i] = static_cast<int32_t>(value);
    picks.done[static_cast<uint32_t>(what)][i] = true;
}

void EightViewPickUndo(ExtraPick what, uint32_t i) {
    if (i < kExtraLocals) {
        Store().done[static_cast<uint32_t>(what)][i] = false;
    }
}

void EightViewPicksNewPass(ExtraPick what) {
    Store().done[static_cast<uint32_t>(what)] = {};
}

void EightViewPicksReset(const char* why) {
    const bool had = g_picks.valid || g_picks.done != decltype(g_picks.done){} ||
                     std::any_of(g_picks.last.begin(), g_picks.last.end(), [](const auto& kind) {
                         return std::any_of(kind.begin(), kind.end(), [](int32_t v) { return v >= 0; });
                     });
    g_picks = FreshPicks(EightViewMenuPlayers());
    if (had) {
        RT_LOGF("eight-view", "picks: players 5-8's picks forgotten (%s)%c", why, 10);
    }
}

bool EightViewPicksForRace(std::array<uint32_t, kExtraLocals>* characters, std::array<uint32_t, kExtraLocals>* vehicles) {
    const Picks& picks = Store();
    if (!picks.valid || picks.count == 0) {
        return false;
    }
    for (uint32_t i = 0; i < kExtraLocals; ++i) {
        if (characters != nullptr) (*characters)[i] = picks.character[i];
        if (vehicles != nullptr) (*vehicles)[i] = picks.vehicle[i];
    }
    return true;
}

// eight_view_menu.cpp's drift select: players 5-8 picked character, vehicle and drift on the shared
// pages, so no round of their own: the store's picks of this pass are the races' (as a round's would
// be). False when one of them is missing.
bool EightViewPicksSetShared() {
    std::array<uint32_t, kExtraLocals> characters{}, vehicles{}, drifts{};
    if (!EightViewPicksAllDone(ExtraPick::kCharacter, &characters) || !EightViewPicksAllDone(ExtraPick::kVehicle, &vehicles) ||
        !EightViewPicksAllDone(ExtraPick::kDrift, &drifts)) {
        return false;
    }
    SetRacePicks(characters, vehicles, drifts, "shared pages");
    WritePicksToMenuScenario(Memory::Read32(kRacedataPtr), "shared pages");
    EightViewCpuPicksAfterExtraPicks(Memory::Read32(kRacedataPtr));
    return true;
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
        const uint32_t id = EightViewPads::ControllerId(g_round.first + i);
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
        g_round.padErr[i] = EightViewUpdateExtraController(ctx, g_round.first + i, g_round.controller[i], g_round.holder[i], manager);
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
// Slot 4 is lent through EightViewPads (eight_view_pads.h), which also says whether a pad is there
// (one debounce for the menus and the race) and tracks A presses by controller.
bool EightViewMenuExtraJoined(uint32_t i);           // eight_view_menu.cpp
bool EightViewRaceActive();                          // eight_view_mode.cpp
void MenuLockTakeSpareController(uint32_t i, uint32_t players); // below
namespace {
struct MenuLock {
    int32_t pad = -1;     // the pad 5-8 (0-3) the menus wait for, or -1
    uint32_t backFor = 0; // updates the pad has been back (the slot is let go after a few)
    uint32_t sinceA = 0;  // updates since the back pad pressed A (the window's way out), 0 none yet
};
MenuLock g_lock;
} // namespace

void MenuLockRelease(const char* why) {
    EightViewPads::ReturnSlot(EightViewPads::SlotUser::Menu, why);
    g_lock = {};
}

void MenuLockAfterInputUpdate(CpuContext* ctx, uint32_t manager) {
    const uint32_t players = EightViewMenuPlayers();
    if (players <= kNativeLocals || players > kMaxLocals || g_round.active || EightViewRaceActive()) {
        if (g_lock.pad >= 0) {
            MenuLockRelease(g_round.active ? "players 5-8's round" : "race");
        }
        return;
    }
    // (The connect screen too: there the game waits for players 1-4 the same way, and a player 5-8
    // who joined keeps their place, as the user's playtest of Dec 5, 2026 asked.)
    if (g_lock.pad < 0) {
        for (uint32_t i = 0; i < players - kNativeLocals; ++i) {
            if (EightViewMenuExtraJoined(i) && !EightViewPads::Present(i) && MakeMenuController(ctx, i, i)) {
                g_lock.pad = static_cast<int32_t>(i);
                g_lock.backFor = 0;
                g_lock.sinceA = 0;
                RT_LOGF("eight-view", "menu: player %u's pad went away; the game waits for it (SectionPad slot %u)%c", kNativeLocals + 1 + i,
                        EightViewPads::kBorrowedSlot, 10);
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
    if (EightViewPads::Present(i)) {
        if (g_lock.backFor == 0) {
            RT_LOGF("eight-view", "menu: player %u's pad is back%c", kNativeLocals + 1 + i, 10);
        }
        // The slot goes back once the reconnect window has closed: it waits for the pad's A ("Please
        // press the A Button") and then plays its way out. Let go half a second after the pad was back,
        // the window was still up, and the slot going back under it showed the pad as gone again, the
        // icon dark, before the window left (user playtest, Dec 5, 2026). Half a second after the A was
        // still too soon: the window shrinks away for longer, and its icon went dark on the way out
        // (playtest of build #12). So: two seconds after that A (or 10 s after the pad came back, if no A
        // comes); the slot keeps saying the pad is there meanwhile.
        PADStatus status{};
        const bool a = PAD_HLE_ExtraStatus(i, &status) && (status.button & PAD_BUTTON_A) != 0;
        if (a && g_lock.sinceA == 0) {
            g_lock.sinceA = 1;
        } else if (g_lock.sinceA > 0) {
            ++g_lock.sinceA;
        }
        ++g_lock.backFor;
        if ((g_lock.sinceA > 120 && g_lock.backFor > 30) || g_lock.backFor > 600) {
            MenuLockRelease("pad back");
        }
    } else {
        g_lock.backFor = 0;
        g_lock.sinceA = 0;
        MenuLockTakeSpareController(i, players);
    }
}

// A spare controller's A press while player 5+i's reconnect window is up: one on none of ports 1-4
// and not a joined player 5-8's becomes theirs (its player slot, remembered as F10 does).
void MenuLockTakeSpareController(uint32_t i, uint32_t players) {
    if (PAD_HLE_TestPadsActive()) {
        return; // (test pads 5-8 are players 5-8's, whatever is picked)
    }
    for (uint32_t c = 0; c < PADCount(); ++c) {
        if (!EightViewPads::PressedA(c)) {
            continue;
        }
        bool taken = false;
        for (uint32_t port = 0; port < PAD_CHANMAX; ++port) {
            taken |= PADGetIndexForPort(port) == static_cast<int32_t>(c);
        }
        for (uint32_t e = 0; e < players - kNativeLocals; ++e) {
            taken |= e != i && EightViewMenuExtraJoined(e) && PAD_HLE_GetExtraPadIndex(e) == static_cast<int32_t>(c);
        }
        if (taken) {
            continue;
        }
        PAD_HLE_SetExtraPadChoice(i, static_cast<int32_t>(c));
        RT_LOGF("eight-view", "menu: controller %u pressed A; it is player %u's now%c", c + 1, kNativeLocals + 1 + i, 10);
        return;
    }
}

void MenuLockAfterSectionPadUpdate(uint32_t sectionPad) {
    if (g_lock.pad < 0 || !IsGuestPointer(sectionPad)) {
        return;
    }
    const uint32_t i = static_cast<uint32_t>(g_lock.pad);
    if (EightViewPads::BorrowSlot(EightViewPads::SlotUser::Menu, i, sectionPad)) {
        EightViewPads::WriteSlot(sectionPad, g_madeHolder[i], EightViewPads::Present(i));
    }
}

// With the VS rules' "CPU: None" the menus leave every racer past the 4 menu players empty (type none),
// so the race had no racer for players 5-N: PickSpectated passes over empty racers, no screen was given to
// them and the race fell back to the 4-player split (user, Dec 9, 2026). Players 5-N's racers become CPU
// entries here, as they are with CPUs on (the race makes them local players once it is built); the racers
// past N stay empty, so the race has only the players. Racedata::InitRace counts the racers from their
// types (RacedataScenario::ComputePlayerCounts), so the count follows. Only here, just before the race is
// set up: the menus keep the game's own entries. Only racers with a pick are filled (players 5-N, N up to
// 12): WritePicksToMenuScenario, next, gives each its player's character and vehicle. A filled racer with no
// pick crashed the race load, so with the 9-12 round skipped (MKW_TWELVE_NO_PICKS, team games) racers 9-12
// stay empty and that game races on 8 screens.
void FillEmptyPlayerRacers(uint32_t racedata) {
    const Picks& picks = Store();
    const uint32_t players = kNativeLocals + (picks.valid ? picks.count : 0u);
    if (players <= kNativeLocals || !IsGuestPointer(racedata)) {
        return;
    }
    const mkw::RaceScenario menu = mkw::Racedata(racedata).Menu();
    const uint32_t gameMode = menu.Settings().GameMode().Get();
    if (gameMode != mkw::Settings::kGameModeVs && gameMode != mkw::Settings::kGameModeBattle) {
        return;
    }
    uint32_t filled = 0;
    for (uint32_t r = kNativeLocals; r < players && r < mkw::kRacerCount; ++r) {
        const mkw::ScenarioPlayer racer = menu.Player(r);
        if (racer.PlayerType().Get() == mkw::ScenarioPlayer::kTypeNone) {
            racer.PlayerType().Set(mkw::ScenarioPlayer::kTypeCpu);
            ++filled;
        }
    }
    if (filled > 0) {
        RT_LOGF("eight-view", "race setup: %u of racers 5-%u were empty (CPU: None); entries for players 5-%u now%c", filled,
                players, players, 10);
    }
}

// Racedata::InitRace (eight_view_mode.cpp, before the menu scenario is copied).
void EightViewPicksBeforeInitRace(CpuContext* ctx, uint32_t racedata) {
    AbortRound(ctx, "race set up");
    FillEmptyPlayerRacers(racedata);
    WritePicksToMenuScenario(racedata, "race setup");
    EightViewCpuPicksAtRaceSetup(ctx, racedata); // and no CPU with their characters, at every race
}

// RaceinfoPlayer_ct (eight_view_mode.cpp): the drift type player 5+slot picked, for their race holder.
void EightViewPicksApplyDrift(CpuContext* ctx, uint32_t holder, uint32_t slot) {
    const Picks& picks = Store();
    if (!picks.valid || slot >= picks.count) {
        return;
    }
    // MultiDriftSelect passes SectionPad::SetDriftType 1 for its first button (SectionParams 2), 0 for
    // its second (SectionParams 1).
    SetHolderDrift(ctx, holder, picks.drift[slot] == mkw::SectionParams::kDriftFirstButton ? 1u : 0u);
}

// Menu::LoadNextPageById(page, id, button) (USA 0x8081F828).
extern "C" void Menu_LoadNextPageById_80837720(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    if (EightViewMenuHoldDriftNext(ctx, 0)) {
        return; // players 5-8 are still picking their drift on this page (eight_view_menu.cpp)
    }
    if (EnvSwitches::Get("MKW_TEST_PADS") != nullptr) {
        RT_LOGF("eight-view", "test: Menu_LoadNextPageById_80837720 from page %u to %u (round %d)%c", PageId(page), ctx->gpr[4],
                g_round.active ? 1 : 0, 10);
    }
    if (!g_round.active && WantsRound(page)) {
        StartRound(ctx, EightViewMenuDriftShared(page));
        if (g_round.active) {
            ctx->gpr[4] = g_round.firstPage;
        }
    } else if (g_round.active && PageId(page) == mkw::page::kMultiDriftSelect) {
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
    if (EnvSwitches::Get("MKW_TEST_PADS") != nullptr) {
        RT_LOGF("eight-view", "test: Menu_ChangeSectionById_80837e40 from page %u to %u (round %d)%c", PageId(page), ctx->gpr[4],
                g_round.active ? 1 : 0, 10);
    }
    if (!g_round.active && WantsRound(page)) {
        StartRound(ctx, EightViewMenuDriftShared(page));
        if (g_round.active) {
            ctx->gpr[4] = g_round.firstPage;
            MKW_GUEST_NEXT(80837720)(ctx); // Menu::LoadNextPageById(page, CharacterSelect, button)
            return;
        }
    } else if (g_round.active && PageId(page) == mkw::page::kMultiDriftSelect) {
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
    if (g_round.active && PageId(ctx->gpr[3]) == mkw::page::kCharacterSelect && ctx->gpr[4] == mkw::page::kKartSelect &&
        !IsGuestPointer(SectionPage(mkw::page::kKartSelect))) {
        ctx->gpr[4] = mkw::page::kMultiKartSelect;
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
    // The next section's pages ask again (their last picks stay as the starts; the race picks stay).
    for (uint32_t k = 0; k < kPickKinds; ++k) {
        EightViewPicksNewPass(static_cast<ExtraPick>(k));
    }
    MenuLockRelease("section exit");
    EightViewPads::SectionReset(); // players 5-8's pads: the one reset point at a section change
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

// Players 1-N with race picks of their own: 4 + the picks' count (8 + 9-N's in a 9-12 game after their round), 0 none.
uint32_t EightViewPicksPlayers() {
    const Picks& picks = Store();
    return picks.valid && picks.count > 0 ? kNativeLocals + picks.count : 0u;
}

// eight_view_menu.cpp's held drift-select call, made once players 5-8 have picked (it goes straight to the game's
// Menu functions, past the hooks below): a 9-12 game's round for players 9-N starts from it as from the page's own
// call. True when it did: ctx's page id is then the round's first page, to load by id.
bool EightViewPicksRoundFromHeld(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    if (g_round.active || !WantsRound(page)) {
        return false;
    }
    StartRound(ctx, EightViewMenuDriftShared(page));
    if (!g_round.active) {
        return false;
    }
    ctx->gpr[4] = g_round.firstPage;
    return true;
}

// The round's players: bank 1's player i is extra player first+i (player 5+first+i).
bool EightViewPicksRoundSlots(uint32_t* first, uint32_t* count) {
    if (first != nullptr) *first = g_round.first;
    if (count != nullptr) *count = g_round.count;
    return g_round.active;
}
