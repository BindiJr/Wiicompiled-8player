// Part of eight_view_menu.cpp: players 5-8's 3D models.
// Included once from eight_view_menu.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_menu.cpp above the includes.

// ---- Players 5-8's 3D models: a second bank of model slots -----------------------------------------
// The menu's models live in MenuModelMgr (64 bytes, its pointer at USA 0x809BD378). The 24 character
// models are loaded once and shared; each player has a slot pointing at one (MenuDriverModelMgr, an
// inline array of 4 slots of 12 bytes at +16: character, shown, model), a block in the ModelRenderer
// page (an inline array of 4 of 12 bytes at +84) and a 256x256 texture (TextureHolder*, array at
// MenuModelMgr +36). RendererMenu::DrawModels draws model i (MenuModelMgr::Draw(mgr, i): every model
// off, then slot i's on) into the middle of the frame buffer for each i < +33 and copies it into
// texture i; each player's model control shows its texture. The inline arrays can't grow (live fields
// follow them), so players 5-8 get a second "bank" of those slots and blocks, kept here and swapped in
// while their model controls (slots 0-3 in bank 1) request and update, and while their models are
// drawn (indexes 4-7, with 4 more textures). Players 5-8 can't be Miis, so Mii state isn't banked.
namespace {
const uint32_t kMenuModelMgrPtr = MKW_GADDR(809C1988);
constexpr uint32_t kDriverSlots = 16;    // MenuDriverModelMgr: 4 slots x 12
constexpr uint32_t kRendererBlocks = 84; // ModelRenderer page: 4 blocks x 12
constexpr uint32_t kBankBytes = 48;
constexpr uint32_t kModelRendererPage = 127;
// Kart models (study_kart_drift.md section 2): MenuKartModelMgr (MenuModelMgr +24) has 4 inline records
// of 16 bytes at +8 (+0 its 12 MenuKartModels, +4 the selected one, +8 requested, +9 loaded, +10 hidden,
// +12 type); ArchiveMgr has 4 inline AllkartArchivesLoaders of 24 at +1452 (+4 own heap, +8 load-buffer
// heap, +12 state (4 loaded), +16 character, +20 type) for its kart holders 0-3 (28 bytes each at +8).
// Players 5-8's archives go into holders 4-7 (the race's racers 5-8, free in the menus), from heaps of
// their own made while the scene is set up (its heaps refuse allocations after that).
const uint32_t kArchiveMgrPtr = MKW_GADDR(809BD738);
constexpr uint32_t kKartRecords = 8, kKartRecordBytes = 64;
constexpr uint32_t kKartLoaders = 1452, kKartLoaderBytes = 96;
constexpr uint32_t kKartHolders = 8, kKartHolderSize = 28;
constexpr uint32_t kKartHeapSize = 0xE1000, kKartBufferHeapSize = 0xC8000; // as InitAllkartArchivesLoaders
constexpr uint32_t kKartHeapMargin = 0x100000; // left in the scene heap for whatever comes later

struct ModelBank {
    uint32_t mgr = 0;          // the menu's MenuModelMgr
    uint32_t textures = 0;     // a guest array of 8 TextureHolder*: the game's 4, then players 5-8's
    uint32_t gameTextures = 0; // the game's own array (+36)
    std::array<uint8_t, kBankBytes> driver{};
    std::array<uint8_t, kBankBytes> renderer{};
    bool rendererCopied = false;
    bool in = false;
    uint32_t inRenderer = 0; // the renderer page swapped while in
    // Players 5-8's karts: their 4 kart records and 4 archive loaders (bank 1), their heaps.
    bool karts = false;
    std::array<uint8_t, kKartRecordBytes> kart{};
    std::array<uint8_t, kKartLoaderBytes> loader{};
    std::array<uint32_t, kExtraLocals> kartHeap{};
    uint32_t kartBuffer = 0;
    std::array<int32_t, kExtraLocals> kartCharacter = FilledArray<int32_t, kExtraLocals>(-1); // in holder 4+i
    std::array<uint32_t, kExtraLocals> kartType{};
    bool loadingKarts = false; // bank 1's MenuKartModelMgr::Update: kart holder p is 4+p
    bool picksPut = false;     // players 5-8's earlier picks put in this bank (PutEarlierPicks)
};
static_assert(kMenuExtraLocals <= kNativeLocals, "a bank copies the game's 4 model slots");
// Bank 1: players 5-8; bank 2: players 9-12 in a 9-12 player game (their pictures on the cup and course selects,
// after their pick round; doc 66 section 10 "(b)"). Code runs on the current bank (Bank()); BankScope picks one for
// a call. Every caller outside the course page is bank 1's (the default). Bank b's karts load in ArchiveMgr kart
// holders 4+4b .. 7+4b and draw as models 4+4b .. 7+4b with textures of their own.
std::array<ModelBank, kExtraBanks> g_banks;
uint32_t g_curBank = 0;
ModelBank& Bank() { return g_banks[g_curBank]; }
struct BankScope {
    uint32_t previous;
    explicit BankScope(uint32_t bank) : previous(g_curBank) { g_curBank = bank < kExtraBanks ? bank : 0u; }
    ~BankScope() { g_curBank = previous; }
    BankScope(const BankScope&) = delete;
    BankScope& operator=(const BankScope&) = delete;
};
uint32_t SelectModelBank(uint32_t bank) {
    const uint32_t previous = g_curBank;
    g_curBank = bank < kExtraBanks ? bank : 0u;
    return previous;
}
// The first extra player of the current bank (0 or 4: player 5 or 9) and how many it has.
uint32_t BankFirst() { return g_curBank * kNativeLocals; }
uint32_t BankPlayers() {
    if (g_curBank == 0) {
        return std::min<uint32_t>(ExtraPlayers(), kNativeLocals);
    }
    const uint32_t twelve = EightViewMenuTwelvePlayers();
    return twelve > kEightLocals ? std::min<uint32_t>(twelve - kEightLocals, kNativeLocals) : 0u;
}
bool LoadExtraKart(CpuContext* ctx, uint32_t i, uint32_t character); // Part 3: player 5+i's kart archive

uint32_t ModelRendererPage() {
    const uint32_t page = mkw::SectionMgr::Get().Section().Page(kModelRendererPage);
    return IsPage(page, kModelRendererPage) ? page : 0;
}
uint32_t DriverModels() { return Bank().mgr != 0 ? Memory::Read32(Bank().mgr + 20) : 0; }

template <std::size_t N>
void SwapBytes(uint32_t guest, std::array<uint8_t, N>& native) {
    for (uint32_t k = 0; k < N; ++k) {
        const uint8_t g = Memory::Read8(guest + k);
        Memory::Write8(guest + k, native[k]);
        native[k] = g;
    }
}
void SwapDriverSlots() {
    const uint32_t drivers = DriverModels();
    if (IsGuestPointer(drivers)) {
        SwapBytes(drivers + kDriverSlots, Bank().driver);
    }
}
bool BankReady() {
    return Bank().mgr != 0 && IsGuestPointer(Bank().textures) && Memory::Read32(kMenuModelMgrPtr) == Bank().mgr &&
           IsGuestPointer(DriverModels());
}

// Bank 1's kart records where players 1-4's are (and back): with the driver slots (EightViewMenuModelsB)
// and around each use while the bank is out (Draw, a reload, the end).
void SwapKartRecords() {
    const uint32_t karts = Bank().karts && Bank().mgr != 0 ? Memory::Read32(Bank().mgr + 24) : 0;
    if (IsGuestPointer(karts)) {
        SwapBytes(karts + kKartRecords, Bank().kart);
    }
}
// Bank 1's archive loaders where players 1-4's are: only around bank 1's MenuKartModelMgr::Update (the
// only reader of the loaders besides the game's own async loads for players 1-4, which never run inside
// that call).
void SwapKartLoaders() {
    const uint32_t archives = Memory::Read32(kArchiveMgrPtr);
    if (Bank().karts && IsGuestPointer(archives)) {
        SwapBytes(archives + kKartLoaders, Bank().loader);
    }
}
void PutBE32(uint8_t* at, uint32_t v) {
    at[0] = static_cast<uint8_t>(v >> 24);
    at[1] = static_cast<uint8_t>(v >> 16);
    at[2] = static_cast<uint8_t>(v >> 8);
    at[3] = static_cast<uint8_t>(v);
}
uint32_t GetBE32(const uint8_t* at) {
    return (uint32_t{at[0]} << 24) | (uint32_t{at[1]} << 16) | (uint32_t{at[2]} << 8) | at[3];
}

// ---- The figures' own sizes (doc 85 step 4) ----------------------------------------------------------
// Player p's (0-based) driver model in the menus: MenuDriverModelMgr slot p for players 1-4; players 5-12's slot
// in their bank (swapped out outside their update and draw).
uint32_t PlayerDriverModel(uint32_t p) {
    if (p < kNativeLocals) {
        const uint32_t mgr = Memory::Read32(kMenuModelMgrPtr);
        const uint32_t drivers = IsGuestPointer(mgr) ? Memory::Read32(mgr + 20) : 0;
        return IsGuestPointer(drivers) ? Memory::Read32(drivers + kDriverSlots + p * 12 + 8) : 0;
    }
    const uint32_t i = p - kNativeLocals, bank = i / kNativeLocals;
    return bank < kExtraBanks ? GetBE32(g_banks[bank].driver.data() + (i % kNativeLocals) * 12 + 8) : 0;
}
// The MDL0 a ModelDirector draws: a pointer to "MDL0" data within two levels of pointers from it.
uint32_t DirectorMdl0(uint32_t director) {
    const auto isMdl0 = [](uint32_t a) { return IsGuestPointer(a) && Memory::Read32(a) == 0x4D444C30u; };
    for (uint32_t a = 0; a < 0x60; a += 4) {
        const uint32_t q = Memory::Read32(director + a);
        if (!IsGuestPointer(q)) {
            continue;
        }
        if (isMdl0(q)) {
            return q;
        }
        for (uint32_t off = 0; off < 0x200; off += 4) {
            const uint32_t r = Memory::Read32(q + off);
            if (isMdl0(r)) {
                return r;
            }
            if (IsGuestPointer(r) && isMdl0(Memory::Read32(r))) {
                return Memory::Read32(r);
            }
        }
    }
    return 0;
}
// A standing driver's height in layout units at the game's own size on the character select, from its model's
// bounding box (MDL0 version 11: the info's min / max at +0x74 / +0x80; y up, feet at 0). Measured against captures:
// 0.6 layout units per model unit (Mario 144.4 -> 87, Peach 187.7 -> 114), a little more for the idle moves. 0 when
// the model isn't there yet or has no box (Koopa Troopa's is all zeros). Kept per model: the scan is two levels of
// pointers deep.
constexpr float kDriverUnitsPerModelUnit = 0.62f;
struct DriverHeightCache {
    std::array<uint32_t, 32> model{};
    std::array<float, 32> height{};
    uint32_t count = 0;
};
DriverHeightCache g_driverHeights;
float PlayerDriverHeight(uint32_t p) {
    const uint32_t driver = PlayerDriverModel(p);
    if (!IsGuestPointer(driver)) {
        return 0.0f;
    }
    const uint32_t director = Memory::Read32(driver + 4);
    if (!IsGuestPointer(director)) {
        return 0.0f;
    }
    DriverHeightCache& cache = g_driverHeights;
    for (uint32_t i = 0; i < cache.count; ++i) {
        if (cache.model[i] == director) {
            return cache.height[i];
        }
    }
    const uint32_t mdl = DirectorMdl0(director);
    float height = 0.0f;
    if (IsGuestPointer(mdl) && Memory::Read32(mdl + 8) == 11) {
        const float minY = Memory::ReadFloat32(mdl + 0x4C + 0x2C), maxY = Memory::ReadFloat32(mdl + 0x4C + 0x38);
        const float h = (maxY - std::min(minY, 0.0f)) * kDriverUnitsPerModelUnit;
        if (h > 40.0f && h < 220.0f) {
            height = h;
        }
    }
    if (IsGuestPointer(mdl) && cache.count < cache.model.size()) { // (no MDL0 yet: look again next time)
        cache.model[cache.count] = director;
        cache.height[cache.count] = height;
        ++cache.count;
        RT_LOGF("eight-view", "cards: driver model %08X: %.1f units tall%c", director, height, 10);
    }
    return height;
}
void ForgetDriverHeights() { g_driverHeights.count = 0; }
// (step 4 exploration) players 1-4's kart models' boxes on the vehicle select.
void LogKartBounds() {
    const uint32_t mgr = Memory::Read32(kMenuModelMgrPtr);
    const uint32_t karts = IsGuestPointer(mgr) ? Memory::Read32(mgr + 24) : 0;
    for (uint32_t p = 0; IsGuestPointer(karts) && p < kNativeLocals; ++p) {
        const uint32_t record = karts + kKartRecords + p * 16;
        const uint32_t models = Memory::Read32(record), selected = Memory::Read32(record + 4);
        for (uint32_t candidate : {selected, IsGuestPointer(selected) ? Memory::Read32(selected + 4) : 0u,
                                   IsGuestPointer(selected) ? Memory::Read32(selected) : 0u}) {
            const uint32_t mdl = IsGuestPointer(candidate) ? DirectorMdl0(candidate) : 0;
            if (IsGuestPointer(mdl)) {
                RT_LOGF("eight-view", "bounds: kart p%u models %08X selected %08X via %08X mdl %08X v%u min %.1f %.1f %.1f max %.1f %.1f %.1f%c",
                        p + 1, models, selected, candidate, mdl, Memory::Read32(mdl + 8), Memory::ReadFloat32(mdl + 0x74),
                        Memory::ReadFloat32(mdl + 0x78), Memory::ReadFloat32(mdl + 0x7C), Memory::ReadFloat32(mdl + 0x80),
                        Memory::ReadFloat32(mdl + 0x84), Memory::ReadFloat32(mdl + 0x88), 10);
            } else {
                RT_LOGF("eight-view", "bounds: kart p%u models %08X selected %08X via %08X: no MDL0%c", p + 1, models, selected, candidate, 10);
            }
        }
    }
}
uint32_t CallHeapVirtual(CpuContext* ctx, uint32_t heap, uint32_t offset, uint32_t arg) {
    const uint32_t fn = Memory::Read32(Memory::Read32(heap) + offset);
    if (!IsGuestPointer(fn)) {
        return 0;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = heap;
    ctx->gpr[4] = arg;
    ctx->gpr[12] = fn;
    ctx->ctr = fn;
    InvokeIndirectCpu(fn, ctx);
    const uint32_t r = ctx->gpr[3];
    *ctx = saved;
    return r;
}

// From MenuModelMgr::Init (the scene still being set up, so its MEM2 heap +3224 still gives memory, as
// for the game's own kart loaders just before; GameScene::FinalizeEnter locks it after): players 5-8's
// kart heaps (0xE1000 each, as ArchiveMgr::InitAllkartArchivesLoaders makes players 1-4's) and their own
// 0xC8000 load buffer (the game's +1552 is emptied by players 1-4's async loads, which may run while ours
// waits on the disc). Bank 1's kart records start as the fresh ones Init just made, its loaders as the
// game's with these heaps.
void InitExtraKarts(CpuContext* ctx, uint32_t mgr, uint32_t extras) {
    const uint32_t karts = Memory::Read32(mgr + 24);
    const uint32_t archives = Memory::Read32(kArchiveMgrPtr);
    if (!IsGuestPointer(karts) || !IsGuestPointer(archives) || extras == 0) {
        return;
    }
    const CpuContext saved = *ctx;
    MKW_GUEST_FUNC(8051BED0)(ctx); // GameScene::GetCurrent
    const uint32_t scene = ctx->gpr[3];
    *ctx = saved;
    const uint32_t parent = IsGuestPointer(scene) ? Memory::Read32(scene + 3224) : 0;
    if (!IsGuestPointer(parent) || (Memory::Read16(parent + 28) & 1u) != 0) {
        RT_LOGF("eight-view", "menu: no kart heaps for players 5-8 (scene heap %08x locked or missing)%c", parent, 10);
        return;
    }
    const uint32_t free = CallHeapVirtual(ctx, parent, 36, 4); // getAllocatableSize(4)
    const uint32_t needed = extras * kKartHeapSize + kKartBufferHeapSize;
    RT_LOGF("eight-view", "menu: scene MEM2 heap has %u KB free; players 5-8's karts need %u KB%c", free >> 10,
            needed >> 10, 10);
    if (free < needed + kKartHeapMargin) {
        return; // (players 5-8's pictures then show their driver standing)
    }
    const auto create = [&](uint32_t size) {
        ctx->gpr[3] = size;
        ctx->gpr[4] = parent;
        ctx->gpr[5] = 0;
        MKW_GUEST_FUNC(80226AC8)(ctx); // EGG::ExpHeap::Create(size, parent, 0)
        const uint32_t heap = ctx->gpr[3];
        *ctx = saved;
        return IsGuestPointer(heap) ? heap : 0u;
    };
    Bank().kartBuffer = create(kKartBufferHeapSize);
    bool ok = Bank().kartBuffer != 0;
    for (uint32_t i = 0; ok && i < extras && i < kExtraLocals; ++i) {
        Bank().kartHeap[i] = create(kKartHeapSize);
        ok = Bank().kartHeap[i] != 0;
    }
    if (!ok) {
        RT_LOGF("eight-view", "menu: players 5-8's kart heaps not made%c", 10);
        for (uint32_t heap : Bank().kartHeap) {
            if (heap != 0) {
                CallHeapVirtual(ctx, heap, 28, 0); // destroy
            }
        }
        if (Bank().kartBuffer != 0) {
            CallHeapVirtual(ctx, Bank().kartBuffer, 28, 0);
        }
        Bank().kartHeap = {};
        Bank().kartBuffer = 0;
        return;
    }
    for (uint32_t k = 0; k < kKartRecordBytes; ++k) {
        Bank().kart[k] = Memory::Read8(karts + kKartRecords + k);
    }
    for (uint32_t k = 0; k < kKartLoaderBytes; ++k) {
        Bank().loader[k] = Memory::Read8(archives + kKartLoaders + k); // (+0, the vtable, kept)
    }
    for (uint32_t i = 0; i < kNativeLocals; ++i) {
        uint8_t* l = Bank().loader.data() + i * 24;
        PutBE32(l + 4, Bank().kartHeap[i]);
        PutBE32(l + 8, Bank().kartHeap[i] != 0 ? Bank().kartBuffer : 0);
        PutBE32(l + 12, 0); // nothing loaded
        PutBE32(l + 16, 0xFFFFFFFFu);
        PutBE32(l + 20, 0);
    }
    Bank().karts = true;
    RT_LOGF("eight-view", "menu: kart heaps for players 5-%u%c", kNativeLocals + extras, 10);
}

// Bank 1's MenuKartModelMgr::Update, after the game's (MenuModelMgr::Update): Load builds a record's 12
// karts once its loader says loaded (holder 4+p through the GetKartArchiveFile hook), then each loaded
// record's karts update and its selected one shows. Its turntable counter (+80) moves once a frame.
void UpdateExtraKarts(CpuContext* ctx) {
    const uint32_t karts = Bank().karts ? Memory::Read32(Bank().mgr + 24) : 0;
    if (!IsGuestPointer(karts) || Bank().in) {
        return;
    }
    const uint16_t turn = Memory::Read16(karts + 80);
    EightViewMenuModelsB(true);
    if (!Bank().in || Bank().inRenderer == 0) {
        // (without the renderer page in, ModelRenderer::PrepareParams would mark players 1-4's blocks)
        static std::array<bool, kExtraBanks> s_logged{};
        if (!s_logged[g_curBank]) {
            s_logged[g_curBank] = true;
            RT_LOGF("eight-view", "menu: bank %u's karts wait for the model renderer page (in %d, page %08X)%c", g_curBank + 1,
                    Bank().in ? 1 : 0, ModelRendererPage(), 10);
        }
        EightViewMenuModelsB(false);
        return;
    }
    SwapKartLoaders();
    Bank().loadingKarts = true;
    const CpuContext saved = *ctx;
    ctx->gpr[3] = karts;
    MKW_GUEST_FUNC(8083300C)(ctx); // MenuKartModelMgr::Update
    *ctx = saved;
    Bank().loadingKarts = false;
    SwapKartLoaders();
    EightViewMenuModelsB(false);
    Memory::Write16(karts + 80, turn);
}

// With the scene's models (MenuModelMgr::DestroyInstance): players 5-8's karts out of the scene
// (MenuKartModelMgr::Reset, as the game does before reloading a player's), their archives unmounted from
// holders 4-7 (the race loads its racers 5-8 there), their heaps destroyed.
void FreeExtraKarts(CpuContext* ctx) {
    // Only kart holders 4-7 are let go of (the race loads racers 5-8's karts there). The kart models and
    // their heaps are the scene's (children of its MEM2 heap) and go with it; resetting the records
    // here (MenuKartModelMgr::Reset) touched models the menu's own teardown still walks.
    if (!Bank().karts) {
        return;
    }
    const uint32_t archives = Memory::Read32(kArchiveMgrPtr);
    const CpuContext saved = *ctx;
    for (uint32_t i = 0; i < kNativeLocals && IsGuestPointer(archives); ++i) {
        const uint32_t holder = archives + kKartHolders + kKartHolderSize * (kNativeLocals + BankFirst() + i);
        ctx->gpr[3] = holder;
        MKW_GUEST_FUNC(8052A800)(ctx); // ArchivesHolder::HasArchives
        const bool has = (ctx->gpr[3] & 0xFF) != 0;
        *ctx = saved;
        if (has) {
            ctx->gpr[3] = holder;
            MKW_GUEST_FUNC(8052AA88)(ctx); // ArchivesHolder::UnmountArchives
            *ctx = saved;
        }
    }
    Bank().karts = false;
    RT_LOGF("eight-view", "menu: players %u-%u's kart holders let go of%c", 5 + BankFirst(), 8 + BankFirst(), 10);
}

// Every menu scene makes a new MenuModelMgr, so a new bank 1 with empty driver slots and nothing in kart
// holders 4-7. Players 1-4's slots are filled from their picks by the game; players 5-8's were filled by
// the character and vehicle selects (SetModel, LoadExtraKart), which the menus after a race ("Next race":
// straight to the cup and course selects) don't have, so their pictures there stayed empty. Their picks
// from earlier go into the new bank the same way, once it has started: the driver slot (the game's
// MenuDriverModel::SetPlayerCharacter, what RequestDriverModel ends in) and the kart archive.
void PutEarlierPicks(CpuContext* ctx) {
    // Bank 2 (players 9-12) fills once their pick round has given them picks (it runs after players 1-8's pages).
    if (g_curBank > 0 && EightViewPicksPlayers() <= kEightLocals) {
        return;
    }
    Bank().picksPut = true;
    std::array<uint32_t, kExtraLocals> characters{};
    if (!EightViewPicksForRace(&characters, nullptr)) {
        return; // (none picked yet: the character select fills the slots)
    }
    const uint32_t drivers = DriverModels();
    for (uint32_t i = 0; i < BankPlayers(); ++i) {
        const uint32_t character = characters[BankFirst() + i];
        if (character >= kFirstMiiCharacter || !IsGuestPointer(drivers)) {
            continue;
        }
        if (GetBE32(Bank().driver.data() + i * 12) != character) {
            const CpuContext saved = *ctx;
            SwapDriverSlots(); // bank 1's slots in
            ctx->gpr[3] = drivers;
            ctx->gpr[4] = i;
            ctx->gpr[5] = character;
            MKW_GUEST_FUNC(80830D00)(ctx); // MenuDriverModel::SetPlayerCharacter
            *ctx = saved;
            SwapDriverSlots();
        }
        LoadExtraKart(ctx, i, character); // (nothing when this character's are already in)
        RT_LOGF("eight-view", "menu: player %u's earlier pick (character %u) in model bank %u%c", 5 + BankFirst() + i, character,
                g_curBank + 1, 10);
    }
}
} // namespace

// Players 5-8's bank in (their slots, renderer blocks and textures where players 1-4's are) or out.
void EightViewMenuModelsB(bool on) {
    if (on == Bank().in || (on && !BankReady())) {
        return;
    }
    if (on) {
        const uint32_t renderer = ModelRendererPage();
        if (renderer != 0 && !Bank().rendererCopied) {
            for (uint32_t k = 0; k < kBankBytes; ++k) {
                Bank().renderer[k] = Memory::Read8(renderer + kRendererBlocks + k);
            }
            Bank().rendererCopied = true;
        }
        Bank().inRenderer = Bank().rendererCopied ? renderer : 0;
        Memory::Write32(Bank().mgr + 36, Bank().textures + 16 * (g_curBank + 1)); // texture [slot] = this bank's players'
    } else {
        Memory::Write32(Bank().mgr + 36, Bank().gameTextures);
    }
    SwapDriverSlots();
    SwapKartRecords();
    if (Bank().inRenderer != 0) {
        SwapBytes(Bank().inRenderer + kRendererBlocks, Bank().renderer);
        if (on) {
            // Players 5-8's characters in their renderer blocks (+0 of each), whenever the blocks were
            // first copied (from players 1-4's, if the renderer page came later than their picks): later
            // pages' pictures (NoteModelControl) ask the block which character to show.
            for (uint32_t s = 0; s < BankPlayers() && BankFirst() + s < kExtraLocals; ++s) {
                const int32_t character = g_names.modelCharacter[BankFirst() + s];
                if (character >= 0) {
                    Memory::Write32(Bank().inRenderer + kRendererBlocks + s * 12, static_cast<uint32_t>(character));
                }
            }
        }
    }
    if (!on) {
        Bank().inRenderer = 0;
    }
    Bank().in = on;
}

// The model bank of one of the character or team select's extra model controls (players 9-12's: bank 2), else 0.
uint32_t TeamExtraModelBank(uint32_t control); // Part 4b
uint32_t ExtraModelBank(uint32_t control) {
    for (uint32_t i = 0; i < g_names.model.size(); ++i) {
        if (g_names.model[i] != 0 && g_names.model[i] == control) {
            return i / kNativeLocals;
        }
    }
    return TeamExtraModelBank(control);
}
bool IsTeamExtraModel(uint32_t control); // Part 4b: players 5-8's models on the team select
bool IsExtraModelControl(uint32_t control) {
    if (IsTeamExtraModel(control)) {
        return true;
    }
    for (uint32_t c : g_names.model) {
        if (c != 0 && c == control) {
            return true;
        }
    }
    return false;
}

// MenuModelMgr::Init(mgr, count, ...) (USA 0x805B3238): bank 1 starts as a copy of the game's slots,
// and 4 more textures are made the way Init makes its own (TextureHolder(256, 256, RGB5A3)).
extern "C" void MenuModelMgr_Init_8059e250(CpuContext* ctx) {
    const uint32_t mgr = ctx->gpr[3];
    MKW_GUEST_NEXT(8059E250)(ctx);
    g_banks = {};
    const uint32_t extras = ExtraPlayers();
    if (extras == 0 || !InFiveToEightMenus() || mgr != Memory::Read32(kMenuModelMgrPtr) ||
        Memory::Read8(mgr + 33) != kNativeLocals) {
        return;
    }
    const uint32_t drivers = Memory::Read32(mgr + 20);
    const uint32_t game = Memory::Read32(mgr + 36);
    if (!IsGuestPointer(drivers) || !IsGuestPointer(game)) {
        return;
    }
    // Bank 2 (players 9-12) too in a 9-12 player game: 4 more textures, models 8-11.
    const uint32_t banks = [] {
        const BankScope second(1);
        return BankPlayers() > 0 ? 2u : 1u;
    }();
    const CpuContext saved = *ctx;
    ctx->gpr[1] = ((ctx->gpr[1] - 0x100u) & ~0xFu) - 0x100u;
    ctx->gpr[3] = kMaxLocals * 4;
    MKW_GUEST_FUNC(80229DF0)(ctx); // new[]
    const uint32_t textures = ctx->gpr[3];
    bool ok = IsGuestPointer(textures);
    for (uint32_t i = 0; ok && i < kNativeLocals; ++i) {
        Memory::Write32(textures + i * 4, Memory::Read32(game + i * 4));
    }
    for (uint32_t i = 0; ok && i < kNativeLocals * banks; ++i) {
        ctx->gpr[3] = 40;
        MKW_GUEST_FUNC(80229DCC)(ctx); // new
        const uint32_t holder = ctx->gpr[3];
        if (!IsGuestPointer(holder)) {
            ok = false;
            break;
        }
        ctx->gpr[4] = 256;
        ctx->gpr[5] = 256;
        ctx->gpr[6] = 5;
        ctx->gpr[7] = 0;
        MKW_GUEST_FUNC(80563CE4)(ctx); // TextureHolder::__ct
        Memory::Write32(textures + (kNativeLocals + i) * 4, holder);
    }
    *ctx = saved;
    if (!ok) {
        RT_LOGF("eight-view", "menu: no textures for players 5-%u's models%c", kNativeLocals * (banks + 1), 10);
        return;
    }
    for (uint32_t b = 0; b < banks; ++b) {
        const BankScope bank(b);
        Bank().mgr = mgr;
        Bank().textures = textures;
        Bank().gameTextures = game;
        for (uint32_t k = 0; k < kBankBytes; ++k) {
            Bank().driver[k] = Memory::Read8(drivers + kDriverSlots + k);
        }
        RT_LOGF("eight-view", "menu: models for players %u-%u in model bank %u%c", 5 + BankFirst(), 4 + BankFirst() + BankPlayers(),
                b + 1, 10);
        InitExtraKarts(ctx, mgr, BankPlayers());
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8059E250, MenuModelMgr_Init_8059e250, "MenuModelMgr_Init_8059e250");

// MenuModelMgr::Update(mgr) (USA 0x805B3490): MenuDriverModel::Update turns every character model's
// animation off and then each slot's model on (vtable +20); players 5-8's models are turned on too
// (and Toadette's hair, as the game does for her), then bank 1's kart records update (UpdateExtraKarts).
void UpdateBankModels(CpuContext* ctx, uint32_t mgr);
extern "C" void MenuModelMgr_Update_8059e4a8(CpuContext* ctx) {
    const uint32_t mgr = ctx->gpr[3];
    MKW_GUEST_NEXT(8059E4A8)(ctx);
    for (uint32_t b = 0; b < kExtraBanks; ++b) {
        const BankScope bank(b);
        UpdateBankModels(ctx, mgr);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8059E4A8, MenuModelMgr_Update_8059e4a8, "MenuModelMgr_Update_8059e4a8");

// The current bank's part of MenuModelMgr::Update.
void UpdateBankModels(CpuContext* ctx, uint32_t mgr) {
    if (mgr != Bank().mgr || Bank().in || !BankReady() || Memory::Read8(mgr + 32) == 0) {
        return;
    }
    if (!Bank().picksPut) {
        PutEarlierPicks(ctx);
    }
    const uint32_t drivers = DriverModels();
    const CpuContext saved = *ctx;
    SwapDriverSlots();
    for (uint32_t s = 0; s < BankPlayers(); ++s) {
        const uint32_t slot = drivers + kDriverSlots + s * 12;
        const uint32_t character = Memory::Read32(slot);
        const uint32_t model = Memory::Read32(slot + 8);
        if (character >= kFirstMiiCharacter || !IsGuestPointer(model) || Memory::Read32(model + 4) == 0) {
            continue;
        }
        const uint32_t fn = Memory::Read32(Memory::Read32(model) + 20);
        if (IsGuestPointer(fn)) {
            ctx->gpr[3] = model;
            ctx->gpr[4] = 1;
            ctx->gpr[12] = fn;
            ctx->ctr = fn;
            InvokeIndirectCpu(fn, ctx);
        }
        const uint32_t hair = character == 13 ? Memory::Read32(drivers + 76) : 0;
        if (IsGuestPointer(hair)) {
            const uint32_t hairFn = Memory::Read32(Memory::Read32(hair) + 12);
            if (IsGuestPointer(hairFn)) {
                ctx->gpr[3] = hair;
                ctx->gpr[4] = 1;
                ctx->gpr[12] = hairFn;
                ctx->ctr = hairFn;
                InvokeIndirectCpu(hairFn, ctx);
            }
        }
    }
    SwapDriverSlots();
    *ctx = saved;
    UpdateExtraKarts(ctx);
    // A slot whose kart models are built but none is chosen (players 9-12: they picked their vehicles on their round's
    // pages, never this bank's; players 5-8 after "Next race") gets its pick's vehicle, as the vehicle select would
    // ask: MenuModelMgr::RequestKartModel(mgr, slot, vehicle) -> MenuKartModelMgr::SetKartModel, with this bank in.
    std::array<uint32_t, kExtraLocals> vehicles{};
    if (Bank().karts && EightViewPicksForRace(nullptr, &vehicles)) {
        for (uint32_t s = 0; s < BankPlayers(); ++s) {
            const uint8_t* record = Bank().kart.data() + s * 16;
            if (record[4] == 0xFF && record[9] != 0) {
                EightViewMenuModelsB(true);
                ctx->gpr[3] = mgr;
                ctx->gpr[4] = s;
                ctx->gpr[5] = vehicles[BankFirst() + s];
                MKW_GUEST_FUNC(8059E580)(ctx); // MenuModelMgr::RequestKartModel
                *ctx = saved;
                EightViewMenuModelsB(false);
            }
        }
    }
}

// MenuModelMgr::Draw(mgr, i) (USA 0x805B34E4): for i 4-7, players 5-8's slot i-4 with their kart
// (bank 1's record i-4; players 1-4's karts hidden). MenuKartModelMgr::Draw only shows or hides its own
// records, and the last kart shown stays visible, so for i 0-3 players 5-8's karts are hidden first.
extern "C" void MenuModelMgr_Draw_8059e4fc(CpuContext* ctx) {
    const uint32_t mgr = ctx->gpr[3];
    const uint32_t index = ctx->gpr[4];
    // Index 4-7: bank 1's slot index-4 (players 5-8); 8-11: bank 2's (players 9-12).
    const uint32_t bankOfIndex = index >= kNativeLocals ? (index - kNativeLocals) / kNativeLocals : 0u;
    bool any = false;
    for (uint32_t b = 0; b < kExtraBanks; ++b) {
        const BankScope bank(b);
        any = any || (mgr == Bank().mgr && !Bank().in && BankReady());
    }
    if (index >= kMaxLocals || !any || Memory::Read8(mgr + 32) == 0 ||
        (index >= kNativeLocals && [&] { const BankScope bank(bankOfIndex); return mgr != Bank().mgr || Bank().in || !BankReady(); }())) {
        MKW_GUEST_NEXT(8059E4FC)(ctx);
        return;
    }
    const uint32_t karts = Memory::Read32(mgr + 24);
    const auto drawKarts = [&](uint32_t which) {
        ctx->gpr[3] = karts;
        ctx->gpr[4] = which;
        MKW_GUEST_FUNC(808331C4)(ctx); // MenuKartModelMgr::Draw (0xFF: none)
    };
    const CpuContext saved = *ctx;
    // Every bank's karts but the one drawn now hidden first (the last kart shown stays visible).
    const auto hideBank = [&](uint32_t b) {
        const BankScope bank(b);
        if (Bank().karts && Bank().mgr == mgr && IsGuestPointer(karts)) {
            SwapKartRecords();
            drawKarts(0xFF);
            SwapKartRecords();
            *ctx = saved;
        }
    };
    if (index < kNativeLocals) {
        for (uint32_t b = 0; b < kExtraBanks; ++b) {
            hideBank(b);
        }
        MKW_GUEST_NEXT(8059E4FC)(ctx);
        return;
    }
    for (uint32_t b = 0; b < kExtraBanks; ++b) {
        if (b != bankOfIndex) {
            hideBank(b);
        }
    }
    const BankScope bank(bankOfIndex);
    const uint32_t drivers = DriverModels();
    SwapDriverSlots();
    const uint32_t s = (index - kNativeLocals) % kNativeLocals;
    if (IsGuestPointer(Memory::Read32(drivers + kDriverSlots + s * 12 + 8))) {
        ctx->gpr[3] = drivers;
        ctx->gpr[4] = s;
        MKW_GUEST_FUNC(80830A80)(ctx); // MenuDriverModel::Draw
    }
    SwapDriverSlots();
    if (IsGuestPointer(karts)) {
        drawKarts(0xFF); // players 1-4's
        if (Bank().karts) {
            SwapKartRecords();
            drawKarts(s); // this bank's player s
            SwapKartRecords();
        }
    }
    *ctx = saved;
}
REGISTER_NATIVE_WRAPPER_AS(0x8059E4FC, MenuModelMgr_Draw_8059e4fc, "MenuModelMgr_Draw_8059e4fc");

// RendererMenu::DrawModels(renderer) (USA 0x80595044): 4 more models into the 4 more textures.
extern "C" void RendererMenu_DrawModels_8059ed68(CpuContext* ctx) {
    if (Bank().in || !BankReady()) {
        MKW_GUEST_NEXT(8059ED68)(ctx);
        return;
    }
    const uint32_t mgr = Bank().mgr;
    const uint8_t count = Memory::Read8(mgr + 33);
    // Models 4-7 (bank 1), and 8-11 when bank 2 is there (a 9-12 player game).
    const bool second = [&] { const BankScope bank(1); return Bank().mgr == mgr && !Bank().in && BankReady(); }();
    Memory::Write32(mgr + 36, Bank().textures);
    Memory::Write8(mgr + 33, static_cast<uint8_t>(second ? kMaxLocals : kNativeLocals + std::min<uint32_t>(ExtraPlayers(), kExtraLocals)));
    MKW_GUEST_NEXT(8059ED68)(ctx);
    Memory::Write8(mgr + 33, count);
    Memory::Write32(mgr + 36, Bank().gameTextures);
}
REGISTER_NATIVE_WRAPPER_AS(0x8059ED68, RendererMenu_DrawModels_8059ed68, "RendererMenu_DrawModels_8059ed68");

// MenuModelMgr::DestroyInstance (USA 0x805B3034): the bank goes with the scene's models (the textures'
// memory is the scene's). The game's texture array goes back first, for its destructor; players 5-8's
// karts go out of the scene and out of kart holders 4-7 (FreeExtraKarts).
extern "C" void MenuModelMgr_DestroyInstance_8059e04c(CpuContext* ctx) {
    for (uint32_t b = 0; b < kExtraBanks; ++b) {
        const BankScope bank(b);
        EightViewMenuModelsB(false);
        FreeExtraKarts(ctx);
    }
    g_banks = {};
    MKW_GUEST_NEXT(8059E04C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8059E04C, MenuModelMgr_DestroyInstance_8059e04c, "MenuModelMgr_DestroyInstance_8059e04c");

// DriverModelControl::OnUpdate(control) (USA 0x80636688): players 5-8's with their bank in.
extern "C" void DriverModelControl_OnUpdate_805f356c(CpuContext* ctx) {
    const bool extra = IsExtraModelControl(ctx->gpr[3]);
    const BankScope bank(ExtraModelBank(ctx->gpr[3]));
    if (extra) {
        EightViewMenuModelsB(true);
    }
    MKW_GUEST_NEXT(805F356C)(ctx);
    if (extra) {
        EightViewMenuModelsB(false);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x805F356C, DriverModelControl_OnUpdate_805f356c, "DriverModelControl_OnUpdate_805f356c");
