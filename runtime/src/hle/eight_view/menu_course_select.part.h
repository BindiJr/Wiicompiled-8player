// Part of eight_view_menu.cpp: cup and course selects.
// Included once from eight_view_menu.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_menu.cpp above the includes.

// ---- Part 5: the cup and course selects (CupSelect 110, CourseSelect 111): players 5-8's pictures ---
// Pages::Menu::OnInit (USA 0x8081ECA4) gives a Menu page with models (+989, set by these pages' OnInit)
// one NoteModelControl ("PadEasyModel", slot = player) per ModelRenderer model (+1064 of them, an array at
// +992, the last controls of the page's group): players 1-4's karts at the screen's edges (the table's
// k=2 places, as on the drift select: 16:9 (-+240, 95) top, (-+240, -60) bottom, x0.75). Players 5-8 get
// one each after the game's, loaded in slots 0-3 of their model bank (the NoteModelControl hooks bank
// them and give them their character and vehicle), and players 1-8's pictures go in the drift select's
// rows (left 1, 3, 5, 7; right 2, 4, 6, 8), each at its own side's edge (the courses have the middle).
namespace {
constexpr uint32_t kMenuHasModels = 989, kMenuModels = 992, kMenuModelCount = 1064;

struct CoursePage {
    uint32_t page = 0;
    bool building = false, grown = false;
    uint32_t groupCount = 0;
    std::array<uint32_t, kExtraLocals> model{};
    std::array<uint32_t, kMaxLocals> pane{}; // each picture's model_null pane
};
// 0 the cup select, 1 the course select; in battle 2 the cup select (Wii / DS stages), 3 the stage select
// (BattleCupSelect / BattleStageSelect, built alike: they showed players 1-4 only, user Dec 5 2026).
std::array<CoursePage, 4> g_course;

// Pictures past players 1-4's: players 5-8 (bank 1), and players 9-12 (bank 2) in a 9-12 player game.
uint32_t CourseExtras() {
    uint32_t n = 0;
    for (uint32_t b = 0; b < kExtraBanks; ++b) {
        const BankScope bank(b);
        n += b == 0 || n == kNativeLocals ? BankPlayers() : 0u;
    }
    return std::min<uint32_t>(n, kExtraLocals);
}

void BuildCourseModels(CpuContext* ctx, CoursePage& cp) {
    const uint32_t extras = CourseExtras();
    const CpuContext saved = *ctx;
    ctx->gpr[3] = 16;
    MKW_GUEST_FUNC(80229DCC)(ctx); // operator new (while the page is built)
    const uint32_t name = ctx->gpr[3];
    *ctx = saved;
    if (!IsGuestPointer(name)) {
        return;
    }
    PutGuestString(name, "PadEasyModel");
    for (uint32_t i = 0; i < extras; ++i) {
        const uint32_t model = NewObject(ctx, kNoteModelSize, MKW_GADDR(805F42B4)); // NoteModelControl::__ct
        if (model == 0) {
            break;
        }
        ctx->gpr[3] = cp.page;
        ctx->gpr[4] = cp.groupCount + i;
        ctx->gpr[5] = model;
        ctx->gpr[6] = 0;
        MKW_GUEST_FUNC(8060246C)(ctx); // Page::AddControl
        const BankScope bank(i / kNativeLocals); // (player 5+i: bank 1 for 5-8, bank 2 for 9-12; slot i % 4)
        EightViewMenuModelsB(true);
        ctx->gpr[3] = model;
        ctx->gpr[4] = name;
        ctx->gpr[5] = i % kNativeLocals;
        MKW_GUEST_FUNC(805F4348)(ctx); // NoteModelControl::Load
        EightViewMenuModelsB(false);
        cp.model[i] = model;
    }
    *ctx = saved;
    RT_LOGF("eight-view", "menu: page %u has pictures for players 5-%u%c", Memory::Read32(cp.page + 4), kNativeLocals + extras, 10);
}

// The drift select's rows (LayOutDriftPage: ceil(N/2) rows in the band, scale min(kart_scale, pitch /
// 155)), each picture at its side's edge where the game shows players 1-4's. The picture shows at control
// place + control scale * model_null's place, so the control goes to (wanted - k * pane place) at scale k.
void LayOutCoursePage(CpuContext* ctx, CoursePage& cp) {
    const EightViewLayoutTuning& t = EightViewLayoutTuningNow();
    const uint32_t players = kNativeLocals + CourseExtras();
    const uint32_t rows = (players + 1) / 2;
    const float pitch = (t.bandTop - t.bandBottom) / static_cast<float>(rows);
    constexpr float kFourPlayerPitch = 155.0f; // the game's two rows (pictures at 95 and -60)
    const float k = std::min(t.kartScale, pitch / kFourPlayerPitch);
    const uint32_t models = Memory::Read32(cp.page + kMenuModels);
    const uint32_t count = Memory::Read32(cp.page + kMenuModelCount);
    for (uint32_t p = 0; p < players; ++p) {
        const uint32_t model =
            p < kNativeLocals ? (IsGuestPointer(models) && p < count ? models + p * kNoteModelSize : 0) : cp.model[p - kNativeLocals];
        if (!IsGuestPointer(model)) {
            continue;
        }
        if (cp.pane[p] == 0) {
            cp.pane[p] = ModelNullPane(ctx, model);
        }
        const uint32_t pane = cp.pane[p];
        if (pane == 0) {
            continue;
        }
        // (player 5+i's control is slot i: the same side as player 1+i, p % 2 == 0 on the left)
        float paneX = Memory::ReadFloat32(pane + 44), paneY = Memory::ReadFloat32(pane + 48);
        if (paneX == 0.0f && paneY == 0.0f) {
            // The page's first updates, before SetModelPositionOnAnim has moved model_null to its spot:
            // that spot from the game's table (16:9: (-+240, 95) top, (-+240, -60) bottom, by player 1-4
            // slot), so the picture is in its place from the first frame. Placing it against (0, 0) put it
            // elsewhere for a frame or two on entering the page (user playtest, Dec 5, 2026: "a little
            // flicker" of the pictures the first time in).
            const uint32_t slot = p % kNativeLocals;
            paneX = (slot % 2 == 0) ? -240.0f : 240.0f;
            paneY = slot < 2 ? 95.0f : -60.0f;
        }
        const float y = t.bandTop - pitch * (static_cast<float>(p / 2) + 0.5f) + t.kartRowLift;
        EightViewCard card;
        if (EightViewCardsOn() && EightViewCardForPage(players, p, MenuLayerHalfWidth(), EightViewCardPage::Courses, card)) {
            // The cards: the kart where, and as big as, it was on the drift select (its picture is the drift
            // select's), so the course select comes in seamlessly.
            const float kc = card.figureScale * kDriftKartToVehicle;
            SetPos(model, card.pictureX - kc * paneX, card.cy + kCardKartDown / kDriftKartToVehicle * kc - kc * paneY, kc, kc); // (its middle below the anchor, as there)
        } else {
            SetPos(model, paneX - k * paneX, y - k * paneY, k, k);
        }
        // ... and its final place (+76/+80, scale +88/+92), which only UIControl::SetPositionAnim works
        // out from the above, and only while a page slides in or out: the course select comes over the
        // cup select with its entrance already done (CourseSelect::BeforeEntranceAnimations), so there
        // it never would (scratchpad notes: page 111's pictures kept the 4-player places).
        // (Only there: elsewhere it would cut the slide offset SetPositionAnim adds while sliding.)
        if (&cp == &g_course[1] || &cp == &g_course[3]) { // (the stage select comes over its cup select the same way)
            Memory::WriteFloat32(model + 76, Memory::ReadFloat32(model + 28));
            Memory::WriteFloat32(model + 80, Memory::ReadFloat32(model + 32));
            Memory::WriteFloat32(model + 88, Memory::ReadFloat32(model + 40));
            Memory::WriteFloat32(model + 92, Memory::ReadFloat32(model + 44));
        }
        if (PAD_HLE_TestPadsActive()) { // (test: each picture's pane and place, every 20th call)
            static uint32_t s_calls = 0;
            if (s_calls++ % 120 < 8) {
                RT_LOGF("eight-view", "test: course page %u player %u pane %.1f,%.1f control %.1f,%.1f x%.2f%c",
                        Memory::Read32(cp.page + 4), p + 1, paneX, paneY, Memory::ReadFloat32(model + 4),
                        Memory::ReadFloat32(model + 8), k, 10);
            }
        }
    }
}
} // namespace

