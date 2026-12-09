// Part of eight_view_mode.cpp: Coin Runners coin-pile matrix (diagnostic only).
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// ---- Coin Runners: which kart coin piles each screen draws --------------------------------------
// Test switch MKW_EIGHT_VIEW_COINMATRIX=1 (off by default; reads only, changes nothing). Works with
// the 8-player mode on or off, so the base game's 4-player race is the reference.
// docs/8-player/24-battle-mode.md, "Coin Runners coins on screens 5-8"; the check that reads these
// lines is Launcher/Test-CoinMatrix.ps1.
//
// - The pile over each kart (one per racer, USA ctor 0x8088395C, ModelDirector at +8): CoinPileOf, from
//   the coin pile code in detail_culling.part.h.
// - The screen being drawn: ScnMgrRace::Draw (USA 0x805A6DB0) sets up the screen's fog and lights
//   (USA 0x805A36CC, its only caller) with the screen index in r4, then draws the race models.
// - "Drawn": after nw4r::g3d::ScnRoot::DrawOpa / DrawXlu (USA 0x8006FB80 / 0x8006FC00), the pile's
//   g3d object is in the root's gathered draw list (root +232: ScnObjGather, opa ScnObj*[] at +4 with
//   count +16, xlu at +8 with count +20). So it is visible on that screen and not culled.
//   A ModelDirector's g3d objects: the first word of what +20 and +24 point to (ModelDirector::
//   UpdateVisibility, USA 0x8055888C, hands those to its vtable +32).
// - Coins: the coin manager's u8 per racer at +7954 (CoinMgr_Init in detail_culling.part.h notes it).
//
// Once a second, one line per screen, from the last full frame of that screen:
//   coinmatrix: screen N racer R: drawn [a b ...] coins c1 c2 ... c12 frames F: f1 f2 ... f12
// N is 1-based, R the racer on that screen (1-based, 0 = none), "drawn" the 1-based racers whose pile
// was drawn in that frame (below), coins at the start of that screen's draw in that frame; "frames F"
// counts that screen's frames in the second and f1..f12 how many of them drew each racer's pile. Then
// "| listed L options o1..o12": entries in the screen's lists, and each pile's ScnObj option word (+204).
// Being in the gathered list is not yet being drawn: nw4r::g3d::ScnMdlSimple::G3dProc (USA 0x80071410)
// returns at once for task t when option bit 1 << (t - 1) is set (0x20 DRAW_OPA, 0x40 DRAW_XLU), and the game
// sets those per screen (ModelDirector::UpdateVisibility; a hidden pile reads 0x68). Which piles are listed
// was the same on every screen. So "drawn" = listed and not both 0x20 and 0x40 set. (Builds before Dec 6,
// 07:45 logged "listed" as "drawn"; Launcher/Test-CoinMatrix.ps1 applies the option bits to those logs too.
// Verified Dec 6, 2026: the 4-player reference matches the rule in every cell, and the frame captures agree.)
uint32_t CoinPileOf(uint32_t racer); // detail_culling.part.h, with the coin manager code

