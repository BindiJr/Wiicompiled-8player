// Tests for GxVtxShadow, the game thread's copy of the vertex descriptor and attribute formats
// (gx_vtx_shadow.cpp), and for the display-list following and per-list cache in gx_dl.cpp.
//
// Ported from upstream's gx_vtx_shadow_tests.cpp (commit a0f1cf1, dropped in merge 2a69515), whose
// cases drove upstream's Tracker class against the worker's real FIFO parser. The fork's copy is a
// set of GxVtxShadow::On* hooks instead, and this test builds without the parser or Aurora (it runs
// in the dependency-free platform test configuration), so each case states what the worker ends up
// with: the expected tables are built with the same GxCpDecode decoders the worker applies.
// Audit note 44, C1-C3.

#include "../src/hle/gx/gx_vtx_shadow.h"
#include "../src/hle/gx/gx_cp_decode.h"
#include "gx_guest_write.h"
#include "gx_worker.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

namespace {

int g_failures = 0;
const char* g_test = "";

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            ++g_failures;                                                                          \
            std::fprintf(stderr, "FAIL %s (%s:%d): %s\n", g_test, __FILE__, __LINE__, #cond);     \
        }                                                                                          \
    } while (0)

constexpr uint32_t kGuestBase = 0x80000000u;
constexpr uint32_t kGuestSize = 0x20000u;
std::vector<uint8_t> g_guest(kGuestSize);

// The worker's tables after everything the test sent, decoded like the worker decodes them.
struct Tables {
    GXAttrType desc[26]{};
    VtxAttrFmt fmt[8][26]{};

    void Cp(uint8_t reg, uint32_t value) { GxCpDecode::DecodeVtxCpRegWrite(desc, fmt, reg, value); }
};

struct Attr {
    GXAttr attr;
    GXAttrType type;
    VtxAttrFmt fmt;
};

Tables Layout(GXVtxFmt vf, std::initializer_list<Attr> attrs) {
    Tables t;
    // A different layout in the neighbouring format, so a row mix-up changes the size.
    t.fmt[(vf + 1) % 8][GX_VA_POS] = {GX_POS_XYZ, GX_F32, 0};
    for (const Attr& a : attrs) {
        t.desc[a.attr] = a.type;
        t.fmt[vf][a.attr] = a.fmt;
    }
    return t;
}

// Fills the copy from the worker's state, as a synced GXGetVtxDesc does.
void Sync(const Tables& worker) {
    std::memcpy(g_hleGxState.vtxDesc, worker.desc, sizeof(worker.desc));
    std::memcpy(g_hleGxState.vtxAttrFmt, worker.fmt, sizeof(worker.fmt));
    GxVtxShadow::AfterSyncedVtxDesc(/*canTrack=*/true, GX_VA_POS, worker.desc[GX_VA_POS]);
}

bool Valid() { return GxVtxShadow::g_copyValid; }

// Whether the copy answers queries, and with exactly the worker's tables.
bool Matches(const Tables& worker) {
    if (!Valid()) {
        return false;
    }
    for (uint32_t attr = 0; attr < GX_VA_NBT; ++attr) {
        GXAttrType type{};
        if (!GxVtxShadow::TryGetVtxDesc(attr, type) || type != worker.desc[attr]) {
            std::fprintf(stderr, "  %s: attribute %u type %d, worker %d\n", g_test, attr, type, worker.desc[attr]);
            return false;
        }
        for (uint32_t vf = 0; vf < 8; ++vf) {
            VtxAttrFmt fmt{};
            if (!GxVtxShadow::TryGetVtxAttrFmt(vf, attr, fmt) || !GxCpDecode::SameVtxAttrFmt(fmt, worker.fmt[vf][attr])) {
                std::fprintf(stderr, "  %s: format %u attribute %u differs\n", g_test, vf, attr);
                return false;
            }
        }
    }
    return true;
}

// Gather-pipe writes, as translated code makes them (the low `width` bytes of `value`).
void Fifo(uint32_t value, uint32_t width) {
    if (!GxVtxShadow::TrySkipVertexWrite(width)) {
        GxVtxShadow::OnFifoWrite(value, width);
    }
}

void FifoBytes(const std::vector<uint8_t>& bytes, uint32_t width) {
    size_t pos = 0;
    for (; width == 4 && pos + 4 <= bytes.size(); pos += 4) {
        Fifo((uint32_t{bytes[pos]} << 24) | (uint32_t{bytes[pos + 1]} << 16) | (uint32_t{bytes[pos + 2]} << 8) |
                 bytes[pos + 3],
             4);
    }
    for (; pos < bytes.size(); ++pos) {
        Fifo(bytes[pos], 1);
    }
}

