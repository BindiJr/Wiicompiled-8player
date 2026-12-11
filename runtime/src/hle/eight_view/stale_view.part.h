// Part of eight_view_mode.cpp: the stale-view check after each screen's CalcView (backlog B9).
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.
// Split out of detail_culling.part.h on Dec 11, 2026 (same code, by topic).

// nw4r::g3d::ScnRoot::CalcView(root) (USA 0x8006F9B0): computes every model's view matrices for
// the root's current camera (root +0xF4 camera index, cameras of 0x10C bytes from +0xF8), just
// before a screen's 3D is drawn. The root is kept for the spectator shadows below.
namespace {
uint32_t g_viewRoot = 0;
}

// ---- Stale-view check (backlog B9) --------------------------------------------------------------
// A model is drawn with the view matrices it last got from a CalcView. If it is drawn on a screen
// whose CalcView didn't compute them (its CALC_VIEW step switched off, bit 0x8 at ScnObj +0xCC, while
// its draw steps are on), it shows where it sits in front of another screen's camera: in the Dec 6,
// 2026 playtest racer 8's driver was drawn on screen 3 over that screen's own kart, in the pose it has
// on screen 8. The same symptom as the spectator shadows above, which got their own fix.
//
// Each screen's models get their visibility in ScnMgr::UpdateScnRoot (USA 0x8055E508: per model
// SetDisableDrawScnOptionsFromClipInfo / UpdateVisibility for the screen), and their view in the screen's
// draw (USA 0x805A87C0: ScnRoot::SetCurrentCamera, CalcView, then the draws). Right after CalcView, every
// model of the race's ScnMgrs (lists +88, +100, recorded from UpdateScnRoot; each ModelDirector's two
// EGG::ScnMdlEx at +20/+24, nw4r ScnObj at +0) that is in this root and whose draw steps are on (no 0x10
// gather-off, not both 0x20/0x40 draw-off) must have view (+0x6C) = this screen's camera x world (+0x3C). A model that doesn't is logged, with the
// screen whose camera its view matches; one whose view is another screen's (the B9 signature) gets
// this screen's view computed (G3dProc CALC_VIEW for this camera, as the shadows do).
//
// MKW_VIEW_CHECK: unset = check, log and fix (8-player races only); log = check and log only; 0 = off.
// Test switch MKW_TEST_STALE_VIEW=<racer 1-12>:<screen 1-8> switches CALC_VIEW off for that racer's
// driver model during that screen's CalcView (draws left on), which makes the B9 symptom on purpose
// (Launcher/Test-StaleView.ps1).
namespace {
enum class ViewCheckMode { Off, Log, Fix };
ViewCheckMode GetViewCheckMode() {
    static const ViewCheckMode mode = [] {
        const char* v = EnvSwitches::Get("MKW_VIEW_CHECK");
        if (v != nullptr && std::strcmp(v, "0") == 0) {
            return ViewCheckMode::Off;
        }
        if (v != nullptr && std::strcmp(v, "log") == 0) {
            return ViewCheckMode::Log;
        }
        return ViewCheckMode::Fix;
    }();
    return mode;
}

struct TestStaleView {
    int32_t racer = -1;  // 0-11
    int32_t screen = -1; // 0-7
};
TestStaleView GetTestStaleView() {
    static const TestStaleView t = [] {
        TestStaleView r;
        const char* v = EnvSwitches::Get("MKW_TEST_STALE_VIEW");
        unsigned racer = 0, screen = 0;
        if (v != nullptr && std::sscanf(v, "%u:%u", &racer, &screen) == 2 && racer >= 1 && racer <= 12 &&
            screen >= 1 && screen <= kBankedScreens) {
            r.racer = static_cast<int32_t>(racer - 1);
            r.screen = static_cast<int32_t>(screen - 1);
            RT_LOGF("view-check", "test: racer %u's driver drawn on screen %u without its view (MKW_TEST_STALE_VIEW)%c",
                    racer, screen, 10);
        }
        return r;
    }();
    return t;
}

constexpr uint32_t kScnObjFlags = 0xCC;      // nw4r::g3d::ScnObj: G3dProc steps switched off
constexpr uint32_t kScnObjWorldMtx = 0x3C;   // Mtx34
constexpr uint32_t kScnObjViewMtx = 0x6C;    // Mtx34
constexpr uint32_t kScnObjCalcViewOff = 0x8;
constexpr uint32_t kScnObjGatherOff = 0x10;
constexpr uint32_t kScnObjDrawOff = 0x60;    // opa 0x20 | xlu 0x40

struct Mtx34 {
    float m[3][4];
};
std::array<Mtx34, kMaxScreens> g_screenCamera{};
std::array<bool, kMaxScreens> g_screenCameraValid{};

Mtx34 ReadMtx34(uint32_t addr) {
    Mtx34 r;
    for (uint32_t i = 0; i < 3; ++i) {
        for (uint32_t j = 0; j < 4; ++j) {
            r.m[i][j] = Memory::ReadFloat32(addr + (i * 4 + j) * 4);
        }
    }
    return r;
}
Mtx34 Concat(const Mtx34& a, const Mtx34& b) {
    Mtx34 r;
    for (uint32_t i = 0; i < 3; ++i) {
        for (uint32_t j = 0; j < 4; ++j) {
            r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + (j == 3 ? a.m[i][3] : 0.0f);
        }
    }
    return r;
}
// How far apart two view matrices are: translation distance, and the largest rotation/scale
// difference relative to the matrix's own scale.
void MtxError(const Mtx34& v, const Mtx34& e, float& posErr, float& rotErr) {
    float d2 = 0.0f, scale = 1.0f, rot = 0.0f;
    for (uint32_t i = 0; i < 3; ++i) {
        const float d = v.m[i][3] - e.m[i][3];
        d2 += d * d;
        for (uint32_t j = 0; j < 3; ++j) {
            scale = std::max(scale, std::fabs(e.m[i][j]));
            rot = std::max(rot, std::fabs(v.m[i][j] - e.m[i][j]));
        }
    }
    posErr = std::sqrt(d2);
    rotErr = rot / scale;
}

struct ViewCheckStats {
    uint32_t screens = 0;  // screen checks since the last summary
    uint32_t stale = 0;    // stale views found
    uint32_t fixed = 0;    // of those, given this screen's view
    uint32_t logged = 0;   // detail lines written (capped)
    uint32_t wraps = 0;    // ring wraps within a frame (below)
    uint32_t wrapLogged = 0;
};
ViewCheckStats g_viewCheck;

// The view ring. nw4r::g3d::ScnMdlSimple keeps its view matrices in a ring of views (u8 +256 count, u8
// +257 current, u16 +258 matrices per view, arrays from +244): each CALC_VIEW (USA 0x800710C0) first
// moves to the next view, (current + 1) % count, then writes it, and a draw reads the current one. The
// draw's display lists load the matrices by index, a GPU-side read, which here happens when the GX worker
// runs the list (gx_dl.cpp), up to a frame behind the game thread. A model whose views are computed more
// times in a frame than its ring holds can have a slot rewritten by a later screen before the worker drew
// the earlier screen with it: that screen then shows the model as the later screen's camera sees it.
// Counted per model and frame; a ring that wraps within a frame is logged.
struct RingUse {
    uint32_t frame = 0;
    uint16_t calcs = 0;
    uint16_t screens = 0; // bit per screen computed this frame
    bool logged = false;
};
std::map<uint32_t, RingUse> g_ringUse; // ScnObj -> this frame's use
uint32_t g_viewFrame = 0;
int32_t g_lastViewScreen = 99;

// The ScnObj's ring size, or 0 when it doesn't look like a ScnMdlSimple.
uint32_t ViewRingSize(uint32_t scn) {
    const uint32_t count = Memory::Read8(scn + 256);
    const uint32_t current = Memory::Read8(scn + 257);
    const uint32_t matrices = Memory::Read16(scn + 258);
    if (count == 0 || count > 32 || current >= count || matrices == 0 || matrices > 1024 ||
        !IsGuestPointer(Memory::Read32(scn + 244))) {
        return 0;
    }
    return count;
}

// The fix for B9. ModelDirector::CreateScn (USA 0x80557B90) gives a model a ring of (global screen count
// + 1) views: one frame's worth for a model drawn on every screen, plus one, so the draws of a frame can
// still be read while the next is computed. The drivers are made while DriverController::Load runs with
// the global count at 4 (DriverController_Load_807c8758: their limb setup panics at 8), so with 8
// screens a driver's ring had 5 views for up to 8 computes a frame: screen 3's view slot was written
// again by screen 8 (3 + 5), and when the GX worker ran screen 3's draw after that, racer 8's driver
// showed on screen 3 as screen 8 sees it (Dec 6, 2026 playtest). Right after Load, each driver model's
// ring is grown to (screens + 1) views, the game's own rule: new arrays from the same heap (EGG::Heap::alloc,
// 32-byte aligned like the game's), the existing views copied over, the extra ones filled with the
// current view. The old arrays are part of the model's own allocation and go with it.
// MKW_EIGHT_VIEW_DRIVER_RINGS=0 leaves the rings at 5 (to check the symptom with the check above).
struct RingGrowth {
    uint32_t models = 0;
    uint32_t bytes = 0;
    uint32_t failed = 0;
    uint32_t from = 0;
    uint32_t to = 0;
};
RingGrowth g_ringGrowth;

bool GrowViewRing(CpuContext* ctx, uint32_t scn, uint32_t want) {
    const uint32_t count = ViewRingSize(scn);
    if (count == 0 || count >= want) {
        return false;
    }
    const uint32_t matrices = Memory::Read16(scn + 258);
    const uint32_t current = Memory::Read8(scn + 257);
    const auto align32 = [](uint32_t v) { return (v + 31u) & ~31u; };
    // pos (Mtx34), nrm (Mtx33), tex (Mtx34) arrays, each one stride per view; nrm and tex may be absent.
    const std::array<uint32_t, 3> offsets{244u, 248u, 252u};
    const std::array<uint32_t, 3> strides{align32(matrices * 48u), align32(matrices * 36u), align32(matrices * 48u)};
    std::array<uint32_t, 3> old{};
    uint32_t total = 0;
    for (size_t a = 0; a < 3; ++a) {
        old[a] = Memory::Read32(scn + offsets[a]);
        if (IsGuestPointer(old[a])) {
            total += strides[a] * want;
        }
    }
    const CpuContext saved = *ctx;
    // The heap the model itself lives in (EGG::Heap::FindContainHeap, PAL 0x80229ADC), so the new arrays
    // go away with the model. "The current heap" (0) was assumed to be that heap; if it ever wasn't, the
    // model kept arrays from a heap freed before it, which the GX worker reads every frame (audit A8).
    ctx->gpr[3] = scn;
    MKW_GUEST_FUNC(80229ADC)(ctx);
    const uint32_t heap = IsGuestPointer(ctx->gpr[3]) ? ctx->gpr[3] : 0u;
    if (heap == 0) {
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            RT_LOGF("eight-view", "driver rings: no heap found for model %08X; using the current heap%c", scn, 10);
        }
    }
    ctx->gpr[3] = total;
    ctx->gpr[4] = 32;   // alignment
    ctx->gpr[5] = heap; // 0: the current heap
    MKW_GUEST_FUNC(80229814)(ctx); // EGG::Heap::alloc(size, align, heap)
    const uint32_t block = ctx->gpr[3];
    *ctx = saved;
    if (!IsGuestPointer(block)) {
        ++g_ringGrowth.failed;
        return false;
    }
    uint32_t at = block;
    for (size_t a = 0; a < 3; ++a) {
        if (!IsGuestPointer(old[a])) {
            continue;
        }
        for (uint32_t v = 0; v < want; ++v) {
            const uint32_t from = old[a] + (v < count ? v : current) * strides[a];
            const uint32_t to = at + v * strides[a];
            for (uint32_t b = 0; b < strides[a]; b += 4) {
                Memory::Write32(to + b, Memory::Read32(from + b));
            }
        }
        Memory::Write32(scn + offsets[a], at);
        at += strides[a] * want;
    }
    Memory::Write8(scn + 256, static_cast<uint8_t>(want));
    ++g_ringGrowth.models;
    g_ringGrowth.bytes += total;
    g_ringGrowth.from = count;
    g_ringGrowth.to = want;
    return true;
}

