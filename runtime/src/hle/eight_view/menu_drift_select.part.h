// Part of eight_view_menu.cpp: drift select.
// Included once from eight_view_menu.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_menu.cpp above the includes.

// ---- Part 4: the drift select (MultiDriftSelect, page 130), players 5-8 on the same page ------------
// (scratchpad study_kart_drift.md section 3.) Each of players 1-4 has a box (MultiKartBox, "MultiNULL4S"
// variant "<n>P") with two buttons ("drift_4": "ButtonAuto" = SectionParams drift 2, "ButtonManual" =
// 1) and a NoteModelControl picture ("PadEasyModel"). The page's code is for 4 (SectionParams +356 + 4p
// runs into the teams for p >= 4), so players 5-8 get the same controls built natively with no player
// of the page's cursor manager and no handlers, driven from pads 5-8 (menu_extra_players.part.h): any
// direction moves between the two buttons, A picks, B un-picks. The page's way on (LoadNextPageById / ChangeSectionById, after the
// game's own "all players picked") waits for them (eight_view_picks.cpp calls in first); with their
// characters, vehicles and drift all picked here, their own round is skipped.
// Layout: the vehicle select's (two columns), from each player's 4-player cell.
bool EightViewPicksSetShared(); // eight_view_picks.cpp: the store's picks are the races' now
namespace {
constexpr uint32_t kDriftPageBoxes = 1736, kDriftPageButtons = 72, kDriftPageModels = 992;
constexpr uint32_t kNoteModelSize = 384, kPushButtonSize = 596;

struct DriftPlayer {
    uint32_t box = 0, model = 0;
    std::array<uint32_t, 2> button{};
    uint32_t hover = 0;    // 0 Auto, 1 Manual
    int32_t shown = -1;    // the button last shown hovered
    ExtraSlot slot;        // input and whether picked
};
struct DriftScreen {
    uint32_t page = 0;
    bool building = false, grown = false;
    uint32_t groupCount = 0;
    uint32_t strings = 0;
    std::array<DriftPlayer, kExtraLocals> player{};
    std::array<Place, kNativeLocals> baseBox{};
    HeldNext next; // the page's way on (LoadNextPageById or ChangeSectionById), held while 5-8 pick
};

// The button for a drift value (SectionParams: 2 the first button, 1 the second), and back.
uint32_t DriftButton(uint32_t drift) { return drift == mkw::SectionParams::kDriftFirstButton ? 0u : 1u; }
uint32_t DriftValue(uint32_t button) {
    return button == 0 ? mkw::SectionParams::kDriftFirstButton : mkw::SectionParams::kDriftSecondButton;
}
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
            Memory::Write32(button + 576, kNativeLocals * 2 + i * 2 + sub); // (its index, past players 1-4's)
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
                const BankScope bank(i / kNativeLocals); // (player 5+i: bank 1 for 5-8, bank 2 for 9-12; slot i % 4)
                EightViewMenuModelsB(true);
                ctx->gpr[3] = dp.model;
                ctx->gpr[4] = s + kDsModel;
                ctx->gpr[5] = i % kNativeLocals;
                MKW_GUEST_FUNC(805F4348)(ctx); // NoteModelControl::Load
                EightViewMenuModelsB(false);
            }
        }
    }
    *ctx = saved;
    const uint32_t boxes = Memory::Read32(page + kDriftPageBoxes);
    for (uint32_t p = 0; p < kNativeLocals && IsGuestPointer(boxes); ++p) {
        g_drift.baseBox[p] = ReadPlace(boxes + p * kKartBoxSize);
        RT_LOGF("eight-view", "menu: drift box %u at %.1f,%.1f x%.2f%c", p + 1, g_drift.baseBox[p].x, g_drift.baseBox[p].y,
                g_drift.baseBox[p].sx, 10);
    }
    RT_LOGF("eight-view", "menu: drift boxes for players 5-%u%c", kNativeLocals + extras, 10);
}

bool AllDriftsPicked() {
    for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
        if (!g_drift.player[i].slot.picked) {
            return false;
        }
    }
    return true;
}

