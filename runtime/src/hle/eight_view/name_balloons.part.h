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
    const mkw::ScopedGuestWrite<uint32_t> local(mkw::RaceScenario(scenario).Player(racer).PlayerType(),
                                                mkw::ScenarioPlayer::kTypeLocal);
    g_colourSlotOverride = screen;
    MKW_GUEST_NEXT(807F0044)(ctx);
    g_colourSlotOverride = -1;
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
    const mkw::Raceinfo raceinfo = mkw::Raceinfo::Get();
    if (raceinfo.PlayersArray() == 0) {
        return;
    }
    for (uint32_t i = 0; i < g_state.spectatedCount && i < g_spectatorFinishShown.size(); ++i) {
        if (IsTvIndex(i)) {
            continue; // no HUD on a TV screen
        }
        const mkw::RaceinfoPlayer info = raceinfo.Player(g_state.spectated[i]);
        const bool finished = info.Valid() && info.Finished();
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

// Whether every spectated racer has finished (RaceinfoPlayer::Finished), for the race
// end check (GMDataVS::CanRaceEnd in boot_race.cpp). True when not in 8-view.
bool EightViewSpectatorsFinished() {
    if (!g_state.active || !g_state.assigned || g_state.spectatedCount == 0) {
        return true;
    }
    const mkw::Raceinfo raceinfo = mkw::Raceinfo::Get();
    if (raceinfo.PlayersArray() == 0) {
        return true;
    }
    for (uint32_t i = 0; i < g_state.spectatedCount; ++i) {
        if (IsTvIndex(i)) {
            continue; // a TV screen's racer is a CPU: the race doesn't wait for it
        }
        const mkw::RaceinfoPlayer info = raceinfo.Player(g_state.spectated[i]);
        if (info.Valid() && !info.Finished()) {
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
    const mkw::ScopedGuestWrite<uint32_t> local(mkw::RaceScenario(scenario).Player(racer).PlayerType(),
                                                mkw::ScenarioPlayer::kTypeLocal);
    MKW_GUEST_NEXT(807EB3CC)(ctx);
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

// ---- Shell targeting icon on screens 5-8 -------------------------------------------------------
// Pages::RaceHUD::OnItemObjTargeting (USA 0x80836FC0): every update of a red or blue shell tells
// each HUD slot's RaceBalloons (page +0x1D4, 196 bytes each) about it, but only for slots below the
// race's local count, which 8-view keeps at 4 (docs/8-player/20-local-parity.md, rule 1). So the
// "you are being targeted" icon never reached screens 5-8, while the thundercloud and the other
// alerts, which each balloon works out for its own racer, did (user playtest, Dec 5, 2026).
// The per-slot check (RaceBalloons::OnItemObjTargeting, USA 0x807E778C) reads the shell's distance
// from its ClipInfo (+12 + slot * 4), which has room for four screens, so for slots 4-7 the same
// check runs here with their distances from the spectator culling pass (detail_culling.part.h).
namespace {
constexpr uint32_t kHudRaceBalloons = 0x1D4; // Pages::RaceHUD: the RaceBalloons array
constexpr uint32_t kRaceBalloonsSize = 196;
constexpr uint32_t kBalloonSlot = 3;         // u8: the HUD slot
constexpr uint32_t kBalloonDistance = 180;   // f32: the targeting shell's distance
constexpr uint32_t kBalloonNearestBlue = 184; // the nearest blue shell
constexpr uint32_t kBalloonTargeting = 188;  // the shell targeting this slot's racer
constexpr uint32_t kItemObjKind = 4;         // 1 red shell, 5 blue shell
constexpr uint32_t kItemObjClip = 164;       // ClipInfo*
constexpr uint32_t kRedShellTarget = 640;    // the red shell's target holder; racer id at +24
constexpr uint32_t kClipScreenFlags = 32;    // four per-screen flag bytes
constexpr uint32_t kClipSkipFlags = 0x20202020u;

// Temporary diagnostics (MKW_EIGHT_VIEW_ALERTLOG): how often the pass runs and where it stops.
struct TargetingStats {
    uint32_t calls = 0, off = 0, noClip = 0, flagged = 0, slots = 0, teamSkip = 0, busy = 0, red = 0, blue = 0, matched = 0;
    uint32_t nativeMatched = 0;
    std::array<uint32_t, 14> targets{}; // targeted racer 0-11, 12 none, 13 other
};
TargetingStats g_targetingStats;
bool TargetingLog() {
    static const bool on = std::getenv("MKW_EIGHT_VIEW_ALERTLOG") != nullptr;
    return on;
}
void LogTargetingStats() {
    TargetingStats& s = g_targetingStats;
    if (!TargetingLog() || s.calls == 0 || (s.calls != 1 && s.calls != 30 && s.calls % 300 != 0)) {
        return;
    }
    std::string hist;
    for (size_t i = 0; i < s.targets.size(); ++i) {
        hist += " " + std::to_string(s.targets[i]);
    }
    RT_LOGF("eight-view", "shell targeting: %u calls, off %u, no clip %u, flagged %u, slots %u, team skip %u, busy %u, red %u, blue %u, matched %u, native matched %u; targets by racer 1-12/none/other:%s%c",
            s.calls, s.off, s.noClip, s.flagged, s.slots, s.teamSkip, s.busy, s.red, s.blue, s.matched, s.nativeMatched, hist.c_str(), 10);
}

void TargetSpectatorBalloons(CpuContext* ctx, uint32_t obj) {
    ++g_targetingStats.calls;
    if (TargetingLog() && g_hudPage != 0 && IsGuestPointer(obj)) {
        const uint32_t list = Memory::Read32(g_hudPage + kHudRaceBalloons);
        for (uint32_t slot = 0; slot < 4 && IsGuestPointer(list); ++slot) {
            g_targetingStats.nativeMatched += Memory::Read32(list + slot * kRaceBalloonsSize + kBalloonTargeting) == obj ? 1 : 0;
        }
        int32_t t = 13;
        if (Memory::Read32(obj + kItemObjKind) == 1) {
            const uint32_t holder = Memory::Read32(obj + kRedShellTarget);
            t = IsGuestPointer(holder) ? Memory::Read8(holder + 24) : 12;
            t = t > 12 ? 13 : t;
        }
        ++g_targetingStats.targets[static_cast<size_t>(t)];
    }
    LogTargetingStats();
    if (!HudForSpectators() || g_hudPage == 0 || !IsGuestPointer(obj) || !g_spectatorClipValid) {
        ++g_targetingStats.off;
        return;
    }
    const uint32_t balloons = Memory::Read32(g_hudPage + kHudRaceBalloons);
    const uint32_t racedata = Memory::Read32(MKW_GADDR(809BD728));
    const uint32_t clip = Memory::Read32(obj + kItemObjClip);
    if (!IsGuestPointer(balloons) || !IsGuestPointer(racedata) || clip < g_clipPool ||
        (clip - g_clipPool) % mkw::ClipInfo::kSize != 0) {
        ++g_targetingStats.noClip;
        return;
    }
    const size_t clipIndex = (clip - g_clipPool) / mkw::ClipInfo::kSize;
    if (clipIndex >= g_spectatorDistance.size() || (Memory::Read32(clip + kClipScreenFlags) & kClipSkipFlags) != 0) {
        ++g_targetingStats.flagged;
        return;
    }
    const bool teams = (Memory::Read32(racedata + 0xB90) & 2u) != 0; // Racedata modeFlags
    const uint32_t kind = Memory::Read32(obj + kItemObjKind);
    const uint32_t savedLr = ctx->lr;
    for (uint32_t slot = 4; slot < HudSlots() && slot < 8; ++slot) {
        const uint32_t balloon = balloons + slot * kRaceBalloonsSize;
        if (Memory::Read8(balloon + kBalloonSlot) != slot || (g_spectatorClip[clipIndex][slot - 4] & 0x20u) != 0) {
            continue;
        }
        ++g_targetingStats.slots;
        const int32_t hudRacer = ScreenRacer(slot, static_cast<int8_t>(Memory::Read8(racedata + 0xB84 + slot)));
        if (teams) {
            ctx->gpr[3] = obj;
            ctx->gpr[4] = static_cast<uint32_t>(hudRacer) & 0xFFu;
            MKW_GUEST_FUNC(807A33E0)(ctx); // the game's own team check
            if (ctx->gpr[3] != 0) {
                ++g_targetingStats.teamSkip;
                continue;
            }
        }
        if (Memory::Read32(balloon + kBalloonTargeting) != 0) {
            ++g_targetingStats.busy;
            continue;
        }
        float distance;
        std::memcpy(&distance, &g_spectatorDistance[clipIndex][slot - 4], sizeof(distance));
        int32_t target = -1;
        if (kind == 5) {
            ctx->gpr[3] = obj;
            MKW_GUEST_FUNC(807AE8B0)(ctx); // Item::ObjKouraTogezo::GetTargetedPlayerId
            target = static_cast<int32_t>(ctx->gpr[3] & 0xFFu);
        } else if (kind == 1) {
            const uint32_t holder = Memory::Read32(obj + kRedShellTarget);
            target = IsGuestPointer(holder) ? Memory::Read8(holder + 24) : 12;
        }
        g_targetingStats.red += kind == 1 ? 1 : 0;
        g_targetingStats.blue += kind == 5 ? 1 : 0;
        if (target == hudRacer) {
            ++g_targetingStats.matched;
            Memory::Write32(balloon + kBalloonTargeting, obj);
            Memory::WriteFloat32(balloon + kBalloonDistance, distance);
            static uint32_t s_logged = 0;
            if (s_logged < 6) {
                ++s_logged;
                RT_LOGF("eight-view", "shell targeting icon: %s shell on screen %u (racer %d, %.0f away)%c",
                        kind == 5 ? "blue" : "red", slot + 1, hudRacer + 1, distance, 10);
            }
        }
        if (kind == 5 && distance < Memory::ReadFloat32(balloon + kBalloonDistance)) {
            Memory::WriteFloat32(balloon + kBalloonDistance, distance);
            Memory::Write32(balloon + kBalloonNearestBlue, obj);
        }
    }
    ctx->lr = savedLr;
}
} // namespace

// Pages::RaceHUD::AfterControlUpdate (USA 0x80835A28, PAL 0x808574B8) starts by clearing every
// local slot's RaceBalloons targeting (+188 shell, +184 nearest blue shell, +180 distance) for the
// next frame's shells, for slots below the local count (4). Slots 4-7, set by the pass below, were
// never cleared, so after a dodged blue shell (Mushroom) the alert stayed on screens 5-8 (playtest,
// Dec 5 2026). The same clear for them, with slot 0's freshly cleared distance.
extern "C" void RaceHUD_AfterControlUpdate_808574b8(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(808574B8)(ctx);
    if (!HudForSpectators() || page != g_hudPage || g_hudPage == 0) {
        return;
    }
    const uint32_t balloons = Memory::Read32(page + kHudRaceBalloons);
    if (!IsGuestPointer(balloons)) {
        return;
    }
    const uint32_t far = Memory::Read32(balloons + kBalloonDistance); // slot 0, as the game just set it
    for (uint32_t slot = 4; slot < HudSlots() && slot < 8; ++slot) {
        const uint32_t balloon = balloons + slot * kRaceBalloonsSize;
        Memory::Write32(balloon + kBalloonTargeting, 0);
        Memory::Write32(balloon + kBalloonNearestBlue, 0);
        Memory::Write32(balloon + kBalloonDistance, far);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x808574B8, RaceHUD_AfterControlUpdate_808574b8, "RaceHUD_AfterControlUpdate_808574b8");

extern "C" void RaceHUD_OnItemObjTargeting_80858a50(CpuContext* ctx) {
    const uint32_t obj = ctx->gpr[3];
    MKW_GUEST_NEXT(80858A50)(ctx);
    TargetSpectatorBalloons(ctx, obj);
}
REGISTER_NATIVE_WRAPPER_AS(0x80858A50, RaceHUD_OnItemObjTargeting_80858a50, "RaceHUD_OnItemObjTargeting_80858a50");
