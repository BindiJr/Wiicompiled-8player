#include "hle_stubs.h"
#include "env_switches.h"
#include "memory.h"
#include "hle/controller_status_contract.h"
#include "hle/eight_view_counts.h"
#include "input_bindings.h"
#include "motion_trick.h"
#include "runtime_config.h"
#include "simple_controls.h"

#include <algorithm>
#include <cmath>
#include <array>
#include <vector>
#include <chrono>
#include <atomic>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_timer.h>
#include <aurora/pad_cache.h>
#include <dolphin/pad.h>

namespace {

std::atomic<bool> g_rumbleEnabled{true};

bool NativeButtonHeld(SDL_Gamepad* gamepad, uint32_t nativeButton) {
    if (gamepad == nullptr || nativeButton == PAD_NATIVE_BUTTON_INVALID ||
        nativeButton >= SDL_GAMEPAD_BUTTON_COUNT) {
        return false;
    }
    return aurora_GetGamepadButton(gamepad, static_cast<SDL_GamepadButton>(nativeButton));
}

// A digital button bound to L or R has no analog travel of its own. On real
// hardware the click only engages at full depression, so report a full pull.
void FillTriggersHeldByButtons(PADStatus* statuses) {
    if (InputBindings::InputBlocked()) {
        return;
    }
    for (uint32_t port = 0; port < PAD_MAX_CONTROLLERS; ++port) {
        if (statuses[port].err != PAD_ERR_NONE) {
            continue;
        }
        const s32 index = PADGetIndexForPort(port);
        if (index < 0) {
            continue;
        }
        SDL_Gamepad* gamepad = PADGetSDLGamepadForIndex(static_cast<u32>(index));
        if (gamepad == nullptr) {
            continue;
        }
        const auto scan = [&](PADButtonMapping* mappings, u32 count) {
            if (mappings == nullptr) {
                return;
            }
            for (u32 i = 0; i < count; ++i) {
                const PADButtonMapping& mapping = mappings[i];
                if (mapping.padButton != PAD_TRIGGER_L && mapping.padButton != PAD_TRIGGER_R) {
                    continue;
                }
                if (!NativeButtonHeld(gamepad, mapping.nativeButton)) {
                    continue;
                }
                if (mapping.padButton == PAD_TRIGGER_L) {
                    statuses[port].triggerLeft = 255;
                } else {
                    statuses[port].triggerRight = 255;
                }
            }
        };
        u32 count = 0;
        PADButtonMapping* mappings = PADGetButtonMappings(port, &count);
        scan(mappings, count);
        count = 0;
        mappings = PADGetAltButtonMappings(port, &count);
        scan(mappings, count);
    }
}

// The game's own stick handling (docs/8-player/45-dead-zones.md). After PADRead, Input::Manager runs
// the SDK's PAD::Clamp (USA 0x801AE73C) in circle mode: per axis, anything under 15 reads 0 and 15 is
// taken off the rest, then the stick is held to a circle of radius 62 (the C stick: 15 and 50).
// GCNController::UpdateImpl (USA 0x8051BD3C) then turns each main-stick axis into one of 15 steps,
// trunc((62 + v) * 14 / 124), and steers by (step - 7) / 7. So the game wants about ±77 at full tilt,
// not aurora's ±127 (full lock came at 61% of the travel), its 15 stacks on top of our dead zone, and
// the truncation steps left one unit past centre but right only 9 units past it.
// Aurora's stick here has our dead zone and outer edge already applied (adapter.cpp), so this sends
// each main-stick axis as the middle of the step nearest its position: 7 + round(7 u), the same on
// both sides, full lock at 13/14 of the travel past our dead zone. The C stick is only rescaled.
int8_t GameMainStickAxis(int8_t value) {
    const float u = std::clamp(static_cast<float>(value) / 127.f, -1.f, 1.f);
    const long step = std::clamp(7L + std::lround(7.f * u), 0L, 14L);
    if (step == 7) {
        return 0;
    }
    // Middle of the step's range of v; step 14 starts at 62, the circle's edge.
    const long v = step == 14 ? 62L : std::lround(124.f * (static_cast<float>(step) + 0.5f) / 14.f - 62.f);
    return static_cast<int8_t>(v > 0 ? v + 15 : v - 15);
}

int8_t GameSubstickAxis(int8_t value) {
    if (value == 0) {
        return 0;
    }
    const long v = std::lround(std::min(std::fabs(static_cast<float>(value)) / 127.f, 1.f) * 50.f);
    return static_cast<int8_t>(value > 0 ? 15 + v : -15 - v);
}

void WritePadStatus(uint32_t base, const PADStatus& status) {
    const auto guestStatus = PadStatusContract::Encode({
        status.button,
        GameMainStickAxis(status.stickX),
        GameMainStickAxis(status.stickY),
        GameSubstickAxis(status.substickX),
        GameSubstickAxis(status.substickY),
        status.triggerL,
        status.triggerR,
        status.analogA,
        status.analogB,
        status.err,
    });
    uint8_t* dst = Memory::GetPointer(base, guestStatus.size());
    std::memcpy(dst, guestStatus.data(), guestStatus.size());
}

} // namespace

extern "C" bool PAD_HLE_RumbleEnabled()
{
    return g_rumbleEnabled.load(std::memory_order_relaxed);
}

extern "C" void PAD_HLE_SetRumbleEnabled(bool enabled)
{
    g_rumbleEnabled.store(enabled, std::memory_order_relaxed);
}

