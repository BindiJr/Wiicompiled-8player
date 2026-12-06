// GameCube trigger feel for pads without GameCube triggers (docs/8-player/41-controller-layout.md).
//
// The game turns the analog triggers into presses itself: Input::GCNController::UpdateImpl (USA
// 0x8051BD3C) sets the L bit when the analog L is 150/255 or more and the R bit when the analog R is,
// and R is the same race action as B (brake / reverse; hop and drift when it is pressed while A is
// held). aurora hands the game an Xbox-style trigger's travel 1:1 (0-255), so an RT pulled past 59%
// was a press of B, long before the trigger's end, and a trigger resting near 150 flickered between
// pressed and not (each new press while accelerating is another hop). On a GameCube pad the press is
// the click at the end of the travel.
//
// So for every pad that isn't a GameCube pad: the trigger's travel below the click reaches the game
// scaled under 150 (still analog, never a press), and the click (aurora's activation zone, 95% of the
// travel, which also sets the digital L / R bit) reaches it as a full 255. GameCube pads (adapter, NSO
// GameCube controller) and ports without an SDL pad (keyboard, adapter) are left alone.
// MKW_TRIGGER_CLICK=0 turns it off for a run (to compare).
//
// Testing (Launcher/Test-TriggerStop.ps1): MKW_TEST_HOLD="<from>-<to>:<pad>:<what>[;...]" holds buttons
// or sets a trigger on port (player) 1-8 for PAD reads from..to (with MKW_TEST_PADS). <what>: A, B, X,
// Z or START (joined by +), or R=<v0>[..<v1>] / L=... (the SDL trigger level 0-255, ramping from v0 to
// v1; at 242 or more the digital bit is set too, as aurora's activation zone does). MKW_TEST_TRIGGER_LOG=1
// logs port 1's status as the game gets it and racer 0's race progress every 30 reads.

#include "../mkw/guest_types.h"
#include "env_switches.h"
#include "memory.h"

#include <SDL3/SDL_gamepad.h>
#include <aurora/pad_cache.h>
#include <dolphin/pad.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" bool PAD_HLE_TestPadsActive();       // pad.cpp

// A GameCube pad: its triggers are GameCube triggers, and aurora's own mapping for it is its real
// layout (settings_overlay.cpp keeps it). The Wii U / Switch GameCube adapter, the NSO GameCube
// controller (0x2073).
bool PAD_HLE_IsGameCubePad(SDL_Gamepad* gamepad) {
    if (gamepad == nullptr) {
        return false;
    }
    switch (aurora_GetGamepadType(gamepad)) {
    case SDL_GAMEPAD_TYPE_GAMECUBE:
        return true;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
        return aurora_GetGamepadProduct(gamepad) == 0x2073;
    default:
        return aurora_GetGamepadVendor(gamepad) == 0x057e && aurora_GetGamepadProduct(gamepad) == 0x0337;
    }
}

