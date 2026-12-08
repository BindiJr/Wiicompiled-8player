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
#include <utility>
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
// Tricks from the left stick (round 7, doc 43 section 10; the detector reworked in round 8, section 11, to the
// usual practice for stick gestures). One detector for the trick flicks and the bike's wheelie flicks:
// - A flick starts when the stick is past kFlickTo having moved kFlickTravel within kFlickSteps steps (speed, not
//   where it started: a wind-up from off the centre still counts), and the stick was back under kFlickBack since
//   the last one.
// - Its direction is decided over a short peak window (kPeakWindowGround / Air steps): each 90-degree sector's
//   reach past kFlickTo, added up; the biggest wins, and another sector than the first needs kSectorStick more
//   (stickiness on the diagonals).
// - Snapback: after a flick the opposite way is locked out until the stick has settled near the centre
//   (kSettleSteps under kFlickFrom) or kOppositeSteps after it ended. In the air it's ignored; on the ground it
//   takes over only when held longer past kFlickTo (a wind-up just before the real flick), else it's ignored.
// - Out past kFlickBack for more than kHoldSteps is a hold (a steer), not a flick.
// - On the ground a trick press waits for the takeoff (the game can't trick before; a bike's up stays up, no
//   wheelie on the ramp); a flick on the road is kept kFlickRemember steps (the game's own buffer) for a trick
//   surface. In the air's trick window it's sent at once.
// The game's own trick buffer decides whether a trick comes of it, as for the D-pad.
constexpr float kFlickFrom = 0.3f;
constexpr float kFlickTo = 0.7f;
constexpr float kFlickTravel = 0.55f;
constexpr uint32_t kFlickSteps = 4;
constexpr float kFlickBack = 0.4f;
constexpr uint32_t kPeakWindowGround = 4;
constexpr uint32_t kPeakWindowAir = 2;
constexpr float kSectorStick = 0.3f;
constexpr uint32_t kSettleSteps = 3;
constexpr uint32_t kOppositeSteps = 8;
constexpr uint32_t kHoldSteps = 9;
constexpr uint32_t kFlickRemember = 14;
constexpr uint32_t kPathBefore = 4; // the raw stick logged around each flick: steps before its start ...
constexpr uint32_t kPathAfter = 10; // ... and after
// Round 9 (doc 43 section 12, "tricking to the left or right ... takes it at an angle"): a trick flick's X isn't a
// steer. While a flick on a trick surface or in the air's trick window is out (and for up to kFlickSteps steps
// of the stick leaving the centre fast there, before it's known to be a flick) the game gets the steer from
// before the flick instead (0 if that was a hard steer itself), as the base game's D-pad trick doesn't steer. It
// steers again once the stick is back under kFlickBack, has moved on to another direction (a steer), or has been
// held kTrickSteerHold steps.
constexpr uint32_t kTrickSteerHold = 20;
constexpr float kLeaveFast = 0.3f;  // moved this much in 2 steps, away from the centre: maybe a flick starting
// RT (round 6, doc 43 section 9): with MKW_SIMPLE_RT_TRICK=1, every RT press that goes out as a hop also sends the
// trick press, and on a trick surface or in the trick window RT is the trick alone. Off by default from round 7.
// A trick the game starts within this many steps of a trick press is logged as that press's.
constexpr uint32_t kTrickPressSeen = 30;
// Wheelie (bikes), variant B "lean" (doc 43 section 9): the stick up is the wheelie, for as long as it's held.
// Nothing starts one on its own.
// A flick up (the detector above) starts one at once; a flick down ends it.
constexpr float kFlickSide = 0.5f;          // held up: |x| under this
constexpr float kHoldUp = 0.75f;            // held up past this (|x| under kFlickSide): a wheelie that ends
                                            // (the game's 3 s limit, a bump, a hop) is sent again ...
