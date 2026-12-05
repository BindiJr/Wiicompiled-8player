// Part of eight_view_menu.cpp: vehicle select.
// Included once from eight_view_menu.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_menu.cpp above the includes.

// ---- Part 3: the vehicle select (MultiKartSelect, page 129), players 5-8 on the same page -----------
// (scratchpad study_kart_drift.md.) Each of players 1-4 has a box (MultiKartBox, "MultiNULL4S" variant
// "<n>P") holding an UpDownControl (left / right through that player's vehicles, A picks) with its
// TextUpDownValueControl (the vehicle's name), and a VehicleModelControl (the driver picture). The
// page's arrays and handlers are for 4 (OnTextChange finds the player among 4, OnUpDownClick writes
// SectionParams +316 + 4p), so players 5-8 get the same controls built natively with no handlers and
// no place in the page's cursor manager, and are driven from pads 5-8 here: left / right move the
// list (UpDownControl::HandleLeft/RightPress), the name and picture follow, A picks, B un-picks. The
// page's way on (LoadNextPageWithDelayById to the drift select) waits for them. Their pictures are
// drawn from the second bank of model slots, their karts from kart holders 4-7 (LoadExtraKart, when the
// page activates).
// Layout: 8 boxes in 2 rows of 4 (players 1-4 on top, 5-8 below), each player's box and picture moved
// together from their 4-player cell, smaller (eight_view_layout.cpp: kart_* tuning).
namespace {
constexpr uint32_t kKartBoxSize = 372, kUpDownSize = 1480, kTextValueSize = 1140, kVehicleModelSize = 388;
constexpr uint32_t kKartPageBoxes = 1984, kKartPageModels = 16244, kKartPageUnlock = 1944;

struct KartPlayer {
    uint32_t box = 0, updown = 0, text = 0, model = 0;
    std::array<int32_t, 12> karts{};
    uint32_t count = 0;
    uint32_t index = 0;
    uint32_t character = 0; // their character (for the vehicle voice)
    bool picked = false;
    bool aHeld = true, bHeld = true; // (A from the character select may still be down)
    int32_t held = -1;
    uint32_t dirBits = 0;
};
struct KartScreen {
    uint32_t page = 0;
    bool building = false, grown = false;
    uint32_t groupCount = 0;
    uint32_t strings = 0; // a guest block with the layout names
    std::array<KartPlayer, 4> player{};
    std::array<Place, 4> baseBox{}; // players 1-4's boxes as built
    bool holding = false;
    uint32_t heldNext = 0;
    double heldDelay = 0.0;
    std::array<int32_t, 4> lastKart{-1, -1, -1, -1};
};
KartScreen g_kart;

// The layout names (written once into a guest block from the scene's heap).
enum KartString : uint32_t {
    kStrControl = 0, kStrMultiNull = 16, kStrVariant = 32, kStrUpDownBase = 40, kStrUpDownBase4 = 64,
    kStrArrowRight = 88, kStrButtonArrowRight4 = 112, kStrArrowLeft = 136, kStrButtonArrowLeft4 = 160,
    kStrValue = 184, kStrValue4 = 208, kStrUpDownText = 216, kStrText = 240, kStrModel = 248, kStringsSize = 280
};
void PutString(uint32_t at, const char* text) {
    for (uint32_t k = 0; k <= std::strlen(text); ++k) {
        Memory::Write8(at + k, static_cast<uint8_t>(text[k]));
    }
}
uint32_t KartStrings(CpuContext* ctx) {
    if (g_kart.strings != 0) {
        return g_kart.strings;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = kStringsSize;
    MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
    const uint32_t s = ctx->gpr[3];
    *ctx = saved;
    if (!IsGuestPointer(s)) {
        return 0;
    }
    PutString(s + kStrControl, "control");
    PutString(s + kStrMultiNull, "MultiNULL4S");
    PutString(s + kStrUpDownBase, "MachineUpDownBase");
    PutString(s + kStrUpDownBase4, "MachineUpDownBase4");
    PutString(s + kStrArrowRight, "MachineArrowRight");
    PutString(s + kStrButtonArrowRight4, "ButtonArrowRight4");
    PutString(s + kStrArrowLeft, "MachineArrowLeft");
    PutString(s + kStrButtonArrowLeft4, "ButtonArrowLeft4");
    PutString(s + kStrValue, "MachineUpDownValue");
    PutString(s + kStrValue4, "Value4");
    PutString(s + kStrUpDownText, "MachineUpDownText");
    PutString(s + kStrText, "Text");
    PutString(s + kStrModel, "MachineSelectModel");
    g_kart.strings = s;
    return s;
}

uint32_t NewObject(CpuContext* ctx, uint32_t size, uint32_t ct) {
    ctx->gpr[3] = size;
    MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
    const uint32_t object = ctx->gpr[3];
    if (!IsGuestPointer(object)) {
        return 0;
    }
    ctx->gpr[3] = object;
    ctx->gpr[12] = ct;
    ctx->ctr = ct;
    InvokeIndirectCpu(ct, ctx); // the constructor
    return object;
}

void BuildKartControls(CpuContext* ctx, uint32_t page) {
    const uint32_t extras = ExtraPlayers();
    const uint32_t s = KartStrings(ctx);
    if (extras == 0 || !g_kart.grown || s == 0) {
        RT_LOGF("eight-view", "menu: players 5-8's vehicle boxes not built%c", 10);
        return;
    }
    const CpuContext saved = *ctx;
    const uint32_t loader = (ctx->gpr[1] - 0x300u) & ~0xFu;
    ctx->gpr[1] = loader - 0x100u; // (stack arguments at r1 +8..)
    for (uint32_t i = 0; i < extras; ++i) {
        KartPlayer& kp = g_kart.player[i];
        // The box, as MultiKartSelect::CreateControl builds player 1+i's (variant "<1+i>P", moved later).
        kp.box = NewObject(ctx, kKartBoxSize, MKW_GADDR(8062B828)); // MultiKartBox::__ct
        kp.updown = NewObject(ctx, kUpDownSize, MKW_GADDR(8063E960)); // UpDownControl::__ct
        kp.text = NewObject(ctx, kTextValueSize, MKW_GADDR(806405D0)); // TextUpDownValueControl::__ct
        if (kp.box == 0 || kp.updown == 0 || kp.text == 0) {
            break;
        }
        ctx->gpr[3] = page;
        ctx->gpr[4] = g_kart.groupCount + i;
        ctx->gpr[5] = kp.box;
        ctx->gpr[6] = 0;
        MKW_GUEST_FUNC(8060246C)(ctx); // Page::AddControl
        char variant[8];
        std::snprintf(variant, sizeof(variant), "%uP", i + 1);
        PutString(s + kStrVariant, variant);
        Memory::Write32(loader, kp.box);
        ctx->gpr[3] = loader;
        ctx->gpr[4] = s + kStrControl;
        ctx->gpr[5] = s + kStrMultiNull;
        ctx->gpr[6] = s + kStrVariant;
        ctx->gpr[7] = 0;
        MKW_GUEST_FUNC(805C2C60)(ctx); // ControlLoader::Load
        ctx->gpr[3] = loader;
        ctx->gpr[4] = 0xFFFFFFFFu;
        MKW_GUEST_FUNC(805C2C20)(ctx); // ControlLoader::__dt
        ctx->gpr[3] = kp.box;
        ctx->gpr[4] = 1;
        MKW_GUEST_FUNC(8063D268)(ctx); // UIControl::InitControlGroup
        ctx->gpr[3] = kp.box;
        ctx->gpr[4] = 0;
        ctx->gpr[5] = kp.updown;
        MKW_GUEST_FUNC(8063D278)(ctx); // UIControl::AddControl
        // UpDownControl::Load(updown, 3, 0, "control", "MachineUpDownBase", "MachineUpDownBase4",
        //   "MachineArrowRight", "ButtonArrowRight4", | "MachineArrowLeft", "ButtonArrowLeft4", value,
        //   1, 0, 0, 1, 1), as the game's for 3-4 players (the last 8 on the stack).
        const uint32_t sp = ctx->gpr[1];
        Memory::Write32(sp + 8, s + kStrArrowLeft);
        Memory::Write32(sp + 12, s + kStrButtonArrowLeft4);
        Memory::Write32(sp + 16, kp.text + 372);
        Memory::Write32(sp + 20, 1);
        Memory::Write32(sp + 24, 0);
        Memory::Write32(sp + 28, 0);
        Memory::Write32(sp + 32, 1);
        Memory::Write32(sp + 36, 1);
        ctx->gpr[3] = kp.updown;
        ctx->gpr[4] = 3;
        ctx->gpr[5] = 0;
        ctx->gpr[6] = s + kStrControl;
        ctx->gpr[7] = s + kStrUpDownBase;
        ctx->gpr[8] = s + kStrUpDownBase4;
        ctx->gpr[9] = s + kStrArrowRight;
        ctx->gpr[10] = s + kStrButtonArrowRight4;
        MKW_GUEST_FUNC(8063EBDC)(ctx); // UpDownControl::Load
        Memory::Write32(kp.updown + 1476, 8); // its click sound, as the page sets
        ctx->gpr[3] = kp.text;
        ctx->gpr[4] = s + kStrControl;
        ctx->gpr[5] = s + kStrValue;
        ctx->gpr[6] = s + kStrValue4;
        ctx->gpr[7] = s + kStrUpDownText;
        ctx->gpr[8] = s + kStrText;
        MKW_GUEST_FUNC(806406B0)(ctx); // TextUpDownValueControl::Load
        // The driver picture: a VehicleModelControl in slot i of players 5-8's model bank.
        {
            kp.model = NewObject(ctx, kVehicleModelSize, MKW_GADDR(805F39BC)); // VehicleModelControl::__ct
            if (kp.model != 0) {
                ctx->gpr[3] = page;
                ctx->gpr[4] = g_kart.groupCount + extras + i;
                ctx->gpr[5] = kp.model;
                ctx->gpr[6] = 0;
                MKW_GUEST_FUNC(8060246C)(ctx); // Page::AddControl
                EightViewMenuModelsB(true);
                ctx->gpr[3] = kp.model;
                ctx->gpr[4] = s + kStrModel;
                ctx->gpr[5] = i;
                MKW_GUEST_FUNC(805F3A50)(ctx); // VehicleModelControl::Load
                EightViewMenuModelsB(false);
            }
        }
    }
    *ctx = saved;
    for (uint32_t p = 0; p < 4; ++p) {
        const uint32_t box = page + kKartPageBoxes + p * kKartBoxSize;
        g_kart.baseBox[p] = ReadPlace(box);
        const uint32_t updown = page + 3472 + p * kUpDownSize, text = page + 9392 + p * kTextValueSize;
        RT_LOGF("eight-view", "menu: vehicle box %u at %.1f,%.1f x%.2f; up-down %.1f,%.1f x%.2f; name %.1f,%.1f x%.2f%c", p + 1,
                g_kart.baseBox[p].x, g_kart.baseBox[p].y, g_kart.baseBox[p].sx, ReadPlace(updown).x, ReadPlace(updown).y,
                ReadPlace(updown).sx, ReadPlace(text).x, ReadPlace(text).y, ReadPlace(text).sx, 10);
    }
    RT_LOGF("eight-view", "menu: vehicle boxes for players 5-%u%c", 4 + extras, 10);
}

bool AllKartsPicked() {
    for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
        if (!g_kart.player[i].picked) {
            return false;
        }
    }
    return true;
}

int32_t CallInt(CpuContext* ctx, uint32_t fn, uint32_t a, uint32_t b = 0) {
    const CpuContext saved = *ctx;
    ctx->gpr[3] = a;
    ctx->gpr[4] = b;
    ctx->gpr[12] = fn;
    ctx->ctr = fn;
    InvokeIndirectCpu(fn, ctx);
    const int32_t r = static_cast<int32_t>(ctx->gpr[3]);
    *ctx = saved;
    return r;
}

// Player 5+i's vehicles, as MultiKartSelect::FillPossibleKarts lists player p's: karts 0-35 of the
// character's weight class that are unlocked (in battle only karts 0-2 and 18-20).
void FillExtraKarts(CpuContext* ctx, uint32_t page, uint32_t i, uint32_t character) {
    KartPlayer& kp = g_kart.player[i];
    kp.karts.fill(-1);
    kp.count = 0;
    const int32_t weight = CallInt(ctx, MKW_GADDR(8081CD3C), character); // GetCharacterWeightClass
    const bool battle = CallInt(ctx, MKW_GADDR(80860A8C), 0) != 0;      // IsBattle
    for (uint32_t k = 0; k < 36 && kp.count < 12; ++k) {
        if (CallInt(ctx, MKW_GADDR(8081CB70), k) != weight) { // GetKartWeightClass
            continue;
        }
        if (CallInt(ctx, MKW_GADDR(8081CFB4), k, Memory::Read32(page + kKartPageUnlock)) == 0) { // IsKartUnlocked
            continue;
        }
        if (battle && !(k <= 2 || (k >= 18 && k <= 20))) {
            continue;
        }
        kp.karts[kp.count++] = static_cast<int32_t>(k);
    }
}

void ShowExtraKart(CpuContext* ctx, uint32_t i) {
    KartPlayer& kp = g_kart.player[i];
    if (kp.count == 0) {
        return;
    }
    const int32_t kart = kp.karts[std::min<uint32_t>(kp.index, kp.count - 1)];
    const CpuContext saved = *ctx;
    ctx->gpr[3] = static_cast<uint32_t>(kart);
    MKW_GUEST_FUNC(808334E0)(ctx); // the vehicle's name message
    const uint32_t message = ctx->gpr[3];
    // TextUpDownValueControl's two texts (+380, +752: it slides from one to the other on a change).
    for (uint32_t inner : {380u, 752u}) {
        ctx->gpr[3] = kp.text + inner;
        ctx->gpr[4] = message;
        ctx->gpr[5] = 0;
        MKW_GUEST_FUNC(8063DDB4)(ctx); // LayoutUIControl::SetMessage
    }
    if (kp.model != 0) {
        EightViewMenuModelsB(true);
        ctx->gpr[3] = kp.model;
        ctx->gpr[4] = static_cast<uint32_t>(kart);
        MKW_GUEST_FUNC(805F3BC4)(ctx); // VehicleModelControl::RequestNewModel
        EightViewMenuModelsB(false);
    }
    *ctx = saved;
}

// Player 5+i's driver riding the kart: MenuDriverModelMgr::PrepareDriverOnKartAnms (USA 0x8084D93C,
// called by MenuKartModelMgr::Load) links the driver's on-kart animations (MenuModelBRRESHandle::
// LinkDriverAnim) from files of the kart archive into a transformator of its own (driver model +16; +12
// its own, ModelDirector +40 the one in use); MenuDriverModel::SwitchState (USA 0x8084C850) puts it on
// for the vehicle pages. Reloading the archive (another character, or the race karts swapped for the
// battle karts) freed those files while the driver still used them: the next ScnRoot::CalcWorld read a
// freed ResAnmChr ("rio_eye", user crash Dec 3 2026, race karts -> battle vehicle select). So before the
// archive goes: the driver back on its own transformator and +16 cleared (SwitchState skips a 0), until
// Load (bank 1's MenuKartModelMgr::Update, next frame) prepares new ones from the new archive. (Linking
// again right here instead allocates a transformator from a heap closed by then: OS::Panic in
// ExpHeap::Alloc.)
void DetachExtraDriverAnims(CpuContext* ctx, uint32_t i) {
    const uint32_t driver = GetBE32(g_bank.driver.data() + i * 12 + 8); // (bank 1's slot i, swapped out)
    if (!IsGuestPointer(driver) || Memory::Read32(driver + 16) == 0) {
        return; // never prepared: nothing points into the archive
    }
    const uint32_t director = Memory::Read32(driver + 4);
    const uint32_t own = Memory::Read32(driver + 12);
    if (IsGuestPointer(director) && IsGuestPointer(own) && Memory::Read32(director + 40) != own) {
        const CpuContext saved = *ctx;
        ctx->gpr[3] = director;
        ctx->gpr[4] = own;
        ctx->gpr[5] = 0;
        MKW_GUEST_FUNC(8055F7D8)(ctx); // ModelDirector::ChangeTransformator
        *ctx = saved;
    }
    Memory::Write32(driver + 16, 0);
    RT_LOGF("eight-view", "menu: player %u's driver off the old karts' animations%c", 5 + i, 10);
}

// Player 5+i's kart archive (Scene/Model/Kart/<prefix>-allkart, -allkart_BT in battle: all 12 of the
// character's vehicles) into ArchiveMgr kart holder 4+i, now and from here, as
// ArchiveMgr::LoadKartArchiveAsync (USA 0x8053C908) does for players 1-4 on the archive thread after
// ModelRenderer::LoadKartModelsByCharacter has reset their kart record. Bank 1's loader i then says
// loaded, and bank 1's MenuKartModelMgr::Update builds the 12 models (MenuModelMgr::Update hook).
bool LoadExtraKart(CpuContext* ctx, uint32_t i, uint32_t character) {
    static const char* const kPrefix[24] = {"mr", "bpc", "wl", "kp", "bds", "ka", "bmr", "lg",
                                            "ko", "dk",  "ys", "wr", "blg", "kk", "nk",  "ds",
                                            "pc", "ca",  "dd", "kt", "jr",  "bk", "fk",  "rs"};
    if (!g_bank.karts || g_bank.in || i >= 4 || character >= 24) {
        return false;
    }
    const uint32_t archives = Memory::Read32(kArchiveMgrPtr);
    const uint32_t karts = Memory::Read32(g_bank.mgr + 24);
    const uint32_t heap = g_bank.kartHeap[i];
    if (!IsGuestPointer(archives) || !IsGuestPointer(karts) || heap == 0 || g_bank.kartBuffer == 0) {
        return false;
    }
    // Bank 1's driver slot i must be this character: MenuKartModelMgr::Load lists the 12 vehicles from it.
    if (GetBE32(g_bank.driver.data() + i * 12) != character) {
        RT_LOGF("eight-view", "menu: player %u's driver slot isn't character %u; no kart models%c", 5 + i, character, 10);
        return false;
    }
    const bool battle = CallInt(ctx, MKW_GADDR(80860A8C), 0) != 0; // IsBattle
    const uint32_t type = battle ? 0u : 2u;
    if (g_bank.kartCharacter[i] == static_cast<int32_t>(character) && g_bank.kartType[i] == type) {
        return true;
    }
    const double startMs = MenuNowMs();
    DetachExtraDriverAnims(ctx, i); // (its on-kart animations are files of the archive about to go)
    const CpuContext saved = *ctx;
    // The record first (its 12 models live in the heap about to be emptied): out of the scene, requested.
    SwapKartRecords();
    ctx->gpr[3] = karts;
    ctx->gpr[4] = i;
    MKW_GUEST_FUNC(808332E8)(ctx); // MenuKartModelMgr::Reset
    *ctx = saved;
    SwapKartRecords();
    PutBE32(g_bank.kart.data() + i * 16, 0); // (its models' array is in the heap below)
    uint8_t* loader = g_bank.loader.data() + i * 24;
    PutBE32(loader + 12, 3); // loading
    g_bank.kartCharacter[i] = -1;
    const uint32_t holder = archives + kKartHolders + kKartHolderSize * (4 + i);
    ctx->gpr[3] = holder;
    MKW_GUEST_FUNC(8052A800)(ctx); // ArchivesHolder::HasArchives
    const bool had = (ctx->gpr[3] & 0xFF) != 0;
    *ctx = saved;
    if (had) {
        ctx->gpr[3] = holder;
        MKW_GUEST_FUNC(8052AA88)(ctx); // ArchivesHolder::UnmountArchives
        *ctx = saved;
    }
    for (uint32_t h : {heap, g_bank.kartBuffer}) {
        ctx->gpr[3] = h;
        MKW_GUEST_FUNC(80226EBC)(ctx); // EGG::ExpHeap::FreeAll
        *ctx = saved;
    }
    char path[64];
    std::snprintf(path, sizeof(path), "Scene/Model/Kart/%s-allkart%s", kPrefix[character], battle ? "_BT" : "");
    const uint32_t name = (ctx->gpr[1] - 0x200u) & ~0xFu;
    PutGuestString(name, path);
    ctx->gpr[1] = name - 0x100u;
    ctx->gpr[3] = holder;
    ctx->gpr[4] = name;
    ctx->gpr[5] = heap;
    ctx->gpr[6] = g_bank.kartBuffer;
    ctx->gpr[7] = 0;
    const double loadMs = MenuNowMs();
    MKW_GUEST_FUNC(8052A954)(ctx); // ArchivesHolder::LoadArchives
    *ctx = saved;
    const double loadedMs = MenuNowMs();
    ctx->gpr[3] = holder;
    MKW_GUEST_FUNC(8052A800)(ctx); // ArchivesHolder::HasArchives
    const bool ok = (ctx->gpr[3] & 0xFF) != 0;
    *ctx = saved;
    PutBE32(loader + 12, ok ? 4u : 0u);
    PutBE32(loader + 16, character);
    PutBE32(loader + 20, type);
    g_bank.kartCharacter[i] = ok ? static_cast<int32_t>(character) : -1;
    g_bank.kartType[i] = type;
    RT_LOGF("eight-view", "menu: player %u's karts (%s) %s in %.1f ms (archive %.1f)%c", 5 + i, path,
            ok ? "loaded" : "NOT loaded", MenuNowMs() - startMs, loadedMs - loadMs, 10);
    return ok;
}

bool ExtraKartShown(uint32_t i) { return i < 4 && g_bank.karts && g_bank.kartCharacter[i] >= 0; }

// Player 5+i's vehicle box in its "selected" look, as UpDownControl::HandleSelect (USA 0x8060E274) gives
// players 1-4's when their cursor lands on it (without its sound): group 0 FreeToSelect (anim 1), group
// 1 anim 0, and the value text's select (*(+532) vtable +16 with 1: the brighter, shining text).
void KartBoxSelected(CpuContext* ctx, uint32_t updown) {
    PlayGroupAnim(ctx, updown, 0, 1);
    PlayGroupAnim(ctx, updown, 1, 0);
    const uint32_t value = Memory::Read32(updown + 532);
    const uint32_t fn = IsGuestPointer(value) ? Memory::Read32(Memory::Read32(value) + 16) : 0;
    if (IsGuestPointer(fn)) {
        const CpuContext saved = *ctx;
        ctx->gpr[3] = value;
        ctx->gpr[4] = 1;
        ctx->gpr[12] = fn;
        ctx->ctr = fn;
        InvokeIndirectCpu(fn, ctx);
        *ctx = saved;
    }
}

void ActivateKartPlayers(CpuContext* ctx, uint32_t page) {
    std::array<uint32_t, 4> characters{};
    if (!EightViewMenuExtraCharacters(characters)) {
        if (std::getenv("MKW_TEST_JUMP_PAGE") == nullptr) {
            RT_LOGF("eight-view", "menu: vehicle select without players 5-8's characters%c", 10);
            return;
        }
        characters = {1, 4, 7, 10}; // test jump straight here: stand-in characters
    }
    for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
        KartPlayer& kp = g_kart.player[i];
        if (kp.updown == 0) {
            continue;
        }
        kp.character = characters[i];
        FillExtraKarts(ctx, page, i, characters[i]);
        if (kp.model != 0) {
            LoadExtraKart(ctx, i, characters[i]); // (nothing when this character's are already in)
        }
        RT_LOGF("eight-view", "menu: player %u (character %u) has %u vehicles%c", 5 + i, characters[i], kp.count, 10);
        if (kp.count == 0) {
            continue; // (an empty list would loop forever in UpDownControl)
        }
        kp.index = 0;
        for (uint32_t k = 0; k < kp.count; ++k) {
            if (kp.karts[k] == g_kart.lastKart[i]) {
                kp.index = k;
            }
        }
        kp.picked = false;
        kp.aHeld = kp.bHeld = true;
        kp.held = -1;
        const CpuContext saved = *ctx;
        ctx->gpr[3] = kp.updown;
        ctx->gpr[4] = 0; // no player of the page's cursor manager drives it
        MKW_GUEST_FUNC(8063F160)(ctx); // UpDownControl::SetPlayerBitfield
        ctx->gpr[3] = kp.updown;
        ctx->gpr[4] = kp.count;
        ctx->gpr[5] = kp.index;
        MKW_GUEST_FUNC(8063F0C0)(ctx); // UpDownControl::SelectInitial
        *ctx = saved;
        Memory::Write32(kp.updown + 524, 0); // (the player its sounds play for)
        Memory::Write8(kp.updown + 529, 1);  // active
        KartBoxSelected(ctx, kp.updown);
        ShowExtraKart(ctx, i);
    }
}

