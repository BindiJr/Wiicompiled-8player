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

#include "runtime_config.h"

#include <aurora/aurora.h>

#include <SDL3/SDL_keyboard.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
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

namespace {
// A burst (FrameCaptureBurst): every `every`-th race step for `left` more steps, named <tag>-step-NNNNNN.bmp.
struct Burst {
    std::string tag;
    uint32_t left = 0, every = 1, steps = 0, due = 0;
} g_burst;
uint32_t g_raceStepsAll = 0; // race steps since the game started, with or without MKW_CAPTURE_STEPS
} // namespace

// An event-triggered capture (B37: the frames after a POW goes off): when MKW_CAPTURE_DIR is set, every `every`-th
// race step of the next `steps` is saved as <tag>-step-NNNNNN.bmp. A new burst replaces a running one.
void FrameCaptureBurst(const char* tag, uint32_t steps, uint32_t every) {
    const char* dir = EnvSwitches::Get("MKW_CAPTURE_DIR");
    if (dir == nullptr || *dir == 0 || steps == 0) {
        return;
    }
    g_burst = Burst{tag, steps, every != 0 ? every : 1u, 0, 0};
    RT_LOGF("perf", "frame capture: burst '%s' from race step %u, every %u step(s) for %u%c", tag, g_raceStepsAll + 1,
            g_burst.every, steps, 10);
}

// split_screen_experiment.cpp, after each RaceScene::OnCalc.
void FrameCaptureRaceStep() {
    ++g_raceStepsAll;
    if (g_burst.left > 0) {
        --g_burst.left;
        if (g_burst.steps++ % g_burst.every == 0) {
            g_burst.due = g_raceStepsAll;
        }
    }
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

// F12: the frame on screen goes to "Screenshots" in the game's data folder (next to Logs) as
// shot-YYYYMMDD-HHMMSS.bmp, at the size the game draws at. For showing a problem to whoever is working on it: press
// F12, say "screenshot". Read here on its press, so no other file needs a key handler.
namespace {
void ScreenshotKey() {
    static bool s_down = false;
    int keys = 0;
    const bool* state = SDL_GetKeyboardState(&keys);
    const bool down = state != nullptr && keys > SDL_SCANCODE_F12 && state[SDL_SCANCODE_F12];
    if (down && !s_down) {
        const std::filesystem::path base = RuntimeConfigFile::ApplicationDataDirectory() / "Screenshots";
        std::error_code ec;
        std::filesystem::create_directories(base, ec);
        const std::time_t now = std::time(nullptr);
        std::tm local{};
#if defined(_WIN32)
        localtime_s(&local, &now);
#else
        localtime_r(&now, &local);
#endif
        char name[64];
        std::strftime(name, sizeof(name), "shot-%Y%m%d-%H%M%S.bmp", &local);
        const std::string path = (base / name).string();
        aurora_capture_next_frame(path.c_str());
        RT_LOGF("perf", "screenshot (F12): %s%c", path.c_str(), 10);
    }
    s_down = down;
}
} // namespace

// vi.cpp, right before the frame is ended.
void FrameCaptureBeforeEndFrame() {
    ScreenshotKey();
    if (!g_namedCapture.empty()) {
        aurora_capture_next_frame(g_namedCapture.c_str());
        g_namedCapture.clear();
        return;
    }
    // MKW_CAPTURE_FRAMES=900,960,... (testing, for menus, where no race steps run): the frames with those
    // numbers (drawn frames since the game started) go to MKW_CAPTURE_DIR as frame-000900.bmp and so on.
    static const std::vector<uint32_t> s_frames = [] {
        std::vector<uint32_t> frames;
        const char* text = EnvSwitches::Get("MKW_CAPTURE_FRAMES");
        for (const char* p = text; p != nullptr && *p != 0;) {
            char* end = nullptr;
            const unsigned long value = std::strtoul(p, &end, 10);
            if (end == p) {
                ++p;
                continue;
            }
            frames.push_back(static_cast<uint32_t>(value));
            p = end;
        }
        std::sort(frames.begin(), frames.end());
        return frames;
    }();
    static uint32_t s_frame = 0;
    ++s_frame;
    if (!s_frames.empty() && std::binary_search(s_frames.begin(), s_frames.end(), s_frame)) {
        const char* dir = EnvSwitches::Get("MKW_CAPTURE_DIR");
        const std::filesystem::path base = dir != nullptr && *dir != 0 ? dir : "captures";
        std::error_code ec;
        std::filesystem::create_directories(base, ec);
        char frameName[32];
        std::snprintf(frameName, sizeof(frameName), "frame-%06u.bmp", s_frame);
        aurora_capture_next_frame((base / frameName).string().c_str());
        return;
    }
    if (g_burst.due != 0) {
        const char* dir = EnvSwitches::Get("MKW_CAPTURE_DIR");
        char burstName[96];
        std::snprintf(burstName, sizeof(burstName), "%s-step-%06u.bmp", g_burst.tag.c_str(), g_burst.due);
        aurora_capture_next_frame((std::filesystem::path(dir != nullptr ? dir : "captures") / burstName).string().c_str());
        g_burst.due = 0;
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
