// Part of eight_view_mode.cpp: full detail for the spectated racers, culling for screens 4-7.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// ---- Full detail for the spectated racers ------------------------------------------------------
// Screens 5-8 follow CPUs, which the game builds in low detail: the "_4" archive only, an LOD
// kart and a low-detail driver. Up close in a chase camera that shows. Four things change that:
//   - ArchiveMgr::LoadKartArchive gets kind 0 (full + LOD) instead of 2 (LOD only) for them;
//   - their kart is the single full-detail model (BRRESHandle above);
//   - DriverMgr::IsPlayerComputer answers "full detail" for them;
//   - the full-detail driver's model pair is made into one model drawn everywhere.
namespace {
bool SpectatorDetail() { return g_state.active; }

// Low-detail driver models of spectated racers, kept hidden on every screen.
std::vector<uint32_t> g_hiddenDriverModels;

// The archive kind last loaded for each racer (0 = full + LOD, 2 = LOD only, 0xFF = not seen).
// The full-detail setup is only used for a spectated racer whose full archive really was loaded:
// a race started from the menus can load the archives through another path, and building a
// full-detail driver without its data panics in DriverLimbs.
std::array<uint8_t, kPlayerCount> g_archiveKind = [] {
    std::array<uint8_t, kPlayerCount> a{};
    a.fill(0xFF);
    return a;
}();

bool HasFullArchive(uint32_t player) { return player < kPlayerCount && g_archiveKind[player] == 0; }

// The one decision "this spectated racer gets the full-detail kart and driver", used by the kart
// model (BRRESHandle), the driver setup (IsPlayerComputer) and the driver's model pair
// (MakeSpectatorDriverSingle), so the three can't disagree.
bool FullDetailDriver(uint32_t player) { return SpectatorDetail() && IsSpectated(player) && HasFullArchive(player); }
void ClearHiddenDriverModels() { g_hiddenDriverModels.clear(); }
} // namespace

// ArchiveMgr::LoadKartArchive(mgr, playerId, kart, character, ?, kind in r8, ...) (USA 0x8053B900),
// called by RaceScene::OnEnter: kind 0 = full + LOD archives, 2 = "_4" (LOD) only.
// In a race started from the menus the archives are loaded before 8-view is switched on (the race
// scenario only gets its screen count on a later Racedata::InitRace), so the racers it will spectate
// are predicted here with Activate's rule: the first racers in order with no screen, one per extra
// screen (8 screens for 3-4 local players, 4 for 2).
bool WillBeSpectated(uint32_t player) {
    if (g_state.active || !Enabled()) {
        return false;
    }
    const uint32_t scenario = RaceScenario();
    if (scenario == 0 || !ModeSupported(mkw::RaceScenario(scenario).Settings().GameMode().Get())) {
        return false;
    }
    const uint32_t locals = mkw::RaceScenario(scenario).LocalCount().Get();
    if (locals < 2 || locals > 4) {
        return false;
    }
    std::array<uint8_t, kPlayerCount> predicted{};
    const uint32_t count = PickSpectated(scenario, ScreensFor(locals) - locals, predicted, false);
    for (uint32_t i = 0; i < count; ++i) {
        if (predicted[i] == player) {
            return true;
        }
    }
    return false;
}