void GrowDriverViewRings(CpuContext* ctx, uint32_t ctrl) {
    static const bool s_off = [] {
        const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_DRIVER_RINGS");
        return v != nullptr && std::strcmp(v, "0") == 0;
    }();
    if (s_off || !g_state.active || g_state.screens <= kNativeLocals || !IsGuestPointer(ctrl)) {
        return;
    }
    const uint32_t want = g_state.screens + 1;
    const mkw::DriverController driver(ctrl);
    for (const uint32_t md : {driver.ModelA(), driver.ModelB()}) {
        for (uint32_t sub = 0; IsGuestPointer(md) && sub < 2; ++sub) {
            const uint32_t egg = Memory::Read32(md + 20 + sub * 4);
            const uint32_t scn = IsGuestPointer(egg) ? Memory::Read32(egg) : 0;
            if (IsGuestPointer(scn)) {
                GrowViewRing(ctx, scn, want);
            }
        }
    }
}

// "racer N driver A/B" or "racer N (clip)" for a log line.
void DescribeModel(uint32_t md, char* out, size_t size) {
    const mkw::KartObjectManager karts = mkw::KartObjectManager::Get();
    for (uint32_t r = 0; karts.Valid() && r < mkw::kRacerCount; ++r) {
        const uint32_t pointers = karts.Kart(r).Pointers().Address();
        const uint32_t ctrl = IsGuestPointer(pointers) ? Memory::Read32(pointers + 20) : 0; // KartPointers +20
        if (!IsGuestPointer(ctrl)) {
            continue;
        }
        const mkw::DriverController driver(ctrl);
        if (driver.ModelA() == md || driver.ModelB() == md) {
            std::snprintf(out, size, "racer %u driver %c%s", r + 1, driver.ModelA() == md ? 'A' : 'B',
                          FullDetailDriver(r) ? " (one model everywhere)" : "");
            return;
        }
    }
    const uint32_t clip = mkw::ModelDirector(md).ClipPointer().Get();
    if (g_clipPool != 0 && clip >= g_clipPool && (clip - g_clipPool) % mkw::ClipInfo::kSize == 0) {
        const uint32_t index = (clip - g_clipPool) / mkw::ClipInfo::kSize;
        std::snprintf(out, size, index < mkw::kRacerCount ? "racer %u's clip" : "clip %u",
                      index < mkw::kRacerCount ? index + 1 : index);
        return;
    }
    std::snprintf(out, size, "-");
}