// Page::InitControlGroup for a cup / course select being built with models: room for players 5-8's.
bool EightViewMenuGrowCourseGroup(CpuContext* ctx) {
    for (CoursePage& cp : g_course) {
        if (!cp.building || cp.grown || ctx->gpr[3] != cp.page) {
            continue;
        }
        // (Menu::OnInit has the model count by now; the page's OnInit has set +989.)
        if (Memory::Read8(cp.page + kMenuHasModels) == 0 || Memory::Read32(cp.page + kMenuModelCount) != kNativeLocals) {
            return false;
        }
        cp.grown = true;
        cp.groupCount = ctx->gpr[4];
        ctx->gpr[4] += CourseExtras();
        return true;
    }
    return false;
}

// Pages::CupSelect / CourseSelect::OnInit(page) (USA 0x8082649C / 0x80825894).
#define EIGHT_VIEW_COURSE_INIT(pal, name, which)                                               \
    extern "C" void name(CpuContext* ctx) {                                                    \
        CoursePage& cp = g_course[which];                                                      \
        cp = {};                                                                               \
        cp.page = ctx->gpr[3];                                                                 \
        cp.building = InFiveToEightMenus();                           \
        MKW_GUEST_NEXT(pal)(ctx);                                                              \
        cp.building = false;                                                                   \
        if (cp.grown) {                                                                        \
            BuildCourseModels(ctx, cp);                                                        \
        } else {                                                                               \
            cp.page = 0;                                                                       \
        }                                                                                      \
    }
