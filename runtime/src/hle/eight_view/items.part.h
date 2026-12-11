// Part of eight_view_mode.cpp: POW blocks and Bloopers.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// ---- POW blocks for 8 screens ------------------------------------------------------------------
// Item::PowMgr (40 bytes: +0 timer, +4 screen count, +8 user, +9.. per-racer hit flags, +0x18 one
// PowScreen* per screen) is made by PowMgr::CreateInstance (USA 0x807D9614), which has the
// constructor inlined and takes the race's screen count: with 8 screens it built 8 PowScreens and
// wrote pointers 5-8 past the end of the 40-byte object, over the next heap block's header. So
// while CreateInstance runs, its allocation grows to hold 8 (PowMgr::__ct, capped to 4 above, is
// not what the race calls).
//
// Each PowScreen (+0 ModelDirector of the falling POW block, +4 screen) is placed from its screen's
// camera and shown with the ModelDirector screen bit 0x10000 << screen, set and cleared by
// PowMgr::Init, PowMgr::AnimateModel and PowScreen::UpdateModel. For screens 4-7 that bit is one of
// the default flags (0x00B00000 for screens 4, 5 and 7), so it can't be read back as a request,
// and the hooks put it back after each call. Whether a screen's block is up is in its PowScreen
// instead: +8 holds the racer it was shown for (AnimateModel, for each racer hit), and 12 once it
// is hidden again (UpdateModel, Init). ModelDirector::UpdateVisibility shows a screens 4-7 block
// on its own screen only while that holds a racer.
namespace {
// The screens 4+ blocks use ModelDirector flag bits 0x10000 << screen (a u32: 16 screens at most).
static_assert(kMaxScreens <= 16);
// Room for one PowScreen* per race screen: 8 for the 6- and 8-screen races (as before), 12 with 12.
uint32_t PowMgrGrownSize() {
    return mkw::item::PowMgr::kScreensOffset + std::max(g_state.screens, kBankedScreens) * 4;
}
bool g_growPowMgr = false;
GrownBlocks g_powGrown;                // blocks grown during PowMgr::CreateInstance (audio_2d.part.h)
uint32_t g_powMgr8 = 0;                // the PowMgr with room for 8 screens
std::array<uint32_t, kMaxScreens - kNativeLocals> g_powModels{};  // screens 4-11: the POW block's ModelDirector
std::array<bool, kMaxScreens - kNativeLocals> g_powDefaultBit{};  // screens 4-11: the flag bit's value before any call

uint32_t PowScreenAt(uint32_t screen) {
    const mkw::item::PowMgr mgr(g_powMgr8);
    return mgr.Valid() && screen < mgr.ScreenCount().Get() && screen < kMaxScreens ? mgr.ScreenPointer(screen).Get() : 0;
}

// Puts the screens 4-7 blocks' screen bits back to their default flag values (those bits are
// default ModelDirector flags for screens 4-7, so the game's own writes to them are undone).
void RestorePowSpectatorBits() {
    for (uint32_t s = kNativeLocals; s < kMaxScreens; ++s) {
        const uint32_t md = g_powModels[s - kNativeLocals];
        if (!IsGuestPointer(md)) {
            continue;
        }
        const uint32_t bit = 0x10000u << s;
        const mkw::GuestRef<uint32_t> flags = mkw::ModelDirector(md).Flags();
        flags.Set(g_powDefaultBit[s - kNativeLocals] ? (flags.Get() | bit) : (flags.Get() & ~bit));
    }
}

} // namespace

bool GrowPowMgrAllocation(CpuContext* ctx) {
    if (g_growPowMgr && ctx->gpr[3] == mkw::item::PowMgr::kSize) {
        ctx->gpr[3] = PowMgrGrownSize(); // every 40-byte allocation in the call (GrownBlocks, audio_2d.part.h)
        return true;
    }
    return false;
}

void PowMgrAllocated(uint32_t mgr) { g_powGrown.Add(mgr); }

