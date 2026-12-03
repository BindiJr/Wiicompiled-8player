// Part of eight_view_menu.cpp: drift select.
// Included once from eight_view_menu.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_menu.cpp above the includes.

// ---- Part 4: the drift select (MultiDriftSelect, page 130), players 5-8 on the same page ------------
// (scratchpad study_kart_drift.md section 3.) Each of players 1-4 has a box (MultiKartBox, "MultiNULL4S"
// variant "<n>P") with two buttons ("drift_4": "ButtonAuto" = SectionParams drift 2, "ButtonManual" =
// 1) and a NoteModelControl picture ("PadEasyModel"). The page's code is for 4 (SectionParams +356 + 4p
// runs into the teams for p >= 4), so players 5-8 get the same controls built natively with no player
// of the page's cursor manager and no handlers, driven from pads 5-8: any direction moves between the
// two buttons, A picks, B un-picks. The page's way on (LoadNextPageById / ChangeSectionById, after the
// game's own "all players picked") waits for them (eight_view_picks.cpp calls in first); with their
// characters, vehicles and drift all picked here, their own round is skipped.
// Layout: the vehicle select's (two columns), from each player's 4-player cell.
void EightViewPicksSetShared(const std::array<uint32_t, 4>& characters, const std::array<uint32_t, 4>& vehicles,
                             const std::array<uint32_t, 4>& drifts); // eight_view_picks.cpp
