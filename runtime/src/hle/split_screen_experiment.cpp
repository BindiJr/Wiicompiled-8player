// Split-screen cost experiment for 8-player research (docs/8-player/05-double-draw-experiment.md).
//
// Off unless an environment variable asks for it:
//   MKW_EXP_SCREENS=2|3|4        force the race screen count; screens without a local human follow
//                                other racers (InitScreens' own fill path)
//   MKW_EXP_DOUBLE_DRAW=same     draw every race 3D screen twice into the same rectangle
//   MKW_EXP_DOUBLE_DRAW=split    draw every race 3D screen twice, once into each half of its rectangle
//
// Both draws reuse the screen's camera and culling, so this measures draw cost (game thread GX
// work, the GX worker, aurora), not the per-camera update cost of four real extra players.

#include "abi_bridge.h"
#include "guest_abi/guest_region.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "runtime_log.h"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace {

// Racedata singleton pointer. ComputePlayerCounts runs on the menu scenario (+0xC10), which
// Racedata::InitRace later copies into the race scenario (+0x20); accept either.
const uint32_t kRacedataPtr = MKW_GADDR(809BD728);
constexpr uint32_t kRaceScenarioOffset = 0x20;
constexpr uint32_t kMenuScenarioOffset = 0xC10;

// Renderer node -> its GameScreen; GameScreen (EGG::Screen) fields written by
// GameScreen::CalcDimensions (PAL 0x80566E38).
constexpr uint32_t kRendererScreenOffset = 0x10;
constexpr uint32_t kScreenWidthOffset = 0x08;  // f32
constexpr uint32_t kScreenXOffset = 0x40;      // f32, position in the EFB
constexpr uint32_t kScreenFlagsOffset = 0x34;  // u16
constexpr uint16_t kScreenFlagDirty = 0x0001;

enum class DoubleDraw { Off, Same, Split };

uint32_t ForcedScreens() {
    static const uint32_t value = [] {
        const char* text = std::getenv("MKW_EXP_SCREENS");
        if (text == nullptr) {
            return 0u;
        }
        const long parsed = std::strtol(text, nullptr, 10);
        if (parsed < 1 || parsed > 4) {
            RT_LOGF("split-exp", "MKW_EXP_SCREENS=%s ignored (expected 1-4)\n", text);
            return 0u;
        }
        RT_LOGF("split-exp", "forcing %ld race screens\n", parsed);
        return static_cast<uint32_t>(parsed);
    }();
    return value;
}

DoubleDraw DoubleDrawMode() {
    static const DoubleDraw mode = [] {
        const char* text = std::getenv("MKW_EXP_DOUBLE_DRAW");
        if (text == nullptr) {
            return DoubleDraw::Off;
        }
        if (std::strcmp(text, "same") == 0) {
            RT_LOGF("split-exp", "double draw: same rectangle\n");
            return DoubleDraw::Same;
        }
        if (std::strcmp(text, "split") == 0) {
            RT_LOGF("split-exp", "double draw: split each screen into halves\n");
            return DoubleDraw::Split;
        }
        RT_LOGF("split-exp", "MKW_EXP_DOUBLE_DRAW=%s ignored (expected same or split)\n", text);
        return DoubleDraw::Off;
    }();
    return mode;
}

void MarkScreenDirty(uint32_t screen) {
    Memory::Write16(screen + kScreenFlagsOffset,
                    static_cast<uint16_t>(Memory::Read16(screen + kScreenFlagsOffset) | kScreenFlagDirty));
}

} // namespace

