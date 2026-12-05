// Part of eight_view_mode.cpp: results rows, Star/Mega music, sound statistics.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// ---- Results rows for players 5-8 --------------------------------------------------------------
// CtrlRaceResult::Fill(row, ?, racer) (USA 0x807EB9C4) colours a row by setting the row's animation
// group 4 (LayoutUIControl +0x98: groups of 0x44 bytes) to the racer's screen index: animations 0-3
// are players 1-4's colours, 4 the plain row (CPUs), 5 and 6 the team colours. The spectated
// racers' screens 4-7 asked for animations 4-7 (plain, team red, team blue, none). While Fill runs
// for a spectated racer's row, a request of 4-7 for that group becomes the colour of the screen
// above (screen - 4).
namespace {
uint32_t g_resultRowGroup = 0; // the row's animation group 4 while CtrlRaceResult::Fill runs

// After the race scene's exit (Deactivate clears g_state), the end-of-VS standings and victory
// screens still fill result rows: for the hooks below, the last race's state stands in for g_state.
// Before this, players 5-8's rows were plain CPU rows on those screens (playtest, Dec 4, 2026).
class ResultsStateScope {
public:
    ResultsStateScope() {
        if (!g_state.active && g_lastRaceState.active) {
            g_state = g_lastRaceState;
            g_tvFirst = g_lastRaceTvFirst; // the TV camera's CPU keeps a plain row (5 and 7 players)
            m_swapped = true;
            static bool s_logged = false;
            if (!s_logged) {
                s_logged = true;
                RT_LOGF("eight-view", "results rows after the race: players 5-8 from the last race%c", 10);
            }
        }
    }
    ~ResultsStateScope() {
        if (m_swapped) {
            g_state = {};
            g_tvFirst = 0xFF;
        }
    }
    ResultsStateScope(const ResultsStateScope&) = delete;
    ResultsStateScope& operator=(const ResultsStateScope&) = delete;

private:
    bool m_swapped = false;
};


void NoteResultRow(uint32_t row, uint32_t racer) {
    // Team rows are the game's red/blue (animations 5/6): no player colour to repaint.
    if (!g_state.active || !HudForSpectators() || TeamsOn()) {
        return;
    }
    for (auto it = g_spectatorRows.begin(); it != g_spectatorRows.end(); ++it) {
        if (it->first == row) {
            g_spectatorRows.erase(it);
            break;
        }
    }
    for (uint32_t i = 0; i < g_state.spectatedCount; ++i) {
        if (g_state.spectated[i] == racer && !IsTvIndex(i)) {
            g_spectatorRows.emplace_back(row, g_state.nativeScreens + i);
            return;
        }
    }
    if (!IsLocalRacer(racer)) {
        g_plainRow = row;
        return;
    }
    const uint32_t scenario = RaceScenario();
    const int8_t screen = scenario != 0 ? mkw::RaceScenario(scenario).Player(racer).Screen().Get() : -1;
    if (screen >= 0 && screen < 4) {
        g_humanRows[static_cast<size_t>(screen)] = row;
    }
}
}
void NoteTowerRow(uint32_t row, uint32_t racer) { NoteResultRow(row, racer); }

// A TV screen's racer is a CPU: its row must be a plain one, but the game colours a row by the racer's
// screen (+0x5). Runs fn with that racer's screen hidden (-1), as the screenless CPU it is.
template <typename Fn>
void WithTvRacerScreenless(uint32_t racer, Fn&& fn) {
    const uint32_t scenario = RaceScenario();
    if (scenario == 0 || !IsTvRacer(racer)) {
        fn();
        return;
    }
    const mkw::ScopedGuestWrite<int8_t> screenless(mkw::RaceScenario(scenario).Player(racer).Screen(), -1);
    fn();
}

extern "C" void CtrlRaceResult_Fill_807f5fec(CpuContext* ctx) {
    const ResultsStateScope resultsState;
    const uint32_t row = ctx->gpr[3];
    const uint32_t racer = ctx->gpr[5];
    if (IsTvRacer(racer)) {
        WithTvRacerScreenless(racer, [&] { MKW_GUEST_NEXT(807F5FEC)(ctx); });
        NoteResultRow(row, racer);
        return;
    }
    const uint32_t groups = Memory::Read32(row + 0x98);
    // Only for the spectated racers' rows: animation 4 is also the plain (no highlight) row.
    g_resultRowGroup =
        g_state.active && HudForSpectators() && IsSpectated(racer) && IsGuestPointer(groups) ? groups + 4 * 0x44 : 0;
    // Local players' rows also get the moving highlight (group 2 animation 1); the spectated racers
    // are CPU-type, so their type reads local for the call, like for the name balloons.
    const uint32_t scenario = RaceScenario();
    if (g_resultRowGroup != 0 && scenario != 0) {
        const mkw::ScopedGuestWrite<uint32_t> local(mkw::RaceScenario(scenario).Player(racer).PlayerType(),
                                                    mkw::ScenarioPlayer::kTypeLocal);
        MKW_GUEST_NEXT(807F5FEC)(ctx);
    } else {
        MKW_GUEST_NEXT(807F5FEC)(ctx);
    }
    g_resultRowGroup = 0;
    NoteResultRow(row, racer);
}
REGISTER_NATIVE_WRAPPER_AS(0x807F5FEC, CtrlRaceResult_Fill_807f5fec, "CtrlRaceResult_Fill_807f5fec");

