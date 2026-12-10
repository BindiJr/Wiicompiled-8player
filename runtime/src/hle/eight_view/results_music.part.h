// Part of eight_view_mode.cpp: results rows, Star/Mega music, sound statistics.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// ---- Results rows for players 5-8 --------------------------------------------------------------
// CtrlRaceResult::Fill(row, ?, racer) (USA 0x807EB9C4) colours a row by setting the row's animation
// group 4 (LayoutUIControl +0x98: groups of 0x44 bytes) to the racer's screen index: animations 0-3
// are players 1-4's colours, 4 the plain row (CPUs), 5 and 6 the team colours. The spectated
// racers' screens 4-7 asked for animations 4-7 (plain, team red, team blue, none), and 8-11 for ones
// that don't exist (a crash at the 12-screen results, Dec 9, 2026). While Fill runs for a spectated
// racer's row, a request of 4-11 for that group becomes the colour of the same slot in bank 0
// (screen % 4); rows 5-12 are retinted to their own colours afterwards (wipe.part.h, RecolourResultRow: every
// colour slot up to kColouredPlayers, players 9-12's brown, lime, white and black included).
namespace {
uint32_t g_resultRowGroup = 0; // the row's animation group 4 while CtrlRaceResult::Fill runs
// (g_inResultRow: race_table.part.h.)
constexpr uint32_t kRowAnimations = 7; // a row's colour animations: players 1-4, plain, team red, team blue

// The rows read RaceTableForResults(): the live race's screen table, or after the race scene's exit
// (the end-of-VS standings and the award scene fill their rows after Deactivate) the last race's.
// Before Dec 4, 2026 players 5-8's rows were plain CPU rows there; until Dec 5 the last race's
// g_state was swapped in around these hooks (ResultsStateScope) for the same answer.

void NoteResultRow(uint32_t row, uint32_t racer) {
    // Team rows are the game's red/blue (animations 5/6): no player colour to repaint.
    const RaceTable& table = RaceTableForResults();
    if (!SpectatorHud(table) || TeamsOn()) {
        return;
    }
    for (auto it = g_spectatorRows.begin(); it != g_spectatorRows.end(); ++it) {
        if (it->first == row) {
            g_spectatorRows.erase(it);
            break;
        }
    }
    const int32_t extra = ExtraPlayerScreen(table, racer);
    if (extra >= 0) {
        g_spectatorRows.emplace_back(row, static_cast<uint32_t>(extra));
        return;
    }
    if (!IsLocalRacer(racer)) {
        g_plainRow = row;
        return;
    }
    const uint32_t scenario = RaceScenario();
    const int8_t screen = scenario != 0 ? mkw::RaceScenario(scenario).Player(racer).Screen().Get() : -1;
    if (screen >= 0 && screen < static_cast<int32_t>(kNativeLocals)) {
        g_humanRows[static_cast<size_t>(screen)] = row;
    }
}
}
void NoteTowerRow(uint32_t row, uint32_t racer) { NoteResultRow(row, racer); }

