#pragma once

#include "perf_stats.h"

#include <atomic>
#include <cstring>
#include <cstddef>
#include <cstdint>
#include <new>
#include <type_traits>
#include <utility>
#include "gx_record.h"

// Dedicated GX thread (Dolphin "dual core"): the game thread records GX HLE calls in order and
// the worker executes them. While active, GX work runs on the worker except inside inline scopes,
// which run on the game thread after the worker has caught up.
namespace GxWorker {

namespace detail {
inline constexpr size_t kAlign = 16;

extern std::atomic<bool> g_active;
extern constinit thread_local bool t_onWorker;
extern constinit thread_local int t_inlineDepth;
extern bool g_fifoPending;

// Gather-pipe bytes waiting to be recorded for the worker: one tag byte (the write's size, or a burst
// tag) and the data per entry, flushed as one record when kFifoFlushBytes is reached. Game thread only.
inline constexpr size_t kFifoFlushBytes = 8 * 1024;
inline constexpr size_t kFifoCapacity = 64 * 1024;
alignas(64) inline uint8_t g_fifoBuffer[kFifoCapacity];
inline uint8_t* g_fifoCursor = g_fifoBuffer;

void* Reserve(size_t payloadSize, void (*run)(void*));
void Commit();
void FlushFifo();
} // namespace detail

// Starts the worker unless [video] gx_worker disables it. Call once Aurora is up.
void Start();
void Stop();
// Stops without running queued work; bounded, for fatal exits.
void Abandon();

inline bool Active() noexcept { return detail::g_active.load(std::memory_order_relaxed); }
inline bool OnWorker() noexcept { return detail::t_onWorker; }
// True when a GX entry point on this thread must be recorded instead of executed.
inline bool ShouldDefer() noexcept {
    return Active() && !detail::t_onWorker && detail::t_inlineDepth == 0;
}

template <typename F>
void Submit(F&& fn) {
    using Fn = std::decay_t<F>;
    static_assert(alignof(Fn) <= detail::kAlign, "over-aligned GX command");
    void (*const run)(void*) = [](void* p) {
        struct Destroy {
            Fn* f;
            ~Destroy() { f->~Fn(); }
        } guard{static_cast<Fn*>(p)};
        (*guard.f)();
    };
    if (GxRecord::Active()) {
        static const uint32_t s_typeIndex = GxRecord::RegisterSubmitName(__PRETTY_FUNCTION__);
        if (GxRecord::DryRun()) {
            // A tape in capture mode: the call is put on the tape and not sent to the worker.
            alignas(detail::kAlign) unsigned char local[sizeof(Fn)] = {};
            Fn* f = new (local) Fn(std::forward<F>(fn));
            GxRecord::TapeClosure(s_typeIndex, run, local, static_cast<uint32_t>(sizeof(Fn)),
                                  std::is_trivially_copyable_v<Fn>);
            f->~Fn();
            return;
        }
        if (detail::g_fifoPending) {
            detail::FlushFifo();
        }
        void* storage = detail::Reserve(sizeof(Fn), run);
        if (GxRecord::t_tape != nullptr) {
            std::memset(storage, 0, sizeof(Fn)); // padding bytes compare equal
        }
        new (storage) Fn(std::forward<F>(fn));
        GxRecord::NoteSubmit(s_typeIndex, storage, static_cast<uint32_t>(sizeof(Fn)));
        GxRecord::TapeClosure(s_typeIndex, run, storage, static_cast<uint32_t>(sizeof(Fn)),
                              std::is_trivially_copyable_v<Fn>);
        detail::Commit();
        return;
    }
    if (detail::g_fifoPending) {
        detail::FlushFifo();
    }
    void* storage = detail::Reserve(sizeof(Fn), run);
    new (storage) Fn(std::forward<F>(fn));
    detail::Commit();
}

// Records again a call taken from a tape (gx_record.h): the same run function and the same closure
// bytes, so the worker does exactly what it did for the recorded call. Only for trivially copyable
// closures.
inline void SubmitRecorded(void (*run)(void*), const void* closure, uint32_t size) {
    if (detail::g_fifoPending) {
        detail::FlushFifo();
    }
    void* storage = detail::Reserve(size, run);
    std::memcpy(storage, closure, size);
    detail::Commit();
}

// Records fn when deferring, otherwise runs it now. Read call-time guest memory before calling.
template <typename F>
void Run(F&& fn) {
    if (ShouldDefer()) {
        Submit(std::forward<F>(fn));
    } else {
        fn();
    }
}

// Gather-pipe writes, coalesced into one record per run of consecutive writes and replayed
// with their original sizes.
void FifoWrite(uint32_t value, uint32_t sizeBytes);

// FifoWrite's fast path: appends when the entry fits below the flush threshold; returns false (nothing
// written) when FifoWrite must handle it (it then flushes). Same bytes as FifoWrite.
inline bool FifoAppend(uint32_t value, uint32_t sizeBytes) noexcept {
    uint8_t* const at = detail::g_fifoCursor;
    if (at + 1 + sizeof(value) >= detail::g_fifoBuffer + detail::kFifoFlushBytes) {
        return false;
    }
    at[0] = static_cast<uint8_t>(sizeBytes);
    std::memcpy(at + 1, &value, sizeof(value));
    detail::g_fifoCursor = at + 1 + sizeof(value);
    detail::g_fifoPending = true;
    return true;
}
void FifoBurst(const uint8_t* data, uint32_t sizeBytes);

// Called about every millisecond while the game thread waits in Sync.
void SetWaitCallback(void (*callback)());

// Blocks until every recorded command has executed; MKW_PERF_STATS attributes the wait to site.
void Sync(PerfStats::WaitSite site = PerfStats::WaitSite::Other);

// GX entry points run inline on the game thread while inside (after a Sync), for work whose
// results the guest needs immediately.
void BeginInline(PerfStats::WaitSite site = PerfStats::WaitSite::Other);
void EndInline();

class InlineScope {
public:
    explicit InlineScope(PerfStats::WaitSite site = PerfStats::WaitSite::Other) { BeginInline(site); }
    ~InlineScope() { EndInline(); }
    InlineScope(const InlineScope&) = delete;
    InlineScope& operator=(const InlineScope&) = delete;
};

} // namespace GxWorker

// Records the enclosing call for the GX worker and returns, or falls through when it should run
// here (worker thread, inline scope, worker disabled).
#define GX_DEFER_CALL(fn, ...)                                                                     \
    do {                                                                                           \
        if (GxWorker::ShouldDefer()) {                                                             \
            GxWorker::Submit([=] { fn(__VA_ARGS__); });                                            \
            return;                                                                                \
        }                                                                                          \
    } while (false)

#define GX_DEFER_CALL0(fn)                                                                         \
    do {                                                                                           \
        if (GxWorker::ShouldDefer()) {                                                             \
            GxWorker::Submit([] { fn(); });                                                        \
            return;                                                                                \
        }                                                                                          \
    } while (false)

// Runs the rest of the enclosing function on this thread once the worker has caught up. Takes an
// optional PerfStats::WaitSite for the catch-up wait.
#define GX_SYNC_INLINE(...) GxWorker::InlineScope gxInlineScope_{__VA_ARGS__}
