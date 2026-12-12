// Menu boot (test switch MKW_MENU_BOOT, docs/8-player/40-backlog.md T5): boot into the multiplayer menus
// (section 0x54, like MKW_BOOT_SECTION=54) and let port 1 walk them by itself to a page, with no timed
// presses. Port 1 presses a button only once the page it is meant for is on top and active, so a slow boot or
// a slow PC only makes it wait. Players 2-N join and pick by themselves (solo testing's stand-ins, turned on
// by MKW_MENU_BOOT unless MKW_SOLO_TESTING says otherwise), MKW_TEST_MENU_PLAYERS=N gives the player count.
//
//   MKW_MENU_BOOT=connect     the connect page, player 1 joined (the stand-ins join after)
//   MKW_MENU_BOOT=characters  the character select
//   MKW_MENU_BOOT=karts       the vehicle select
//   MKW_MENU_BOOT=rules       the VS rules page (Solo / Team Race page > Rules), showing MKW_MENU_RULES
//   MKW_MENU_BOOT=cups        the cup select
//   MKW_MENU_BOOT=race        on through the course select into the race
//   MKW_MENU_BOOT=results     the race (end it with MKW_TEST_END_RACE), then stops on the results
//   MKW_MENU_BOOT=page:<id>   any page of the multiplayer menus by its id (doc 92: previews), or by name:
//                             vsbattle 128, mode 114 (Solo / Team Race), teams 131 (Team Settings, with mode=teams),
//                             checkteams 116, drift 130, courses 111. Port 1 walks there as for the other targets and
//                             stops; the stand-ins pick as usual, so the page holds with their picks made and port 1's
//                             open. A page the walk never passes (e.g. 131 without mode=teams) is never reached.
//   MKW_MENU_RULES=cpu=none,cc=150,items=frantic,vehicles=all,courses=choose,course=0x0D,mode=teams
//   (mode=teams: Team Race instead of Solo Race; the team page is confirmed with A like any other page;
//   mii=1: player 1 walks to the first Mii button on the character select and picks the Mii page's first Mii;
//   mode=battle / mode=coin: Battle on the VS / Battle page, then Balloon Battle / Coin Runners, for looking at the
//   battle menus: the pilot presses A through the pages after, it doesn't know the arena pages)
//
// The VS rules are the license's (the save file's), as the rules page writes them: RKSYS::LicenseMgr's
// GetCC / GetCPUDifficulty / GetVehicleType / GetCourseChoice / GetItemsType (USA 0x805425D0-0x805426C0) read
// license + 0x9128 + row * 16 + mode * 4, rows CC, CPU, vehicles, courses, items, modes 0 VS / 1 battle / 2 VS
// with 2-4 players / 3 battle with 2-4 players (Pages::VSSettings::OnRadioClick, USA 0x808331CC). The value is
// the rules page's button index. They are written once at boot, before the Solo / Team Race page reads them,
// so the menus go on exactly as after picking them on the rules page. course= is written into the menu
// scenario after the course select's A (the course select's cursor stays where it is).
// Needs a boot argument for the runtime to boot at all: `--race-players=4 --race=<course>` as the SOLO check.
#include "abi_bridge.h"
#include "env_switches.h"
#include "guest_abi/guest_region.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "mkw/guest_addresses.h"
#include "mkw/guest_types.h"
#include "runtime_log.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