// Test switch MKW_TEST_RESULTS_PAGES=N (M15's pictures): the results pages after a race, N of them, each captured once
// its rows have settled (3 s after the last row was filled or highlighted; MKW_CAPTURE_DIR, results-1.bmp ...), then A
// pressed for the next (port 2: solo testing's stand-in, the menu boot's). "results: pages captured" after the last.
void FrameCaptureNamed(const char* name); // frame_capture.cpp
extern "C" void PAD_HLE_SoloPress(uint32_t slot, uint16_t buttons, uint32_t reads); // input/pad.cpp
namespace {
struct ResultsCapture {
    int taken = 0;
    bool pending = false, pressDue = false;
    std::chrono::steady_clock::time_point last{}, pressAt{};
};
ResultsCapture g_resultsCapture;
int ResultsPagesWanted() {
    static const int s_pages = [] {
        const char* v = EnvSwitches::Get("MKW_TEST_RESULTS_PAGES");
        return v != nullptr ? std::atoi(v) : 0;
    }();
    return s_pages;
}
void ResultsCaptureNoteRow() {
    ResultsCapture& rc = g_resultsCapture;
    if (ResultsPagesWanted() > rc.taken && !rc.pressDue) {
        rc.pending = true;
        rc.last = std::chrono::steady_clock::now();
    }
}
} // namespace
void EightViewResultsCaptureTick() {
    ResultsCapture& rc = g_resultsCapture;
    const int wanted = ResultsPagesWanted();
    if (wanted <= 0 || rc.taken >= wanted) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (rc.pressDue && now >= rc.pressAt) {
        PAD_HLE_SoloPress(1, 0x0100, 6); // A
        rc.pressDue = false;
        rc.pending = true; // (the next page is captured 5 s on, rows or not)
        rc.last = now + std::chrono::seconds(2);
        RT_LOGF("eight-view", "results: A for the next page%c", 10);
    }
    if (rc.pending && now > rc.last + std::chrono::seconds(3)) {
        char name[32];
        std::snprintf(name, sizeof(name), "results-%d", rc.taken + 1);
        FrameCaptureNamed(name);
        rc.pending = false;
        ++rc.taken;
        RT_LOGF("eight-view", "results: page %d captured%c", rc.taken, 10);
        if (rc.taken >= wanted) {
            RT_LOGF("eight-view", "results: pages captured%c", 10);
        } else {
            rc.pressDue = true;
            rc.pressAt = now + std::chrono::seconds(1);
        }
    }
}

// A TV screen's racer is a CPU: its row must be a plain one, but the game colours a row by the racer's
// screen (+0x5). Runs fn with that racer's screen hidden (-1), as the screenless CPU it is.
template <typename Fn>
void WithTvRacerScreenless(uint32_t racer, Fn&& fn) {
    const uint32_t scenario = RaceScenario();
    if (scenario == 0 || !TvRacer(RaceTableForResults(), racer)) {
        fn();
        return;
    }
    const mkw::ScopedGuestWrite<int8_t> screenless(mkw::RaceScenario(scenario).Player(racer).Screen(), -1);
    fn();
}

extern "C" void CtrlRaceResult_Fill_807f5fec(CpuContext* ctx) {
    const RaceTable& table = RaceTableForResults();
    const uint32_t row = ctx->gpr[3];
    const uint32_t racer = ctx->gpr[5];
    if (TvRacer(table, racer)) {
        WithTvRacerScreenless(racer, [&] { MKW_GUEST_NEXT(807F5FEC)(ctx); });
        NoteResultRow(row, racer);
        return;
    }
    const uint32_t groups = Memory::Read32(row + 0x98);
    // Only for the spectated racers' rows: animation 4 is also the plain (no highlight) row.
    g_resultRowGroup =
        SpectatorHud(table) && ExtraPlayerScreen(table, racer) >= 0 && IsGuestPointer(groups) ? groups + 4 * 0x44 : 0;
    const mkw::ScopedValue<bool> inRow(g_inResultRow, true);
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
    ResultsCaptureNoteRow();
}
REGISTER_NATIVE_WRAPPER_AS(0x807F5FEC, CtrlRaceResult_Fill_807f5fec, "CtrlRaceResult_Fill_807f5fec");

// CtrlRaceResult (USA 0x807EB6FC; row in r3, racer in r4) sets the same highlight animation from the
// racer's screen for the VS standings after a race (total points), so its rows get the same
// treatment as CtrlRaceResult::Fill's.
extern "C" void CtrlRaceResult_SetHighlight_807f5d24(CpuContext* ctx) {
    const RaceTable& table = RaceTableForResults();
    const uint32_t row = ctx->gpr[3];
    const uint32_t racer = ctx->gpr[4] & 0xFFu;
    const uint32_t groups = Memory::Read32(row + 0x98);
    g_resultRowGroup =
        SpectatorHud(table) && ExtraPlayerScreen(table, racer) >= 0 && IsGuestPointer(groups) ? groups + 4 * 0x44 : 0;
    const mkw::ScopedValue<bool> inRow(g_inResultRow, true);
    WithTvRacerScreenless(racer, [&] { MKW_GUEST_NEXT(807F5D24)(ctx); });
    g_resultRowGroup = 0;
    NoteResultRow(row, racer);
    ResultsCaptureNoteRow();
}
REGISTER_NATIVE_WRAPPER_AS(0x807F5D24, CtrlRaceResult_SetHighlight_807f5d24, "CtrlRaceResult_SetHighlight_807f5d24");

