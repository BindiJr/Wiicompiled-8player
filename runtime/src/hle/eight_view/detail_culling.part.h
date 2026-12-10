// Part of eight_view_mode.cpp: full detail for the spectated racers, culling for screens 4-7.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.
#include "gx_worker.h" // shadow settings marker (doc 55)
#include "runtime_config.h" // [video] shadow_fade (doc 55)

// ---- Full detail for the spectated racers ------------------------------------------------------
// Screens 5-8 follow CPUs, which the game builds in low detail: the "_4" archive only, an LOD
// kart and a low-detail driver. Up close in a chase camera that shows. Four things change that:
//   - ArchiveMgr::LoadKartArchive gets kind 0 (full + LOD) instead of 2 (LOD only) for them;
//   - their kart is the single full-detail model (BRRESHandle above);
//   - DriverMgr::IsPlayerComputer answers "full detail" for them;
//   - the full-detail driver's model pair is made into one model drawn everywhere.
namespace {
// Test switch MKW_EIGHT_VIEW_SPECTATOR_DETAIL=0: spectated racers keep the low-detail drivers the game
// gave them (Launcher/Test-SimDiff.ps1: whether their full-detail, animated drivers change the race).
bool SpectatorDetail() {
    static const bool s_off = [] {
        const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_SPECTATOR_DETAIL");
        return v != nullptr && std::strcmp(v, "0") == 0;
    }();
    return g_state.active && !s_off;
}

// Low-detail driver models of spectated racers, kept hidden on every screen.
std::vector<uint32_t> g_hiddenDriverModels;

// The archive kind last loaded for each racer (0 = full + LOD, 2 = LOD only, 0xFF = not seen).
// The full-detail setup is only used for a spectated racer whose full archive really was loaded:
// a race started from the menus can load the archives through another path, and building a
// full-detail driver without its data panics in DriverLimbs.
std::array<uint8_t, kPlayerCount> g_archiveKind = [] {
    std::array<uint8_t, kPlayerCount> a{};
    a.fill(0xFF);
    return a;
}();

bool HasFullArchive(uint32_t player) { return player < kPlayerCount && g_archiveKind[player] == 0; }

// The one decision "this spectated racer gets the full-detail kart and driver", used by the kart
// model (BRRESHandle), the driver setup (IsPlayerComputer) and the driver's model pair
// (MakeSpectatorDriverSingle), so the three can't disagree.
bool FullDetailDriver(uint32_t player) { return SpectatorDetail() && IsSpectated(player) && HasFullArchive(player); }
void ClearHiddenDriverModels() { g_hiddenDriverModels.clear(); }
} // namespace

// ArchiveMgr::LoadKartArchive(mgr, playerId, kart, character, ?, kind in r8, ...) (USA 0x8053B900),
// called by RaceScene::OnEnter: kind 0 = full + LOD archives, 2 = "_4" (LOD) only.
// In a race started from the menus the archives are loaded before 8-view is switched on (the race
// scenario only gets its screen count on a later Racedata::InitRace), so the racers it will spectate
// are predicted here with Activate's rule: the first racers in order with no screen, one per extra
// screen (8 screens for 3-4 local players, 4 for 2).
bool WillBeSpectated(uint32_t player) {
    if (g_state.active || !Enabled()) {
        return false;
    }
    const uint32_t scenario = RaceScenario();
    if (scenario == 0 || !ModeSupported(mkw::RaceScenario(scenario).Settings().GameMode().Get())) {
        return false;
    }
    const uint32_t locals = mkw::RaceScenario(scenario).LocalCount().Get();
    if (locals < 2 || locals > kNativeLocals) {
        return false;
    }
    std::array<uint8_t, kPlayerCount> predicted{};
    const uint32_t count = PickSpectated(scenario, ScreensFor(locals) - locals, predicted, false);
    for (uint32_t i = 0; i < count; ++i) {
        if (predicted[i] == player) {
            return true;
        }
    }
    return false;
}

