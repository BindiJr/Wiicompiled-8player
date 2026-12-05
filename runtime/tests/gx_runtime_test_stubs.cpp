// No-op stand-ins for the 8-player fork's game-thread vertex-state shadow, for the GX tests that include
// runtime GX sources directly (gx_fifo.cpp, gx_texture.cpp, gx_copy.cpp, gx_worker.cpp) without
// gx_vtx_shadow.cpp, which needs the whole game-thread FIFO path. The shadow only speeds up the game
// thread; none of these tests exercise it. (PerfStats is stubbed by gx_worker_tests.cpp itself.)

#include "../src/hle/gx/gx_vtx_shadow.h"

namespace GxVtxShadow {
bool InlineVertexSkipEnabled() { return false; }
void OnFifoWrite(uint32_t, uint32_t) {}
void OnFifoBurst(const uint8_t*, uint32_t) {}
void Invalidate(int) {}
void KeepThroughNextInline() {}
void NoteInlineCaller(void*) {}
} // namespace GxVtxShadow
