// No-op stand-ins for the 8-player fork's game-thread helpers, for the GX tests that include runtime
// GX sources directly (gx_fifo.cpp, gx_texture.cpp, gx_copy.cpp, gx_worker.cpp) without the vertex-state
// shadow (gx_vtx_shadow.cpp, which needs the whole game-thread FIFO path) or the profiler
// (perf_stats.cpp). Both only speed up or measure the game thread; none of these tests exercise them.

#include "../src/hle/gx/gx_vtx_shadow.h"
#include "perf_stats.h"

namespace GxVtxShadow {
void OnFifoWrite(uint32_t, uint32_t) {}
void OnFifoBurst(const uint8_t*, uint32_t) {}
void Invalidate(int) {}
void KeepThroughNextInline() {}
void NoteInlineCaller(void*) {}
} // namespace GxVtxShadow

namespace PerfStats {
bool Enabled() noexcept { return false; }
bool Detailed() noexcept { return false; }
void AddWait(Wait, std::chrono::steady_clock::duration) noexcept {}
Wait CurrentGxWait() noexcept { return Wait::GxMid; }
void AddGxWorkerBusy(std::chrono::steady_clock::duration) noexcept {}
void AddGxWorkerFrameBegin(std::chrono::steady_clock::duration) noexcept {}
void AddGxWorkerFrameEnd(std::chrono::steady_clock::duration) noexcept {}
} // namespace PerfStats