// OnActivate / AfterControlUpdate(page) (cup USA 0x808266B0 / 0x80826A58, course 0x80825A40 / 0x80825BAC).
#define EIGHT_VIEW_COURSE_LAYOUT(pal, name, which)                                             \
    extern "C" void name(CpuContext* ctx) {                                                    \
        const uint32_t page = ctx->gpr[3];                                                     \
        MKW_GUEST_NEXT(pal)(ctx);                                                              \
        if (page != 0 && page == g_course[which].page) {                                       \
            LayOutCoursePage(ctx, g_course[which]);                                            \
        }                                                                                      \
    }
EIGHT_VIEW_COURSE_INIT(80840EFC, CupSelect_OnInit_80840efc, 0)
REGISTER_NATIVE_WRAPPER_AS(0x80840EFC, CupSelect_OnInit_80840efc, "CupSelect_OnInit_80840efc");
EIGHT_VIEW_COURSE_LAYOUT(80841110, CupSelect_OnActivate_80841110, 0)
REGISTER_NATIVE_WRAPPER_AS(0x80841110, CupSelect_OnActivate_80841110, "CupSelect_OnActivate_80841110");
EIGHT_VIEW_COURSE_LAYOUT(808414B8, CupSelect_AfterControlUpdate_808414b8, 0)
REGISTER_NATIVE_WRAPPER_AS(0x808414B8, CupSelect_AfterControlUpdate_808414b8, "CupSelect_AfterControlUpdate_808414b8");
EIGHT_VIEW_COURSE_INIT(808402F4, CourseSelect_OnInit_808402f4, 1)
REGISTER_NATIVE_WRAPPER_AS(0x808402F4, CourseSelect_OnInit_808402f4, "CourseSelect_OnInit_808402f4");
EIGHT_VIEW_COURSE_LAYOUT(808404A0, CourseSelect_OnActivate_808404a0, 1)
REGISTER_NATIVE_WRAPPER_AS(0x808404A0, CourseSelect_OnActivate_808404a0, "CourseSelect_OnActivate_808404a0");
EIGHT_VIEW_COURSE_LAYOUT(8084060C, CourseSelect_AfterControlUpdate_8084060c, 1)
REGISTER_NATIVE_WRAPPER_AS(0x8084060C, CourseSelect_AfterControlUpdate_8084060c,
                           "CourseSelect_AfterControlUpdate_8084060c");
