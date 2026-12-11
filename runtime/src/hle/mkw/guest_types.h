// Typed views over the Mario Kart Wii structures the 8-player code reads and writes
// (docs/8-player/27-typed-structs.md explains the plan for moving eight_view_mode.cpp onto these).
//
// What this is: thin, zero-cost wrappers around a guest address. A view holds one uint32_t and
// every accessor is one Memory::Read*/Write* at a named offset, so code built on them compiles to
// what the raw `Memory::Read32(x + 0x48)` calls do today. Nothing here owns or caches guest memory.
//
// Where the offsets come from: every one is already used by the existing runtime code or written
// down in docs/8-player/01-09, and each comment says which. Function addresses are PAL unless
// marked USA. Names follow the repo's own notes; where the community MKW decompilation / structure
// docs (the ones Pulsar and Retro Rewind build on) use a different name, it is given as
// "community name" and marked [unverified] when this repo has no evidence for it. Nothing was added
// from memory of those projects alone: no offset in this file is new.
//
// Null handling: a view built from a pointer read out of guest memory is "valid" only when that
// pointer passes IsGuestPointer. Following a pointer from an invalid view gives another invalid
// view (no read happens). Reading a field of an invalid view is NOT guarded: check Valid() first,
// as the existing code does with IsGuestPointer.
//
// C++17. Header-only, apart from CheckIndex's report (guest_types_check.cpp, next to the compile-time checks).
//
// Indexed accessors into the game's fixed-size arrays (12 racers, 4 controller channels, 15 item holders, ...)
// call CheckIndex (audit A8): an index past the array logs once per accessor, and a debug build stops
// there. A release build then reads as before, so the check never changes what a race does. ClipInfo's
// slots and RaceCameraMgr's cameras have no check: 8-view uses their slots 4-7 on purpose.

#pragma once

#include "guest_abi/guest_region.h"
#include "guest_addresses.h" // (same folder: mkw/)
#include "memory.h"

#include <cassert>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace mkw {
namespace detail {
// Logs "index out of range" (first time per accessor); a debug build then asserts. guest_types_check.cpp.
void ReportIndexOutOfRange(const char* what, uint32_t index, uint32_t bound) noexcept;
} // namespace detail

// A8: index must be below bound (the game array's size). Costs one compare; the report is out of line.
inline void CheckIndex(uint32_t index, uint32_t bound, const char* what) noexcept {
    if (__builtin_expect(index >= bound, 0)) {
        detail::ReportIndexOutOfRange(what, index, bound);
    }
}
} // namespace mkw

namespace mkw {

// ---------------------------------------------------------------------------------------------
// Guest pointers
// ---------------------------------------------------------------------------------------------

// Whether p points into the guest's cached MEM1 (game RAM, 0x80000000 + 24 MiB) or cached MEM2
// (0x90000000 + Memory::kMem2Size, 256 MiB in this checkout). Bounds come from guest_abi/memory.h
// (docs/8-player/03-memory.md "Guest memory regions"). This is exactly eight_view_mode.cpp's
// IsGuestPointer today (0x80000000-0x817FFFFF, 0x90000000-0x9FFFFFFF); the Kamek overlay at
// 0x81800000 is left out on purpose, no game object lives there. Replaces the three variants listed
// in docs/8-player/09-audit.md section C (IsGuestPointer, IsRamPointer, boot_race.cpp IsRam).
inline bool IsGuestPointer(uint32_t p) noexcept {
    constexpr uint32_t kMem1Begin = Memory::kMem1CachedBase;
    constexpr uint32_t kMem1End = Memory::kMem1CachedBase + static_cast<uint32_t>(Memory::kMem1Size);
    constexpr uint32_t kMem2Begin = Memory::kMem2CachedBase;
    constexpr uint32_t kMem2End = Memory::kMem2CachedEnd;
    return (p >= kMem1Begin && p < kMem1End) || (p >= kMem2Begin && p < kMem2End);
}

// ---------------------------------------------------------------------------------------------
// Typed field access
// ---------------------------------------------------------------------------------------------

namespace detail {
template <typename T>
struct GuestIO; // only the types below can be read or written

template <>
struct GuestIO<uint8_t> {
    static uint8_t Read(uint32_t a) { return Memory::Read8(a); }
    static void Write(uint32_t a, uint8_t v) { Memory::Write8(a, v); }
};
template <>
struct GuestIO<int8_t> {
    static int8_t Read(uint32_t a) { return static_cast<int8_t>(Memory::Read8(a)); }
    static void Write(uint32_t a, int8_t v) { Memory::Write8(a, static_cast<uint8_t>(v)); }
};
template <>
struct GuestIO<uint16_t> {
    static uint16_t Read(uint32_t a) { return Memory::Read16(a); }
    static void Write(uint32_t a, uint16_t v) { Memory::Write16(a, v); }
};
template <>
struct GuestIO<int16_t> {
    static int16_t Read(uint32_t a) { return static_cast<int16_t>(Memory::Read16(a)); }
    static void Write(uint32_t a, int16_t v) { Memory::Write16(a, static_cast<uint16_t>(v)); }
};
template <>
struct GuestIO<uint32_t> {
    static uint32_t Read(uint32_t a) { return Memory::Read32(a); }
    static void Write(uint32_t a, uint32_t v) { Memory::Write32(a, v); }
};
template <>
struct GuestIO<int32_t> {
    static int32_t Read(uint32_t a) { return static_cast<int32_t>(Memory::Read32(a)); }
    static void Write(uint32_t a, int32_t v) { Memory::Write32(a, static_cast<uint32_t>(v)); }
};
template <>
struct GuestIO<float> {
    static float Read(uint32_t a) { return Memory::ReadFloat32(a); }
    static void Write(uint32_t a, float v) { Memory::WriteFloat32(a, v); }
};
} // namespace detail

// One field of a guest object: an address plus the type stored there. Get/Set are one guest read
// or write each (byte order is handled by Memory). Throws Memory::AccessViolation like Memory does.
template <typename T>
class GuestRef {
public:
    using value_type = T;

    constexpr explicit GuestRef(uint32_t address) noexcept : address_(address) {}

    T Get() const { return detail::GuestIO<T>::Read(address_); }
    void Set(T value) const { detail::GuestIO<T>::Write(address_, value); }
    constexpr uint32_t Address() const noexcept { return address_; }

    // Bit helpers for flag words.
    bool Has(T mask) const { return (Get() & mask) != 0; }
    void SetBits(T mask) const { Set(static_cast<T>(Get() | mask)); }
    void ClearBits(T mask) const { Set(static_cast<T>(Get() & static_cast<T>(~mask))); }

private:
    uint32_t address_;
};

// Base for every typed view: one guest address, nothing else.
class GuestObject {
public:
    constexpr GuestObject() noexcept = default;
    constexpr explicit GuestObject(uint32_t address) noexcept : address_(address) {}

    constexpr uint32_t Address() const noexcept { return address_; }
    bool Valid() const noexcept { return IsGuestPointer(address_); }
    explicit operator bool() const noexcept { return Valid(); }

protected:
    template <typename T>
    GuestRef<T> Field(uint32_t offset) const noexcept {
        return GuestRef<T>(address_ + offset);
    }
    // Reads the pointer stored at offset; 0 when this view is invalid or the stored value is not a
    // guest pointer, so a chain of these never reads through garbage.
    uint32_t PointerAt(uint32_t offset) const {
        if (!Valid()) {
            return 0;
        }
        const uint32_t p = Memory::Read32(address_ + offset);
        return IsGuestPointer(p) ? p : 0;
    }
    // Address of an embedded sub-object (no read), or 0 when this view is invalid.
    uint32_t Embedded(uint32_t offset) const noexcept { return Valid() ? address_ + offset : 0; }

private:
    uint32_t address_ = 0;
};

// Reads a global pointer variable (e.g. Racedata::sInstance) and wraps what it points at.
template <typename View>
View FromGlobalPointer(uint32_t globalAddress) {
    const uint32_t p = Memory::Read32(globalAddress);
    return View(IsGuestPointer(p) ? p : 0);
}

// ---------------------------------------------------------------------------------------------
// Scoped guest writes
// ---------------------------------------------------------------------------------------------

// Saves a guest field on construction and writes the saved value back when the scope ends, also
// when a guest call inside the scope throws (Memory::AccessViolation). This is the fix for
// docs/8-player/09-audit.md section C "Saving and restoring without RAII" (WithScreenCountCapped,
// WithRealCupId, the type-local swaps, ...).
//
//   {
//       mkw::ScopedGuestWrite<uint8_t> capped(scenario.ScreenCount(), 4);
//       MKW_GUEST_NEXT(...)(ctx); // sees 4; the real count is back after the block, whatever happens
//   }
//
// The restore never throws (a destructor must not); if the restore write itself faults the value
// is left as it is, which is no worse than the hand-written restores it replaces.
template <typename T>
class ScopedGuestRestore {
public:
    explicit ScopedGuestRestore(GuestRef<T> ref) : ref_(ref), saved_(ref.Get()) {}
    ~ScopedGuestRestore() { Restore(); }

    ScopedGuestRestore(const ScopedGuestRestore&) = delete;
    ScopedGuestRestore& operator=(const ScopedGuestRestore&) = delete;

    // Writes the saved value back now instead of at scope exit (the destructor then does nothing).
    void Restore() noexcept {
        if (!armed_) {
            return;
        }
        armed_ = false;
        try {
            ref_.Set(saved_);
        } catch (...) {
        }
    }
    // Keeps whatever the field holds now: nothing is written back.
    void Dismiss() noexcept { armed_ = false; }

