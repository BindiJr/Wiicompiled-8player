// Part of eight_view_mode.cpp: culling for screens 5-12, and culling with each cell's real view.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.
// Split out of detail_culling.part.h on Dec 11, 2026 (same code, by topic).

// ---- Culling for screens 4-7 -------------------------------------------------------------------
// ClipInfoMgr::Update builds one frustum per screen, for the global screen count of screens, into a
// four-entry table (manager +0x1C, 96 bytes each), taking screen i's camera from a camera list
// (PAL 0x809C1868: +4 count, +8 camera array). It then sets each object's ClipInfo flags[screen]
// (u8[4] at ClipInfo +0x20, bit 0 = culled). Neither table has room for screens 4-7.
//
// So Update runs twice: first with the camera list shifted four entries on, which fills slots 0-3
// with screens 4-7's culling, copied into g_spectatorClip; then normally, for screens 0-3. When a
// model is drawn on screen 4-7 (SetDisableDrawScnOptionsFromClipInfo), its saved flag is put in the
// slot the game reads for the duration of the call.
//
// MKW_EIGHT_VIEW_CULL=0 turns this off and clears every culled flag instead (nothing culled), the
// earlier behaviour, for comparison.
namespace {

bool CullingDisabled() {
    static const bool off = [] {
        const char* value = EnvSwitches::Get("MKW_EIGHT_VIEW_CULL");
        return value != nullptr && std::strcmp(value, "0") == 0;
    }();
    return off;
}

uint32_t g_clipPool = 0;
// Screens 4-11's culling (index = screen - kNativeLocals): one spectator pass per bank of 4 screens (4-7, and
// 8-11 with 12 screens), each filling the ClipInfo's 4 screen slots.
constexpr uint32_t kSpectatorSlots = kMaxScreens - kNativeLocals;
static_assert(kSpectatorSlots % mkw::ClipInfo::kScreenSlots == 0, "whole banks of ClipInfo screen slots");
std::vector<std::array<uint8_t, kSpectatorSlots>> g_spectatorClip; // per ClipInfo, flags for screens 4-11
std::vector<std::array<uint32_t, kSpectatorSlots>> g_spectatorDistance; // per ClipInfo, distances for screens 4-11
bool g_spectatorClipValid = false;

// The ClipInfo at index i of a pool (mkw::ClipInfoMgr::Entry), and its four per-screen flags read as
// one word, as the game itself tests them.
mkw::ClipInfo ClipAt(uint32_t pool, uint32_t i) { return mkw::ClipInfoMgr().Entry(pool, i); }
mkw::GuestRef<uint32_t> AllScreenFlags(mkw::ClipInfo clip) {
    return mkw::GuestRef<uint32_t>(clip.ScreenFlags(0).Address());
}
// A model's ClipInfo, read without a check, as before (the callers check the pool index).
mkw::ClipInfo ModelClip(uint32_t md) { return mkw::ClipInfo(mkw::ModelDirector(md).ClipPointer().Get()); }

void ClearCulledFlags(uint32_t pool, uint32_t used) {
    for (uint32_t i = 0; i < used && i < mkw::ClipInfoMgr::kAssumedMaxEntries; ++i) {
        const mkw::ClipInfo clip = ClipAt(pool, i);
        for (uint32_t s = 0; s < mkw::ClipInfo::kScreenSlots; ++s) {
            const mkw::GuestRef<uint8_t> flags = clip.ScreenFlags(s);
            const uint8_t value = flags.Get();
            if (value & mkw::ClipInfo::kFlagCulled) {
                flags.Set(static_cast<uint8_t>(value & ~mkw::ClipInfo::kFlagCulled));
            }
        }
    }
}

} // namespace

// ClipInfos whose screen 0 culled bit was cleared for the spectator screens (see below); screen 0
// itself still doesn't draw them.
std::vector<uint8_t> g_slot0Unculled;
std::vector<uint8_t> g_itemClip; // per ClipInfo: 1 when it belongs to an item object