// CtrlRaceResult (USA 0x807EB6FC; row in r3, racer in r4) sets the same highlight animation from the
// racer's screen for the VS standings after a race (total points), so its rows get the same
// treatment as CtrlRaceResult::Fill's.
extern "C" void CtrlRaceResult_SetHighlight_807f5d24(CpuContext* ctx) {
    const ResultsStateScope resultsState;
    const uint32_t row = ctx->gpr[3];
    const uint32_t racer = ctx->gpr[4] & 0xFFu;
    const uint32_t groups = Memory::Read32(row + 0x98);
    g_resultRowGroup = g_state.active && HudForSpectators() && IsSpectated(racer) && !IsTvRacer(racer) &&
                               IsGuestPointer(groups)
                           ? groups + 4 * 0x44
                           : 0;
    WithTvRacerScreenless(racer, [&] { MKW_GUEST_NEXT(807F5D24)(ctx); });
    g_resultRowGroup = 0;
    NoteResultRow(row, racer);
}
REGISTER_NATIVE_WRAPPER_AS(0x807F5D24, CtrlRaceResult_SetHighlight_807f5d24, "CtrlRaceResult_SetHighlight_807f5d24");

// AnimationGroup::SetAnimation(group, index, frame) (USA 0x8060B4FC).
extern "C" void AnimationGroup_SetAnimation_8063c91c(CpuContext* ctx) {
    // With teams, Fill asks for 5/6 (team red/blue) for every racer: that is the row's colour, keep it.
    if (g_resultRowGroup != 0 && ctx->gpr[3] == g_resultRowGroup && ctx->gpr[4] >= 4 && ctx->gpr[4] < 8 &&
        !TeamsOn()) {
        ctx->gpr[4] -= 4;
    }
    MKW_GUEST_NEXT(8063C91C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8063C91C, AnimationGroup_SetAnimation_8063c91c, "AnimationGroup_SetAnimation_8063c91c");


// ---- Star and Mega music for screens 5-8 ------------------------------------------------------------
// Audio::RaceMgr::IsAPlayerInMega / IsAPlayerInStar / IsAPlayerSquishedOrSmall (USA 0x80709CFC,
// 0x80709C88, 0x80709BC4) decide the item music (Audio::ItemAlterationMgr): each loops over the
// local players' kart actors (RaceMgr +0x18, count at +0x28) and reads the kart status (+0xC bit
// 0x8000 Mega, +0x8 bit 0x80000000 Star, +0xC bit 0x80 squished or small). A spectated racer's Mega
// or Star changed nothing, so the screens 5-8 racers are checked too (kart status = KartObject
// -> +0 -> +4).
namespace {
bool SpectatedKartStatus(uint32_t offset, uint32_t mask) {
    if (!g_state.active || g_state.spectatedCount == 0) {
        return false;
    }
    const uint32_t mgr = Memory::Read32(kKartObjectManager);
    const uint32_t list = IsGuestPointer(mgr) ? Memory::Read32(mgr + 0x20) : 0;
    if (!IsGuestPointer(list)) {
        return false;
    }
    for (uint32_t i = 0; i < g_state.spectatedCount; ++i) {
        const uint32_t kart = Memory::Read32(list + g_state.spectated[i] * 4);
        const uint32_t pointers = IsGuestPointer(kart) ? Memory::Read32(kart) : 0;
        const uint32_t status = IsGuestPointer(pointers) ? Memory::Read32(pointers + 4) : 0;
        if (IsGuestPointer(status) && (Memory::Read32(status + offset) & mask) != 0) {
            return true;
        }
    }
    return false;
}
} // namespace

extern "C" void AudioRaceMgr_IsAPlayerInMega_807117a0(CpuContext* ctx) {
    MKW_GUEST_NEXT(807117A0)(ctx);
    if (ctx->gpr[3] == 0 && SpectatedKartStatus(0xC, 0x8000u)) {
        ctx->gpr[3] = 1;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x807117A0, AudioRaceMgr_IsAPlayerInMega_807117a0, "AudioRaceMgr_IsAPlayerInMega_807117a0");

extern "C" void AudioRaceMgr_IsAPlayerInStar_8071172c(CpuContext* ctx) {
    MKW_GUEST_NEXT(8071172C)(ctx);
    if (ctx->gpr[3] == 0 && SpectatedKartStatus(0x8, 0x80000000u)) {
        ctx->gpr[3] = 1;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8071172C, AudioRaceMgr_IsAPlayerInStar_8071172c, "AudioRaceMgr_IsAPlayerInStar_8071172c");

extern "C" void AudioRaceMgr_IsAPlayerSquishedOrSmall_80711668(CpuContext* ctx) {
    MKW_GUEST_NEXT(80711668)(ctx);
    if (ctx->gpr[3] == 0 && SpectatedKartStatus(0xC, 0x80u)) {
        ctx->gpr[3] = 1;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80711668, AudioRaceMgr_IsAPlayerSquishedOrSmall_80711668,
                           "AudioRaceMgr_IsAPlayerSquishedOrSmall_80711668");


// Audio::KartActor::SetNonLocalVolumeAndPriority (USA 0x80705468) turns down the volume and priority
// of every kart sound (engine, bumps, drifts, ...) for a kart that isn't a local player's (actor
// +0xE0 = 0, set when the actor is linked, before the spectated racers get their screens). On a
// spectator screen that kart is the one being followed, so for a spectated racer's actor it runs as
// a local player's for the call. (The actor isn't made local outright: its screen index, +0xB3, is
// passed on to sound tables sized for 4 players.)
extern "C" void AudioKartActor_SetNonLocalVolumeAndPriority_8070be0c(CpuContext* ctx) {
    const uint32_t actor = ctx->gpr[3];
    bool spectated = false;
    if (g_state.active && g_state.spectatedCount > 0 && Memory::Read8(actor + 0xE0) == 0) {
        const uint32_t link = Memory::Read32(actor + 0xDC);
        const uint32_t a = IsGuestPointer(link) ? Memory::Read32(link) : 0;
        const uint32_t b = IsGuestPointer(a) ? Memory::Read32(a) : 0;
        spectated = IsGuestPointer(b) && IsSpectated(Memory::Read8(b + 0x10));
    }
    if (!spectated) {
        MKW_GUEST_NEXT(8070BE0C)(ctx);
        return;
    }
    Memory::Write8(actor + 0xE0, 1);
    MKW_GUEST_NEXT(8070BE0C)(ctx);
    Memory::Write8(actor + 0xE0, 0);
}
REGISTER_NATIVE_WRAPPER_AS(0x8070BE0C, AudioKartActor_SetNonLocalVolumeAndPriority_8070be0c,
                           "AudioKartActor_SetNonLocalVolumeAndPriority_8070be0c");


// ---- Sound start statistics (diagnostic) ---------------------------------------------------------
// MKW_AUDIO_STATS=1: every nw4r::snd::SoundArchivePlayer::SetupSoundImpl (USA 0x800A1780; player,
// handle, sound id, start info) is counted by its result (0 = started; otherwise the reason it
// didn't, e.g. low priority when the voice or player limits are full), and every ~10 s the log gets
// the counts and the sound ids that most often failed. For comparing 8-view with a 4-player race.
namespace {
struct SoundStats {
    uint32_t started = 0;
    std::map<uint32_t, uint32_t> failedByResult;
    std::map<uint32_t, uint32_t> failedById;
    std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
};
SoundStats g_soundStats;
}
extern "C" void SoundArchivePlayer_SetupSoundImpl_800a1820(CpuContext* ctx) {
    static const bool s_on = std::getenv("MKW_AUDIO_STATS") != nullptr;
    const uint32_t soundId = ctx->gpr[5];
    MKW_GUEST_NEXT(800A1820)(ctx);
    if (!s_on) {
        return;
    }
    const uint32_t result = ctx->gpr[3];
    if (result == 0) {
        ++g_soundStats.started;
    } else {
        ++g_soundStats.failedByResult[result];
        ++g_soundStats.failedById[soundId];
    }
    const auto now = std::chrono::steady_clock::now();
    if (now - g_soundStats.last >= std::chrono::seconds(10)) {
        uint32_t failed = 0;
        std::string reasons;
        for (const auto& [r, n] : g_soundStats.failedByResult) {
            failed += n;
            reasons += " r" + std::to_string(r) + "=" + std::to_string(n);
        }
        std::vector<std::pair<uint32_t, uint32_t>> ids(g_soundStats.failedById.begin(), g_soundStats.failedById.end());
        std::sort(ids.begin(), ids.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        std::string top;
        for (size_t i = 0; i < ids.size() && i < 8; ++i) {
            top += " " + std::to_string(ids[i].first) + "x" + std::to_string(ids[i].second);
        }
        RT_LOGF("audio-stats", "%s: %u started, %u failed (%s ) top failed ids:%s%c", g_state.active ? "8-view" : "normal",
                g_soundStats.started, failed, reasons.c_str(), top.c_str(), 10);
        g_soundStats = {};
        g_soundStats.last = now;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x800A1820, SoundArchivePlayer_SetupSoundImpl_800a1820, "SoundArchivePlayer_SetupSoundImpl_800a1820");

