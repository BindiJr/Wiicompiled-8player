// Controller connection health (doc 40, C1 steps 1-2).
//
// Per pad slot (all 12), every 10 s while measuring: how often the pad sends reports, the longest gap
// between two, lag spikes (over 25 ms) and near-disconnects (over 250 ms), from aurora's input thread
// (aurora_pad_health_*), plus what the game saw: how often the slot lost its pad and for how long. The
// same lines show in F10 > Controllers > "Controller connection". Measuring is off by default:
// MKW_PAD_HEALTH=1, or the F10 checkbox. Test pads (MKW_TEST_PADS) are virtual: they have no reports,
// only the game's side.
//
// MKW_PAD_WIRELESS_FRIENDLY=1 (or the F10 checkbox): aurora drops rumble writes that only repeat one
// still running and sends at most one per pad per 50 ms, so a Bluetooth link carries fewer output
// reports beside the pads' input. Player lights are already written once per change (aurora pad_cache).

#include "env_switches.h"
#include "hle/eight_view_counts.h"

#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_timer.h>
#include <aurora/pad_cache.h>
#include <dolphin/pad.h>

#include <array>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

extern "C" bool PAD_HLE_TestPadsActive(); // pad.cpp

namespace {

constexpr uint64_t kWindowMs = 10'000;

struct SlotSeen {
    bool everPresent = false;
    bool present = false;
    uint64_t absentSinceMs = 0;
    uint32_t drops = 0;     // present -> absent in the window
    uint64_t absentMs = 0;  // time without a pad in the window (after it first had one)
};

std::array<SlotSeen, PAD_MAX_CONTROLLERS> g_seen{};
uint64_t g_windowStartMs = 0;
std::mutex g_linesMutex;
std::vector<std::string> g_lines;

bool SwitchOn(const char* name) {
    const char* v = EnvSwitches::Get(name);
    return v != nullptr && *v != '\0' && std::strcmp(v, "0") != 0;
}

SDL_Gamepad* SlotGamepad(uint32_t slot) {
    if (PAD_HLE_TestPadsActive()) {
        return nullptr;
    }
    const int32_t index = PADGetIndexForPort(slot);
    return index >= 0 ? PADGetSDLGamepadForIndex(static_cast<u32>(index)) : nullptr;
}

void Summarize(uint64_t nowMs) {
    std::vector<std::string> lines;
    const double windowS = static_cast<double>(nowMs - g_windowStartMs) / 1000.0;
    char buf[256];
    for (uint32_t slot = 0; slot < PAD_MAX_CONTROLLERS; ++slot) {
        SlotSeen& seen = g_seen[slot];
        if (!seen.everPresent) {
            continue;
        }
        if (!seen.present) {
            seen.absentMs += nowMs - seen.absentSinceMs;
            seen.absentSinceMs = nowMs;
        }
        SDL_Gamepad* pad = SlotGamepad(slot);
        const char* name = pad != nullptr ? aurora_GetGamepadName(pad) : nullptr;
        AuroraPadHealth h{};
        std::string reports;
        if (pad != nullptr && aurora_pad_health_take(aurora_GetGamepadID(pad), &h)) {
            std::snprintf(buf, sizeof(buf), "%.0f reports/s, avg %.1f ms, max %.1f ms, spikes %u, gaps %u",
                          windowS > 0.0 ? h.reports / windowS : 0.0, h.avgIntervalUs / 1000.0, h.maxIntervalUs / 1000.0,
                          h.spikes, h.gaps);
            reports = buf;
        } else {
            reports = pad != nullptr  ? "no reports yet"
                      : seen.present ? "virtual input, no controller (test pads, solo stand-ins)"
                                     : "no controller now";
        }
        std::snprintf(buf, sizeof(buf), "slot %u (%s): %s | drops %u, absent %.1f s", slot + 1,
                      name != nullptr && *name != '\0' ? name : "-", reports.c_str(),
                      seen.drops, static_cast<double>(seen.absentMs) / 1000.0);
        lines.push_back(buf);
        seen.drops = 0;
        seen.absentMs = 0;
    }
    if (aurora_pad_health_enabled()) {
        std::snprintf(buf, sizeof(buf), "input thread: longest pass %.1f ms", aurora_pad_health_take_loop_max_us() / 1000.0);
        lines.push_back(buf);
    }
    for (const std::string& line : lines) {
        std::fprintf(stderr, "[pad] health: %s\n", line.c_str());
    }
    std::lock_guard lock(g_linesMutex);
    g_lines = std::move(lines);
}

} // namespace

void PAD_HLE_SetWirelessFriendly(bool on);

// From PAD__Read_HLE once a frame, with every slot's status (pad.cpp).
void PAD_HLE_HealthOnRead(const PADStatus* statuses) {
    static bool s_started = false;
    if (!s_started) {
        s_started = true;
        if (SwitchOn("MKW_PAD_HEALTH")) {
            aurora_pad_health_enable(true);
            std::fprintf(stderr, "[pad] health: measuring every controller's reports (MKW_PAD_HEALTH)\n");
        }
        if (SwitchOn("MKW_PAD_WIRELESS_FRIENDLY")) {
            PAD_HLE_SetWirelessFriendly(true);
            std::fprintf(stderr, "[pad] wireless-friendly rumble on (MKW_PAD_WIRELESS_FRIENDLY)\n");
        }
    }
    if (!aurora_pad_health_enabled()) {
        return;
    }
    const uint64_t now = SDL_GetTicks();
    if (g_windowStartMs == 0) {
        g_windowStartMs = now;
    }
    for (uint32_t slot = 0; slot < PAD_MAX_CONTROLLERS; ++slot) {
        SlotSeen& seen = g_seen[slot];
        const bool present = statuses[slot].err != PAD_ERR_NO_CONTROLLER;
        if (present && !seen.present && seen.everPresent) {
            seen.absentMs += now - seen.absentSinceMs;
        } else if (!present && seen.present) {
            ++seen.drops;
            seen.absentSinceMs = now;
        }
        seen.everPresent |= present;
        seen.present = present;
    }
    if (now - g_windowStartMs >= kWindowMs) {
        Summarize(now);
        g_windowStartMs = now;
    }
}

// F10 > Controllers > "Controller connection": the last window's lines.
std::vector<std::string> PAD_HLE_HealthLines() {
    std::lock_guard lock(g_linesMutex);
    return g_lines;
}

void PAD_HLE_SetHealthMeasuring(bool on) {
    aurora_pad_health_enable(on);
}

bool PAD_HLE_HealthMeasuring() {
    return aurora_pad_health_enabled();
}

namespace {
bool g_wirelessFriendly = false;
}

void PAD_HLE_SetWirelessFriendly(bool on) {
    g_wirelessFriendly = on;
    aurora_pad_set_wireless_friendly(on);
}

bool PAD_HLE_WirelessFriendly() {
    return g_wirelessFriendly;
}