// Culling with each cell's real view (B28): per ClipInfo, bit s = outside screen s's view (ComputeViewOutside).
std::vector<uint16_t> g_viewOutside; // per ClipInfo: bit s set = outside screen s's real view
bool g_viewOutsideValid = false;
uint32_t g_cullViewFrames = 0;
// MKW_EIGHT_VIEW_CAMERALOG=1 (docs/8-player/74 section 10, culling vs the cell): once, at the 600th Update, the four
// frustum slots as the previous Update left them (manager +0x1C, 96 bytes each) and the first cameras of the camera
// list (PAL 0x809C1868: +4 count, +8 array), as floats, to compare the culling volume with each cell's view.
void LogCullingFrustums(uint32_t manager) {
    static const bool s_on = EnvSwitches::Get("MKW_EIGHT_VIEW_CAMERALOG") != nullptr;
    static uint32_t s_calls = 0;
    if (!s_on || ++s_calls != 600 || !IsGuestPointer(manager)) {
        return;
    }
    const auto floats = [](uint32_t addr, uint32_t count) {
        std::string out;
        char buf[24];
        for (uint32_t i = 0; i < count; ++i) {
            std::snprintf(buf, sizeof(buf), " %.4g", Memory::ReadFloat32(addr + i * 4u));
            out += buf;
        }
        return out;
    };
    RT_LOGF("eight-view", "cameralog: manager %08X words:%s%c", manager, [&] {
        std::string out;
        char buf[16];
        for (uint32_t i = 0; i < 16; ++i) {
            std::snprintf(buf, sizeof(buf), " %08X", Memory::Read32(manager + i * 4u));
            out += buf;
        }
        return out;
    }().c_str(), 10);
    // The frustum table: a pointer among the manager's first words (96 bytes a screen: six planes of 4 floats).
    for (const uint32_t at : {0x1Cu, 0x20u, 0x24u, 0x14u}) {
        const uint32_t table = Memory::Read32(manager + at);
        if (!IsGuestPointer(table) || table == Memory::Read32(manager + 0x10)) {
            continue;
        }
        for (uint32_t slot = 0; slot < mkw::ClipInfo::kScreenSlots; ++slot) {
            RT_LOGF("eight-view", "cameralog: +%02X frustum %u:%s%c", at, slot, floats(table + slot * 96u, 24).c_str(), 10);
        }
    }
    const uint32_t list = MKW_GADDR(809C1868);
    const uint32_t count = Memory::Read32(list + 4);
    const uint32_t array = Memory::Read32(list + 8);
    for (uint32_t i = 0; i < count && i < 4 && IsGuestPointer(array); ++i) {
        const uint32_t camera = Memory::Read32(array + i * 4u);
        if (IsGuestPointer(camera)) {
            RT_LOGF("eight-view", "cameralog: camera %u %08X:%s%c", i, camera, floats(camera, 40).c_str(), 10);
        }
    }
}

