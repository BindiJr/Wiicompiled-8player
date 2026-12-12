// Part of eight_view_menu.cpp: character select: name tags, 8-player layout, players 5-8 on the roster.
// Included once from eight_view_menu.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_menu.cpp above the includes.

// ---- Part 2b: players 5-8's name tags on the character select -------------------------------------
// Players 1-4's name tags are CharaName controls (376 bytes, +372 the player, coloured from it
// through GetHudSlotIdColor) in an array at page +2320, loaded from "CharacterSelectName" with the
// variant "CharacterSelectName<n>P4" and set to the hovered character's name (message
// 0x8081B874(character, 1) with a Text::Info, then (character, 0)). Players 5-8 get four more, built
// the same way while the page is built (room made in its control group), each under player 1-4's
// tag of the same column, in their colours. (Their 3D models are not shown: the menu's model
// manager has 4 driver slots.)
namespace {
constexpr uint32_t kCharaNameSize = 376;
constexpr uint32_t kCharaNamePlayer = 372;
constexpr uint32_t kCharSelectNames = 2320;
struct CharacterNames {
    uint32_t page = 0;
    bool building = false;
    bool groupGrown = false;
    uint32_t groupCount = 0; // the page's own control count (extras go after it)
    uint32_t loadDir = 0, loadFile = 0;
    std::array<uint32_t, kExtraLocals> tag{};
    std::array<int32_t, kExtraLocals> shownCharacter = FilledArray<int32_t, kExtraLocals>(-1);
    uint32_t modelName = 0;              // DriverModelControl::Load's control name, captured
    std::array<uint32_t, kExtraLocals> model{};     // players 5-8's 3D model controls
    std::array<int32_t, kExtraLocals> modelCharacter = FilledArray<int32_t, kExtraLocals>(-1);
};
CharacterNames g_names;

// Where player 5+i's tag goes: 34 units under player 1+i's.
float NameRowOffset() {
    return 34.0f;
}

// Players 1+i and 5+i share player 1+i's model panel, side by side (5-8 toward the middle of the
// screen), each a little smaller (dx: units from the panel's middle).
struct ModelPair {
    float dx = 24.0f, scale = 0.8f, outward = 46.0f; // outward: the pair's middle, toward the screen edge
};
ModelPair ModelPairLook() {
    return ModelPair{};
}

void SetNameTag(CpuContext* ctx, uint32_t i, uint32_t character) {
    const uint32_t tag = g_names.tag[i];
    if (!IsGuestPointer(tag) || g_names.shownCharacter[i] == static_cast<int32_t>(character)) {
        return;
    }
    g_names.shownCharacter[i] = static_cast<int32_t>(character);
    const CpuContext saved = *ctx;
    const uint32_t info = (ctx->gpr[1] - 0x400u) & ~0xFu;
    ctx->gpr[1] = info - 0x100u;
    ctx->gpr[3] = info;
    MKW_GUEST_FUNC(805CD94C)(ctx); // Text::Info::__ct
    ctx->gpr[3] = character;
    ctx->gpr[4] = 1;
    MKW_GUEST_FUNC(80833774)(ctx); // the character's name message
    ctx->gpr[4] = ctx->gpr[3];
    ctx->gpr[3] = tag;
    ctx->gpr[5] = info;
    MKW_GUEST_FUNC(8063DDB4)(ctx); // LayoutUIControl::SetMessage
    ctx->gpr[3] = character;
    ctx->gpr[4] = 0;
    MKW_GUEST_FUNC(80833774)(ctx);
    ctx->gpr[4] = ctx->gpr[3];
    ctx->gpr[3] = tag;
    ctx->gpr[5] = 0;
    MKW_GUEST_FUNC(8063DDB4)(ctx);
    *ctx = saved;
}

// Players 5-8's 3D models: DriverModelControls (392 bytes, +372 the model slot) like players 1-4's
// (array at page +2324), drawing models 4-7 of the menu's model set, which is built for N players
// (ModelRenderer_OnInit below).
constexpr uint32_t kDriverModelSize = 392;
constexpr uint32_t kDriverModelSlot = 372;
constexpr uint32_t kCharSelectModels = 2324;

void BuildExtraModels(CpuContext* ctx, uint32_t page) {
    const uint32_t extras = ExtraPlayers();
    const uint32_t models = Memory::Read32(page + kCharSelectModels);
    if (extras == 0 || g_names.modelName == 0 || !IsGuestPointer(models)) {
        RT_LOGF("eight-view", "menu: players 5-8's models not built%c", 10);
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[1] = ((ctx->gpr[1] - 0x300u) & ~0xFu) - 0x100u;
    for (uint32_t i = 0; i < extras; ++i) {
        ctx->gpr[3] = kDriverModelSize;
        MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
        const uint32_t control = ctx->gpr[3];
        if (!IsGuestPointer(control)) {
            break;
        }
        ctx->gpr[3] = control;
        MKW_GUEST_FUNC(805F3248)(ctx); // DriverModelControl::__ct
        ctx->gpr[3] = page;
        ctx->gpr[4] = g_names.groupCount + extras + i;
        ctx->gpr[5] = control;
        ctx->gpr[6] = 0;
        MKW_GUEST_FUNC(8060246C)(ctx); // Page::AddControl
        ctx->gpr[3] = control;
        ctx->gpr[4] = g_names.modelName;
        const uint32_t slot = i % kNativeLocals; // (player 5+i: bank 1 for 5-8, bank 2 for 9-12)
        ctx->gpr[5] = slot; // placed as player 1+slot's (its layout variant), moved below
        MKW_GUEST_NEXT(805F32DC)(ctx); // DriverModelControl::Load
        Memory::Write8(control + kDriverModelSlot, static_cast<uint8_t>(slot)); // slot of its bank's manager
        const uint32_t above = models + slot * kDriverModelSize; // player 1+slot's
        const float x0 = Memory::ReadFloat32(above + kControlPos);
        const float y = Memory::ReadFloat32(above + kControlPos + 4);
        const float scale = ModelPairLook().scale;
        const float sx = Memory::ReadFloat32(above + kControlPos + 0xC) * scale;
        const float sy = Memory::ReadFloat32(above + kControlPos + 0x10) * scale;
        SetPos(control, x0, y, sx, sy); // (then placed by the 8-player layout)
        g_names.model[i] = control;
    }
    *ctx = saved;
    RT_LOGF("eight-view", "menu: models for players 5-%u%c", kNativeLocals + extras, 10);
}

// The model bank calls go to (menu_models.part.h, below: BankScope): players 9-12's are bank 2.
uint32_t SelectModelBank(uint32_t bank); // returns the previous one
struct ModelBankScope {
    uint32_t previous;
    explicit ModelBankScope(uint32_t bank) : previous(SelectModelBank(bank)) {}
    ~ModelBankScope() { SelectModelBank(previous); }
    ModelBankScope(const ModelBankScope&) = delete;
    ModelBankScope& operator=(const ModelBankScope&) = delete;
};

void SetModel(CpuContext* ctx, uint32_t i, uint32_t character) {
    const uint32_t control = g_names.model[i];
    if (!IsGuestPointer(control) || g_names.modelCharacter[i] == static_cast<int32_t>(character)) {
        return;
    }
    g_names.modelCharacter[i] = static_cast<int32_t>(character);
    const CpuContext saved = *ctx;
    ctx->gpr[3] = control;
    ctx->gpr[4] = character;
    {
        const ModelBankScope bank(i / kNativeLocals);
        EightViewMenuModelsB(true); // the request goes to the player's model bank
        MKW_GUEST_FUNC(805F3494)(ctx); // DriverModelControl::RequestModel
        EightViewMenuModelsB(false);
    }
    *ctx = saved;
    Memory::Write8(control + 128, 0); // as the game does after a request
}

void BuildExtraNameTags(CpuContext* ctx, uint32_t page) {
    const uint32_t extras = ExtraPlayers();
    const uint32_t names = Memory::Read32(page + kCharSelectNames);
    if (extras == 0 || g_names.loadFile == 0 || !IsGuestPointer(names) || !g_names.groupGrown) {
        RT_LOGF("eight-view", "menu: players 5-8's name tags not built%c", 10);
        return;
    }
    const CpuContext saved = *ctx;
    const uint32_t scratch = (ctx->gpr[1] - 0x300u) & ~0xFu; // loader object and variant name
    const uint32_t loader = scratch;
    const uint32_t variant = scratch + 0x40;
    ctx->gpr[1] = scratch - 0x100u;
    for (uint32_t i = 0; i < extras; ++i) {
        ctx->gpr[3] = kCharaNameSize;
        MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
        const uint32_t tag = ctx->gpr[3];
        if (!IsGuestPointer(tag)) {
            break;
        }
        ctx->gpr[3] = tag;
        MKW_GUEST_FUNC(8083D840)(ctx); // CharaName::__ct
        Memory::Write32(tag + kCharaNamePlayer, kNativeLocals + i);
        ctx->gpr[3] = page;
        ctx->gpr[4] = g_names.groupCount + i;
        ctx->gpr[5] = tag;
        ctx->gpr[6] = 0;
        MKW_GUEST_FUNC(8060246C)(ctx); // Page::AddControl
        char name[32];
        std::snprintf(name, sizeof(name), "CharacterSelectName%uP4", i + 1);
        for (uint32_t c = 0; c < sizeof(name); ++c) {
            Memory::Write8(variant + c, static_cast<uint8_t>(name[c]));
        }
        Memory::Write32(loader, tag);
        ctx->gpr[3] = loader;
        ctx->gpr[4] = g_names.loadDir;
        ctx->gpr[5] = g_names.loadFile;
        ctx->gpr[6] = variant;
        ctx->gpr[7] = 0;
        MKW_GUEST_NEXT(805C2C60)(ctx); // ControlLoader::Load
        ctx->gpr[3] = loader;
        ctx->gpr[4] = 0xFFFFFFFFu;
        MKW_GUEST_FUNC(805C2C20)(ctx); // ControlLoader::__dt
        const uint32_t above = names + i * kCharaNameSize; // player 1+i's tag
        Memory::Write32(tag + 124, Memory::Read32(above + 124));
        const float x = Memory::ReadFloat32(above + kControlPos);
        const float tagY = Memory::ReadFloat32(above + kControlPos + 4);
        const float sx = Memory::ReadFloat32(above + kControlPos + 0xC), sy = Memory::ReadFloat32(above + kControlPos + 0x10);
        SetPos(tag, x, tagY - NameRowOffset(), sx, sy); // (then placed by the 8-player layout)
        g_names.tag[i] = tag;
    }
    *ctx = saved;
    g_names.page = page;
    RT_LOGF("eight-view", "menu: name tags for players 5-%u%c", kNativeLocals + extras, 10);
}
} // namespace

// ---- The character select's 8-player layout ---------------------------------------------------------
// Rows from eight_view_layout.cpp (Mario Kart 8 Deluxe's: a column a side, each player a model with its
// name under it, left 1, 3, 5, 7, right 2, 4, 6, 8), put back on every update.
// - Name tags (CharaName): their own place (+4..) is where they show; nothing else moves them.
// - Model pictures: a DriverModelControl sits at 0,0 and the game moves its "model_null" pane to the
//   player's spot (SetModelPositionOnAnim, from a table: 16:9 (+-240, 95) top, (+-240, -60) bottom,
//   scale 0.75). The picture shows at control place + control scale * model_null's place, so the
//   control is placed at (wanted middle - scale * pane place) with that scale.
namespace {
struct Place {
    float x = 0, y = 0, sx = 1, sy = 1;
    bool set = false;
};
struct EightLayout {
    uint32_t page = 0;
    std::array<Place, kNativeLocals> baseTag{}; // players 1-4's name tags as built
    std::array<uint32_t, kMaxLocals> modelPane{}; // each model control's model_null pane
    bool ready = false;
};
EightLayout g_layout;

Place ReadPlace(uint32_t control) {
    Place p;
    if (!IsGuestPointer(control)) {
        return p;
    }
    p.x = Memory::ReadFloat32(control + kControlPos);
    p.y = Memory::ReadFloat32(control + kControlPos + 4);
    p.sx = Memory::ReadFloat32(control + kControlPos + 0xC);
    p.sy = Memory::ReadFloat32(control + kControlPos + 0x10);
    p.set = true;
    return p;
}

uint32_t TagControl(uint32_t page, uint32_t p) {
    if (p < kNativeLocals) {
        const uint32_t names = Memory::Read32(page + kCharSelectNames);
        return IsGuestPointer(names) ? names + p * kCharaNameSize : 0;
    }
    return g_names.tag[p - kNativeLocals];
}
uint32_t ModelControl(uint32_t page, uint32_t p) {
    if (p < kNativeLocals) {
        const uint32_t models = Memory::Read32(page + kCharSelectModels);
        return IsGuestPointer(models) ? models + p * kDriverModelSize : 0;
    }
    return g_names.model[p - kNativeLocals];
}

// MainLayout::GetPaneByName(control +168, "model_null") (USA 0x805D1C7C), as SetModelPositionOnAnim.
uint32_t ModelNullPane(CpuContext* ctx, uint32_t control) {
    if (!IsGuestPointer(control)) {
        return 0;
    }
    const CpuContext saved = *ctx;
    const uint32_t name = (ctx->gpr[1] - 0x200u) & ~0xFu;
    const char* text = "model_null";
    for (uint32_t k = 0; k <= std::strlen(text); ++k) {
        Memory::Write8(name + k, static_cast<uint8_t>(text[k]));
    }
    ctx->gpr[1] = name - 0x100u;
    ctx->gpr[3] = control + 168;
    ctx->gpr[4] = name;
    MKW_GUEST_FUNC(805E8368)(ctx);
    const uint32_t pane = ctx->gpr[3];
    *ctx = saved;
    return IsGuestPointer(pane) ? pane : 0;
}

// When the page is built (CharacterSelect::OnInit, after the game's): players 1-4's name places.
void SnapshotBaseLayout(uint32_t page) {
    g_layout = {};
    g_layout.page = page;
    for (uint32_t p = 0; p < kNativeLocals; ++p) {
        g_layout.baseTag[p] = ReadPlace(TagControl(page, p));
    }
    g_layout.ready = g_layout.baseTag[0].set && g_layout.baseTag[1].set;
}

// The character a card's figure shows (-1 unknown): the menu's model manager's (menu_models.part.h). Not the model
// control's +380 nor g_names.modelCharacter: in a test that puts picks in directly those kept where the cursors
// started (Waluigi was sized as Koopa Troopa).
int32_t PlayerShownCharacter(uint32_t p);
// A standing character's reach above and below its anchor (model_null) at the game's size, layout units, with its
// idle and picked moves (Diddy Kong's jump, King Boo's float). Measured Dec 11, 2026: a calibration build drew every
// figure at 0.22 with its anchor at the card's middle and cycled players 5-12 through the roster; a script read each
// figure's reach over 5-35 frames (doc 85). Baby Daisy and Dry Bones were not caught: they take Baby Peach's and
// Koopa Troopa's.
// The size group is by that reach, not by the game's weight class (the user's rule B, Dec 11, 2026): one scale per
// group, the one at which the group's tallest fits the card, so like characters look alike and nobody reaches into
// the next card or the title bar.
enum class CharacterGroup : uint8_t { Small, Medium, Big };
struct CharacterInk {
    int32_t character;
    float top, bottom;
    CharacterGroup group;
};
// Each group's tallest reach (top + bottom) and widest figure, from the table.
struct CharacterGroupSize {
    float height, width;
};
constexpr CharacterGroupSize kCharacterGroups[] = {{80.5f, 40.0f}, {122.7f, 100.0f}, {150.0f, 131.0f}};
const CharacterInk& CharacterInkFor(int32_t character) {
    using G = CharacterGroup;
    static constexpr CharacterInk kInk[] = {
        {0, 36.1f, 61.4f, G::Medium},  // Mario
        {1, 20.5f, 60.0f, G::Small},   // Baby Peach
        {2, 75.2f, 61.4f, G::Big},     // Waluigi
        {3, 70.5f, 70.7f, G::Big},     // Bowser
        {4, 20.5f, 60.0f, G::Small},   // Baby Daisy (as Baby Peach)
        {5, 6.8f, 56.8f, G::Small},    // Dry Bones (as Koopa Troopa)
        {6, 20.5f, 60.0f, G::Small},   // Baby Mario
        {7, 39.6f, 61.4f, G::Medium},  // Luigi
        {8, 7.6f, 60.0f, G::Small},    // Toad
        {9, 53.8f, 61.4f, G::Medium},  // Donkey Kong
        {10, 29.5f, 61.4f, G::Medium}, // Yoshi
        {11, 47.7f, 61.4f, G::Medium}, // Wario
        {12, 6.8f, 56.8f, G::Small},   // Baby Luigi
        {13, 6.8f, 56.8f, G::Small},   // Toadette
        {14, 7.6f, 60.0f, G::Small},   // Koopa Troopa
        {15, 56.8f, 61.4f, G::Medium}, // Daisy
        {16, 61.4f, 63.6f, G::Medium}, // Peach
        {17, 47.7f, 56.8f, G::Medium}, // Birdo
        {18, 88.6f, 61.4f, G::Big},    // Diddy Kong (his jump)
        {19, 79.5f, 29.5f, G::Medium}, // King Boo (he floats)
        {20, 43.2f, 56.8f, G::Medium}, // Bowser Jr.
        {21, 75.0f, 65.9f, G::Big},    // Dry Bowser
        {22, 61.4f, 61.4f, G::Medium}, // Funky Kong
        {23, 79.5f, 56.8f, G::Big},    // Rosalina
    };
    for (const CharacterInk& ink : kInk) {
        if (ink.character == character) {
            return ink;
        }
    }
    static constexpr CharacterInk kOther{-1, 75.0f, 61.4f, G::Big}; // (Miis and anything unknown: as a big character)
    return kOther;
}

// Player p's standing character in a card's picture box (the character select and the team select, so the driver
// doesn't move between them). One scale for every character (the user's call after seeing size groups, Dec 11,
// 2026: small characters blown up looked wrong): the one at which the tallest reach on the roster fits the card, so
// the characters keep their sizes against each other. The character's own middle goes level with the card's middle,
// and so with its name. Every figure stands on the picture box's middle line. `pane` caches the control's model_null.
void PlaceCardCharacter(CpuContext* ctx, uint32_t model, uint32_t& pane, const EightViewCard& card, uint32_t p) {
    if (!IsGuestPointer(model)) {
        return;
    }
    if (pane == 0) {
        pane = ModelNullPane(ctx, model);
    }
    if (pane == 0) {
        return;
    }
    const CharacterInk& ink = CharacterInkFor(PlayerShownCharacter(p));
    const CharacterGroupSize& tallest = kCharacterGroups[static_cast<uint8_t>(CharacterGroup::Big)];
    constexpr float kRoom = 8.0f;
    const float k = std::min(card.innerH / (tallest.height + 2.0f * kRoom), card.innerW / (tallest.width + 4.0f));
    const float dy = k * (ink.bottom - ink.top) / 2.0f;
    const float paneX = Memory::ReadFloat32(pane + 44), paneY = Memory::ReadFloat32(pane + 48);
    SetPos(model, card.pictureX - k * paneX, card.cy + dy - k * paneY, k, k);
    // The place it's drawn at (+76.., scale +88..) is only worked out when the control slides in, so a character
    // changed later kept the scale and height of whoever stood there before (Luigi at Baby Mario's size), and a
    // control that never slid in kept the game's own place. UIControl::CalculatePosition (USA 0x8060C130: screen
    // place + its slide-in offset) works it out; called every update, as the team select has since Dec 3.
    const CpuContext saved = *ctx;
    ctx->gpr[3] = model;
    MKW_GUEST_FUNC(8063D550)(ctx);
    *ctx = saved;
}

void ApplyEightLayout(CpuContext* ctx, uint32_t page) {
    if (!g_layout.ready || page != g_layout.page || !InFiveToEightMenus()) {
        return;
    }
    const uint32_t players = kNativeLocals + ExtraPlayers();
    const EightViewLayoutTuning& tuning = EightViewLayoutTuningNow();
    const Place& left = g_layout.baseTag[0];
    const Place& right = g_layout.baseTag[1];
    if (EightViewCardsOn()) {
        // The cards (EightViewCardForPage): the character standing in the picture box, the name tag beside it.
        for (uint32_t p = 0; p < players && p < kMaxLocals; ++p) {
            EightViewCard card;
            if (!EightViewCardForPage(players, p, MenuLayerHalfWidth(), EightViewCardPage::Characters, card)) {
                continue;
            }
            const uint32_t tag = TagControl(page, p);
            if (IsGuestPointer(tag)) {
                const float f = card.textScale; // (one text size on the three pages: EightViewCardForPage)
                SetPos(tag, card.textX, card.cy, left.sx * f, left.sy * f);
            }
            PlaceCardCharacter(ctx, ModelControl(page, p), g_layout.modelPane[p], card, p);
        }
        return;
    }
    for (uint32_t p = 0; p < players && p < kMaxLocals; ++p) {
        EightViewRow row;
        if (!EightViewColumnRow(players, p, left.x - SideColumnsOut(), right.x + SideColumnsOut(), row)) {
            continue;
        }
        const uint32_t tag = TagControl(page, p);
        if (IsGuestPointer(tag)) {
            SetPos(tag, row.x, row.nameY, left.sx * tuning.nameScale, left.sy * tuning.nameScale);
        }
        const uint32_t model = ModelControl(page, p);
        if (!IsGuestPointer(model)) {
            continue;
        }
        if (g_layout.modelPane[p] == 0) {
            g_layout.modelPane[p] = ModelNullPane(ctx, model);
        }
        const uint32_t pane = g_layout.modelPane[p];
        if (pane == 0) {
            continue;
        }
        const float k = row.modelScale;
        const float paneX = Memory::ReadFloat32(pane + 44), paneY = Memory::ReadFloat32(pane + 48);
        SetPos(model, row.x - k * paneX, row.modelY - k * paneY, k, k);
    }
}
} // namespace

// ControlLoader::Load(loader, dir, file, variant, anims) (USA 0x805BA2CC): the name tags' files.
extern "C" void ControlLoader_Load_805c2c60(CpuContext* ctx) {
    if (g_names.building && IsGuestPointer(ctx->gpr[6])) {
        char head[20] = {};
        for (uint32_t c = 0; c < 19; ++c) {
            head[c] = static_cast<char>(Memory::Read8(ctx->gpr[6] + c));
        }
        if (std::strncmp(head, "CharacterSelectName", 19) == 0) {
            g_names.loadDir = ctx->gpr[4];
            g_names.loadFile = ctx->gpr[5];
        }
    }
    MKW_GUEST_NEXT(805C2C60)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805C2C60, ControlLoader_Load_805c2c60, "ControlLoader_Load_805c2c60");

// Page::InitControlGroup for the character select being built: room for players 5-8's name tags.
bool EightViewMenuGrowCharacterGroup(CpuContext* ctx) {
    if (!g_names.building || g_names.groupGrown) {
        return false;
    }
    g_names.groupGrown = true;
    g_names.groupCount = ctx->gpr[4];
    ctx->gpr[4] += 2u * ExtraPlayers(); // a name tag (and a model) each
    return true;
}

// Pages::CharacterSelect::OnInit(page) (USA 0x80822AFC).
// Whether the menus are in a 5-8 player game's multiplayer section: the pick (or test switch), and the
// game's own menu player count 4 (a 1-player section reached with a 5-8 pick, e.g. by the test
// switch, gets nothing of this).
bool EightViewPicksRoundActive(); // eight_view_picks.cpp: a round of its own (players 5-8's, or 9-12's) is up
bool InFiveToEightMenus() {
    // (A 9-12 player game's round for players 9-N also runs with a count of 4: the pages are theirs then.)
    const mkw::SectionParams params = mkw::SectionParams::Get();
    return ExtraPlayers() > 0 && params.Valid() && params.MenuPlayerCount().Get() == kNativeLocals && !EightViewPicksRoundActive();
}

extern "C" void CharacterSelect_OnInit_8083d55c(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    g_names = {};
    g_layout = {}; // (a page built later at the same address must not get this one's places)
    g_names.building = InFiveToEightMenus();
    MKW_GUEST_NEXT(8083D55C)(ctx);
    const bool build = g_names.building;
    g_names.building = false;
    if (build) {
        SnapshotBaseLayout(page);
        BuildExtraNameTags(ctx, page);
        BuildExtraModels(ctx, page);
        ApplyEightLayout(ctx, page);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8083D55C, CharacterSelect_OnInit_8083d55c, "CharacterSelect_OnInit_8083d55c");

// ---- Part 2: the character select, players 5-8 on the same roster ---------------------------------
// Pages::CharacterSelect (page 107) has one roster grid for every player (CtrlMenuCharacterSelect at
// page +1732: its ButtonDrivers, 608 bytes each, at +432, count +428; a button's character id at
// +576) with one cursor per menu player, and at most 4 menu players. Players 5-8 get cursors of
// their own on the same grid, driven here from pads 5-8: the button under a cursor is tinted in the
// player's colour the way the game tints it for players 1-4 (ButtonDriver::SetButtonColours with the
// player's slot: 180 while hovering, 255 once picked; slots 4-7 answer players 5-8's colours), A
// picks, B un-picks. The page moves on (its LoadNextPageWithDelayById) only when players 5-8 have
// picked too; their characters go to the picks store (eight_view_picks.h) and from there to racers 5-8.
// Mii characters are for players 1-4. Input: menu_extra_players.part.h.
namespace {
constexpr uint32_t kCharSelectGrid = 1732;
constexpr uint32_t kGridButtonCount = 428;
constexpr uint32_t kGridButtons = 432;
constexpr uint32_t kGridButtonSize = 608;
constexpr uint32_t kButtonCharacter = 576;
constexpr uint32_t kFirstMiiCharacter = 24;
constexpr uint8_t kHoverAlpha = 180, kPickedAlpha = 255;

struct ExtraCursor {
    int32_t button = -1;
    ExtraSlot slot;      // input and whether picked (menu_extra_players.part.h)
    uint32_t character = 0;
    int32_t shown = -1;  // the button last shown as this player's
    bool stacked = false; // started on a button someone is on: not shown until the first move (as 2-4)
    bool choosing = false; // on a Mii button, A pressed once: left / right steps through the Miis, A takes one
    uint32_t mii = 0;      // the Mii shown while choosing: an index over the console's Miis, then the six guests
};
struct CharacterScreen {
    uint32_t page = 0;
    uint32_t grid = 0;
    std::array<ExtraCursor, kExtraLocals> cursor{};
    HeldNext next; // the page's own "next page" call, held back while players 5-8 pick
};
CharacterScreen g_chars;

uint32_t GridButton(int32_t index) {
    return Memory::Read32(g_chars.grid + kGridButtons) + static_cast<uint32_t>(index) * kGridButtonSize;
}
uint32_t GridCount() {
    const uint32_t n = Memory::Read32(g_chars.grid + kGridButtonCount);
    return n <= 64 ? n : 0;
}
// Miis for players 5-12 (doc 90, Dec 11, 2026). The game's Mii store (the MiiGroup at SectionParams +392) has 12
// slots and its copy into the race (SectionParams::CopyMiisToRacedata) covers all 12 racers; only the pick pages
// stop at four. So player 5+i chooses on their own card: on a Mii button, A starts choosing, left / right steps
// through the console's Miis and then the six guests (each loaded into slot 4+i, its name on the card), A takes it,
// B leaves. No figure is shown for a Mii yet. MKW_EXTRA_MIIS=0 turns it off (the Mii buttons are players 1-4's).
constexpr uint32_t kParamsMiiGroup = 392; // MiiGroup: +4 Mii* array, +40 capacity (12)
constexpr uint32_t kMiiValid = 164, kMiiSex = 156, kMiiSize = 168;
constexpr uint32_t kGuestMiis = 6;
bool ExtraMiisOn() {
    static const bool on = [] {
        const char* v = EnvSwitches::Get("MKW_EXTRA_MIIS");
        return v == nullptr || v[0] != '0';
    }();
    return on;
}
bool IsMiiButton(int32_t index) {
    return Memory::Read32(GridButton(index) + kButtonCharacter) >= kFirstMiiCharacter;
}
// Player 5+i's Mii in the game's store (0 when none is loaded there).
uint32_t ExtraMii(uint32_t i) {
    const mkw::SectionParams params = mkw::SectionParams::Get();
    if (!params.Valid()) {
        return 0;
    }
    const uint32_t group = params.Address() + kParamsMiiGroup;
    const uint32_t slots = Memory::Read32(group + 4);
    if (!IsGuestPointer(slots) || Memory::Read32(group + 40) <= kNativeLocals + i) {
        return 0;
    }
    const uint32_t mii = Memory::Read32(slots + (kNativeLocals + i) * 4);
    return IsGuestPointer(mii) && Memory::Read8(mii + kMiiValid) != 0 ? mii : 0;
}
uint32_t ConsoleMiis() {
    const uint32_t mgr = Memory::Read32(MKW_GADDR(809BD710)); // MiiManager (USA 0x809B8F50): +724 u8 the console's Miis
    return IsGuestPointer(mgr) ? Memory::Read8(mgr + 724) : 0;
}
// Loads Mii `index` into player 5+i's slot, as CharacterSelect::OnInit does for players 1-4 (USA 0x80822AFC):
// MiiGroup::LoadOfficialMii / LoadDefaultMii(group, slot, index). False when it didn't load.
bool LoadExtraMii(CpuContext* ctx, uint32_t i, uint32_t index) {
    const mkw::SectionParams params = mkw::SectionParams::Get();
    if (!params.Valid() || Memory::Read32(params.Address() + kParamsMiiGroup + 40) <= kNativeLocals + i) {
        return false;
    }
    const uint32_t console = ConsoleMiis();
    const CpuContext saved = *ctx;
    ctx->gpr[3] = params.Address() + kParamsMiiGroup;
    ctx->gpr[4] = kNativeLocals + i;
    if (index < console) {
        ctx->gpr[5] = index;
        MKW_GUEST_FUNC(805FA678)(ctx); // MiiGroup::LoadOfficialMii (USA 0x805D9D94)
    } else {
        ctx->gpr[5] = index - console;
        MKW_GUEST_FUNC(805FA748)(ctx); // MiiGroup::LoadDefaultMii (USA 0x805D9E64)
    }
    *ctx = saved;
    const bool ok = ExtraMii(i) != 0;
    RT_LOGF("eight-view", "menu: player %u's Mii slot: Mii %u of %u%s%c", 5 + i, index, console + kGuestMiis, ok ? "" : " (not loaded)", 10);
    return ok;
}
// The character id of a Mii on a Mii button, as the game works it out (USA 0x8084E7CC, then +2 for outfit B):
// size (1 small, 0 medium, 2 large), sex, and the button's outfit (the roster's buttons are ids 30 and 32).
uint32_t MiiCharacter(uint32_t mii, uint32_t buttonCharacter) {
    const uint32_t size = Memory::Read32(mii + kMiiSize);
    const uint32_t base = size == 1 ? 24u : size == 2 ? 36u : 30u;
    const uint32_t female = Memory::Read32(mii + kMiiSex) >> 31;
    const uint32_t outfitB = (buttonCharacter - kFirstMiiCharacter) % 6 >= 2 ? 2u : 0u;
    return base + female + outfitB;
}
// Miis in the game so far: players 1-4's picked characters and players 5-12's picks. The game's Mii voice table
// holds four (doc 90), so a fifth is refused until that is widened.
constexpr uint32_t kMaxLocalMiis = 4;
uint32_t LocalMiisPicked();
// The Mii's name on player 5+i's tag: message 9501 with the Mii in the text info's first Mii slot (+72), as the
// results rows do (CtrlRaceResult::FillName USA 0x807EACCC).
void SetMiiNameTag(CpuContext* ctx, uint32_t i, uint32_t mii, uint32_t index) {
    const uint32_t tag = g_names.tag[i];
    const int32_t key = 1000 + static_cast<int32_t>(index);
    if (!IsGuestPointer(tag) || g_names.shownCharacter[i] == key) {
        return;
    }
    g_names.shownCharacter[i] = key;
    const CpuContext saved = *ctx;
    const uint32_t info = (ctx->gpr[1] - 0x400u) & ~0xFu;
    ctx->gpr[1] = info - 0x100u;
    ctx->gpr[3] = info;
    MKW_GUEST_FUNC(805CD94C)(ctx); // Text::Info::__ct
    Memory::Write32(info + 72, mii);
    ctx->gpr[3] = tag;
    ctx->gpr[4] = 9501;
    ctx->gpr[5] = info;
    MKW_GUEST_FUNC(8063DDB4)(ctx); // LayoutUIControl::SetMessage
    *ctx = saved;
}
// Player 5+i's Mii face in their figure's picture pane: LayoutUIControl::SetMiiPane(control, "model_set_p",
// MiiGroup, slot, 2) (USA 0x8060CFBC; 2 = the store's 48 px face picture), after the control's own update has put
// the figure's texture there (DriverModelControl::OnUpdate, USA 0x80636688, does each frame, so moving off the Mii
// puts the figure back by itself).
bool ShowMiiFace(CpuContext* ctx, uint32_t i) {
    const uint32_t control = g_names.model[i];
    const mkw::SectionParams params = mkw::SectionParams::Get();
    if (!IsGuestPointer(control) || !params.Valid() || ExtraMii(i) == 0) {
        return false;
    }
    static constexpr char kPane[] = "model_set_p";
    const CpuContext saved = *ctx;
    const uint32_t name = (ctx->gpr[1] - 0x200u) & ~0xFu;
    for (uint32_t k = 0; k < sizeof(kPane); ++k) {
        Memory::Write8(name + k, static_cast<uint8_t>(kPane[k]));
    }
    ctx->gpr[1] = name - 0x100u;
    ctx->gpr[3] = control;
    ctx->gpr[4] = name;
    ctx->gpr[5] = params.Address() + kParamsMiiGroup;
    ctx->gpr[6] = kNativeLocals + i;
    ctx->gpr[7] = 2;
    MKW_GUEST_FUNC(8063E3DC)(ctx); // LayoutUIControl::SetMiiPane
    *ctx = saved;
    return true;
}
bool Selectable(int32_t index) {
    const uint32_t button = GridButton(index);
    if (Memory::Read32(button + kButtonCharacter) >= kFirstMiiCharacter && !ExtraMiisOn()) {
        return false;
    }
    const uint32_t root = Memory::Read32(button + kCtrlRootPane);
    return IsGuestPointer(root) && (Memory::Read8(root + 0xBB) & 1u) != 0;
}
// The cards' room (EightViewCardFor): the roster at roster_scale about its middle, each button with its own
// parts. Its places as built are kept per page (local place and the parent's offset to its screen place) and
// scaled from those each update, so the game's own moves of a button don't add up.
void PlaceChildren(uint32_t control, uint32_t depth = 0); // menu_kart_select.part.h (defined there)
void ScaleRoster(uint32_t page) {
    if (!EightViewCardsOn() || g_chars.grid == 0 || g_chars.grid != page + kCharSelectGrid) {
        return;
    }
    const uint32_t n = GridCount();
    struct Base {
        float x, y, sx, sy, dx, dy; // local place and scale; screen minus local (the parent's offset)
    };
    static uint32_t s_page = 0;
    static std::array<Base, 64> s_base{};
    static float s_cx = 0.0f, s_cy = 0.0f;
    if (n == 0) {
        return;
    }
    if (s_page != page) {
        float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t b = GridButton(static_cast<int32_t>(i));
            Base& base = s_base[i];
            base.x = Memory::ReadFloat32(b + kControlPos);
            base.y = Memory::ReadFloat32(b + kControlPos + 4);
            base.sx = Memory::ReadFloat32(b + kControlPos + 0xC);
            base.sy = Memory::ReadFloat32(b + kControlPos + 0x10);
            base.dx = Memory::ReadFloat32(b + kControlScreenPos) - base.x;
            base.dy = Memory::ReadFloat32(b + kControlScreenPos + 4) - base.y;
            minX = std::min(minX, base.x); maxX = std::max(maxX, base.x);
            minY = std::min(minY, base.y); maxY = std::max(maxY, base.y);
        }
        s_cx = (minX + maxX) / 2.0f;
        s_cy = (minY + maxY) / 2.0f;
        s_page = page;
        RT_LOGF("eight-view", "menu: roster of %u buttons at x%.2f about %.1f,%.1f (cards)%c", n,
                EightViewLayoutTuningNow().rosterScale, s_cx, s_cy, 10);
    }
    const float rs = EightViewLayoutTuningNow().rosterScale;
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t b = GridButton(static_cast<int32_t>(i));
        const Base& base = s_base[i];
        const float x = s_cx + (base.x - s_cx) * rs, y = s_cy + (base.y - s_cy) * rs;
        Memory::WriteFloat32(b + kControlPos, x);
        Memory::WriteFloat32(b + kControlPos + 4, y);
        Memory::WriteFloat32(b + kControlPos + 0xC, base.sx * rs);
        Memory::WriteFloat32(b + kControlPos + 0x10, base.sy * rs);
        Memory::WriteFloat32(b + kControlScreenPos, x + base.dx);
        Memory::WriteFloat32(b + kControlScreenPos + 4, y + base.dy);
        Memory::WriteFloat32(b + kControlScreenPos + 0xC, base.sx * rs);
        Memory::WriteFloat32(b + kControlScreenPos + 0x10, base.sy * rs);
        PlaceChildren(b, 0);
    }
}

float ButtonX(int32_t index) { return Memory::ReadFloat32(GridButton(index) + kControlScreenPos); }
float ButtonY(int32_t index) { return Memory::ReadFloat32(GridButton(index) + kControlScreenPos + 4); }

// A button shows a player on it through its "Select" animation group (PushButton: animation groups
// at +152, 68 bytes each; group 1: 0 Free, 1 FreeToSelect, 2 Select, 3 SelectToFree) and the frame
// pane at +584, which PushButton::Update colours each update from the selecting player's slot
// (players 1-4's table). For players 5-8: the Select animation, and that frame's material colours
// (TEV colours 0 and 1 at material +0x10) set after the update with their colours; the character
// portrait is tinted with ButtonDriver::SetButtonColours as for players 1-4.
constexpr uint32_t kButtonAnimGroups = 152;
constexpr uint32_t kAnimGroupSize = 68;
constexpr uint32_t kButtonFramePane = 584;
constexpr uint32_t kButtonManipulator = 372; // the button's ControlManipulator
constexpr uint32_t kButtonMenuPlayers = 432; // its ControlsManipulatorManager

void PlayGroupAnim(CpuContext* ctx, uint32_t button, uint32_t group, uint32_t anim) {
    const uint32_t groups = Memory::Read32(button + kButtonAnimGroups);
    if (!IsGuestPointer(groups)) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = groups + group * kAnimGroupSize;
    ctx->gpr[4] = anim;
    ctx->fpr[1].d = 0.0;
    MKW_GUEST_FUNC(8063C91C)(ctx); // AnimationGroup::PlayAnimationAtFrame
    *ctx = saved;
}
void PlaySelectAnim(CpuContext* ctx, uint32_t button, uint32_t anim) { PlayGroupAnim(ctx, button, 1, anim); }

// A picked character's "OK" on its button: pane "ok_null" (CtrlMenuCharacterSelect::OnUpdate shows it
// for players 1-4 with LayoutUIControl::SetPaneVisibility, after OnButtonClick set message 2555 + p).
void ShowPickedOk(CpuContext* ctx, uint32_t button, bool shown) {
    const CpuContext saved = *ctx;
    const uint32_t name = (ctx->gpr[1] - 0x100u) & ~0xFu;
    PutGuestString(name, "ok_null");
    ctx->gpr[1] = name - 0x100u;
    ctx->gpr[3] = button;
    ctx->gpr[4] = name;
    ctx->gpr[5] = shown ? 1u : 0u;
    MKW_GUEST_FUNC(8063E54C)(ctx); // LayoutUIControl::SetPaneVisibility
    *ctx = saved;
}

// The picked character's voice, as the sound manager plays it for players 1-4 (USA 0x80863EF0 stops at
// player 4; its non-Mii path is 0x80864038(soundMgr, 0, character, player)).
void PlayPickVoice(CpuContext* ctx, uint32_t character, uint32_t slot, uint32_t kind = 0) {
    if (EnvSwitches::Get("MKW_TEST_NO_VOICE") != nullptr) {
        return;
    }
    const uint32_t sound = Memory::Read32(MKW_GADDR(809C4740));
    if (!IsGuestPointer(sound)) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = sound;
    ctx->gpr[4] = kind; // 0 character picked, 1 vehicle picked
    ctx->gpr[5] = character;
    ctx->gpr[6] = slot;
    MKW_GUEST_FUNC(80868ABC)(ctx);
    *ctx = saved;
}

// Player 5+i's character model "decided" (1) or back to choosing (0): MenuDriverModel::SwitchState(model,
// slot, state) (USA 0x8084C850), as the page does for players 1-4 on A / B; in their model bank.
void SwitchExtraModel(CpuContext* ctx, uint32_t i, uint32_t state) {
    if (EnvSwitches::Get("MKW_TEST_NO_POSE") != nullptr) {
        return;
    }
    const ModelBankScope bank(i / kNativeLocals);
    const uint32_t slot = i % kNativeLocals;
    EightViewMenuModelsB(true);
    const uint32_t mgr = Memory::Read32(MKW_GADDR(809C1988));
    const uint32_t drivers = IsGuestPointer(mgr) ? Memory::Read32(mgr + 20) : 0;
    const uint32_t model = IsGuestPointer(drivers) ? Memory::Read32(drivers + 24 + slot * 12) : 0;
    if (IsGuestPointer(model)) {
        const CpuContext saved = *ctx;
        ctx->gpr[3] = model;
        ctx->gpr[4] = slot;
        ctx->gpr[5] = state;
        MKW_GUEST_FUNC(8082FB78)(ctx); // MenuDriverModel::SwitchState
        *ctx = saved;
    }
    EightViewMenuModelsB(false);
}

// Whether one of menu players 1-5 has its cursor on the button (ControlsManipulatorManager: player
// blocks of 92 bytes from +84, the current control's manipulator at +84 of a block).
bool MenuPlayerOn(uint32_t button) {
    // The page's own ControlsManipulatorManager (page +1072); a holder's current manipulator is its +0
    // (+84 is only a queued move target, empty at rest).
    const uint32_t page = g_chars.page;
    const uint32_t cmm = page != 0 ? page + 1072 : Memory::Read32(button + kButtonMenuPlayers);
    if (!IsGuestPointer(cmm)) {
        return false;
    }
    const uint32_t players = page != 0 ? std::min<uint32_t>(Memory::Read32(page + 2308), kNativeLocals) : kNativeLocals;
    for (uint32_t p = 0; p < players; ++p) {
        if (Memory::Read32(cmm + 84 + p * 92) == button + kButtonManipulator) {
            return true;
        }
    }
    return false;
}

// A character button's gradient pane (+604): corner `corner` in player slot `slot`'s colour (on), or
// back to the game's rest look (ButtonDriver::ResetButtonColours: material white, corner (20,20,20)).
// Pane::GetMaterial is vtable +104, Pane::SetVtxColor(pane, index, const GXColor*) vtable +40.
void GradientCorner(CpuContext* ctx, uint32_t button, uint32_t corner, bool on, uint32_t slot) {
    const uint32_t pane = Memory::Read32(button + 604);
    if (!IsGuestPointer(pane)) {
        return;
    }
    const uint32_t vtable = Memory::Read32(pane);
    const uint32_t getMaterial = Memory::Read32(vtable + 104), setVtx = Memory::Read32(vtable + 40);
    if (!IsGuestPointer(getMaterial) || !IsGuestPointer(setVtx)) {
        return;
    }
    const CpuContext saved = *ctx;
    const uint32_t colour = (ctx->gpr[1] - 0x100u) & ~0xFu;
    ctx->gpr[1] = colour - 0x100u;
    ctx->gpr[3] = pane;
    ctx->gpr[12] = getMaterial;
    ctx->ctr = getMaterial;
    InvokeIndirectCpu(getMaterial, ctx);
    const uint32_t material = ctx->gpr[3];
    if (IsGuestPointer(material)) {
        const uint16_t grey = on ? 200 : 255, alpha = on ? 240 : 255;
        for (uint32_t r = 0; r < 2; ++r) {
            for (uint32_t k = 0; k < 3; ++k) {
                Memory::Write16(material + 16 + r * 8 + k * 2, grey);
            }
            Memory::Write16(material + 16 + r * 8 + 6, alpha);
        }
    }
    uint8_t rgba[4] = {20, 20, 20, 255};
    if (on) {
        int16_t a[4], b[4];
        EightViewSlotColours(slot, a, b);
        for (uint32_t k = 0; k < 3; ++k) {
            rgba[k] = static_cast<uint8_t>(std::clamp((a[k] + b[k]) / 2, 0, 255));
        }
        rgba[3] = 180;
    }
    for (uint32_t k = 0; k < 4; ++k) {
        Memory::Write8(colour + k, rgba[k]);
    }
    ctx->gpr[3] = pane;
    ctx->gpr[4] = corner;
    ctx->gpr[5] = colour;
    ctx->gpr[12] = setVtx;
    ctx->ctr = setVtx;
    InvokeIndirectCpu(setVtx, ctx);
    *ctx = saved;
}

void TintButton(CpuContext* ctx, int32_t index, uint32_t slot, uint8_t alpha, bool entering) {
    const uint32_t button = GridButton(index);
    if (entering) {
        PlaySelectAnim(ctx, button, 1); // FreeToSelect
    }
    const uint32_t frame = Memory::Read32(button + kButtonFramePane);
    const uint32_t material = IsGuestPointer(frame) ? Memory::Read32(frame + 0x28) : 0;
    if (IsGuestPointer(material)) {
        int16_t a[4], b[4];
        EightViewSlotColours(slot, a, b);
        for (uint32_t k = 0; k < 4; ++k) {
            Memory::Write16(material + 0x10 + k * 2, static_cast<uint16_t>(a[k]));
            Memory::Write16(material + 0x18 + k * 2, static_cast<uint16_t>(b[k]));
        }
    }
    // The inside glow: the button's gradient pane (+604), coloured as ButtonDriver::SetButtonColours
    // does for players 1-4 in a 3-4 player game: material colours (200,200,200,240), and one corner's
    // vertex colour = (colour A + B) / 2 at alpha 180; player 5+i takes corner i, as player 1+i does.
    // A box holds one player (exclusive), so all four corners: one corner alone left a thin gradient,
    // much fainter than players 1-4's look.
    for (uint32_t corner = 0; corner < 4; ++corner) {
        GradientCorner(ctx, button, corner, true, slot);
    }
    // (ButtonDriver::SetButtonColours, the game's own tint for a player, is not used: it also turns
    // on the button's "OK" box, which ResetButtonColours leaves behind.)
    (void)alpha;
}
// A roster button's sound for player 5+extra (menu_extra_players.part.h ExtraSound).
void ButtonSound(CpuContext* ctx, int32_t index, uint32_t sound, uint32_t extra) {
    ExtraSound(ctx, GridButton(index), sound, extra);
}
void UntintButton(CpuContext* ctx, int32_t index) {
    for (const ExtraCursor& c : g_chars.cursor) {
        if (c.button == index && !c.stacked) {
            return; // another player 5-8 is still there
        }
    }
    const uint32_t button = GridButton(index);
    if (MenuPlayerOn(button)) {
        return; // a player 1-4 is there: theirs again from their own updates
    }
    PlaySelectAnim(ctx, button, 3); // SelectToFree
    for (uint32_t corner = 0; corner < 4; ++corner) {
        GradientCorner(ctx, button, corner, false, 0); // the glow off, as ResetButtonColours
    }
}

bool MenuPlayerOn(uint32_t button); // below

// Whether another player's cursor is on a button: one of players 1-4 (the game's), or another of
// players 5-8. As in the game, a cursor passes over buttons another player is on.
bool Occupied(int32_t index, int32_t self) {
    if (IsMiiButton(index)) {
        return false; // several players can be Miis
    }
    for (uint32_t k = 0; k < g_chars.cursor.size(); ++k) {
        if (static_cast<int32_t>(k) != self && g_chars.cursor[k].button == index && !g_chars.cursor[k].stacked) {
            return true;
        }
    }
    return MenuPlayerOn(GridButton(index));
}

// Moving a cursor, the way the game moves players 1-4's (ControlsManipulatorManager::CheckActions with
// CalcDistanceBothWrapping, USA 0x805D6264 / 0x805D78B0): each candidate button's manipulator box
// (button +372: +16/+20 centre, +28/+32 half size; y up) is scored against the pressed direction
// (diagonals too): a button not clearly beyond the cursor that way counts one screen further (wrap);
// score = distance along + (distance across)^2, so the same row or column wins; lowest score wins,
// and within 3 of the best the higher button, then the one further left. Buttons another player is on
// are skipped (character buttons are "exclusive"), so a cursor jumps past them.
struct Box {
    float x, y, w, h;
};
// Button centres from their screen positions; half sizes and the wrap distance from the grid's spacing
// (the manipulator's own box isn't filled in for these buttons).
struct GridMetrics {
    float halfW = 1.0f, halfH = 1.0f, wrapW = 608.0f, wrapH = 456.0f;
};
GridMetrics Metrics() {
    GridMetrics m;
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f, stepX = 1e9f, stepY = 1e9f;
    const int32_t n = static_cast<int32_t>(GridCount());
    for (int32_t k = 0; k < n; ++k) {
        if (!Selectable(k)) {
            continue;
        }
        const float x = ButtonX(k), y = ButtonY(k);
        minX = std::min(minX, x);
        maxX = std::max(maxX, x);
        minY = std::min(minY, y);
        maxY = std::max(maxY, y);
        for (int32_t j = 0; j < k; ++j) {
            if (!Selectable(j)) {
                continue;
            }
            const float dx = std::fabs(ButtonX(j) - x), dy = std::fabs(ButtonY(j) - y);
            if (dx > 4.0f) stepX = std::min(stepX, dx);
            if (dy > 4.0f) stepY = std::min(stepY, dy);
        }
    }
    if (stepX < 1e8f) {
        m.halfW = stepX * 0.45f;
        m.wrapW = (maxX - minX) + stepX;
    }
    if (stepY < 1e8f) {
        m.halfH = stepY * 0.45f;
        m.wrapH = (maxY - minY) + stepY;
    }
    return m;
}
Box ButtonBox(int32_t index, const GridMetrics& m) { return {ButtonX(index), ButtonY(index), m.halfW, m.halfH}; }

// dirBits: 1 up, 2 down, 4 right, 8 left (up beats down, right beats left, as the game reads them).
int32_t Neighbour(int32_t from, uint32_t dirBits, int32_t self) {
    const GridMetrics metrics = Metrics();
    const Box cur = ButtonBox(from, metrics);
    const float width = metrics.wrapW, height = metrics.wrapH;
    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        RT_LOGF("eight-view", "menu: roster spacing: half %.1f x %.1f, wrap %.1f x %.1f%c", metrics.halfW, metrics.halfH,
                metrics.wrapW, metrics.wrapH, 10);
    }
    float vx = (dirBits & 4) ? cur.w : (dirBits & 8) ? -cur.w : 0.0f;
    float vy = (dirBits & 1) ? cur.h : (dirBits & 2) ? -cur.h : 0.0f;
    const float len = std::sqrt(vx * vx + vy * vy);
    if (len <= 0.0f) {
        return -1;
    }
    vx /= len;
    vy /= len;
    int32_t best = -1;
    float bestScore = 0.0f;
    Box bestBox{};
    for (int32_t k = 0; k < static_cast<int32_t>(GridCount()); ++k) {
        if (k == from || !Selectable(k) || Occupied(k, self)) {
            continue;
        }
        const Box c = ButtonBox(k, metrics);
        float dx = c.x - cur.x, dy = c.y - cur.y;
        if ((dirBits & 1) && !(c.y - c.h > cur.y && c.y > cur.y + cur.h)) dy += height;
        if ((dirBits & 2) && !(c.y + c.h < cur.y && c.y < cur.y - cur.h)) dy -= height;
        if ((dirBits & 4) && !(c.x - c.w > cur.x && c.x > cur.x + cur.w)) dx += width;
        if ((dirBits & 8) && !(c.x + c.w < cur.x && c.x < cur.x - cur.w)) dx -= width;
        const float dot = dx * vx + dy * vy;
        if (dot <= 0.0f) {
            continue;
        }
        const float across = dx * vy - dy * vx;
        const float score = dot + across * across;
        bool take = best < 0 || score < bestScore - 3.0f;
        if (!take && score < bestScore + 3.0f) {
            const float ddx = c.x - bestBox.x, ddy = c.y - bestBox.y;
            take = ddy > 1.0f || (ddy > -1.0f && ddx < -1.0f); // higher, then further left
        }
        if (take) {
            best = k;
            bestScore = score;
            bestBox = c;
        }
    }
    return best;
}