namespace {
// UIControl::PlaySound(control, sound, player) (USA 0x8060C32C), player 1-4's table for 5-8.
void ButtonSoundOn(CpuContext* ctx, uint32_t control, uint32_t sound, uint32_t extra) {
    if (sound == 0 || sound > 0x1000 || !IsGuestPointer(control)) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = control;
    ctx->gpr[4] = sound;
    ctx->gpr[5] = extra & 3u;
    MKW_GUEST_FUNC(8063D74C)(ctx);
    *ctx = saved;
}
constexpr uint32_t kDriftPageBoxes = 1736, kDriftPageButtons = 72, kDriftPageModels = 992;
constexpr uint32_t kNoteModelSize = 384, kPushButtonSize = 596;

struct DriftPlayer {
    uint32_t box = 0, model = 0;
    std::array<uint32_t, 2> button{};
    uint32_t hover = 0;    // 0 Auto, 1 Manual
    int32_t shown = -1;    // the button last shown hovered
    bool picked = false;
    bool aHeld = true, bHeld = true;
    int32_t held = -1;
};
struct DriftScreen {
    uint32_t page = 0;
    bool building = false, grown = false;
    uint32_t groupCount = 0;
    uint32_t strings = 0;
    std::array<DriftPlayer, 4> player{};
    std::array<Place, 4> baseBox{};
    bool holding = false;
    uint32_t heldKind = 0; // 0 LoadNextPageById, 1 ChangeSectionById
    uint32_t heldId = 0, heldButton = 0;
    // Each player 5-8's last drift pick, the start next time; Manual (1) before their first, where players
    // 1-4 start (MultiDriftSelect::OnActivate: the button for SectionParams +356, Manual by default).
    std::array<uint32_t, 4> lastHover{1, 1, 1, 1};
};
DriftScreen g_drift;

enum DriftString : uint32_t {
    kDsControl = 0, kDsMultiNull = 16, kDsVariant = 32, kDsButton = 40, kDsDrift4 = 48, kDsAuto = 56,
    kDsManual = 72, kDsModel = 88, kDriftStringsSize = 104
};
uint32_t DriftStrings(CpuContext* ctx) {
    if (g_drift.strings != 0) {
        return g_drift.strings;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = kDriftStringsSize;
    MKW_GUEST_FUNC(80229DCC)(ctx); // operator new (while the page is built)
    const uint32_t s = ctx->gpr[3];
    *ctx = saved;
    if (!IsGuestPointer(s)) {
        return 0;
    }
    PutString(s + kDsControl, "control");
    PutString(s + kDsMultiNull, "MultiNULL4S");
    PutString(s + kDsButton, "button");
    PutString(s + kDsDrift4, "drift_4");
    PutString(s + kDsAuto, "ButtonAuto");
    PutString(s + kDsManual, "ButtonManual");
    PutString(s + kDsModel, "PadEasyModel");
    g_drift.strings = s;
    return s;
}

void BuildDriftControls(CpuContext* ctx, uint32_t page) {
    const uint32_t extras = ExtraPlayers();
    const uint32_t s = DriftStrings(ctx);
    if (extras == 0 || !g_drift.grown || s == 0) {
        RT_LOGF("eight-view", "menu: players 5-8's drift boxes not built%c", 10);
        return;
    }
    const CpuContext saved = *ctx;
    const uint32_t loader = (ctx->gpr[1] - 0x300u) & ~0xFu;
    ctx->gpr[1] = loader - 0x100u;
    for (uint32_t i = 0; i < extras; ++i) {
        DriftPlayer& dp = g_drift.player[i];
        dp.box = NewObject(ctx, kKartBoxSize, MKW_GADDR(8062B828)); // MultiKartBox::__ct
        if (dp.box == 0) {
            break;
        }
        ctx->gpr[3] = page;
        ctx->gpr[4] = g_drift.groupCount + i;
        ctx->gpr[5] = dp.box;
        ctx->gpr[6] = 0;
        MKW_GUEST_FUNC(8060246C)(ctx); // Page::AddControl
        char variant[8];
        std::snprintf(variant, sizeof(variant), "%uP", i + 1);
        PutString(s + kDsVariant, variant);
        Memory::Write32(loader, dp.box);
        ctx->gpr[3] = loader;
        ctx->gpr[4] = s + kDsControl;
        ctx->gpr[5] = s + kDsMultiNull;
        ctx->gpr[6] = s + kDsVariant;
        ctx->gpr[7] = 0;
        MKW_GUEST_FUNC(805C2C60)(ctx); // ControlLoader::Load
        ctx->gpr[3] = loader;
        ctx->gpr[4] = 0xFFFFFFFFu;
        MKW_GUEST_FUNC(805C2C20)(ctx); // ControlLoader::__dt
        ctx->gpr[3] = dp.box;
        ctx->gpr[4] = 2;
        MKW_GUEST_FUNC(8063D268)(ctx); // UIControl::InitControlGroup
        for (uint32_t sub = 0; sub < 2; ++sub) {
            const uint32_t button = NewObject(ctx, kPushButtonSize, MKW_GADDR(805BD3A8)); // PushButton::__ct
            if (button == 0) {
                break;
            }
            ctx->gpr[3] = dp.box;
            ctx->gpr[4] = sub;
            ctx->gpr[5] = button;
            MKW_GUEST_FUNC(8063D278)(ctx); // UIControl::AddControl
            ctx->gpr[3] = button;
            ctx->gpr[4] = s + kDsButton;
            ctx->gpr[5] = s + kDsDrift4;
            ctx->gpr[6] = s + (sub == 0 ? kDsAuto : kDsManual);
            ctx->gpr[7] = 0; // no player of the page's cursor manager
            ctx->gpr[8] = 0;
            ctx->gpr[9] = 0;
            MKW_GUEST_FUNC(805BD518)(ctx); // PushButton::Load
            Memory::Write32(button + 576, 4 * 2 + i * 2 + sub); // (its index, past players 1-4's)
            dp.button[sub] = button;
        }
        {
            dp.model = NewObject(ctx, kNoteModelSize, MKW_GADDR(805F42B4)); // NoteModelControl::__ct
            if (dp.model != 0) {
                ctx->gpr[3] = page;
                ctx->gpr[4] = g_drift.groupCount + extras + i;
                ctx->gpr[5] = dp.model;
                ctx->gpr[6] = 0;
                MKW_GUEST_FUNC(8060246C)(ctx); // Page::AddControl
                EightViewMenuModelsB(true);
                ctx->gpr[3] = dp.model;
                ctx->gpr[4] = s + kDsModel;
                ctx->gpr[5] = i;
                MKW_GUEST_FUNC(805F4348)(ctx); // NoteModelControl::Load
                EightViewMenuModelsB(false);
            }
        }
    }
    *ctx = saved;
    const uint32_t boxes = Memory::Read32(page + kDriftPageBoxes);
    for (uint32_t p = 0; p < 4 && IsGuestPointer(boxes); ++p) {
        g_drift.baseBox[p] = ReadPlace(boxes + p * kKartBoxSize);
        RT_LOGF("eight-view", "menu: drift box %u at %.1f,%.1f x%.2f%c", p + 1, g_drift.baseBox[p].x, g_drift.baseBox[p].y,
                g_drift.baseBox[p].sx, 10);
    }
    RT_LOGF("eight-view", "menu: drift boxes for players 5-%u%c", 4 + extras, 10);
}

bool AllDriftsPicked() {
    for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
        if (!g_drift.player[i].picked) {
            return false;
        }
    }
    return true;
}

// Players 1-8's drift boxes and pictures: the vehicle select's two columns. The picture control (at
// 0,0; its model_null pane at the player's spot) moves with its box.
void LayOutDriftPage(CpuContext* ctx, uint32_t page) {
    (void)ctx;
    const EightViewLayoutTuning& t = EightViewLayoutTuningNow();
    const uint32_t players = 4 + ExtraPlayers();
    const uint32_t rows = (players + 1) / 2;
    const float pitch = (t.bandTop - t.bandBottom) / static_cast<float>(rows);
    constexpr float kFourPlayerPitch = 155.0f;
    const float k = std::min(t.kartScale, pitch / kFourPlayerPitch);
    const uint32_t boxes = Memory::Read32(page + kDriftPageBoxes);
    const uint32_t models = Memory::Read32(page + kDriftPageModels);
    for (uint32_t p = 0; p < players && p < 8; ++p) {
        const Place& base = g_drift.baseBox[p & 3u];
        if (!base.set) {
            continue;
        }
        // Two columns, each player's box and picture together as in the game's own cells.
        const float nx = (p % 2 == 0 ? -1.0f : 1.0f) * t.kartColumnStep;
        const float ny = t.bandTop - pitch * (static_cast<float>(p / 2) + 0.5f) + t.kartRowLift - 20.0f; // (as playtested)
        const uint32_t box = p < 4 ? (IsGuestPointer(boxes) ? boxes + p * kKartBoxSize : 0) : g_drift.player[p - 4].box;
        if (IsGuestPointer(box)) {
            SetPos(box, nx, ny, k * base.sx, k * base.sy);
            PlaceChildren(box);
        }
        const uint32_t model = p < 4 ? (IsGuestPointer(models) ? models + p * kNoteModelSize : 0) : g_drift.player[p - 4].model;
        if (IsGuestPointer(model)) {
            SetPos(model, nx - k * base.x, ny - k * base.y, k, k);
        }
    }
}

// Players 5-8's picks from the shared pages: no round of their own.
void RecordSharedPicks() {
    std::array<uint32_t, 4> characters{}, vehicles{}, drifts{};
    if (EightViewMenuExtraCharacters(characters) && EightViewMenuExtraVehicles(vehicles)) {
        for (uint32_t i = 0; i < 4; ++i) {
            drifts[i] = g_drift.player[i].hover == 0 ? 2u : 1u;
        }
        EightViewPicksSetShared(characters, vehicles, drifts);
    }
}

void ReleaseHeldDriftNext(CpuContext* ctx) {
    if (!g_drift.holding) {
        return;
    }
    g_drift.holding = false;
    RecordSharedPicks();
    const CpuContext saved = *ctx;
    ctx->gpr[3] = g_drift.page;
    ctx->gpr[4] = g_drift.heldId;
    ctx->gpr[5] = g_drift.heldButton;
    if (g_drift.heldKind == 0) {
        MKW_GUEST_NEXT(80837720)(ctx); // Menu::LoadNextPageById, as the page asked
    } else {
        MKW_GUEST_NEXT(80837E40)(ctx); // Menu::ChangeSectionById
    }
    *ctx = saved;
    RT_LOGF("eight-view", "menu: players 5-%u have picked their drift; on%c", 4 + ExtraPlayers(), 10);
}

void ShowDriftHover(CpuContext* ctx, uint32_t i) {
    DriftPlayer& dp = g_drift.player[i];
    for (uint32_t sub = 0; sub < 2; ++sub) {
        const uint32_t button = dp.button[sub];
        if (!IsGuestPointer(button)) {
            continue;
        }
        const bool on = sub == dp.hover;
        if (on && dp.shown != static_cast<int32_t>(sub)) {
            PlaySelectAnim(ctx, button, 1); // FreeToSelect
        } else if (!on && dp.shown == static_cast<int32_t>(sub)) {
            PlaySelectAnim(ctx, button, 3); // SelectToFree
        }
        if (on) {
            // As PushButton::Update colours a hovered button for players 1-4: the frame (+584) in the
            // player's two colours, the inside (+588) in their single colour (see-through).
            int16_t a[4], b[4];
            EightViewSlotColours(4 + i, a, b);
            const int16_t single[4] = {a[0], a[1], a[2], static_cast<int16_t>(Memory::Read16(MKW_GADDR(80895CC0) + 24 + 16 + 6))};
            SetPaneColours(ctx, Memory::Read32(button + kButtonFramePane), a, b);
            SetPaneColours(ctx, Memory::Read32(button + 588), single, single);
        }
        // The other button greyed while picked, as the page does (+128).
        Memory::Write8(button + 128, dp.picked && !on ? 1 : 0);
    }
    dp.shown = static_cast<int32_t>(dp.hover);
}

void UpdateDriftPlayers(CpuContext* ctx) {
    for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
        DriftPlayer& dp = g_drift.player[i];
        if (dp.button[0] == 0 || dp.button[1] == 0) {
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
        const bool dir = (b & (PAD_BUTTON_LEFT | PAD_BUTTON_RIGHT | PAD_BUTTON_UP | PAD_BUTTON_DOWN)) != 0 ||
                         (there && (std::abs(status.stickX) > 40 || std::abs(status.stickY) > 40));
        bool moved = false;
        if (!dir) {
            dp.held = -1;
        } else {
            dp.held = dp.held < 0 ? 0 : dp.held + 1;
            if (!dp.picked && (dp.held == 0 || (dp.held >= 15 && dp.held % 15 == 0))) {
                dp.hover ^= 1u;
                ButtonSoundOn(ctx, dp.button[dp.hover], 7, i);
                moved = true;
            }
        }
        if (!moved) {
            if (a && !dp.aHeld && !dp.picked) {
                dp.picked = true;
                g_drift.lastHover[i] = dp.hover;
                PlayGroupAnim(ctx, dp.button[dp.hover], 2, 0);
                PlayGroupAnim(ctx, dp.button[dp.hover], 3, 0);
                ButtonSoundOn(ctx, dp.button[dp.hover], Memory::Read32(dp.button[dp.hover] + 592), i);
                RT_LOGF("eight-view", "menu: player %u picks drift %s%c", 5 + i, dp.hover == 0 ? "auto" : "manual", 10);
            } else if (back && !dp.bHeld && dp.picked) {
                dp.picked = false;
                ButtonSoundOn(ctx, dp.button[dp.hover], 6, i);
            }
        }
        dp.aHeld = a;
        dp.bHeld = back;
        ShowDriftHover(ctx, i);
    }
    if (g_drift.holding && AllDriftsPicked()) {
        ReleaseHeldDriftNext(ctx);
    }
}
} // namespace