// ---- Culling with each cell's real view (doc 40 B28, docs/8-player/74 section 11) -------------------------------
// The game's frustum (ClipInfoMgr +0x1C, 96 bytes a screen slot: eye, near, then six inward unit normals; A, C, E, F
// are left, right, top, bottom) is built with tan(fovy) where the view uses tan(fovy / 2): twice the view's angle
// each way, so at 8-12 screens 30-70% of what a cell keeps is off its view. The game's culled flags also decide
// which objects it updates (about 40 places skip work for an object culled on all four slots: shadows, effects), so
// they are left exactly as the game sets them. Instead, each screen's real view (+10% in tan, plus the object's
// radius) is computed here from the same frustum axes and the screen's camera (fovy +16, canvas width / height +8 /
// +12, and the Vert+ scale at 0x80386F24), and only the per-screen draw decision
// (SetDisableDrawScnOptionsFromClipInfo) is handed "culled" for an object outside it: drawing only.
// On by default since Dec 11, 2026 (doc 40 P16: 0.3-0.65 ms a frame, pictures identical); MKW_EIGHT_VIEW_CULL_VIEW=0
// turns it off, and MKW_EIGHT_VIEW_CAMERALOG=1 then still counts.
bool CullViewOn() {
    static const bool on = [] {
        const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_CULL_VIEW");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    return on;
}
bool CullViewCount() {
    static const bool on = EnvSwitches::Get("MKW_EIGHT_VIEW_CAMERALOG") != nullptr;
    return on || CullViewOn();
}
uint64_t g_cullViewDrawn = 0, g_cullViewRemoved = 0; // model-screen draws the game would make / that left the view

// One extra ClipInfoMgr::Update pass per bank of 4 screens, before the game's own, with each camera's field of view
// narrowed so the game's frustum (tan(fovy), twice the view) becomes the real view + 10%: fovy' = atan(1.1 tan(fovy / 2)
// x vertPlus) and the canvas height scaled by vertPlus so the horizontal half-angle stays atan(1.1 tan(fovy / 2) x
// width / height) (vertPlus: the Vert+ scale below 16:9). The culled flags it leaves are recorded per screen; the game's
// own passes that follow overwrite every flag, distance and frustum, so nothing of this pass reaches the game.
void ComputeViewOutside(CpuContext* ctx, uint32_t manager, uint32_t cameras, uint32_t cameraCount) {
    const mkw::ClipInfoMgr clipMgr(manager);
    const mkw::CameraList cameraList = mkw::CameraList::Get();
    const float vertPlus = std::max(1.0f, Memory::ReadFloat32(MKW_GADDR(80386F24)));
    const float deg = 3.14159265f / 180.0f;
    for (uint32_t first = 0; first < g_state.screens && first < kMaxScreens; first += mkw::ClipInfo::kScreenSlots) {
        const uint32_t count = std::min<uint32_t>(g_state.screens - first, mkw::ClipInfo::kScreenSlots);
        if (first + count > cameraCount) {
            return;
        }
        struct SavedCamera {
            uint32_t camera;
            float fovy, height;
        };
        std::array<SavedCamera, mkw::ClipInfo::kScreenSlots> saved{};
        for (uint32_t s = 0; s < count; ++s) {
            const uint32_t camera = Memory::Read32(cameras + (first + s) * 4u);
            if (!IsGuestPointer(camera)) {
                return;
            }
            const float fovy = Memory::ReadFloat32(camera + 16), height = Memory::ReadFloat32(camera + 12);
            saved[s] = {camera, fovy, height};
            const float narrowed = std::atan(1.1f * std::tan(fovy * 0.5f * deg) * vertPlus) / deg;
            Memory::WriteFloat32(camera + 16, narrowed);
            Memory::WriteFloat32(camera + 12, height * vertPlus);
        }
        {
            const mkw::ScopedGuestWrite<uint32_t> shifted(cameraList.Array(), cameras + first * 4u);
            const mkw::ScopedGuestWrite<uint32_t> screensNow(mkw::GlobalScreenCount(), count);
            ctx->gpr[3] = manager;
            MKW_GUEST_NEXT(80787774)(ctx);
        }
        for (uint32_t s = 0; s < count; ++s) {
            Memory::WriteFloat32(saved[s].camera + 16, saved[s].fovy);
            Memory::WriteFloat32(saved[s].camera + 12, saved[s].height);
        }
        const uint32_t pool = clipMgr.Pool().Get();
        const uint32_t used = std::min(clipMgr.Used().Get(), mkw::ClipInfoMgr::kAssumedMaxEntries);
        if (g_viewOutside.size() != used) {
            g_viewOutside.assign(used, 0);
        }
        for (uint32_t i = 0; i < used; ++i) {
            const mkw::ClipInfo clip = ClipAt(pool, i);
            for (uint32_t s = 0; s < count; ++s) {
                const uint16_t bit = static_cast<uint16_t>(1u << (first + s));
                const bool outside = (clip.ScreenFlags(s).Get() & mkw::ClipInfo::kFlagCulled) != 0;
                g_viewOutside[i] = static_cast<uint16_t>(outside ? (g_viewOutside[i] | bit) : (g_viewOutside[i] & ~bit));
            }
        }
    }
    ctx->gpr[3] = manager;
    g_viewOutsideValid = true;
}

extern "C" void ClipInfoMgr_Update_80787774(CpuContext* ctx) {
    LogCullingFrustums(ctx->gpr[3]);
    g_spectatorClipValid = false;
    g_viewOutsideValid = false;
    if (CullViewCount() && ++g_cullViewFrames % 600 == 0 && g_cullViewDrawn != 0) {
        RT_LOGF("eight-view", "cull view (%s): last 600 frames, %llu model draws per frame by the game's culling, %llu (%.0f%%) outside their cell's view%c",
                CullViewOn() ? "on: not drawn" : "off: counted only", static_cast<unsigned long long>(g_cullViewDrawn / 600),
                static_cast<unsigned long long>(g_cullViewRemoved / 600), 100.0 * static_cast<double>(g_cullViewRemoved) / static_cast<double>(g_cullViewDrawn), 10);
        g_cullViewDrawn = g_cullViewRemoved = 0;
    }
    if (!g_state.active || g_state.screens <= kNativeLocals) {
        MKW_GUEST_NEXT(80787774)(ctx);
        return;
    }
    const uint32_t manager = ctx->gpr[3];
    const mkw::ClipInfoMgr clipMgr(manager);
    const uint32_t global = mkw::GlobalScreenCount().Get();
    if (global != g_state.screens) {
        static bool s_warned = false;
        if (!s_warned) {
            s_warned = true;
            RT_LOGF("eight-view", "global screen count reads %u, expected %u; not clamping ClipInfoMgr\n", global,
                    g_state.screens);
        }
        MKW_GUEST_NEXT(80787774)(ctx);
        return;
    }
    const mkw::CameraList cameraList = mkw::CameraList::Get();
    const uint32_t cameraCount = cameraList.Count().Get();
    const uint32_t cameras = cameraList.Array().Get();
    const bool spectatorPass = !CullingDisabled() && cameras != 0 && cameraCount >= g_state.screens;
    // Both Update calls see a count of 4; the real count is put back after the second.
    mkw::ScopedGuestWrite<uint32_t> fourScreens(mkw::GlobalScreenCount(), kNativeLocals);
    if (CullViewCount() && spectatorPass) {
        ComputeViewOutside(ctx, manager, cameras, cameraCount); // first: the game's passes below overwrite all it leaves
    }

    if (spectatorPass) {
        // One pass per bank: screens 4-7, then (12 screens) 8-11.
        for (uint32_t first = kNativeLocals; first < g_state.screens && first < kMaxScreens;
             first += mkw::ClipInfo::kScreenSlots) {
            {
                // Cameras `first`.. for screens `first`.., and only as many as there are: with 6 screens a count of 4
                // here read cameras 6-7, past the end of the camera list (a heap block header, 0x55440002,
                // in a 6-screen battle; docs/8-player/38-race-screen-table.md, section 5). Slots past
                // screens - 4 keep the first pass's values, and every reader stops at the real screens.
                const mkw::ScopedGuestWrite<uint32_t> shifted(cameraList.Array(), cameras + first * 4);
                const mkw::ScopedGuestWrite<uint32_t> extraScreens(mkw::GlobalScreenCount(),
                                                                   std::min<uint32_t>(g_state.screens - first, mkw::ClipInfo::kScreenSlots));
                ctx->gpr[3] = manager;
                MKW_GUEST_NEXT(80787774)(ctx);
            }
            const uint32_t pool = clipMgr.Pool().Get();
            const uint32_t used = std::min(clipMgr.Used().Get(), mkw::ClipInfoMgr::kAssumedMaxEntries);
            g_clipPool = pool;
            g_spectatorClip.resize(used);
            g_spectatorDistance.resize(used);
            const uint32_t base = first - kNativeLocals;
            for (uint32_t i = 0; i < used; ++i) {
                const mkw::ClipInfo clip = ClipAt(pool, i);
                for (uint32_t s = 0; s < mkw::ClipInfo::kScreenSlots; ++s) {
                    g_spectatorClip[i][base + s] = clip.ScreenFlags(s).Get();
                    g_spectatorDistance[i][base + s] = clip.DistanceBits(s).Get();
                }
            }
        }
        const uint32_t used = static_cast<uint32_t>(g_spectatorClip.size());
        ctx->gpr[3] = manager;
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            RT_LOGF("eight-view", "culling screens 5-%u from cameras 5-%u (%u cameras, %u clip infos)\n", g_state.screens,
                    g_state.screens, cameraCount, used);
        }
    } else if (!CullingDisabled()) {
        static bool s_warned = false;
        if (!s_warned) {
            s_warned = true;
            RT_LOGF("eight-view", "camera list has %u cameras (array %08X); screens 4-7 not culled\n", cameraCount,
                    cameras);
        }
    }

    MKW_GUEST_NEXT(80787774)(ctx);
    fourScreens.Restore();
    g_spectatorClipValid = spectatorPass && g_clipPool != 0;

    // Much of the game skips work for an object culled on all four screens (flags[0..3] all with
    // bit 0): it stops updating its shadow's position, its effects (e.g. the Bullet Bill's puffs)
    // and more, about 40 places. An object only screens 4-7 see is culled on all four, so a
    // spectator's own kart shadow stayed stuck in one spot and effects vanished there. So for an
    // object a spectator screen sees, screen 0's culled bit is cleared: the game keeps it up to
    // date. Screen 0 still doesn't draw it: SetDisableDrawScnOptionsFromClipInfo gets the real bit
    // back for screen 0 (drawing them all off camera halved the frame rate). Killed objects (bit
    // 0x20) are left alone.
    g_slot0Unculled.assign(g_spectatorClip.size(), 0);
    if (g_spectatorClipValid) {
        const uint32_t used = std::min(clipMgr.Used().Get(), static_cast<uint32_t>(g_spectatorClip.size()));
        const uint32_t spectators = std::min(g_state.screens - kNativeLocals, kSpectatorSlots);
        // The spectated karts' positions (ClipInfo +0 points at its object's live position; the
        // racers' karts are the first 12 ClipInfos).
        // Only the racers on screens 4-7: one on screen 3 (3 local players) is culled by the game.
        std::array<std::array<float, 3>, kSpectatorSlots> karts{};
        uint32_t kartCount = 0;
        for (uint32_t k = 0; k < g_state.spectatedCount && kartCount < karts.size(); ++k) {
            if (g_state.nativeScreens + k < kNativeLocals) {
                continue;
            }
            const uint32_t pos = Memory::Read32(ClipAt(g_clipPool, g_state.spectated[k]).Address()); // ClipInfo +0
            if (IsGuestPointer(pos)) {
                karts[kartCount++] = {Memory::ReadFloat32(pos), Memory::ReadFloat32(pos + 4), Memory::ReadFloat32(pos + 8)};
            }
        }
        // Racers' karts, and other objects close to a spectated kart (its held, trailing and dropped
        // items: a shell held behind a screens 5-8 racer was culled on all of slots 0-3 and so never
        // drawn). Not every object a spectator sees: updating all of those halved the frame rate.
        constexpr float kNearSpectated = 2500.0f;
        // Items on the track (bananas, fake item boxes, shells, ...) are kept up to date at any
        // distance: farther than kNearSpectated they popped in late on screens 5-8. They're cheap; a
        // few scenery objects aren't (with no distance limit for everything, Coconut Mall dropped to
        // 30 fps). Item::Manager (PAL 0x809C3618): 15 ObjHolders at +72, 36 bytes each (+4 the
        // objects, +16 their count); an item object's ClipInfo is at +164.
        g_itemClip.assign(used, 0);
        const mkw::item::Manager items = mkw::item::Manager::Get();
        for (uint32_t k = 0; items.Valid() && k < mkw::item::Manager::kHolderCount; ++k) {
            const mkw::item::ObjHolder holder = items.Holder(k);
            const uint32_t objects = Memory::Read32(holder.Address() + 4); // ObjHolder +4, read unchecked as before
            const uint32_t count = std::min(holder.Count().Get(), 256u);
            for (uint32_t j = 0; IsGuestPointer(objects) && j < count; ++j) {
                const mkw::item::Object obj(Memory::Read32(objects + j * 4));
                const uint32_t clip = obj.Valid() ? Memory::Read32(obj.Address() + 164) : 0; // Object +164: ClipInfo*
                if (clip >= g_clipPool && (clip - g_clipPool) % mkw::ClipInfo::kSize == 0 &&
                    (clip - g_clipPool) / mkw::ClipInfo::kSize < used) {
                    g_itemClip[(clip - g_clipPool) / mkw::ClipInfo::kSize] = 1;
                }
            }
        }
        static bool s_itemsLogged = false;
        const auto itemCount = std::count(g_itemClip.begin(), g_itemClip.end(), uint8_t{1});
        if (!s_itemsLogged && itemCount > 0) {
            s_itemsLogged = true;
            RT_LOGF("eight-view", "culling: %d item objects kept up to date at any distance for screens 4-7%c",
                    static_cast<int>(itemCount), 10);
        }
        for (uint32_t i = 0; i < used; ++i) {
            const mkw::ClipInfo clip = ClipAt(g_clipPool, i);
            const uint32_t flags = AllScreenFlags(clip).Get();
            if ((flags & 0x01010101u) != 0x01010101u || (flags & 0x20202020u) != 0) {
                continue;
            }
            if (i >= kPlayerCount && g_itemClip[i] == 0) {
                const uint32_t pos = Memory::Read32(clip.Address()); // ClipInfo +0: its object's position
                if (!IsGuestPointer(pos)) {
                    continue;
                }
                const float x = Memory::ReadFloat32(pos), y = Memory::ReadFloat32(pos + 4), z = Memory::ReadFloat32(pos + 8);
                bool near = false;
                for (uint32_t k = 0; k < kartCount && !near; ++k) {
                    const float dx = x - karts[k][0], dy = y - karts[k][1], dz = z - karts[k][2];
                    near = dx * dx + dy * dy + dz * dz < kNearSpectated * kNearSpectated;
                }
                if (!near) {
                    continue;
                }
            }
            bool seen = false;
            for (uint32_t s = 0; s < spectators; ++s) {
                seen |= (g_spectatorClip[i][s] & mkw::ClipInfo::kFlagCulled) == 0;
            }
            if (seen) {
                clip.ScreenFlags(0).ClearBits(mkw::ClipInfo::kFlagCulled);
                g_slot0Unculled[i] = 1;
            }
        }
    }

    if (!spectatorPass) {
        // No per-screen data for screens 4-7: draw everything everywhere rather than borrow
        // another screen's culling.
        const uint32_t pool = clipMgr.Pool().Get();
        if (pool != 0) {
            ClearCulledFlags(pool, clipMgr.Used().Get());
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80787774, ClipInfoMgr_Update_80787774, "ClipInfoMgr_Update_80787774");

namespace {
// Index of a ModelDirector's ClipInfo in the saved spectator flags, or -1.
int32_t SpectatorClipIndex(uint32_t modelDirector) {
    if (!g_spectatorClipValid) {
        return -1;
    }
    const uint32_t clip = mkw::ModelDirector(modelDirector).ClipPointer().Get();
    if (clip < g_clipPool || (clip - g_clipPool) % mkw::ClipInfo::kSize != 0 ||
        (clip - g_clipPool) / mkw::ClipInfo::kSize >= g_spectatorClip.size()) {
        return -1;
    }
    return static_cast<int32_t>((clip - g_clipPool) / mkw::ClipInfo::kSize);
}

bool SpectatorDistance(uint32_t md, uint32_t screen, uint32_t& addr, uint32_t& value) {
    const int32_t index = SpectatorClipIndex(md);
    if (index < 0 || static_cast<size_t>(index) >= g_spectatorDistance.size() || screen < kNativeLocals || screen >= kMaxScreens) {
        return false;
    }
    // Screen 4-7's distance goes where the game reads "slot" 4-7: past the four floats.
    addr = ModelClip(md).DistanceBits(screen).Address();
    value = g_spectatorDistance[static_cast<size_t>(index)][screen - kNativeLocals];
    return true;
}
} // namespace

// The driver's "far from every camera" test. Each frame the DriverController (USA 0x807BC738) sets
// +180 when the nearest camera is farther than its limit (+172), with the nearest taken by this
// helper (USA 0x807838E8, its only caller): the least of the four distances in the driver's ClipInfo
// (+0x0C), screens 0-3's cameras only. A racer on screen 5-8 is near only its own camera, so its
// driver counted as far away: DriverController's trick call (vtable +28, USA 0x807C2E8C, from
// Kart::Trick::Start) does nothing while +180 is set, so its tricks had no trick animation (user
// playtest Nov 30, 2026, with MKW_EXP_LOCAL_AT_BUILD=1). Here screens 4-7's distances from the
// spectator culling pass count too.
//
// A far driver also skips its animation (+180 is read in several DriverController updates, e.g.
// USA 0x807C3D38), as the game then draws its low-detail stand-in. A spectated racer's driver set
// up as one full model drawn on every screen (MakeSpectatorDriverSingle) has no stand-in: when far
// it was drawn unanimated, arms out, e.g. on screens 5-8 during the course flyover (audit T7a). So
// that driver always counts as near. The caller (USA 0x807BC738) holds the DriverController in r31.
extern "C" void Driver_NearestCameraDistance_80787d18(CpuContext* ctx) {
    const uint32_t clip = ctx->gpr[3];
    const uint32_t driver = ctx->gpr[31];
    MKW_GUEST_NEXT(80787D18)(ctx);
    // Test switch MKW_EIGHT_VIEW_DRIVER_NEAR=0: the game's own answer, screens 1-4's cameras only
    // (Launcher/Test-SimDiff.ps1, to tell whether this changes the race).
    static const bool s_off = [] {
        const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_DRIVER_NEAR");
        return v != nullptr && std::strcmp(v, "0") == 0;
    }();
    if (!g_state.active || s_off) {
        return;
    }
    const mkw::DriverController drv(driver);
    if (drv.Valid() && drv.ClipPointer().Get() == clip) {
        const mkw::KartParams params = drv.Pointers().Params();
        const uint32_t player = params.Valid() ? params.PlayerIndex().Get() : 0xFFu;
        if (FullDetailDriver(player)) {
            ctx->fpr[1].d = 0.0;
            return;
        }
    }
    if (g_state.screens <= kNativeLocals || !g_spectatorClipValid || clip < g_clipPool ||
        (clip - g_clipPool) % mkw::ClipInfo::kSize != 0) {
        return;
    }
    const size_t index = (clip - g_clipPool) / mkw::ClipInfo::kSize;
    if (index >= g_spectatorDistance.size()) {
        return;
    }
    double nearest = ctx->fpr[1].d;
    for (uint32_t s = 0; s + kNativeLocals < g_state.screens && s < kSpectatorSlots; ++s) {
        const uint32_t bits = g_spectatorDistance[index][s];
        float distance;
        std::memcpy(&distance, &bits, sizeof(distance));
        if (distance < nearest) {
            nearest = distance;
        }
    }
    ctx->fpr[1].d = nearest;
}
REGISTER_NATIVE_WRAPPER_AS(0x80787D18, Driver_NearestCameraDistance_80787d18, "Driver_NearestCameraDistance_80787d18");

// Runs a ClipInfo-driven visibility call for a hidden spectator driver model with the model
// marked culled on every screen, so the game switches it off like any model out of view.
bool RunCulledIfHiddenDriver(CpuContext* ctx, void (*next)(CpuContext*)) {
    const uint32_t md = ctx->gpr[3];
    if (g_hiddenDriverModels.empty() ||
        std::find(g_hiddenDriverModels.begin(), g_hiddenDriverModels.end(), md) == g_hiddenDriverModels.end()) {
        return false;
    }
    const mkw::ClipInfo clip = mkw::ModelDirector(md).Clip();
    if (!clip.Valid()) {
        return false;
    }
    {
        const mkw::GuestRef<uint32_t> flags = AllScreenFlags(clip);
        const mkw::ScopedGuestWrite<uint32_t> culled(flags, flags.Get() | 0x01010101u); // culled on 0-3
        next(ctx);
    }
    // Culling alone still left its shadow: a stray kart-and-driver shadow next to the spectated
    // leaders. 0x04000000 is the switch the game itself clears to hide a driver (e.g. when hit);
    // keep it cleared, as the game sets it again when it shows the driver.
    mkw::ModelDirector(md).Flags().ClearBits(0x04000000u);
    return true;
}

// ModelDirector::SetAllScnOptionsFromClipInfo(md) reads flags[0..3] as one word: when the model is
// culled on all four, it turns the model off entirely (no calc, no draw on any screen). A kart only
// the spectator cameras can see would vanish, so treat it as visible while any of screens 4-7 sees it.
extern "C" void ModelDirector_SetAllScnOptionsFromClipInfo_8055d448(CpuContext* ctx) {
    if (RunCulledIfHiddenDriver(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8055D448)(c); })) {
        return;
    }
    const uint32_t md = ctx->gpr[3];
    // A model with per-screen detail switching (flags 0x320) is also turned off when its "don't
    // draw on screen" mask ([md + 0x48] + 4) has screens 0-3 all set, even if screen 4-7 draws it.
    // Then clear screen 0's bit for this decision only (per-screen drawing still uses the real bits).
    if (g_state.active && g_state.screens > kNativeLocals && (mkw::ModelDirector(md).Flags().Get() & 0x320u) != 0) {
        const uint32_t holder = Memory::Read32(md + 0x48);
        if (IsGuestPointer(holder)) {
            const uint16_t mask = Memory::Read16(holder + 4);
            const uint32_t spectatorBits = ((1u << g_state.screens) - 1u) & ~0xFu;
            if ((mask & 0xFu) == 0xFu && (mask & spectatorBits) != spectatorBits) {
                Memory::Write16(holder + 4, static_cast<uint16_t>(mask & ~1u));
                MKW_GUEST_NEXT(8055D448)(ctx);
                Memory::Write16(holder + 4, mask);
                return;
            }
        }
    }
    const int32_t index = g_state.active ? SpectatorClipIndex(md) : -1;
    if (index < 0) {
        MKW_GUEST_NEXT(8055D448)(ctx);
        return;
    }
    bool seenBySpectator = false;
    for (uint32_t s = 0; s + kNativeLocals < g_state.screens && s < kSpectatorSlots; ++s) {
        seenBySpectator |= (g_spectatorClip[index][s] & mkw::ClipInfo::kFlagCulled) == 0;
    }
    const mkw::GuestRef<uint8_t> slot0 = ModelClip(md).ScreenFlags(0);
    const uint8_t saved = slot0.Get();
    if (seenBySpectator && (saved & mkw::ClipInfo::kFlagCulled)) {
        const mkw::ScopedGuestWrite<uint8_t> seen(slot0, static_cast<uint8_t>(saved & ~mkw::ClipInfo::kFlagCulled));
        MKW_GUEST_NEXT(8055D448)(ctx);
        return;
    }
    MKW_GUEST_NEXT(8055D448)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8055D448, ModelDirector_SetAllScnOptionsFromClipInfo_8055d448,
                           "ModelDirector_SetAllScnOptionsFromClipInfo_8055d448");