extern "C" uint32_t PAD__Init_HLE()
{
    return PADInit() ? 1u : 0u;
}
PPC_NATIVE_OVERRIDE(801AF2F0, PAD__Init_HLE, uint32_t, (), ());

// MKW_EXP_SWAP_PAD1_PAD5=1 (testing): for this session only, player 1 reads player 5's controller
// and player 5 reads port 1's (both through the pads 5-8 status builder); nothing is saved. To tell
// whether something follows the controller or the screen. Defined with the pads 5-8 code below.
bool SwapPad1Pad5();
void SwapPad1WithPad5(PADStatus* statuses);
void KeepSlotStatuses(const PADStatus* statuses); // players 5-8's statuses, below
void PadExtraControlMotor(uint32_t extra, uint32_t command); // players 5-12's motors, below
// PadExtraControlMotor's slot for port 1's motor in the MKW_EXP_SWAP_PAD1_PAD5 test: one past the extra players.
inline constexpr uint32_t kSwapMotorSlot = kExtraLocals;

// Port 1's final status of the last PADRead (after bindings and test scripts), which
// MKW_EXTRA_PADS_FROM_PORT1 hands players 5-8.
PADStatus g_port1Status{};

// Reads left of a port's A pulse (PAD_HLE_MaskAButton): the first read A up, the rest A down.
std::array<std::atomic<uint32_t>, PAD_CHANMAX> g_maskAReads{};

// A controller just moved onto a port by the 8-player connect screen (eight_view_menu.cpp) pressed A
// before it was there: its A reads as up once, then as down for the remaining reads, whatever the
// button does, so the game sees one new press even from a quick tap.
extern "C" void PAD_HLE_MaskAButton(uint32_t port, uint32_t reads)
{
    if (port < PAD_CHANMAX) {
        g_maskAReads[port] = reads;
    }
}

// PADRead: gathers every GameCube pad source for the frame and writes the statuses to guest memory.
// MKW_TEST_PADS (testing): 12 virtual controllers, no real ones, so the menus can be driven headless
// with several players (eight_view_menu.cpp's tests). "<read>:<pad>:<BUTTON>[+<BUTTON>],..." presses
// pad 1-12's buttons for 6 reads from that PAD read count (about 60 a second). Pads 1-4 are ports 1-4,
// 5-12 are players 5-12's controllers (and joining sees them as controllers 5-12). Buttons: A B START UP
// DOWN LEFT RIGHT, and OFF / ON: the pad reads as unplugged from that read on, until an ON (for
// testing the reconnect screens). Real controllers are ignored while it's set.
namespace {
constexpr uint16_t kTestPadOff = 0x8000; // (not a GameCube button bit)
constexpr uint16_t kTestPadOn = 0x4000;
struct TestPadEvent {
    uint32_t at = 0, pad = 0;
    uint16_t buttons = 0;
};
const std::vector<TestPadEvent>& TestPadEvents() {
    static const std::vector<TestPadEvent> s_events = [] {
        std::vector<TestPadEvent> events;
        const char* text = EnvSwitches::Get("MKW_TEST_PADS");
        for (const char* p = text; p != nullptr && *p != 0;) {
            char* end = nullptr;
            TestPadEvent e;
            e.at = static_cast<uint32_t>(std::strtoul(p, &end, 10));
            if (end == p || *end != ':') {
                break;
            }
            p = end + 1;
            e.pad = static_cast<uint32_t>(std::strtoul(p, &end, 10));
            if (end == p || *end != ':' || e.pad < 1 || e.pad > PAD_MAX_CONTROLLERS) {
                break;
            }
            p = end + 1;
            while (*p != 0 && *p != ',') {
                const size_t len = std::strcspn(p, "+,");
                const auto is = [&](const char* n) { return std::strlen(n) == len && std::strncmp(p, n, len) == 0; };
                e.buttons |= is("A") ? PAD_BUTTON_A : is("B") ? PAD_BUTTON_B : is("START") ? PAD_BUTTON_START
                           : is("UP") ? PAD_BUTTON_UP : is("DOWN") ? PAD_BUTTON_DOWN : is("LEFT") ? PAD_BUTTON_LEFT
                           : is("RIGHT") ? PAD_BUTTON_RIGHT : is("OFF") ? kTestPadOff : is("ON") ? kTestPadOn : 0;
                p += len;
                if (*p == '+') {
                    ++p;
                }
            }
            events.push_back(e);
            if (*p == ',') {
                ++p;
            }
        }
        return events;
    }();
    return s_events;
}
std::atomic<uint32_t> g_testPadReads{0};
uint16_t TestPadButtons(uint32_t pad) { // pad 0-7
    const uint32_t reads = g_testPadReads.load(std::memory_order_relaxed);
    uint16_t buttons = 0;
    for (const TestPadEvent& e : TestPadEvents()) {
        if (e.pad == pad + 1 && reads >= e.at && reads < e.at + 6) {
            buttons |= e.buttons;
        }
    }
    return buttons & static_cast<uint16_t>(~(kTestPadOff | kTestPadOn));
}
// Which virtual pad is on port (player) 0-11 (MKW_TEST_PADS): pad i on port i until two trade ports
// (PAD_HLE_TradePorts), as real controllers do (docs/8-player/39-controller-rules.md).
std::array<uint32_t, PAD_MAX_CONTROLLERS> g_testPortPad = [] {
    std::array<uint32_t, PAD_MAX_CONTROLLERS> a{};
    for (uint32_t i = 0; i < a.size(); ++i) {
        a[i] = i;
    }
    return a;
}();
// Whether test pad 0-7 is unplugged now (its last OFF / ON event so far was OFF).
bool TestPadUnplugged(uint32_t pad) {
    const uint32_t reads = g_testPadReads.load(std::memory_order_relaxed);
    uint32_t lastAt = 0;
    bool off = false;
    for (const TestPadEvent& e : TestPadEvents()) {
        if (e.pad == pad + 1 && reads >= e.at && e.at >= lastAt && (e.buttons & (kTestPadOff | kTestPadOn)) != 0) {
            lastAt = e.at;
            off = (e.buttons & kTestPadOff) != 0;
        }
    }
    return off;
}
} // namespace