// A control's children (its ControlGroup at +104: controls at +0, count +16) placed again from their own
// places against it, as UIControl::PositionFromBasePosition does (child +28.. = parent +28.. + child
// +4.. * parent scale +40/+44), all the way down. Moving a box doesn't move what's in it otherwise.
void PlaceChildren(uint32_t control, uint32_t depth = 0) {
    const uint32_t group = control + 104;
    const uint32_t controls = Memory::Read32(group);
    const uint32_t count = Memory::Read32(group + 16);
    if (depth > 4 || !IsGuestPointer(controls) || count > 32) {
        return;
    }
    const float px = Memory::ReadFloat32(control + 28), py = Memory::ReadFloat32(control + 32);
    const float psx = Memory::ReadFloat32(control + 40), psy = Memory::ReadFloat32(control + 44);
    for (uint32_t k = 0; k < count; ++k) {
        const uint32_t child = Memory::Read32(controls + k * 4);
        if (!IsGuestPointer(child)) {
            continue;
        }
        Memory::WriteFloat32(child + 28, px + Memory::ReadFloat32(child + 4) * psx);
        Memory::WriteFloat32(child + 32, py + Memory::ReadFloat32(child + 8) * psy);
        Memory::WriteFloat32(child + 40, Memory::ReadFloat32(child + 16) * psx);
        Memory::WriteFloat32(child + 44, Memory::ReadFloat32(child + 20) * psy);
        PlaceChildren(child, depth + 1);
    }
}

