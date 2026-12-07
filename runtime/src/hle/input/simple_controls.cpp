// "Simple" controls, the input side (see simple_controls.h; rules in docs/8-player/43-simple-controls-research.md
// sections 3-5). Runs in the PAD read on the 8 statuses, so players 1-4 (ports) and 5-8 (their slots, which
// PAD_HLE_ExtraStatus hands their controllers) go through the same code. The kart state it reads is from
// the last physics step, one step behind the input: the game's 14-step trick buffer absorbs that.
//
// MKW_SIMPLE_LOG=1 (diagnostic, off by default): a "simple" line for every Simple action (trick sent, trick
// seen, hop sent, land into drift, drift started, wheelie sent / on / ended); =2 adds each Simple player's
// kart state every 30 reads. Without it only the race setup lines are logged.
//
// Test switches:
// - MKW_TEST_SIMPLE=<p>[,<p>...]: players p (1-8) pick Modern (Simple), as the drift page does
//   (eight_view/race_input.part.h).
// - MKW_TEST_STICK="<from>-<to>:<p>:<x>,<y>[;...]": player p's left stick at x,y (-127..127) for PAD reads
//   from..to.
// - MKW_TEST_TRIGGER="<from>-<to>:<p>:<v>[;...]": player p's R trigger at v (0-255) for PAD reads from..to, as
//   aurora gives a pad's trigger: the travel, plus the digital R bit from 242 on (its activation zone).
// Both go into the PAD read before the trigger click (trigger_feel.cpp), with or without MKW_TEST_PADS, and
// mark the port connected; with MKW_EXP_PAD_HOLD_A they drive port 1 the way a real pad does.

#include "simple_controls.h"

#include "../mkw/guest_types.h"
#include "env_switches.h"
#include "memory.h"
#include "runtime_log.h"

#include <SDL3/SDL_gamepad.h>
#include <aurora/pad_cache.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" bool PAD_HLE_TestPadsActive();           // pad.cpp

// MKW_SIMPLE_LOG: 0 off, 1 actions, 2 actions and state.
uint32_t SimpleLogLevel() {
    static const uint32_t s_level = [] {
        const char* v = EnvSwitches::Get("MKW_SIMPLE_LOG");
        return v == nullptr ? 0u : static_cast<uint32_t>(std::max(1L, std::strtol(v, nullptr, 10)));
    }();
    return s_level;
}
bool SimpleLogOn() { return SimpleLogLevel() >= 1; }
#define SIMPLE_LOG(...)                                                                                    \
    do {                                                                                                   \
        if (SimpleLogOn()) {                                                                               \
            RT_LOGF("simple", __VA_ARGS__);                                                                \
        }                                                                                                  \
    } while (0)
bool PAD_HLE_IsGameCubePad(SDL_Gamepad* gamepad);   // trigger_feel.cpp