void Burst(const std::vector<uint8_t>& bytes) {
    GxVtxShadow::OnFifoBurst(bytes.data(), static_cast<uint32_t>(bytes.size()));
}

// Vertex data shaped like CP vertex-descriptor loads, so treating any of it as a command would
// visibly change the copy.
std::vector<uint8_t> CpLookalike(uint32_t size) {
    constexpr uint8_t kPattern[] = {0x08, 0x50, 0x00, 0x00, 0x7E, 0x00};
    std::vector<uint8_t> bytes(size);
    for (uint32_t i = 0; i < size; ++i) {
        bytes[i] = kPattern[i % sizeof(kPattern)];
    }
    return bytes;
}

std::vector<uint8_t> CpLoad(uint8_t reg, uint32_t value) {
    return {0x08, reg, static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16),
            static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
}

std::vector<uint8_t> CallDl(uint32_t address, uint32_t size) {
    return {0x40,
            static_cast<uint8_t>(address >> 24), static_cast<uint8_t>(address >> 16),
            static_cast<uint8_t>(address >> 8), static_cast<uint8_t>(address),
            static_cast<uint8_t>(size >> 24), static_cast<uint8_t>(size >> 16),
            static_cast<uint8_t>(size >> 8), static_cast<uint8_t>(size)};
}

std::vector<uint8_t> Cat(std::initializer_list<std::vector<uint8_t>> parts) {
    std::vector<uint8_t> out;
    for (const auto& p : parts) {
        out.insert(out.end(), p.begin(), p.end());
    }
    return out;
}

// Writes a list into guest memory. `notify` is whether the write goes through a hook that bumps
// the memory's write generation (DC flush, store, DMA); without one the generation is unchanged.
uint32_t PlaceList(uint32_t offset, const std::vector<uint8_t>& list, bool notify = true) {
    const uint32_t address = kGuestBase + offset;
    std::memcpy(g_guest.data() + offset, list.data(), list.size());
    if (notify) {
        GxGuestWrite::NotifyWrite(address, static_cast<uint32_t>(list.size()));
    }
    return address;
}

void Follow(uint32_t address, uint32_t size) { GxVtxShadow::FollowDisplayList(address, size); }

void Reset() {
    GxVtxShadow::Invalidate();
    g_hleGxState = {};
    GxWorker::detail::g_active = true; // the game thread records for the worker
    GxWorker::detail::t_onWorker = false;
    GxWorker::detail::t_inlineDepth = 0;
}

const Tables kPosF32 = Layout(GX_VTXFMT0, {{GX_VA_POS, GX_DIRECT, {GX_POS_XYZ, GX_F32, 0}}});
const Tables kPosU8 = Layout(GX_VTXFMT0, {{GX_VA_POS, GX_DIRECT, {GX_POS_XYZ, GX_U8, 0}}});

// --- Upstream's cases ------------------------------------------------------------------------

