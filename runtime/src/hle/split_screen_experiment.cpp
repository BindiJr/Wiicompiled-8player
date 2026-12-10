// Frame rate for split-screen races (3+ screens, and 8-view): native 60, 30 interpolated to 60, or
// 30, chosen by setting or automatically (below). The first split-screen cost experiment that lived
// here (forced screen counts, drawing each screen twice) is history in docs/8-player/05.

#include "abi_bridge.h"
#include "env_switches.h"
#include "guest_abi/guest_region.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "runtime_config.h"
#include "runtime_log.h"
#include "update_notice.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <optional>
#include <vector>
#include <cstdint>
#include <cstdlib>
#include <cstring>


// ---- Frame rate for races drawn at 30 fps (3+ screens) -----------------------------------------
// GameScene::SetFramerate(scene, is30) sets the display's retraces per frame (display +0x8: 2 or 1)
// and a flag (+0x69 in a global system struct) that makes GameScene::calc run the race logic twice
// per drawn frame, so 3-4 player races draw at 30 fps with 60 Hz logic. RaceScene asks for
// is30 = true with 3 or more screens. Nothing else is touched, so it can be called mid-race.
//
// Three levels for those races, best first (docs/8-player/28-wild-performance-ideas.md):
//   native 60     one logic step and one retrace per frame
//   60i           the game's 30 fps, shown at 60 by aurora's frame interpolation
//   30            the game's 30 fps as is
// The mode picks one (F10 "Split-screen frame rate", saved as video.split_screen_frame_rate, or
// MKW_FRAMERATE=auto|60|60i|30, which wins): fixed 60, 60i or 30, or auto, which moves between them.
// Without a choice, 5-8 player races (8-view) use auto and 3-4 player races the game's own 30.
//
// Auto measures each drawn frame's work (time between presents minus the game thread's idle time,
// vi.cpp) over 1-second windows of race:
//   - Down from native 60 quickly: at 60 fps a late frame slows the race down (every logic step needs
//     its own frame). A window with more than 40% late frames, or two in a row with more than 15%,
//     drops to 60i.
//   - Down from 60i to 30 after three windows in a row with more than 25% late frames (each loses
//     its in-between frame, so 60i stutters there).
//   - Up carefully: after 6 calm windows in a row (at most one late frame each) whose predicted
//     native-60 work (p90) fits in 16.0 ms, try 60 again. The prediction is the 30 fps work minus a
//     difference D (one logic step fewer per frame, no interpolation): 5 ms at first, then learned
//     from each try (the last 30 fps window before it against the first native-60 window after it,
//     so both see the same conditions; extra load adds the same milliseconds at both rates). 30 -> 60i needs
//     6 calm windows with 6 ms to spare for the interpolation.
//   - Backoff: going back down within 20 s of a step up counts as a failed try; the wait before the
//     next try grows 10 s, 30 s, 2 min, 5 min, and resets after 2 minutes held at native 60.
//   - The level carries over to the next race, which starts at it.
// Every switch is logged ("[exp] frame rate: ..."). The FPS overlay shows the level.
//
// MKW_EXP_LOGIC_RATE=1 logs how many RaceScene::OnCalc updates run per real second.
// MKW_EXP_SLOW_MS=N busy-waits N ms per drawn frame of the race, to try auto mode on a fast machine;
// MKW_EXP_SLOW_FROM / MKW_EXP_SLOW_TO (seconds since the game started) limit it to a stretch.
bool EightViewMenuPicked(); // eight_view_mode.cpp