namespace {
bool CoinMatrixOn() {
    static const bool s_on = [] {
        const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_COINMATRIX");
        return v != nullptr && std::strcmp(v, "1") == 0;
    }();
    return s_on;
}

constexpr uint32_t kCoinPileModel = 8;     // ModelDirector*
constexpr uint32_t kCoinMgrCoins = 7954;   // u8[12]
constexpr uint32_t kScnRootGather = 232;   // ScnObjGather*
constexpr uint32_t kCoinMatrixScreens = kBankedScreens;

struct CoinMatrix {
    uint32_t mgr = 0;
    int32_t screen = -1;                             // the screen being drawn
    // Per screen: this frame so far, and the last full frame.
    std::array<uint16_t, kCoinMatrixScreens> cur{};
    // Diagnostics, this frame so far and the last full frame: entries in the gathered lists (opa + xlu)
    // summed over the screen's ScnRoot draws, and each pile's g3d option word (ScnObj +204) at the scan.
    std::array<uint32_t, kCoinMatrixScreens> curListed{};
    std::array<uint32_t, kCoinMatrixScreens> lastListed{};
    std::array<std::array<uint32_t, kPlayerCount>, kCoinMatrixScreens> curOptions{};
    std::array<std::array<uint32_t, kPlayerCount>, kCoinMatrixScreens> lastOptions{};
    std::array<std::array<uint8_t, kPlayerCount>, kCoinMatrixScreens> curCoins{};
    std::array<bool, kCoinMatrixScreens> started{};
    std::array<uint16_t, kCoinMatrixScreens> last{};
    std::array<std::array<uint8_t, kPlayerCount>, kCoinMatrixScreens> lastCoins{};
    std::array<bool, kCoinMatrixScreens> lastValid{};
    // Per screen, this second: frames, and frames that drew each racer's pile.
    std::array<uint32_t, kCoinMatrixScreens> frames{};
    std::array<std::array<uint32_t, kPlayerCount>, kCoinMatrixScreens> drawnFrames{};
    std::chrono::steady_clock::time_point lastLog{};
    bool cameraLogged = false;
};
CoinMatrix g_coinMatrix;

void CoinHudReset();                // below, with the coin HUD
void CoinHudFrame(uint32_t screen); // below
void CoinHudLog();                  // below

void CoinMatrixReset() {
    g_coinMatrix = CoinMatrix{};
    CoinHudReset();
}

void CoinMatrixNoteManager(uint32_t mgr) {
    if (CoinMatrixOn()) {
        g_coinMatrix.mgr = mgr;
        RT_LOGF("eight-view", "coinmatrix: coin manager %08X\n", mgr);
        // The HUD's element scale in this grid (the grid table), which the screens' coin stacks follow
        // (Launcher/Test-CoinMatrix.ps1 reads it for the stacks' expected size).
        RT_LOGF("eight-view", "coinhud: grid %ux%u element %.3f%c", GridColumns(), GridRows(), RaceGrid().element, 10);
    }
}

// The racer on a screen (0-based), or -1.
int32_t CoinMatrixRacerOnScreen(uint32_t screen) {
    if (g_state.active) {
        return EightViewRacerOnScreen(screen);
    }
    const mkw::RaceScenario scenario = Scenario();
    if (!scenario.Valid()) {
        return -1;
    }
    for (uint32_t r = 0; r < kPlayerCount; ++r) {
        const uint32_t entry = PlayerEntry(scenario.Address(), r);
        if (Memory::Read32(entry + kPlayerType) != kTypeNone &&
            static_cast<int8_t>(Memory::Read8(entry + kPlayerScreen)) == static_cast<int32_t>(screen)) {
            return static_cast<int32_t>(r);
        }
    }
    return -1;
}

void CoinMatrixLog() {
    CoinMatrix& m = g_coinMatrix;
    for (uint32_t s = 0; s < kCoinMatrixScreens; ++s) {
        if (!m.lastValid[s]) {
            continue;
        }
        char drawn[kPlayerCount * 4 + 1] = {};
        size_t at = 0;
        for (uint32_t r = 0; r < kPlayerCount; ++r) {
            if ((m.last[s] & (1u << r)) != 0) {
                at += static_cast<size_t>(std::snprintf(drawn + at, sizeof(drawn) - at, at == 0 ? "%u" : " %u", r + 1));
            }
        }
        char coins[kPlayerCount * 4 + 1] = {};
        char counts[kPlayerCount * 6 + 1] = {};
        size_t ca = 0;
        size_t na = 0;
        for (uint32_t r = 0; r < kPlayerCount; ++r) {
            ca += static_cast<size_t>(std::snprintf(coins + ca, sizeof(coins) - ca, r == 0 ? "%u" : " %u", m.lastCoins[s][r]));
            na += static_cast<size_t>(std::snprintf(counts + na, sizeof(counts) - na, r == 0 ? "%u" : " %u",
                                                    std::min<uint32_t>(m.drawnFrames[s][r], 9999u)));
        }
        char options[kPlayerCount * 9 + 1] = {};
        size_t oa = 0;
        for (uint32_t r = 0; r < kPlayerCount; ++r) {
            oa += static_cast<size_t>(std::snprintf(options + oa, sizeof(options) - oa, r == 0 ? "%X" : " %X", m.lastOptions[s][r]));
        }
        RT_LOGF("eight-view", "coinmatrix: screen %u racer %d: drawn [%s] coins %s frames %u: %s | listed %u options %s\n",
                s + 1, CoinMatrixRacerOnScreen(s) + 1, drawn, coins, m.frames[s], counts, m.lastListed[s], options);
        m.frames[s] = 0;
        m.drawnFrames[s] = {};
    }
}
} // namespace