// A drift row with Modern and Classic side by side (more than 8 players, M13: the user's pick, Dec 10, 2026), at the
// window's edge: the kart outermost, then the two buttons. Sizes at scale 1 in layout units, from the captures: a
// button 152 x 72 (the box's two sit at local y +-35), a kart picture 85 wide, 121 out from its box and 19 below.
constexpr float kDriftButtonW = 152.0f, kDriftButtonH = 72.0f, kDriftKartW = 85.0f, kDriftPictureOutX = 121.0f;
constexpr float kDriftEdgeMargin = 10.0f;
float DriftSideBySideScale(float pitch) { return std::min(0.55f, pitch * 0.85f / kDriftButtonH); }
void LayOutDriftRowSideBySide(uint32_t box, uint32_t model, const Place& base, bool left, float ny, float pitch) {
    constexpr float kButtonW = kDriftButtonW, kKartW = kDriftKartW, kPictureOutX = kDriftPictureOutX, kPictureDownY = 19.0f;
    constexpr float kMargin = kDriftEdgeMargin, kGap = 6.0f;
    const float k = DriftSideBySideScale(pitch);
    const float edge = 304.0f + SideColumnsOut() - kMargin; // (8 players or fewer: the centred 16:9 frame, as the other pages)
    const float dir = left ? 1.0f : -1.0f; // inward from the edge
    const float kartX = dir * -(edge - k * kKartW / 2.0f);
    const float firstX = kartX + dir * (k * kKartW / 2.0f + kGap + k * kButtonW / 2.0f); // the button next to the kart
    const float secondX = firstX + dir * (k * kButtonW + kGap);
    // Modern (child 0) then Classic (child 1), left to right in both columns.
    const float modernX = left ? firstX : secondX, classicX = left ? secondX : firstX;
    if (IsGuestPointer(box)) {
        SetPos(box, (modernX + classicX) / 2.0f, ny, k * base.sx, k * base.sy);
        PlaceChildren(box);
        const uint32_t group = box + 104, controls = Memory::Read32(group), n = Memory::Read32(group + 16);
        for (uint32_t c = 0; IsGuestPointer(controls) && c < n && c < 2; ++c) {
            const uint32_t child = Memory::Read32(controls + c * 4);
            if (IsGuestPointer(child)) {
                Memory::WriteFloat32(child + 28, c == 0 ? modernX : classicX);
                Memory::WriteFloat32(child + 32, ny);
                PlaceChildren(child);
            }
        }
    }
    if (IsGuestPointer(model)) {
        // The picture shows at control + k * (box place + its offset from the box): the control so it lands at kartX, ny.
        const float offX = left ? -kPictureOutX : kPictureOutX;
        SetPos(model, kartX - k * (base.x + offX), ny - k * (base.y - kPictureDownY), k, k);
    }
}