// The saved 8-player settings, for eight_view_mode.cpp (which doesn't include runtime_config.h).
bool EightPlayerSettingSpectatorScreens() { return RuntimeConfigFile::EightPlayerSpectatorScreens(); }
bool EightPlayerSettingSpectatorPads() { return RuntimeConfigFile::EightPlayerSpectatorPads(); }
bool EightPlayerSettingSixScreen() { return RuntimeConfigFile::EightPlayerSixScreen(); }
bool EightPlayerSettingBattle() { return RuntimeConfigFile::EightPlayerBattle(); }
bool EightPlayerSettingSoloTesting() { return RuntimeConfigFile::EightPlayerSoloTesting(); }
uint32_t EightPlayerSettingSoloPlayer() { return RuntimeConfigFile::EightPlayerSoloPlayer(); }
uint32_t EightPlayerSettingHudSize() { return RuntimeConfigFile::EightPlayerHudSize(); }
// For hle/unlock_all.cpp, which doesn't include runtime_config.h either.
bool GameSettingUnlockAll() { return RuntimeConfigFile::UnlockAll(); }
void SetRaceInterpolationOverride(int mode); // settings_overlay.cpp: -1 the user's choice, 0 off, 60 at least 60
void GlitchRecorderEvent(const char* format, ...); // glitch_recorder.cpp
namespace {
enum class FrameRateMode { Auto, Native60, Interp60, Plain30 };
enum class FrameLevel { Native60, Interp60, Plain30 };

const char* LevelName(FrameLevel level) {
    switch (level) {
    case FrameLevel::Native60:
        return "native 60";
    case FrameLevel::Interp60:
        return "30 interpolated to 60";
    default:
        return "30";
    }
}

bool ParseFrameRateMode(const char* text, FrameRateMode& mode) {
    if (std::strcmp(text, "auto") == 0) {
        mode = FrameRateMode::Auto;
    } else if (std::strcmp(text, "60") == 0) {
        mode = FrameRateMode::Native60;
    } else if (std::strcmp(text, "60i") == 0) {
        mode = FrameRateMode::Interp60;
    } else if (std::strcmp(text, "30") == 0) {
        mode = FrameRateMode::Plain30;
    } else {
        return false;
    }
    return true;
}

FrameRateMode GetFrameRateMode() {
    static const std::optional<FrameRateMode> s_env = []() -> std::optional<FrameRateMode> {
        if (const char* text = EnvSwitches::Get("MKW_FRAMERATE")) {
            FrameRateMode mode{};
            if (ParseFrameRateMode(text, mode)) {
                return mode;
            }
            RT_LOGF("exp", "MKW_FRAMERATE=%s ignored (expected auto, 60, 60i or 30)\n", text);
        }
        return std::nullopt;
    }();
    if (s_env) {
        return *s_env;
    }
    // Called every race step: the settings are read again only when they change (audit C4), and the
    // environment is fixed once EnvSwitches::Apply has run at startup.
    static const std::optional<bool> s_eightViewEnv = []() -> std::optional<bool> {
        const char* text = EnvSwitches::Get("MKW_EIGHT_VIEW");
        return text != nullptr && *text != 0 ? std::optional<bool>(std::strcmp(text, "0") != 0) : std::nullopt;
    }();
    thread_local uint32_t s_generation = 0;
    thread_local std::optional<FrameRateMode> s_saved;
    thread_local bool s_spectatorSetting = false;
    if (const uint32_t generation = RuntimeConfigFile::SettingsGeneration(); generation != s_generation) {
        s_generation = generation;
        s_saved.reset();
        if (const auto saved = RuntimeConfigFile::SplitScreenFrameRate()) {
            FrameRateMode mode{};
            if (ParseFrameRateMode(saved->c_str(), mode)) {
                s_saved = mode;
            }
        }
        s_spectatorSetting = RuntimeConfigFile::EightPlayerSpectatorScreens();
    }
    if (s_saved) {
        return *s_saved;
    }
    // 8-view races (spectator screens: MKW_EIGHT_VIEW or [eight_player] spectator_screens, or a 5-8
    // player menu pick) default to auto.
    const bool spectatorScreens = s_eightViewEnv.value_or(s_spectatorSetting);
    return spectatorScreens || EightViewMenuPicked() ? FrameRateMode::Auto : FrameRateMode::Plain30;
}

// Retraces per drawn frame the game last set (EGG display +0x8, written only by
// GameScene::SetFramerate): 1 at 60 fps, 2 at 30. vi.cpp paces and interpolates from it.
uint32_t g_retracesPerFrame = 1;

using SteadyClock = std::chrono::steady_clock;

constexpr uint32_t kWarmupSteps = 180;        // 3 s of race logic before judging
constexpr double kBudget60 = 1000.0 / 60.0;
constexpr double kBudget30 = 2000.0 / 60.0;
constexpr double kLateSlackMs = 0.5;          // a frame this much over its budget is late
constexpr double kUpTarget60Ms = 16.0;        // predicted native-60 work (p90) that allows a try
constexpr double kInterpReserveMs = 6.0;      // headroom 30 -> 60i needs for the interpolation
constexpr double kDefaultDeltaMs = 5.0;       // 30 fps work - native-60 work, until a try measured it
// 10 until Dec 7, 2026: after a busy spell ended (a playtest beside compiles) the race sat at 30 for
// ten more seconds. A try that fails still costs the backoff below, so a shorter streak is safe.
constexpr uint32_t kCalmWindowsToStepUp = 6;
constexpr auto kFailedTryWindow = std::chrono::seconds(20);
constexpr auto kBackoffResetAfter = std::chrono::seconds(120);
constexpr std::array<std::chrono::seconds, 4> kBackoff{std::chrono::seconds(10), std::chrono::seconds(30),
                                                        std::chrono::seconds(120), std::chrono::seconds(300)};

struct FrameRateController {
    bool wanted30 = false;          // the game asked for 30 fps in this race
    FrameRateMode appliedMode = FrameRateMode::Plain30;
    FrameLevel level = FrameLevel::Plain30;
    FrameLevel carriedLevel = FrameLevel::Native60; // auto: where the next race starts
    bool pending = false;           // a decision for the next OnCalc to apply
    FrameLevel pendingLevel = FrameLevel::Native60;
    const char* pendingReason = "";
    uint32_t raceSteps = 0;         // RaceScene::OnCalc calls since the race asked for 30
    uint32_t stepsSinceFrame = 0;   // OnCalc calls since the last observed frame (0: not racing)
    uint32_t settleFrames = 0;      // frames to skip after a switch
    std::vector<double> window;
    uint32_t lateWindowsInRow = 0;
    uint32_t calmWindowsInRow = 0;
    SteadyClock::time_point levelSince{};
    SteadyClock::time_point upAllowedAt{};
    bool lastSwitchWasUp = false;
    uint32_t failedTries = 0;
    double deltaMs = 0.0;           // learned 30 fps work - native-60 work (0: not measured yet)
    double lastWork30 = 0.0;        // p90 work of the last 30 fps window
    bool measureDelta = false;      // the next native-60 window is the first after a try
};
FrameRateController g_fr;

void SetGameFramerate(CpuContext* ctx, bool is30) {
    uint32_t saved[13];
    std::memcpy(saved, ctx->gpr, sizeof(saved));
    const uint32_t lr = ctx->lr;
    const uint32_t cr = ctx->cr;
    ctx->gpr[3] = 0; // the scene argument is unused
    ctx->gpr[4] = is30 ? 1u : 0u;
    g_retracesPerFrame = is30 ? 2u : 1u;
    MKW_GUEST_NEXT(8051AF84)(ctx);
    std::memcpy(ctx->gpr, saved, sizeof(saved));
    ctx->lr = lr;
    ctx->cr = cr;
}

FrameLevel FixedLevel(FrameRateMode mode) {
    switch (mode) {
    case FrameRateMode::Native60:
        return FrameLevel::Native60;
    case FrameRateMode::Interp60:
        return FrameLevel::Interp60;
    default:
        return FrameLevel::Plain30;
    }
}

void ResetWindows() {
    g_fr.window.clear();
    g_fr.lateWindowsInRow = 0;
    g_fr.calmWindowsInRow = 0;
}

// Makes a level current: the interpolation setting here, the game's frame rate by the caller.
void EnterLevel(FrameLevel level, const char* reason) {
    const auto now = SteadyClock::now();
    if (g_fr.appliedMode == FrameRateMode::Auto && g_fr.levelSince != SteadyClock::time_point{}) {
        const bool up = level < g_fr.level;
        if (!up) {
            // Back down soon after a step up: that try failed, so wait longer before the next.
            if (g_fr.lastSwitchWasUp && now - g_fr.levelSince < kFailedTryWindow) {
                g_fr.failedTries = std::min<uint32_t>(g_fr.failedTries + 1, kBackoff.size() - 1);
            }
            g_fr.upAllowedAt = now + kBackoff[g_fr.failedTries];
        }
        g_fr.lastSwitchWasUp = up;
        g_fr.measureDelta = up && level == FrameLevel::Native60 && g_fr.lastWork30 > 0.0;
    }
    g_fr.level = level;
    g_fr.levelSince = now;
    g_fr.settleFrames = level == FrameLevel::Native60 ? 60 : 30;
    ResetWindows();
    if (g_fr.appliedMode == FrameRateMode::Auto) {
        g_fr.carriedLevel = level;
    }
    SetRaceInterpolationOverride(level == FrameLevel::Interp60 ? 60 : level == FrameLevel::Plain30 ? 0 : -1);
    RT_LOGF("exp", "frame rate: %s (%s)\n", LevelName(level), reason);
    GlitchRecorderEvent("frame rate: %s (%s)", LevelName(level), reason);
}

double Percentile90(std::vector<double> values) {
    if (values.empty()) {
        return 0.0;
    }
    const size_t index = (values.size() * 9) / 10;
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(index), values.end());
    return values[index];
}