void PayloadEndsExactlyWhereTheParserLeavesTheBegin() {
    struct Case {
        Tables tables;
        uint32_t vertexBytes;
    };
    const Case cases[] = {
        {Layout(GX_VTXFMT1, {{GX_VA_POS, GX_DIRECT, {GX_POS_XYZ, GX_F32, 0}}}), 12},
        {Layout(GX_VTXFMT1, {{GX_VA_PNMTXIDX, GX_DIRECT, {}},
                             {GX_VA_TEX1MTXIDX, GX_INDEX8, {}},
                             {GX_VA_POS, GX_DIRECT, {GX_POS_XY, GX_S16, 4}},
                             {GX_VA_CLR0, GX_DIRECT, {GX_CLR_RGB, GX_RGB565, 0}},
                             {GX_VA_TEX0, GX_DIRECT, {GX_TEX_ST, GX_U16, 8}},
                             {GX_VA_TEX3, GX_DIRECT, {GX_TEX_S, GX_F32, 0}}}),
         1 + 1 + 4 + 2 + 4 + 4},
        {Layout(GX_VTXFMT1, {{GX_VA_POS, GX_INDEX16, {GX_POS_XYZ, GX_S16, 0}},
                             {GX_VA_NRM, GX_INDEX8, {GX_NRM_NBT3, GX_S16, 14}},
                             {GX_VA_CLR0, GX_INDEX16, {GX_CLR_RGBA, GX_RGBA8, 0}},
                             {GX_VA_TEX0, GX_INDEX8, {GX_TEX_ST, GX_F32, 0}}}),
         2 + 3 + 2 + 1},
        {Layout(GX_VTXFMT1, {{GX_VA_POS, GX_DIRECT, {GX_POS_XYZ, GX_U8, 0}},
                             {GX_VA_CLR0, GX_DIRECT, {GX_CLR_RGBA, GX_RGBA8, 0}},
                             {GX_VA_TEX0, GX_DIRECT, {GX_TEX_ST, GX_S8, 2}}}),
         3 + 4 + 2},
    };
    for (const Case& c : cases) {
        for (uint32_t count : {1u, 3u}) {
            for (uint32_t width : {1u, 4u}) {
                Reset();
                Sync(c.tables);
                CHECK(GxVtxShadow::DisplayListVertexSize(GX_VTXFMT1) == c.vertexBytes);
                GxVtxShadow::OnBegin(GX_VTXFMT1, count);
                const uint32_t payload = c.vertexBytes * count;
                const auto bytes = CpLookalike(payload);
                FifoBytes(std::vector<uint8_t>(bytes.begin(), bytes.end() - 1), width);
                CHECK(GxVtxShadow::g_inPrimitive && GxVtxShadow::g_primitiveBytesLeft == 1);
                CHECK(Matches(c.tables));
                Fifo(bytes.back(), 1);
                CHECK(!GxVtxShadow::g_inPrimitive);
                GxVtxShadow::OnEnd();
                CHECK(Matches(c.tables));
                // The next CP load is a command again.
                Tables after = c.tables;
                after.Cp(0x50, GX_INDEX8 << 9);
                FifoBytes(CpLoad(0x50, GX_INDEX8 << 9), width);
                CHECK(Matches(after));
            }
        }
        GxVtxShadow::Invalidate();
    }
}

// C2: an attribute type outside GX_NONE..GX_INDEX16. The worker's parser skips it without
// finishing the vertex, so the primitive outlives any payload the copy could size.
void AttributeWithAnInvalidTypeNeverEndsThePayloadEarly() {
    Tables bad = kPosU8;
    bad.desc[GX_VA_TEX0] = static_cast<GXAttrType>(7);
    // GXBegin.
    Reset();
    Sync(bad);
    CHECK(Valid());
    GxVtxShadow::OnBegin(GX_VTXFMT0, 2);
    CHECK(!Valid());
    // A draw command in the gather pipe.
    Reset();
    Sync(bad);
    FifoBytes({0x90, 0x00, 0x02}, 1);
    CHECK(!Valid());
    // A draw in a display list.
    Reset();
    Sync(bad);
    const auto draw = Cat({{0x90, 0x00, 0x01}, CpLookalike(3)});
    Follow(PlaceList(0x100, draw), static_cast<uint32_t>(draw.size()));
    CHECK(!Valid());
    // A list with no draw never asks for the size: it is followed.
    Reset();
    Sync(bad);
    const auto load = CpLoad(0x60, 1);
    Follow(PlaceList(0x180, load), static_cast<uint32_t>(load.size()));
    Tables expect = bad;
    expect.Cp(0x60, 1);
    CHECK(Matches(expect));
    // The setter path: the copy is followed until the bad type is used.
    Reset();
    Sync(kPosU8);
    GxVtxShadow::OnSetVtxDesc(GX_VA_TEX1, 5);
    CHECK(Valid());
    GxVtxShadow::OnBegin(GX_VTXFMT0, 1);
    CHECK(!Valid());
}