// RacedataScenario::ComputePlayerCounts(scenario, u8* players, u8* screens, u8* locals).
// RacedataScenario::Init passes the screen count it gets back to InitScreens as the minimum
// screen count, so overriding it here is enough to get extra screens with one controller.
extern "C" void RacedataScenario_ComputePlayerCounts_8052f788(CpuContext* ctx) {
    const uint32_t scenario = ctx->gpr[3];
    const uint32_t screensOut = ctx->gpr[5];
    MKW_GUEST_NEXT(8052F788)(ctx);

    const uint32_t forced = ForcedScreens();
    if (forced == 0) {
        return;
    }
    const uint32_t racedata = Memory::Read32(kRacedataPtr);
    static uint32_t s_logged = 0;
    if (s_logged < 16) {
        ++s_logged;
        RT_LOGF("split-exp", "ComputePlayerCounts scenario=0x%08X racedata=0x%08X (offset 0x%X) screens=%u\n",
                scenario, racedata, scenario - racedata, Memory::Read8(screensOut));
    }
    if (racedata == 0 ||
        (scenario != racedata + kRaceScenarioOffset && scenario != racedata + kMenuScenarioOffset)) {
        return;
    }
    const uint8_t original = Memory::Read8(screensOut);
    Memory::Write8(screensOut, static_cast<uint8_t>(forced));
    RT_LOGF("split-exp", "race screen count %u -> %u\n", original, forced);
}
REGISTER_NATIVE_WRAPPER_AS(0x8052F788, RacedataScenario_ComputePlayerCounts_8052f788,
                           "RacedataScenario_ComputePlayerCounts_8052f788");

// RendererRaceModels::Draw: one call per race screen from ScnMgr::DrawMain's list walk. The
// screen is found through the list's current node, so calling through twice redraws this screen.
extern "C" void RendererRaceModels_Draw_805b4488(CpuContext* ctx) {
    const DoubleDraw mode = DoubleDrawMode();
    const uint32_t renderer = ctx->gpr[3];
    static bool s_loggedFirst = false;
    if (!s_loggedFirst) {
        s_loggedFirst = true;
        RT_LOGF("split-exp", "RendererRaceModels::Draw reached (renderer=0x%08X)\n", renderer);
    }
    if (mode == DoubleDraw::Off) {
        MKW_GUEST_NEXT(805B4488)(ctx);
        return;
    }

    if (mode == DoubleDraw::Same) {
        MKW_GUEST_NEXT(805B4488)(ctx);
        ctx->gpr[3] = renderer;
        MKW_GUEST_NEXT(805B4488)(ctx);
        return;
    }

    const uint32_t screen = Memory::Read32(renderer + kRendererScreenOffset);
    if (screen == 0) {
        MKW_GUEST_NEXT(805B4488)(ctx);
        return;
    }
    const float x = Memory::ReadFloat32(screen + kScreenXOffset);
    const float width = Memory::ReadFloat32(screen + kScreenWidthOffset);
    const float half = width * 0.5f;

    for (int pass = 0; pass < 2; ++pass) {
        Memory::WriteFloat32(screen + kScreenWidthOffset, half);
        Memory::WriteFloat32(screen + kScreenXOffset, x + half * static_cast<float>(pass));
        MarkScreenDirty(screen);
        ctx->gpr[3] = renderer;
        MKW_GUEST_NEXT(805B4488)(ctx);
    }

    Memory::WriteFloat32(screen + kScreenWidthOffset, width);
    Memory::WriteFloat32(screen + kScreenXOffset, x);
    MarkScreenDirty(screen);
}
REGISTER_NATIVE_WRAPPER_AS(0x805B4488, RendererRaceModels_Draw_805b4488, "RendererRaceModels_Draw_805b4488");