    T Saved() const noexcept { return saved_; }
    GuestRef<T> Ref() const noexcept { return ref_; }

private:
    GuestRef<T> ref_;
    T saved_;
    bool armed_ = true;
};

// Saves the field, writes value, and restores the saved value at scope exit.
template <typename T>
class ScopedGuestWrite : public ScopedGuestRestore<T> {
public:
    ScopedGuestWrite(GuestRef<T> ref, T value) : ScopedGuestRestore<T>(ref) { ref.Set(value); }
};

// The host-side counterpart: sets a host variable (a mode flag other hooks read while a guest call
// runs, such as "the HUD is being built") for a scope, and puts the old value back at scope exit, also
// when the guest call throws. Without it one guest exception left such a flag set for every later call
// (docs/8-player/44-technical-audit.md D3).
//
//   {
//       mkw::ScopedValue<bool> building(g_hudBuild, true);
//       MKW_GUEST_NEXT(...)(ctx);
//   }
template <typename T>
class ScopedValue {
public:
    ScopedValue(T& variable, T value) : variable_(variable), saved_(variable) { variable_ = value; }
    ~ScopedValue() { Restore(); }

    ScopedValue(const ScopedValue&) = delete;
    ScopedValue& operator=(const ScopedValue&) = delete;

    // Puts the old value back now instead of at scope exit (the destructor then does nothing).
    void Restore() noexcept {
        if (armed_) {
            armed_ = false;
            variable_ = saved_;
        }
    }

private:
    T& variable_;
    T saved_;
    bool armed_ = true;
};

// ---------------------------------------------------------------------------------------------
// Racedata (global at PAL 0x809BD728)
// community names: Racedata / RacedataScenario / RacedataPlayer / RacedataSettings
// ---------------------------------------------------------------------------------------------

constexpr uint32_t kRacerCount = 12; // racers in a scenario (eight_view_mode.cpp kPlayerCount)

// RacedataPlayer, 0xF0 bytes, 12 per scenario.
class ScenarioPlayer : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kSize = 0xF0; // eight_view_mode.cpp kPlayerSize, boot_race.cpp kPlayerSize

    // Player type (u32): kTypeLocal/kTypeNone; boot_race.cpp
    // kPlayerRealLocal/kPlayerCpu. community name: playerType.
    enum Type : uint32_t { kTypeLocal = 0, kTypeCpu = 1, kTypeNone = 5 };

    // s8 screen the racer is shown on, -1 when none.
    // community name: localPlayerNum / hudSlot [unverified which].
    GuestRef<int8_t> Screen() const noexcept { return Field<int8_t>(0x5); }
    // s8 controller channel 0-3, -1 when none: RaceinfoPlayer::__ct (USA 0x8052F390) picks the
    // holder from it, RaceinfoPlayer::EndRace (USA 0x8052FCAC) checks it (docs/8-player/08
    // "Findings for step 3"; boot_race.cpp kPlayerControllerChannelOffset).
    // community name: playerInputIdx [unverified].
    GuestRef<int8_t> ControllerChannel() const noexcept { return Field<int8_t>(0x6); }
    // u32 vehicle id (boot_race.cpp kPlayerKartOffset). community name: kartId.
    GuestRef<uint32_t> KartId() const noexcept { return Field<uint32_t>(0x8); }
    // u32 character id (boot_race.cpp kPlayerCharacterOffset). community name: characterId.
    GuestRef<uint32_t> CharacterId() const noexcept { return Field<uint32_t>(0xC); }
    // u32 player type, see Type (docs/8-player/08 step 4).
    GuestRef<uint32_t> PlayerType() const noexcept { return Field<uint32_t>(0x10); }
    // u32 team, 0 or 1 (RacedataPlayer::GetTeam USA 0x805291D0 reads +0xCC; written by
    // MultiTeamSelect::OnButtonClick / AssignCPUTeams USA 0x80856EFC / 0x80857600; 2 = none picked
    // yet). 0 = blue, 1 = red: the page's even buttons are "ButtonBlue" (CreateExternalControl USA
    // 0x808569A8) and write 0. docs/8-player/24-battle-mode.md.
    GuestRef<uint32_t> Team() const noexcept { return Field<uint32_t>(0xCC); }

    bool IsLocal() const { return PlayerType().Get() == kTypeLocal; }
    bool IsCpu() const { return PlayerType().Get() == kTypeCpu; }
};

// RacedataSettings, embedded at scenario +0xB48 (eight_view_mode.cpp kGameMode = 0xB48 + 0x8;
// boot_race.cpp kSettingsOffset). Fields as written by boot_race.cpp SetUpMenuScenario.
class Settings : public GuestObject {
public:
    using GuestObject::GuestObject;

    // Values (plain constants: an enum named GameMode would clash with the GameMode() accessor).
    static constexpr uint32_t kGameModeVs = 1;    // eight_view_mode.cpp / boot_race.cpp kGameModeVs
    static constexpr uint32_t kGameModeBattle = 3; // offline battle (eight_view_mode.cpp, docs/8-player/24)
    static constexpr uint32_t kModeFlagTeams = 0x2; // ModeFlags bit: teams (RacedataScenario::AreTeamsEnabled)
    static constexpr uint32_t kCc50 = 0;          // boot_race.cpp kCc50 (EngineClass; battle is 50cc too)
    static constexpr uint32_t kCc100 = 1;
    static constexpr uint32_t kCc150 = 2;         // boot_race.cpp kCc150 (EngineClass)
    static constexpr uint32_t kModeFlagMirror = 0x1; // ModeFlags bit: mirror (150cc) [unverified: beside teams 0x2]
    static constexpr uint32_t kCpuHard = 2;       // boot_race.cpp kCpuHard (CpuMode)
    static constexpr uint32_t kItemsBalanced = 0; // boot_race.cpp kItemsBalanced (ItemMode)

    GuestRef<uint32_t> CourseId() const noexcept { return Field<uint32_t>(0x00); }    // boot_race.cpp
    GuestRef<uint32_t> EngineClass() const noexcept { return Field<uint32_t>(0x04); } // boot_race.cpp
    GuestRef<uint32_t> GameMode() const noexcept { return Field<uint32_t>(0x08); }    // eight_view kGameMode
    // u32 how the race is watched: 0 a normal race; 1-4 the automatic camera (the Racedata helper PAL
    // 0x80531FC8 / USA 0x8052D480 reads Racedata +0xB74 and answers "automatic" for 1 and 2-4,
    // docs/8-player/21); 5 the course flyover before a race (detail_culling.part.h). Written 0 by
    // boot_race.cpp. The repo's notes call it cameraMode; community name: gameType [unverified].
    static constexpr uint32_t kGameTypeCourseFlyover = 5;
    GuestRef<uint32_t> GameType() const noexcept { return Field<uint32_t>(0x0C); }
    // u32 battle type: 0 Balloon Battle, 1 Coin Runners (BattleModeSelect::OnButtonClick USA
    // 0x80821758 writes the menu scenario's). docs/8-player/24-battle-mode.md.
    GuestRef<uint32_t> BattleType() const noexcept { return Field<uint32_t>(0x10); }
    GuestRef<uint32_t> CpuMode() const noexcept { return Field<uint32_t>(0x14); }  // boot_race.cpp
    GuestRef<uint32_t> ItemMode() const noexcept { return Field<uint32_t>(0x18); } // boot_race.cpp

    // u8 hudPlayerIds[4] at +0x1C: the racer each screen follows (scenario +0xB64:
    // eight_view_mode.cpp kHudPlayerIds; Racedata +0xB84 in boot_race.cpp GMDataVS_CanRaceEnd;
    // RaceCameraMgr::__ct 0x805A8468 reads it, docs/8-player/06).
    //
    // WARNING: the game's array has 4 entries. Screens 4-7 are accepted here only because the 8-view
    // code currently stores their racers in the next 4 bytes, which are CupId() below
    // (docs/8-player/09-audit.md A5). Any write for screen >= 4 overwrites the cup id.
    static constexpr uint32_t kHudPlayerIdsInGame = 4;
    static constexpr uint32_t kHudPlayerIdsWithOverlap = 8;
    // Screens 8+ would land on RaceNumber (+0x24), LapCount (+0x25) and ModeFlags (+0x28, the teams
    // bit): a silent change to the race. Refused loudly instead (an unhandled throw ends the game with a
    // crash report, as a guest access outside RAM does). More screens need the racers kept off the
    // game's array (docs/8-player/44-technical-audit.md A3).
    GuestRef<int8_t> HudPlayerId(uint32_t screen) const {
        if (screen >= kHudPlayerIdsWithOverlap) {
            throw std::out_of_range("Settings::HudPlayerId: screen " + std::to_string(screen) + " is past the 8 slots");
        }
        return Field<int8_t>(0x1C + screen);
    }

    // u32 cup id (scenario +0xB68: eight_view_mode.cpp kCupId). Shares bytes with
    // HudPlayerId(4..7) while 8-view is active (09-audit A5).
    GuestRef<uint32_t> CupId() const noexcept { return Field<uint32_t>(0x20); }
    // u8 written 0 by boot_race.cpp. community name: raceNumber [unverified].
    GuestRef<uint8_t> RaceNumber() const noexcept { return Field<uint8_t>(0x24); }
    // u8 written 3 by boot_race.cpp. community name: lapCount [unverified, value fits].
    GuestRef<uint8_t> LapCount() const noexcept { return Field<uint8_t>(0x25); }
    // u32 written 0 by boot_race.cpp. community name: modeFlags [unverified].
    GuestRef<uint32_t> ModeFlags() const noexcept { return Field<uint32_t>(0x28); }
    // u32 RNG seeds, fixed by boot_race.cpp RacedataScenario_InitRng (RacedataScenario::InitRNG).
    GuestRef<uint32_t> Seed1() const noexcept { return Field<uint32_t>(0x2C); }
    GuestRef<uint32_t> Seed2() const noexcept { return Field<uint32_t>(0x30); }
};

