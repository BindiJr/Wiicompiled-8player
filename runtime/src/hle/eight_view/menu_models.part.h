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
static_assert(kMenuExtraLocals <= kNativeLocals, "players 5-8's bank copies the game's 4 model slots; more extra players need a redesign");
ModelBank g_bank;
bool LoadExtraKart(CpuContext* ctx, uint32_t i, uint32_t character); // Part 3: player 5+i's kart archive

uint32_t ModelRendererPage() {
    const uint32_t page = mkw::SectionMgr::Get().Section().Page(kModelRendererPage);
    return IsPage(page, kModelRendererPage) ? page : 0;
}
uint32_t DriverModels() { return g_bank.mgr != 0 ? Memory::Read32(g_bank.mgr + 20) : 0; }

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
        SwapBytes(drivers + kDriverSlots, g_bank.driver);
    }
}
bool BankReady() {
    return g_bank.mgr != 0 && IsGuestPointer(g_bank.textures) && Memory::Read32(kMenuModelMgrPtr) == g_bank.mgr &&
           IsGuestPointer(DriverModels());
}

// Bank 1's kart records where players 1-4's are (and back): with the driver slots (EightViewMenuModelsB)
// and around each use while the bank is out (Draw, a reload, the end).
void SwapKartRecords() {
    const uint32_t karts = g_bank.karts && g_bank.mgr != 0 ? Memory::Read32(g_bank.mgr + 24) : 0;
    if (IsGuestPointer(karts)) {
        SwapBytes(karts + kKartRecords, g_bank.kart);
    }
}
// Bank 1's archive loaders where players 1-4's are: only around bank 1's MenuKartModelMgr::Update (the
// only reader of the loaders besides the game's own async loads for players 1-4, which never run inside
// that call).
void SwapKartLoaders() {
    const uint32_t archives = Memory::Read32(kArchiveMgrPtr);
    if (g_bank.karts && IsGuestPointer(archives)) {
        SwapBytes(archives + kKartLoaders, g_bank.loader);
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
    g_bank.kartBuffer = create(kKartBufferHeapSize);
    bool ok = g_bank.kartBuffer != 0;
    for (uint32_t i = 0; ok && i < extras && i < kExtraLocals; ++i) {
        g_bank.kartHeap[i] = create(kKartHeapSize);
        ok = g_bank.kartHeap[i] != 0;
    }
    if (!ok) {
        RT_LOGF("eight-view", "menu: players 5-8's kart heaps not made%c", 10);
        for (uint32_t heap : g_bank.kartHeap) {
            if (heap != 0) {
                CallHeapVirtual(ctx, heap, 28, 0); // destroy
            }
        }
        if (g_bank.kartBuffer != 0) {
            CallHeapVirtual(ctx, g_bank.kartBuffer, 28, 0);
        }
        g_bank.kartHeap = {};
        g_bank.kartBuffer = 0;
        return;
    }
    for (uint32_t k = 0; k < kKartRecordBytes; ++k) {
        g_bank.kart[k] = Memory::Read8(karts + kKartRecords + k);
    }
    for (uint32_t k = 0; k < kKartLoaderBytes; ++k) {
        g_bank.loader[k] = Memory::Read8(archives + kKartLoaders + k); // (+0, the vtable, kept)
    }
    for (uint32_t i = 0; i < kNativeLocals; ++i) {
        uint8_t* l = g_bank.loader.data() + i * 24;
        PutBE32(l + 4, g_bank.kartHeap[i]);
        PutBE32(l + 8, g_bank.kartHeap[i] != 0 ? g_bank.kartBuffer : 0);
        PutBE32(l + 12, 0); // nothing loaded
        PutBE32(l + 16, 0xFFFFFFFFu);
        PutBE32(l + 20, 0);
    }
    g_bank.karts = true;
    RT_LOGF("eight-view", "menu: kart heaps for players 5-%u%c", kNativeLocals + extras, 10);
}

// Bank 1's MenuKartModelMgr::Update, after the game's (MenuModelMgr::Update): Load builds a record's 12
// karts once its loader says loaded (holder 4+p through the GetKartArchiveFile hook), then each loaded
// record's karts update and its selected one shows. Its turntable counter (+80) moves once a frame.
void UpdateExtraKarts(CpuContext* ctx) {
    const uint32_t karts = g_bank.karts ? Memory::Read32(g_bank.mgr + 24) : 0;
    if (!IsGuestPointer(karts) || g_bank.in) {
        return;
    }
    const uint16_t turn = Memory::Read16(karts + 80);
    EightViewMenuModelsB(true);
    if (!g_bank.in || g_bank.inRenderer == 0) {
        // (without the renderer page in, ModelRenderer::PrepareParams would mark players 1-4's blocks)
        EightViewMenuModelsB(false);
        return;
    }
    SwapKartLoaders();
    g_bank.loadingKarts = true;
    const CpuContext saved = *ctx;
    ctx->gpr[3] = karts;
    MKW_GUEST_FUNC(8083300C)(ctx); // MenuKartModelMgr::Update
    *ctx = saved;
    g_bank.loadingKarts = false;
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
    if (!g_bank.karts) {
        return;
    }
    const uint32_t archives = Memory::Read32(kArchiveMgrPtr);
    const CpuContext saved = *ctx;
    for (uint32_t i = 0; i < kExtraLocals && IsGuestPointer(archives); ++i) {
        const uint32_t holder = archives + kKartHolders + kKartHolderSize * (kNativeLocals + i);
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
    g_bank.karts = false;
    RT_LOGF("eight-view", "menu: players 5-8's kart holders let go of%c", 10);
}

// Every menu scene makes a new MenuModelMgr, so a new bank 1 with empty driver slots and nothing in kart
// holders 4-7. Players 1-4's slots are filled from their picks by the game; players 5-8's were filled by
// the character and vehicle selects (SetModel, LoadExtraKart), which the menus after a race ("Next race":
// straight to the cup and course selects) don't have, so their pictures there stayed empty. Their picks
// from earlier go into the new bank the same way, once it has started: the driver slot (the game's
// MenuDriverModel::SetPlayerCharacter, what RequestDriverModel ends in) and the kart archive.
void PutEarlierPicks(CpuContext* ctx) {
    g_bank.picksPut = true;
    std::array<uint32_t, kExtraLocals> characters{};
    if (!EightViewPicksForRace(&characters, nullptr)) {
        return; // (none picked yet: the character select fills the slots)
    }
    const uint32_t drivers = DriverModels();
    for (uint32_t i = 0; i < ExtraPlayers() && i < kExtraLocals; ++i) {
        const uint32_t character = characters[i];
        if (character >= kFirstMiiCharacter || !IsGuestPointer(drivers)) {
            continue;
        }
        if (GetBE32(g_bank.driver.data() + i * 12) != character) {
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
        RT_LOGF("eight-view", "menu: player %u's earlier pick (character %u) in the new model bank%c", 5 + i, character, 10);
    }
}
} // namespace

// Players 5-8's bank in (their slots, renderer blocks and textures where players 1-4's are) or out.
void EightViewMenuModelsB(bool on) {
    if (on == g_bank.in || (on && !BankReady())) {
        return;
    }
    if (on) {
        const uint32_t renderer = ModelRendererPage();
        if (renderer != 0 && !g_bank.rendererCopied) {
            for (uint32_t k = 0; k < kBankBytes; ++k) {
                g_bank.renderer[k] = Memory::Read8(renderer + kRendererBlocks + k);
            }
            g_bank.rendererCopied = true;
        }
        g_bank.inRenderer = g_bank.rendererCopied ? renderer : 0;
        Memory::Write32(g_bank.mgr + 36, g_bank.textures + 16); // texture [slot] = players 5-8's
    } else {
        Memory::Write32(g_bank.mgr + 36, g_bank.gameTextures);
    }
    SwapDriverSlots();
    SwapKartRecords();
    if (g_bank.inRenderer != 0) {
        SwapBytes(g_bank.inRenderer + kRendererBlocks, g_bank.renderer);
        if (on) {
            // Players 5-8's characters in their renderer blocks (+0 of each), whenever the blocks were
            // first copied (from players 1-4's, if the renderer page came later than their picks): later
            // pages' pictures (NoteModelControl) ask the block which character to show.
            for (uint32_t i = 0; i < ExtraPlayers() && i < kExtraLocals; ++i) {
                if (g_names.modelCharacter[i] >= 0) {
                    Memory::Write32(g_bank.inRenderer + kRendererBlocks + i * 12, static_cast<uint32_t>(g_names.modelCharacter[i]));
                }
            }
        }
    }
    if (!on) {
        g_bank.inRenderer = 0;
    }
    g_bank.in = on;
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
    g_bank = {};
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
    const CpuContext saved = *ctx;
    ctx->gpr[1] = ((ctx->gpr[1] - 0x100u) & ~0xFu) - 0x100u;
    ctx->gpr[3] = kMaxLocals * 4;
    MKW_GUEST_FUNC(80229DF0)(ctx); // new[]
    const uint32_t textures = ctx->gpr[3];
    bool ok = IsGuestPointer(textures);
    for (uint32_t i = 0; ok && i < 4; ++i) {
        Memory::Write32(textures + i * 4, Memory::Read32(game + i * 4));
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
        RT_LOGF("eight-view", "menu: no textures for players 5-8's models%c", 10);
        return;
    }
    g_bank.mgr = mgr;
    g_bank.textures = textures;
    g_bank.gameTextures = game;
    for (uint32_t k = 0; k < kBankBytes; ++k) {
        g_bank.driver[k] = Memory::Read8(drivers + kDriverSlots + k);
    }
    RT_LOGF("eight-view", "menu: models for players 5-%u in a second bank of model slots%c", kNativeLocals + extras, 10);
    InitExtraKarts(ctx, mgr, extras);
}
REGISTER_NATIVE_WRAPPER_AS(0x8059E250, MenuModelMgr_Init_8059e250, "MenuModelMgr_Init_8059e250");

// MenuModelMgr::Update(mgr) (USA 0x805B3490): MenuDriverModel::Update turns every character model's
// animation off and then each slot's model on (vtable +20); players 5-8's models are turned on too
// (and Toadette's hair, as the game does for her), then bank 1's kart records update (UpdateExtraKarts).
extern "C" void MenuModelMgr_Update_8059e4a8(CpuContext* ctx) {
    const uint32_t mgr = ctx->gpr[3];
    MKW_GUEST_NEXT(8059E4A8)(ctx);
    if (mgr != g_bank.mgr || g_bank.in || !BankReady() || Memory::Read8(mgr + 32) == 0) {
        return;
    }
    if (!g_bank.picksPut) {
        PutEarlierPicks(ctx);
    }
    const uint32_t drivers = DriverModels();
    const CpuContext saved = *ctx;
    SwapDriverSlots();
    for (uint32_t s = 0; s < ExtraPlayers() && s < kExtraLocals; ++s) {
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
}
REGISTER_NATIVE_WRAPPER_AS(0x8059E4A8, MenuModelMgr_Update_8059e4a8, "MenuModelMgr_Update_8059e4a8");

// MenuModelMgr::Draw(mgr, i) (USA 0x805B34E4): for i 4-7, players 5-8's slot i-4 with their kart
// (bank 1's record i-4; players 1-4's karts hidden). MenuKartModelMgr::Draw only shows or hides its own
// records, and the last kart shown stays visible, so for i 0-3 players 5-8's karts are hidden first.
extern "C" void MenuModelMgr_Draw_8059e4fc(CpuContext* ctx) {
    const uint32_t mgr = ctx->gpr[3];
    const uint32_t index = ctx->gpr[4];
    if (index >= kMaxLocals || mgr != g_bank.mgr || g_bank.in || !BankReady() || Memory::Read8(mgr + 32) == 0) {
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
    if (index < kNativeLocals) {
        if (g_bank.karts && IsGuestPointer(karts)) {
            SwapKartRecords();
            drawKarts(0xFF);
            SwapKartRecords();
            *ctx = saved;
        }
        MKW_GUEST_NEXT(8059E4FC)(ctx);
        return;
    }
    const uint32_t drivers = DriverModels();
    SwapDriverSlots();
    const uint32_t s = index - kNativeLocals;
    if (IsGuestPointer(Memory::Read32(drivers + kDriverSlots + s * 12 + 8))) {
        ctx->gpr[3] = drivers;
        ctx->gpr[4] = s;
        MKW_GUEST_FUNC(80830A80)(ctx); // MenuDriverModel::Draw
    }
    SwapDriverSlots();
    if (IsGuestPointer(karts)) {
        drawKarts(0xFF); // players 1-4's
        if (g_bank.karts) {
            SwapKartRecords();
            drawKarts(s); // player 5+s's
            SwapKartRecords();
        }
    }
    *ctx = saved;
}
REGISTER_NATIVE_WRAPPER_AS(0x8059E4FC, MenuModelMgr_Draw_8059e4fc, "MenuModelMgr_Draw_8059e4fc");

// RendererMenu::DrawModels(renderer) (USA 0x80595044): 4 more models into the 4 more textures.
extern "C" void RendererMenu_DrawModels_8059ed68(CpuContext* ctx) {
    if (g_bank.in || !BankReady()) {
        MKW_GUEST_NEXT(8059ED68)(ctx);
        return;
    }
    const uint32_t mgr = g_bank.mgr;
    const uint8_t count = Memory::Read8(mgr + 33);
    Memory::Write32(mgr + 36, g_bank.textures);
    Memory::Write8(mgr + 33, static_cast<uint8_t>(kNativeLocals + std::min<uint32_t>(ExtraPlayers(), kExtraLocals)));
    MKW_GUEST_NEXT(8059ED68)(ctx);
    Memory::Write8(mgr + 33, count);
    Memory::Write32(mgr + 36, g_bank.gameTextures);
}
REGISTER_NATIVE_WRAPPER_AS(0x8059ED68, RendererMenu_DrawModels_8059ed68, "RendererMenu_DrawModels_8059ed68");

// MenuModelMgr::DestroyInstance (USA 0x805B3034): the bank goes with the scene's models (the textures'
// memory is the scene's). The game's texture array goes back first, for its destructor; players 5-8's
// karts go out of the scene and out of kart holders 4-7 (FreeExtraKarts).
extern "C" void MenuModelMgr_DestroyInstance_8059e04c(CpuContext* ctx) {
    EightViewMenuModelsB(false);
    FreeExtraKarts(ctx);
    g_bank = {};
    MKW_GUEST_NEXT(8059E04C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8059E04C, MenuModelMgr_DestroyInstance_8059e04c, "MenuModelMgr_DestroyInstance_8059e04c");

// DriverModelControl::OnUpdate(control) (USA 0x80636688): players 5-8's with their bank in.
extern "C" void DriverModelControl_OnUpdate_805f356c(CpuContext* ctx) {
    const bool extra = IsExtraModelControl(ctx->gpr[3]);
    if (extra) {
        EightViewMenuModelsB(true);
    }
    MKW_GUEST_NEXT(805F356C)(ctx);
    if (extra) {
        EightViewMenuModelsB(false);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x805F356C, DriverModelControl_OnUpdate_805f356c, "DriverModelControl_OnUpdate_805f356c");