namespace SimpleControls {
namespace {

constexpr uint32_t kPorts = 8;
using mkw::KartStatus;

// Tuning (docs/8-player/43 sections 3-4; to tune in playtest).
constexpr uint32_t kTrickWindowLast = 10;   // the game allows a trick at airtime 3-10
constexpr float kTrickStick = 0.5f;         // a stick past this picks the trick's direction
// Wheelie (bikes), rounds 3-4: the player's stick flick, plus an automatic one on driving conditions.
constexpr float kFlickUp = 0.75f;           // stick pushed up past this (|x| under kFlickSide): wheelie now
constexpr float kFlickRest = 0.4f;          // ... after it came back under this (one wheelie per flick)
constexpr float kFlickSide = 0.5f;
// Automatic, on a straight line: speed ratio (Kart::Move, relative to the class's own top speed) at least this,
// per engine class (WheelieSpeedFor). The game's own floor for a wheelie is 0.3 in every class.
constexpr float kWheelieSpeed50 = 0.80f;    // 50cc and battle (battle runs 50cc)
constexpr float kWheelieSpeed100 = 0.85f;
constexpr float kWheelieSpeed150 = 0.90f;   // 150cc and mirror
constexpr uint32_t kWheelieAfter = 60;      // automatic: steps of a really straight line first (~1 s)
constexpr float kStraightStick = 0.2f;      // |stick x| under this counts as really straight
constexpr uint32_t kWheelieCooldown = 120;  // automatic: steps after a wheelie ended by turning, a hit, a hop...
constexpr uint32_t kWheelieRanOut = 178;    // a wheelie this many steps long ended on the game's time limit (180)
constexpr float kAgainSpeed = 0.5f;         // ... and only while still this fast (a wall hit at 174 steps isn't it)
constexpr uint32_t kAgainWindow = 30;       // ... then it's sent again for this many steps while still straight
constexpr uint32_t kMiniTurboWindow = 40;   // steps after a drift ends in which its mini-turbo starts a wheelie
constexpr float kWheelieTurn = 0.35f;       // an automatic wheelie ends when the stick turns past this ...
constexpr uint32_t kWheelieTurnReads = 4;   // ... for this many steps (before the game's own end)
constexpr float kHardSteer = 0.85f;         // a flicked wheelie ends only on steering this hard ...
constexpr uint32_t kHardSteerReads = 15;    // ... for this many steps (or a flick down)

struct Port {
    // Set at race setup.
    int32_t racer = -1;
    bool simple = false, bike = false;
    // Per race.
    bool hopWas = false;        // the hop button (RT / RB) last read
    bool hopSent = false;       // GC R sent last read
    bool used = false;          // this press went out as a trick: GC R is held back while it lasts
    bool pending = false;       // a trick was sent and not seen yet
    uint16_t pendingDir = 0;    // its D-pad direction, for a re-send at takeoff
    bool resend = false;        // re-send as soon as the last pulse has been released
    bool takeoffTrickable = false;
    int32_t takeoffRamp = -1;   // highest boost ramp type (RampType) seen around the takeoff, -1 none
    bool drifting = false;      // DriftManual last read (to log a new drift)
    bool wheelie = false;       // Wheelie last read
    bool autoDriftChecked = false;
    uint32_t airWas = 0;
    uint32_t sincePulse = 99;   // reads since a D-pad pulse was sent
    uint32_t straight = 0, wheelieCooldown = 0, turn = 0;
    uint32_t autoAge = 99;      // steps since an automatic wheelie pulse
    bool autoWheelie = false;   // the wheelie on now was an automatic one (straight line, mini-turbo, again)
    const char* autoWhy = "";   // which (for the log)
    uint32_t wheelieSteps = 0;  // steps the wheelie on now has lasted
    uint32_t again = 0;         // steps left to send the wheelie again after the game's time limit
    uint32_t sinceDrift = 99;   // steps since a drift ended (its mini-turbo starts a wheelie)
    float wheelieSpeed = kWheelieSpeed150; // this race's speed gate (WheelieSpeedFor)
    bool upArmed = false, downArmed = false; // the stick came back from up / down since the last flick
    uint32_t frameWas = 0;      // Raceinfo's frame counter last read: unchanged = no physics step ran (pause)
    uint32_t reads = 0;
};
std::array<Port, kPorts> g_ports{};

void ResetRace(Port& p) {
    const int32_t racer = p.racer;
    const bool simple = p.simple, bike = p.bike;
    p = {};
    p.racer = racer;
    p.simple = simple;
    p.bike = bike;
}

// MKW_TEST_SIMPLE
uint32_t TestSimpleMask() {
    static const uint32_t s_mask = [] {
        uint32_t mask = 0;
        const char* v = EnvSwitches::Get("MKW_TEST_SIMPLE");
        for (const char* p = v; p != nullptr && *p != 0;) {
            char* end = nullptr;
            const unsigned long n = std::strtoul(p, &end, 10);
            if (end == p) {
                break;
            }
            if (n >= 1 && n <= kPorts) {
                mask |= 1u << (n - 1);
            }
            p = *end == ',' ? end + 1 : end;
        }
        return mask;
    }();
    return s_mask;
}

// MKW_TEST_STICK / MKW_TEST_TRIGGER
struct TestInput {
    uint32_t from = 0, to = 0, port = 0;
    bool trigger = false; // R level (x) instead of the stick
    int32_t x = 0, y = 0;
};
void ParseTestInputs(std::vector<TestInput>& out, const char* name, bool trigger) {
    const char* v = EnvSwitches::Get(name);
    for (const char* p = v; p != nullptr && *p != 0;) {
        TestInput t;
        long x = 0, y = 0;
        unsigned port = 0, from = 0, to = 0;
        int used = 0;
        const int want = trigger ? 4 : 5;
        const int got = trigger ? std::sscanf(p, "%u-%u:%u:%ld%n", &from, &to, &port, &x, &used)
                                : std::sscanf(p, "%u-%u:%u:%ld,%ld%n", &from, &to, &port, &x, &y, &used);
        if (got != want || port < 1 || port > kPorts) {
            break;
        }
        t.from = from;
        t.to = to;
        t.port = port - 1;
        t.trigger = trigger;
        t.x = static_cast<int32_t>(trigger ? std::clamp(x, 0L, 255L) : std::clamp(x, -127L, 127L));
        t.y = static_cast<int32_t>(std::clamp(y, -127L, 127L));
        out.push_back(t);
        p += used;
        if (*p == ';') {
            ++p;
        }
    }
}
const std::vector<TestInput>& TestInputs() {
    static const std::vector<TestInput> s_inputs = [] {
        std::vector<TestInput> out;
        ParseTestInputs(out, "MKW_TEST_STICK", false);
        ParseTestInputs(out, "MKW_TEST_TRIGGER", true);
        return out;
    }();
    return s_inputs;
}

// The automatic wheelie's speed gate for this race's engine class (Racedata race scenario settings).
float WheelieSpeedFor(const char** name) {
    const mkw::Settings settings = mkw::Racedata::Get().Race().Settings();
    const uint32_t cc = settings.Valid() ? settings.EngineClass().Get() : mkw::Settings::kCc150;
    const bool battle = settings.Valid() && settings.GameMode().Get() == mkw::Settings::kGameModeBattle;
    const bool mirror = settings.Valid() && (settings.ModeFlags().Get() & mkw::Settings::kModeFlagMirror) != 0;
    if (battle) {
        *name = "battle (50cc)";
        return kWheelieSpeed50;
    }
    switch (cc) {
    case mkw::Settings::kCc50: *name = "50cc"; return kWheelieSpeed50;
    case mkw::Settings::kCc100: *name = "100cc"; return kWheelieSpeed100;
    default: *name = mirror ? "mirror" : "150cc"; return kWheelieSpeed150;
    }
}

float Axis(int8_t v) { return std::clamp(static_cast<float>(v) / 127.f, -1.f, 1.f); }

// The trick's D-pad direction from the left stick: the dominant axis past kTrickStick; centred = up for a
// kart, down for a bike (up on the ground would start a wheelie; the direction is cosmetic). A bike on
// the ground never gets up, for the same reason.
uint16_t TrickDirection(const PADStatus& s, bool bike, bool onGround) {
    const float x = Axis(s.stickX), y = Axis(s.stickY);
    uint16_t dir = bike ? PAD_BUTTON_DOWN : PAD_BUTTON_UP;
    if (std::max(std::fabs(x), std::fabs(y)) >= kTrickStick) {
        if (std::fabs(x) > std::fabs(y)) {
            dir = x > 0 ? PAD_BUTTON_RIGHT : PAD_BUTTON_LEFT;
        } else {
            dir = y > 0 ? PAD_BUTTON_UP : PAD_BUTTON_DOWN;
        }
    }
    if (bike && onGround && dir == PAD_BUTTON_UP) {
        dir = PAD_BUTTON_DOWN;
    }
    return dir;
}

const char* DirName(uint16_t dir) {
    return dir == PAD_BUTTON_UP ? "up" : dir == PAD_BUTTON_DOWN ? "down" : dir == PAD_BUTTON_LEFT ? "left" : "right";
}

// LB uses the item on Simple, as LT does (MK8: L or ZL). Read from the pad itself: aurora's default
// layouts leave LB unbound (RB is Z). GameCube pads have their real layout and no LB.
bool LeftBumperHeld(uint32_t port) {
    if (PAD_HLE_TestPadsActive()) {
        return false;
    }
    const s32 index = PADGetIndexForPort(port);
    SDL_Gamepad* gamepad = index >= 0 ? PADGetSDLGamepadForIndex(static_cast<u32>(index)) : nullptr;
    return gamepad != nullptr && !PAD_HLE_IsGameCubePad(gamepad) &&
           aurora_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
}

void ApplyPort(uint32_t port, PADStatus& s, const mkw::Raceinfo& raceinfo) {
    Port& p = g_ports[port];
    if (s.err != PAD_ERR_NONE) {
        return;
    }
    // The layout (also while paused or before the karts exist): RT / RB hop, B brakes, LB is the item.
    // RT is the R bit (the trigger's click, trigger_feel.cpp) or, where nothing turned the travel into a
    // press (a GameCube pad's own trigger, a port without an SDL pad), the analog R past the game's own
    // threshold (GCNController::UpdateImpl: 150).
    constexpr uint8_t kGamePress = 150;
    const bool hop = (s.button & (PAD_TRIGGER_R | PAD_TRIGGER_Z)) != 0 || s.triggerR >= kGamePress;
    s.button &= static_cast<u16>(~(PAD_TRIGGER_R | PAD_TRIGGER_Z));
    s.triggerR = 0;
    if ((s.button & PAD_BUTTON_B) != 0) {
        s.button &= static_cast<u16>(~PAD_BUTTON_A); // a real brake, never a hop
    }
    if (LeftBumperHeld(port)) {
        s.button |= PAD_TRIGGER_L;
        s.triggerL = 255;
    }

    const KartStatus kart = mkw::KartObjectManager::Get().Status(static_cast<uint32_t>(p.racer));
    const uint32_t frame = raceinfo.FrameCounter().Get();
    const bool stepped = frame != p.frameWas;
    p.frameWas = frame;
    auto sendHop = [&](bool on) {
        if (on) {
            s.button |= PAD_TRIGGER_R;
            s.triggerR = 255;
        }
    };
    if (!kart.Valid()) {
        sendHop(hop);
        p.hopWas = hop;
        return;
    }
    const uint32_t f0 = kart.Flags0().Get(), f1 = kart.Flags1().Get(), air = kart.Airtime().Get();
    const uint32_t racer = static_cast<uint32_t>(p.racer);
    if (!p.autoDriftChecked) {
        p.autoDriftChecked = true;
        const bool autoDrift = kart.Flags().Has(KartStatus::kFlagAutoDrift);
        const char* cc = "";
        p.wheelieSpeed = WheelieSpeedFor(&cc);
        RT_LOGF("simple", "player %u (racer %u, %s) races with Simple controls; game drift %s; %s, wheelie speed %.2f%c",
                port + 1, racer + 1, p.bike ? "bike" : "kart", autoDrift ? "AUTOMATIC (wrong)" : "manual", cc,
                p.wheelieSpeed, 10);
    }
    const bool onGround = air == 0;
    // A trick can come off a trickable surface, a jump pad or a boost ramp (RampBoost: the game sets no Trickable
    // there; the round 2 playtest's missing boost ramp tricks).
    const bool trickableNow =
        (f1 & KartStatus::kTrickable) != 0 || (f0 & (KartStatus::kJumpPad | KartStatus::kRampBoost)) != 0;
    const bool busy = (f1 & (KartStatus::kInAction | KartStatus::kOverZipper)) != 0;
    const bool press = hop && !p.hopWas;
    p.hopWas = hop;
    if (!hop) {
        p.used = false;
    }
    uint16_t pulse = 0;

    if (stepped) {
        // Takeoff / landing (one step behind).
        const bool takeoff = !onGround && p.airWas == 0;
        const bool landed = onGround && p.airWas > 0;
        const int32_t ramp = kart.RampType().Get();
        if (onGround) {
            p.takeoffTrickable = false;
            p.takeoffRamp = trickableNow ? std::max(-1, ramp) : -1; // (on the takeoff surface)
        } else {
            p.takeoffTrickable |= trickableNow;
            p.takeoffRamp = std::max(p.takeoffRamp, ramp);
        }
        if ((f1 & (KartStatus::kTrickStart | KartStatus::kInATrick)) != 0 && p.pending) {
            p.pending = false;
            p.resend = false;
            // (A plain trickable surface: Trickable with no boost ramp type and no jump pad.)
            SIMPLE_LOG("player %u (racer %u): trick seen (air %u, %s)%c", port + 1, racer + 1, air,
                       (f0 & KartStatus::kJumpPad) != 0 ? "jump pad"
                       : p.takeoffRamp >= 0             ? "boost ramp"
                                                        : "plain trickable surface",
                       10);
        }
        if (landed) {
            if (p.pending) {
                SIMPLE_LOG("player %u (racer %u): landed without the trick (air %u)%c", port + 1, racer + 1,
                        p.airWas, 10);
            }
            p.pending = false;
            p.resend = false;
            if (p.used && hop) {
                // Still held from the trick press: from now on it's R again, a fresh press, so the game hops
                // into a drift (MK8's land-into-drift).
                p.used = false;
                SIMPLE_LOG("player %u (racer %u): landed holding the button: hop%c", port + 1, racer + 1, 10);
            }
        }
        if (takeoff && p.pending) {
            p.resend = true; // a press older than the game's buffer: once more now the racer is in the air
        }
        p.airWas = air;
    }

    // A new press on a trick ramp, or in the trick window after a trickable takeoff: a trick, not a hop.
    const bool trickWindow =
        !busy && ((onGround && trickableNow) || (!onGround && air <= kTrickWindowLast && (p.takeoffTrickable || trickableNow)));
    if (stepped && press && trickWindow && (f1 & KartStatus::kInATrick) == 0) {
        p.used = true;
        p.pending = true;
        p.pendingDir = TrickDirection(s, p.bike, onGround);
        p.resend = false;
        if (p.sincePulse >= 2) {
            pulse = p.pendingDir;
        } else {
            p.resend = true;
        }
        SIMPLE_LOG("player %u (racer %u): trick %s sent (%s, air %u; +8 %08X Trickable %d, ramp type %d, boost ramp %d, jump pad %d)%c",
                   port + 1, racer + 1, DirName(p.pendingDir), onGround ? "on the ramp" : "in the air", air, f1,
                   (f1 & KartStatus::kTrickable) != 0 ? 1 : 0, kart.RampType().Get(),
                   (f0 & KartStatus::kRampBoost) != 0 ? 1 : 0, (f0 & KartStatus::kJumpPad) != 0 ? 1 : 0, 10);
    } else if (stepped && p.resend && p.pending && p.sincePulse >= 2 && !onGround && air <= kTrickWindowLast) {
        p.resend = false;
        pulse = p.pendingDir;
        SIMPLE_LOG("player %u (racer %u): trick %s sent again at takeoff (air %u)%c", port + 1, racer + 1,
                DirName(pulse), air, 10);
    }
    sendHop(hop && !p.used);
    const bool hopOut = hop && !p.used;
    if (hopOut && !p.hopSent) {
        SIMPLE_LOG("player %u (racer %u): hop sent (%s, air %u)%c", port + 1, racer + 1,
                   std::fabs(Axis(s.stickX)) >= kTrickStick ? "stick to the side: drift" : "stick centred", air, 10);
    }
    p.hopSent = hopOut;

    // New drift (logged for the test; the game does it).
    const bool drifting = (f0 & KartStatus::kDriftManual) != 0;
    if (stepped && drifting && !p.drifting) {
        SIMPLE_LOG("player %u (racer %u): drifting%c", port + 1, racer + 1, 10);
    }
    if (stepped) {
        p.sinceDrift = !drifting && p.drifting ? 0 : std::min(p.sinceDrift + 1, 99u);
        p.drifting = drifting;
    }

    // Wheelie (bikes; docs/8-player/43 section 4 and round 4). The player's own: flick the stick up (D-pad up for
    // them), flick it down to end it. The automatic one, on driving conditions:
    // - out of a mini-turbo: the drift's boost starts and the stick is back near straight: at once, any speed;
    // - on a straight line: ~1 s really straight near this class's top speed, then a cooldown after it ends;
    // - again: a wheelie that ran out on the game's time limit, still straight on the gas: at once, no cooldown.
    // An automatic wheelie ends as soon as the stick turns.
    if (p.bike && stepped) {
        const bool wheelie = (f0 & KartStatus::kWheelie) != 0;
        const float x = std::fabs(Axis(s.stickX)), y = Axis(s.stickY);
        const bool flickUp = p.upArmed && y >= kFlickUp && x < kFlickSide;
        const bool flickDown = p.downArmed && y <= -kFlickUp && x < kFlickSide;
        p.upArmed = flickUp ? false : (p.upArmed || y < kFlickRest);
        p.downArmed = flickDown ? false : (p.downArmed || y > -kFlickRest);
        const mkw::KartMove move = mkw::KartObjectManager::Get().Move(racer);
        const float speed = move.Valid() ? move.SpeedRatioCapped().Get() : 0.f;
        p.autoAge = std::min(p.autoAge + 1, 99u);
        if (p.wheelieCooldown > 0) {
            --p.wheelieCooldown;
        }
        if (p.again > 0) {
            --p.again;
        }
        // Can wheelie now: on the ground on the gas, nothing else going on.
        const bool free = !busy && onGround && (s.button & PAD_BUTTON_A) != 0 && !hop && !trickableNow &&
                          (f0 & (KartStatus::kHop | KartStatus::kDriftManual)) == 0;
        if (wheelie && !p.wheelie) {
            p.autoWheelie = p.autoAge < 10;
            p.wheelieSteps = 0;
            p.again = 0;
            SIMPLE_LOG("player %u (racer %u): wheelie on (%s, speed %.2f)%c", port + 1, racer + 1,
                       p.autoWheelie ? p.autoWhy : "player", speed, 10);
        } else if (!wheelie && p.wheelie) {
            if (p.wheelieSteps >= kWheelieRanOut && free && x < kWheelieTurn && speed >= kAgainSpeed) {
                // The game's time limit, not the player: keep it going.
                p.again = kAgainWindow;
                SIMPLE_LOG("player %u (racer %u): wheelie ran out after %u steps: again%c", port + 1, racer + 1,
                           p.wheelieSteps, 10);
            } else {
                p.wheelieCooldown = kWheelieCooldown;
            }
            p.autoWheelie = false;
        }
        if (wheelie) {
            ++p.wheelieSteps;
        }
        const bool straight = free && x < kStraightStick && speed >= p.wheelieSpeed && !wheelie;
        p.straight = straight ? p.straight + 1 : 0;
        const bool miniTurbo = p.sinceDrift <= kMiniTurboWindow && (f0 & KartStatus::kBoost) != 0;
        const char* why = nullptr;
        if (!wheelie && free && pulse == 0 && p.sincePulse >= 2) {
            if (flickUp) {
                why = "player";
            } else if (p.again > 0 && x < kWheelieTurn && speed >= kAgainSpeed && (p.again % 4) == 0) {
                why = "again";
            } else if (miniTurbo && x < kWheelieTurn && p.autoAge >= 4) {
                why = "mini-turbo";
            } else if (p.straight >= kWheelieAfter && p.wheelieCooldown == 0) {
                why = "straight line";
            }
        }
        if (why != nullptr) {
            pulse = PAD_BUTTON_UP;
            p.straight = 0;
            if (flickUp) {
                SIMPLE_LOG("player %u (racer %u): wheelie sent (stick flicked up, speed %.2f)%c", port + 1, racer + 1,
                           speed, 10);
            } else {
                p.autoAge = 0;
                p.autoWhy = why;
                SIMPLE_LOG("player %u (racer %u): automatic wheelie sent (%s, speed %.2f)%c", port + 1, racer + 1, why,
                           speed, 10);
            }
        }
        // Ending it: a flick down; turning, for an automatic one (before the game's own end); steering hard for a
        // moment, for the player's own.
        const float turnAt = p.autoWheelie ? kWheelieTurn : kHardSteer;
        p.turn = wheelie && x > turnAt ? p.turn + 1 : 0;
        if (pulse == 0 && p.sincePulse >= 2 && wheelie &&
            (flickDown || p.turn >= (p.autoWheelie ? kWheelieTurnReads : kHardSteerReads))) {
            pulse = PAD_BUTTON_DOWN;
            SIMPLE_LOG("player %u (racer %u): wheelie ended (%s)%c", port + 1, racer + 1,
                       flickDown ? "stick flicked down" : p.autoWheelie ? "turning" : "steering hard", 10);
            p.turn = 0;
        }
        p.wheelie = wheelie;
    }

    // A pulse lasts one read, so the next read is its release (the game takes only new D-pad presses).
    s.button |= pulse;
    p.sincePulse = pulse != 0 ? 0 : std::min(p.sincePulse + 1, 99u);

    if (SimpleLogLevel() >= 2 && (++p.reads % 30) == 0) {
        const mkw::KartMove move = mkw::KartObjectManager::Get().Move(racer);
        RT_LOGF("simple", "player %u: +4 %08X +8 %08X air %u ramp %d speed %.2f | buttons %04X stick %d,%d%c", port + 1,
                f0, f1, air, kart.RampType().Get(), move.Valid() ? move.SpeedRatioCapped().Get() : -1.f, s.button,
                s.stickX, s.stickY, 10);
    }
}

} // namespace

void SetPortRacer(uint32_t port, uint32_t racer, bool simple, bool bike) {
    if (port >= kPorts) {
        return;
    }
    Port& p = g_ports[port];
    p = {};
    p.racer = static_cast<int32_t>(racer);
    p.simple = simple;
    p.bike = bike;
    if (p.simple) {
        RT_LOGF("simple", "player %u drives racer %u with Simple controls (%s)%c", port + 1, racer + 1,
                bike ? "bike" : "kart", 10);
    }
}

void ClearPorts() { g_ports = {}; }

bool TestForcesSimple(uint32_t port) { return port < kPorts && (TestSimpleMask() & (1u << port)) != 0; }

void ApplyTestInput(PADStatus* statuses) {
    if (TestInputs().empty()) {
        return;
    }
    static uint32_t s_reads = 0;
    ++s_reads;
    for (const TestInput& t : TestInputs()) {
        if (s_reads < t.from || s_reads > t.to) {
            continue;
        }
        PADStatus& s = statuses[t.port];
        s.err = PAD_ERR_NONE;
        if (t.trigger) {
            // As aurora hands a pad's trigger over: the travel, and the digital bit from its activation zone
            // (31150 / 32767 of the travel) on; trigger_feel.cpp then makes that the click.
            constexpr int32_t kActivationZone = 242;
            s.triggerR = static_cast<u8>(t.x);
            if (t.x >= kActivationZone) {
                s.button |= PAD_TRIGGER_R;
            }
        } else {
            s.stickX = static_cast<s8>(t.x);
            s.stickY = static_cast<s8>(t.y);
        }
    }
}

void Apply(PADStatus* statuses) {
    bool any = false;
    for (const Port& p : g_ports) {
        any |= p.simple && p.racer >= 0;
    }
    if (!any) {
        return;
    }
    // Countdown and race only: the menus (and the course flyover, the results) keep the normal layout.
    const mkw::Raceinfo raceinfo = mkw::Raceinfo::Get();
    const uint32_t stage = raceinfo.Valid() ? raceinfo.RaceStage().Get() : mkw::Raceinfo::kStageIntro;
    const bool racing = stage == mkw::Raceinfo::kStageCountdown || stage == mkw::Raceinfo::kStageRace;
    for (uint32_t port = 0; port < kPorts; ++port) {
        Port& p = g_ports[port];
        if (!p.simple || p.racer < 0 || static_cast<uint32_t>(p.racer) >= mkw::kRacerCount) {
            continue;
        }
        if (!racing) {
            if (p.frameWas != 0 || p.hopWas) {
                ResetRace(p);
            }
            continue;
        }
        try {
            ApplyPort(port, statuses[port], raceinfo);
        } catch (const Memory::AccessViolation&) {
            ResetRace(p);
        }
    }
}

} // namespace SimpleControls