// Players 1-8's boxes and pictures. The box (its own place: (-120, 70) (120, 70) (-120, -85) (120, -85);
// arrows and name inside it) is moved and scaled, its children with it (PlaceChildren); the picture
// control (at 0,0; the game moves its "model_null" pane to the player's spot) to place - k * box place,
// so the picture keeps its place against the box. Players 5-8's were loaded as players 1-4's.
void LayOutKartPage(CpuContext* ctx, uint32_t page) {
    (void)ctx;
    // For now (MVP) the drift select's two columns (left 1, 3, 5, 7; right 2, 4, 6, 8), each player's box
    // and picture together as in the game's own cells; the middle-of-the-screen grid is for later.
    const EightViewLayoutTuning& t = EightViewLayoutTuningNow();
    const uint32_t players = 4 + ExtraPlayers();
    const uint32_t rows = (players + 1) / 2;
    const float pitch = (t.bandTop - t.bandBottom) / static_cast<float>(rows);
    constexpr float kFourPlayerPitch = 155.0f; // the game's 4-player rows (boxes at 70 and -85)
    const float k = std::min(t.kartScale, pitch / kFourPlayerPitch);
    const uint32_t models = Memory::Read32(page + kKartPageModels);
    for (uint32_t p = 0; p < players && p < 8; ++p) {
        const Place& base = g_kart.baseBox[p & 3u];
        if (!base.set) {
            continue;
        }
        const float nx = (p % 2 == 0 ? -1.0f : 1.0f) * t.kartColumnStep;
        const float ny = t.bandTop - pitch * (static_cast<float>(p / 2) + 0.5f) + t.kartRowLift - 20.0f; // (as playtested)
        const uint32_t box = p < 4 ? page + kKartPageBoxes + p * kKartBoxSize : g_kart.player[p - 4].box;
        if (IsGuestPointer(box)) {
            SetPos(box, nx, ny, k * base.sx, k * base.sy);
            PlaceChildren(box);
        }
        const uint32_t model = p < 4 ? (IsGuestPointer(models) ? models + p * kVehicleModelSize : 0) : g_kart.player[p - 4].model;
        if (IsGuestPointer(model)) {
            // A player 5-8 without kart models shows their driver standing: taller than a kart
            // picture, so a little smaller, about the box's middle.
            const float km = p < 4 || ExtraKartShown(p - 4) ? k : k * 0.75f;
            SetPos(model, nx - km * base.x, ny - km * base.y + (k - km) * 40.0f, km, km);
        }
    }
}

