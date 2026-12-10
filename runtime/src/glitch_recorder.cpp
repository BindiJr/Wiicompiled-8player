// Glitch recorder (B36): a flight recorder for "something flickered just now" playtest reports.
//
// Always on (MKW_GLITCH_RECORDER=0 turns it off; a number above 1 also dumps once at that drawn frame, for tests). Every drawn game frame adds one row to a ring of the last
// 600 frames (10 s at 60 fps, 20 s at 30): frame times, the split-screen frame rate level and the interpolation
// state, and aurora's counters. Level switches, scene changes and setting changes go to a second small ring of
// events with their reason. F7 writes both rings, plus aurora's own history of the last presents (real and
// generated frames, with their waits), to UserData\Logs\glitch-<date>-<time>.csv and logs one line.
//
// Cost: one row of plain values per frame (no allocation, no file access until F7).
//
// From aurora (Dec 10): its graphics events (swapchain configured / render targets made again, surface refresh,
// surface textures not acquired, present failed, device lost, uniform staging resizes and a full uniform range)
// and the last frame's bloom per screen. presented_fps / generated_fps now come from aurora every second.
// Not recorded yet: a RenderDoc trigger.

#include "env_switches.h"
#include "perf_stats.h"
#include "runtime_log.h"
#include "system_bridge.h"

#include <aurora/aurora.h>
#include <aurora/gfx.h>

#include <SDL3/SDL_keyboard.h>

#include <array>
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <string>

const char* SplitScreenFrameRateLabel(); // split_screen_experiment.cpp (nullptr outside a 30 fps race)
uint32_t GameRetracesPerFrame();         // split_screen_experiment.cpp
extern bool g_inRaceScene;               // eight_view/screens.part.h (went false right after a 12-screen race started)
bool FrameRateInRace();                  // split_screen_experiment.cpp: the game's Raceinfo exists