void GatherPipeCpLoadsAreAppliedLikeTheParserDoes() {
    Reset();
    Tables worker = kPosU8;
    Sync(worker);
    GxVtxShadow::OnBegin(GX_VTXFMT0, 1);
    FifoBytes({1, 2, 3}, 1);
    CHECK(Matches(worker));
    // CP VCD_LO: position indexed8, colour 0 direct, written as opcode byte, register byte, word.
    const uint32_t vcd = (GX_INDEX8 << 9) | (GX_DIRECT << 13);
    Fifo(0x08, 1);
    Fifo(0x50, 1);
    Fifo(vcd, 4);
    worker.Cp(0x50, vcd);
    CHECK(worker.desc[GX_VA_POS] == GX_INDEX8 && worker.desc[GX_VA_CLR0] == GX_DIRECT);
    CHECK(Matches(worker));
    // VAT_B of format 1, as whole words.
    FifoBytes({0x08, 0x81, 0x12, 0x34, 0x56, 0x78}, 4);
    worker.Cp(0x81, 0x12345678);
    CHECK(Matches(worker));
    // The next primitive is sized with the new layout: one index byte and an RGBA8 colour.
    GxVtxShadow::OnSetVtxAttrFmt(0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    worker.fmt[0][GX_VA_CLR0] = {GX_CLR_RGBA, GX_RGBA8, 0};
    CHECK(GxVtxShadow::DisplayListVertexSize(GX_VTXFMT0) == 5);
    GxVtxShadow::OnBegin(GX_VTXFMT0, 1);
    FifoBytes({0, 1, 2, 3, 4}, 1);
    CHECK(Matches(worker));
    // A byte that starts no known command drops the copy.
    Fifo(0x50, 1);
    CHECK(!Valid());
    // Setters on a dropped copy do not make it trustworthy again; a sync does.
    GxVtxShadow::OnSetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GxVtxShadow::OnBegin(GX_VTXFMT0, 4);
    CHECK(!Valid());
    Sync(worker);
    CHECK(Matches(worker));
}

void ListCpLoadsAreAppliedWhenTheListIsCalled() {
    Reset();
    Tables worker = kPosF32;
    Sync(worker);
    // A g3d-style pre-primitive list: BP mask, VCD_LO with an indexed normal, VAT_A of format 0
    // with s16 positions, an array base and an XF load.
    const std::vector<uint8_t> list{0x61, 0xFE, 0x00, 0xFF, 0xFF, 0x08, 0x50, 0x00, 0x00, 0x1A, 0x00,
                                    0x08, 0x70, 0x00, 0x00, 0x00, 0x57, 0x08, 0xA0, 0x00, 0x01, 0x00, 0x00,
                                    0x10, 0x00, 0x00, 0x10, 0x40, 0x3F, 0x80, 0x00, 0x00};
    Follow(PlaceList(0x200, list), static_cast<uint32_t>(list.size()));
    worker.Cp(0x50, 0x00001A00);
    worker.Cp(0x70, 0x00000057);
    CHECK(Matches(worker));
    CHECK(worker.desc[GX_VA_NRM] == GX_INDEX16);
    CHECK(worker.fmt[GX_VTXFMT0][GX_VA_POS].type == GX_S16 && worker.fmt[GX_VTXFMT0][GX_VA_POS].frac == 5);
}

void SettersKeepTheCopyEqualToTheWorker() {
    Reset();
    Tables worker;
    Sync(worker);
    GxVtxShadow::OnSetVtxDesc(GX_VA_POS, GX_INDEX16);
    worker.desc[GX_VA_POS] = GX_INDEX16;
    // NBT is the normal attribute.
    GxVtxShadow::OnSetVtxDesc(GX_VA_NBT, GX_INDEX8);
    worker.desc[GX_VA_NRM] = GX_INDEX8;
    GxVtxShadow::OnSetVtxAttrFmt(3, GX_VA_NBT, GX_NRM_NBT3, GX_S8, 6);
    worker.fmt[3][GX_VA_NRM] = {GX_NRM_NBT3, GX_S8, 6};
    // Out of range: ignored on both sides.
    GxVtxShadow::OnSetVtxAttrFmt(9, GX_VA_POS, GX_POS_XY, GX_U8, 1);
    GxVtxShadow::OnSetVtxDesc(GX_VA_NULL, GX_DIRECT);
    CHECK(Matches(worker));
    GxVtxShadow::OnClearVtxDesc();
    std::fill(std::begin(worker.desc), std::end(worker.desc), GX_NONE);
    GxVtxShadow::OnSetVtxDesc(GX_VA_TEX7MTXIDX, GX_DIRECT);
    worker.desc[GX_VA_TEX7MTXIDX] = GX_DIRECT;
    CHECK(Matches(worker));
    // A setter that runs without the worker (inline) drops the copy.
    GxWorker::detail::t_inlineDepth = 1;
    GxVtxShadow::OnSetVtxDesc(GX_VA_POS, GX_DIRECT);
    GxWorker::detail::t_inlineDepth = 0;
    CHECK(!Valid());
}

void BpLoadsBetweenPrimitivesKeepTheCopyValid() {
    Reset();
    const Tables worker = kPosU8;
    Sync(worker);
    // GXSetCopyClear's three BP loads, as translated code writes them (opcode byte, then a word).
    for (uint32_t reg : {0x4Fu, 0x50u, 0x51u}) {
        Fifo(0x61, 1);
        Fifo((reg << 24) | 0x00FFFFu, 4);
        CHECK(Matches(worker));
    }
    GxVtxShadow::OnBegin(GX_VTXFMT0, 1);
    FifoBytes({1, 2, 3}, 1);
    GxVtxShadow::OnEnd();
    // Split every other way the stream allows.
    Fifo(0x6150, 2);
    Fifo(0x0000, 2);
    Fifo(0x7E, 1);
    CHECK(Matches(worker));
    // A burst that finishes one load and carries another whole one.
    Fifo(0x61, 1);
    Fifo(0x50, 1);
    Burst({0x00, 0x00, 0x7E, 0x61, 0x51, 0x00, 0x00, 0x00});
    CHECK(Matches(worker));
    // NOPs and vertex-cache invalidates are single-byte commands.
    Fifo(0x48, 1);
    Fifo(0x00, 1);
    Fifo(0x0048614F, 4);
    Fifo(0x00000000, 4);
    CHECK(Matches(worker));
    // A byte that starts no command the parser knows cannot be framed.
    Fifo(0x50, 1);
    CHECK(!Valid());
}

// C2: GXEnd with part of a vertex still expected. The worker's GX__End keeps those bytes and parses
// what follows them as commands, so a 0x61 after it is not an opcode there.
void BpOpcodeOnlyCountsWhereTheParserIsIdle() {
    Reset();
    Sync(kPosU8);
    GxVtxShadow::OnBegin(GX_VTXFMT0, 1);
    Fifo(1, 1);
    GxVtxShadow::OnEnd();
    CHECK(!Valid());
    Fifo(0x61, 1);
    CHECK(!Valid());
    // A complete vertex: GXEnd keeps the copy.
    Reset();
    Sync(kPosU8);
    GxVtxShadow::OnBegin(GX_VTXFMT0, 1);
    FifoBytes({1, 2, 3}, 1);
    GxVtxShadow::OnEnd();
    CHECK(Matches(kPosU8));
    // The worker caught up in the middle of a command: no refill, the next byte is no opcode.
    Reset();
    g_hleGxState.fifoByteCount = 1;
    Sync(kPosU8);
    CHECK(!Valid());
    // Nor inside a primitive.
    Reset();
    g_hleGxState.vertsRemaining = 2;
    Sync(kPosU8);
    CHECK(!Valid());
}

void ListsAreFollowedThroughTheirDraws() {
    const auto keepsValid = [](const std::vector<uint8_t>& list) {
        Reset();
        // Position and texture coordinate indexed: two bytes per vertex.
        Sync(Layout(GX_VTXFMT0, {{GX_VA_POS, GX_INDEX8, {GX_POS_XYZ, GX_F32, 0}},
                                 {GX_VA_TEX0, GX_INDEX8, {GX_TEX_ST, GX_F32, 0}}}));
        Follow(PlaceList(0x400, list), static_cast<uint32_t>(list.size()));
        return Valid();
    };
    // EGG's screen quad: one indexed draw.
    CHECK(keepsValid({0x80, 0x00, 0x04, 0x00, 0x00, 0x01, 0x01, 0x02, 0x02, 0x03, 0x03}));
    // BP and XF loads, and CP writes to array bases and strides.
    CHECK(keepsValid({0x61, 0x4F, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x10, 0x00, 0x3F, 0x80, 0x00, 0x00,
                      0x08, 0xA0, 0x00, 0x01, 0x00, 0x00, 0x08, 0xB0, 0x00, 0x00, 0x00, 0x14}));
    CHECK(keepsValid({0x08, 0x60, 0x00, 0x00, 0x00, 0x01}));
    // A material list: z/blend mode BP loads (registers that read like a call opcode), an XF load,
    // a CP matrix-index write and the BP mask.
    CHECK(keepsValid({0x61, 0x40, 0x00, 0x00, 0x17, 0x61, 0x41, 0x00, 0x04, 0xBC, 0x10, 0x00, 0x00, 0x10,
                      0x40, 0x40, 0x00, 0x00, 0x00, 0x08, 0x30, 0x3C, 0xF3, 0xCF, 0x00, 0x61, 0xFE, 0x00,
                      0xFF, 0xFF, 0x00, 0x48}));
    // Framed register data is not mistaken for an opcode.
    CHECK(keepsValid({0x61, 0x00, 0x00, 0x00, 0x08}));
    // Vertex data shaped like a VCD load is skipped by the vertex size; a real load after a draw is
    // followed.
    CHECK(keepsValid(Cat({{0x80, 0x00, 0x01, 0x08, 0x50}, CpLoad(0x50, 0x1A00)})));
    // An unknown command, truncated commands, and a vertex payload past the end fail the walk.
    CHECK(!keepsValid({0x80, 0x00, 0x01, 0x0C}));
    CHECK(!keepsValid({0x88}));
    CHECK(!keepsValid({0x61, 0x41, 0x00}));
    CHECK(!keepsValid({0x10, 0x00, 0x01, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00}));
    CHECK(!keepsValid({0x08}));
    CHECK(!keepsValid({0x08, 0x50, 0x00, 0x00, 0x1A}));
    // A list the copy can't read.
    Reset();
    Sync(kPosF32);
    Follow(kGuestBase + kGuestSize + 0x1000, 16);
    CHECK(!Valid());
}

void GatherPipeListCallsAreFollowedLikeDirectCalls() {
    Reset();
    Tables worker = kPosF32;
    Sync(worker);
    const std::vector<uint8_t> material{0x61, 0x40, 0x00, 0x00, 0x17, 0x61, 0xFE, 0x00, 0xFF, 0xFF, 0x00, 0x00};
    const std::vector<uint8_t> shape = Cat({CpLoad(0x50, 0x1A00), {0x00, 0x00}});
    const uint32_t materialAddr = PlaceList(0x500, material);
    const uint32_t shapeAddr = PlaceList(0x580, shape);
    // nw4r g3d writes the call opcode, then the address and size words.
    Fifo(0x40, 1);
    Fifo(materialAddr, 4);
    Fifo(static_cast<uint32_t>(material.size()), 4);
    CHECK(Matches(worker));
    // An empty call is skipped, as the worker skips it.
    Burst(CallDl(0, 32));
    CHECK(Matches(worker));
    Fifo(0x61, 1);
    Fifo(0x41000000, 4);
    CHECK(Matches(worker));
    Burst(CallDl(shapeAddr, static_cast<uint32_t>(shape.size())));
    worker.Cp(0x50, 0x1A00);
    CHECK(Matches(worker));
    CHECK(worker.desc[GX_VA_NRM] == GX_INDEX16);
}

void RawDrawXfAndArrayLoadsFrameLikeTheParser() {
    Reset();
    Tables worker = Layout(GX_VTXFMT2, {{GX_VA_POS, GX_DIRECT, {GX_POS_XYZ, GX_S16, 0}},
                                         {GX_VA_CLR0, GX_DIRECT, {GX_CLR_RGBA, GX_RGBA8, 0}}});
    Sync(worker);
    // A raw quad: 4 vertices of 6 position and 4 colour bytes, data shaped like VCD loads.
    FifoBytes(Cat({{static_cast<uint8_t>(0x80 | GX_VTXFMT2), 0x00, 0x04}, CpLookalike(40)}), 4);
    CHECK(!GxVtxShadow::g_inPrimitive);
    CHECK(Matches(worker));
    // An empty draw, an XF load of two words and CP array base/stride loads.
    Burst({0x90, 0x00, 0x00, 0x10, 0x00, 0x01, 0x10, 0x00, 0x3F, 0x80, 0x00, 0x00, 0x40, 0x00,
           0x00, 0x00, 0x08, 0xA0, 0x00, 0x01, 0x23, 0x40, 0x08, 0xB0, 0x00, 0x00, 0x00, 0x06});
    CHECK(Matches(worker));
    // The same CP load aimed at VAT_A changes the layout on both sides.
    FifoBytes({0x08, 0x72, 0x00, 0x00, 0x00, 0x05}, 1);
    worker.Cp(0x72, 0x00000005);
    CHECK(worker.fmt[2][GX_VA_POS].type == GX_U16);
    CHECK(Matches(worker));
}

// --- Nested display lists ----------------------------------------------------------------------

void NestedListsAreFollowed() {
    Reset();
    Tables worker = kPosU8;
    Sync(worker);
    const auto inner = Cat({CpLoad(0x71, 0x57), {0x00, 0x00}}); // VAT_A of format 1
    const uint32_t innerAddr = PlaceList(0x800, inner);
    const auto middle = Cat({CallDl(innerAddr, static_cast<uint32_t>(inner.size())), CpLoad(0x50, GX_INDEX16 << 9),
                             {0x90, 0x00, 0x01, 0xAA, 0xBB}});
    const uint32_t middleAddr = PlaceList(0x880, middle);
    // The outer list draws with the layout the nested lists set (POS indexed16: 2 bytes a vertex).
    const auto outer = Cat({CallDl(middleAddr, static_cast<uint32_t>(middle.size())), CallDl(0, 0)});
    Follow(PlaceList(0x900, outer), static_cast<uint32_t>(outer.size()));
    worker.Cp(0x71, 0x57);
    worker.Cp(0x50, GX_INDEX16 << 9);
    CHECK(Matches(worker));
    // A nested list that can't be read fails the walk.
    Reset();
    Sync(kPosU8);
    const auto bad = CallDl(kGuestBase + kGuestSize + 0x100, 16);
    Follow(PlaceList(0x980, bad), static_cast<uint32_t>(bad.size()));
    CHECK(!Valid());
    // A list that calls itself runs past the nesting limit.
    Reset();
    Sync(kPosU8);
    const uint32_t selfAddr = kGuestBase + 0xA00;
    const auto self = CallDl(selfAddr, 9);
    PlaceList(0xA00, self);
    Follow(selfAddr, 9);
    CHECK(!Valid());
}

// --- The per-list cache (gx_dl.cpp FollowDisplayListInVtxShadow) --------------------------------

void ListCacheReplaysAnUnchangedList() {
    Reset();
    Sync(kPosU8);
    const auto list = CpLoad(0x60, 0x5);
    const uint32_t addr = PlaceList(0x1000, list);
    Follow(addr, static_cast<uint32_t>(list.size()));
    Tables expect = kPosU8;
    expect.Cp(0x60, 0x5);
    CHECK(Matches(expect));
    // Again from a different starting state: the cached writes give the same result.
    Sync(kPosF32);
    Follow(addr, static_cast<uint32_t>(list.size()));
    expect = kPosF32;
    expect.Cp(0x60, 0x5);
    CHECK(Matches(expect));
}

// C3: a list rewritten without a hook that bumps its write generation (or a new list at a reused
// address) must not be replayed from the cache.
void ListCacheChecksTheBytesUnderAnUnchangedGeneration() {
    Reset();
    Sync(kPosU8);
    const auto first = CpLoad(0x60, 0x5);
    const uint32_t addr = PlaceList(0x1100, first);
    Follow(addr, static_cast<uint32_t>(first.size()));
    const uint64_t generation = GxGuestWrite::GenerationForRange(addr, static_cast<uint32_t>(first.size()));
    // Rewritten in place, same size, generation unchanged.
    const auto second = CpLoad(0x60, 0xA);
    PlaceList(0x1100, second, /*notify=*/false);
    CHECK(GxGuestWrite::GenerationForRange(addr, static_cast<uint32_t>(second.size())) == generation);
    Sync(kPosU8);
    Follow(addr, static_cast<uint32_t>(second.size()));
    Tables expect = kPosU8;
    expect.Cp(0x60, 0xA);
    CHECK(Matches(expect));
    // And with the generation bumped.
    const auto third = CpLoad(0x50, GX_INDEX8 << 13);
    PlaceList(0x1100, third);
    Sync(kPosU8);
    Follow(addr, static_cast<uint32_t>(third.size()));
    expect = kPosU8;
    expect.Cp(0x50, GX_INDEX8 << 13);
    CHECK(Matches(expect));
}

void ListCacheRewalksWhenTheVertexSizeChanged() {
    Reset();
    Sync(kPosU8);
    // A draw of one 3-byte vertex, then a VCD_HI load.
    const auto list = Cat({{0x90, 0x00, 0x01, 0x01, 0x02, 0x03}, CpLoad(0x60, 0x5)});
    const uint32_t addr = PlaceList(0x1200, list);
    Follow(addr, static_cast<uint32_t>(list.size()));
    Tables expect = kPosU8;
    expect.Cp(0x60, 0x5);
    CHECK(Matches(expect));
    // With 12-byte vertices the same bytes frame differently (the draw runs past the end): the
    // cached result must not be used.
    Sync(kPosF32);
    Follow(addr, static_cast<uint32_t>(list.size()));
    CHECK(!Valid());
    // A different size at the same address is a different list.
    Sync(kPosU8);
    Follow(addr, 6);
    CHECK(Matches(kPosU8));
}

void ListCacheKeepsAFailedWalkFailed() {
    Reset();
    Sync(kPosU8);
    const std::vector<uint8_t> list{0x61, 0x41, 0x00, 0x04, 0xBC, 0x0C};
    const uint32_t addr = PlaceList(0x1300, list);
    Follow(addr, static_cast<uint32_t>(list.size()));
    CHECK(!Valid());
    Sync(kPosU8);
    Follow(addr, static_cast<uint32_t>(list.size()));
    CHECK(!Valid());
}

void ListsThatLoadBeforeDrawingAreWalkedEveryTime() {
    // The draw's size depends on the VCD load in front of it: a cached size would be stale.
    Reset();
    Sync(kPosU8);
    const auto list = Cat({CpLoad(0x50, GX_INDEX8 << 9), {0x90, 0x00, 0x01, 0x07}});
    const uint32_t addr = PlaceList(0x1400, list);
    Follow(addr, static_cast<uint32_t>(list.size()));
    Tables expect = kPosU8;
    expect.Cp(0x50, GX_INDEX8 << 9);
    CHECK(Matches(expect));
    Sync(kPosF32);
    Follow(addr, static_cast<uint32_t>(list.size()));
    expect = kPosF32;
    expect.Cp(0x50, GX_INDEX8 << 9);
    CHECK(Matches(expect));
}

// --- Following stops where the worker isn't recorded --------------------------------------------

void ListsAreNotFollowedOutsideRecording() {
    Reset();
    Sync(kPosU8);
    const auto list = CpLoad(0x60, 0x5);
    const uint32_t addr = PlaceList(0x1500, list);
    GxWorker::detail::t_inlineDepth = 1;
    Follow(addr, static_cast<uint32_t>(list.size()));
    GxWorker::detail::t_inlineDepth = 0;
    CHECK(!Valid());
}

struct Test {
    const char* name;
    void (*run)();
};

} // namespace