// A pane's material colour registers +16 / +24 (Pane::GetMaterial, vtable +104).
void SetPaneColours(CpuContext* ctx, uint32_t pane, const int16_t first[4], const int16_t second[4]) {
    if (!IsGuestPointer(pane)) {
        return;
    }
    const uint32_t fn = Memory::Read32(Memory::Read32(pane) + 104);
    if (!IsGuestPointer(fn)) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = pane;
    ctx->gpr[12] = fn;
    ctx->ctr = fn;
    InvokeIndirectCpu(fn, ctx);
    const uint32_t material = ctx->gpr[3];
    *ctx = saved;
    if (!IsGuestPointer(material)) {
        return;
    }
    for (uint32_t k = 0; k < 4; ++k) {
        Memory::Write16(material + 16 + k * 2, static_cast<uint16_t>(first[k]));
        Memory::Write16(material + 24 + k * 2, static_cast<uint16_t>(second[k]));
    }
}

// Player 5+i's vehicle box in their colour, as UpDownControl::Update (USA 0x8060DE88) colours players
// 1-4's from their colour table entry (A, B) and single colour S: each arrow's panes *(+1068 + 392n)
// (A, B) and *(+1076 + 392n) (A with alpha 0, B), the frame *(+684) (A, B), the arrows' *(+1072 + 392n)
// and the frame *(+688) (S, S), and the value text (*(+532) vtable +44 with S).
void ColourKartBox(CpuContext* ctx, uint32_t updown, uint32_t slot) {
    int16_t a[4], b[4];
    EightViewSlotColours(slot, a, b);
    int16_t clear[4] = {a[0], a[1], a[2], 0};
    int16_t single[4] = {a[0], a[1], a[2], static_cast<int16_t>(Memory::Read16(MKW_GADDR(80895CC0) + 24 + 16 + 6))};
    for (uint32_t n = 0; n < 2; ++n) {
        SetPaneColours(ctx, Memory::Read32(updown + 1068 + 392 * n), a, b);
        SetPaneColours(ctx, Memory::Read32(updown + 1076 + 392 * n), clear, b);
        SetPaneColours(ctx, Memory::Read32(updown + 1072 + 392 * n), single, single);
    }
    SetPaneColours(ctx, Memory::Read32(updown + 684), a, b);
    SetPaneColours(ctx, Memory::Read32(updown + 688), single, single);
    const uint32_t value = Memory::Read32(updown + 532);
    // The text's two colours first (value vtable +40 with A, B), as Update does; without it the text
    // keeps the "nobody on it" grey the game's own Update gave it this frame.
    const uint32_t fnPair = IsGuestPointer(value) ? Memory::Read32(Memory::Read32(value) + 40) : 0;
    if (IsGuestPointer(fnPair)) {
        const CpuContext saved = *ctx;
        const uint32_t first = (ctx->gpr[1] - 0x100u) & ~0xFu;
        const uint32_t second = first + 8;
        for (uint32_t k = 0; k < 4; ++k) {
            Memory::Write16(first + k * 2, static_cast<uint16_t>(a[k]));
            Memory::Write16(second + k * 2, static_cast<uint16_t>(b[k]));
        }
        ctx->gpr[1] = first - 0x100u;
        ctx->gpr[3] = value;
        ctx->gpr[4] = first;
        ctx->gpr[5] = second;
        ctx->gpr[12] = fnPair;
        ctx->ctr = fnPair;
        InvokeIndirectCpu(fnPair, ctx);
        *ctx = saved;
    }
    const uint32_t fn = IsGuestPointer(value) ? Memory::Read32(Memory::Read32(value) + 44) : 0;
    if (IsGuestPointer(fn)) {
        const CpuContext saved = *ctx;
        const uint32_t colour = (ctx->gpr[1] - 0x100u) & ~0xFu;
        for (uint32_t k = 0; k < 4; ++k) {
            Memory::Write16(colour + k * 2, static_cast<uint16_t>(single[k]));
        }
        ctx->gpr[1] = colour - 0x100u;
        ctx->gpr[3] = value;
        ctx->gpr[4] = colour;
        ctx->gpr[12] = fn;
        ctx->ctr = fn;
        InvokeIndirectCpu(fn, ctx);
        *ctx = saved;
    }
}

