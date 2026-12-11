// Part of eight_view_mode.cpp: TV timing tower and lower third.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

namespace {
// ---- TV timing tower and lower third (docs/8-player/22, idea 5) ----------------------------------
// Read-only: a snapshot of the standings for settings_overlay.cpp to draw over the TV cell.
std::mutex g_tvBoardMutex;
EightViewTvBoard g_tvBoard;
bool g_tvBoardValid = false;
std::array<float, kPlayerCount> g_tvSpeed{};          // laps per step, smoothed
std::array<float, kPlayerCount> g_tvPrevCompletion{};
int32_t g_tvBoardRacer = -1;                          // the racer the caption was made for
int32_t g_tvShotRival = -1;                           // its fight partner, -1 for a solo shot
uint32_t g_tvCaptionSteps = 0;
char g_tvTitle[48] = {};
char g_tvSubtitle[64] = {};
uint8_t g_tvCaptionPlayer = 0;
// Racedata, Raceinfo, cameras: the typed views in mkw/guest_types.h.

const char* CharacterCode(uint32_t id) {
    static constexpr const char* kCodes[24] = {"MAR", "BPC", "WAL", "BOW", "BDS", "DRY", "BMA", "LUI",
                                               "TOA", "DK",  "YOS", "WAR", "BLU", "TTE", "KOO", "DAI",
                                               "PEA", "BIR", "DID", "KBO", "BJR", "DBW", "FUN", "ROS"};
    return id < 24 ? kCodes[id] : (id < 48 ? "MII" : "---");
}

const char* Ordinal(uint32_t n) {
    static constexpr const char* kOrdinals[13] = {"", "1ST", "2ND", "3RD", "4TH", "5TH", "6TH",
                                                  "7TH", "8TH", "9TH", "10TH", "11TH", "12TH"};
    return n <= 12 ? kOrdinals[n] : "";
}

void ClearTvBoard() {
    std::lock_guard<std::mutex> lock(g_tvBoardMutex);
    g_tvBoardValid = false;
    g_tvBoardRacer = -1;
    g_tvShotRival = -1;
    g_tvCaptionRival = -1;
    g_tvSpeed.fill(0.0f);
    g_tvPrevCompletion.fill(0.0f);
}


// The story of the race, told by the TV cell when the race is over: a few cards in the caption's style, each
// a title over the player it is about (their results row): lead changes, the biggest comeback, the most
// passes, the blue shells, the most falls, and the winner last. Built from the event log once, at the finish.
// Titles are at most 10 characters: the game's text drawing for this layout's pane stops there (its own
// limit, sized for "LIVE"; neither the nw4r text buffer nor the box width is it, checked Dec 2, 2026).
struct StoryItem {
    char text[32];
    int32_t racer;
};
std::vector<StoryItem> g_storyItems;
bool g_storyBuilt = false;
uint32_t g_storySteps = 0;
uint32_t g_storyShown = 0xFFFFFFFFu;
constexpr uint32_t kStoryCardSteps = 120; // 2 s a card: the race HUD stays only ~4 s after the finish
constexpr size_t kStoryCards = 3;

bool RunStoryCard(CpuContext* ctx, uint32_t stage, const EightViewTvBoard& board,
                  const std::array<int32_t, kPlayerCount>& rowOf) {
    if (stage < 4 || !EightViewNativeCaption()) {
        g_storyBuilt = false;
        g_storyItems.clear();
        g_storySteps = 0;
        g_storyShown = 0xFFFFFFFFu;
        return false;
    }
    const auto human = [&](int32_t r) {
        return r >= 0 && r < static_cast<int32_t>(kPlayerCount) && rowOf[r] >= 0 && board.row[rowOf[r]].player != 0;
    };
    const auto place = [&](int32_t r) { return r >= 0 && rowOf[r] >= 0 ? board.row[rowOf[r]].position : 0u; };
    if (!g_storyBuilt) {
        g_storyBuilt = true;
        std::array<uint32_t, kPlayerCount> passes{}, falls{}, hits{};
        uint32_t leadChanges = 0, blueShells = 0;
        for (const TvEvent& e : g_tvEvents) {
            if (e.type == kTvLeadChange) {
                ++leadChanges;
            } else if (e.type == kTvBlueShell) {
                ++blueShells;
            } else if (e.a >= 0 && e.a < static_cast<int32_t>(kPlayerCount)) {
                passes[e.a] += e.type == kTvPass ? 1u : 0u;
                falls[e.a] += e.type == kTvFall ? 1u : 0u;
                hits[e.a] += e.type == kTvBlueShellHit ? 1u : 0u;
            }
        }
        const auto add = [&](const char* text, int32_t racer) {
            StoryItem item{};
            std::snprintf(item.text, sizeof(item.text), "%s", text);
            item.racer = racer;
            g_storyItems.push_back(item);
        };
        const auto bestHuman = [&](const std::function<int32_t(int32_t)>& value, int32_t atLeast) {
            int32_t best = -1, bestValue = atLeast - 1;
            for (int32_t r = 0; r < static_cast<int32_t>(kPlayerCount); ++r) {
                if (human(r) && value(r) > bestValue) {
                    bestValue = value(r);
                    best = r;
                }
            }
            return best;
        };
        char text[32];
        const int32_t comeback = bestHuman([&](int32_t r) {
            return g_tvWorstPos[r] != 0 && place(r) != 0 ? static_cast<int32_t>(g_tvWorstPos[r]) - static_cast<int32_t>(place(r)) : 0;
        }, 3);
        if (comeback >= 0) {
            add("COMEBACK", comeback);
        }
        const int32_t passer = bestHuman([&](int32_t r) { return static_cast<int32_t>(passes[r]); }, 3);
        if (passer >= 0) {
            add("TOP PASSER", passer);
        }
        if (blueShells > 0) {
            std::snprintf(text, sizeof(text), "SHELLS x%u", blueShells);
            add(text, bestHuman([&](int32_t r) { return static_cast<int32_t>(hits[r]); }, 1));
        }
        if (leadChanges > 1) {
            std::snprintf(text, sizeof(text), "LEADS x%u", leadChanges);
            add(text, -1);
        }
        const int32_t faller = bestHuman([&](int32_t r) { return static_cast<int32_t>(falls[r]); }, 2);
        if (faller >= 0) {
            add("MOST FALLS", faller);
        }
        if (g_storyItems.size() > kStoryCards) {
            g_storyItems.resize(kStoryCards);
        }
        for (const StoryItem& item : g_storyItems) {
            if (item.racer >= 0) {
                RT_LOGF("eight-view", "TV story: %s, racer %d%c", item.text, item.racer + 1, 10);
            } else {
                RT_LOGF("eight-view", "TV story: %s%c", item.text, 10);
            }
        }
        RT_LOGF("eight-view", "TV story: %zu events logged%c", g_tvEvents.size(), 10);
    }
    if (g_storyItems.empty()) {
        return false;
    }
    // One card at a time; the last one stays.
    const uint32_t index = std::min<uint32_t>(g_storySteps / kStoryCardSteps, static_cast<uint32_t>(g_storyItems.size()) - 1);
    const bool last = index + 1 == g_storyItems.size();
    const uint32_t local = last && g_storySteps >= index * kStoryCardSteps + 100 ? 100 : g_storySteps - index * kStoryCardSteps;
    ++g_storySteps;
    const StoryItem& item = g_storyItems[index];
    if (index != g_storyShown) {
        g_storyShown = index;
        SetCaptionTitleMessage(ctx, EightViewDynamicMessage(0, 1337, item.text));
    }
    g_captionSlide = local;
    FillCaption(ctx, item.racer, place(item.racer), -1, 0, kCaptionTitleKeep, true);
    return true;
}

// Which events earn a replay: a blue shell landing on a player, a player taking the lead, a player falling.
bool IsHumanRacer(int32_t racer) {
    const uint32_t scenario = RaceScenario();
    if (scenario == 0 || racer < 0 || racer >= static_cast<int32_t>(kPlayerCount)) {
        return false;
    }
    const mkw::Settings settings = mkw::RaceScenario(scenario).Settings();
    for (uint32_t i = 0; i < HudSlots(); ++i) {
        if (static_cast<uint8_t>(ScreenRacerAt(i)) == static_cast<uint32_t>(racer)) {
            return true;
        }
    }
    return false;
}
void UpdateTvBoard(CpuContext* ctx) {
    const uint32_t scenario = RaceScenario();
    const mkw::Raceinfo raceinfo = mkw::Raceinfo::Get();
    const uint32_t stage = raceinfo.Valid() ? raceinfo.RaceStage().Get() : 0;
    const mkw::RaceCameraMgr cameras = mkw::RaceCameraMgr::Get();
    const uint32_t players = HudSlots();
    if (g_tvFirst >= g_state.screens || !g_state.assigned || scenario == 0 || raceinfo.PlayersArray() == 0 ||
        cameras.CameraArray() == 0 || players == 0 || stage < 1) {
        std::lock_guard<std::mutex> lock(g_tvBoardMutex);
        g_tvBoardValid = false;
        return;
    }
    EightViewTvBoard board;
    const uint32_t tv = g_tvFirst;
    const float cols = static_cast<float>(GridColumns());
    board.cellX = static_cast<float>(GridColumn(tv)) / cols;
    const CellPos cell = CellAt(tv);
    const float rows = static_cast<float>(cell.rows);
    board.cellY = static_cast<float>(cell.row) / rows;
    board.cellW = 1.0f / cols;
    board.cellH = 1.0f / rows;
    board.stage = stage;
    const mkw::RaceCamera camera = cameras.Camera(tv);
    const int32_t tvRacer = camera.Valid() ? camera.Racer().Get() : -1;

    const mkw::RaceScenario race(scenario);
    const auto playerOf = [&](uint32_t racer) -> uint8_t {
        for (uint32_t i = 0; i < players; ++i) {
            if (static_cast<uint8_t>(ScreenRacerAt(i)) == racer) {
                return static_cast<uint8_t>(i + 1);
            }
        }
        return 0;
    };
    struct Entry {
        uint32_t racer;
        uint8_t position;
        float completion;
        bool finished;
        uint32_t lap;
    };
    std::array<Entry, kPlayerCount> entries{};
    std::array<int32_t, kPlayerCount> rowOf;
    rowOf.fill(-1);
    uint32_t count = 0;
    for (uint32_t r = 0; r < kPlayerCount; ++r) {
        const mkw::RaceinfoPlayer info = raceinfo.Player(r);
        if (!info.Valid() || race.Player(r).PlayerType().Get() == mkw::ScenarioPlayer::kTypeNone) {
            continue;
        }
        const uint8_t position = info.Position().Get();
        const float completion = info.Completion().Get();
        if (position == 0 || position > kPlayerCount || !std::isfinite(completion)) {
            continue;
        }
        const bool finished = info.Finished();
        if (stage == 2 && !finished) {
            const float delta = completion - g_tvPrevCompletion[r];
            if (delta >= 0.0f && delta < 0.01f) {
                g_tvSpeed[r] = g_tvSpeed[r] == 0.0f ? delta : g_tvSpeed[r] * 0.97f + delta * 0.03f;
            }
        }
        g_tvPrevCompletion[r] = completion;
        const int16_t lap = info.Lap().Get();
        entries[count++] = {r, position, completion, finished, lap > 0 ? static_cast<uint32_t>(lap) : 0u};
    }
    std::sort(entries.begin(), entries.begin() + count,
              [](const Entry& a, const Entry& b) { return a.position < b.position; });
    std::array<int32_t, kPlayerCount> racerAt;
    racerAt.fill(-1);
    for (uint32_t i = 0; i < count; ++i) {
        racerAt[i] = static_cast<int32_t>(entries[i].racer);
    }
    FillTower(ctx, racerAt.data(), count, stage >= 1);
    board.nativeTower = EightViewNativeTower();
    board.nativeLive = EightViewNativeLive();
    const uint8_t lapCount = race.Settings().LapCount().Get();
    board.laps = lapCount >= 1 && lapCount <= 99 ? lapCount : 0;
    board.rows = count;
    for (uint32_t i = 0; i < count; ++i) {
        const Entry& e = entries[i];
        EightViewTvBoardRow& row = board.row[i];
        rowOf[e.racer] = static_cast<int32_t>(i);
        row.position = e.position;
        row.player = playerOf(e.racer);
        std::snprintf(row.character, sizeof(row.character), "%s",
                      CharacterCode(race.Player(e.racer).CharacterId().Get()));
        row.finished = e.finished;
        row.onTv = static_cast<int32_t>(e.racer) == tvRacer;
        if (i == 0) {
            board.lap = board.laps != 0 ? std::min(e.lap, board.laps) : e.lap;
            continue;
        }
        const float gap = entries[i - 1].completion - e.completion;
        if (gap >= 1.0f) {
            row.lapsBehind = static_cast<uint8_t>(std::min(gap, 99.0f));
        } else if (gap >= 0.0f && g_tvSpeed[e.racer] > 1e-6f) {
            row.interval = std::min(gap / g_tvSpeed[e.racer] / 60.0f, 99.9f);
        }
    }

    // Lower third: a new caption whenever the TV screen's racer changes; its text follows the race
    // (positions, gap) while it is shown.
    if (tvRacer != g_tvBoardRacer && tvRacer >= 0 && tvRacer < static_cast<int32_t>(kPlayerCount) && rowOf[tvRacer] >= 0) {
        g_tvBoardRacer = tvRacer;
        g_tvCaptionSteps = 0;
        g_tvShotRival = g_tvCaptionRival;
        g_tvCaptionRival = -1;
    } else if (stage == 2 || stage == 4) {
        g_tvCaptionSteps = std::min(g_tvCaptionSteps + 1, 0x7FFFFFFFu);
    }
    // The director changes a shot's fight partner without changing its racer (a new kart closes in, the fight
    // ends): the caption follows, without starting again. It used to keep the partner of the cut for good.
    if (g_tvShot.racer == g_tvBoardRacer && g_tvBoardRacer >= 0) {
        g_tvShotRival = g_tvShot.rival;
    }
    if (g_tvBoardRacer >= 0 && g_tvBoardRacer < static_cast<int32_t>(kPlayerCount) && rowOf[g_tvBoardRacer] >= 0) {
        const int32_t shown = g_tvBoardRacer;
        const auto label = [&](int32_t racer, char* out, size_t size) {
            const EightViewTvBoardRow& row = board.row[rowOf[racer]];
            if (row.player != 0) {
                std::snprintf(out, size, "P%u %s", row.player, row.character);
            } else {
                std::snprintf(out, size, "%s", row.character);
            }
        };
        char me[16], them[16];
        label(shown, me, sizeof(me));
        const EightViewTvBoardRow& mine = board.row[rowOf[shown]];
        const int32_t rival = g_tvShotRival;
        if (rival >= 0 && rival < static_cast<int32_t>(kPlayerCount) && rowOf[rival] >= 0) {
            const EightViewTvBoardRow& theirs = board.row[rowOf[rival]];
            label(rival, them, sizeof(them));
            const bool behind = mine.position > theirs.position;
            std::snprintf(g_tvTitle, sizeof(g_tvTitle), "BATTLE FOR %s", Ordinal(std::min(mine.position, theirs.position)));
            // A row's interval is to the kart one place ahead: it is the pair's gap only for neighbours.
            const bool neighbours = (behind ? mine.position - theirs.position : theirs.position - mine.position) == 1;
            const float gap = !neighbours ? -1.0f : behind ? mine.interval : theirs.interval;
            const char* verb = behind ? "CHASING" : "AHEAD OF";
            if (gap >= 0.0f) {
                std::snprintf(g_tvSubtitle, sizeof(g_tvSubtitle), "%s %s %s  %.1fs", me, verb, them, gap);
            } else {
                std::snprintf(g_tvSubtitle, sizeof(g_tvSubtitle), "%s %s %s", me, verb, them);
            }
            g_tvCaptionPlayer = mine.player != 0 ? mine.player : theirs.player;
        } else {
            std::snprintf(g_tvTitle, sizeof(g_tvTitle), "%s", me);
            const bool finalLap = board.laps != 0 && entries[rowOf[shown]].lap == board.laps;
            std::snprintf(g_tvSubtitle, sizeof(g_tvSubtitle), "%s%s%s", mine.position == 1 ? "LEADING" : "RUNNING ",
                          mine.position == 1 ? "" : Ordinal(mine.position), finalLap ? "  -  FINAL LAP" : "");
            g_tvCaptionPlayer = mine.player;
        }
    }
    // The game-made lower third (FillCaption): the karts in the shot, ahead first, under a title.
    {
        int32_t a = -1, b = -1;
        uint32_t posA = 0, posB = 0;
        const char* title = nullptr;
        const int32_t shown = g_tvBoardRacer;
        if (shown >= 0 && shown < static_cast<int32_t>(kPlayerCount) && rowOf[shown] >= 0) {
            const EightViewTvBoardRow& mine = board.row[rowOf[shown]];
            const int32_t rival = g_tvShotRival;
            if (rival >= 0 && rival < static_cast<int32_t>(kPlayerCount) && rowOf[rival] >= 0) {
                const EightViewTvBoardRow& theirs = board.row[rowOf[rival]];
                const bool behind = mine.position > theirs.position;
                a = behind ? rival : shown;
                b = behind ? shown : rival;
                posA = std::min(mine.position, theirs.position);
                posB = std::max(mine.position, theirs.position);
                title = g_tvTitleHint != nullptr && g_tvTitleHintRacer == shown ? g_tvTitleHint : "BATTLE";
            } else {
                a = shown;
                posA = mine.position;
                const bool finalLap = board.laps != 0 && entries[rowOf[shown]].lap == board.laps;
                title = finalLap                                              ? "FINAL LAP"
                        : g_tvTitleHint != nullptr && g_tvTitleHintRacer == shown ? g_tvTitleHint
                        : mine.position == 1                                      ? "LEADER"
                                                                                  : "ON BOARD";
            }
        }
        constexpr uint32_t kCaptionShownSteps = 14 + 270 + 14; // slide in, hold, slide out (as the overlay's)
        // THE PACK is about the group, not a kart: its title alone.
        const bool pack = title != nullptr && std::strcmp(title, "THE PACK") == 0;
        if (pack) {
            a = -1;
            b = -1;
        }
        const bool show = (a >= 0 || pack) && stage >= 2 && g_tvCaptionSteps < kCaptionShownSteps;
        g_captionSlide = g_tvCaptionSteps;
        if (!RunStoryCard(ctx, stage, board, rowOf)) {
            FillCaption(ctx, a, posA, b, posB, title, show);
        }
        // Full tower: grid and countdown, the first 10 s, 6 s from each new lap of the leader, the finish.
        static uint32_t s_leaderLap = 0, s_fullUntil = 0, s_steps = 0;
        s_steps = stage >= 2 ? s_steps + 1 : 0;
        const uint32_t leaderLap = count > 0 ? entries[0].lap : 0;
        if (stage < 2) {
            s_leaderLap = leaderLap;
            s_fullUntil = 600;
        } else if (leaderLap > s_leaderLap) {
            s_leaderLap = leaderLap;
            s_fullUntil = s_steps + 360;
        }
        const bool full = stage < 2 || stage >= 4 || s_steps < s_fullUntil;
        LayoutTower(racerAt.data(), count, stage >= 1, full, a, b);
        board.nativeCaption = EightViewNativeCaption();
    }
    std::snprintf(board.title, sizeof(board.title), "%s", g_tvTitle);
    std::snprintf(board.subtitle, sizeof(board.subtitle), "%s", g_tvSubtitle);
    board.captionPlayer = g_tvCaptionPlayer;
    board.captionSteps = g_tvCaptionSteps;
    std::lock_guard<std::mutex> lock(g_tvBoardMutex);
    g_tvBoard = board;
    g_tvBoardValid = true;
}
} // namespace

