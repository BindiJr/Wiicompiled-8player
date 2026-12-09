// Part of eight_view_mode.cpp: the race screen table (eight_view_race_table.h,
// docs/8-player/38-race-screen-table.md). Included before screens.part.h. Not a standalone header.
//
// Step 0 of the migration: the table is built once in Activate and logged, and with
// MKW_EIGHT_VIEW_TABLECHECK=1 the older per-question checks (IsTvScreen, HudSlots,
// EightViewIsPlayerScreen, IsPlayerSpectated) also ask the table and log their first disagreement.
// Nothing reads the table for decisions yet.

namespace {
bool PadsForSpectators(); // pads.part.h
uint32_t PadSlotCount();  // pads.part.h

struct RaceTable {
    bool active = false;
    uint8_t nativeScreens = 0, screens = 0, gameLocalCount = 0;
    uint8_t hudSlots = 0; // last screen with kEvHud + 1
    uint8_t tvFirst = 0xFF;
    uint8_t padSlots = 0;
    std::array<EightViewScreenInfo, kMaxScreens> screen{};
    std::array<int8_t, kPlayerCount> screenOfRacer{};

    const EightViewScreenInfo* At(uint32_t s) const { return active && s < screens ? &screen[s] : nullptr; }
    const EightViewScreenInfo* OfRacer(uint32_t r) const {
        return active && r < kPlayerCount && screenOfRacer[r] >= 0 ? &screen[static_cast<size_t>(screenOfRacer[r])]
                                                                     : nullptr;
    }
    bool Has(uint32_t s, uint16_t f) const {
        const auto* e = At(s);
        return e != nullptr && (e->flags & f) == f;
    }
    bool RacerHas(uint32_t r, uint16_t f) const {
        const auto* e = OfRacer(r);
        return e != nullptr && (e->flags & f) == f;
    }
};
RaceTable g_raceTable;     // the live race
RaceTable g_lastRaceTable; // read-only after "race scene exit", cleared when the next race starts

const RaceTable& RaceTableLive() { return g_raceTable; }

// The one place kinds become flags. A spectated CPU on screens 5-8 counts as a player (user, Dec 5,
// 2026); the 3-player race's 4th screen is the game's free camera with no HUD, like a TV screen.
// Screens 9-12 (MKW_TWELVE_VIEW) have no bank of their own yet (HUD, colour, Lakitu, audio, listener are
// 8 wide, docs/8-player/66 section 7): a chase camera and the race waiting for the racer, nothing else.
uint16_t FlagsFor(EightViewScreenKind kind, bool spectatorHud, uint32_t screen) {
    if (screen >= kBankedScreens) {
        return kind == EightViewScreenKind::kNone ? 0 : static_cast<uint16_t>(kEvChaseCamera | kEvRaceWaits);
    }
    constexpr uint16_t kPlayer = kEvHud | kEvPlayerColour | kEvLakitu | kEvChaseCamera | kEvPlayerAudio |
                                 kEvRaceWaits | kEvListener;
    constexpr uint16_t kNoHud = static_cast<uint16_t>(kPlayer & ~(kEvHud | kEvPlayerColour));
    switch (kind) {
    case EightViewScreenKind::kNativePlayer:
        return kPlayer;
    case EightViewScreenKind::kPadPlayer:
        return static_cast<uint16_t>((spectatorHud ? kPlayer : kNoHud) | kEvLocalAtBuild);
    case EightViewScreenKind::kSpectatedCpu:
        return spectatorHud ? kPlayer : kNoHud;
    case EightViewScreenKind::kNativeCpu:
    case EightViewScreenKind::kTv:
        return kEvListener;
    default:
        return 0;
    }
}

const char* KindName(EightViewScreenKind kind) {
    switch (kind) {
    case EightViewScreenKind::kNativePlayer: return "P";
    case EightViewScreenKind::kNativeCpu: return "CPU";
    case EightViewScreenKind::kPadPlayer: return "Pad";
    case EightViewScreenKind::kSpectatedCpu: return "Spec";
    case EightViewScreenKind::kTv: return "TV";
    default: return "-";
    }
}

void LogRaceTable(const RaceTable& t) {
    std::string line;
    for (uint32_t s = 0; s < t.screens; ++s) {
        const EightViewScreenInfo& e = t.screen[s];
        char cell[48];
        std::snprintf(cell, sizeof(cell), "%s%u %s r%d%s", s == 0 ? "" : " | ", s + 1, KindName(e.kind), e.racer + 1,
                      (e.flags & kEvHud) != 0 ? " hud" : "");
        line += cell;
    }
    RT_LOGF("eight-view", "race table: %s | hud %u, pads %u, native %u, game locals %u%c", line.c_str(), t.hudSlots,
            t.padSlots, t.nativeScreens, t.gameLocalCount, 10);
}

// From the end of Activate, after g_state and g_tvFirst are set.
void BuildRaceTable(const State& s, uint32_t tvFirst) {
    RaceTable t;
    const mkw::RaceScenario race = Scenario();
    t.active = true;
    t.nativeScreens = static_cast<uint8_t>(s.nativeScreens);
    t.screens = static_cast<uint8_t>(std::min<uint32_t>(s.screens, kMaxScreens));
    t.gameLocalCount = race.LocalCount().Get();
    t.tvFirst = static_cast<uint8_t>(std::min<uint32_t>(tvFirst, 0xFF));
    t.padSlots = PadsForSpectators() ? static_cast<uint8_t>(std::min(PadSlotCount(), s.spectatedCount)) : 0;
    t.screenOfRacer.fill(-1);
    const bool spectatorHud = s.screens > kNativeLocals && s.spectatedCount > 0; // today's HudForSpectators
    for (uint32_t sc = 0; sc < t.screens; ++sc) {
        EightViewScreenInfo e;
        e.screen = static_cast<uint8_t>(sc);
        e.bank = sc >= kNativeLocals && sc < kBankedScreens ? static_cast<int8_t>(sc - kNativeLocals) : -1;
        if (sc < s.nativeScreens) {
            e.racer = sc < kNativeLocals ? race.Settings().HudPlayerId(sc).Get() : -1;
            e.kind = e.racer >= 0 && e.racer < static_cast<int8_t>(kPlayerCount) &&
                             race.Player(static_cast<uint32_t>(e.racer)).IsLocal()
                         ? EightViewScreenKind::kNativePlayer
                         : EightViewScreenKind::kNativeCpu;
        } else {
            const uint32_t i = sc - s.nativeScreens;
            e.spectatorIndex = static_cast<int8_t>(i);
            e.racer = i < s.spectatedCount ? static_cast<int8_t>(s.spectated[i]) : -1;
            if (e.racer < 0) {
                e.kind = EightViewScreenKind::kNone;
            } else if (sc >= tvFirst) {
                e.kind = EightViewScreenKind::kTv;
            } else if (i < t.padSlots) {
                e.kind = EightViewScreenKind::kPadPlayer;
                e.padSlot = static_cast<int8_t>(i);
            } else {
                e.kind = EightViewScreenKind::kSpectatedCpu;
            }
        }
        e.flags = FlagsFor(e.kind, spectatorHud, sc);
        if ((e.flags & kEvHud) != 0) {
            e.hudSlot = static_cast<int8_t>(sc);
            t.hudSlots = static_cast<uint8_t>(sc + 1);
        }
        if ((e.flags & kEvPlayerColour) != 0) {
            e.colourSlot = static_cast<int8_t>(sc);
        }
        if ((e.flags & kEvRaceWaits) != 0) {
            e.playerNumber = static_cast<uint8_t>(sc + 1);
        }
        if (e.racer >= 0 && e.racer < static_cast<int8_t>(kPlayerCount)) {
            t.screenOfRacer[static_cast<size_t>(e.racer)] = static_cast<int8_t>(sc);
        }
        t.screen[sc] = e;
    }
    g_raceTable = t;
    LogRaceTable(t);
}

// Moves the live table aside after the race (the standings and victory screens read it), or drops
// both when a new race is set up.
void RetireRaceTable(const char* why) {
    g_lastRaceTable = std::strcmp(why, "race scene exit") == 0 ? g_raceTable : RaceTable{};
    g_raceTable = {};
}

// MKW_EIGHT_VIEW_TABLECHECK=1: an older check and the table disagree. Logged once per check.
bool TableCheckOn() {
    static const bool on = EnvSwitches::Get("MKW_EIGHT_VIEW_TABLECHECK") != nullptr;
    return on;
}
void TableCheck(const char* what, uint32_t arg, bool before, bool table) {
    if (before == table) {
        return;
    }
    static std::array<const char*, 8> s_logged{};
    for (const char*& seen : s_logged) {
        if (seen == what) {
            return;
        }
        if (seen == nullptr) {
            seen = what;
            RT_LOGF("eight-view", "table check: %s(%u) says %d, the race table says %d%c", what, arg, before ? 1 : 0,
                    table ? 1 : 0, 10);
            return;
        }
    }
}
void TableCheckValue(const char* what, uint32_t before, uint32_t table) {
    if (before == table) {
        return;
    }
    static std::array<const char*, 8> s_logged{};
    for (const char*& seen : s_logged) {
        if (seen == what) {
            return;
        }
        if (seen == nullptr) {
            seen = what;
            RT_LOGF("eight-view", "table check: %s says %u, the race table says %u%c", what, before, table, 10);
            return;
        }
    }
}
// The table the results screens read: the live race's, or after the race scene's exit (the end-of-VS
// standings, the award scene) the last race's. Replaces the old swap of g_state (ResultsStateScope).
const RaceTable& RaceTableForResults() { return g_raceTable.active ? g_raceTable : g_lastRaceTable; }

// A screen past the native ones with a player on it (pads 5-8, or a CPU spectated as "player N"), not a
// TV screen; -1 for every other racer.
int32_t ExtraPlayerScreen(const RaceTable& t, uint32_t racer) {
    const EightViewScreenInfo* e = t.OfRacer(racer);
    // Screens 9-12 have no player colour or HUD slot yet (FlagsFor).
    return e != nullptr && e->spectatorIndex >= 0 && e->screen < kBankedScreens &&
                   (e->kind == EightViewScreenKind::kPadPlayer || e->kind == EightViewScreenKind::kSpectatedCpu)
               ? e->screen
               : -1;
}
// The racer on a TV screen (a CPU under the automatic camera).
bool TvRacer(const RaceTable& t, uint32_t racer) {
    const EightViewScreenInfo* e = t.OfRacer(racer);
    return e != nullptr && e->kind == EightViewScreenKind::kTv;
}
// Players 5-8 have HUDs (the old HudForSpectators): more than 4 screens, some past the native ones.
bool SpectatorHud(const RaceTable& t) { return t.active && t.screens > kNativeLocals && t.screens > t.nativeScreens; }

// The racer on a screen, from the table: what hudPlayerIds[screen] holds once the spectated racers
// have their screens, -1 for a screen 4-7 entry before that (it still holds the cup id then) and
// for screens past this race's count (6-screen races: entries 6-7 are cup id bytes). Without a
// live table (8-view off) the game's own value, which callers pass in, stands.
int32_t ScreenRacer(uint32_t screen, int32_t guest) {
    if (!g_raceTable.active) {
        return guest;
    }
    const EightViewScreenInfo* e = g_raceTable.At(screen);
    const bool waiting = screen >= g_raceTable.nativeScreens && !g_state.assigned;
    const int32_t table = e != nullptr && !waiting ? e->racer : -1;
    if (TableCheckOn() && table != guest) {
        static std::array<bool, kMaxScreens> s_logged{};
        if (screen < s_logged.size() && !s_logged[screen]) {
            s_logged[screen] = true;
            RT_LOGF("eight-view", "table check: screen %u racer: game memory %d, race table %d (spectators %s)%c", screen + 1,
                    guest, table, g_state.assigned ? "assigned" : "not assigned yet", 10);
        }
    }
    return table;
}
// The racer on screen N, the one question every hook asks: the race table while 8-view is live, else the
// game's own hudPlayerIds entry (screens 0-7 only: the game's array has no entry past that, doc 66).
int32_t ScreenRacerAt(uint32_t screen) {
    const mkw::RaceScenario race = Scenario();
    const int32_t guest = race.Valid() && screen < mkw::Settings::kHudPlayerIdsWithOverlap
                              ? static_cast<int32_t>(race.Settings().HudPlayerId(screen).Get())
                              : -1;
    return ScreenRacer(screen, guest);
}
} // namespace

bool EightViewScreenAt(uint32_t screen, EightViewScreenInfo& out) {
    const EightViewScreenInfo* e = RaceTableLive().At(screen);
    if (e == nullptr) {
        return false;
    }
    out = *e;
    return true;
}
int32_t EightViewRacerOnScreen(uint32_t screen) {
    const EightViewScreenInfo* e = RaceTableLive().At(screen);
    const bool waiting = screen >= RaceTableLive().nativeScreens && !g_state.assigned;
    return e != nullptr && !waiting ? e->racer : -1;
}
int32_t EightViewScreenOfRacer(uint32_t racer) {
    const EightViewScreenInfo* e = RaceTableLive().OfRacer(racer);
    return e != nullptr ? e->screen : -1;
}
bool EightViewScreenHas(uint32_t screen, uint16_t flag) { return RaceTableLive().Has(screen, flag); }
bool EightViewRacerHas(uint32_t racer, uint16_t flag) { return RaceTableLive().RacerHas(racer, flag); }
