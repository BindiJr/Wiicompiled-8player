#include "perf_stats.h"
#include "env_switches.h"
#include "perf_sampler.h"

#include "runtime_log.h"

#include <aurora/gfx.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>

#if defined(_WIN32)
#include <intrin.h>
#include <windows.h>
#endif

// aurora: nanoseconds aurora's render worker spent busy (WiiCompiled 8-player fork).
extern "C" uint64_t aurora_get_render_worker_busy_ns();

namespace PerfStats {
namespace {

using Clock = std::chrono::steady_clock;

constexpr size_t kWindow = 240;
constexpr size_t kSiteCount = static_cast<size_t>(WaitSite::Count);
constexpr std::array<const char*, kSiteCount> kSiteNames{
    "Other", "GXDrawDone", "GXGetVtx", "EndFrameSync",
    "BeginFrameSync", "FrameSlot", "VI", "AudioJoin", "GxRingBackpressure", "BeginFrameWindow", "Events",
};

thread_local Clock::duration t_wait{};

struct SiteTotals {
    std::atomic<uint64_t> count{0};
    std::atomic<int64_t> ns{0};
};
std::array<SiteTotals, kSiteCount> g_sites;

// MKW_PERF_STATS=2 counters (GX worker busy time, its aurora frame begin/end share), cumulative.
std::atomic<int64_t> g_gxBusyNs{0};
std::atomic<int64_t> g_gxBeginNs{0};
std::atomic<int64_t> g_gxEndNs{0};

double NsToMs(int64_t ns) { return static_cast<double>(ns) / 1e6; }

// Last GX worker ThreadCpuTicks(), or -1 before its first frame.
std::atomic<int64_t> g_gxWorkerCpuTicks{-1};

struct FrameWindow {
    Clock::time_point last{};
    std::array<double, kWindow> busyMs{};
    std::array<double, kWindow> wallMs{};
    size_t count = 0;
    // MKW_PERF_STATS=2 counter values at the start of the window.
    int64_t gxBusy = 0, gxBegin = 0, gxEnd = 0;
    uint64_t renderBusy = 0;
    Clock::time_point logged{};
    int64_t loggedTsc = 0;
    int64_t gameCpuTicks = -1;
    int64_t gxWorkerCpuTicks = -1;
};

FrameWindow g_window;

std::atomic_bool g_overlayEnabled{false};

// Guest frame history for the debug overlay. Written by the game thread, read by the overlay.
std::mutex g_historyMutex;
std::array<FrameSample, kFrameHistorySize> g_history{};
size_t g_historyWriteIndex = 0;
size_t g_historyCount = 0;
Clock::time_point g_historyLast{};

// MKW_PERF_STATS: 0 off, 1 the summary, 2 (or more) also the per-thread breakdown.
int Level() noexcept {
    static const int level = [] {
        const char* value = EnvSwitches::Get("MKW_PERF_STATS");
        if (value == nullptr || std::strcmp(value, "0") == 0) {
            return 0;
        }
        return std::atoi(value) >= 2 ? 2 : 1;
    }();
    return level;
}

bool LoggingEnabled() noexcept { return Level() > 0; }

void StartDetailCounters() noexcept {
    g_window.gxBusy = g_gxBusyNs.load(std::memory_order_relaxed);
    g_window.gxBegin = g_gxBeginNs.load(std::memory_order_relaxed);
    g_window.gxEnd = g_gxEndNs.load(std::memory_order_relaxed);
    g_window.renderBusy = aurora_get_render_worker_busy_ns();
}

double Average(const std::array<double, kWindow>& values) noexcept {
    double sum = 0;
    for (const double v : values) {
        sum += v;
    }
    return sum / kWindow;
}

// MKW_PERF_STATS=2: per-frame averages over the window of the GX worker's and aurora's render
// worker's busy time, and the presented frame rate. Per-site waits are logged by LogWindowExtras.
void LogDetail() noexcept {
    const double n = static_cast<double>(kWindow);
    const int64_t gxBusy = g_gxBusyNs.load(std::memory_order_relaxed) - g_window.gxBusy;
    const int64_t gxBegin = g_gxBeginNs.load(std::memory_order_relaxed) - g_window.gxBegin;
    const int64_t gxEnd = g_gxEndNs.load(std::memory_order_relaxed) - g_window.gxEnd;
    const uint64_t renderBusy = aurora_get_render_worker_busy_ns() - g_window.renderBusy;
    AuroraPresentTiming timing{};
    aurora_get_present_timing(&timing);
    const AuroraStats* stats = aurora_get_stats();
    RT_LOGF("perf",
            "per frame: wall %.2f | game busy %.2f | gx worker busy %.2f (frame begin %.2f, end %.2f)"
            " | render worker busy %.2f | present %.1f fps (%.1f new) | draws %u\n",
            Average(g_window.wallMs), Average(g_window.busyMs), NsToMs(gxBusy) / n, NsToMs(gxBegin) / n,
            NsToMs(gxEnd) / n, NsToMs(static_cast<int64_t>(renderBusy)) / n, timing.framesPerSecond,
            timing.effectiveFramesPerSecond, stats != nullptr ? stats->drawCallCount : 0u);
}

// Wait time per site since the previous guest frame, summed over every thread (frame trace only).
std::array<std::atomic<int64_t>, kSiteCount> g_frameSiteNs{};

struct FrameTrace {
    std::FILE* frames = nullptr;
    std::FILE* presents = nullptr;
    Clock::time_point start{};
    uint64_t frameIndex = 0;
    uint64_t lastPresentNanos = 0;
};

FrameTrace* Trace() noexcept {
    static FrameTrace* trace = []() -> FrameTrace* {
        const char* prefix = EnvSwitches::Get("MKW_FRAME_TRACE");
        if (prefix == nullptr || *prefix == '\0') {
            return nullptr;
        }
        static FrameTrace state;
        const std::string base(prefix);
        state.frames = std::fopen((base + ".frames.csv").c_str(), "w");
        state.presents = std::fopen((base + ".presents.csv").c_str(), "w");
        if (state.frames == nullptr || state.presents == nullptr) {
            RT_LOGF("perf", "MKW_FRAME_TRACE: could not open %s.*.csv\n", prefix);
            for (std::FILE* file : {state.frames, state.presents}) {
                if (file != nullptr) {
                    std::fclose(file);
                }
            }
            return nullptr;
        }
        state.start = Clock::now();
        // Absolute steady_clock origin of t_ms, so external samplers on the same clock can be aligned.
        if (std::FILE* origin = std::fopen((base + ".origin.txt").c_str(), "w")) {
            std::fprintf(origin, "%lld\n",
                         static_cast<long long>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                    state.start.time_since_epoch())
                                                    .count()));
            std::fclose(origin);
        }
        std::fprintf(state.frames, "frame,t_ms,interval_ms,busy_ms,retraces,paced,slack_ms,endframe_ms,pace_late_ms");
        for (const char* name : kSiteNames) {
            std::fprintf(state.frames, ",w_%s", name);
        }
        std::fprintf(state.frames, "\n");
        std::fprintf(state.presents, "t_ms,interval_ms,wait_ms,interpolated,late_ms,slack_ms,wake_late_ms\n");
        return &state;
    }();
    return trace;
}