// ModelDirector::SetDisableDrawScnOptionsFromClipInfo(md, screen) reads flags[screen] of the
// model's ClipInfo; for screens 4-7 hand it the saved flags of the spectator pass.
extern "C" void ModelDirector_SetDisableDrawScnOptionsFromClipInfo_8055d554(CpuContext* ctx) {
    {
        const uint32_t requested = ctx->gpr[4];
        if (g_state.active && requested >= kNativeLocals) {
            ctx->gpr[4] = requested % kNativeLocals; // the ClipInfo has flags for slots 0-3 only
        }
        if (RunCulledIfHiddenDriver(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8055D554)(c); })) {
            return;
        }
        ctx->gpr[4] = requested;
    }
    const uint32_t screen = ctx->gpr[4];
    // B28: outside this screen's real view (drawing only; the game's flags, which feed updates, are not changed).
    bool viewOut = false;
    if (g_viewOutsideValid && g_state.active && screen < 16) {
        const int32_t vi = SpectatorClipIndex(ctx->gpr[3]);
        if (vi >= 0 && static_cast<size_t>(vi) < g_viewOutside.size()) {
            const uint8_t gameFlag = screen < kNativeLocals ? ModelClip(ctx->gpr[3]).ScreenFlags(screen).Get()
                                                            : g_spectatorClip[static_cast<size_t>(vi)][screen - kNativeLocals];
            if ((gameFlag & mkw::ClipInfo::kFlagCulled) == 0) {
                ++g_cullViewDrawn;
                if ((g_viewOutside[static_cast<size_t>(vi)] >> screen) & 1u) {
                    ++g_cullViewRemoved;
                    viewOut = CullViewOn();
                }
            }
        }
    }
    if (g_state.active && screen == 0 && !g_slot0Unculled.empty()) {
        const int32_t index = SpectatorClipIndex(ctx->gpr[3]);
        if (index >= 0 && static_cast<size_t>(index) < g_slot0Unculled.size() && g_slot0Unculled[static_cast<size_t>(index)]) {
            const mkw::GuestRef<uint8_t> slot0 = ModelClip(ctx->gpr[3]).ScreenFlags(0);
            const mkw::ScopedGuestWrite<uint8_t> culled(slot0, static_cast<uint8_t>(slot0.Get() | mkw::ClipInfo::kFlagCulled));
            MKW_GUEST_NEXT(8055D554)(ctx);
            return;
        }
    }
    if (!g_state.active || screen < kNativeLocals) {
        if (viewOut) {
            const mkw::GuestRef<uint8_t> own = ModelClip(ctx->gpr[3]).ScreenFlags(screen);
            const mkw::ScopedGuestWrite<uint8_t> culled(own, static_cast<uint8_t>(own.Get() | mkw::ClipInfo::kFlagCulled));
            MKW_GUEST_NEXT(8055D554)(ctx);
            return;
        }
        MKW_GUEST_NEXT(8055D554)(ctx);
        return;
    }
    const uint32_t slot = screen % kNativeLocals;
    ctx->gpr[4] = slot;
    // Models with per-screen detail switching (flags 0x320: owner-only/others pairs and distance
    // full/low pairs) also read their "don't draw on screen" mask ([md + 0x48] + 4, bit 1 << screen),
    // which the screen check fills for all 8 screens. Folded to the slot, screen 4-7 used screen
    // 0-3's answer: e.g. a racer far from screen 1's camera got its low-detail model drawn on screen
    // 5 next to the full one. Hand the slot this screen's bit for the call.
    uint32_t maskAddr = 0;
    uint16_t savedMask = 0;
    if ((mkw::ModelDirector(ctx->gpr[3]).Flags().Get() & 0x320u) != 0) {
        const uint32_t holder = Memory::Read32(ctx->gpr[3] + 0x48);
        if (IsGuestPointer(holder)) {
            maskAddr = holder + 4;
            savedMask = Memory::Read16(maskAddr);
            const bool hide = (savedMask & (1u << screen)) != 0;
            Memory::Write16(maskAddr, static_cast<uint16_t>(hide ? (savedMask | (1u << slot))
                                                                 : (savedMask & ~(1u << slot))));
        }
    }
    struct RestoreMask {
        uint32_t addr;
        uint16_t value;
        ~RestoreMask() {
            // A destructor is noexcept: a fault here must not end the game (audit A5).
            try {
                if (addr != 0) {
                    Memory::Write16(addr, value);
                }
            } catch (...) {
            }
        }
    } restoreMask{maskAddr, savedMask};
    const int32_t index = SpectatorClipIndex(ctx->gpr[3]);
    if (index < 0) {
        MKW_GUEST_NEXT(8055D554)(ctx);
        return;
    }
    const mkw::ScopedGuestWrite<uint8_t> spectatorFlags(
        ModelClip(ctx->gpr[3]).ScreenFlags(slot),
        static_cast<uint8_t>(g_spectatorClip[index][screen - kNativeLocals] | (viewOut ? mkw::ClipInfo::kFlagCulled : 0u)));
    MKW_GUEST_NEXT(8055D554)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8055D554, ModelDirector_SetDisableDrawScnOptionsFromClipInfo_8055d554,
                           "ModelDirector_SetDisableDrawScnOptionsFromClipInfo_8055d554");
