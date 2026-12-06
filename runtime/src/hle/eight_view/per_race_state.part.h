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
    g_shadowSoundMgr = 0;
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
    CoinMatrixReset();
    ResetCoinPiles();
    ResetExtraCoinStacks();
    // (Not g_archiveKind: it describes what ArchiveMgr loaded, which a menu race keeps across its
    // scene restart; wiping it here made the restarted race build T-posed drivers.)
}