// Battle: Pages::BattleCupSelect / BattleStageSelect::OnInit / OnActivate / AfterControlUpdate (cup USA
// 0x808502C8 / 0x808503DC / 0x8085074C, stage 0x80852548 / 0x80852634 / 0x808527A8).
EIGHT_VIEW_COURSE_INIT(80838F70, BattleCupSelect_OnInit_80838f70, 2)
REGISTER_NATIVE_WRAPPER_AS(0x80838F70, BattleCupSelect_OnInit_80838f70, "BattleCupSelect_OnInit_80838f70");
EIGHT_VIEW_COURSE_LAYOUT(80839084, BattleCupSelect_OnActivate_80839084, 2)
REGISTER_NATIVE_WRAPPER_AS(0x80839084, BattleCupSelect_OnActivate_80839084, "BattleCupSelect_OnActivate_80839084");
EIGHT_VIEW_COURSE_LAYOUT(808393F4, BattleCupSelect_AfterControlUpdate_808393f4, 2)
REGISTER_NATIVE_WRAPPER_AS(0x808393F4, BattleCupSelect_AfterControlUpdate_808393f4,
                           "BattleCupSelect_AfterControlUpdate_808393f4");
EIGHT_VIEW_COURSE_INIT(8083CC68, BattleStageSelect_OnInit_8083cc68, 3)
REGISTER_NATIVE_WRAPPER_AS(0x8083CC68, BattleStageSelect_OnInit_8083cc68, "BattleStageSelect_OnInit_8083cc68");
EIGHT_VIEW_COURSE_LAYOUT(8083CD54, BattleStageSelect_OnActivate_8083cd54, 3)
REGISTER_NATIVE_WRAPPER_AS(0x8083CD54, BattleStageSelect_OnActivate_8083cd54, "BattleStageSelect_OnActivate_8083cd54");
EIGHT_VIEW_COURSE_LAYOUT(8083CEC8, BattleStageSelect_AfterControlUpdate_8083cec8, 3)
REGISTER_NATIVE_WRAPPER_AS(0x8083CEC8, BattleStageSelect_AfterControlUpdate_8083cec8,
                           "BattleStageSelect_AfterControlUpdate_8083cec8");

// The model bank of an extra picture: the course pages' players 9-12 are bank 2 (index 1); everything else bank 1.
uint32_t NoteControlBank(uint32_t control) {
    for (uint32_t i = 0; i < g_drift.player.size(); ++i) { // (the drift select's pictures: players 9-12's in bank 2)
        if (g_drift.player[i].model != 0 && g_drift.player[i].model == control) {
            return i / kNativeLocals;
        }
    }
    for (const CoursePage& cp : g_course) {
        for (uint32_t i = 0; i < cp.model.size(); ++i) {
            if (cp.model[i] != 0 && cp.model[i] == control) {
                return i / kNativeLocals;
            }
        }
    }
    return 0;
}

bool IsExtraNoteControl(uint32_t control) {
    for (const DriftPlayer& dp : g_drift.player) {
        if (dp.model != 0 && dp.model == control) {
            return true;
        }
    }
    for (const CoursePage& cp : g_course) {
        for (uint32_t m : cp.model) {
            if (m != 0 && m == control) {
                return true;
            }
        }
    }
    return false;
}

// NoteModelControl::OnUpdate / SetModelPositionOnAnim(control) (USA 0x80637714 / 0x80637F68): players
// 5-8's with their model bank in.
#define EIGHT_VIEW_NOTE_BANKED(pal, name)                                                       \
    extern "C" void name(CpuContext* ctx) {                                                     \
        const bool extra = IsExtraNoteControl(ctx->gpr[3]);                                     \
        const BankScope bank(NoteControlBank(ctx->gpr[3]));                                     \
        if (extra) {                                                                            \
            EightViewMenuModelsB(true);                                                         \
        }                                                                                       \
        MKW_GUEST_NEXT(pal)(ctx);                                                               \
        if (extra) {                                                                            \
            EightViewMenuModelsB(false);                                                        \
        }                                                                                       \
    }