// Players 1-4's cursors skip a button whose manipulator has its "skip in navigation" byte (+117) set;
// it is set on the buttons players 5-8 are on (and put back when they leave), so the game's own cursors
// pass over them as over each other's.
constexpr uint32_t kManipulatorSkip = 117;
std::array<bool, 64> g_skipSet{};
uint32_t g_skipPage = 0; // the page whose buttons are marked
void MarkExtraButtons() {
    g_skipPage = g_chars.page;
    const uint32_t n = GridCount();
    for (uint32_t k = 0; k < n && k < g_skipSet.size(); ++k) {
        bool extraOn = false;
        for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
            extraOn = extraOn || (g_chars.cursor[i].button == static_cast<int32_t>(k) && !g_chars.cursor[i].stacked);
        }
        const uint32_t skip = GridButton(static_cast<int32_t>(k)) + kButtonManipulator + kManipulatorSkip;
        if (extraOn && !g_skipSet[k] && Memory::Read8(skip) == 0) {
            Memory::Write8(skip, 1);
            g_skipSet[k] = true;
        } else if (!extraOn && g_skipSet[k]) {
            Memory::Write8(skip, 0);
            g_skipSet[k] = false;
        }
    }
}
void UnmarkExtraButtons() {
    if (g_chars.grid == 0 || g_skipPage == 0 || g_chars.grid != g_skipPage + kCharSelectGrid) {
        g_skipSet = {};
        g_skipPage = 0;
        return;
    }
    const uint32_t n = GridCount();
    for (uint32_t k = 0; k < n && k < g_skipSet.size(); ++k) {
        if (g_skipSet[k]) {
            Memory::Write8(GridButton(static_cast<int32_t>(k)) + kButtonManipulator + kManipulatorSkip, 0);
        }
    }
    g_skipSet = {};
    g_skipPage = 0;
}