bool TraceEnabled() noexcept { return Trace() != nullptr; }

double MsSince(Clock::time_point start, uint64_t nanos) noexcept {
    const auto startNanos = std::chrono::duration_cast<std::chrono::nanoseconds>(start.time_since_epoch()).count();
    return static_cast<double>(static_cast<int64_t>(nanos) - startNanos) / 1e6;
}

void WriteTrace(Clock::time_point now, double intervalMs, double busyMs, const FrameTiming& timing) noexcept {
    FrameTrace& trace = *Trace();
    const double t = std::chrono::duration<double, std::milli>(now - trace.start).count();
    std::fprintf(trace.frames, "%llu,%.3f,%.3f,%.3f,%u,%d,%.3f,%.3f,%.3f",
                 static_cast<unsigned long long>(trace.frameIndex++), t, intervalMs, busyMs, timing.retracesElapsed,
                 timing.paced ? 1 : 0, timing.slackMs, timing.endFrameMs, timing.paceLateMs);
    for (auto& site : g_frameSiteNs) {
        std::fprintf(trace.frames, ",%.3f", static_cast<double>(site.exchange(0, std::memory_order_relaxed)) / 1e6);
    }
    std::fprintf(trace.frames, "\n");

    // Enough for a multi-frame stall at 360 FPS; the trace drops rows past this.
    static std::array<AuroraPresentSample, 256> presents{};
    const uint32_t count = aurora_get_present_history(presents.data(), static_cast<uint32_t>(presents.size()));
    for (uint32_t i = 0; i < count; ++i) {
        const auto& present = presents[i];
        if (present.presentedAtNanos <= trace.lastPresentNanos) {
            continue;
        }
        trace.lastPresentNanos = present.presentedAtNanos;
        std::fprintf(trace.presents, "%.3f,%.3f,%.3f,%u,%.3f,%.3f,%.3f\n", MsSince(trace.start, present.presentedAtNanos),
                     present.intervalMs, present.waitMs, present.interpolated, present.lateMs, present.slackMs,
                     present.wakeLateMs);
    }
    if ((trace.frameIndex & 63) == 0) {
        std::fflush(trace.frames);
        std::fflush(trace.presents);
    }
}