namespace {

enum class Target { None, Connect, Characters, Karts, Rules, Cups, Race, Results, Page };

struct TargetName {
    const char* name;
    Target target;
};
constexpr std::array<TargetName, 7> kTargets{{
    {"connect", Target::Connect},
    {"characters", Target::Characters},
    {"karts", Target::Karts},
    {"rules", Target::Rules},
    {"cups", Target::Cups},
    {"race", Target::Race},
    {"results", Target::Results},
}};

// MKW_MENU_BOOT=<name> for a page by id (Target::Page).
struct PageName {
    const char* name;
    uint32_t page;
};
constexpr std::array<PageName, 6> kPageNames{{
    {"vsbattle", 128}, {"mode", 114}, {"teams", 131}, {"checkteams", 116}, {"drift", 130}, {"courses", 111},
}};

// Page ids (Page +4). Checked in the menu boot's logs ("menu boot: page N up").
constexpr uint32_t kPageRegisterPad = 98;
constexpr uint32_t kPageConfirmPads = 100;
constexpr uint32_t kPageCharacterSelect = 107;
constexpr uint32_t kPageCupSelect = 110;
constexpr uint32_t kPageCourseSelect = 111;
constexpr uint32_t kPageStartRace = 75;      // Pages::StartRace, after the course select: waits for A
constexpr uint32_t kPageVsBattle = 128;      // VS / Battle
constexpr uint32_t kPageVsModeSelect = 114;  // Solo Race / Team Race, Rules at the top right
constexpr uint32_t kPageVsSettings = 115;    // the VS rules
constexpr uint32_t kPageMultiKartSelect = 129;
constexpr uint32_t kPageState = 8;           // Page::state, 4 = active
constexpr uint32_t kPageStateActive = 4;

// GameCube button bits (PADStatus +0).
constexpr uint16_t kButtonA = 0x0100;
constexpr uint16_t kButtonUp = 0x0008;
constexpr uint16_t kButtonDown = 0x0004;
constexpr uint16_t kButtonLeft = 0x0001;
constexpr uint16_t kButtonRight = 0x0002;

// Save: RKSYS::SaveManager* (kSaveManagerInstance, USA 0x809B8F88); s16 current license at +0x36, licenses
// from +0x38, 0x93F0 bytes each; VS rules at license + 0x9128.
constexpr uint32_t kSaveCurrentLicense = 0x36;
constexpr uint32_t kSaveLicenses = 0x38;
constexpr uint32_t kLicenseSize = 0x93F0;
constexpr uint32_t kLicenseRules = 0x9128;
constexpr uint32_t kRuleRows = 5; // CC, CPU, vehicles, courses, items
constexpr std::array<const char*, kRuleRows> kRuleNames{{"cc", "cpu", "vehicles", "courses", "items"}};

struct Config {
    Target target = Target::None;
    uint32_t page = 0; // Target::Page: the page id
    std::array<int, kRuleRows> rules{{-1, -1, -1, -1, -1}}; // -1: leave the license's
    int course = -1;
    bool teams = false; // mode=teams: Team Race on the Solo / Team Race page
    bool battle = false; // mode=battle (Balloon Battle) or mode=coin (Coin Runners): Battle on the VS / Battle page
    bool coin = false;
    bool miiLate = false; // mii=late: the same, once players 5-12 have had time to pick (7 s on the page)
    bool mii = false; // mii=1: player 1 picks the first Mii button on the character select (needs the Mii buttons unlocked)
};

int RuleValue(uint32_t row, std::string_view v) {
    static constexpr std::array<std::array<const char*, 4>, kRuleRows> kValues{{
        {{"50", "100", "150", "mirror"}},
        {{"easy", "normal", "hard", "none"}},
        {{"all", "karts", "bikes", nullptr}},
        {{"choose", "random", "order", nullptr}},
        {{"balanced", "frantic", "strategic", "none"}},
    }};
    for (uint32_t i = 0; i < 4; ++i) {
        if (kValues[row][i] != nullptr && v == kValues[row][i]) {
            return static_cast<int>(i);
        }
    }
    if (v.size() == 1 && v[0] >= '0' && v[0] <= '3') { // the button index itself
        return v[0] - '0';
    }
    RT_LOGF("menu-boot", "MKW_MENU_RULES: %s=%.*s is not known; left as the save has it%c", kRuleNames[row],
            static_cast<int>(v.size()), v.data(), 10);
    return -1;
}

const Config& Get() {
    static const Config config = [] {
        Config c;
        if (const char* t = EnvSwitches::Get("MKW_MENU_BOOT"); t != nullptr && *t != 0) {
            for (const TargetName& n : kTargets) {
                if (std::strcmp(t, n.name) == 0) {
                    c.target = n.target;
                }
            }
            for (const PageName& n : kPageNames) {
                if (std::strcmp(t, n.name) == 0) {
                    c.target = Target::Page;
                    c.page = n.page;
                }
            }
            if (std::strncmp(t, "page:", 5) == 0) {
                char* end = nullptr;
                const unsigned long id = std::strtoul(t + 5, &end, 0);
                if (end != t + 5 && *end == 0 && id > 0 && id < 0x100) {
                    c.target = Target::Page;
                    c.page = static_cast<uint32_t>(id);
                }
            }
            if (c.target == Target::None) {
                RT_LOGF("menu-boot", "MKW_MENU_BOOT=%s is not a page (connect, characters, karts, rules, cups, race, "
                        "results, vsbattle, mode, teams, checkteams, drift, courses, page:<id>); off%c", t, 10);
            }
        }
        const char* r = EnvSwitches::Get("MKW_MENU_RULES");
        for (std::string_view rest = r != nullptr ? r : ""; !rest.empty();) {
            const size_t comma = rest.find(',');
            const std::string_view item = rest.substr(0, comma);
            rest = comma == std::string_view::npos ? std::string_view() : rest.substr(comma + 1);
            const size_t eq = item.find('=');
            if (eq == std::string_view::npos) {
                continue;
            }
            const std::string_view key = item.substr(0, eq);
            const std::string_view value = item.substr(eq + 1);
            if (key == "mode") {
                c.teams = value == "teams";
                c.coin = value == "coin";
                c.battle = c.coin || value == "battle";
                continue;
            }
            if (key == "mii") {
                c.mii = value != "0";
                c.miiLate = value == "late";
                continue;
            }
            if (key == "course") {
                c.course = static_cast<int>(std::strtoul(std::string(value).c_str(), nullptr, 0));
                continue;
            }
            bool known = false;
            for (uint32_t row = 0; row < kRuleRows; ++row) {
                if (key == kRuleNames[row]) {
                    c.rules[row] = RuleValue(row, value);
                    known = true;
                }
            }
            if (!known) {
                RT_LOGF("menu-boot", "MKW_MENU_RULES: %.*s is not a rule (cc, cpu, vehicles, courses, items, course, mode)%c",
                        static_cast<int>(key.size()), key.data(), 10);
            }
        }
        return c;
    }();
    return config;
}

const char* TargetText(Target t) {
    if (t == Target::Page) {
        return "page";
    }
    for (const TargetName& n : kTargets) {
        if (n.target == t) {
            return n.name;
        }
    }
    return "none";
}

// The page the target is reached on (0: the race or later).
uint32_t TargetPage(Target t) {
    switch (t) {
    case Target::Connect: return kPageRegisterPad;
    case Target::Characters: return kPageCharacterSelect;
    case Target::Karts: return kPageMultiKartSelect;
    case Target::Rules: return kPageVsSettings;
    case Target::Cups: return kPageCupSelect;
    case Target::Page: return Get().page;
    default: return 0;
    }
}

// Writes MKW_MENU_RULES into the current license's VS rules (modes 0 and 2: VS with 1 and with 2-4 players),
// once a license is loaded. True once done (or nothing to write).
bool WriteRules() {
    const Config& c = Get();
    bool any = false;
    for (int v : c.rules) {
        any |= v >= 0;
    }
    if (!any) {
        return true;
    }
    const uint32_t save = Memory::Read32(MKW_ADDR(kSaveManagerInstance));
    if (!mkw::IsGuestPointer(save)) {
        return false;
    }
    const int16_t license = static_cast<int16_t>(Memory::Read16(save + kSaveCurrentLicense));
    if (license < 0 || license > 3) {
        return false;
    }
    const uint32_t rules = save + kSaveLicenses + static_cast<uint32_t>(license) * kLicenseSize + kLicenseRules;
    for (uint32_t row = 0; row < kRuleRows; ++row) {
        const uint32_t vs1 = Memory::Read32(rules + row * 16);
        const uint32_t vsMulti = Memory::Read32(rules + row * 16 + 8);
        if (c.rules[row] >= 0) {
            Memory::Write32(rules + row * 16, static_cast<uint32_t>(c.rules[row]));
            Memory::Write32(rules + row * 16 + 8, static_cast<uint32_t>(c.rules[row]));
        }
        RT_LOGF("menu-boot", "rules: %s %u (1 player) / %u (2-4 players) in license %d -> %d%c", kRuleNames[row], vs1,
                vsMulti, license + 1, c.rules[row] >= 0 ? c.rules[row] : static_cast<int>(vsMulti), 10);
    }
    return true;
}

struct Pilot {
    bool rulesWritten = false;
    bool done = false;          // reached the target or picked the course: no more presses
    bool coursePicked = false;
    bool joinPressed = false;   // port 1 pressed A on the join page (connect target: stop on any page after it)
    uint32_t courseWrites = 0;  // ticks left to write MKW_MENU_RULES course= into the menu scenario
    uint32_t page = 0xFFFFFFFFu;
    uint32_t ticks = 0;         // since the page came up
    uint32_t presses = 0;       // on this page
    uint32_t hold = 0;          // ticks left of the current press
    uint16_t buttons = 0;
    uint32_t sinceRelease = 0;
    uint32_t miiSteps = 0;          // mii=1: presses done of player 1's walk to the Mii button
    bool battlePicked = false;      // A pressed on Battle (mode=battle / mode=coin)
    uint32_t battleModePage = 0;    // the page after it: Balloon Battle / Coin Runners
};
Pilot g_pilot;

void Press(uint16_t buttons, const char* what) {
    g_pilot.buttons = buttons;
    g_pilot.hold = 6;
    ++g_pilot.presses;
    g_pilot.sinceRelease = 0;
    RT_LOGF("menu-boot", "page %u: %s%c", g_pilot.page, what, 10);
}

void Reached(const char* why) {
    g_pilot.done = true;
    RT_LOGF("menu-boot", "reached %s (page %u)%s%c", TargetText(Get().target), g_pilot.page, why, 10);
}

// One pad read: which buttons port 1 holds now.
uint16_t Tick() {
    Pilot& p = g_pilot;
    const Config& c = Get();
    if (!p.rulesWritten) {
        p.rulesWritten = WriteRules();
    }
    if (p.courseWrites > 0) {
        --p.courseWrites;
        const mkw::Racedata racedata = mkw::Racedata::Get();
        if (racedata.Valid()) {
            racedata.Menu().Settings().CourseId().Set(static_cast<uint32_t>(c.course));
        }
    }
    const uint32_t top = mkw::SectionMgr::Get().Section().TopPage();
    const uint32_t id = mkw::IsGuestPointer(top) ? Memory::Read32(top + 4) : 0xFFFFFFFFu;
    if (id != p.page) {
        RT_LOGF("menu-boot", "page %u up (vtable %08X)%c", id, mkw::IsGuestPointer(top) ? Memory::Read32(top) : 0u, 10);
        if (p.page == kPageCourseSelect && p.coursePicked) {
            if (c.course >= 0) {
                p.courseWrites = 600;
                RT_LOGF("menu-boot", "course 0x%02X written into the menu scenario%c", c.course, 10);
            }
            RT_LOGF("menu-boot", "course picked%c", 10);
        }
        p.page = id;
        p.ticks = 0;
        p.presses = 0;
    }
    ++p.ticks;
    // After the course, A on what comes (page 75, Pages::StartRace, waits for it) until a page of the race is up;
    // then port 1 presses nothing more.
    if (p.coursePicked && (c.target == Target::Race || c.target == Target::Results) && mkw::IsGuestPointer(top) &&
        id != kPageCourseSelect && id != kPageStartRace) {
        p.done = true;
        RT_LOGF("menu-boot", "the race is loading (page %u); port 1 lets go%c", id, 10);
        return 0;
    }
    if (p.hold > 0) {
        --p.hold;
        return p.buttons;
    }
    ++p.sinceRelease;
    if (p.done || !mkw::IsGuestPointer(top) || Memory::Read32(top + kPageState) != kPageStateActive) {
        return 0;
    }
    if (id == TargetPage(c.target) && c.target != Target::Connect) {
        Reached("");
        return 0;
    }
    // A page is pressed once it has been up and active for half a second, and again every 3 s while it stays
    // (a press a page ignored: still loading, or waiting for the stand-ins).
    // (mii=1: player 1's walk to the Mii button is a quick run of presses, half a second apart.)
    const bool miiWalk = c.mii && id == kPageCharacterSelect && p.miiSteps < 7;
    if (p.ticks < 30 || p.sinceRelease < 30 || (p.presses > 0 && p.sinceRelease < 180 && !miiWalk)) {
        return 0;
    }
    if (miiWalk && c.miiLate && p.ticks < 420) {
        return 0;
    }
    if (miiWalk) {
        // From Mario (the cursor's place on opening, with the full roster: row 3 of 7, first column) to the first
        // Mii button (last row, third column): right twice, down four times, then A. The Mii page that opens takes
        // the default A (its first Mii).
        static constexpr uint16_t kWalk[7] = {kButtonRight, kButtonRight, kButtonDown, kButtonDown, kButtonDown, kButtonDown, kButtonA};
        static constexpr const char* kWalkText[7] = {"RIGHT (to the Mii button)", "RIGHT", "DOWN", "DOWN", "DOWN", "DOWN", "A (Mii button)"};
        Press(kWalk[p.miiSteps], kWalkText[p.miiSteps]);
        ++p.miiSteps;
        return 0;
    }
    switch (id) {
    case kPageRegisterPad:
        if (c.target == Target::Connect) {
            if (p.presses == 0) {
                p.joinPressed = true;
                Press(kButtonA, "A (player 1 joins)");
                return 0;
            }
            Reached(", player 1 joined");
            return 0;
        }
        Press(kButtonA, "A (player 1 joins)");
        return 0;
    case kPageVsBattle:
        // Battle is the button below VS (the cursor's place on opening). The page after it is Balloon Battle /
        // Coin Runners; it is remembered by being the first page seen after this press.
        if (c.battle && p.presses % 2 == 0) {
            Press(kButtonDown, "DOWN (to Battle)");
            return 0;
        }
        p.battlePicked = c.battle;
        Press(kButtonA, c.battle ? "A (Battle)" : "A (VS)");
        return 0;
    case kPageVsModeSelect:
        if (c.target == Target::Rules && p.presses % 2 == 0) {
            Press(kButtonUp, "UP (to Rules)");
            return 0;
        }
        // Team Race is the button below Solo Race (the cursor's place on opening).
        if (c.target != Target::Rules && c.teams && p.presses % 2 == 0) {
            Press(kButtonDown, "DOWN (to Team Race)");
            return 0;
        }
        Press(kButtonA, c.target == Target::Rules ? "A (Rules)" : c.teams ? "A (Team Race)" : "A (Solo Race)");
        return 0;
    case kPageCourseSelect:
        // (Again every 3 s until the page goes: the first A can come before the page takes input.)
        Press(kButtonA, "A (course)");
        p.coursePicked = true;
        return 0;
    default:
        if (p.battlePicked && p.battleModePage == 0) {
            p.battleModePage = id;
        }
        if (c.coin && id == p.battleModePage && p.presses % 2 == 0) {
            Press(kButtonDown, "DOWN (to Coin Runners)"); // (below Balloon Battle)
            return 0;
        }
        if (c.target == Target::Connect && p.joinPressed) {
            // A 2-4 player game: ports 2-4's stand-ins join within two seconds, so the confirm page can be up before
            // the second look at the join page; stop there, not press on.
            Reached(", past the join page");
            return 0;
        }
        Press(kButtonA, "A");
        return 0;
    }
}

} // namespace