// RacedataScenario. The race one is at Racedata +0x20 (eight_view_mode.cpp kRaceScenario), the menu
// one at Racedata +0xC10 (boot_race.cpp kMenuScenarioOffset); Racedata::InitRace copies menu to race.
class RaceScenario : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kPlayersOffset = 0x8;    // eight_view kPlayers, boot_race kPlayersOffset
    static constexpr uint32_t kSettingsOffset = 0xB48; // boot_race kSettingsOffset

    // u8 screen count (eight_view_mode.cpp kScreenCount; also read as Racedata +0x25).
    // community name: hudCount.
    GuestRef<uint8_t> ScreenCount() const noexcept { return Field<uint8_t>(0x5); }
    // u8 local player count (eight_view_mode.cpp kLocalCount). community name: localPlayerCount.
    GuestRef<uint8_t> LocalCount() const noexcept { return Field<uint8_t>(0x6); }

    ScenarioPlayer Player(uint32_t racer) const noexcept {
        CheckIndex(racer, kRacerCount, "RaceScenario::Player");
        return ScenarioPlayer(Embedded(kPlayersOffset + racer * ScenarioPlayer::kSize));
    }
    mkw::Settings Settings() const noexcept { return mkw::Settings(Embedded(kSettingsOffset)); }
};

class Racedata : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kRaceScenarioOffset = 0x20;  // eight_view_mode.cpp kRaceScenario
    static constexpr uint32_t kMenuScenarioOffset = 0xC10; // boot_race.cpp kMenuScenarioOffset

    // Global Racedata* at PAL 0x809BD728 (eight_view_mode.cpp kRacedataPtr, boot_race.cpp).
    // community name: Racedata::sInstance.
    static uint32_t InstanceAddress() { return MKW_ADDR(kRacedataInstance); }
    static Racedata Get() { return FromGlobalPointer<Racedata>(InstanceAddress()); }

    RaceScenario Race() const noexcept { return RaceScenario(Embedded(kRaceScenarioOffset)); }
    RaceScenario Menu() const noexcept { return RaceScenario(Embedded(kMenuScenarioOffset)); }
};

// ---------------------------------------------------------------------------------------------
// SectionParams (SectionMgr +0x98; SectionMgr* at PAL 0x809C1E38): the menus' player count and
// per-player picks, 4 x u32 each (eight_view_picks.cpp kSpCount / kSp*; docs/8-player/15).
// ---------------------------------------------------------------------------------------------
class SectionParams : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kPicksInGame = 4;

    // u32 menu local player count (GetLocalPlayerCount USA 0x8083B9B0), 4 in a 5-8 player game.
    GuestRef<uint32_t> MenuPlayerCount() const noexcept { return Field<uint32_t>(292); }
    // u32 character of menu player p < 4 (CharacterSelect::OnButtonDriverClick USA 0x80823548).
    GuestRef<uint32_t> Character(uint32_t player) const noexcept { return Field<uint32_t>(300 + player * 4); }
    // u32 vehicle of menu player p < 4 (MultiKartSelect::OnUpDownClick USA 0x8082D228).
    GuestRef<uint32_t> Vehicle(uint32_t player) const noexcept { return Field<uint32_t>(316 + player * 4); }
    // u32 drift of menu player p < 4 (MultiDriftSelect::OnButtonClick USA 0x80855CE4): 2 for the first
    // button, 1 for the second.
    static constexpr uint32_t kDriftFirstButton = 2, kDriftSecondButton = 1;
    GuestRef<uint32_t> Drift(uint32_t player) const noexcept { return Field<uint32_t>(356 + player * 4); }
    // u32 team of menu player p < 4 (MultiTeamSelect::OnButtonClick USA 0x80856EFC writes it with the
    // menu racer's Team(): 0 the blue button, 1 the red one).
    GuestRef<uint32_t> Team(uint32_t player) const noexcept { return Field<uint32_t>(372 + player * 4); }

    static SectionParams Get() {
        const uint32_t mgr = Memory::Read32(MKW_ADDR(kSectionMgrInstance)); // (SectionMgr::Get().Params(), below)
        return SectionParams(IsGuestPointer(mgr) ? Memory::Read32(mgr + 0x98) : 0);
    }
};

// ---------------------------------------------------------------------------------------------
// SectionMgr (global at PAL 0x809C1E38) and its current Section (the menus' pages)
// ---------------------------------------------------------------------------------------------

// A menu section: +8 + id * 4 its page of that id (or 0), +852 the page stack, +892 its depth
// (eight_view_menu.cpp, eight_view_pads.cpp TopPage).
class Section : public GuestObject {
public:
    using GuestObject::GuestObject;
    uint32_t Page(uint32_t id) const { return PointerAt(8 + id * 4); }
    // The page on top of the stack, or 0.
    uint32_t TopPage() const {
        const uint32_t depth = Valid() ? Memory::Read32(Address() + 892) : 0;
        return depth >= 1 && depth <= 10 ? PointerAt(852 + (depth - 1) * 4) : 0;
    }
};

class SectionMgr : public GuestObject {
public:
    using GuestObject::GuestObject;
    static uint32_t InstanceAddress() { return MKW_ADDR(kSectionMgrInstance); }
    static SectionMgr Get() { return FromGlobalPointer<SectionMgr>(InstanceAddress()); }

    mkw::Section Section() const { return mkw::Section(PointerAt(0x0)); }
    // SectionPad, inline at +0x34: 5 slots of 16 bytes from its +4 {current id, new id, status, holder},
    // the slot mask at +0x58 (eight_view_pads.h).
    uint32_t SectionPadAddress() const { return Embedded(0x34); }
    GuestRef<uint32_t> PadSlotId(uint32_t slot) const noexcept { return Field<uint32_t>(0x34 + 4 + slot * 16); }
    SectionParams Params() const { return SectionParams(PointerAt(0x98)); }
};

// Menu page ids (Page +4; Section +8 + id * 4 is the section's page of that id).
namespace page {
constexpr uint32_t kCharacterSelect = 107;
constexpr uint32_t kKartSelect = 108;        // single-player: where CharacterSelect goes for 1 player
constexpr uint32_t kMultiKartSelect = 129;
constexpr uint32_t kMultiDriftSelect = 130;
constexpr uint32_t kMultiTeamSelect = 131;
constexpr uint32_t kConfirmPads = 100; // Pages::ConfirmPads
} // namespace page

// ---------------------------------------------------------------------------------------------
// Raceinfo (global at PAL 0x809BD730)
// ---------------------------------------------------------------------------------------------

// One racer's race state. community name: RaceinfoPlayer.
class RaceinfoPlayer : public GuestObject {
public:
    using GuestObject::GuestObject;

    // u32 state flags; 0x2 = finished (eight_view_mode.cpp ShowSpectatorFinish /
    // EightViewSpectatorsFinished, boot_race.cpp GMDataVS_CanRaceEnd). community name: stateFlags.
    static constexpr uint32_t kFlagFinished = 0x2;
    GuestRef<uint32_t> StateFlags() const noexcept { return Field<uint32_t>(0x38); }
    bool Finished() const { return StateFlags().Has(kFlagFinished); }

    // Input::ControllerHolder* the racer's kart reads its input from: a RealControllerHolder for a
    // player, the racer's AIControllerHolder for a CPU or after the finish line
    // (docs/8-player/08: RaceinfoPlayer::__ct USA 0x8052F390, EndRace USA 0x8052FCAC;
    // eight_view_mode.cpp kRaceinfoPlayerHolder). community name: realControllerHolder.
    GuestRef<uint32_t> ControllerHolder() const noexcept { return Field<uint32_t>(0x48); }

    // f32 race completion: the lap (1 on the first) plus the fraction of it done; written by
    // RaceinfoPlayer::Update (USA 0x805307BC). The TV director's gaps and the determinism trace use it
    // (docs/8-player/22, 29). community name: raceCompletion.
    GuestRef<float> Completion() const noexcept { return Field<float>(0x0C); }
    // u8 place, 1 = first (TV director, timing tower). community name: position.
    GuestRef<uint8_t> Position() const noexcept { return Field<uint8_t>(0x20); }
    // s16 lap, 1 on the first lap (timing tower). community name: currentLap.
    GuestRef<int16_t> Lap() const noexcept { return Field<int16_t>(0x24); }
};

// A race time (Timer::__ct PAL 0x8051C374): +4 u16 minutes, +6 u8 seconds, +8 u16
// milliseconds (eight_view/tv_tower.part.h finishes racers with one for MKW_TEST_END_RACE).
class Timer : public GuestObject {
public:
    using GuestObject::GuestObject;
    GuestRef<uint16_t> Minutes() const noexcept { return Field<uint16_t>(4); }
    GuestRef<uint8_t> Seconds() const noexcept { return Field<uint8_t>(6); }
    GuestRef<uint16_t> Milliseconds() const noexcept { return Field<uint16_t>(8); }
};

class Raceinfo : public GuestObject {
public:
    using GuestObject::GuestObject;

    enum Stage : uint32_t { kStageIntro = 0, kStageCountdown = 1, kStageRace = 2, kStageFinished = 4 };