// ScnMgrRace::Draw's fog and light setup (USA 0x805A36CC; screen index in r4): a screen's draw starts.
extern "C" void ScnMgrRace_SetupScreen_805ae5f4(CpuContext* ctx) {
    if (CoinMatrixOn()) {
        CoinMatrix& m = g_coinMatrix;
        const int32_t screen = static_cast<int32_t>(ctx->gpr[4]);
        m.screen = screen >= 0 && screen < static_cast<int32_t>(kCoinMatrixScreens) ? screen : -1;
        if (m.screen >= 0) {
            const uint32_t s = static_cast<uint32_t>(m.screen);
            if (m.started[s]) {
                m.last[s] = m.cur[s];
                m.lastCoins[s] = m.curCoins[s];
                m.lastValid[s] = true;
                m.lastListed[s] = m.curListed[s];
                m.lastOptions[s] = m.curOptions[s];
                ++m.frames[s];
                for (uint32_t r = 0; r < kPlayerCount; ++r) {
                    if ((m.cur[s] & (1u << r)) != 0) {
                        ++m.drawnFrames[s][r];
                    }
                }
            }
            CoinHudFrame(s);
            m.started[s] = IsGuestPointer(m.mgr);
            m.cur[s] = 0;
            m.curListed[s] = 0;
            m.curOptions[s] = {};
            for (uint32_t r = 0; r < kPlayerCount; ++r) {
                m.curCoins[s][r] = IsGuestPointer(m.mgr) ? Memory::Read8(m.mgr + kCoinMgrCoins + r) : 0;
            }
            const auto now = std::chrono::steady_clock::now();
            if (s == 0 && IsGuestPointer(m.mgr) && now - m.lastLog >= std::chrono::seconds(1)) {
                m.lastLog = now;
                CoinMatrixLog();
                CoinHudLog();
            }
        }
    }
    MKW_GUEST_NEXT(805AE5F4)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805AE5F4, ScnMgrRace_SetupScreen_805ae5f4, "ScnMgrRace_SetupScreen_805ae5f4");

namespace {
// After a ScnRoot draw: mark the piles in its gathered lists as drawn on the current screen.
void CoinMatrixScanRoot(uint32_t root) {
    CoinMatrix& m = g_coinMatrix;
    if (m.screen < 0 || !IsGuestPointer(m.mgr) || !IsGuestPointer(root)) {
        return;
    }
    const uint32_t gather = Memory::Read32(root + kScnRootGather);
    if (!IsGuestPointer(gather)) {
        return;
    }
    if (!m.cameraLogged) {
        m.cameraLogged = true;
        RT_LOGF("eight-view", "coinmatrix: first scanned draw: screen %d, root %08X camera %u\n", m.screen + 1, root,
                Memory::Read8(root + 0xF4));
    }
    // Each pile's g3d objects.
    std::array<std::array<uint32_t, 4>, kPlayerCount> objs{};
    bool any = false;
    for (uint32_t r = 0; r < kPlayerCount; ++r) {
        const uint32_t pile = CoinPileOf(r);
        if (pile == 0) {
            continue;
        }
        const uint32_t md = Memory::Read32(pile + kCoinPileModel);
        if (!IsGuestPointer(md)) {
            continue;
        }
        for (uint32_t k = 0; k < 2; ++k) {
            const uint32_t holder = Memory::Read32(md + 20 + 4 * k);
            if (IsGuestPointer(holder)) {
                objs[r][2 * k] = holder;
                objs[r][2 * k + 1] = Memory::Read32(holder);
                any = true;
                if (k == 0 && IsGuestPointer(objs[r][1])) {
                    m.curOptions[static_cast<uint32_t>(m.screen)][r] = Memory::Read32(objs[r][1] + 204);
                }
            }
        }
    }
    if (!any) {
        return;
    }
    const uint32_t s = static_cast<uint32_t>(m.screen);
    for (uint32_t list = 0; list < 2; ++list) {
        const uint32_t array = Memory::Read32(gather + 4 + 4 * list);
        const uint32_t count = Memory::Read32(gather + 16 + 4 * list);
        if (!IsGuestPointer(array) || count > 8192) {
            continue;
        }
        m.curListed[s] += count;
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t obj = Memory::Read32(array + 4 * i);
            if (obj == 0) {
                continue;
            }
            for (uint32_t r = 0; r < kPlayerCount; ++r) {
                const auto& o = objs[r];
                // Listed, and its draw tasks not both switched off for this screen (see the top of the file).
                const uint32_t scnObj = (obj == o[0] || obj == o[1]) ? o[1] : (obj == o[2] || obj == o[3]) ? o[3] : 0u;
                if (IsGuestPointer(scnObj) && (Memory::Read32(scnObj + 204) & 0x60u) != 0x60u) {
                    m.cur[s] = static_cast<uint16_t>(m.cur[s] | (1u << r));
                }
            }
        }
    }
}
} // namespace