// NoteModelControl::OnUpdate (USA 0x80637714) takes the slot's character and vehicle from SectionParams
// +300 / +316 + 4 * slot (players 1-4's for slots 0-3): for players 5-8's, theirs for the call.
extern "C" void NoteModelControl_OnUpdate_805f45f8(CpuContext* ctx) {
    const uint32_t control = ctx->gpr[3];
    if (!IsExtraNoteControl(control)) {
        MKW_GUEST_NEXT(805F45F8)(ctx);
        return;
    }
    const uint32_t slot = Memory::Read8(control + 372) & 3u;
    const BankScope bank(NoteControlBank(control)); // (players 9-12's pictures: bank 2, their picks 4-7)
    const uint32_t pick = BankFirst() + slot;
    const mkw::SectionParams params = mkw::SectionParams::Get();
    std::array<uint32_t, kExtraLocals> characters{}, vehicles{};
    if (!params.Valid() || !EightViewPicksForRace(&characters, &vehicles)) {
        EightViewMenuModelsB(true);
        MKW_GUEST_NEXT(805F45F8)(ctx);
        EightViewMenuModelsB(false);
        return;
    }
    const mkw::ScopedGuestWrite<uint32_t> character(params.Character(slot), characters[pick]);
    const mkw::ScopedGuestWrite<uint32_t> vehicle(params.Vehicle(slot), vehicles[pick]);
    EightViewMenuModelsB(true);
    MKW_GUEST_NEXT(805F45F8)(ctx);
    EightViewMenuModelsB(false);
}
REGISTER_NATIVE_WRAPPER_AS(0x805F45F8, NoteModelControl_OnUpdate_805f45f8, "NoteModelControl_OnUpdate_805f45f8");
// SetModelPositionOnAnim moves a picture's model_null pane every frame it animates, also while its page
// plays its way out (when the page's AfterControlUpdate, where the 8-player layout is put back, no longer
// runs): the layout again right after it, for the cup / course and drift selects' pictures.
extern "C" void NoteModelControl_SetModelPositionOnAnim_805f4e4c(CpuContext* ctx) {
    const uint32_t control = ctx->gpr[3];
    const bool extra = IsExtraNoteControl(control);
    {
        const BankScope bank(NoteControlBank(control));
        if (extra) {
            EightViewMenuModelsB(true);
        }
        MKW_GUEST_NEXT(805F4E4C)(ctx);
        if (extra) {
            EightViewMenuModelsB(false);
        }
    }
    const CpuContext saved = *ctx;
    if (PAD_HLE_TestPadsActive()) { // (test: which pictures animate, and whose page they are)
        static uint32_t s_calls = 0;
        if (s_calls++ % 90 < 10) {
            const uint32_t m0 = g_course[0].page ? Memory::Read32(g_course[0].page + kMenuModels) : 0;
            const uint32_t m1 = g_course[1].page ? Memory::Read32(g_course[1].page + kMenuModels) : 0;
            RT_LOGF("eight-view", "test: anim picture %08X (cup models %08X, course models %08X, pos %.1f,%.1f x%.2f)%c", control,
                    m0, m1, Memory::ReadFloat32(control + 4), Memory::ReadFloat32(control + 8),
                    Memory::ReadFloat32(control + 16), 10);
        }
    }
    for (CoursePage& cp : g_course) {
        if (cp.page == 0) {
            continue;
        }
        const uint32_t models = Memory::Read32(cp.page + kMenuModels);
        const bool mine = std::find(cp.model.begin(), cp.model.end(), control) != cp.model.end() ||
                          (IsGuestPointer(models) && control >= models && control < models + kNativeLocals * kNoteModelSize);
        if (mine) {
            LayOutCoursePage(ctx, cp);
        }
    }
    if (g_drift.page != 0) {
        const uint32_t models = Memory::Read32(g_drift.page + kDriftPageModels);
        bool mine = IsGuestPointer(models) && control >= models && control < models + kNativeLocals * kNoteModelSize;
        for (const DriftPlayer& dp : g_drift.player) {
            mine = mine || (dp.model != 0 && dp.model == control);
        }
        if (mine) {
            LayOutDriftPage(ctx, g_drift.page);
        }
    }
    *ctx = saved;
}
REGISTER_NATIVE_WRAPPER_AS(0x805F4E4C, NoteModelControl_SetModelPositionOnAnim_805f4e4c,
                           "NoteModelControl_SetModelPositionOnAnim_805f4e4c");