// The test switch's ScnObj (racer's driver model A), or 0.
uint32_t TestStaleViewScnObj() {
    const TestStaleView t = GetTestStaleView();
    if (t.racer < 0) {
        return 0;
    }
    const uint32_t pointers = mkw::KartObjectManager::Get().Kart(static_cast<uint32_t>(t.racer)).Pointers().Address();
    const uint32_t ctrl = IsGuestPointer(pointers) ? Memory::Read32(pointers + 20) : 0;
    const uint32_t md = IsGuestPointer(ctrl) ? mkw::DriverController(ctrl).ModelA() : 0;
    const uint32_t egg = IsGuestPointer(md) ? Memory::Read32(md + 20) : 0;
    return IsGuestPointer(egg) && IsGuestPointer(Memory::Read32(egg)) ? Memory::Read32(egg) : 0;
}

int32_t ScreenBeingDrawn() {
    const uint32_t node = Memory::Read32(MKW_GADDR(809C1830) + 0x18);
    const mkw::GameScreen screen = IsGuestPointer(node) ? mkw::RendererNode(node).Screen() : mkw::GameScreen();
    return screen.Valid() ? screen.Index().Get() : -1;
}

std::vector<uint32_t> g_viewScnMgrs; // the race's ScnMgrs (ScnMgr_UpdateScnRoot)
bool g_ringsLogged = false;          // the racers' driver rings, once per race