// AnimationGroup::SetAnimation(group, index, frame) (USA 0x8060B4FC).
extern "C" void AnimationGroup_SetAnimation_8063c91c(CpuContext* ctx) {
    // With teams, Fill asks for 5/6 (team red/blue) for every racer: that is the row's colour, keep it.
    if (g_resultRowGroup != 0 && ctx->gpr[3] == g_resultRowGroup && ctx->gpr[4] >= kNativeLocals &&
        ctx->gpr[4] < kMaxScreens && !TeamsOn()) {
        ctx->gpr[4] = BankSlot(ctx->gpr[4]);
    } else if (g_inResultRow && ctx->gpr[4] >= kRowAnimations && ctx->gpr[4] < kMaxScreens) {
        ctx->gpr[4] = BankSlot(ctx->gpr[4]); // no such animation: never read past the row's
    }
    MKW_GUEST_NEXT(8063C91C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8063C91C, AnimationGroup_SetAnimation_8063c91c, "AnimationGroup_SetAnimation_8063c91c");


// End-of-cup results (the award scene's rows): AwardDemoResultItem::SetValues(item, slot, teams?, ..)
// (USA 0x8062194C, PAL 0x805BBBD0) colours a row by its award slot (the awards scenario, Racedata
// +0x1800): animation group 3 gets player colour 0-3 for slots 0-3 and nothing for slots 4+, so with
// players 5-8 in the award (Racedata_InitAwards) rows 5-8 stayed player 1's orange (playtest, Dec 5
// 2026). Rows 5-8 are recoloured at draw like the race results rows (wipe.part.h, NoteAwardRow).
void NoteAwardRow(uint32_t item, uint32_t slot); // wipe.part.h
extern "C" void AwardDemoResultItem_SetValues_805bbbd0(CpuContext* ctx) {
    const uint32_t item = ctx->gpr[3];
    const uint32_t slot = ctx->gpr[4];
    const bool teams = ctx->gpr[5] != 0;
    MKW_GUEST_NEXT(805BBBD0)(ctx);
    if (slot < kMaxLocals && !teams) {
        NoteAwardRow(item, slot);
        static bool s_logged = false;
        if (slot >= kNativeLocals && !s_logged) {
            s_logged = true;
            RT_LOGF("eight-view", "awards: rows 5-8 of the end-of-cup results get players 5-8's colours%c", 10);
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x805BBBD0, AwardDemoResultItem_SetValues_805bbbd0, "AwardDemoResultItem_SetValues_805bbbd0");

// ---- Win/lose jingle after a team race ----------------------------------------------------------------
// The race audio's result jingle (USA 0x8070A71C, Audio::RaceMgr::Calc / SetRaceState): in a team race it
// counts how many screens' racers (hudPlayerIds[0 .. RaceMgr +76)) won or lost (USA 0x80783F98 per racer)
// and picks the win, lose or mixed jingle. +76 is the race audio's screen count, kept at 4, so players 5-8
// didn't count: with players 1-4 all on the losing side the jingle was "lose" even if 5-8 won. For the
// call the count covers every screen with a HUD (race table; TV screens are last and have none). The
// function only reads +76 as its loop bound and calls nothing else that reads it.
extern "C" void Audio_RaceMgr_ResultJingle_807121c0(CpuContext* ctx) {
    const uint32_t raceMgr = ctx->gpr[3];
    const uint32_t hudScreens = RaceTableLive().active ? RaceTableLive().hudSlots : 0u;
    if (!g_state.active || hudScreens <= kNativeLocals || !TeamsOn() || !IsGuestPointer(raceMgr) ||
        Memory::Read8(raceMgr + 76) != 4) {
        MKW_GUEST_NEXT(807121C0)(ctx);
        return;
    }
    const mkw::ScopedGuestWrite<uint8_t> count(mkw::GuestRef<uint8_t>(raceMgr + 76), static_cast<uint8_t>(hudScreens));
    MKW_GUEST_NEXT(807121C0)(ctx);
    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        RT_LOGF("eight-view", "result jingle: chosen from %u screens' teams (jingle %u)%c", hudScreens, ctx->gpr[3], 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x807121C0, Audio_RaceMgr_ResultJingle_807121c0, "Audio_RaceMgr_ResultJingle_807121c0");

// ---- AI: players 5-8 count as players of their team -----------------------------------------------------
// AiHolder_getRealPlayerCountPerTeam(holder, int* red, int* blue) (USA 0x8072C284) counts the real
// players per team from the AI's player table (holder +84, 12 entries; racer = entry->+0->+0->+16,
// team = Racedata +244 + racer * 240). Its caller (USA 0x80731E20) tunes the CPUs of each team by it.
// Players 5-8 are filed as CPUs in the AI's tables (reconnect.part.h, AI_RaceTables_Add), so they
// weren't counted. Racers local from the build (race table) that aren't in the table are added.
extern "C" void AiHolder_GetRealPlayerCountPerTeam_807398ac(CpuContext* ctx) {
    const uint32_t holder = ctx->gpr[3];
    const uint32_t red = ctx->gpr[4];
    const uint32_t blue = ctx->gpr[5];
    MKW_GUEST_NEXT(807398AC)(ctx);
    const mkw::RaceScenario scenario = Scenario();
    if (!g_state.active || !RaceTableLive().active || !scenario.Valid() || !IsGuestPointer(holder) ||
        !IsGuestPointer(red) || !IsGuestPointer(blue)) {
        return;
    }
    std::array<bool, kPlayerCount> listed{};
    for (uint32_t i = 0; i < 12; ++i) {
        const uint32_t entry = Memory::Read32(holder + 84 + i * 4);
        const uint32_t a = IsGuestPointer(entry) ? Memory::Read32(entry) : 0;
        const uint32_t b = IsGuestPointer(a) ? Memory::Read32(a) : 0;
        const uint32_t racer = IsGuestPointer(b) ? Memory::Read8(b + 16) : 0xFFu;
        if (racer < kPlayerCount) {
            listed[racer] = true;
        }
    }
    uint32_t added = 0;
    for (uint32_t r = 0; r < kPlayerCount; ++r) {
        if (listed[r] || !RaceTableLive().RacerHas(r, kEvLocalAtBuild)) {
            continue;
        }
        const uint32_t team = scenario.Player(r).Team().Get();
        const uint32_t out = team == 0 ? red : team == 1 ? blue : 0;
        if (out != 0) {
            Memory::Write32(out, Memory::Read32(out) + 1);
            ++added;
        }
    }
    static bool s_logged = false;
    if (added != 0 && !s_logged) {
        s_logged = true;
        RT_LOGF("eight-view", "AI team balance: %u players 5-8 counted as players (red %u, blue %u)%c", added,
                Memory::Read32(red), Memory::Read32(blue), 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x807398AC, AiHolder_GetRealPlayerCountPerTeam_807398ac,
                           "AiHolder_GetRealPlayerCountPerTeam_807398ac");

// ---- Star and Mega music for screens 5-8 ------------------------------------------------------------
// Audio::RaceMgr::IsAPlayerInMega / IsAPlayerInStar / IsAPlayerSquishedOrSmall (USA 0x80709CFC,
// 0x80709C88, 0x80709BC4) decide the item music (Audio::ItemAlterationMgr): each loops over the
// local players' kart actors (RaceMgr +0x18, count at +0x28) and reads the kart status (+0xC bit
// 0x8000 Mega, +0x8 bit 0x80000000 Star, +0xC bit 0x80 squished or small). A spectated racer's Mega
// or Star changed nothing, so the screens 5-8 racers are checked too (kart status = KartObject
// -> +0 -> +4).
namespace {
bool SpectatedKartStatus(uint32_t offset, uint32_t mask) {
    const RaceTable& table = RaceTableLive();
    if (!table.active || table.screens <= table.nativeScreens) {
        return false;
    }
    const uint32_t mgr = Memory::Read32(kKartObjectManager);
    const uint32_t list = IsGuestPointer(mgr) ? Memory::Read32(mgr + 0x20) : 0;
    if (!IsGuestPointer(list)) {
        return false;
    }
    for (uint32_t sc = table.nativeScreens; sc < table.screens; ++sc) {
        const EightViewScreenInfo& e = table.screen[sc];
        if (e.racer < 0 || (e.flags & kEvPlayerAudio) == 0) {
            continue; // a TV screen's CPU, like the 3-player race's 4th screen: not a player
        }
        const uint32_t kart = Memory::Read32(list + static_cast<uint32_t>(e.racer) * 4);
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
namespace {
// Spectated on a player's screen (a TV screen's CPU stays a quiet non-local kart, as in the game).
bool IsPlayerSpectated(uint32_t racer) { return ExtraPlayerScreen(RaceTableLive(), racer) >= 0; }
} // namespace
extern "C" void AudioKartActor_SetNonLocalVolumeAndPriority_8070be0c(CpuContext* ctx) {
    const uint32_t actor = ctx->gpr[3];
    bool spectated = false;
    if (g_state.active && g_state.spectatedCount > 0 && Memory::Read8(actor + 0xE0) == 0) {
        const uint32_t link = Memory::Read32(actor + 0xDC);
        const uint32_t a = IsGuestPointer(link) ? Memory::Read32(link) : 0;
        const uint32_t b = IsGuestPointer(a) ? Memory::Read32(a) : 0;
        spectated = IsGuestPointer(b) && IsPlayerSpectated(Memory::Read8(b + 0x10));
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

// MKW_AUDIO_STATS=race-end also logs every sound start from the first finish of a race until the
// screens after it are gone: sound id, result, and the three guest functions that asked for it, to see
// which post-race sounds screens 5-8 get compared with screens 1-4 (and with a 4-player race).
bool AudioTraceRaceEnd() {
    static const bool s_on = [] {
        const char* v = EnvSwitches::Get("MKW_AUDIO_STATS");
        return v != nullptr && std::strcmp(v, "race-end") == 0;
    }();
    return s_on;
}

extern "C" {
extern const uint32_t kGuestMapSymbolCount;
extern const uint32_t kGuestMapSymbolAddresses[];
extern const char* const kGuestMapSymbolNames[];
}

std::string GuestCodeName(uint32_t address) {
    const uint32_t* end = kGuestMapSymbolAddresses + kGuestMapSymbolCount;
    const uint32_t* it = std::upper_bound(kGuestMapSymbolAddresses, end, address);
    char buffer[160];
    if (it == kGuestMapSymbolAddresses || address - *(it - 1) >= 0x10000u) {
        std::snprintf(buffer, sizeof(buffer), "%08X", address);
    } else {
        const size_t index = static_cast<size_t>(it - 1 - kGuestMapSymbolAddresses);
        std::snprintf(buffer, sizeof(buffer), "%s+0x%X", kGuestMapSymbolNames[index], address - *(it - 1));
    }
    return buffer;
}

// In a race once any racer has finished (8-view or not, for comparing), and on the screens after an
// 8-view race (its race table, g_lastRaceTable).
bool InRaceEndWindow() {
    if (!g_raceTable.active && g_lastRaceTable.active) {
        return true;
    }
    const uint32_t raceinfo = Memory::Read32(MKW_GADDR(809BD730));
    const uint32_t players = IsGuestPointer(raceinfo) ? Memory::Read32(raceinfo + 0xC) : 0;
    if (!IsGuestPointer(players)) {
        return false;
    }
    for (uint32_t r = 0; r < 12; ++r) {
        const uint32_t info = Memory::Read32(players + r * 4);
        if (IsGuestPointer(info) && (Memory::Read32(info + 0x38) & 0x2u) != 0) {
            return true;
        }
    }
    return false;
}

// Each distinct start (id, result, callers) is logged the first time; repeats (held sounds that fail
// every frame) are counted and listed when the window ends.
// nw4r::snd::SoundArchivePlayer +52: its SoundPlayers, 92 bytes each; a SoundPlayer starts with its
// sound list (ut::LinkList, count at +0), +36 is how many may play at once and +40 the cap on that.
void LogSoundPlayers(uint32_t archivePlayer) {
    const uint32_t players = IsGuestPointer(archivePlayer) ? Memory::Read32(archivePlayer + 52) : 0;
    if (!IsGuestPointer(players)) {
        return;
    }
    std::string text;
    for (uint32_t i = 0; i < 24; ++i) {
        const uint32_t player = players + i * 92;
        const uint32_t playing = Memory::Read32(player), allowed = Memory::Read32(player + 36), cap = Memory::Read32(player + 40);
        if (allowed > 256 || playing > 256) {
            break; // past the array
        }
        text += " p" + std::to_string(i) + "=" + std::to_string(playing) + "/" + std::to_string(allowed) + "/" + (cap == 0x7FFFFFFFu ? std::string("-") : std::to_string(cap)) +
                (playing >= allowed && allowed > 0 ? "!" : "");
    }
    RT_LOGF("audio-trace", "sound players (playing/allowed/cap, ! = full):%s%c", text.c_str(), 10);
}

void TraceRaceEndSound(uint32_t archivePlayer, uint32_t entryLr, uint32_t entrySp, uint32_t soundId, uint32_t result) {
    static std::map<std::string, uint32_t> s_seen;
    static bool s_inWindow = false;
    static auto s_lastCounts = std::chrono::steady_clock::now();
    const auto logCounts = [] {
        for (const auto& [line, count] : s_seen) {
            if (count > 1) {
                RT_LOGF("audio-trace", "x%u %s%c", count, line.c_str(), 10);
            }
        }
    };
    const bool inWindow = InRaceEndWindow();
    if (inWindow != s_inWindow) {
        s_inWindow = inWindow;
        if (!inWindow) {
            logCounts();
        }
        s_lastCounts = std::chrono::steady_clock::now();
        s_seen.clear();
        RT_LOGF("audio-trace", "race-end sound trace %s%c", inWindow ? "starts" : "ends (repeat counts above)", 10);
    }
    if (!inWindow) {
        return;
    }
    // Counts so far every 10 s too (a test may end the process before the window closes).
    if (std::chrono::steady_clock::now() - s_lastCounts > std::chrono::seconds(10)) {
        s_lastCounts = std::chrono::steady_clock::now();
        RT_LOGF("audio-trace", "counts so far:%c", 10);
        logCounts();
        LogSoundPlayers(archivePlayer);
    }
    // Callers: the return address, then the saved LRs up the guest stack's back chain.
    uint32_t callers[3] = {entryLr, 0, 0};
    uint32_t frame = IsGuestPointer(entrySp) ? Memory::Read32(entrySp) : 0;
    for (int i = 1; i < 3 && IsGuestPointer(frame); ++i) {
        callers[i] = Memory::Read32(frame + 4);
        frame = Memory::Read32(frame);
    }
    const std::string line = "sound " + std::to_string(soundId) + (result == 0 ? " started" : " failed r" + std::to_string(result)) +
                             " <- " + GuestCodeName(callers[0]) + " <- " + GuestCodeName(callers[1]) + " <- " +
                             GuestCodeName(callers[2]);
    if (++s_seen[line] == 1 && s_seen.size() <= 400) {
        RT_LOGF("audio-trace", "%s%c", line.c_str(), 10);
    }
}

// The kart sounds' SoundPlayer (index 3 of the archive player's, +52) lets 5 play at once: one kart
// per player of a 4-player race and one more, the same rule as the kart row of the sound budget
// (audio_3d.part.h). On 8 screens that budget keeps 9 karts audible, so they fought over the 5 places:
// after a finish the held kart sounds (ids 303, 304) failed to start ~35,000 times and restarted
// ~7,000 times in a 3-minute headless race, against ~45 restarts in a 4-player one, and other sounds
// lost places too (audio-trace, Dec 5, 2026). While an 8-screen race runs the player gets the same
// +4, and its own count comes back when the race is over.
constexpr uint32_t kKartSoundPlayer = 3;
constexpr uint32_t kKartSoundsFor4 = 5; // the game's count, checked before changing it
constexpr uint32_t kKartSoundsExtra = 4;
uint32_t g_kartSoundsPlayer = 0; // the SoundPlayer whose count is raised, 0 when it isn't

void UpdateKartSoundPlayer(uint32_t archivePlayer) {
    const bool want = g_state.active && g_state.screens > kNativeLocals;
    if (want == (g_kartSoundsPlayer != 0)) {
        return;
    }
    if (!want) {
        Memory::Write32(g_kartSoundsPlayer + 36, kKartSoundsFor4);
        g_kartSoundsPlayer = 0;
        return;
    }
    const uint32_t players = IsGuestPointer(archivePlayer) ? Memory::Read32(archivePlayer + 52) : 0;
    if (!IsGuestPointer(players)) {
        return;
    }
    const uint32_t player = players + kKartSoundPlayer * 92;
    static bool s_logged = false;
    if (Memory::Read32(player + 36) != kKartSoundsFor4) {
        if (!s_logged) {
            s_logged = true;
            RT_LOGF("eight-view", "audio: kart sound player count is %u, not %u; left as it is%c", Memory::Read32(player + 36), kKartSoundsFor4, 10);
        }
        return;
    }
    Memory::Write32(player + 36, kKartSoundsFor4 + kKartSoundsExtra); // its cap (+40) is unlimited
    g_kartSoundsPlayer = player;
    if (!s_logged) {
        s_logged = true;
        RT_LOGF("eight-view", "audio: kart sound player plays %u at once on 8 screens (game: %u)%c", kKartSoundsFor4 + kKartSoundsExtra, kKartSoundsFor4, 10);
    }
}
}
extern "C" void SoundArchivePlayer_SetupSoundImpl_800a1820(CpuContext* ctx) {
    static const bool s_on = EnvSwitches::Get("MKW_AUDIO_STATS") != nullptr;
    const uint32_t soundId = ctx->gpr[5];
    const uint32_t archivePlayer = ctx->gpr[3];
    UpdateKartSoundPlayer(archivePlayer);
    const uint32_t entryLr = static_cast<uint32_t>(ctx->lr);
    const uint32_t entrySp = ctx->gpr[1];
    MKW_GUEST_NEXT(800A1820)(ctx);
    if (AudioTraceRaceEnd()) {
        TraceRaceEndSound(archivePlayer, entryLr, entrySp, soundId, ctx->gpr[3]);
        return;
    }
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
        for (size_t i = 0; i < ids.size() && i < kMaxLocals; ++i) {
            top += " " + std::to_string(ids[i].first) + "x" + std::to_string(ids[i].second);
        }
        RT_LOGF("audio-stats", "%s: %u started, %u failed (%s ) top failed ids:%s%c", g_state.active ? "8-view" : "normal",
                g_soundStats.started, failed, reasons.c_str(), top.c_str(), 10);
        g_soundStats = {};
        g_soundStats.last = now;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x800A1820, SoundArchivePlayer_SetupSoundImpl_800a1820, "SoundArchivePlayer_SetupSoundImpl_800a1820");

