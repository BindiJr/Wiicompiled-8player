// Part of eight_view_mode.cpp: Lakitu for the spectator screens.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// ---- Lakitu for the spectator screens ----------------------------------------------------------
// Lakitu::Manager::CreatePlayers (USA 0x8071A050) loops over the race screens, and for screen i
// makes a Lakitu for the racer hudPlayerIds[i] only when its kart is local (in VS), loading its
// graphics for screen i (Player::LoadGraphics enables model screen bit 16 + i, which
// ModelDirector::UpdateVisibility checks, so a Lakitu only shows on its own screen). The manager is
// a 40-byte object with room for four (players at +0x14, count at +0x24), and its disposer always
// destroys the global instance, so a second real manager cannot be made safely.
//
// Instead the spectated racers' Lakitus live in a bare 40-byte holder: after the game's Init,
// CreatePlayers runs on it with only the spectated karts marked local and each new Lakitu is
// initialised, and the manager calls that just loop over the players (Update, StartCountdownAnm,
// ToggleVisible) run on it too. The holder's
// Lakitus are destroyed through their own virtual destructor just before the real manager's.
namespace {
const uint32_t kKartObjectManager = MKW_GADDR(809C18F8); // KartObjectManager*: +0x20 KartObject*[]
constexpr uint32_t kLakituPlayers = 0x14;
constexpr uint32_t kLakituCount = 0x24;
constexpr uint32_t kLakituManagerSize = 0x28;
constexpr uint32_t kKartLocalFlag = 0x2; // KartObject -> +0 -> +4 -> u32 flags at +0x14
// Lakitu::Player keeps its ModelDirectors (Lakitu, signal board, ...) at +0x4..+0x24, as set up by
// Player::LoadGraphics; +0x28 is its shadow, drawn by ShadowModelsMgr.
constexpr uint32_t kLakituModels = 0x4;
constexpr uint32_t kLakituModelSlots = 9;
constexpr uint32_t kLakituShadow = 0x28; // ModelDirector* of its shadow
constexpr uint32_t kLakituScreen = 0x5D;     // u8, screen it is drawn on

uint32_t g_lakituManager = 0; // the game's manager the holder is attached to
uint32_t g_lakituHolder = 0;

// MEM1 or MEM2: the same check as the rest of the file (a kart or Lakitu in MEM2 was skipped).
bool IsRamPointer(uint32_t p) { return IsGuestPointer(p); }

uint32_t KartFlagsAddress(uint32_t playerId) {
    const uint32_t manager = Memory::Read32(kKartObjectManager);
    if (!IsRamPointer(manager)) {
        return 0;
    }
    const uint32_t karts = Memory::Read32(manager + 0x20);
    const uint32_t kart = IsRamPointer(karts) ? Memory::Read32(karts + playerId * 4) : 0;
    const uint32_t link = IsRamPointer(kart) ? Memory::Read32(kart) : 0;
    const uint32_t settings = IsRamPointer(link) ? Memory::Read32(link + 4) : 0;
    return IsRamPointer(settings) ? settings + 0x14 : 0;
}

struct SavedRegs {
    std::array<uint32_t, 32> gpr;
    uint32_t lr;
    uint32_t cr;
};

SavedRegs SaveRegisters(const CpuContext* ctx) {
    SavedRegs s;
    std::memcpy(s.gpr.data(), ctx->gpr, sizeof(uint32_t) * 32);
    s.lr = ctx->lr;
    s.cr = ctx->cr;
    return s;
}

void RestoreRegisters(CpuContext* ctx, const SavedRegs& s) {
    std::memcpy(ctx->gpr, s.gpr.data(), sizeof(uint32_t) * 32);
    ctx->lr = s.lr;
    ctx->cr = s.cr;
}

void CreateSpectatorLakitus(CpuContext* ctx, uint32_t manager) {
    const uint32_t scenario = RaceScenario();
    if (!HudForSpectators() || !g_state.assigned || scenario == 0) {
        RT_LOGF("eight-view", "Lakitu: spectator screens not ready (assigned %d); none made for them\n",
                g_state.assigned ? 1 : 0);
        return;
    }
    // Which karts count as local while CreatePlayers runs: the spectated racers on screens 4-7 only.
    // The holder has room for four Lakitus; a spectator on screen 3 (3 local players) gets its Lakitu
    // from the game's own manager instead (see LakituManager_Init).
    std::vector<std::pair<uint32_t, uint32_t>> savedFlags;
    for (uint32_t screen = 0; screen < g_state.screens; ++screen) {
        const uint32_t playerId = Memory::Read8(scenario + kHudPlayerIds + screen);
        const uint32_t address = playerId < kPlayerCount ? KartFlagsAddress(playerId) : 0;
        if (address == 0) {
            continue;
        }
        const uint32_t flags = Memory::Read32(address);
        savedFlags.emplace_back(address, flags);
        // A TV screen gets no Lakitu (as the 3-player race's 4th screen: its racer is a CPU).
        const bool local = screen >= 4 && !IsTvScreen(screen);
        Memory::Write32(address, local ? (flags | kKartLocalFlag) : (flags & ~kKartLocalFlag));
    }

    const SavedRegs regs = SaveRegisters(ctx);
    ctx->gpr[3] = kLakituManagerSize;
    MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
    const uint32_t holder = ctx->gpr[3];
    if (IsRamPointer(holder)) {
        for (uint32_t off = 0; off < kLakituManagerSize; off += 4) {
            Memory::Write32(holder + off, Memory::Read32(manager + off));
        }
        for (uint32_t off = kLakituPlayers; off <= kLakituCount; off += 4) {
            Memory::Write32(holder + off, 0);
        }
        ctx->gpr[3] = holder;
        MKW_GUEST_NEXT(8071E480)(ctx); // CreatePlayers
    }
    RestoreRegisters(ctx, regs);
    for (const auto& [address, flags] : savedFlags) {
        Memory::Write32(address, flags);
    }
    if (!IsRamPointer(holder)) {
        RT_LOGF("eight-view", "Lakitu: could not allocate the spectator holder\n");
        return;
    }
    g_lakituManager = manager;
    g_lakituHolder = holder;
    RT_LOGF("eight-view", "Lakitu: %u made for the spectator screens (game made %u)\n",
            Memory::Read32(holder + kLakituCount), Memory::Read32(manager + kLakituCount));
}

// Runs fn with the karts of the spectated racers on screens [first, last) flagged local (Lakitu
// checks its kart's flag). The holder's calls use screens 4-7. The game's manager's calls use the
// spectator screens below 4 (only screen 3, with 3 local players; none otherwise), whose Lakitu the
// game's manager holds.
template <typename Fn>
void WithSpectatorKartsLocal(uint32_t first, uint32_t last, Fn&& fn) {
    const uint32_t scenario = RaceScenario();
    std::array<std::pair<uint32_t, uint32_t>, 8> saved{};
    uint32_t n = 0;
    for (uint32_t screen = std::max(first, g_state.nativeScreens);
         g_state.active && g_state.assigned && scenario != 0 && screen < std::min(last, g_state.screens) &&
         n < saved.size();
         ++screen) {
        const uint32_t playerId = Memory::Read8(scenario + kHudPlayerIds + screen);
        const uint32_t address = playerId < kPlayerCount && !IsTvScreen(screen) ? KartFlagsAddress(playerId) : 0;
        if (address != 0) {
            const uint32_t flags = Memory::Read32(address);
            saved[n++] = {address, flags};
            Memory::Write32(address, flags | kKartLocalFlag);
        }
    }
    fn();
    for (uint32_t i = 0; i < n; ++i) {
        Memory::Write32(saved[i].first, saved[i].second);
    }
}

// Runs a manager call, then the same call with the same arguments on the holder.
void AlsoOnHolder(CpuContext* ctx, void (*next)(CpuContext*)) {
    const uint32_t manager = ctx->gpr[3];
    const SavedRegs before = SaveRegisters(ctx);
    WithSpectatorKartsLocal(0, 4, [&] { next(ctx); });
    if (g_lakituHolder == 0 || manager != g_lakituManager) {
        return;
    }
    const SavedRegs after = SaveRegisters(ctx);
    RestoreRegisters(ctx, before);
    ctx->gpr[3] = g_lakituHolder;
    WithSpectatorKartsLocal(4, 8, [&] { next(ctx); });
    RestoreRegisters(ctx, after);
}
} // namespace