// One line with each racer's driver view rings (model A / B), once per race.
void LogDriverRings() {
    const mkw::KartObjectManager karts = mkw::KartObjectManager::Get();
    char line[12 * 16 + 1] = {};
    size_t used = 0;
    uint32_t smallest = 99;
    for (uint32_t r = 0; karts.Valid() && r < mkw::kRacerCount; ++r) {
        const uint32_t pointers = karts.Kart(r).Pointers().Address();
        const uint32_t ctrl = IsGuestPointer(pointers) ? Memory::Read32(pointers + 20) : 0;
        uint32_t rings[2] = {0, 0};
        for (uint32_t m = 0; m < 2 && IsGuestPointer(ctrl); ++m) {
            const uint32_t md = m == 0 ? mkw::DriverController(ctrl).ModelA() : mkw::DriverController(ctrl).ModelB();
            const uint32_t egg = IsGuestPointer(md) ? Memory::Read32(md + 20) : 0;
            const uint32_t scn = IsGuestPointer(egg) ? Memory::Read32(egg) : 0;
            rings[m] = IsGuestPointer(scn) ? ViewRingSize(scn) : 0;
            if (rings[m] != 0) {
                smallest = std::min(smallest, rings[m]);
            }
        }
        used += static_cast<size_t>(std::snprintf(line + used, sizeof(line) - used, "%u/%u ", rings[0], rings[1]));
    }
    RT_LOGF("view-check", "view rings of the drivers (racers 1-12, model A/B): %s(global screen count %u, %u screens)%c",
            line, mkw::GlobalScreenCount().Get(), g_state.screens, 10);
    if (g_ringGrowth.models != 0 || g_ringGrowth.failed != 0) {
        RT_LOGF("view-check", "driver view rings grown from %u to %u views: %u models, %u KB (%u not grown: no memory)%c",
                g_ringGrowth.from, g_ringGrowth.to, g_ringGrowth.models, g_ringGrowth.bytes / 1024, g_ringGrowth.failed, 10);
    }
    if (smallest != 99 && smallest <= g_state.screens) {
        RT_LOGF("view-check", "a driver's view ring of %u is too small for %u screens%c", smallest, g_state.screens, 10);
    }
}

