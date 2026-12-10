// Part of eight_view_mode.cpp: item warning sounds, stereo placement of 2D sounds.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// ---- Item warning sounds for 8 screens --------------------------------------------------------
// Audio::ItemWarningMgr (the "item incoming" warning) keeps one 12-byte ItemWarning per screen, a
// fixed array of four at +0x14 (each: +0 u8 screen, -1 when unused; +8 nw4r SoundHandle). Its Init
// takes the race's screen count and sets up one warning per screen, and GetItemWarning(screen) has
// no bound, so with 8 screens warnings 4-7 lived past the end of the 68-byte object: their sound
// handles were attached to sounds from inside whatever the heap put next, and those sounds later
// read and cleared "their" handle there (memory corruption; seen as bad pointers in SeqSound).
//
// So while CreateInstance runs its allocation grows to eight warnings, the four extra ones are
// constructed like the game's (ItemWarning::ItemWarning: screen -1, no sound), and the manager's
// destructor, which destroys four, first destroys the extra four (detaching their sounds).
namespace {
constexpr uint32_t kItemWarnings = 0x14;
constexpr uint32_t kItemWarningSize = 12;
constexpr uint32_t kItemWarningMgrSize = 68; // what CreateInstance allocates: 4 warnings
// One warning per screen: 8 in the 6- and 8-screen races (as before), 12 with 12 screens (screens 9-12's
// stay unused: no player audio there yet, docs/8-player/66 section 7).
uint32_t ItemWarningScreens() { return std::max(g_state.screens, kBankedScreens); }
uint32_t ItemWarningMgrSize8() { return kItemWarnings + ItemWarningScreens() * kItemWarningSize; }
bool g_growItemWarningMgr = false;
uint32_t g_itemWarningCount = 0; // warnings the grown instance has
uint32_t g_itemWarningMgr8 = 0; // the instance that has eight warnings

// Blocks operator new grew during one CreateInstance. While a manager's CreateInstance runs, EVERY
// allocation of the manager's size is grown, not only the first: an earlier allocation of the same
// size in the same call must not leave the manager's own block small, or the game writes its screens
// 5-8 entries past it (over the next heap block). Afterwards the manager is checked against this list.
struct GrownBlocks {
    std::array<uint32_t, 8> blocks{};
    uint32_t count = 0;
    void Add(uint32_t block) {
        if (count < blocks.size()) {
            blocks[count++] = block;
        }
    }
    bool Has(uint32_t block) const {
        return block != 0 && std::find(blocks.begin(), blocks.begin() + count, block) != blocks.begin() + count;
    }
};
GrownBlocks g_itemWarningGrown;
} // namespace

// operator new: only changes the ItemWarningMgr allocation, while CreateInstance runs.
bool GrowPowMgrAllocation(CpuContext* ctx); // with the POW code below
void PowMgrAllocated(uint32_t mgr);         // with the POW code below
bool GrowGessoMgrAllocation(CpuContext* ctx); // with the Blooper code below
void GessoMgrAllocated(uint32_t mgr);
bool EightViewAudioGrowAllocation(CpuContext* ctx); // eight_view_audio.cpp
void EightViewAudioAllocated(uint32_t block);       // eight_view_audio.cpp
bool GrowPerScreenObjAllocation(CpuContext* ctx);   // screens.part.h (B35, Moonview's per-screen object)
void PerScreenObjAllocated(uint32_t obj);           // screens.part.h