    // Global Raceinfo* at PAL 0x809BD730 (eight_view_mode.cpp, boot_race.cpp).
    // community name: Raceinfo::sInstance.
    static uint32_t InstanceAddress() { return MKW_ADDR(kRaceinfoInstance); }
    static Raceinfo Get() { return FromGlobalPointer<Raceinfo>(InstanceAddress()); }

    // RaceinfoPlayer*[12] array pointer (eight_view_mode.cpp, boot_race.cpp "raceinfo + 0xC").
    uint32_t PlayersArray() const { return PointerAt(0xC); }
    RaceinfoPlayer Player(uint32_t racer) const {
        CheckIndex(racer, kRacerCount, "Raceinfo::Player");
        const uint32_t array = PlayersArray();
        if (array == 0) {
            return RaceinfoPlayer();
        }
        const uint32_t p = Memory::Read32(array + racer * 4);
        return RaceinfoPlayer(IsGuestPointer(p) ? p : 0);
    }

    // u32 race stage, see Stage (eight_view_mode.cpp "Raceinfo +0x28: 0 intro, 1 countdown, 2 race,
    // 4 finished"). community name: stage.
    GuestRef<uint32_t> RaceStage() const noexcept { return Field<uint32_t>(0x28); }
    // u32 frames in the current stage; Raceinfo::Update (USA 0x8052E66C) writes it. It stands still during
    // the intro flyover, so race files key inputs by their own tick instead (docs/8-player/29, race file v2).
    // community name: frameCounter.
    GuestRef<uint32_t> FrameCounter() const noexcept { return Field<uint32_t>(0x20); }
};

// ---------------------------------------------------------------------------------------------
// Race audio (docs/8-player/10-audio-inventory.md; eight_view_mode.cpp "Sound budget for screens 4-7"
// and the extra 3D listeners)
// ---------------------------------------------------------------------------------------------
namespace audio {

// Audio::RaceMgr, the race's sound manager (ctor hooked in eight_view_mode.cpp; the instance is
// passed in r3 to its hooks, no global is read for it).
class RaceMgr : public GuestObject {
public:
    using GuestObject::GuestObject;
    // The game keeps one listener per screen for at most 4 screens (eight_view_mode.cpp).
    static constexpr uint32_t kListenerSlots = 4;
    // u8 screen count the listener loops and the sound budget use (eight_view_mode.cpp
    // kRaceMgrScreenCount; SortAndToggleActors USA 0x8070B0B4 reads it).
    GuestRef<uint8_t> ScreenCount() const noexcept { return Field<uint8_t>(0x4C); }
    // Per-screen listener data, +0x84 up to +0x178: matrices, then the positions below
    // (eight_view_mode.cpp kRaceMgrScreenData / kRaceMgrScreenDataEnd).
    static constexpr uint32_t kScreenDataBegin = 0x84;
    static constexpr uint32_t kScreenDataEnd = 0x178;
    GuestRef<uint32_t> ScreenDataWord(uint32_t i) const noexcept { return Field<uint32_t>(kScreenDataBegin + i * 4); }
    // Listener positions, Vec3[4] at +0x144 (eight_view_mode.cpp kRaceMgrPositions). The sound
    // budget measures each actor's (x + y + z) distance to these. Raw words keep the existing code's
    // bit-exact copies; word i is slot i / 3, axis i % 3.
    static constexpr uint32_t kPositionWords = kListenerSlots * 3;
    GuestRef<uint32_t> PositionWord(uint32_t i) const noexcept { return Field<uint32_t>(0x144 + i * 4); }
    // u8 local players still racing (+41): SetKartSound (USA 0x8070BCB0) counts at most 4, and
    // KartActor::UpdateLapSounds (USA 0x807048AC) takes one off per finishing local kart
    // (eight_view/items.part.h KeepAudioPlayersRacing).
    GuestRef<uint8_t> LocalsRacing() const noexcept { return Field<uint8_t>(41); }
};

// The sound budget's sizes: a byte table indexed by screen count, one row per actor kind
// (USA 0x8089D488, found from SortAndToggleActors' own `lis r31` / `addi r31`; eight_view_mode.cpp
// BudgetTable). Not a pointer read: build it from the decoded table address.
class BudgetTable : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kKartRow = 68;  // KartActor (kinds 5/6): 5 places at 4 screens
    static constexpr uint32_t kVoiceRow = 76; // CharacterActor (kind 4): 6 places at 4 screens
    GuestRef<uint8_t> KartSize(uint32_t screens) const noexcept { return Field<uint8_t>(kKartRow + screens); }
    GuestRef<uint8_t> VoiceSize(uint32_t screens) const noexcept { return Field<uint8_t>(kVoiceRow + screens); }
};

// A racer's voice (CharacterActor; also DriverController +12). Fields from the trick-voice
// investigation (docs/8-player/16-build-as-local-plan.md, "The trick's look, voice and sparkle").
// The trick voice (sound type 11, USA 0x808621F8) plays only with MutedByBudget() == 0,
// IsPlayer() != 0, Byte1788() == 0 and the racer's RaceinfoPlayer not finished.
class CharacterActor : public GuestObject {
public:
    using GuestObject::GuestObject;
    // u8: LinkedRaceActor (+148) +29, set by LinkedRaceActor::Toggle (USA 0x806FBFCC) when the sound
    // budget mutes the actor.
    GuestRef<uint8_t> MutedByBudget() const noexcept { return Field<uint8_t>(177); }
    // s32: the voice it queued, -1 none.
    GuestRef<int32_t> QueuedVoice() const noexcept { return Field<int32_t>(252); }
    // u8: set for a player's voice. [unverified name]
    GuestRef<uint8_t> IsPlayer() const noexcept { return Field<uint8_t>(1786); }
    // u8: must be 0 for the trick voice; meaning not established.
    GuestRef<uint8_t> Byte1788() const noexcept { return Field<uint8_t>(1788); }

    // The game's table of racers' voices: [PAL 0x809C4740] + 16364 + racer * 4.
    static CharacterActor ForRacer(uint32_t racer) {
        const uint32_t base = Memory::Read32(MKW_ADDR(kRacerVoiceTableInstance));
        if (!IsGuestPointer(base)) {
            return CharacterActor();
        }
        const uint32_t p = Memory::Read32(base + 16364 + racer * 4);
        return CharacterActor(IsGuestPointer(p) ? p : 0);
    }
};

} // namespace audio

// ---------------------------------------------------------------------------------------------
// Karts (KartObjectManager global at PAL 0x809C18F8)
// ---------------------------------------------------------------------------------------------
// Pointer chain, as used in eight_view_mode.cpp KartFlagsAddress / MakeSpectatorDriverSingle and
// boot_race.cpp LinkPlayerId / LinkIsLocal:
//
//   KartObject, DriverController, Kart::Link ...  ("proxy": +0 holds the KartPointers*)
//     -> KartPointers  +0 KartParams*, +4 KartStatus*
//          KartParams  +0x10 u8 player index
//          KartStatus  +0x14 u32 flags (0x1 CPU, 0x2 local player)
//
// The repo calls these "link -> accessor -> params / settings". Community names (KartObjectProxy,
// KartPointers, KartParams/PlayerParams, KartStatus/KartSettings) differ between sources and are
// [unverified] here; only the offsets above are established.

class KartParams : public GuestObject {
public:
    using GuestObject::GuestObject;
    // u8 racer index (boot_race.cpp LinkPlayerId; eight_view_mode.cpp MakeSpectatorDriverSingle).
    GuestRef<uint8_t> PlayerIndex() const noexcept { return Field<uint8_t>(0x10); }
};

class KartStatus : public GuestObject {
public:
    using GuestObject::GuestObject;
    // u32 flags: 0x1 CPU, 0x2 local player (docs/8-player/08 step 4; eight_view_mode.cpp
    // kKartLocalFlag; boot_race.cpp LinkIsLocal). The 8-view code swaps these two bits when racers
    // 5-8 become local players or fall back to the CPU.
    static constexpr uint32_t kFlagCpu = 0x1;
    static constexpr uint32_t kFlagLocal = 0x2;
    // Kinoko KartState bit 0x20 of this word: the game's automatic drift (Simple runs on Manual: must be clear).
    static constexpr uint32_t kFlagAutoDrift = 0x20;
    GuestRef<uint32_t> Flags() const noexcept { return Field<uint32_t>(0x14); }

