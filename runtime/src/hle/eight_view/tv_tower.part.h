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
constexpr uint32_t kSettingsLapCount = 0xB48 + 0x25; // u8 settings.lapCount [I] (community layout;
                                                     // hudPlayerIds +0x1C and cupId +0x20 match it)
constexpr uint32_t kInfoLap = 0x24;                  // s16, 1 on the first lap (see kInfoCompletion)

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
    for (uint32_t i = 0; i < HudSlots(); ++i) {
        if (Memory::Read8(scenario + kHudPlayerIds + i) == static_cast<uint32_t>(racer)) {
            return true;
        }
    }
    return false;
}
void MaybeScheduleReplay(uint32_t type, int32_t a, int32_t b, uint32_t step) {
    if (!ReplaySwitch() || g_replay.pending || (g_replay.endedAt != 0 && step < g_replay.endedAt + kReplayCooldown) ||
        TowerReplayScreen() == 0) {
        return;
    }
    int32_t racer = -1;
    if (type == kTvBlueShellHit && IsHumanRacer(a)) {
        racer = a;
    } else if (type == kTvLeadChange && (IsHumanRacer(a) || IsHumanRacer(b))) {
        racer = IsHumanRacer(a) ? a : b;
    } else if (type == kTvFall && IsHumanRacer(a)) {
        racer = a;
    }
    if (racer < 0) {
        return;
    }
    // A replay shows what live coverage missed: none when the TV was already on that player (e.g. the blue
    // shell it chased up the field, which played out live; user, Dec 2, 2026).
    if (g_tvShot.racer == racer || g_tvShot.rival == racer) {
        RT_LOGF("eight-view", "TV replay: none for racer %d, the TV showed it live%c", racer + 1, 10);
        return;
    }
    // Only from a ring that holds the whole replay (recorded since before the replay's first frame).
    int32_t slot = -1;
    for (uint32_t i = 0; i < kHotSlots; ++i) {
        if (g_hot[i].racer == racer && g_hot[i].count > 0 && g_hot[i].since + kReplayBefore <= step) {
            slot = static_cast<int32_t>(i);
        }
    }
    if (slot < 0) {
        RT_LOGF("eight-view", "TV replay: none for racer %d, not recorded%c", racer + 1, 10);
        return;
    }
    g_replay.pending = true;
    g_replay.moment = step;
    g_replay.racer = racer;
    g_replay.slot = slot;
    RT_LOGF("eight-view", "TV replay: scheduled for racer %d (event %u) at %.1f s, ring %d%c", racer + 1, type,
            step / 60.0f, slot, 10);
}

// Keeps up to kHotSlots players recorded: the riskiest players with a screen of their own; a hot player
// stays at least kHotHold steps, and the ring a pending replay plays from is never reassigned.
void UpdateHotRings(const std::array<float, kPlayerCount>& risk, const std::array<bool, kPlayerCount>& human,
                    uint32_t step) {
    const uint32_t scenario = RaceScenario();
    const auto hasScreen = [&](int32_t r) {
        if (scenario == 0 || r < 0) {
            return false;
        }
        const int8_t own = static_cast<int8_t>(Memory::Read8(PlayerEntry(scenario, static_cast<uint32_t>(r)) + kPlayerScreen));
        return own >= 0 && static_cast<uint32_t>(own) < g_state.screens && !IsTvScreen(static_cast<uint32_t>(own));
    };
    for (uint32_t i = 0; i < kHotSlots; ++i) {
        HotRing& ring = g_hot[i];
        const bool locked = g_replay.pending && g_replay.slot == static_cast<int32_t>(i);
        if (ring.racer >= 0 && !locked && step - ring.since >= kHotHold && risk[ring.racer] <= 0.0f) {
            ring = HotRing{};
        }
    }
    for (uint32_t i = 0; i < g_ringSlots; ++i) {
        if (g_hot[i].racer >= 0) {
            continue;
        }
        int32_t best = -1;
        for (int32_t r = 0; r < static_cast<int32_t>(kPlayerCount); ++r) {
            bool taken = false;
            for (const HotRing& other : g_hot) {
                taken = taken || other.racer == r;
            }
            if (!taken && human[r] && risk[r] > 0.0f && hasScreen(r) && (best < 0 || risk[r] > risk[best])) {
                best = r;
            }
        }
        if (best >= 0) {
            g_hot[i] = HotRing{};
            g_hot[i].racer = best;
            g_hot[i].since = step;
        }
    }
}

