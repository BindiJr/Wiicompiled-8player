// Part of eight_view_mode.cpp: name balloons.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// ---- Name balloons for the spectated racers --------------------------------------------------
// The HUD keeps one RaceBalloons manager per local slot (page +0x1D4, built for 8 slots above)
// and GetCtrlRaceNameBalloonCount() name balloon controls: control i serves slot i % locals and
// draws in per-player layer 2 + slot. VS multiplayer asks for 4, one per human. Asking for 16 gives
// every slot two, slots 4-7 drawing in layers 6-9; the per-frame update loops over the local count, so it
// runs with the count raised too, and spectator screens draw their own layer.
namespace {
int32_t g_spectatorLayer = -1; // layer RendererRaceUIScreen should draw for a spectator screen
} // namespace

// Name balloons per screen. Multiplayer VS has one per screen (single-player VS has 3), so each
// screen could name only one racer; two give a second name, e.g. for another human player.
constexpr uint32_t kBalloonsPerScreen = 2;

// Pages::VSMultiHUD::GetCtrlRaceNameBalloonCount
extern "C" void VSMultiHUD_GetCtrlRaceNameBalloonCount_806339f8(CpuContext* ctx) {
    MKW_GUEST_NEXT(806339F8)(ctx);
    if (HudForSpectators() && ctx->gpr[3] == g_state.nativeScreens) {
        ctx->gpr[3] = kBalloonsPerScreen * HudSlots();
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x806339F8, VSMultiHUD_GetCtrlRaceNameBalloonCount_806339f8,
                           "VSMultiHUD_GetCtrlRaceNameBalloonCount_806339f8");

// Pages::BattleMultiHUD::GetCtrlRaceNameBalloonCount (USA 0x806029C4): the battle HUD page's count,
// also 4. Same rule as VS.
extern "C" void BattleMultiHUD_GetCtrlRaceNameBalloonCount_80633878(CpuContext* ctx) {
    MKW_GUEST_NEXT(80633878)(ctx);
    if (HudForSpectators() && ctx->gpr[3] == g_state.nativeScreens) {
        ctx->gpr[3] = kBalloonsPerScreen * HudSlots();
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80633878, BattleMultiHUD_GetCtrlRaceNameBalloonCount_80633878,
                           "BattleMultiHUD_GetCtrlRaceNameBalloonCount_80633878");

// Pages::RaceHUD::UpdateRaceBalloons: updates RaceBalloons[0 .. locals).
extern "C" void RaceHUD_UpdateRaceBalloons_80858ae4(CpuContext* ctx) {
    if (g_hudPage == 0) {
        MKW_GUEST_NEXT(80858AE4)(ctx);
        return;
    }
    WithHudLocalsRaised(false, [&] { MKW_GUEST_NEXT(80858AE4)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x80858AE4, RaceHUD_UpdateRaceBalloons_80858ae4, "RaceHUD_UpdateRaceBalloons_80858ae4");

// CtrlRaceNameBalloon::UpdatePosition places the balloon's pane (+0x180) at the racer's projected
// position each frame. Balloons are sized for a 4-player quadrant and long names ran past the
// edge of a cell, so shrink the pane around that anchor point.
constexpr float kBalloonScale = 0.65f;

extern "C" void CtrlRaceNameBalloon_UpdatePosition_807f1094(CpuContext* ctx) {
    const uint32_t balloon = ctx->gpr[3];
    MKW_GUEST_NEXT(807F1094)(ctx);
    if (g_hudPage == 0) {
        return;
    }
    const uint32_t pane = Memory::Read32(balloon + 0x180);
    if (pane != 0) {
        Memory::WriteFloat32(pane + 0x44, kBalloonScale);
        Memory::WriteFloat32(pane + 0x48, kBalloonScale);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x807F1094, CtrlRaceNameBalloon_UpdatePosition_807f1094,
                           "CtrlRaceNameBalloon_UpdatePosition_807f1094");



// CtrlRaceNameBalloon::UpdateInfo(balloon, racer): a local racer's balloon is coloured with its
// player colour (GetHudSlotIdColor(racer index)); CPUs keep the plain balloon. Spectated racers are
// players 5-8 here, so update theirs as a local racer's, coloured by their screen.
extern "C" void CtrlRaceNameBalloon_UpdateInfo_807f0044(CpuContext* ctx) {
    const uint32_t racer = ctx->gpr[4];
    const uint32_t scenario = RaceScenario();
    int32_t screen = -1;
    if (g_hudPage != 0 && scenario != 0) {
        for (uint32_t i = 0; i < g_state.spectatedCount; ++i) {
            if (g_state.spectated[i] == racer && !IsTvIndex(i)) {
                screen = static_cast<int32_t>(g_state.nativeScreens + i);
            }
        }
    }
    if (screen < 0) {
        MKW_GUEST_NEXT(807F0044)(ctx);
        return;
    }
    const uint32_t entry = PlayerEntry(scenario, racer) + kPlayerType;
    const uint32_t type = Memory::Read32(entry);
    Memory::Write32(entry, kTypeLocal);
    g_colourSlotOverride = screen;
    MKW_GUEST_NEXT(807F0044)(ctx);
    g_colourSlotOverride = -1;
    Memory::Write32(entry, type);
}
REGISTER_NATIVE_WRAPPER_AS(0x807F0044, CtrlRaceNameBalloon_UpdateInfo_807f0044, "CtrlRaceNameBalloon_UpdateInfo_807f0044");

// FINISH! for screens 5-8. When a local player finishes, the HUD sets message 1205 ("FINISH!") on
// the first count control of the player's slot and plays its animation 1 (CtrlRaceCount::FadeIn,
// USA 0x807E4670). The HUD only does that for slots 0-3, so for a spectated racer it is done here,
// once, on the first count control of its screen (slots 4-7 have their own count controls).
namespace {
std::array<bool, kPlayerCount> g_spectatorFinishShown{}; // by spectator index
}
void ShowSpectatorFinish(CpuContext* ctx) {
    if (!HudForSpectators() || g_hudControls.empty()) {
        g_spectatorFinishShown = {};
        return;
    }
    const uint32_t raceinfo = Memory::Read32(MKW_GADDR(809BD730));
    const uint32_t players = IsGuestPointer(raceinfo) ? Memory::Read32(raceinfo + 0xC) : 0;
    if (!IsGuestPointer(players)) {
        return;
    }
    for (uint32_t i = 0; i < g_state.spectatedCount && i < g_spectatorFinishShown.size(); ++i) {
        if (IsTvIndex(i)) {
            continue; // no HUD on a TV screen
        }
        const uint32_t info = Memory::Read32(players + g_state.spectated[i] * 4);
        const bool finished = IsGuestPointer(info) && (Memory::Read32(info + 0x38) & 0x2u) != 0;
        if (!finished) {
            g_spectatorFinishShown[i] = false;
            continue;
        }
        if (g_spectatorFinishShown[i]) {
            continue;
        }
        g_spectatorFinishShown[i] = true;
        const int32_t slot = static_cast<int32_t>(g_state.nativeScreens + i);
        for (const HudControl& c : g_hudControls) {
            if (c.owner != slot || c.name.rfind("count", 0) != 0) {
                continue;
            }
            const CpuContext saved = *ctx;
            ctx->gpr[3] = c.ctrl;
            ctx->gpr[4] = 1205; // FINISH!
            ctx->gpr[5] = 0;
            MKW_GUEST_FUNC(8063DDB4)(ctx); // LayoutUIControl::SetMessage
            ctx->gpr[3] = c.ctrl;
            MKW_GUEST_FUNC(807EE3D4)(ctx); // CtrlRaceCount::FadeIn
            *ctx = saved;
            break; // the first count control of the slot
        }
    }
}

// The race's screen count while 8-view is active (8), else 0. For eight_view_audio.cpp, which sizes
// the race audio's per-screen structures when they're created.
uint32_t EightViewScreenCount() {
    return g_state.active ? g_state.screens : 0u;
}

// A screen's stereo pan by grid column (4x2: -1, -0.4, +0.4, +1; 3x2: -1, 0, +1), for eight_view_audio.cpp.
float EightViewColumnPan(uint32_t screen) {
    return ColumnPan(screen);
}

// Whether every spectated racer has finished (Raceinfo +0xC players, +0x38 flag 0x2), for the race
// end check (GMDataVS::CanRaceEnd in boot_race.cpp). True when not in 8-view.
bool EightViewSpectatorsFinished() {
    if (!g_state.active || !g_state.assigned || g_state.spectatedCount == 0) {
        return true;
    }
    const uint32_t raceinfo = Memory::Read32(MKW_GADDR(809BD730));
    const uint32_t players = IsGuestPointer(raceinfo) ? Memory::Read32(raceinfo + 0xC) : 0;
    if (!IsGuestPointer(players)) {
        return true;
    }
    for (uint32_t i = 0; i < g_state.spectatedCount; ++i) {
        if (IsTvIndex(i)) {
            continue; // a TV screen's racer is a CPU: the race doesn't wait for it
        }
        const uint32_t info = Memory::Read32(players + g_state.spectated[i] * 4);
        if (IsGuestPointer(info) && (Memory::Read32(info + 0x38) & 0x2u) == 0) {
            return false;
        }
    }
    return true;
}

// CtrlRace2DMapCharacter::CalculatePosition (USA 0x807E1B20): a racer's minimap icon gets its
// coloured cone (the player highlight, in its HUD colour) only when the racer is a local player
// (race scenario player +0x10 type 0). For a spectated racer the type reads local for the call,
// as for the name balloons; its colour comes from its screen (GetHudSlotIdColor, slots 4-7).
extern "C" void CtrlRace2DMapCharacter_CalculatePosition_807eb3cc(CpuContext* ctx) {
    const uint32_t racer = Memory::Read8(ctx->gpr[3] + 0x1B4);
    const uint32_t scenario = RaceScenario();
    bool spectated = false;
    for (uint32_t i = 0; g_state.active && scenario != 0 && i < g_state.spectatedCount; ++i) {
        spectated |= g_state.spectated[i] == racer && !IsTvIndex(i);
    }
    if (!spectated) {
        MKW_GUEST_NEXT(807EB3CC)(ctx);
        return;
    }
    const uint32_t entry = PlayerEntry(scenario, racer) + kPlayerType;
    const uint32_t type = Memory::Read32(entry);
    Memory::Write32(entry, kTypeLocal);
    MKW_GUEST_NEXT(807EB3CC)(ctx);
    Memory::Write32(entry, type);
}
REGISTER_NATIVE_WRAPPER_AS(0x807EB3CC, CtrlRace2DMapCharacter_CalculatePosition_807eb3cc,
                           "CtrlRace2DMapCharacter_CalculatePosition_807eb3cc");

// Section::Draw(section, layer): RendererRaceUIScreen sends spectator screens to layer 2; send
// them to their own per-player layer instead.
extern "C" void Section_Draw_80622764(CpuContext* ctx) {
    if (g_spectatorLayer >= 0) {
        ctx->gpr[4] = static_cast<uint32_t>(g_spectatorLayer);
    }
    MKW_GUEST_NEXT(80622764)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80622764, Section_Draw_80622764, "Section_Draw_80622764");

// RendererRaceUIScreen::Draw maps screens 0-3 to their per-player layers 2-5 (name balloons) and
// anything else to player 1's. The game sizes each layer's projection to its screen, so human
// screens draw unchanged; spectator screens draw their own layer 6-9 (see Section_Draw above).
extern "C" void RendererRaceUIScreen_Draw_805b41ac(CpuContext* ctx) {
    const int32_t screen = g_state.active ? CurrentScreenIndex(ctx->gpr[3]) : -1;
    if (screen >= 4) {
        if (g_hudPage == 0 || IsTvScreen(static_cast<uint32_t>(screen))) {
            return;
        }
        g_spectatorLayer = 2 + screen;
        MKW_GUEST_NEXT(805B41AC)(ctx);
        g_spectatorLayer = -1;
        return;
    }
    MKW_GUEST_NEXT(805B41AC)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805B41AC, RendererRaceUIScreen_Draw_805b41ac, "RendererRaceUIScreen_Draw_805b41ac");

// RendererRaceUIOrtho::Draw: the full-screen shared layer (Section::Draw(0)).
extern "C" void RendererRaceUIOrtho_Draw_805b42d8(CpuContext* ctx) {
    if (!g_state.active || g_state.screens <= 4) {
        MKW_GUEST_NEXT(805B42D8)(ctx);
        return;
    }
    g_drawingSharedHud = true;
    MKW_GUEST_NEXT(805B42D8)(ctx);
    g_drawingSharedHud = false;
}
REGISTER_NATIVE_WRAPPER_AS(0x805B42D8, RendererRaceUIOrtho_Draw_805b42d8, "RendererRaceUIOrtho_Draw_805b42d8");