// Lakitu::Manager::Init: CreatePlayers, then each Lakitu's Init (vtable +0xC). The spectator
// Lakitus are made here, right after the game's own (Init's direct call to CreatePlayers is
// bound to the translated function, so a CreatePlayers hook would not see it).
extern "C" void LakituManager_Init_8071e638(CpuContext* ctx) {
    const uint32_t manager = ctx->gpr[3];
    // A spectator on screen 3 (3 local players) has a slot of its own in the game's manager (room for
    // four), so the game makes its Lakitu there: its kart counts as local for the call.
    WithSpectatorKartsLocal(0, 4, [&] { MKW_GUEST_NEXT(8071E638)(ctx); });
    g_lakituManager = 0;
    g_lakituHolder = 0;
    g_spectatorLakituModels.clear();
    g_spectatorLakituShadows.clear();
    if (!g_state.active) {
        return;
    }
    CreateSpectatorLakitus(ctx, manager);
    if (g_lakituHolder == 0) {
        return;
    }
    const SavedRegs regs = SaveRegisters(ctx);
    const uint32_t count = std::min(Memory::Read32(g_lakituHolder + kLakituCount), 4u);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t player = Memory::Read32(g_lakituHolder + kLakituPlayers + i * 4);
        const uint32_t vtable = IsRamPointer(player) ? Memory::Read32(player) : 0;
        if (!IsRamPointer(vtable)) {
            continue;
        }
        ctx->gpr[3] = player;
        InvokeIndirectCpu(Memory::Read32(vtable + 0xC), ctx);
        const uint32_t screen = Memory::Read8(player + kLakituScreen);
        for (uint32_t m = 0; screen >= 4 && screen < 8 && m < kLakituModelSlots; ++m) {
            const uint32_t md = Memory::Read32(player + kLakituModels + m * 4);
            if (IsRamPointer(md)) {
                g_spectatorLakituModels.emplace_back(md, screen);
            }
        }
        const uint32_t shadow = Memory::Read32(player + kLakituShadow);
        if (screen >= 4 && screen < 8 && IsRamPointer(shadow)) {
            g_spectatorLakituShadows.emplace_back(shadow, screen);
        }
    }
    g_spectatorLakituVisible.fill(true);
    RestoreRegisters(ctx, regs);
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E638, LakituManager_Init_8071e638, "LakituManager_Init_8071e638");

