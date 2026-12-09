// Part of eight_view_mode.cpp: Coin Runners coin stacks beside each screen's coin count.
// Included once from eight_view_mode.cpp, in order (after hud.part.h, whose layout it follows), so it is
// compiled in that file. Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// ---- Coin Runners: the coin stack beside each screen's count ------------------------------------
// docs/8-player/24-battle-mode.md, "Coin Runners: each screen's own coin stack". Measured with
// MKW_EIGHT_VIEW_COINMATRIX (coin_matrix.part.h, "coinhud" lines):
//   - Each screen's count (CtrlRaceBattlePoint) sits in its bottom corner with a stack of coins beside it.
//     The stack is a 3D object (USA ctor 0x808841F0; screen at +176, ModelDirector at +8) drawn in one
//     full-screen layer, not per screen: its view-space position (+260..+268, z 1100) puts it at a point
//     of the full-screen HUD layout. The HUD sets that point from the count's own pane every frame,
//     CtrlRaceBattlePoint::SetPanePosition / SetPositionAnim -> USA 0x807E36B0(manager, slot, position),
//     so in a 4-player race it lands beside the count: (-349, 60) for screen 1, about 32 units above the count.
//   - The coin manager owns one stack per screen in a four-entry array (+8104, count at +8100, built by
//     the coin builder USA 0x8086ED74), capped at 4 screens here (CoinMgr_Init, detail_culling.part.h);
//     its position call ignores slots 4-7.
// In the 4x2 grid the four stacks stayed at their 4-player quadrant points, which fall in cells 1, 4, 5
// and 8: screen 5 showed screen 3's stack, screen 8 screen 4's, and screens 2, 3, 6 and 7 had none (user
// playtest, build #19). So:
//   - screens 4-7 get a stack each, made once per coin manager after the game's four, and given the
//     manager's calls for its own (start: vtable +12; each frame: +20 then +28);
//   - every slot's position is moved from its 4-player quadrant to its cell the way the HUD moves the
//     count (hud.part.h PlaceOuterEdge: kPointFromSide / kPointFromBottom from the cell's outer bottom
//     corner, scaled by the cell), keeping the stack's offset from the count scaled like the count
//     (ElementScale). x and y are layout units; z (1100) is left as the game set it (dividing the whole
//     position by the scale moved the stack, not shrank it: the layer doesn't draw it at that depth);
//   - the stack is drawn ElementScale times its size, like the count: its own scale (+236..+244, which its
//     update, vtable +20, multiplies into the model's scale and into its lift above its point) is set to
//     the value it was built with times that scale. At full size it covered the smaller count (user, build
//     #20 test: "the coins are overlapping the numbers"); in the 4-player layout it sits above the count.
namespace {
constexpr uint32_t kCoinStackObjectSize = 276;
constexpr uint32_t kCoinMgrStackCount = 8100; // u8: stacks the manager owns
constexpr uint32_t kCoinMgrStackArray = 8104; // CoinStack*[4]
constexpr uint32_t kCoinStackViewPos = 260;   // vec3
constexpr uint32_t kCoinStackViewPosSet = 272; // u8
constexpr uint32_t kCoinStackScale = 236;      // vec3
std::array<uint32_t, kExtraScreens> g_extraCoinStacks{};  // screens 4-7
uint32_t g_extraCoinStackMgr = 0;              // the coin manager they were made for
struct CoinStackSize {
    uint32_t stack;
    std::array<float, 3> built; // its scale as built
};
std::vector<CoinStackSize> g_coinStackSizes;
// The count control (CtrlRaceBattlePoint) whose SetPanePosition / SetPositionAnim is placing its stack.
uint32_t g_pointCtrlPlacing = 0;
constexpr uint32_t kPointCtrlRootPane = 0xBC; // nw4r::lyt::Pane* of a LayoutUIControl
constexpr uint32_t kPointPaneTrans = 0x2C;    // vec3 (Pane TransX/Y/Z)

void ResetExtraCoinStacks() {
    g_extraCoinStacks = {};
    g_extraCoinStackMgr = 0;
    g_coinStackSizes.clear();
}

// A stack drawn at `scale` times the size it was built with.
void SizeCoinStack(uint32_t stack, float scale) {
    if (!IsGuestPointer(stack)) {
        return;
    }
    auto it = std::find_if(g_coinStackSizes.begin(), g_coinStackSizes.end(),
                           [&](const CoinStackSize& c) { return c.stack == stack; });
    if (it == g_coinStackSizes.end()) {
        CoinStackSize c{stack, {}};
        for (uint32_t i = 0; i < 3; ++i) {
            c.built[i] = Memory::ReadFloat32(stack + kCoinStackScale + i * 4);
        }
        g_coinStackSizes.push_back(c);
        it = g_coinStackSizes.end() - 1;
    }
    for (uint32_t i = 0; i < 3; ++i) {
        Memory::WriteFloat32(stack + kCoinStackScale + i * 4, it->built[i] * scale);
    }
}

void CallExtraCoinStacks(CpuContext* ctx, uint32_t vtableOffset) {
    for (const uint32_t stack : g_extraCoinStacks) {
        if (!IsGuestPointer(stack)) {
            continue;
        }
        const CpuContext saved = *ctx;
        ctx->gpr[3] = stack;
        InvokeIndirectCpu(Memory::Read32(Memory::Read32(stack) + vtableOffset), ctx);
        *ctx = saved;
    }
}

// A slot's stack position moved from its 4-player quadrant to its cell (see above). False when the HUD
// isn't in the grid or hasn't been drawn yet (the position is then left as the game set it).
bool CoinStackInCell(uint32_t slot, const float in[3], float out[3]) {
    if (!HudForSpectators() || g_hudHalfW <= 0.0f || g_hudHalfH <= 0.0f || slot >= g_state.screens || in[2] <= 0.0f) {
        return false;
    }
    const float halfW = g_hudHalfW;
    const float halfH = g_hudHalfH;
    // The count where its 4-player layout has it: its root pane now (outside the HUD draw, which is the
    // only time the grid moves it), read from the control placing the stack. The stack's point is the
    // count's plus an offset (about 32 units up: the count is drawn at its pane, the stack above it).
    // Without the control (not expected), the HUD constants' corner.
    const uint32_t q = QuadrantOf(slot);
    const bool quadLeft = (q & 1u) == 0;
    float quadX = quadLeft ? -halfW + kPointFromSide : halfW - kPointFromSide;
    float quadY = (q < 2 ? 0.0f : -halfH) + kPointFromBottom;
    const uint32_t pane = IsGuestPointer(g_pointCtrlPlacing) ? Memory::Read32(g_pointCtrlPlacing + kPointCtrlRootPane) : 0u;
    if (IsGuestPointer(pane)) {
        quadX = Memory::ReadFloat32(pane + kPointPaneTrans);
        quadY = Memory::ReadFloat32(pane + kPointPaneTrans + 4);
    }
    // The count in the slot's cell, as PlaceOuterEdge puts it.
    const float cellW = 2.0f * halfW / static_cast<float>(GridColumns());
    const float k = CellScale();
    const float left = -halfW + static_cast<float>(GridColumn(slot)) * cellW;
    const float cellH = 2.0f * halfH / static_cast<float>(GridRows()); // halfH in the 2-row grids
    const float bottom = halfH - static_cast<float>(GridRow(slot) + 1) * cellH;
    const bool leftSide = GridColumns() == 3 || ColumnSide(slot) < 0;
    const float cellX = leftSide ? left + kPointFromSide * k : left + cellW - kPointFromSide * k;
    const float cellY = bottom + kPointFromBottom * k;
    // The stack's point in the layout (its view position at its own depth), moved with the count.
    const float e = ElementScale();
    const float x = cellX + (in[0] - quadX) * e;
    const float y = cellY + (in[1] - quadY) * e;
    out[0] = x;
    out[1] = y;
    out[2] = in[2];
    return true;
}
} // namespace

