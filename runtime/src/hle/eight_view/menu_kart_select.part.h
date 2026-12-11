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
    ExtraSlot slot;         // input and whether picked (menu_extra_players.part.h)
};
struct KartScreen {
    uint32_t page = 0;
    bool building = false, grown = false;
    uint32_t groupCount = 0;
    uint32_t strings = 0; // a guest block with the layout names
    std::array<KartPlayer, kExtraLocals> player{};
    std::array<Place, kNativeLocals> baseBox{}; // players 1-4's boxes as built
    HeldNext next; // the page's way on, held while players 5-8 pick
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
                const BankScope bank(i / kNativeLocals); // (player 5+i: bank 1 for 5-8, bank 2 for 9-12; slot i % 4)
                EightViewMenuModelsB(true);
                ctx->gpr[3] = kp.model;
                ctx->gpr[4] = s + kStrModel;
                ctx->gpr[5] = i % kNativeLocals;
                MKW_GUEST_FUNC(805F3A50)(ctx); // VehicleModelControl::Load
                EightViewMenuModelsB(false);
            }
        }
    }
    *ctx = saved;
    for (uint32_t p = 0; p < kNativeLocals; ++p) {
        const uint32_t box = page + kKartPageBoxes + p * kKartBoxSize;
        g_kart.baseBox[p] = ReadPlace(box);
        const uint32_t updown = page + 3472 + p * kUpDownSize, text = page + 9392 + p * kTextValueSize;
        RT_LOGF("eight-view", "menu: vehicle box %u at %.1f,%.1f x%.2f; up-down %.1f,%.1f x%.2f; name %.1f,%.1f x%.2f%c", p + 1,
                g_kart.baseBox[p].x, g_kart.baseBox[p].y, g_kart.baseBox[p].sx, ReadPlace(updown).x, ReadPlace(updown).y,
                ReadPlace(updown).sx, ReadPlace(text).x, ReadPlace(text).y, ReadPlace(text).sx, 10);
    }
    RT_LOGF("eight-view", "menu: vehicle boxes for players 5-%u%c", kNativeLocals + extras, 10);
}