// Players 1-N's drift boxes and pictures: the vehicle select's two columns (side by side past 8 players). The picture
// control (at 0,0; its model_null pane at the player's spot) moves with its box.
// The drift select on the cards (EightViewCardFor): the kart in the picture box at the vehicle select's size
// (the card's figureScale; the drift select draws the kart 77/83 as big), Modern | Classic side by side in the rest
// (the box as the game builds it has two 152 x 72 buttons, middles 70 apart, one over the other).
// MKW_DRIFT_SIDE_BY_SIDE=stacked: the cards' Modern over Classic (bigger buttons at 8 players or fewer).
bool DriftCardsStacked() {
    static const bool stacked = [] {
        const char* v = EnvSwitches::Get("MKW_DRIFT_SIDE_BY_SIDE");
        return v != nullptr && std::strcmp(v, "stacked") == 0;
    }();
    return stacked;
}
struct DriftCardPanes {
    uint32_t page = 0;
    std::array<uint32_t, kMaxLocals> pane{};
};
DriftCardPanes g_driftCards;
void LayOutDriftPageCards(CpuContext* ctx, uint32_t page) {
    constexpr float kButtonsW = 152.0f, kButtonsH = 142.0f; // (stacked: the box's two buttons, middles 70 apart)
    if (g_driftCards.page != page) {
        g_driftCards = {};
        g_driftCards.page = page;
    }
    const uint32_t players = kNativeLocals + ExtraPlayers();
    const uint32_t boxes = Memory::Read32(page + kDriftPageBoxes);
    const uint32_t models = Memory::Read32(page + kDriftPageModels);
    for (uint32_t p = 0; p < players && p < kMaxLocals; ++p) {
        const Place& base = g_drift.baseBox[p % kNativeLocals];
        EightViewCard c;
        if (!base.set || !EightViewCardForPage(players, p, MenuLayerHalfWidth(), EightViewCardPage::Drift, c)) {
            continue;
        }
        const uint32_t box = p < kNativeLocals ? (IsGuestPointer(boxes) ? boxes + p * kKartBoxSize : 0) : g_drift.player[p - kNativeLocals].box;
        const uint32_t model = p < kNativeLocals ? (IsGuestPointer(models) ? models + p * kNoteModelSize : 0) : g_drift.player[p - kNativeLocals].model;
        const float k = c.figureScale * kDriftKartToVehicle; // (the vehicle select's kart, drawn 77/83 as big here)
        if (IsGuestPointer(box)) {
            if (DriftCardsStacked()) {
                const float f = std::min(c.areaW / kButtonsW, c.innerH / kButtonsH);
                SetPos(box, c.areaX, c.cy, f * base.sx, f * base.sy);
                PlaceChildren(box);
            } else {
                // Modern | Classic side by side (user, Dec 11, 2026: reads easier), fitted to the area.
                constexpr float kGap = kCardDriftGap;
                const float f = c.textScale; // (one text size on the three pages: EightViewCardForPage)
                const float half = (f * kDriftButtonW + kGap) / 2.0f;
                SetPos(box, c.textX, c.cy, f * base.sx, f * base.sy);
                PlaceChildren(box);
                const uint32_t group = box + 104, controls = Memory::Read32(group), n = Memory::Read32(group + 16);
                for (uint32_t i = 0; IsGuestPointer(controls) && i < n && i < 2; ++i) {
                    const uint32_t child = Memory::Read32(controls + i * 4);
                    if (IsGuestPointer(child)) { // Modern (child 0) left, Classic right, in both columns
                        // Its local place too (in the box's units), so the game's own placing from it (its picked /
                        // not-picked moves) keeps it beside the other, not back over it.
                        const float boxScale = f * base.sx;
                        if (boxScale > 0.0f) {
                            Memory::WriteFloat32(child + 4, (i == 0 ? -half : half) / boxScale);
                            Memory::WriteFloat32(child + 8, 0.0f);
                        }
                        Memory::WriteFloat32(child + 28, c.textX + (i == 0 ? -half : half));
                        Memory::WriteFloat32(child + 32, c.cy);
                        PlaceChildren(child);
                    }
                }
            }
        }
        const float offX = c.left ? -kDriftPictureOutX : kDriftPictureOutX; // (before the game moves model_null)
        PlaceCardPicture(ctx, model, g_driftCards.pane[p], c.pictureX, c.cy + kCardKartDown / kDriftKartToVehicle * k, k, base.x + offX, base.y - 19.0f); // (its middle below the anchor)
    }
}