// The course flyover's racers for pads 5-8: in that pre-8-view scene (settings GameType 5, see
// WillBeSpectated), the racer pad 5+i will drive is predicted[i]. Returns that i, or -1.
int32_t FlyoverPadSlot(uint32_t player) {
    if (g_state.active || !Enabled()) {
        return -1;
    }
    const uint32_t scenario = RaceScenario();
    if (scenario == 0 || !ModeSupported(mkw::RaceScenario(scenario).Settings().GameMode().Get()) ||
        mkw::RaceScenario(scenario).Settings().GameType().Get() != mkw::Settings::kGameTypeCourseFlyover) {
        return -1;
    }
    const uint32_t locals = mkw::RaceScenario(scenario).LocalCount().Get();
    if (locals < 2 || locals > 4) {
        return -1;
    }
    std::array<uint8_t, kPlayerCount> predicted{};
    const uint32_t count = PickSpectated(scenario, ScreensFor(locals) - locals, predicted, false);
    for (uint32_t i = 0; i < count && i < 4; ++i) {
        if (predicted[i] == player) {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

extern "C" void ArchiveMgr_LoadKartArchive_80540e3c(CpuContext* ctx) {
    const uint32_t player = ctx->gpr[4];
    if ((SpectatorDetail() && IsSpectated(player)) || WillBeSpectated(player)) {
        ctx->gpr[8] = 0;
    }
    if (!g_state.active && player < kPlayerCount && Enabled()) {
        RT_LOGF("eight-view", "kart archive for racer %u before 8-view: kind %u%s%c", player + 1, ctx->gpr[8],
                WillBeSpectated(player) ? " (will be spectated)" : "", 10);
    }
    if (player < kPlayerCount) {
        g_archiveKind[player] = static_cast<uint8_t>(ctx->gpr[8]);
        if (g_state.active) {
            RT_LOGF("eight-view", "kart archive for racer %u: kind %u%s%c", player + 1, ctx->gpr[8],
                    IsSpectated(player) ? " (spectated)" : "", 10);
        }
    }
    MKW_GUEST_NEXT(80540E3C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80540E3C, ArchiveMgr_LoadKartArchive_80540e3c, "ArchiveMgr_LoadKartArchive_80540e3c");

// DriverMgr::IsPlayerComputer(playerId) (USA 0x807AEB5C; despite the name: 0 = low-detail driver).
// It answers 0 for a CPU-type racer with no screen, and the spectated racers only get their screens
// after the drivers are built. With 0, DriverController::Load sets the driver up for the low-detail
// model (+168) and the full model from the full archive is left unanimated (arms straight out).
extern "C" void DriverMgr_IsPlayerComputer_807bd5bc(CpuContext* ctx) {
    const uint32_t player = ctx->gpr[3];
    MKW_GUEST_NEXT(807BD5BC)(ctx);
    // Also before 8-view is on: a race from the menus first plays the course flyover in a scene
    // built before Activate (screen count 1), with the racers it will spectate already given their
    // full archives (ArchiveMgr_LoadKartArchive, WillBeSpectated). Set up as low-detail there, their
    // full models were drawn unanimated, arms straight out, through the whole flyover (audit T7a,
    // user playtest Dec 1, 2026).
    const bool flyover = !g_state.active && WillBeSpectated(player) && HasFullArchive(player);
    if (FullDetailDriver(player) || flyover) {
        static std::array<bool, kPlayerCount> s_logged{};
        if (flyover && ctx->gpr[3] == 0 && player < kPlayerCount && !s_logged[player]) {
            s_logged[player] = true;
            RT_LOGF("eight-view", "driver: racer %u set up for full detail before 8-view (course flyover)%c",
                    player + 1, 10);
        }
        ctx->gpr[3] = 1;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x807BD5BC, DriverMgr_IsPlayerComputer_807bd5bc, "DriverMgr_IsPlayerComputer_807bd5bc");

// A full-detail driver comes as a pair of ModelDirectors (DriverController +0xD8 / +0xDC), flagged
// 0x100 (drawn on screens whose bit 0x10000 << screen is set: its owner's) and 0x200 (drawn where
// that bit is clear). Screens 4-7 have no usable bit (it collides with other flags), and three
// places fold or combine per-screen results over screens 0-3, so for a spectated racer the pair is
// turned into one model drawn everywhere: the full model loses 0x100, the low one becomes an
// owner-only model with no owner (see ModelDirector_ScreenCheck).
namespace {
void MakeSpectatorDriverSingle(uint32_t ctrl) {
    const mkw::DriverController driver(ctrl);
    const mkw::KartParams params = driver.Pointers().Params();
    const uint32_t player = params.Valid() ? params.PlayerIndex().Get() : 0xFFu;
    // Only a driver that was set up for full detail (DriverMgr::IsPlayerComputer answered 1): drawing
    // the full model of a driver set up for low detail shows it unanimated, arms straight out. Without
    // full detail the game's own pair stays, and the low-detail model is what screens 5-8 see.
    if (!FullDetailDriver(player)) {
        return;
    }
    constexpr uint32_t kOwner = mkw::ModelDirector::kFlagOwnerOnly;
    constexpr uint32_t kPair = mkw::ModelDirector::kFlagOwnerOnly | mkw::ModelDirector::kFlagNotOwner;
    for (const uint32_t md : {driver.ModelA(), driver.ModelB()}) {
        if (md == 0) {
            continue;
        }
        const mkw::GuestRef<uint32_t> flags = mkw::ModelDirector(md).Flags();
        const uint32_t value = flags.Get();
        if ((value & kOwner) != 0) {
            flags.Set(value & ~kPair);
        } else if ((value & mkw::ModelDirector::kFlagNotOwner) != 0) {
            flags.Set((value & ~kPair) | kOwner);
            g_hiddenDriverModels.push_back(md);
        }
    }
}
} // namespace

// ModelDirector screen check (USA 0x80558F74; md in r3, screen in r4, flags at md+4): records in
// the model's per-screen mask whether it is drawn on that screen. For a 0x100 model that is "bit
// 0x10000 << screen is set"; for screens 4-7 that bit is one of the default flags (0x00B00000), so
// a hidden spectator driver model is checked with those bits cleared.
//
// The same check switches full and low detail by camera distance, read from the model's ClipInfo
// at +0x0C + 4 * screen: four floats, so for screens 4-7 it read the culling flags or the next
// ClipInfo, and a model's full and low-detail versions could both be drawn there. For those screens
// the distance from the spectator culling pass is put in that spot for the call.
extern "C" void ModelDirector_ScreenCheck_8055d2f4(CpuContext* ctx) {
    const uint32_t md = ctx->gpr[3];
    const uint32_t screen = ctx->gpr[4];
    uint32_t distanceAddr = 0;
    uint32_t distance = 0;
    std::optional<mkw::ScopedGuestWrite<uint32_t>> spectatorDistance;
    if (g_state.active && screen >= 4 && screen < 8 && SpectatorDistance(md, screen, distanceAddr, distance)) {
        spectatorDistance.emplace(mkw::GuestRef<uint32_t>(distanceAddr), distance);
    }
    // Owner bits: no model is owned by screens 4-7 (their "0x10000 << screen" bits are default
    // flags 0x00B00000), so for those screens, and for a hidden spectator driver model on any
    // screen, the check runs with bits 16-23 clear: an owner's model is not drawn, its low-detail
    // stand-in is. (With the default bits read as ownership, a human's kart pair could end up with
    // neither model drawn on screens 4-7: only its shadow showed.)
    const bool hidden = !g_hiddenDriverModels.empty() &&
        std::find(g_hiddenDriverModels.begin(), g_hiddenDriverModels.end(), md) != g_hiddenDriverModels.end();
    const mkw::GuestRef<uint32_t> flags = mkw::ModelDirector(md).Flags();
    const uint32_t value = flags.Get();
    const bool clearOwners = hidden || (g_state.active && screen >= 4 && (value & 0x300u) != 0);
    if (clearOwners) {
        const mkw::ScopedGuestWrite<uint32_t> noOwners(flags, value & ~0x00FF0000u);
        MKW_GUEST_NEXT(8055D2F4)(ctx);
    } else {
        MKW_GUEST_NEXT(8055D2F4)(ctx);
    }
    // spectatorDistance puts the saved distance back here (after the owner bits, as before).
}
REGISTER_NATIVE_WRAPPER_AS(0x8055D2F4, ModelDirector_ScreenCheck_8055d2f4, "ModelDirector_ScreenCheck_8055d2f4");
REGISTER_NATIVE_WRAPPER_AS(0x80576B3C, Kart_BRRESHandle_ct_80576b3c, "Kart_BRRESHandle_ct_80576b3c");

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
        const char* value = std::getenv("MKW_EIGHT_VIEW_CULL");
        return value != nullptr && std::strcmp(value, "0") == 0;
    }();
    return off;
}

uint32_t g_clipPool = 0;
std::vector<std::array<uint8_t, 4>> g_spectatorClip; // per ClipInfo, flags for screens 4-7
std::vector<std::array<uint32_t, 4>> g_spectatorDistance; // per ClipInfo, distances for screens 4-7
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

extern "C" void ClipInfoMgr_Update_80787774(CpuContext* ctx) {
    g_spectatorClipValid = false;
    if (!g_state.active || g_state.screens <= 4) {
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
    mkw::ScopedGuestWrite<uint32_t> fourScreens(mkw::GlobalScreenCount(), 4);

    if (spectatorPass) {
        {
            // Cameras 4.. for screens 4.., and only as many as there are: with 6 screens a count of 4
            // here read cameras 6-7, past the end of the camera list (a heap block header, 0x55440002,
            // in a 6-screen battle; docs/8-player/38-race-screen-table.md, section 5). Slots past
            // screens - 4 keep the first pass's values, and every reader stops at the real screens.
            const mkw::ScopedGuestWrite<uint32_t> shifted(cameraList.Array(), cameras + 4 * 4);
            const mkw::ScopedGuestWrite<uint32_t> extraScreens(mkw::GlobalScreenCount(),
                                                               std::min<uint32_t>(g_state.screens - 4, 4));
            MKW_GUEST_NEXT(80787774)(ctx);
        }
        const uint32_t pool = clipMgr.Pool().Get();
        const uint32_t used = std::min(clipMgr.Used().Get(), mkw::ClipInfoMgr::kAssumedMaxEntries);
        g_clipPool = pool;
        g_spectatorClip.resize(used);
        g_spectatorDistance.resize(used);
        for (uint32_t i = 0; i < used; ++i) {
            const mkw::ClipInfo clip = ClipAt(pool, i);
            for (uint32_t s = 0; s < mkw::ClipInfo::kScreenSlots; ++s) {
                g_spectatorClip[i][s] = clip.ScreenFlags(s).Get();
                g_spectatorDistance[i][s] = clip.DistanceBits(s).Get();
            }
        }
        ctx->gpr[3] = manager;
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            RT_LOGF("eight-view", "culling screens 4-7 from cameras 4-7 (%u cameras, %u clip infos)\n", cameraCount,
                    used);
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
        const uint32_t spectators = std::min(g_state.screens - 4u, 4u);
        // The spectated karts' positions (ClipInfo +0 points at its object's live position; the
        // racers' karts are the first 12 ClipInfos).
        // Only the racers on screens 4-7: one on screen 3 (3 local players) is culled by the game.
        std::array<std::array<float, 3>, 4> karts{};
        uint32_t kartCount = 0;
        for (uint32_t k = 0; k < g_state.spectatedCount && kartCount < karts.size(); ++k) {
            if (g_state.nativeScreens + k < 4) {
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
    if (index < 0 || static_cast<size_t>(index) >= g_spectatorDistance.size() || screen < 4 || screen >= 8) {
        return false;
    }
    // Screen 4-7's distance goes where the game reads "slot" 4-7: past the four floats.
    addr = ModelClip(md).DistanceBits(screen).Address();
    value = g_spectatorDistance[static_cast<size_t>(index)][screen - 4];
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
    if (!g_state.active) {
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
    if (g_state.screens <= 4 || !g_spectatorClipValid || clip < g_clipPool ||
        (clip - g_clipPool) % mkw::ClipInfo::kSize != 0) {
        return;
    }
    const size_t index = (clip - g_clipPool) / mkw::ClipInfo::kSize;
    if (index >= g_spectatorDistance.size()) {
        return;
    }
    double nearest = ctx->fpr[1].d;
    for (uint32_t s = 0; s + 4 < g_state.screens && s < 4; ++s) {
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
    if (g_state.active && g_state.screens > 4 && (mkw::ModelDirector(md).Flags().Get() & 0x320u) != 0) {
        const uint32_t holder = Memory::Read32(md + 0x48);
        if (IsGuestPointer(holder)) {
            const uint16_t mask = Memory::Read16(holder + 4);
            const uint32_t spectatorBits = ((1u << g_state.screens) - 1u) & 0xF0u;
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
    for (uint32_t s = 0; s + 4 < g_state.screens && s < 4; ++s) {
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
        if (g_state.active && requested >= 4) {
            ctx->gpr[4] = requested & 3u; // the ClipInfo has flags for slots 0-3 only
        }
        if (RunCulledIfHiddenDriver(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8055D554)(c); })) {
            return;
        }
        ctx->gpr[4] = requested;
    }
    const uint32_t screen = ctx->gpr[4];
    if (g_state.active && screen == 0 && !g_slot0Unculled.empty()) {
        const int32_t index = SpectatorClipIndex(ctx->gpr[3]);
        if (index >= 0 && static_cast<size_t>(index) < g_slot0Unculled.size() && g_slot0Unculled[static_cast<size_t>(index)]) {
            const mkw::GuestRef<uint8_t> slot0 = ModelClip(ctx->gpr[3]).ScreenFlags(0);
            const mkw::ScopedGuestWrite<uint8_t> culled(slot0, static_cast<uint8_t>(slot0.Get() | mkw::ClipInfo::kFlagCulled));
            MKW_GUEST_NEXT(8055D554)(ctx);
            return;
        }
    }
    if (!g_state.active || screen < 4) {
        MKW_GUEST_NEXT(8055D554)(ctx);
        return;
    }
    const uint32_t slot = screen & 3u;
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
            if (addr != 0) {
                Memory::Write16(addr, value);
            }
        }
    } restoreMask{maskAddr, savedMask};
    const int32_t index = SpectatorClipIndex(ctx->gpr[3]);
    if (index < 0) {
        MKW_GUEST_NEXT(8055D554)(ctx);
        return;
    }
    const mkw::ScopedGuestWrite<uint8_t> spectatorFlags(ModelClip(ctx->gpr[3]).ScreenFlags(slot),
                                                        g_spectatorClip[index][screen - 4]);
    MKW_GUEST_NEXT(8055D554)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8055D554, ModelDirector_SetDisableDrawScnOptionsFromClipInfo_8055d554,
                           "ModelDirector_SetDisableDrawScnOptionsFromClipInfo_8055d554");

// Item::ObjFIB per-screen colour update (unnamed, USA 0x8079ED84), screen index in r4.
extern "C" void ObjFIB_PerScreen_807a7d90(CpuContext* ctx) {
    if (g_state.active && ctx->gpr[4] >= 4) {
        ctx->gpr[4] &= 3u;
    }
    MKW_GUEST_NEXT(807A7D90)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807A7D90, ObjFIB_PerScreen_807a7d90, "ObjFIB_PerScreen_807a7d90");

// Spectator Lakitu models (see "Lakitu for the spectator screens" below): model director -> the
// screen it belongs to, and whether the game currently wants each spectator screen's Lakitu shown.
std::vector<std::pair<uint32_t, uint32_t>> g_spectatorLakituModels;
std::vector<std::pair<uint32_t, uint32_t>> g_spectatorLakituShadows; // shadow ModelDirector -> screen
std::array<bool, 4> g_spectatorLakituVisible{};

bool IsSpectatorLakituShadow(uint32_t shadow, uint32_t screen) {
    for (const auto& [md, owner] : g_spectatorLakituShadows) {
        if (md == shadow && owner == screen) {
            return true;
        }
    }
    return false;
}

// Ghost Valley 2's Boos (object b_teresa, USA ctor 0x80770128): one Boo group per local kart (kart
// status +0x14 bit 0x2), in kart order, so group g follows screen g. The ctor sizes its group pointer
// buffer by racedata +38 (4) and writes past it for a 5th local kart (racers 5-8 built as local
// players). Each Boo's start (USA 0x8076F2AC) sets ModelDirector mask bit 0x10000 << group, never
// cleared: the Boo shows only on its owner's screen. For groups 4-7 those bits are other flags, so
// they're put back and the Boo is shown on its screen here (ModelDirector::UpdateVisibility below).
std::vector<std::pair<uint32_t, uint32_t>> g_booModels; // ModelDirector, screen 4-7

extern "C" void Obj_BTeresa_ct_80753b34(CpuContext* ctx) {
    const uint32_t scenario = RaceScenario();
    uint32_t locals = 0;
    for (uint32_t i = 0; g_state.active && scenario != 0 && i < kPlayerCount; ++i) {
        locals += IsLocalRacer(i) ? 1u : 0u;
    }
    // Racedata +38: the race scenario's local count (Racedata +0x20, +0x6).
    const mkw::RaceScenario race = Scenario();
    const uint8_t count = race.Valid() ? race.LocalCount().Get() : 0;
    if (locals <= count || locals > 8) {
        MKW_GUEST_NEXT(80753B34)(ctx);
        return;
    }
    {
        const mkw::ScopedGuestWrite<uint8_t> allLocals(race.LocalCount(), static_cast<uint8_t>(locals));
        MKW_GUEST_NEXT(80753B34)(ctx);
    }
    RT_LOGF("eight-view", "Boos: groups made for %u local karts (local count %u for the call)%c", locals, locals, 10);
}
REGISTER_NATIVE_WRAPPER_AS(0x80753B34, Obj_BTeresa_ct_80753b34, "Obj_BTeresa_ct_80753b34");

// A Boo's start (this +8 ModelDirector, +192 group = screen). Reached through a vtable: LocalBuild.ps1.
extern "C" void Obj_BTeresaBoo_Start_80752cb8(CpuContext* ctx) {
    const uint32_t boo = ctx->gpr[3];
    const uint32_t screen = Memory::Read32(boo + 192);
    const uint32_t md = Memory::Read32(boo + 8);
    if (!g_state.active || screen < 4 || screen >= 8 || !IsGuestPointer(md)) {
        MKW_GUEST_NEXT(80752CB8)(ctx);
        return;
    }
    const mkw::GuestRef<uint32_t> flags = mkw::ModelDirector(md).Flags();
    const uint32_t before = flags.Get();
    MKW_GUEST_NEXT(80752CB8)(ctx);
    flags.Set((flags.Get() & ~0x00FF0000u) | (before & 0x00FF0000u));
    bool known = false;
    for (const auto& [model, owner] : g_booModels) {
        known |= model == md;
    }
    if (!known) {
        g_booModels.emplace_back(md, screen);
        RT_LOGF("eight-view", "Boos: a Boo started on screen %u (%zu so far)%c", screen + 1, g_booModels.size(), 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80752CB8, Obj_BTeresaBoo_Start_80752cb8, "Obj_BTeresaBoo_Start_80752cb8");

bool PowSpectatorVisibility(uint32_t md, uint32_t screen, bool& show); // with the POW code below
bool GessoSpectatorVisibility(uint32_t md, uint32_t screen, bool& show); // with the Blooper code below

// ModelDirector::UpdateVisibility(md, screen).
extern "C" void ModelDirector_UpdateVisibility_8055cc0c(CpuContext* ctx) {
    {
        bool show = false;
        if (g_state.active && ctx->gpr[4] < 8 &&
            (PowSpectatorVisibility(ctx->gpr[3], ctx->gpr[4], show) ||
             GessoSpectatorVisibility(ctx->gpr[3], ctx->gpr[4], show))) {
            // A screens 4-7 POW block or Blooper squid: on its own screen as the game asked, nowhere else (checked
            // as screen 0 with bit 16 set or clear; see the POW code).
            const mkw::GuestRef<uint32_t> flags = mkw::ModelDirector(ctx->gpr[3]).Flags();
            const uint32_t value = flags.Get();
            const mkw::ScopedGuestWrite<uint32_t> asScreen0(flags, show ? (value | 0x10000u) : (value & ~0x10000u));
            ctx->gpr[4] = 0;
            MKW_GUEST_NEXT(8055CC0C)(ctx);
            return;
        }
    }
    if (g_state.active && ctx->gpr[4] >= 4 && ctx->gpr[4] < 8) {
        const uint32_t md = ctx->gpr[3];
        const uint32_t screen = ctx->gpr[4];
        for (const auto& [model, owner] : g_booModels) {
            if (model != md) {
                continue;
            }
            // A screens 5-8 Boo: on its own screen (checked as screen 0 with bit 16 set), hidden elsewhere.
            const mkw::GuestRef<uint32_t> flags = mkw::ModelDirector(md).Flags();
            const uint32_t value = flags.Get();
            const mkw::ScopedGuestWrite<uint32_t> asScreen0(flags, owner == screen ? (value | 0x10000u) : (value & ~0x10000u));
            ctx->gpr[4] = 0;
            MKW_GUEST_NEXT(8055CC0C)(ctx);
            return;
        }
        for (const auto& [model, owner] : g_spectatorLakituModels) {
            if (model != md) {
                continue;
            }
            // Its own screen: visible as the game asked (its 4-7 mask bit collides with other flags,
            // so check it as screen 0 with bit 16 set). Any other screen: hidden.
            const mkw::GuestRef<uint32_t> flags = mkw::ModelDirector(md).Flags();
            const uint32_t value = flags.Get();
            const bool show = owner == screen && g_spectatorLakituVisible[screen - 4];
            const mkw::ScopedGuestWrite<uint32_t> asScreen0(flags, show ? (value | 0x10000u) : (value & ~0x10000u));
            ctx->gpr[4] = 0;
            MKW_GUEST_NEXT(8055CC0C)(ctx);
            return;
        }
        ctx->gpr[4] = RemapModelScreen(md, screen);
    }
    MKW_GUEST_NEXT(8055CC0C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8055CC0C, ModelDirector_UpdateVisibility_8055cc0c, "ModelDirector_UpdateVisibility_8055cc0c");

// nw4r::g3d::ScnRoot::CalcView(root) (USA 0x8006F9B0): computes every model's view matrices for
// the root's current camera (root +0xF4 camera index, cameras of 0x10C bytes from +0xF8), just
// before a screen's 3D is drawn. The root is kept for the spectator shadows below.
namespace {
uint32_t g_viewRoot = 0;
}
extern "C" void ScnRoot_CalcView_8006fa50(CpuContext* ctx) {
    g_viewRoot = ctx->gpr[3];
    MKW_GUEST_NEXT(8006FA50)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8006FA50, ScnRoot_CalcView_8006fa50, "ScnRoot_CalcView_8006fa50");

// ShadowModelsMgr::Draw/Draw2 (USA 0x805ADF48) draw the shadows for the GameScreen being drawn. For
// each shadow ModelDirector in the manager's list (+0x14; ut::List, link offset at +0x1E) the
// screen's shadow is skipped when: the model is owner-only (flag 8) and its bit 0x10000 << screen
// is clear; it is switched off (0x00200000 and 0x04000000 not both set); or its per-screen culled
// bit (u16 at +8, 1 << screen) is set. The game only fills the culled bits for screens 0-3 (bits
// 4-7 were always 0), and for screens 4-7 the owner bit is one of the default flags (0x00B00000).
//
// Screens 4-7 used to be drawn as screen 0, i.e. with player 1's culling and player 1's own
// shadows, so shadows on screens 5-8 came and went with what player 1's camera saw. They are still
// drawn as screen 0, but for the call every shadow that some human screen still sees is drawn
// (its screen 0 culled bit cleared; a shadow culled on all of screens 0-3 isn't updated by the game
// and showed as a shadow sliding about at its old place, so those stay hidden) (the spectator
// culling pass's flags marked ~90% of shadows culled, far more than the game's own culling does for
// screens 0-3, so they aren't used: shadows are drawn with the screen's own camera, and the GPU
// clips what is off screen), and owner-only shadows are marked culled (no model is owned by a
// spectator screen; the owner bits can't be cleared: 0x10000 << 5 is the 0x00200000 "on" switch).
namespace {
constexpr uint32_t kScnObjProcFlags = 0xCC;  // nw4r::g3d::ScnObj: G3dProc steps switched off
constexpr uint32_t kScnObjNoCalcView = 0x8;  // 1 << (G3DPROC_CALC_VIEW - 1)

template <uint32_t Address>
void DrawShadowsWithScreenRemapped(CpuContext* ctx, void (*next)(CpuContext*)) {
    (void)Address;
    const uint32_t registry = MKW_GADDR(809C1830);
    const uint32_t node = g_state.active ? Memory::Read32(registry + 0x18) : 0;
    const mkw::GameScreen screen = node != 0 ? mkw::RendererNode(node).Screen() : mkw::GameScreen();
    const int32_t index = screen.Valid() ? screen.Index().Get() : -1;
    if (index < 4 || index >= 8) {
        next(ctx);
        return;
    }
    // A shadow is drawn with the view matrices of its model (EGG::ScnMdlEx at shadow +0x10, whose
    // nw4r ScnObj is at +0), and the scene only computes those for the shadows of screens 0-3
    // (G3dProc CALC_VIEW from ScnRoot::CalcView). Drawn as screen 0 with those, screens 4-7 got
    // screen 1's shadows: shadows with no kart, sliding with the other camera. So for each shadow
    // drawn here its view is computed first for this screen's camera, the way ScnRoot::CalcView
    // does: Camera::GetCameraMtx (USA 0x8006A6C0) for the root's current camera, then the model's
    // G3dProc(G3DPROC_CALC_VIEW = 4, 0, &cameraMtx) (vtable +0xC).
    if (!IsGuestPointer(g_viewRoot)) {
        return;
    }
    const uint32_t mgr = ctx->gpr[3];
    const uint32_t offset = Memory::Read16(mgr + 0x14 + 10);
    struct Saved {
        uint32_t obj;
        uint32_t flags;
        uint16_t culled;
    };
    std::vector<Saved> saved;
    saved.reserve(160);
    uint32_t obj = Memory::Read32(mgr + 0x14);
    for (uint32_t k = 0; IsGuestPointer(obj) && k < 512; ++k) {
        const uint32_t flags = Memory::Read32(obj + 4);
        const uint16_t culled = Memory::Read16(obj + 8);
        saved.push_back({obj, flags, culled});
        const uint16_t bit = 1u; // drawn as screen 0 (see below)
        // Owner-only: no model is owned by a spectator screen. Culled on all of screens 0-3: the
        // game doesn't update its position then, so it would be drawn where it last was.
        // Drawn here only if its model is in this screen's view (the spectator culling pass's flags
        // for the model's ClipInfo, shared by a kart's models and shadows): a shadow drawn for a
        // model this screen doesn't show is a shadow with nothing above it. Owner-only shadows
        // never (no model is owned by a spectator screen).
        const int32_t clip = SpectatorClipIndex(obj);
        const bool inView = clip >= 0 && (g_spectatorClip[static_cast<size_t>(clip)][static_cast<size_t>(index - 4)] &
                                          mkw::ClipInfo::kFlagCulled) == 0;
        bool hiddenHere = (flags & 8u) != 0 || !inView;
        // A kart shadow the game stopped updating (e.g. one of the two a kart has, or while its kart
        // was off every top screen) stays where it last was: a shadow with no kart above it, seen
        // on screens 5-8 as the racers come by (at the start line every lap). The ClipInfo's first
        // field points at the kart's live position, so a kart shadow far from its kart is not drawn.
        if (!hiddenHere && (flags & 0x20u) != 0) {
            const uint32_t clipInfo = mkw::ModelDirector(obj).ClipPointer().Get();
            const uint32_t pos = IsGuestPointer(clipInfo) ? Memory::Read32(clipInfo) : 0;
            const uint32_t egg = Memory::Read32(obj + 0x10);
            const uint32_t scn = IsGuestPointer(egg) ? Memory::Read32(egg) : 0;
            if (IsGuestPointer(pos) && IsGuestPointer(scn)) {
                const float dx = Memory::ReadFloat32(scn + 0x3C + 12) - Memory::ReadFloat32(pos);
                const float dz = Memory::ReadFloat32(scn + 0x3C + 44) - Memory::ReadFloat32(pos + 8);
                constexpr float kMaxShadowOffset = 1000.0f;
                hiddenHere = dx * dx + dz * dz > kMaxShadowOffset * kMaxShadowOffset;
            }
        }
        // A spectator screen's own Lakitu: its shadow is owner-only (flag 8) like the human
        // screens' Lakitus, so it was hidden with the other owner-only shadows. Lakitu has no
        // ClipInfo; its shadow is the ModelDirector at Lakitu::Player +0x28, recorded when the
        // spectator Lakitus are made. Shown on its own screen while Lakitu is.
        if ((flags & 8u) != 0 && IsSpectatorLakituShadow(obj, static_cast<uint32_t>(index))) {
            hiddenHere = !g_spectatorLakituVisible[static_cast<size_t>(index - 4)];
            if (!hiddenHere) {
                // drawn as screen 0: the owner check reads bit 0x10000
                Memory::Write32(obj + 4, flags | 0x10000u);
            }
        }
        Memory::Write16(obj + 8, static_cast<uint16_t>(hiddenHere ? (culled | bit) : (culled & ~bit)));
        obj = Memory::Read32(obj + offset + 4);
    }
    // This screen's camera matrix, into scratch space below the guest stack.
    const CpuContext savedCtx = *ctx;
    const uint32_t stack = ctx->gpr[1];
    const uint32_t scratch = (stack - 0x80u) & ~0xFu; // Camera handle at +0, Mtx34 at +0x10
    const uint32_t root = g_viewRoot;
    const uint32_t camera = root + 0xF8u + Memory::Read8(root + 0xF4u) * 0x10Cu;
    Memory::Write32(scratch, camera);
    ctx->gpr[1] = stack - 0x100u;
    ctx->gpr[3] = scratch;
    ctx->gpr[4] = scratch + 0x10u;
    MKW_GUEST_FUNC(8006A760)(ctx); // nw4r::g3d::Camera::GetCameraMtx
    for (const Saved& sv : saved) {
        if (Memory::Read16(sv.obj + 8) & 1u) {
            continue; // not drawn here
        }
        const uint32_t egg = Memory::Read32(sv.obj + 0x10);
        const uint32_t scnObj = IsGuestPointer(egg) ? Memory::Read32(egg) : 0;
        const uint32_t vtable = IsGuestPointer(scnObj) ? Memory::Read32(scnObj) : 0;
        const uint32_t proc = IsGuestPointer(vtable) ? Memory::Read32(vtable + 0xC) : 0;
        if (!IsGuestPointer(proc)) {
            continue;
        }
        ctx->gpr[1] = stack - 0x100u;
        ctx->gpr[3] = scnObj;
        ctx->gpr[4] = 4; // G3DPROC_CALC_VIEW
        ctx->gpr[5] = 0;
        ctx->gpr[6] = scratch + 0x10u;
        ctx->gpr[12] = proc;
        ctx->ctr = proc;
        // G3dProc skips a step whose bit (1 << (step - 1)) is set in the ScnObj's flags (+0xCC);
        // the game sets the CALC_VIEW bit (0x8) on shadows of karts culled for the screen slot it
        // last set up. Those shadows then kept the view of their own screen, where the kart sits
        // in front of the camera, so on screens 5-8 they all showed stacked under that screen's
        // own kart. The bit is cleared for this call.
        const uint32_t scnFlags = Memory::Read32(scnObj + kScnObjProcFlags);
        Memory::Write32(scnObj + kScnObjProcFlags, scnFlags & ~kScnObjNoCalcView);
        InvokeIndirectCpu(proc, ctx);
        Memory::Write32(scnObj + kScnObjProcFlags, scnFlags);
    }
    *ctx = savedCtx;
    // The draw itself keeps per-screen state for four screens, so it still runs as screen 0, with
    // screen 0's culled bit standing in for this screen's.
    {
        const mkw::ScopedGuestWrite<int32_t> asScreen0(screen.Index(), 0);
        next(ctx);
    }
    for (const Saved& sv : saved) {
        Memory::Write16(sv.obj + 8, sv.culled);
        Memory::Write32(sv.obj + 4, sv.flags);
    }
}
} // namespace

extern "C" void ShadowModelsMgr_Draw_805b8e70(CpuContext* ctx) {
    DrawShadowsWithScreenRemapped<0x805B8E70>(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(805B8E70)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x805B8E70, ShadowModelsMgr_Draw_805b8e70, "ShadowModelsMgr_Draw_805b8e70");

extern "C" void ShadowModelsMgr_Draw2_805b8f40(CpuContext* ctx) {
    DrawShadowsWithScreenRemapped<0x805B8F40>(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(805B8F40)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x805B8F40, ShadowModelsMgr_Draw2_805b8f40, "ShadowModelsMgr_Draw2_805b8f40");

// Fixed four-entry arrays sized from the race screen count: run their setup with the count capped.
extern "C" void Lakitu_Manager_CreatePlayers_8071e480(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(8071E480)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E480, Lakitu_Manager_CreatePlayers_8071e480, "Lakitu_Manager_CreatePlayers_8071e480");

extern "C" void Item_GessoMgr_ct_807a90a0(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(807A90A0)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x807A90A0, Item_GessoMgr_ct_807a90a0, "Item_GessoMgr_ct_807a90a0");

extern "C" void Item_PowMgr_ct_807b1d18(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(807B1D18)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x807B1D18, Item_PowMgr_ct_807b1d18, "Item_PowMgr_ct_807b1d18");

// Coin Runners coin manager (no MAP names; docs/8-player/24-battle-mode.md). Its init (USA
// 0x8086E778) copies the race screen count to +8100, and the coin builder (USA 0x8086ED74) then
// makes one 2D coin-stack object per screen into a four-entry array at +8104: with 8 screens it
// wrote four pointers past it. Built for 4 screens; screens 5-8 get no 2D coin stack for now.
extern "C" void CoinMgr_Init_8087b4d0(CpuContext* ctx) {
    const uint32_t mgr = ctx->gpr[3];
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(8087B4D0)(ctx); });
    if (g_state.active && IsGuestPointer(mgr) && Scenario().Settings().GameMode().Get() == kGameModeBattle) {
        RT_LOGF("eight-view", "coin manager: per-screen 2D coin stacks for %u screens (race has %u)%c",
                Memory::Read8(mgr + 8100), g_state.screens, 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8087B4D0, CoinMgr_Init_8087b4d0, "CoinMgr_Init_8087b4d0");

// Coin object init (USA 0x8086D654) and the per-screen 2D coin stack (USA 0x808843D4) read tables
// indexed by screen count - 1 with four entries: 8 read past them (e.g. a range of 4000 instead of
// 20000). Answered with the 4-screen values.
extern "C" void Coin_Init_8087a3ac(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(8087A3AC)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8087A3AC, Coin_Init_8087a3ac, "Coin_Init_8087a3ac");

extern "C" void CoinStack2D_80888804(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(80888804)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x80888804, CoinStack2D_80888804, "CoinStack2D_80888804");

namespace {
void AllocateExtraListeners(CpuContext* ctx, uint32_t raceMgr); // with the audio code below
} // namespace

extern "C" void Audio_RaceMgr_ct_80710688(CpuContext* ctx) {
    const uint32_t raceMgr = ctx->gpr[3];
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(80710688)(ctx); });
    AllocateExtraListeners(ctx, raceMgr);
}
REGISTER_NATIVE_WRAPPER_AS(0x80710688, Audio_RaceMgr_ct_80710688, "Audio_RaceMgr_ct_80710688");

// ---- Far karts: no floating drivers -------------------------------------------------------------
// A human racer's kart is drawn on every screen but its owner's as its low-detail model (ModelDirector
// flags 0x2200), which the screen check (USA 0x80558F74) hides beyond its threshold, 8000 units. The
// driver's low-detail model (0x200) has no such limit, so past 8000 the driver floated over the road
// with no kart: invisible at 480i, plain to see at window resolution (docs/8-player/34).
// So that threshold is raised to 100000, as the game has it for the CPUs' karts: kart and driver now
// go together at the racer's ClipInfo far limit (40000). The user's decision, Dec 3, 2026: on in every
// race (8-player mode, the game's own split screen, single player). MKW_LOD_KART_FAR=0 gives the
// game's own behaviour back (MKW_LOD_KART_FAR=hide is a study switch in lod_study.cpp).
namespace {
bool KeepFarKarts() {
    static const bool on = [] {
        const char* v = std::getenv("MKW_LOD_KART_FAR");
        return v == nullptr || *v == 0 || std::strcmp(v, "keep") == 0;
    }();
    return on;
}
} // namespace

void LodStudyAfterScnRoot(uint32_t scnMgr); // lod_study.cpp: MKW_LOD_STUDY, developer switches only

// ScnMgr::UpdateScnRoot(scnMgr) (USA 0x8055E508): runs the screen checks of the models in its list
// (ut::List at +88: head +0, link offset u16 +10, next at link +4). Reached through a vtable:
// LocalBuild.ps1.
extern "C" void ScnMgr_UpdateScnRoot_80562888(CpuContext* ctx) {
    const uint32_t scnMgr = ctx->gpr[3];
    if (KeepFarKarts() && IsGuestPointer(scnMgr)) {
        const uint32_t offset = Memory::Read16(scnMgr + 88 + 10);
        uint32_t md = Memory::Read32(scnMgr + 88);
        for (uint32_t k = 0; IsGuestPointer(md) && k < 4096; ++k) {
            const mkw::GuestRef<uint32_t> flags = mkw::ModelDirector(md).Flags();
            const uint32_t holder = Memory::Read32(md + 0x48); // threshold (squared distance) at +0
            if ((flags.Get() & 0x2200u) == 0x2200u && IsGuestPointer(holder) && Memory::ReadFloat32(holder) < 1e10f) {
                Memory::WriteFloat32(holder, 1e10f);
                static bool s_logged = false;
                if (!s_logged) {
                    s_logged = true;
                    RT_LOGF("eight-view", "far karts: low-detail karts kept at any distance (MKW_LOD_KART_FAR=0 for the game's own)%c", 10);
                }
            }
            md = Memory::Read32(md + offset + 4);
        }
    }
    MKW_GUEST_NEXT(80562888)(ctx);
    LodStudyAfterScnRoot(scnMgr);
}
REGISTER_NATIVE_WRAPPER_AS(0x80562888, ScnMgr_UpdateScnRoot_80562888, "ScnMgr_UpdateScnRoot_80562888");

// ---------------------------------------------------------------------------------------------
// HUD
// ---------------------------------------------------------------------------------------------
// The race HUD for players 1-4 is laid out by the 4-player HUD pages in the quadrants of the full
// screen, not in the GameScreen cells. In the 4x2 layout, each human HUD is redrawn into its own
// cell at half size, in three horizontal bands so it reads like a compact per-cell HUD: the top
// third of the quadrant (item box) at the cell's top, the middle third (countdown, banners)
// centred, the bottom third (lap, position) at the bottom.

extern "C" void GX__SetViewport_801733b4(float l, float t, float w, float h, float nz, float fz);
extern "C" void GX__SetScissor_80173430(uint32_t l, uint32_t t, uint32_t w, uint32_t h);
extern float g_viewportState[6];
extern float g_projectionVector[7];
extern int32_t g_scissorLeft;
extern int32_t g_scissorTop;
extern int32_t g_scissorWidth;
extern int32_t g_scissorHeight;