namespace {
using Clock = std::chrono::steady_clock;

struct FrameRow {
    double atMs = 0.0;          // since the game started
    float intervalMs = 0.0f;    // since the previous drawn frame
    float workMs = 0.0f;        // the frame's work (interval minus the game thread's idle time)
    float endFrameMs = 0.0f;    // the previous frame's hand-over to aurora
    float slackMs = 0.0f;       // time left to the retrace when the frame was ready (negative: late)
    uint8_t retracesElapsed = 0;
    uint8_t retracesPerFrame = 0;
    uint8_t missed = 0;
    uint8_t inRace = 0;         // the game's Raceinfo exists (what the menu interpolation rule uses)
    uint8_t eightViewInRace = 0; // eight_view's g_inRaceScene (a disagreement with in_race is worth seeing)
    uint8_t level = 0;          // 0 not a split-screen race, 60, 61 (30 interpolated to 60), 30
    uint8_t levelAuto = 0;
    uint8_t msaa = 0;
    uint16_t interpolationFps = 0;
    uint32_t presented = 0;     // aurora: frames presented / generated frames among them, in its last second
    uint32_t generated = 0;
    uint32_t drawCalls = 0;
    uint32_t uniformBytes = 0;
    uint32_t queuedPipelines = 0;
    uint32_t skippedDraws = 0;  // total so far (a step up = draws dropped for a pipeline still compiling)
    uint64_t skippedSlots = 0;  // total generated frames dropped so far
    uint64_t lateSealDrops = 0; // total frames sealed without their generated frames
    uint64_t slotReductions = 0;
    float longestMapMs = 0.0f;  // aurora: longest staging buffer map since the previous frame began
    float longestWaitMs = 0.0f; // aurora: longest wait of the frame producer for a frame slot / mapped staging buffer
    uint32_t videoUsedMiB = 0;  // aurora (DXGI, once a second): video memory use / budget, system (GPU-visible) too
    uint32_t videoBudgetMiB = 0;
    uint32_t systemUsedMiB = 0;
    uint32_t systemBudgetMiB = 0;
};

struct EventRow {
    double atMs = 0.0;
    char text[160] = {};
};

constexpr size_t kFrames = 600;
constexpr size_t kEvents = 64;

struct Recorder {
    std::array<FrameRow, kFrames> frames{};
    size_t frameCount = 0; // rows ever written
    std::array<EventRow, kEvents> events{};
    size_t eventCount = 0;
    Clock::time_point start = Clock::now();
    Clock::time_point lastFrame{};
    float lastEndFrameMs = 0.0f;
    bool keyDown = false;
    uint8_t lastMsaa = 0;
    uint16_t lastInterpolation = 0xFFFF;
    uint8_t lastInRace = 0xFF;
    uint8_t lastRetraces = 0;
    uint32_t dumps = 0;
};

bool Enabled() {
    static const bool s_on = [] {
        const char* v = EnvSwitches::Get("MKW_GLITCH_RECORDER");
        return v == nullptr || v[0] != '0';
    }();
    return s_on;
}

Recorder& R() {
    static Recorder* s_recorder = new Recorder();
    return *s_recorder;
}

double NowMs(const Recorder& r) {
    return std::chrono::duration<double, std::milli>(Clock::now() - r.start).count();
}

void AddEvent(Recorder& r, const char* text) {
    EventRow& e = r.events[r.eventCount++ % kEvents];
    e.atMs = NowMs(r);
    std::snprintf(e.text, sizeof(e.text), "%s", text);
}

uint8_t LevelCode(const char* label, uint8_t& isAuto) {
    isAuto = 0;
    if (label == nullptr) {
        return 0;
    }
    const std::string text(label);
    isAuto = text.find("(auto)") != std::string::npos ? 1 : 0;
    if (text.find("interpolated") != std::string::npos) {
        return 61;
    }
    return text.find("native 60") != std::string::npos ? 60 : 30;
}

void Dump(Recorder& r) {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char name[64];
    std::strftime(name, sizeof(name), "glitch-%Y%m%d-%H%M%S.csv", &local);
    std::error_code ec;
    std::filesystem::path dir = RuntimeCrash::RunLogDirectory().parent_path();
    if (dir.empty()) {
        dir = RuntimeCrash::RunLogDirectory();
    }
    std::filesystem::create_directories(dir, ec);
    const std::filesystem::path path = dir / name;
    std::FILE* f = std::fopen(path.string().c_str(), "w");
    if (f == nullptr) {
        RT_LOGF("glitch", "F7: could not write %s%c", path.string().c_str(), 10);
        return;
    }
    const double dumpAt = NowMs(r);
    std::fprintf(f, "# glitch recorder, F7 pressed %.0f ms after the game started; times below are ms before that press\n",
                 dumpAt);
    std::fprintf(f, "# level: 0 = not a split-screen race, 60 = native 60, 61 = 30 interpolated to 60, 30 = plain 30\n");
    std::fprintf(f, "section,ms_before_press,interval_ms,work_ms,end_frame_ms,slack_ms,retraces_elapsed,retraces_per_frame,"
                    "missed,in_race,eight_view_in_race,level,auto,interpolation_fps,msaa,presented_fps,generated_fps,draw_calls,uniform_bytes,"
                    "queued_pipelines,skipped_draws_total,skipped_slots_total,late_seal_drops_total,slot_reductions_total,"
                    "longest_map_ms,longest_wait_ms,video_used_mib,video_budget_mib,system_used_mib,system_budget_mib\n");
    const size_t frames = r.frameCount < kFrames ? r.frameCount : kFrames;
    for (size_t i = r.frameCount - frames; i < r.frameCount; ++i) {
        const FrameRow& x = r.frames[i % kFrames];
        std::fprintf(f, "frame,%.1f,%.2f,%.2f,%.2f,%.2f,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%llu,%llu,%llu,%.2f,%.2f,%u,%u,%u,%u\n",
                     dumpAt - x.atMs, x.intervalMs, x.workMs, x.endFrameMs, x.slackMs, x.retracesElapsed,
                     x.retracesPerFrame, x.missed, x.inRace, x.eightViewInRace, x.level, x.levelAuto, x.interpolationFps, x.msaa,
                     x.presented, x.generated, x.drawCalls, x.uniformBytes, x.queuedPipelines, x.skippedDraws,
                     static_cast<unsigned long long>(x.skippedSlots), static_cast<unsigned long long>(x.lateSealDrops),
                     static_cast<unsigned long long>(x.slotReductions), x.longestMapMs, x.longestWaitMs, x.videoUsedMiB,
                     x.videoBudgetMiB, x.systemUsedMiB, x.systemBudgetMiB);
    }
    std::fprintf(f, "section,ms_before_press,text\n");
    const size_t events = r.eventCount < kEvents ? r.eventCount : kEvents;
    for (size_t i = r.eventCount - events; i < r.eventCount; ++i) {
        const EventRow& e = r.events[i % kEvents];
        std::fprintf(f, "event,%.1f,\"%s\"\n", dumpAt - e.atMs, e.text);
    }
    // aurora's own record of what reached the display: every present, real or generated.
    static std::array<AuroraPresentSample, 2048> s_presents;
    const uint32_t presents = aurora_get_present_history(s_presents.data(), static_cast<uint32_t>(s_presents.size()));
    const uint64_t pressNanos = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count());
    std::fprintf(f, "section,ms_before_press,interval_ms,wait_ms,late_ms,slack_ms,wake_late_ms,generated,duplicated\n");
    for (uint32_t i = 0; i < presents; ++i) {
        const AuroraPresentSample& p = s_presents[i];
        std::fprintf(f, "present,%.1f,%.2f,%.2f,%.2f,%.2f,%.2f,%u,%u\n",
                     (static_cast<double>(pressNanos) - static_cast<double>(p.presentedAtNanos)) / 1e6, p.intervalMs,
                     p.waitMs, p.lateMs, p.slackMs, p.wakeLateMs, p.interpolated, p.duplicated);
    }
    // aurora's graphics events (swapchain/surface, render targets made again, uniform resizes, device lost).
    static std::array<AuroraGfxEvent, 64> s_gfxEvents;
    const uint32_t gfxEvents = aurora_get_gfx_events(s_gfxEvents.data(), static_cast<uint32_t>(s_gfxEvents.size()));
    std::fprintf(f, "section,ms_before_press,text\n");
    for (uint32_t i = 0; i < gfxEvents; ++i) {
        const AuroraGfxEvent& e = s_gfxEvents[i];
        std::fprintf(f, "gfx_event,%.1f,\"%s\"\n",
                     (static_cast<double>(pressNanos) - static_cast<double>(e.atNanos)) / 1e6, e.text);
    }
    // The last finished frame's bloom, one row a screen (pass 0): rect in render-target pixels, the game's
    // threshold, and aurora's bloom options and racer light parts for it.
    static std::array<AuroraBloomCell, 16> s_cells;
    const uint32_t cells = aurora_get_bloom_cells(s_cells.data(), static_cast<uint32_t>(s_cells.size()));
    std::fprintf(f, "section,index,x,y,width,height,threshold,soft_threshold,modern_blur,racer_mask,lightmap_mode,crisp\n");
    for (uint32_t i = 0; i < cells; ++i) {
        const AuroraBloomCell& c = s_cells[i];
        std::fprintf(f, "bloom_cell,%u,%d,%d,%d,%d,%.3f,%u,%u,%u,%u,%u\n", i, c.x, c.y, c.width, c.height, c.threshold,
                     c.softThreshold, c.modernBlur, c.racerMask, c.lightmapMode, c.crispLightmaps);
    }
    std::fclose(f);
    ++r.dumps;
    RT_LOGF("glitch", "F7: wrote %s (%zu frames, %zu events, %u presents, %u gfx events, %u bloom cells)%c", path.string().c_str(), frames, events,
            presents, gfxEvents, cells, 10);
    char note[96];
    std::snprintf(note, sizeof(note), "F7 pressed (dump %u)", r.dumps);
    AddEvent(r, note);
}
} // namespace

