// Part of eight_view_mode.cpp: driver animation randomness kept off the race's dice.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.
// Split out of detail_culling.part.h on Dec 11, 2026 (same code, by topic).

// ---- Driver animation randomness kept off the race's dice -------------------------------------------
// Two DriverController updates of full-detail drivers draw from Raceinfo's second random generator (the
// one seeded from the race settings' Seed2, Raceinfo +8): USA 0x807BCAD0 (called from 0x807BC900 only
// for a driver whose low-detail byte +168 is clear) and 0x807B7FE4 (called from 0x807BD714 with the
// driver's +708 sub-object). That generator also rolls item boxes and item drops, so how many drivers
// animate decided item luck: how many are full detail, and which count as near a camera. 8-view changes
// both (the spectated racers' full-detail drivers, the extra cameras and culling passes), and the race
// went another way than the 4-player game (Launcher/Test-SimDiff.ps1, Dec 6, 2026: about 100 extra draws
// in 28 s, racer 6 got a different item at tick 1690; docs/8-player/44-technical-audit.md section 3).
// The base game has the same coupling (its 1- and 4-player races differ the same way). So while one of
// these runs for any driver, in any race, the generator holds a private state of ours instead (swapped
// in and out of the game's own Random object, so nothing is allocated): driver animation never moves the
// item dice, whatever the screens and cameras. Item luck then differs from the original game's sequence,
// which is random anyway. Kill switch MKW_EIGHT_VIEW_DRIVER_RANDOM=0 (the game's sharing).
namespace {
uint64_t g_driverAnimationRandom = 0; // the private state, 0 = not started this race (ResetPerRaceState)
bool g_inDriverAnimationRandom = false;

class DriverAnimationRandomScope {
public:
    explicit DriverAnimationRandomScope(uint32_t driver) {
        static const bool s_off = [] {
            const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_DRIVER_RANDOM");
            return v != nullptr && std::strcmp(v, "0") == 0;
        }();
        if (s_off || g_inDriverAnimationRandom || !mkw::DriverController(driver).Valid()) {
            return;
        }
        const mkw::Raceinfo raceinfo = mkw::Raceinfo::Get();
        const uint32_t random = raceinfo.Valid() ? Memory::Read32(raceinfo.Address() + 8) : 0;
        if (!IsGuestPointer(random)) {
            return;
        }
        const mkw::Random r(random);
        saved_ = (static_cast<uint64_t>(r.StateHigh().Get()) << 32) | r.StateLow().Get();
        if (g_driverAnimationRandom == 0) { // from the race's own seed: the same every run of the race
            g_driverAnimationRandom =
                ((static_cast<uint64_t>(r.SeedHigh().Get()) << 32) | r.SeedLow().Get()) ^ 0x9E3779B97F4A7C15ull;
        }
        r.StateHigh().Set(static_cast<uint32_t>(g_driverAnimationRandom >> 32));
        r.StateLow().Set(static_cast<uint32_t>(g_driverAnimationRandom));
        random_ = random;
        g_inDriverAnimationRandom = true;
    }
    ~DriverAnimationRandomScope() {
        if (random_ == 0) {
            return;
        }
        try {
            const mkw::Random r(random_);
            g_driverAnimationRandom = (static_cast<uint64_t>(r.StateHigh().Get()) << 32) | r.StateLow().Get();
            r.StateHigh().Set(static_cast<uint32_t>(saved_ >> 32));
            r.StateLow().Set(static_cast<uint32_t>(saved_));
        } catch (...) {
        }
        g_inDriverAnimationRandom = false;
    }
    DriverAnimationRandomScope(const DriverAnimationRandomScope&) = delete;
    DriverAnimationRandomScope& operator=(const DriverAnimationRandomScope&) = delete;

private:
    uint32_t random_ = 0;
    uint64_t saved_ = 0;
};
} // namespace

// USA 0x807BCAD0 (PAL 0x807CB530): r3 = the DriverController. Every driver, 8-view or not.
extern "C" void Driver_AnimationRandom_807cb530(CpuContext* ctx) {
    const DriverAnimationRandomScope scope(ctx->gpr[3]);
    MKW_GUEST_NEXT(807CB530)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807CB530, Driver_AnimationRandom_807cb530, "Driver_AnimationRandom_807cb530");

// USA 0x807BD714 (PAL 0x807CC174): r3 = the DriverController; it calls USA 0x807B7FE4, which draws.
extern "C" void Driver_AnimationUpdate_807cc174(CpuContext* ctx) {
    const DriverAnimationRandomScope scope(ctx->gpr[3]);
    MKW_GUEST_NEXT(807CC174)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807CC174, Driver_AnimationUpdate_807cc174, "Driver_AnimationUpdate_807cc174");