void ReleaseHeldKartNext(CpuContext* ctx) {
    if (!g_kart.holding) {
        return;
    }
    g_kart.holding = false;
    const CpuContext saved = *ctx;
    ctx->gpr[3] = g_kart.page;
    ctx->gpr[4] = g_kart.heldNext;
    ctx->fpr[1].d = g_kart.heldDelay;
    MKW_GUEST_NEXT(8083761C)(ctx); // Menu::LoadNextPageWithDelayById, as the page asked
    *ctx = saved;
    RT_LOGF("eight-view", "menu: players 5-%u have picked their vehicles; on to the drift select%c", 4 + ExtraPlayers(), 10);
}

void UpdateKartPlayers(CpuContext* ctx) {
    for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
        KartPlayer& kp = g_kart.player[i];
        if (kp.updown == 0 || kp.count == 0) {
            continue;
        }
        PADStatus status{};
        bool there = PAD_HLE_ExtraStatus(i, &status) && status.err == PAD_ERR_NONE;
        const int32_t padIndex = PAD_HLE_GetExtraPadIndex(i);
        for (uint32_t port = 0; there && padIndex >= 0 && port < 4; ++port) {
            there = PortPadIndex(port) != padIndex;
        }
        const uint16_t b = there ? status.button : 0;
        const bool a = (b & PAD_BUTTON_A) != 0, back = (b & PAD_BUTTON_B) != 0;
        uint32_t dirBits = 0;
        if (b & (PAD_BUTTON_LEFT | PAD_BUTTON_RIGHT)) {
            dirBits = (b & PAD_BUTTON_RIGHT) ? 4u : 8u;
        } else if (there) {
            const bool wasRight = (kp.dirBits & 4u) != 0, wasLeft = (kp.dirBits & 8u) != 0;
            if (status.stickX > (wasRight ? 30 : 40)) dirBits = 4u;
            else if (status.stickX < -(wasLeft ? 30 : 40)) dirBits = 8u;
        }
        bool moved = false;
        if (dirBits == 0) {
            kp.held = -1;
        } else {
            kp.held = kp.held < 0 ? 0 : kp.held + 1;
            if (!kp.picked && (kp.held == 0 || (kp.held >= 15 && kp.held % 15 == 0))) {
                const CpuContext saved = *ctx;
                ctx->gpr[3] = kp.updown;
                ctx->gpr[4] = 0; // the sound's player
                if (dirBits == 4u) {
                    MKW_GUEST_FUNC(8063FB64)(ctx); // UpDownControl::HandleRightPress
                } else {
                    MKW_GUEST_FUNC(8063FC90)(ctx); // UpDownControl::HandleLeftPress
                }
                *ctx = saved;
                kp.index = Memory::Read32(kp.updown + 516) % kp.count;
                ShowExtraKart(ctx, i);
                moved = true;
            }
        }
        kp.dirBits = dirBits;
        if (!moved) {
            if (a && !kp.aHeld && !kp.picked) {
                kp.picked = true;
                g_kart.lastKart[i] = kp.karts[kp.index];
                Memory::Write8(kp.updown + 529, 0);
                const CpuContext saved = *ctx;
                ctx->gpr[3] = kp.updown;
                ctx->gpr[4] = 8; // the click, as UpDownControl::HandleClick plays it
                ctx->gpr[5] = 0;
                MKW_GUEST_FUNC(8063D74C)(ctx); // UIControl::PlaySound
                *ctx = saved;
                // As MultiKartSelect::OnUpDownClick for players 1-4: the character's vehicle voice
                // (USA 0x80863F58 -> 0x80864038(soundMgr, 1, character, player)) and the model's state 3
                // (the kart's spin).
                PlayPickVoice(ctx, kp.character, i & 3u, 1);
                SwitchExtraModel(ctx, i, 3);
                RT_LOGF("eight-view", "menu: player %u picks vehicle %d%c", 5 + i, kp.karts[kp.index], 10);
            } else if (back && !kp.bHeld && kp.picked) {
                kp.picked = false;
                Memory::Write8(kp.updown + 529, 1);
                const CpuContext saved = *ctx;
                ctx->gpr[3] = kp.updown;
                ctx->gpr[4] = 6;
                ctx->gpr[5] = 0;
                MKW_GUEST_FUNC(8063D74C)(ctx); // UIControl::PlaySound
                *ctx = saved;
                SwitchExtraModel(ctx, i, 2); // as MultiKartSelect::OnBackPress
            }
        }
        kp.aHeld = a;
        kp.bHeld = back;
        // Players 1-4's boxes stay in their Select state (group 0 anim 2) while their cursor is on them;
        // the page's activation sets 5-8's back to Free (0) after ActivateKartPlayers, and Update dims a
        // Free box (its +124). Back into Select whenever it is Free.
        const uint32_t groups = Memory::Read32(kp.updown + kButtonAnimGroups);
        if (IsGuestPointer(groups) && Memory::Read32(groups + 56) == 0) {
            KartBoxSelected(ctx, kp.updown);
        }
        ColourKartBox(ctx, kp.updown, 4 + i);
    }
    if (g_kart.holding && AllKartsPicked()) {
        ReleaseHeldKartNext(ctx);
    }
}
} // namespace