// ---- Frame rate for 3-4 player races -----------------------------------------------------------
// GameScene::SetFramerate(scene, is30) sets the display's retraces per frame (display +0x8: 2 or 1)
// and a flag (+0x69 in a global system struct) that makes GameScene::calc run the race logic twice
// per drawn frame, so 3-4 player races draw at 30 fps with 60 Hz logic. RaceScene asks for
// is30 = true with 3 or more screens. Nothing else is touched, so it can be called mid-race.
//
// MKW_FRAMERATE picks the rate for those races:
//   30            the game's own choice (the default, except in 8-view mode, MKW_EIGHT_VIEW or a
//                 5-8 Players pick on the main menu)
//   60            one logic step and one retrace per frame: draws every step at normal speed
//   auto          starts at 60 and drops to 30 when the machine can't keep up (see below)
// MKW_FORCE_60FPS=1 is the older spelling of MKW_FRAMERATE=60. With MKW_EIGHT_VIEW=1 and neither
// set, the default is auto.
//
// At 60 fps every logic step needs its own frame, so a slow machine makes the race run in slow
// motion rather than drop frames. Auto mode watches the time between RaceScene::OnCalc calls: once
// race logic is warm (kAutoWarmupSteps), it looks at windows of kAutoWindow steps, and when more
// than kAutoMissShare of the steps in two windows in a row took longer than kAutoMissMs, it switches
// to 30 fps. The switch sticks for the rest of the session, so later races start at 30.
//
// MKW_EXP_LOGIC_RATE=1 logs how many RaceScene::OnCalc updates run per real second.
// MKW_EXP_SLOW_MS=N busy-waits N ms per drawn frame of the race (in the frame's first logic step),
// to try auto mode on a fast machine.
bool EightViewMenuPicked(); // eight_view_mode.cpp
namespace {
enum class FrameRateMode { Game30, Force60, Auto };

FrameRateMode GetFrameRateMode() {
    static const FrameRateMode mode = [] {
        const char* text = std::getenv("MKW_FRAMERATE");
        if (text != nullptr) {
            if (std::strcmp(text, "60") == 0) {
                return FrameRateMode::Force60;
            }
            if (std::strcmp(text, "auto") == 0) {
                return FrameRateMode::Auto;
            }
            if (std::strcmp(text, "30") != 0) {
                RT_LOGF("exp", "MKW_FRAMERATE=%s ignored (expected 30, 60 or auto)\n", text);
            }
            return FrameRateMode::Game30;
        }
        const char* legacy = std::getenv("MKW_FORCE_60FPS");
        if (legacy != nullptr) {
            return std::strcmp(legacy, "0") != 0 ? FrameRateMode::Force60 : FrameRateMode::Game30;
        }
        const char* eightView = std::getenv("MKW_EIGHT_VIEW");
        return eightView != nullptr && std::strcmp(eightView, "0") != 0 ? FrameRateMode::Auto : FrameRateMode::Game30;
    }();
    // A 5-8 Players pick on the main menu turns 8-view on without MKW_EIGHT_VIEW; it gets the same
    // default (auto) unless MKW_FRAMERATE or MKW_FORCE_60FPS chose a rate.
    static const bool s_rateChosen = std::getenv("MKW_FRAMERATE") != nullptr || std::getenv("MKW_FORCE_60FPS") != nullptr;
    if (mode == FrameRateMode::Game30 && !s_rateChosen && EightViewMenuPicked()) {
        return FrameRateMode::Auto;
    }
    return mode;
}

constexpr uint32_t kAutoWarmupSteps = 180; // 3 s of race logic before judging
constexpr uint32_t kAutoWindow = 120;      // 2 s windows
constexpr double kAutoMissMs = 20.0;       // a step that took longer than a 60 Hz frame plus slack
constexpr double kAutoMissShare = 0.15;    // missed steps that make a window bad
constexpr uint32_t kAutoBadWindows = 2;    // bad windows in a row before dropping to 30

struct AutoFrameRate {
    bool wanted30 = false;  // the game asked for 30 fps for this race
    bool running60 = false; // we overrode it to 60
    bool dropped = false;   // auto mode gave up on 60 for this session
    uint32_t steps = 0;
    uint32_t windowSteps = 0;
    uint32_t windowMisses = 0;
    uint32_t badWindows = 0;
    std::chrono::steady_clock::time_point last{};
};
AutoFrameRate g_auto;

void SetGameFramerate(CpuContext* ctx, bool is30) {
    uint32_t saved[13];
    std::memcpy(saved, ctx->gpr, sizeof(saved));
    const uint32_t lr = ctx->lr;
    const uint32_t cr = ctx->cr;
    ctx->gpr[3] = 0; // the scene argument is unused
    ctx->gpr[4] = is30 ? 1u : 0u;
    MKW_GUEST_NEXT(8051AF84)(ctx);
    std::memcpy(ctx->gpr, saved, sizeof(saved));
    ctx->lr = lr;
    ctx->cr = cr;
}

void ResetAutoWindow() {
    g_auto.steps = 0;
    g_auto.windowSteps = 0;
    g_auto.windowMisses = 0;
    g_auto.badWindows = 0;
    g_auto.last = {};
}

void UpdateAutoFrameRate(CpuContext* ctx) {
    if (GetFrameRateMode() != FrameRateMode::Auto || !g_auto.running60) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    const bool first = g_auto.last == std::chrono::steady_clock::time_point{};
    const double ms = first ? 0.0 : std::chrono::duration<double, std::milli>(now - g_auto.last).count();
    g_auto.last = now;
    if (first || ++g_auto.steps <= kAutoWarmupSteps) {
        return;
    }
    ++g_auto.windowSteps;
    if (ms > kAutoMissMs) {
        ++g_auto.windowMisses;
    }
    if (g_auto.windowSteps < kAutoWindow) {
        return;
    }
    const double share = static_cast<double>(g_auto.windowMisses) / g_auto.windowSteps;
    g_auto.badWindows = share > kAutoMissShare ? g_auto.badWindows + 1 : 0;
    g_auto.windowSteps = 0;
    g_auto.windowMisses = 0;
    if (g_auto.badWindows < kAutoBadWindows) {
        return;
    }
    RT_LOGF("exp", "auto frame rate: %.0f%% of race steps missed 60 fps; switching to 30 fps\n", share * 100.0);
    g_auto.dropped = true;
    g_auto.running60 = false;
    SetGameFramerate(ctx, true);
}

void SimulateSlowMachine() {
    static const double slowMs = [] {
        const char* text = std::getenv("MKW_EXP_SLOW_MS");
        return text != nullptr ? std::strtod(text, nullptr) : 0.0;
    }();
    if (slowMs <= 0.0) {
        return;
    }
    // At 30 fps the race logic runs twice per drawn frame; wait on every other step only.
    static uint32_t s_step = 0;
    const bool twoStepsPerFrame = g_auto.wanted30 && !g_auto.running60;
    if (twoStepsPerFrame && (s_step++ & 1) != 0) {
        return;
    }
    const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double, std::milli>(slowMs);
    while (std::chrono::steady_clock::now() < until) {
    }
}
} // namespace

