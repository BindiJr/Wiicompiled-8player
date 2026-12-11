// Part of eight_view_mode.cpp: full detail for the spectated racers, and their held and thrown items.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.
// Split out of detail_culling.part.h on Dec 11, 2026 (same code, by topic).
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