bool IsExtraVehicleControl(uint32_t control) {
    for (const KartPlayer& kp : g_kart.player) {
        if (kp.model != 0 && kp.model == control) {
            return true;
        }
    }
    return false;
}

// Page::InitControlGroup for the vehicle select being built: room for players 5-8's boxes and pictures.
bool EightViewMenuGrowKartGroup(CpuContext* ctx) {
    if (!g_kart.building || g_kart.grown) {
        return false;
    }
    g_kart.grown = true;
    g_kart.groupCount = ctx->gpr[4];
    ctx->gpr[4] += 2u * ExtraPlayers();
    return true;
}

// For eight_view_picks.cpp: players 5-8's vehicles from this page (all picked).
bool EightViewMenuExtraVehicles(std::array<uint32_t, 4>& out) {
    if (ExtraPlayers() == 0 || g_kart.page == 0 || !AllKartsPicked()) {
        return false;
    }
    for (uint32_t i = 0; i < 4; ++i) {
        const KartPlayer& kp = g_kart.player[i];
        out[i] = kp.count > 0 ? static_cast<uint32_t>(kp.karts[kp.index]) : 0u;
    }
    return true;
}

// Menu::LoadNextPageWithDelayById from the vehicle select: held while players 5-8 are still picking.
bool EightViewMenuHoldKartNext(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    if (ExtraPlayers() == 0 || page != g_kart.page || page == 0 || Memory::Read32(page + 4) != 129 || AllKartsPicked()) {
        return false;
    }
    g_kart.holding = true;
    g_kart.heldNext = ctx->gpr[4];
    g_kart.heldDelay = ctx->fpr[1].d;
    RT_LOGF("eight-view", "menu: players 1-4 have picked vehicles; waiting for players 5-%u%c", 4 + ExtraPlayers(), 10);
    return true;
}