// The ring memory: each slot is a copy's full GX size, so no two copies overlap (with only an address apart,
// aurora treated the copies as writes into each other's memory and the replay was full of speckles; user
// test, Dec 2, 2026). Two players' rings, or one when the heap is short.
void AllocateRings(CpuContext* ctx) {
    if (!ReplaySwitch() || g_ringBlock != 0 || g_efbFrame[2] <= 0.0f || g_towerBase == 0) {
        return;
    }
    const uint32_t w = static_cast<uint32_t>(g_efbFrame[2] / static_cast<float>(GridColumns())) & ~1u;
    const uint32_t h = static_cast<uint32_t>(g_efbFrame[3] / 2.0f) & ~1u;
    g_ringStride = (((w + 3) / 4) * ((h + 3) / 4) * 64 + 31) & ~31u;
    const CpuContext saved = *ctx;
    for (uint32_t slots = kHotSlots; slots >= 1 && g_ringBlock == 0; --slots) {
        ctx->gpr[3] = slots * kRingFrames * g_ringStride;
        MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
        if (IsGuestPointer(ctx->gpr[3])) {
            g_ringBlock = ctx->gpr[3];
            g_ringSlots = slots;
        }
    }
    *ctx = saved;
    RT_LOGF("eight-view", "TV replay: ring memory %s (%u player%s x %u copies of %ux%u, %u KB)%c",
            g_ringBlock != 0 ? "allocated" : "not available", g_ringSlots, g_ringSlots == 1 ? "" : "s", kRingFrames, w, h,
            g_ringSlots * kRingFrames * g_ringStride / 1024, 10);
}

// Runs a scheduled replay; true while it is on screen (the caller then shows the REPLAY caption). The
// replay screen control (TowerReplayScreen) shows the ring slot of the moment being replayed.
bool RunReplay(uint32_t stage) {
    const uint32_t screenCtrl = TowerReplayScreen();
    const auto hideScreen = [&] {
        if (screenCtrl != 0) {
            Memory::Write8(screenCtrl + 0x80, 1);
        }
    };
    if (!ReplaySwitch() || g_tvFirst >= g_state.screens || stage < 2 || stage >= 4) {
        if (stage >= 4 || stage < 1) {
            g_replay = {};
            g_hot = {};
        }
        hideScreen();
        return false;
    }
    if (!g_replay.pending || screenCtrl == 0) {
        hideScreen();
        return false;
    }
    const uint32_t now = g_tvRaceStep;
    if (now < g_replay.moment + kReplayDelay) {
        hideScreen();
        return false;
    }
    const uint32_t k = now - (g_replay.moment + kReplayDelay);
    const HotRing& ring = g_hot[static_cast<uint32_t>(g_replay.slot)];
    if (k >= kReplayLength || ring.racer != g_replay.racer) {
        hideScreen();
        g_replay.pending = false;
        g_replay.endedAt = now;
        return false;
    }
    // The newest copy taken at or before the moment shown (real speed: shown = moment - before + k).
    const uint32_t shown = g_replay.moment - kReplayBefore + k;
    int32_t pick = -1;
    for (uint32_t back = 0; back < ring.count; ++back) {
        const uint32_t i = (ring.head + kRingFrames - 1 - back) % kRingFrames;
        if (ring.step[i] <= shown) {
            pick = static_cast<int32_t>(i);
            break;
        }
    }
    if (pick < 0 || ring.w == 0) {
        hideScreen();
        return true; // keep the caption; nothing older is held
    }
    // Point the screen's picture at that copy: nw4r::lyt::TexMap (Material +64): +0 image, +8/+10 width/
    // height, +24 bits (format in the top 4 bits; GX_TF_RGBA8 = 6, no mipmap).
    const uint32_t root = Memory::Read32(screenCtrl + kCtrlRootPane);
    const uint32_t row = root != 0 ? FindChildPane(root, "ranking_null") : 0;
    const uint32_t iconNull = row != 0 ? FindChildPane(row, "chara_icon_null") : 0;
    const uint32_t icon = iconNull != 0 ? FindChildPane(iconNull, "chara_icon") : 0;
    const uint32_t material = icon != 0 ? Memory::Read32(icon + kPaneMaterial) : 0;
    const uint32_t texMap = IsGuestPointer(material) ? Memory::Read32(material + 64) : 0;
    if (!IsGuestPointer(texMap)) {
        hideScreen();
        return true;
    }
    Memory::Write32(texMap + 0, g_ringBlock + (static_cast<uint32_t>(g_replay.slot) * kRingFrames + static_cast<uint32_t>(pick)) * g_ringStride);
    Memory::Write16(texMap + 8, static_cast<uint16_t>(ring.w));
    Memory::Write16(texMap + 10, static_cast<uint16_t>(ring.h));
    Memory::Write32(texMap + 24, (Memory::Read32(texMap + 24) & 0x07FFFFFFu) | (6u << 28));
    Memory::Write8(screenCtrl + 0x80, 0);
    g_captionSlide = k;
    return true;
}

