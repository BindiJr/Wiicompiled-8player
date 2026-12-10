// Host seams for mkw_gx_vtx_shadow_tests (see gx_vtx_shadow_tests.cpp).
#include "../../src/hle/gx/gx_internal.h"
#include "env_switches.h"

#include <cstdlib>

void* TestGuestToHostPtr(uint32_t addr, size_t len);

HleGxState g_hleGxState;
void* GuestToHostPtr(uint32_t addr, size_t len) { return TestGuestToHostPtr(addr, len); }

namespace GxWorker::detail {
std::atomic<bool> g_active{false};
constinit thread_local bool t_onWorker = false;
constinit thread_local int t_inlineDepth = 0;
}

// Fifo, recorded closures and the interpreter path of gx_dl.cpp: never reached by these tests.
[[noreturn]] static void NotInThisTest() { std::abort(); }

extern "C" const uint8_t kMkwGuestRegion = 0;
// The runtime's switch reads (gx_vtx_shadow.cpp, gx_dl.cpp) without its registry: the environment as is.
const char* EnvSwitches::Get(const char* name) { return std::getenv(name); }
namespace GxWorker::detail {
bool g_fifoPending = false;
void* Reserve(size_t, void (*)(void*)) { NotInThisTest(); }
void Commit() { NotInThisTest(); }
void FlushFifo() { NotInThisTest(); }
}
std::optional<TranslatedFunctionInfo> FindTranslatedFunctionByHostAddress(uintptr_t) { return std::nullopt; }
bool Memory::Contains(uint32_t, size_t) { return false; }
namespace MemoryInline {
uint8_t Read8Slow(uint32_t) { NotInThisTest(); }
uint32_t Read32Slow(uint32_t) { NotInThisTest(); }
float ReadFloat32Slow(uint32_t) { NotInThisTest(); }
}
void EnsureAuroraFrameActive() { NotInThisTest(); }
void EnsureAuroraFrameForFifoSlow() { NotInThisTest(); }
void SubmitIndexedAttribute(GXAttr, uint32_t) { NotInThisTest(); }
void GXApplyBPReg(u8, u32) { NotInThisTest(); }
void GXBegin(GXPrimitive, GXVtxFmt, u16) { NotInThisTest(); }
void GXCallDisplayList(const void*, u32) { NotInThisTest(); }
void GXGetVtxDesc(GXAttr, GXAttrType*) { NotInThisTest(); }
void GXMatrixIndex1u8(GXAttr, u8) { NotInThisTest(); }
void GXSetArray(GXAttr, const void*, u32, u8, bool) { NotInThisTest(); }
void GXSetVtxAttrFmt(GXVtxFmt, GXAttr, GXCompCnt, GXCompType, u8) { NotInThisTest(); }
void GXSetVtxDesc(GXAttr, GXAttrType) { NotInThisTest(); }
namespace MemoryInline {
uint16_t Read16Slow(uint32_t) { NotInThisTest(); }
uintptr_t g_fullPageBias[kPageCount];
uintptr_t g_fullReadablePageBias[kPageCount];
}
void GuestRegion::FatalUnknownAddress(uint32_t) noexcept { std::abort(); }
void TranslatedFunctionRegistry::Register(TranslatedFunctionInfo) {}
void SubmitAttribute(GXAttr, float*, const VtxAttrFmt&, const u32*) { NotInThisTest(); }
namespace aurora::gx::fifo {
bool submit_raw_draw(GXPrimitive, GXVtxFmt, const uint8_t*, uint16_t, uint32_t) { NotInThisTest(); }
}
GxDisplayListState g_dlRecordState;
std::atomic_bool g_auroraFrameActive{false};
std::atomic_bool g_auroraFrameHadWork{false};
bool g_alphaCompareValid = false;
void GXColor3u8(u8, u8, u8) { NotInThisTest(); }
void GXColor4u8(u8, u8, u8, u8) { NotInThisTest(); }
void GXEnd() { NotInThisTest(); }
void GXSetAlphaCompare(GXCompare, u8, GXAlphaOp, GXCompare, u8) { NotInThisTest(); }