// Page::InitControlGroup for the drift select being built: room for players 5-8's boxes and pictures.
bool EightViewMenuGrowDriftGroup(CpuContext* ctx) {
    if (!g_drift.building || g_drift.grown) {
        return false;
    }
    g_drift.grown = true;
    g_drift.groupCount = ctx->gpr[4];
    ctx->gpr[4] += 2u * ExtraPlayers();
    return true;
}

// Menu::LoadNextPageById (kind 0) / ChangeSectionById (kind 1) from the drift select: held while players
// 5-8 are still picking (released by UpdateDriftPlayers).
bool EightViewMenuHoldDriftNext(CpuContext* ctx, uint32_t kind) {
    const uint32_t page = ctx->gpr[3];
    if (ExtraPlayers() == 0 || page != g_drift.page || page == 0 || Memory::Read32(page + 4) != 130) {
        return false;
    }
    if (AllDriftsPicked()) {
        RecordSharedPicks(); // players 5-8 were done first: on at once (no round: EightViewMenuDriftShared)
        return false;
    }
    g_drift.holding = true;
    g_drift.heldKind = kind;
    g_drift.heldId = ctx->gpr[4];
    g_drift.heldButton = ctx->gpr[5];
    RT_LOGF("eight-view", "menu: players 1-4 have picked their drift; waiting for players 5-%u%c", 4 + ExtraPlayers(), 10);
    return true;
}