char g_reason[160];

void Request(FrameLevel level) {
    g_fr.pending = true;
    g_fr.pendingLevel = level;
}

// One full window of frame work at the current level: decides whether to move.
void JudgeWindow() {
    const bool at60 = g_fr.level == FrameLevel::Native60;
    const double budget = at60 ? kBudget60 : kBudget30;
    const auto& w = g_fr.window;
    const size_t late = static_cast<size_t>(
        std::count_if(w.begin(), w.end(), [budget](double ms) { return ms > budget + kLateSlackMs; }));
    const double lateShare = static_cast<double>(late) / static_cast<double>(w.size());
    const double p90 = Percentile90(w);
    const auto now = SteadyClock::now();
    const auto ema = [](double& value, double sample) { value = value == 0.0 ? sample : value * 0.8 + sample * 0.2; };

    if (at60) {
        if (g_fr.measureDelta) {
            g_fr.measureDelta = false;
            ema(g_fr.deltaMs, std::clamp(g_fr.lastWork30 - p90, 1.0, 20.0));
        }
        if (g_fr.failedTries != 0 && now - g_fr.levelSince > kBackoffResetAfter) {
            g_fr.failedTries = 0;
        }
        g_fr.lateWindowsInRow = lateShare > 0.15 ? g_fr.lateWindowsInRow + 1 : 0;
        if (lateShare > 0.40 || g_fr.lateWindowsInRow >= 2) {
            std::snprintf(g_reason, sizeof(g_reason), "%.0f%% of frames over 16.7 ms, p90 work %.1f ms",
                          lateShare * 100.0, p90);
            Request(FrameLevel::Interp60);
        }
        return;
    }

    g_fr.lastWork30 = p90;
    // One late frame in a window is noise (60i drops its in-between frame about every 10 s).
    const bool calm = late <= 1;
    if (g_fr.level == FrameLevel::Interp60) {
        g_fr.lateWindowsInRow = lateShare > 0.25 ? g_fr.lateWindowsInRow + 1 : 0;
        if (g_fr.lateWindowsInRow >= 3) {
            std::snprintf(g_reason, sizeof(g_reason), "%.0f%% of frames over 33.3 ms, p90 work %.1f ms",
                          lateShare * 100.0, p90);
            Request(FrameLevel::Plain30);
            return;
        }
    }
    const double delta = g_fr.deltaMs > 0.0 ? g_fr.deltaMs : kDefaultDeltaMs;
    const double predicted60 = p90 - delta;
    const bool fits60 = calm && predicted60 <= kUpTarget60Ms;
    const bool fitsInterp = calm && p90 <= kBudget30 - kInterpReserveMs;
    const bool upCandidate = fits60 || (g_fr.level == FrameLevel::Plain30 && fitsInterp);
    g_fr.calmWindowsInRow = upCandidate ? g_fr.calmWindowsInRow + 1 : 0;
    // With MKW_PERF_STATS, a status line every 10 windows below native 60.
    static const bool s_log = EnvSwitches::Get("MKW_PERF_STATS") != nullptr;
    static uint32_t s_windows = 0;
    if (s_log && ++s_windows % 10 == 0) {
        const double wait = std::max(0.0, std::chrono::duration<double>(g_fr.upAllowedAt - now).count());
        RT_LOGF("exp", "frame rate: holding %s: p90 work %.1f ms, %zu late, predicts %.1f ms at 60 (D %.1f), "
                "calm streak %u, next try allowed in %.0f s%c",
                LevelName(g_fr.level), p90, late, predicted60, delta, g_fr.calmWindowsInRow, wait, 10);
    }
    if (g_fr.calmWindowsInRow < kCalmWindowsToStepUp || now < g_fr.upAllowedAt) {
        return;
    }
    if (fits60) {
        std::snprintf(g_reason, sizeof(g_reason), "trying again: 30 fps work %.1f ms - %.1f predicts %.1f ms at 60",
                      p90, delta, predicted60);
        Request(FrameLevel::Native60);
    } else {
        std::snprintf(g_reason, sizeof(g_reason), "30 fps work %.1f ms leaves room to interpolate", p90);
        Request(FrameLevel::Interp60);
    }
}