// Whether a ScnObj hangs under the root (G3dObj parent pointer; +4 or +8 depending on the layout).
bool InRoot(uint32_t scn, uint32_t root) {
    for (const uint32_t parentOffset : {4u, 8u}) {
        uint32_t obj = scn;
        for (uint32_t depth = 0; depth < 12 && IsGuestPointer(obj); ++depth) {
            obj = Memory::Read32(obj + parentOffset);
            if (obj == root) {
                return true;
            }
        }
    }
    return false;
}

// MKW_VIEW_MATRIX_BATCH (docs/8-player/70-view-matrix-batch.md): the check's model list for all screens in one
// pass. The loop below used to walk every ScnMgr's two ModelDirector lists (linked lists, a few hundred to a few
// thousand directors, two EGG::ScnMdlEx pointers each) once per screen, to find the couple of dozen models that
// screen draws: 8 walks a frame, most of the check's 0.2 ms. The lists do not change between the screens of a
// frame, so with the switch on the first screen of a frame walks them once and keeps (director, sub, ScnObj);
// the other screens read only each ScnObj's flags. What is done per model is the same code either way.
// 1 = on; check = walk every screen as before and compare the kept list with it (any difference is counted and
// logged); unset or 0 = off.
enum class ViewBatchMode { Off, On, Check };
ViewBatchMode GetViewBatchMode() {
    static const ViewBatchMode mode = [] {
        const char* v = EnvSwitches::Get("MKW_VIEW_MATRIX_BATCH");
        if (v != nullptr && std::strcmp(v, "1") == 0) {
            RT_LOGF("view-check", "model list: one walk a frame for all screens (MKW_VIEW_MATRIX_BATCH=1)%c", 10);
            return ViewBatchMode::On;
        }
        if (v != nullptr && std::strcmp(v, "check") == 0) {
            RT_LOGF("view-check", "model list: one walk a frame, compared with a walk per screen (MKW_VIEW_MATRIX_BATCH=check)%c", 10);
            return ViewBatchMode::Check;
        }
        return ViewBatchMode::Off;
    }();
    return mode;
}
struct ViewModel {
    uint32_t md = 0;  // ModelDirector
    uint32_t scn = 0; // nw4r::g3d::ScnObj
    uint32_t sub = 0; // 0/1: which of the director's two models
};
std::vector<ViewModel> g_viewModels; // this frame's list (MKW_VIEW_MATRIX_BATCH)
struct ViewBatchStats {
    uint64_t screens = 0;    // screen checks compared (check mode)
    uint64_t models = 0;     // list entries compared
    uint64_t mismatches = 0; // screens whose walk differed from the kept list
    uint32_t logged = 0;
};
ViewBatchStats g_viewBatch;