void LayOutDriftPage(CpuContext* ctx, uint32_t page) {
    if (EightViewCardsOn()) {
        LayOutDriftPageCards(ctx, page);
        return;
    }
    const EightViewLayoutTuning& t = EightViewLayoutTuningNow();
    const uint32_t players = kNativeLocals + ExtraPlayers();
    const uint32_t rows = (players + 1) / 2;
    const float pitch = (t.bandTop - t.bandBottom) / static_cast<float>(rows);
    constexpr float kFourPlayerPitch = 155.0f;
    const float k = std::min(t.kartScale, pitch / kFourPlayerPitch);
    // Side by side when that row is bigger than Modern over Classic (4+ rows: 7-12 players; until Dec 11, 2026 only
    // past 8 players, so 7-8 players' rows were smaller than 9-12's). MKW_DRIFT_SIDE_BY_SIDE=old: past 8 only.
    static const bool s_oldRule = [] {
        const char* v = EnvSwitches::Get("MKW_DRIFT_SIDE_BY_SIDE");
        return v != nullptr && std::strcmp(v, "old") == 0;
    }();
    const bool sideBySide = s_oldRule ? players > kEightLocals : DriftSideBySideScale(pitch) > k;
    // Modern over Classic: the columns no further out than keeps the kart picture (121 out from its box) inside the
    // centred 16:9 frame (at 5-6 players k = 0.65 put it 16 units past the edge, cut off).
    const float columnX = std::min(t.kartColumnStep, 304.0f - kDriftEdgeMargin - k * (kDriftPictureOutX + kDriftKartW / 2.0f));
    const uint32_t boxes = Memory::Read32(page + kDriftPageBoxes);
    const uint32_t models = Memory::Read32(page + kDriftPageModels);
    for (uint32_t p = 0; p < players && p < kMaxLocals; ++p) {
        const Place& base = g_drift.baseBox[p % kNativeLocals];
        if (!base.set) {
            continue;
        }
        // Two columns, each player's box and picture together as in the game's own cells.
        const float nx = (p % 2 == 0 ? -1.0f : 1.0f) * columnX;
        const float ny = t.bandTop - pitch * (static_cast<float>(p / 2) + 0.5f) + t.kartRowLift - 20.0f; // (as playtested)
        const uint32_t box = p < kNativeLocals ? (IsGuestPointer(boxes) ? boxes + p * kKartBoxSize : 0) : g_drift.player[p - kNativeLocals].box;
        const uint32_t model = p < kNativeLocals ? (IsGuestPointer(models) ? models + p * kNoteModelSize : 0) : g_drift.player[p - kNativeLocals].model;
        if (sideBySide) {
            LayOutDriftRowSideBySide(box, model, base, p % 2 == 0, ny + 20.0f, pitch);
            continue;
        }
        if (IsGuestPointer(box)) {
            SetPos(box, nx, ny, k * base.sx, k * base.sy);
            PlaceChildren(box);
        }
        if (IsGuestPointer(model)) {
            SetPos(model, nx - k * base.x, ny - k * base.y, k, k);
        }
    }
}

// Players 5-8's picks from the shared pages are the races' now: no round of their own.
void RecordSharedPicks() {
    if (!EightViewPicksSetShared()) {
        RT_LOGF("eight-view", "menu: players 5-8's characters or vehicles not all picked; their picks not recorded%c", 10);
    }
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
            EightViewSlotColours(kNativeLocals + i, a, b);
            const int16_t single[4] = {a[0], a[1], a[2], static_cast<int16_t>(Memory::Read16(MKW_GADDR(80895CC0) + 24 + 16 + 6))};
            SetPaneColours(ctx, Memory::Read32(button + kButtonFramePane), a, b);
            SetPaneColours(ctx, Memory::Read32(button + 588), single, single);
        }
        // The other button greyed while picked, as the page does (+128).
        Memory::Write8(button + 128, dp.slot.picked && !on ? 1 : 0);
    }
    dp.shown = static_cast<int32_t>(dp.hover);
}