extern "C" void LakituManager_Update_8071e6c0(CpuContext* ctx) {
    AlsoOnHolder(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8071E6C0)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E6C0, LakituManager_Update_8071e6c0, "LakituManager_Update_8071e6c0");

// ToggleVisible(manager, playerId, visible): the race cameras show or hide each camera target's
// Lakitu. For the spectator Lakitus the screen bit it toggles collides with other flags, so the
// wanted state is remembered here and applied in ModelDirector::UpdateVisibility.
extern "C" void LakituManager_ToggleVisible_8071e7ac(CpuContext* ctx) {
    const uint32_t playerId = ctx->gpr[4];
    const bool visible = (ctx->gpr[5] & 0xFF) != 0;
    const uint32_t scenario = RaceScenario();
    for (uint32_t screen = g_state.nativeScreens; g_lakituHolder != 0 && scenario != 0 && screen < g_state.screens;
         ++screen) {
        if (Memory::Read8(scenario + kHudPlayerIds + screen) == playerId && screen - 4 < 4) {
            g_spectatorLakituVisible[screen - 4] = visible;
        }
    }
    AlsoOnHolder(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8071E7AC)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E7AC, LakituManager_ToggleVisible_8071e7ac, "LakituManager_ToggleVisible_8071e7ac");

extern "C" void LakituManager_StartCountdownAnm_8071e8a4(CpuContext* ctx) {
    AlsoOnHolder(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8071E8A4)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E8A4, LakituManager_StartCountdownAnm_8071e8a4,
                           "LakituManager_StartCountdownAnm_8071e8a4");

