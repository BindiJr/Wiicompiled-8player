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
// The local players the mod supports (players 1-8).
inline constexpr uint32_t kMaxLocals = 8;
// Players 5-8: the mod's extra pads, extra holders and "bank" tables (index = player - kNativeLocals).
inline constexpr uint32_t kExtraLocals = kMaxLocals - kNativeLocals;
// The screens the race grid can show (screens 0-11): 12 only with the 12-screen test switch
// (MKW_TWELVE_VIEW=1, docs/8-player/66-twelve-player-plan.md section 7), 8 otherwise.
inline constexpr uint32_t kMaxScreens = 12;
// The screens with every per-screen feature today (screens 0-7): the game's own 4 plus one "bank" of
// the mod's copies (HUD, Lakitu, listeners, POW/Blooper screen bits, the second culling pass). Screens
// 8-11 have none of those yet: hooks that index a bank table check `screen < kBankedScreens`.
inline constexpr uint32_t kBankedScreens = 8;
// Screens 4-7: the screens past the game's own 4 (index = screen - kNativeLocals). Not the same as
// kExtraLocals: a screen past the 4th can show a spectated CPU, not only player 5-8.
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