int32_t ButtonForCharacter(uint32_t character) {
    for (int32_t k = 0; k < static_cast<int32_t>(GridCount()); ++k) {
        if (Selectable(k) && Memory::Read32(GridButton(k) + kButtonCharacter) == character) {
            return k;
        }
    }
    return -1;
}

bool AllExtrasPicked() {
    const uint32_t extras = ExtraPlayers();
    for (uint32_t i = 0; i < extras; ++i) {
        if (!g_chars.cursor[i].slot.picked) {
            return false;
        }
    }
    return true;
}

// Player 5+i's model shown or hidden (its control's root pane), with or without a controller.
void ShowExtraModel(uint32_t i, bool shown) {
    const uint32_t control = g_names.model[i];
    const uint32_t root = IsGuestPointer(control) ? Memory::Read32(control + kCtrlRoot) : 0;
    if (IsGuestPointer(root)) {
        const uint8_t flags = Memory::Read8(root + kPaneFlags);
        Memory::Write8(root + kPaneFlags, static_cast<uint8_t>(shown ? (flags | 1u) : (flags & ~1u)));
    }
}

uint32_t LocalMiisPicked() {
    uint32_t n = 0;
    const mkw::SectionParams params = mkw::SectionParams::Get();
    for (uint32_t p = 0; params.Valid() && p < kNativeLocals; ++p) {
        n += params.Character(p).Get() >= kFirstMiiCharacter ? 1u : 0u;
    }
    for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
        const ExtraCursor& c = g_chars.cursor[i];
        n += c.choosing || (c.slot.picked && c.character >= kFirstMiiCharacter) ? 1u : 0u;
    }
    return n;
}

