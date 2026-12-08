// Frame captures for visual checks (docs/8-player/31-visual-check.md, Launcher/Visual-Check.ps1).
//
// MKW_CAPTURE_STEPS=600,1200,...  race logic steps (RaceScene::OnCalc calls since the game started, so
//                                 the first race's; 60 per second) after which the drawn frame is saved.
// MKW_CAPTURE_DIR=path             where the BMPs go (default: "captures" in the working directory);
//                                 files are named step-000600.bmp and so on.
// With MKW_RACE_DETERMINISTIC=1 and MKW_FRAMERATE=60, a race plays the same way every run and each
// step is drawn in exactly one frame, so the same step shows the same picture in every build that
// draws the same. Off (no cost beyond one check per step and per frame) without MKW_CAPTURE_STEPS.

#include "runtime_log.h"
#include "env_switches.h"

#include <aurora/aurora.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace {
struct CaptureState {
    std::vector<uint32_t> steps; // ascending, not yet captured
    std::string dir;
    uint32_t raceSteps = 0;
    uint32_t due = 0; // a step reached whose frame hasn't been captured yet (0: none)
};

CaptureState* State() {
    static CaptureState* s_state = []() -> CaptureState* {
        const char* text = EnvSwitches::Get("MKW_CAPTURE_STEPS");
        if (text == nullptr || *text == 0) {
            return nullptr;
        }
        auto* state = new CaptureState();
        for (const char* p = text; *p != 0;) {
            char* end = nullptr;
            const unsigned long value = std::strtoul(p, &end, 10);
            if (end == p) {
                ++p;
                continue;
            }
            if (value != 0) {
                state->steps.push_back(static_cast<uint32_t>(value));
            }
            p = end;
        }
        std::sort(state->steps.begin(), state->steps.end());
        state->steps.erase(std::unique(state->steps.begin(), state->steps.end()), state->steps.end());
        const char* dir = EnvSwitches::Get("MKW_CAPTURE_DIR");
        state->dir = dir != nullptr && *dir != 0 ? dir : "captures";
        std::error_code ec;
        std::filesystem::create_directories(state->dir, ec);
        RT_LOGF("perf", "frame capture: %zu steps into %s\n", state->steps.size(), state->dir.c_str());
        return state;
    }();
    return s_state;
}
} // namespace

// split_screen_experiment.cpp, after each RaceScene::OnCalc.
void FrameCaptureRaceStep() {
    CaptureState* state = State();
    if (state == nullptr) {
        return;
    }
    ++state->raceSteps;
    if (!state->steps.empty() && state->raceSteps >= state->steps.front()) {
        state->due = state->steps.front();
        state->steps.erase(state->steps.begin());
    }
}

namespace {
std::string g_namedCapture; // a FrameCaptureNamed request for the next frame
} // namespace

// A menu check's capture (no race steps there): the next drawn frame goes to MKW_CAPTURE_DIR (default
// "captures") as <name>.bmp. Callers gate it on their own test switch.
void FrameCaptureNamed(const char* name) {
    const char* dir = EnvSwitches::Get("MKW_CAPTURE_DIR");
    const std::filesystem::path base = dir != nullptr && *dir != 0 ? dir : "captures";
    std::error_code ec;
    std::filesystem::create_directories(base, ec);
    g_namedCapture = (base / (std::string(name) + ".bmp")).string();
    RT_LOGF("perf", "frame capture: %s%c", g_namedCapture.c_str(), 10);
}

// vi.cpp, right before the frame is ended.
void FrameCaptureBeforeEndFrame() {
    if (!g_namedCapture.empty()) {
        aurora_capture_next_frame(g_namedCapture.c_str());
        g_namedCapture.clear();
        return;
    }
    CaptureState* state = State();
    if (state == nullptr || state->due == 0) {
        return;
    }
    char name[32];
    std::snprintf(name, sizeof(name), "step-%06u.bmp", state->due);
    const std::string path = (std::filesystem::path(state->dir) / name).string();
    aurora_capture_next_frame(path.c_str());
    state->due = 0;
}