// The coin builder (USA 0x8086ED74), called once per coin in the arena's object list (about 90 calls in
// Delfino Pier); the first call also builds the game's four stacks. Screens 4-7's stacks are made once
// per manager, after the game's (build #13 made four per call and ran out of heap while the race loaded).
extern "C" void CoinMgr_Build_8087bacc(CpuContext* ctx) {
    const uint32_t mgr = ctx->gpr[3];
    MKW_GUEST_NEXT(8087BACC)(ctx);
    if (!g_state.active || mgr == g_extraCoinStackMgr || !RaceTableLive().active || RaceTableLive().screens <= kNativeLocals ||
        !IsGuestPointer(mgr) || Memory::Read8(mgr + kCoinMgrStackCount) != kNativeLocals ||
        !IsGuestPointer(Memory::Read32(mgr + kCoinMgrStackArray))) {
        return; // made already, or this race has no stacks (yet)
    }
    g_extraCoinStackMgr = mgr;
    g_extraCoinStacks = {};
    uint32_t made = 0;
    for (uint32_t s = kNativeLocals; s < RaceTableLive().screens && s < kBankedScreens; ++s) {
        if (!RaceTableLive().Has(s, kEvHud)) {
            continue; // no HUD, no count (a TV screen)
        }
        const CpuContext saved = *ctx;
        ctx->gpr[3] = kCoinStackObjectSize;
        MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
        const uint32_t stack = ctx->gpr[3];
        if (IsGuestPointer(stack)) {
            ctx->gpr[3] = stack;
            ctx->gpr[4] = s;
            MKW_GUEST_FUNC(80888620)(ctx); // the stack's constructor (USA 0x808841F0)
            ctx->gpr[3] = stack;
            InvokeIndirectCpu(Memory::Read32(Memory::Read32(stack) + 32), ctx); // load
            g_extraCoinStacks[s - kNativeLocals] = stack;
            CoinHudNoteStack(stack); // MKW_EIGHT_VIEW_COINMATRIX (this call doesn't pass the ctor hook)
            ++made;
        }
        *ctx = saved;
    }
    RT_LOGF("eight-view", "coin stacks: %u made for screens 5-%u%c", made, RaceTableLive().screens, 10);
}
REGISTER_NATIVE_WRAPPER_AS(0x8087BACC, CoinMgr_Build_8087bacc, "CoinMgr_Build_8087bacc");