namespace BootMenu {
bool Requested() { return Get().target != Target::None; }
} // namespace BootMenu

// After the course select, port 1 is left alone; the results target logs the pages that come up.
void BootMenuLogPages() {
    if (!BootMenu::Requested() || !g_pilot.done) {
        return;
    }
    const uint32_t top = mkw::SectionMgr::Get().Section().TopPage();
    const uint32_t id = mkw::IsGuestPointer(top) ? Memory::Read32(top + 4) : 0xFFFFFFFFu;
    static bool s_raceOver = false;
    static bool s_results = false;
    const mkw::Raceinfo raceinfo = mkw::Raceinfo::Get();
    if (raceinfo.Valid() && raceinfo.RaceStage().Get() == mkw::Raceinfo::kStageFinished) {
        s_raceOver = true;
    }
    if (id != g_pilot.page) {
        g_pilot.page = id;
        RT_LOGF("menu-boot", "page %u up (vtable %08X)%c", id, mkw::IsGuestPointer(top) ? Memory::Read32(top) : 0u, 10);
        // The results: the first page that comes up after the race is over.
        if (Get().target == Target::Results && s_raceOver && !s_results && mkw::IsGuestPointer(top)) {
            s_results = true;
            RT_LOGF("menu-boot", "reached results (page %u)%c", id, 10);
        }
    }
}