// The course flyover's racers for pads 5-8: in that pre-8-view scene (settings GameType 5, see
// WillBeSpectated), the racer pad 5+i will drive is predicted[i]. Returns that i, or -1.
int32_t FlyoverPadSlot(uint32_t player) {
    if (g_state.active || !Enabled()) {
        return -1;
    }
    const uint32_t scenario = RaceScenario();
    if (scenario == 0 || !ModeSupported(mkw::RaceScenario(scenario).Settings().GameMode().Get()) ||
        mkw::RaceScenario(scenario).Settings().GameType().Get() != mkw::Settings::kGameTypeCourseFlyover) {
        return -1;
    }
    const uint32_t locals = mkw::RaceScenario(scenario).LocalCount().Get();
    if (locals < 2 || locals > kNativeLocals) {
        return -1;
    }
    std::array<uint8_t, kPlayerCount> predicted{};
    const uint32_t count = PickSpectated(scenario, ScreensFor(locals) - locals, predicted, false);
    for (uint32_t i = 0; i < count && i < kExtraLocals; ++i) {
        if (predicted[i] == player) {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

extern "C" void ArchiveMgr_LoadKartArchive_80540e3c(CpuContext* ctx) {
    const uint32_t player = ctx->gpr[4];
    if ((SpectatorDetail() && IsSpectated(player)) || WillBeSpectated(player)) {
        ctx->gpr[8] = 0;
    }
    if (!g_state.active && player < kPlayerCount && Enabled()) {
        RT_LOGF("eight-view", "kart archive for racer %u before 8-view: kind %u%s%c", player + 1, ctx->gpr[8],
                WillBeSpectated(player) ? " (will be spectated)" : "", 10);
    }
    if (player < kPlayerCount) {
        g_archiveKind[player] = static_cast<uint8_t>(ctx->gpr[8]);
        if (g_state.active) {
            RT_LOGF("eight-view", "kart archive for racer %u: kind %u%s%c", player + 1, ctx->gpr[8],
                    IsSpectated(player) ? " (spectated)" : "", 10);
        }
    }
    MKW_GUEST_NEXT(80540E3C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80540E3C, ArchiveMgr_LoadKartArchive_80540e3c, "ArchiveMgr_LoadKartArchive_80540e3c");

// DriverMgr::IsPlayerComputer(playerId) (USA 0x807AEB5C; despite the name: 0 = low-detail driver).
// It answers 0 for a CPU-type racer with no screen, and the spectated racers only get their screens
// after the drivers are built. With 0, DriverController::Load sets the driver up for the low-detail
// model (+168) and the full model from the full archive is left unanimated (arms straight out).
//
// The game asks the same question in one other place: Item::Player::Init (USA 0x8078E6D4) stores the
// answer at Item::Player +25, and Item::Player::DecideItem (USA 0x8078FC2C) then rolls the racer's
// item from the players' odds table instead of the CPUs'. Answering 1 there gave the spectated CPU
// racers a human's item odds, so the race ran differently with 8-view on (Launcher/Test-SimDiff.ps1,
// Dec 7, 2026: racer 6 rolled a Triple Mushroom where the 4-player game gives it one Mushroom, and
// used it at tick 1690; every random generator still matched). So during Item::Player::Init a
// CPU-type racer on a spectator screen gets 0, as it does with no screen, and keeps CPU odds; every
// other racer gets the game's own answer (a player-type racer, pads 5-8 included, gets 1).
namespace {
bool g_inItemPlayerInit = false;
} // namespace

extern "C" void ItemPlayer_Init_807976e0(CpuContext* ctx) {
    struct Scope {
        Scope() { g_inItemPlayerInit = true; }
        ~Scope() { g_inItemPlayerInit = false; }
    } scope;
    MKW_GUEST_NEXT(807976E0)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807976E0, ItemPlayer_Init_807976e0, "ItemPlayer_Init_807976e0");

extern "C" void DriverMgr_IsPlayerComputer_807bd5bc(CpuContext* ctx) {
    const uint32_t player = ctx->gpr[3];
    MKW_GUEST_NEXT(807BD5BC)(ctx);
    if (g_inItemPlayerInit) {
        // The item odds question. By now a spectated racer has its screen, and the game says 1 for any
        // racer with a screen. For a CPU-type racer that 8-view put on a screen, the answer the game
        // gives it with no screen: 0.
        const uint32_t scenario = RaceScenario();
        if (g_state.active && IsSpectated(player) && scenario != 0 && player < kPlayerCount &&
            mkw::RaceScenario(scenario).Player(player).IsCpu()) {
            ctx->gpr[3] = 0;
        }
        return;
    }
    // Also before 8-view is on: a race from the menus first plays the course flyover in a scene
    // built before Activate (screen count 1), with the racers it will spectate already given their
    // full archives (ArchiveMgr_LoadKartArchive, WillBeSpectated). Set up as low-detail there, their
    // full models were drawn unanimated, arms straight out, through the whole flyover (audit T7a,
    // user playtest Dec 1, 2026).
    const bool flyover = !g_state.active && WillBeSpectated(player) && HasFullArchive(player);
    if (FullDetailDriver(player) || flyover) {
        static std::array<bool, kPlayerCount> s_logged{};
        if (flyover && ctx->gpr[3] == 0 && player < kPlayerCount && !s_logged[player]) {
            s_logged[player] = true;
            RT_LOGF("eight-view", "driver: racer %u set up for full detail before 8-view (course flyover)%c",
                    player + 1, 10);
        }
        ctx->gpr[3] = 1;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x807BD5BC, DriverMgr_IsPlayerComputer_807bd5bc, "DriverMgr_IsPlayerComputer_807bd5bc");

// ---- Items held and thrown by spectated CPUs: as the 4-player game has them ----------------------
// A full-detail driver changes where its racer's items are. Two places:
//   - The held item's position. Item::Obj::UpdateWithClipping (USA 0x807995A4) places an item a racer
//     holds or drags through USA 0x807C2CBC (PAL 0x807D171C; r3 = DriverController, r4 picks one of
//     the two hold points), which reads the driver's hold points at DriverController +1728..+1748 (two
//     Vec3s). DriverController::__ct sets them to fixed values ((0, 50, 50) and (0, 50, -50)). Load
//     then poses a full-detail driver's model and stores the hands' places there, and the full-detail
//     driver rewrites them from its animation every frame. A low-detail driver keeps the __ct values.
//   - The throw. Item::Player::OnObjTetherEnd (USA 0x8078F91C) calls the driver's throw step (USA
//     0x807C3D38, PAL 0x807D2798). For a full-detail driver (+168 clear) near a camera (+180 clear) it
//     plays the throw animation and hands it the item (+1756 = 4, +1760 = the item): the item stays
//     in the hand (the item code checks those two) until the driver's update (USA 0x807BD714) has
//     counted +1756 down to 0 and cleared +1760, so it leaves on the animation's frame. Any other
//     driver only plays the throw voice and lets go at once.
// The 4-player game gives every CPU a low-detail driver, but 8-view gives the CPUs it spectates on
// screens 5-8 full-detail ones (above), so their shells and bananas were held and thrown from other
// places: on course 0x14 racer 8's green shell landed ~30 units away and hit racer 5 a tick later, and
// in a balloon battle a banana from racer 6 was elsewhere, so the AI drew once more from the race's
// random generator (Launcher/Test-SimDiff.ps1, Dec 7, 2026; docs/8-player/44-technical-audit.md
// section 3). The race then played out differently from the 4-player game.
//
// So for a CPU on a spectator screen with a full-detail driver: while 0x807C2CBC runs, the hold points
// read are the __ct values (saved when the controller is made), and the animated ones are put back
// after; and the throw step runs in full (voice and the arm-swing animations on the driver and kart
// models), but the hand-off is undone: +1756 and +1760 get back the values they had before the step,
// which is all the low-detail path leaves. So the driver swings its arm on screens 5-8 while the item
// is let go at once, as in the 4-player game. What screens 5-8 show stays full detail.
// Racers on screens 1-4 and players 5-8 on pads keep the game's own behaviour.
//
// Kill switch MKW_EIGHT_VIEW_ITEM_PARITY=0: spectated CPUs hold and throw from their full-detail
// driver's hands, as before (their races then differ from the 4-player game's).
namespace {
bool ItemParity() {
    static const bool s_off = [] {
        const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_ITEM_PARITY");
        return v != nullptr && std::strcmp(v, "0") == 0;
    }();
    return !s_off;
}

constexpr uint32_t kHoldPointsOffset = 1728; // DriverController +1728..+1748: two Vec3s
constexpr uint32_t kHoldPointWords = 6;
using HoldPoints = std::array<uint32_t, kHoldPointWords>;

// Each DriverController's hold points as __ct left them, by controller address (made again per race).
std::vector<std::pair<uint32_t, HoldPoints>> g_ctorHoldPoints;

HoldPoints ReadHoldPoints(uint32_t ctrl) {
    HoldPoints p{};
    for (uint32_t i = 0; i < kHoldPointWords; ++i) {
        p[i] = Memory::Read32(ctrl + kHoldPointsOffset + 4 * i);
    }
    return p;
}

void WriteHoldPoints(uint32_t ctrl, const HoldPoints& p) {
    for (uint32_t i = 0; i < kHoldPointWords; ++i) {
        Memory::Write32(ctrl + kHoldPointsOffset + 4 * i, p[i]);
    }
}

// The driver of a CPU-type racer on a spectator screen that has a full-detail driver: the drivers whose
// item handling differs from the 4-player game's.
bool SpectatedCpuFullDriver(const mkw::DriverController& driver) {
    if (!g_state.active || !ItemParity() || !driver.Valid() || driver.LowDetail().Get() != 0) {
        return false;
    }
    const mkw::KartParams params = driver.Pointers().Params();
    const uint32_t player = params.Valid() ? params.PlayerIndex().Get() : 0xFFu;
    const uint32_t scenario = RaceScenario();
    return player < kPlayerCount && scenario != 0 && FullDetailDriver(player) &&
           mkw::RaceScenario(scenario).Player(player).IsCpu();
}
} // namespace

// DriverController::__ct (PAL 0x807C7364): keep the hold points it sets.
extern "C" void DriverController_ct_807c7364(CpuContext* ctx) {
    const uint32_t ctrl = ctx->gpr[3];
    MKW_GUEST_NEXT(807C7364)(ctx);
    if (!IsGuestPointer(ctrl)) {
        return;
    }
    const HoldPoints p = ReadHoldPoints(ctrl);
    for (auto& entry : g_ctorHoldPoints) {
        if (entry.first == ctrl) {
            entry.second = p;
            return;
        }
    }
    g_ctorHoldPoints.emplace_back(ctrl, p);
}
REGISTER_NATIVE_WRAPPER_AS(0x807C7364, DriverController_ct_807c7364, "DriverController_ct_807c7364");

// USA 0x807C2CBC: a held item's place from the driver's hold points.
extern "C" void DriverController_HeldItemPlace_807d171c(CpuContext* ctx) {
    const mkw::DriverController driver(ctx->gpr[3]);
    const auto it = std::find_if(g_ctorHoldPoints.begin(), g_ctorHoldPoints.end(),
                                 [&](const auto& entry) { return entry.first == driver.Address(); });
    if (it == g_ctorHoldPoints.end() || !SpectatedCpuFullDriver(driver)) {
        MKW_GUEST_NEXT(807D171C)(ctx);
        return;
    }
    const uint32_t ctrl = driver.Address();
    const HoldPoints animated = ReadHoldPoints(ctrl);
    WriteHoldPoints(ctrl, it->second);
    MKW_GUEST_NEXT(807D171C)(ctx);
    WriteHoldPoints(ctrl, animated);
}
REGISTER_NATIVE_WRAPPER_AS(0x807D171C, DriverController_HeldItemPlace_807d171c, "DriverController_HeldItemPlace_807d171c");

// The throw's animations. The step starts them at their first frame (ModelTransformator::PlayAnmNoBlend,
// USA 0x8055304C) and keeps the item in the hand for +1756 frames, so in the game the item leaves as the
// arm reaches its release pose. Undoing the hand-off lets the item go at once, so the animations are moved
// on by those frames: the arm is at its release pose as the item appears, and the swing plays on from there.
namespace {
// ModelTransformator* of a model (the driver's at DriverController +108, the kart's at KartModel +124).
uint32_t ModelTransformator(uint32_t model) {
    const uint32_t holder = IsGuestPointer(model) ? Memory::Read32(model + 40) : 0;
    return IsGuestPointer(holder) ? holder : 0;
}

// The animation object (nw4r::g3d::AnmObj*) of animation `anim` when it is the one playing in its slot,
// else 0. ModelTransformator::GetAnmHolderByIdx (PAL 0x80557234) gives the holder; its +4 is its slot,
// ModelTransformator +36 the holder playing in each slot, holder +12 the AnmObj.
uint32_t PlayingAnm(CpuContext* ctx, uint32_t transformator, uint32_t anim) {
    if (transformator == 0) {
        return 0;
    }
    ctx->gpr[3] = transformator;
    ctx->gpr[4] = anim;
    MKW_GUEST_FUNC(80557234)(ctx);
    const uint32_t holder = ctx->gpr[3];
    if (!IsGuestPointer(holder)) {
        return 0;
    }
    const uint32_t slot = Memory::Read32(holder + 4);
    const uint32_t playing = Memory::Read32(transformator + 36);
    if (slot == 0xFFFFFFFFu || !IsGuestPointer(playing) || Memory::Read32(playing + 4 * slot) != holder) {
        return 0;
    }
    const uint32_t anm = Memory::Read32(holder + 12);
    return IsGuestPointer(anm) ? anm : 0;
}

// nw4r::g3d::AnmObj virtuals: +0x1C SetFrame(f1), +0x20 GetFrame() -> f1, +0x2C GetUpdateRate() -> f1.
double AnmCall(CpuContext* ctx, uint32_t anm, uint32_t slot, double arg = 0.0) {
    ctx->gpr[3] = anm;
    ctx->fpr[1].d = arg;
    InvokeIndirectCpu(Memory::Read32(Memory::Read32(anm) + slot), ctx);
    return ctx->fpr[1].d;
}

void AdvanceAnm(CpuContext* ctx, uint32_t anm, uint32_t frames) {
    const double rate = AnmCall(ctx, anm, 0x2C);
    const double frame = AnmCall(ctx, anm, 0x20);
    AnmCall(ctx, anm, 0x1C, frame + rate * static_cast<double>(frames));
}

// The kart model's throw animations (Kart::Link USA 0x8058A820 plays 1, 0x8058A82C plays 9).
constexpr uint32_t kKartThrowAnims[] = {1, 9};
} // namespace

// USA 0x807C3D38: the driver's throw step (r3 = DriverController, r4 = the item).
extern "C" void DriverController_ThrowStep_807d2798(CpuContext* ctx) {
    const mkw::DriverController driver(ctx->gpr[3]);
    if (!SpectatedCpuFullDriver(driver)) {
        MKW_GUEST_NEXT(807D2798)(ctx);
        return;
    }
    // DriverController +1756 (frames the thrown item stays in the hand) and +1760 (that item).
    constexpr uint32_t kThrowHoldFrames = 1756, kThrowHoldItem = 1760;
    constexpr uint32_t kDriverModel = 108, kDriverAnim = 250, kKartModel = 8, kKartTransformatorModel = 124;
    const uint32_t ctrl = driver.Address();
    const uint32_t frames = Memory::Read32(ctrl + kThrowHoldFrames);
    const uint32_t item = Memory::Read32(ctrl + kThrowHoldItem);

    const CpuContext entry = *ctx;
    const uint32_t pointers = Memory::Read32(ctrl);
    const uint32_t kartModel = IsGuestPointer(pointers) ? Memory::Read32(pointers + kKartModel) : 0;
    const uint32_t kartTransformator =
        IsGuestPointer(kartModel) ? ModelTransformator(Memory::Read32(kartModel + kKartTransformatorModel)) : 0;
    uint32_t kartAnmBefore[std::size(kKartThrowAnims)] = {};
    double kartFrameBefore[std::size(kKartThrowAnims)] = {};
    for (size_t i = 0; i < std::size(kKartThrowAnims); ++i) {
        kartAnmBefore[i] = PlayingAnm(ctx, kartTransformator, kKartThrowAnims[i]);
        kartFrameBefore[i] = kartAnmBefore[i] != 0 ? AnmCall(ctx, kartAnmBefore[i], 0x20) : 0.0;
    }
    *ctx = entry;

    MKW_GUEST_NEXT(807D2798)(ctx);
    const uint32_t held = Memory::Read32(ctrl + kThrowHoldFrames);
    const bool handedOff = Memory::Read32(ctrl + kThrowHoldItem) != item || held != frames;
    Memory::Write32(ctrl + kThrowHoldFrames, frames);
    Memory::Write32(ctrl + kThrowHoldItem, item);
    if (!handedOff || held == 0 || held > 60) {
        return; // the low-detail path: no swing to line up
    }

    const CpuContext done = *ctx;
    const uint32_t driverTransformator = ModelTransformator(Memory::Read32(ctrl + kDriverModel));
    if (const uint32_t anm = PlayingAnm(ctx, driverTransformator, Memory::Read16(ctrl + kDriverAnim))) {
        AdvanceAnm(ctx, anm, held);
    }
    for (size_t i = 0; i < std::size(kKartThrowAnims); ++i) {
        const uint32_t anm = PlayingAnm(ctx, kartTransformator, kKartThrowAnims[i]);
        // Only an animation the step (re)started: a new one, or one sent back to an earlier frame.
        if (anm != 0 && (anm != kartAnmBefore[i] || AnmCall(ctx, anm, 0x20) < kartFrameBefore[i])) {
            AdvanceAnm(ctx, anm, held);
        }
    }
    *ctx = done;
}
REGISTER_NATIVE_WRAPPER_AS(0x807D2798, DriverController_ThrowStep_807d2798, "DriverController_ThrowStep_807d2798");

// A full-detail driver comes as a pair of ModelDirectors (DriverController +0xD8 / +0xDC), flagged
// 0x100 (drawn on screens whose bit 0x10000 << screen is set: its owner's) and 0x200 (drawn where
// that bit is clear). Screens 4-7 have no usable bit (it collides with other flags), and three
// places fold or combine per-screen results over screens 0-3, so for a spectated racer the pair is
// turned into one model drawn everywhere: the full model loses 0x100, the low one becomes an
// owner-only model with no owner (see ModelDirector_ScreenCheck).
namespace {
void MakeSpectatorDriverSingle(uint32_t ctrl) {
    const mkw::DriverController driver(ctrl);
    const mkw::KartParams params = driver.Pointers().Params();
    const uint32_t player = params.Valid() ? params.PlayerIndex().Get() : 0xFFu;
    // Only a driver that was set up for full detail (DriverMgr::IsPlayerComputer answered 1): drawing
    // the full model of a driver set up for low detail shows it unanimated, arms straight out. Without
    // full detail the game's own pair stays, and the low-detail model is what screens 5-8 see.
    if (!FullDetailDriver(player)) {
        return;
    }
    constexpr uint32_t kOwner = mkw::ModelDirector::kFlagOwnerOnly;
    constexpr uint32_t kPair = mkw::ModelDirector::kFlagOwnerOnly | mkw::ModelDirector::kFlagNotOwner;
    for (const uint32_t md : {driver.ModelA(), driver.ModelB()}) {
        if (md == 0) {
            continue;
        }
        const mkw::GuestRef<uint32_t> flags = mkw::ModelDirector(md).Flags();
        const uint32_t value = flags.Get();
        if ((value & kOwner) != 0) {
            flags.Set(value & ~kPair);
        } else if ((value & mkw::ModelDirector::kFlagNotOwner) != 0) {
            flags.Set((value & ~kPair) | kOwner);
            g_hiddenDriverModels.push_back(md);
        }
    }
}
} // namespace

// ModelDirector screen check (USA 0x80558F74; md in r3, screen in r4, flags at md+4): records in
// the model's per-screen mask whether it is drawn on that screen. For a 0x100 model that is "bit
// 0x10000 << screen is set"; for screens 4-7 that bit is one of the default flags (0x00B00000), so
// a hidden spectator driver model is checked with those bits cleared.
//
// The same check switches full and low detail by camera distance, read from the model's ClipInfo
// at +0x0C + 4 * screen: four floats, so for screens 4-7 it read the culling flags or the next
// ClipInfo, and a model's full and low-detail versions could both be drawn there. For those screens
// the distance from the spectator culling pass is given for the call. The check reads nothing else of the
// ClipInfo (USA 0x80558F74: one float at clip +0x0C + 4 * screen) and calls nothing, so for the call the
// model's ClipInfo pointer (ModelDirector +0x44) is aimed at a word of our own holding the distance
// (g_distanceScratch, made at Kart::Manager::__ct), instead of writing the distance past the ClipInfo's 4
// floats: over its own flags, the next ClipInfo's position pointer, or past the pool's end (audit A7).
// Without that word (allocation failed) the old way is kept.
uint32_t g_distanceScratch = 0; // 4 guest bytes for the spectator distance, per race (ResetPerRaceState)
extern "C" void ModelDirector_ScreenCheck_8055d2f4(CpuContext* ctx) {
    const uint32_t md = ctx->gpr[3];
    const uint32_t screen = ctx->gpr[4];
    uint32_t distanceAddr = 0;
    uint32_t distance = 0;
    std::optional<mkw::ScopedGuestWrite<uint32_t>> spectatorDistance;
    std::optional<mkw::ScopedGuestWrite<uint32_t>> clipRedirect;
    // Screens 8-11 only with the scratch word: the old way would write further past the ClipInfo.
    const uint32_t distanceScreens = IsGuestPointer(g_distanceScratch) ? kMaxScreens : kBankedScreens;
    if (g_state.active && screen >= kNativeLocals && screen < distanceScreens && SpectatorDistance(md, screen, distanceAddr, distance)) {
        if (IsGuestPointer(g_distanceScratch)) {
            Memory::Write32(g_distanceScratch, distance);
            clipRedirect.emplace(mkw::ModelDirector(md).ClipPointer(), g_distanceScratch - 0x0Cu - 4u * screen);
        } else {
            spectatorDistance.emplace(mkw::GuestRef<uint32_t>(distanceAddr), distance);
        }
    }
    // Owner bits: no model is owned by screens 4-7 (their "0x10000 << screen" bits are default
    // flags 0x00B00000), so for those screens, and for a hidden spectator driver model on any
    // screen, the check runs with bits 16-23 clear: an owner's model is not drawn, its low-detail
    // stand-in is. (With the default bits read as ownership, a human's kart pair could end up with
    // neither model drawn on screens 4-7: only its shadow showed.)
    const bool hidden = !g_hiddenDriverModels.empty() &&
        std::find(g_hiddenDriverModels.begin(), g_hiddenDriverModels.end(), md) != g_hiddenDriverModels.end();
    const mkw::GuestRef<uint32_t> flags = mkw::ModelDirector(md).Flags();
    const uint32_t value = flags.Get();
    const bool clearOwners = hidden || (g_state.active && screen >= kNativeLocals && (value & 0x300u) != 0);
    if (clearOwners) {
        const mkw::ScopedGuestWrite<uint32_t> noOwners(flags, value & ~0x00FF0000u);
        MKW_GUEST_NEXT(8055D2F4)(ctx);
    } else {
        MKW_GUEST_NEXT(8055D2F4)(ctx);
    }
    // spectatorDistance puts the saved distance back here (after the owner bits, as before).
}
REGISTER_NATIVE_WRAPPER_AS(0x8055D2F4, ModelDirector_ScreenCheck_8055d2f4, "ModelDirector_ScreenCheck_8055d2f4");

// ---- Culling for screens 4-7 -------------------------------------------------------------------
// ClipInfoMgr::Update builds one frustum per screen, for the global screen count of screens, into a
// four-entry table (manager +0x1C, 96 bytes each), taking screen i's camera from a camera list
// (PAL 0x809C1868: +4 count, +8 camera array). It then sets each object's ClipInfo flags[screen]
// (u8[4] at ClipInfo +0x20, bit 0 = culled). Neither table has room for screens 4-7.
//
// So Update runs twice: first with the camera list shifted four entries on, which fills slots 0-3
// with screens 4-7's culling, copied into g_spectatorClip; then normally, for screens 0-3. When a
// model is drawn on screen 4-7 (SetDisableDrawScnOptionsFromClipInfo), its saved flag is put in the
// slot the game reads for the duration of the call.
//
// MKW_EIGHT_VIEW_CULL=0 turns this off and clears every culled flag instead (nothing culled), the
// earlier behaviour, for comparison.
namespace {

bool CullingDisabled() {
    static const bool off = [] {
        const char* value = EnvSwitches::Get("MKW_EIGHT_VIEW_CULL");
        return value != nullptr && std::strcmp(value, "0") == 0;
    }();
    return off;
}

uint32_t g_clipPool = 0;
// Screens 4-11's culling (index = screen - kNativeLocals): one spectator pass per bank of 4 screens (4-7, and
// 8-11 with 12 screens), each filling the ClipInfo's 4 screen slots.
constexpr uint32_t kSpectatorSlots = kMaxScreens - kNativeLocals;
static_assert(kSpectatorSlots % mkw::ClipInfo::kScreenSlots == 0, "whole banks of ClipInfo screen slots");
std::vector<std::array<uint8_t, kSpectatorSlots>> g_spectatorClip; // per ClipInfo, flags for screens 4-11
std::vector<std::array<uint32_t, kSpectatorSlots>> g_spectatorDistance; // per ClipInfo, distances for screens 4-11
bool g_spectatorClipValid = false;

// The ClipInfo at index i of a pool (mkw::ClipInfoMgr::Entry), and its four per-screen flags read as
// one word, as the game itself tests them.
mkw::ClipInfo ClipAt(uint32_t pool, uint32_t i) { return mkw::ClipInfoMgr().Entry(pool, i); }
mkw::GuestRef<uint32_t> AllScreenFlags(mkw::ClipInfo clip) {
    return mkw::GuestRef<uint32_t>(clip.ScreenFlags(0).Address());
}
// A model's ClipInfo, read without a check, as before (the callers check the pool index).
mkw::ClipInfo ModelClip(uint32_t md) { return mkw::ClipInfo(mkw::ModelDirector(md).ClipPointer().Get()); }

void ClearCulledFlags(uint32_t pool, uint32_t used) {
    for (uint32_t i = 0; i < used && i < mkw::ClipInfoMgr::kAssumedMaxEntries; ++i) {
        const mkw::ClipInfo clip = ClipAt(pool, i);
        for (uint32_t s = 0; s < mkw::ClipInfo::kScreenSlots; ++s) {
            const mkw::GuestRef<uint8_t> flags = clip.ScreenFlags(s);
            const uint8_t value = flags.Get();
            if (value & mkw::ClipInfo::kFlagCulled) {
                flags.Set(static_cast<uint8_t>(value & ~mkw::ClipInfo::kFlagCulled));
            }
        }
    }
}

} // namespace

// ClipInfos whose screen 0 culled bit was cleared for the spectator screens (see below); screen 0
// itself still doesn't draw them.
std::vector<uint8_t> g_slot0Unculled;
std::vector<uint8_t> g_itemClip; // per ClipInfo: 1 when it belongs to an item object

// Culling with each cell's real view (B28): per ClipInfo, bit s = outside screen s's view (CaptureViewOutside).
std::vector<uint16_t> g_viewOutside; // per ClipInfo: bit s set = outside screen s's real view
bool g_viewOutsideValid = false;
uint32_t g_cullViewFrames = 0;
// MKW_EIGHT_VIEW_CAMERALOG=1 (docs/8-player/74 section 10, culling vs the cell): once, at the 600th Update, the four
// frustum slots as the previous Update left them (manager +0x1C, 96 bytes each) and the first cameras of the camera
// list (PAL 0x809C1868: +4 count, +8 array), as floats, to compare the culling volume with each cell's view.
void LogCullingFrustums(uint32_t manager) {
    static const bool s_on = EnvSwitches::Get("MKW_EIGHT_VIEW_CAMERALOG") != nullptr;
    static uint32_t s_calls = 0;
    if (!s_on || ++s_calls != 600 || !IsGuestPointer(manager)) {
        return;
    }
    const auto floats = [](uint32_t addr, uint32_t count) {
        std::string out;
        char buf[24];
        for (uint32_t i = 0; i < count; ++i) {
            std::snprintf(buf, sizeof(buf), " %.4g", Memory::ReadFloat32(addr + i * 4u));
            out += buf;
        }
        return out;
    };
    RT_LOGF("eight-view", "cameralog: manager %08X words:%s%c", manager, [&] {
        std::string out;
        char buf[16];
        for (uint32_t i = 0; i < 16; ++i) {
            std::snprintf(buf, sizeof(buf), " %08X", Memory::Read32(manager + i * 4u));
            out += buf;
        }
        return out;
    }().c_str(), 10);
    // The frustum table: a pointer among the manager's first words (96 bytes a screen: six planes of 4 floats).
    for (const uint32_t at : {0x1Cu, 0x20u, 0x24u, 0x14u}) {
        const uint32_t table = Memory::Read32(manager + at);
        if (!IsGuestPointer(table) || table == Memory::Read32(manager + 0x10)) {
            continue;
        }
        for (uint32_t slot = 0; slot < mkw::ClipInfo::kScreenSlots; ++slot) {
            RT_LOGF("eight-view", "cameralog: +%02X frustum %u:%s%c", at, slot, floats(table + slot * 96u, 24).c_str(), 10);
        }
    }
    // Objects inside the game's frustum (planes A, C, E, F: left, right, top, bottom, inward normals; the game's
    // own culled flag) against inside the view itself plus 10% (built from the same axes, half-angles
    // atan(1.1 tan(fovy / 2) x aspect) and atan(1.1 tan(fovy / 2))), for frustum slot 0 and its camera.
    {
        const uint32_t table = Memory::Read32(manager + 0x1C);
        const uint32_t pool = mkw::ClipInfoMgr(manager).Pool().Get();
        const uint32_t used = mkw::ClipInfoMgr(manager).Used().Get();
        const uint32_t camList = MKW_GADDR(809C1868);
        const uint32_t cam0 = Memory::Read32(Memory::Read32(camList + 8));
        if (IsGuestPointer(table) && IsGuestPointer(pool) && IsGuestPointer(cam0) && used <= mkw::ClipInfoMgr::kAssumedMaxEntries) {
            float f[22];
            for (uint32_t i = 0; i < 22; ++i) {
                f[i] = Memory::ReadFloat32(table + i * 4u);
            }
            const auto v = [&](uint32_t k) { return std::array<float, 3>{f[4 + k * 3], f[5 + k * 3], f[6 + k * 3]}; };
            const auto add = [](std::array<float, 3> a, std::array<float, 3> b, float k) {
                return std::array<float, 3>{a[0] + b[0] * k, a[1] + b[1] * k, a[2] + b[2] * k};
            };
            const auto norm = [](std::array<float, 3> a) {
                const float l = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
                return l > 0.0f ? std::array<float, 3>{a[0] / l, a[1] / l, a[2] / l} : a;
            };
            const auto dot = [](std::array<float, 3> a, std::array<float, 3> b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
            const std::array<float, 3> A = v(0), C = v(2), E = v(4), F = v(5);
            const std::array<float, 3> fwdH = norm(add(A, C, 1.0f)), fwdV = norm(add(E, F, 1.0f));
            const std::array<float, 3> right = norm(add(A, C, -1.0f));
            const std::array<float, 3> up = norm(add(E, F, -1.0f));
            const float fovy = Memory::ReadFloat32(cam0 + 16) * 3.14159265f / 180.0f;
            const float aspect = Memory::ReadFloat32(cam0 + 8) / std::max(1.0f, Memory::ReadFloat32(cam0 + 12));
            const float th = std::atan(1.1f * std::tan(fovy * 0.5f) * aspect), tv = std::atan(1.1f * std::tan(fovy * 0.5f));
            const auto plane = [&](const std::array<float, 3>& fwd, float a, const std::array<float, 3>& axis, float sign) {
                return norm(std::array<float, 3>{fwd[0] * std::sin(a) + axis[0] * std::cos(a) * sign,
                                                 fwd[1] * std::sin(a) + axis[1] * std::cos(a) * sign,
                                                 fwd[2] * std::sin(a) + axis[2] * std::cos(a) * sign});
            };
            const std::array<std::array<float, 3>, 4> planes = {plane(fwdH, th, right, 1.0f), plane(fwdH, th, right, -1.0f),
                                                                plane(fwdV, tv, up, 1.0f), plane(fwdV, tv, up, -1.0f)};
            const std::array<float, 3> eye{f[0], f[1], f[2]};
            uint32_t inGame = 0, inView = 0, notCulled = 0, counted = 0;
            for (uint32_t i = 0; i < used; ++i) {
                const mkw::ClipInfo clip = ClipAt(pool, i);
                const uint32_t posPtr = clip.PositionPointer();
                if (!IsGuestPointer(posPtr)) {
                    continue;
                }
                ++counted;
                const std::array<float, 3> d{Memory::ReadFloat32(posPtr) - eye[0], Memory::ReadFloat32(posPtr + 4) - eye[1],
                                             Memory::ReadFloat32(posPtr + 8) - eye[2]};
                const float r = Memory::ReadFloat32(clip.Address() + 4);
                const bool g = dot(A, d) >= -r && dot(C, d) >= -r && dot(E, d) >= -r && dot(F, d) >= -r;
                bool t = true;
                for (const auto& pl : planes) {
                    t = t && dot(pl, d) >= -r;
                }
                inGame += g;
                inView += t;
                notCulled += (clip.ScreenFlags(0).Get() & mkw::ClipInfo::kFlagCulled) == 0;
            }
            RT_LOGF("eight-view", "cameralog: screen 0 objects %u: inside the game's frustum %u, not culled (game's flag) %u, inside the view +10%% %u (fovy %.1f, aspect %.2f)%c",
                    counted, inGame, notCulled, inView, fovy * 180.0f / 3.14159265f, aspect, 10);
            uint32_t capturedIn = 0;
            for (uint32_t i = 0; i < used && i < g_viewOutside.size(); ++i) {
                capturedIn += (g_viewOutside[i] & 1u) == 0;
            }
            RT_LOGF("eight-view", "cameralog: cull view capture, screen 0: %u of %zu inside (valid %d); frustum now eye %.0f %.0f %.0f A %.3f %.3f %.3f F %.3f %.3f %.3f; camera 0 fovy %.2f w %.1f h %.1f; vert+ %.3f%c",
                    capturedIn, g_viewOutside.size(), g_viewOutsideValid ? 1 : 0, f[0], f[1], f[2], f[4], f[5], f[6], f[19], f[20], f[21],
                    Memory::ReadFloat32(cam0 + 16), Memory::ReadFloat32(cam0 + 8), Memory::ReadFloat32(cam0 + 12),
                    Memory::ReadFloat32(MKW_GADDR(80386F24)), 10);
        }
    }
    const uint32_t list = MKW_GADDR(809C1868);
    const uint32_t count = Memory::Read32(list + 4);
    const uint32_t array = Memory::Read32(list + 8);
    for (uint32_t i = 0; i < count && i < 4 && IsGuestPointer(array); ++i) {
        const uint32_t camera = Memory::Read32(array + i * 4u);
        if (IsGuestPointer(camera)) {
            RT_LOGF("eight-view", "cameralog: camera %u %08X:%s%c", i, camera, floats(camera, 40).c_str(), 10);
        }
    }
}

// ---- Culling with each cell's real view (doc 40 B28, docs/8-player/74 section 11) -------------------------------
// The game's frustum (ClipInfoMgr +0x1C, 96 bytes a screen slot: eye, near, then six inward unit normals; A, C, E, F
// are left, right, top, bottom) is built with tan(fovy) where the view uses tan(fovy / 2): twice the view's angle
// each way, so at 8-12 screens 30-70% of what a cell keeps is off its view. The game's culled flags also decide
// which objects it updates (about 40 places skip work for an object culled on all four slots: shadows, effects), so
// they are left exactly as the game sets them. Instead, each screen's real view (+10% in tan, plus the object's
// radius) is computed here from the same frustum axes and the screen's camera (fovy +16, canvas width / height +8 /
// +12, and the Vert+ scale at 0x80386F24), and only the per-screen draw decision
// (SetDisableDrawScnOptionsFromClipInfo) is handed "culled" for an object outside it: drawing only.
// MKW_EIGHT_VIEW_CULL_VIEW=1 turns it on (default off until timed); MKW_EIGHT_VIEW_CAMERALOG=1 counts without it.
bool CullViewOn() {
    static const bool on = [] {
        const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_CULL_VIEW");
        return v != nullptr && std::strcmp(v, "1") == 0;
    }();
    return on;
}
bool CullViewCount() {
    static const bool on = EnvSwitches::Get("MKW_EIGHT_VIEW_CAMERALOG") != nullptr;
    return on || CullViewOn();
}
uint64_t g_cullViewDrawn = 0, g_cullViewRemoved = 0; // model-screen draws the game would make / that left the view

// After a pass of ClipInfoMgr::Update has filled frustum slots 0..count-1 for screens first..first+count-1.
void CaptureViewOutside(uint32_t manager, uint32_t first, uint32_t count, uint32_t cameras) {
    const mkw::ClipInfoMgr clipMgr(manager);
    const uint32_t table = Memory::Read32(manager + 0x1C);
    const uint32_t pool = clipMgr.Pool().Get();
    const uint32_t used = std::min(clipMgr.Used().Get(), mkw::ClipInfoMgr::kAssumedMaxEntries);
    if (!IsGuestPointer(table) || !IsGuestPointer(pool) || !IsGuestPointer(cameras)) {
        return;
    }
    if (g_viewOutside.size() != used) {
        g_viewOutside.assign(used, 0);
    }
    using V = std::array<float, 3>;
    const auto norm = [](V a) {
        const float l = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
        return l > 0.0f ? V{a[0] / l, a[1] / l, a[2] / l} : a;
    };
    const auto dot = [](const V& a, const V& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    const float vertPlus = std::max(1.0f, Memory::ReadFloat32(MKW_GADDR(80386F24))); // Vert+ below 16:9
    for (uint32_t s = 0; s < count && s < mkw::ClipInfo::kScreenSlots && first + s < 16; ++s) {
        const uint32_t frustum = table + s * 96u;
        const uint32_t camera = Memory::Read32(cameras + (first + s) * 4u);
        if (!IsGuestPointer(camera)) {
            continue;
        }
        float f[22];
        for (uint32_t i = 0; i < 22; ++i) {
            f[i] = Memory::ReadFloat32(frustum + i * 4u);
        }
        const auto vec = [&](uint32_t k) { return V{f[4 + k * 3], f[5 + k * 3], f[6 + k * 3]}; };
        const V A = vec(0), C = vec(2), E = vec(4), F = vec(5);
        // Each pair is symmetric about its own bisector: left / right about A + C, top / bottom about E + F.
        const V fwdH = norm(V{A[0] + C[0], A[1] + C[1], A[2] + C[2]});
        const V fwdV = norm(V{E[0] + F[0], E[1] + F[1], E[2] + F[2]});
        const V right = norm(V{A[0] - C[0], A[1] - C[1], A[2] - C[2]});
        const V up = norm(V{E[0] - F[0], E[1] - F[1], E[2] - F[2]});
        const float fovy = Memory::ReadFloat32(camera + 16) * 3.14159265f / 180.0f;
        const float w = Memory::ReadFloat32(camera + 8), h = Memory::ReadFloat32(camera + 12);
        if (!(fovy > 0.1f && fovy < 3.0f && w > 0.0f && h > 0.0f)) {
            continue; // not a camera we can read: leave the screen to the game
        }
        const float t = 1.1f * std::tan(fovy * 0.5f);
        const float th = std::atan(t * w / h), tv = std::atan(t * vertPlus);
        const auto plane = [&](const V& fwd, float a, const V& axis, float sign) {
            return norm(V{fwd[0] * std::sin(a) + axis[0] * std::cos(a) * sign, fwd[1] * std::sin(a) + axis[1] * std::cos(a) * sign,
                          fwd[2] * std::sin(a) + axis[2] * std::cos(a) * sign});
        };
        const std::array<V, 4> planes = {plane(fwdH, th, right, 1.0f), plane(fwdH, th, right, -1.0f), plane(fwdV, tv, up, 1.0f),
                                         plane(fwdV, tv, up, -1.0f)};
        const V eye{f[0], f[1], f[2]};
        const uint16_t bit = static_cast<uint16_t>(1u << (first + s));
        for (uint32_t i = 0; i < used; ++i) {
            const mkw::ClipInfo clip = ClipAt(pool, i);
            const uint32_t pos = clip.PositionPointer();
            bool outside = false;
            if (IsGuestPointer(pos)) {
                const V d{Memory::ReadFloat32(pos) - eye[0], Memory::ReadFloat32(pos + 4) - eye[1], Memory::ReadFloat32(pos + 8) - eye[2]};
                const float r = Memory::ReadFloat32(clip.Address() + 4);
                for (const V& pl : planes) {
                    outside = outside || dot(pl, d) < -r;
                }
            }
            g_viewOutside[i] = static_cast<uint16_t>(outside ? (g_viewOutside[i] | bit) : (g_viewOutside[i] & ~bit));
        }
    }
    g_viewOutsideValid = true;
    static uint32_t s_logged = 0;
    if (CullViewCount() && first == 0 && g_cullViewFrames == 599 && s_logged++ == 0) {
        const uint32_t cam = Memory::Read32(cameras);
        RT_LOGF("eight-view", "cameralog: capture after the main pass: eye %.0f %.0f %.0f A %.3f %.3f %.3f F %.3f %.3f %.3f; camera 0 fovy %.2f w %.1f h %.1f%c",
                Memory::ReadFloat32(table), Memory::ReadFloat32(table + 4), Memory::ReadFloat32(table + 8),
                Memory::ReadFloat32(table + 16), Memory::ReadFloat32(table + 20), Memory::ReadFloat32(table + 24),
                Memory::ReadFloat32(table + 76), Memory::ReadFloat32(table + 80), Memory::ReadFloat32(table + 84),
                IsGuestPointer(cam) ? Memory::ReadFloat32(cam + 16) : 0.0f, IsGuestPointer(cam) ? Memory::ReadFloat32(cam + 8) : 0.0f,
                IsGuestPointer(cam) ? Memory::ReadFloat32(cam + 12) : 0.0f, 10);
    }
}

extern "C" void ClipInfoMgr_Update_80787774(CpuContext* ctx) {
    LogCullingFrustums(ctx->gpr[3]);
    g_spectatorClipValid = false;
    g_viewOutsideValid = false;
    if (CullViewCount() && ++g_cullViewFrames % 600 == 0 && g_cullViewDrawn != 0) {
        RT_LOGF("eight-view", "cull view (%s): last 600 frames, %llu model draws per frame by the game's culling, %llu (%.0f%%) outside their cell's view%c",
                CullViewOn() ? "on: not drawn" : "off: counted only", static_cast<unsigned long long>(g_cullViewDrawn / 600),
                static_cast<unsigned long long>(g_cullViewRemoved / 600), 100.0 * static_cast<double>(g_cullViewRemoved) / static_cast<double>(g_cullViewDrawn), 10);
        g_cullViewDrawn = g_cullViewRemoved = 0;
    }
    if (!g_state.active || g_state.screens <= kNativeLocals) {
        MKW_GUEST_NEXT(80787774)(ctx);
        return;
    }
    const uint32_t manager = ctx->gpr[3];
    const mkw::ClipInfoMgr clipMgr(manager);
    const uint32_t global = mkw::GlobalScreenCount().Get();
    if (global != g_state.screens) {
        static bool s_warned = false;
        if (!s_warned) {
            s_warned = true;
            RT_LOGF("eight-view", "global screen count reads %u, expected %u; not clamping ClipInfoMgr\n", global,
                    g_state.screens);
        }
        MKW_GUEST_NEXT(80787774)(ctx);
        return;
    }
    const mkw::CameraList cameraList = mkw::CameraList::Get();
    const uint32_t cameraCount = cameraList.Count().Get();
    const uint32_t cameras = cameraList.Array().Get();
    const bool spectatorPass = !CullingDisabled() && cameras != 0 && cameraCount >= g_state.screens;
    // Both Update calls see a count of 4; the real count is put back after the second.
    mkw::ScopedGuestWrite<uint32_t> fourScreens(mkw::GlobalScreenCount(), kNativeLocals);

    if (spectatorPass) {
        // One pass per bank: screens 4-7, then (12 screens) 8-11.
        for (uint32_t first = kNativeLocals; first < g_state.screens && first < kMaxScreens;
             first += mkw::ClipInfo::kScreenSlots) {
            {
                // Cameras `first`.. for screens `first`.., and only as many as there are: with 6 screens a count of 4
                // here read cameras 6-7, past the end of the camera list (a heap block header, 0x55440002,
                // in a 6-screen battle; docs/8-player/38-race-screen-table.md, section 5). Slots past
                // screens - 4 keep the first pass's values, and every reader stops at the real screens.
                const mkw::ScopedGuestWrite<uint32_t> shifted(cameraList.Array(), cameras + first * 4);
                const mkw::ScopedGuestWrite<uint32_t> extraScreens(mkw::GlobalScreenCount(),
                                                                   std::min<uint32_t>(g_state.screens - first, mkw::ClipInfo::kScreenSlots));
                ctx->gpr[3] = manager;
                MKW_GUEST_NEXT(80787774)(ctx);
            }
            if (CullViewCount()) {
                CaptureViewOutside(manager, first, std::min<uint32_t>(g_state.screens - first, mkw::ClipInfo::kScreenSlots), cameras);
            }
            const uint32_t pool = clipMgr.Pool().Get();
            const uint32_t used = std::min(clipMgr.Used().Get(), mkw::ClipInfoMgr::kAssumedMaxEntries);
            g_clipPool = pool;
            g_spectatorClip.resize(used);
            g_spectatorDistance.resize(used);
            const uint32_t base = first - kNativeLocals;
            for (uint32_t i = 0; i < used; ++i) {
                const mkw::ClipInfo clip = ClipAt(pool, i);
                for (uint32_t s = 0; s < mkw::ClipInfo::kScreenSlots; ++s) {
                    g_spectatorClip[i][base + s] = clip.ScreenFlags(s).Get();
                    g_spectatorDistance[i][base + s] = clip.DistanceBits(s).Get();
                }
            }
        }
        const uint32_t used = static_cast<uint32_t>(g_spectatorClip.size());
        ctx->gpr[3] = manager;
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            RT_LOGF("eight-view", "culling screens 5-%u from cameras 5-%u (%u cameras, %u clip infos)\n", g_state.screens,
                    g_state.screens, cameraCount, used);
        }
    } else if (!CullingDisabled()) {
        static bool s_warned = false;
        if (!s_warned) {
            s_warned = true;
            RT_LOGF("eight-view", "camera list has %u cameras (array %08X); screens 4-7 not culled\n", cameraCount,
                    cameras);
        }
    }

    MKW_GUEST_NEXT(80787774)(ctx);
    if (CullViewCount() && spectatorPass) {
        CaptureViewOutside(manager, 0, kNativeLocals, cameras);
    }
    fourScreens.Restore();
    g_spectatorClipValid = spectatorPass && g_clipPool != 0;

    // Much of the game skips work for an object culled on all four screens (flags[0..3] all with
    // bit 0): it stops updating its shadow's position, its effects (e.g. the Bullet Bill's puffs)
    // and more, about 40 places. An object only screens 4-7 see is culled on all four, so a
    // spectator's own kart shadow stayed stuck in one spot and effects vanished there. So for an
    // object a spectator screen sees, screen 0's culled bit is cleared: the game keeps it up to
    // date. Screen 0 still doesn't draw it: SetDisableDrawScnOptionsFromClipInfo gets the real bit
    // back for screen 0 (drawing them all off camera halved the frame rate). Killed objects (bit
    // 0x20) are left alone.
    g_slot0Unculled.assign(g_spectatorClip.size(), 0);
    if (g_spectatorClipValid) {
        const uint32_t used = std::min(clipMgr.Used().Get(), static_cast<uint32_t>(g_spectatorClip.size()));
        const uint32_t spectators = std::min(g_state.screens - kNativeLocals, kSpectatorSlots);
        // The spectated karts' positions (ClipInfo +0 points at its object's live position; the
        // racers' karts are the first 12 ClipInfos).
        // Only the racers on screens 4-7: one on screen 3 (3 local players) is culled by the game.
        std::array<std::array<float, 3>, kSpectatorSlots> karts{};
        uint32_t kartCount = 0;
        for (uint32_t k = 0; k < g_state.spectatedCount && kartCount < karts.size(); ++k) {
            if (g_state.nativeScreens + k < kNativeLocals) {
                continue;
            }
            const uint32_t pos = Memory::Read32(ClipAt(g_clipPool, g_state.spectated[k]).Address()); // ClipInfo +0
            if (IsGuestPointer(pos)) {
                karts[kartCount++] = {Memory::ReadFloat32(pos), Memory::ReadFloat32(pos + 4), Memory::ReadFloat32(pos + 8)};
            }
        }
        // Racers' karts, and other objects close to a spectated kart (its held, trailing and dropped
        // items: a shell held behind a screens 5-8 racer was culled on all of slots 0-3 and so never
        // drawn). Not every object a spectator sees: updating all of those halved the frame rate.
        constexpr float kNearSpectated = 2500.0f;
        // Items on the track (bananas, fake item boxes, shells, ...) are kept up to date at any
        // distance: farther than kNearSpectated they popped in late on screens 5-8. They're cheap; a
        // few scenery objects aren't (with no distance limit for everything, Coconut Mall dropped to
        // 30 fps). Item::Manager (PAL 0x809C3618): 15 ObjHolders at +72, 36 bytes each (+4 the
        // objects, +16 their count); an item object's ClipInfo is at +164.
        g_itemClip.assign(used, 0);
        const mkw::item::Manager items = mkw::item::Manager::Get();
        for (uint32_t k = 0; items.Valid() && k < mkw::item::Manager::kHolderCount; ++k) {
            const mkw::item::ObjHolder holder = items.Holder(k);
            const uint32_t objects = Memory::Read32(holder.Address() + 4); // ObjHolder +4, read unchecked as before
            const uint32_t count = std::min(holder.Count().Get(), 256u);
            for (uint32_t j = 0; IsGuestPointer(objects) && j < count; ++j) {
                const mkw::item::Object obj(Memory::Read32(objects + j * 4));
                const uint32_t clip = obj.Valid() ? Memory::Read32(obj.Address() + 164) : 0; // Object +164: ClipInfo*
                if (clip >= g_clipPool && (clip - g_clipPool) % mkw::ClipInfo::kSize == 0 &&
                    (clip - g_clipPool) / mkw::ClipInfo::kSize < used) {
                    g_itemClip[(clip - g_clipPool) / mkw::ClipInfo::kSize] = 1;
                }
            }
        }
        static bool s_itemsLogged = false;
        const auto itemCount = std::count(g_itemClip.begin(), g_itemClip.end(), uint8_t{1});
        if (!s_itemsLogged && itemCount > 0) {
            s_itemsLogged = true;
            RT_LOGF("eight-view", "culling: %d item objects kept up to date at any distance for screens 4-7%c",
                    static_cast<int>(itemCount), 10);
        }
        for (uint32_t i = 0; i < used; ++i) {
            const mkw::ClipInfo clip = ClipAt(g_clipPool, i);
            const uint32_t flags = AllScreenFlags(clip).Get();
            if ((flags & 0x01010101u) != 0x01010101u || (flags & 0x20202020u) != 0) {
                continue;
            }
            if (i >= kPlayerCount && g_itemClip[i] == 0) {
                const uint32_t pos = Memory::Read32(clip.Address()); // ClipInfo +0: its object's position
                if (!IsGuestPointer(pos)) {
                    continue;
                }
                const float x = Memory::ReadFloat32(pos), y = Memory::ReadFloat32(pos + 4), z = Memory::ReadFloat32(pos + 8);
                bool near = false;
                for (uint32_t k = 0; k < kartCount && !near; ++k) {
                    const float dx = x - karts[k][0], dy = y - karts[k][1], dz = z - karts[k][2];
                    near = dx * dx + dy * dy + dz * dz < kNearSpectated * kNearSpectated;
                }
                if (!near) {
                    continue;
                }
            }
            bool seen = false;
            for (uint32_t s = 0; s < spectators; ++s) {
                seen |= (g_spectatorClip[i][s] & mkw::ClipInfo::kFlagCulled) == 0;
            }
            if (seen) {
                clip.ScreenFlags(0).ClearBits(mkw::ClipInfo::kFlagCulled);
                g_slot0Unculled[i] = 1;
            }
        }
    }

    if (!spectatorPass) {
        // No per-screen data for screens 4-7: draw everything everywhere rather than borrow
        // another screen's culling.
        const uint32_t pool = clipMgr.Pool().Get();
        if (pool != 0) {
            ClearCulledFlags(pool, clipMgr.Used().Get());
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80787774, ClipInfoMgr_Update_80787774, "ClipInfoMgr_Update_80787774");

namespace {
// Index of a ModelDirector's ClipInfo in the saved spectator flags, or -1.
int32_t SpectatorClipIndex(uint32_t modelDirector) {
    if (!g_spectatorClipValid) {
        return -1;
    }
    const uint32_t clip = mkw::ModelDirector(modelDirector).ClipPointer().Get();
    if (clip < g_clipPool || (clip - g_clipPool) % mkw::ClipInfo::kSize != 0 ||
        (clip - g_clipPool) / mkw::ClipInfo::kSize >= g_spectatorClip.size()) {
        return -1;
    }
    return static_cast<int32_t>((clip - g_clipPool) / mkw::ClipInfo::kSize);
}

bool SpectatorDistance(uint32_t md, uint32_t screen, uint32_t& addr, uint32_t& value) {
    const int32_t index = SpectatorClipIndex(md);
    if (index < 0 || static_cast<size_t>(index) >= g_spectatorDistance.size() || screen < kNativeLocals || screen >= kMaxScreens) {
        return false;
    }
    // Screen 4-7's distance goes where the game reads "slot" 4-7: past the four floats.
    addr = ModelClip(md).DistanceBits(screen).Address();
    value = g_spectatorDistance[static_cast<size_t>(index)][screen - kNativeLocals];
    return true;
}
} // namespace

// The driver's "far from every camera" test. Each frame the DriverController (USA 0x807BC738) sets
// +180 when the nearest camera is farther than its limit (+172), with the nearest taken by this
// helper (USA 0x807838E8, its only caller): the least of the four distances in the driver's ClipInfo
// (+0x0C), screens 0-3's cameras only. A racer on screen 5-8 is near only its own camera, so its
// driver counted as far away: DriverController's trick call (vtable +28, USA 0x807C2E8C, from
// Kart::Trick::Start) does nothing while +180 is set, so its tricks had no trick animation (user
// playtest Nov 30, 2026, with MKW_EXP_LOCAL_AT_BUILD=1). Here screens 4-7's distances from the
// spectator culling pass count too.
//
// A far driver also skips its animation (+180 is read in several DriverController updates, e.g.
// USA 0x807C3D38), as the game then draws its low-detail stand-in. A spectated racer's driver set
// up as one full model drawn on every screen (MakeSpectatorDriverSingle) has no stand-in: when far
// it was drawn unanimated, arms out, e.g. on screens 5-8 during the course flyover (audit T7a). So
// that driver always counts as near. The caller (USA 0x807BC738) holds the DriverController in r31.
extern "C" void Driver_NearestCameraDistance_80787d18(CpuContext* ctx) {
    const uint32_t clip = ctx->gpr[3];
    const uint32_t driver = ctx->gpr[31];
    MKW_GUEST_NEXT(80787D18)(ctx);
    // Test switch MKW_EIGHT_VIEW_DRIVER_NEAR=0: the game's own answer, screens 1-4's cameras only
    // (Launcher/Test-SimDiff.ps1, to tell whether this changes the race).
    static const bool s_off = [] {
        const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_DRIVER_NEAR");
        return v != nullptr && std::strcmp(v, "0") == 0;
    }();
    if (!g_state.active || s_off) {
        return;
    }
    const mkw::DriverController drv(driver);
    if (drv.Valid() && drv.ClipPointer().Get() == clip) {
        const mkw::KartParams params = drv.Pointers().Params();
        const uint32_t player = params.Valid() ? params.PlayerIndex().Get() : 0xFFu;
        if (FullDetailDriver(player)) {
            ctx->fpr[1].d = 0.0;
            return;
        }
    }
    if (g_state.screens <= kNativeLocals || !g_spectatorClipValid || clip < g_clipPool ||
        (clip - g_clipPool) % mkw::ClipInfo::kSize != 0) {
        return;
    }
    const size_t index = (clip - g_clipPool) / mkw::ClipInfo::kSize;
    if (index >= g_spectatorDistance.size()) {
        return;
    }
    double nearest = ctx->fpr[1].d;
    for (uint32_t s = 0; s + kNativeLocals < g_state.screens && s < kSpectatorSlots; ++s) {
        const uint32_t bits = g_spectatorDistance[index][s];
        float distance;
        std::memcpy(&distance, &bits, sizeof(distance));
        if (distance < nearest) {
            nearest = distance;
        }
    }
    ctx->fpr[1].d = nearest;
}
REGISTER_NATIVE_WRAPPER_AS(0x80787D18, Driver_NearestCameraDistance_80787d18, "Driver_NearestCameraDistance_80787d18");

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

// Runs a ClipInfo-driven visibility call for a hidden spectator driver model with the model
// marked culled on every screen, so the game switches it off like any model out of view.
bool RunCulledIfHiddenDriver(CpuContext* ctx, void (*next)(CpuContext*)) {
    const uint32_t md = ctx->gpr[3];
    if (g_hiddenDriverModels.empty() ||
        std::find(g_hiddenDriverModels.begin(), g_hiddenDriverModels.end(), md) == g_hiddenDriverModels.end()) {
        return false;
    }
    const mkw::ClipInfo clip = mkw::ModelDirector(md).Clip();
    if (!clip.Valid()) {
        return false;
    }
    {
        const mkw::GuestRef<uint32_t> flags = AllScreenFlags(clip);
        const mkw::ScopedGuestWrite<uint32_t> culled(flags, flags.Get() | 0x01010101u); // culled on 0-3
        next(ctx);
    }
    // Culling alone still left its shadow: a stray kart-and-driver shadow next to the spectated
    // leaders. 0x04000000 is the switch the game itself clears to hide a driver (e.g. when hit);
    // keep it cleared, as the game sets it again when it shows the driver.
    mkw::ModelDirector(md).Flags().ClearBits(0x04000000u);
    return true;
}

// ModelDirector::SetAllScnOptionsFromClipInfo(md) reads flags[0..3] as one word: when the model is
// culled on all four, it turns the model off entirely (no calc, no draw on any screen). A kart only
// the spectator cameras can see would vanish, so treat it as visible while any of screens 4-7 sees it.
extern "C" void ModelDirector_SetAllScnOptionsFromClipInfo_8055d448(CpuContext* ctx) {
    if (RunCulledIfHiddenDriver(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8055D448)(c); })) {
        return;
    }
    const uint32_t md = ctx->gpr[3];
    // A model with per-screen detail switching (flags 0x320) is also turned off when its "don't
    // draw on screen" mask ([md + 0x48] + 4) has screens 0-3 all set, even if screen 4-7 draws it.
    // Then clear screen 0's bit for this decision only (per-screen drawing still uses the real bits).
    if (g_state.active && g_state.screens > kNativeLocals && (mkw::ModelDirector(md).Flags().Get() & 0x320u) != 0) {
        const uint32_t holder = Memory::Read32(md + 0x48);
        if (IsGuestPointer(holder)) {
            const uint16_t mask = Memory::Read16(holder + 4);
            const uint32_t spectatorBits = ((1u << g_state.screens) - 1u) & ~0xFu;
            if ((mask & 0xFu) == 0xFu && (mask & spectatorBits) != spectatorBits) {
                Memory::Write16(holder + 4, static_cast<uint16_t>(mask & ~1u));
                MKW_GUEST_NEXT(8055D448)(ctx);
                Memory::Write16(holder + 4, mask);
                return;
            }
        }
    }
    const int32_t index = g_state.active ? SpectatorClipIndex(md) : -1;
    if (index < 0) {
        MKW_GUEST_NEXT(8055D448)(ctx);
        return;
    }
    bool seenBySpectator = false;
    for (uint32_t s = 0; s + kNativeLocals < g_state.screens && s < kSpectatorSlots; ++s) {
        seenBySpectator |= (g_spectatorClip[index][s] & mkw::ClipInfo::kFlagCulled) == 0;
    }
    const mkw::GuestRef<uint8_t> slot0 = ModelClip(md).ScreenFlags(0);
    const uint8_t saved = slot0.Get();
    if (seenBySpectator && (saved & mkw::ClipInfo::kFlagCulled)) {
        const mkw::ScopedGuestWrite<uint8_t> seen(slot0, static_cast<uint8_t>(saved & ~mkw::ClipInfo::kFlagCulled));
        MKW_GUEST_NEXT(8055D448)(ctx);
        return;
    }
    MKW_GUEST_NEXT(8055D448)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8055D448, ModelDirector_SetAllScnOptionsFromClipInfo_8055d448,
                           "ModelDirector_SetAllScnOptionsFromClipInfo_8055d448");

// ModelDirector::SetDisableDrawScnOptionsFromClipInfo(md, screen) reads flags[screen] of the
// model's ClipInfo; for screens 4-7 hand it the saved flags of the spectator pass.
extern "C" void ModelDirector_SetDisableDrawScnOptionsFromClipInfo_8055d554(CpuContext* ctx) {
    {
        const uint32_t requested = ctx->gpr[4];
        if (g_state.active && requested >= kNativeLocals) {
            ctx->gpr[4] = requested % kNativeLocals; // the ClipInfo has flags for slots 0-3 only
        }
        if (RunCulledIfHiddenDriver(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8055D554)(c); })) {
            return;
        }
        ctx->gpr[4] = requested;
    }
    const uint32_t screen = ctx->gpr[4];
    // B28: outside this screen's real view (drawing only; the game's flags, which feed updates, are not changed).
    bool viewOut = false;
    if (g_viewOutsideValid && g_state.active && screen < 16) {
        const int32_t vi = SpectatorClipIndex(ctx->gpr[3]);
        if (vi >= 0 && static_cast<size_t>(vi) < g_viewOutside.size()) {
            const uint8_t gameFlag = screen < kNativeLocals ? ModelClip(ctx->gpr[3]).ScreenFlags(screen).Get()
                                                            : g_spectatorClip[static_cast<size_t>(vi)][screen - kNativeLocals];
            static uint32_t s_dbg = 0;
            if (CullViewCount() && g_cullViewFrames == 600 && s_dbg < 40) {
                ++s_dbg;
                const uint32_t pos = ModelClip(ctx->gpr[3]).PositionPointer();
                RT_LOGF("eight-view", "cameralog: draw md %08X screen %u clip #%d bits %03X game flag %02X pos %.0f %.0f %.0f%c", ctx->gpr[3], screen, vi,
                        g_viewOutside[static_cast<size_t>(vi)], gameFlag, IsGuestPointer(pos) ? Memory::ReadFloat32(pos) : 0.0f,
                        IsGuestPointer(pos) ? Memory::ReadFloat32(pos + 4) : 0.0f, IsGuestPointer(pos) ? Memory::ReadFloat32(pos + 8) : 0.0f, 10);
            }
            if ((gameFlag & mkw::ClipInfo::kFlagCulled) == 0) {
                ++g_cullViewDrawn;
                if ((g_viewOutside[static_cast<size_t>(vi)] >> screen) & 1u) {
                    ++g_cullViewRemoved;
                    viewOut = CullViewOn();
                }
            }
        }
    }
    if (g_state.active && screen == 0 && !g_slot0Unculled.empty()) {
        const int32_t index = SpectatorClipIndex(ctx->gpr[3]);
        if (index >= 0 && static_cast<size_t>(index) < g_slot0Unculled.size() && g_slot0Unculled[static_cast<size_t>(index)]) {
            const mkw::GuestRef<uint8_t> slot0 = ModelClip(ctx->gpr[3]).ScreenFlags(0);
            const mkw::ScopedGuestWrite<uint8_t> culled(slot0, static_cast<uint8_t>(slot0.Get() | mkw::ClipInfo::kFlagCulled));
            MKW_GUEST_NEXT(8055D554)(ctx);
            return;
        }
    }
    if (!g_state.active || screen < kNativeLocals) {
        if (viewOut) {
            const mkw::GuestRef<uint8_t> own = ModelClip(ctx->gpr[3]).ScreenFlags(screen);
            const mkw::ScopedGuestWrite<uint8_t> culled(own, static_cast<uint8_t>(own.Get() | mkw::ClipInfo::kFlagCulled));
            MKW_GUEST_NEXT(8055D554)(ctx);
            return;
        }
        MKW_GUEST_NEXT(8055D554)(ctx);
        return;
    }
    const uint32_t slot = screen % kNativeLocals;
    ctx->gpr[4] = slot;
    // Models with per-screen detail switching (flags 0x320: owner-only/others pairs and distance
    // full/low pairs) also read their "don't draw on screen" mask ([md + 0x48] + 4, bit 1 << screen),
    // which the screen check fills for all 8 screens. Folded to the slot, screen 4-7 used screen
    // 0-3's answer: e.g. a racer far from screen 1's camera got its low-detail model drawn on screen
    // 5 next to the full one. Hand the slot this screen's bit for the call.
    uint32_t maskAddr = 0;
    uint16_t savedMask = 0;
    if ((mkw::ModelDirector(ctx->gpr[3]).Flags().Get() & 0x320u) != 0) {
        const uint32_t holder = Memory::Read32(ctx->gpr[3] + 0x48);
        if (IsGuestPointer(holder)) {
            maskAddr = holder + 4;
            savedMask = Memory::Read16(maskAddr);
            const bool hide = (savedMask & (1u << screen)) != 0;
            Memory::Write16(maskAddr, static_cast<uint16_t>(hide ? (savedMask | (1u << slot))
                                                                 : (savedMask & ~(1u << slot))));
        }
    }
    struct RestoreMask {
        uint32_t addr;
        uint16_t value;
        ~RestoreMask() {
            // A destructor is noexcept: a fault here must not end the game (audit A5).
            try {
                if (addr != 0) {
                    Memory::Write16(addr, value);
                }
            } catch (...) {
            }
        }
    } restoreMask{maskAddr, savedMask};
    const int32_t index = SpectatorClipIndex(ctx->gpr[3]);
    if (index < 0) {
        MKW_GUEST_NEXT(8055D554)(ctx);
        return;
    }
    const mkw::ScopedGuestWrite<uint8_t> spectatorFlags(
        ModelClip(ctx->gpr[3]).ScreenFlags(slot),
        static_cast<uint8_t>(g_spectatorClip[index][screen - kNativeLocals] | (viewOut ? mkw::ClipInfo::kFlagCulled : 0u)));
    MKW_GUEST_NEXT(8055D554)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8055D554, ModelDirector_SetDisableDrawScnOptionsFromClipInfo_8055d554,
                           "ModelDirector_SetDisableDrawScnOptionsFromClipInfo_8055d554");

// Item::ObjFIB per-screen colour update (unnamed, USA 0x8079ED84), screen index in r4.
extern "C" void ObjFIB_PerScreen_807a7d90(CpuContext* ctx) {
    if (g_state.active && ctx->gpr[4] >= kNativeLocals) {
        ctx->gpr[4] %= kNativeLocals;
    }
    MKW_GUEST_NEXT(807A7D90)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807A7D90, ObjFIB_PerScreen_807a7d90, "ObjFIB_PerScreen_807a7d90");

// Spectator Lakitu models (see "Lakitu for the spectator screens" below): model director -> the
// screen it belongs to, and whether the game currently wants each spectator screen's Lakitu shown.
std::vector<std::pair<uint32_t, uint32_t>> g_spectatorLakituModels;
std::vector<std::pair<uint32_t, uint32_t>> g_spectatorLakituShadows; // shadow ModelDirector -> screen
std::array<bool, kMaxScreens - kNativeLocals> g_spectatorLakituVisible{}; // screens 4-11

bool IsSpectatorLakituShadow(uint32_t shadow, uint32_t screen) {
    for (const auto& [md, owner] : g_spectatorLakituShadows) {
        if (md == shadow && owner == screen) {
            return true;
        }
    }
    return false;
}

// Ghost Valley 2's Boos (object b_teresa, USA ctor 0x80770128): one Boo group per local kart (kart
// status +0x14 bit 0x2), in kart order, so group g follows screen g. The ctor sizes its group pointer
// buffer by racedata +38 (4) and writes past it for a 5th local kart (racers 5-8 built as local
// players). Each Boo's start (USA 0x8076F2AC) sets ModelDirector mask bit 0x10000 << group, never
// cleared: the Boo shows only on its owner's screen. For groups 4-7 those bits are other flags, so
// they're put back and the Boo is shown on its screen here (ModelDirector::UpdateVisibility below).
std::vector<std::pair<uint32_t, uint32_t>> g_booModels; // ModelDirector, screen 4-7

extern "C" void Obj_BTeresa_ct_80753b34(CpuContext* ctx) {
    const uint32_t scenario = RaceScenario();
    uint32_t locals = 0;
    for (uint32_t i = 0; g_state.active && scenario != 0 && i < kPlayerCount; ++i) {
        locals += IsLocalRacer(i) ? 1u : 0u;
    }
    // Racedata +38: the race scenario's local count (Racedata +0x20, +0x6).
    const mkw::RaceScenario race = Scenario();
    const uint8_t count = race.Valid() ? race.LocalCount().Get() : 0;
    if (locals <= count || locals > kMaxLocals) {
        MKW_GUEST_NEXT(80753B34)(ctx);
        return;
    }
    {
        const mkw::ScopedGuestWrite<uint8_t> allLocals(race.LocalCount(), static_cast<uint8_t>(locals));
        MKW_GUEST_NEXT(80753B34)(ctx);
    }
    RT_LOGF("eight-view", "Boos: groups made for %u local karts (local count %u for the call)%c", locals, locals, 10);
}
REGISTER_NATIVE_WRAPPER_AS(0x80753B34, Obj_BTeresa_ct_80753b34, "Obj_BTeresa_ct_80753b34");

// A Boo's start (this +8 ModelDirector, +192 group = screen). Reached through a vtable: LocalBuild.ps1.
extern "C" void Obj_BTeresaBoo_Start_80752cb8(CpuContext* ctx) {
    const uint32_t boo = ctx->gpr[3];
    const uint32_t screen = Memory::Read32(boo + 192);
    const uint32_t md = Memory::Read32(boo + 8);
    if (!g_state.active || screen < kNativeLocals || screen >= kBankedScreens || !IsGuestPointer(md)) {
        MKW_GUEST_NEXT(80752CB8)(ctx);
        return;
    }
    const mkw::GuestRef<uint32_t> flags = mkw::ModelDirector(md).Flags();
    const uint32_t before = flags.Get();
    MKW_GUEST_NEXT(80752CB8)(ctx);
    flags.Set((flags.Get() & ~0x00FF0000u) | (before & 0x00FF0000u));
    bool known = false;
    for (const auto& [model, owner] : g_booModels) {
        known |= model == md;
    }
    if (!known) {
        g_booModels.emplace_back(md, screen);
        RT_LOGF("eight-view", "Boos: a Boo started on screen %u (%zu so far)%c", screen + 1, g_booModels.size(), 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80752CB8, Obj_BTeresaBoo_Start_80752cb8, "Obj_BTeresaBoo_Start_80752cb8");

bool PowSpectatorVisibility(uint32_t md, uint32_t screen, bool& show); // with the POW code below
bool GessoSpectatorVisibility(uint32_t md, uint32_t screen, bool& show); // with the Blooper code below
bool CoinPileVisibility(uint32_t md, uint32_t screen, bool& show);       // with the coin manager code below

// ModelDirector::UpdateVisibility(md, screen).
extern "C" void ModelDirector_UpdateVisibility_8055cc0c(CpuContext* ctx) {
    {
        bool show = false;
        if (g_state.active && ctx->gpr[4] < kMaxScreens &&
            (PowSpectatorVisibility(ctx->gpr[3], ctx->gpr[4], show) ||
             GessoSpectatorVisibility(ctx->gpr[3], ctx->gpr[4], show) ||
             CoinPileVisibility(ctx->gpr[3], ctx->gpr[4], show))) {
            // A screens 4-7 POW block or Blooper squid: on its own screen as the game asked, nowhere else; a
            // Coin Runners kart pile on screens 4-7: everywhere but its racer's screen (checked as screen 0 with
            // bit 16 set or clear; see the POW code).
            const mkw::GuestRef<uint32_t> flags = mkw::ModelDirector(ctx->gpr[3]).Flags();
            const uint32_t value = flags.Get();
            const mkw::ScopedGuestWrite<uint32_t> asScreen0(flags, show ? (value | 0x10000u) : (value & ~0x10000u));
            ctx->gpr[4] = 0;
            MKW_GUEST_NEXT(8055CC0C)(ctx);
            return;
        }
    }
    if (g_state.active && ctx->gpr[4] >= kNativeLocals && ctx->gpr[4] < kMaxScreens) {
        const uint32_t md = ctx->gpr[3];
        const uint32_t screen = ctx->gpr[4];
        for (const auto& [model, owner] : g_booModels) {
            if (model != md) {
                continue;
            }
            // A screens 5-8 Boo: on its own screen (checked as screen 0 with bit 16 set), hidden elsewhere.
            const mkw::GuestRef<uint32_t> flags = mkw::ModelDirector(md).Flags();
            const uint32_t value = flags.Get();
            const mkw::ScopedGuestWrite<uint32_t> asScreen0(flags, owner == screen ? (value | 0x10000u) : (value & ~0x10000u));
            ctx->gpr[4] = 0;
            MKW_GUEST_NEXT(8055CC0C)(ctx);
            return;
        }
        for (const auto& [model, owner] : g_spectatorLakituModels) {
            if (model != md) {
                continue;
            }
            // Its own screen: visible as the game asked (its 4-7 mask bit collides with other flags,
            // so check it as screen 0 with bit 16 set). Any other screen: hidden.
            const mkw::GuestRef<uint32_t> flags = mkw::ModelDirector(md).Flags();
            const uint32_t value = flags.Get();
            const bool show = owner == screen && g_spectatorLakituVisible[screen - kNativeLocals];
            const mkw::ScopedGuestWrite<uint32_t> asScreen0(flags, show ? (value | 0x10000u) : (value & ~0x10000u));
            ctx->gpr[4] = 0;
            MKW_GUEST_NEXT(8055CC0C)(ctx);
            return;
        }
        ctx->gpr[4] = RemapModelScreen(md, screen);
    }
    MKW_GUEST_NEXT(8055CC0C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8055CC0C, ModelDirector_UpdateVisibility_8055cc0c, "ModelDirector_UpdateVisibility_8055cc0c");

// nw4r::g3d::ScnRoot::CalcView(root) (USA 0x8006F9B0): computes every model's view matrices for
// the root's current camera (root +0xF4 camera index, cameras of 0x10C bytes from +0xF8), just
// before a screen's 3D is drawn. The root is kept for the spectator shadows below.
namespace {
uint32_t g_viewRoot = 0;
}

// ---- Stale-view check (backlog B9) --------------------------------------------------------------
// A model is drawn with the view matrices it last got from a CalcView. If it is drawn on a screen
// whose CalcView didn't compute them (its CALC_VIEW step switched off, bit 0x8 at ScnObj +0xCC, while
// its draw steps are on), it shows where it sits in front of another screen's camera: in the Dec 6,
// 2026 playtest racer 8's driver was drawn on screen 3 over that screen's own kart, in the pose it has
// on screen 8. The same symptom as the spectator shadows above, which got their own fix.
//
// Each screen's models get their visibility in ScnMgr::UpdateScnRoot (USA 0x8055E508: per model
// SetDisableDrawScnOptionsFromClipInfo / UpdateVisibility for the screen), and their view in the screen's
// draw (USA 0x805A87C0: ScnRoot::SetCurrentCamera, CalcView, then the draws). Right after CalcView, every
// model of the race's ScnMgrs (lists +88, +100, recorded from UpdateScnRoot; each ModelDirector's two
// EGG::ScnMdlEx at +20/+24, nw4r ScnObj at +0) that is in this root and whose draw steps are on (no 0x10
// gather-off, not both 0x20/0x40 draw-off) must have view (+0x6C) = this screen's camera x world (+0x3C). A model that doesn't is logged, with the
// screen whose camera its view matches; one whose view is another screen's (the B9 signature) gets
// this screen's view computed (G3dProc CALC_VIEW for this camera, as the shadows do).
//
// MKW_VIEW_CHECK: unset = check, log and fix (8-player races only); log = check and log only; 0 = off.
// Test switch MKW_TEST_STALE_VIEW=<racer 1-12>:<screen 1-8> switches CALC_VIEW off for that racer's
// driver model during that screen's CalcView (draws left on), which makes the B9 symptom on purpose
// (Launcher/Test-StaleView.ps1).
namespace {
enum class ViewCheckMode { Off, Log, Fix };
ViewCheckMode GetViewCheckMode() {
    static const ViewCheckMode mode = [] {
        const char* v = EnvSwitches::Get("MKW_VIEW_CHECK");
        if (v != nullptr && std::strcmp(v, "0") == 0) {
            return ViewCheckMode::Off;
        }
        if (v != nullptr && std::strcmp(v, "log") == 0) {
            return ViewCheckMode::Log;
        }
        return ViewCheckMode::Fix;
    }();
    return mode;
}

struct TestStaleView {
    int32_t racer = -1;  // 0-11
    int32_t screen = -1; // 0-7
};
TestStaleView GetTestStaleView() {
    static const TestStaleView t = [] {
        TestStaleView r;
        const char* v = EnvSwitches::Get("MKW_TEST_STALE_VIEW");
        unsigned racer = 0, screen = 0;
        if (v != nullptr && std::sscanf(v, "%u:%u", &racer, &screen) == 2 && racer >= 1 && racer <= 12 &&
            screen >= 1 && screen <= kBankedScreens) {
            r.racer = static_cast<int32_t>(racer - 1);
            r.screen = static_cast<int32_t>(screen - 1);
            RT_LOGF("view-check", "test: racer %u's driver drawn on screen %u without its view (MKW_TEST_STALE_VIEW)%c",
                    racer, screen, 10);
        }
        return r;
    }();
    return t;
}

constexpr uint32_t kScnObjFlags = 0xCC;      // nw4r::g3d::ScnObj: G3dProc steps switched off
constexpr uint32_t kScnObjWorldMtx = 0x3C;   // Mtx34
constexpr uint32_t kScnObjViewMtx = 0x6C;    // Mtx34
constexpr uint32_t kScnObjCalcViewOff = 0x8;
constexpr uint32_t kScnObjGatherOff = 0x10;
constexpr uint32_t kScnObjDrawOff = 0x60;    // opa 0x20 | xlu 0x40

struct Mtx34 {
    float m[3][4];
};
std::array<Mtx34, kMaxScreens> g_screenCamera{};
std::array<bool, kMaxScreens> g_screenCameraValid{};

Mtx34 ReadMtx34(uint32_t addr) {
    Mtx34 r;
    for (uint32_t i = 0; i < 3; ++i) {
        for (uint32_t j = 0; j < 4; ++j) {
            r.m[i][j] = Memory::ReadFloat32(addr + (i * 4 + j) * 4);
        }
    }
    return r;
}
Mtx34 Concat(const Mtx34& a, const Mtx34& b) {
    Mtx34 r;
    for (uint32_t i = 0; i < 3; ++i) {
        for (uint32_t j = 0; j < 4; ++j) {
            r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + (j == 3 ? a.m[i][3] : 0.0f);
        }
    }
    return r;
}
// How far apart two view matrices are: translation distance, and the largest rotation/scale
// difference relative to the matrix's own scale.
void MtxError(const Mtx34& v, const Mtx34& e, float& posErr, float& rotErr) {
    float d2 = 0.0f, scale = 1.0f, rot = 0.0f;
    for (uint32_t i = 0; i < 3; ++i) {
        const float d = v.m[i][3] - e.m[i][3];
        d2 += d * d;
        for (uint32_t j = 0; j < 3; ++j) {
            scale = std::max(scale, std::fabs(e.m[i][j]));
            rot = std::max(rot, std::fabs(v.m[i][j] - e.m[i][j]));
        }
    }
    posErr = std::sqrt(d2);
    rotErr = rot / scale;
}

struct ViewCheckStats {
    uint32_t screens = 0;  // screen checks since the last summary
    uint32_t stale = 0;    // stale views found
    uint32_t fixed = 0;    // of those, given this screen's view
    uint32_t logged = 0;   // detail lines written (capped)
    uint32_t wraps = 0;    // ring wraps within a frame (below)
    uint32_t wrapLogged = 0;
};
ViewCheckStats g_viewCheck;

// The view ring. nw4r::g3d::ScnMdlSimple keeps its view matrices in a ring of views (u8 +256 count, u8
// +257 current, u16 +258 matrices per view, arrays from +244): each CALC_VIEW (USA 0x800710C0) first
// moves to the next view, (current + 1) % count, then writes it, and a draw reads the current one. The
// draw's display lists load the matrices by index, a GPU-side read, which here happens when the GX worker
// runs the list (gx_dl.cpp), up to a frame behind the game thread. A model whose views are computed more
// times in a frame than its ring holds can have a slot rewritten by a later screen before the worker drew
// the earlier screen with it: that screen then shows the model as the later screen's camera sees it.
// Counted per model and frame; a ring that wraps within a frame is logged.
struct RingUse {
    uint32_t frame = 0;
    uint16_t calcs = 0;
    uint16_t screens = 0; // bit per screen computed this frame
    bool logged = false;
};
std::map<uint32_t, RingUse> g_ringUse; // ScnObj -> this frame's use
uint32_t g_viewFrame = 0;
int32_t g_lastViewScreen = 99;

// The ScnObj's ring size, or 0 when it doesn't look like a ScnMdlSimple.
uint32_t ViewRingSize(uint32_t scn) {
    const uint32_t count = Memory::Read8(scn + 256);
    const uint32_t current = Memory::Read8(scn + 257);
    const uint32_t matrices = Memory::Read16(scn + 258);
    if (count == 0 || count > 32 || current >= count || matrices == 0 || matrices > 1024 ||
        !IsGuestPointer(Memory::Read32(scn + 244))) {
        return 0;
    }
    return count;
}

// The fix for B9. ModelDirector::CreateScn (USA 0x80557B90) gives a model a ring of (global screen count
// + 1) views: one frame's worth for a model drawn on every screen, plus one, so the draws of a frame can
// still be read while the next is computed. The drivers are made while DriverController::Load runs with
// the global count at 4 (DriverController_Load_807c8758: their limb setup panics at 8), so with 8
// screens a driver's ring had 5 views for up to 8 computes a frame: screen 3's view slot was written
// again by screen 8 (3 + 5), and when the GX worker ran screen 3's draw after that, racer 8's driver
// showed on screen 3 as screen 8 sees it (Dec 6, 2026 playtest). Right after Load, each driver model's
// ring is grown to (screens + 1) views, the game's own rule: new arrays from the same heap (EGG::Heap::alloc,
// 32-byte aligned like the game's), the existing views copied over, the extra ones filled with the
// current view. The old arrays are part of the model's own allocation and go with it.
// MKW_EIGHT_VIEW_DRIVER_RINGS=0 leaves the rings at 5 (to check the symptom with the check above).
struct RingGrowth {
    uint32_t models = 0;
    uint32_t bytes = 0;
    uint32_t failed = 0;
    uint32_t from = 0;
    uint32_t to = 0;
};
RingGrowth g_ringGrowth;

bool GrowViewRing(CpuContext* ctx, uint32_t scn, uint32_t want) {
    const uint32_t count = ViewRingSize(scn);
    if (count == 0 || count >= want) {
        return false;
    }
    const uint32_t matrices = Memory::Read16(scn + 258);
    const uint32_t current = Memory::Read8(scn + 257);
    const auto align32 = [](uint32_t v) { return (v + 31u) & ~31u; };
    // pos (Mtx34), nrm (Mtx33), tex (Mtx34) arrays, each one stride per view; nrm and tex may be absent.
    const std::array<uint32_t, 3> offsets{244u, 248u, 252u};
    const std::array<uint32_t, 3> strides{align32(matrices * 48u), align32(matrices * 36u), align32(matrices * 48u)};
    std::array<uint32_t, 3> old{};
    uint32_t total = 0;
    for (size_t a = 0; a < 3; ++a) {
        old[a] = Memory::Read32(scn + offsets[a]);
        if (IsGuestPointer(old[a])) {
            total += strides[a] * want;
        }
    }
    const CpuContext saved = *ctx;
    // The heap the model itself lives in (EGG::Heap::FindContainHeap, PAL 0x80229ADC), so the new arrays
    // go away with the model. "The current heap" (0) was assumed to be that heap; if it ever wasn't, the
    // model kept arrays from a heap freed before it, which the GX worker reads every frame (audit A8).
    ctx->gpr[3] = scn;
    MKW_GUEST_FUNC(80229ADC)(ctx);
    const uint32_t heap = IsGuestPointer(ctx->gpr[3]) ? ctx->gpr[3] : 0u;
    if (heap == 0) {
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            RT_LOGF("eight-view", "driver rings: no heap found for model %08X; using the current heap%c", scn, 10);
        }
    }
    ctx->gpr[3] = total;
    ctx->gpr[4] = 32;   // alignment
    ctx->gpr[5] = heap; // 0: the current heap
    MKW_GUEST_FUNC(80229814)(ctx); // EGG::Heap::alloc(size, align, heap)
    const uint32_t block = ctx->gpr[3];
    *ctx = saved;
    if (!IsGuestPointer(block)) {
        ++g_ringGrowth.failed;
        return false;
    }
    uint32_t at = block;
    for (size_t a = 0; a < 3; ++a) {
        if (!IsGuestPointer(old[a])) {
            continue;
        }
        for (uint32_t v = 0; v < want; ++v) {
            const uint32_t from = old[a] + (v < count ? v : current) * strides[a];
            const uint32_t to = at + v * strides[a];
            for (uint32_t b = 0; b < strides[a]; b += 4) {
                Memory::Write32(to + b, Memory::Read32(from + b));
            }
        }
        Memory::Write32(scn + offsets[a], at);
        at += strides[a] * want;
    }
    Memory::Write8(scn + 256, static_cast<uint8_t>(want));
    ++g_ringGrowth.models;
    g_ringGrowth.bytes += total;
    g_ringGrowth.from = count;
    g_ringGrowth.to = want;
    return true;
}

void GrowDriverViewRings(CpuContext* ctx, uint32_t ctrl) {
    static const bool s_off = [] {
        const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_DRIVER_RINGS");
        return v != nullptr && std::strcmp(v, "0") == 0;
    }();
    if (s_off || !g_state.active || g_state.screens <= kNativeLocals || !IsGuestPointer(ctrl)) {
        return;
    }
    const uint32_t want = g_state.screens + 1;
    const mkw::DriverController driver(ctrl);
    for (const uint32_t md : {driver.ModelA(), driver.ModelB()}) {
        for (uint32_t sub = 0; IsGuestPointer(md) && sub < 2; ++sub) {
            const uint32_t egg = Memory::Read32(md + 20 + sub * 4);
            const uint32_t scn = IsGuestPointer(egg) ? Memory::Read32(egg) : 0;
            if (IsGuestPointer(scn)) {
                GrowViewRing(ctx, scn, want);
            }
        }
    }
}

// "racer N driver A/B" or "racer N (clip)" for a log line.
void DescribeModel(uint32_t md, char* out, size_t size) {
    const mkw::KartObjectManager karts = mkw::KartObjectManager::Get();
    for (uint32_t r = 0; karts.Valid() && r < mkw::kRacerCount; ++r) {
        const uint32_t pointers = karts.Kart(r).Pointers().Address();
        const uint32_t ctrl = IsGuestPointer(pointers) ? Memory::Read32(pointers + 20) : 0; // KartPointers +20
        if (!IsGuestPointer(ctrl)) {
            continue;
        }
        const mkw::DriverController driver(ctrl);
        if (driver.ModelA() == md || driver.ModelB() == md) {
            std::snprintf(out, size, "racer %u driver %c%s", r + 1, driver.ModelA() == md ? 'A' : 'B',
                          FullDetailDriver(r) ? " (one model everywhere)" : "");
            return;
        }
    }
    const uint32_t clip = mkw::ModelDirector(md).ClipPointer().Get();
    if (g_clipPool != 0 && clip >= g_clipPool && (clip - g_clipPool) % mkw::ClipInfo::kSize == 0) {
        const uint32_t index = (clip - g_clipPool) / mkw::ClipInfo::kSize;
        std::snprintf(out, size, index < mkw::kRacerCount ? "racer %u's clip" : "clip %u",
                      index < mkw::kRacerCount ? index + 1 : index);
        return;
    }
    std::snprintf(out, size, "-");
}

// The test switch's ScnObj (racer's driver model A), or 0.
uint32_t TestStaleViewScnObj() {
    const TestStaleView t = GetTestStaleView();
    if (t.racer < 0) {
        return 0;
    }
    const uint32_t pointers = mkw::KartObjectManager::Get().Kart(static_cast<uint32_t>(t.racer)).Pointers().Address();
    const uint32_t ctrl = IsGuestPointer(pointers) ? Memory::Read32(pointers + 20) : 0;
    const uint32_t md = IsGuestPointer(ctrl) ? mkw::DriverController(ctrl).ModelA() : 0;
    const uint32_t egg = IsGuestPointer(md) ? Memory::Read32(md + 20) : 0;
    return IsGuestPointer(egg) && IsGuestPointer(Memory::Read32(egg)) ? Memory::Read32(egg) : 0;
}

int32_t ScreenBeingDrawn() {
    const uint32_t node = Memory::Read32(MKW_GADDR(809C1830) + 0x18);
    const mkw::GameScreen screen = IsGuestPointer(node) ? mkw::RendererNode(node).Screen() : mkw::GameScreen();
    return screen.Valid() ? screen.Index().Get() : -1;
}

std::vector<uint32_t> g_viewScnMgrs; // the race's ScnMgrs (ScnMgr_UpdateScnRoot)
bool g_ringsLogged = false;          // the racers' driver rings, once per race

// One line with each racer's driver view rings (model A / B), once per race.
void LogDriverRings() {
    const mkw::KartObjectManager karts = mkw::KartObjectManager::Get();
    char line[12 * 16 + 1] = {};
    size_t used = 0;
    uint32_t smallest = 99;
    for (uint32_t r = 0; karts.Valid() && r < mkw::kRacerCount; ++r) {
        const uint32_t pointers = karts.Kart(r).Pointers().Address();
        const uint32_t ctrl = IsGuestPointer(pointers) ? Memory::Read32(pointers + 20) : 0;
        uint32_t rings[2] = {0, 0};
        for (uint32_t m = 0; m < 2 && IsGuestPointer(ctrl); ++m) {
            const uint32_t md = m == 0 ? mkw::DriverController(ctrl).ModelA() : mkw::DriverController(ctrl).ModelB();
            const uint32_t egg = IsGuestPointer(md) ? Memory::Read32(md + 20) : 0;
            const uint32_t scn = IsGuestPointer(egg) ? Memory::Read32(egg) : 0;
            rings[m] = IsGuestPointer(scn) ? ViewRingSize(scn) : 0;
            if (rings[m] != 0) {
                smallest = std::min(smallest, rings[m]);
            }
        }
        used += static_cast<size_t>(std::snprintf(line + used, sizeof(line) - used, "%u/%u ", rings[0], rings[1]));
    }
    RT_LOGF("view-check", "view rings of the drivers (racers 1-12, model A/B): %s(global screen count %u, %u screens)%c",
            line, mkw::GlobalScreenCount().Get(), g_state.screens, 10);
    if (g_ringGrowth.models != 0 || g_ringGrowth.failed != 0) {
        RT_LOGF("view-check", "driver view rings grown from %u to %u views: %u models, %u KB (%u not grown: no memory)%c",
                g_ringGrowth.from, g_ringGrowth.to, g_ringGrowth.models, g_ringGrowth.bytes / 1024, g_ringGrowth.failed, 10);
    }
    if (smallest != 99 && smallest <= g_state.screens) {
        RT_LOGF("view-check", "a driver's view ring of %u is too small for %u screens%c", smallest, g_state.screens, 10);
    }
}

// Whether a ScnObj hangs under the root (G3dObj parent pointer; +4 or +8 depending on the layout).
bool InRoot(uint32_t scn, uint32_t root) {
    for (const uint32_t parentOffset : {4u, 8u}) {
        uint32_t obj = scn;
        for (uint32_t depth = 0; depth < 12 && IsGuestPointer(obj); ++depth) {
            obj = Memory::Read32(obj + parentOffset);
            if (obj == root) {
                return true;
            }
        }
    }
    return false;
}

// MKW_VIEW_MATRIX_BATCH (docs/8-player/70-view-matrix-batch.md): the check's model list for all screens in one
// pass. The loop below used to walk every ScnMgr's two ModelDirector lists (linked lists, a few hundred to a few
// thousand directors, two EGG::ScnMdlEx pointers each) once per screen, to find the couple of dozen models that
// screen draws: 8 walks a frame, most of the check's 0.2 ms. The lists do not change between the screens of a
// frame, so with the switch on the first screen of a frame walks them once and keeps (director, sub, ScnObj);
// the other screens read only each ScnObj's flags. What is done per model is the same code either way.
// 1 = on; check = walk every screen as before and compare the kept list with it (any difference is counted and
// logged); unset or 0 = off.
enum class ViewBatchMode { Off, On, Check };
ViewBatchMode GetViewBatchMode() {
    static const ViewBatchMode mode = [] {
        const char* v = EnvSwitches::Get("MKW_VIEW_MATRIX_BATCH");
        if (v != nullptr && std::strcmp(v, "1") == 0) {
            RT_LOGF("view-check", "model list: one walk a frame for all screens (MKW_VIEW_MATRIX_BATCH=1)%c", 10);
            return ViewBatchMode::On;
        }
        if (v != nullptr && std::strcmp(v, "check") == 0) {
            RT_LOGF("view-check", "model list: one walk a frame, compared with a walk per screen (MKW_VIEW_MATRIX_BATCH=check)%c", 10);
            return ViewBatchMode::Check;
        }
        return ViewBatchMode::Off;
    }();
    return mode;
}
struct ViewModel {
    uint32_t md = 0;  // ModelDirector
    uint32_t scn = 0; // nw4r::g3d::ScnObj
    uint32_t sub = 0; // 0/1: which of the director's two models
};
std::vector<ViewModel> g_viewModels; // this frame's list (MKW_VIEW_MATRIX_BATCH)
struct ViewBatchStats {
    uint64_t screens = 0;    // screen checks compared (check mode)
    uint64_t models = 0;     // list entries compared
    uint64_t mismatches = 0; // screens whose walk differed from the kept list
    uint32_t logged = 0;
};
ViewBatchStats g_viewBatch;

// Every model of the race's ScnMgrs, in list order: f(director, sub, ScnObj).
template <typename F>
void ForEachViewModel(F&& f) {
    for (size_t mgrIndex = 0; mgrIndex < g_viewScnMgrs.size() * 2; ++mgrIndex) {
        const uint32_t scnMgr = g_viewScnMgrs[mgrIndex / 2];
        const uint32_t list = scnMgr + (mgrIndex % 2 == 0 ? 88u : 100u);
        const uint32_t link = Memory::Read16(list + 10);
        uint32_t md = Memory::Read32(list);
        for (uint32_t k = 0; IsGuestPointer(md) && k < 4096; ++k, md = Memory::Read32(md + link + 4)) {
            uint32_t previous = 0;
            for (uint32_t sub = 0; sub < 2; ++sub) {
                const uint32_t egg = Memory::Read32(md + 20 + sub * 4);
                const uint32_t scn = IsGuestPointer(egg) ? Memory::Read32(egg) : 0;
                if (!IsGuestPointer(scn) || scn == previous) {
                    continue;
                }
                previous = scn;
                f(md, sub, scn);
            }
        }
    }
}

void ViewCheckAfterCalcView(CpuContext* ctx) {
    const int32_t index = ScreenBeingDrawn();
    if (index < 0 || index >= static_cast<int32_t>(kMaxScreens) || !IsGuestPointer(g_viewRoot)) {
        return;
    }
    if (!g_ringsLogged) {
        g_ringsLogged = true;
        LogDriverRings();
    }
    const ViewCheckMode mode = GetViewCheckMode();
    // This screen's camera matrix (as ScnRoot::CalcView takes it), into scratch space below the guest
    // stack; it stays there for the G3dProc calls.
    const CpuContext savedCtx = *ctx;
    const uint32_t stack = ctx->gpr[1];
    const uint32_t scratch = (stack - 0x80u) & ~0xFu; // Camera handle at +0, Mtx34 at +0x10
    const uint32_t root = g_viewRoot;
    Memory::Write32(scratch, root + 0xF8u + Memory::Read8(root + 0xF4u) * 0x10Cu);
    ctx->gpr[1] = stack - 0x100u;
    ctx->gpr[3] = scratch;
    ctx->gpr[4] = scratch + 0x10u;
    MKW_GUEST_FUNC(8006A760)(ctx); // nw4r::g3d::Camera::GetCameraMtx
    const Mtx34 camera = ReadMtx34(scratch + 0x10u);
    g_screenCamera[static_cast<size_t>(index)] = camera;
    g_screenCameraValid[static_cast<size_t>(index)] = true;
    ++g_viewCheck.screens;
    const ViewBatchMode batch = GetViewBatchMode();
    if (index <= g_lastViewScreen) {
        ++g_viewFrame; // screens are drawn in order: a lower one starts the next frame
        if (g_ringUse.size() > 16384) {
            g_ringUse.clear(); // models of past races
        }
        if (batch != ViewBatchMode::Off) {
            g_viewModels.clear(); // the frame's one walk
            ForEachViewModel([](uint32_t md, uint32_t sub, uint32_t scn) { g_viewModels.push_back({md, scn, sub}); });
        }
    }
    g_lastViewScreen = index;
    uint32_t drawn = 0; // drawn models checked, for the first line below

    const auto checkModel = [&](const uint32_t md, const uint32_t sub, const uint32_t scn) {
        {
            {
                const uint32_t flags = Memory::Read32(scn + kScnObjFlags);
                if ((flags & kScnObjGatherOff) != 0 || (flags & kScnObjDrawOff) == kScnObjDrawOff || !InRoot(scn, root)) {
                    return; // not drawn on this screen
                }
                ++drawn;
                if (const uint32_t ring = ViewRingSize(scn); ring != 0) {
                    RingUse& use = g_ringUse[scn];
                    if (use.frame != g_viewFrame) {
                        use.frame = g_viewFrame;
                        use.calcs = 0;
                        use.screens = 0;
                    }
                    ++use.calcs;
                    use.screens |= static_cast<uint16_t>(1u << index);
                    if (use.calcs > ring) {
                        ++g_viewCheck.wraps;
                        if (!use.logged && g_viewCheck.wrapLogged < 40) {
                            use.logged = true;
                            ++g_viewCheck.wrapLogged;
                            char what[64];
                            DescribeModel(md, what, sizeof(what));
                            RT_LOGF("view-check",
                                    "view ring wraps in a frame: model %08X sub %u (%s), ring of %u views, computed %u "
                                    "times by screen %d (screens %02X); a draw of an earlier screen can read a later "
                                    "screen's view%c",
                                    md, sub, what, ring, use.calcs, index + 1, use.screens, 10);
                        }
                    }
                }
                const Mtx34 world = ReadMtx34(scn + kScnObjWorldMtx);
                const Mtx34 view = ReadMtx34(scn + kScnObjViewMtx);
                float posErr = 0.0f, rotErr = 0.0f;
                const Mtx34 expected = Concat(camera, world);
                MtxError(view, expected, posErr, rotErr);
                float reach = 0.0f;
                for (uint32_t i = 0; i < 3; ++i) {
                    reach = std::max(reach, std::fabs(expected.m[i][3]));
                }
                if (posErr <= 1.0f + 1e-4f * reach && rotErr <= 1e-3f) {
                    return;
                }
                // Whose camera the view was made with: the screen whose camera x world is nearest (the
                // model may have moved since, so within a frame's travel).
                int32_t from = -1;
                float fromPos = 0.0f, fromRot = 0.0f;
                for (uint32_t s = 0; s < kMaxScreens; ++s) {
                    if (s == static_cast<uint32_t>(index) || !g_screenCameraValid[s]) {
                        continue;
                    }
                    float p = 0.0f, q = 0.0f;
                    MtxError(view, Concat(g_screenCamera[s], world), p, q);
                    if (from < 0 || p < fromPos) {
                        from = static_cast<int32_t>(s);
                        fromPos = p;
                        fromRot = q;
                    }
                }
                const bool otherScreens = from >= 0 && fromPos < 400.0f && fromRot < 0.05f && fromPos < posErr;
                ++g_viewCheck.stale;
                bool fixed = false;
                if (mode == ViewCheckMode::Fix && otherScreens) {
                    const uint32_t vtable = Memory::Read32(scn);
                    const uint32_t proc = IsGuestPointer(vtable) ? Memory::Read32(vtable + 0xC) : 0;
                    if (IsGuestPointer(proc)) {
                        ctx->gpr[1] = stack - 0x100u;
                        ctx->gpr[3] = scn;
                        ctx->gpr[4] = 4; // G3DPROC_CALC_VIEW
                        ctx->gpr[5] = 0;
                        ctx->gpr[6] = scratch + 0x10u;
                        ctx->gpr[12] = proc;
                        ctx->ctr = proc;
                        Memory::Write32(scn + kScnObjFlags, flags & ~kScnObjCalcViewOff);
                        InvokeIndirectCpu(proc, ctx);
                        Memory::Write32(scn + kScnObjFlags, flags);
                        fixed = true;
                        ++g_viewCheck.fixed;
                    }
                }
                if (g_viewCheck.logged < 60) {
                    ++g_viewCheck.logged;
                    char what[64];
                    DescribeModel(md, what, sizeof(what));
                    RT_LOGF("view-check",
                            "screen %d: model %08X sub %u (%s) drawn with a view not made for it: md flags %08X "
                            "mask %04X, ScnObj flags %08X, off by %.0f (rot %.3f); nearest: %s %d (off by %.0f)%s%c",
                            index + 1, md, sub, what, mkw::ModelDirector(md).Flags().Get(), Memory::Read16(md + 8),
                            flags, posErr, rotErr, otherScreens ? "screen" : "no screen's camera, closest", from + 1,
                            fromPos, fixed ? "; given this screen's view" : "", 10);
                }
            }
        }
    };
    if (batch == ViewBatchMode::On) {
        for (size_t i = 0; i < g_viewModels.size(); ++i) {
            const ViewModel m = g_viewModels[i];
            checkModel(m.md, m.sub, m.scn);
        }
    } else {
        size_t at = 0;
        bool same = true;
        ForEachViewModel([&](uint32_t md, uint32_t sub, uint32_t scn) {
            if (batch == ViewBatchMode::Check) {
                same = same && at < g_viewModels.size() && g_viewModels[at].md == md && g_viewModels[at].sub == sub &&
                       g_viewModels[at].scn == scn;
                ++at;
            }
            checkModel(md, sub, scn);
        });
        if (batch == ViewBatchMode::Check) {
            ++g_viewBatch.screens;
            g_viewBatch.models += at;
            if (!same || at != g_viewModels.size()) {
                ++g_viewBatch.mismatches;
                if (g_viewBatch.logged < 20) {
                    ++g_viewBatch.logged;
                    RT_LOGF("view-check", "MKW_VIEW_MATRIX_BATCH check: screen %d: the walk gave %zu models, the frame's list has %zu%s%c",
                            index + 1, at, g_viewModels.size(), same ? "" : " (different entries)", 10);
                }
            }
            if (g_viewBatch.screens % 4800 == 0) {
                RT_LOGF("view-check", "MKW_VIEW_MATRIX_BATCH check: %llu screen checks, %llu list entries compared, %llu mismatches%c",
                        static_cast<unsigned long long>(g_viewBatch.screens), static_cast<unsigned long long>(g_viewBatch.models),
                        static_cast<unsigned long long>(g_viewBatch.mismatches), 10);
            }
        }
    }
    *ctx = savedCtx;
    static std::array<bool, kMaxScreens> s_announced{};
    if (!s_announced[static_cast<size_t>(index)] && drawn > 0) {
        s_announced[static_cast<size_t>(index)] = true;
        RT_LOGF("view-check", "screen %d: checking the views of %u drawn models (MKW_VIEW_CHECK %s)%c", index + 1,
                drawn, mode == ViewCheckMode::Fix ? "on: log and fix" : "log", 10);
    }
    // A summary every ~10 s of 8 screens at 60 fps, when anything was found.
    if (g_viewCheck.screens >= 4800) {
        if (g_viewCheck.stale != 0 || g_viewCheck.wraps != 0) {
            RT_LOGF("view-check", "%u stale views in %u screen draws (%u given their screen's view), %u view ring wraps%c",
                    g_viewCheck.stale, g_viewCheck.screens, g_viewCheck.fixed, g_viewCheck.wraps, 10);
        }
        const uint32_t logged = g_viewCheck.logged;
        const uint32_t wrapLogged = g_viewCheck.wrapLogged;
        g_viewCheck = {};
        g_viewCheck.logged = logged;
        g_viewCheck.wrapLogged = wrapLogged;
    }
}
} // namespace

// nw4r::g3d::ScnRoot::CalcView (above): the stale-view check runs right after it. The test switch
// switches CALC_VIEW off for its driver model during this screen's CalcView and the check.
extern "C" void ScnRoot_CalcView_8006fa50(CpuContext* ctx) {
    g_viewRoot = ctx->gpr[3];
    const bool check = g_state.active && GetViewCheckMode() != ViewCheckMode::Off && !g_viewScnMgrs.empty();
    uint32_t testScn = 0;
    uint32_t testFlags = 0;
    if (check && GetTestStaleView().screen >= 0 && ScreenBeingDrawn() == GetTestStaleView().screen) {
        testScn = TestStaleViewScnObj();
        if (testScn != 0) {
            testFlags = Memory::Read32(testScn + kScnObjFlags);
            Memory::Write32(testScn + kScnObjFlags, testFlags | kScnObjCalcViewOff);
        }
    }
    MKW_GUEST_NEXT(8006FA50)(ctx);
    if (check) {
        ViewCheckAfterCalcView(ctx);
    }
    if (testScn != 0) {
        // Back as it was, keeping any other step the game changed in between.
        const uint32_t now = Memory::Read32(testScn + kScnObjFlags);
        Memory::Write32(testScn + kScnObjFlags, (now & ~kScnObjCalcViewOff) | (testFlags & kScnObjCalcViewOff));
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8006FA50, ScnRoot_CalcView_8006fa50, "ScnRoot_CalcView_8006fa50");

// ShadowModelsMgr::Draw/Draw2 (USA 0x805ADF48) draw the shadows for the GameScreen being drawn. For
// each shadow ModelDirector in the manager's list (+0x14; ut::List, link offset at +0x1E) the
// screen's shadow is skipped when: the model is owner-only (flag 8) and its bit 0x10000 << screen
// is clear; it is switched off (0x00200000 and 0x04000000 not both set); or its per-screen culled
// bit (u16 at +8, 1 << screen) is set. The game only fills the culled bits for screens 0-3 (bits
// 4-7 were always 0), and for screens 4-7 the owner bit is one of the default flags (0x00B00000).
//
// Screens 4-7 used to be drawn as screen 0, i.e. with player 1's culling and player 1's own
// shadows, so shadows on screens 5-8 came and went with what player 1's camera saw. They are still
// drawn as screen 0, but for the call every shadow that some human screen still sees is drawn
// (its screen 0 culled bit cleared; a shadow culled on all of screens 0-3 isn't updated by the game
// and showed as a shadow sliding about at its old place, so those stay hidden) (the spectator
// culling pass's flags marked ~90% of shadows culled, far more than the game's own culling does for
// screens 0-3, so they aren't used: shadows are drawn with the screen's own camera, and the GPU
// clips what is off screen), and owner-only shadows are marked culled (no model is owned by a
// spectator screen; the owner bits can't be cleared: 0x10000 << 5 is the 0x00200000 "on" switch).
namespace {
constexpr uint32_t kScnObjProcFlags = 0xCC;  // nw4r::g3d::ScnObj: G3dProc steps switched off
constexpr uint32_t kScnObjNoCalcView = 0x8;  // 1 << (G3DPROC_CALC_VIEW - 1)

// ---- Shadow fade setting (doc 55, [video] shadow_fade, off by default) ---------------------------
// The game switches a kart's shadow off whole: beyond 4,000 units from the screen's camera (ClipInfo
// flag 0x20), and when the kart is more than ~200 units above the ground (the shadow volume no longer
// reaches it). With the setting on, each kart shadow gets a strength from its distance to this screen's
// camera and its height above where it left the ground, and aurora scales the alpha the volume passes
// add (GX_AURORA_SHADOW_STRENGTH). Shadows at full strength are drawn in one call of the game's draw as
// before; each faded one is drawn in its own call with the others marked culled. Drawing only: no game
// state changes (the culled bits are restored).
extern "C" void AuroraSetShadowStrength(float strength); // aurora GXAurora.h

constexpr float kShadowFadeNear = 2800.0f;   // full strength up to here
constexpr float kShadowFadeFar = 3800.0f;    // gone here (the game cuts at 4,000)
constexpr float kShadowFadeLow = 90.0f;      // height above the takeoff point: full strength up to here
constexpr float kShadowFadeHigh = 180.0f;    // gone here (the volume reaches 200 below the kart)
std::array<float, 12> g_shadowGroundY{};
std::array<bool, 12> g_shadowGroundKnown{};

void SubmitShadowStrength(float strength) {
    if (GxWorker::ShouldDefer()) {
        GxWorker::Submit([strength] { AuroraSetShadowStrength(strength); });
    } else {
        AuroraSetShadowStrength(strength);
    }
}

// This screen's camera position (world), from the root being drawn. False if unknown.
bool ShadowCameraPosition(CpuContext* ctx, float out[3]) {
    if (!IsGuestPointer(g_viewRoot)) {
        return false;
    }
    const CpuContext savedCtx = *ctx;
    const uint32_t stack = ctx->gpr[1];
    const uint32_t scratch = (stack - 0x80u) & ~0xFu; // Camera handle at +0, Mtx34 at +0x10
    const uint32_t root = g_viewRoot;
    Memory::Write32(scratch, root + 0xF8u + Memory::Read8(root + 0xF4u) * 0x10Cu);
    ctx->gpr[1] = stack - 0x100u;
    ctx->gpr[3] = scratch;
    ctx->gpr[4] = scratch + 0x10u;
    MKW_GUEST_FUNC(8006A760)(ctx); // nw4r::g3d::Camera::GetCameraMtx
    float m[12];
    for (int i = 0; i < 12; ++i) {
        m[i] = Memory::ReadFloat32(scratch + 0x10u + static_cast<uint32_t>(i) * 4u);
    }
    *ctx = savedCtx;
    // view = [R | t] (rows); camera = -R^T t
    for (int c = 0; c < 3; ++c) {
        out[c] = -(m[0 * 4 + c] * m[3] + m[1 * 4 + c] * m[7] + m[2 * 4 + c] * m[11]);
    }
    return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
}

// 0..1 strength of a shadow on this screen; 1 for anything but a kart shadow.
float ShadowStrength(uint32_t obj, const float cam[3]) {
    if ((Memory::Read32(obj + 4) & 0x20u) == 0) {
        return 1.0f;
    }
    const uint32_t clip = mkw::ModelDirector(obj).ClipPointer().Get();
    const uint32_t pos = IsGuestPointer(clip) ? Memory::Read32(clip) : 0;
    if (!IsGuestPointer(pos)) {
        return 1.0f;
    }
    const float x = Memory::ReadFloat32(pos), y = Memory::ReadFloat32(pos + 4), z = Memory::ReadFloat32(pos + 8);
    const float dx = x - cam[0], dy = y - cam[1], dz = z - cam[2];
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    float strength = std::clamp((kShadowFadeFar - d) / (kShadowFadeFar - kShadowFadeNear), 0.0f, 1.0f);
    // Height: karts are the first 12 ClipInfos; the racer's airtime says whether it is on the ground.
    if (g_clipPool != 0 && clip >= g_clipPool && (clip - g_clipPool) % mkw::ClipInfo::kSize == 0) {
        const uint32_t racer = (clip - g_clipPool) / mkw::ClipInfo::kSize;
        if (racer < g_shadowGroundY.size()) {
            const mkw::KartStatus kart = mkw::KartObjectManager::Get().Status(racer);
            if (kart.Address() != 0) {
                if (kart.Airtime().Get() == 0 || !g_shadowGroundKnown[racer]) {
                    g_shadowGroundY[racer] = y;
                    g_shadowGroundKnown[racer] = true;
                } else {
                    const float h = y - g_shadowGroundY[racer];
                    strength = std::min(strength, std::clamp((kShadowFadeHigh - h) / (kShadowFadeHigh - kShadowFadeLow),
                                                             0.0f, 1.0f));
                }
            }
        }
    }
    return strength;
}

// The world's up direction in this screen's view space (view rotation's second column). False if unknown.
bool ShadowViewUp(CpuContext* ctx, float out[3]) {
    if (!IsGuestPointer(g_viewRoot)) {
        return false;
    }
    const CpuContext savedCtx = *ctx;
    const uint32_t stack = ctx->gpr[1];
    const uint32_t scratch = (stack - 0x80u) & ~0xFu; // Camera handle at +0, Mtx34 at +0x10
    const uint32_t root = g_viewRoot;
    Memory::Write32(scratch, root + 0xF8u + Memory::Read8(root + 0xF4u) * 0x10Cu);
    ctx->gpr[1] = stack - 0x100u;
    ctx->gpr[3] = scratch;
    ctx->gpr[4] = scratch + 0x10u;
    MKW_GUEST_FUNC(8006A760)(ctx); // nw4r::g3d::Camera::GetCameraMtx
    for (int r = 0; r < 3; ++r) {
        out[r] = Memory::ReadFloat32(scratch + 0x10u + static_cast<uint32_t>(r * 4 + 1) * 4u);
    }
    *ctx = savedCtx;
    return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
}

// Calls the game's shadow draw (next) with faded shadows drawn one by one. bit: the culled bit the
// draw reads for this screen. ctx must hold the draw's arguments.
void DrawShadowsFaded(CpuContext* ctx, void (*next)(CpuContext*), uint32_t list, uint16_t bit, const float cam[3]) {
    const uint32_t mgr = ctx->gpr[3];
    const uint32_t offset = Memory::Read16(mgr + list + 10);
    struct Faded {
        uint32_t obj;
        uint16_t culled;
        float strength;
    };
    struct FadedTag;
    ScratchVector<Faded, FadedTag> fadedScratch;
    std::vector<Faded>& faded = fadedScratch.Get();
    uint32_t obj = Memory::Read32(mgr + list);
    for (uint32_t k = 0; IsGuestPointer(obj) && k < 512; ++k) {
        const uint16_t culled = Memory::Read16(obj + 8);
        if ((culled & bit) == 0) {
            const float strength = ShadowStrength(obj, cam);
            if (strength < 0.995f) {
                faded.push_back({obj, culled, strength});
                Memory::Write16(obj + 8, static_cast<uint16_t>(culled | bit));
            }
        }
        obj = Memory::Read32(obj + offset + 4);
    }
    const CpuContext callCtx = *ctx;
    next(ctx); // everything at full strength
    if (faded.empty()) {
        return;
    }
    // Each faded shadow alone: all others culled for the call.
    struct OthersTag;
    ScratchVector<std::pair<uint32_t, uint16_t>, OthersTag> othersScratch;
    auto& others = othersScratch.Get();
    obj = Memory::Read32(mgr + list);
    for (uint32_t k = 0; IsGuestPointer(obj) && k < 512; ++k) {
        const uint16_t culled = Memory::Read16(obj + 8);
        others.push_back({obj, culled});
        Memory::Write16(obj + 8, static_cast<uint16_t>(culled | bit));
        obj = Memory::Read32(obj + offset + 4);
    }
    for (const Faded& f : faded) {
        if (f.strength <= 0.005f) {
            continue;
        }
        Memory::Write16(f.obj + 8, static_cast<uint16_t>(f.culled & ~bit));
        SubmitShadowStrength(f.strength);
        *ctx = callCtx;
        next(ctx);
        Memory::Write16(f.obj + 8, static_cast<uint16_t>(f.culled | bit));
    }
    SubmitShadowStrength(1.0f);
    for (const auto& [o, culled] : others) {
        Memory::Write16(o + 8, culled);
    }
    for (const Faded& f : faded) {
        Memory::Write16(f.obj + 8, f.culled);
    }
}

bool ShadowFadeOn() { return RuntimeConfigFile::ShadowFade(false); }

template <uint32_t Address>
void DrawShadowsWithScreenRemapped(CpuContext* ctx, void (*next)(CpuContext*)) {
    // ShadowModelsMgr::Draw walks its list at +0x14, Draw2 the one at +0x2C.
    constexpr uint32_t kFadeList = Address == 0x805B8F40u ? 0x2Cu : 0x14u;
    const uint32_t registry = MKW_GADDR(809C1830);
    const uint32_t node = g_state.active ? Memory::Read32(registry + 0x18) : 0;
    const mkw::GameScreen screen = node != 0 ? mkw::RendererNode(node).Screen() : mkw::GameScreen();
    const int32_t index = screen.Valid() ? screen.Index().Get() : -1;
    if (index < static_cast<int32_t>(kNativeLocals) || index >= static_cast<int32_t>(kMaxScreens)) {
        float cam[3];
        if (index >= 0 && index < static_cast<int32_t>(kNativeLocals) && ShadowFadeOn() &&
            ShadowCameraPosition(ctx, cam)) {
            DrawShadowsFaded(ctx, next, kFadeList, static_cast<uint16_t>(1u << index), cam);
        } else {
            next(ctx);
        }
        return;
    }
    // A shadow is drawn with the view matrices of its model (EGG::ScnMdlEx at shadow +0x10, whose
    // nw4r ScnObj is at +0), and the scene only computes those for the shadows of screens 0-3
    // (G3dProc CALC_VIEW from ScnRoot::CalcView). Drawn as screen 0 with those, screens 4-7 got
    // screen 1's shadows: shadows with no kart, sliding with the other camera. So for each shadow
    // drawn here its view is computed first for this screen's camera, the way ScnRoot::CalcView
    // does: Camera::GetCameraMtx (USA 0x8006A6C0) for the root's current camera, then the model's
    // G3dProc(G3DPROC_CALC_VIEW = 4, 0, &cameraMtx) (vtable +0xC).
    if (!IsGuestPointer(g_viewRoot)) {
        return;
    }
    const uint32_t mgr = ctx->gpr[3];
    const uint32_t offset = Memory::Read16(mgr + 0x14 + 10);
    struct Saved {
        uint32_t obj;
        uint32_t flags;
        uint16_t culled;
    };
    struct SavedTag;
    ScratchVector<Saved, SavedTag> savedScratch;
    std::vector<Saved>& saved = savedScratch.Get();
    uint32_t obj = Memory::Read32(mgr + 0x14);
    for (uint32_t k = 0; IsGuestPointer(obj) && k < 512; ++k) {
        const uint32_t flags = Memory::Read32(obj + 4);
        const uint16_t culled = Memory::Read16(obj + 8);
        saved.push_back({obj, flags, culled});
        const uint16_t bit = 1u; // drawn as screen 0 (see below)
        // Owner-only: no model is owned by a spectator screen. Culled on all of screens 0-3: the
        // game doesn't update its position then, so it would be drawn where it last was.
        // Drawn here only if its model is in this screen's view (the spectator culling pass's flags
        // for the model's ClipInfo, shared by a kart's models and shadows): a shadow drawn for a
        // model this screen doesn't show is a shadow with nothing above it. Owner-only shadows
        // never (no model is owned by a spectator screen).
        const int32_t clip = SpectatorClipIndex(obj);
        const bool inView = clip >= 0 && (g_spectatorClip[static_cast<size_t>(clip)][static_cast<size_t>(index - static_cast<int32_t>(kNativeLocals))] &
                                          mkw::ClipInfo::kFlagCulled) == 0;
        bool hiddenHere = (flags & 8u) != 0 || !inView;
        // A kart shadow the game stopped updating (e.g. one of the two a kart has, or while its kart
        // was off every top screen) stays where it last was: a shadow with no kart above it, seen
        // on screens 5-8 as the racers come by (at the start line every lap). The ClipInfo's first
        // field points at the kart's live position, so a kart shadow far from its kart is not drawn.
        if (!hiddenHere && (flags & 0x20u) != 0) {
            const uint32_t clipInfo = mkw::ModelDirector(obj).ClipPointer().Get();
            const uint32_t pos = IsGuestPointer(clipInfo) ? Memory::Read32(clipInfo) : 0;
            const uint32_t egg = Memory::Read32(obj + 0x10);
            const uint32_t scn = IsGuestPointer(egg) ? Memory::Read32(egg) : 0;
            if (IsGuestPointer(pos) && IsGuestPointer(scn)) {
                const float dx = Memory::ReadFloat32(scn + 0x3C + 12) - Memory::ReadFloat32(pos);
                const float dz = Memory::ReadFloat32(scn + 0x3C + 44) - Memory::ReadFloat32(pos + 8);
                constexpr float kMaxShadowOffset = 1000.0f;
                hiddenHere = dx * dx + dz * dz > kMaxShadowOffset * kMaxShadowOffset;
            }
        }
        // A spectator screen's own Lakitu: its shadow is owner-only (flag 8) like the human
        // screens' Lakitus, so it was hidden with the other owner-only shadows. Lakitu has no
        // ClipInfo; its shadow is the ModelDirector at Lakitu::Player +0x28, recorded when the
        // spectator Lakitus are made. Shown on its own screen while Lakitu is.
        if ((flags & 8u) != 0 && IsSpectatorLakituShadow(obj, static_cast<uint32_t>(index))) {
            hiddenHere = !g_spectatorLakituVisible[static_cast<size_t>(index - static_cast<int32_t>(kNativeLocals))];
            if (!hiddenHere) {
                // drawn as screen 0: the owner check reads bit 0x10000
                Memory::Write32(obj + 4, flags | 0x10000u);
            }
        }
        Memory::Write16(obj + 8, static_cast<uint16_t>(hiddenHere ? (culled | bit) : (culled & ~bit)));
        obj = Memory::Read32(obj + offset + 4);
    }
    // This screen's camera matrix, into scratch space below the guest stack.
    const CpuContext savedCtx = *ctx;
    const uint32_t stack = ctx->gpr[1];
    const uint32_t scratch = (stack - 0x80u) & ~0xFu; // Camera handle at +0, Mtx34 at +0x10
    const uint32_t root = g_viewRoot;
    const uint32_t camera = root + 0xF8u + Memory::Read8(root + 0xF4u) * 0x10Cu;
    Memory::Write32(scratch, camera);
    ctx->gpr[1] = stack - 0x100u;
    ctx->gpr[3] = scratch;
    ctx->gpr[4] = scratch + 0x10u;
    MKW_GUEST_FUNC(8006A760)(ctx); // nw4r::g3d::Camera::GetCameraMtx
    for (const Saved& sv : saved) {
        if (Memory::Read16(sv.obj + 8) & 1u) {
            continue; // not drawn here
        }
        const uint32_t egg = Memory::Read32(sv.obj + 0x10);
        const uint32_t scnObj = IsGuestPointer(egg) ? Memory::Read32(egg) : 0;
        const uint32_t vtable = IsGuestPointer(scnObj) ? Memory::Read32(scnObj) : 0;
        const uint32_t proc = IsGuestPointer(vtable) ? Memory::Read32(vtable + 0xC) : 0;
        if (!IsGuestPointer(proc)) {
            continue;
        }
        ctx->gpr[1] = stack - 0x100u;
        ctx->gpr[3] = scnObj;
        ctx->gpr[4] = 4; // G3DPROC_CALC_VIEW
        ctx->gpr[5] = 0;
        ctx->gpr[6] = scratch + 0x10u;
        ctx->gpr[12] = proc;
        ctx->ctr = proc;
        // G3dProc skips a step whose bit (1 << (step - 1)) is set in the ScnObj's flags (+0xCC);
        // the game sets the CALC_VIEW bit (0x8) on shadows of karts culled for the screen slot it
        // last set up. Those shadows then kept the view of their own screen, where the kart sits
        // in front of the camera, so on screens 5-8 they all showed stacked under that screen's
        // own kart. The bit is cleared for this call.
        const uint32_t scnFlags = Memory::Read32(scnObj + kScnObjProcFlags);
        Memory::Write32(scnObj + kScnObjProcFlags, scnFlags & ~kScnObjNoCalcView);
        InvokeIndirectCpu(proc, ctx);
        Memory::Write32(scnObj + kScnObjProcFlags, scnFlags);
    }
    float cam[3] = {};
    bool fade = false;
    if (ShadowFadeOn()) {
        // view = [R | t] (rows); camera = -R^T t (read before the draw reuses the scratch space)
        float m[12];
        for (int i = 0; i < 12; ++i) {
            m[i] = Memory::ReadFloat32(scratch + 0x10u + static_cast<uint32_t>(i) * 4u);
        }
        for (int c = 0; c < 3; ++c) {
            cam[c] = -(m[0 * 4 + c] * m[3] + m[1 * 4 + c] * m[7] + m[2 * 4 + c] * m[11]);
        }
        fade = std::isfinite(cam[0]) && std::isfinite(cam[1]) && std::isfinite(cam[2]);
    }
    *ctx = savedCtx;
    // The draw itself keeps per-screen state for four screens, so it still runs as screen 0, with
    // screen 0's culled bit standing in for this screen's.
    {
        const mkw::ScopedGuestWrite<int32_t> asScreen0(screen.Index(), 0);
        if (fade) {
            DrawShadowsFaded(ctx, next, kFadeList, 1u, cam);
        } else {
            next(ctx);
        }
    }
    for (const Saved& sv : saved) {
        Memory::Write16(sv.obj + 8, sv.culled);
        Memory::Write32(sv.obj + 4, sv.flags);
    }
}
} // namespace

extern "C" void AuroraMarkShadowVolumes();                       // aurora GXAurora.h
extern "C" void AuroraSetShadowViewUp(float x, float y, float z); // aurora GXAurora.h
extern "C" bool aurora_shadow_markers_wanted();                  // aurora gfx.h

// Shadow settings (doc 55): after the game's shadow volumes are drawn, aurora gets an ordered marker
// (GX_AURORA_SHADOW_VOLUMES) after Draw2, the last of them: the game's shadow tint follows (seen with
// the GPU probe), and aurora softens the EFB alpha it reads there. For the wall fade aurora also gets this screen's up direction. Only while a shadow setting is
// on; drawing only, no game state.
void MarkShadowVolumesDrawn(CpuContext* ctx) {
    if (!aurora_shadow_markers_wanted()) {
        return;
    }
    float up[3] = {0.f, 1.f, 0.f};
    const bool haveUp = RuntimeConfigFile::ShadowWallFade(false) && ShadowViewUp(ctx, up);
    if (GxWorker::ShouldDefer()) {
        GxWorker::Submit([haveUp, x = up[0], y = up[1], z = up[2]] {
            if (haveUp) {
                AuroraSetShadowViewUp(x, y, z);
            }
            AuroraMarkShadowVolumes();
        });
    } else {
        if (haveUp) {
            AuroraSetShadowViewUp(up[0], up[1], up[2]);
        }
        AuroraMarkShadowVolumes();
    }
}

extern "C" void ShadowModelsMgr_Draw_805b8e70(CpuContext* ctx) {
    DrawShadowsWithScreenRemapped<0x805B8E70>(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(805B8E70)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x805B8E70, ShadowModelsMgr_Draw_805b8e70, "ShadowModelsMgr_Draw_805b8e70");

extern "C" void ShadowModelsMgr_Draw2_805b8f40(CpuContext* ctx) {
    DrawShadowsWithScreenRemapped<0x805B8F40>(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(805B8F40)(c); });
    MarkShadowVolumesDrawn(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805B8F40, ShadowModelsMgr_Draw2_805b8f40, "ShadowModelsMgr_Draw2_805b8f40");

// Fixed four-entry arrays sized from the race screen count: run their setup with the count capped.
extern "C" void Lakitu_Manager_CreatePlayers_8071e480(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(8071E480)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E480, Lakitu_Manager_CreatePlayers_8071e480, "Lakitu_Manager_CreatePlayers_8071e480");

extern "C" void Item_GessoMgr_ct_807a90a0(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(807A90A0)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x807A90A0, Item_GessoMgr_ct_807a90a0, "Item_GessoMgr_ct_807a90a0");

extern "C" void Item_PowMgr_ct_807b1d18(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(807B1D18)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x807B1D18, Item_PowMgr_ct_807b1d18, "Item_PowMgr_ct_807b1d18");

// Coin Runners coin manager (no MAP names; docs/8-player/24-battle-mode.md). Its init (USA
// 0x8086E778) copies the race screen count to +8100, and the coin builder (USA 0x8086ED74) then
// makes one 2D coin-stack object per screen into a four-entry array at +8104: with 8 screens it
// wrote four pointers past it. Built for 4 screens; screens 5-8 get no 2D coin stack for now.
extern "C" void CoinMgr_Init_8087b4d0(CpuContext* ctx) {
    const uint32_t mgr = ctx->gpr[3];
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(8087B4D0)(ctx); });
    CoinMatrixNoteManager(mgr); // MKW_EIGHT_VIEW_COINMATRIX (coin_matrix.part.h)
    if (g_state.active && IsGuestPointer(mgr) && Scenario().Settings().GameMode().Get() == kGameModeBattle) {
        RT_LOGF("eight-view", "coin manager: per-screen 2D coin stacks for %u screens (race has %u)%c",
                Memory::Read8(mgr + 8100), g_state.screens, 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8087B4D0, CoinMgr_Init_8087b4d0, "CoinMgr_Init_8087b4d0");

// The coin pile over each kart in Coin Runners (one per racer; USA ctor 0x8088395C: racer at +177, the race
// screen count copied to +176 from Racedata +37, ModelDirector at +8). Base game (measured with
// MKW_EIGHT_VIEW_COINMATRIX, Launcher/Test-CoinMatrix.ps1 -Players 4): a racer's pile is drawn on every screen
// but its racer's own while the racer holds coins.
//   - Coins: the generic object update shows or hides the pile with ModelDirector::ToggleVisible (USA
//     0x80558670), which does nothing when the visible-state bit 0x00200000 already says so, and otherwise
//     attaches the model to the scene or takes it out (0x01000000 = out) and sets or clears that bit.
//   - Screens: each frame the pile's update (USA 0x80883B5C) sets ModelDirector bit 0x10000 << s for every
//     screen s below +176 except its racer's, and clears its racer's; UpdateVisibility hides it per screen.
// With 8 screens that loop wrote bits 20-23, and bit 21 is the visible state: set for every racer but racer 6
// (its screen 6 is bit 21), so ToggleVisible(show) took their piles as already shown and never attached them,
// and racer 6's pile was attached and, bit 21 being set, shown on screen 6 too. Only racer 6's pile was ever
// drawn, on every screen including its own (C8M, Dec 6, 2026). Now the update runs with +176 at most 4 (bits
// 16-19 only, as in a 4-player race), and UpdateVisibility shows a pile on screens 4-7 unless the screen is
// its racer's (CoinPileVisibility; screens 0-3 keep the game's own bits).
namespace {
constexpr uint32_t kCoinPileRacerOffset = 177;  // u8
constexpr uint32_t kCoinPileScreenCount = 176;  // u8
constexpr uint32_t kCoinPileModelOffset = 8;    // ModelDirector*
std::array<uint32_t, kPlayerCount> g_coinPiles{};       // pile object per racer (this race)
std::array<uint32_t, kPlayerCount> g_coinPileVtables{}; // its vtable when built, checked before use
} // namespace

// The pile object of a racer, or 0 (also read by coin_matrix.part.h).
uint32_t CoinPileOf(uint32_t racer) {
    if (racer >= kPlayerCount) {
        return 0;
    }
    const uint32_t pile = g_coinPiles[racer];
    return IsGuestPointer(pile) && Memory::Read32(pile) == g_coinPileVtables[racer] ? pile : 0u;
}

void ResetCoinPiles() {
    g_coinPiles = {};
    g_coinPileVtables = {};
}

bool CoinPileVisibility(uint32_t md, uint32_t screen, bool& show) {
    if (screen < kNativeLocals) {
        return false; // screens 0-3: the game's own bits 16-19
    }
    for (uint32_t r = 0; r < kPlayerCount; ++r) {
        const uint32_t pile = CoinPileOf(r);
        if (pile != 0 && Memory::Read32(pile + kCoinPileModelOffset) == md) {
            show = EightViewScreenOfRacer(r) != static_cast<int32_t>(screen);
            return true;
        }
    }
    return false;
}

// USA 0x8088395C(pile, racer): note the pile.
extern "C" void CoinPile_ct_80887d8c(CpuContext* ctx) {
    const uint32_t pile = ctx->gpr[3];
    MKW_GUEST_NEXT(80887D8C)(ctx);
    if (IsGuestPointer(pile)) {
        const uint32_t racer = Memory::Read8(pile + kCoinPileRacerOffset);
        if (racer < kPlayerCount) {
            g_coinPiles[racer] = pile;
            g_coinPileVtables[racer] = Memory::Read32(pile);
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80887D8C, CoinPile_ct_80887d8c, "CoinPile_ct_80887d8c");

// The pile's per-frame update (USA 0x80883B5C), reached through its vtable (LocalBuild.ps1): screen count
// capped at 4 for the call, so its screen loop writes bits 16-19 only.
extern "C" void CoinPile_Update_80887f8c(CpuContext* ctx) {
    const uint32_t pile = ctx->gpr[3];
    if (g_state.active && IsGuestPointer(pile) && Memory::Read8(pile + kCoinPileScreenCount) > static_cast<int32_t>(kNativeLocals)) {
        const mkw::ScopedGuestWrite<uint8_t> capped(mkw::GuestRef<uint8_t>(pile + kCoinPileScreenCount), static_cast<uint8_t>(kNativeLocals));
        MKW_GUEST_NEXT(80887F8C)(ctx);
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            RT_LOGF("eight-view", "coin piles: screen bits for screens 1-4 only; screens 5-8 by racer%c", 10);
        }
        return;
    }
    MKW_GUEST_NEXT(80887F8C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80887F8C, CoinPile_Update_80887f8c, "CoinPile_Update_80887f8c");

// Coin object init (USA 0x8086D654) and the per-screen 2D coin stack (USA 0x808843D4) read tables
// indexed by screen count - 1 with four entries: 8 read past them (e.g. a range of 4000 instead of
// 20000). Answered with the 4-screen values.
extern "C" void Coin_Init_8087a3ac(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(8087A3AC)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8087A3AC, Coin_Init_8087a3ac, "Coin_Init_8087a3ac");

extern "C" void CoinStack2D_80888804(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(80888804)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x80888804, CoinStack2D_80888804, "CoinStack2D_80888804");

namespace {
void AllocateExtraListeners(CpuContext* ctx, uint32_t raceMgr); // with the audio code below
} // namespace

extern "C" void Audio_RaceMgr_ct_80710688(CpuContext* ctx) {
    const uint32_t raceMgr = ctx->gpr[3];
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(80710688)(ctx); });
    AllocateExtraListeners(ctx, raceMgr);
}
REGISTER_NATIVE_WRAPPER_AS(0x80710688, Audio_RaceMgr_ct_80710688, "Audio_RaceMgr_ct_80710688");

// ---- Far karts: no floating drivers -------------------------------------------------------------
// A human racer's kart is drawn on every screen but its owner's as its low-detail model (ModelDirector
// flags 0x2200), which the screen check (USA 0x80558F74) hides beyond its threshold, 8000 units. The
// driver's low-detail model (0x200) has no such limit, so past 8000 the driver floated over the road
// with no kart: invisible at 480i, plain to see at window resolution (docs/8-player/34).
// So that threshold is raised to 100000, as the game has it for the CPUs' karts: kart and driver now
// go together at the racer's ClipInfo far limit (40000). The user's decision, Dec 3, 2026: on in every
// race (8-player mode, the game's own split screen, single player). MKW_LOD_KART_FAR=0 gives the
// game's own behaviour back (MKW_LOD_KART_FAR=hide is a study switch in lod_study.cpp).
namespace {
bool KeepFarKarts() {
    static const bool on = [] {
        const char* v = EnvSwitches::Get("MKW_LOD_KART_FAR");
        return v == nullptr || *v == 0 || std::strcmp(v, "keep") == 0;
    }();
    return on;
}
} // namespace

void LodStudyAfterScnRoot(uint32_t scnMgr); // lod_study.cpp: MKW_LOD_STUDY, developer switches only

// ScnMgr::UpdateScnRoot(scnMgr) (USA 0x8055E508): runs the screen checks of the models in its list
// (ut::List at +88: head +0, link offset u16 +10, next at link +4). Reached through a vtable:
// LocalBuild.ps1.
extern "C" void ScnMgr_UpdateScnRoot_80562888(CpuContext* ctx) {
    const uint32_t scnMgr = ctx->gpr[3];
    if (KeepFarKarts() && IsGuestPointer(scnMgr)) {
        const uint32_t offset = Memory::Read16(scnMgr + 88 + 10);
        uint32_t md = Memory::Read32(scnMgr + 88);
        for (uint32_t k = 0; IsGuestPointer(md) && k < 4096; ++k) {
            const mkw::GuestRef<uint32_t> flags = mkw::ModelDirector(md).Flags();
            const uint32_t holder = Memory::Read32(md + 0x48); // threshold (squared distance) at +0
            if ((flags.Get() & 0x2200u) == 0x2200u && IsGuestPointer(holder) && Memory::ReadFloat32(holder) < 1e10f) {
                Memory::WriteFloat32(holder, 1e10f);
                static bool s_logged = false;
                if (!s_logged) {
                    s_logged = true;
                    RT_LOGF("eight-view", "far karts: low-detail karts kept at any distance (MKW_LOD_KART_FAR=0 for the game's own)%c", 10);
                }
            }
            md = Memory::Read32(md + offset + 4);
        }
    }
    // Stale-view check (B9, above): the race's ScnMgrs, whose models it checks.
    if (!g_state.active) {
        g_viewScnMgrs.clear();
        g_ringsLogged = false;
        g_ringGrowth = {};
    } else if (IsGuestPointer(scnMgr) && g_viewScnMgrs.size() < 16 &&
               std::find(g_viewScnMgrs.begin(), g_viewScnMgrs.end(), scnMgr) == g_viewScnMgrs.end()) {
        g_viewScnMgrs.push_back(scnMgr);
    }
    MKW_GUEST_NEXT(80562888)(ctx);
    LodStudyAfterScnRoot(scnMgr);
}
REGISTER_NATIVE_WRAPPER_AS(0x80562888, ScnMgr_UpdateScnRoot_80562888, "ScnMgr_UpdateScnRoot_80562888");

// ---------------------------------------------------------------------------------------------
// HUD
// ---------------------------------------------------------------------------------------------
// The race HUD for players 1-4 is laid out by the 4-player HUD pages in the quadrants of the full
// screen, not in the GameScreen cells. In the 4x2 layout, each human HUD is redrawn into its own
// cell at half size, in three horizontal bands so it reads like a compact per-cell HUD: the top
// third of the quadrant (item box) at the cell's top, the middle third (countdown, banners)
// centred, the bottom third (lap, position) at the bottom.

extern "C" void GX__SetViewport_801733b4(float l, float t, float w, float h, float nz, float fz);
extern "C" void GX__SetScissor_80173430(uint32_t l, uint32_t t, uint32_t w, uint32_t h);
extern float g_viewportState[6];
extern float g_projectionVector[7];
extern int32_t g_scissorLeft;
extern int32_t g_scissorTop;
extern int32_t g_scissorWidth;
extern int32_t g_scissorHeight;