constexpr float kHoldSpeed = 0.3f;          // ... at the game's own speed floor for a wheelie (Kart::Move ratio)
constexpr uint32_t kHoldGap = 10;           // ... at most every this many steps
constexpr uint32_t kWheelieRanOut = 178;    // a wheelie this many steps long ended on the game's time limit (180)
constexpr float kHardSteer = 0.85f;         // a wheelie ends on steering this hard ...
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
    const char* pendingWhy = "";// its source, for the log: RT / stick flick
    bool resend = false;        // re-send as soon as the last pulse has been released
    bool takeoffTrickable = false;
    int32_t takeoffRamp = -1;   // highest boost ramp type (RampType) seen around the takeoff, -1 none
    bool drifting = false;      // DriftManual last read (to log a new drift)
    bool wheelie = false;       // Wheelie last read
    bool autoDriftChecked = false;
    uint32_t airWas = 0;
    uint32_t sincePulse = 99;   // reads since a D-pad pulse was sent
    uint16_t pressDir = 0;      // a trick press (hop or stick flick) still to send (the last pulse not released yet)
    const char* pressWhy = "";  // its source, for the log: hop press / stick flick
    uint32_t pressAge = 99;     // steps since a trick press was sent
    bool armed = true;          // the stick was under kFlickBack since the last flick started
    uint32_t settled = 0;       // steps the stick has been under kFlickFrom
    std::array<std::pair<int8_t, int8_t>, 32> hist{}; // the raw stick, a ring
    uint32_t histN = 0;
    // The flick under way: Window (its direction being decided), then Road (placed when it ends), Ramp (held for
    // the takeoff), InAir (sent), Rival (the other way during the lockout, on the ground), Ignored (in the air).
    enum class Ex : uint8_t { None, Window, Road, Ramp, InAir, Rival, Ignored };
    Ex ex = Ex::None;
    uint32_t winSteps = 0;
    std::array<float, 4> winArea{}; // per sector (up, down, left, right): the reach past kFlickTo, added up
    uint32_t winLead = 0;       // the sector it started in
    uint16_t exDir = 0;
    float exArea = 0.f;
    uint32_t exOutSteps = 0;    // steps out past kFlickBack since it started
    uint16_t lastDir = 0;       // the last flick that counted ...
    float lastArea = 0.f;       // ... its reach past kFlickTo, added up
    uint32_t lastEndAge = 99;   // ... steps since it ended
    uint16_t rememberDir = 0;   // a flick on the road, for a trick surface within kFlickRemember steps
    uint32_t rememberAge = 99;
    uint32_t pathFrom = 0, pathCross = 0, pathDue = 0; // the raw-stick log line (hist numbers)
    uint16_t pathDir = 0;
    bool steerHeld = false;     // the game gets holdX for X (a trick flick is out), set on stepped reads
    int8_t holdX = 0;
    uint32_t leaving = 0;       // steps the stick has been leaving the centre fast in the trick window
    bool steerHoldLogged = false;
    bool stickOpen = false;     // the pending trick is a stick flick's, held for the takeoff (not sent yet)
    bool airSteerLogged = false;
    bool surfaceWas = false;    // trickableNow last step (level-2 log)
    bool trickWas = false;      // TrickStart / InATrick last step
    uint32_t turn = 0;
    uint32_t upHeld = 0;        // steps the stick has been held up (kHoldUp, |x| under kFlickSide)
    uint32_t upAge = 99;        // steps since a wheelie press (D-pad up) was sent
    const char* upWhy = "";     // its cause (for the log): stick flicked up / held up
    uint32_t wheelieSteps = 0;  // steps the wheelie on now has lasted
    uint32_t frameWas = 0;      // Raceinfo's frame counter last read: unchanged = no physics step ran (pause)
    uint32_t reads = 0;
};
std::array<Port, kPorts> g_ports{};
uint32_t g_reads = 0; // PAD reads so far (the test switches' read numbers)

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

float Axis(int8_t v) { return std::clamp(static_cast<float>(v) / 127.f, -1.f, 1.f); }

// MKW_SIMPLE_RT_TRICK=1: RT tricks too (round 6); off, RT only hops and drifts.
bool RtTricks() {
    static const bool s_on = [] {
        const char* v = EnvSwitches::Get("MKW_SIMPLE_RT_TRICK");
        return v != nullptr && v[0] != 0 && v[0] != '0';
    }();
    return s_on;
}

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

