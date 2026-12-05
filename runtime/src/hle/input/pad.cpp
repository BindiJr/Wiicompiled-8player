#include "hle_stubs.h"
#include "memory.h"
#include "hle/controller_status_contract.h"
#include "input_bindings.h"
#include "motion_trick.h"
#include "runtime_config.h"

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
    for (uint32_t port = 0; port < PAD_CHANMAX; ++port) {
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

void WritePadStatus(uint32_t base, const PADStatus& status) {
    const auto guestStatus = PadStatusContract::Encode({
        status.button,
        status.stickX,
        status.stickY,
        status.substickX,
        status.substickY,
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
void SwapPad1WithPad5(PADStatus& port1);
void PadExtraControlMotor(uint32_t extra, uint32_t command); // players 5-8's motors, below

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
// MKW_TEST_PADS (testing): 8 virtual controllers, no real ones, so the menus can be driven headless
// with several players (eight_view_menu.cpp's tests). "<read>:<pad>:<BUTTON>[+<BUTTON>],..." presses
// pad 1-8's buttons for 6 reads from that PAD read count (about 60 a second). Pads 1-4 are ports 1-4,
// 5-8 are players 5-8's controllers (and joining sees them as controllers 5-8). Buttons: A B START UP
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
        const char* text = std::getenv("MKW_TEST_PADS");
        for (const char* p = text; p != nullptr && *p != 0;) {
            char* end = nullptr;
            TestPadEvent e;
            e.at = static_cast<uint32_t>(std::strtoul(p, &end, 10));
            if (end == p || *end != ':') {
                break;
            }
            p = end + 1;
            e.pad = static_cast<uint32_t>(std::strtoul(p, &end, 10));
            if (end == p || *end != ':' || e.pad < 1 || e.pad > 8) {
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

extern "C" bool PAD_HLE_TestPadsActive() { return std::getenv("MKW_TEST_PADS") != nullptr; }

extern "C" uint32_t PAD__Read_HLE(uint32_t statusPtr)
{
    if (statusPtr == 0) {
        return 0;
    }

    PADStatus statuses[PAD_CHANMAX]{};
    uint32_t rumbleMask = PADRead(statuses);

    FillTriggersHeldByButtons(statuses);
    InputBindings::Apply(statuses);
    MotionTrick::Apply(statuses);
    SwapPad1WithPad5(statuses[0]);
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
    static const bool s_holdA = std::getenv("MKW_EXP_PAD_HOLD_A") != nullptr;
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
    static const char* s_script = std::getenv("MKW_EXP_PAD1_SCRIPT");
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
        for (uint32_t i = 0; i < 4; ++i) {
            statuses[i] = {};
            statuses[i].err = TestPadUnplugged(i) ? PAD_ERR_NO_CONTROLLER : PAD_ERR_NONE;
            statuses[i].button = TestPadUnplugged(i) ? 0 : TestPadButtons(i);
        }
    }
    g_port1Status = statuses[0]; // for MKW_EXTRA_PADS_FROM_PORT1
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
    if (chan >= 4 && chan < 8) {
        PadExtraControlMotor(static_cast<uint32_t>(chan - 4), command);
        return;
    }
    if (chan == 0 && SwapPad1Pad5()) {
        PadExtraControlMotor(4, command); // MKW_EXP_SWAP_PAD1_PAD5: player 1's motor is on pad 5's controller
        return;
    }
    PADControlMotor(chan, command);
}
PPC_NATIVE_OVERRIDE_VOID(801AF908, PAD__ControlMotor_HLE, (int32_t chan, uint32_t command), (chan, command));

// ---- Pads 5-8 (8-player mode) -----------------------------------------------------------------
// Aurora maps SDL gamepads to the 4 GameCube ports only. For players 5-8 the runtime takes the
// connected gamepads that no port 1-4 uses, in aurora's controller order, and builds a PADStatus
// for each itself, with the same label-matched Xbox layout ports 1-4 get by default (A accelerate,
// B / RT brake and drift, LT item, X / View look behind, RB / D-pad up trick). The guest's PADRead
// buffer is untouched; the 8-player code asks for these statuses (PAD_HLE_ExtraStatus).
//
// MKW_EXTRA_PADS_FROM_PORT1=1 feeds players 5-8 from player 1's pad, for testing with one pad.

// The face button that plays the GameCube's A, B, X or Y (padButton) on this pad, by its printed
// label: on a Nintendo-style pad (Switch Pro, 8BitDo in Switch mode: SDL face style "bayx") A is
// the right button and B the bottom one, on an Xbox pad A is the bottom one. A pad whose buttons
// carry no letters (PlayStation's cross/circle/square/triangle, or unknown) uses the Xbox positions.
// One rule for ports 1-4 (settings_overlay.cpp, ApplyLabelMatchedRaceDefaults) and pads 5-8
// (BuildStatus), so a pad gets the same layout whichever player it lands on.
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

// Same scale and dead zone as aurora's ports 1-4 (adapter.cpp to_stick: +-127). The game's own
// PAD::Clamp then runs on it (eight_view_mode.cpp), as Input::Manager::Update does for ports 1-4.
// (This mirrors aurora's default mapping; F10 rebinds for ports 1-4 don't reach pads 5-8 yet.)
int16_t AxisToStick(int16_t value, bool invert) {
    // As aurora's input bindings (binding.cpp contribution, adapter.cpp to_stick): the axis as -1..1,
    // a hard cut inside the dead zone (8000, aurora's default) with no rescale, then x127.
    constexpr float kDeadzone = 8000.0f / 32767.0f;
    float v = value >= 0 ? static_cast<float>(value) / 32767.0f : static_cast<float>(value) / 32768.0f;
    if (invert) {
        v = -v;
    }
    if (std::fabs(v) <= kDeadzone) {
        return 0;
    }
    return static_cast<int16_t>(std::clamp(std::lround(std::clamp(v, -1.0f, 1.0f) * 127.0f), -127l, 127l));
}

uint8_t AxisToTrigger(int16_t value) {
    return static_cast<uint8_t>(std::clamp(static_cast<int>(value) * 255 / 32767, 0, 255));
}

void BuildStatus(SDL_Gamepad* gamepad, PADStatus& status) {
    status = {};
    const auto held = [&](SDL_GamepadButton b) { return aurora_GetGamepadButton(gamepad, b); };
    uint16_t buttons = 0;
    // Face buttons by their printed label, not position (PAD_HLE_LabelFaceButton).
    for (const uint16_t face : {PAD_BUTTON_A, PAD_BUTTON_B, PAD_BUTTON_X, PAD_BUTTON_Y}) {
        if (held(PAD_HLE_LabelFaceButton(gamepad, face))) buttons |= face;
    }
    if (held(SDL_GAMEPAD_BUTTON_START)) buttons |= PAD_BUTTON_START;
    if (held(SDL_GAMEPAD_BUTTON_BACK)) buttons |= PAD_TRIGGER_Z;
    if (held(SDL_GAMEPAD_BUTTON_DPAD_UP) || held(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) buttons |= PAD_BUTTON_UP;
    if (held(SDL_GAMEPAD_BUTTON_DPAD_DOWN)) buttons |= PAD_BUTTON_DOWN;
    if (held(SDL_GAMEPAD_BUTTON_DPAD_LEFT)) buttons |= PAD_BUTTON_LEFT;
    if (held(SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) buttons |= PAD_BUTTON_RIGHT;
    const uint8_t lt = AxisToTrigger(aurora_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
    const uint8_t rt = AxisToTrigger(aurora_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
    if (lt > 150) buttons |= PAD_TRIGGER_L;
    if (rt > 150) buttons |= PAD_TRIGGER_R;
    status.button = buttons;
    status.stickX = static_cast<s8>(AxisToStick(aurora_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTX), false));
    status.stickY = static_cast<s8>(AxisToStick(aurora_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTY), true));
    status.substickX = static_cast<s8>(AxisToStick(aurora_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHTX), false));
    status.substickY = static_cast<s8>(AxisToStick(aurora_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHTY), true));
    status.triggerL = lt;
    status.triggerR = rt;
    status.err = PAD_ERR_NONE;
}

// Players 5-8's pad choice from the F10 menu: kExtraAuto (the next controller no other player
// uses, in controller order), kExtraNone, or kExtraSaved: a particular controller, kept as its
// identity (g_extraSavedId) because aurora's controller indexes change as controllers come and go.
// Saved in the config as [controller] player<5-8>_controller = "auto", "none" or the identity.
constexpr int32_t kExtraAuto = -1;
constexpr int32_t kExtraNone = -2;
constexpr int32_t kExtraSaved = -3;
std::array<std::atomic<int32_t>, 4> g_extraChoice = {kExtraAuto, kExtraAuto, kExtraAuto, kExtraAuto};
std::array<std::string, 4> g_extraSavedId;
std::mutex g_extraSavedMutex;
// The controller each saved pick is on now (its SDL instance id), under g_extraSavedMutex; 0 until it
// is picked or found again.
std::array<SDL_JoystickID, 4> g_extraSavedInstance{};

std::string ExtraConfigKey(uint32_t extra) {
    return "player" + std::to_string(extra + 5) + "_controller";
}

// A controller's identity for the config: its SDL GUID and which of the controllers with that GUID
// it is in aurora's order, e.g. "030000005e040000...#1". Only the GUID is used to find it again: the
// "#n" follows aurora's controller map (a hash map), whose order changes as controllers come and go,
// so two pads of one model could swap (rendering session's bug hunt, Dec 5, 2026).
std::string GuidOfIndex(u32 index) {
    SDL_Gamepad* gamepad = PADGetSDLGamepadForIndex(index);
    if (gamepad == nullptr) {
        return {};
    }
    char text[64]{};
    SDL_GUIDToString(aurora_GetGamepadGUID(gamepad), text, sizeof(text));
    return text;
}

// The controller's SDL instance id: unique to one connection of one controller (0 = none).
SDL_JoystickID InstanceOfIndex(u32 index) {
    SDL_Gamepad* gamepad = PADGetSDLGamepadForIndex(index);
    return gamepad != nullptr ? aurora_GetGamepadID(gamepad) : 0;
}

std::string PadIdentity(u32 index) {
    const std::string guid = GuidOfIndex(index);
    if (guid.empty()) {
        return {};
    }
    uint32_t ordinal = 0;
    for (u32 i = 0; i < index; ++i) {
        ordinal += GuidOfIndex(i) == guid ? 1u : 0u;
    }
    return guid + "#" + std::to_string(ordinal);
}

void LoadExtraChoices() {
    static std::once_flag s_once;
    std::call_once(s_once, [] {
        for (uint32_t extra = 0; extra < 4; ++extra) {
            const std::string value = RuntimeConfigFile::ControllerExpression(ExtraConfigKey(extra));
            if (value == "none") {
                g_extraChoice[extra] = kExtraNone;
            } else if (!value.empty() && value != "auto") {
                std::lock_guard lock(g_extraSavedMutex);
                g_extraSavedId[extra] = value;
                g_extraChoice[extra] = kExtraSaved;
            }
        }
    });
}

bool IndexOnPort(u32 index) {
    for (u32 port = 0; port < PAD_CHANMAX; ++port) {
        if (PADGetIndexForPort(port) == static_cast<s32>(index)) {
            return true;
        }
    }
    return false;
}

// The controller indexes of players 5-8's picked controllers (kExtraSaved), or -1 when not connected.
// First the very controller picked (its SDL instance id), unless it went onto ports 1-4. Otherwise
// (it reconnected, which gives it a new instance id, or the game just started) a controller of the
// same model that is on no port and no other player's, the longest connected first; it then stays
// that player's. Never a controller on ports 1-4, so player 5 can't read player 1's pad.
void ResolveSavedPads(std::array<int32_t, 4>& out) {
    out.fill(-1);
    const u32 count = PADCount();
    std::lock_guard lock(g_extraSavedMutex);
    std::array<bool, 4> saved{};
    for (uint32_t e = 0; e < 4; ++e) {
        saved[e] = g_extraChoice[e].load(std::memory_order_relaxed) == kExtraSaved;
    }
    for (uint32_t e = 0; e < 4; ++e) {
        if (!saved[e] || g_extraSavedInstance[e] == 0) {
            continue;
        }
        for (u32 index = 0; index < count; ++index) {
            if (InstanceOfIndex(index) == g_extraSavedInstance[e] && !IndexOnPort(index)) {
                out[e] = static_cast<int32_t>(index);
            }
        }
    }
    const auto used = [&](u32 index) {
        return std::find(out.begin(), out.end(), static_cast<int32_t>(index)) != out.end();
    };
    for (uint32_t e = 0; e < 4; ++e) {
        if (!saved[e] || out[e] >= 0) {
            continue;
        }
        const std::string guid = g_extraSavedId[e].substr(0, g_extraSavedId[e].find('#'));
        int32_t best = -1;
        SDL_JoystickID bestInstance = 0;
        for (u32 index = 0; index < count; ++index) {
            if (IndexOnPort(index) || used(index) || GuidOfIndex(index) != guid) {
                continue;
            }
            const SDL_JoystickID instance = InstanceOfIndex(index);
            if (best < 0 || instance < bestInstance) {
                best = static_cast<int32_t>(index);
                bestInstance = instance;
            }
        }
        if (best >= 0) {
            out[e] = best;
            g_extraSavedInstance[e] = bestInstance;
        }
    }
}

// Bumped whenever a player 5-8 pick changes, so ExtraPadIndex's cache is rebuilt.
std::atomic<uint32_t> g_extraChoiceGeneration{0};

int32_t ResolveExtraPadIndex(uint32_t extra, const std::array<int32_t, 4>& saved);

// Aurora controller index of player 5-8's pad (extra = 0-3), or -1. Asked for every input update, so
// the answer is cached and only worked out again when the connected controllers, ports 1-4's
// controllers or the picks change (resolving a saved pick builds GUID strings for every controller).
int32_t ExtraPadIndex(uint32_t extra) {
    LoadExtraChoices();
    struct Key {
        uint32_t generation = 0xFFFFFFFFu;
        u32 count = 0;
        std::array<s32, PAD_CHANMAX> ports{};
        std::array<SDL_Gamepad*, 16> pads{};
        bool operator==(const Key& o) const {
            return generation == o.generation && count == o.count && ports == o.ports && pads == o.pads;
        }
    };
    static std::mutex s_mutex;
    static Key s_key;
    static std::array<int32_t, 4> s_result{};
    Key key;
    key.generation = g_extraChoiceGeneration.load(std::memory_order_relaxed);
    key.count = PADCount();
    for (u32 port = 0; port < PAD_CHANMAX; ++port) {
        key.ports[port] = PADGetIndexForPort(port);
    }
    for (u32 i = 0; i < key.count && i < key.pads.size(); ++i) {
        key.pads[i] = PADGetSDLGamepadForIndex(i);
    }
    std::lock_guard lock(s_mutex);
    if (!(key == s_key)) {
        std::array<int32_t, 4> saved{};
        ResolveSavedPads(saved);
        for (uint32_t e = 0; e < 4; ++e) {
            s_result[e] = g_extraChoice[e].load(std::memory_order_relaxed) == kExtraSaved ? saved[e]
                                                                                          : ResolveExtraPadIndex(e, saved);
        }
        s_key = key;
    }
    return extra < 4 ? s_result[extra] : -1;
}

// An automatic or no-controller player's pad (the saved picks are resolved already, in saved).
int32_t ResolveExtraPadIndex(uint32_t extra, const std::array<int32_t, 4>& saved) {
    const u32 count = PADCount();
    const int32_t choice = g_extraChoice[extra].load(std::memory_order_relaxed);
    if (choice == kExtraNone || choice == kExtraSaved) {
        return -1;
    }
    // Automatic: skip controllers on ports 1-4 and those players 5-8 picked explicitly, then hand out
    // the rest in order to the automatic players before this one.
    const auto taken = [&](u32 index) {
        if (IndexOnPort(index)) {
            return true;
        }
        return std::find(saved.begin(), saved.end(), static_cast<int32_t>(index)) != saved.end();
    };
    uint32_t autoBefore = 0;
    for (uint32_t other = 0; other < extra; ++other) {
        autoBefore += g_extraChoice[other].load(std::memory_order_relaxed) == kExtraAuto ? 1u : 0u;
    }
    uint32_t seen = 0;
    for (u32 index = 0; index < count; ++index) {
        if (taken(index)) {
            continue;
        }
        if (seen == autoBefore) {
            return static_cast<int32_t>(index);
        }
        ++seen;
    }
    return -1;
}

} // namespace

bool SwapPad1Pad5() {
    static const bool on = [] {
        const bool v = std::getenv("MKW_EXP_SWAP_PAD1_PAD5") != nullptr;
        if (v) {
            std::fputs("[pad] MKW_EXP_SWAP_PAD1_PAD5: player 1 and player 5 swap controllers", stderr);
            std::fputc(10, stderr);
        }
        return v;
    }();
    return on;
}

void SwapPad1WithPad5(PADStatus& port1) {
    if (!SwapPad1Pad5()) {
        return;
    }
    const int32_t index = ExtraPadIndex(0);
    SDL_Gamepad* gamepad = index >= 0 ? PADGetSDLGamepadForIndex(static_cast<u32>(index)) : nullptr;
    if (gamepad == nullptr || InputBindings::InputBlocked()) {
        return; // keep port 1's own pad while player 5 has none
    }
    BuildStatus(gamepad, port1);
}

// ---- Players 5-8's motors --------------------------------------------------------------------------
// PAD::ControlMotor for channels 4-7 (PAD__ControlMotor_HLE): the same command goes to the controller
// that player drives with (ExtraPadIndex), through aurora's own motor code for that controller
// (PADControlMotorForIndex: GameCube on/off, intensity, stop handling as for ports 1-4). The
// controller left running is remembered, so it can be stopped when the pick changes, when vibration
// is switched off, or when the race ends (PAD_HLE_StopExtraMotors).
// MKW_EXP_RUMBLE_LOG=1 logs every motor command for channels 4-7 (for headless tests).
namespace {
std::mutex g_extraMotorMutex;
std::array<SDL_Gamepad*, 5> g_extraMotorPad{}; // players 5-8, then [4] = player 1 swapped onto pad 5

// The aurora index of an open controller now (indices shift as controllers come and go), or -1.
int32_t IndexOfGamepad(SDL_Gamepad* gamepad) {
    for (u32 i = 0; gamepad != nullptr && i < 64; ++i) {
        SDL_Gamepad* at = PADGetSDLGamepadForIndex(i);
        if (at == nullptr) {
            break;
        }
        if (at == gamepad) {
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
    g_extraMotorPad[slot] = nullptr;
}
} // namespace

// extra = 0-3 for players 5-8 (motor channels 4-7); 4 = port 1's motor while MKW_EXP_SWAP_PAD1_PAD5
// gives player 1 pad 5's controller.
void PadExtraControlMotor(uint32_t extra, uint32_t command) {
    if (extra > 4) {
        return;
    }
    int32_t index = -1;
    if (extra == 4) {
        index = ExtraPadIndex(0);
    } else if (extra == 0 && SwapPad1Pad5()) {
        index = PADGetIndexForPort(0);
    } else {
        index = ExtraPadIndex(extra);
    }
    SDL_Gamepad* gamepad = index >= 0 ? PADGetSDLGamepadForIndex(static_cast<u32>(index)) : nullptr;
    {
        std::lock_guard lock(g_extraMotorMutex);
        if (g_extraMotorPad[extra] != nullptr && g_extraMotorPad[extra] != gamepad) {
            StopMotorLocked(extra); // the player's controller changed while it was rumbling
        }
        if (gamepad != nullptr) {
            PADControlMotorForIndex(static_cast<u32>(index), command);
        }
        g_extraMotorPad[extra] = command == PAD_MOTOR_RUMBLE ? gamepad : nullptr;
    }
    static const bool s_log = std::getenv("MKW_EXP_RUMBLE_LOG") != nullptr;
    if (s_log) {
        std::fprintf(stderr, "[pad] motor %s %u cmd %u -> controller %d%s\n", extra == 4 ? "port" : "player",
                     extra == 4 ? 1u : extra + 5u, command, index, gamepad != nullptr ? "" : " (none)");
    }
}

// Stops every player 5-8 controller left rumbling (vibration switched off, race over, shutdown).
extern "C" void PAD_HLE_StopExtraMotors()
{
    std::lock_guard lock(g_extraMotorMutex);
    for (size_t slot = 0; slot < g_extraMotorPad.size(); ++slot) {
        if (g_extraMotorPad[slot] != nullptr) {
            StopMotorLocked(slot);
        }
    }
}

// Fills a GameCube status for player 5-8 (extra = 0-3). False (status err set) when no pad is there.
namespace {
bool ExtraStatusLive(uint32_t extra, PADStatus* status)
{
    *status = {};
    status->err = PAD_ERR_NO_CONTROLLER;
    if (extra >= 4) {
        return false;
    }
    // Test switch: MKW_EXP_PAD5_HOLD=1 gives player 5 a pad that always holds A (accelerate) and L
    // (item), so a held item trails behind the kart, without a controller.
    static const bool s_hold = std::getenv("MKW_EXP_PAD5_HOLD") != nullptr;
    if (s_hold && extra == 0) {
        // L is released for half a second every 4 s, so each new item is picked up by a fresh press
        // and then held.
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now().time_since_epoch()).count();
        const bool itemHeld = (ms % 4000) < 3500;
        *status = {};
        status->button = static_cast<u16>(PAD_BUTTON_A | (itemHeld ? PAD_TRIGGER_L : 0));
        status->triggerL = itemHeld ? 255 : 0;
        status->err = PAD_ERR_NONE;
        return true;
    }
    static const bool s_fromPort1 = [] {
        const char* v = std::getenv("MKW_EXTRA_PADS_FROM_PORT1");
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
    const int32_t index = SwapPad1Pad5() && extra == 0 ? PADGetIndexForPort(0) : ExtraPadIndex(extra);
    SDL_Gamepad* gamepad = index >= 0 ? PADGetSDLGamepadForIndex(static_cast<u32>(index)) : nullptr;
    static std::array<int32_t, 4> s_logged = {-2, -2, -2, -2};
    if (s_logged[extra] != index) {
        s_logged[extra] = index;
        std::fprintf(stderr, "[pad] player %u: %s\n", extra + 5,
                     gamepad != nullptr && aurora_GetGamepadName(gamepad) != nullptr ? aurora_GetGamepadName(gamepad)
                                                                       : (gamepad != nullptr ? "pad" : "no pad"));
    }
    if (gamepad == nullptr) {
        return false;
    }
    if (InputBindings::InputBlocked()) {
        // The F10 bar has the input: like ports 1-4 (aurora clears their buttons but keeps them
        // connected), the pad is there with nothing pressed. Reporting it missing made players 5-8
        // drop to the reconnect screen whenever the bar was opened (user playtest Dec 3, 2026).
        *status = {};
        status->err = PAD_ERR_NONE;
        return true;
    }
    BuildStatus(gamepad, *status);
    return true;
}
} // namespace

extern "C" bool PAD_HLE_ExtraStatus(uint32_t extra, PADStatus* status)
{
    if (PAD_HLE_TestPadsActive()) {
        *status = {};
        if (extra >= 4 || TestPadUnplugged(4 + extra)) {
            status->err = PAD_ERR_NO_CONTROLLER;
            return false;
        }
        status->err = PAD_ERR_NONE;
        status->button = TestPadButtons(4 + extra);
        return true;
    }
    return ExtraStatusLive(extra, status);
}

// Whether controller <index> (aurora's controller order) has A down, by its printed label as for
// players 5-8. For the 8-player connect screen (eight_view_menu.cpp), where whichever controller
// presses A next becomes the next player, on or off ports 1-4.
extern "C" bool PAD_HLE_ControllerAHeld(uint32_t index)
{
    if (PAD_HLE_TestPadsActive()) {
        return index < 8 && !TestPadUnplugged(index) && (TestPadButtons(index) & PAD_BUTTON_A) != 0;
    }
    SDL_Gamepad* gamepad = PADGetSDLGamepadForIndex(index);
    if (gamepad == nullptr) {
        return false;
    }
    PADStatus status{};
    BuildStatus(gamepad, status);
    return (status.button & PAD_BUTTON_A) != 0;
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

// F10 menu: players 5-8's pad choice (extra = 0-3): an aurora controller index, -1 automatic, -2 none.
// Saved to the config.
extern "C" void PAD_HLE_SetExtraPadChoice(uint32_t extra, int32_t choice)
{
    if (extra >= 4) {
        return;
    }
    LoadExtraChoices();
    std::string value = choice == kExtraNone ? "none" : "auto";
    if (choice >= 0) {
        const std::string id = PadIdentity(static_cast<u32>(choice));
        if (!id.empty()) {
            {
                std::lock_guard lock(g_extraSavedMutex);
                g_extraSavedId[extra] = id;
                g_extraSavedInstance[extra] = InstanceOfIndex(static_cast<u32>(choice));
            }
            value = id;
            choice = kExtraSaved;
        } else {
            choice = kExtraAuto;
        }
    }
    g_extraChoice[extra].store(choice, std::memory_order_relaxed);
    g_extraChoiceGeneration.fetch_add(1, std::memory_order_relaxed);
    RuntimeConfigFile::SetControllerExpression(ExtraConfigKey(extra), value);
}

// -1 automatic, -2 none, or the picked controller's index (a large number while it is disconnected,
// which the menu shows as a disconnected controller).
extern "C" int32_t PAD_HLE_GetExtraPadChoice(uint32_t extra)
{
    if (extra >= 4) {
        return kExtraNone;
    }
    LoadExtraChoices();
    const int32_t choice = g_extraChoice[extra].load(std::memory_order_relaxed);
    if (choice != kExtraSaved) {
        return choice;
    }
    const int32_t index = ExtraPadIndex(extra);
    return index >= 0 ? index : 0x7FFF;
}

// The aurora controller index player 5-8 currently uses, or -1.
extern "C" int32_t PAD_HLE_GetExtraPadIndex(uint32_t extra)
{
    return extra < 4 ? ExtraPadIndex(extra) : -1;
}