extern "C" void GameScene_SetFramerate_8051af84(CpuContext* ctx) {
    const FrameRateMode mode = GetFrameRateMode();
    const bool is30 = ctx->gpr[4] != 0;
    g_auto.wanted30 = is30;
    g_auto.running60 = false;
    ResetAutoWindow();
    if (is30 && (mode == FrameRateMode::Force60 || (mode == FrameRateMode::Auto && !g_auto.dropped))) {
        RT_LOGF("exp", "SetFramerate(30 fps) overridden to 60 fps%s\n", mode == FrameRateMode::Auto ? " (auto)" : "");
        ctx->gpr[4] = 0;
        g_auto.running60 = true;
    } else if (is30 && mode == FrameRateMode::Auto) {
        RT_LOGF("exp", "SetFramerate: staying at 30 fps (auto mode dropped to 30 earlier this session)\n");
    }
    MKW_GUEST_NEXT(8051AF84)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8051AF84, GameScene_SetFramerate_8051af84, "GameScene_SetFramerate_8051af84");

void EightViewRaceTick(CpuContext* ctx); // eight_view_mode.cpp

extern "C" void RaceScene_OnCalc_80554e6c(CpuContext* ctx) {
    static const bool log = std::getenv("MKW_EXP_LOGIC_RATE") != nullptr;
    SimulateSlowMachine();
    MKW_GUEST_NEXT(80554E6C)(ctx);
    {
        // The 8-view mode's per-step work runs with this call's registers left as they were.
        const CpuContext saved = *ctx;
        EightViewRaceTick(ctx);
        *ctx = saved;
    }
    UpdateAutoFrameRate(ctx);
    if (!log) {
        return;
    }
    static auto start = std::chrono::steady_clock::now();
    static uint32_t calls = 0;
    if (++calls == 300) {
        const auto now = std::chrono::steady_clock::now();
        const double seconds = std::chrono::duration<double>(now - start).count();
        RT_LOGF("exp", "race logic: %.1f RaceScene::OnCalc per second\n", calls / seconds);
        calls = 0;
        start = now;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80554E6C, RaceScene_OnCalc_80554e6c, "RaceScene_OnCalc_80554e6c");
