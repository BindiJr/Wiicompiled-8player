#include "perf_stats.h"

#include "perf_sampler.h"

#include "runtime_log.h"

#include <aurora/gfx.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>

extern "C" uint64_t aurora_get_render_worker_busy_ns();

namespace PerfStats {
namespace {

using Clock = std::chrono::steady_clock;

constexpr size_t kWindow = 240;
constexpr size_t kWaitKinds = static_cast<size_t>(Wait::Count);

thread_local std::array<Clock::duration, kWaitKinds> t_wait{};
thread_local Wait t_gxWait = Wait::GxMid;

std::atomic<int64_t> g_gxBusyNs{0};
std::atomic<int64_t> g_gxBeginNs{0};
std::atomic<int64_t> g_gxEndNs{0};

double Ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }
double NsToMs(int64_t ns) { return static_cast<double>(ns) / 1e6; }

struct FrameWindow {
    Clock::time_point last{};
    std::array<double, kWindow> busyMs{};
    std::array<double, kWindow> wallMs{};
    std::array<double, kWaitKinds> waitMsSum{};
    size_t count = 0;
    // Counter values at the start of the window.
    int64_t gxBusy = 0, gxBegin = 0, gxEnd = 0;
    uint64_t renderBusy = 0;
};

FrameWindow g_window;

int Level() noexcept {
    static const int level = [] {
        const char* value = std::getenv("MKW_PERF_STATS");
        if (value == nullptr || std::strcmp(value, "0") == 0) {
            return 0;
        }
        return std::atoi(value) >= 2 ? 2 : 1;
    }();
    return level;
}

void StartCounters() {
    g_window.gxBusy = g_gxBusyNs.load(std::memory_order_relaxed);
    g_window.gxBegin = g_gxBeginNs.load(std::memory_order_relaxed);
    g_window.gxEnd = g_gxEndNs.load(std::memory_order_relaxed);
    g_window.renderBusy = aurora_get_render_worker_busy_ns();
}

double Average(const std::array<double, kWindow>& values) {
    double sum = 0;
    for (const double v : values) {
        sum += v;
    }
    return sum / kWindow;
}

void LogDetail() {
    const double n = static_cast<double>(kWindow);
    const auto per = [n](double totalMs) { return totalMs / n; };
    const auto& w = g_window.waitMsSum;
    const int64_t gxBusy = g_gxBusyNs.load(std::memory_order_relaxed) - g_window.gxBusy;
    const int64_t gxBegin = g_gxBeginNs.load(std::memory_order_relaxed) - g_window.gxBegin;
    const int64_t gxEnd = g_gxEndNs.load(std::memory_order_relaxed) - g_window.gxEnd;
    const uint64_t renderBusy = aurora_get_render_worker_busy_ns() - g_window.renderBusy;
    AuroraPresentTiming timing{};
    aurora_get_present_timing(&timing);
    const AuroraStats* stats = aurora_get_stats();
    RT_LOGF("perf",
            "per frame: wall %.2f | game busy %.2f, waits: vi %.2f gx-mid %.2f gx-end %.2f aurora %.2f audio %.2f"
            " | gx worker busy %.2f (frame begin %.2f, end %.2f) | render worker busy %.2f"
            " | present %.1f fps (%.1f new) | draws %u\n",
            Average(g_window.wallMs), Average(g_window.busyMs), per(w[0]), per(w[1]), per(w[2]), per(w[3]),
            per(w[4]), NsToMs(gxBusy) / n, NsToMs(gxBegin) / n, NsToMs(gxEnd) / n,
            NsToMs(static_cast<int64_t>(renderBusy)) / n, timing.framesPerSecond, timing.effectiveFramesPerSecond,
            stats != nullptr ? stats->drawCallCount : 0u);
}

} // namespace

bool Enabled() noexcept { return Level() > 0; }
bool Detailed() noexcept { return Level() >= 2; }

void AddWait(Wait kind, Clock::duration wait) noexcept { t_wait[static_cast<size_t>(kind)] += wait; }

Wait CurrentGxWait() noexcept { return t_gxWait; }

GxEndScope::GxEndScope() noexcept : m_previous(t_gxWait) { t_gxWait = Wait::GxEnd; }
GxEndScope::~GxEndScope() { t_gxWait = m_previous; }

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

void OnFramePresented() noexcept {
    PerfSampler::NoteCurrentThread("game");
    if (!Enabled()) {
        return;
    }
    const auto now = Clock::now();
    const auto waits = t_wait;
    t_wait = {};
    if (g_window.last == Clock::time_point{}) {
        g_window.last = now;
        StartCounters();
        return;
    }
    Clock::duration waitTotal{};
    for (size_t i = 0; i < kWaitKinds; ++i) {
        waitTotal += waits[i];
        g_window.waitMsSum[i] += Ms(waits[i]);
    }
    const auto wall = now - g_window.last;
    g_window.last = now;
    g_window.wallMs[g_window.count] = Ms(wall);
    g_window.busyMs[g_window.count++] = Ms(wall - waitTotal);
    if (g_window.count < kWindow) {
        return;
    }
    std::array<double, kWindow> sorted = g_window.busyMs;
    std::sort(sorted.begin(), sorted.end());
    RT_LOGF("perf", "busy ms/frame over %zu frames: avg %.3f median %.3f p95 %.3f max %.3f\n", kWindow,
            Average(sorted), sorted[kWindow / 2], sorted[kWindow * 95 / 100], sorted[kWindow - 1]);
    if (Detailed()) {
        LogDetail();
    }
    g_window.count = 0;
    g_window.waitMsSum = {};
    StartCounters();
}

} // namespace PerfStats
