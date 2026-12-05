// No-op GxVtxShadow hooks for the GX tests that include runtime GX sources directly
// (gx_texture.cpp, gx_copy.cpp, gx_worker.cpp) without the vertex-state shadow itself
// (gx_vtx_shadow.cpp, which needs the whole game-thread FIFO path). The shadow only
// speeds up the game thread; none of these tests exercise it.

#include "../src/hle/gx/gx_vtx_shadow.h"

namespace GxVtxShadow {
void Invalidate(int) {}
void KeepThroughNextInline() {}
void NoteInlineCaller(void*) {}
} // namespace GxVtxShadow