void UpdateDriftPlayers(CpuContext* ctx) {
    for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
        DriftPlayer& dp = g_drift.player[i];
        if (dp.button[0] == 0 || dp.button[1] == 0) {
            continue;
        }
        const ExtraStep step = ReadExtraStep(i, dp.slot);
        bool moved = false;
        if (step.tick && !dp.slot.picked) {
            dp.hover ^= 1u;
            ExtraSound(ctx, dp.button[dp.hover], 7, i);
            moved = true;
            ExtraMoved(dp.slot, step);
        }
        const ExtraPress press = ExtraButtons(dp.slot, step, moved);
        if (press.a && !dp.slot.picked) {
            dp.slot.picked = true;
            EightViewPickSet(ExtraPick::kDrift, i, DriftValue(dp.hover));
            PlayGroupAnim(ctx, dp.button[dp.hover], 2, 0);
            PlayGroupAnim(ctx, dp.button[dp.hover], 3, 0);
            ExtraSound(ctx, dp.button[dp.hover], Memory::Read32(dp.button[dp.hover] + 592), i);
            RT_LOGF("eight-view", "menu: player %u picks drift %s%c", 5 + i, dp.hover == 0 ? "auto (Modern)" : "manual (Classic)", 10);
        } else if (press.b && dp.slot.picked) {
            dp.slot.picked = false;
            EightViewPickUndo(ExtraPick::kDrift, i);
            ExtraSound(ctx, dp.button[dp.hover], 6, i);
        }
        // (B with nothing picked does nothing, as for players 2-4: MultiDriftSelect::OnBackPress goes
        // back a page only for player 1.)
        ShowDriftHover(ctx, i);
    }
    TestLogGamePicks(ctx, g_drift.page, "drift");
    SoloPicks(ctx, g_drift.page, false, [](uint32_t i) { return g_drift.player[i].slot.picked; });
    UpdateHeldNext(g_drift.next, ctx, AllDriftsPicked(), "drift", [] { RecordSharedPicks(); });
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
    if (ExtraPlayers() == 0 || EightViewPicksRoundActive() || page != g_drift.page || !IsPage(page, mkw::page::kMultiDriftSelect)) {
        return false; // (in a 9-12 player game's round, the page is players 9-N's)
    }
    if (AllDriftsPicked()) {
        RecordSharedPicks(); // players 5-8 were done first: on at once (no round: EightViewMenuDriftShared)
        return false;
    }
    HoldNext(g_drift.next, ctx, kind == 0 ? HeldKind::kById : HeldKind::kSection);
    RT_LOGF("eight-view", "menu: players 1-4 have picked their drift; waiting for players 5-%u%c", kNativeLocals + ExtraPlayers(), 10);
    return true;
}

// Whether `page` is the drift select with players 5-8 on it (shared pages): then they have no round of
// their own after it (eight_view_picks.cpp WantsRound).
bool EightViewMenuDriftShared(uint32_t page) {
    return ExtraPlayers() > 0 && page != 0 && page == g_drift.page && !EightViewPicksRoundActive();
}

// "Simple" controls (docs/8-player/42 section 0): the first button (the game's Automatic) picks the Simple
// input scheme and the second the base game's layout. The user named them (Dec 6, 2026): "Modern" and
// "Classic", on every drift page: the 1-player DriftSelect, the 2-4 player MultiDriftSelect and players 5-8's
// boxes. (The pick itself: eight_view/race_input.part.h.) The game's buttons are found as the pages load them
// (PushButton::Load with the variant "ButtonAuto" / "ButtonManual", reported from main_menu.part.h's hook),
// labelled then and again when the page activates. The texts have the style of the game's instruction line
// (kInstructionStyleMessage).
namespace {
void LabelButton(CpuContext* ctx, uint32_t button, const char* text) {
    if (!IsGuestPointer(button)) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = button;
    // A positive index (EightViewCustomMessage): the buttons' text panes go through Text::PaneHandler's
    // GetBMGInfo, which takes the menus' negative custom index as "not found" and hides the pane (round 8: the
    // 8-player drift page's blank buttons).
    ctx->gpr[4] = EightViewCustomMessage(kInstructionStyleMessage, text);
    ctx->gpr[5] = 0;
    MKW_GUEST_FUNC(8063DDB4)(ctx); // LayoutUIControl::SetMessage
    *ctx = saved;
}

constexpr const char* kSchemeNames[2] = {"Modern", "Classic"}; // first button (Simple), second (Manual)

struct SchemeButton {
    uint32_t page = 0, button = 0, sub = 0;
};
struct SchemeButtons {
    uint32_t loadingPage = 0;              // a drift page being built (its OnInit), else 0
    std::vector<SchemeButton> buttons;     // the drift pages' own buttons, from their OnInit
};
SchemeButtons g_scheme;

// Around a drift page's OnInit: the buttons it loads are its scheme buttons (a page built again starts over).
class SchemeLoadScope {
public:
    explicit SchemeLoadScope(uint32_t page) {
        auto& v = g_scheme.buttons;
        v.erase(std::remove_if(v.begin(), v.end(), [page](const SchemeButton& b) { return b.page == page; }), v.end());
        g_scheme.loadingPage = page;
    }
    ~SchemeLoadScope() { g_scheme.loadingPage = 0; }
    SchemeLoadScope(const SchemeLoadScope&) = delete;
    SchemeLoadScope& operator=(const SchemeLoadScope&) = delete;
};

void LabelDriftPage(CpuContext* ctx, uint32_t page) {
    uint32_t labelled = 0;
    for (const SchemeButton& b : g_scheme.buttons) {
        if (b.page == page) {
            LabelButton(ctx, b.button, kSchemeNames[b.sub]);
            ++labelled;
        }
    }
    if (page == g_drift.page) {
        for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
            for (uint32_t sub = 0; sub < 2; ++sub) {
                LabelButton(ctx, g_drift.player[i].button[sub], kSchemeNames[sub]);
                labelled += IsGuestPointer(g_drift.player[i].button[sub]) ? 1 : 0;
            }
        }
    }
    RT_LOGF("eight-view", "menu: drift page %08X: %u buttons say Modern / Classic%c", page, labelled, 10);
}
} // namespace

