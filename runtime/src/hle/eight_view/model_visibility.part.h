// Part of eight_view_mode.cpp: per-screen model visibility: fake item box colours, spectator Lakitus, Boos, UpdateVisibility.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.
// Split out of detail_culling.part.h on Dec 11, 2026 (same code, by topic).

// Item::ObjFIB per-screen colour update (unnamed, USA 0x8079ED84), screen index in r4.
extern "C" void ObjFIB_PerScreen_807a7d90(CpuContext* ctx) {
    if (g_state.active && ctx->gpr[4] >= kNativeLocals) {
        ctx->gpr[4] %= kNativeLocals;
    }
    MKW_GUEST_NEXT(807A7D90)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807A7D90, ObjFIB_PerScreen_807a7d90, "ObjFIB_PerScreen_807a7d90");

// Spectator Lakitu models (see "Lakitu for the spectator screens" below): model director -> the
// screen it belongs to, and whether the game currently wants each spectator screen's Lakitu shown.
std::vector<std::pair<uint32_t, uint32_t>> g_spectatorLakituModels;
std::vector<std::pair<uint32_t, uint32_t>> g_spectatorLakituShadows; // shadow ModelDirector -> screen
std::array<bool, kMaxScreens - kNativeLocals> g_spectatorLakituVisible{}; // screens 4-11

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
// Groups 8-11 (players 9-12) the same way; their bit is 24-27, and bit 24 means "out of the scene". Both limits
// below stopped at 8 local karts, so a 12-player race had the game's four groups only (Dec 11, 2026).
std::vector<std::pair<uint32_t, uint32_t>> g_booModels; // ModelDirector, screen 4-11

extern "C" void Obj_BTeresa_ct_80753b34(CpuContext* ctx) {
    const uint32_t scenario = RaceScenario();
    uint32_t locals = 0;
    for (uint32_t i = 0; g_state.active && scenario != 0 && i < kPlayerCount; ++i) {
        locals += IsLocalRacer(i) ? 1u : 0u;
    }
    // Racedata +38: the race scenario's local count (Racedata +0x20, +0x6).
    const mkw::RaceScenario race = Scenario();
    const uint8_t count = race.Valid() ? race.LocalCount().Get() : 0;
    if (locals <= count || locals > kMaxScreens) {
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
    if (!g_state.active || screen < kNativeLocals || screen >= kMaxScreens || !IsGuestPointer(md)) {
        MKW_GUEST_NEXT(80752CB8)(ctx);
        return;
    }
    const mkw::GuestRef<uint32_t> flags = mkw::ModelDirector(md).Flags();
    const uint32_t before = flags.Get();
    MKW_GUEST_NEXT(80752CB8)(ctx);
    // Put back what the start's mask bit (0x10000 << group) overwrote: bits 16-23 as before for groups 4-7, and
    // the group's own bit for groups 8-11.
    const uint32_t restore = 0x00FF0000u | (0x10000u << screen);
    flags.Set((flags.Get() & ~restore) | (before & restore));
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
bool CoinPileVisibility(uint32_t md, uint32_t screen, bool& show);       // with the coin manager code below

// ModelDirector::UpdateVisibility(md, screen).
extern "C" void ModelDirector_UpdateVisibility_8055cc0c(CpuContext* ctx) {
    {
        bool show = false;
        if (g_state.active && ctx->gpr[4] < kMaxScreens &&
            (PowSpectatorVisibility(ctx->gpr[3], ctx->gpr[4], show) ||
             GessoSpectatorVisibility(ctx->gpr[3], ctx->gpr[4], show) ||
             CoinPileVisibility(ctx->gpr[3], ctx->gpr[4], show))) {
            // A screens 4-7 POW block or Blooper squid: on its own screen as the game asked, nowhere else; a
            // Coin Runners kart pile on screens 4-7: everywhere but its racer's screen (checked as screen 0 with
            // bit 16 set or clear; see the POW code).
            const mkw::GuestRef<uint32_t> flags = mkw::ModelDirector(ctx->gpr[3]).Flags();
            const uint32_t value = flags.Get();
            const mkw::ScopedGuestWrite<uint32_t> asScreen0(flags, show ? (value | 0x10000u) : (value & ~0x10000u));
            ctx->gpr[4] = 0;
            MKW_GUEST_NEXT(8055CC0C)(ctx);
            return;
        }
    }
    if (g_state.active && ctx->gpr[4] >= kNativeLocals && ctx->gpr[4] < kMaxScreens) {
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
            const bool show = owner == screen && g_spectatorLakituVisible[screen - kNativeLocals];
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