// Whether MKW_TEST_PADS unplugs a pad at some point (boot_race.cpp then keeps the game's own
// disconnect check, which test boots otherwise turn off).
extern "C" bool PAD_HLE_TestPadsUnplug() {
    for (const TestPadEvent& e : TestPadEvents()) {
        if ((e.buttons & kTestPadOff) != 0) {
            return true;
        }
    }
    return false;
}

extern "C" bool PAD_HLE_TestPadsActive() { return EnvSwitches::Get("MKW_TEST_PADS") != nullptr; }

// Solo testing (F10 "8 players" > "Solo testing", Config.toml [eight_player] solo_testing; MKW_SOLO_TESTING
// =1/0 wins for a run): one person tests the multiplayer menus and races. Ports 2-4 and players 5-8's
// slots read as connected controllers that press nothing, except what the menus press for them
// (PAD_HLE_SoloPress: the connect screen's joins, each select page's pick once player 1 has picked,
// eight_view_menu.cpp); in races the CPU drives players 2-8 (boot_race.cpp, eight_view_mode.cpp). Port 1
// stays the real controller. Off while MKW_TEST_PADS scripts every pad.
bool EightPlayerSettingSoloTesting(); // split_screen_experiment.cpp
bool EightViewRaceActive(); // eight_view_mode.cpp
static bool SoloRaceRunning(); // below
// Solo testing as set now (F10 or MKW_SOLO_TESTING), before a race's latch.
extern "C" bool PAD_HLE_SoloTestingSetting() {
    static const bool s_testPads = EnvSwitches::Get("MKW_TEST_PADS") != nullptr;
    if (s_testPads) {
        return false;
    }
    static const int s_env = [] {
        const char* v = EnvSwitches::Get("MKW_SOLO_TESTING");
        return v == nullptr || *v == 0 ? -1 : (std::strcmp(v, "0") == 0 ? 0 : 1);
    }();
    return s_env >= 0 ? s_env == 1 : EightPlayerSettingSoloTesting();
}
// In effect: a race keeps what it started with (the IsCPU hooks ask on every logic step, so turning it
// off or on in F10 mid-race would hand human karts to the CPU, or the CPU's to nobody, on the spot;
// docs/8-player/44-technical-audit.md D5). The menus follow the setting at once.
extern "C" bool PAD_HLE_SoloTesting() {
    static std::atomic<int> s_race{-1}; // the race's (-1: not racing)
    const bool setting = PAD_HLE_SoloTestingSetting();
    bool on = setting;
    if (!SoloRaceRunning() && !EightViewRaceActive()) {
        s_race.store(-1, std::memory_order_relaxed);
    } else {
        int expected = -1;
        s_race.compare_exchange_strong(expected, setting ? 1 : 0, std::memory_order_relaxed);
        on = s_race.load(std::memory_order_relaxed) == 1;
    }
    // One line whenever it turns on or off (and the first answer), so a playtest log says whether solo
    // testing was in effect and where from.
    static std::atomic<int> s_logged{-1};
    if (s_logged.exchange(on ? 1 : 0, std::memory_order_relaxed) != (on ? 1 : 0)) {
        const char* env = EnvSwitches::Get("MKW_SOLO_TESTING");
        std::fprintf(stderr, "[pad] solo testing %s (%s)\n", on ? "on" : "off",
            env != nullptr && *env != 0 ? "MKW_SOLO_TESTING" : "F10 setting");
    }
    return on;
}
// Solo testing's own player (MKW_SOLO_PLAYER=1..8, else 1): in races the real controller (port 1) drives
// that player's kart and the CPU drives player 1's, so one person can race as any player (user, Dec 5,
// 2026: to win a cup as a bottom-screen player; Dec 6: players 2-4 in the game's own 2-4 player modes).
// The menus stay on port 1.
// F10 "Drive as player" ([eight_player] solo_player) chooses it; MKW_SOLO_PLAYER wins for a run. Taken
// when a race starts and kept for it: the race's karts get their holders then (a change applies from
// the next race).
uint32_t EightPlayerSettingSoloPlayer(); // split_screen_experiment.cpp
extern "C" bool EightViewRacePlayerLocal(int32_t player); // boot_race.cpp
// A race is running (any race, 8-view or not): RaceScene::OnCalc ran in the last quarter second
// (PAD_HLE_NoteRaceTick, split_screen_experiment.cpp).
static std::atomic<uint64_t> g_soloRaceTickMs{0};
extern "C" void PAD_HLE_NoteRaceTick() { g_soloRaceTickMs.store(SDL_GetTicks(), std::memory_order_relaxed); }
static bool SoloRaceRunning() {
    const uint64_t last = g_soloRaceTickMs.load(std::memory_order_relaxed);
    return last != 0 && SDL_GetTicks() - last < 250;
}
extern "C" int32_t PAD_HLE_SoloPlayer() {
    if (!PAD_HLE_SoloTesting()) {
        return 1;
    }
    static const int s_env = [] {
        const char* v = EnvSwitches::Get("MKW_SOLO_PLAYER");
        return v != nullptr && *v != 0 ? std::atoi(v) : 0;
    }();
    const int wanted = s_env != 0 ? s_env : static_cast<int>(EightPlayerSettingSoloPlayer());
    // (A player the race doesn't have as a local racer, say 3 in a 2 player race: player 1.)
    const int32_t now = wanted >= 2 && wanted <= static_cast<int>(kMaxLocals) && EightViewRacePlayerLocal(wanted) ? wanted : 1;
    static std::atomic<int32_t> s_race{0}; // the race's (0: not racing)
    if (!SoloRaceRunning() && !EightViewRaceActive()) {
        s_race.store(0, std::memory_order_relaxed);
        return now;
    }
    int32_t expected = 0;
    s_race.compare_exchange_strong(expected, now, std::memory_order_relaxed);
    return s_race.load(std::memory_order_relaxed);
}
namespace {
std::array<std::atomic<uint16_t>, PAD_MAX_CONTROLLERS> g_soloButtons{};
std::array<std::atomic<uint32_t>, PAD_MAX_CONTROLLERS> g_soloReads{};
} // namespace
// Solo testing: player slot `slot` (1-7: ports 2-4, then players 5-8) holds `buttons` for `reads` pad reads.
extern "C" void PAD_HLE_SoloPress(uint32_t slot, uint16_t buttons, uint32_t reads) {
    if (slot == 0 || slot >= PAD_MAX_CONTROLLERS) {
        return;
    }
    g_soloButtons[slot].store(buttons, std::memory_order_relaxed);
    g_soloReads[slot].store(reads, std::memory_order_relaxed);
}

