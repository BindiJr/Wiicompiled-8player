// Part of eight_view_mode.cpp: item sounds, finish handover, pads 5-8 input and rumble.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// Whether a pads 5-8 racer is driven by the AI for now: no pad has been there this race, so
// UpdateExtraPadDriver gave its kart the AI holder and the CPU flag (audit A3). For boot_race.cpp's
// KartAIController::IsCPU hook: the AI only works out input for a kart that IsCPU calls a CPU, and IsCPU
// reads the race scenario's type, which is local for racers 5-8 (MakeSpectatorsLocalAtBuild). Without
// this the AI holder stays empty and the kart sits on the grid (found Dec 3, 2026).
bool EightViewAiDriven(uint32_t racer) {
    if (!g_state.active || !PadsForSpectators()) {
        return false;
    }
    for (const ExtraPad& pad : g_extraPads) {
        if (pad.racer == racer && IsGuestPointer(pad.info) && !pad.onPad && !pad.finished) {
            return true;
        }
    }
    return false;
}

// ---- Item sounds for racers 5-8 ------------------------------------------------------------------
// Item::Player +564 is the racer's screen, copied from the race scenario in Item::Player::Init (USA
// 0x8078E6D4), before racers 5-8 have screens (-1). The item roulette and item-get sounds go through
// Audio::RSARPlayer (USA 0x8070DBA4 and its vtable), only when +564 < 4 (unsigned): in
// Item::Player::Update (USA 0x8078E91C) and two helpers (USA 0x8078F1D8, 0x8078F200). Banked per
// call: for a racer on screen 4-7, +564 holds screen - 4 while one of these runs for it (so the game's
// own checks pass), and EightViewItemSoundBank() is true, which the RSARPlayer hooks in
// eight_view_audio.cpp read as "screen + 4". Both are put back when the call ends, also if it throws:
// outside these calls +564 keeps the game's own value (-1), so no other reader of +564 takes racer 5-8
// for players 1-4 (docs/8-player/44-technical-audit.md D2).
namespace {
uint32_t g_itemSoundBank = 0; // the bank of the screen the running item call is for (0: none / screens 0-3)

// Item::Player +24: the racer. Banks the call when it is for a racer on screen 4-7.
class ItemSoundBankScope {
public:
    explicit ItemSoundBankScope(uint32_t itemPlayer) {
        // Test switch MKW_EIGHT_VIEW_ITEM_SOUND_BANK=0: no banking (Launcher/Test-SimDiff.ps1, to tell
        // whether it changes the race: racers 5-8's +564 is the game's -1 throughout).
        static const bool s_off = [] {
            const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_ITEM_SOUND_BANK");
            return v != nullptr && std::strcmp(v, "0") == 0;
        }();
        if (s_off || !g_state.active || g_state.screens <= kNativeLocals || !IsGuestPointer(itemPlayer) || g_itemSoundBank != 0) {
            return;
        }
        const uint32_t scenario = RaceScenario();
        if (scenario == 0) {
            return;
        }
        const uint8_t screen = static_cast<uint8_t>(
            mkw::RaceScenario(scenario).Player(Memory::Read8(itemPlayer + 24)).Screen().Get());
        if (screen < kNativeLocals || screen >= kMaxScreens) {
            return;
        }
        slot_.emplace(mkw::GuestRef<uint32_t>(itemPlayer + 564), BankSlot(screen));
        bank_.emplace(g_itemSoundBank, BankOf(screen));
    }

private:
    std::optional<mkw::ScopedGuestWrite<uint32_t>> slot_;
    std::optional<mkw::ScopedValue<uint32_t>> bank_; // declared last: cleared first
};
} // namespace

// The bank of the screen the running item call is for: 0 none (screens 0-3), 1 screens 4-7, 2 screens 8-11.
uint32_t EightViewItemSoundBank() {
    return g_itemSoundBank;
}

extern "C" void ItemPlayer_Update_80797928(CpuContext* ctx) {
    const ItemSoundBankScope bank(ctx->gpr[3]);
    MKW_GUEST_NEXT(80797928)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80797928, ItemPlayer_Update_80797928, "ItemPlayer_Update_80797928");

extern "C" void ItemPlayer_Sound_807981e4(CpuContext* ctx) {
    const ItemSoundBankScope bank(ctx->gpr[3]);
    MKW_GUEST_NEXT(807981E4)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807981E4, ItemPlayer_Sound_807981e4, "ItemPlayer_Sound_807981e4");