// Pages::MultiKartSelect::OnInit(page) (USA 0x8082C7CC).
extern "C" void MultiKartSelect_OnInit_808496a4(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    const std::array<int32_t, 4> last = g_kart.lastKart;
    g_kart = {};
    g_kart.lastKart = last;
    // On unless MKW_EIGHT_VIEW_SHARED_KARTS=0 (then players 5-8 pick their vehicles and drift in a round
    // of their own, eight_view_picks.cpp).
    static const bool s_shared = std::getenv("MKW_EIGHT_VIEW_SHARED_KARTS") == nullptr ||
                                 std::strcmp(std::getenv("MKW_EIGHT_VIEW_SHARED_KARTS"), "0") != 0;
    g_kart.building = s_shared && InFiveToEightMenus() && !EightViewPicksRoundActive();
    MKW_GUEST_NEXT(808496A4)(ctx);
    const bool build = g_kart.building;
    g_kart.building = false;
    if (build) {
        g_kart.page = page;
        BuildKartControls(ctx, page);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x808496A4, MultiKartSelect_OnInit_808496a4, "MultiKartSelect_OnInit_808496a4");

// Pages::MultiKartSelect::OnActivate(page) (USA 0x8082CD4C).
extern "C" void MultiKartSelect_OnActivate_80849c24(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(80849C24)(ctx);
    if (page == g_kart.page && page != 0 && !EightViewPicksRoundActive()) {
        g_kart.holding = false;
        ActivateKartPlayers(ctx, page);
        LayOutKartPage(ctx, page);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80849C24, MultiKartSelect_OnActivate_80849c24, "MultiKartSelect_OnActivate_80849c24");

// Pages::MultiKartSelect::AfterControlUpdate(page) (USA 0x8082CEA8).
extern "C" void MultiKartSelect_AfterControlUpdate_80849d80(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(80849D80)(ctx);
    if (page == g_kart.page && page != 0 && !EightViewPicksRoundActive()) {
        LayOutKartPage(ctx, page);
        UpdateKartPlayers(ctx);
        if (std::getenv("MKW_TEST_KART_DIFF") != nullptr && g_kart.player[0].updown != 0) {
            // (test: player 1's vehicle box against player 5's, the fields that differ, once)
            static uint32_t s_frames = 0;
            if (++s_frames == 60) {
                auto diff = [](const char* what, uint32_t x, uint32_t y, uint32_t size) {
                    for (uint32_t o = 0; o < size; o += 4) {
                        const uint32_t vx = Memory::Read32(x + o), vy = Memory::Read32(y + o);
                        if (vx != vy && !(IsGuestPointer(vx) && IsGuestPointer(vy))) {
                            RT_LOGF("eight-view", "test: %s +%u: p1 %08X p5 %08X%c", what, o, vx, vy, 10);
                        }
                    }
                };
                const uint32_t u1 = page + 3472, u5 = g_kart.player[0].updown;
                diff("updown", u1, u5, 1480);
                diff("value", Memory::Read32(u1 + 532), Memory::Read32(u5 + 532), 1140);
                for (uint32_t g = 0; g < 4; ++g) {
                    const uint32_t g1 = Memory::Read32(u1 + 152) + g * 68, g5 = Memory::Read32(u5 + 152) + g * 68;
                    RT_LOGF("eight-view", "test: group %u anim p1 %u p5 %u%c", g, Memory::Read32(g1 + 56), Memory::Read32(g5 + 56), 10);
                }
            }
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80849D80, MultiKartSelect_AfterControlUpdate_80849d80,
                           "MultiKartSelect_AfterControlUpdate_80849d80");

// VehicleModelControl::OnUpdate / InitSelf / SetModelPositionOnAnim(control) (USA 0x80636E14 / 0x80636DA8
// / 0x8063722C): players 5-8's with their model bank in.
#define EIGHT_VIEW_VEHICLE_BANKED(pal, name)                                                    \
    extern "C" void name(CpuContext* ctx) {                                                     \
        const bool extra = IsExtraVehicleControl(ctx->gpr[3]);                                  \
        if (extra) {                                                                            \
            EightViewMenuModelsB(true);                                                         \
        }                                                                                       \
        MKW_GUEST_NEXT(pal)(ctx);                                                               \
        if (extra) {                                                                            \
            EightViewMenuModelsB(false);                                                        \
        }                                                                                       \
    }
// VehicleModelControl::OnUpdate (USA 0x80636E14) shows the picture only once the slot's kart is in
// (ModelRenderer block +8, i.e. renderer +92 + 12 * slot: ModelRenderer::PrepareParams sets it when
// MenuKartModelMgr::Load is done, in bank 1 for players 5-8). A player 5-8 without kart models (no heaps,
// or the load failed) gets the flag set anyway, so the picture shows their driver.
extern "C" void VehicleModelControl_OnUpdate_805f3cf8(CpuContext* ctx) {
    const bool extra = IsExtraVehicleControl(ctx->gpr[3]);
    if (!extra) {
        MKW_GUEST_NEXT(805F3CF8)(ctx);
        return;
    }
    EightViewMenuModelsB(true);
    const uint32_t slot = Memory::Read8(ctx->gpr[3] + 372) & 3u;
    if (g_bank.inRenderer != 0 && !ExtraKartShown(slot)) {
        Memory::Write8(g_bank.inRenderer + kRendererBlocks + slot * 12 + 8, 1);
    }
    MKW_GUEST_NEXT(805F3CF8)(ctx);
    EightViewMenuModelsB(false);
}
REGISTER_NATIVE_WRAPPER_AS(0x805F3CF8, VehicleModelControl_OnUpdate_805f3cf8, "VehicleModelControl_OnUpdate_805f3cf8");
EIGHT_VIEW_VEHICLE_BANKED(805F3C8C, VehicleModelControl_InitSelf_805f3c8c)
REGISTER_NATIVE_WRAPPER_AS(0x805F3C8C, VehicleModelControl_InitSelf_805f3c8c, "VehicleModelControl_InitSelf_805f3c8c");

// MenuModelMgr::RequestKartModel (USA 0x805B3568): with players 5-8's kart records banked it sets theirs;
// nothing while their bank is in without them (it would change players 1-4's).
extern "C" void MenuModelMgr_RequestKartModel_8059e580(CpuContext* ctx) {
    if (g_bank.in && !g_bank.karts) {
        return;
    }
    MKW_GUEST_NEXT(8059E580)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8059E580, MenuModelMgr_RequestKartModel_8059e580, "MenuModelMgr_RequestKartModel_8059e580");

// ArchiveMgr::GetKartArchiveFile(mgr, holder, name, ...) (USA 0x8053BE8C, called directly by
// MenuModelBRRESHandle::BindKartBRRES): while bank 1's MenuKartModelMgr::Update builds players 5-8's
// karts (record p = player 5+p), their files come from kart holder 4+p.
extern "C" void ArchiveMgr_GetKartArchiveFile_805413c8(CpuContext* ctx) {
    if (g_bank.loadingKarts && ctx->gpr[4] < 4) {
        ctx->gpr[4] += 4;
    }
    MKW_GUEST_NEXT(805413C8)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805413C8, ArchiveMgr_GetKartArchiveFile_805413c8, "ArchiveMgr_GetKartArchiveFile_805413c8");