namespace {

constexpr uint8_t kGamePress = 150;  // the game's own threshold (GCNController::UpdateImpl)
constexpr uint8_t kTestClick = 242;  // aurora's default activation zone, 31150 / 32767 of the travel

bool ClickFeelOn() {
    static const bool on = [] {
        const char* v = EnvSwitches::Get("MKW_TRIGGER_CLICK");
        const bool enabled = v == nullptr || std::strcmp(v, "0") != 0;
        std::fprintf(stderr, "[pad] trigger feel: %s\n",
                     enabled ? "press at the click (GameCube)" : "off (MKW_TRIGGER_CLICK=0, analog 150+ presses)");
        return enabled;
    }();
    return on;
}

uint8_t ShapeTrigger(uint8_t value, bool clicked) {
    if (clicked) {
        return 255;
    }
    return static_cast<uint8_t>(static_cast<uint32_t>(value) * (kGamePress - 1) / 255u);
}

struct Hold {
    uint32_t from = 0, to = 0, pad = 0;
    uint16_t buttons = 0;
    int trigger = 0; // 0 none, 1 L, 2 R
    int v0 = 0, v1 = 0;
};

const std::vector<Hold>& Holds() {
    static const std::vector<Hold> s_holds = [] {
        std::vector<Hold> holds;
        const char* text = EnvSwitches::Get("MKW_TEST_HOLD");
        std::string all = text != nullptr ? text : "";
        size_t start = 0;
        while (start < all.size()) {
            size_t end = all.find(';', start);
            if (end == std::string::npos) {
                end = all.size();
            }
            const std::string item = all.substr(start, end - start);
            start = end + 1;
            Hold h;
            char what[64] = {};
            if (std::sscanf(item.c_str(), "%u-%u:%u:%63s", &h.from, &h.to, &h.pad, what) != 4 || h.pad < 1 ||
                h.pad > 8) {
                continue;
            }
            const std::string w = what;
            if (w.size() > 2 && (w[0] == 'R' || w[0] == 'L') && w[1] == '=') {
                h.trigger = w[0] == 'L' ? 1 : 2;
                const size_t dots = w.find("..");
                h.v0 = std::atoi(w.c_str() + 2);
                h.v1 = dots == std::string::npos ? h.v0 : std::atoi(w.c_str() + dots + 2);
            } else {
                size_t p = 0;
                while (p < w.size()) {
                    size_t q = w.find('+', p);
                    if (q == std::string::npos) {
                        q = w.size();
                    }
                    const std::string b = w.substr(p, q - p);
                    h.buttons |= b == "A" ? PAD_BUTTON_A : b == "B" ? PAD_BUTTON_B : b == "X" ? PAD_BUTTON_X
                               : b == "Z" ? PAD_TRIGGER_Z : b == "START" ? PAD_BUTTON_START : 0;
                    p = q + 1;
                }
            }
            holds.push_back(h);
        }
        return holds;
    }();
    return s_holds;
}

void ApplyTestHolds(PADStatus* statuses, uint32_t reads) {
    for (const Hold& h : Holds()) {
        if (reads < h.from || reads > h.to) {
            continue;
        }
        {
            PADStatus& s = statuses[h.pad - 1];
            if (s.err != PAD_ERR_NONE) {
                continue;
            }
            s.button |= h.buttons;
            if (h.trigger != 0) {
                const double t = h.to > h.from ? static_cast<double>(reads - h.from) / (h.to - h.from) : 0.0;
                const int v = std::clamp(static_cast<int>(h.v0 + (h.v1 - h.v0) * t + 0.5), 0, 255);
                const uint16_t bit = h.trigger == 1 ? PAD_TRIGGER_L : PAD_TRIGGER_R;
                (h.trigger == 1 ? s.triggerLeft : s.triggerRight) = static_cast<uint8_t>(v);
                if (v >= kTestClick) {
                    s.button |= bit;
                }
            }
        }
    }
}

void LogPort1(const PADStatus& s, uint32_t reads) {
    float completion = -1.0f;
    uint32_t stage = 0;
    try {
        const mkw::Raceinfo raceinfo = mkw::Raceinfo::Get();
        if (raceinfo.Valid() && raceinfo.PlayersArray() != 0) {
            stage = raceinfo.RaceStage().Get();
            const mkw::RaceinfoPlayer player = raceinfo.Player(0);
            if (player.Valid()) {
                completion = player.Completion().Get();
            }
        }
    } catch (const Memory::AccessViolation&) {
    }
    // What GCNController::UpdateImpl makes of it: A accelerate, B or R (bit, or analog 150+) brake/drift.
    const bool r = (s.button & PAD_TRIGGER_R) != 0 || s.triggerRight >= kGamePress;
    const bool brake = (s.button & PAD_BUTTON_B) != 0 || r;
    std::fprintf(stderr, "[trigger] read %u stage %u completion %.5f | buttons %04x trigR %u -> game: accel %d brake/drift %d (R %d)\n",
                 reads, stage, completion, s.button, s.triggerRight, (s.button & PAD_BUTTON_A) != 0 ? 1 : 0,
                 brake ? 1 : 0, r ? 1 : 0);
}

} // namespace

// After every source has filled the 8 statuses (pad.cpp PAD__Read_HLE).
void PAD_HLE_TriggerFeel(PADStatus* statuses) {
    static std::atomic<uint32_t> s_reads{0};
    const uint32_t reads = s_reads.fetch_add(1, std::memory_order_relaxed) + 1;
    const bool testPads = PAD_HLE_TestPadsActive();
    if (testPads) {
        ApplyTestHolds(statuses, reads);
    }
    if (ClickFeelOn()) {
        for (uint32_t port = 0; port < PAD_MAX_CONTROLLERS; ++port) {
            PADStatus& s = statuses[port];
            if (s.err != PAD_ERR_NONE) {
                continue;
            }
            if (!testPads) {
                const s32 index = PADGetIndexForPort(port);
                SDL_Gamepad* gamepad = index >= 0 ? PADGetSDLGamepadForIndex(static_cast<u32>(index)) : nullptr;
                if (gamepad == nullptr || PAD_HLE_IsGameCubePad(gamepad)) {
                    continue;
                }
            }
            s.triggerLeft = ShapeTrigger(s.triggerLeft, (s.button & PAD_TRIGGER_L) != 0);
            s.triggerRight = ShapeTrigger(s.triggerRight, (s.button & PAD_TRIGGER_R) != 0);
        }
    }
    static const bool s_log = EnvSwitches::Get("MKW_TEST_TRIGGER_LOG") != nullptr;
    if (s_log && reads % 30 == 0) {
        LogPort1(statuses[0], reads);
    }
}