// The stick's 90-degree sector (dominant axis): 0 up, 1 down, 2 left, 3 right.
uint32_t Sector(float x, float y) {
    return std::fabs(x) > std::fabs(y) ? (x > 0 ? 3u : 2u) : (y > 0 ? 0u : 1u);
}
uint16_t SectorDir(uint32_t sector) {
    constexpr uint16_t kDirs[4] = {PAD_BUTTON_UP, PAD_BUTTON_DOWN, PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT};
    return kDirs[sector & 3u];
}

uint16_t Opposite(uint16_t dir) {
    return dir == PAD_BUTTON_UP     ? PAD_BUTTON_DOWN
           : dir == PAD_BUTTON_DOWN ? PAD_BUTTON_UP
           : dir == PAD_BUTTON_LEFT ? PAD_BUTTON_RIGHT
                                    : PAD_BUTTON_LEFT;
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
        RT_LOGF("simple", "player %u (racer %u, %s) races with Simple controls; game drift %s%c", port + 1, racer + 1,
                p.bike ? "bike" : "kart", autoDrift ? "AUTOMATIC (wrong)" : "manual", 10);
    }
    const bool onGround = air == 0;
    // A trick can come off a trickable surface, a jump pad or a boost ramp (RampBoost: the game sets no Trickable
    // there; the round 2 playtest's missing boost ramp tricks).
    const bool trickableNow =
        (f1 & KartStatus::kTrickable) != 0 || (f0 & (KartStatus::kJumpPad | KartStatus::kRampBoost)) != 0;
    const bool busy = (f1 & (KartStatus::kInAction | KartStatus::kOverZipper)) != 0;
    // Round 10 (doc 43 section 13): over a half-pipe the stick's flick is the half-pipe trick (the game's trick
    // input there, buffered by the game), so for the stick only a hit counts as busy.
    const bool halfPipe = (f1 & KartStatus::kOverZipper) != 0 && !onGround;
    const bool stickBusy = (f1 & KartStatus::kInAction) != 0;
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
        if (takeoff && (trickableNow || p.surfaceWas)) {
            SIMPLE_LOG("player %u (racer %u): took off a trick surface (read %u)%c", port + 1, racer + 1, g_reads, 10);
        }
        if (SimpleLogLevel() >= 2 && trickableNow != p.surfaceWas) {
            RT_LOGF("simple", "player %u: trick surface %s (read %u, air %u)%c", port + 1, trickableNow ? "on" : "off",
                    g_reads, air, 10);
        }
        p.surfaceWas = trickableNow;
        const bool trickOn =
            (f1 & (KartStatus::kTrickStart | KartStatus::kInATrick | KartStatus::kHalfPipeTrick)) != 0;
        if (trickOn && p.pending) {
            p.pending = false;
            p.resend = false;
            p.stickOpen = false;
            // (A plain trickable surface: Trickable with no boost ramp type and no jump pad.)
            SIMPLE_LOG("player %u (racer %u): trick seen (air %u, %s, %s)%c", port + 1, racer + 1, air,
                       (f1 & KartStatus::kOverZipper) != 0 ? "half-pipe"
                       : (f0 & KartStatus::kJumpPad) != 0  ? "jump pad"
                       : p.takeoffRamp >= 0                ? "boost ramp"
                                                           : "plain trickable surface",
                       p.pendingWhy, 10);
        } else if (trickOn && !p.trickWas && p.pressAge <= kTrickPressSeen) {
            // The game's buffer took a trick press (a hop's, or a stick flick's).
            p.pressAge = 99;
            SIMPLE_LOG("player %u (racer %u): trick seen (air %u, %s, %s)%c", port + 1, racer + 1, air,
                       (f1 & KartStatus::kOverZipper) != 0 ? "half-pipe"
                       : (f0 & KartStatus::kJumpPad) != 0  ? "jump pad"
                       : p.takeoffRamp >= 0                ? "boost ramp"
                                                           : "plain trickable surface",
                       p.pressWhy, 10);
        }
        p.pressAge = std::min(p.pressAge + 1, 99u);
        p.trickWas = trickOn;
        if (landed) {
            p.airSteerLogged = false;
            if (p.pending) {
                SIMPLE_LOG("player %u (racer %u): landed without the trick (air %u)%c", port + 1, racer + 1,
                        p.airWas, 10);
            }
            p.pending = false;
            p.resend = false;
            p.stickOpen = false;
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
    if (stepped && press && trickWindow && (f1 & KartStatus::kInATrick) == 0 && RtTricks()) {
        p.used = true;
        p.pending = true;
        p.pendingWhy = "RT";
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
        if (p.stickOpen) {
            p.stickOpen = false;
            SIMPLE_LOG("player %u (racer %u): trick %s sent at takeoff (air %u, stick flick)%c", port + 1, racer + 1,
                       DirName(pulse), air, 10);
        } else {
            SIMPLE_LOG("player %u (racer %u): trick %s sent again at takeoff (air %u)%c", port + 1, racer + 1,
                       DirName(pulse), air, 10);
        }
    }
    sendHop(hop && !p.used);
    const bool hopOut = hop && !p.used;
    if (hopOut && !p.hopSent) {
        const char* side = std::fabs(Axis(s.stickX)) >= kTrickStick ? "stick to the side: drift" : "stick centred";
        if (RtTricks()) {
            // The trick press goes with it: the game keeps it 14 frames, so a ramp right after the press tricks.
            p.pressDir = TrickDirection(s, p.bike, onGround);
            p.pressWhy = "hop press";
            SIMPLE_LOG("player %u (racer %u): hop sent (%s, air %u; trick press %s with it)%c", port + 1, racer + 1,
                       side, air, DirName(p.pressDir), 10);
        } else {
            SIMPLE_LOG("player %u (racer %u): hop sent (%s, air %u)%c", port + 1, racer + 1, side, air, 10);
        }
    }
    p.hopSent = hopOut;

    // Tricks from the left stick (rounds 7-8, doc 43 sections 10-11): one flick detector for the tricks and the
    // bike's wheelie flicks. The stick itself always goes to the game untouched (steering, air control); a flick
    // only adds a D-pad press. On the ground a trick press is held for the takeoff (pending + resend), so a bike's
    // up is never a wheelie there and a wind-up can still be overruled.
    uint16_t flickEvt = 0; // a flick decided this step (its direction), for the wheelie below
    const int8_t rawStickX = s.stickX; // (the wheelie reads the player's stick, not a held trick steer)
    if (stepped) {
        const float sx = Axis(s.stickX), sy = Axis(s.stickY);
        const float mag = std::max(std::fabs(sx), std::fabs(sy));
        const uint32_t sectorNow = Sector(sx, sy);
        p.hist[p.histN % p.hist.size()] = {static_cast<int8_t>(std::clamp<int>(s.stickX, -127, 127)),
                                           static_cast<int8_t>(std::clamp<int>(s.stickY, -127, 127))};
        ++p.histN;
        p.settled = mag < kFlickFrom ? std::min(p.settled + 1, 99u) : 0;
        p.armed = p.armed || mag < kFlickBack;
        if (p.ex == Port::Ex::None) {
            p.lastEndAge = std::min(p.lastEndAge + 1, 99u);
        }
        p.rememberAge = std::min(p.rememberAge + 1, 99u);
        if (p.rememberAge > kFlickRemember) {
            p.rememberDir = 0;
        }
        const bool stickWindow =
            !stickBusy && (f1 & (KartStatus::kInATrick | KartStatus::kHalfPipeTrick)) == 0 &&
            ((onGround && trickableNow) ||
             (!onGround && air <= kTrickWindowLast && (p.takeoffTrickable || trickableNow)) || halfPipe);
        if (p.stickOpen && onGround && !trickableNow) {
            p.stickOpen = false; // off the trick surface without a takeoff: no trick
            p.pending = false;
            p.resend = false;
        }
        // The raw stick around each flick (tuning from the playtest logs): logged kPathAfter steps after it.
        auto logPath = [&] {
            char line[kPathBefore * 12 + kPathAfter * 12 + 64];
            int n = 0;
            for (uint32_t k = p.pathFrom; k < p.histN && n < static_cast<int>(sizeof(line)) - 16; ++k) {
                const auto& h = p.hist[k % p.hist.size()];
                n += std::snprintf(line + n, sizeof(line) - n, "%s%d,%d", k == p.pathFrom ? "" : " ", h.first, h.second);
            }
            SIMPLE_LOG("player %u (racer %u): stick path, flick %s (x,y per step; it crossed at #%u): %s%c", port + 1,
                       racer + 1, DirName(p.pathDir), p.pathCross - p.pathFrom + 1, line, 10);
            p.pathDue = 0;
        };
        if (p.pathDue != 0 && p.histN >= p.pathDue) {
            logPath();
        }
        // The chosen flick's press: in the air's window sent now; on a trick surface held for the takeoff; on the
        // road kept for a trick surface ahead.
        auto place = [&](uint16_t dir, const char* where) {
            if (stickWindow && !onGround) {
                p.pressDir = dir;
                p.pressWhy = "stick flick";
                p.pending = true; // (for the log: seen, or landed without it)
                p.pendingWhy = "stick flick";
                p.pendingDir = dir;
                p.resend = false;
                p.stickOpen = false;
                SIMPLE_LOG("player %u (racer %u): stick flick %s: trick press %s sent (%s, air %u)%c", port + 1,
                           racer + 1, DirName(dir), DirName(dir), halfPipe ? "half-pipe" : "in the air", air, 10);
            } else if (stickWindow) {
                p.pending = true;
                p.pendingWhy = "stick flick";
                p.pendingDir = dir;
                p.resend = false;
                p.stickOpen = true;
                p.rememberDir = 0;
                SIMPLE_LOG("player %u (racer %u): stick flick %s: trick %s held for the takeoff (%s)%c", port + 1,
                           racer + 1, DirName(dir), DirName(dir), where, 10);
            } else if (onGround) {
                p.rememberDir = dir;
                p.rememberAge = 0;
                SIMPLE_LOG("player %u (racer %u): stick flick %s: kept for a trick surface (out and back)%c", port + 1,
                           racer + 1, DirName(dir), 10);
            }
        };
        auto ended = [&] {
            p.lastDir = p.exDir;
            p.lastArea = p.exArea;
            p.lastEndAge = 0;
        };
        // After a flick the opposite way is locked out (snapback) until the stick has settled near the centre or
        // kOppositeSteps have passed since it ended.
        const bool lockout = p.lastDir != 0 && p.lastEndAge <= kOppositeSteps && p.settled < kSettleSteps;
        // A flick starts: past kFlickTo, having moved kFlickTravel within kFlickSteps (speed, not start position).
        float travel = 0.f;
        if (p.histN > kFlickSteps) {
            const auto& old = p.hist[(p.histN - 1 - kFlickSteps) % p.hist.size()];
            travel = std::max(std::fabs(sx - Axis(old.first)), std::fabs(sy - Axis(old.second)));
        }
        // A flick ends (back under kFlickBack, or the stick swung on to another sector).
        auto finish = [&] {
            switch (p.ex) {
            case Port::Ex::Road:
                if (!stickBusy) {
                    place(p.exDir, "on the ramp");
                }
                ended();
                break;
            case Port::Ex::Ramp:
            case Port::Ex::InAir:
                ended();
                break;
            case Port::Ex::Rival:
                SIMPLE_LOG("player %u (racer %u): stick flick %s ignored (a rebound after %s)%c", port + 1, racer + 1,
                           DirName(p.exDir), DirName(p.lastDir), 10);
                break;
            default:
                break;
            }
            p.ex = Port::Ex::None;
        };
        // A flick starts in this sector, with this much reach already counted.
        auto start = [&](uint32_t sector, float area, bool lockedOut) {
            p.armed = false;
            p.exOutSteps = 0;
            p.exArea = area;
            p.exDir = SectorDir(sector);
            if (p.pathDue != 0) {
                logPath();
            }
            p.pathCross = p.histN - 1;
            p.pathFrom = p.pathCross >= kPathBefore ? p.pathCross - kPathBefore : 0;
            p.pathDue = p.pathCross + 1 + kPathAfter;
            p.pathDir = p.exDir;
            const bool opposite = lockedOut && p.exDir == Opposite(p.lastDir);
            if (opposite && !onGround) {
                p.ex = Port::Ex::Ignored;
                SIMPLE_LOG("player %u (racer %u): stick flick %s ignored (a rebound after %s, air %u)%c", port + 1,
                           racer + 1, DirName(p.exDir), DirName(p.lastDir), air, 10);
            } else if (opposite) {
                p.ex = Port::Ex::Rival;
            } else {
                p.ex = Port::Ex::Window;
                p.winSteps = 0;
                p.winArea = {};
                p.winLead = sector;
            }
        };
        if (p.ex == Port::Ex::None && p.armed && mag >= kFlickTo && travel >= kFlickTravel) {
            start(sectorNow, 0.f, lockout);
        }
        if (p.ex == Port::Ex::Window) {
            // The peak window: each sector's reach past kFlickTo, added up; the biggest wins, with stickiness
            // (another sector needs kSectorStick more than the first one's).
            ++p.winSteps;
            if (mag >= kFlickTo) {
                p.winArea[sectorNow] += mag;
            }
            if (p.winSteps >= (onGround ? kPeakWindowGround : kPeakWindowAir)) {
                uint32_t best = p.winLead;
                for (uint32_t k = 0; k < 4; ++k) {
                    if (k != best && p.winArea[k] > p.winArea[best] + kSectorStick) {
                        best = k;
                    }
                }
                p.exDir = SectorDir(best);
                p.exArea = p.winArea[best];
                p.pathDir = p.exDir;
                flickEvt = p.exDir;
                if (stickWindow) {
                    p.ex = onGround ? Port::Ex::Ramp : Port::Ex::InAir;
                    place(p.exDir, "on the ramp");
                } else {
                    p.ex = Port::Ex::Road;
                }
                if (mag >= kFlickTo && sectorNow != best) {
                    // The stick has already swung on to another sector (a wind-up the window didn't outweigh):
                    // this flick is over and the swing is a new one, its reach so far counted.
                    const float area = p.winArea[sectorNow];
                    finish();
                    start(sectorNow, area, true);
                    p.winArea[sectorNow] = area;
                }
            }
        } else if (p.ex != Port::Ex::None && mag >= kFlickBack) {
            p.exOutSteps = std::min(p.exOutSteps + 1, 99u);
            if (p.ex == Port::Ex::Rival && mag >= kFlickTo && SectorDir(sectorNow) == p.exDir) {
                p.exArea += mag;
                if (p.exArea > p.lastArea) {
                    // Held longer than the flick before it: that one was a wind-up.
                    SIMPLE_LOG("player %u (racer %u): stick flick %s over %s (a wind-up)%c", port + 1, racer + 1,
                               DirName(p.exDir), DirName(p.lastDir), 10);
                    flickEvt = p.exDir;
                    if (stickWindow) {
                        p.ex = onGround ? Port::Ex::Ramp : Port::Ex::InAir;
                        place(p.exDir, "on the ramp");
                    } else {
                        p.ex = Port::Ex::Road;
                        if (p.rememberDir == p.lastDir) {
                            p.rememberDir = 0;
                        }
                    }
                }
            }
            if (p.exOutSteps > kHoldSteps && (p.ex == Port::Ex::Road || p.ex == Port::Ex::Rival)) {
                p.ex = Port::Ex::None; // held: a steer, not a flick
            }
        }
        if (p.ex != Port::Ex::None && p.ex != Port::Ex::Window && mag < kFlickBack) {
            finish(); // back under kFlickBack: the flick is over
        }
        // A flick on the road just before a trick surface: held for its takeoff.
        if (p.rememberDir != 0 && halfPipe && stickWindow && !p.pending) {
            // A flick on the wall just before the launch: the half-pipe trick now.
            SIMPLE_LOG("player %u (racer %u): stick flick %s (on the wall): trick press %s sent (half-pipe, air %u)%c",
                       port + 1, racer + 1, DirName(p.rememberDir), DirName(p.rememberDir), air, 10);
            p.pressDir = p.rememberDir;
            p.pressWhy = "stick flick";
            p.pending = true;
            p.pendingWhy = "stick flick";
            p.pendingDir = p.rememberDir;
            p.resend = false;
            p.stickOpen = false;
            p.rememberDir = 0;
        }
        if (p.rememberDir != 0 && stickWindow && onGround && !p.pending) {
            SIMPLE_LOG("player %u (racer %u): stick flick %s: trick %s held for the takeoff (out and back, %u steps "
                       "before the ramp)%c",
                       port + 1, racer + 1, DirName(p.rememberDir), DirName(p.rememberDir), p.rememberAge, 10);
            p.pending = true;
            p.pendingWhy = "stick flick";
            p.pendingDir = p.rememberDir;
            p.resend = false;
            p.stickOpen = true;
            p.rememberDir = 0;
        }
        // Round 9: a trick flick's X held at the steer from before it.
        const bool trickFlick =
            p.ex == Port::Ex::Ramp || p.ex == Port::Ex::InAir || p.ex == Port::Ex::Ignored ||
            ((p.ex == Port::Ex::Window || p.ex == Port::Ex::Rival) && stickWindow);
        const bool movedOn = p.ex != Port::Ex::Window && mag >= kFlickBack && SectorDir(sectorNow) != p.exDir;
        float fast = 0.f;
        if (p.histN > 2) {
            const auto& two = p.hist[(p.histN - 3) % p.hist.size()];
            fast = mag - std::max(std::fabs(Axis(two.first)), std::fabs(Axis(two.second)));
        }
        p.leaving = p.ex == Port::Ex::None && stickWindow && mag >= kFlickFrom && fast >= kLeaveFast
                        ? p.leaving + 1
                        : (p.ex == Port::Ex::None && mag >= kFlickFrom && p.leaving > 0 && p.leaving <= kFlickSteps
                               ? p.leaving + 1
                               : 0);
        const bool hold = (trickFlick && !movedOn && p.exOutSteps <= kTrickSteerHold) ||
                          (p.ex == Port::Ex::None && p.leaving > 0 && p.leaving <= kFlickSteps);
        if (hold && !p.steerHeld) {
            // The steer from before: kFlickSteps before the flick started (or the stick started leaving).
            const uint32_t back = p.ex == Port::Ex::None ? 3u : kFlickSteps + 1 + p.exOutSteps;
            const auto& pre = p.histN > back ? p.hist[(p.histN - 1 - back) % p.hist.size()] : p.hist[0];
            p.holdX = std::fabs(Axis(pre.first)) < kFlickTo ? pre.first : 0;
            p.steerHoldLogged = false;
        }
        p.steerHeld = hold;
        if (hold && !p.steerHoldLogged && std::fabs(sx) >= kTrickStick) {
            p.steerHoldLogged = true;
            SIMPLE_LOG("player %u (racer %u): trick flick: steer held at x %d (stick x %d, %s, air %u)%c", port + 1,
                       racer + 1, p.holdX, s.stickX, onGround ? "on the ramp" : "in the air", air, 10);
        }
    }
    if (p.steerHeld) {
        s.stickX = p.holdX;
    }
    if (stepped && !onGround && p.trickWas && std::fabs(Axis(s.stickX)) >= kTrickStick && !p.airSteerLogged) {
        p.airSteerLogged = true;
        SIMPLE_LOG("player %u (racer %u): steering in the trick (air %u, stick x %d to the game)%c", port + 1,
                   racer + 1, air, s.stickX, 10);
    }
    if (p.pressDir != 0 && pulse == 0 && p.sincePulse >= 2) {
        pulse = p.pressDir;
        p.pressDir = 0;
        p.pressAge = 0;
    }

    // New drift (logged for the test; the game does it).
    const bool drifting = (f0 & KartStatus::kDriftManual) != 0;
    if (stepped && drifting && !p.drifting) {
        SIMPLE_LOG("player %u (racer %u): drifting%c", port + 1, racer + 1, 10);
    }
    if (stepped) {
        p.drifting = drifting;
    }

    // Wheelie (bikes; docs/8-player/43 section 9, variant B "lean"): the stick up is the wheelie (D-pad up for
    // them). A flick up starts one at once; while the stick stays held up, a wheelie that ends (the game's 3 s
    // limit, a bump, a hop) is sent again as soon as the bike is free. Letting go lets the game end it; a flick
    // down, or steering hard for a moment, ends it now. Nothing starts a wheelie on its own.
    if (p.bike && stepped) {
        const bool wheelie = (f0 & KartStatus::kWheelie) != 0;
        const float x = std::fabs(Axis(rawStickX)), y = Axis(s.stickY);
        // Flicks from the one detector above (its peak window, its snapback lockout).
        const bool flickUp = flickEvt == PAD_BUTTON_UP;
        const bool flickDown = flickEvt == PAD_BUTTON_DOWN;
        // Held up: for kHoldSteps (a hold, not a flick: the flick detector's own line between the two).
        p.upHeld = y >= kHoldUp && x < kFlickSide ? std::min(p.upHeld + 1, 99u) : 0;
        const bool heldUp = p.upHeld > kHoldSteps;
        const mkw::KartMove move = mkw::KartObjectManager::Get().Move(racer);
        const float speed = move.Valid() ? move.SpeedRatioCapped().Get() : 0.f;
        p.upAge = std::min(p.upAge + 1, 99u);
        // Can wheelie now: on the ground on the gas, nothing else going on.
        const bool free = !busy && onGround && (s.button & PAD_BUTTON_A) != 0 && !hop && !trickableNow &&
                          (f0 & (KartStatus::kHop | KartStatus::kDriftManual)) == 0;
        if (wheelie && !p.wheelie) {
            p.wheelieSteps = 0;
            SIMPLE_LOG("player %u (racer %u): wheelie on (%s, speed %.2f)%c", port + 1, racer + 1,
                       p.upAge < 10 ? p.upWhy : "D-pad", speed, 10);
        } else if (!wheelie && p.wheelie && p.wheelieSteps >= kWheelieRanOut) {
            SIMPLE_LOG("player %u (racer %u): wheelie ran out after %u steps (stick %s)%c", port + 1, racer + 1,
                       p.wheelieSteps, heldUp ? "held up: again" : "not held: done", 10);
        }
        if (wheelie) {
            ++p.wheelieSteps;
        }
        const char* why = nullptr;
        if (!wheelie && free && pulse == 0 && p.sincePulse >= 2) {
            if (flickUp) {
                why = "stick flicked up";
            } else if (heldUp && speed >= kHoldSpeed && p.upAge >= kHoldGap) {
                why = "stick held up";
            }
        }
        if (why != nullptr) {
            pulse = PAD_BUTTON_UP;
            p.upAge = 0;
            p.upWhy = why;
            SIMPLE_LOG("player %u (racer %u): wheelie sent (%s, speed %.2f)%c", port + 1, racer + 1, why, speed, 10);
        }
        p.turn = wheelie && x > kHardSteer ? p.turn + 1 : 0;
        if (pulse == 0 && p.sincePulse >= 2 && wheelie && (flickDown || p.turn >= kHardSteerReads)) {
            pulse = PAD_BUTTON_DOWN;
            SIMPLE_LOG("player %u (racer %u): wheelie ended (%s)%c", port + 1, racer + 1,
                       flickDown ? "stick flicked down" : "steering hard", 10);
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
    const uint32_t s_reads = ++g_reads;
    if (TestInputs().empty()) {
        return;
    }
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
    if (racing && SimpleLogLevel() >= 3) {
        // POW probe (round 9, doc 43 section 12): racers 1-3's state words +0x4 / +0x8 / +0xC / +0x10, logged when
        // they change (with MKW_EXP_POW_FRAME a POW from racer 1 hits the others), to find the game's POW flag.
        static std::array<std::array<uint32_t, 4>, 3> s_was{};
        if (g_reads % 120 == 0) {
            RT_LOGF("simple", "probe read %u: race frame %u%c", g_reads, raceinfo.FrameCounter().Get(), 10);
        }
        for (uint32_t r = 0; r < 3; ++r) {
            try {
                const mkw::KartStatus k = mkw::KartObjectManager::Get().Status(r);
                if (!k.Valid()) {
                    continue;
                }
                std::array<uint32_t, 4> now{};
                for (uint32_t w = 0; w < 4; ++w) {
                    now[w] = Memory::Read32(k.Address() + 4 + w * 4);
                }
                if (now != s_was[r]) {
                    RT_LOGF("simple", "probe read %u racer %u: +4 %08X +8 %08X +C %08X +10 %08X (changed %08X %08X %08X %08X)%c",
                            g_reads, r + 1, now[0], now[1], now[2], now[3], now[0] ^ s_was[r][0], now[1] ^ s_was[r][1],
                            now[2] ^ s_was[r][2], now[3] ^ s_was[r][3], 10);
                    s_was[r] = now;
                }
            } catch (const Memory::AccessViolation&) {
            }
        }
    }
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
