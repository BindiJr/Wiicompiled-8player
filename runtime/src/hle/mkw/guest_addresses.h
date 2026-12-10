#pragma once

// Named guest addresses (docs/8-player/40-backlog.md Q5): one table instead of raw 0x80...... values spread over
// runtime/src. Each constant is the PAL (RMCP01) address, as the rest of the runtime names them;
// MKW_ADDR(name) gives the address in the running region through guest_abi/guest_versions.inc (an address no
// region map covers fails to compile there, as MKW_GADDR does).
//
// What stays literal hex, on purpose:
// - Hook registrations, REGISTER_NATIVE_*(0x........, ...): the translator reads them as text
//   (Translator.Core GeneratedMarkers), and the hook's symbol name already carries the address.
// - Calls into the game, MKW_GUEST_FUNC/NEXT(........): Translator.Tests (GuestAddressTableTests) reads them as text
//   to check every one is a function entry in all three regions.
// - Comments that cite an address as evidence (often the USA one it was found at).
//
// Moved here file by file; the files done so far are listed in Q5. A name follows the game's (MAP.txt) or the
// community's name for the object; a global that holds a pointer is named for what it points to plus "Instance".
#include "guest_abi/guest_region.h"

#include <cstdint>

namespace mkw::addr {

// --- OS low memory (the same address in every region) --------------------------------------------------------------
inline constexpr uint32_t kOsLowMemory = 0x80000000;      // start of MEM1: OS low memory and globals
inline constexpr uint32_t kOsArenaLow = 0x80000030;       // u32 MEM1 arena low: the end of the program's static data
inline constexpr uint32_t kOsThreadListHead = 0x800000DC; // OSThread* first thread (os_internal.h kThreadListHeadAddr)
inline constexpr uint32_t kOsGlobalsEnd = 0x80004000;     // end of OS low memory and globals; static data follows

// --- Singletons: globals holding the object's pointer (sInstance) -------------------------------------------------------
inline constexpr uint32_t kInputManagerInstance = 0x809BD70C;     // Input::Manager*
inline constexpr uint32_t kRacedataInstance = 0x809BD728;         // Racedata*
inline constexpr uint32_t kRaceinfoInstance = 0x809BD730;         // Raceinfo*
inline constexpr uint32_t kSaveManagerInstance = 0x809BD748;      // RKSYS::SaveManager* (licenses, VS rules)
inline constexpr uint32_t kKartObjectManagerInstance = 0x809C18F8; // KartObjectManager*
inline constexpr uint32_t kRaceCameraMgrInstance = 0x809C19B8;    // RaceCameraMgr*
inline constexpr uint32_t kSectionMgrInstance = 0x809C1E38;       // SectionMgr*
inline constexpr uint32_t kItemManagerInstance = 0x809C3618;      // Item::ItemManager*
inline constexpr uint32_t kRacerVoiceTableInstance = 0x809C4740;  // the racers' voice table (+16364 + racer * 4)

// --- Objects at a fixed address ------------------------------------------------------------------------------------------
inline constexpr uint32_t kCameraList = 0x809C1868;      // the race camera list (count at +4)
inline constexpr uint32_t kGameScreenVtable = 0x808B4C20; // GameScreen vtable; the race screen count is 0x30 below it

// --- Game functions used as values (not called) --------------------------------------------------------------------------
// deterministic_clock.cpp: each salts the clock of the function it stands for with its PAL address.
inline constexpr uint32_t kMiiHeadsModelInit = 0x807DC048;  // MiiHeadsModel::Init
inline constexpr uint32_t kRflMiddleDbRandom0 = 0x800C99B0; // RFL middle-DB random (unnamed in MAP.txt)
inline constexpr uint32_t kRflMiddleDbRandom1 = 0x800C9B00;
inline constexpr uint32_t kRflMiddleDbRandom2 = 0x800CA520;
inline constexpr uint32_t kRflMiddleDbRandom3 = 0x800CA660;

} // namespace mkw::addr

// The running region's address for a name in mkw::addr.
#define MKW_ADDR(name) (::GuestRegion::Address<::mkw::addr::name>())