// ObjectsMgr::Start's coin manager call (USA 0x8086F28C): the stacks' vtable +12.
extern "C" void CoinMgr_Start_8087bfe4(CpuContext* ctx) {
    MKW_GUEST_NEXT(8087BFE4)(ctx);
    CallExtraCoinStacks(ctx, 12);
}
REGISTER_NATIVE_WRAPPER_AS(0x8087BFE4, CoinMgr_Start_8087bfe4, "CoinMgr_Start_8087bfe4");

// The coin manager's per-frame stack update (USA 0x80875E00): vtable +20, then +28.
extern "C" void CoinMgr_UpdateStacks_80882b58(CpuContext* ctx) {
    MKW_GUEST_NEXT(80882B58)(ctx);
    for (const uint32_t offset : {20u, 28u}) {
        CallExtraCoinStacks(ctx, offset);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80882B58, CoinMgr_UpdateStacks_80882b58, "CoinMgr_UpdateStacks_80882b58");

// CtrlRaceBattlePoint::SetPanePosition / SetPositionAnim (USA 0x807E34EC / 0x807E3700): each calls USA
// 0x807E36B0 once for its stack; the control is noted for the call (CoinStackInCell reads its pane).
extern "C" void CtrlRaceBattlePoint_SetPanePosition_807ecd98(CpuContext* ctx) {
    const uint32_t before = g_pointCtrlPlacing;
    g_pointCtrlPlacing = ctx->gpr[3];
    MKW_GUEST_NEXT(807ECD98)(ctx);
    g_pointCtrlPlacing = before;
}
REGISTER_NATIVE_WRAPPER_AS(0x807ECD98, CtrlRaceBattlePoint_SetPanePosition_807ecd98, "CtrlRaceBattlePoint_SetPanePosition_807ecd98");

extern "C" void CtrlRaceBattlePoint_SetPositionAnim_807ecfac(CpuContext* ctx) {
    const uint32_t before = g_pointCtrlPlacing;
    g_pointCtrlPlacing = ctx->gpr[3];
    MKW_GUEST_NEXT(807ECFAC)(ctx);
    g_pointCtrlPlacing = before;
}
REGISTER_NATIVE_WRAPPER_AS(0x807ECFAC, CtrlRaceBattlePoint_SetPositionAnim_807ecfac, "CtrlRaceBattlePoint_SetPositionAnim_807ecfac");

// USA 0x807E36B0(manager, slot, position): the HUD puts a slot's stack beside its count. In the grid the
// position is moved into the slot's cell; slots 4-7 are screens 4-7's stacks.
extern "C" void CoinMgr_SetStackPosition_807ecf5c(CpuContext* ctx) {
    const int32_t slot = static_cast<int8_t>(ctx->gpr[4] & 0xFF);
    const uint32_t pos = ctx->gpr[5];
    if (slot < 0 || slot >= static_cast<int32_t>(kBankedScreens) || !IsGuestPointer(pos)) {
        MKW_GUEST_NEXT(807ECF5C)(ctx);
        return;
    }
    const float in[3] = {Memory::ReadFloat32(pos), Memory::ReadFloat32(pos + 4), Memory::ReadFloat32(pos + 8)};
    float out[3] = {in[0], in[1], in[2]};
    const bool moved = CoinStackInCell(static_cast<uint32_t>(slot), in, out);
    if (slot >= static_cast<int32_t>(kNativeLocals)) {
        const uint32_t stack = g_extraCoinStacks[static_cast<uint32_t>(slot - static_cast<int32_t>(kNativeLocals))];
        if (IsGuestPointer(stack)) {
            for (uint32_t i = 0; i < 3; ++i) {
                Memory::WriteFloat32(stack + kCoinStackViewPos + i * 4, out[i]);
            }
            Memory::Write8(stack + kCoinStackViewPosSet, 1);
            if (moved) {
                SizeCoinStack(stack, ElementScale());
            }
        }
        return; // the game's manager has no stack for this slot
    }
    if (!moved) {
        MKW_GUEST_NEXT(807ECF5C)(ctx);
        return;
    }
    const uint32_t mgr = ctx->gpr[3];
    if (IsGuestPointer(mgr) && static_cast<uint32_t>(slot) < Memory::Read8(mgr + kCoinMgrStackCount)) {
        SizeCoinStack(Memory::Read32(mgr + kCoinMgrStackArray + static_cast<uint32_t>(slot) * 4), ElementScale());
    }
    for (uint32_t i = 0; i < 3; ++i) {
        Memory::WriteFloat32(pos + i * 4, out[i]);
    }
    MKW_GUEST_NEXT(807ECF5C)(ctx);
    for (uint32_t i = 0; i < 3; ++i) {
        Memory::WriteFloat32(pos + i * 4, in[i]); // the caller's vector as it was
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x807ECF5C, CoinMgr_SetStackPosition_807ecf5c, "CoinMgr_SetStackPosition_807ecf5c");