void UpdateExtraCursors(CpuContext* ctx) {
    const uint32_t extras = ExtraPlayers();
    for (uint32_t i = 0; i < extras; ++i) {
        ExtraCursor& c = g_chars.cursor[i];
        const ExtraStep step = ReadExtraStep(i, c.slot);
        if (c.button < 0 || !Selectable(c.button)) {
            // As players 2-4 start (CtrlMenuCharacterSelect::InitSelf): on their last picked
            // character, else on the one the game starts a player who hasn't picked on (player 2's
            // SectionParams character). On a button someone is already on, the cursor isn't shown until
            // its first move, as the game's own players stacked on one button.
            const int32_t last = EightViewPickLast(ExtraPick::kCharacter, i);
            uint32_t start = 0;
            if (last >= 0) {
                start = static_cast<uint32_t>(last);
            } else {
                const mkw::SectionParams params = mkw::SectionParams::Get();
                start = params.Valid() ? params.Character(1).Get() : 0;
            }
            c.button = ButtonForCharacter(start);
            for (int32_t k = 0; c.button < 0 && k < static_cast<int32_t>(GridCount()); ++k) {
                if (Selectable(k)) {
                    c.button = k;
                }
            }
            if (c.button < 0) {
                continue;
            }
            // Character buttons are one player each (exclusive, as the game's): a start someone is already
            // on (player 2's start, or a last pick another player now starts on) moves to the first free
            // character instead, so the cursor shows and two colours never share a box. Stacked (hidden
            // until it moves) only when every character is taken.
            if (Occupied(c.button, static_cast<int32_t>(i))) {
                for (int32_t k = 0; k < static_cast<int32_t>(GridCount()); ++k) {
                    if (Selectable(k) && !Occupied(k, static_cast<int32_t>(i))) {
                        c.button = k;
                        break;
                    }
                }
            }
            c.stacked = Occupied(c.button, static_cast<int32_t>(i));
            c.shown = -1;
            // (Test, MKW_TEST_EXTRA_MII=N: player 5 starts on the first Mii button, already choosing Mii N, so the
            // test pad's A takes it.)
            if (const char* test = i == 0 ? EnvSwitches::Get("MKW_TEST_EXTRA_MII") : nullptr; test != nullptr && ExtraMiisOn()) {
                for (int32_t k = 0; k < static_cast<int32_t>(GridCount()); ++k) {
                    if (IsMiiButton(k) && Selectable(k)) {
                        c.button = k;
                        c.stacked = false;
                        c.mii = static_cast<uint32_t>(std::atoi(test)) % (ConsoleMiis() + kGuestMiis);
                        c.choosing = LoadExtraMii(ctx, i, c.mii);
                        break;
                    }
                }
            }
        }
        bool moved = false;
        if (c.choosing && !IsMiiButton(c.button)) {
            c.choosing = false;
        }
        if (step.tick && c.choosing && !c.slot.picked && (step.dirBits & 12u) != 0) {
            // Choosing a Mii: left / right steps through them.
            const uint32_t total = ConsoleMiis() + kGuestMiis;
            c.mii = (c.mii + ((step.dirBits & 4u) != 0 ? 1u : total - 1u)) % total;
            LoadExtraMii(ctx, i, c.mii);
            ExtraMoved(c.slot, step);
            ButtonSound(ctx, c.button, 7, i);
            moved = true;
        } else if (step.tick && !c.slot.picked && !c.choosing) {
            const int32_t next = Neighbour(c.button, step.dirBits, static_cast<int32_t>(i));
            if (next >= 0) {
                const int32_t old = c.button;
                const bool wasStacked = c.stacked;
                c.button = next;
                c.stacked = false;
                if (!wasStacked) {
                    UntintButton(ctx, old);
                }
                moved = true;
                ExtraMoved(c.slot, step);
                ButtonSound(ctx, c.button, 7, i); // as PushButton::HandleSelect
            }
        }
        // Stacked: not shown, can't pick until it moves off the shared button.
        const ExtraPress press = ExtraButtons(c.slot, step, moved, c.stacked);
        if (c.stacked) {
            ShowExtraModel(i, false);
            continue;
        }
        ShowExtraModel(i, true);
        const bool onMii = IsMiiButton(c.button);
        if (press.a && !c.slot.picked && onMii && !c.choosing) {
            // First A on a Mii button: start choosing, on the Mii this player last looked at.
            if (LocalMiisPicked() >= kMaxLocalMiis) {
                ButtonSound(ctx, c.button, 6, i);
                RT_LOGF("eight-view", "menu: player %u: no more Miis this game (%u at most)%c", 5 + i, kMaxLocalMiis, 10);
            } else {
                c.mii %= ConsoleMiis() + kGuestMiis;
                c.choosing = LoadExtraMii(ctx, i, c.mii);
                ButtonSound(ctx, c.button, c.choosing ? 7 : 6, i);
            }
        } else if (press.b && c.choosing && !c.slot.picked) {
            c.choosing = false;
            ButtonSound(ctx, c.button, 6, i);
        } else if (press.a && !c.slot.picked && onMii && ExtraMii(i) == 0) {
            c.choosing = false; // (the Mii went away: choose again)
        } else if (press.a && !c.slot.picked) {
            c.slot.picked = true;
            c.choosing = false;
            c.character = Memory::Read32(GridButton(c.button) + kButtonCharacter);
            if (onMii) {
                c.character = MiiCharacter(ExtraMii(i), c.character);
            }
            EightViewPickSet(ExtraPick::kCharacter, i, c.character);
            ButtonSound(ctx, c.button, Memory::Read32(GridButton(c.button) + 592), i); // its click sound
            // As PushButton::HandleClick: the click animations (groups 2 and 3), and the model
            // "decided" as OnButtonDriverClick sets it.
            PlayGroupAnim(ctx, GridButton(c.button), 2, 0);
            PlayGroupAnim(ctx, GridButton(c.button), 3, 0);
            if (!onMii) {
                SwitchExtraModel(ctx, i, 1);
            }
            {
                const CpuContext saved = *ctx;
                ctx->gpr[3] = GridButton(c.button);
                // "OK": the game's own (2555 + p, in player 1-4's colour; the partner's for now: this
                // text path has the message lookup inlined, so a custom text can't be given).
                ctx->gpr[4] = 2555 + (i & 3u);
                ctx->gpr[5] = 0;
                MKW_GUEST_FUNC(8063DDB4)(ctx); // LayoutUIControl::SetMessage
                *ctx = saved;
            }
            if (!onMii) {
                PlayPickVoice(ctx, c.character, i % kNativeLocals); // (a Mii's voice: later, doc 90 step 3)
            }
            RT_LOGF("eight-view", "menu: player %u picks character %u%c", 5 + i, c.character, 10);
        } else if (press.b && c.slot.picked) {
            c.slot.picked = false;
            EightViewPickUndo(ExtraPick::kCharacter, i);
            ButtonSound(ctx, c.button, 6, i); // as the page's B
            c.choosing = onMii && ExtraMii(i) != 0; // (a Mii: back to choosing)
            if (!onMii) {
                SwitchExtraModel(ctx, i, 0);
            }
            ShowPickedOk(ctx, GridButton(c.button), false);
        }
        // (B with nothing picked does nothing, as for players 2-4: only player 1's goes back a page,
        // CharacterSelect::OnBackPress.)
        const uint32_t groups = Memory::Read32(GridButton(c.button) + kButtonAnimGroups);
        const uint32_t selectAnim = IsGuestPointer(groups) ? Memory::Read32(groups + kAnimGroupSize + 56) : 2u;
        const bool reshow = c.shown != c.button || selectAnim == 0 || selectAnim == 3; // a player 1-4 left it
        TintButton(ctx, c.button, kNativeLocals + i, c.slot.picked ? kPickedAlpha : kHoverAlpha, reshow);
        if (c.slot.picked) {
            // As CtrlMenuCharacterSelect::OnUpdate: the OK only once the click's group 3 animation has
            // moved on to its anim 1 (the flash first); each update, as the page's OnUpdate may hide it.
            const uint32_t clickAnim = IsGuestPointer(groups) ? Memory::Read32(groups + 3 * kAnimGroupSize + 56) : 1u;
            ShowPickedOk(ctx, GridButton(c.button), clickAnim == 1);
        }
        c.shown = c.button;
        if (onMii) {
            // A Mii: its face in the card's picture (no 3D figure yet, doc 90 step 4) and its name, once choosing;
            // before that the outfit's name and an empty picture.
            const uint32_t mii = c.choosing || c.slot.picked ? ExtraMii(i) : 0;
            ShowExtraModel(i, mii != 0 && ShowMiiFace(ctx, i));
            if (mii != 0) {
                SetMiiNameTag(ctx, i, mii, c.mii);
            } else {
                SetNameTag(ctx, i, Memory::Read32(GridButton(c.button) + kButtonCharacter));
            }
        } else {
            SetNameTag(ctx, i, Memory::Read32(GridButton(c.button) + kButtonCharacter));
            SetModel(ctx, i, Memory::Read32(GridButton(c.button) + kButtonCharacter));
        }
    }
    MarkExtraButtons();
    TestLogGamePicks(ctx, g_chars.page, "characters");
    SoloPicks(ctx, g_chars.page, true, [](uint32_t i) { return g_chars.cursor[i].slot.picked; });
    UpdateHeldNext(g_chars.next, ctx, AllExtrasPicked(), "characters", [] {});
}
} // namespace

