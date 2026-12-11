// Part of eight_view_mode.cpp: TV director.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

namespace {
// ---- TV director (docs/8-player/22-tv-director-ideas.md, ideas 1-3) --------------------------
// Instead of a fixed 10 s rotation, the TV screen follows the most interesting racer: the closest
// fight for a position that has a human in it (following the kart behind, so the course camera
// usually shows both), with an airtime bonus so every human is shown regularly. Only the camera's
// racer index changes, as in the rotation; the game's automatic camera picks the shots.
// MKW_EIGHT_VIEW_TV_DIRECTOR=0 brings back the plain rotation.
constexpr uint32_t kTvMinShot = 240;      // 4 s: no cut sooner
constexpr uint32_t kTvMaxShot = 900;      // 15 s: then cut to the next-best racer
constexpr float kTvBattleGap = 0.03f;     // lap fraction; about 1 s on a 40 s lap
constexpr float kTvBattleWeight = 2.0f;   // a gap of 0 scores 2 (4 when both karts are humans')
constexpr float kTvAirtimeSteps = 2700.0f; // 45 s off screen = airtime bonus 1
constexpr float kTvAirtimeMax = 3.0f;

bool TvDirectorOn() {
    static const bool on = [] {
        const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_TV_DIRECTOR");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    return on;
}

struct TvShot {
    int32_t racer = -1;  // the kart the camera follows
    int32_t human = -1;  // the human shown (the racer, or the human it is fighting)
    int32_t rival = -1;  // the other kart of the fight, -1 for a solo shot
    float gap = 0.0f;
    float score = -1.0f;
    const char* story = nullptr; // caption title for this shot (an event or a storyline), nullptr: by kind
    uint8_t tier = 0;            // what may interrupt it (see the arbitration in DirectTvCamera)
    uint32_t until = 0;          // a moment's end (g_tvRaceStep); after it the shot counts as a story shot
};

int32_t g_tvCaptionRival = -1;                    // the fight partner of the director's last cut
const char* g_tvTitleHint = nullptr;              // the caption title of the director's last cut, if any
int32_t g_tvTitleHintRacer = -1;                  // ...for this racer's shot
// Cut on action and storylines (docs/8-player/22, "the next round"): positions last step, positions once a
// second for the last 20 s, and the times two humans swapped places.
constexpr uint32_t kStorySample = 60;
constexpr uint32_t kStorySamples = 20;
constexpr uint32_t kEventsFrom = 600;      // positions churn in the first 10 s: no events before
constexpr uint32_t kEventMinShot = 120;    // a new leader or a pass between humans cuts after 2 s of shot
constexpr uint32_t kEventMinShotCpu = 240; // any other overtake waits for the normal 4 s (packs swap constantly)
constexpr uint32_t kDuelWindow = 1800;     // DUEL: two humans swapped places twice in 30 s
constexpr uint32_t kComebackPlaces = 3;    // COMEBACK: a human up 3 places in 20 s
constexpr float kRunawayGap = 0.12f;       // RUNAWAY: a human leader 0.12 lap clear (about 5 s)
std::array<uint8_t, kPlayerCount> g_tvPrevPosition{};
std::array<std::array<uint8_t, kStorySamples>, kPlayerCount> g_tvPosHistory{};
uint32_t g_tvHistoryCount = 0;
struct TvSwap {
    int32_t a, b;
    uint32_t step;
};
std::vector<TvSwap> g_tvSwaps;
// The race event log: every event the director sees (not only the ones it cuts to), for the story card at the
// finish and, later, replays and the highlight reel (docs/8-player/23).
struct TvEvent {
    uint32_t step;
    uint32_t type;
    int32_t a, b;
};
std::vector<TvEvent> g_tvEvents;
std::array<uint8_t, kPlayerCount> g_tvWorstPos{}; // each racer's worst place after the first 10 s
int32_t g_tvLastLeader = -1;
// BLUE SHELL: Item::Manager (PAL 0x809C3618) keeps one ObjHolder per item object kind (15 at +72, 36 bytes
// each: +4 the objects, +20 how many are out); holder 5 is the blue shell (one pooled object; checked with
// MKW_EXP_GIVE=7, Dec 2, 2026). While one flies the TV follows the kart nearest to it, so the shot hops up
// the field with the shell to the leader; after it is gone the leader is held for the hit.
constexpr uint32_t kBlueShellHop = 45;     // re-pick the kart nearest the shell at most every 0.75 s
constexpr uint32_t kBlueShellAfter = 150;  // hold on the leader 2.5 s after the shell is gone
constexpr uint32_t kBlueShellLinger = 30;  // the flying shell's shot ends this long after its last step (renewed each step)
bool g_blueShellOn = false;
int32_t g_blueShellFollow = -1;
uint32_t g_blueShellPicked = 0;
uint32_t g_blueShellAfterUntil = 0;
int32_t g_blueShellTarget = -1; // the racer the shell itself is after (its last valid answer), -1 not known
int32_t g_blueShellVictim = -1; // the racer the aftermath shows: that target, else the leader when the shell went
// THE PACK: a wide look at the biggest group (the middle kart of it, so the course cameras frame several
// karts), when nothing better is on, about every 25 s.
constexpr float kPackGap = 0.02f;          // a gap wider than this (lap fraction) splits groups
constexpr uint32_t kPackMinKarts = 4;
constexpr uint32_t kPackEvery = 1500;
uint32_t g_tvLastPack = 0;
// Acts (docs/8-player/23, principle 3): 1 = the leader's first lap (wide, settled), 2 = the middle, 3 = the
// leader's final lap (only fights that change the humans' order; a FINAL LAP cut to the leader when it
// starts), and the closing stretch of act 3 (the leader 85% round the last lap: hold, cut only for a new
// leader).
uint32_t g_tvAct = 0;
constexpr uint32_t kAct1MinShot = 300;     // 5 s
constexpr uint32_t kAct1PackEvery = 600;   // a pack shot every 10 s in lap 1
constexpr float kAct1PackScore = 3.0f;
constexpr uint32_t kClosingMinShot = 900;  // 15 s: in the closing stretch nothing but a new leader cuts
constexpr float kClosingFrom = 0.85f;      // lap fraction of the final lap
// Threats (docs/8-player/23, principle 2: show the audience the danger first): a fight where the kart behind
// holds something that will hit the kart ahead scores higher, and its caption title is the weapon. Held
// items: Item::Manager (PAL 0x809C3618) +0x14 Item::Player per racer, 0x248 bytes each; +0x88 the inventory
// (+4 item, +8 count; the MKW_EXP_GIVE test switch). Item ids: 1 red shell, 17 triple red shells, 9 star,
// 11 Mega Mushroom, 15 Bullet Bill.
constexpr float kThreatBonus = 1.5f;
const char* ThreatTitle(uint32_t item) {
    switch (item) {
    case 1:
    case 17:
        return "RED SHELL";
    case 9:
        return "STAR";
    case 11:
        return "MEGA";
    case 15:
        return "BULLET";
    default:
        return nullptr;
    }
}
uint32_t g_tvRaceStep = 0;                        // steps since the race stage began
// Instant replays are re-simulated from recorded inputs (docs/8-player/29), not kept as video: the video-buffer
// replay (MKW_EIGHT_VIEW_TV_REPLAY) was removed on Dec 3, 2026.
void RecordTvEvent(uint32_t type, int32_t a, int32_t b) {
    if (g_tvEvents.size() < 2000) {
        g_tvEvents.push_back({g_tvRaceStep, type, a, b});
    }
}
uint32_t g_tvShotStart = 0;                       // g_tvRaceStep when the current shot began
TvShot g_tvShot;
// The arbitration (user, Dec 3: decide which points of interest win over each other; stick to a choice, but be
// open to changing it). Tiers: 3 must-show (blue shell, new leader, final lap), 2 moment (item uses, passes with
// a human), 1 story (fights, storylines, threats, the pack), 0 filler (airtime, fallback).
constexpr uint8_t kTierFiller = 0, kTierStory = 1, kTierMoment = 2, kTierMust = 3;
constexpr uint32_t kMomentHold = 240;       // a pass is a moment for 4 s, then an ordinary shot
constexpr float kCommitStart = 2.0f;        // the margin a challenger needs at the min shot...
constexpr float kCommitEnd = 0.25f;         // ...falling to this at the max shot
constexpr float kMomentOverride = 1.5f;     // a moment interrupts another moment only at 1.5x its score...
constexpr uint32_t kMomentOverrideAge = 180; // ...and after 3 s of it
constexpr uint32_t kReturnCooldown = 360;   // 6 s before a story/filler shot may go back to the racer just left
int32_t g_tvLeftRacer = -1;
uint32_t g_tvLeftAt = 0;
bool g_tvFinalLapPending = false;
// RED SHELL (user playtest, Dec 3: "the camera's insistence on switching for red shells when often they get eaten
// by the map"): no cut on the throw; a flying red shell is tracked, and the cut comes when it is about to hit.
struct TvRedShell {
    uint32_t object = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float dist = 0.0f;     // to the nearest racing kart, last step
    int32_t target = -1;   // that kart
    uint32_t seen = 0;     // g_tvRaceStep last seen
    bool fired = false;    // the cut for this shell happened
    uint32_t closingSteps = 0; // steps in a row the shell got nearer the same kart
    float approachFrom = 0.0f; // the distance when that run began
};
std::vector<TvRedShell> g_tvRedShells;
constexpr uint32_t kRedShellImpactSteps = 60; // cut when the shell will reach its kart within 1 s
// A real approach, not the wobble of triple shells circling their owner (always the nearest kart): getting nearer
// to the same kart for 10 steps in a row, by at least 500 units (first test, Dec 3: circling shells fired cuts
// 2 s into the race).
constexpr uint32_t kRedShellMinClosingSteps = 10;
constexpr float kRedShellMinApproach = 500.0f;
// Real racing (user playtest, Dec 3: idle players and players messing around read as packs and fights): a kart is
// active when its progress over the last 3 s is at least half the field's median.
constexpr float kActiveShare = 0.5f;
// Item moments (user playtest, Dec 3: "which items should be interesting enough for the camera to switch to"):
// a racer using a big item is a cut, and the shot is held while the item lasts. Use = the inventory count going
// down (Item::Player +0x88: +4 item, +8 count). Item ids: 1 red shell, 6 Bob-omb, 8 Lightning, 9 Star,
// 11 Mega Mushroom, 12 Blooper, 13 POW, 15 Bullet Bill, 17 triple red shells. Lightning takes everyone else's
// items, so counts that drop right after one are not uses.
struct TvItemMoment {
    int32_t racer = -1;  // the kart to follow
    int32_t rival = -1;
    const char* title = nullptr;
    float score = 0.0f;
    uint32_t until = 0;  // g_tvRaceStep the moment ends
};
TvItemMoment g_tvItem;
std::array<uint32_t, kPlayerCount> g_tvItemId{};
std::array<uint32_t, kPlayerCount> g_tvItemCount{};
uint32_t g_tvLightningAt = 0;
constexpr uint32_t kLightningEcho = 90; // 1.5 s of item losses after a Lightning are not uses
// Robustness (user playtest, Dec 3: the TV sat on one bumped human for minutes): a racer that has not moved
// for 3 s scores less, the max shot always applies (longer in the closing stretch), and when no human shot is
// left there is a fallback ladder: any fight still racing (CPUs too), the best-placed racing kart, any kart.
std::array<std::array<float, 4>, kPlayerCount> g_tvCompHistory{}; // completion once a second, last 4 s
uint32_t g_tvCompCount = 0;
constexpr float kStillLaps = 0.004f;        // less than this in 3 s: not moving (about 0.15 s of normal racing)
constexpr float kStillPenalty = 1.0f;
constexpr uint32_t kClosingMaxShot = 1800;  // 30 s: even the closing stretch cuts away from a held shot
std::array<uint32_t, kPlayerCount> g_tvLastSeen{}; // g_tvRaceStep when each human was last shown

// The first TV screen shows the director's racer. Any further TV screen (10 players on 12 screens: 2) shows the
// best-placed racers the first one isn't showing, in place order, so two TV cells never show the same shot.
void WriteTvRacer(uint32_t cameras, uint32_t racer) {
    (void)cameras; // the TV screens' cameras, from the RaceCameraMgr
    const mkw::RaceCameraMgr mgr = mkw::RaceCameraMgr::Get();
    if (g_tvFirst >= g_state.screens || racer >= kPlayerCount) {
        return;
    }
    if (const mkw::RaceCamera camera = mgr.Camera(g_tvFirst)) {
        camera.Racer().Set(static_cast<int8_t>(racer));
    }
    if (g_tvFirst + 1 >= g_state.screens) {
        return;
    }
    const mkw::Raceinfo raceinfo = mkw::Raceinfo::Get();
    std::array<std::pair<uint32_t, uint32_t>, kPlayerCount> byPlace{}; // (place, racer)
    uint32_t n = 0;
    for (uint32_t r = 0; r < kPlayerCount && raceinfo.PlayersArray() != 0; ++r) {
        const mkw::RaceinfoPlayer info = raceinfo.Player(r);
        if (r != racer && info.Valid()) {
            byPlace[n++] = {info.Position().Get(), r};
        }
    }
    std::sort(byPlace.begin(), byPlace.begin() + n);
    uint32_t next = 0;
    for (uint32_t screen = g_tvFirst + 1; screen < g_state.screens && next < n; ++screen, ++next) {
        if (const mkw::RaceCamera camera = mgr.Camera(screen)) {
            camera.Racer().Set(static_cast<int8_t>(byPlace[next].second));
        }
    }
}

// Picks the shot for this step and cuts to it when the shot rules allow. Returns false while the
// race stage hasn't begun (the caller then keeps player 1 on screen, as the rotation does).
// A Vec3 at a guest address (an object's live position).
std::array<float, 3> ReadVec3(uint32_t address) {
    if (!mkw::IsGuestPointer(address)) {
        return {0.0f, 0.0f, 0.0f};
    }
    return {Memory::ReadFloat32(address), Memory::ReadFloat32(address + 4), Memory::ReadFloat32(address + 8)};
}

// The racing kart nearest to a point (karts are the first 12 ClipInfos); -1 when none. dist: its distance.
int32_t NearestRacingKart(const std::array<float, 3>& at, const std::array<bool, kPlayerCount>& racing, float& dist) {
    float best = 1e30f;
    int32_t nearest = -1;
    for (uint32_t r = 0; r < kPlayerCount; ++r) {
        const uint32_t kart = racing[r] ? mkw::ClipInfo(g_clipPool + r * mkw::ClipInfo::kSize).PositionPointer() : 0;
        if (kart == 0) {
            continue;
        }
        const std::array<float, 3> k = ReadVec3(kart);
        const float dx = k[0] - at[0], dy = k[1] - at[1], dz = k[2] - at[2];
        const float d = dx * dx + dy * dy + dz * dz;
        if (d < best) {
            best = d;
            nearest = static_cast<int32_t>(r);
        }
    }
    dist = nearest >= 0 ? std::sqrt(best) : 0.0f;
    return nearest;
}

bool DirectTvCamera(uint32_t scenario, uint32_t cameras, uint32_t players) {
    const mkw::Raceinfo raceinfo = mkw::Raceinfo::Get();
    const uint32_t stage = raceinfo ? raceinfo.RaceStage().Get() : 0;
    if (stage != mkw::Raceinfo::kStageRace || raceinfo.PlayersArray() == 0) {
        return stage > mkw::Raceinfo::kStageRace; // after the race: leave the last shot alone
    }
    const uint32_t step = g_tvRaceStep++;
    const mkw::Settings settings = mkw::RaceScenario(scenario).Settings();
    const mkw::item::Manager items = mkw::item::Manager::Get();

    std::array<bool, kPlayerCount> human{};
    for (uint32_t i = 0; i < players; ++i) {
        const uint8_t racer = static_cast<uint8_t>(ScreenRacerAt(i));
        if (racer < kPlayerCount) {
            human[racer] = true;
        }
    }
    std::array<float, kPlayerCount> completion{};
    std::array<bool, kPlayerCount> racing{};
    std::array<int32_t, kPlayerCount + 1> atPosition;
    atPosition.fill(-1);
    for (uint32_t r = 0; r < kPlayerCount; ++r) {
        const mkw::RaceinfoPlayer info = raceinfo.Player(r);
        if (!info) {
            continue;
        }
        const uint8_t position = info.Position().Get();
        if (position == 0 || position > kPlayerCount || atPosition[position] >= 0) {
            continue;
        }
        atPosition[position] = static_cast<int32_t>(r);
        completion[r] = info.Completion().Get();
        racing[r] = !info.Finished() && std::isfinite(completion[r]);
    }
    // The human(s) of the current shot count as seen.
    for (const int32_t r : {g_tvShot.racer, g_tvShot.rival}) {
        if (r >= 0 && human[r]) {
            g_tvLastSeen[r] = step;
        }
    }
    const auto airtime = [&](int32_t r) {
        if (r < 0 || !human[r]) {
            return 0.0f;
        }
        return std::min(static_cast<float>(step - g_tvLastSeen[r]) / kTvAirtimeSteps, kTvAirtimeMax);
    };

    // The act, from the leader's race completion (lap + fraction, 1.x on the first lap) and the lap count
    // (settings.lapCount, racedata scenario +0xB48 +0x25 [I]; 0 when unknown: always act 2).
    const uint8_t lapCount = settings.LapCount().Get();
    const float leadCompletion = atPosition[1] >= 0 ? completion[atPosition[1]] : 0.0f;
    const uint32_t act = lapCount == 0 || lapCount > 9 ? 2u
                         : leadCompletion < 2.0f       ? 1u
                         : leadCompletion >= lapCount  ? 3u
                                                       : 2u;
    // The closing stretch: the leader's last 15% of the race, until the leader crosses the line (then the race
    // goes on for the others with the normal rules; it used to stay "closing" for good).
    const bool closing = act == 3 && atPosition[1] >= 0 && racing[atPosition[1]] && leadCompletion >= lapCount + kClosingFrom;
    std::array<const char*, kPlayerCount> threat{};
    for (uint32_t r = 0; items && r < kPlayerCount; ++r) {
        const mkw::item::Player player = items.PlayerFor(r);
        if (player && player.ItemCount().Get() > 0) {
            threat[r] = ThreatTitle(player.ItemId().Get());
        }
    }
    // Movement: progress over the last 3 s (sampled once a second).
    if (step % 60 == 0) {
        for (uint32_t r = 0; r < kPlayerCount; ++r) {
            g_tvCompHistory[r][g_tvCompCount % 4] = completion[r];
        }
        ++g_tvCompCount;
    }
    std::array<bool, kPlayerCount> still{};
    std::array<bool, kPlayerCount> active = racing; // until there are 3 s of history
    if (g_tvCompCount >= 4) {
        std::array<float, kPlayerCount> moved{};
        std::vector<float> field;
        for (uint32_t r = 0; r < kPlayerCount; ++r) {
            const float then = g_tvCompHistory[r][g_tvCompCount % 4]; // the oldest of the four samples
            moved[r] = completion[r] - then;
            still[r] = racing[r] && moved[r] < kStillLaps;
            if (racing[r]) {
                field.push_back(moved[r]);
            }
        }
        float median = 0.0f;
        if (!field.empty()) {
            std::nth_element(field.begin(), field.begin() + field.size() / 2, field.end());
            median = field[field.size() / 2];
        }
        const float threshold = std::max(kStillLaps, median * kActiveShare);
        for (uint32_t r = 0; r < kPlayerCount; ++r) {
            active[r] = racing[r] && moved[r] >= threshold;
        }
    }
    // Item uses.
    {
        int32_t topHuman = -1;
        for (uint32_t p = 1; p <= kPlayerCount; ++p) {
            const int32_t r = atPosition[p];
            if (r >= 0 && human[r] && racing[r]) {
                topHuman = r;
                break;
            }
        }
        for (uint32_t r = 0; items && r < kPlayerCount; ++r) {
            const mkw::item::Player player = items.PlayerFor(r);
            if (!player) {
                continue;
            }
            const uint32_t id = player.ItemId().Get(), count = player.ItemCount().Get();
            const uint32_t wasId = g_tvItemId[r], wasCount = g_tvItemCount[r];
            g_tvItemId[r] = id;
            g_tvItemCount[r] = count;
            if (!racing[r] || wasCount == 0 || count >= wasCount || step < 60) {
                continue;
            }
            if (wasId != mkw::item::kLightning && step - g_tvLightningAt < kLightningEcho) {
                continue; // lost to a Lightning, not used
            }
            const int32_t me = static_cast<int32_t>(r);
            uint32_t place = 0;
            for (uint32_t q = 1; q <= kPlayerCount; ++q) {
                place = atPosition[q] == static_cast<int32_t>(r) ? q : place;
            }
            const int32_t ahead = place > 1 ? atPosition[place - 1] : -1;
            const bool humanNear = human[r] || (ahead >= 0 && human[ahead]);
            TvItemMoment m;
            // Not cut to: Blooper and POW (little to see; user playtest, Dec 3), and the red shell's throw (it is cut
            // to when it is about to hit, below).
            switch (wasId) {
            case mkw::item::kBulletBill: // ride along as it carves through the field
                m = {me, -1, "BULLET", human[r] ? 6.0f : 3.5f, step + 420};
                break;
            case mkw::item::kMegaMushroom:
                m = {me, -1, "MEGA", human[r] ? 5.5f : 3.5f, step + 480};
                break;
            case mkw::item::kStar:
                m = {me, -1, "STAR", human[r] ? 5.0f : 3.0f, step + 420};
                break;
            case mkw::item::kLightning: // the user if human, else the best-placed human (shrunk)
                g_tvLightningAt = step;
                m = {human[r] ? me : topHuman, -1, "LIGHTNING", 5.0f, step + 240};
                break;
            case mkw::item::kBobOmb:
                if (humanNear) {
                    m = {me, ahead, "BOB-OMB", 2.5f, step + 150};
                }
                break;
            default:
                break;
            }
            if (m.racer >= 0 && (step >= g_tvItem.until || m.score > g_tvItem.score)) {
                g_tvItem = m;
                RecordTvEvent(kTvItem, me, static_cast<int32_t>(wasId));
            }
        }
    }
    const bool finalLapStarts = act == 3 && g_tvAct == 2;
    if (finalLapStarts) {
        g_tvFinalLapPending = true; // cut once the current shot is 1 s old (not 0.3 s after another cut)
    }
    if (act != g_tvAct) {
        RT_LOGF("eight-view", "TV director (%.1f s): act %u%c", step / 60.0f, act, 10);
        g_tvAct = act;
    }

    // Events: an overtake is a kart up a place with the kart it passed right behind it (the two swapped);
    // NEW LEADER when it is for first. Only with a human in it.
    std::array<uint8_t, kPlayerCount> pos{};
    for (uint32_t p = 1; p <= kPlayerCount; ++p) {
        if (atPosition[p] >= 0) {
            pos[atPosition[p]] = static_cast<uint8_t>(p);
        }
    }
    int32_t eventRacer = -1, eventRival = -1;
    const char* eventTitle = nullptr;
    for (uint32_t r = 0; r < kPlayerCount; ++r) {
        const uint8_t was = g_tvPrevPosition[r], now = pos[r];
        if (step < kEventsFrom || !racing[r] || was == 0 || now == 0 || now >= was || now >= kPlayerCount) {
            continue;
        }
        const int32_t passed = atPosition[now + 1];
        if (passed < 0 || g_tvPrevPosition[passed] != now || (!human[r] && !human[passed])) {
            continue;
        }
        const bool lead = now == 1;
        RecordTvEvent(kTvPass, static_cast<int32_t>(r), passed);
        if (human[r] && human[passed]) {
            g_tvSwaps.push_back({std::min(static_cast<int32_t>(r), passed), std::max(static_cast<int32_t>(r), passed), step});
        }
        if (eventTitle == nullptr || lead) {
            eventRacer = static_cast<int32_t>(r);
            eventRival = passed;
            eventTitle = lead ? "NEW LEADER" : "OVERTAKE";
        }
    }
    g_tvPrevPosition = pos;
    // Lead changes (any racer), and each racer's worst place, after the first 10 s.
    if (step >= kEventsFrom) {
        if (atPosition[1] >= 0 && g_tvLastLeader >= 0 && atPosition[1] != g_tvLastLeader) {
            RecordTvEvent(kTvLeadChange, atPosition[1], g_tvLastLeader);
        }
        for (uint32_t r = 0; r < kPlayerCount; ++r) {
            g_tvWorstPos[r] = std::max(g_tvWorstPos[r], pos[r]);
        }
    }
    g_tvLastLeader = atPosition[1];
    if (step % kStorySample == 0) {
        for (uint32_t r = 0; r < kPlayerCount; ++r) {
            g_tvPosHistory[r][g_tvHistoryCount % kStorySamples] = pos[r];
        }
        ++g_tvHistoryCount;
    }
    while (!g_tvSwaps.empty() && step - g_tvSwaps.front().step > kDuelWindow) {
        g_tvSwaps.erase(g_tvSwaps.begin());
    }
    // Storylines: they raise a shot's score while they last and name its caption.
    const auto comeback = [&](int32_t r) {
        if (r < 0 || !human[r] || g_tvHistoryCount < kStorySamples / 2 || pos[r] == 0) {
            return false;
        }
        const uint8_t then = g_tvPosHistory[r][g_tvHistoryCount >= kStorySamples ? g_tvHistoryCount % kStorySamples : 0];
        return then != 0 && then >= pos[r] + kComebackPlaces;
    };
    const auto duel = [&](int32_t a, int32_t b) {
        if (a < 0 || b < 0 || !human[a] || !human[b]) {
            return false;
        }
        uint32_t n = 0;
        for (const TvSwap& sw : g_tvSwaps) {
            n += sw.a == std::min(a, b) && sw.b == std::max(a, b) ? 1u : 0u;
        }
        return n >= 2;
    };
    const int32_t leader = atPosition[1], second = atPosition[2];
    const bool runaway = leader >= 0 && second >= 0 && human[leader] && racing[leader] &&
                         completion[leader] - completion[second] > kRunawayGap;

    // Candidates: every fight (kart behind within kTvBattleGap of the kart ahead, a human in it),
    // and every human alone. Best overall, best excluding the current racer, and the current racer's.
    TvShot best, other, current;
    const auto consider = [&](const TvShot& shot) {
        if (shot.score > best.score) {
            best = shot;
        }
        if (shot.racer != g_tvShot.racer && shot.score > other.score) {
            other = shot;
        }
        if (shot.racer == g_tvShot.racer && shot.score > current.score) {
            current = shot;
        }
    };
    for (uint32_t p = 2; p <= kPlayerCount; ++p) {
        const int32_t behind = atPosition[p], ahead = atPosition[p - 1];
        // A fight needs both karts actually racing: idle or wandering players near each other are not one.
        if (behind < 0 || ahead < 0 || !active[behind] || !active[ahead] || (!human[behind] && !human[ahead])) {
            continue;
        }
        const float gap = completion[ahead] - completion[behind];
        if (gap < 0.0f || gap >= kTvBattleGap) {
            continue;
        }
        float battle = (1.0f - gap / kTvBattleGap) * kTvBattleWeight * (human[behind] && human[ahead] ? 2.0f : 1.0f);
        if (act == 3) {
            battle *= human[behind] && human[ahead] ? 1.5f : 0.6f; // the final lap: the humans' order
        }
        if (still[behind] && still[ahead]) {
            battle *= 0.3f; // two parked karts are not a fight
        }
        TvShot shot{behind, human[behind] ? behind : ahead, ahead, gap, battle + std::max(airtime(behind), airtime(ahead))};
        shot.tier = kTierStory;
        if (threat[behind] != nullptr) {
            shot.score += kThreatBonus;
            shot.story = threat[behind];
        }
        if (duel(behind, ahead)) {
            shot.score += 2.0f;
            shot.story = "DUEL";
        } else if (comeback(behind)) {
            shot.score += 1.5f;
            shot.story = "COMEBACK";
        }
        consider(shot);
    }
    for (uint32_t r = 0; r < kPlayerCount; ++r) {
        if (human[r] && racing[r]) {
            TvShot shot{static_cast<int32_t>(r), static_cast<int32_t>(r), -1, 0.0f,
                        airtime(static_cast<int32_t>(r)) - (!active[r] ? kStillPenalty : 0.0f)};
            if (comeback(static_cast<int32_t>(r))) {
                shot.score += 1.5f;
                shot.story = "COMEBACK";
            } else if (runaway && act != 3 && static_cast<int32_t>(r) == leader) {
                shot.score += 0.8f;
                shot.story = "RUNAWAY";
            }
            shot.tier = shot.story != nullptr ? kTierStory : kTierFiller;
            consider(shot);
        }
    }

    const uint32_t age = step - g_tvShotStart;
    // The blue shell: the kart nearest to it (ClipInfo +0 points at an object's live position; karts are
    // the first 12 ClipInfos, the shell's own is at +164 of its object, its position also at +0x44).
    TvShot shellShot;
    {
        const mkw::item::ObjHolder holder = items ? items.Holder(mkw::item::kHolderBlueShell) : mkw::item::ObjHolder();
        const bool flying = holder && holder.OutCount().Get() > 0;
        const int32_t leaderNow = atPosition[1];
        if (flying) {
            const mkw::item::Object obj = holder.Get(0);
            const uint32_t shellPos = obj ? obj.PositionAddress() : 0;
            // The shell's own target, not "whoever leads": the leader can change while it flies, and a shell that
            // has not picked yet has none. The last valid answer is kept for the aftermath.
            const int32_t shellTarget = obj ? obj.ShellTarget(true) : -1;
            if (!g_blueShellOn) {
                g_blueShellTarget = -1;
            }
            if (shellTarget >= 0 && shellTarget != g_blueShellTarget) {
                g_blueShellTarget = shellTarget;
                RT_LOGF("eight-view", "TV director (%.1f s): BLUE SHELL is after racer %d (leader: racer %d)%c", step / 60.0f,
                        shellTarget + 1, leaderNow + 1, 10);
            }
            if (!g_blueShellOn) {
                g_blueShellOn = true;
                g_blueShellFollow = -1;
                RT_LOGF("eight-view", "TV director (%.1f s): BLUE SHELL out%c", step / 60.0f, 10);
                RecordTvEvent(kTvBlueShell, -1, -1);
            }
            if (shellPos != 0 && g_clipPool != 0 && (g_blueShellFollow < 0 || step - g_blueShellPicked >= kBlueShellHop)) {
                float bestDist = 0.0f;
                const int32_t nearest = NearestRacingKart(ReadVec3(shellPos), racing, bestDist);
                if (nearest >= 0) {
                    g_blueShellFollow = nearest;
                    g_blueShellPicked = step;
                }
            }
            if (g_blueShellFollow >= 0) {
                const int32_t after = g_blueShellTarget >= 0 ? g_blueShellTarget : leaderNow;
                shellShot = {g_blueShellFollow, g_blueShellFollow, after != g_blueShellFollow ? after : -1, 0.0f, 100.0f,
                             "BLUE SHELL", kTierMust, step + kBlueShellLinger};
            }
        } else if (g_blueShellOn) {
            g_blueShellOn = false;
            g_blueShellAfterUntil = step + kBlueShellAfter;
            g_blueShellVictim = g_blueShellTarget >= 0 ? g_blueShellTarget : leaderNow;
            RT_LOGF("eight-view", "TV director (%.1f s): BLUE SHELL gone: showing racer %d (%s; leader: racer %d)%c", step / 60.0f,
                    g_blueShellVictim + 1, g_blueShellTarget >= 0 ? "its target" : "no target read", leaderNow + 1, 10);
            RecordTvEvent(kTvBlueShellHit, g_blueShellVictim, -1);
        }
        if (!flying && step < g_blueShellAfterUntil && g_blueShellVictim >= 0 && g_blueShellVictim < static_cast<int32_t>(kPlayerCount) &&
            racing[g_blueShellVictim]) {
            shellShot = {g_blueShellVictim, g_blueShellVictim, -1, 0.0f, 100.0f, "BLUE SHELL", kTierMust, g_blueShellAfterUntil};
        }
    }
    // RED SHELL: a flying red shell closing on its target, under 1 s from it, with a human in it (the target, or a
    // human just ahead of or behind the target). The target is the shell's own (Object::ShellTarget); a shell with
    // none (thrown backwards, or not homing yet) falls back to the nearest racing kart, as before. A shell the
    // course eats never gets that close.
    if (items && g_clipPool != 0) {
        const mkw::item::ObjHolder holder = items.Holder(mkw::item::kHolderRedShell);
        const uint32_t count = std::min<uint32_t>(holder ? holder.Count().Get() : 0, 64);
        for (uint32_t i = 0; i < count; ++i) {
            const mkw::item::Object obj = holder.Get(i);
            if (!obj) {
                continue;
            }
            const std::array<float, 3> at = ReadVec3(obj.PositionAddress());
            TvRedShell* track = nullptr;
            for (TvRedShell& t : g_tvRedShells) {
                track = t.object == obj.Address() ? &t : track;
            }
            if (track == nullptr) {
                g_tvRedShells.push_back({obj.Address(), at[0], at[1], at[2], 0.0f, -1, 0, false, 0, 0.0f});
                track = &g_tvRedShells.back();
            }
            const float mx = at[0] - track->x, my = at[1] - track->y, mz = at[2] - track->z;
            const bool moving = mx * mx + my * my + mz * mz > 1.0f; // pooled shells don't move
            float dist = 0.0f;
            int32_t target = moving ? NearestRacingKart(at, racing, dist) : -1;
            const int32_t own = moving ? obj.ShellTarget(false) : -1;
            if (own >= 0 && own != target && own < static_cast<int32_t>(kPlayerCount) && racing[own]) {
                const uint32_t kart = mkw::ClipInfo(g_clipPool + static_cast<uint32_t>(own) * mkw::ClipInfo::kSize).PositionPointer();
                if (kart != 0) {
                    const std::array<float, 3> k = ReadVec3(kart);
                    const float dx = k[0] - at[0], dy = k[1] - at[1], dz = k[2] - at[2];
                    dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                    target = own;
                }
            }
            const bool nearer = moving && target >= 0 && target == track->target && track->seen + 1 == step && dist < track->dist;
            if (!nearer) {
                track->closingSteps = 0;
                track->approachFrom = dist;
            } else {
                ++track->closingSteps;
            }
            if (nearer && !track->fired && track->closingSteps >= kRedShellMinClosingSteps &&
                track->approachFrom - dist >= kRedShellMinApproach) {
                const float closing = track->dist - dist;
                uint32_t place = 0;
                for (uint32_t q = 1; q <= kPlayerCount; ++q) {
                    place = atPosition[q] == target ? q : place;
                }
                const bool humanInIt = human[target] || (place > 1 && atPosition[place - 1] >= 0 && human[atPosition[place - 1]]) ||
                                       (place >= 1 && place < kPlayerCount && atPosition[place + 1] >= 0 && human[atPosition[place + 1]]);
                if (humanInIt && dist / closing <= static_cast<float>(kRedShellImpactSteps)) {
                    track->fired = true;
                    RT_LOGF("eight-view", "TV director (%.1f s): red shell closing on racer %d (%s): %.0f units away, %.0f a step, %u steps from %.0f%c",
                            step / 60.0f, target + 1, own == target ? "its target" : own >= 0 ? "nearest; target not racing" : "nearest; no target",
                            dist, closing, track->closingSteps, track->approachFrom, 10);
                    const TvItemMoment m{target, -1, "RED SHELL", human[target] ? 5.0f : 4.0f, step + 150};
                    if (step >= g_tvItem.until || m.score > g_tvItem.score) {
                        g_tvItem = m;
                        RecordTvEvent(kTvItem, target, static_cast<int32_t>(mkw::item::kRedShell));
                    }
                }
            }
            track->x = at[0];
            track->y = at[1];
            track->z = at[2];
            track->dist = dist;
            track->target = target;
            track->seen = step;
            if (!moving) {
                track->fired = false; // back in the pool: the next throw is a new shell
            }
        }
    }
    // THE PACK: the middle kart of the biggest group (groups split where the gap is wider than kPackGap).
    TvShot packShot;
    {
        uint32_t bestSize = 0, bestFrom = 0, from = 1;
        for (uint32_t p = 2; p <= kPlayerCount + 1; ++p) {
            const bool split = p > kPlayerCount || atPosition[p] < 0 || atPosition[p - 1] < 0 || !active[atPosition[p]] ||
                               !active[atPosition[p - 1]] || completion[atPosition[p - 1]] - completion[atPosition[p]] > kPackGap;
            if (split) {
                if (p - from > bestSize) {
                    bestSize = p - from;
                    bestFrom = from;
                }
                from = p;
            }
        }
        const uint32_t packEvery = act == 1 ? kAct1PackEvery : kPackEvery;
        if (act != 3 && bestSize >= kPackMinKarts && step - g_tvLastPack >= packEvery) {
            const int32_t middle = atPosition[bestFrom + bestSize / 2];
            if (middle >= 0) {
                packShot = {middle, -1, -1, 0.0f, act == 1 ? kAct1PackScore : 2.5f, "THE PACK", kTierStory};
            }
        }
    }

    // The fallback ladder, used only when no other shot exists at the max shot: the closest fight still racing
    // (any karts), else the best-placed racing kart, else the best-placed kart at all (the winner, after the finish).
    TvShot fallback;
    {
        for (uint32_t p = 2; p <= kPlayerCount; ++p) {
            const int32_t behind = atPosition[p], ahead = atPosition[p - 1];
            if (behind < 0 || ahead < 0 || !racing[behind] || !racing[ahead] || behind == g_tvShot.racer) {
                continue;
            }
            const float gap = completion[ahead] - completion[behind];
            const float score = 0.3f - std::max(gap, 0.0f) - (still[behind] ? 0.2f : 0.0f);
            if (gap >= 0.0f && score > fallback.score) {
                fallback = {behind, -1, ahead, gap, score, nullptr};
            }
        }
        for (uint32_t p = 1; fallback.racer < 0 && p <= kPlayerCount; ++p) {
            const int32_t r = atPosition[p];
            if (r >= 0 && r != g_tvShot.racer && racing[r]) {
                fallback = {r, -1, -1, 0.0f, 0.1f, nullptr};
            }
        }
        for (uint32_t pass = 0; pass < 2 && fallback.racer < 0; ++pass) {
            for (uint32_t p = 1; fallback.racer < 0 && p <= kPlayerCount; ++p) {
                const int32_t r = atPosition[p];
                if (r >= 0 && r != g_tvShot.racer && (pass == 1 || r != g_tvLeftRacer)) {
                    fallback = {r, -1, -1, 0.0f, 0.05f, nullptr};
                }
            }
        }
    }
    // The item moment, while it lasts.
    TvShot itemShot;
    if (g_tvItem.racer >= 0 && step < g_tvItem.until && g_tvItem.racer < static_cast<int32_t>(kPlayerCount)) {
        itemShot = {g_tvItem.racer, human[g_tvItem.racer] ? g_tvItem.racer : g_tvItem.rival, g_tvItem.rival, 0.0f,
                    g_tvItem.score, g_tvItem.title, kTierMoment, g_tvItem.until};
    }
    const uint32_t maxShot = closing ? kClosingMaxShot : kTvMaxShot;
    const uint32_t minShot = act == 1 ? kAct1MinShot : closing ? kClosingMinShot : kTvMinShot;
    if (packShot.racer >= 0 && packShot.score > best.score) {
        best = packShot;
    }

    // The pass of this step, as a candidate.
    if (eventRacer >= 0 && std::strcmp(eventTitle, "OVERTAKE") == 0 && duel(eventRacer, eventRival)) {
        eventTitle = "DUEL"; // a pass between two humans who keep trading places is their duel
    }
    // The two karts on screen swapped: no cut (the shot already shows it), just the caption's word.
    const bool sameFight = eventRacer >= 0 && eventRacer == g_tvShot.rival && eventRival == g_tvShot.racer;
    if (sameFight) {
        g_tvTitleHint = eventTitle;
        g_tvTitleHintRacer = g_tvShot.racer;
    }
    TvShot passShot;
    uint32_t passMinAge = kEventMinShot;
    if (eventRacer >= 0 && !sameFight && eventRacer != g_tvShot.racer) {
        const bool newLeader = std::strcmp(eventTitle, "NEW LEADER") == 0;
        const bool important = std::strcmp(eventTitle, "OVERTAKE") != 0 || (human[eventRacer] && human[eventRival]);
        passMinAge = important ? kEventMinShot : kEventMinShotCpu;
        if (!closing || newLeader) {
            passShot = {eventRacer, human[eventRacer] ? eventRacer : eventRival, eventRival, 0.0f, newLeader ? 99.0f : important ? 6.0f : 4.0f,
                        eventTitle, newLeader ? kTierMust : kTierMoment, step + kMomentHold};
        }
    }

    // ---- Arbitration ----
    // The current shot's standing: its tier until its moment ends (then a story shot), and its score now (the
    // best candidate on the same kart; an item moment on it holds while the item lasts).
    if (itemShot.racer >= 0 && itemShot.racer == g_tvShot.racer) {
        current = itemShot;
    }
    const bool momentLive = g_tvShot.until == 0 || step < g_tvShot.until;
    const uint8_t curTier = g_tvShot.tier >= kTierMoment && !momentLive ? kTierStory : g_tvShot.tier;
    // (A shot with no candidate on its kart any more, e.g. a fallback shot of a finished kart, keeps its own score.)
    const float curScore = std::max(current.racer >= 0 ? current.score : g_tvShot.score, curTier >= kTierMoment ? g_tvShot.score : -1.0f);
    // A story or filler challenger needs the min shot and a margin over the current score that shrinks as the
    // shot ages: the director commits to a choice, and is more and more open to change.
    const float t = age <= minShot ? 0.0f
                    : std::min(1.0f, static_cast<float>(age - minShot) / static_cast<float>(maxShot > minShot ? maxShot - minShot : 1));
    const float margin = kCommitStart + (kCommitEnd - kCommitStart) * t;
    const bool coolingDown = [&](int32_t r) { return r == g_tvLeftRacer && step - g_tvLeftAt < kReturnCooldown; }(best.racer);
    // A moment (or must-show) challenger: the item moment or this step's pass, the higher scoring.
    TvShot moment = itemShot.racer >= 0 && itemShot.racer != g_tvShot.racer ? itemShot : TvShot{};
    uint32_t momentMinAge = kEventMinShot;
    if (passShot.racer >= 0 && (passShot.tier > moment.tier || passShot.score > moment.score || moment.racer < 0)) {
        moment = passShot;
        momentMinAge = passMinAge;
    }
    if (moment.racer >= 0 && closing && moment.tier < kTierMust && !(moment.story == itemShot.story && pos[moment.racer] <= 2)) {
        moment = TvShot{}; // the closing stretch: only a new leader, or an item at the front
    }
    const bool momentWins =
        moment.racer >= 0 &&
        (moment.tier > curTier ? age >= (moment.tier == kTierMust ? 60u : momentMinAge)
                               : moment.tier == curTier && age >= kMomentOverrideAge && moment.score >= curScore * kMomentOverride);

    TvShot next;
    if (shellShot.racer >= 0) {
        // The blue shell is must-show and beats everything; a new kart nearest to it is a new shot. The shot has an
        // end (until), renewed while the shell flies and set to the aftermath's end after: with no end a must-show
        // shot stayed "live" for good, and nothing but the max shot age could follow the shell.
        if (shellShot.racer != g_tvShot.racer || g_tvShot.story == nullptr || std::strcmp(g_tvShot.story, "BLUE SHELL") != 0) {
            next = shellShot;
            next.tier = kTierMust;
        } else {
            g_tvShot.rival = shellShot.rival; // same kart near the shell: keep the shot as it is
            g_tvShot.until = shellShot.until;
            return true;
        }
    } else if (g_tvShot.racer < 0) {
        next = best.racer >= 0 ? best : fallback;
    } else if (g_tvFinalLapPending && age >= 60 && atPosition[1] >= 0) {
        g_tvFinalLapPending = false;
        // The final lap begins: the leader, captioned FINAL LAP.
        next = {atPosition[1], atPosition[1], -1, 0.0f, 99.0f, "FINAL LAP", kTierMust, step + kMomentHold};
    } else if (momentWins) {
        next = moment;
    } else if (age >= maxShot) {
        // Never hold one shot for good: the best other shot, else the fallback ladder (the other humans finished
        // or idle, or the race stalled).
        next = other.racer >= 0 && (fallback.racer < 0 || other.score >= fallback.score) ? other : fallback;
    } else if (curTier <= kTierStory && age >= minShot && best.racer >= 0 && best.racer != g_tvShot.racer && !coolingDown &&
               best.score > curScore + margin) {
        next = best;
    }
    if (next.racer < 0) {
        if (current.racer >= 0) {
            const TvShot held = g_tvShot;
            g_tvShot = current; // same kart; its fight partner may have changed
            if (momentLive && held.tier >= kTierMoment) {
                g_tvShot.tier = held.tier; // a moment stays a moment until it ends
                g_tvShot.until = held.until;
                g_tvShot.story = held.story;
                g_tvShot.score = std::max(current.score, held.score);
            }
        }
        return true;
    }
    if (g_tvShot.racer >= 0 && g_tvShot.racer != next.racer) {
        g_tvLeftRacer = g_tvShot.racer;
        g_tvLeftAt = step;
    }
    g_tvShot = next;
    g_tvShotStart = step;
    g_tvCaptionRival = next.rival; // for the lower third (UpdateTvBoard)
    g_tvTitleHint = next.story;
    g_tvTitleHintRacer = next.racer;
    if (next.story != nullptr && std::strcmp(next.story, "COMEBACK") == 0) {
        RecordTvEvent(kTvComeback, next.racer, -1);
    } else if (next.story != nullptr && std::strcmp(next.story, "DUEL") == 0) {
        RecordTvEvent(kTvDuel, next.racer, next.rival);
    }
    if (next.story != nullptr && std::strcmp(next.story, "THE PACK") == 0) {
        g_tvLastPack = step;
    }
    WriteTvRacer(cameras, static_cast<uint32_t>(next.racer));
    static uint32_t s_logged = 0;
    static const uint32_t s_logLimit = EnvSwitches::Get("MKW_RACE_TRACE") != nullptr ? 100000u : 80u;
    if (s_logged < s_logLimit) {
        ++s_logged;
        uint32_t playerNumber = 0;
        for (uint32_t i = 0; i < players; ++i) {
            if (static_cast<uint8_t>(ScreenRacerAt(i)) == static_cast<uint32_t>(next.human)) {
                playerNumber = i + 1;
            }
        }
        if (next.story != nullptr) {
            RT_LOGF("eight-view", "TV director (%.1f s): %s, racer %d with racer %d, player %u, score %.2f%c", step / 60.0f,
                    next.story, next.racer + 1, next.rival + 1, playerNumber, next.score, 10);
        } else if (next.rival >= 0) {
            RT_LOGF("eight-view", "TV director (%.1f s): racer %d, fight for P%u with racer %d (gap %.3f lap), player %u, score %.2f%c",
                    step / 60.0f, next.racer + 1, static_cast<unsigned>(raceinfo.Player(static_cast<uint32_t>(next.rival)).Position().Get()),
                    next.rival + 1, next.gap, playerNumber, next.score, 10);
        } else if (next.human < 0 && next.racer >= 0) {
            RT_LOGF("eight-view", "TV director (%.1f s): fallback, racer %d (no human shot left), score %.2f%c", step / 60.0f,
                    next.racer + 1, next.score, 10);
        } else {
            RT_LOGF("eight-view", "TV director (%.1f s): player %u (racer %d), airtime, score %.2f%c", step / 60.0f,
                    playerNumber, next.racer + 1, next.score, 10);
        }
    }
    return true;
}

void RotateTvCamera() {
    if (g_tvFirst >= g_state.screens || !g_state.assigned) {
        return;
    }
    const uint32_t scenario = RaceScenario();
    const mkw::RaceCameraMgr cameraMgr = mkw::RaceCameraMgr::Get();
    const uint32_t cameras = cameraMgr.CameraArray();
    const uint32_t players = HudSlots();
    if (scenario == 0 || cameras == 0 || players == 0) {
        return;
    }
    const mkw::Settings settings = mkw::RaceScenario(scenario).Settings();
    if (TvDirectorOn()) {
        if (g_tvSteps == 0) {
            g_tvRaceStep = 0;
            g_tvShotStart = 0;
            g_tvShot = TvShot{};
            g_tvLastSeen.fill(0);
            g_tvTitleHint = nullptr;
            g_tvTitleHintRacer = -1;
            g_tvPrevPosition = {};
            g_tvPosHistory = {};
            g_tvHistoryCount = 0;
            g_tvSwaps.clear();
            g_tvEvents.clear();
            g_tvWorstPos = {};
            g_tvLastLeader = -1;
            g_blueShellOn = false;
            g_blueShellFollow = -1;
            g_blueShellAfterUntil = 0;
            g_blueShellTarget = -1;
            g_blueShellVictim = -1;
            g_tvLastPack = 0;
            g_tvAct = 0;
            g_tvItem = {};
            g_tvItemId = {};
            g_tvItemCount = {};
            g_tvLightningAt = 0;
            g_tvCompHistory = {};
            g_tvCompCount = 0;
            g_tvLeftRacer = -1;
            g_tvLeftAt = 0;
            g_tvFinalLapPending = false;
            g_tvRedShells.clear();
        }
        if (g_tvSteps == 0 || !DirectTvCamera(scenario, cameras, players)) {
            // Before the race stage: player 1, as the game's rotation starts.
            WriteTvRacer(cameras, static_cast<uint8_t>(ScreenRacerAt(0)));
        }
        ++g_tvSteps;
        return;
    }
    const bool start = g_tvSteps == 0;
    if (!start && g_tvSteps % kTvSwitchSteps != 0) {
        ++g_tvSteps;
        return;
    }
    if (!start) {
        g_tvPlayer = (g_tvPlayer + 1) % players;
    }
    ++g_tvSteps;
    const uint8_t racer = static_cast<uint8_t>(ScreenRacerAt(g_tvPlayer));
    WriteTvRacer(cameras, racer);
    static uint32_t s_logged = 0;
    if (s_logged < 6) {
        ++s_logged;
        RT_LOGF("eight-view", "six-screen: TV screen now follows player %u (racer %u)%c", g_tvPlayer + 1, racer + 1, 10);
    }
}
} // namespace