// Item::PowMgr::CreateInstance (USA 0x807D9614).
extern "C" void Item_PowMgr_CreateInstance_807b1bc0(CpuContext* ctx) {
    g_powMgr8 = 0;
    g_powModels = {};
    const bool grow = g_state.active && g_state.screens > kNativeLocals;
    g_powGrown = {};
    {
        const mkw::ScopedValue<bool> growing(g_growPowMgr, grow); // off again even if the call throws
        MKW_GUEST_NEXT(807B1BC0)(ctx);
    }
    // The manager is the grown block whose screen count (+4) is the race's.
    for (uint32_t i = 0; i < g_powGrown.count && g_powMgr8 == 0; ++i) {
        if (mkw::item::PowMgr(g_powGrown.blocks[i]).ScreenCount().Get() == g_state.screens) {
            g_powMgr8 = g_powGrown.blocks[i];
        }
    }
    // The grown block must be the manager: its screen count (+4) is the race's. Anything else means
    // the allocation that grew wasn't the manager's, and the manager overruns its 40 bytes.
    if (grow && (g_powMgr8 == 0 || mkw::item::PowMgr(g_powMgr8).ScreenCount().Get() != g_state.screens)) {
        RT_LOGF("eight-view", "POW: ERROR: the manager's allocation was not grown (block %08X); screens 5-8 get no POW%c",
                g_powMgr8, 10);
        g_powMgr8 = 0;
    }
    for (uint32_t s = kNativeLocals; s < kMaxScreens; ++s) {
        const uint32_t md = mkw::item::PowScreen(PowScreenAt(s)).Model();
        if (md != 0) {
            g_powModels[s - kNativeLocals] = md;
            g_powDefaultBit[s - kNativeLocals] = mkw::ModelDirector(md).Flags().Has(0x10000u << s);
        }
    }
    if (g_powMgr8 != 0) {
        RT_LOGF("eight-view", "POW: room for %u screens%c", mkw::item::PowMgr(g_powMgr8).ScreenCount().Get(), 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x807B1BC0, Item_PowMgr_CreateInstance_807b1bc0, "Item_PowMgr_CreateInstance_807b1bc0");

// Item::PowMgr::Init (USA 0x807D96FC), Item::PowMgr::AnimateModel (USA 0x807D9940) and
// Item::PowScreen::UpdateModel (USA 0x807DA430) set or clear the block's screen bit.
extern "C" void Item_PowMgr_Init_807b1ca8(CpuContext* ctx) {
    MKW_GUEST_NEXT(807B1CA8)(ctx);
    RestorePowSpectatorBits();
}
REGISTER_NATIVE_WRAPPER_AS(0x807B1CA8, Item_PowMgr_Init_807b1ca8, "Item_PowMgr_Init_807b1ca8");

extern "C" void Item_PowMgr_AnimateModel_807b1eec(CpuContext* ctx) {
    MKW_GUEST_NEXT(807B1EEC)(ctx);
    RestorePowSpectatorBits();
}
REGISTER_NATIVE_WRAPPER_AS(0x807B1EEC, Item_PowMgr_AnimateModel_807b1eec, "Item_PowMgr_AnimateModel_807b1eec");

extern "C" void Item_PowScreen_UpdateModel_807b29dc(CpuContext* ctx) {
    MKW_GUEST_NEXT(807B29DC)(ctx);
    RestorePowSpectatorBits();
}
REGISTER_NATIVE_WRAPPER_AS(0x807B29DC, Item_PowScreen_UpdateModel_807b29dc, "Item_PowScreen_UpdateModel_807b29dc");

// For ModelDirector::UpdateVisibility: whether md is a screens 4-7 POW block, and if so whether it
// shows on this screen.
bool PowSpectatorVisibility(uint32_t md, uint32_t screen, bool& show) {
    for (uint32_t s = kNativeLocals; s < kMaxScreens; ++s) {
        if (g_powModels[s - kNativeLocals] != 0 && g_powModels[s - kNativeLocals] == md) {
            const mkw::item::PowScreen ps(PowScreenAt(s));
            show = screen == s && ps.Valid() && ps.Racer().Get() < mkw::item::PowScreen::kNoRacer;
            return true;
        }
    }
    return false;
}

// ---- Bloopers for 8 screens --------------------------------------------------------------------
// Item::GessoMgr (84 bytes: +0 screen count, +4 user, +8 active, +0x44 one GessoScreen* per
// screen) is made by GessoMgr::CreateInstance (USA 0x807D5CC4), which allocates room for 4
// screens but builds one GessoScreen per race screen: with 8 screens it wrote pointers 5-8 past
// the end of the object. So while CreateInstance runs, its allocation grows to hold 8.
//
// Each GessoScreen (+0 state: 3 idle, 0 starting, 1 flying; +4 ModelDirector of the squid; +8
// screen; +0xE racer it flies for, 12 = none) is shown on its screen with the ModelDirector bit
// 0x10000 << screen, which UseBlooper and GessoScreen::UpdateModel set and clear. For screens 4-7
// the visibility check is folded onto screens 0-3, and three of those bits are default flags, so
// as with the POW block the bits are put back to their defaults after the game's calls and
// ModelDirector::UpdateVisibility shows a screens 4-7 squid on its own screen while it flies for a
// racer.
namespace {
// Room for one GessoScreen* per race screen (8 at least, as before; 12 with 12 screens).
uint32_t GessoMgrGrownSize() {
    return mkw::item::GessoMgr::kScreensOffset + std::max(g_state.screens, kBankedScreens) * 4;
}
bool g_growGessoMgr = false;
GrownBlocks g_gessoGrown; // blocks grown during GessoMgr::CreateInstance (audio_2d.part.h)
uint32_t g_gessoMgr8 = 0;
std::array<uint32_t, kMaxScreens - kNativeLocals> g_gessoModels{};  // screens 4-11: the squid's ModelDirector
std::array<bool, kMaxScreens - kNativeLocals> g_gessoDefaultBit{};  // screens 4-11: the flag bit's value when created

uint32_t GessoScreenAt(uint32_t screen) {
    const mkw::item::GessoMgr mgr(g_gessoMgr8);
    return mgr.Valid() && screen < mgr.ScreenCount().Get() && screen < kMaxScreens ? mgr.ScreenPointer(screen).Get() : 0;
}

void RestoreGessoSpectatorBits() {
    for (uint32_t s = kNativeLocals; s < kMaxScreens; ++s) {
        const uint32_t md = g_gessoModels[s - kNativeLocals];
        if (!IsGuestPointer(md)) {
            continue;
        }
        const uint32_t bit = 0x10000u << s;
        const mkw::GuestRef<uint32_t> flags = mkw::ModelDirector(md).Flags();
        flags.Set(g_gessoDefaultBit[s - kNativeLocals] ? (flags.Get() | bit) : (flags.Get() & ~bit));
    }
}
} // namespace

// For ModelDirector::UpdateVisibility: whether md is a screens 4-7 squid, and if so whether it
// shows on this screen.
bool GessoSpectatorVisibility(uint32_t md, uint32_t screen, bool& show) {
    for (uint32_t s = kNativeLocals; s < kMaxScreens; ++s) {
        if (g_gessoModels[s - kNativeLocals] != 0 && g_gessoModels[s - kNativeLocals] == md) {
            using mkw::item::GessoScreen;
            const GessoScreen gs(GessoScreenAt(s));
            // Phase 0 (starting: the squid rises over the user, before it is sent at anyone; its racer
            // is still kNoRacer then) shows too, as UseBlooper sets every screen's bit for it.
            const uint32_t state = gs.Valid() ? gs.StateWord().Get() : GessoScreen::kIdle;
            show = screen == s && state != GessoScreen::kIdle &&
                   (state == GessoScreen::kStarting || gs.Racer().Get() < GessoScreen::kNoRacer);
            return true;
        }
    }
    return false;
}

// Item::Player::UseBlooper (USA 0x807D4F74) and Item::GessoScreen::UpdateModel (USA 0x807D5510)
// set or clear the squid's screen bit.
extern "C" void Item_Player_UseBlooper_807a81b4(CpuContext* ctx) {
    MKW_GUEST_NEXT(807A81B4)(ctx);
    RestoreGessoSpectatorBits();
}
REGISTER_NATIVE_WRAPPER_AS(0x807A81B4, Item_Player_UseBlooper_807a81b4, "Item_Player_UseBlooper_807a81b4");

extern "C" void Item_GessoScreen_UpdateModel_807a8750(CpuContext* ctx) {
    MKW_GUEST_NEXT(807A8750)(ctx);
    RestoreGessoSpectatorBits();
}
REGISTER_NATIVE_WRAPPER_AS(0x807A8750, Item_GessoScreen_UpdateModel_807a8750, "Item_GessoScreen_UpdateModel_807a8750");

bool GrowGessoMgrAllocation(CpuContext* ctx) {
    if (g_growGessoMgr && ctx->gpr[3] == mkw::item::GessoMgr::kSize) { // every one in the call
        ctx->gpr[3] = GessoMgrGrownSize();
        return true;
    }
    return false;
}

void GessoMgrAllocated(uint32_t mgr) { g_gessoGrown.Add(mgr); }

// Item::GessoMgr::CreateInstance (USA 0x807D5CC4).
extern "C" void Item_GessoMgr_CreateInstance_807a8f04(CpuContext* ctx) {
    g_gessoMgr8 = 0;
    const bool grow = g_state.active && g_state.screens > kNativeLocals;
    g_gessoModels = {};
    g_gessoGrown = {};
    {
        const mkw::ScopedValue<bool> growing(g_growGessoMgr, grow); // off again even if the call throws
        MKW_GUEST_NEXT(807A8F04)(ctx);
    }
    // The manager is the grown block whose screen count (+0) is the race's.
    for (uint32_t i = 0; i < g_gessoGrown.count && g_gessoMgr8 == 0; ++i) {
        if (mkw::item::GessoMgr(g_gessoGrown.blocks[i]).ScreenCount().Get() == g_state.screens) {
            g_gessoMgr8 = g_gessoGrown.blocks[i];
        }
    }
    // As for the POW manager: the grown block must be the manager (screen count at +0).
    if (grow && (g_gessoMgr8 == 0 || mkw::item::GessoMgr(g_gessoMgr8).ScreenCount().Get() != g_state.screens)) {
        RT_LOGF("eight-view", "Blooper: ERROR: the manager's allocation was not grown (block %08X)%c", g_gessoMgr8, 10);
        g_gessoMgr8 = 0;
    }
    for (uint32_t s = kNativeLocals; s < kMaxScreens; ++s) {
        const uint32_t md = mkw::item::GessoScreen(GessoScreenAt(s)).Model();
        if (md != 0) {
            g_gessoModels[s - kNativeLocals] = md;
            g_gessoDefaultBit[s - kNativeLocals] = mkw::ModelDirector(md).Flags().Has(0x10000u << s);
        }
    }
    if (g_gessoMgr8 != 0) {
        RT_LOGF("eight-view", "Blooper: room for %u screens%c", mkw::item::GessoMgr(g_gessoMgr8).ScreenCount().Get(), 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x807A8F04, Item_GessoMgr_CreateInstance_807a8f04, "Item_GessoMgr_CreateInstance_807a8f04");

// ---- Blooper ink: the same share of the cell as in the base game ---------------------------------
// The ink over a player's view is drawn by Effects::Player::UpdateInkEffect (USA 0x8069B868), once per racer per
// frame, with five emitters (Effects::Player +684..+700). Their size is picked from the race's screen count:
// nothing for 1 screen, a vector scale of (0.75, 0.75) for 2 (Effects::Player +2760), and for 3 or more one
// float constant given to each emitter (its vtable +108): entry +44 of the function's constant table (USA
// 0x80898FD0, loaded into r31 by the function's first instructions). The blot's size follows the width of the
// racer's viewport only, so in a cell narrower for its height than the 4-player quadrant (4x2: half as wide) it
// covers less of the cell, about half the height the base game's does (captures, Dec 11, 2026; the size does not
// change with the camera's field of view). For the call that constant is multiplied by
// sqrt(quadrant shape / cell shape), so the blot covers the same share of the cell's area as in a 4-player race:
// 1.41 in the 4x2 grid, 1.22 in 3x2, 1.15 in 4x3, 1 in 3x3 (whatever the window's shape: it cancels).
// MKW_EIGHT_VIEW_INK_SCALE=0 turns it off; a number sets the factor for every cell (tuning).
namespace {
constexpr uint32_t kInkPlayerRacer = 302; // u8: the racer of an Effects::Player
constexpr uint32_t kInkTableScale = 44;   // float in the function's constant table: the emitters' scale at 3+ screens
constexpr float kInkScaleMax = 1.6f;      // the blot is about 0.6 of the cell's width: never wider than the cell

float InkScaleOverride() { // < 0: by the cell (default); 0: off; else the factor for every cell
    static const float s_value = [] {
        const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_INK_SCALE");
        if (v == nullptr || *v == 0) {
            return -1.0f;
        }
        const float f = std::strtof(v, nullptr);
        return f >= 0.0f && f <= 4.0f ? f : -1.0f;
    }();
    return s_value;
}

// The factor for the racer's screen; 1 when nothing is to change.
float InkScaleFor(uint32_t racer) {
    const float fixed = InkScaleOverride();
    if (fixed == 0.0f || !g_state.active || g_state.screens <= kNativeLocals || g_hudHalfW <= 0.0f || g_hudHalfH <= 0.0f) {
        return 1.0f;
    }
    const int32_t screen = EightViewScreenOfRacer(racer);
    if (screen < 0 || static_cast<uint32_t>(screen) >= g_state.screens) {
        return 1.0f;
    }
    if (fixed > 0.0f) {
        return fixed;
    }
    const Rect cell = CellInLayer(static_cast<uint32_t>(screen), g_hudHalfW, g_hudHalfH);
    if (cell.w <= 0.0f || cell.h <= 0.0f) {
        return 1.0f;
    }
    // quadrant shape / cell shape, both as width / height in the layer's units.
    const float ratio = (cell.h * g_hudHalfW) / (cell.w * g_hudHalfH);
    return std::clamp(std::sqrt(ratio), 1.0f / kInkScaleMax, kInkScaleMax);
}

// The address of the 3+ screen scale constant, read from the function's own "lis r31 / addi r31" pair (so it is
// right in every region); 0 when the code doesn't look as expected or the value isn't a plausible scale.
uint32_t InkScaleConstant() {
    static uint32_t s_address = 0;
    static bool s_looked = false;
    if (s_looked) {
        return s_address;
    }
    s_looked = true;
    const uint32_t entry = MKW_GADDR(8069FCF0);
    uint32_t high = 0, table = 0;
    bool haveHigh = false;
    for (uint32_t i = 0; i < 16 && table == 0; ++i) {
        const uint32_t op = Memory::Read32(entry + i * 4);
        if ((op & 0xFFFF0000u) == 0x3FE00000u) { // lis r31, high
            high = (op & 0xFFFFu) << 16;
            haveHigh = true;
        } else if (haveHigh && (op & 0xFFFF0000u) == 0x3BFF0000u) { // addi r31, r31, low
            table = high + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(op & 0xFFFFu)));
        }
    }
    const uint32_t address = table != 0 ? table + kInkTableScale : 0u;
    const float value = Memory::Contains(address, 4) ? Memory::ReadFloat32(address) : 0.0f;
    if (address != 0 && value > 0.05f && value < 20.0f) {
        s_address = address;
        RT_LOGF("eight-view", "ink: the 3+ screen scale constant is %.3f at %08X%c", value, address, 10);
    } else {
        RT_LOGF("eight-view", "ink: scale constant not found (table %08X, value %.3f): ink left as the game sizes it%c", table,
                value, 10);
    }
    return s_address;
}
} // namespace

extern "C" void Effects_Player_UpdateInkEffect_8069fcf0(CpuContext* ctx) {
    const uint32_t self = ctx->gpr[3];
    const float k = IsGuestPointer(self) ? InkScaleFor(Memory::Read8(self + kInkPlayerRacer)) : 1.0f;
    const uint32_t constant = k != 1.0f ? InkScaleConstant() : 0u;
    if (constant == 0) {
        MKW_GUEST_NEXT(8069FCF0)(ctx);
        return;
    }
    const float game = Memory::ReadFloat32(constant);
    Memory::WriteFloat32(constant, game * k);
    MKW_GUEST_NEXT(8069FCF0)(ctx);
    Memory::WriteFloat32(constant, game);
    static uint32_t s_logged = 0;
    if (s_logged < 3) {
        ++s_logged;
        RT_LOGF("eight-view", "ink: racer %u's blot scaled %.2f for its cell (%.3f -> %.3f)%c",
                Memory::Read8(self + kInkPlayerRacer) + 1u, k, game, game * k, 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8069FCF0, Effects_Player_UpdateInkEffect_8069fcf0, "Effects_Player_UpdateInkEffect_8069fcf0");

// The test switches' step counters below and in race_input.part.h, cleared at each race exit
// (ResetPerRaceState): "at update n" means n updates into each race, not only the first race of the run
// (audit D10).
namespace {
struct TestSwitchSteps {
    long pow = 0;
    long thunder = 0;
    long item = 0;
    long give = 0;
    long testPow = 0;
    bool padStartDone = false;
};
TestSwitchSteps g_testSwitchSteps;
} // namespace

void FrameCaptureBurst(const char* tag, uint32_t steps, uint32_t every); // frame_capture.cpp (file scope there)
// Test switch: MKW_EXP_POW_FRAME=<n> deploys a POW from racer 1 at PowMgr update n, then every 600
// updates (PowMgr::DeployPow, USA 0x807D9808), to check the POW blocks without waiting for one.
extern "C" void PowMgr_Update_807b22f8(CpuContext* ctx) {
    static const long at = [] {
        const char* v = EnvSwitches::Get("MKW_EXP_POW_FRAME");
        return v != nullptr ? std::strtol(v, nullptr, 10) : 0L;
    }();
    long& frames = g_testSwitchSteps.pow;
    if (at > 0 && ++frames >= at && (frames - at) % 600 == 0) {
        const SavedRegs regs = SaveRegisters(ctx);
        const uint32_t mgr = ctx->gpr[3];
        ctx->gpr[4] = 0;
        MKW_GUEST_FUNC(807B1DB4)(ctx);
        RestoreRegisters(ctx, regs);
        ctx->gpr[3] = mgr;
        RT_LOGF("eight-view", "test: POW deployed by racer 1%c", 10);
    }
    // Test switch MKW_TEST_POW=<update>[,<player>] (B37): one POW from that player (1-12, default 1) at PowMgr update
    // <update> (race steps since the race's POW manager was made), the same in every run. With MKW_CAPTURE_DIR set,
    // the next 240 race steps are captured every 6th (pow-step-NNNNNN.bmp: the warning, the fall and the hit).
    static const std::pair<long, long> s_testPow = [] {
        const char* v = EnvSwitches::Get("MKW_TEST_POW");
        if (v == nullptr || *v == 0) {
            return std::pair<long, long>{0, 0};
        }
        char* end = nullptr;
        const long at = std::strtol(v, &end, 10);
        const long player = (end != nullptr && *end == ',') ? std::strtol(end + 1, nullptr, 10) : 1L;
        return std::pair<long, long>{at, std::clamp(player, 1L, static_cast<long>(kMaxScreens))};
    }();
    long& testPowFrames = g_testSwitchSteps.testPow;
    if (s_testPow.first > 0 && ++testPowFrames == s_testPow.first) {
        const SavedRegs regs = SaveRegisters(ctx);
        const uint32_t mgr = ctx->gpr[3];
        ctx->gpr[4] = static_cast<uint32_t>(s_testPow.second - 1);
        MKW_GUEST_FUNC(807B1DB4)(ctx); // Item::PowMgr::DeployPow
        RestoreRegisters(ctx, regs);
        ctx->gpr[3] = mgr;
        RT_LOGF("eight-view", "test: POW deployed by racer %ld at POW update %ld%c", s_testPow.second, s_testPow.first, 10);
        FrameCaptureBurst("pow", 240, 6);
    }
    // Test switch: MKW_EXP_THUNDER_SCREEN=<1-8> makes the racer on that screen strike lightning
    // (Item::ObjThunder::ApplyToPlayers, USA 0x807A91C0) at update 700, then every 600 updates.
    static const long thunderScreen = [] {
        const char* v = EnvSwitches::Get("MKW_EXP_THUNDER_SCREEN");
        return v != nullptr ? std::strtol(v, nullptr, 10) : 0L;
    }();
    long& thunderFrames = g_testSwitchSteps.thunder;
    if (thunderScreen >= 1 && thunderScreen <= static_cast<long>(kBankedScreens) && ++thunderFrames >= 700 && (thunderFrames - 700) % 600 == 0) {
        const mkw::Racedata racedata = mkw::Racedata::Get();
        const uint32_t slot = static_cast<uint32_t>(thunderScreen - 1);
        const int8_t racer = racedata.Valid() ? static_cast<int8_t>(ScreenRacerAt(slot))
                                              : -1;
        if (racer >= 0) {
            const SavedRegs regs = SaveRegisters(ctx);
            const uint32_t self = ctx->gpr[3];
            ctx->gpr[3] = static_cast<uint32_t>(racer);
            MKW_GUEST_FUNC(807B7C20)(ctx);
            RestoreRegisters(ctx, regs);
            ctx->gpr[3] = self;
            RT_LOGF("eight-view", "test: lightning from screen %ld (racer %d)%c", thunderScreen, racer + 1, 10);
        }
    }
    // Test switch: MKW_EXP_ITEM=<bullet|blooper|mega>:<screen 1-8> makes the racer on that screen use
    // a Bullet Bill, Blooper or Mega Mushroom (Item::Player::ActivateMega, USA 0x8078F6A8) at update 1000, then every 600 updates (Item::Player::UseBullet, USA
    // 0x807D68BC; UseBlooper, USA 0x807D4F74; Item::Player = ItemDirector +0x14 [racer], 0x248
    // bytes each). The item count (+0x88 +8) is set to 1 first, as the use takes one away.
    static const std::pair<int, long> testItem = [] {
        const char* v = EnvSwitches::Get("MKW_EXP_ITEM");
        if (v == nullptr) {
            return std::pair<int, long>{0, 0};
        }
        const std::string text(v);
        const size_t colon = text.find(':');
        const std::string kind = text.substr(0, colon);
        const long screen = colon != std::string::npos ? std::strtol(text.c_str() + colon + 1, nullptr, 10) : 0;
        return std::pair<int, long>{kind == "bullet" ? 1 : kind == "blooper" ? 2 : kind == "mega" ? 3 : 0, screen};
    }();
    long& itemFrames = g_testSwitchSteps.item;
    if (testItem.first != 0 && testItem.second >= 1 && testItem.second <= static_cast<long>(kBankedScreens) && ++itemFrames >= 1000 &&
        (itemFrames - 1000) % 600 == 0) {
        const mkw::Racedata racedata = mkw::Racedata::Get();
        const uint32_t slot = static_cast<uint32_t>(testItem.second - 1);
        const int8_t racer = racedata.Valid() ? static_cast<int8_t>(ScreenRacerAt(slot))
                                              : -1;
        const mkw::item::Player itemPlayer =
            racer >= 0 ? mkw::item::Manager::Get().PlayerFor(static_cast<uint32_t>(racer)) : mkw::item::Player();
        if (racer >= 0 && itemPlayer.Valid()) {
            const uint32_t player = itemPlayer.Address();
            itemPlayer.ItemCount().Set(1);
            const SavedRegs regs = SaveRegisters(ctx);
            const uint32_t self = ctx->gpr[3];
            ctx->gpr[3] = player;
            if (testItem.first == 1) {
                MKW_GUEST_FUNC(807A9AFC)(ctx);
            } else if (testItem.first == 2) {
                MKW_GUEST_NEXT(807A81B4)(ctx);
            } else {
                MKW_GUEST_FUNC(807986B4)(ctx); // Item::Player::ActivateMega
            }
            RestoreRegisters(ctx, regs);
            ctx->gpr[3] = self;
            RT_LOGF("eight-view", "test: %s used by screen %ld (racer %d)%c", testItem.first == 1 ? "bullet" : testItem.first == 2 ? "blooper" : "mega",
                    testItem.second, racer + 1, 10);
        }
    }
    // Test switch: MKW_EXP_GIVE=<item id>[,<item id>...] puts an item in every racer's empty
    // inventory (Item::Player +0x88: +4 item, +8 count) at update 900, then every 300 updates,
    // cycling through the list (2 banana, 3 fake item box, 12 Blooper, 17 triple red shells, 18 triple
    // bananas); the CPUs use them themselves.
    static const std::vector<long> giveItems = [] {
        std::vector<long> items;
        const char* v = EnvSwitches::Get("MKW_EXP_GIVE");
        while (v != nullptr && *v != 0) {
            char* end = nullptr;
            items.push_back(std::strtol(v, &end, 10));
            v = (end != nullptr && *end == ',') ? end + 1 : nullptr;
        }
        return items;
    }();
    long& giveFrames = g_testSwitchSteps.give;
    if (!giveItems.empty() && ++giveFrames >= 900 && (giveFrames - 900) % 300 == 0) {
        const long item = giveItems[static_cast<size_t>((giveFrames - 900) / 300) % giveItems.size()];
        const mkw::item::Manager items = mkw::item::Manager::Get();
        if (items.PlayerFor(0).Valid()) {
            // A count of 1 for every item: a triple then holds one shell or banana. Giving triples their
            // real count (3, or through Item::PlayerInventory::SetItem, USA 0x807ADEE0) froze the game.
            static const bool s_pad5Hold = EnvSwitches::Get("MKW_EXP_PAD5_HOLD") != nullptr;
            // Only as many as the game itself would hand out: the roulette's own check,
            // Item::Manager::IsThereCapacityForItem(item) (USA 0x80790BDC), counts the objects out plus the
            // items already held (so each give here is seen by the next). Past it, firing one makes
            // Item::ObjHolder::Spawn (USA 0x8078CDF8) loop forever: blue shells (1 pooled object) froze every
            // race with MKW_EXP_GIVE=7, 4 players too (docs/8-player/06-eight-view-mode.md, Dec 2, 2026).
            const auto hasRoom = [ctx](long it) {
                const SavedRegs regs = SaveRegisters(ctx);
                ctx->gpr[3] = static_cast<uint32_t>(it);
                MKW_GUEST_FUNC(80799BE8)(ctx); // Item::Manager::IsThereCapacityForItem
                const bool room = (ctx->gpr[3] & 0xFFu) != 0;
                RestoreRegisters(ctx, regs);
                return room;
            };
            for (uint32_t r = 0; r < kPlayerCount; ++r) {
                const mkw::item::Player inv = items.PlayerFor(r);
                // With the pad 5 test switch, racer 5's item is replaced even when it has one.
                if ((inv.ItemCount().Get() == 0 || (s_pad5Hold && r == 4)) && hasRoom(item)) {
                    inv.ItemId().Set(static_cast<uint32_t>(item));
                    inv.ItemCount().Set(1u);
                }
            }
        }
    }
    MKW_GUEST_NEXT(807B22F8)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807B22F8, PowMgr_Update_807b22f8, "PowMgr_Update_807b22f8");

// Test switch MKW_TEST_END_RACE, for checking what happens between races without racing to the
// finish: F9 (settings_overlay.cpp) ends the race for everyone, as if all the players had finished
// (GMDataVS::CanRaceEnd answers yes, boot_race.cpp); the standings are the order at that moment.
// A number instead of 1 also ends it by itself that many seconds after GO (headless tests).
namespace {
std::atomic<bool> g_endRaceRequested{false};

const char* TestEndRaceSetting() {
    static const char* v = EnvSwitches::Get("MKW_TEST_END_RACE");
    return (v != nullptr && std::strcmp(v, "0") != 0) ? v : nullptr;
}
} // namespace

void EightViewRequestEndRace() {
    if (TestEndRaceSetting() != nullptr && !g_endRaceRequested.exchange(true)) {
        RT_LOGF("eight-view", "test: ending the race (MKW_TEST_END_RACE)%c", 10);
    }
}

bool EightViewEndRaceRequested() {
    return g_endRaceRequested.load();
}

// Audio::RaceMgr +41, the number of local players still racing (u8). SetKartSound (USA 0x8070BCB0)
// counts only the 4 karts it can list, but KartActor::UpdateLapSounds (USA 0x807048AC) takes one off
// for every local kart (+224) that finishes. With more than 4 local racers it went 4 -> 0 -> 255.
// Its reader, KartActor::PlayEngineSound (USA 0x80705BC0), mixes the engines for 2, 3 or 4 players
// still racing and as solo otherwise. Kept at the number of local racers still racing, at most 4.
namespace {
void KeepAudioPlayersRacing() {
    const mkw::Raceinfo raceinfo = mkw::Raceinfo::Get();
    if (!IsGuestPointer(g_audioRaceMgr) || raceinfo.PlayersArray() == 0) {
        return;
    }
    uint32_t locals = 0;
    uint32_t racing = 0;
    for (uint32_t r = 0; r < kPlayerCount; ++r) {
        const mkw::RaceinfoPlayer info = raceinfo.Player(r);
        if (!IsLocalRacer(r) || !info.Valid()) {
            continue;
        }
        ++locals;
        racing += info.Finished() ? 0u : 1u;
    }
    if (locals > kNativeLocals) {
        mkw::audio::RaceMgr(g_audioRaceMgr).LocalsRacing().Set(static_cast<uint8_t>(std::min(racing, kNativeLocals)));
    }
}

// The TV screen's racer, as the 3-player race's 4th screen does it. The game builds three extra TV
// cameras for that screen, one per human (hudPlayerIds[0..2]), and every 600 frames switches the
// screen to the next one (USA 0x8059E3F8, run from Kart::Manager::Update; set up by RaceCameraMgr::
// __ct only when 3 local players race on 4 screens). Each runs its own automatic camera
// (AutoCameraMoverRace), which follows the kart RaceCamera::Update reloads every frame from the
// camera's racer index (+0x9C). So here: the TV screen's one camera gets the next player's racer
// index every 600 race steps (10 s), starting with player 1, the same order as the game's.
uint32_t g_tvSteps = 0;
uint32_t g_tvPlayer = 0;
constexpr uint32_t kTvSwitchSteps = 600;
} // namespace