// A level switch is made after the frame is drawn and handed over (FrameRateAfterFrame), never in the middle
// of the game's frame (B36). Made right after a race step, as before, the game's 30 fps flag changed between
// that step and its draw, and that one frame drew the course from the last screen's camera on every screen
// with broken karts (seen at every 60 -> 30 switch at 8 and 12 screens; auto mode makes that switch whenever
// the PC falls behind). MKW_FRAMERATE_SWITCH_AT_FRAME_END=0 switches right after the step again.
bool SwitchAtFrameEnd() {
    static const bool s_on = [] {
        const char* v = EnvSwitches::Get("MKW_FRAMERATE_SWITCH_AT_FRAME_END");
        return v == nullptr || v[0] != '0';
    }();
    return s_on;
}

void ApplyPending(CpuContext* ctx, bool afterFrame = false) {
    if (!g_fr.pending || (SwitchAtFrameEnd() && !afterFrame)) {
        return;
    }
    g_fr.pending = false;
    const FrameLevel level = g_fr.pendingLevel;
    const bool was30 = g_fr.level != FrameLevel::Native60;
    const bool is30 = level != FrameLevel::Native60;
    EnterLevel(level, g_reason);
    if (was30 != is30) {
        SetGameFramerate(ctx, is30);
    }
}