// ---- Each screen's own coin HUD: the count and its coin stack ------------------------------------
// Same switch. In a 4-player race each screen shows its racer's coin count (CtrlRaceBattlePoint, value shown
// at +408, HUD slot at +0x190) in its bottom corner, with a stack of coins beside it. The stack is a 3D
// object per screen (USA ctor 0x808841F0: screen at +176, ModelDirector at +8, coin pieces at +180[0..9],
// view-space position at +260..+268), placed from the count's pane by CtrlRaceBattlePoint::SetPanePosition
// through USA 0x807E36B0(manager, slot, position). Logged once a second per screen, from the last full frame:
//   coinhud: screen N racer R coins C: stacks [S:m/p@inX,Y ...] count [slot V ...]
// (@in/out X,Y~H: where stack S's model lands on screen N and H its height on screen per model unit, normalised device coordinates -1..1, "in" when in
// front of the camera and inside the screen; 9,9 = behind the camera.)
// S = the stack's own screen (1-based) for every stack with anything drawn on screen N, m = 1 when its own
// model was drawn, p = how many of its coin pieces were drawn (same "drawn" as the piles: listed and not
// both draw tasks off); count = every count control's HUD slot (1-based) and shown value. Plus, once a
// second, "coinhud: stack S: pos x y z set f pieces ..." with each stack's view-space position.
namespace {
constexpr uint32_t kCoinStackScreenOffset = 176; // s8
constexpr uint32_t kCoinStackModelOffset = 8;    // ModelDirector*
constexpr uint32_t kCoinStackPieces = 180;       // [10]
constexpr uint32_t kCoinStackPos = 260;          // vec3, view space
constexpr uint32_t kCoinStackPosSet = 272;       // u8
constexpr uint32_t kBattlePointValue = 408;      // u32, the count shown
constexpr uint32_t kCtrlHudSlot = 0x190;         // u8
constexpr uint32_t kHudStacks = kBankedScreens;

struct CoinHud {
    std::vector<uint32_t> stacks;                 // stack objects, as built
    std::array<uint32_t, kHudStacks> pointCtrl{};          // count control per HUD slot (last seen updating)
    std::array<std::array<uint8_t, kHudStacks>, kCoinMatrixScreens> curPieces{};
    std::array<std::array<uint8_t, kHudStacks>, kCoinMatrixScreens> lastPieces{};
    std::array<uint8_t, kCoinMatrixScreens> curModels{}; // bit per stack screen: its own model drawn
    std::array<uint8_t, kCoinMatrixScreens> lastModels{};
    std::array<uint8_t, kCoinMatrixScreens> curAny{};    // bit per stack screen: anything of it drawn
    std::array<std::vector<uint32_t>, kCoinMatrixScreens> curObjs{}; // objects counted this frame (opa and xlu scans see the same lists)
    std::array<uint8_t, kCoinMatrixScreens> lastAny{};
    bool typesLogged = false;
    // Where each stack's own model lands on each screen: normalised device coordinates from its view
    // matrix (ScnObj +108, computed for the screen's camera before the draw) and the camera's projection
    // (ScnRoot camera +0x30, 4x4); in = in front of the camera and inside the screen.
    std::array<std::array<float, kHudStacks>, kCoinMatrixScreens> curNdcX{}, curNdcY{}, lastNdcX{}, lastNdcY{};
    // Its height on screen in the same units: the model's view-space y axis length over the depth, times
    // the projection's y scale (one model unit tall at its point).
    std::array<std::array<float, kHudStacks>, kCoinMatrixScreens> curSize{}, lastSize{};
    std::array<uint8_t, kCoinMatrixScreens> curIn{}, lastIn{};
};
CoinHud g_coinHud;

void CoinHudReset() {
    g_coinHud = CoinHud{};
}

// The g3d objects of a ModelDirector (see the piles).
void ModelObjects(uint32_t md, std::vector<uint32_t>& out) {
    if (!IsGuestPointer(md)) {
        return;
    }
    for (uint32_t k = 0; k < 2; ++k) {
        const uint32_t holder = Memory::Read32(md + 20 + 4 * k);
        if (IsGuestPointer(holder)) {
            out.push_back(Memory::Read32(holder));
        }
    }
}

// Called at a screen's draw start (with the piles' frame bookkeeping).
void CoinHudFrame(uint32_t s) {
    CoinHud& h = g_coinHud;
    h.lastPieces[s] = h.curPieces[s];
    h.lastModels[s] = h.curModels[s];
    h.lastAny[s] = h.curAny[s];
    h.lastNdcX[s] = h.curNdcX[s];
    h.lastNdcY[s] = h.curNdcY[s];
    h.lastSize[s] = h.curSize[s];
    h.lastIn[s] = h.curIn[s];
    h.curIn[s] = 0;
    h.curPieces[s] = {};
    h.curModels[s] = 0;
    h.curAny[s] = 0;
    h.curObjs[s].clear();
}

void CoinHudScanRoot(uint32_t root, uint32_t s) {
    CoinHud& h = g_coinHud;
    if (h.stacks.empty()) {
        return;
    }
    const uint32_t gather = Memory::Read32(root + kScnRootGather);
    if (!IsGuestPointer(gather)) {
        return;
    }
    // Each stack's model objects and its pieces' objects (a piece is logged once by type to learn it).
    struct Obj {
        uint32_t obj;
        uint8_t stack;
        bool piece;
    };
    std::vector<Obj> objs;
    for (const uint32_t stack : h.stacks) {
        if (!IsGuestPointer(stack)) {
            continue;
        }
        const int32_t screen = static_cast<int8_t>(Memory::Read8(stack + kCoinStackScreenOffset));
        if (screen < 0 || screen >= static_cast<int32_t>(kHudStacks)) {
            continue;
        }
        const uint32_t md = Memory::Read32(stack + kCoinStackModelOffset);
        std::vector<uint32_t> list;
        ModelObjects(md, list);
        for (const uint32_t o : list) {
            objs.push_back({o, static_cast<uint8_t>(screen), false});
        }
        const uint32_t mdVtable = IsGuestPointer(md) ? Memory::Read32(md) : 0u;
        for (uint32_t i = 0; i < 10; ++i) {
            const uint32_t piece = Memory::Read32(stack + kCoinStackPieces + 4 * i);
            if (!IsGuestPointer(piece)) {
                continue;
            }
            list.clear();
            if (Memory::Read32(piece) == mdVtable) {
                ModelObjects(piece, list); // a ModelDirector
            } else if (IsGuestPointer(Memory::Read32(piece + 8)) && Memory::Read32(Memory::Read32(piece + 8)) == mdVtable) {
                ModelObjects(Memory::Read32(piece + 8), list); // an object with its ModelDirector at +8
            } else {
                list.push_back(piece); // a g3d object itself
            }
            for (const uint32_t o : list) {
                objs.push_back({o, static_cast<uint8_t>(screen), true});
            }
            if (!h.typesLogged) {
                h.typesLogged = true;
                RT_LOGF("eight-view", "coinhud: stack of screen %d piece %u at %08X: words %08X %08X %08X (model vtable %08X)\n",
                        screen + 1, i, piece, Memory::Read32(piece), Memory::Read32(piece + 4), Memory::Read32(piece + 8), mdVtable);
            }
        }
    }
    for (uint32_t list = 0; list < 2; ++list) {
        const uint32_t array = Memory::Read32(gather + 4 + 4 * list);
        const uint32_t count = Memory::Read32(gather + 16 + 4 * list);
        if (!IsGuestPointer(array) || count > 8192) {
            continue;
        }
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t obj = Memory::Read32(array + 4 * i);
            if (!IsGuestPointer(obj) || (Memory::Read32(obj + 204) & 0x60u) == 0x60u) {
                continue;
            }
            if (std::find(h.curObjs[s].begin(), h.curObjs[s].end(), obj) != h.curObjs[s].end()) {
                continue;
            }
            h.curObjs[s].push_back(obj);
            for (const Obj& o : objs) {
                if (o.obj != obj) {
                    continue;
                }
                h.curAny[s] = static_cast<uint8_t>(h.curAny[s] | (1u << o.stack));
                if (o.piece) {
                    if (h.curPieces[s][o.stack] < 255) {
                        ++h.curPieces[s][o.stack];
                    }
                } else {
                    h.curModels[s] = static_cast<uint8_t>(h.curModels[s] | (1u << o.stack));
                    // Project its view-space origin with this root's current camera.
                    const uint32_t cam = root + 0xF8 + Memory::Read8(root + 0xF4) * 0x10Cu + 0x30;
                    const float vx = Memory::ReadFloat32(obj + 108 + 12);
                    const float vy = Memory::ReadFloat32(obj + 108 + 28);
                    const float vz = Memory::ReadFloat32(obj + 108 + 44);
                    float c[4];
                    for (uint32_t row = 0; row < 4; ++row) {
                        c[row] = Memory::ReadFloat32(cam + row * 16) * vx + Memory::ReadFloat32(cam + row * 16 + 4) * vy +
                                 Memory::ReadFloat32(cam + row * 16 + 8) * vz + Memory::ReadFloat32(cam + row * 16 + 12);
                    }
                    if (c[3] > 0.0f) {
                        const float nx = c[0] / c[3];
                        const float ny = c[1] / c[3];
                        h.curNdcX[s][o.stack] = nx;
                        const float ax = Memory::ReadFloat32(obj + 108 + 4);
                        const float ay = Memory::ReadFloat32(obj + 108 + 20);
                        const float az = Memory::ReadFloat32(obj + 108 + 36);
                        h.curSize[s][o.stack] =
                            std::sqrt(ax * ax + ay * ay + az * az) * std::fabs(Memory::ReadFloat32(cam + 16 + 4)) / c[3];
                        h.curNdcY[s][o.stack] = ny;
                        if (std::fabs(nx) <= 1.0f && std::fabs(ny) <= 1.0f) {
                            h.curIn[s] = static_cast<uint8_t>(h.curIn[s] | (1u << o.stack));
                        }
                    } else {
                        h.curNdcX[s][o.stack] = 9.0f; // behind the camera
                        h.curNdcY[s][o.stack] = 9.0f;
                    }
                }
            }
        }
    }
}