// The TV's race event log (docs/8-player/23): what happened, to whom, when; defined with the TV director.
enum TvEventType : uint32_t { kTvPass = 1, kTvLeadChange, kTvBlueShell, kTvBlueShellHit, kTvFall, kTvComeback, kTvDuel, kTvItem };
void EightViewTvEvent(uint32_t type, int32_t a, int32_t b);
// The game's GX copy functions as the runtime runs them (gx_copy.cpp: GX worker ordering included).
extern "C" void GX__SetTexCopySrc_8016f478(uint32_t l, uint32_t t, uint32_t w, uint32_t h);
extern "C" void GX__SetTexCopyDst_8016f4dc(uint32_t w, uint32_t h, uint32_t f, uint32_t m);
extern "C" void GX__CopyTex_8016fd74(uint32_t da, uint32_t c);
uint32_t EightViewDynamicMessage(uint32_t slot, uint32_t styleMessage, const char* text); // eight_view_menu.cpp

// Lakitu::Manager::DoEnableRespawnAction(manager, playerId): Kart::Movement::DoRespawn asks the
// manager to send the Lakitu of the respawning racer. The game's manager only holds the local racers'
// Lakitus, so for a spectated CPU it is the holder that has one.
extern "C" void LakituManager_DoEnableRespawnAction_8071e734(CpuContext* ctx) {
    const uint32_t playerId = ctx->gpr[4];
    EightViewTvEvent(kTvFall, static_cast<int32_t>(playerId), -1);
    AlsoOnHolder(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8071E734)(c); });
    static const bool s_log = std::getenv("MKW_EIGHT_VIEW_LAKITULOG") != nullptr;
    if (!s_log || g_lakituHolder == 0) {
        return;
    }
    // The respawn action flag is a byte at +5 of the object at Player +0x1FC.
    const uint32_t count = std::min(Memory::Read32(g_lakituHolder + kLakituCount), 4u);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t player = Memory::Read32(g_lakituHolder + kLakituPlayers + i * 4);
        const uint32_t action = IsRamPointer(player) ? Memory::Read32(player + 0x1FC) : 0;
        if (IsRamPointer(action) && Memory::Read8(action + 5) != 0) {
            RT_LOGF("eight-view", "Lakitu: spectator Lakitu %u (screen %u) sent for racer %u%c", i,
                    Memory::Read8(player + kLakituScreen), playerId, 10);
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E734, LakituManager_DoEnableRespawnAction_8071e734,
                           "LakituManager_DoEnableRespawnAction_8071e734");

// Lakitu::Manager::SetSignal (unnamed, USA 0x8071A4DC; r4 = lamp step): the race start code lights
// the start lamps on every Lakitu's signal board through this, playing animation r4 of the board.
extern "C" void LakituManager_SetSignal_8071e90c(CpuContext* ctx) {
    AlsoOnHolder(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8071E90C)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E90C, LakituManager_SetSignal_8071e90c, "LakituManager_SetSignal_8071e90c");

// Lakitu::Manager::__dt: destroy the holder's Lakitus (virtual dtor at vtable +8, delete = 1) first.
extern "C" void LakituManager_Destroy_8071e390(CpuContext* ctx) {
    const uint32_t manager = ctx->gpr[3];
    if (g_lakituHolder != 0 && manager == g_lakituManager) {
        const uint32_t holder = g_lakituHolder;
        g_lakituHolder = 0;
        g_lakituManager = 0;
        const SavedRegs regs = SaveRegisters(ctx);
        const uint32_t count = std::min(Memory::Read32(holder + kLakituCount), 4u);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t player = Memory::Read32(holder + kLakituPlayers + i * 4);
            const uint32_t vtable = IsRamPointer(player) ? Memory::Read32(player) : 0;
            if (!IsRamPointer(vtable)) {
                continue;
            }
            ctx->gpr[3] = player;
            ctx->gpr[4] = 1;
            InvokeIndirectCpu(Memory::Read32(vtable + 8), ctx);
            Memory::Write32(holder + kLakituPlayers + i * 4, 0);
        }
        ctx->gpr[3] = holder;
        MKW_GUEST_FUNC(80229E14)(ctx); // operator delete
        RestoreRegisters(ctx, regs);
        g_spectatorLakituModels.clear();
        g_spectatorLakituShadows.clear();
        RT_LOGF("eight-view", "Lakitu: %u spectator Lakitus destroyed%c", count, 10);
    }
    MKW_GUEST_NEXT(8071E390)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E390, LakituManager_Destroy_8071e390, "LakituManager_Destroy_8071e390");
