// Compile-time checks for guest_types.h (picked up by runtime/CMakeLists.txt's src/*.cpp glob).
//
// 1. static_asserts that the typed layer's offsets add up to the raw constants the 8-player code
//    uses today (eight_view_mode.cpp, boot_race.cpp), so a migration step can't silently change an
//    address.
// 2. A function that touches every accessor once, so a syntax error anywhere in the header fails
//    the build even before any code includes it. It is never called and has no effect at run time.
// 3. CheckIndex's out-of-line report (audit A8), the one run-time piece.

#include "guest_types.h"
#include "runtime_log.h"

#include <mutex>
#include <set>

namespace mkw::detail {

void ReportIndexOutOfRange(const char* what, uint32_t index, uint32_t bound) noexcept {
    static std::mutex s_mutex;
    static std::set<const char*> s_reported; // one line per accessor: a bad loop would repeat it every frame
    {
        const std::lock_guard<std::mutex> lock(s_mutex);
        if (!s_reported.insert(what).second) {
            return;
        }
    }
    RT_LOGF("guest-types", "index out of range: %s(%u), the game's array has %u (audit A8)%c", what, index, bound, 10);
    assert(false && "guest array index out of range (see the log line before)");
}

} // namespace mkw::detail

namespace mkw::detail {

// Racedata / scenario layout: eight_view_mode.cpp kRaceScenario 0x20, kPlayers 0x8, kPlayerSize 0xF0.
static_assert(Racedata::kRaceScenarioOffset == 0x20, "race scenario");
static_assert(Racedata::kMenuScenarioOffset == 0xC10, "menu scenario (boot_race.cpp)");
static_assert(RaceScenario::kPlayersOffset == 0x8, "scenario players");
static_assert(ScenarioPlayer::kSize == 0xF0, "scenario player size");
static_assert(RaceScenario::kPlayersOffset + kRacerCount * ScenarioPlayer::kSize == RaceScenario::kSettingsOffset,
              "12 players end exactly where the settings start");
// Settings: eight_view_mode.cpp kGameMode = 0xB48 + 0x8, kHudPlayerIds = 0xB64, kCupId = 0xB68
// (scenario-relative); boot_race.cpp reads hudPlayerIds at Racedata + 0xB84.
static_assert(RaceScenario::kSettingsOffset + 0x1C == 0xB64, "hudPlayerIds");
static_assert(RaceScenario::kSettingsOffset + 0x20 == 0xB68, "cupId");
static_assert(Racedata::kRaceScenarioOffset + RaceScenario::kSettingsOffset + 0x1C == 0xB84,
              "hudPlayerIds from Racedata");
static_assert(0x1C + Settings::kHudPlayerIdsInGame == 0x20, "hudPlayerIds[4..7] is cupId (09-audit A5)");

// Input::Manager (docs/8-player/08): real holders +4 (236), AI holders +948 (384), Wii controllers
// +5920, GCN controllers +15264 = boot_race.cpp kGcnControllers 0x3BA0.
static_assert(4 + input::Manager::kRealHolders * input::RealControllerHolder::kSize <= 948, "real holders fit");
static_assert(948 + kRacerCount * input::Manager::kAiHolderSize <= 5920, "12 AI holders fit before Wii controllers");
static_assert(15264 == 0x3BA0, "GCN controllers (boot_race.cpp kGcnControllers)");
static_assert(15264 + 4 * input::GcnController::kSize <= 16672, "GCN controllers fit before the statuses");

static_assert(ClipInfo::kSize == 0x24 && ClipInfo::kFlagCulled == 0x01, "ClipInfo");
// Race input state (docs/8-player/29): the holder's current state at +0x28, 20 bytes of data after the vtable,
// the ghost writer's fields at holder +44 (buttons), +56/+57 (raw stick), +59 (raw trick).
static_assert(0x28 + input::RaceInputState::kDataOffset == 44, "buttons at holder +44");
static_assert(0x28 + 0x10 == 56 && 0x28 + 0x13 == 59, "raw stick and raw trick");
static_assert(input::RaceInputState::kDataOffset + input::RaceInputState::kDataSize == input::RaceInputState::kSize,
              "the data fills the state");
static_assert(item::Player::kSize == 0x248, "Item::Player");
static_assert(lakitu::Manager::kSize == 0x28 && 0x14 + lakitu::Manager::kMaxPlayers * 4 == 0x24,
              "Lakitu manager: 4 players, then the count");
static_assert(KartStatus::kFlagCpu == 0x1 && KartStatus::kFlagLocal == 0x2, "kart flags");
// Audio::RaceMgr: listener positions Vec3[4] at 0x144 end inside the per-screen data (0x84..0x178).
static_assert(0x144 + audio::RaceMgr::kPositionWords * 4 <= audio::RaceMgr::kScreenDataEnd, "listener positions");
static_assert(audio::BudgetTable::kVoiceRow - audio::BudgetTable::kKartRow == 8, "budget rows, 8 screen counts each");

// Zero-cost: a view is one guest address.
static_assert(sizeof(GuestObject) == sizeof(uint32_t), "view size");
static_assert(sizeof(GuestRef<uint32_t>) == sizeof(uint32_t), "ref size");
static_assert(sizeof(input::Manager) == sizeof(uint32_t), "derived view size");

// Never called: makes the build compile every accessor in the header.
void GuestTypesCompileCheck() {
    const Racedata racedata = Racedata::Get();
    const RaceScenario scenario = racedata.Race();
    (void)racedata.Menu();
    (void)scenario.ScreenCount().Get();
    (void)scenario.LocalCount().Get();
    const ScenarioPlayer player = scenario.Player(0);
    (void)player.Screen().Get();
    (void)player.ControllerChannel().Get();
    (void)player.KartId().Get();
    (void)player.CharacterId().Get();
    (void)player.IsLocal();
    (void)player.IsCpu();
    const Settings settings = scenario.Settings();
    (void)settings.CourseId();
    (void)settings.EngineClass();
    (void)settings.GameMode().Get();
    (void)settings.GameType();
    (void)settings.CpuMode();
    (void)settings.ItemMode();
    (void)settings.HudPlayerId(0).Get();
    (void)settings.CupId().Get();
    (void)settings.RaceNumber();
    (void)settings.LapCount();
    (void)settings.ModeFlags();
    (void)settings.Seed1();
    (void)settings.Seed2();
    {
        ScopedGuestWrite<uint8_t> capped(scenario.ScreenCount(), 4);
        ScopedGuestRestore<uint32_t> saved(settings.CupId());
        ScopedGuestWrite<float> f(GameScreen(0).Width(), 1.0f);
        saved.Dismiss();
        capped.Restore();
        (void)f.Saved();
    }

    const Raceinfo raceinfo = Raceinfo::Get();
    const RaceinfoPlayer info = raceinfo.Player(0);
    (void)info.Finished();
    info.ControllerHolder().Set(0);
    (void)raceinfo.RaceStage().Get();

    const KartObjectManager karts = KartObjectManager::Get();
    const KartStatus status = karts.Status(0);
    status.Flags().SetBits(KartStatus::kFlagLocal);
    status.Flags().ClearBits(KartStatus::kFlagCpu);
    (void)karts.Kart(0).Pointers().Params().PlayerIndex().Get();
    const DriverController driver(0);
    (void)driver.ModelA();
    (void)driver.Voice().MutedByBudget().Get();
    (void)driver.LowDetail().Get();
    (void)driver.FarLimit().Get();
    (void)driver.FarFromCameras().Get();
    (void)driver.ClipPointer().Get();
    (void)driver.FullDetail().Get();
    (void)driver.Pointers().Params().PlayerIndex().Get();

    const audio::RaceMgr raceMgr(0);
    (void)raceMgr.ScreenCount().Get();
    (void)raceMgr.ScreenDataWord(0).Get();
    (void)raceMgr.PositionWord(0).Get();
    const audio::BudgetTable budget(0);
    (void)budget.KartSize(4).Get();
    (void)budget.VoiceSize(4).Get();
    const audio::CharacterActor voice = audio::CharacterActor::ForRacer(0);
    (void)voice.QueuedVoice().Get();
    (void)voice.IsPlayer().Get();
    (void)voice.Byte1788().Get();
    (void)driver.ModelB();
    (void)driver.Pointers();

    const ClipInfoMgr clipMgr(0);
    const ClipInfo clip = clipMgr.Entry(clipMgr.Pool().Get(), 0);
    (void)clipMgr.Used().Get();
    (void)clip.Distance(0).Get();
    (void)clip.DistanceBits(0).Get();
    (void)clip.ScreenFlags(0).Has(ClipInfo::kFlagCulled);
    const CameraList cameras = CameraList::Get();
    (void)cameras.Count().Get();
    (void)cameras.Array().Get();
    (void)GlobalScreenCount().Get();

    const ModelDirector model(0);
    (void)model.Flags().Get();
    (void)model.Clip();
    (void)model.ClipPointer();
    const RendererNode node(0);
    const GameScreen screen = node.Screen();
    (void)screen.Height();
    (void)screen.Flags();
    (void)screen.X();
    (void)screen.Y();
    (void)screen.Index().Get();

    const lakitu::Manager lakituMgr(0);
    const lakitu::Player lakituPlayer = lakituMgr.PlayerAt(0);
    (void)lakituMgr.PlayerPointer(0);
    (void)lakituMgr.Count();
    (void)lakituPlayer.ModelPointer(0);
    (void)lakituPlayer.Shadow();
    (void)lakituPlayer.Screen().Get();

    const input::Manager inputMgr = input::Manager::Get();
    (void)inputMgr.RealHolder(0).Controller().Get();
    (void)inputMgr.AiHolder(0);
    (void)inputMgr.WiiController(0);
    const input::GcnController gcn = inputMgr.GameCubeController(0);
    (void)gcn.Channel().Get();
    (void)gcn.Status().Buttons().Has(input::PadStatus::kButtonStart);
    (void)gcn.PreviousStatus().Error().Get();
    (void)inputMgr.Status(0);
    (void)inputMgr.UpdateFlag();

    const item::Manager items = item::Manager::Get();
    const item::ObjHolder holder = items.Holder(0);
    (void)holder.Count().Get();
    (void)holder.ObjectsArray();
    (void)item::Object(0).Clip();
    (void)item::Object(0).PositionAddress();
    (void)holder.OutCount().Get();
    (void)holder.Get(0);
    (void)items.PlayerFor(0).ItemId().Get();
    (void)items.PlayerFor(0).ItemCount().Get();
    (void)clip.PositionPointer();
    const RaceCameraMgr cameraMgr = RaceCameraMgr::Get();
    (void)cameraMgr.CameraArray();
    (void)cameraMgr.Camera(0).Racer().Get();

    const RaceinfoPlayer racer = Raceinfo::Get().Player(0);
    (void)racer.Completion().Get();
    (void)racer.Position().Get();
    (void)racer.Lap().Get();
    (void)Raceinfo::Get().FrameCounter().Get();
    const input::ControllerHolder anyHolder(0);
    (void)anyHolder.Vtable().Get();
    const input::RaceInputState state = anyHolder.CurrentInput();
    (void)anyHolder.PreviousInput();
    (void)state.Data();
    (void)state.Buttons().Get();
    (void)state.RawButtons().Get();
    (void)state.StickX().Get();
    (void)state.StickY().Get();
    (void)state.RawStickX().Get();
    (void)state.RawStickY().Get();
    (void)state.Trick().Get();
    (void)state.RawTrick().Get();
    (void)state.Flags().Get();
    const os::Thread thread = os::Thread::First();
    (void)thread.Next();
    (void)thread.StackTop().Get();
    (void)thread.StackEnd().Get();
    const Random random(0);
    (void)random.StateHigh().Get();
    (void)random.StateLow().Get();
    (void)random.SeedHigh().Get();
    (void)random.SeedLow().Get();

    (void)IsGuestPointer(racedata.Address());
}

} // namespace mkw::detail