// Every model of the race's ScnMgrs, in list order: f(director, sub, ScnObj).
template <typename F>
void ForEachViewModel(F&& f) {
    for (size_t mgrIndex = 0; mgrIndex < g_viewScnMgrs.size() * 2; ++mgrIndex) {
        const uint32_t scnMgr = g_viewScnMgrs[mgrIndex / 2];
        const uint32_t list = scnMgr + (mgrIndex % 2 == 0 ? 88u : 100u);
        const uint32_t link = Memory::Read16(list + 10);
        uint32_t md = Memory::Read32(list);
        for (uint32_t k = 0; IsGuestPointer(md) && k < 4096; ++k, md = Memory::Read32(md + link + 4)) {
            uint32_t previous = 0;
            for (uint32_t sub = 0; sub < 2; ++sub) {
                const uint32_t egg = Memory::Read32(md + 20 + sub * 4);
                const uint32_t scn = IsGuestPointer(egg) ? Memory::Read32(egg) : 0;
                if (!IsGuestPointer(scn) || scn == previous) {
                    continue;
                }
                previous = scn;
                f(md, sub, scn);
            }
        }
    }
}

void ViewCheckAfterCalcView(CpuContext* ctx) {
    const int32_t index = ScreenBeingDrawn();
    if (index < 0 || index >= static_cast<int32_t>(kMaxScreens) || !IsGuestPointer(g_viewRoot)) {
        return;
    }
    if (!g_ringsLogged) {
        g_ringsLogged = true;
        LogDriverRings();
    }
    const ViewCheckMode mode = GetViewCheckMode();
    // This screen's camera matrix (as ScnRoot::CalcView takes it), into scratch space below the guest
    // stack; it stays there for the G3dProc calls.
    const CpuContext savedCtx = *ctx;
    const uint32_t stack = ctx->gpr[1];
    const uint32_t scratch = (stack - 0x80u) & ~0xFu; // Camera handle at +0, Mtx34 at +0x10
    const uint32_t root = g_viewRoot;
    Memory::Write32(scratch, root + 0xF8u + Memory::Read8(root + 0xF4u) * 0x10Cu);
    ctx->gpr[1] = stack - 0x100u;
    ctx->gpr[3] = scratch;
    ctx->gpr[4] = scratch + 0x10u;
    MKW_GUEST_FUNC(8006A760)(ctx); // nw4r::g3d::Camera::GetCameraMtx
    const Mtx34 camera = ReadMtx34(scratch + 0x10u);
    g_screenCamera[static_cast<size_t>(index)] = camera;
    g_screenCameraValid[static_cast<size_t>(index)] = true;
    ++g_viewCheck.screens;
    const ViewBatchMode batch = GetViewBatchMode();
    if (index <= g_lastViewScreen) {
        ++g_viewFrame; // screens are drawn in order: a lower one starts the next frame
        if (g_ringUse.size() > 16384) {
            g_ringUse.clear(); // models of past races
        }
        if (batch != ViewBatchMode::Off) {
            g_viewModels.clear(); // the frame's one walk
            ForEachViewModel([](uint32_t md, uint32_t sub, uint32_t scn) { g_viewModels.push_back({md, scn, sub}); });
        }
    }
    g_lastViewScreen = index;
    uint32_t drawn = 0; // drawn models checked, for the first line below

    const auto checkModel = [&](const uint32_t md, const uint32_t sub, const uint32_t scn) {
        {
            {
                const uint32_t flags = Memory::Read32(scn + kScnObjFlags);
                if ((flags & kScnObjGatherOff) != 0 || (flags & kScnObjDrawOff) == kScnObjDrawOff || !InRoot(scn, root)) {
                    return; // not drawn on this screen
                }
                ++drawn;
                if (const uint32_t ring = ViewRingSize(scn); ring != 0) {
                    RingUse& use = g_ringUse[scn];
                    if (use.frame != g_viewFrame) {
                        use.frame = g_viewFrame;
                        use.calcs = 0;
                        use.screens = 0;
                    }
                    ++use.calcs;
                    use.screens |= static_cast<uint16_t>(1u << index);
                    if (use.calcs > ring) {
                        ++g_viewCheck.wraps;
                        if (!use.logged && g_viewCheck.wrapLogged < 40) {
                            use.logged = true;
                            ++g_viewCheck.wrapLogged;
                            char what[64];
                            DescribeModel(md, what, sizeof(what));
                            RT_LOGF("view-check",
                                    "view ring wraps in a frame: model %08X sub %u (%s), ring of %u views, computed %u "
                                    "times by screen %d (screens %02X); a draw of an earlier screen can read a later "
                                    "screen's view%c",
                                    md, sub, what, ring, use.calcs, index + 1, use.screens, 10);
                        }
                    }
                }
                const Mtx34 world = ReadMtx34(scn + kScnObjWorldMtx);
                const Mtx34 view = ReadMtx34(scn + kScnObjViewMtx);
                float posErr = 0.0f, rotErr = 0.0f;
                const Mtx34 expected = Concat(camera, world);
                MtxError(view, expected, posErr, rotErr);
                float reach = 0.0f;
                for (uint32_t i = 0; i < 3; ++i) {
                    reach = std::max(reach, std::fabs(expected.m[i][3]));
                }
                if (posErr <= 1.0f + 1e-4f * reach && rotErr <= 1e-3f) {
                    return;
                }
                // Whose camera the view was made with: the screen whose camera x world is nearest (the
                // model may have moved since, so within a frame's travel).
                int32_t from = -1;
                float fromPos = 0.0f, fromRot = 0.0f;
                for (uint32_t s = 0; s < kMaxScreens; ++s) {
                    if (s == static_cast<uint32_t>(index) || !g_screenCameraValid[s]) {
                        continue;
                    }
                    float p = 0.0f, q = 0.0f;
                    MtxError(view, Concat(g_screenCamera[s], world), p, q);
                    if (from < 0 || p < fromPos) {
                        from = static_cast<int32_t>(s);
                        fromPos = p;
                        fromRot = q;
                    }
                }
                const bool otherScreens = from >= 0 && fromPos < 400.0f && fromRot < 0.05f && fromPos < posErr;
                ++g_viewCheck.stale;
                bool fixed = false;
                if (mode == ViewCheckMode::Fix && otherScreens) {
                    const uint32_t vtable = Memory::Read32(scn);
                    const uint32_t proc = IsGuestPointer(vtable) ? Memory::Read32(vtable + 0xC) : 0;
                    if (IsGuestPointer(proc)) {
                        ctx->gpr[1] = stack - 0x100u;
                        ctx->gpr[3] = scn;
                        ctx->gpr[4] = 4; // G3DPROC_CALC_VIEW
                        ctx->gpr[5] = 0;
                        ctx->gpr[6] = scratch + 0x10u;
                        ctx->gpr[12] = proc;
                        ctx->ctr = proc;
                        Memory::Write32(scn + kScnObjFlags, flags & ~kScnObjCalcViewOff);
                        InvokeIndirectCpu(proc, ctx);
                        Memory::Write32(scn + kScnObjFlags, flags);
                        fixed = true;
                        ++g_viewCheck.fixed;
                    }
                }
                if (g_viewCheck.logged < 60) {
                    ++g_viewCheck.logged;
                    char what[64];
                    DescribeModel(md, what, sizeof(what));
                    RT_LOGF("view-check",
                            "screen %d: model %08X sub %u (%s) drawn with a view not made for it: md flags %08X "
                            "mask %04X, ScnObj flags %08X, off by %.0f (rot %.3f); nearest: %s %d (off by %.0f)%s%c",
                            index + 1, md, sub, what, mkw::ModelDirector(md).Flags().Get(), Memory::Read16(md + 8),
                            flags, posErr, rotErr, otherScreens ? "screen" : "no screen's camera, closest", from + 1,
                            fromPos, fixed ? "; given this screen's view" : "", 10);
                }
            }
        }
    };
    if (batch == ViewBatchMode::On) {
        for (size_t i = 0; i < g_viewModels.size(); ++i) {
            const ViewModel m = g_viewModels[i];
            checkModel(m.md, m.sub, m.scn);
        }
    } else {
        size_t at = 0;
        bool same = true;
        ForEachViewModel([&](uint32_t md, uint32_t sub, uint32_t scn) {
            if (batch == ViewBatchMode::Check) {
                same = same && at < g_viewModels.size() && g_viewModels[at].md == md && g_viewModels[at].sub == sub &&
                       g_viewModels[at].scn == scn;
                ++at;
            }
            checkModel(md, sub, scn);
        });
        if (batch == ViewBatchMode::Check) {
            ++g_viewBatch.screens;
            g_viewBatch.models += at;
            if (!same || at != g_viewModels.size()) {
                ++g_viewBatch.mismatches;
                if (g_viewBatch.logged < 20) {
                    ++g_viewBatch.logged;
                    RT_LOGF("view-check", "MKW_VIEW_MATRIX_BATCH check: screen %d: the walk gave %zu models, the frame's list has %zu%s%c",
                            index + 1, at, g_viewModels.size(), same ? "" : " (different entries)", 10);
                }
            }
            if (g_viewBatch.screens % 4800 == 0) {
                RT_LOGF("view-check", "MKW_VIEW_MATRIX_BATCH check: %llu screen checks, %llu list entries compared, %llu mismatches%c",
                        static_cast<unsigned long long>(g_viewBatch.screens), static_cast<unsigned long long>(g_viewBatch.models),
                        static_cast<unsigned long long>(g_viewBatch.mismatches), 10);
            }
        }
    }
    *ctx = savedCtx;
    static std::array<bool, kMaxScreens> s_announced{};
    if (!s_announced[static_cast<size_t>(index)] && drawn > 0) {
        s_announced[static_cast<size_t>(index)] = true;
        RT_LOGF("view-check", "screen %d: checking the views of %u drawn models (MKW_VIEW_CHECK %s)%c", index + 1,
                drawn, mode == ViewCheckMode::Fix ? "on: log and fix" : "log", 10);
    }
    // A summary every ~10 s of 8 screens at 60 fps, when anything was found.
    if (g_viewCheck.screens >= 4800) {
        if (g_viewCheck.stale != 0 || g_viewCheck.wraps != 0) {
            RT_LOGF("view-check", "%u stale views in %u screen draws (%u given their screen's view), %u view ring wraps%c",
                    g_viewCheck.stale, g_viewCheck.screens, g_viewCheck.fixed, g_viewCheck.wraps, 10);
        }
        const uint32_t logged = g_viewCheck.logged;
        const uint32_t wrapLogged = g_viewCheck.wrapLogged;
        g_viewCheck = {};
        g_viewCheck.logged = logged;
        g_viewCheck.wrapLogged = wrapLogged;
    }
}
} // namespace