// Ports (players) `from` and `to` (0-7) trade controllers: the one on `from` goes to `to` and the one on
// `to`, if any, to `from` (with MKW_TEST_PADS, the virtual pads trade). The one way the game moves a
// controller (controller rules, docs/8-player/39-controller-rules.md); lights follow.
extern "C" void PAD_HLE_TradePorts(uint32_t from, uint32_t to)
{
    if (from >= PAD_MAX_CONTROLLERS || to >= PAD_MAX_CONTROLLERS || from == to) {
        return;
    }
    if (PAD_HLE_TestPadsActive()) {
        std::swap(g_testPortPad[from], g_testPortPad[to]);
        // (Logged for the headless tests, Launcher/Test-ControllerRules.ps1: which test pad is on ports 1-8.)
        std::fprintf(stderr, "[pad] test pads on ports 1-8: %u %u %u %u %u %u %u %u\n", g_testPortPad[0] + 1,
                     g_testPortPad[1] + 1, g_testPortPad[2] + 1, g_testPortPad[3] + 1, g_testPortPad[4] + 1,
                     g_testPortPad[5] + 1, g_testPortPad[6] + 1, g_testPortPad[7] + 1);
        return;
    }
    const s32 moving = PADGetIndexForPort(from);
    const s32 other = PADGetIndexForPort(to);
    if (moving >= 0) {
        PADSetPortForIndex(static_cast<u32>(moving), to); // (a swap: `other` goes to `from`)
    } else if (other >= 0) {
        PADSetPortForIndex(static_cast<u32>(other), from);
    }
}

// The virtual pad on port 0-7 (MKW_TEST_PADS), for the menus' PortPadIndex.
extern "C" int32_t PAD_HLE_TestPortPad(uint32_t port)
{
    return port < PAD_MAX_CONTROLLERS ? static_cast<int32_t>(g_testPortPad[port]) : -1;
}

void EightViewRouteRead(PADStatus* statuses); // eight_view_menu.cpp (menu_texts.part.h)
void PAD_HLE_TriggerFeel(PADStatus* statuses); // trigger_feel.cpp
void PAD_HLE_HealthOnRead(const PADStatus* statuses); // pad_health.cpp: connection log (MKW_PAD_HEALTH)