extern "C" void OperatorNew_80229dcc(CpuContext* ctx) {
    const bool warning = g_growItemWarningMgr && ctx->gpr[3] == kItemWarningMgrSize;
    if (warning) {
        ctx->gpr[3] = ItemWarningMgrSize8();
    }
    const bool pow = GrowPowMgrAllocation(ctx);
    const bool gesso = GrowGessoMgrAllocation(ctx);
    const bool audio = EightViewAudioGrowAllocation(ctx); // race audio managers for 8 screens
    const bool perScreen = GrowPerScreenObjAllocation(ctx);
    MKW_GUEST_NEXT(80229DCC)(ctx);
    if (perScreen) {
        PerScreenObjAllocated(ctx->gpr[3]);
    }
    if (warning) {
        g_itemWarningGrown.Add(ctx->gpr[3]);
    }
    if (audio) {
        EightViewAudioAllocated(ctx->gpr[3]);
    }
    if (pow) {
        PowMgrAllocated(ctx->gpr[3]);
    }
    if (gesso) {
        GessoMgrAllocated(ctx->gpr[3]);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80229DCC, OperatorNew_80229dcc, "OperatorNew_80229dcc");

// Audio::ItemWarningMgr::CreateInstance (USA 0x80714148): returns the instance, made on first call.
extern "C" void ItemWarningMgr_CreateInstance_806f7ee8(CpuContext* ctx) {
    const bool grow = g_state.active && g_state.screens > kNativeLocals;
    g_itemWarningGrown = {};
    {
        const mkw::ScopedValue<bool> growing(g_growItemWarningMgr, grow); // off again even if the call throws
        MKW_GUEST_NEXT(806F7EE8)(ctx);
    }
    const uint32_t mgr = ctx->gpr[3];
    // Grown only if the returned instance is one of the blocks grown during this call. An instance
    // made earlier (it is made on first call) keeps its 4 warnings: Init's count then stays at 4.
    const bool grown = grow && g_itemWarningGrown.Has(mgr);
    if (grow && !grown && IsGuestPointer(mgr) && mgr != g_itemWarningMgr8) {
        RT_LOGF("eight-view", "item warnings: ERROR: the manager at %08X has room for 4 screens only; players 5-8 "
                "get no item warning%c", mgr, 10);
    }
    if (!grown || !IsGuestPointer(mgr)) {
        return;
    }
    g_itemWarningCount = ItemWarningScreens();
    for (uint32_t i = kNativeLocals; i < g_itemWarningCount; ++i) {
        const uint32_t warning = mgr + kItemWarnings + i * kItemWarningSize;
        Memory::Write8(warning, 0xFF);
        Memory::Write32(warning + 8, 0);
    }
    g_itemWarningMgr8 = mgr;
    RT_LOGF("eight-view", "item warnings: room for %u screens%c", g_itemWarningCount, 10);
}
REGISTER_NATIVE_WRAPPER_AS(0x806F7EE8, ItemWarningMgr_CreateInstance_806f7ee8,
                           "ItemWarningMgr_CreateInstance_806f7ee8");

// Audio::ItemWarningMgr::Init(mgr, count) (USA 0x807143E8): sets up warnings 0..count-1 (+16 = count),
// each with its screen and hudPlayerIds[screen]'s kart. The count is race audio's screen count, kept at
// 4 (Audio::RaceMgr +76), so warnings 4-7 stayed at screen -1 and players 5-8 never heard an item
// coming. The grown manager is set up for every player screen: up to the last screen with player audio
// (race table), so a TV screen (always last) gets no warning for its CPU (doc 38 X1, doc 24 gap 8).
extern "C" void ItemWarningMgr_Init_806f8188(CpuContext* ctx) {
    if (g_state.active && g_state.assigned && ctx->gpr[3] != 0 && ctx->gpr[3] == g_itemWarningMgr8) {
        uint32_t count = 0;
        for (uint32_t s = 0; s < g_state.screens && s < kMaxScreens; ++s) {
            if (RaceTableLive().Has(s, kEvPlayerAudio)) {
                count = s + 1;
            }
        }
        if (ctx->gpr[4] < count) {
            ctx->gpr[4] = count;
            RT_LOGF("eight-view", "item warnings: set up for %u screens (of %u)%c", count, g_state.screens, 10);
        }
    }
    MKW_GUEST_NEXT(806F8188)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806F8188, ItemWarningMgr_Init_806f8188, "ItemWarningMgr_Init_806f8188");

// Audio::ItemWarningMgr::~ItemWarningMgr(mgr, flags) (USA 0x8071430C).
extern "C" void ItemWarningMgr_dt_806f80ac(CpuContext* ctx) {
    const uint32_t mgr = ctx->gpr[3];
    if (mgr != 0 && mgr == g_itemWarningMgr8) {
        g_itemWarningMgr8 = 0;
        const SavedRegs regs = SaveRegisters(ctx);
        for (uint32_t i = kNativeLocals; i < g_itemWarningCount; ++i) {
            ctx->gpr[3] = mgr + kItemWarnings + i * kItemWarningSize;
            ctx->gpr[4] = 0; // destroy only, no delete
            MKW_GUEST_FUNC(806F7F70)(ctx); // ItemWarning::~ItemWarning (detaches its sound)
        }
        RestoreRegisters(ctx, regs);
    }
    MKW_GUEST_NEXT(806F80AC)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806F80AC, ItemWarningMgr_dt_806f80ac, "ItemWarningMgr_dt_806f80ac");



// ---- Stereo placement of per-player 2D sounds --------------------------------------------------
// Audio::RSARPlayer::PlaySound(player, soundId, screen) (USA 0x8070CED8) plays the non-3D sounds a
// player hears on their own screen (ids 116, 218, 227-230). With 2-4 audio screens it pans them by
// screen for the 2x2 layout: screens 0 and 2 to one side, 1 and 3 to the other (BasicSound::SetPan,
// float at sound +0xA8; the sound is the one in the RSAR player's handle at +0xC). In the 4x2 grid
// screen 1 is in the left half and screen 2 in the right, and screens 4-7 got no pan at all. After
// the call the pan is set by the screen's column instead, graded so each column has its own place:
// columns 1 and 4 fully left and right (the values the game itself used for screens 0 and 1),
// columns 2 and 3 40% of the way.
namespace {
const uint32_t kRsarPlayer = MKW_GADDR(809C2820); // Audio::RSARPlayer state; +0xC: SoundHandle
constexpr uint32_t kSoundPan = 0xA8;
float g_panLeft = -1.0f;  // learned from a screen 0 sound
float g_panRight = 1.0f;  // learned from a screen 1 sound

bool IsScreenPannedSound(uint32_t id) { return id == 116 || id == 218 || (id >= 227 && id <= 230); }
} // namespace

void EightViewMenuSoundPlayed(CpuContext* ctx, uint32_t soundId, int32_t player); // menu_texts.part.h: join notes
extern "C" void Audio_RSARPlayer_PlaySound_8071497c(CpuContext* ctx) {
    const uint32_t soundId = ctx->gpr[4];
    const uint32_t screen = ctx->gpr[5];
    MKW_GUEST_NEXT(8071497C)(ctx);
    EightViewMenuSoundPlayed(ctx, soundId, static_cast<int32_t>(screen)); // (the third argument is a player in the menus)
    if (!g_state.active || g_state.screens <= kNativeLocals || !IsScreenPannedSound(soundId) || screen >= g_state.screens) {
        return;
    }
    const uint32_t sound = Memory::Read32(kRsarPlayer + 0xC);
    if (!IsGuestPointer(sound)) {
        return;
    }
    const float pan = Memory::ReadFloat32(sound + kSoundPan);
    if (screen == 0 && pan != 0.0f) {
        g_panLeft = pan;
    } else if (screen == 1 && pan != 0.0f) {
        g_panRight = pan; // the game puts screen 1 on the right (2x2)
    }
    // Graded by column so each screen has its own place: the outer columns fully left and right,
    // the inner ones 40% of the way.
    constexpr float s_inner = 0.4f;
    // In 3x2: the outer columns fully left and right, the middle one centred.
    const int columnSide = ColumnSide(screen);
    const bool left = columnSide < 0;
    const float side = left ? g_panLeft : g_panRight;
    const bool outer = GridColumn(screen) == 0 || GridColumn(screen) == GridColumns() - 1;
    const float target = columnSide == 0 ? 0.0f : outer ? side : side * s_inner;
    Memory::WriteFloat32(sound + kSoundPan, target);
    static const bool s_log = EnvSwitches::Get("MKW_EIGHT_VIEW_AUDIOLOG") != nullptr;
    static uint32_t s_logged = 0;
    if (s_log && s_logged < 40) {
        ++s_logged;
        RT_LOGF("eight-view", "audio: 2D sound %u on screen %u: pan %.2f -> %.2f%c", soundId, screen + 1, pan,
                target, 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8071497C, Audio_RSARPlayer_PlaySound_8071497c, "Audio_RSARPlayer_PlaySound_8071497c");

