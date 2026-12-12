// Results export (doc 93 E1, docs/8-player/94-results-export.md): after every finished VS race and battle round,
// the result goes to <user data>\Results (the portable UserData folder, else %LOCALAPPDATA%\WiiCompiled12P):
//   <set start>_<mode>.csv  one row per racer per race (spreadsheets)
//   <set start>_<mode>.txt  one line per racer, per-race points joined with + (the community's table maker)
// A set starts at race number 0 (the game's own count; a new set from the menus restarts it) or when the mode
// changes. Players 5-12 are rows exactly like players 1-4: a racer with a screen of its own is "player N" for
// screen N, the rule the race table uses (doc 38).
//
// When: RacedataScenario::UpdatePoints (USA 0x80529E08, PAL 0x8052E950) adds a finished race's points to every
// racer's total, once per race, after the last place is known. The hook copies ~12 x 10 values out of the race
// scenario and Raceinfo (microseconds) and a worker thread writes the files, so the game thread never waits on the
// disk. A race left from the pause menu never reaches UpdatePoints and writes nothing.
//
// On by default; MKW_RESULTS_EXPORT=0 turns it off (doc 47).

#include "abi_bridge.h"
#include "env_switches.h"
#include "guest_abi/guest_region.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "mkw/guest_types.h"
#include "runtime_config.h"
#include "runtime_log.h"

