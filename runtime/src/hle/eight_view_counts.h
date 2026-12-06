#pragma once

// The player and screen counts the 8-player mode is built around, in one place (audit D7,
// docs/8-player/44-technical-audit.md). Code that means "the game's own 4 local players", "players 5-8"
// or "8 screens" uses these names instead of a literal 4 or 8, so going to 12 players starts by changing
// kMaxLocals and kMaxScreens here and following the compiler, not by hunting literals.
//
// Keep a literal where the 4 or 8 is something else: the game's own fixed 4-entry arrays (hudPlayerIds,
// the 4 PADRead statuses, ClipInfo's 4 distances; those have their own names in mkw/guest_types.h),
// bytes per word, vectors of 4 floats, and so on.

#include <cstdint>

// The game's own local players and screens (players 1-4, screens 0-3).
inline constexpr uint32_t kNativeLocals = 4;
// The local players the mod supports (players 1-8).
inline constexpr uint32_t kMaxLocals = 8;
// Players 5-8: the mod's extra pads, extra holders and "bank" tables (index = player - kNativeLocals).
inline constexpr uint32_t kExtraLocals = kMaxLocals - kNativeLocals;
// The screens 8-view can show (screens 0-7).
inline constexpr uint32_t kMaxScreens = 8;
