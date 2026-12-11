// Part of eight_view_mode.cpp: shadows on the spectator screens, and the shadow fade setting (doc 55).
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.
// Split out of detail_culling.part.h on Dec 11, 2026 (same code, by topic).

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

// ---- Shadow fade setting (doc 55, [video] shadow_fade, off by default) ---------------------------
// The game switches a kart's shadow off whole: beyond 4,000 units from the screen's camera (ClipInfo
// flag 0x20), and when the kart is more than ~200 units above the ground (the shadow volume no longer
// reaches it). With the setting on, each kart shadow gets a strength from its distance to this screen's
// camera and its height above where it left the ground, and aurora scales the alpha the volume passes
// add (GX_AURORA_SHADOW_STRENGTH). Shadows at full strength are drawn in one call of the game's draw as
// before; each faded one is drawn in its own call with the others marked culled. Drawing only: no game
// state changes (the culled bits are restored).
extern "C" void AuroraSetShadowStrength(float strength); // aurora GXAurora.h

constexpr float kShadowFadeNear = 2800.0f;   // full strength up to here
constexpr float kShadowFadeFar = 3800.0f;    // gone here (the game cuts at 4,000)
constexpr float kShadowFadeLow = 90.0f;      // height above the takeoff point: full strength up to here
constexpr float kShadowFadeHigh = 180.0f;    // gone here (the volume reaches 200 below the kart)
std::array<float, 12> g_shadowGroundY{};
std::array<bool, 12> g_shadowGroundKnown{};

void SubmitShadowStrength(float strength) {
    if (GxWorker::ShouldDefer()) {
        GxWorker::Submit([strength] { AuroraSetShadowStrength(strength); });
    } else {
        AuroraSetShadowStrength(strength);
    }
}

// This screen's camera position (world), from the root being drawn. False if unknown.
bool ShadowCameraPosition(CpuContext* ctx, float out[3]) {
    if (!IsGuestPointer(g_viewRoot)) {
        return false;
    }
    const CpuContext savedCtx = *ctx;
    const uint32_t stack = ctx->gpr[1];
    const uint32_t scratch = (stack - 0x80u) & ~0xFu; // Camera handle at +0, Mtx34 at +0x10
    const uint32_t root = g_viewRoot;
    Memory::Write32(scratch, root + 0xF8u + Memory::Read8(root + 0xF4u) * 0x10Cu);
    ctx->gpr[1] = stack - 0x100u;
    ctx->gpr[3] = scratch;
    ctx->gpr[4] = scratch + 0x10u;
    MKW_GUEST_FUNC(8006A760)(ctx); // nw4r::g3d::Camera::GetCameraMtx
    float m[12];
    for (int i = 0; i < 12; ++i) {
        m[i] = Memory::ReadFloat32(scratch + 0x10u + static_cast<uint32_t>(i) * 4u);
    }
    *ctx = savedCtx;
    // view = [R | t] (rows); camera = -R^T t
    for (int c = 0; c < 3; ++c) {
        out[c] = -(m[0 * 4 + c] * m[3] + m[1 * 4 + c] * m[7] + m[2 * 4 + c] * m[11]);
    }
    return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
}

// 0..1 strength of a shadow on this screen; 1 for anything but a kart shadow.
float ShadowStrength(uint32_t obj, const float cam[3]) {
    if ((Memory::Read32(obj + 4) & 0x20u) == 0) {
        return 1.0f;
    }
    const uint32_t clip = mkw::ModelDirector(obj).ClipPointer().Get();
    const uint32_t pos = IsGuestPointer(clip) ? Memory::Read32(clip) : 0;
    if (!IsGuestPointer(pos)) {
        return 1.0f;
    }
    const float x = Memory::ReadFloat32(pos), y = Memory::ReadFloat32(pos + 4), z = Memory::ReadFloat32(pos + 8);
    const float dx = x - cam[0], dy = y - cam[1], dz = z - cam[2];
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    float strength = std::clamp((kShadowFadeFar - d) / (kShadowFadeFar - kShadowFadeNear), 0.0f, 1.0f);
    // Height: karts are the first 12 ClipInfos; the racer's airtime says whether it is on the ground.
    if (g_clipPool != 0 && clip >= g_clipPool && (clip - g_clipPool) % mkw::ClipInfo::kSize == 0) {
        const uint32_t racer = (clip - g_clipPool) / mkw::ClipInfo::kSize;
        if (racer < g_shadowGroundY.size()) {
            const mkw::KartStatus kart = mkw::KartObjectManager::Get().Status(racer);
            if (kart.Address() != 0) {
                if (kart.Airtime().Get() == 0 || !g_shadowGroundKnown[racer]) {
                    g_shadowGroundY[racer] = y;
                    g_shadowGroundKnown[racer] = true;
                } else {
                    const float h = y - g_shadowGroundY[racer];
                    strength = std::min(strength, std::clamp((kShadowFadeHigh - h) / (kShadowFadeHigh - kShadowFadeLow),
                                                             0.0f, 1.0f));
                }
            }
        }
    }
    return strength;
}