// nw4r::g3d::ScnRoot::CalcView (above): the stale-view check runs right after it. The test switch
// switches CALC_VIEW off for its driver model during this screen's CalcView and the check.
extern "C" void ScnRoot_CalcView_8006fa50(CpuContext* ctx) {
    g_viewRoot = ctx->gpr[3];
    const bool check = g_state.active && GetViewCheckMode() != ViewCheckMode::Off && !g_viewScnMgrs.empty();
    uint32_t testScn = 0;
    uint32_t testFlags = 0;
    if (check && GetTestStaleView().screen >= 0 && ScreenBeingDrawn() == GetTestStaleView().screen) {
        testScn = TestStaleViewScnObj();
        if (testScn != 0) {
            testFlags = Memory::Read32(testScn + kScnObjFlags);
            Memory::Write32(testScn + kScnObjFlags, testFlags | kScnObjCalcViewOff);
        }
    }
    MKW_GUEST_NEXT(8006FA50)(ctx);
    if (check) {
        ViewCheckAfterCalcView(ctx);
    }
    if (testScn != 0) {
        // Back as it was, keeping any other step the game changed in between.
        const uint32_t now = Memory::Read32(testScn + kScnObjFlags);
        Memory::Write32(testScn + kScnObjFlags, (now & ~kScnObjCalcViewOff) | (testFlags & kScnObjCalcViewOff));
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8006FA50, ScnRoot_CalcView_8006fa50, "ScnRoot_CalcView_8006fa50");
