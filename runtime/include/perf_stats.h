#pragma once

#include <chrono>

// MKW_PERF_STATS=1: logs the game thread's busy time per presented frame, i.e. wall time minus the
// time it spends blocked on VI pacing, the GX worker or the audio mixer.
//
// MKW_PERF_STATS=2 adds a per-thread breakdown every 240 frames: where the game thread waited, how
// busy the GX worker and aurora's render worker were, and the presented frame rate.
namespace PerfStats {

enum class Wait {
    Vi,        // pacing to the VI retrace
    GxMid,     // mid-frame GX worker syncs (EFB copies, readbacks)
    GxEnd,     // the end-of-frame GX worker join
    Aurora,    // aurora_begin_frame_window
    Audio,
    Count,
};

bool Enabled() noexcept;
bool Detailed() noexcept;
void AddWait(Wait kind, std::chrono::steady_clock::duration wait) noexcept;
void OnFramePresented() noexcept;

// Category for GX worker waits on this thread (GxMid unless inside a GxEndScope).
Wait CurrentGxWait() noexcept;

// GX worker thread: time spent running records, and the part of it spent in aurora frame begin/end.
void AddGxWorkerBusy(std::chrono::steady_clock::duration busy) noexcept;
void AddGxWorkerFrameBegin(std::chrono::steady_clock::duration time) noexcept;
void AddGxWorkerFrameEnd(std::chrono::steady_clock::duration time) noexcept;

class WaitScope {
public:
    explicit WaitScope(Wait kind) noexcept
        : m_kind(kind), m_start(Enabled() ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{}) {}
    WaitScope() noexcept : WaitScope(CurrentGxWait()) {}
    ~WaitScope() {
        if (m_start != std::chrono::steady_clock::time_point{}) {
            AddWait(m_kind, std::chrono::steady_clock::now() - m_start);
        }
    }
    WaitScope(const WaitScope&) = delete;
    WaitScope& operator=(const WaitScope&) = delete;

private:
    Wait m_kind;
    std::chrono::steady_clock::time_point m_start;
};

class GxEndScope {
public:
    GxEndScope() noexcept;
    ~GxEndScope();
    GxEndScope(const GxEndScope&) = delete;
    GxEndScope& operator=(const GxEndScope&) = delete;

private:
    Wait m_previous;
};

} // namespace PerfStats