// The world's up direction in this screen's view space (view rotation's second column). False if unknown.
bool ShadowViewUp(CpuContext* ctx, float out[3]) {
    if (!IsGuestPointer(g_viewRoot)) {
        return false;
    }
    const CpuContext savedCtx = *ctx;
    const uint32_t stack = ctx->gpr[1];
    const uint32_t scratch = (stack - 0x80u) & ~0xFu; // Camera handle at +0, Mtx34 at +0x10
    const uint32_t root = g_viewRoot;
    Memory::Write32(scratch, root + 0xF8u + Memory::Read8(root + 0xF4u) * 0x10Cu);
    ctx->gpr[1] = stack - 0x100u;
    ctx->gpr[3] = scratch;
    ctx->gpr[4] = scratch + 0x10u;
    MKW_GUEST_FUNC(8006A760)(ctx); // nw4r::g3d::Camera::GetCameraMtx
    for (int r = 0; r < 3; ++r) {
        out[r] = Memory::ReadFloat32(scratch + 0x10u + static_cast<uint32_t>(r * 4 + 1) * 4u);
    }
    *ctx = savedCtx;
    return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
}

// Calls the game's shadow draw (next) with faded shadows drawn one by one. bit: the culled bit the
// draw reads for this screen. ctx must hold the draw's arguments.
void DrawShadowsFaded(CpuContext* ctx, void (*next)(CpuContext*), uint32_t list, uint16_t bit, const float cam[3]) {
    const uint32_t mgr = ctx->gpr[3];
    const uint32_t offset = Memory::Read16(mgr + list + 10);
    struct Faded {
        uint32_t obj;
        uint16_t culled;
        float strength;
    };
    struct FadedTag;
    ScratchVector<Faded, FadedTag> fadedScratch;
    std::vector<Faded>& faded = fadedScratch.Get();
    uint32_t obj = Memory::Read32(mgr + list);
    for (uint32_t k = 0; IsGuestPointer(obj) && k < 512; ++k) {
        const uint16_t culled = Memory::Read16(obj + 8);
        if ((culled & bit) == 0) {
            const float strength = ShadowStrength(obj, cam);
            if (strength < 0.995f) {
                faded.push_back({obj, culled, strength});
                Memory::Write16(obj + 8, static_cast<uint16_t>(culled | bit));
            }
        }
        obj = Memory::Read32(obj + offset + 4);
    }
    const CpuContext callCtx = *ctx;
    next(ctx); // everything at full strength
    if (faded.empty()) {
        return;
    }
    // Each faded shadow alone: all others culled for the call.
    struct OthersTag;
    ScratchVector<std::pair<uint32_t, uint16_t>, OthersTag> othersScratch;
    auto& others = othersScratch.Get();
    obj = Memory::Read32(mgr + list);
    for (uint32_t k = 0; IsGuestPointer(obj) && k < 512; ++k) {
        const uint16_t culled = Memory::Read16(obj + 8);
        others.push_back({obj, culled});
        Memory::Write16(obj + 8, static_cast<uint16_t>(culled | bit));
        obj = Memory::Read32(obj + offset + 4);
    }
    for (const Faded& f : faded) {
        if (f.strength <= 0.005f) {
            continue;
        }
        Memory::Write16(f.obj + 8, static_cast<uint16_t>(f.culled & ~bit));
        SubmitShadowStrength(f.strength);
        *ctx = callCtx;
        next(ctx);
        Memory::Write16(f.obj + 8, static_cast<uint16_t>(f.culled | bit));
    }
    SubmitShadowStrength(1.0f);
    for (const auto& [o, culled] : others) {
        Memory::Write16(o + 8, culled);
    }
    for (const Faded& f : faded) {
        Memory::Write16(f.obj + 8, f.culled);
    }
}

bool ShadowFadeOn() { return RuntimeConfigFile::ShadowFade(false); }