// PushButton::Load(button, dir, ctrl, variant, ...) just ran (main_menu.part.h's hook, eight_view_mode.cpp):
// while a drift page is being built, its "ButtonAuto" / "ButtonManual" buttons get the scheme names.
void EightViewMenuDriftButtonLoaded(CpuContext* ctx, uint32_t button, uint32_t variant) {
    if (g_scheme.loadingPage == 0 || !IsGuestPointer(button) || !IsGuestPointer(variant)) {
        return;
    }
    char name[24] = {};
    for (uint32_t k = 0; k + 1 < sizeof(name); ++k) {
        name[k] = static_cast<char>(Memory::Read8(variant + k));
        if (name[k] == 0) {
            break;
        }
    }
    const int32_t sub = std::strcmp(name, "ButtonAuto") == 0 ? 0 : std::strcmp(name, "ButtonManual") == 0 ? 1 : -1;
    if (sub < 0) {
        return;
    }
    g_scheme.buttons.push_back({g_scheme.loadingPage, button, static_cast<uint32_t>(sub)});
    LabelButton(ctx, button, kSchemeNames[sub]);
}

void FrameCaptureNamed(const char* name); // frame_capture.cpp

// Test switch MKW_CAPTURE_DRIFT_PAGE=1: frames of the 8-player drift page 20, 45 and 90 updates after it
// activates (drift-page-NNN.bmp in MKW_CAPTURE_DIR), to check the buttons' labels.
void CaptureDriftPage(bool activated) {
    static const bool s_on = [] {
        const char* v = EnvSwitches::Get("MKW_CAPTURE_DRIFT_PAGE");
        return v != nullptr && v[0] != 0 && v[0] != '0';
    }();
    static uint32_t s_updates = 0;
    if (!s_on) {
        return;
    }
    s_updates = activated ? 0 : s_updates + 1;
    if (s_updates == 20 || s_updates == 45 || s_updates == 90) {
        char name[32];
        std::snprintf(name, sizeof(name), "drift-page-%03u", s_updates);
        FrameCaptureNamed(name);
    }
}

// Pages::DriftSelect::OnInit(page) (USA 0x8082E7E8): the 1-player drift page.
extern "C" void DriftSelect_OnInit_8084ddfc(CpuContext* ctx) {
    const SchemeLoadScope scope(ctx->gpr[3]);
    MKW_GUEST_NEXT(8084DDFC)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8084DDFC, DriftSelect_OnInit_8084ddfc, "DriftSelect_OnInit_8084ddfc");