void EightViewTvEvent(uint32_t type, int32_t a, int32_t b) {
    if (g_state.active && g_tvFirst < g_state.screens) {
        RecordTvEvent(type, a, b);
    }
}

bool EightViewGetTvBoard(EightViewTvBoard& out) {
    std::lock_guard<std::mutex> lock(g_tvBoardMutex);
    if (!g_tvBoardValid || !g_state.active || !TvGraphicsSwitch()) {
        return false;
    }
    out = g_tvBoard;
    return true;
}

// Once per race logic step, after RaceScene::OnCalc (called from split_screen_experiment.cpp's
// OnCalc hook): the per-step work of this file, in this order.
void EightViewHeapCheckTick(CpuContext* ctx); // heap_check.part.h (MKW_GUEST_HEAP_CHECK=N)
void EightViewRaceTick(CpuContext* ctx) {
    if (!g_state.active) {
        g_countdownSteps = 0;
        g_tvSteps = 0;
        g_tvPlayer = 0;
        ClearTvBoard();
        return;
    }
    EightViewHeapCheckTick(ctx);
    RotateTvCamera();
    UpdateTvBoard(ctx);
    // Determinism test (docs/8-player/29): MKW_RACE_TRACE=1 logs every racer's place and race progress
    // once a second of race, to compare two runs of the same race.
    {
        static const bool s_trace = EnvSwitches::Get("MKW_RACE_TRACE") != nullptr;
        static uint32_t s_steps = 0;
        const mkw::Raceinfo raceinfo = mkw::Raceinfo::Get();
        const uint32_t raceStage = raceinfo.Valid() ? raceinfo.RaceStage().Get() : 0;
        s_steps = raceStage == 2 ? s_steps + 1 : 0;
        if (s_trace && raceStage == 2 && s_steps % 60 == 0) {
            std::string line;
            for (uint32_t r = 0; raceinfo.PlayersArray() != 0 && r < kPlayerCount; ++r) {
                const mkw::RaceinfoPlayer info = raceinfo.Player(r);
                if (!info.Valid()) {
                    continue;
                }
                char b[24];
                std::snprintf(b, sizeof(b), " %u:%u/%.4f", r + 1, info.Position().Get(), info.Completion().Get());
                line += b;
            }
            RT_LOGF("eight-view", "trace %u s:%s%c", s_steps / 60, line.c_str(), 10);
        }
    }
    const mkw::Raceinfo raceinfo = mkw::Raceinfo::Get();
    const uint32_t stage = raceinfo.Valid() ? raceinfo.RaceStage().Get() : 0;
    g_countdownSteps = stage < 2 ? 0 : std::min(g_countdownSteps + 1, 0x7FFFFFFFu);
    static const uint32_t s_autoEndSeconds = TestEndRaceSetting() != nullptr
        ? static_cast<uint32_t>(std::strtoul(TestEndRaceSetting(), nullptr, 10)) : 0u;
    if (s_autoEndSeconds > 1 && g_countdownSteps == s_autoEndSeconds * 60) {
        EightViewRequestEndRace();
    }
    // The game only asks GMDataVS::CanRaceEnd when a racer finishes, so the request finishes everyone
    // still racing, with the routine the game uses to finish the CPUs once the players are done
    // (USA 0x80530184, PAL 0x80534CCC: sets the last lap and calls RaceinfoPlayer::EndRace with finish
    // type 5). Their time is the race time so far (Timer: +4 u16 minutes, +6 u8 seconds, +8 u16 ms).
    static bool s_finishedAll = false;
    if (!EightViewEndRaceRequested()) {
        s_finishedAll = false;
    } else if (!s_finishedAll && stage >= 2 && raceinfo.Valid()) {
        s_finishedAll = true;
        const CpuContext saved = *ctx;
        const uint32_t timer = (ctx->gpr[1] - 0x100u) & ~0xFu;
        const uint32_t ms = g_countdownSteps * 1000u / 60u;
        uint32_t finished = 0;
        // Only the race's racers: Raceinfo's array has one entry per racer (race scenario +0x4, u8; 8 in a
        // race with CPU: None and 8 players), so slots past them read the next heap block (NOCPU case).
        const uint32_t racers = RaceScenario() != 0 ? std::min<uint32_t>(Memory::Read8(RaceScenario() + 4), kPlayerCount) : 0u;
        for (uint32_t r = 0; raceinfo.PlayersArray() != 0 && r < racers; ++r) {
            const mkw::RaceinfoPlayer info = raceinfo.Player(r);
            if (!info.Valid() || info.Finished()) {
                continue;
            }
            ctx->gpr[1] = timer - 0x80u;
            ctx->gpr[3] = timer;
            MKW_GUEST_FUNC(8051C374)(ctx); // Timer::__ct
            const mkw::Timer time(timer);
            time.Minutes().Set(static_cast<uint16_t>(ms / 60000u));
            time.Seconds().Set(static_cast<uint8_t>((ms / 1000u) % 60u));
            time.Milliseconds().Set(static_cast<uint16_t>(ms % 1000u + r)); // distinct times
            ctx->gpr[3] = info.Address();
            ctx->gpr[4] = timer;
            MKW_GUEST_FUNC(80534CCC)(ctx); // finish this racer
            ++finished;
        }
        *ctx = saved;
        RT_LOGF("eight-view", "test: finished %u racers (MKW_TEST_END_RACE)%c", finished, 10);
    }
    ShowSpectatorFinish(ctx);
    KeepAudioPlayersRacing();
}