int main() {
    // These tests check the always-hash path (a list rewritten without a generation bump must not be replayed).
    // The game defaults to MKW_GX_DL_DIGEST=generation since P14 (Dec 11, 2026), which trusts the generation by
    // design, so select the hashing mode before the first display list reads it.
#ifdef _WIN32
    _putenv_s("MKW_GX_DL_DIGEST", "0");
#else
    setenv("MKW_GX_DL_DIGEST", "0", 1);
#endif
    const Test tests[] = {
        {"PayloadEndsExactlyWhereTheParserLeavesTheBegin", PayloadEndsExactlyWhereTheParserLeavesTheBegin},
        {"AttributeWithAnInvalidTypeNeverEndsThePayloadEarly", AttributeWithAnInvalidTypeNeverEndsThePayloadEarly},
        {"GatherPipeCpLoadsAreAppliedLikeTheParserDoes", GatherPipeCpLoadsAreAppliedLikeTheParserDoes},
        {"ListCpLoadsAreAppliedWhenTheListIsCalled", ListCpLoadsAreAppliedWhenTheListIsCalled},
        {"SettersKeepTheCopyEqualToTheWorker", SettersKeepTheCopyEqualToTheWorker},
        {"BpLoadsBetweenPrimitivesKeepTheCopyValid", BpLoadsBetweenPrimitivesKeepTheCopyValid},
        {"BpOpcodeOnlyCountsWhereTheParserIsIdle", BpOpcodeOnlyCountsWhereTheParserIsIdle},
        {"ListsAreFollowedThroughTheirDraws", ListsAreFollowedThroughTheirDraws},
        {"GatherPipeListCallsAreFollowedLikeDirectCalls", GatherPipeListCallsAreFollowedLikeDirectCalls},
        {"RawDrawXfAndArrayLoadsFrameLikeTheParser", RawDrawXfAndArrayLoadsFrameLikeTheParser},
        {"NestedListsAreFollowed", NestedListsAreFollowed},
        {"ListCacheReplaysAnUnchangedList", ListCacheReplaysAnUnchangedList},
        {"ListCacheChecksTheBytesUnderAnUnchangedGeneration", ListCacheChecksTheBytesUnderAnUnchangedGeneration},
        {"ListCacheRewalksWhenTheVertexSizeChanged", ListCacheRewalksWhenTheVertexSizeChanged},
        {"ListCacheKeepsAFailedWalkFailed", ListCacheKeepsAFailedWalkFailed},
        {"ListsThatLoadBeforeDrawingAreWalkedEveryTime", ListsThatLoadBeforeDrawingAreWalkedEveryTime},
        {"ListsAreNotFollowedOutsideRecording", ListsAreNotFollowedOutsideRecording},
    };
    for (const Test& t : tests) {
        g_test = t.name;
        const int before = g_failures;
        t.run();
        std::printf("%s %s\n", g_failures == before ? "PASS" : "FAIL", t.name);
    }
    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    return 0;
}

// --- Host seams --------------------------------------------------------------------------------
// gx_vtx_shadow.cpp and gx_dl.cpp are linked unchanged; what they reach outside the game-thread copy
// and its list walk is stood in for in gx_vtx_shadow_support/gx_vtx_shadow_test_stubs.cpp.
void* TestGuestToHostPtr(uint32_t addr, size_t len) {
    if (addr < kGuestBase || addr - kGuestBase > kGuestSize || len > kGuestSize - (addr - kGuestBase)) {
        return nullptr;
    }
    return g_guest.data() + (addr - kGuestBase);
}
