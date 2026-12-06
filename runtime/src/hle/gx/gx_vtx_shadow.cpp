// gx_vtx_shadow.cpp - game-thread copy of the vertex descriptor/formats (see gx_vtx_shadow.h).
#include "gx_vtx_shadow.h"
#include "env_switches.h"

#include "gx_cp_decode.h"
#include "gx_stream_common.h"
#include "gx_worker.h"
#include "abi_bridge.h"
#include "runtime_log.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <unordered_map>

namespace GxVtxShadow {
// Named here so the file also builds outside a unity build (mkw_gx_vtx_shadow_tests).
using GxStream::DirectAttrByteSize;
using GxStream::IsDrawOpcode;
using GxStream::NormalIndexCount;

namespace {

enum class Mode { Off, On, Check };

Mode GetMode() {
    static const Mode mode = [] {
        const char* v = EnvSwitches::Get("MKW_GX_VTX_SHADOW");
        if (v != nullptr && std::strcmp(v, "0") == 0) {
            return Mode::Off;
        }
        if (v != nullptr && std::strcmp(v, "check") == 0) {
            RT_LOGF(RT_TAG_GX, "vertex state copy: check mode\n");
            return Mode::Check;
        }
        return Mode::On;
    }();
    return mode;
}

constexpr uint32_t kAttrs = 26;

struct Shadow {
    std::thread::id owner{};
    bool valid = false;
    // Plain arrays, the shape GxCpDecode's decoders take.
    GXAttrType desc[kAttrs]{};
    VtxAttrFmt fmt[8][kAttrs]{};
    // Gather-pipe parsing (only while valid). Vertex bytes still expected for the open primitive
    // (from the GXBegin hook or a draw command in the stream), then commands, as the worker reads
    // them: a command is collected in `cmd` until its length is known and complete.
    // (Whether a primitive is open and how many of its bytes are still expected live in the header,
    // g_inPrimitive / g_primitiveBytesLeft, so the gather-pipe write path can test them inline.)
    uint8_t cmd[9]{};
    uint32_t cmdLen = 0;
};
Shadow g_shadow;
// Check mode: the copy as it was when the current query started.
Shadow g_checkCopy;
bool g_checkUsable = false;

struct Stats {
    uint64_t notRecording = 0; // check mode: why the copy could not answer
    uint64_t invalid = 0;
    uint64_t otherThread = 0;
    uint64_t refills = 0;
    uint64_t queries = 0;
    uint64_t hits = 0;
    uint64_t mismatches = 0;
    uint64_t missBy[kDropReasonCount] = {}; // check mode: misses by the reason the copy was dropped
};
int g_lastDrop = kDropOther;
// Check mode: the inline scope's caller behind the last drop, and misses counted by it.
void* g_lastInlineCaller = nullptr;
void* g_pendingInlineCaller = nullptr;
bool g_keepThroughInline = false;
std::unordered_map<uintptr_t, uint64_t> g_missByInlineCaller;

Stats g_stats;

uint32_t CanonicalAttr(uint32_t attr) { return attr == GX_VA_NBT ? GX_VA_NRM : attr; }

// The game thread recording for the worker, as opposed to the worker itself, an inline scope, or
// no worker at all.
bool Recording() { return GxWorker::ShouldDefer(); }

bool UsableHere() { return g_shadow.valid && g_shadow.owner == std::this_thread::get_id(); }

void Drop(int reason) {
    if (g_shadow.valid) {
        g_lastDrop = reason;
        g_lastInlineCaller = reason == kDropInlineScope ? g_pendingInlineCaller : nullptr;
    }
    g_shadow.valid = false;
    g_copyValid = false;
    g_inPrimitive = false;
    g_shadow.cmdLen = 0;
}

// A setter ran: mirror it when recording on the owner thread, else the copy no longer follows.
template <typename F>
void Follow(F&& apply) {
    if (GxWorker::OnWorker()) {
        return;
    }
    if (!Recording()) {
        Drop(kDropSetterNotRecorded);
        return;
    }
    if (!UsableHere()) {
        Drop(kDropOther);
        return;
    }
    apply();
}

// Same sizing as CalcDLVertexSize (gx_dl.cpp), on the copy. False when an attribute has a type
// outside GX_NONE..GX_INDEX16: the worker's parser skips such an attribute without finishing the
// vertex, so its primitive outlives any size the copy could compute (audit C2).
bool VertexSize(uint32_t vf, uint64_t& size) {
    size = 0;
    for (uint32_t attr = 0; attr < kAttrs; ++attr) {
        const GXAttrType type = g_shadow.desc[attr];
        if (type == GX_NONE) {
            continue;
        }
        const VtxAttrFmt& f = g_shadow.fmt[vf][attr];
        if (type == GX_INDEX8) {
            size += (attr == GX_VA_NRM) ? NormalIndexCount(f) : 1u;
        } else if (type == GX_INDEX16) {
            size += ((attr == GX_VA_NRM) ? NormalIndexCount(f) : 1u) * 2u;
        } else if (type == GX_DIRECT) {
            size += DirectAttrByteSize(static_cast<GXAttr>(attr), f, /*matrixAttrIsOneByte=*/true,
                                       /*fallbackComps=*/0u);
        } else {
            return false;
        }
    }
    return true;
}

// The open primitive's payload: `count` vertices of format `vf`, or a drop when the copy can't size it.
void StartPrimitive(uint32_t vf, uint32_t count) {
    uint64_t size = 0;
    if (!VertexSize(vf, size)) {
        Drop(kDropBadFormat);
        return;
    }
    g_primitiveBytesLeft = size * count;
    g_inPrimitive = g_primitiveBytesLeft != 0;
}

void Refill() {
    ++g_stats.refills;
    // The gather-pipe parse starts between commands: only refill when the worker is too (no
    // primitive's vertices outstanding, no partial command buffered).
    if (g_hleGxState.vertsRemaining != 0 || g_hleGxState.fifoDirectBytesRemaining != 0 ||
        g_hleGxState.fifoByteCount > g_hleGxState.fifoReadOffset) {
        Drop(kDropOther);
        g_lastDrop = kDropWorkerMidCommand;
        if (GetMode() == Mode::Check) {
            static int s_logged = 0;
            if (s_logged++ < 8) {
                RT_LOGF(RT_TAG_GX, "vertex state copy: no refill: verts %u, direct bytes %u, fifo %zu/%zu, inBegin %d\n",
                        g_hleGxState.vertsRemaining, g_hleGxState.fifoDirectBytesRemaining,
                        g_hleGxState.fifoReadOffset, g_hleGxState.fifoByteCount, g_hleGxState.inBegin ? 1 : 0);
            }
        }
        return;
    }
    g_shadow.owner = std::this_thread::get_id();
    for (uint32_t a = 0; a < kAttrs; ++a) {
        g_shadow.desc[a] = g_hleGxState.vtxDesc[a];
        for (uint32_t vf = 0; vf < 8; ++vf) {
            g_shadow.fmt[vf][a] = g_hleGxState.vtxAttrFmt[vf][a];
        }
    }
    g_inPrimitive = false;
    g_shadow.cmdLen = 0;
    g_shadow.valid = true;
    g_copyValid = true;
}

void CountQuery(bool hit) {
    ++g_stats.queries;
    if (hit) {
        ++g_stats.hits;
    }
    if ((GetMode() == Mode::Check && g_stats.queries % 200000 == 0) || g_stats.queries % 2000000 == 0) {
        RT_LOGF(RT_TAG_GX,
                "vertex state copy: %llu queries, %llu answerable from the copy, %llu mismatches"
                " (not recording %llu, invalid %llu, other thread %llu, refills %llu)\n",
                static_cast<unsigned long long>(g_stats.queries), static_cast<unsigned long long>(g_stats.hits),
                static_cast<unsigned long long>(g_stats.mismatches),
                static_cast<unsigned long long>(g_stats.notRecording),
                static_cast<unsigned long long>(g_stats.invalid),
                static_cast<unsigned long long>(g_stats.otherThread),
                static_cast<unsigned long long>(g_stats.refills));
        if (GetMode() == Mode::Check) {
            static const char* const kNames[kDropReasonCount] = {
                "other", "inline scope", "setter not recorded", "fifo outside begin", "fifo past begin",
                "fifo inline", "dl not followed", "dl walk failed", "dl inline", "begin in dl", "sphere",
                "bad format", "worker mid-command", "partial vertex at end"};
            char text[512];
            int at = 0;
            for (int i = 0; i < kDropReasonCount; ++i) {
                if (g_stats.missBy[i] != 0 && at < static_cast<int>(sizeof(text)) - 64) {
                    at += std::snprintf(text + at, sizeof(text) - at, " %s %llu,", kNames[i],
                                        static_cast<unsigned long long>(g_stats.missBy[i]));
                }
            }
            text[at] = 0;
            RT_LOGF(RT_TAG_GX, "vertex state copy: misses after a drop by:%s\n", text);
            // Which GX entry points' inline scopes caused them (by name from the function registry).
            std::unordered_map<std::string, uint64_t> byName;
            for (const auto& [addr, n] : g_missByInlineCaller) {
                const auto info = FindTranslatedFunctionByHostAddress(addr);
                byName[info ? std::string(info->name) : std::string("?")] += n;
            }
            for (const auto& [name, n] : byName) {
                RT_LOGF(RT_TAG_GX, "vertex state copy:   inline scope from %s: %llu\n", name.c_str(),
                        static_cast<unsigned long long>(n));
            }
        }
    }
}

void ReportMismatch(const char* what, uint32_t vf, uint32_t attr, uint32_t copy, uint32_t truth) {
    ++g_stats.mismatches;
    if (g_stats.mismatches <= 20) {
        RT_LOGF(RT_TAG_GX, "vertex state copy MISMATCH: %s vf %u attr %u copy %u worker %u\n", what, vf, attr, copy,
                truth);
    }
}

} // namespace

void OnSetVtxDesc(uint32_t a, uint32_t t) {
    Follow([&] {
        const uint32_t attr = CanonicalAttr(a);
        if (attr >= kAttrs || attr == GX_VA_NULL) {
            return;
        }
        g_shadow.desc[attr] = static_cast<GXAttrType>(t);
        if (a == GX_VA_NBT) {
            g_shadow.desc[GX_VA_NBT] = GX_NONE;
        }
    });
}

void OnClearVtxDesc() {
    Follow([] { std::fill(std::begin(g_shadow.desc), std::end(g_shadow.desc), GX_NONE); });
}

void OnSetVtxAttrFmt(uint32_t vf, uint32_t a, uint32_t c, uint32_t t, uint32_t fr) {
    Follow([&] {
        const uint32_t attr = CanonicalAttr(a);
        if (vf < 8 && attr < kAttrs) {
            g_shadow.fmt[vf][attr].cnt = static_cast<GXCompCnt>(c);
            g_shadow.fmt[vf][attr].type = static_cast<GXCompType>(t);
            g_shadow.fmt[vf][attr].frac = static_cast<u8>(fr);
            if (a == GX_VA_NBT) {
                g_shadow.fmt[vf][GX_VA_NBT] = {};
            }
        }
    });
}

void OnBegin(uint32_t vf, uint32_t vertexCount) {
    Follow([&] {
        if (vf >= 8) {
            Drop(kDropBadFormat);
            return;
        }
        if (g_shadow.cmdLen != 0) {
            Drop(kDropFifoOutsideBegin);
            return;
        }
        StartPrimitive(vf, vertexCount);
    });
}

void OnEnd() {
    if (GxWorker::OnWorker()) {
        return;
    }
    // GXEnd with part of the payload still expected: the worker's GX__End keeps the partial vertex
    // bytes (fifoByteCount) and parses them as commands, so the copy can't follow it (audit C2).
    if (g_inPrimitive && g_primitiveBytesLeft != 0) {
        Drop(kDropPartialEnd);
        return;
    }
    g_inPrimitive = false;
}

bool WholeCommandsEnabled() {
    static const bool enabled = [] {
        const char* v = EnvSwitches::Get("MKW_GX_VTX_SHADOW_FAST");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    return enabled;
}

// Feeds gather-pipe bytes recorded for the worker through the same command framing the worker
// uses (WalkDisplayList's lengths): vertex data and XF payloads are skipped, CP vertex register
// loads are applied to the copy, BP/XF/indexed loads don't touch it. Anything else drops it.
void FeedFifo(const uint8_t* p, uint32_t n) {
    while (n != 0 && g_shadow.valid) {
        if (g_inPrimitive) {
            const uint64_t take = std::min<uint64_t>(n, g_primitiveBytesLeft);
            g_primitiveBytesLeft -= take;
            p += take;
            n -= static_cast<uint32_t>(take);
            if (g_primitiveBytesLeft == 0) {
                g_inPrimitive = false;
            }
            continue;
        }
        // A whole command at the start of what is left: frame it in one step. Same result as
        // collecting it byte by byte below, which still handles commands split across calls and
        // every other opcode. Bursts carry tens of thousands of register loads per frame, and the
        // byte-by-byte path was about 0.7 ms of game-thread time per frame at 8 screens.
        // MKW_GX_VTX_SHADOW_FAST=0 turns this off.
        if (g_shadow.cmdLen == 0 && WholeCommandsEnabled()) {
            const uint8_t c0 = *p;
            const uint8_t op0 = c0 & GxCmd::GX_OPCODE_MASK_CMD;
            if (c0 == GxCmd::GX_NOP_CMD) {
                ++p;
                --n;
                continue;
            }
            if (c0 == GxCmd::GX_LOAD_BP_REG_CMD ||
                (op0 >= GxCmd::GX_LOAD_INDX_A_CMD && op0 <= GxCmd::GX_LOAD_INDX_D_CMD)) {
                if (n >= 5) {
                    p += 5;
                    n -= 5;
                    continue;
                }
            } else if (op0 == GxCmd::GX_LOAD_CP_REG_CMD) {
                if (n >= 6) {
                    const uint32_t value = (uint32_t{p[2]} << 24) | (uint32_t{p[3]} << 16) | (uint32_t{p[4]} << 8) | p[5];
                    GxCpDecode::DecodeVtxCpRegWrite(g_shadow.desc, g_shadow.fmt, p[1], value);
                    p += 6;
                    n -= 6;
                    continue;
                }
            } else if (op0 == GxCmd::GX_LOAD_XF_REG_CMD) {
                if (n >= 5) {
                    const uint32_t count = (uint32_t{p[1]} << 8) | p[2];
                    g_inPrimitive = true;
                    g_primitiveBytesLeft = (uint64_t{count} + 1u) * 4u;
                    p += 5;
                    n -= 5;
                    continue;
                }
            }
        }
        g_shadow.cmd[g_shadow.cmdLen++] = *p++;
        --n;
        const uint8_t c = g_shadow.cmd[0];
        const uint8_t opcode = c & GxCmd::GX_OPCODE_MASK_CMD;
        uint32_t need = 0;
        if (c == GxCmd::GX_NOP_CMD) {
            need = 1;
        } else if (c == GxCmd::GX_LOAD_BP_REG_CMD) {
            need = 5;
        } else if (opcode == GxCmd::GX_LOAD_CP_REG_CMD) {
            need = 6;
        } else if (opcode == GxCmd::GX_LOAD_XF_REG_CMD) {
            need = 5; // then the payload is skipped
        } else if (opcode >= GxCmd::GX_LOAD_INDX_A_CMD && opcode <= GxCmd::GX_LOAD_INDX_D_CMD) {
            need = 5;
        } else if (opcode == GxCmd::GX_CMD_INVL_VC_CMD) {
            need = 1;
        } else if (opcode == GxCmd::GX_CMD_CALL_DL_CMD) {
            need = 9; // address, size; the list is followed like GXCallDisplayList
        } else if (IsDrawOpcode(opcode)) {
            need = 3; // then the vertices are skipped
        } else {
            if (GetMode() == Mode::Check) {
                static int s_logged = 0;
                if (s_logged++ < 12) {
                    RT_LOGF(RT_TAG_GX, "vertex state copy: gather-pipe command 0x%02X not followed\n", c);
                }
            }
            Drop(kDropFifoOutsideBegin);
            return;
        }
        if (g_shadow.cmdLen < need) {
            continue;
        }
        const uint8_t* cmd = g_shadow.cmd;
        g_shadow.cmdLen = 0;
        if (opcode == GxCmd::GX_LOAD_CP_REG_CMD && c != GxCmd::GX_LOAD_BP_REG_CMD) {
            const uint32_t value = (uint32_t{cmd[2]} << 24) | (uint32_t{cmd[3]} << 16) | (uint32_t{cmd[4]} << 8) | cmd[5];
            GxCpDecode::DecodeVtxCpRegWrite(g_shadow.desc, g_shadow.fmt, cmd[1], value);
        } else if (opcode == GxCmd::GX_LOAD_XF_REG_CMD && c != GxCmd::GX_LOAD_BP_REG_CMD) {
            const uint32_t count = (uint32_t{cmd[1]} << 8) | cmd[2];
            g_inPrimitive = true;
            g_primitiveBytesLeft = (uint64_t{count} + 1u) * 4u;
        } else if (opcode == GxCmd::GX_CMD_CALL_DL_CMD) {
            const uint32_t addr = (uint32_t{cmd[1]} << 24) | (uint32_t{cmd[2]} << 16) | (uint32_t{cmd[3]} << 8) | cmd[4];
            const uint32_t size = (uint32_t{cmd[5]} << 24) | (uint32_t{cmd[6]} << 16) | (uint32_t{cmd[7]} << 8) | cmd[8];
            if (addr != 0 && size != 0) { // the worker skips empty calls too
                FollowDisplayList(addr, size);
            }
        } else if (c != GxCmd::GX_NOP_CMD && IsDrawOpcode(opcode)) {
            const uint32_t count = (uint32_t{cmd[1]} << 8) | cmd[2];
            StartPrimitive(c & GxCmd::GX_VAT_MASK_CMD, count);
        }
    }
}

bool InlineVertexSkipEnabled() {
    const char* v = EnvSwitches::Get("MKW_GX_VTX_SHADOW_INLINE");
    return v == nullptr || std::strcmp(v, "0") != 0;
}

void OnFifoWrite(uint32_t value, uint32_t sizeBytes) {
    if (GxWorker::OnWorker()) {
        return;
    }
    const uint32_t count = sizeBytes == 0 || sizeBytes > 4 ? 4u : sizeBytes;
    // Fast path: vertex data of the open primitive.
    if (g_inPrimitive && count <= g_primitiveBytesLeft) {
        g_primitiveBytesLeft -= count;
        if (g_primitiveBytesLeft == 0) {
            g_inPrimitive = false;
        }
        return;
    }
    const uint8_t bytes[4] = {static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16),
                              static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
    FeedFifo(bytes + 4 - count, count);
}

void OnFifoBurst(const uint8_t* data, uint32_t sizeBytes) {
    if (GxWorker::OnWorker()) {
        return;
    }
    FeedFifo(data, sizeBytes);
}

void NoteInlineCaller(void* returnAddress) {
    if (GetMode() == Mode::Check && !GxWorker::OnWorker()) {
        g_pendingInlineCaller = returnAddress;
    }
}

void KeepThroughNextInline() {
    if (!GxWorker::OnWorker()) {
        g_keepThroughInline = true;
    }
}

void Invalidate(int reason) {
    if (GxWorker::OnWorker()) {
        return;
    }
    if (reason == kDropInlineScope && g_keepThroughInline) {
        g_keepThroughInline = false;
        return;
    }
    Drop(reason);
}

// Following display lists is on by default (Dec 2, 2026: exact in check mode, ~0.5 ms more idle per
// frame at 8P together with the HUD and copy switches, docs/8-player/25-performance-roadmap.md);
// MKW_GX_VTX_SHADOW_DL=0 turns it off. Check mode always follows them, to test it.
bool CanFollowDisplayList() {
    static const bool enabled = [] {
        const char* v = EnvSwitches::Get("MKW_GX_VTX_SHADOW_DL");
        return GetMode() == Mode::Check || v == nullptr || std::strcmp(v, "0") != 0;
    }();
    return enabled && !GxWorker::OnWorker() && Recording() && UsableHere();
}

void ApplyDisplayListCpWrite(uint8_t reg, uint32_t value) {
    GxCpDecode::DecodeVtxCpRegWrite(g_shadow.desc, g_shadow.fmt, reg, value);
}

uint32_t DisplayListVertexSize(uint32_t vf) {
    uint64_t size = 0;
    if (vf >= 8 || !VertexSize(vf, size)) {
        return kInvalidVertexSize;
    }
    return static_cast<uint32_t>(size);
}

bool TryGetVtxDesc(uint32_t a, GXAttrType& type) {
    if (GetMode() != Mode::On || !Recording() || !UsableHere()) {
        return false;
    }
    const uint32_t attr = CanonicalAttr(a);
    type = (attr < GX_VA_MAX_ATTR && attr != GX_VA_NULL && attr < kAttrs) ? g_shadow.desc[attr] : GX_NONE;
    CountQuery(true);
    return true;
}

bool TryGetVtxAttrFmt(uint32_t vf, uint32_t a, VtxAttrFmt& fmt) {
    if (GetMode() != Mode::On || !Recording() || !UsableHere()) {
        return false;
    }
    const uint32_t attr = CanonicalAttr(a);
    fmt = (vf < 8 && attr < GX_VA_MAX_ATTR && attr != GX_VA_NULL && attr < kAttrs) ? g_shadow.fmt[vf][attr]
                                                                                    : VtxAttrFmt{};
    CountQuery(true);
    return true;
}

void BeforeSync() {
    if (GetMode() != Mode::Check) {
        return;
    }
    g_checkUsable = Recording() && UsableHere();
    if (!Recording()) {
        ++g_stats.notRecording;
    } else if (!g_shadow.valid) {
        ++g_stats.invalid;
        ++g_stats.missBy[g_lastDrop];
        if (g_lastInlineCaller != nullptr) {
            ++g_missByInlineCaller[reinterpret_cast<uintptr_t>(g_lastInlineCaller)];
        }
    } else if (g_shadow.owner != std::this_thread::get_id()) {
        ++g_stats.otherThread;
    }
    if (g_checkUsable) {
        g_checkCopy = g_shadow;
    }
}

void AfterSyncedVtxDesc(bool canTrack, uint32_t a, GXAttrType answer) {
    if (GetMode() == Mode::Off || !canTrack) {
        return;
    }
    const bool wasUsable = GetMode() == Mode::Check && g_checkUsable;
    if (wasUsable) {
        const uint32_t attr = CanonicalAttr(a);
        const GXAttrType copy =
            (attr < GX_VA_MAX_ATTR && attr != GX_VA_NULL && attr < kAttrs) ? g_checkCopy.desc[attr] : GX_NONE;
        if (copy != answer) {
            ReportMismatch("desc", 0, a, copy, answer);
        }
        // Full compare too: catches drift before a query notices it.
        for (uint32_t i = 0; i < kAttrs; ++i) {
            if (g_checkCopy.desc[i] != g_hleGxState.vtxDesc[i]) {
                ReportMismatch("desc (full)", 0, i, g_checkCopy.desc[i], g_hleGxState.vtxDesc[i]);
                break;
            }
        }
        for (uint32_t vf = 0; vf < 8; ++vf) {
            for (uint32_t i = 0; i < kAttrs; ++i) {
                const VtxAttrFmt& c = g_checkCopy.fmt[vf][i];
                const VtxAttrFmt& t = g_hleGxState.vtxAttrFmt[vf][i];
                if (c.cnt != t.cnt || c.type != t.type || c.frac != t.frac) {
                    ReportMismatch("fmt (full)", vf, i, (c.cnt << 16) | (c.type << 8) | c.frac,
                                   (t.cnt << 16) | (t.type << 8) | t.frac);
                    vf = 8;
                    break;
                }
            }
        }
    }
    if (GetMode() == Mode::Check) {
        CountQuery(wasUsable);
    } else {
        CountQuery(false);
    }
    Refill();
}

void AfterSyncedVtxAttrFmt(bool canTrack, uint32_t vf, uint32_t a, const VtxAttrFmt& answer) {
    if (GetMode() == Mode::Off || !canTrack) {
        return;
    }
    const bool wasUsable = GetMode() == Mode::Check && g_checkUsable;
    if (wasUsable) {
        const uint32_t attr = CanonicalAttr(a);
        if (vf < 8 && attr < kAttrs && attr != GX_VA_NULL) {
            const VtxAttrFmt& copy = g_checkCopy.fmt[vf][attr];
            if (copy.cnt != answer.cnt || copy.type != answer.type || copy.frac != answer.frac) {
                ReportMismatch("fmt", vf, a, (copy.cnt << 16) | (copy.type << 8) | copy.frac,
                               (answer.cnt << 16) | (answer.type << 8) | answer.frac);
            }
        }
    }
    if (GetMode() == Mode::Check) {
        CountQuery(wasUsable);
    } else {
        CountQuery(false);
    }
    Refill();
}

} // namespace GxVtxShadow