    // The kart's state words (docs/8-player/43 section 2: Kinoko's KartState status bits, checked in game on
    // Dec 6, 2026 with a read-only probe, removed since; "seen" = logged, "checked" = behaviour matched).
    // u32 +0x4:
    static constexpr uint32_t kAccelerate = 0x1;         // gas held (checked)
    static constexpr uint32_t kDriftManual = 0x8;        // drifting (checked: follows Hop)
    static constexpr uint32_t kGroundStart = 0x200;      // landed this frame (checked)
    static constexpr uint32_t kTouchingGround = 0x40000; // on the ground; set exactly when Airtime() is 0 (checked)
    static constexpr uint32_t kHop = 0x80000;            // hopping (checked, ground only)
    static constexpr uint32_t kBoost = 0x100000;         // any boost running: mini-turbo, mushroom, panel (seen)
    static constexpr uint32_t kAirStart = 0x800000;      // left the ground this frame (checked: at airtime 1)
    static constexpr uint32_t kWheelie = 0x20000000;     // bike wheelie (checked: on with a D-pad up press)
    static constexpr uint32_t kJumpPad = 0x40000000;     // on a jump pad (Kinoko; not seen yet [verify])
    // Boost ramp (Kinoko RampBoost; checked Dec 6, 2026 on Wario's Gold Mine): on from the ramp until the middle of
    // the jump, with RampType() >= 0. Trickable (+8) is never set there: the game tricks off this instead.
    static constexpr uint32_t kRampBoost = 0x80000000;
    GuestRef<uint32_t> Flags0() const noexcept { return Field<uint32_t>(0x4); }
    // u32 +0x8:
    static constexpr uint32_t kInAction = 0x1;           // hit, spinning (seen)
    static constexpr uint32_t kTrickStart = 0x20;        // trick starting (set and cleared within one step)
    static constexpr uint32_t kInATrick = 0x40;          // tricking (checked: on at airtime 3)
    // Half-pipe (Kinoko's "zipper"; seen Dec 7, 2026 on DK Summit and Rainbow Road, CPU racers): OverZipper and
    // 0x4000 are set at the launch off a half-pipe wall (with AirStart, in the air) and stay until the landing;
    // 0x8000 follows when the racer does the half-pipe trick (a CPU's, 3 steps after the launch).
    static constexpr uint32_t kOverZipper = 0x400;
    static constexpr uint32_t kHalfPipeTrick = 0x8000;
    static constexpr uint32_t kTrickable = 0x40000000;   // on a trickable surface / takeoff (checked)
    GuestRef<uint32_t> Flags1() const noexcept { return Field<uint32_t>(0x8); }
    // u32 frames in the air, 0 on the ground (checked; Kinoko airtime).
    GuestRef<uint32_t> Airtime() const noexcept { return Field<uint32_t>(0x1C); }
    // s32 boost ramp type (Kinoko boostRampType): -1 none, 1 on Moo Moo Meadows' trick ramps (seen).
    GuestRef<int32_t> RampType() const noexcept { return Field<int32_t>(0x74); }
};

// Kart::Trick (docs/8-player/43 section 2; first word = KartPointers*). Kart::Trick::TryStart (USA
// 0x8056F518) gets it in r3. Not reached from KartPointers yet (its slot there is unverified).
class KartTrick : public GuestObject {
public:
    using GuestObject::GuestObject;
    uint32_t Pointers() const { return PointerAt(0x0); }
    // u32 current trick, non-zero while tricking.
    GuestRef<uint32_t> Current() const noexcept { return Field<uint32_t>(20); }
    // u16 buffered direction (1 up 2 down 3 left 4 right).
    GuestRef<uint16_t> NextDirection() const noexcept { return Field<uint16_t>(24); }
    // s16 frames the buffered press stays (14 from the press; counts down only while a trick isn't allowed).
    GuestRef<int16_t> LeniencyTimer() const noexcept { return Field<int16_t>(26); }
};

// Kart::Move (Kinoko KartMove), reached as KartPointers +40 (Kart::Link::GetSpeedRatioCapped, USA 0x8058A59C:
// pointers +40 -> f32 +176; GetSpeedRatio 0x8058A5AC: +180).
class KartMove : public GuestObject {
public:
    using GuestObject::GuestObject;
    // f32 speed / top speed, at most 1 (Simple's automatic wheelie: near top speed).
    GuestRef<float> SpeedRatioCapped() const noexcept { return Field<float>(176); }
};

class KartPointers : public GuestObject {
public:
    using GuestObject::GuestObject;
    KartParams Params() const { return KartParams(PointerAt(0x0)); }
    KartStatus Status() const { return KartStatus(PointerAt(0x4)); }
    KartMove Move() const { return KartMove(PointerAt(40)); }
};

// Any kart sub-object whose first word is the KartPointers* (KartObject, DriverController,
// Kart::Link as passed to the IsCPU/IsLocal hooks in boot_race.cpp).
class KartProxy : public GuestObject {
public:
    using GuestObject::GuestObject;
    KartPointers Pointers() const { return KartPointers(PointerAt(0x0)); }
};

// Driver model holder of a kart (eight_view_mode.cpp MakeSpectatorDriverSingle, and the
// driver-distance hook Driver_NearestCameraDistance_80787d18). Reached as KartPointers +20.
class DriverController : public KartProxy {
public:
    constexpr explicit DriverController(uint32_t address = 0) noexcept : KartProxy(address) {}
    // The driver's voice (docs/8-player/16).
    audio::CharacterActor Voice() const { return audio::CharacterActor(PointerAt(12)); }
    // u8 low-detail driver, set in DriverController::Load (USA 0x807B9CF8) from
    // DriverMgr::IsPlayerComputer (USA 0x807AEB5C).
    GuestRef<uint8_t> LowDetail() const noexcept { return Field<uint8_t>(168); }
    // f32 distance limit; the driver counts as far when the nearest camera is past limit squared.
    GuestRef<float> FarLimit() const noexcept { return Field<float>(172); }
    // u8 far from every camera, set each frame by USA 0x807BC738 (min of its ClipInfo distances
    // against FarLimit squared). While set, the trick call (vtable +28, USA 0x807C2E8C) does nothing
    // and the animation updates are skipped (e.g. USA 0x807C3D38).
    GuestRef<uint8_t> FarFromCameras() const noexcept { return Field<uint8_t>(180); }
    // ClipInfo* the far test reads.
    GuestRef<uint32_t> ClipPointer() const noexcept { return Field<uint32_t>(184); }
    // u8 full-detail driver.
    GuestRef<uint8_t> FullDetail() const noexcept { return Field<uint8_t>(200); }
    // ModelDirector*s of a full-detail driver: +0xD8 flagged 0x100 (owner's screens), +0xDC flagged
    // 0x200 (the others) (eight_view_mode.cpp MakeSpectatorDriverSingle; docs/8-player/06).
    uint32_t ModelA() const { return PointerAt(0xD8); }
    uint32_t ModelB() const { return PointerAt(0xDC); }
};

class KartObjectManager : public GuestObject {
public:
    using GuestObject::GuestObject;

    // Global KartObjectManager* at PAL 0x809C18F8 (eight_view_mode.cpp kKartObjectManager).
    static uint32_t InstanceAddress() { return MKW_ADDR(kKartObjectManagerInstance); }
    static KartObjectManager Get() { return FromGlobalPointer<KartObjectManager>(InstanceAddress()); }

    // KartObject*[] at +0x20 (eight_view_mode.cpp kKartObjectManager comment / KartFlagsAddress).
    uint32_t KartsArray() const { return PointerAt(0x20); }
    KartProxy Kart(uint32_t racer) const {
        CheckIndex(racer, kRacerCount, "KartObjectManager::Kart");
        const uint32_t array = KartsArray();
        if (array == 0) {
            return KartProxy();
        }
        const uint32_t p = Memory::Read32(array + racer * 4);
        return KartProxy(IsGuestPointer(p) ? p : 0);
    }
    // The racer's KartStatus (eight_view_mode.cpp KartFlagsAddress returns Status().Flags().Address()).
    KartStatus Status(uint32_t racer) const { return Kart(racer).Pointers().Status(); }
    KartMove Move(uint32_t racer) const { return Kart(racer).Pointers().Move(); }
};

// ---------------------------------------------------------------------------------------------
// Culling: ClipInfoMgr / ClipInfo (docs/8-player/06 hook table, ClipInfoMgr::Update PAL 0x80787774)
// ---------------------------------------------------------------------------------------------

class ClipInfo : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kSize = 0x24;     // eight_view_mode.cpp kClipStride
    // Vec3* the owner's live position: karts are the first 12 entries, an item object's own ClipInfo is at
    // its +164 (TV director's blue shell, checked with MKW_EXP_GIVE=7, Dec 2, 2026).
    uint32_t PositionPointer() const { return PointerAt(0x0); }
    static constexpr uint32_t kFlagCulled = 0x01; // eight_view_mode.cpp kClipFlagCulled
    static constexpr uint32_t kScreenSlots = 4;   // the game keeps 4 per-screen entries (docs/8-player/06)

    // f32[4] camera distance per screen slot (eight_view_mode.cpp kClipDistances). The existing
    // code copies these as raw u32 bits; DistanceBits keeps that exact behaviour.
    GuestRef<float> Distance(uint32_t slot) const noexcept { return Field<float>(0x0C + slot * 4); }
    GuestRef<uint32_t> DistanceBits(uint32_t slot) const noexcept { return Field<uint32_t>(0x0C + slot * 4); }
    // u8[4] per-screen flags, bit 0x01 culled (eight_view_mode.cpp kClipFlags).
    GuestRef<uint8_t> ScreenFlags(uint32_t slot) const noexcept { return Field<uint8_t>(0x20 + slot); }
};

// The ClipInfoMgr instance is passed in r3 to ClipInfoMgr::Update; no global is used for it today.
class ClipInfoMgr : public GuestObject {
public:
    using GuestObject::GuestObject;
    // eight_view_mode.cpp kClipMaxEntries: an assumed cap, NOT read from the manager
    // (docs/8-player/09-audit.md section C).
    static constexpr uint32_t kAssumedMaxEntries = 512;

    // ClipInfo pool pointer and used count (eight_view_mode.cpp kClipPool / kClipUsed).
    GuestRef<uint32_t> Pool() const noexcept { return Field<uint32_t>(0x10); }
    GuestRef<uint32_t> Used() const noexcept { return Field<uint32_t>(0x18); }
    ClipInfo Entry(uint32_t pool, uint32_t index) const noexcept { return ClipInfo(pool + index * ClipInfo::kSize); }
};