// Menu::LoadNextPageWithDelayById from the character select (eight_view_picks.cpp's hook calls in
// first): held back while players 5-8 haven't all picked. Returns whether it was held.
bool EightViewMenuHoldKartNext(CpuContext* ctx); // below: the vehicle select's way on, likewise
bool EightViewMenuHoldTeamNext(CpuContext* ctx); // below: the team select's way on, likewise
bool EightViewMenuHoldCharacterNext(CpuContext* ctx) {
    if (EightViewMenuHoldKartNext(ctx) || EightViewMenuHoldTeamNext(ctx)) {
        return true;
    }
    const uint32_t page = ctx->gpr[3];
    if (ExtraPlayers() == 0 || EightViewPicksRoundActive() || page != g_chars.page || !IsPage(page, mkw::page::kCharacterSelect) ||
        AllExtrasPicked()) {
        return false;
    }
    HoldNext(g_chars.next, ctx, HeldKind::kWithDelay);
    RT_LOGF("eight-view", "menu: players 1-4 have picked; waiting for players 5-%u%c", kNativeLocals + ExtraPlayers(), 10);
    return true;
}

bool EightViewPicksRoundActive(); // eight_view_picks.cpp: players 5-8's own round (bank 1) is up

void EightViewMenuForgetCharacterMarks() {
    g_skipSet = {};
    g_skipPage = 0;
}

