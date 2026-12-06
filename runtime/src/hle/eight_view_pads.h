#pragma once

#include "eight_view_counts.h" // kNativeLocals, kExtraLocals, ... (for every 8-view source)

// Players 5-8's controllers in the 8-player menus and races: one place for what the menus, the
// connect screen and the race all need to agree on (rendering session's controller review, Dec 5,
// 2026: three "pad present" rules, three A-press trackers keyed by a reshuffling index, two owners of
// SectionPad slot 4, no single reset).
//
// - Present(extra): whether player 5+extra's controller is there, with one debounce: gone only after
//   kMissingReads input updates in a row without it (a Bluetooth pad's one-read blip isn't a drop),
//   back at once.
// - PressedA(index): whether controller <index> (aurora's controller order) pressed A this update,
//   tracked by the controller's SDL instance, so a hot-plug that reshuffles indexes isn't a press.
// - SectionPad slot 4 (the menus' extra controller slot, unused in a local race or a multiplayer
//   menu): lent to one pad 5-8 at a time, by the race (reconnect screen, pause menu) or the menus
//   (reconnect screen), and put back by the same code.
// - SectionReset(): everything above starts over at each section change (SectionMgr::ExitSection).
//
// Tick() runs once per Input::Manager::Update, after the pads were read, before any user.

#include <cstdint>

namespace EightViewPads {

constexpr uint32_t kBorrowedSlot = 4;        // SectionPad slot lent to a pad 5-8
constexpr uint32_t kSectionPadSlots = 4;     // SectionPad +4: 5 slots of 16 bytes {id, new id, status, holder}
constexpr uint32_t kSectionPadMask = 0x58;   // SectionPad: mask of the slots in use
constexpr uint32_t kMissingReads = 6;        // input updates in a row without a pad before it counts as gone

void Tick();
bool Present(uint32_t extra);
bool PressedA(uint32_t controllerIndex);

// The id slot 4 carries for pad 5-8 (extra 0-3): a GameCube controller's id ((channel + 1) << 8 | 0x24,
// SectionPad::CalculateID) for channel 0-3. The reconnect icon is drawn from it: message 9502's escape
// 0x14 takes the slot's colour set (slot 4: the white set) and, from the id, the bar for that type and
// channel; the white GameCube bars 1-4 hold players 5-8's grids (MakeIndicatorGrids).
uint32_t ControllerId(uint32_t extra);

// The section's top page (SectionMgr +0 -> Section: +852 page stack, +892 its depth), or 0.
uint32_t TopPage();

enum class SlotUser : uint8_t { None, Race, Menu };
// Lends slot 4 of sectionPad to pad extra for user: false when another user has it, or when the game
// uses the slot itself (its mask bit set and not lent). The slot is saved the first time.
bool BorrowSlot(SlotUser user, uint32_t extra, uint32_t sectionPad);
// Writes the lent slot as its pad's (after each SectionPad::Update): id, new id only while present,
// status 0, holder; and its mask bit.
void WriteSlot(uint32_t sectionPad, uint32_t holder, bool present);
// Puts slot 4 back as it was, if user (or anyone, with SlotUser::None) has it.
void ReturnSlot(SlotUser user, const char* why);
int32_t SlotPad();      // the pad 5-8 (0-3) holding slot 4, or -1
SlotUser SlotOwner();

void SectionReset();

} // namespace EightViewPads