// Camera list the culling pass reads (PAL 0x809C1868; eight_view_mode.cpp kCameraList, shifted by
// 4 entries for the screens 4-7 pass, docs/8-player/06). This is the object itself, not a pointer.
class CameraList : public GuestObject {
public:
    using GuestObject::GuestObject;
    static CameraList Get() { return CameraList(MKW_ADDR(kCameraList)); }
    GuestRef<uint32_t> Count() const noexcept { return Field<uint32_t>(0x4); } // kCameraListCount
    GuestRef<uint32_t> Array() const noexcept { return Field<uint32_t>(0x8); } // kCameraListArray
};

// RaceCamera: the racer it follows, s8 at +0x9C; RaceCamera::Update reloads the kart from it every frame, and the
// TV screen's camera is pointed at a racer by writing it (docs/8-player/21, 22; the game's own 3-player TV
// rotation, USA 0x8059E3F8, does the same).
class RaceCamera : public GuestObject {
public:
    using GuestObject::GuestObject;
    GuestRef<int8_t> Racer() const noexcept { return Field<int8_t>(0x9C); }
};

// RaceCameraMgr (global pointer at PAL 0x809C19B8): +0x18 the camera array, one RaceCamera* per screen
// (eight_view_mode.cpp kRaceCameraMgrPtr, kCameraArray).
class RaceCameraMgr : public GuestObject {
public:
    using GuestObject::GuestObject;
    static uint32_t InstanceAddress() { return MKW_ADDR(kRaceCameraMgrInstance); }
    static RaceCameraMgr Get() { return FromGlobalPointer<RaceCameraMgr>(InstanceAddress()); }
    uint32_t CameraArray() const { return PointerAt(0x18); }
    RaceCamera Camera(uint32_t screen) const {
        const uint32_t array = CameraArray();
        if (array == 0) {
            return RaceCamera();
        }
        const uint32_t p = Memory::Read32(array + screen * 4);
        return RaceCamera(IsGuestPointer(p) ? p : 0);
    }
};

// u32 copy of the race screen count written by ScnMgr::InitScn (USA 0x808B0540). No entry of its
// own in guest_versions.inc, so it is found 0x30 below the GameScreen vtable (PAL 0x808B4C20)
// (eight_view_mode.cpp kGlobalScreenCount). ClipInfoMgr_Update checks it before trusting it.
inline GuestRef<uint32_t> GlobalScreenCount() { return GuestRef<uint32_t>(MKW_ADDR(kGameScreenVtable) - 0x30u); }

// ---------------------------------------------------------------------------------------------
// Models and screens
// ---------------------------------------------------------------------------------------------

// community name: ModelDirector (docs/8-player/01 and 06: EnableScreen 0x8055CCE0,
// IsVisibleOnScreen 0x8055CD10, UpdateVisibility 0x8055CC0C).
class ModelDirector : public GuestObject {
public:
    using GuestObject::GuestObject;
    // u32 flags at +0x4 (eight_view_mode.cpp kModelScreenMask): bit (16 + screen) = visible on
    // screen 0-3; 0x100 drawn on the owner's screens, 0x200 drawn where the owner bit is clear
    // (eight_view_mode.cpp MakeSpectatorDriverSingle). Screens 4-7 have no usable bit: 16 + 4..7
    // collides with other flags (docs/8-player/06).
    static constexpr uint32_t kScreenBitShift = 16;
    static constexpr uint32_t kFlagOwnerOnly = 0x100;
    static constexpr uint32_t kFlagNotOwner = 0x200;
    GuestRef<uint32_t> Flags() const noexcept { return Field<uint32_t>(0x4); }
    // ClipInfo* (eight_view_mode.cpp kModelClipInfo).
    ClipInfo Clip() const { return ClipInfo(PointerAt(0x44)); }
    GuestRef<uint32_t> ClipPointer() const noexcept { return Field<uint32_t>(0x44); }
};

// GameScreen (ctor 0x8056581C, 0x10C bytes; an EGG::Screen) fields from docs/8-player/01
// "GameScreen fields" and eight_view_mode.cpp kScreen*.
class GameScreen : public GuestObject {
public:
    using GuestObject::GuestObject;
    GuestRef<float> Width() const noexcept { return Field<float>(0x08); }   // kScreenWidth
    GuestRef<float> Height() const noexcept { return Field<float>(0x0C); }  // kScreenHeight
    // u16 flags (docs/8-player/01 [V]; dynamic_aspect.cpp kEggScreenFlagsOffset): 0x1 dirty (recompute),
    // 0x8 framebuffer canvas, 0x40 keep frustum scale.
    static constexpr uint16_t kFlagDirty = 0x1;
    GuestRef<uint16_t> Flags() const noexcept { return Field<uint16_t>(0x34); }
    GuestRef<float> X() const noexcept { return Field<float>(0x40); }       // kScreenX
    GuestRef<float> Y() const noexcept { return Field<float>(0x44); }       // kScreenY
    // s32 screen index, -1 for the full-screen UI (kScreenIndex; ScnMgrRace::Draw reads it).
    GuestRef<int32_t> Index() const noexcept { return Field<int32_t>(0x68); }
};

// Renderer list node: +0x10 its GameScreen* (docs/8-player/01; eight_view_mode.cpp kRendererScreen).
class RendererNode : public GuestObject {
public:
    using GuestObject::GuestObject;
    GameScreen Screen() const { return GameScreen(PointerAt(0x10)); }
};

// ---------------------------------------------------------------------------------------------
// HUD layouts: nw4r::lyt panes and the game's UI controls (eight_view/hud.part.h, divider.part.h;
// docs/8-player/06 "Race HUD"). Fields as the 8-view HUD code has used them since Nov 2026.
// ---------------------------------------------------------------------------------------------
namespace ui {

// nw4r::lyt::Pane.
class Pane : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kNameLength = 16;
    static constexpr uint32_t kLinkOffset = 4; // a child's node in its parent's list is pane + 4
    static constexpr uint8_t kFlagVisible = 0x01;
    // Child list (ut::LinkList): u32 count at +0x10, the list's sentinel node at +0x14
    // (divider.part.h kPaneChildCount / kPaneChildHead).
    GuestRef<uint32_t> ChildCount() const noexcept { return Field<uint32_t>(0x10); }
    uint32_t ChildListHead() const noexcept { return Address() + 0x14; }
    // Translation (vec3 at +0x2C) and scale (vec2 at +0x44) (hud.part.h kPaneTrans / kPaneScale).
    GuestRef<float> TransX() const noexcept { return Field<float>(0x2C); }
    GuestRef<float> TransY() const noexcept { return Field<float>(0x30); }
    GuestRef<float> ScaleX() const noexcept { return Field<float>(0x44); }
    GuestRef<float> ScaleY() const noexcept { return Field<float>(0x48); }
    // Size (vec2 at +0x4C): the tower trims its rows' bars and widens the caption's text box with it.
    GuestRef<float> Width() const noexcept { return Field<float>(0x4C); }
    GuestRef<float> Height() const noexcept { return Field<float>(0x50); }
    // u8 alpha (+0xB8; the tower fades rows with it) and u8 flags (+0xBB, bit 0x01 visible).
    GuestRef<uint8_t> Alpha() const noexcept { return Field<uint8_t>(0xB8); }
    GuestRef<uint8_t> Flags() const noexcept { return Field<uint8_t>(0xBB); }
    // char name[16] at +0xBC (divider.part.h kPaneName).
    uint32_t NameAddress() const noexcept { return Address() + 0xBC; }
};

// UIControl's group of child controls (and a Page's group of controls): +0 UIControl** array, +0x10 u32
// count (divider.part.h kGroupData / kGroupCount).
class ControlGroup : public GuestObject {
public:
    using GuestObject::GuestObject;
    GuestRef<uint32_t> Data() const noexcept { return Field<uint32_t>(0x0); }
    GuestRef<uint32_t> Count() const noexcept { return Field<uint32_t>(0x10); }
};

// UIControl / LayoutUIControl.
class UIControl : public GuestObject {
public:
    using GuestObject::GuestObject;
    // The vtable pointer (+0); the TV tower calls CtrlRaceResult::Load through slot +60 and CtrlRaceLive's
    // initLayout through slot +80 (tv_tower_rows.part.h).
    GuestRef<uint32_t> Vtable() const noexcept { return Field<uint32_t>(0x0); }
    // Position z: current (+0x0C), base (+0x24) and +0x54. The race HUD's controls sit at -150, inside
    // the HUD camera's depth range (tv_tower_rows.part.h NewResultRow).
    GuestRef<float> CurrentZ() const noexcept { return Field<float>(0x0C); }
    GuestRef<float> BaseZ() const noexcept { return Field<float>(0x24); }
    GuestRef<float> Z54() const noexcept { return Field<float>(0x54); }
    // Sound ids its animations play (+144, +148; UIControl::SetSoundIds), -1 for none.
    GuestRef<uint32_t> SoundId(uint32_t i) const noexcept { return Field<uint32_t>(144 + i * 4); }
    // ControlGroup of child controls at +0x68 (hud.part.h kCtrlChildren; the minimap's racer icons).
    ControlGroup Children() const noexcept { return ControlGroup(Address() + 0x68); }
    // u8 hidden (+0x80): the HUD hides every control but one cell's for each per-cell draw.
    GuestRef<uint8_t> Hidden() const noexcept { return Field<uint8_t>(0x80); }
    // u32 draw pass, the Section layer it draws in (+0x84, hud.part.h kCtrlPass).
    GuestRef<uint32_t> Pass() const noexcept { return Field<uint32_t>(0x84); }
    // nw4r::lyt::Pane* root pane of a LayoutUIControl (+0xBC, hud.part.h kCtrlRootPane); read unchecked.
    GuestRef<uint32_t> RootPanePointer() const noexcept { return Field<uint32_t>(0xBC); }
    Pane Root() const { return Pane(RootPanePointer().Get()); }
};