#include "eight_view_race_table.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace results_export {
namespace {

// RacedataPlayer (race scenario +0x8 + racer * 0xF0), beside the fields in mkw/guest_types.h.
constexpr uint32_t kPlayerMii = 0x14;       // Mii, 0xB8 bytes (RacedataPlayer::SetMii PAL 0x80530F30)
constexpr uint32_t kMiiName = 0x1A;         // wchar_t name[10], big-endian UTF-16 (checked in a race: doc 94)
constexpr uint32_t kMiiNameChars = 10;
constexpr uint32_t kPlayerPrevScore = 0xD8; // u16 total before this race
constexpr uint32_t kPlayerScore = 0xDA;     // u16 total after it (UpdatePoints writes both)
// RaceinfoPlayer: Timer* finish time.
constexpr uint32_t kInfoFinishTimer = 0x40;
constexpr uint32_t kScenarioRacerCount = 0x4; // u8 racers in the race (tv_tower.part.h)

constexpr std::array<const char*, 42> kCourses{{
    "Mario Circuit", "Moo Moo Meadows", "Mushroom Gorge", "Grumble Volcano", "Toad's Factory", "Coconut Mall",
    "DK Summit", "Wario's Gold Mine", "Luigi Circuit", "Daisy Circuit", "Moonview Highway", "Maple Treeway",
    "Bowser's Castle", "Rainbow Road", "Dry Dry Ruins", "Koopa Cape", "GCN Peach Beach", "GCN Mario Circuit",
    "GCN Waluigi Stadium", "GCN DK Mountain", "DS Yoshi Falls", "DS Desert Hills", "DS Peach Gardens",
    "DS Delfino Square", "SNES Mario Circuit 3", "SNES Ghost Valley 2", "N64 Mario Raceway", "N64 Sherbet Land",
    "N64 Bowser's Castle", "N64 DK's Jungle Parkway", "GBA Bowser Castle 3", "GBA Shy Guy Beach", "Block Plaza",
    "Delfino Pier", "Funky Stadium", "Chain Chomp Wheel", "Thwomp Desert", "SNES Battle Course 4",
    "GBA Battle Course 3", "N64 Skyscraper", "GCN Cookie Land", "DS Twilight House",
}};
constexpr std::array<const char*, 36> kCharacters{{
    "Mario", "Baby Peach", "Waluigi", "Bowser", "Baby Daisy", "Dry Bones", "Baby Mario", "Luigi", "Toad",
    "Donkey Kong", "Yoshi", "Wario", "Baby Luigi", "Toadette", "Koopa Troopa", "Daisy", "Peach", "Birdo",
    "Diddy Kong", "King Boo", "Bowser Jr.", "Dry Bowser", "Funky Kong", "Rosalina", "Small Mii", "Small Mii",
    "Small Mii", "Small Mii", "Medium Mii", "Medium Mii", "Medium Mii", "Medium Mii", "Large Mii", "Large Mii",
    "Large Mii", "Large Mii",
}};
constexpr std::array<const char*, 36> kVehicles{{
    "Standard Kart S", "Standard Kart M", "Standard Kart L", "Booster Seat", "Classic Dragster", "Offroader",
    "Mini Beast", "Wild Wing", "Flame Flyer", "Cheep Charger", "Super Blooper", "Piranha Prowler", "Tiny Titan",
    "Daytripper", "Jetsetter", "Blue Falcon", "Sprinter", "Honeycoupe", "Standard Bike S", "Standard Bike M",
    "Standard Bike L", "Bullet Bike", "Mach Bike", "Flame Runner", "Bit Bike", "Sugarscoot", "Wario Bike",
    "Quacker", "Zip Zip", "Shooting Star", "Magikruiser", "Sneakster", "Spear", "Jet Bubble", "Dolphin Dasher",
    "Phantom",
}};

template <size_t N>
std::string NameOf(const std::array<const char*, N>& table, uint32_t id) {
    return id < N ? table[id] : "#" + std::to_string(id);
}

struct Row {
    uint32_t racer = 0;
    uint32_t player = 0; // 1-12 = the screen number, 0 = CPU
    std::string mii;     // UTF-8, empty when the racer has none
    uint32_t character = 0, vehicle = 0;
    uint32_t place = 0;
    int32_t finishMs = -1; // -1: no finish time (battle)
    uint32_t points = 0, total = 0;
    int32_t team = -1; // 0 blue, 1 red, -1 no teams
};

struct Race {
    uint32_t number = 0; // 1-based, within the set
    uint32_t course = 0;
    std::vector<Row> rows;
};

struct Set {
    std::string mode; // "vs", "teamvs", "balloon", "coin", "gp"
    std::filesystem::path csv, txt;
    uint32_t lastRaceNumber = 0;
    std::vector<Race> races;
};

bool Enabled() {
    static const bool on = [] {
        const char* v = EnvSwitches::Get("MKW_RESULTS_EXPORT");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    return on;
}

void AppendUtf8(std::string& out, uint32_t c) {
    if (c < 0x80) {
        out += static_cast<char>(c);
    } else if (c < 0x800) {
        out += static_cast<char>(0xC0 | (c >> 6));
        out += static_cast<char>(0x80 | (c & 0x3F));
    } else {
        out += static_cast<char>(0xE0 | (c >> 12));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    }
}

std::string MiiName(uint32_t player) {
    std::string name;
    for (uint32_t i = 0; i < kMiiNameChars; ++i) {
        const uint32_t c = Memory::Read16(player + kPlayerMii + kMiiName + i * 2);
        if (c == 0) {
            break;
        }
        if (c < 0x20 || (c >= 0xD800 && c < 0xE000)) {
            return {}; // not a name
        }
        AppendUtf8(name, c);
    }
    return name;
}

// The player number of a racer: its screen + 1, for racers the race treats as players (8-view race table when
// live, else a local racer with a screen).
uint32_t PlayerNumber(const mkw::ScenarioPlayer& p, uint32_t racer) {
    const int32_t screen = EightViewScreenOfRacer(racer);
    if (screen >= 0) {
        return EightViewRacerHas(racer, kEvRaceWaits) ? static_cast<uint32_t>(screen) + 1 : 0;
    }
    const int8_t own = p.Screen().Get();
    return p.IsLocal() && own >= 0 ? static_cast<uint32_t>(own) + 1 : 0;
}

std::string Csv(const std::string& s) {
    if (s.find_first_of(",\"\n") == std::string::npos) {
        return s;
    }
    std::string out = "\"";
    for (const char c : s) {
        out += c;
        if (c == '"') {
            out += '"';
        }
    }
    return out + "\"";
}

std::string TimeText(int32_t ms) {
    if (ms < 0) {
        return {};
    }
    char text[32];
    std::snprintf(text, sizeof(text), "%d:%02d.%03d", ms / 60000, (ms / 1000) % 60, ms % 1000);
    return text;
}

// The name on a racer's lines: the Mii's, else "Player N" / the CPU's character.
std::string DisplayName(const Row& r) {
    if (!r.mii.empty()) {
        return r.mii;
    }
    return r.player != 0 ? "Player " + std::to_string(r.player) : "CPU " + NameOf(kCharacters, r.character);
}

std::string CsvRow(const std::string& mode, const Race& race, const Row& r) {
    std::string line = std::to_string(race.number) + "," + Csv(NameOf(kCourses, race.course)) + "," + mode + ",";
    line += (r.player != 0 ? "P" + std::to_string(r.player) : std::string("CPU")) + ",";
    line += std::to_string(r.racer + 1) + "," + Csv(DisplayName(r)) + "," + Csv(NameOf(kCharacters, r.character));
    line += "," + Csv(NameOf(kVehicles, r.vehicle)) + "," + std::to_string(r.place) + "," + TimeText(r.finishMs);
    line += "," + std::to_string(r.points) + "," + std::to_string(r.total) + ",";
    line += r.team == 0 ? "Blue" : r.team == 1 ? "Red" : "";
    return line + "\n";
}

// The table maker's text: one line per racer, "name 15+12+10", by total; teams under a "Blue" / "Red" line.
std::string TableText(const Set& set) {
    if (set.races.empty()) {
        return {};
    }
    struct Line {
        uint32_t racer;
        std::string name;
        std::string points;
        uint32_t total = 0;
        int32_t team = -1;
    };
    std::vector<Line> lines;
    for (const Row& r : set.races.back().rows) {
        lines.push_back({r.racer, DisplayName(r), {}, r.total, r.team});
    }
    for (const Race& race : set.races) {
        for (Line& l : lines) {
            uint32_t pts = 0;
            for (const Row& r : race.rows) {
                if (r.racer == l.racer) {
                    pts = r.points;
                }
            }
            l.points += (l.points.empty() ? "" : "+") + std::to_string(pts);
        }
    }
    std::stable_sort(lines.begin(), lines.end(), [](const Line& a, const Line& b) { return a.total > b.total; });
    std::string out = "#title " + set.csv.stem().string() + " (" + std::to_string(set.races.size()) +
                      (set.races.size() == 1 ? " race" : " races") + ")\n";
    const bool teams = lines[0].team >= 0;
    for (int32_t team = teams ? 0 : -1; team <= (teams ? 1 : -1); ++team) {
        if (teams) {
            out += team == 0 ? "Blue\n" : "Red\n";
        }
        for (const Line& l : lines) {
            if (l.team == team) {
                out += l.name + " " + l.points + "\n";
            }
        }
    }
    return out;
}

std::mutex g_writeLock;

// Worker thread: append the race's CSV rows, rewrite the table text.
void Write(Set set, bool newFile) {
    const std::lock_guard<std::mutex> lock(g_writeLock);
    std::error_code error;
    std::filesystem::create_directories(set.csv.parent_path(), error);
    {
        std::ofstream csv(set.csv, std::ios::binary | std::ios::app);
        if (newFile) {
            csv << "\xEF\xBB\xBF" // UTF-8 mark: spreadsheet apps then read Mii names right
                << "race,course,mode,player,racer,name,character,vehicle,place,time,points,total,team\n";
        }
        const Race& race = set.races.back();
        for (const Row& r : race.rows) {
            csv << CsvRow(set.mode, race, r);
        }
        if (!csv) {
            RT_LOGF("results", "could not write %s%c", set.csv.string().c_str(), 10);
            return;
        }
    }
    std::ofstream txt(set.txt, std::ios::binary | std::ios::trunc);
    txt << TableText(set);
    RT_LOGF("results", "race %u written: %s (+ .txt)%c", static_cast<uint32_t>(set.races.size()),
            set.csv.string().c_str(), 10);
}

Set g_set; // game thread only

std::string ModeName(const mkw::Settings& s, bool teams) {
    switch (s.GameMode().Get()) {
    case mkw::Settings::kGameModeVs: return teams ? "teamvs" : "vs";
    case mkw::Settings::kGameModeBattle: return s.BattleType().Get() == 1 ? "coin" : "balloon";
    case 0: return "gp";
    default: return {};
    }
}

void OnPointsUpdated(uint32_t scenarioAddress) {
    const mkw::RaceScenario race(scenarioAddress);
    const mkw::Settings settings = race.Settings();
    const bool teams = (settings.ModeFlags().Get() & mkw::Settings::kModeFlagTeams) != 0;
    const std::string mode = ModeName(settings, teams);
    if (mode.empty()) {
        return; // time trial and online: nothing to export
    }
    const mkw::Raceinfo info = mkw::Raceinfo::Get();
    const uint32_t racers = std::min<uint32_t>(Memory::Read8(scenarioAddress + kScenarioRacerCount), mkw::kRacerCount);
    const uint32_t raceNumber = settings.RaceNumber().Get();

    Race result;
    result.course = settings.CourseId().Get();
    std::string diag;
    for (uint32_t r = 0; r < racers; ++r) {
        const mkw::ScenarioPlayer p = race.Player(r);
        if (p.PlayerType().Get() == mkw::ScenarioPlayer::kTypeNone) {
            continue;
        }
        Row row;
        row.racer = r;
        row.player = PlayerNumber(p, r);
        row.mii = MiiName(p.Address());
        row.character = p.CharacterId().Get();
        row.vehicle = p.KartId().Get();
        row.team = teams ? static_cast<int32_t>(p.Team().Get() & 1) : -1;
        const uint32_t prev = Memory::Read16(p.Address() + kPlayerPrevScore);
        row.total = Memory::Read16(p.Address() + kPlayerScore);
        row.points = row.total >= prev ? row.total - prev : 0;
        const mkw::RaceinfoPlayer ip = info.Valid() ? info.Player(r) : mkw::RaceinfoPlayer();
        if (ip.Valid()) {
            row.place = ip.Position().Get();
            const uint32_t timer = Memory::Read32(ip.Address() + kInfoFinishTimer);
            if (settings.GameMode().Get() != mkw::Settings::kGameModeBattle && mkw::IsGuestPointer(timer)) {
                const mkw::Timer t(timer);
                row.finishMs = static_cast<int32_t>(t.Minutes().Get() * 60000u + t.Seconds().Get() * 1000u +
                                                    t.Milliseconds().Get());
            }
        }
        char one[64];
        std::snprintf(one, sizeof(one), " %u:P%u p%u %u+%u=%u", r + 1, row.player, row.place, prev, row.points,
                      row.total);
        diag += one;
        result.rows.push_back(std::move(row));
    }
    std::sort(result.rows.begin(), result.rows.end(),
              [](const Row& a, const Row& b) { return a.place != b.place ? a.place < b.place : a.racer < b.racer; });

    const bool newSet = g_set.races.empty() || raceNumber == 0 || mode != g_set.mode ||
                        raceNumber != g_set.lastRaceNumber + 1;
    if (newSet) {
        g_set = {};
        g_set.mode = mode;
        const std::time_t now = std::time(nullptr);
        std::tm local{};
#ifdef _WIN32
        localtime_s(&local, &now);
#else
        localtime_r(&now, &local);
#endif
        char stamp[40];
        std::strftime(stamp, sizeof(stamp), "%Y-%m-%d_%H-%M-%S", &local);
        const std::filesystem::path dir = RuntimeConfigFile::ApplicationDataDirectory() / "Results";
        const std::string base = std::string(stamp) + "_" + mode;
        g_set.csv = dir / (base + ".csv");
        g_set.txt = dir / (base + ".txt");
    }
    g_set.lastRaceNumber = raceNumber;
    result.number = static_cast<uint32_t>(g_set.races.size()) + 1;
    g_set.races.push_back(std::move(result));
    RT_LOGF("results", "race %u (game's #%u) %s on %s, %u racers:%s%c", g_set.races.back().number, raceNumber,
            mode.c_str(), NameOf(kCourses, g_set.races.back().course).c_str(), racers, diag.c_str(), 10);
    static bool s_dumped = false; // TEMP: offsets check (doc 94)
    if (!s_dumped) {
        s_dumped = true;
        for (uint32_t r = 0; r < racers; ++r) {
            const uint32_t a = race.Player(r).Address();
            std::string hex;
            char b[4];
            for (uint32_t i = 0; i < 0xDC; ++i) {
                std::snprintf(b, sizeof(b), "%02X", Memory::Read8(a + i));
                hex += b;
            }
            const mkw::RaceinfoPlayer ip = info.Valid() ? info.Player(r) : mkw::RaceinfoPlayer();
            std::string t;
            for (uint32_t off = 0x3C; ip.Valid() && off <= 0x44; off += 4) {
                const uint32_t ptr = Memory::Read32(ip.Address() + off);
                char one[80];
                std::snprintf(one, sizeof(one), " +%X=%08X", off, ptr);
                t += one;
                if (mkw::IsGuestPointer(ptr)) {
                    std::snprintf(one, sizeof(one), "(%u:%u.%u)", Memory::Read16(ptr + 4), Memory::Read8(ptr + 6),
                                  Memory::Read16(ptr + 8));
                    t += one;
                }
            }
            RT_LOGF("results", "dump racer %u:%s player %s%c", r + 1, t.c_str(), hex.c_str(), 10);
        }
    }
    std::thread(Write, g_set, newSet).detach();
}

} // namespace
} // namespace results_export

// RacedataScenario::UpdatePoints(scenario) (USA 0x80529E08, PAL 0x8052E950).
extern "C" void RacedataScenario_UpdatePoints_8052e950(CpuContext* ctx) {
    const uint32_t scenario = ctx->gpr[3];
    MKW_GUEST_NEXT(8052E950)(ctx);
    if (results_export::Enabled() && mkw::IsGuestPointer(scenario)) {
        results_export::OnPointsUpdated(scenario);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8052E950, RacedataScenario_UpdatePoints_8052e950, "RacedataScenario_UpdatePoints_8052e950");