// Picks up a mode changed in F10 mid-race.
void FollowModeChange(CpuContext* ctx) {
    const FrameRateMode mode = GetFrameRateMode();
    if (mode == g_fr.appliedMode) {
        return;
    }
    g_fr.appliedMode = mode;
    g_fr.failedTries = 0;
    g_fr.upAllowedAt = {};
    std::snprintf(g_reason, sizeof(g_reason), "setting changed");
    Request(mode == FrameRateMode::Auto ? FrameLevel::Native60 : FixedLevel(mode));
    ApplyPending(ctx);
}

// MKW_TEST_FRAMERATE_FLIP=N (testing, B36): every N race steps the level flips between native 60 and 30
// interpolated to 60, as auto mode or a setting change does mid-race. Use with MKW_FRAMERATE=60 or 60i.
void TestFlipLevel() {
    static const uint32_t s_every = [] {
        const char* text = EnvSwitches::Get("MKW_TEST_FRAMERATE_FLIP");
        return text != nullptr ? static_cast<uint32_t>(std::strtoul(text, nullptr, 10)) : 0u;
    }();
    if (s_every == 0 || g_fr.raceSteps == 0 || g_fr.raceSteps % s_every != 0 || g_fr.pending) {
        return;
    }
    std::snprintf(g_reason, sizeof(g_reason), "test flip at race step %u", g_fr.raceSteps);
    Request(g_fr.level == FrameLevel::Native60 ? FrameLevel::Interp60 : FrameLevel::Native60);
}

void UpdateAutoFrameRate(CpuContext* ctx) {
    if (!g_fr.wanted30) {
        return;
    }
    ++g_fr.raceSteps;
    ++g_fr.stepsSinceFrame;
    FollowModeChange(ctx);
    TestFlipLevel();
    ApplyPending(ctx);
}

bool SlowStretchActive() {
    static const double from = [] {
        const char* text = EnvSwitches::Get("MKW_EXP_SLOW_FROM");
        return text != nullptr ? std::strtod(text, nullptr) : 0.0;
    }();
    static const double to = [] {
        const char* text = EnvSwitches::Get("MKW_EXP_SLOW_TO");
        return text != nullptr ? std::strtod(text, nullptr) : 1e30;
    }();
    static const auto start = SteadyClock::now();
    const double seconds = std::chrono::duration<double>(SteadyClock::now() - start).count();
    return seconds >= from && seconds < to;
}