// A results row, CtrlRaceResult (a LayoutUIControl, 408 bytes: GPVSLeaderboardUpdate::OnInit USA
// 0x80859D50 allocates new(408); the TV tower builds its rows the same way, tv_tower_rows.part.h).
class ResultRow : public UIControl {
public:
    constexpr explicit ResultRow(uint32_t address = 0) noexcept : UIControl(address) {}
    static constexpr uint32_t kSize = 408;
    // u8, 1-based: the row's layout variant (CtrlRaceResult::Load).
    GuestRef<uint8_t> Number() const noexcept { return Field<uint8_t>(372); }
    // u8 and u32 that OnInit sets to 0.
    GuestRef<uint8_t> Flag380() const noexcept { return Field<uint8_t>(380); }
    GuestRef<uint32_t> Word404() const noexcept { return Field<uint32_t>(404); }
    // f32 points count-up (CtrlRaceResult::OnUpdate); 0 none.
    GuestRef<float> Tally() const noexcept { return Field<float>(384); }
};

// CtrlRaceLive (the "LIVE" graphic): RaceHUD::InitCtrlRaceBase allocates new(408) for it.
constexpr uint32_t kLiveControlSize = 408;

} // namespace ui

// ---------------------------------------------------------------------------------------------
// Lakitu (docs/8-player/06 "Lakitu"; Lakitu::Manager::CreatePlayers PAL 0x8071E480)
// ---------------------------------------------------------------------------------------------
namespace lakitu {

class Player : public GuestObject {
public:
    using GuestObject::GuestObject;
    // ModelDirector*s set up by Player::LoadGraphics at +0x4..+0x24 (eight_view_mode.cpp
    // kLakituModels / kLakituModelSlots).
    static constexpr uint32_t kModelSlots = 9;
    GuestRef<uint32_t> ModelPointer(uint32_t slot) const noexcept { return Field<uint32_t>(0x4 + slot * 4); }
    // ModelDirector* of its shadow, drawn by ShadowModelsMgr (eight_view_mode.cpp kLakituShadow;
    // docs/8-player/09-audit.md B6).
    ModelDirector Shadow() const { return ModelDirector(PointerAt(0x28)); }
    // u8 screen it is drawn on (eight_view_mode.cpp kLakituScreen).
    GuestRef<uint8_t> Screen() const noexcept { return Field<uint8_t>(0x5D); }
};

// 40-byte manager with room for 4 players (eight_view_mode.cpp kLakituManagerSize; docs/8-player/09
// A1). The 8-view spectator "holder" is a byte copy of this layout.
class Manager : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kSize = 0x28;
    static constexpr uint32_t kMaxPlayers = 4;
    // Lakitu::Player*[4] at +0x14..+0x20 (eight_view_mode.cpp kLakituPlayers).
    GuestRef<uint32_t> PlayerPointer(uint32_t index) const noexcept {
        CheckIndex(index, kMaxPlayers, "lakitu::Manager::PlayerPointer");
        return Field<uint32_t>(0x14 + index * 4);
    }
    Player PlayerAt(uint32_t index) const {
        CheckIndex(index, kMaxPlayers, "lakitu::Manager::PlayerAt");
        return Player(PointerAt(0x14 + index * 4));
    }
    // u32 player count (eight_view_mode.cpp kLakituCount).
    GuestRef<uint32_t> Count() const noexcept { return Field<uint32_t>(0x24); }
};

} // namespace lakitu

// ---------------------------------------------------------------------------------------------
// Input (Input::Manager global at PAL 0x809BD70C; layout from docs/8-player/08
// "Findings for step 3", USA addresses there)
// ---------------------------------------------------------------------------------------------
namespace input {

// Dolphin SDK PADStatus, 12 bytes (docs/8-player/08: "pad statuses ... 12 bytes each, error byte at
// +10"). Only the fields the runtime uses are named.
class PadStatus : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kSize = 12;
    static constexpr uint16_t kButtonStart = 0x1000; // eight_view_mode.cpp kPadStart
    GuestRef<uint16_t> Buttons() const noexcept { return Field<uint16_t>(0x0); }
    GuestRef<int8_t> Error() const noexcept { return Field<int8_t>(10); }
};

// Input::GCNController, 176 bytes (eight_view_mode.cpp kGcnControllerSize; ctor USA 0x8051BB5C).
class GcnController : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kSize = 176;
    // Status copied in by UpdateImpl through USA 0x805201B4 (eight_view_mode.cpp kGcnStatus).
    PadStatus Status() const noexcept { return PadStatus(Embedded(0x90)); }
    // u32 channel; UpdateImpl skips channels above 3 (eight_view_mode.cpp kGcnChannel).
    GuestRef<uint32_t> Channel() const noexcept { return Field<uint32_t>(0x9C); }
    // Previous status, compared to find newly pressed d-pad directions (docs/8-player/08, tricks).
    PadStatus PreviousStatus() const noexcept { return PadStatus(Embedded(0xA8)); }
};

// Input::RaceInputState, 0x18 bytes: a vtable, then the frame's race input, the 20 bytes the game's ghosts are
// recorded from (RealControllerHolder::Update USA 0x8051D2F4 resets them; GhostWriter::WriteFrame 0x80520A00 reads
// buttons, raw stick and raw trick). docs/8-player/29: recording and playing them back re-runs a race exactly.
class RaceInputState : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kSize = 0x18;
    static constexpr uint32_t kDataOffset = 4; // past the vtable
    static constexpr uint32_t kDataSize = 20;
    uint32_t Data() const noexcept { return Embedded(kDataOffset); }
    GuestRef<uint16_t> Buttons() const noexcept { return Field<uint16_t>(0x4); }
    GuestRef<uint16_t> RawButtons() const noexcept { return Field<uint16_t>(0x6); }
    GuestRef<float> StickX() const noexcept { return Field<float>(0x8); }
    GuestRef<float> StickY() const noexcept { return Field<float>(0xC); }
    GuestRef<uint8_t> RawStickX() const noexcept { return Field<uint8_t>(0x10); } // 7 = centred
    GuestRef<uint8_t> RawStickY() const noexcept { return Field<uint8_t>(0x11); }
    GuestRef<uint8_t> Trick() const noexcept { return Field<uint8_t>(0x12); }
    GuestRef<uint8_t> RawTrick() const noexcept { return Field<uint8_t>(0x13); }
    GuestRef<uint8_t> Flags() const noexcept { return Field<uint8_t>(0x14); }
};

// Any Input::ControllerHolder (real, AI, ghost); RaceinfoPlayer::ControllerHolder() points at one. The vtable
// tells them apart: a real holder's is the one at input::Manager +4 (docs/8-player/29).
class ControllerHolder : public GuestObject {
public:
    using GuestObject::GuestObject;
    GuestRef<uint32_t> Vtable() const noexcept { return Field<uint32_t>(0x0); }
    // This frame's input and the last frame's (ControllerHolder::Update USA 0x8051CD24 moves one to the other).
    RaceInputState CurrentInput() const noexcept { return RaceInputState(Embedded(0x28)); }
    RaceInputState PreviousInput() const noexcept { return RaceInputState(Embedded(0x40)); }
    // u8 the trick press the kart reads this frame: holder +58 = CurrentInput().Trick(), 1 up 2 down 3 left
    // 4 right, for one update after a D-pad direction is newly pressed (docs/8-player/43, checked in game).
    GuestRef<uint8_t> TrickPress() const noexcept { return CurrentInput().Trick(); }
};

// Input::RealControllerHolder, 236 bytes (eight_view_mode.cpp kRealHolderSize; ctor USA 0x8051DC48).
class RealControllerHolder : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kSize = 236;
    // Input::Controller* SectionPad reads the controller id from (boot_race.cpp kHolderController).
    GuestRef<uint32_t> Controller() const noexcept { return Field<uint32_t>(0x8); }
    // u16 drift type: 1 automatic, 0 manual (RealControllerHolder::SetDriftType USA 0x8051CAB8 writes it and
    // passes it on to the controller; eight_view_picks.cpp kHolderDrift). Set it through that function.
    static constexpr uint16_t kDriftAutomatic = 1, kDriftManual = 0;
    GuestRef<uint16_t> DriftType() const noexcept { return Field<uint16_t>(192); }
};