template <uint32_t Address>
void DrawShadowsWithScreenRemapped(CpuContext* ctx, void (*next)(CpuContext*)) {
    // ShadowModelsMgr::Draw walks its list at +0x14, Draw2 the one at +0x2C.
    constexpr uint32_t kFadeList = Address == 0x805B8F40u ? 0x2Cu : 0x14u;
    const uint32_t registry = MKW_GADDR(809C1830);
    const uint32_t node = g_state.active ? Memory::Read32(registry + 0x18) : 0;
    const mkw::GameScreen screen = node != 0 ? mkw::RendererNode(node).Screen() : mkw::GameScreen();
    const int32_t index = screen.Valid() ? screen.Index().Get() : -1;
    if (index < static_cast<int32_t>(kNativeLocals) || index >= static_cast<int32_t>(kMaxScreens)) {
        float cam[3];
        if (index >= 0 && index < static_cast<int32_t>(kNativeLocals) && ShadowFadeOn() &&
            ShadowCameraPosition(ctx, cam)) {
            DrawShadowsFaded(ctx, next, kFadeList, static_cast<uint16_t>(1u << index), cam);
        } else {
            next(ctx);
        }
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
    struct SavedTag;
    ScratchVector<Saved, SavedTag> savedScratch;
    std::vector<Saved>& saved = savedScratch.Get();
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
        const bool inView = clip >= 0 && (g_spectatorClip[static_cast<size_t>(clip)][static_cast<size_t>(index - static_cast<int32_t>(kNativeLocals))] &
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
            hiddenHere = !g_spectatorLakituVisible[static_cast<size_t>(index - static_cast<int32_t>(kNativeLocals))];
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
    float cam[3] = {};
    bool fade = false;
    if (ShadowFadeOn()) {
        // view = [R | t] (rows); camera = -R^T t (read before the draw reuses the scratch space)
        float m[12];
        for (int i = 0; i < 12; ++i) {
            m[i] = Memory::ReadFloat32(scratch + 0x10u + static_cast<uint32_t>(i) * 4u);
        }
        for (int c = 0; c < 3; ++c) {
            cam[c] = -(m[0 * 4 + c] * m[3] + m[1 * 4 + c] * m[7] + m[2 * 4 + c] * m[11]);
        }
        fade = std::isfinite(cam[0]) && std::isfinite(cam[1]) && std::isfinite(cam[2]);
    }
    *ctx = savedCtx;
    // The draw itself keeps per-screen state for four screens, so it still runs as screen 0, with
    // screen 0's culled bit standing in for this screen's.
    {
        const mkw::ScopedGuestWrite<int32_t> asScreen0(screen.Index(), 0);
        if (fade) {
            DrawShadowsFaded(ctx, next, kFadeList, 1u, cam);
        } else {
            next(ctx);
        }
    }
    for (const Saved& sv : saved) {
        Memory::Write16(sv.obj + 8, sv.culled);
        Memory::Write32(sv.obj + 4, sv.flags);
    }
}
} // namespace

extern "C" void AuroraMarkShadowVolumes();                       // aurora GXAurora.h
extern "C" void AuroraSetShadowViewUp(float x, float y, float z); // aurora GXAurora.h
extern "C" bool aurora_shadow_markers_wanted();                  // aurora gfx.h

// Shadow settings (doc 55): after the game's shadow volumes are drawn, aurora gets an ordered marker
// (GX_AURORA_SHADOW_VOLUMES) after Draw2, the last of them: the game's shadow tint follows (seen with
// the GPU probe), and aurora softens the EFB alpha it reads there. For the wall fade aurora also gets this screen's up direction. Only while a shadow setting is
// on; drawing only, no game state.
void MarkShadowVolumesDrawn(CpuContext* ctx) {
    if (!aurora_shadow_markers_wanted()) {
        return;
    }
    float up[3] = {0.f, 1.f, 0.f};
    const bool haveUp = RuntimeConfigFile::ShadowWallFade(false) && ShadowViewUp(ctx, up);
    if (GxWorker::ShouldDefer()) {
        GxWorker::Submit([haveUp, x = up[0], y = up[1], z = up[2]] {
            if (haveUp) {
                AuroraSetShadowViewUp(x, y, z);
            }
            AuroraMarkShadowVolumes();
        });
    } else {
        if (haveUp) {
            AuroraSetShadowViewUp(up[0], up[1], up[2]);
        }
        AuroraMarkShadowVolumes();
    }
}

extern "C" void ShadowModelsMgr_Draw_805b8e70(CpuContext* ctx) {
    DrawShadowsWithScreenRemapped<0x805B8E70>(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(805B8E70)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x805B8E70, ShadowModelsMgr_Draw_805b8e70, "ShadowModelsMgr_Draw_805b8e70");

extern "C" void ShadowModelsMgr_Draw2_805b8f40(CpuContext* ctx) {
    DrawShadowsWithScreenRemapped<0x805B8F40>(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(805B8F40)(c); });
    MarkShadowVolumesDrawn(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805B8F40, ShadowModelsMgr_Draw2_805b8f40, "ShadowModelsMgr_Draw2_805b8f40");
