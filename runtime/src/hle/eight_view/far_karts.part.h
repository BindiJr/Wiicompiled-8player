// Part of eight_view_mode.cpp: far karts keep their kart model (no floating drivers), in ScnMgr::UpdateScnRoot.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.
// Split out of detail_culling.part.h on Dec 11, 2026 (same code, by topic).

// ---- Far karts: no floating drivers -------------------------------------------------------------
// A human racer's kart is drawn on every screen but its owner's as its low-detail model (ModelDirector
// flags 0x2200), which the screen check (USA 0x80558F74) hides beyond its threshold, 8000 units. The
// driver's low-detail model (0x200) has no such limit, so past 8000 the driver floated over the road
// with no kart: invisible at 480i, plain to see at window resolution (docs/8-player/34).
// So that threshold is raised to 100000, as the game has it for the CPUs' karts: kart and driver now
// go together at the racer's ClipInfo far limit (40000). The user's decision, Dec 3, 2026: on in every
// race (8-player mode, the game's own split screen, single player). MKW_LOD_KART_FAR=0 gives the
// game's own behaviour back; the old experimental "hide" variant was removed after it proved worse.
namespace {
bool KeepFarKarts() {
    static const bool on = [] {
        const char* v = EnvSwitches::Get("MKW_LOD_KART_FAR");
        return v == nullptr || *v == 0 || std::strcmp(v, "0") != 0;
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
    // Stale-view check (B9, above): the race's ScnMgrs, whose models it checks.
    if (!g_state.active) {
        g_viewScnMgrs.clear();
        g_ringsLogged = false;
        g_ringGrowth = {};
    } else if (IsGuestPointer(scnMgr) && g_viewScnMgrs.size() < 16 &&
               std::find(g_viewScnMgrs.begin(), g_viewScnMgrs.end(), scnMgr) == g_viewScnMgrs.end()) {
        g_viewScnMgrs.push_back(scnMgr);
    }
    MKW_GUEST_NEXT(80562888)(ctx);
    LodStudyAfterScnRoot(scnMgr);
}
REGISTER_NATIVE_WRAPPER_AS(0x80562888, ScnMgr_UpdateScnRoot_80562888, "ScnMgr_UpdateScnRoot_80562888");