void UpdateTvBoard(CpuContext* ctx) {
    const uint32_t scenario = RaceScenario();
    const uint32_t raceinfo = Memory::Read32(MKW_GADDR(809BD730));
    const uint32_t stage = IsGuestPointer(raceinfo) ? Memory::Read32(raceinfo + 0x28) : 0;
    const uint32_t array = IsGuestPointer(raceinfo) ? Memory::Read32(raceinfo + 0xC) : 0;
    const uint32_t mgr = Memory::Read32(kRaceCameraMgrPtr);
    const uint32_t cameras = IsGuestPointer(mgr) ? Memory::Read32(mgr + kCameraArray) : 0;
    const uint32_t players = HudSlots();
    if (g_tvFirst >= g_state.screens || !g_state.assigned || scenario == 0 || !IsGuestPointer(array) ||
        !IsGuestPointer(cameras) || players == 0 || stage < 1) {
        RunReplay(0); // no race on: stop capturing, free the replay buffer
        std::lock_guard<std::mutex> lock(g_tvBoardMutex);
        g_tvBoardValid = false;
        return;
    }
    EightViewTvBoard board;
    const uint32_t tv = g_tvFirst;
    const float cols = static_cast<float>(GridColumns());
    board.cellX = static_cast<float>(GridColumn(tv)) / cols;
    board.cellY = static_cast<float>(GridRow(tv)) * 0.5f;
    board.cellW = 1.0f / cols;
    board.cellH = 0.5f;
    board.stage = stage;
    const uint32_t camera = Memory::Read32(cameras + tv * 4);
    const int32_t tvRacer = IsGuestPointer(camera) ? static_cast<int8_t>(Memory::Read8(camera + kRaceCameraPlayer)) : -1;

    const auto playerOf = [&](uint32_t racer) -> uint8_t {
        for (uint32_t i = 0; i < players; ++i) {
            if (Memory::Read8(scenario + kHudPlayerIds + i) == racer) {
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
        const uint32_t info = Memory::Read32(array + r * 4);
        if (!IsGuestPointer(info) || Memory::Read32(PlayerEntry(scenario, r) + kPlayerType) == kTypeNone) {
            continue;
        }
        const uint8_t position = Memory::Read8(info + kInfoPosition);
        const float completion = Memory::ReadFloat32(info + kInfoCompletion);
        if (position == 0 || position > kPlayerCount || !std::isfinite(completion)) {
            continue;
        }
        const bool finished = (Memory::Read32(info + kInfoFlags) & 0x2u) != 0;
        if (stage == 2 && !finished) {
            const float delta = completion - g_tvPrevCompletion[r];
            if (delta >= 0.0f && delta < 0.01f) {
                g_tvSpeed[r] = g_tvSpeed[r] == 0.0f ? delta : g_tvSpeed[r] * 0.97f + delta * 0.03f;
            }
        }
        g_tvPrevCompletion[r] = completion;
        const int16_t lap = static_cast<int16_t>(Memory::Read16(info + kInfoLap));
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
    const uint8_t lapCount = Memory::Read8(scenario + kSettingsLapCount);
    board.laps = lapCount >= 1 && lapCount <= 99 ? lapCount : 0;
    board.rows = count;
    for (uint32_t i = 0; i < count; ++i) {
        const Entry& e = entries[i];
        EightViewTvBoardRow& row = board.row[i];
        rowOf[e.racer] = static_cast<int32_t>(i);
        row.position = e.position;
        row.player = playerOf(e.racer);
        std::snprintf(row.character, sizeof(row.character), "%s",
                      CharacterCode(Memory::Read32(PlayerEntry(scenario, e.racer) + 0xC)));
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
            const float gap = behind ? mine.interval : theirs.interval;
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
        AllocateRings(ctx);
        if (RunReplay(stage)) {
            if (g_towerLive != 0) {
                Memory::Write8(g_towerLive + 0x80, 1);
            }
            for (uint32_t i = 0; i < kTowerRows; ++i) {
                if (g_towerRows[i] != 0) {
                    Memory::Write8(g_towerRows[i] + 0x80, 1);
                }
            }
            const int32_t r = g_replay.racer;
            const uint32_t place = r >= 0 && rowOf[r] >= 0 ? board.row[rowOf[r]].position : 0u;
            FillCaption(ctx, place != 0 ? r : -1, place, -1, 0, "REPLAY", true);
        } else if (!RunStoryCard(ctx, stage, board, rowOf)) {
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

// Just before the game's display copy (gx_copy.cpp GX__CopyDisp): the hot players' cells, copied out of
// the finished frame into their rings, 30 times a second.
void EightViewBeforeDisplayCopy() {
    if (!g_state.active || g_ringBlock == 0 || g_efbFrame[2] <= 0.0f || g_tvRaceStep == g_lastCopyStep ||
        (g_lastCopyStep != 0xFFFFFFFFu && g_tvRaceStep - g_lastCopyStep < kCopyEverySteps && g_tvRaceStep > g_lastCopyStep)) {
        return;
    }
    const uint32_t scenario = RaceScenario();
    if (scenario == 0) {
        return;
    }
    g_lastCopyStep = g_tvRaceStep;
    const float cw = g_efbFrame[2] / static_cast<float>(GridColumns());
    const float ch = g_efbFrame[3] / 2.0f;
    for (uint32_t i = 0; i < g_ringSlots; ++i) {
        HotRing& ring = g_hot[i];
        if (ring.racer < 0) {
            continue;
        }
        const int8_t screen = static_cast<int8_t>(Memory::Read8(PlayerEntry(scenario, static_cast<uint32_t>(ring.racer)) + kPlayerScreen));
        if (screen < 0 || static_cast<uint32_t>(screen) >= g_state.screens) {
            continue;
        }
        // EFB copy rectangles are on even coordinates and sizes.
        const uint32_t x = static_cast<uint32_t>(g_efbFrame[0] + GridColumn(static_cast<uint32_t>(screen)) * cw) & ~1u;
        const uint32_t y = static_cast<uint32_t>(g_efbFrame[1] + GridRow(static_cast<uint32_t>(screen)) * ch) & ~1u;
        const uint32_t w = static_cast<uint32_t>(cw) & ~1u;
        const uint32_t h = static_cast<uint32_t>(ch) & ~1u;
        if (w == 0 || h == 0 || ((w + 3) / 4) * ((h + 3) / 4) * 64 > g_ringStride) {
            continue;
        }
        const uint32_t dest = g_ringBlock + (i * kRingFrames + ring.head) * g_ringStride;
        GX__SetTexCopySrc_8016f478(x, y, w, h);
        GX__SetTexCopyDst_8016f4dc(w, h, 6 /* GX_TF_RGBA8 */, 0);
        GX__CopyTex_8016fd74(dest, 0);
        ring.w = w;
        ring.h = h;
        ring.step[ring.head] = g_tvRaceStep;
        ring.head = (ring.head + 1) % kRingFrames;
        ring.count = std::min(ring.count + 1, kRingFrames);
    }
}

void EightViewTvEvent(uint32_t type, int32_t a, int32_t b) {
    if (g_state.active && g_tvFirst < g_state.screens) {
        RecordTvEvent(type, a, b);
    }
}

bool EightViewGetTvBoard(EightViewTvBoard& out) {
    std::lock_guard<std::mutex> lock(g_tvBoardMutex);
    if (!g_tvBoardValid || !g_state.active) {
        return false;
    }
    out = g_tvBoard;
    return true;
}

// Once per race logic step, after RaceScene::OnCalc (called from split_screen_experiment.cpp's
// OnCalc hook): the per-step work of this file, in this order.
void EightViewRaceTick(CpuContext* ctx) {
    if (!g_state.active) {
        g_countdownSteps = 0;
        g_tvSteps = 0;
        g_tvPlayer = 0;
        ClearTvBoard();
        RunReplay(0);
        return;
    }
    RotateTvCamera();
    UpdateTvBoard(ctx);
    // Determinism test (docs/8-player/29): MKW_RACE_TRACE=1 logs every racer's place and race progress
    // once a second of race, to compare two runs of the same race.
    {
        static const bool s_trace = std::getenv("MKW_RACE_TRACE") != nullptr;
        static uint32_t s_steps = 0;
        const uint32_t raceinfo = Memory::Read32(MKW_GADDR(809BD730));
        const uint32_t raceStage = IsGuestPointer(raceinfo) ? Memory::Read32(raceinfo + 0x28) : 0;
        s_steps = raceStage == 2 ? s_steps + 1 : 0;
        if (s_trace && raceStage == 2 && s_steps % 60 == 0) {
            const uint32_t players = Memory::Read32(raceinfo + 0xC);
            std::string line;
            for (uint32_t r = 0; IsGuestPointer(players) && r < kPlayerCount; ++r) {
                const uint32_t info = Memory::Read32(players + r * 4);
                if (!IsGuestPointer(info)) {
                    continue;
                }
                char b[24];
                std::snprintf(b, sizeof(b), " %u:%u/%.4f", r + 1, Memory::Read8(info + 0x20), Memory::ReadFloat32(info + 0xC));
                line += b;
            }
            RT_LOGF("eight-view", "trace %u s:%s%c", s_steps / 60, line.c_str(), 10);
        }
    }
    const uint32_t raceinfo = Memory::Read32(MKW_GADDR(809BD730));
    const uint32_t stage = IsGuestPointer(raceinfo) ? Memory::Read32(raceinfo + 0x28) : 0;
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
    } else if (!s_finishedAll && stage >= 2 && IsGuestPointer(raceinfo)) {
        s_finishedAll = true;
        const uint32_t players = Memory::Read32(raceinfo + 0xC);
        const CpuContext saved = *ctx;
        const uint32_t timer = (ctx->gpr[1] - 0x100u) & ~0xFu;
        const uint32_t ms = g_countdownSteps * 1000u / 60u;
        uint32_t finished = 0;
        for (uint32_t r = 0; IsGuestPointer(players) && r < kPlayerCount; ++r) {
            const uint32_t info = Memory::Read32(players + r * 4);
            if (!IsGuestPointer(info) || (Memory::Read32(info + 0x38) & 0x2u) != 0) {
                continue;
            }
            ctx->gpr[1] = timer - 0x80u;
            ctx->gpr[3] = timer;
            MKW_GUEST_FUNC(8051C374)(ctx); // Timer::__ct
            Memory::Write16(timer + 4, static_cast<uint16_t>(ms / 60000u));
            Memory::Write8(timer + 6, static_cast<uint8_t>((ms / 1000u) % 60u));
            Memory::Write16(timer + 8, static_cast<uint16_t>(ms % 1000u + r)); // distinct times
            ctx->gpr[3] = info;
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
REGISTER_NATIVE_WRAPPER_AS(0x807B22F8, PowMgr_Update_807b22f8, "PowMgr_Update_807b22f8");