bool AllKartsPicked() {
    for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
        if (!g_kart.player[i].slot.picked) {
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

// Player 5+i's vehicles, as MultiKartSelect::FillPossibleKarts (USA 0x8082D520) lists player p's: karts
// 0-35 of the character's weight class that are unlocked (in battle only karts 0-2 and 18-20). The VS
// karts / bikes setting (SectionParams +116) isn't read there: only the CPUs' picker (USA 0x8082A584)
// follows it, so players 1-4 can pick either too.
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
        const BankScope bank(i / kNativeLocals);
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
    const uint32_t driver = GetBE32(Bank().driver.data() + i * 12 + 8); // (bank 1's slot i, swapped out)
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
    RT_LOGF("eight-view", "menu: player %u's driver off the old karts' animations%c", 5 + BankFirst() + i, 10);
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
    if (!Bank().karts || Bank().in || i >= kExtraLocals || character >= 24) {
        return false;
    }
    const uint32_t archives = Memory::Read32(kArchiveMgrPtr);
    const uint32_t karts = Memory::Read32(Bank().mgr + 24);
    const uint32_t heap = Bank().kartHeap[i];
    if (!IsGuestPointer(archives) || !IsGuestPointer(karts) || heap == 0 || Bank().kartBuffer == 0) {
        return false;
    }
    // Bank 1's driver slot i must be this character: MenuKartModelMgr::Load lists the 12 vehicles from it.
    if (GetBE32(Bank().driver.data() + i * 12) != character) {
        RT_LOGF("eight-view", "menu: player %u's driver slot isn't character %u; no kart models%c", 5 + BankFirst() + i, character, 10);
        return false;
    }
    const bool battle = CallInt(ctx, MKW_GADDR(80860A8C), 0) != 0; // IsBattle
    const uint32_t type = battle ? 0u : 2u;
    if (Bank().kartCharacter[i] == static_cast<int32_t>(character) && Bank().kartType[i] == type) {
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
    PutBE32(Bank().kart.data() + i * 16, 0); // (its models' array is in the heap below)
    uint8_t* loader = Bank().loader.data() + i * 24;
    PutBE32(loader + 12, 3); // loading
    Bank().kartCharacter[i] = -1;
    // Kart holder 4+i for bank 1 (players 5-8), 8+i for bank 2 (players 9-12): the ArchiveMgr has 12 (the race's
    // racers), all free in the menus past players 1-4's.
    static_assert(kNativeLocals * (1 + kExtraBanks) <= kMaxLocals, "a kart holder per player");
    const uint32_t holder = archives + kKartHolders + kKartHolderSize * (kNativeLocals + BankFirst() + i);
    ctx->gpr[3] = holder;
    MKW_GUEST_FUNC(8052A800)(ctx); // ArchivesHolder::HasArchives
    const bool had = (ctx->gpr[3] & 0xFF) != 0;
    *ctx = saved;
    if (had) {
        ctx->gpr[3] = holder;
        MKW_GUEST_FUNC(8052AA88)(ctx); // ArchivesHolder::UnmountArchives
        *ctx = saved;
    }
    for (uint32_t h : {heap, Bank().kartBuffer}) {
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
    ctx->gpr[6] = Bank().kartBuffer;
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
    Bank().kartCharacter[i] = ok ? static_cast<int32_t>(character) : -1;
    Bank().kartType[i] = type;
    RT_LOGF("eight-view", "menu: player %u's karts (%s) %s in %.1f ms (archive %.1f)%c", 5 + BankFirst() + i, path,
            ok ? "loaded" : "NOT loaded", MenuNowMs() - startMs, loadedMs - loadMs, 10);
    return ok;
}

// Player 5+i's kart models are in (their bank's slot i % 4).
bool ExtraKartShown(uint32_t i) {
    if (i >= kExtraLocals) {
        return false;
    }
    const BankScope bank(i / kNativeLocals);
    return Bank().karts && Bank().kartCharacter[i % kNativeLocals] >= 0;
}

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
    std::array<uint32_t, kExtraLocals> characters{};
    if (!EightViewPicksAllDone(ExtraPick::kCharacter, &characters)) {
        if (EnvSwitches::Get("MKW_TEST_JUMP_PAGE") == nullptr) {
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
            const BankScope bank(i / kNativeLocals);
            LoadExtraKart(ctx, i % kNativeLocals, characters[i]); // (nothing when this character's are already in)
        }
        RT_LOGF("eight-view", "menu: player %u (character %u) has %u vehicles%c", 5 + i, characters[i], kp.count, 10);
        if (kp.count == 0) {
            continue; // (an empty list would loop forever in UpDownControl)
        }
        kp.index = 0;
        const int32_t last = EightViewPickLast(ExtraPick::kVehicle, i);
        for (uint32_t k = 0; k < kp.count; ++k) {
            if (kp.karts[k] == last) {
                kp.index = k;
            }
        }
        ResetExtraSlot(kp.slot);
        const CpuContext saved = *ctx;
        ctx->gpr[3] = kp.updown;
        ctx->gpr[4] = 0; // no player of the page's cursor manager drives it
        MKW_GUEST_FUNC(8063F160)(ctx); // UpDownControl::SetPlayerBitfield
        ctx->gpr[3] = kp.updown;
        ctx->gpr[4] = kp.count;
        ctx->gpr[5] = kp.index;
        MKW_GUEST_FUNC(8063F0C0)(ctx); // UpDownControl::SelectInitial
        *ctx = saved;
        Memory::Write32(kp.updown + 524, i); // (the player its sounds play for: 5+i with 1+i's table)
        Memory::Write8(kp.updown + 529, 1);  // active
        KartBoxSelected(ctx, kp.updown);
        ShowExtraKart(ctx, i);
    }
}

// A control's children (its ControlGroup at +104: controls at +0, count +16) placed again from their own
// places against it, as UIControl::PositionFromBasePosition does (child +28.. = parent +28.. + child
// +4.. * parent scale +40/+44), all the way down. Moving a box doesn't move what's in it otherwise.
void PlaceChildren(uint32_t control, uint32_t depth) {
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
// ---- The cards (EightViewCardFor, eight_view_layout.h): vehicle, drift and course selects --------------------
// One kart picture size in the card's picture box for all three pages, so a player's kart doesn't move or resize
// from page to page: the vehicle select's kart fitted to the box by the biggest karts' measured bounds
// (EightViewFitScale, kCardKartW/H). The drift and course selects draw the same kart 77/83 as big at the same
// scale, so they use this times 83/77.
float CardKartScale(EightViewCard& c) {
    return EightViewCardFitFigure(c, kCardKartW, kCardKartH); // (and the picture box narrowed to the kart)
}
constexpr float kDriftKartToVehicle = 83.0f / 77.0f;
// A picture control (its model_null pane at the picture's spot, which the game moves there) placed so the picture
// shows at (x, y) at scale k. `pane` caches the pane; before the game has moved it (0, 0), `fallbackX/Y` is used.
void PlaceCardPicture(CpuContext* ctx, uint32_t model, uint32_t& pane, float x, float y, float k, float fallbackX,
                      float fallbackY) {
    if (!IsGuestPointer(model)) {
        return;
    }
    if (pane == 0) {
        pane = ModelNullPane(ctx, model);
    }
    float paneX = fallbackX, paneY = fallbackY;
    if (pane != 0) {
        const float px = Memory::ReadFloat32(pane + 44), py = Memory::ReadFloat32(pane + 48);
        if (px != 0.0f || py != 0.0f) {
            paneX = px;
            paneY = py;
        }
    }
    SetPos(model, x - k * paneX, y - k * paneY, k, k);
}

// The vehicle select on the cards: the kart (with its driver) in the picture box; the vehicle's name in the rest,
// the game's two arrows either side of it (user, Dec 11, 2026: the name to the right of the kart, as the drift
// buttons, so the kart can be bigger). At the game's size the kart picture draws 1.17 times the drift select's
// (as tall as a 83-unit-wide drift kart) and 48 units below its model_null; the name label is 132 x 36, each arrow
// 32 x 73 (at its own x0.75). Measured from captures and the box's parts, Dec 11, 2026.
struct KartCardPanes {
    uint32_t page = 0;
    std::array<uint32_t, kMaxLocals> pane{};
};
KartCardPanes g_kartCards;
uint32_t g_kartCardCalls = 0;
void LayOutKartPageCards(CpuContext* ctx, uint32_t page) {
    constexpr float kNameW = 132.0f, kNameH = 36.0f, kArrowW = 32.0f, kArrowH = 73.0f;
    constexpr float kPictureDown = 48.0f;
    if (g_kartCards.page != page) {
        g_kartCards = {};
        g_kartCards.page = page;
        g_kartCardCalls = 0;
    }
    ++g_kartCardCalls;
    const uint32_t players = kNativeLocals + ExtraPlayers();
    const uint32_t models = Memory::Read32(page + kKartPageModels);
    for (uint32_t p = 0; p < players && p < kMaxLocals; ++p) {
        const Place& base = g_kart.baseBox[p % kNativeLocals];
        EightViewCard c;
        if (!base.set || !EightViewCardFor(players, p, MenuLayerHalfWidth(), c, EightViewCardInnerKarts())) {
            continue;
        }
        const float kartScale = CardKartScale(c);
        const uint32_t box = p < kNativeLocals ? page + kKartPageBoxes + p * kKartBoxSize : g_kart.player[p - kNativeLocals].box;
        if (IsGuestPointer(box)) {
            // The name and the arrows either side of it all as tall as the card's box (user, Dec 11, 2026: big and
            // easy to read on a TV): name scale f, arrows fa = f * name height / arrow height; fitted to the area.
            constexpr float kGap = 2.0f;
            const float f = std::min(c.innerH / kNameH, (c.textW - 2.0f * kGap) / (kNameW + 2.0f * kArrowW * kNameH / kArrowH));
            const float fa = f * kNameH / kArrowH;
            const float arrowW = fa * kArrowW;
            SetPos(box, c.textX, c.cy, f * base.sx, f * base.sy);
            PlaceChildren(box);
            // The box holds one up-down control (at its middle), which holds the two arrows (+-90, +30, at x0.75)
            // and the name (0, -45): the name goes to the area's middle, the arrows to its ends, level with it.
            const uint32_t group = box + 104, controls = Memory::Read32(group), n = Memory::Read32(group + 16);
            for (uint32_t i = 0; IsGuestPointer(controls) && i < n && i < 8; ++i) {
                const uint32_t child = Memory::Read32(controls + i * 4);
                if (!IsGuestPointer(child)) {
                    continue;
                }
                const uint32_t parts = Memory::Read32(child + 104), pn = Memory::Read32(child + 104 + 16);
                for (uint32_t j = 0; IsGuestPointer(parts) && j < pn && j < 8; ++j) {
                    const uint32_t part = Memory::Read32(parts + j * 4);
                    if (!IsGuestPointer(part)) {
                        continue;
                    }
                    const float lx = Memory::ReadFloat32(part + 4), ly = Memory::ReadFloat32(part + 8);
                    if (std::fabs(lx) > 50.0f) { // an arrow
                        const float side = lx < 0.0f ? -1.0f : 1.0f;
                        Memory::WriteFloat32(part + 28, c.textX + side * (f * kNameW / 2.0f + kGap + arrowW / 2.0f));
                        Memory::WriteFloat32(part + 32, c.cy);
                        Memory::WriteFloat32(part + 40, Memory::ReadFloat32(part + 16) * fa * base.sx);
                        Memory::WriteFloat32(part + 44, Memory::ReadFloat32(part + 20) * fa * base.sy);
                        PlaceChildren(part);
                    } else if (ly < -20.0f) { // the name
                        Memory::WriteFloat32(part + 28, c.textX);
                        Memory::WriteFloat32(part + 32, c.cy);
                        PlaceChildren(part);
                    }
                }
            }
        }
        if (IsGuestPointer(box) && p >= kNativeLocals && g_kartCardCalls % 40 == 0 && g_kartCardCalls <= 320) {
            const KartPlayer& kq = g_kart.player[p - kNativeLocals];
            const uint32_t groups = IsGuestPointer(kq.updown) ? Memory::Read32(kq.updown + kButtonAnimGroups) : 0;
            const uint32_t root = IsGuestPointer(kq.updown) ? Memory::Read32(kq.updown + kCtrlRootPane) : 0;
            RT_LOGF("eight-view", "cards: call %u p%u picked %d b529 %u f124 %.2f group0 %u pane %08X box at %.1f,%.1f x%.2f%c", g_kartCardCalls,
                    p + 1, static_cast<int>(kq.slot.picked), IsGuestPointer(kq.updown) ? Memory::Read8(kq.updown + 529) : 9u,
                    IsGuestPointer(kq.updown) ? Memory::ReadFloat32(kq.updown + 124) : -1.0f,
                    IsGuestPointer(groups) ? Memory::Read32(groups + 56) : 99u, IsGuestPointer(root) ? Memory::Read32(root + 0xB8) : 0u,
                    Memory::ReadFloat32(box + 28), Memory::ReadFloat32(box + 32), Memory::ReadFloat32(box + 40), 10);
        }
        if (false && IsGuestPointer(box) && g_kartCardCalls == 60 && p >= 4 && p <= 7) { // (diagnosis: the names missing)
            const uint32_t controls = Memory::Read32(box + 104), n = Memory::Read32(box + 104 + 16);
            const auto paneState = [](uint32_t control) -> uint32_t {
                const uint32_t root = Memory::Read32(control + kCtrlRootPane);
                return IsGuestPointer(root) ? Memory::Read32(root + 0xB8) : 0xDEADu;
            };
            RT_LOGF("eight-view", "cards: p%u box %08X at %.1f,%.1f x%.2f children %u pane %08X picked %d b128 %u%c", p + 1, box,
                    Memory::ReadFloat32(box + 28), Memory::ReadFloat32(box + 32), Memory::ReadFloat32(box + 40), n, paneState(box),
                    p >= kNativeLocals ? static_cast<int>(g_kart.player[p - kNativeLocals].slot.picked) : -1, Memory::Read8(box + 128), 10);
            for (uint32_t i = 0; IsGuestPointer(controls) && i < n && i < 8; ++i) {
                const uint32_t child = Memory::Read32(controls + i * 4);
                if (!IsGuestPointer(child)) {
                    continue;
                }
                const uint32_t parts = Memory::Read32(child + 104), pn = Memory::Read32(child + 104 + 16);
                RT_LOGF("eight-view", "cards:  child %u %08X pane %08X b128 %u b529 %u alpha %.2f %.2f parts %u%c", i, child, paneState(child),
                        Memory::Read8(child + 128), Memory::Read8(child + 529), Memory::ReadFloat32(child + 52),
                        Memory::ReadFloat32(child + 56), pn, 10);
                for (uint32_t j = 0; IsGuestPointer(parts) && j < pn && j < 8; ++j) {
                    const uint32_t part = Memory::Read32(parts + j * 4);
                    if (IsGuestPointer(part)) {
                        RT_LOGF("eight-view", "cards:   part %u %08X pane %08X b128 %u w48 %08X w52 %08X w56 %08X w60 %08X w64 %08X w68 %08X w72 %08X%c", j,
                                part, paneState(part), Memory::Read8(part + 128), Memory::Read32(part + 48), Memory::Read32(part + 52),
                                Memory::Read32(part + 56), Memory::Read32(part + 60), Memory::Read32(part + 64), Memory::Read32(part + 68),
                                Memory::Read32(part + 72), 10);
                    }
                }
            }
        }
        const uint32_t model = p < kNativeLocals ? (IsGuestPointer(models) ? models + p * kVehicleModelSize : 0) : g_kart.player[p - kNativeLocals].model;
        // (A player 5-12 without kart models shows their driver standing: a little smaller.)
        const float k = kartScale;
        const float km = p < kNativeLocals || ExtraKartShown(p - kNativeLocals) ? k : k * 0.75f;
        PlaceCardPicture(ctx, model, g_kartCards.pane[p], c.pictureX, c.cy + kPictureDown * km, km, base.x, base.y);
    }
}

void LayOutKartPage(CpuContext* ctx, uint32_t page) {
    if (EightViewCardsOn()) {
        LayOutKartPageCards(ctx, page);
        return;
    }
    // For now (MVP) the drift select's two columns (left 1, 3, 5, 7; right 2, 4, 6, 8), each player's box
    // and picture together as in the game's own cells; the middle-of-the-screen grid is for later.
    const EightViewLayoutTuning& t = EightViewLayoutTuningNow();
    const uint32_t players = kNativeLocals + ExtraPlayers();
    const uint32_t rows = (players + 1) / 2;
    const float pitch = (t.bandTop - t.bandBottom) / static_cast<float>(rows);
    constexpr float kFourPlayerPitch = 155.0f; // the game's 4-player rows (boxes at 70 and -85)
    float k = std::min(t.kartScale, pitch / kFourPlayerPitch);
    // MKW_VEHICLE_GRID=1 (opt-in, Dec 11, 2026, for the user's pictures): the game's own 4-player 2x2 grid grown to
    // C columns x R rows across the middle (players in reading order, as 1 2 / 3 4; a short last row centred), at
    // the biggest size both ways allow: 3x2 for 5-6 players, 3x3 for 7-9, 4x3 for 10-12. About twice the side
    // columns' size at 9-12 players.
    static const bool s_grid = [] {
        const char* v = EnvSwitches::Get("MKW_VEHICLE_GRID");
        return v != nullptr && std::strcmp(v, "0") != 0;
    }();
    constexpr float kFourPlayerCellW = 250.0f; // the game's boxes are 240 apart with arrows (+5 each side)
    uint32_t gridCols = 0, gridRows = 0;
    if (s_grid) {
        const float width = 2.0f * (304.0f + SideColumnsOut()) - 2.0f * 20.0f;
        const float height = t.bandTop - t.bandBottom;
        float best = 0.0f;
        for (uint32_t c = 2; c <= 4; ++c) {
            const uint32_t r = (players + c - 1) / c;
            const float kc = std::min({t.kartScale, height / static_cast<float>(r) / kFourPlayerPitch, width / static_cast<float>(c) / kFourPlayerCellW});
            if (kc > best + 0.001f) {
                best = kc;
                gridCols = c;
                gridRows = r;
            }
        }
        k = best;
        RT_LOGF("eight-view", "menu: vehicle grid %ux%u for %u players at %.2f of the 4-player size%c", gridCols, gridRows, players, k, 10);
    }
    const uint32_t models = Memory::Read32(page + kKartPageModels);
    for (uint32_t p = 0; p < players && p < kMaxLocals; ++p) {
        const Place& base = g_kart.baseBox[p % kNativeLocals];
        if (!base.set) {
            continue;
        }
        float nx = (p % 2 == 0 ? -1.0f : 1.0f) * (t.kartColumnStep + SideColumnsOut());
        float ny = t.bandTop - pitch * (static_cast<float>(p / 2) + 0.5f) + t.kartRowLift - 20.0f; // (as playtested)
        if (gridCols != 0) {
            const uint32_t row = p / gridCols, col = p % gridCols;
            const uint32_t inRow = std::min(gridCols, players - row * gridCols);
            const float cellW = k * kFourPlayerCellW, rowPitch = (t.bandTop - t.bandBottom) / static_cast<float>(gridRows);
            nx = (static_cast<float>(col) - (static_cast<float>(inRow) - 1.0f) / 2.0f) * cellW;
            ny = t.bandTop - rowPitch * (static_cast<float>(row) + 0.5f) + t.kartRowLift - 20.0f;
        }
        const uint32_t box = p < kNativeLocals ? page + kKartPageBoxes + p * kKartBoxSize : g_kart.player[p - kNativeLocals].box;
        if (IsGuestPointer(box)) {
            SetPos(box, nx, ny, k * base.sx, k * base.sy);
            PlaceChildren(box);
        }
        const uint32_t model = p < kNativeLocals ? (IsGuestPointer(models) ? models + p * kVehicleModelSize : 0) : g_kart.player[p - kNativeLocals].model;
        if (IsGuestPointer(model)) {
            // A player 5-8 without kart models shows their driver standing: taller than a kart
            // picture, so a little smaller, about the box's middle.
            const float km = p < kNativeLocals || ExtraKartShown(p - kNativeLocals) ? k : k * 0.75f;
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

void UpdateKartPlayers(CpuContext* ctx) {
    for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
        KartPlayer& kp = g_kart.player[i];
        if (kp.updown == 0 || kp.count == 0) {
            continue;
        }
        const ExtraStep step = ReadExtraStep(i, kp.slot, true);
        bool moved = false;
        if (step.tick && !kp.slot.picked) {
            const CpuContext saved = *ctx;
            ctx->gpr[3] = kp.updown;
            ctx->gpr[4] = i; // the sound's player (5+i with 1+i's table)
            if (step.dirBits == 4u) {
                MKW_GUEST_FUNC(8063FB64)(ctx); // UpDownControl::HandleRightPress
            } else {
                MKW_GUEST_FUNC(8063FC90)(ctx); // UpDownControl::HandleLeftPress
            }
            *ctx = saved;
            kp.index = Memory::Read32(kp.updown + 516) % kp.count;
            ShowExtraKart(ctx, i);
            moved = true;
            ExtraMoved(kp.slot, step);
        }
        const ExtraPress press = ExtraButtons(kp.slot, step, moved);
        if (press.a && !kp.slot.picked) {
            kp.slot.picked = true;
            EightViewPickSet(ExtraPick::kVehicle, i, static_cast<uint32_t>(kp.karts[kp.index]));
            Memory::Write8(kp.updown + 529, 0);
            ExtraSound(ctx, kp.updown, 8, i); // the click, as UpDownControl::HandleClick plays it
            // As MultiKartSelect::OnUpDownClick for players 1-4: the character's vehicle voice
            // (USA 0x80863F58 -> 0x80864038(soundMgr, 1, character, player)) and the model's state 3
            // (the kart's spin).
            PlayPickVoice(ctx, kp.character, i % kNativeLocals, 1);
            SwitchExtraModel(ctx, i, 3);
            RT_LOGF("eight-view", "menu: player %u picks vehicle %d%c", 5 + i, kp.karts[kp.index], 10);
        } else if (press.b && kp.slot.picked) {
            kp.slot.picked = false;
            EightViewPickUndo(ExtraPick::kVehicle, i);
            Memory::Write8(kp.updown + 529, 1);
            ExtraSound(ctx, kp.updown, 6, i);
            SwitchExtraModel(ctx, i, 2); // as MultiKartSelect::OnBackPress
        }
        // (B with nothing picked does nothing, as for players 2-4: MultiKartSelect::OnBackPress goes
        // back a page only for player 1.)
        // Players 1-4's boxes stay in their Select state (group 0 anim 2) while their cursor is on them;
        // the page's activation sets 5-8's back to Free (0) after ActivateKartPlayers, and Update dims a
        // Free box (its +124). Back into Select whenever it is Free.
        const uint32_t groups = Memory::Read32(kp.updown + kButtonAnimGroups);
        if (IsGuestPointer(groups) && Memory::Read32(groups + 56) == 0) {
            KartBoxSelected(ctx, kp.updown);
        }
        ColourKartBox(ctx, kp.updown, kNativeLocals + i);
    }
    TestLogGamePicks(ctx, g_kart.page, "vehicles");
    SoloPicks(ctx, g_kart.page, false, [](uint32_t i) { return g_kart.player[i].slot.picked; });
    UpdateHeldNext(g_kart.next, ctx, AllKartsPicked(), "vehicles", [] {});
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
// The model bank of one of the vehicle select's extra pictures (players 9-12's: bank 2), else 0.
uint32_t VehicleControlBank(uint32_t control) {
    for (uint32_t i = 0; i < g_kart.player.size(); ++i) {
        if (g_kart.player[i].model != 0 && g_kart.player[i].model == control) {
            return i / kNativeLocals;
        }
    }
    return 0;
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

// Menu::LoadNextPageWithDelayById from the vehicle select: held while players 5-8 are still picking.
bool EightViewMenuHoldKartNext(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    if (ExtraPlayers() == 0 || page != g_kart.page || !IsPage(page, mkw::page::kMultiKartSelect) || AllKartsPicked()) {
        return false;
    }
    HoldNext(g_kart.next, ctx, HeldKind::kWithDelay);
    RT_LOGF("eight-view", "menu: players 1-4 have picked vehicles; waiting for players 5-%u%c", kNativeLocals + ExtraPlayers(), 10);
    return true;
}

// Pages::MultiKartSelect::OnInit(page) (USA 0x8082C7CC).
extern "C" void MultiKartSelect_OnInit_808496a4(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    g_kart = {};
    // On unless MKW_EIGHT_VIEW_SHARED_KARTS=0 (then players 5-8 pick their vehicles and drift in a round
    // of their own, eight_view_picks.cpp).
    static const bool s_shared = EnvSwitches::Get("MKW_EIGHT_VIEW_SHARED_KARTS") == nullptr ||
                                 std::strcmp(EnvSwitches::Get("MKW_EIGHT_VIEW_SHARED_KARTS"), "0") != 0;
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
        g_kart.next = {};
        EightViewPicksNewPass(ExtraPick::kVehicle); // everyone picks again, as players 1-4 do
        ActivateKartPlayers(ctx, page);
        LayOutKartPage(ctx, page);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80849C24, MultiKartSelect_OnActivate_80849c24, "MultiKartSelect_OnActivate_80849c24");

// Pages::MultiKartSelect::AfterControlUpdate(page) (USA 0x8082CEA8).
extern "C" void MultiKartSelect_AfterControlUpdate_80849d80(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(80849D80)(ctx);
    KeepExtrasHiddenInRound();
    if (page == g_kart.page && page != 0 && !EightViewPicksRoundActive()) {
        LayOutKartPage(ctx, page);
        UpdateKartPlayers(ctx);
        if (EnvSwitches::Get("MKW_TEST_KART_DIFF") != nullptr && g_kart.player[0].updown != 0) {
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
    SoloPicksNoExtras(ctx, page, false);
}
REGISTER_NATIVE_WRAPPER_AS(0x80849D80, MultiKartSelect_AfterControlUpdate_80849d80,
                           "MultiKartSelect_AfterControlUpdate_80849d80");

// VehicleModelControl::OnUpdate / InitSelf / SetModelPositionOnAnim(control) (USA 0x80636E14 / 0x80636DA8
// / 0x8063722C): players 5-8's with their model bank in.
#define EIGHT_VIEW_VEHICLE_BANKED(pal, name)                                                    \
    extern "C" void name(CpuContext* ctx) {                                                     \
        const bool extra = IsExtraVehicleControl(ctx->gpr[3]);                                  \
        const BankScope bank(VehicleControlBank(ctx->gpr[3]));                                  \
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
    const BankScope bank(VehicleControlBank(ctx->gpr[3]));
    EightViewMenuModelsB(true);
    const uint32_t slot = Memory::Read8(ctx->gpr[3] + 372) & 3u;
    if (Bank().inRenderer != 0 && !ExtraKartShown(BankFirst() + slot)) {
        Memory::Write8(Bank().inRenderer + kRendererBlocks + slot * 12 + 8, 1);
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
    if (Bank().in && !Bank().karts) {
        return;
    }
    MKW_GUEST_NEXT(8059E580)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8059E580, MenuModelMgr_RequestKartModel_8059e580, "MenuModelMgr_RequestKartModel_8059e580");

// ArchiveMgr::GetKartArchiveFile(mgr, holder, name, ...) (USA 0x8053BE8C, called directly by
// MenuModelBRRESHandle::BindKartBRRES): while bank 1's MenuKartModelMgr::Update builds players 5-8's
// karts (record p = player 5+p), their files come from kart holder 4+p.
extern "C" void ArchiveMgr_GetKartArchiveFile_805413c8(CpuContext* ctx) {
    if (Bank().loadingKarts && ctx->gpr[4] < kNativeLocals) {
        ctx->gpr[4] += kNativeLocals + BankFirst(); // (bank 1: holders 4-7; bank 2: 8-11)
    }
    MKW_GUEST_NEXT(805413C8)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805413C8, ArchiveMgr_GetKartArchiveFile_805413c8, "ArchiveMgr_GetKartArchiveFile_805413c8");
