// Players 5-8's controllers: presence, A presses and SectionPad slot 4, shared by the 8-player menus
// (eight_view_menu.cpp, eight_view_picks.cpp) and races (eight_view_mode.cpp). See eight_view_pads.h.

#include "eight_view_pads.h"

#include "guest_abi/guest_region.h"
#include "memory.h"
#include "mkw/guest_types.h"
#include "runtime_log.h"

#include <SDL3/SDL_gamepad.h>
#include <aurora/pad_cache.h>
#include <dolphin/pad.h>

#include <algorithm>
#include <array>
#include <unordered_map>

extern "C" bool PAD_HLE_ExtraStatus(uint32_t extra, PADStatus* status); // input/pad.cpp
extern "C" bool PAD_HLE_ControllerAHeld(uint32_t index);                // input/pad.cpp
extern "C" bool PAD_HLE_TestPadsActive();                               // input/pad.cpp

namespace EightViewPads {
namespace {
constexpr uint32_t kGcnTypeId = 0x24; // SectionPad::CalculateID's code for a GameCube controller
constexpr uint32_t kMaxControllers = 16;

std::array<uint32_t, kExtraLocals> g_missing = [] {
    std::array<uint32_t, kExtraLocals> a{};
    a.fill(kMissingReads);
    return a;
}();
std::array<bool, kMaxControllers> g_pressedA{};
std::unordered_map<uint64_t, bool> g_aHeld; // by controller key (SDL instance; test pad index)

struct Slot {
    SlotUser user = SlotUser::None;
    int32_t pad = -1;
    uint32_t sectionPad = 0;
    std::array<uint32_t, 4> saved{};
};
Slot g_slot;

uint32_t SlotAddress(uint32_t sectionPad) {
    return sectionPad + kSectionPadSlots + kBorrowedSlot * 16;
}

uint64_t ControllerKey(uint32_t index) {
    if (PAD_HLE_TestPadsActive()) {
        return 0x100000000ull | index;
    }
    SDL_Gamepad* gamepad = PADGetSDLGamepadForIndex(index);
    return gamepad != nullptr ? static_cast<uint64_t>(aurora_GetGamepadID(gamepad)) : 0;
}
} // namespace

void Tick() {
    for (uint32_t extra = 0; extra < kExtraLocals; ++extra) {
        PADStatus status{};
        const bool there = PAD_HLE_ExtraStatus(extra, &status) && status.err == PAD_ERR_NONE;
        if (there) {
            g_missing[extra] = 0;
        } else if (g_missing[extra] < kMissingReads) {
            ++g_missing[extra];
        }
    }
    const uint32_t count = PAD_HLE_TestPadsActive() ? PAD_MAX_CONTROLLERS : std::min<uint32_t>(PADCount(), kMaxControllers);
    // Rebuilt from the controllers present now, so reconnects (new SDL instance ids) don't pile up (audit B5);
    // the scratch map is kept so this doesn't allocate every update.
    static std::unordered_map<uint64_t, bool> held;
    held.clear();
    for (uint32_t c = 0; c < kMaxControllers; ++c) {
        g_pressedA[c] = false;
        if (c >= count) {
            continue;
        }
        const uint64_t key = ControllerKey(c);
        if (key == 0) {
            continue;
        }
        const bool a = PAD_HLE_ControllerAHeld(c);
        const auto was = g_aHeld.find(key);
        // A controller seen for the first time with A down (just connected, or the reshuffle of a
        // hot-plug) isn't a press: only A going down while it was being watched.
        g_pressedA[c] = a && was != g_aHeld.end() && !was->second;
        held[key] = a;
    }
    g_aHeld.swap(held);
}

bool Present(uint32_t extra) {
    return extra < kExtraLocals && g_missing[extra] < kMissingReads;
}

bool PressedA(uint32_t controllerIndex) {
    return controllerIndex < kMaxControllers && g_pressedA[controllerIndex];
}

uint32_t ControllerId(uint32_t extra) {
    return ((1u + extra) << 8) | kGcnTypeId;
}

uint32_t TopPage() {
    const uint32_t sectionMgr = Memory::Read32(MKW_GADDR(809C1E38));
    const uint32_t section = mkw::IsGuestPointer(sectionMgr) ? Memory::Read32(sectionMgr) : 0;
    if (!mkw::IsGuestPointer(section)) {
        return 0;
    }
    const uint32_t depth = Memory::Read32(section + 892);
    return depth >= 1 && depth <= 10 ? Memory::Read32(section + 852 + (depth - 1) * 4) : 0;
}

bool BorrowSlot(SlotUser user, uint32_t extra, uint32_t sectionPad) {
    if (user == SlotUser::None || extra >= kExtraLocals || !mkw::IsGuestPointer(sectionPad)) {
        return false;
    }
    if (g_slot.user != SlotUser::None && g_slot.user != user) {
        return false;
    }
    if (g_slot.user != SlotUser::None && g_slot.sectionPad != sectionPad) {
        ReturnSlot(g_slot.user, "another SectionPad");
    }
    if (g_slot.user == SlotUser::None) {
        if ((Memory::Read32(sectionPad + kSectionPadMask) & (1u << kBorrowedSlot)) != 0) {
            static bool s_logged = false;
            if (!s_logged) {
                s_logged = true;
                RT_LOGF("eight-view", "pads: SectionPad slot %u is in use; not lent%c", kBorrowedSlot, 10);
            }
            return false;
        }
        const uint32_t slot = SlotAddress(sectionPad);
        for (uint32_t k = 0; k < 4; ++k) {
            g_slot.saved[k] = Memory::Read32(slot + k * 4);
        }
        g_slot.sectionPad = sectionPad;
        g_slot.user = user;
    }
    if (g_slot.pad != static_cast<int32_t>(extra)) {
        g_slot.pad = static_cast<int32_t>(extra);
        RT_LOGF("eight-view", "pads: player %u's pad takes SectionPad slot %u (%s)%c", 5 + extra, kBorrowedSlot,
                user == SlotUser::Race ? "race" : "menus", 10);
    }
    return true;
}

void WriteSlot(uint32_t sectionPad, uint32_t holder, bool present) {
    if (g_slot.user == SlotUser::None || g_slot.pad < 0 || sectionPad != g_slot.sectionPad ||
        !mkw::IsGuestPointer(sectionPad)) {
        return;
    }
    const uint32_t slot = SlotAddress(sectionPad);
    const uint32_t id = ControllerId(static_cast<uint32_t>(g_slot.pad));
    Memory::Write32(slot + 0, id);
    Memory::Write32(slot + 4, present ? id : 0u);
    Memory::Write32(slot + 8, 0);
    Memory::Write32(slot + 12, holder);
    Memory::Write32(sectionPad + kSectionPadMask, Memory::Read32(sectionPad + kSectionPadMask) | (1u << kBorrowedSlot));
}

void ReturnSlot(SlotUser user, const char* why) {
    if (g_slot.user == SlotUser::None || (user != SlotUser::None && user != g_slot.user)) {
        return;
    }
    if (mkw::IsGuestPointer(g_slot.sectionPad)) {
        const uint32_t slot = SlotAddress(g_slot.sectionPad);
        for (uint32_t k = 0; k < 4; ++k) {
            Memory::Write32(slot + k * 4, g_slot.saved[k]);
        }
    }
    RT_LOGF("eight-view", "pads: player %d's pad lets go of SectionPad slot %u (%s)%c", 5 + g_slot.pad, kBorrowedSlot, why,
            10);
    g_slot = {};
}

int32_t SlotPad() {
    return g_slot.pad;
}

SlotUser SlotOwner() {
    return g_slot.user;
}

void SectionReset() {
    ReturnSlot(SlotUser::None, "section exit");
    g_missing.fill(kMissingReads); // every extra player (5-12), not only the first four
    // (A presses: the tracker keeps watching; a held A across the change isn't a new press.)
}

} // namespace EightViewPads