// Pages::CharacterSelect::OnActivate(page) (USA 0x80823018).
extern "C" void CharacterSelect_OnActivate_8083da78(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(8083DA78)(ctx);
    if (!InFiveToEightMenus() || EightViewPicksRoundActive()) {
        g_chars.page = 0;
        return;
    }
    g_chars.grid = page + kCharSelectGrid;
    if (g_skipPage == page) {
        UnmarkExtraButtons(); // left marked from the last visit
    }
    g_chars.page = page;
    ScaleRoster(page);
    g_chars.cursor = {};
    g_chars.next = {};
    EightViewPicksNewPass(ExtraPick::kCharacter); // everyone picks again, as players 1-4 do
    RT_LOGF("eight-view", "menu: character select with players 5-%u on the roster (%u buttons)%c", kNativeLocals + ExtraPlayers(),
            GridCount(), 10);
}
REGISTER_NATIVE_WRAPPER_AS(0x8083DA78, CharacterSelect_OnActivate_8083da78, "CharacterSelect_OnActivate_8083da78");

// Pages::CharacterSelect::AfterControlUpdate(page) (USA 0x8082335C): players 5-8's cursors.
extern "C" void CharacterSelect_AfterControlUpdate_8083ddbc(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(8083DDBC)(ctx);
    KeepExtrasHiddenInRound();
    ApplyEightLayout(ctx, page);
    ScaleRoster(page);
    TestJumpFromCharacterSelect(ctx, page);
    if (PAD_HLE_TestPadsActive()) { // (test: the game's own players 1-4 on this page, once)
        static uint32_t s_frames = 0;
        if (++s_frames == 90) {
            const uint32_t cmm = page + 1072;
            const uint32_t pad = mkw::SectionMgr::Get().SectionPadAddress();
            RT_LOGF("eight-view", "test: cursor manager mask %08X, players %08X%c", Memory::Read32(cmm + 4),
                    Memory::Read32(page + 1728), 10);
            for (uint32_t p = 0; p < 5; ++p) {
                const uint32_t h = cmm + 84 + p * 92;
                RT_LOGF("eight-view", "test: player %u cursor %08X on %u; pad slot id %08X new %08X status %08X holder %08X%c", p + 1,
                        Memory::Read32(h), Memory::Read8(h + 80), pad ? Memory::Read32(pad + 4 + p * 16) : 0u,
                        pad ? Memory::Read32(pad + 8 + p * 16) : 0u, pad ? Memory::Read32(pad + 12 + p * 16) : 0u,
                        pad ? Memory::Read32(pad + 16 + p * 16) : 0u, 10);
            }
        }
    }
    if (page == g_chars.page && g_chars.page != 0 && GridCount() > 0 && !EightViewPicksRoundActive()) {
        UpdateExtraCursors(ctx);
    }
    SoloPicksNoExtras(ctx, page, true);
}
REGISTER_NATIVE_WRAPPER_AS(0x8083DDBC, CharacterSelect_AfterControlUpdate_8083ddbc,
                           "CharacterSelect_AfterControlUpdate_8083ddbc");

// DriverModelControl::Load(control, name, player) (USA 0x806363F8): the name players 1-4's model
// controls are loaded with, for players 5-8's.
extern "C" void DriverModelControl_Load_805f32dc(CpuContext* ctx) {
    if (g_names.building && g_names.modelName == 0) {
        g_names.modelName = ctx->gpr[4];
    }
    MKW_GUEST_NEXT(805F32DC)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805F32DC, DriverModelControl_Load_805f32dc, "DriverModelControl_Load_805f32dc");