extern "C" uint32_t PAD__Read_HLE(uint32_t statusPtr)
{
    if (statusPtr == 0) {
        return 0;
    }

    // Ports 1-4 (the guest's), then player slots 5-8 (players 5-8, kept for PAD_HLE_ExtraStatus).
    PADStatus statuses[PAD_MAX_CONTROLLERS]{};
    uint32_t rumbleMask = PADRead(statuses);
    PADReadSlots(PAD_CHANMAX, PAD_MAX_CONTROLLERS - PAD_CHANMAX, statuses + PAD_CHANMAX);

    FillTriggersHeldByButtons(statuses);
    InputBindings::Apply(statuses);
    MotionTrick::Apply(statuses);
    SwapPad1WithPad5(statuses);
    for (uint32_t i = 0; i < PAD_CHANMAX; ++i) {
        const uint32_t pulse = g_maskAReads[i].load(std::memory_order_relaxed);
        if (pulse > 0) {
            g_maskAReads[i].fetch_sub(1, std::memory_order_relaxed);
            static constexpr uint32_t kPulseReads = 5;
            if (pulse == kPulseReads) {
                statuses[i].button &= static_cast<u16>(~PAD_BUTTON_A);
            } else {
                statuses[i].button |= PAD_BUTTON_A;
            }
        }
    }
    // MKW_EXP_PAD_HOLD_A=1 (testing): port 1 is connected, taps A for the first 600 reads (so prompts
    // that want a fresh press see one), then holds it, to check the input path without a controller.
    static const bool s_holdA = EnvSwitches::Get("MKW_EXP_PAD_HOLD_A") != nullptr;
    static uint32_t s_reads = 0;
    if (s_holdA) {
        ++s_reads;
        statuses[0].err = PAD_ERR_NONE;
        if (s_reads > 600 || (s_reads / 15) % 2 == 0) {
            statuses[0].button |= PAD_BUTTON_A;
        }
    }

    // MKW_EXP_PAD1_SCRIPT=<read>:<button>,... (testing): port 1 presses each button for 6 reads
    // starting at that read count, to drive the menus without a controller. Buttons: A B START UP
    // DOWN LEFT RIGHT.
    static const char* s_script = EnvSwitches::Get("MKW_EXP_PAD1_SCRIPT");
    static uint32_t s_scriptReads = 0;
    if (s_script != nullptr) {
        ++s_scriptReads;
        statuses[0].err = PAD_ERR_NONE;
        for (const char* p = s_script; *p != 0;) {
            char* end = nullptr;
            const unsigned long at = std::strtoul(p, &end, 10);
            if (end == p || *end != ':') {
                break;
            }
            const char* name = end + 1;
            size_t len = std::strcspn(name, ",");
            if (s_scriptReads >= at && s_scriptReads < at + 6) {
                const auto is = [&](const char* n) { return std::strlen(n) == len && std::strncmp(name, n, len) == 0; };
                statuses[0].button |= is("A")       ? PAD_BUTTON_A
                                      : is("B")     ? PAD_BUTTON_B
                                      : is("START") ? PAD_BUTTON_START
                                      : is("UP")    ? PAD_BUTTON_UP
                                      : is("DOWN")  ? PAD_BUTTON_DOWN
                                      : is("LEFT")  ? PAD_BUTTON_LEFT
                                      : is("RIGHT") ? PAD_BUTTON_RIGHT
                                                    : 0;
            }
            p = name + len + (name[len] == ',' ? 1 : 0);
        }
    }

    if (PAD_HLE_TestPadsActive()) {
        g_testPadReads.fetch_add(1, std::memory_order_relaxed);
        for (uint32_t i = 0; i < PAD_MAX_CONTROLLERS; ++i) {
            statuses[i] = {};
            const uint32_t pad = g_testPortPad[i];
            statuses[i].err = TestPadUnplugged(pad) ? PAD_ERR_NO_CONTROLLER : PAD_ERR_NONE;
            statuses[i].button = TestPadUnplugged(pad) ? 0 : TestPadButtons(pad);
        }
    }
    if (PAD_HLE_SoloTesting()) {
        const uint32_t own = static_cast<uint32_t>(PAD_HLE_SoloPlayer() - 1);
        // (Players 5-8 are pads only in an 8-view race; players 2-4 are ports in any race.)
        const bool racing = own >= 1 && (own >= PAD_CHANMAX ? EightViewRaceActive() : SoloRaceRunning());
        for (uint32_t i = 1; i < PAD_MAX_CONTROLLERS; ++i) {
            if (racing && i == own) {
                statuses[i] = statuses[0]; // the real controller drives the solo player's kart
                continue;
            }
            statuses[i] = {};
            statuses[i].err = PAD_ERR_NONE;
            const uint32_t left = g_soloReads[i].load(std::memory_order_relaxed);
            if (left > 0) {
                g_soloReads[i].store(left - 1, std::memory_order_relaxed);
                statuses[i].button = g_soloButtons[i].load(std::memory_order_relaxed);
            }
        }
    }
    SimpleControls::ApplyTestInput(statuses); // test switches MKW_TEST_STICK / MKW_TEST_TRIGGER (simple_controls.cpp)
    PAD_HLE_TriggerFeel(statuses); // L / R press at the click, as on a GameCube pad (trigger_feel.cpp)
    SimpleControls::Apply(statuses); // players on Simple controls, in a race (simple_controls.cpp)
    // When each port's pad comes and goes, in ms on SDL's clock (aurora logs the removal on the same one),
    // to see where the time goes between a pad turning off and the reconnect screen.
    static std::array<int8_t, PAD_MAX_CONTROLLERS> s_present{};
    for (uint32_t i = 0; i < PAD_MAX_CONTROLLERS; ++i) {
        const int8_t present = statuses[i].err == PAD_ERR_NO_CONTROLLER ? 1 : 2;
        if (s_present[i] != 0 && s_present[i] != present) {
            std::fprintf(stderr, "[pad] port %u: pad %s at %llu ms\n", i + 1, present == 2 ? "present" : "gone",
                         static_cast<unsigned long long>(SDL_GetTicks()));
        }
        s_present[i] = present;
    }
    EightViewRouteRead(statuses); // title / join / take-over presses onto their player's port (eight_view_menu.cpp)
    g_port1Status = statuses[0]; // for MKW_EXTRA_PADS_FROM_PORT1
    KeepSlotStatuses(statuses);
    PAD_HLE_HealthOnRead(statuses);
    try {
        for (uint32_t i = 0; i < PAD_CHANMAX; ++i) {
            WritePadStatus(statusPtr + static_cast<uint32_t>(i * PadStatusContract::kGuestStatusSize),
                           statuses[i]);
        }
    } catch (const Memory::AccessViolation&) {
        return 0;
    }

    return rumbleMask;
}
PPC_NATIVE_OVERRIDE(801AF44C, PAD__Read_HLE, uint32_t, (uint32_t statusPtr), (statusPtr));