// Pages::DriftSelect::OnActivate(page) (USA 0x8082EB28).
extern "C" void DriftSelect_OnActivate_8084e13c(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(8084E13C)(ctx);
    if (IsGuestPointer(page)) {
        LabelDriftPage(ctx, page);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8084E13C, DriftSelect_OnActivate_8084e13c, "DriftSelect_OnActivate_8084e13c");

// Pages::MultiDriftSelect::OnInit(page) (USA 0x808552A8).
extern "C" void MultiDriftSelect_OnInit_8084aac4(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    g_drift = {};
    static const bool s_shared = EnvSwitches::Get("MKW_EIGHT_VIEW_SHARED_KARTS") == nullptr ||
                                 std::strcmp(EnvSwitches::Get("MKW_EIGHT_VIEW_SHARED_KARTS"), "0") != 0;
    g_drift.building = s_shared && InFiveToEightMenus() && !EightViewPicksRoundActive();
    {
        const SchemeLoadScope scope(page); // (below: the scheme buttons' names)
        MKW_GUEST_NEXT(8084AAC4)(ctx);
    }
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
    if (IsGuestPointer(page)) {
        LabelDriftPage(ctx, page);
    }
    if (page != g_drift.page || page == 0 || EightViewPicksRoundActive()) {
        return;
    }
    g_drift.next = {};
    CaptureDriftPage(true);
    EightViewPicksNewPass(ExtraPick::kDrift); // everyone picks again, as players 1-4 do
    for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
        DriftPlayer& dp = g_drift.player[i];
        // Their last pick, else Manual, where players 1-4 start (MultiDriftSelect::OnActivate: the button
        // for SectionParams' drift, Manual by default).
        const int32_t last = EightViewPickLast(ExtraPick::kDrift, i);
        dp.hover = last >= 0 ? DriftButton(static_cast<uint32_t>(last)) : 1u;
        dp.shown = -1;
        ResetExtraSlot(dp.slot);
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
    KeepExtrasHiddenInRound();
    if (page == g_drift.page && page != 0) {
        CaptureDriftPage(false);
    }
    if (page == g_drift.page && page != 0 && !EightViewPicksRoundActive()) {
        LayOutDriftPage(ctx, page);
        UpdateDriftPlayers(ctx);
    }
    SoloPicksNoExtras(ctx, page, false);
}
REGISTER_NATIVE_WRAPPER_AS(0x8084B388, MultiDriftSelect_AfterControlUpdate_8084b388,
                           "MultiDriftSelect_AfterControlUpdate_8084b388");

// A 9-12 player game's round for players 9-N (eight_view_picks.cpp) runs on the same character, vehicle and drift
// pages as players 1-8's shared pass: players 5-8's name tags, figures and boxes from that pass are hidden while it
// runs (their updates stop then, so they would stand still with their own picks), and their marks on the character
// grid forgotten; shown again when the round ends.
void EightViewMenuHideExtrasForRound(bool hide) {
    HideExtrasControls(hide);
    if (hide) {
        EightViewMenuForgetCharacterMarks();
    }
}

// Each update of the character, vehicle and drift pages in such a round: a page shows its controls as it opens,
// players 5-8's with them, so they are hidden again.
void KeepExtrasHiddenInRound() {
    uint32_t first = 0;
    if (EightViewPicksRoundSlots(&first, nullptr) && first > 0) {
        HideExtrasControls(true);
    }
}

void HideExtrasControls(bool hide) {
    const uint8_t hidden = hide ? 1u : 0u;
    const auto set = [hidden](uint32_t control) {
        if (IsGuestPointer(control)) {
            mkw::ui::UIControl(control).Hidden().Set(hidden);
        }
    };
    for (uint32_t i = 0; i < kExtraLocals; ++i) {
        set(g_names.tag[i]);
        set(g_names.model[i]);
        set(g_kart.player[i].box);
        set(g_kart.player[i].updown);
        set(g_kart.player[i].text);
        set(g_kart.player[i].model);
        set(g_drift.player[i].box);
        set(g_drift.player[i].model);
        set(g_drift.player[i].button[0]);
        set(g_drift.player[i].button[1]);
    }
}