void RecordHistory(Clock::time_point now, Clock::duration wait, const FrameTiming& timing) noexcept {
    std::lock_guard lock(g_historyMutex);
    if (g_historyLast != Clock::time_point{}) {
        const auto interval = now - g_historyLast;
        g_history[g_historyWriteIndex] = {
            .intervalMs = std::chrono::duration<float, std::milli>(interval).count(),
            .busyMs = std::chrono::duration<float, std::milli>(interval - std::min(wait, interval)).count(),
            .missedRetrace = timing.missedRetrace,
            .slackMs = timing.slackMs,
        };
        g_historyWriteIndex = (g_historyWriteIndex + 1) % g_history.size();
        g_historyCount = std::min(g_historyCount + 1, g_history.size());
    }
    g_historyLast = now;
}

// CPU time used by the calling thread, or -1 if unavailable: TSC cycles on Windows (GetThreadTimes
// only charges whole scheduler ticks, too coarse for one window), nanoseconds elsewhere.
int64_t ThreadCpuTicks() noexcept {
#if defined(_WIN32)
    ULONG64 cycles = 0;
    return QueryThreadCycleTime(GetCurrentThread(), &cycles) ? static_cast<int64_t>(cycles) : -1;
#else
    timespec ts{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) {
        return -1;
    }
    return static_cast<int64_t>(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
#endif
}

// ThreadCpuTicks per millisecond over the window ending now, or 0 when not yet known.
double TicksPerMs(Clock::time_point now) noexcept {
#if defined(_WIN32)
    const int64_t tsc = static_cast<int64_t>(__rdtsc());
    const double ms = std::chrono::duration<double, std::milli>(now - g_window.logged).count();
    const double rate = g_window.logged != Clock::time_point{} && ms > 0 ? (tsc - g_window.loggedTsc) / ms : 0;
    g_window.logged = now;
    g_window.loggedTsc = tsc;
    return rate;
#else
    (void)now;
    return 1e6;
#endif
}

// Milliseconds per frame since the previous sample; negative when either sample is missing.
double CpuMsPerFrame(int64_t& previous, int64_t now, double ticksPerMs) noexcept {
    const bool valid = ticksPerMs > 0 && previous >= 0 && now >= previous;
    const double ms = valid ? static_cast<double>(now - previous) / ticksPerMs / kWindow : -1;
    previous = now;
    return ms;
}

void LogWindowExtras(Clock::time_point now) noexcept {
    char waits[512];
    int length = 0;
    for (size_t i = 0; i < kSiteCount; ++i) {
        const uint64_t count = g_sites[i].count.exchange(0, std::memory_order_relaxed);
        const int64_t ns = g_sites[i].ns.exchange(0, std::memory_order_relaxed);
        // A wait on another thread can land between the two exchanges, splitting its count and time
        // across windows, so report a site when either is nonzero.
        if ((count == 0 && ns == 0) || length >= static_cast<int>(sizeof(waits))) {
            continue;
        }
        length += std::snprintf(waits + length, sizeof(waits) - length, " %s %.2fx %.3fms", kSiteNames[i],
                                static_cast<double>(count) / kWindow, static_cast<double>(ns) / 1e6 / kWindow);
    }
    if (length > 0) {
        RT_LOGF("perf", "waits/frame:%s\n", waits);
    }
    const double ticksPerMs = TicksPerMs(now);
    const double gameMs = CpuMsPerFrame(g_window.gameCpuTicks, ThreadCpuTicks(), ticksPerMs);
    const double gxMs =
        CpuMsPerFrame(g_window.gxWorkerCpuTicks, g_gxWorkerCpuTicks.load(std::memory_order_relaxed), ticksPerMs);
    if (gameMs >= 0 && gxMs >= 0) {
        RT_LOGF("perf", "cpu ms/frame: game %.3f gx-worker %.3f\n", gameMs, gxMs);
    } else if (gameMs >= 0) {
        RT_LOGF("perf", "cpu ms/frame: game %.3f\n", gameMs);
    }
}

} // namespace

void FlushTrace() noexcept {
    if (FrameTrace* trace = Trace()) {
        std::fflush(trace->frames);
        std::fflush(trace->presents);
    }
}