extern "C" uint32_t PAD__Reset_HLE(uint32_t mask)
{
    return PADReset(mask) ? 1u : 0u;
}
PPC_NATIVE_OVERRIDE(801AF0DC, PAD__Reset_HLE, uint32_t, (uint32_t mask), (mask));

extern "C" uint32_t PAD__Recalibrate_HLE(uint32_t mask)
{
    return PADRecalibrate(mask) ? 1u : 0u;
}
PPC_NATIVE_OVERRIDE(801AF1E4, PAD__Recalibrate_HLE, uint32_t, (uint32_t mask), (mask));

extern "C" void PAD__ControlMotor_HLE(int32_t chan, uint32_t command)
{
    if (command == PAD_MOTOR_RUMBLE && !g_rumbleEnabled.load(std::memory_order_relaxed)) {
        command = PAD_MOTOR_STOP;
    }
    // Players 5-8's controllers have channels 4-7 (eight_view_mode.cpp keeps them at GCNController
    // +0x9C), and the game's own rumble code ends here with that channel, as for ports 1-4. aurora only
    // knows ports 0-3, so channels 4-7 go to players 5-8's pads (docs/8-player/19-rumble.md).
    if (chan >= static_cast<int32_t>(kNativeLocals) && chan < static_cast<int32_t>(kMaxLocals)) {
        PadExtraControlMotor(static_cast<uint32_t>(chan) - kNativeLocals, command);
        return;
    }
    if (chan == 0 && SwapPad1Pad5()) {
        PadExtraControlMotor(kSwapMotorSlot, command); // MKW_EXP_SWAP_PAD1_PAD5: player 1's motor is on pad 5's controller
        return;
    }
    PADControlMotor(chan, command);
}
PPC_NATIVE_OVERRIDE_VOID(801AF908, PAD__ControlMotor_HLE, (int32_t chan, uint32_t command), (chan, command));

// ---- Players 5-8 (8-player mode) ---------------------------------------------------------------
// Players 5-8 are aurora's player slots 5-8 (PAD_MAX_CONTROLLERS is 8; slots 1-4 are the console's
// ports): the same controller rules (a controller's port is its player number, docs/8-player/
// 39-controller-rules.md), the same F10 mappings, dead zones, keyboard bindings, expressions and motion tricks as players 1-4.
// PADRead reads the 4 ports; PAD__Read_HLE reads slots 5-8 in the same pass (PADReadSlots), runs all
// 8 through the same steps and keeps them (g_slotStatus) for the 8-player code (PAD_HLE_ExtraStatus).
// The guest's PADRead buffer still gets ports 1-4 only.
//
// MKW_EXTRA_PADS_FROM_PORT1=1 feeds players 5-8 from player 1's pad, for testing with one pad.

// The face button that plays the GameCube's A, B, X or Y (padButton) on this pad, by its printed
// label: on a Nintendo-style pad (Switch Pro, 8BitDo in Switch mode: SDL face style "bayx") A is
// the right button and B the bottom one, on an Xbox pad A is the bottom one. A pad whose buttons
// carry no letters (PlayStation's cross/circle/square/triangle, or unknown) uses the Xbox positions.
// One rule for ports 1-4 (settings_overlay.cpp, ApplyLabelMatchedRaceDefaults) and pads 5-8
// (the same defaults, now through aurora on slots 5-8), so a pad gets the same layout whichever
// player it lands on.
SDL_GamepadButton PAD_HLE_LabelFaceButton(SDL_Gamepad* gamepad, uint16_t padButton) {
    SDL_GamepadButtonLabel label = SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN;
    SDL_GamepadButton position = SDL_GAMEPAD_BUTTON_INVALID;
    switch (padButton) {
    case PAD_BUTTON_A: label = SDL_GAMEPAD_BUTTON_LABEL_A; position = SDL_GAMEPAD_BUTTON_SOUTH; break;
    case PAD_BUTTON_B: label = SDL_GAMEPAD_BUTTON_LABEL_B; position = SDL_GAMEPAD_BUTTON_EAST; break;
    case PAD_BUTTON_X: label = SDL_GAMEPAD_BUTTON_LABEL_X; position = SDL_GAMEPAD_BUTTON_WEST; break;
    case PAD_BUTTON_Y: label = SDL_GAMEPAD_BUTTON_LABEL_Y; position = SDL_GAMEPAD_BUTTON_NORTH; break;
    default: return SDL_GAMEPAD_BUTTON_INVALID;
    }
    for (const SDL_GamepadButton b : {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST,
                                      SDL_GAMEPAD_BUTTON_NORTH}) {
        if (aurora_GetGamepadButtonLabel(gamepad, b) == label) {
            return b;
        }
    }
    return position;
}


namespace {
std::mutex g_slotMutex;
std::array<PADStatus, PAD_MAX_CONTROLLERS> g_slotStatus = [] {
    std::array<PADStatus, PAD_MAX_CONTROLLERS> s{};
    for (PADStatus& status : s) {
        status.err = PAD_ERR_NO_CONTROLLER;
    }
    return s;
}();

PADStatus SlotStatus(uint32_t slot) {
    std::lock_guard lock(g_slotMutex);
    return g_slotStatus[slot];
}

// Aurora controller index of player 5-8's controller (extra = 0-3): the one on slot 5+extra, or -1
// (MKW_TEST_PADS: the virtual pad there).
int32_t ExtraPadIndex(uint32_t extra) {
    if (extra >= kExtraLocals) {
        return -1;
    }
    return PAD_HLE_TestPadsActive() ? PAD_HLE_TestPortPad(PAD_CHANMAX + extra) : PADGetIndexForPort(PAD_CHANMAX + extra);
}
} // namespace