class Manager : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kRealHolders = 4;
    static constexpr uint32_t kAiHolderSize = 384;
    static constexpr uint32_t kWiiControllerSize = 2336;

    // Global Input::Manager* at PAL 0x809BD70C (eight_view_mode.cpp AiHolderFor, boot_race.cpp).
    static uint32_t InstanceAddress() { return MKW_ADDR(kInputManagerInstance); }
    static Manager Get() { return FromGlobalPointer<Manager>(InstanceAddress()); }

    // RealControllerHolder[4] at +4, one per channel 0-3.
    RealControllerHolder RealHolder(uint32_t channel) const noexcept {
        CheckIndex(channel, kRealHolders, "input::Manager::RealHolder");
        return RealControllerHolder(Embedded(4 + channel * RealControllerHolder::kSize));
    }
    // AIControllerHolder[12] at +948, one per racer (docs/8-player/08; eight_view_mode.cpp
    // AiHolderFor; 09-audit C "keep it as a named helper").
    uint32_t AiHolder(uint32_t racer) const noexcept {
        CheckIndex(racer, kRacerCount, "input::Manager::AiHolder");
        return Embedded(948 + racer * kAiHolderSize);
    }
    // Wii controllers at +5920, 2336 bytes each (docs/8-player/08).
    uint32_t WiiController(uint32_t index) const noexcept {
        CheckIndex(index, kRealHolders, "input::Manager::WiiController");
        return Embedded(5920 + index * kWiiControllerSize);
    }
    // GCNController[4] at +15264 = 0x3BA0 (docs/8-player/08; boot_race.cpp kGcnControllers).
    GcnController GameCubeController(uint32_t channel) const noexcept {
        CheckIndex(channel, kRealHolders, "input::Manager::GameCubeController");
        return GcnController(Embedded(15264 + channel * GcnController::kSize));
    }
    // PADStatus[4] at +16672 (docs/8-player/08).
    PadStatus Status(uint32_t channel) const noexcept {
        CheckIndex(channel, kRealHolders, "input::Manager::Status");
        return PadStatus(Embedded(16672 + channel * PadStatus::kSize));
    }
    // Flag byte passed to each holder's update (eight_view_mode.cpp "the manager's flag byte +0x4154").
    GuestRef<uint8_t> UpdateFlag() const noexcept { return Field<uint8_t>(0x4154); }
};

} // namespace input

// ---------------------------------------------------------------------------------------------
// Items (Item::Manager global at PAL 0x809C3618; docs/8-player/08 "Item pop-in on screens 5-8")
// ---------------------------------------------------------------------------------------------
namespace item {

// Item ids (inventory) as the TV director uses them (docs/8-player/22, item moments; MKW_EXP_GIVE tests).
enum ItemId : uint32_t {
    kRedShell = 1,
    kBobOmb = 6,
    kBlueShellItem = 7,
    kLightning = 8,
    kStar = 9,
    kMegaMushroom = 11,
    kBlooper = 12,
    kPow = 13,
    kBulletBill = 15,
    kTripleRedShells = 17,
};
// ObjHolder indexes (one per item object kind): 1 red shell, 5 blue shell (TV director, MKW_EXP_GIVE=7).
constexpr uint32_t kHolderRedShell = 1;
constexpr uint32_t kHolderBlueShell = 5;

// An item object: its ClipInfo* at +164, its position also at +0x44 (TV director's blue shell).
class Object : public GuestObject {
public:
    using GuestObject::GuestObject;
    ClipInfo Clip() const { return ClipInfo(PointerAt(164)); }
    // Vec3 address of the live position: the ClipInfo's, else the object's own +0x44.
    uint32_t PositionAddress() const {
        const uint32_t viaClip = Clip().PositionPointer();
        return viaClip != 0 ? viaClip : Embedded(0x44);
    }
    // The racer a red or blue shell is homing on, -1 for none (yet). Both keep a pointer to their target at +0x280
    // and the racer id is that object's byte +0x18; the blue shell's counts only while its byte +0x2A8 is set
    // (the game's own GetTargetedPlayerId, USA 0x807A0BEC red / 0x807A3C08 blue, which answer 12 for none;
    // read from the translated code, docs/8-player shell-camera-hooks). Only for those two kinds of object.
    int32_t ShellTarget(bool blue) const {
        const uint32_t target = PointerAt(0x280);
        if (target == 0 || (blue && Field<uint8_t>(0x2A8).Get() == 0)) {
            return -1;
        }
        const uint8_t racer = Memory::Read8(target + 0x18);
        return racer < 12 ? static_cast<int32_t>(racer) : -1;
    }
};

// ObjHolder, 36 bytes: +4 Object*[], +16 count, +20 how many are out (TV director's blue shell).
class ObjHolder : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kSize = 36;
    uint32_t ObjectsArray() const { return PointerAt(4); }
    GuestRef<uint32_t> Count() const noexcept { return Field<uint32_t>(16); }
    GuestRef<uint32_t> OutCount() const noexcept { return Field<uint32_t>(20); }
    Object Get(uint32_t index) const {
        const uint32_t array = ObjectsArray();
        if (array == 0) {
            return Object();
        }
        const uint32_t p = Memory::Read32(array + index * 4);
        return Object(IsGuestPointer(p) ? p : 0);
    }
};

// Item::Player, 0x248 bytes each, one per racer (array at Manager +0x14). The inventory is at +0x88: +4 the item
// id, +8 the count (MKW_EXP_GIVE writes them; the TV director reads them for threats and item moments).
class Player : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kSize = 0x248;
    GuestRef<uint32_t> ItemId() const noexcept { return Field<uint32_t>(0x88 + 4); }
    GuestRef<uint32_t> ItemCount() const noexcept { return Field<uint32_t>(0x88 + 8); }
};

// POW and Blooper managers (eight_view/items.part.h). Both are made by a CreateInstance that sizes
// its per-screen arrays from the race's screen count; the 8-view code grows their allocations.
//
// Item::PowMgr, 40 bytes: +0 timer, +4 screen count, +8 user, +0x18 one PowScreen* per screen
// (PowMgr::CreateInstance USA 0x807D9614).
class PowScreen : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kNoRacer = 12; // Racer() once the block is hidden (UpdateModel, Init)
    // ModelDirector* of the falling POW block.
    uint32_t Model() const { return PointerAt(0); }
    // u32 racer the block was shown for (PowMgr::AnimateModel), kNoRacer when hidden.
    GuestRef<uint32_t> Racer() const noexcept { return Field<uint32_t>(8); }
};
class PowMgr : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kSize = 40;
    static constexpr uint32_t kScreensOffset = 0x18;
    GuestRef<uint32_t> ScreenCount() const noexcept { return Field<uint32_t>(4); }
    GuestRef<uint32_t> ScreenPointer(uint32_t screen) const noexcept {
        return Field<uint32_t>(kScreensOffset + screen * 4);
    }
};

// Item::GessoMgr (Bloopers), 84 bytes: +0 screen count, +4 user, +8 active, +0x44 one GessoScreen*
// per screen (GessoMgr::CreateInstance USA 0x807D5CC4).
class GessoScreen : public GuestObject {
public:
    using GuestObject::GuestObject;
    enum State : uint32_t { kStarting = 0, kFlying = 1, kIdle = 3 };
    static constexpr uint16_t kNoRacer = 12;
    GuestRef<uint32_t> StateWord() const noexcept { return Field<uint32_t>(0); }
    // ModelDirector* of the squid.
    uint32_t Model() const { return PointerAt(4); }
    // u16 racer it flies for, kNoRacer when none.
    GuestRef<uint16_t> Racer() const noexcept { return Field<uint16_t>(0xE); }
};
class GessoMgr : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kSize = 84;
    static constexpr uint32_t kScreensOffset = 0x44;
    GuestRef<uint32_t> ScreenCount() const noexcept { return Field<uint32_t>(0); }
    GuestRef<uint32_t> ScreenPointer(uint32_t screen) const noexcept {
        return Field<uint32_t>(kScreensOffset + screen * 4);
    }
};

class Manager : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kHolderCount = 15;
    static uint32_t InstanceAddress() { return MKW_ADDR(kItemManagerInstance); }
    static Manager Get() { return FromGlobalPointer<Manager>(InstanceAddress()); }
    // ObjHolder[15] at +72.
    ObjHolder Holder(uint32_t index) const noexcept {
        CheckIndex(index, kHolderCount, "item::Manager::Holder");
        return ObjHolder(Embedded(72 + index * ObjHolder::kSize));
    }
    // Item::Player[12] at the pointer +0x14.
    Player PlayerFor(uint32_t racer) const {
        CheckIndex(racer, kRacerCount, "item::Manager::PlayerFor");
        const uint32_t array = PointerAt(0x14);
        return Player(array != 0 ? array + racer * Player::kSize : 0);
    }
};

} // namespace item

// ---------------------------------------------------------------------------------------------
// OS threads (runtime/src/hle/os/os_thread.cpp keeps the SDK's list) and the game's Random class
// (docs/8-player/29: race rewind and deterministic seeds)
// ---------------------------------------------------------------------------------------------
namespace os {

// OSThread: the runtime's OSCreateThread writes stack top/end at +0x304/+0x308 and links the list at
// +0x2FC (next) / +0x300 (prev); the list head is at 0x800000DC (os_internal.h kThreadListHeadAddr).
class Thread : public GuestObject {
public:
    using GuestObject::GuestObject;
    static constexpr uint32_t kSize = 0x318;
    static Thread First() { return FromGlobalPointer<Thread>(MKW_ADDR(kOsThreadListHead)); }
    Thread Next() const { return Thread(PointerAt(0x2FC)); }
    GuestRef<uint32_t> StackTop() const noexcept { return Field<uint32_t>(0x304); }
    GuestRef<uint32_t> StackEnd() const noexcept { return Field<uint32_t>(0x308); }
};

} // namespace os

// Random: a 64-bit state at +8 and the seed it started from at +16 (Random::__ct PAL 0x80555464 and
// Random::Reset PAL 0x805554D0 write both from the time base; race_determinism.cpp replaces that).
class Random : public GuestObject {
public:
    using GuestObject::GuestObject;
    GuestRef<uint32_t> StateHigh() const noexcept { return Field<uint32_t>(8); }
    GuestRef<uint32_t> StateLow() const noexcept { return Field<uint32_t>(12); }
    GuestRef<uint32_t> SeedHigh() const noexcept { return Field<uint32_t>(16); }
    GuestRef<uint32_t> SeedLow() const noexcept { return Field<uint32_t>(20); }
};

} // namespace mkw