void CoinHudLog() {
    CoinHud& h = g_coinHud;
    const CoinMatrix& m = g_coinMatrix;
    char counts[kHudStacks * 10 + 1] = {};
    size_t ca = 0;
    for (uint32_t slot = 0; slot < kHudStacks; ++slot) {
        const uint32_t ctrl = h.pointCtrl[slot];
        if (IsGuestPointer(ctrl)) {
            ca += static_cast<size_t>(std::snprintf(counts + ca, sizeof(counts) - ca, ca == 0 ? "%u %u" : " %u %u", slot + 1,
                                                    Memory::Read32(ctrl + kBattlePointValue)));
        }
    }
    for (uint32_t s = 0; s < kCoinMatrixScreens; ++s) {
        if (!m.lastValid[s]) {
            continue;
        }
        char stacks[kHudStacks * 40 + 1] = {};
        size_t sa = 0;
        for (uint32_t k = 0; k < kHudStacks; ++k) {
            if ((h.lastAny[s] & (1u << k)) != 0) {
                sa += static_cast<size_t>(std::snprintf(stacks + sa, sizeof(stacks) - sa, sa == 0 ? "%u:%u/%u@%s%.2f,%.2f~%.4f" : " %u:%u/%u@%s%.2f,%.2f~%.4f",
                                                        k + 1, (h.lastModels[s] >> k) & 1u, h.lastPieces[s][k],
                                                        ((h.lastIn[s] >> k) & 1u) != 0 ? "in" : "out", h.lastNdcX[s][k], h.lastNdcY[s][k],
                                                        h.lastSize[s][k]));
            }
        }
        const int32_t racer = CoinMatrixRacerOnScreen(s);
        const uint32_t coins = racer >= 0 ? m.lastCoins[s][static_cast<uint32_t>(racer)] : 0u;
        RT_LOGF("eight-view", "coinhud: screen %u racer %d coins %u: stacks [%s] count [%s]\n", s + 1, racer + 1, coins, stacks,
                counts);
    }
    for (const uint32_t stack : h.stacks) {
        if (!IsGuestPointer(stack)) {
            continue;
        }
        uint32_t pieces = 0;
        for (uint32_t i = 0; i < 10; ++i) {
            pieces += IsGuestPointer(Memory::Read32(stack + kCoinStackPieces + 4 * i)) ? 1u : 0u;
        }
        RT_LOGF("eight-view", "coinhud: stack %d: pos %.1f %.1f %.1f set %u pieces %u\n",
                static_cast<int8_t>(Memory::Read8(stack + kCoinStackScreenOffset)) + 1,
                Memory::ReadFloat32(stack + kCoinStackPos), Memory::ReadFloat32(stack + kCoinStackPos + 4),
                Memory::ReadFloat32(stack + kCoinStackPos + 8), Memory::Read8(stack + kCoinStackPosSet), pieces);
    }
}
} // namespace