void KeepSlotStatuses(const PADStatus* statuses) {
    std::lock_guard lock(g_slotMutex);
    for (uint32_t slot = 0; slot < PAD_MAX_CONTROLLERS; ++slot) {
        g_slotStatus[slot] = statuses[slot];
    }
}

bool SwapPad1Pad5() {
    static const bool on = [] {
        const bool v = EnvSwitches::Get("MKW_EXP_SWAP_PAD1_PAD5") != nullptr;
        if (v) {
            std::fputs("[pad] MKW_EXP_SWAP_PAD1_PAD5: player 1 and player 5 swap controllers", stderr);
            std::fputc(10, stderr);
        }
        return v;
    }();
    return on;
}

void SwapPad1WithPad5(PADStatus* statuses) {
    if (SwapPad1Pad5()) {
        std::swap(statuses[0], statuses[PAD_CHANMAX]);
    }
}

// ---- Players 5-8's motors --------------------------------------------------------------------------
// PAD::ControlMotor for channels 4-7 (PAD__ControlMotor_HLE): the same command goes to the controller
// that player drives with (slot 5-8), through aurora's own motor code for that controller
// (PADControlMotorForIndex: GameCube on/off, the controller's intensity, stop handling as for ports
// 1-4). The controller left running is remembered, so it can be stopped when the player's controller
// changes, when vibration is switched off, or when the race ends (PAD_HLE_StopExtraMotors).
// MKW_EXP_RUMBLE_LOG=1 logs every motor command for channels 4-7 (for headless tests).
namespace {
std::mutex g_extraMotorMutex;
// Players 5-12, then [kSwapMotorSlot] = player 1 swapped onto pad 5; 0 = none. By SDL instance id, not SDL_Gamepad*:
// a pad that went and was closed may have its address taken by the next pad opened, which would then be
// stopped in its place (audit B2/B5, docs/8-player/44-technical-audit.md).
std::array<SDL_JoystickID, kExtraLocals + 1> g_extraMotorPad{};

SDL_JoystickID IdOf(SDL_Gamepad* gamepad) { return gamepad != nullptr ? aurora_GetGamepadID(gamepad) : 0; }

// The aurora index of an open controller now (indices shift as controllers come and go), or -1.
int32_t IndexOfGamepad(SDL_JoystickID id) {
    for (u32 i = 0; id != 0 && i < 64; ++i) {
        SDL_Gamepad* at = PADGetSDLGamepadForIndex(i);
        if (at == nullptr) {
            break;
        }
        if (IdOf(at) == id) {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

void StopMotorLocked(size_t slot) {
    const int32_t index = IndexOfGamepad(g_extraMotorPad[slot]);
    if (index >= 0) {
        PADControlMotorForIndex(static_cast<u32>(index), PAD_MOTOR_STOP_HARD);
    }
    g_extraMotorPad[slot] = 0;
}
} // namespace

// extra = 0-7 for players 5-12 (motor channels 4-11); kSwapMotorSlot = port 1's motor while MKW_EXP_SWAP_PAD1_PAD5
// gives player 1 pad 5's controller.
void PadExtraControlMotor(uint32_t extra, uint32_t command) {
    if (extra > kSwapMotorSlot) {
        return;
    }
    int32_t index = -1;
    if (extra == kSwapMotorSlot) {
        index = ExtraPadIndex(0);
    } else if (extra == 0 && SwapPad1Pad5()) {
        index = PADGetIndexForPort(0);
    } else {
        index = ExtraPadIndex(extra);
    }
    SDL_Gamepad* gamepad = index >= 0 ? PADGetSDLGamepadForIndex(static_cast<u32>(index)) : nullptr;
    const SDL_JoystickID id = IdOf(gamepad);
    {
        std::lock_guard lock(g_extraMotorMutex);
        if (g_extraMotorPad[extra] != 0 && g_extraMotorPad[extra] != id) {
            StopMotorLocked(extra); // the player's controller changed while it was rumbling
        }
        if (gamepad != nullptr) {
            PADControlMotorForIndex(static_cast<u32>(index), command);
        }
        g_extraMotorPad[extra] = command == PAD_MOTOR_RUMBLE ? id : 0;
    }
    static const bool s_log = EnvSwitches::Get("MKW_EXP_RUMBLE_LOG") != nullptr;
    if (s_log) {
        std::fprintf(stderr, "[pad] motor %s %u cmd %u -> controller %d%s\n", extra == kSwapMotorSlot ? "port" : "player",
                     extra == kSwapMotorSlot ? 1u : extra + 5u, command, index, gamepad != nullptr ? "" : " (none)");
    }
}

// Stops every player 5-8 controller left rumbling (vibration switched off, race over, shutdown).
extern "C" void PAD_HLE_StopExtraMotors()
{
    std::lock_guard lock(g_extraMotorMutex);
    for (size_t slot = 0; slot < g_extraMotorPad.size(); ++slot) {
        if (g_extraMotorPad[slot] != 0) {
            StopMotorLocked(slot);
        }
    }
}

// Player 5-8's status (extra = 0-3) from the last read. False (status err set) when no pad is there.
extern "C" bool PAD_HLE_ExtraStatus(uint32_t extra, PADStatus* status)
{
    *status = {};
    status->err = PAD_ERR_NO_CONTROLLER;
    if (extra >= kExtraLocals) {
        return false;
    }
    // Test switch: MKW_EXP_PAD5_HOLD=1 gives player 5 a pad that always holds A (accelerate) and L
    // (item), so a held item trails behind the kart, without a controller.
    static const bool s_hold = EnvSwitches::Get("MKW_EXP_PAD5_HOLD") != nullptr;
    if (s_hold && extra == 0) {
        // L is released for half a second every 4 s, so each new item is picked up by a fresh press
        // and then held.
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now().time_since_epoch()).count();
        const bool itemHeld = (ms % 4000) < 3500;
        status->button = static_cast<u16>(PAD_BUTTON_A | (itemHeld ? PAD_TRIGGER_L : 0));
        status->triggerL = itemHeld ? 255 : 0;
        status->err = PAD_ERR_NONE;
        return true;
    }
    static const bool s_fromPort1 = [] {
        const char* v = EnvSwitches::Get("MKW_EXTRA_PADS_FROM_PORT1");
        return v != nullptr && std::strcmp(v, "0") != 0;
    }();
    if (s_fromPort1) {
        static bool s_logged1 = false;
        if (!s_logged1) {
            s_logged1 = true;
            std::fputs("[pad] players 5-8 mirror player 1's status (MKW_EXTRA_PADS_FROM_PORT1)", stderr);
            std::fputc(10, stderr);
        }
        *status = g_port1Status;
        return status->err == PAD_ERR_NONE;
    }
    *status = SlotStatus(PAD_CHANMAX + extra);
    if (!PAD_HLE_TestPadsActive()) {
        const int32_t index = ExtraPadIndex(extra);
        static std::array<int32_t, kExtraLocals> s_logged = [] {
            std::array<int32_t, kExtraLocals> a{};
            a.fill(-2);
            return a;
        }();
        if (s_logged[extra] != index) {
            s_logged[extra] = index;
            const char* name = index >= 0 ? PADGetNameForControllerIndex(static_cast<u32>(index)) : nullptr;
            std::fprintf(stderr, "[pad] player %u: %s\n", extra + 5,
                         index < 0 ? "no pad" : (name != nullptr ? name : "pad"));
        }
    }
    return status->err == PAD_ERR_NONE;
}

// Whether controller <index> (aurora's controller order) has A down. A controller on a player slot
// reads as that player (their mapping); one on none (a ninth controller) by its printed label. For the
// 8-player connect screen (eight_view_menu.cpp), where whichever controller presses A next becomes the
// next player.
extern "C" bool PAD_HLE_ControllerAHeld(uint32_t index)
{
    if (PAD_HLE_TestPadsActive()) {
        return index < 8 && !TestPadUnplugged(index) && (TestPadButtons(index) & PAD_BUTTON_A) != 0;
    }
    for (uint32_t slot = 0; slot < PAD_MAX_CONTROLLERS; ++slot) {
        if (PADGetIndexForPort(slot) == static_cast<s32>(index)) {
            const PADStatus status = SlotStatus(slot);
            return status.err == PAD_ERR_NONE && (status.button & PAD_BUTTON_A) != 0;
        }
    }
    SDL_Gamepad* gamepad = PADGetSDLGamepadForIndex(index);
    return gamepad != nullptr && !InputBindings::InputBlocked() &&
           aurora_GetGamepadButton(gamepad, PAD_HLE_LabelFaceButton(gamepad, PAD_BUTTON_A));
}

// Writes player 5-8's status (extra = 0-3) into a guest PADStatus at guestStatus, in the layout the
// game's PADRead buffer uses. Returns the status error code (0 ok, -1 no controller).
extern "C" int32_t PAD_HLE_WriteExtraStatus(uint32_t extra, uint32_t guestStatus)
{
    PADStatus status{};
    PAD_HLE_ExtraStatus(extra, &status);
    try {
        WritePadStatus(guestStatus, status);
    } catch (const Memory::AccessViolation&) {
        return PAD_ERR_NO_CONTROLLER;
    }
    return status.err;
}

// Puts controller <index> on player 5-8's slot (extra = 0-3), as F10's player rows and the connect
// screen's joining do for ports 1-4: a swap (PADSetPortForIndex), the slot's controller goes to the
// chosen one's old port. -2 leaves the player with none (PADClearPort).
extern "C" void PAD_HLE_SetExtraPadChoice(uint32_t extra, int32_t choice)
{
    if (extra >= kExtraLocals) {
        return;
    }
    if (PAD_HLE_TestPadsActive()) {
        for (uint32_t port = 0; choice >= 0 && port < PAD_MAX_CONTROLLERS; ++port) {
            if (g_testPortPad[port] == static_cast<uint32_t>(choice)) {
                PAD_HLE_TradePorts(port, PAD_CHANMAX + extra);
                break;
            }
        }
        return;
    }
    if (choice >= 0) {
        PADSetPortForIndex(static_cast<u32>(choice), PAD_CHANMAX + extra);
    } else if (choice == -2) {
        PADClearPort(PAD_CHANMAX + extra);
    }
}

// The aurora controller index player 5-8 currently uses, or -1.
extern "C" int32_t PAD_HLE_GetExtraPadIndex(uint32_t extra)
{
    return ExtraPadIndex(extra);
}