// Whether `page` is the drift select with players 5-8 on it (shared pages): then they have no round of
// their own after it (eight_view_picks.cpp WantsRound).
bool EightViewMenuDriftShared(uint32_t page) {
    return ExtraPlayers() > 0 && page != 0 && page == g_drift.page;
}

// Pages::MultiDriftSelect::OnInit(page) (USA 0x808552A8).
extern "C" void MultiDriftSelect_OnInit_8084aac4(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    const std::array<uint32_t, 4> last = g_drift.lastHover;
    g_drift = {};
    g_drift.lastHover = last;
    static const bool s_shared = std::getenv("MKW_EIGHT_VIEW_SHARED_KARTS") == nullptr ||
                                 std::strcmp(std::getenv("MKW_EIGHT_VIEW_SHARED_KARTS"), "0") != 0;
    g_drift.building = s_shared && InFiveToEightMenus() && !EightViewPicksRoundActive();
    MKW_GUEST_NEXT(8084AAC4)(ctx);
    const bool build = g_drift.building;
    g_drift.building = false;
    if (build) {
        g_drift.page = page;
        BuildDriftControls(ctx, page);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8084AAC4, MultiDriftSelect_OnInit_8084aac4, "MultiDriftSelect_OnInit_8084aac4");

// Pages::MultiDriftSelect::OnActivate(page) (USA 0x80855A64).
extern "C" void MultiDriftSelect_OnActivate_8084b280(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(8084B280)(ctx);
    if (page != g_drift.page || page == 0 || EightViewPicksRoundActive()) {
        return;
    }
    g_drift.holding = false;
    for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
        DriftPlayer& dp = g_drift.player[i];
        dp.hover = g_drift.lastHover[i];
        dp.shown = -1;
        dp.picked = false;
        dp.aHeld = dp.bHeld = true;
        dp.held = -1;
        for (uint32_t sub = 0; sub < 2; ++sub) {
            if (IsGuestPointer(dp.button[sub])) {
                PlaySelectAnim(ctx, dp.button[sub], 0); // Free
                Memory::Write8(dp.button[sub] + 128, 0);
            }
        }
    }
    LayOutDriftPage(ctx, page);
}
REGISTER_NATIVE_WRAPPER_AS(0x8084B280, MultiDriftSelect_OnActivate_8084b280, "MultiDriftSelect_OnActivate_8084b280");

// Pages::MultiDriftSelect::AfterControlUpdate(page) (USA 0x80855B6C).
extern "C" void MultiDriftSelect_AfterControlUpdate_8084b388(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(8084B388)(ctx);
    if (page == g_drift.page && page != 0 && !EightViewPicksRoundActive()) {
        LayOutDriftPage(ctx, page);
        UpdateDriftPlayers(ctx);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8084B388, MultiDriftSelect_AfterControlUpdate_8084b388,
                           "MultiDriftSelect_AfterControlUpdate_8084b388");
