#pragma once

// The player and screen counts the 8-player mode is built around, in one place (audit D7,
// docs/8-player/44-technical-audit.md). Code that means "the game's own 4 local players", "players 5-8"
// or "8 screens" uses these names instead of a literal 4 or 8, so going to 12 players starts by changing
// kMaxLocals and kMaxScreens here and following the compiler, not by hunting literals.
//
// Keep a literal where the 4 or 8 is something else: the game's own fixed 4-entry arrays (hudPlayerIds,
// the 4 PADRead statuses, ClipInfo's 4 distances; those have their own names in mkw/guest_types.h),
// bytes per word, vectors of 4 floats, and so on.

#include <array>
#include <cstdint>

// The game's own local players and screens (players 1-4, screens 0-3).
inline constexpr uint32_t kNativeLocals = 4;
// The local players the mod supports (players 1-12).
inline constexpr uint32_t kMaxLocals = 12;
// The 5-8 range's top: the main menu's "5-8 Players" and "9-12 Players" ranges split here, and the 8-screen grid
// holds this many players. Not a table size: tables of players are kMaxLocals (or kExtraLocals) long.
inline constexpr uint32_t kEightLocals = 8;
// The extra players who pick on the character, vehicle and drift pages (players 5-8): the menus' model and kart
// banks copy the game's 4 slots once. In a 9-12 player game players 9-12 join on the connect page and race,
// and don't pick on those pages yet (docs/8-player/66 section 10).
inline constexpr uint32_t kMenuExtraLocals = kEightLocals - kNativeLocals;
// Players 5-8: the mod's extra pads, extra holders and "bank" tables (index = player - kNativeLocals).
inline constexpr uint32_t kExtraLocals = kMaxLocals - kNativeLocals;
// The screens the race grid can show (screens 0-11): 12 only with the 12-screen test switch
// (MKW_TWELVE_VIEW=1, docs/8-player/66-twelve-player-plan.md section 7), 8 otherwise.
inline constexpr uint32_t kMaxScreens = 12;
// The 8-screen sizes kept as they were: grown game managers have room for at least this many screens, and
// the Boo groups, Coin Runners stacks and a few test switches stop here (12-screen battles are not built).
inline constexpr uint32_t kBankedScreens = 8;
// Banks: the game's per-screen objects hold 4 screens (Lakitu manager, sound listeners, ClipInfo slots,
// ambience faders), so the mod runs a copy of one for each further 4 screens. Bank 0 is the game's own
// (screens 0-3), bank 1 screens 4-7, bank 2 screens 8-11.
inline constexpr uint32_t kBankSize = kNativeLocals;
inline constexpr uint32_t kBanks = kMaxScreens / kBankSize;
inline constexpr uint32_t kExtraBanks = kBanks - 1;
static_assert(kMaxScreens % kBankSize == 0, "whole banks");
constexpr uint32_t BankOf(uint32_t screen) { return screen / kBankSize; }
constexpr uint32_t BankSlot(uint32_t screen) { return screen % kBankSize; }
// Screens 4-7 in the 8-screen tables still sized that way (Coin Runners). Not the same as kExtraLocals: a
// screen past the 4th can show a spectated CPU, not only player 5-8.
inline constexpr uint32_t kExtraScreens = kBankedScreens - kNativeLocals;

// An array with every entry set to value: for per-player arrays that start at -1, where a {-1, -1, -1, -1}
// initializer would leave the entries past the 4th at 0 once the array grows.
template <typename T, uint32_t N>
constexpr std::array<T, N> FilledArray(T value) {
    std::array<T, N> a{};
    for (auto& x : a) {
        x = value;
    }
    return a;
}
