#include "hle_stubs.h"
#include "memory.h"
#include "hle/controller_status_contract.h"
#include "input_bindings.h"
#include "motion_trick.h"

#include <algorithm>
#include <cmath>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include <SDL3/SDL_gamepad.h>
#include <dolphin/pad.h>

namespace {

std::atomic<bool> g_rumbleEnabled{true};

bool NativeButtonHeld(SDL_Gamepad* gamepad, uint32_t nativeButton) {
    if (gamepad == nullptr || nativeButton == PAD_NATIVE_BUTTON_INVALID ||
        nativeButton >= SDL_GAMEPAD_BUTTON_COUNT) {
        return false;
    }
    return SDL_GetGamepadButton(gamepad, static_cast<SDL_GamepadButton>(nativeButton));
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

// PADRead: gathers every GameCube pad source for the frame and writes the statuses to guest memory.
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
namespace {

// Same scale as aurora's ports 1-4 (adapter.cpp to_stick: +-127), with a dead zone rescaled so the
// stick still reaches full tilt. The game's own PAD::Clamp then runs on it (eight_view_mode.cpp), as
// Input::Manager::Update does for ports 1-4.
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
    const auto held = [&](SDL_GamepadButton b) { return SDL_GetGamepadButton(gamepad, b); };
    uint16_t buttons = 0;
    // Face buttons by their printed label, not position: a Nintendo pad has A on the right and B at
    // the bottom, an Xbox pad A at the bottom and B on the right.
    const auto heldLabel = [&](SDL_GamepadButtonLabel label) {
        for (const SDL_GamepadButton b : {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST,
                                          SDL_GAMEPAD_BUTTON_NORTH}) {
            if (SDL_GetGamepadButtonLabel(gamepad, b) == label) {
                return held(b);
            }
        }
        return false;
    };
    const bool labelled = SDL_GetGamepadButtonLabel(gamepad, SDL_GAMEPAD_BUTTON_SOUTH) != SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN;
    if (labelled ? heldLabel(SDL_GAMEPAD_BUTTON_LABEL_A) : held(SDL_GAMEPAD_BUTTON_SOUTH)) buttons |= PAD_BUTTON_A;
    if (labelled ? heldLabel(SDL_GAMEPAD_BUTTON_LABEL_B) : held(SDL_GAMEPAD_BUTTON_EAST)) buttons |= PAD_BUTTON_B;
    if (labelled ? heldLabel(SDL_GAMEPAD_BUTTON_LABEL_X) : held(SDL_GAMEPAD_BUTTON_WEST)) buttons |= PAD_BUTTON_X;
    if (labelled ? heldLabel(SDL_GAMEPAD_BUTTON_LABEL_Y) : held(SDL_GAMEPAD_BUTTON_NORTH)) buttons |= PAD_BUTTON_Y;
    if (held(SDL_GAMEPAD_BUTTON_START)) buttons |= PAD_BUTTON_START;
    if (held(SDL_GAMEPAD_BUTTON_BACK)) buttons |= PAD_TRIGGER_Z;
    if (held(SDL_GAMEPAD_BUTTON_DPAD_UP) || held(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) buttons |= PAD_BUTTON_UP;
    if (held(SDL_GAMEPAD_BUTTON_DPAD_DOWN)) buttons |= PAD_BUTTON_DOWN;
    if (held(SDL_GAMEPAD_BUTTON_DPAD_LEFT)) buttons |= PAD_BUTTON_LEFT;
    if (held(SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) buttons |= PAD_BUTTON_RIGHT;
    const uint8_t lt = AxisToTrigger(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
    const uint8_t rt = AxisToTrigger(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
    if (lt > 150) buttons |= PAD_TRIGGER_L;
    if (rt > 150) buttons |= PAD_TRIGGER_R;
    status.button = buttons;
    status.stickX = static_cast<s8>(AxisToStick(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTX), false));
    status.stickY = static_cast<s8>(AxisToStick(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTY), true));
    status.substickX = static_cast<s8>(AxisToStick(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHTX), false));
    status.substickY = static_cast<s8>(AxisToStick(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHTY), true));
    status.triggerL = lt;
    status.triggerR = rt;
    status.err = PAD_ERR_NONE;
}

// Players 5-8's pad choice from the F10 menu: an aurora controller index, kExtraAuto (the next
// controller no other player uses, in controller order) or kExtraNone.
constexpr int32_t kExtraAuto = -1;
constexpr int32_t kExtraNone = -2;
std::array<std::atomic<int32_t>, 4> g_extraChoice = {kExtraAuto, kExtraAuto, kExtraAuto, kExtraAuto};

bool IndexOnPort(u32 index) {
    for (u32 port = 0; port < PAD_CHANMAX; ++port) {
        if (PADGetIndexForPort(port) == static_cast<s32>(index)) {
            return true;
        }
    }
    return false;
}

// Aurora controller index of player 5-8's pad (extra = 0-3), or -1.
int32_t ExtraPadIndex(uint32_t extra) {
    const u32 count = PADCount();
    const int32_t choice = g_extraChoice[extra].load(std::memory_order_relaxed);
    if (choice == kExtraNone) {
        return -1;
    }
    if (choice >= 0) {
        return static_cast<u32>(choice) < count ? choice : -1;
    }
    // Automatic: skip controllers on ports 1-4 and those players 5-8 picked explicitly, then hand out
    // the rest in order to the automatic players before this one.
    const auto taken = [&](u32 index) {
        if (IndexOnPort(index)) {
            return true;
        }
        for (uint32_t other = 0; other < 4; ++other) {
            if (g_extraChoice[other].load(std::memory_order_relaxed) == static_cast<int32_t>(index)) {
                return true;
            }
        }
        return false;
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

// Fills a GameCube status for player 5-8 (extra = 0-3). False (status err set) when no pad is there.
extern "C" bool PAD_HLE_ExtraStatus(uint32_t extra, PADStatus* status)
{
    *status = {};
    status->err = PAD_ERR_NO_CONTROLLER;
    if (extra >= 4) {
        return false;
    }
    static const bool s_fromPort1 = [] {
        const char* v = std::getenv("MKW_EXTRA_PADS_FROM_PORT1");
        return v != nullptr && std::strcmp(v, "0") != 0;
    }();
    const int32_t index = s_fromPort1 ? PADGetIndexForPort(0) : ExtraPadIndex(extra);
    SDL_Gamepad* gamepad = index >= 0 ? PADGetSDLGamepadForIndex(static_cast<u32>(index)) : nullptr;
    static std::array<int32_t, 4> s_logged = {-2, -2, -2, -2};
    if (s_logged[extra] != index) {
        s_logged[extra] = index;
        std::fprintf(stderr, "[pad] player %u: %s%s\n", extra + 5,
                     gamepad != nullptr ? SDL_GetGamepadName(gamepad) : "no pad",
                     s_fromPort1 ? " (mirroring player 1, MKW_EXTRA_PADS_FROM_PORT1)" : "");
    }
    if (gamepad == nullptr || InputBindings::InputBlocked()) {
        return false;
    }
    BuildStatus(gamepad, *status);
    return true;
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
extern "C" void PAD_HLE_SetExtraPadChoice(uint32_t extra, int32_t choice)
{
    if (extra < 4) {
        g_extraChoice[extra].store(choice, std::memory_order_relaxed);
    }
}

extern "C" int32_t PAD_HLE_GetExtraPadChoice(uint32_t extra)
{
    return extra < 4 ? g_extraChoice[extra].load(std::memory_order_relaxed) : kExtraNone;
}

// The aurora controller index player 5-8 currently uses, or -1.
extern "C" int32_t PAD_HLE_GetExtraPadIndex(uint32_t extra)
{
    return extra < 4 ? ExtraPadIndex(extra) : -1;
}