// Any thread's rare notes would need a lock; these come from the game thread only (level switches, scene
// changes), as do the frames.
void GlitchRecorderEvent(const char* format, ...) {
    if (!Enabled()) {
        return;
    }
    char text[160];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    AddEvent(R(), text);
}

// vi.cpp, once per drawn game frame (the paced present path), before the frame is handed to aurora.
void GlitchRecorderFrame(float workMs, float slackMs, uint32_t retracesElapsed, bool missed) {
    if (!Enabled()) {
        return;
    }
    Recorder& r = R();
    const auto now = Clock::now();
    FrameRow& x = r.frames[r.frameCount++ % kFrames];
    x = {};
    x.atMs = std::chrono::duration<double, std::milli>(now - r.start).count();
    x.intervalMs = r.lastFrame == Clock::time_point{}
                       ? 0.0f
                       : std::chrono::duration<float, std::milli>(now - r.lastFrame).count();
    r.lastFrame = now;
    x.workMs = workMs;
    x.endFrameMs = r.lastEndFrameMs;
    x.slackMs = slackMs;
    x.retracesElapsed = static_cast<uint8_t>(retracesElapsed > 255 ? 255 : retracesElapsed);
    x.retracesPerFrame = static_cast<uint8_t>(GameRetracesPerFrame());
    x.missed = missed ? 1 : 0;
    x.inRace = FrameRateInRace() ? 1 : 0;
    x.eightViewInRace = g_inRaceScene ? 1 : 0;
    x.level = LevelCode(SplitScreenFrameRateLabel(), x.levelAuto);
    x.interpolationFps = static_cast<uint16_t>(aurora_get_frame_interpolation_fps());
    x.msaa = static_cast<uint8_t>(aurora_get_msaa());
    if (const AuroraStats* stats = aurora_get_stats()) {
        x.presented = stats->presentedFrameCount;
        x.generated = stats->interpolatedFrameCount;
        x.drawCalls = stats->drawCallCount;
        x.uniformBytes = stats->lastUniformSize;
        x.longestMapMs = static_cast<float>(stats->longestMapUs) / 1000.0f;
        x.longestWaitMs = static_cast<float>(stats->longestProducerWaitUs) / 1000.0f;
        x.videoUsedMiB = stats->videoMemoryUsageMiB;
        x.videoBudgetMiB = stats->videoMemoryBudgetMiB;
        x.systemUsedMiB = stats->systemMemoryUsageMiB;
        x.systemBudgetMiB = stats->systemMemoryBudgetMiB;
    }
    x.queuedPipelines = aurora_get_queued_pipeline_count();
    x.skippedDraws = aurora_get_skipped_draw_count();
    x.skippedSlots = aurora_get_skipped_interpolation_slots();
    AuroraFrameInterpolationDiagnostics d{};
    aurora_get_frame_interpolation_diagnostics(&d);
    x.lateSealDrops = d.lateSealDrops;
    x.slotReductions = d.slotReductions;

    // Changes worth a line of their own.
    if (x.msaa != r.lastMsaa) {
        if (r.lastMsaa != 0) {
            GlitchRecorderEvent("MSAA %u -> %u (render targets made again)", r.lastMsaa, x.msaa);
        }
        r.lastMsaa = x.msaa;
    }
    if (x.interpolationFps != r.lastInterpolation) {
        if (r.lastInterpolation != 0xFFFF) {
            GlitchRecorderEvent("interpolation target %u -> %u (in race %u, game draws every %u retraces)",
                                r.lastInterpolation, x.interpolationFps, x.inRace, x.retracesPerFrame);
        }
        r.lastInterpolation = x.interpolationFps;
    }
    if (x.inRace != r.lastInRace) {
        if (r.lastInRace != 0xFF) {
            GlitchRecorderEvent("race scene check: %s", x.inRace ? "in a race" : "not in a race (menu rule: no interpolation)");
        }
        r.lastInRace = x.inRace;
    }
    if (x.retracesPerFrame != r.lastRetraces) {
        if (r.lastRetraces != 0) {
            GlitchRecorderEvent("game draws every %u retrace(s) (was %u)", x.retracesPerFrame, r.lastRetraces);
        }
        r.lastRetraces = x.retracesPerFrame;
    }

    // F7, on its press (read here so no other file needs a key handler).
    int keys = 0;
    const bool* state = SDL_GetKeyboardState(&keys);
    const bool down = state != nullptr && keys > SDL_SCANCODE_F7 && state[SDL_SCANCODE_F7];
    if (down && !r.keyDown) {
        Dump(r);
    }
    r.keyDown = down;
    // MKW_GLITCH_RECORDER=<frame> (testing, where no key can be pressed): one dump at that drawn frame.
    static const size_t s_testFrame = [] {
        const char* v = EnvSwitches::Get("MKW_GLITCH_RECORDER");
        return v != nullptr ? static_cast<size_t>(std::strtoul(v, nullptr, 10)) : size_t{0};
    }();
    if (s_testFrame > 1 && r.frameCount == s_testFrame) {
        Dump(r);
    }
}

// vi.cpp: how long handing the frame to aurora took (shown on the next frame's row).
void GlitchRecorderEndFrame(float endFrameMs) {
    if (Enabled()) {
        R().lastEndFrameMs = endFrameMs;
    }
}