// PAD::Clamp(statuses, mode) (PAL 0x801AE7DC, USA 0x801AE73C): Input::Manager::Update (USA 0x8051F47C) runs it
// on its 4 PADStatus (+0x4120, 12 bytes each; +0 buttons, +10 error) right after PADRead. Port 1's status gets
// the menu boot's press here, and reads as connected (as MKW_EXP_PAD1_SCRIPT makes it), before any controller
// copies it.
extern "C" void PAD_Clamp_801ae7dc(CpuContext* ctx) {
    if (BootMenu::Requested()) {
        const uint32_t inputMgr = Memory::Read32(MKW_ADDR(kInputManagerInstance));
        if (mkw::IsGuestPointer(inputMgr) && ctx->gpr[3] == inputMgr + 0x4120) {
            const uint32_t status = ctx->gpr[3];
            if (!g_pilot.done) {
                const uint16_t press = Tick();
                Memory::Write16(status, static_cast<uint16_t>(Memory::Read16(status) | press));
            } else {
                BootMenuLogPages();
            }
            Memory::Write8(status + 10, 0); // PAD_ERR_NONE
        }
    }
    MKW_GUEST_NEXT(801AE7DC)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x801AE7DC, PAD_Clamp_801ae7dc, "PAD_Clamp_801ae7dc");