extern "C" void ItemPlayer_Sound_8079820c(CpuContext* ctx) {
    const ItemSoundBankScope bank(ctx->gpr[3]);
    MKW_GUEST_NEXT(8079820C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8079820C, ItemPlayer_Sound_8079820c, "ItemPlayer_Sound_8079820c");

// RaceinfoPlayer::EndRace (USA 0x8052FCAC): when a racer finishes, the game hands its kart to the
// CPU by pointing +0x48 at its AI holder (Input::Manager +948 + racer * 384), but only for a racer
// with a controller channel (scenario player +0x6 != -1). Racers 5-8 have none (they were set up as
// CPUs), so they kept their pad and stopped after the line. Their kart gets the AI holder here, as
// players 1-4's do.
extern "C" void RaceinfoPlayer_EndRace_805347f4(CpuContext* ctx) {
    const uint32_t info = ctx->gpr[3];
    MKW_GUEST_NEXT(805347F4)(ctx);
    if (!g_state.active || !PadsForSpectators() || !IsGuestPointer(info)) {
        return;
    }
    for (ExtraPad& pad : g_extraPads) {
        if (pad.info != info || !IsGuestPointer(pad.holder) || pad.finished) {
            continue;
        }
        // Whether the pad or (with no pad there) the AI was driving, the AI drives from here on.
        pad.finished = true;
        if (IsGuestPointer(pad.aiHolder)) {
            mkw::RaceinfoPlayer(info).ControllerHolder().Set(pad.aiHolder);
        }
        RT_LOGF("eight-view", "pads: racer %u finished; the CPU drives it now%c", pad.racer + 1, 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x805347F4, RaceinfoPlayer_EndRace_805347f4, "RaceinfoPlayer_EndRace_805347f4");

void EightViewPicksApplyDrift(CpuContext* ctx, uint32_t holder, uint32_t slot); // eight_view_picks.cpp
namespace SimpleControls { // input/simple_controls.h
void SetPortRacer(uint32_t port, uint32_t racer, bool simple, bool bike);
void ClearPorts();
bool TestForcesSimple(uint32_t port);
} // namespace SimpleControls

// "Simple" controls (docs/8-player/42 section 0): the drift page's first button (the game's Automatic, labelled
// "Modern") is the Simple input scheme now, and the game itself always runs Manual drift.
// - Players 1-4: the drift pages (1-player DriftSelect, 2-4 player MultiDriftSelect) set the drift type of
//   Input::Manager's holder of the menu player (RealControllerHolder::SetDriftType). The hook below keeps
//   that pick per holder, because the holder itself goes to Manual at race setup and the race may set its
//   racers up more than once: a 1-player race from the menus restarts its scene after the course intro,
//   and the second setup used to see Manual and drop Simple (playtest, Dec 6, 2026).
// - Players 5-8: EightViewPicksApplyDrift gives their (new each race) holder their pick.
// At race setup (RaceinfoPlayer_ct) a Simple player's holder goes to Manual before the kart reads it, and the
// player's port (0-7) is told it drives this racer with Simple (input/simple_controls.cpp does the rest).
// Our own SetDriftType calls (MKW_GUEST_FUNC, also eight_view_picks.cpp's) skip the hook: it sees the game's.
bool EightViewPicksRoundActive(); // eight_view_picks.cpp: players 5-8's own round (bank 1) is up
bool SimpleLogOn();               // input/simple_controls.cpp (MKW_SIMPLE_LOG)
namespace {
std::array<bool, kNativeLocals> g_simplePick{}; // per Input::Manager real holder: the game last set Automatic

// The Input::Manager real holder index (0-3) of holder, or -1.
int32_t RealHolderIndex(uint32_t holder) {
    const mkw::input::Manager manager = mkw::input::Manager::Get();
    if (!manager.Valid() || !IsGuestPointer(holder)) {
        return -1;
    }
    const uint32_t first = manager.RealHolder(0).Address();
    if (holder < first || (holder - first) % mkw::input::RealControllerHolder::kSize != 0) {
        return -1;
    }
    const uint32_t index = (holder - first) / mkw::input::RealControllerHolder::kSize;
    return index < kNativeLocals ? static_cast<int32_t>(index) : -1;
}
} // namespace

// RealControllerHolder::SetDriftType(holder, type) (USA 0x8051CAB8).
extern "C" void RealControllerHolder_SetDriftType_80520f2c(CpuContext* ctx) {
    const uint32_t holder = ctx->gpr[3];
    const uint32_t type = ctx->gpr[4];
    MKW_GUEST_NEXT(80520F2C)(ctx);
    const int32_t index = RealHolderIndex(holder);
    if (index < 0 || EightViewPicksRoundActive()) {
        return; // (players 5-8's own round sets these holders for them; it puts players 1-4's back after)
    }
    const bool simple = type == mkw::input::RealControllerHolder::kDriftAutomatic;
    if (g_simplePick[static_cast<size_t>(index)] != simple || SimpleLogOn()) {
        RT_LOGF("simple", "menu player %d picked %s%c", index + 1, simple ? "Modern (Simple)" : "Classic (Manual)", 10);
    }
    g_simplePick[static_cast<size_t>(index)] = simple;
}
REGISTER_NATIVE_WRAPPER_AS(0x80520F2C, RealControllerHolder_SetDriftType_80520f2c, "RealControllerHolder_SetDriftType_80520f2c");

namespace {
bool IsBike(uint32_t racer) {
    const uint32_t scenario = RaceScenario();
    if (scenario == 0) {
        return false;
    }
    const uint32_t kart = mkw::RaceScenario(scenario).Player(racer).KartId().Get();
    return kart >= 0x12 && kart < 0x24; // 0x00-0x11 karts, 0x12-0x23 bikes
}

void SetHolderDriftType(CpuContext* ctx, uint32_t holder, uint16_t type) {
    const CpuContext saved = *ctx;
    ctx->gpr[3] = holder;
    ctx->gpr[4] = type;
    MKW_GUEST_NEXT(80520F2C)(ctx); // RealControllerHolder::SetDriftType (past our hook above)
    *ctx = saved;
}

// Whether the holder says Automatic (then Manual from here on).
bool TakeAutomatic(CpuContext* ctx, uint32_t holder) {
    const bool automatic =
        mkw::input::RealControllerHolder(holder).DriftType().Get() == mkw::input::RealControllerHolder::kDriftAutomatic;
    if (automatic) {
        SetHolderDriftType(ctx, holder, mkw::input::RealControllerHolder::kDriftManual);
    }
    return automatic;
}

// Players 1-4: a local racer on a port, driven by one of Input::Manager's real holders (not the AI's).
void SimpleForPortRacer(CpuContext* ctx, uint32_t info) {
    const uint32_t racer = Memory::Read8(info + 8);
    if (racer == 0) {
        SimpleControls::ClearPorts(); // a new race (or the course flyover, or a restarted scene) is set up
    }
    const uint32_t scenario = RaceScenario();
    if (racer >= mkw::kRacerCount || scenario == 0) {
        return;
    }
    const mkw::ScenarioPlayer player = mkw::RaceScenario(scenario).Player(racer);
    const int32_t channel = player.ControllerChannel().Get();
    const uint32_t holder = mkw::RaceinfoPlayer(info).ControllerHolder().Get();
    const int32_t index = RealHolderIndex(holder);
    if (!player.IsLocal() || channel < 0 || channel >= static_cast<int32_t>(kNativeLocals) || index < 0) {
        return; // a CPU, the AI's holder (solo testing) or another kind
    }
    // MKW_TEST_SIMPLE (input/simple_controls.cpp) plays the drift page's pick once, as the page does: the
    // holder says Automatic and the pick is kept.
    static std::array<bool, kNativeLocals> s_testPicked{};
    if (SimpleControls::TestForcesSimple(static_cast<uint32_t>(channel)) && !s_testPicked[static_cast<size_t>(index)]) {
        s_testPicked[static_cast<size_t>(index)] = true;
        SetHolderDriftType(ctx, holder, mkw::input::RealControllerHolder::kDriftAutomatic);
        g_simplePick[static_cast<size_t>(index)] = true;
        RT_LOGF("simple", "test: menu player %d picked Modern (Simple)%c", index + 1, 10);
    }
    const bool simple = TakeAutomatic(ctx, holder) || g_simplePick[static_cast<size_t>(index)];
    SimpleControls::SetPortRacer(static_cast<uint32_t>(channel), racer, simple, IsBike(racer));
}
} // namespace

// RaceinfoPlayer::__ct(this, racer, ...) (USA 0x8052F390).
extern "C" void RaceinfoPlayer_ct_80533ed8(CpuContext* ctx) {
    MKW_GUEST_NEXT(80533ED8)(ctx);
    const uint32_t info = ctx->gpr[3];
    // F10's solo testing: players 2-4 (local, on a port) are driven by the CPU. boot_race.cpp's IsCPU
    // hooks file them as CPUs, but the constructor gave their kart the holder of their port's controller
    // (a stand-in that presses nothing), so they stood still at the start (user playtest, Dec 5, 2026):
    // the AI's holder instead, as for a CPU. (The CPU-driven boot does it by taking their controller
    // channel away; a race from the menus has its channels set where that doesn't reach.)
    if (PAD_HLE_SoloTesting() && IsGuestPointer(info)) {
        const uint32_t racer = Memory::Read8(info + 8);
        const uint32_t scenario = RaceScenario();
        // (Every local player but the solo player: player 1 too when the solo tester drives another.)
        const uint32_t own = static_cast<uint32_t>(PAD_HLE_SoloPlayer() - 1);
        if (racer != own && racer < kNativeLocals && scenario != 0 && mkw::RaceScenario(scenario).Player(racer).IsLocal()) {
            const uint32_t ai = AiHolderFor(racer);
            if (IsGuestPointer(ai)) {
                mkw::RaceinfoPlayer(info).ControllerHolder().Set(ai);
                RT_LOGF("eight-view", "solo testing: racer %u is driven by the CPU (AI holder)%c", racer + 1, 10);
            }
        }
    }
    if (IsGuestPointer(info)) {
        SimpleForPortRacer(ctx, info);
        // MKW_TEST_SIMPLE_RESETUP=1 (test): the racer is set up a second time, as a 1-player race from the
        // menus does when its scene restarts after the course intro.
        static const bool s_twice = EnvSwitches::Get("MKW_TEST_SIMPLE_RESETUP") != nullptr;
        if (s_twice) {
            SimpleForPortRacer(ctx, info);
        }
    }
    if (!PadsForSpectators() || !IsGuestPointer(info)) {
        return;
    }
    const uint32_t racer = Memory::Read8(info + 8);
    int32_t slot = -1;
    // The course flyover (a race from the menus) is its own scene, built before 8-view is on. Its
    // racers for pads 5-8 get their pads too, so the game's own "a player pressed A: skip the
    // flyover" check (Raceinfo::Update, USA 0x8052E66C, over every racer's +0x48 holder) hears
    // players 5-8 as it hears players 1-4 (audit T7b). Their karts don't move in that scene.
    const bool flyover = !g_state.active;
    if (flyover) {
        slot = FlyoverPadSlot(racer);
    }
    if (!flyover) {
        // The racer's pad slot from the race table (set for the pad players, -1 for everyone else).
        const EightViewScreenInfo* e = RaceTableLive().OfRacer(racer);
        slot = e != nullptr ? e->padSlot : -1;
    }
    if (slot < 0 || static_cast<uint32_t>(slot) >= PadSlotCount()) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = mkw::input::GcnController::kSize;
    MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
    const uint32_t controller = ctx->gpr[3];
    ctx->gpr[3] = mkw::input::RealControllerHolder::kSize;
    MKW_GUEST_FUNC(80229DCC)(ctx);
    const uint32_t holder = ctx->gpr[3];
    if (!IsGuestPointer(controller) || !IsGuestPointer(holder)) {
        *ctx = saved;
        RT_LOGF("eight-view", "pads: no memory for player %d's controller%c", slot + 5, 10);
        return;
    }
    const mkw::input::GcnController gcn(controller);
    ctx->gpr[3] = controller;
    MKW_GUEST_FUNC(8051FFD0)(ctx); // GCNController::__ct
    gcn.Channel().Set(4u + static_cast<uint32_t>(slot));
    ctx->gpr[3] = holder;
    MKW_GUEST_FUNC(805220BC)(ctx); // RealControllerHolder::__ct
    ctx->gpr[3] = holder;
    ctx->gpr[4] = controller;
    ctx->gpr[5] = 0;
    MKW_GUEST_FUNC(80521554)(ctx); // RealControllerHolder::SetController
    // As Input::Manager::InitControllerHolders does for its own holders: +0xC = the controller, and
    // the holder's controller parameters (+0xC8; stick handling for the controller type) filled in
    // with Input::ControllerParams::Fill (USA 0x8051DEF0). Without them the stick was read with
    // default parameters and the karts couldn't hold a straight line. Then PrepareForRace (USA
    // 0x8051D4BC) as for a race.
    // The parameters are looked up per controller channel in a 4-entry table, so they're filled in
    // with the controller reporting channel 0 (channel 4-7 read past the table: the karts oversteered,
    // stick 8/7, and pulled to one side).
    Memory::Write32(holder + 0xC, controller);
    gcn.Channel().Set(0);
    ctx->gpr[3] = holder + 200;
    ctx->gpr[4] = controller;
    MKW_GUEST_FUNC(80522364)(ctx); // Input::ControllerParams::Fill
    ctx->gpr[3] = holder;
    MKW_GUEST_FUNC(80521930)(ctx); // RealControllerHolder::PrepareForRace
    // The rumble parts (+0x20, +0x24; ControllerHolder::CreateRumbleController, USA 0x8051CA48), which
    // the game's own holders have: without them a Bob-omb's camera shake asking the pad to rumble
    // jumped to address 0.
    ctx->gpr[3] = holder;
    MKW_GUEST_FUNC(80520EBC)(ctx); // ControllerHolder::CreateRumbleController
    gcn.Channel().Set(4u + static_cast<uint32_t>(slot));
    *ctx = saved;
    EightViewPicksApplyDrift(ctx, holder, static_cast<uint32_t>(slot)); // the drift type player 5+slot picked
    // Simple controls for player 5+slot (their pick is in the holder: Automatic = Simple).
    if (SimpleControls::TestForcesSimple(kNativeLocals + static_cast<uint32_t>(slot))) {
        SetHolderDriftType(ctx, holder, mkw::input::RealControllerHolder::kDriftAutomatic); // (test: as the pick does)
    }
    const bool simple = TakeAutomatic(ctx, holder);
    // MKW_EIGHT_VIEW_PADS_CPU=1 (test): the kart keeps its AI holder, so the CPU drives it while the
    // racer still becomes a local player.
    // (F10's solo testing too: the CPU drives players 2-8.)
    // (Solo testing: all but the solo player's own kart, MKW_SOLO_PLAYER 5-8.)
    const bool s_cpu = EnvSwitches::Get("MKW_EIGHT_VIEW_PADS_CPU") != nullptr ||
                       (PAD_HLE_SoloTesting() && slot != PAD_HLE_SoloPlayer() - 5);
    if (!s_cpu) {
        mkw::RaceinfoPlayer(info).ControllerHolder().Set(holder);
    }
    ExtraPad& pad = g_extraPads[static_cast<size_t>(slot)];
    pad = {};
    pad.controller = controller;
    pad.holder = holder;
    pad.info = s_cpu ? 0 : info; // the CPU test mode leaves +0x48 to the AI
    pad.aiHolder = AiHolderFor(racer);
    pad.racer = racer;
    if (!s_cpu) {
        SimpleControls::SetPortRacer(kNativeLocals + static_cast<uint32_t>(slot), racer, simple, IsBike(racer));
    }
    if (flyover) {
        RT_LOGF("eight-view", "pads: racer %u has extra pad %d for the course flyover (player %d's pad in F10)%c",
                racer + 1, slot + 1, slot + 5, 10);
        return;
    }
    RT_LOGF("eight-view", "pads: racer %u (screen %u) driven by extra pad %d (player %d's pad in F10)%c", racer + 1,
            g_state.nativeScreens + static_cast<uint32_t>(slot) + 1, slot + 1, slot + 5, 10);
}
REGISTER_NATIVE_WRAPPER_AS(0x80533ED8, RaceinfoPlayer_ct_80533ed8, "RaceinfoPlayer_ct_80533ed8");

// The status copy GCNController::UpdateImpl asks for (manager, channel, destination).
extern "C" void InputManager_CopyStatus_80524628(CpuContext* ctx) {
    if (g_extraPadUpdating >= 0) {
        if (ctx->gpr[5] == mkw::input::GcnController(g_extraPadUpdatingController).Status().Address()) {
            // Same path as ports 1-4: Input::Manager::Update runs the game's PAD::Clamp (USA
            // 0x801AE73C, mode 2) on its 4 statuses after PADRead. Here it runs on a 4-status scratch
            // buffer below the guest stack holding this pad's status, then the result is copied over.
            const uint32_t dest = ctx->gpr[5];
            const uint32_t scratch = (ctx->gpr[1] - 0x100u) & ~0xFu;
            const int32_t err = PAD_HLE_WriteExtraStatus(static_cast<uint32_t>(g_extraPadUpdating), scratch);
            for (uint32_t k = 1; k < 4; ++k) {
                for (uint32_t b = 0; b < 12; b += 4) {
                    Memory::Write32(scratch + k * 12 + b, 0);
                }
                Memory::Write8(scratch + k * 12 + 10, 0xFF); // no controller
            }
            const CpuContext saved = *ctx;
            ctx->gpr[1] = scratch - 0x80u;
            ctx->gpr[3] = scratch;
            ctx->gpr[4] = 2;
            MKW_GUEST_FUNC(801AE7DC)(ctx); // PAD::Clamp
            *ctx = saved;
            for (uint32_t b = 0; b < 12; b += 4) {
                Memory::Write32(dest + b, Memory::Read32(scratch + b));
            }
            // The copy's result as the game's own (Input::Manager::CopyPADStatus, USA 0x805201B4): 0 ok,
            // 2 no controller (PAD error -1; GCNController::UpdateImpl then clears its connected byte
            // +80), 1 any other error.
            g_extraPadErr = err;
            ctx->gpr[3] = err == 0 ? 0u : (err == -1 ? 2u : 1u);
            return;
        }
    }
    MKW_GUEST_NEXT(80524628)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80524628, InputManager_CopyStatus_80524628, "InputManager_CopyStatus_80524628");

// Test switch MKW_TEST_PAD_DROP=N[,P]: pad P (5-12, default 5) reads as plugged in until N seconds into the race (logic
// steps after GO), then as unplugged for 8 s (real time), to check the reconnect screen without
// unplugging a pad (and without one: a headless run may have none).
bool TestPadDropped(uint32_t pad);
uint32_t TestDropPad() { // the extra pad index (0 = pad 5)
    static const uint32_t s_pad = [] {
        const char* v = EnvSwitches::Get("MKW_TEST_PAD_DROP");
        const char* comma = v != nullptr ? std::strchr(v, ',') : nullptr;
        const uint32_t p = comma != nullptr ? static_cast<uint32_t>(std::strtoul(comma + 1, nullptr, 10)) : 5u;
        return p >= 5 && p < 5 + kExtraLocals ? p - 5 : 0u;
    }();
    return s_pad;
}
bool TestPadThere(uint32_t pad, bool there) {
    static const bool s_on = EnvSwitches::Get("MKW_TEST_PAD_DROP") != nullptr;
    return s_on && pad == TestDropPad() ? !TestPadDropped(pad) : there;
}

// Test switch MKW_TEST_PAD_START=N: pad 5 presses Start N seconds into the race (the pause menu as
// menu player 5).
bool TestPadStart(uint32_t pad) {
    static const uint32_t s_after = [] {
        const char* v = EnvSwitches::Get("MKW_TEST_PAD_START");
        return v != nullptr ? static_cast<uint32_t>(std::strtoul(v, nullptr, 10)) : 0u;
    }();
    bool& s_done = g_testSwitchSteps.padStartDone; // once per race (items.part.h)
    if (s_after == 0 || pad != 0 || s_done || g_countdownSteps < s_after * 60) {
        return false;
    }
    s_done = true;
    RT_LOGF("eight-view", "test: pad 5 presses Start (MKW_TEST_PAD_START)%c", 10);
    return true;
}

bool TestPadDropped(uint32_t pad) {
    static const uint32_t s_after = [] {
        const char* v = EnvSwitches::Get("MKW_TEST_PAD_DROP");
        return v != nullptr ? static_cast<uint32_t>(std::strtoul(v, nullptr, 10)) : 0u;
    }();
    static std::chrono::steady_clock::time_point s_since{};
    static bool s_started = false;
    if (s_after == 0 || pad != TestDropPad()) {
        return false;
    }
    if (!s_started) {
        if (g_countdownSteps < s_after * 60) {
            return false;
        }
        s_started = true;
        s_since = std::chrono::steady_clock::now();
        RT_LOGF("eight-view", "test: pad %u unplugged for 8 s (MKW_TEST_PAD_DROP)%c", pad + 5, 10);
    }
    return std::chrono::steady_clock::now() - s_since < std::chrono::seconds(8);
}


// Updates an extra controller and its holder for pad 5-8 (padIndex 0-3) the way the race loop below
// does, for controllers made outside races (players 5-8's select screens, eight_view_picks.cpp).
// Returns the PAD error of the status read (-1: no pad).
int32_t EightViewUpdateExtraController(CpuContext* ctx, uint32_t padIndex, uint32_t controller, uint32_t holder,
                                       uint32_t manager) {
    if (!IsGuestPointer(controller) || !IsGuestPointer(holder) || padIndex >= kExtraLocals) {
        return -1;
    }
    const CpuContext saved = *ctx;
    {
        // Reports channel 0 during the update; the real channel is back at the end of the block.
        const mkw::ScopedGuestWrite<uint32_t> channel0(mkw::input::GcnController(controller).Channel(), 0);
        g_extraPadUpdating = static_cast<int32_t>(padIndex);
        g_extraPadUpdatingController = controller;
        g_extraPadErr = -1;
        ctx->gpr[3] = controller;
        MKW_GUEST_FUNC(8051ED14)(ctx); // Input::Controller::Update
        g_extraPadUpdating = -1;
        g_extraPadUpdatingController = 0;
    }
    const int32_t err = g_extraPadErr;
    const uint32_t vtable = Memory::Read32(holder);
    const uint32_t update = IsGuestPointer(vtable) ? Memory::Read32(vtable + 0xC) : 0;
    if (IsGuestPointer(update)) {
        ctx->gpr[3] = holder;
        ctx->gpr[4] = mkw::input::Manager(manager).UpdateFlag().Get();
        ctx->gpr[12] = update;
        ctx->ctr = update;
        InvokeIndirectCpu(update, ctx);
    }
    *ctx = saved;
    return err;
}

void EightViewPicksAfterInputUpdate(CpuContext* ctx, uint32_t manager); // eight_view_picks.cpp
void EightViewReconnectGlyphTick(); // reconnect.part.h
// Input::Manager::Update(manager).
namespace {
// Extra pad i's controller update (Input::Controller::Update), as Input::Manager::Update does for its
// own: reporting channel 0 meanwhile, with the status copy answered with pad 5+i's (see
// InputManager_CopyStatus). Leaves g_extraPadErr = that pad's PAD error (-1: none there).
void UpdateExtraController(CpuContext* ctx, uint32_t i) {
    const ExtraPad& pad = g_extraPads[i];
    const mkw::ScopedGuestWrite<uint32_t> channel0(mkw::input::GcnController(pad.controller).Channel(), 0);
    g_extraPadUpdating = static_cast<int32_t>(i);
    g_extraPadUpdatingController = pad.controller;
    g_extraPadErr = -1;
    ctx->gpr[3] = pad.controller;
    MKW_GUEST_FUNC(8051ED14)(ctx); // Input::Controller::Update
    g_extraPadUpdating = -1;
    g_extraPadUpdatingController = 0;
}

// Then its holder's (vtable +0xC, with the manager's flag byte +0x4154).
void UpdateExtraHolder(CpuContext* ctx, uint32_t manager, uint32_t i) {
    const uint32_t holder = g_extraPads[i].holder;
    const uint32_t vtable = Memory::Read32(holder);
    const uint32_t update = IsGuestPointer(vtable) ? Memory::Read32(vtable + 0xC) : 0;
    if (IsGuestPointer(update)) {
        ctx->gpr[3] = holder;
        ctx->gpr[4] = mkw::input::Manager(manager).UpdateFlag().Get();
        ctx->gpr[12] = update;
        ctx->ctr = update;
        InvokeIndirectCpu(update, ctx);
    }
}

void UpdateExtraPadInput(CpuContext* ctx, uint32_t manager, uint32_t i) {
    UpdateExtraController(ctx, i);
    UpdateExtraHolder(ctx, manager, i);
}
} // namespace

bool RaceReplayPadThere(uint32_t racer, bool live); // race_determinism.cpp: a race file playing back decides

namespace {
void InputManagerUpdateBody(CpuContext* ctx) {
    const uint32_t manager = ctx->gpr[3];
    MKW_GUEST_NEXT(805238F0)(ctx);
    EightViewPads::Tick(); // players 5-8: present, A presses (eight_view_pads.h), before any user
    EightViewPicksAfterInputUpdate(ctx, manager); // players 5-8's select screens
    EightViewReconnectGlyphTick();
    if (!PadsForSpectators()) {
        return;
    }
    // Before 8-view is on, the only extra pads are the course flyover's (RaceinfoPlayer_ct): their
    // controllers and holders are updated, so A can skip the flyover, and nothing else (no driver
    // switching, no pause: the flyover has neither).
    const bool flyover = !g_state.active;
    if (flyover) {
        const CpuContext saved = *ctx;
        for (uint32_t i = 0; i < kExtraLocals; ++i) {
            const ExtraPad& pad = g_extraPads[i];
            if (IsGuestPointer(pad.controller) && IsGuestPointer(pad.holder)) {
                UpdateExtraPadInput(ctx, manager, i);
            }
        }
        *ctx = saved;
        return;
    }
    // Racers 5-8 are local players from the race build (MakeSpectatorsLocalAtBuild): the game itself
    // sets their kart flags, voice (CharacterActor::Link: +1786, +1773, +1785, finish lines) and kart
    // sounds (KartActor::Link: +179, +224). The after-the-build flip that patched those for CPU-built
    // racers is gone (docs/8-player/20-local-parity.md).
    if (g_extraPausePending > 0) {
        --g_extraPausePending;
    }
    const CpuContext saved = *ctx;
    for (uint32_t i = 0; i < kExtraLocals; ++i) {
        const ExtraPad& pad = g_extraPads[i];
        if (!IsGuestPointer(pad.controller) || !IsGuestPointer(pad.holder)) {
            continue;
        }
        UpdateExtraController(ctx, i);
        // No pad for this player from the start: the racer is a CPU, so a missing player can't leave
        // a kart on the grid and the race waiting for it forever. A pad that drops out mid-race pauses
        // the race instead, as in the base game (see UpdateExtraPadDriver).
        // Only "no controller" counts: other errors (not ready, transfer) are momentary.
        // The one "pad present" rule (eight_view_pads.h: gone after a few updates in a row without it).
        // A race file playing back decides instead (race_determinism.cpp: the recorded racers on a pad).
        UpdateExtraPadDriver(g_extraPads[i],
                             RaceReplayPadThere(g_extraPads[i].racer, TestPadThere(i, EightViewPads::Present(i))));
        // Start pauses the race, as on pads 1-4 (opened in the HUD's own update, see below).
        const bool start = mkw::input::GcnController(pad.controller).Status().Buttons().Has(
                               mkw::input::PadStatus::kButtonStart) ||
                           TestPadStart(i);
        if (start && !g_extraStartHeld[i]) {
            g_extraPausePending = 3;
            g_extraPausePad = static_cast<int32_t>(i);
        }
        g_extraStartHeld[i] = start;
        UpdateExtraHolder(ctx, manager, i);
    }
    *ctx = saved;
}
} // namespace

void RaceInputsAfterInputUpdate(uint32_t manager); // race_determinism.cpp: record / play back racers' inputs
extern "C" void InputManager_Update_805238f0(CpuContext* ctx) {
    const uint32_t manager = ctx->gpr[3];
    InputManagerUpdateBody(ctx);
    RaceInputsAfterInputUpdate(manager); // after every holder, players 5-8's included
}
REGISTER_NATIVE_WRAPPER_AS(0x805238F0, InputManager_Update_805238f0, "InputManager_Update_805238f0");


// Rumble for players 5-8 (docs/8-player/19-rumble.md). The game's own rumble code runs on their
// holders as on players 1-4's: ControllerHolder::RequestRumble picks the pattern, the holder's
// RumbleController (+0x20, +0x24) plays it in the holder update, and the controller's
// GCNController::ActivateRumble ends in PAD::ControlMotor with its channel 4-7, which pad.cpp sends to
// that player's pad. Nothing here changes a request.
//
// Guard: an earlier build reached address 0 from a Bob-omb's camera shake through these holders (cause
// never caught). So a request on an extra holder's rumble part only goes ahead when the holder is
// whole: its controller (+4) is the pad's GCNController and both rumble parts are there. Otherwise it
// is dropped and logged once, with the caller. Both request entries are covered
// (Input::RumbleController::Request(KRMEntry), USA 0x80521500, and Request(float), USA 0x80521600,
// which ControllerHolder::RequestRumble and RequestRumbleByDuration call directly).
namespace {
// The extra pad whose holder owns this RumbleController, or null.
const ExtraPad* ExtraRumbleOwner(uint32_t rumble) {
    for (const ExtraPad& pad : g_extraPads) {
        if (IsGuestPointer(pad.holder) &&
            (Memory::Read32(pad.holder + 0x20) == rumble || Memory::Read32(pad.holder + 0x24) == rumble)) {
            return &pad;
        }
    }
    return nullptr;
}

// True when the request may go ahead.
bool ExtraRumbleAllowed(CpuContext* ctx, const char* entry) {
    const ExtraPad* pad = ExtraRumbleOwner(ctx->gpr[3]);
    if (pad == nullptr) {
        return true; // not players 5-8's
    }
    const uint32_t controller = Memory::Read32(pad->holder + 4);
    const uint32_t vtable = IsGuestPointer(controller) ? Memory::Read32(controller) : 0;
    const bool whole = controller == pad->controller && IsGuestPointer(vtable) &&
                       IsGuestPointer(Memory::Read32(pad->holder + 0x20)) &&
                       IsGuestPointer(Memory::Read32(pad->holder + 0x24));
    if (!whole) {
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            RT_LOGF("eight-view",
                    "rumble: dropped a %s request for racer %u (holder %08X, controller +4 %08X, expected %08X, "
                    "vtable %08X, parts %08X/%08X, LR %08X)%c",
                    entry, pad->racer + 1, pad->holder, controller, pad->controller, vtable,
                    Memory::Read32(pad->holder + 0x20), Memory::Read32(pad->holder + 0x24),
                    static_cast<uint32_t>(ctx->lr), 10);
        }
        return false;
    }
    return true;
}
} // namespace
extern "C" void RumbleController_RequestEntry_80525974(CpuContext* ctx) {
    if (!ExtraRumbleAllowed(ctx, "pattern")) {
        ctx->gpr[3] = 0; // no rumble started (RequestRumble then leaves the holder's pattern as it was)
        return;
    }
    MKW_GUEST_NEXT(80525974)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80525974, RumbleController_RequestEntry_80525974, "RumbleController_RequestEntry_80525974");
extern "C" void RumbleController_Request_80525a74(CpuContext* ctx) {
    if (!ExtraRumbleAllowed(ctx, "strength")) {
        ctx->gpr[3] = 0;
        return;
    }
    MKW_GUEST_NEXT(80525A74)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80525A74, RumbleController_Request_80525a74, "RumbleController_Request_80525a74");
