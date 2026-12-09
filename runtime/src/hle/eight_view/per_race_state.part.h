// Part of eight_view_mode.cpp: per-race state.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// ---- Per-race state ----------------------------------------------------------------------------
// Pointers into the race heap and per-race lists, dropped when the race scene exits so that nothing
// from one race (freed managers, controls at addresses the next race reuses) is read in the next.
// The spectator Lakitu holder and the 8-warning ItemWarningMgr are not here: the race teardown
// still needs them, and their destructor hooks release them.
void EightViewAudioReset(); // eight_view_audio.cpp
void ResetPerRaceState() {
    g_endRaceRequested = false;
    EightViewAudioReset();
    g_spectatorClipValid = false;
    g_clipPool = 0;
    g_distanceScratch = 0; // detail_culling.part.h: in the race heap
    g_spectatorClip.clear();
    g_spectatorDistance.clear();
    g_slot0Unculled.clear();
    g_itemClip.clear();
    g_wipeControls.clear();
    g_wipeTarget = -1;
    g_powMgr8 = 0;
    g_powModels = {};
    g_gessoMgr8 = 0;
    g_gessoModels = {};
    g_audioRaceMgr = 0;
    g_shadowSoundMgrs = {};
    g_extraListenersReady = false;
    g_extraListeners = 0;
    g_spectatorFinishShown = {};
    g_countdownSteps = 0;
    // The TV director starts over at the next race's first step (its reset, tv_director.part.h, runs when
    // g_tvSteps is 0). Before, only a race step with 8-view off zeroed it, so two 8-view races with no
    // flyover between them carried the event log, leader and shell tracking into the second race's story
    // cards (docs/8-player/44-technical-audit.md D1). The events themselves stay until then: the story
    // cards after this race still read them.
    g_tvSteps = 0;
    g_tvPlayer = 0;
    g_testSwitchSteps = {};
    g_driverAnimationRandom = 0; // detail_culling.part.h: started again from the next race's seed
    g_booModels.clear();
    g_balloonRacers.clear();
    CoinMatrixReset();
    ResetCoinPiles();
    ResetExtraCoinStacks();
    // (Not g_archiveKind: it describes what ArchiveMgr loaded, which a menu race keeps across its
    // scene restart; wiping it here made the restarted race build T-posed drivers.)
}

// Kart::Manager::__ct (screens.part.h), while the race heap takes allocations: g_distanceScratch
// (detail_culling.part.h, audit A7). Here, after lakitu.part.h, which defines SaveRegisters.
void AllocateDistanceScratch(CpuContext* ctx) {
    g_distanceScratch = 0;
    if (!g_state.active || g_state.screens <= kNativeLocals) {
        return;
    }
    const SavedRegs regs = SaveRegisters(ctx);
    ctx->gpr[3] = 16;
    MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
    const uint32_t block = ctx->gpr[3];
    RestoreRegisters(ctx, regs);
    if (IsGuestPointer(block)) {
        g_distanceScratch = block;
    } else {
        RT_LOGF("eight-view", "culling: no scratch word for screens 5-8's model distances (old method kept)%c", 10);
    }
}