bool Enabled() noexcept {
    return LoggingEnabled() || TraceEnabled() || g_overlayEnabled.load(std::memory_order_relaxed);
}

bool Detailed() noexcept { return Level() >= 2; }

void AddGxWorkerBusy(Clock::duration busy) noexcept {
    PerfSampler::NoteCurrentThread("gx-worker");
    g_gxBusyNs.fetch_add(std::chrono::duration_cast<std::chrono::nanoseconds>(busy).count(), std::memory_order_relaxed);
}
void AddGxWorkerFrameBegin(Clock::duration time) noexcept {
    g_gxBeginNs.fetch_add(std::chrono::duration_cast<std::chrono::nanoseconds>(time).count(), std::memory_order_relaxed);
}
void AddGxWorkerFrameEnd(Clock::duration time) noexcept {
    g_gxEndNs.fetch_add(std::chrono::duration_cast<std::chrono::nanoseconds>(time).count(), std::memory_order_relaxed);
}

void SetOverlayEnabled(bool enabled) noexcept {
    if (g_overlayEnabled.exchange(enabled, std::memory_order_relaxed) == enabled || enabled) {
        return;
    }
    // Drop the stale history so re-enabling does not graph a gap as one huge frame.
    std::lock_guard lock(g_historyMutex);
    g_historyCount = 0;
    g_historyWriteIndex = 0;
    g_historyLast = {};
}

size_t CopyFrameHistory(FrameSample* samples, size_t capacity) noexcept {
    if (samples == nullptr || capacity == 0) {
        return 0;
    }
    std::lock_guard lock(g_historyMutex);
    const size_t count = std::min(capacity, g_historyCount);
    const size_t size = g_history.size();
    const size_t first = (g_historyWriteIndex + size - count) % size;
    for (size_t i = 0; i < count; ++i) {
        samples[i] = g_history[(first + i) % size];
    }
    return count;
}

void AddWait(WaitSite site, Clock::duration wait) noexcept {
    if (site != WaitSite::Events) {
        t_wait += wait;
    }
    SiteTotals& totals = g_sites[static_cast<size_t>(site)];
    totals.count.fetch_add(1, std::memory_order_relaxed);
    const int64_t ns = std::chrono::duration_cast<std::chrono::nanoseconds>(wait).count();
    totals.ns.fetch_add(ns, std::memory_order_relaxed);
    if (TraceEnabled()) {
        g_frameSiteNs[static_cast<size_t>(site)].fetch_add(ns, std::memory_order_relaxed);
    }
}

void OnGxWorkerFrame() noexcept {
    if (LoggingEnabled()) {
        g_gxWorkerCpuTicks.store(ThreadCpuTicks(), std::memory_order_relaxed);
    }
}

void OnFramePresented(const FrameTiming& timing) noexcept {
    if (!Enabled()) {
        return;
    }
    PerfSampler::NoteCurrentThread("game");
    const auto now = Clock::now();
    const Clock::duration wait = t_wait;
    t_wait = {};
    if (g_overlayEnabled.load(std::memory_order_relaxed)) {
        RecordHistory(now, wait, timing);
    }
    if (TraceEnabled()) {
        static Clock::time_point last{};
        if (last != Clock::time_point{}) {
            const auto interval = now - last;
            WriteTrace(now, std::chrono::duration<double, std::milli>(interval).count(),
                       std::chrono::duration<double, std::milli>(interval - std::min(wait, interval)).count(), timing);
        }
        last = now;
    }
    if (!LoggingEnabled()) {
        return;
    }
    if (g_window.last == Clock::time_point{}) {
        g_window.last = now;
        StartDetailCounters();
        return;
    }
    const auto wall = now - g_window.last;
    const auto busy = wall - wait;
    g_window.last = now;
    g_window.wallMs[g_window.count] = std::chrono::duration<double, std::milli>(wall).count();
    g_window.busyMs[g_window.count++] = std::chrono::duration<double, std::milli>(busy).count();
    if (g_window.count < kWindow) {
        return;
    }
    std::array<double, kWindow> sorted = g_window.busyMs;
    std::sort(sorted.begin(), sorted.end());
    double sum = 0;
    for (const double ms : sorted) {
        sum += ms;
    }
    RT_LOGF("perf", "busy ms/frame over %zu frames: avg %.3f median %.3f p95 %.3f max %.3f\n", kWindow,
            sum / kWindow, sorted[kWindow / 2], sorted[kWindow * 95 / 100], sorted[kWindow - 1]);
    LogWindowExtras(now);
    if (Detailed()) {
        LogDetail();
    }
    StartDetailCounters();
    g_window.count = 0;
}

} // namespace PerfStats