void SimulateSlowMachine() {
    static const double slowMs = [] {
        const char* text = EnvSwitches::Get("MKW_EXP_SLOW_MS");
        return text != nullptr ? std::strtod(text, nullptr) : 0.0;
    }();
    if (slowMs <= 0.0 || !SlowStretchActive()) {
        return;
    }
    // At 30 fps the race logic runs twice per drawn frame; wait on every other step only.
    static uint32_t s_step = 0;
    if (g_retracesPerFrame == 2 && (s_step++ & 1) != 0) {
        return;
    }
    const auto until = SteadyClock::now() + std::chrono::duration<double, std::milli>(slowMs);
    while (SteadyClock::now() < until) {
    }
}
} // namespace

// vi.cpp, at every present: the work time of the frame just drawn.
void FrameRateObserveFrame(double workMs) {
    if (!g_fr.wanted30 || g_fr.appliedMode != FrameRateMode::Auto) {
        return;
    }
    const bool racing = g_fr.stepsSinceFrame != 0;
    g_fr.stepsSinceFrame = 0;
    if (!racing || g_fr.raceSteps < kWarmupSteps || g_fr.pending) {
        return;
    }
    if (g_fr.settleFrames != 0) {
        --g_fr.settleFrames;
        return;
    }
    g_fr.window.push_back(workMs);
    const size_t windowFrames = g_fr.level == FrameLevel::Native60 ? 60 : 30;
    if (g_fr.window.size() >= windowFrames) {
        JudgeWindow();
        g_fr.window.clear();
    }
}

// For the FPS overlay: the split-screen frame rate level in this race, or nullptr outside one.
const char* SplitScreenFrameRateLabel() {
    if (!g_fr.wanted30) {
        return nullptr;
    }
    static char label[96];
    std::snprintf(label, sizeof(label), "Split screen: %s%s", LevelName(g_fr.level),
                  g_fr.appliedMode == FrameRateMode::Auto ? " (auto)" : "");
    return label;
}

// Menu interpolation (B31, user playtest Dec 10: "running the interpolation setting on menus seems to cause
// some weird slowdown"). The setting is race frame interpolation; outside a race scene its generated frames
// replay the whole menu frame one to five times for 2D motion they don't interpolate. So between races it
// is off; MKW_MENU_INTERPOLATION=1 keeps the old behaviour (testing, measurements).
extern "C" uint32_t aurora_get_frame_interpolation_fps(); // aurora/gfx.h
extern "C" void aurora_set_interpolation_size_hint(uint32_t fps); // aurora/gfx.h
namespace {
// A race is on while the game's Raceinfo exists (PAL 0x809BD730, as pipeline_popin_log.cpp reads it). The
// first version used eight_view's g_inRaceScene, which went false right after a 12-screen race started
// (user playtest log, Dec 10) and so switched the race's interpolation off.
bool InRace() {
    const uint32_t raceinfo = Memory::Read32(MKW_GADDR(809BD730));
    return (raceinfo >= 0x80000000u && raceinfo < 0x81800000u) || (raceinfo >= 0x90000000u && raceinfo < 0x94000000u);
}
bool MenuInterpolationKept() {
    static const bool s_kept = EnvSwitches::Get("MKW_MENU_INTERPOLATION") != nullptr;
    return s_kept;
}
// The override for a scene that doesn't ask for 30 fps: the user's choice in races, off elsewhere.
int SixtyFpsSceneOverride() {
    return InRace() || MenuInterpolationKept() ? -1 : 0;
}
} // namespace

// vi.cpp, right after a drawn frame is handed to aurora: a waiting level switch is made here, so the next
// frame runs at the new rate from its first step.
void FrameRateAfterFrame() {
    if (SwitchAtFrameEnd() && g_fr.pending && g_fr.wanted30 && g_currentCpuContext != nullptr) {
        ApplyPending(g_currentCpuContext, true);
    }
}
// glitch_recorder.cpp: the race check the menu rule uses (the game's Raceinfo exists).
bool FrameRateInRace() { return InRace(); }