namespace {
// A stack made outside the game's builder (coin_stacks.part.h, screens 5-8).
void CoinHudNoteStack(uint32_t stack) {
    if (CoinMatrixOn() && IsGuestPointer(stack)) {
        g_coinHud.stacks.push_back(stack);
        RT_LOGF("eight-view", "coinhud: stack for screen %d at %08X (made for the grid)%c",
                static_cast<int8_t>(Memory::Read8(stack + kCoinStackScreenOffset)) + 1, stack, 10);
    }
}
} // namespace

// The per-screen coin stack: USA ctor 0x808841F0(stack, screen).
extern "C" void CoinStack_ct_80888620(CpuContext* ctx) {
    const uint32_t stack = ctx->gpr[3];
    MKW_GUEST_NEXT(80888620)(ctx);
    if (CoinMatrixOn() && IsGuestPointer(stack)) {
        g_coinHud.stacks.push_back(stack);
        RT_LOGF("eight-view", "coinhud: stack for screen %d at %08X\n",
                static_cast<int8_t>(Memory::Read8(stack + kCoinStackScreenOffset)) + 1, stack);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80888620, CoinStack_ct_80888620, "CoinStack_ct_80888620");

// CtrlRaceBattlePoint::OnUpdate (USA 0x807E3888): note the control by its HUD slot.
extern "C" void CtrlRaceBattlePoint_OnUpdate_807ed134(CpuContext* ctx) {
    const uint32_t ctrl = ctx->gpr[3];
    MKW_GUEST_NEXT(807ED134)(ctx);
    if (CoinMatrixOn() && IsGuestPointer(ctrl)) {
        const uint32_t slot = Memory::Read8(ctrl + kCtrlHudSlot);
        if (slot < kHudStacks) {
            g_coinHud.pointCtrl[slot] = ctrl;
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x807ED134, CtrlRaceBattlePoint_OnUpdate_807ed134, "CtrlRaceBattlePoint_OnUpdate_807ed134");

// nw4r::g3d::ScnRoot::DrawOpa / DrawXlu (USA 0x8006FB80 / 0x8006FC00).
extern "C" void ScnRoot_DrawOpa_8006fc20(CpuContext* ctx) {
    const uint32_t root = ctx->gpr[3];
    MKW_GUEST_NEXT(8006FC20)(ctx);
    if (CoinMatrixOn()) {
        CoinMatrixScanRoot(root);
        if (g_coinMatrix.screen >= 0 && IsGuestPointer(root)) {
            CoinHudScanRoot(root, static_cast<uint32_t>(g_coinMatrix.screen));
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8006FC20, ScnRoot_DrawOpa_8006fc20, "ScnRoot_DrawOpa_8006fc20");

extern "C" void ScnRoot_DrawXlu_8006fca0(CpuContext* ctx) {
    const uint32_t root = ctx->gpr[3];
    MKW_GUEST_NEXT(8006FCA0)(ctx);
    if (CoinMatrixOn()) {
        CoinMatrixScanRoot(root);
        if (g_coinMatrix.screen >= 0 && IsGuestPointer(root)) {
            CoinHudScanRoot(root, static_cast<uint32_t>(g_coinMatrix.screen));
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8006FCA0, ScnRoot_DrawXlu_8006fca0, "ScnRoot_DrawXlu_8006fca0");
