#pragma once

#include "gx_internal.h"

#include <cstdint>

// Game-thread copy of the vertex descriptor and attribute formats, so GXGetVtxDesc and
// GXGetVtxAttrFmt can answer without draining the GX worker.
//
// Why: nw4r::ef::DrawStrategyImpl::SetupGP asks for the POS/NRM/TEX0 descriptors and formats
// (3 + 3 calls) before every particle emitter's draw, to write a few vertices in the current
// layout. Each answer used to Sync with the worker (wait for every recorded command to run), so
// the game thread stalled once per emitter: about 5 ms per frame with 8 screens.
//
// How it stays exact: the copy is filled from the worker's state after a Sync, then follows the
// descriptor/format setters the game thread records (the worker replays the same calls in the same
// order). Display lists and gather-pipe commands are parsed on the game thread and their vertex
// register loads applied to the copy too. Anything else that could change that state on the worker makes the copy invalid
// until the next Sync: a display list the walk can't follow, gather-pipe bytes other than the
// vertex data of an open GXBegin, DrawSphere, and inline (synced) GX work on the game thread.
//
// MKW_GX_VTX_SHADOW=0 turns it off (every query syncs, as before). MKW_GX_VTX_SHADOW=check answers
// from the worker's state as before but also compares the copy and logs any difference, plus
// hit/miss counts every 200000 queries.
namespace GxVtxShadow {

// Mirrors whether the copy is valid (set only where the copy itself is filled or dropped). While it's
// false the FIFO hooks below have nothing to do, so the gather-pipe write path skips calling them.
inline bool g_copyValid = false;

// Called by the setters on whichever thread they run; they act only on the game thread.
void OnSetVtxDesc(uint32_t attr, uint32_t type);
void OnClearVtxDesc();
void OnSetVtxAttrFmt(uint32_t vf, uint32_t attr, uint32_t cnt, uint32_t type, uint32_t frac);
void OnBegin(uint32_t vf, uint32_t vertexCount);
void OnEnd();
// Gather-pipe bytes recorded for the worker (a write of the low `sizeBytes` bytes of `value`,
// big-endian, or a burst).
void OnFifoWrite(uint32_t value, uint32_t sizeBytes);
// The copy's gather-pipe position: whether vertex data (or an XF payload) is being skipped, and how
// many bytes of it are still expected. Game thread only; meaningful while the copy is valid.
inline bool g_inPrimitive = false;
inline uint64_t g_primitiveBytesLeft = 0;
// OnFifoWrite's commonest case, for the write path to run inline on the game thread: the write is
// vertex data of the open primitive. Returns false (nothing changed) when OnFifoWrite must run.
// MKW_GX_VTX_SHADOW_INLINE=0 always returns false.
bool InlineVertexSkipEnabled();
// Set from InlineVertexSkipEnabled() by GX__Init (gx_init.cpp), after EnvSwitches::Apply: as a static
// initializer it read its switch before main, ahead of the registry.
inline bool g_inlineVertexSkip = true;
inline bool TrySkipVertexWrite(uint32_t sizeBytes) noexcept {
    const uint32_t count = sizeBytes == 0 || sizeBytes > 4 ? 4u : sizeBytes;
    if (g_inlineVertexSkip && g_inPrimitive && count <= g_primitiveBytesLeft) {
        g_primitiveBytesLeft -= count;
        if (g_primitiveBytesLeft == 0) {
            g_inPrimitive = false;
        }
        return true;
    }
    return false;
}
void OnFifoBurst(const uint8_t* data, uint32_t sizeBytes);
// Why the copy was dropped (counted in check mode's log, to see what costs the remaining syncs).
enum DropReason : int {
    kDropOther = 0,
    kDropInlineScope,       // inline (synced) GX work on the game thread
    kDropSetterNotRecorded, // a setter ran inline / without the worker
    kDropFifoOutsideBegin,  // gather-pipe bytes with no GXBegin open
    kDropFifoPastBegin,     // more gather-pipe bytes than the open GXBegin's vertices
    kDropFifoInline,        // gather-pipe bytes executed directly
    kDropDlNotFollowed,     // display list while following is off, or while recording a list
    kDropDlWalkFailed,      // display list the walk couldn't follow
    kDropDlInline,          // display list executed directly
    kDropBeginInDl,         // GXBegin while recording a display list
    kDropSphere,
    kDropBadFormat,
    kDropWorkerMidCommand,  // after a sync the worker was inside a primitive or command: no refill
    kDropPartialEnd,        // GXEnd with part of a vertex still expected (the worker keeps those bytes)
    kDropReasonCount,
};

// Recorded work that may change the vertex state some other way.
void Invalidate(int reason = kDropOther);
// The next inline scope on this thread does not change the vertex state (the caller only reads
// state or issues a framebuffer copy), so it keeps the copy. Call right before GX_SYNC_INLINE.
void KeepThroughNextInline();
// Check mode: which GX entry point opened the inline scope that is about to drop the copy.
void NoteInlineCaller(void* returnAddress);

// Display lists (gx_dl.cpp walks each one on the game thread when the copy can follow it):
// the worker leaves the vertex state at "before the list + the list's CP register writes, in
// stream order", so the copy applies the same writes, decoded by the same GxCpDecode functions.
bool CanFollowDisplayList();
void ApplyDisplayListCpWrite(uint8_t reg, uint32_t value);
// Bytes per vertex in format `vf` for the copy's current state (CalcDLVertexSize's sizing), or
// kInvalidVertexSize when an attribute's type is out of range (the walk must then fail).
inline constexpr uint32_t kInvalidVertexSize = 0xFFFFFFFFu;
uint32_t DisplayListVertexSize(uint32_t vf);
// Follows one display list (gx_dl.cpp): walks it and applies its vertex register loads, or drops
// the copy. Used for GXCallDisplayList and for call-list commands in the gather pipe.
void FollowDisplayList(uint32_t listAddr, uint32_t nbytes);

// Queries. Return true and fill the answer when the copy can answer on this thread.
bool TryGetVtxDesc(uint32_t attr, GXAttrType& type);
bool TryGetVtxAttrFmt(uint32_t vf, uint32_t attr, VtxAttrFmt& fmt);

// Before a query syncs (check mode keeps what the copy would have answered: the sync's inline
// scope drops the copy).
void BeforeSync();
// After a query synced (worker idle, state current): refill the copy from g_hleGxState, and in
// check mode compare what the copy would have answered. `canTrack` is GxWorker::ShouldDefer() as
// it was before the query's inline scope.
void AfterSyncedVtxDesc(bool canTrack, uint32_t attr, GXAttrType answer);
void AfterSyncedVtxAttrFmt(bool canTrack, uint32_t vf, uint32_t attr, const VtxAttrFmt& answer);

} // namespace GxVtxShadow