// vi.cpp, once per presented frame: follows race scene entry and exit (OnEnter can come after the scene's
// SetFramerate).
void FrameRateObserveScene() {
    // A 30 fps race whose frame-rate setting is changed in F10 to one that can reach 30 interpolated to 60 (Auto
    // or 60i): aurora sizes the uniform staging for the copies now, while the game is paused and F10 is open,
    // not at the first drop afterwards in the race (the race steps that pick the change up don't run while
    // paused). Every presented frame; the hint only acts when it changes to non-zero.
    if (g_fr.wanted30) {
        const FrameRateMode mode = GetFrameRateMode();
        if (mode == FrameRateMode::Auto || mode == FrameRateMode::Interp60) {
            aurora_set_interpolation_size_hint(60u);
        }
    }
    static int s_last = -1;
    const int inRace = InRace() ? 1 : 0;
    if (inRace == s_last) {
        return;
    }
    s_last = inRace;
    RT_LOGF("exp", "frame rate: %s, game draws every %u retrace(s), interpolation target %u\n",
            inRace ? "race scene" : "menus", g_retracesPerFrame, aurora_get_frame_interpolation_fps());
    GlitchRecorderEvent("frame rate: %s, game draws every %u retrace(s), interpolation target %u",
                        inRace ? "race scene" : "menus", g_retracesPerFrame, aurora_get_frame_interpolation_fps());
    // In a 30 fps race the frame rate controller owns the override; leaving a race always applies the menu rule.
    if (!inRace || !g_fr.wanted30) {
        SetRaceInterpolationOverride(SixtyFpsSceneOverride());
    }
}

extern "C" void GameScene_SetFramerate_8051af84(CpuContext* ctx) {
    const bool is30 = ctx->gpr[4] != 0;
    g_fr.wanted30 = is30;
    g_fr.pending = false;
    g_fr.raceSteps = 0;
    g_fr.stepsSinceFrame = 0;
    if (is30) {
        const FrameRateMode mode = GetFrameRateMode();
        g_fr.appliedMode = mode;
        const FrameLevel level = mode == FrameRateMode::Auto ? g_fr.carriedLevel : FixedLevel(mode);
        // A race that starts below native 60 waits a little before trying it again.
        if (mode == FrameRateMode::Auto && level != FrameLevel::Native60) {
            g_fr.upAllowedAt = std::max(g_fr.upAllowedAt, SteadyClock::now() + kBackoff[0]);
        }
        g_fr.levelSince = {}; // a race start is not a step up or down
        // A race that can reach "30 interpolated to 60" has aurora's uniform staging sized for those copies now,
        // while it loads: Auto starts at native 60, and its first drop to 30i had grown the staging mid-race
        // (a 564 ms stall at 8 screens, B34 follow-up).
        aurora_set_interpolation_size_hint(mode == FrameRateMode::Auto || mode == FrameRateMode::Interp60 ? 60u : 0u);
        EnterLevel(level, mode == FrameRateMode::Auto ? "race start, auto" : "race start, set by the setting");
        ctx->gpr[4] = level == FrameLevel::Native60 ? 0u : 1u;
    } else {
        aurora_set_interpolation_size_hint(0);
        SetRaceInterpolationOverride(SixtyFpsSceneOverride());
    }
    g_retracesPerFrame = ctx->gpr[4] != 0 ? 2u : 1u;
    MKW_GUEST_NEXT(8051AF84)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8051AF84, GameScene_SetFramerate_8051af84, "GameScene_SetFramerate_8051af84");

// For vi.cpp: 2 while the game draws every other retrace (30 fps), else 1.
uint32_t GameRetracesPerFrame() {
    return g_retracesPerFrame;
}

void EightViewRaceTick(CpuContext* ctx); // eight_view_mode.cpp
extern "C" void PAD_HLE_NoteRaceTick(); // input/pad.cpp
void FrameCaptureRaceStep();               // frame_capture.cpp
void KartFlagsProbeStep();                 // kart_flags_probe.cpp (MKW_EXP_KART_FLAGS)

extern "C" void RaceScene_OnCalc_80554e6c(CpuContext* ctx) {
    static const bool log = EnvSwitches::Get("MKW_EXP_LOGIC_RATE") != nullptr;
    SimulateSlowMachine();
    MKW_GUEST_NEXT(80554E6C)(ctx);
    {
        // The 8-view mode's per-step work runs with this call's registers left as they were.
        const CpuContext saved = *ctx;
        EightViewRaceTick(ctx);
        *ctx = saved;
    }
    UpdateAutoFrameRate(ctx);
    FrameCaptureRaceStep();
    KartFlagsProbeStep();
    UpdateNotice::NoteRaceTick(); // the update toast waits for the menus
    PAD_HLE_NoteRaceTick();       // solo testing's "a race is running" (input/pad.cpp)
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
