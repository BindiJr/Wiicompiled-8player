// Part of eight_view_mode.cpp: split-screen divider lines.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// ---- Split-screen divider lines -------------------------------------------------------------
// The 4-player section draws its "+" divider with a layout control (panes "tate_line", vertical,
// and "yoko_line", horizontal) in a page drawn in the same layer as the HUD. In the 4x2 grid the
// same control is drawn twice more with its root pane shifted a quarter of the screen left and
// right, which adds the two missing vertical lines (the horizontal line just overdraws itself).
namespace {
constexpr uint32_t kGroupData = 0x0;   // ControlGroup: UIControl** controls
constexpr uint32_t kGroupCount = 0x10; // ControlGroup: u32 count
constexpr uint32_t kPageControls = 36; // Page: ControlGroup
constexpr uint32_t kPaneChildCount = 0x10;
constexpr uint32_t kPaneChildHead = 0x14; // ut::LinkList sentinel node; a child's node is pane+4
constexpr uint32_t kPaneName = 0xBC;

bool PaneTreeHasName(uint32_t pane, const char* name, int depth) {
    if (!IsGuestPointer(pane) || depth > 6) {
        return false;
    }
    if (ReadGuestString(pane + kPaneName, 16) == name) {
        return true;
    }
    const uint32_t count = Memory::Read32(pane + kPaneChildCount);
    if (count > 64) {
        return false;
    }
    const uint32_t head = pane + kPaneChildHead;
    uint32_t node = Memory::Read32(head);
    for (uint32_t i = 0; i < count && node != head && IsGuestPointer(node); ++i) {
        if (PaneTreeHasName(node - 4, name, depth + 1)) {
            return true;
        }
        node = Memory::Read32(node);
    }
    return false;
}

uint32_t g_dividerCtrl = 0;   // the partition_line control, once found
uint32_t g_dividerPage = 0;
std::vector<uint32_t> g_dividerSearched; // pages already searched

void FindDivider(uint32_t page) {
    if (g_dividerCtrl != 0 || std::find(g_dividerSearched.begin(), g_dividerSearched.end(), page) != g_dividerSearched.end()) {
        return;
    }
    g_dividerSearched.push_back(page);
    const uint32_t group = page + kPageControls;
    const uint32_t data = Memory::Read32(group + kGroupData);
    const uint32_t count = Memory::Read32(group + kGroupCount);
    if (!IsGuestPointer(data) || count > 256) {
        return;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t ctrl = Memory::Read32(data + i * 4);
        if (!IsGuestPointer(ctrl)) {
            continue;
        }
        const uint32_t root = Memory::Read32(ctrl + kCtrlRootPane);
        if (PaneTreeHasName(root, "tate_line", 0)) {
            g_dividerCtrl = ctrl;
            g_dividerPage = page;
            RT_LOGF("eight-view", "split-screen divider control found (page %08X control %u)\n", page, i);
            return;
        }
    }
}

void DrawExtraDividers(CpuContext* ctx, uint32_t pass) {
    if (g_dividerCtrl == 0 || Memory::Read32(g_dividerCtrl + kCtrlPass) != pass) {
        return;
    }
    const uint32_t pane = Memory::Read32(g_dividerCtrl + kCtrlRootPane);
    if (!IsGuestPointer(pane)) {
        return;
    }
    const float halfW = g_projectionVector[1] != 0.0f ? 1.0f / g_projectionVector[1] : 416.0f;
    // The added lines keep the game's own width (1 unit, 1.5 after the control's scale: about 4 px
    // at 2560 wide), so every border looks like the 4-player cross. They were drawn 0.7 wide
    // before, tuned against the 1-player race section, where the game hides its lines and only a
    // 1 px seam shows.
    const float x = Memory::ReadFloat32(pane + kPaneTrans);
    // Column borders besides the game's centre line: the grid's column edges (CellEdge, in EFB units across the
    // layer's 2 * halfW), from the grid table. 4 columns: edges 1 and 3 (a quarter either side of the centre, the
    // centre line is the game's); 3 columns: edges 1 and 2 (the game's centre line is hidden, see Page_Draw).
    const uint32_t cols = GridColumns();
    const float left = halfW * (2.0f * CellEdge(0.0f, kEfbWidth, 1) / kEfbWidth - 1.0f);
    const float right = halfW * (2.0f * CellEdge(0.0f, kEfbWidth, cols - 1) / kEfbWidth - 1.0f);
    for (const float dx : {left, right}) {
        Memory::WriteFloat32(pane + kPaneTrans, x + dx);
        ctx->gpr[3] = g_dividerCtrl;
        ctx->gpr[4] = pass;
        MKW_GUEST_FUNC(8063DB84)(ctx); // LayoutUIControl::Draw
    }
    Memory::WriteFloat32(pane + kPaneTrans, x);
}
// Grids whose columns have different row counts (10 players as 3-2-3-2): the game's "+" can't be shifted into
// place, so every line is drawn on its own. Column lines run the full height (the control drawn with its
// horizontal line 0 wide, moved sideways); each column's row lines are the control drawn with its vertical line
// 0 wide, moved up or down and clipped to that column.
void DrawGridDividers(CpuContext* ctx, uint32_t pass, uint32_t tate, uint32_t yoko) {
    const uint32_t root = Memory::Read32(g_dividerCtrl + kCtrlRootPane);
    if (!IsGuestPointer(root) || tate == 0 || yoko == 0) {
        return;
    }
    const float halfW = g_projectionVector[1] != 0.0f ? 1.0f / std::fabs(g_projectionVector[1]) : 416.0f;
    const float halfH = g_projectionVector[3] != 0.0f ? 1.0f / std::fabs(g_projectionVector[3]) : 228.0f;
    const float x0 = Memory::ReadFloat32(root + kPaneTrans);
    const float y0 = Memory::ReadFloat32(root + kPaneTrans + 4);
    const float tateW = Memory::ReadFloat32(tate + 0x4C);
    const float yokoW = Memory::ReadFloat32(yoko + 0x4C);
    const int32_t sl = g_scissorLeft, st = g_scissorTop, sw = g_scissorWidth, sh = g_scissorHeight;
    const auto draw = [&] {
        ctx->gpr[3] = g_dividerCtrl;
        ctx->gpr[4] = pass;
        MKW_GUEST_FUNC(8063DB84)(ctx); // LayoutUIControl::Draw
    };
    const GridShape& grid = RaceGrid();
    // Column lines, full height.
    Memory::WriteFloat32(yoko + 0x4C, 0.0f);
    for (uint32_t c = 1; c < grid.columns; ++c) {
        const float x = halfW * (2.0f * CellEdge(0.0f, kEfbWidth, c) / kEfbWidth - 1.0f);
        Memory::WriteFloat32(root + kPaneTrans, x0 + x);
        draw();
    }
    Memory::WriteFloat32(root + kPaneTrans, x0);
    // Row lines long enough for the layer's width (the game's line stops short on a 32:9 window).
    const float rootScale = Memory::ReadFloat32(root + kPaneScale);
    const float needed = rootScale > 0.0f ? 2.0f * halfW * 1.02f / rootScale : yokoW;
    Memory::WriteFloat32(yoko + 0x4C, std::max(yokoW, needed));
    // Each column's row lines, clipped to the column.
    Memory::WriteFloat32(tate + 0x4C, 0.0f);
    const float vx = g_viewportState[0], vy = g_viewportState[1], vw = g_viewportState[2], vh = g_viewportState[3];
    for (uint32_t c = 0; c < grid.columns; ++c) {
        const uint32_t rows = grid.columnRows != nullptr ? grid.columnRows[c] : grid.rows;
        const float left = CellEdge(vx, vw, c);
        GX__SetScissor_80173430(static_cast<uint32_t>(left + 0.5f), static_cast<uint32_t>(vy + 0.5f),
                                static_cast<uint32_t>(CellEdge(vx, vw, c + 1) - left + 0.5f), static_cast<uint32_t>(vh + 0.5f));
        for (uint32_t r = 1; r < rows; ++r) {
            Memory::WriteFloat32(root + kPaneTrans + 4, y0 + halfH - 2.0f * halfH * static_cast<float>(r) / static_cast<float>(rows));
            draw();
        }
    }
    Memory::WriteFloat32(root + kPaneTrans + 4, y0);
    Memory::WriteFloat32(yoko + 0x4C, yokoW);
    Memory::WriteFloat32(tate + 0x4C, tateW);
    GX__SetScissor_80173430(static_cast<uint32_t>(sl), static_cast<uint32_t>(st), static_cast<uint32_t>(sw),
                            static_cast<uint32_t>(sh));
}
} // namespace

void ResetDivider() {
    g_dividerCtrl = 0;
    g_dividerPage = 0;
    g_dividerSearched.clear();
}

// HUD colours of players 5-12 (GetHudSlotIdColor slots 4-11; two colours, RGBA): unlike players 1-4's
// (yellow, blue, red, green) and each other's by hue, saturation and brightness. Every player 5-12
// colour comes from here (HUD, results rows, menu boxes, the reconnect icon);
// docs/8-player/11-player-colours.md. User-approved set, Dec 9, 2026 (6 was brown, 8 silver).
// Players 9-12 have no pads or HUD yet (12-player work, docs/8-player/66-twelve-player-plan.md): their
// colours are used by the 9-12 player menus' boxes and, in a 12-screen race, slots 8-11.
constexpr uint32_t kColouredPlayers = 12; // players with a colour: the game's 4, then this table
static constexpr int16_t kExtraHudColours[kColouredPlayers - kNativeLocals][2][4] = {
    {{150, 70, 255, 255}, {205, 165, 255, 255}},  // 5 purple
    {{255, 130, 0, 255}, {255, 195, 110, 255}},   // 6 orange
    {{0, 190, 160, 255}, {120, 235, 215, 255}},   // 7 teal
    {{255, 80, 170, 255}, {255, 170, 215, 255}},  // 8 pink
    {{150, 90, 40, 255}, {210, 165, 115, 255}},   // 9 brown
    {{170, 240, 30, 255}, {215, 255, 140, 255}},  // 10 lime
    {{235, 235, 240, 255}, {255, 255, 255, 255}}, // 11 white
    {{40, 40, 48, 255}, {110, 110, 125, 255}},    // 12 black (outlined light where drawn on dark)
};
// Players 1-4's HUD colour A (the game's table, USA 0x8088FD18): the results rows of players 1-4 are
// recoloured to these in 8- and 12-player races (their own animation has P1 orange, which is now
// player 6's colour).
static constexpr int16_t kNativeHudColours[kNativeLocals][4] = {
    {255, 255, 0, 255}, {0, 111, 255, 255}, {255, 0, 0, 255}, {0, 186, 0, 255},
};
// Colour A of player slot 0-11.
const int16_t* HudColourA(uint32_t slot) {
    return slot < kNativeLocals ? kNativeHudColours[slot] : kExtraHudColours[(slot - kNativeLocals) % std::size(kExtraHudColours)][0];
}
bool TwelveColoursWanted(); // main_menu.part.h: a 9-12 player pick, or a race with more than 8 screens

// ControlManipulator::GetHudSlotIdColor(slot, outA, outB): the HUD's two player colours (RGBA as
// s16) for slots 0-3 (yellow, blue, red, green); any other slot gets a neutral default. Slots 4-7
// get kExtraHudColours.
// Set while a spectated racer's name balloon is updated: the colour lookup gets the racer's
// screen instead of its racer index (see CtrlRaceNameBalloon_UpdateInfo below).
static int32_t g_colourSlotOverride = -1;

// Players 5-12's two HUD colours (slot 4-11), for eight_view_menu.cpp's menu cursors.
void EightViewSlotColours(uint32_t slot, int16_t a[4], int16_t b[4]) {
    const auto& colour = kExtraHudColours[(slot - kNativeLocals) % std::size(kExtraHudColours)];
    for (uint32_t i = 0; i < 4; ++i) {
        a[i] = colour[0][i];
        b[i] = colour[1][i];
    }
}

extern "C" void ControlManipulator_GetHudSlotIdColor_805f0440(CpuContext* ctx) {
    if (g_colourSlotOverride >= 0) {
        ctx->gpr[3] = static_cast<uint32_t>(g_colourSlotOverride);
    }
    const uint32_t slot = ctx->gpr[3];
    // Slots 4-7: players 5-8, in an 8-screen race and in the 5-8 player menus (eight_view_menu.cpp);
    // slots 8-11 (players 9-12) only in a 9-12 player game or a 12-screen race.
    const uint32_t lastSlot = TwelveColoursWanted() ? kColouredPlayers : kEightLocals;
    if (!((g_state.active && g_state.screens > kNativeLocals) || EightViewMenuPlayers() > kNativeLocals) || slot < kNativeLocals || slot >= lastSlot) {
        MKW_GUEST_NEXT(805F0440)(ctx);
        return;
    }
    const auto& colour = kExtraHudColours[slot - kNativeLocals];
    for (uint32_t i = 0; i < 4; ++i) {
        Memory::Write16(ctx->gpr[4] + i * 2, static_cast<uint16_t>(colour[0][i]));
        Memory::Write16(ctx->gpr[5] + i * 2, static_cast<uint16_t>(colour[1][i]));
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x805F0440, ControlManipulator_GetHudSlotIdColor_805f0440,
                           "ControlManipulator_GetHudSlotIdColor_805f0440");

// Page::Draw(page, pass): the HUD page's shared layer is drawn with each control in its cell.
// Incoming-item alerts (CtrlRaceItemBalloon, layout "chase_icon") in a per-player layer: the icon
// pane (+0x190) is placed at the threat's projected position, and its scale is driven by the
// pop/pulse animation, so the alert is shrunk at draw time through its root pane instead: scaled
// by kItemAlertScale and shifted so the icon stays where the game put it.
constexpr float kItemAlertScale = 0.6f; // at 8 screens (4x2), where it was set
constexpr float kItemAlertMargin = 51.2f; // half an alert icon, in the alert's own units (its box is 102.4; 40 left
                                          // the icon 4-7 units over the cell's side, B37 measurements)
// The alert follows its layout's HUD like the place, lap and item window do (B37, Dec 10, 2026). The player layer is
// as wide as a 4x2 cell at every grid, so at 3 rows (9-12 screens) an alert of 8 screens' size took ~30% of the
// shorter cell's height and covered the lap counter. It shrinks with the grid's element size (0.62-0.66 of 4P size
// against 4x2's 0.72) and the cell height (2 rows against the grid's), and the HUD size setting (85-140%) scales it
// too. The grid part is never above 1, so 6 and 8 screens (and the 2-row 32:9 grids) are as before at 100%.
float ItemAlertScale() {
    // Kill switch MKW_EIGHT_VIEW_ALERT_SCALE=0: the fixed size from before (0.6 at every grid and HUD size).
    static const bool s_fixed = [] {
        const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_ALERT_SCALE");
        return v != nullptr && v[0] == '0';
    }();
    if (s_fixed) {
        return kItemAlertScale;
    }
    float at8 = 0.0f;
    for (const GridShape& g : kGrids) {
        if (g.screens == kBankedScreens) {
            at8 = g.element;
        }
    }
    const uint32_t rows = GridRows();
    const float height = rows > 2 ? 2.0f / static_cast<float>(rows) : 1.0f;
    const float grid = at8 > 0.0f ? std::min(1.0f, ElementScale() / at8) * height : 1.0f;
    return kItemAlertScale * grid * HudSizeFactor();
}

void DrawPlayerLayerWithSmallAlerts(CpuContext* ctx) {
    const uint32_t pass = ctx->gpr[4];
    struct Saved {
        uint32_t pane;
        float v[4];
    };
    std::vector<Saved> saved;
    const float alertScale = ItemAlertScale();
    for (const HudControl& c : g_hudControls) {
        if (c.name.rfind("chase_icon", 0) != 0 || Memory::Read32(c.ctrl + kCtrlPass) != pass) {
            continue;
        }
        const uint32_t root = Memory::Read32(c.ctrl + kCtrlRootPane);
        const uint32_t icon = Memory::Read32(c.ctrl + 0x190);
        if (root == 0 || icon == 0) {
            continue;
        }
        Saved sv{root,
                 {Memory::ReadFloat32(root + kPaneTrans), Memory::ReadFloat32(root + kPaneTrans + 4),
                  Memory::ReadFloat32(root + kPaneScale), Memory::ReadFloat32(root + kPaneScale + 4)}};
        saved.push_back(sv);
        const float k = alertScale;
        const float ix = Memory::ReadFloat32(icon + kPaneTrans) * sv.v[2];
        const float iy = Memory::ReadFloat32(icon + kPaneTrans + 4) * sv.v[3];
        float rx = sv.v[0] + (1.0f - k) * ix;
        float ry = sv.v[1] + (1.0f - k) * iy;
        // Keep the icon inside this layer (the cell): the threat's direction is projected for a
        // 4-player quadrant, so in a half-width cell an item from a wide angle put the alert
        // outside it, heard but not seen. Clamp the icon's centre to the layer's extent less a
        // margin of half an icon.
        const float halfW = g_projectionVector[1] != 0.0f ? 1.0f / std::fabs(g_projectionVector[1]) : 0.0f;
        const float halfH = g_projectionVector[3] != 0.0f ? 1.0f / std::fabs(g_projectionVector[3]) : 0.0f;
        if (halfW > 0.0f && halfH > 0.0f) {
            const float margin = kItemAlertMargin * sv.v[2] * k;
            const float wx = rx + ix * k; // icon centre in layer units
            const float wy = ry + iy * k;
            const float cx = std::clamp(wx, -halfW + margin, halfW - margin);
            const float cy = std::clamp(wy, -halfH + margin, halfH - margin);
            rx += cx - wx;
            ry += cy - wy;
        }
        Memory::WriteFloat32(root + kPaneTrans, rx);
        Memory::WriteFloat32(root + kPaneTrans + 4, ry);
        Memory::WriteFloat32(root + kPaneScale, sv.v[2] * k);
        Memory::WriteFloat32(root + kPaneScale + 4, sv.v[3] * k);
        // Test switch MKW_TEST_ALERT_MEASURE=1 (B37): each time an alert comes up in a pass (a player layer), one
        // line with its final size and place against the layer (the cell): icon centre, half size (the chase_icon
        // box is 102.4 units), its share of the cell's height, and PASS when it is inside the cell and takes at most
        // kAlertMaxShare of the cell's height (8 screens: 0.27).
        static const bool s_measure = EnvSwitches::Get("MKW_TEST_ALERT_MEASURE") != nullptr;
        if (s_measure && halfW > 0.0f && halfH > 0.0f) {
            static std::array<bool, 64> s_shown{};
            const bool shown = Memory::Read8(c.ctrl + 0x80) == 0;
            bool& was = s_shown[pass % s_shown.size()];
            if (shown && !was) {
                constexpr float kIconHalf = 51.2f;
                constexpr float kAlertMaxShare = 0.28f;
                const float half = kIconHalf * sv.v[2] * k;
                const float cx = rx + ix * k;
                const float cy = ry + iy * k;
                const bool inside = std::fabs(cx) + half <= halfW + 0.5f && std::fabs(cy) + half <= halfH + 0.5f;
                const float share = half / halfH;
                RT_LOGF("eight-view", "alert check: %s screens %u pass %u: icon (%.1f, %.1f) half %.1f in cell %.1f x %.1f, "
                        "height share %.2f, scale %.3f%s%c", inside && share <= kAlertMaxShare ? "PASS" : "FAIL",
                        g_state.screens, pass, cx, cy, half, halfW * 2, halfH * 2, share, k,
                        inside ? "" : " (outside the cell)", 10);
            }
            was = shown;
        }
        static const bool s_alertLog = EnvSwitches::Get("MKW_EIGHT_VIEW_ALERTLOG") != nullptr;
        if (g_hudLogNow || s_alertLog) {
            static uint32_t n = 0;
            if (Memory::Read8(c.ctrl + 0x80) == 0 && ++n % 10 == 1) {
                RT_LOGF("eight-view", "alert pass %u icon (%.1f %.1f) -> (%.1f %.1f) layer %.1f x %.1f%c", pass,
                        sv.v[0] + ix, sv.v[1] + iy, rx + ix * k, ry + iy * k, halfW, halfH, 10);
            }
        }
    }
    MKW_GUEST_NEXT(8060235C)(ctx);
    for (const Saved& sv : saved) {
        Memory::WriteFloat32(sv.pane + kPaneTrans, sv.v[0]);
        Memory::WriteFloat32(sv.pane + kPaneTrans + 4, sv.v[1]);
        Memory::WriteFloat32(sv.pane + kPaneScale, sv.v[2]);
        Memory::WriteFloat32(sv.pane + kPaneScale + 4, sv.v[3]);
    }
}

// 2-4 player races (the game's own split screen) on a window much wider than 16:9: the game's "+" has a
// horizontal line of fixed length, which stopped short of both screen edges at 32:9 (doc 74, Dec 9 captures).
// While the page holding it draws, the line is made long enough for the layer's width. True when it drew the page.
bool WidenGameDivider(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    FindDivider(page);
    if (page != g_dividerPage || !IsGuestPointer(g_dividerCtrl)) {
        return false;
    }
    const float halfW = g_projectionVector[1] != 0.0f ? 1.0f / std::fabs(g_projectionVector[1]) : 416.0f;
    const uint32_t root = Memory::Read32(g_dividerCtrl + kCtrlRootPane);
    const uint32_t yoko = FindChildPane(root, "yoko_line");
    const float rootScale = Memory::ReadFloat32(root + kPaneScale);
    if (yoko == 0 || halfW <= 416.5f || !(rootScale > 0.0f)) {
        return false;
    }
    const float width = Memory::ReadFloat32(yoko + 0x4C);
    const float needed = 2.0f * halfW * 1.02f / rootScale; // the layer's full width, in the line's units
    if (width >= needed) {
        return false;
    }
    Memory::WriteFloat32(yoko + 0x4C, needed);
    MKW_GUEST_NEXT(8060235C)(ctx);
    Memory::WriteFloat32(yoko + 0x4C, width);
    return true;
}

// L3: the 2-player race side by side: the game's divider ("+" control, its horizontal line across the middle) is drawn
// with only its vertical line, at the layer's full height. True when it drew the page.
bool DrawTwoVerticalDivider(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    FindDivider(page);
    if (page != g_dividerPage || !IsGuestPointer(g_dividerCtrl)) {
        return false;
    }
    const uint32_t root = Memory::Read32(g_dividerCtrl + kCtrlRootPane);
    const uint32_t tate = FindChildPane(root, "tate_line");
    const uint32_t yoko = FindChildPane(root, "yoko_line");
    if (tate == 0 || yoko == 0) {
        return false;
    }
    const float halfH = g_projectionVector[3] != 0.0f ? 1.0f / std::fabs(g_projectionVector[3]) : 228.0f;
    const float rootScale = Memory::ReadFloat32(root + kPaneScale + 4);
    const float yokoW = Memory::ReadFloat32(yoko + 0x4C);
    const float tateH = Pane(tate).Height().Get();
    const uint8_t tateFlags = Pane(tate).Flags().Get();
    Memory::WriteFloat32(yoko + 0x4C, 0.0f);
    if (rootScale > 0.0f) {
        Pane(tate).Height().Set(std::max(tateH, 2.0f * halfH * 1.02f / rootScale));
    }
    Pane(tate).Flags().Set(static_cast<uint8_t>(tateFlags | Pane::kFlagVisible));
    MKW_GUEST_NEXT(8060235C)(ctx);
    Memory::WriteFloat32(yoko + 0x4C, yokoW);
    Pane(tate).Height().Set(tateH);
    Pane(tate).Flags().Set(tateFlags);
    return true;
}

extern "C" void Page_Draw_8060235c(CpuContext* ctx) {
    // L3: the 2-player race side by side (hud.part.h LayoutTwoVertical, the divider above).
    if (g_hudPage == 0 && g_inRaceScene && !g_state.active && TwoPlayerVertical()) {
        const uint32_t scenario = RaceScenario();
        const uint32_t screens = scenario != 0 ? mkw::RaceScenario(scenario).ScreenCount().Get() : 0u;
        if (screens == 2) {
            if (g_hud14Page != 0 && ctx->gpr[3] == g_hud14Page) {
                LayoutTwoVertical(HudSizeFactor());
                MKW_GUEST_NEXT(8060235C)(ctx);
                RestoreHud14();
                return;
            }
            if (DrawTwoVerticalDivider(ctx)) {
                return;
            }
        }
    }
    // 1-4 players: the HUD size setting (hud.part.h). Not in 8-view (g_hudPage), not at 100%.
    if (g_hudPage == 0 && g_hud14Page != 0 && ctx->gpr[3] == g_hud14Page && g_inRaceScene) {
        const float k = HudSizeFactor();
        const uint32_t scenario = RaceScenario();
        const uint32_t screens = scenario != 0 ? mkw::RaceScenario(scenario).ScreenCount().Get() : 0u;
        if (k != 1.0f && screens >= 1 && screens <= kNativeLocals) {
            ScaleHud14(k, screens);
            MKW_GUEST_NEXT(8060235C)(ctx);
            RestoreHud14();
            return;
        }
    }
    if (!g_drawingSharedHud && g_hudPage != 0 && ctx->gpr[3] == g_hudPage) {
        DrawPlayerLayerWithSmallAlerts(ctx);
        return;
    }
    if (g_drawingSharedHud && g_hudPage != 0 && ctx->gpr[3] != g_hudPage) {
        // Another page in the shared layer: the one holding the divider gets two extra lines.
        const uint32_t page = ctx->gpr[3];
        const uint32_t pass = ctx->gpr[4];
        FindDivider(page);
        // A grid with columns of different row counts draws every line itself (DrawGridDividers): the game's own
        // "+" is drawn with both lines 0 wide.
        if (page == g_dividerPage && !GridUniform() && IsGuestPointer(g_dividerCtrl)) {
            const uint32_t root = Memory::Read32(g_dividerCtrl + kCtrlRootPane);
            const uint32_t tate = FindChildPane(root, "tate_line");
            const uint32_t yoko = FindChildPane(root, "yoko_line");
            const float tateW = tate != 0 ? Memory::ReadFloat32(tate + 0x4C) : 0.0f;
            const float yokoW = yoko != 0 ? Memory::ReadFloat32(yoko + 0x4C) : 0.0f;
            if (tate != 0) {
                Memory::WriteFloat32(tate + 0x4C, 0.0f);
            }
            if (yoko != 0) {
                Memory::WriteFloat32(yoko + 0x4C, 0.0f);
            }
            MKW_GUEST_NEXT(8060235C)(ctx);
            if (tate != 0) {
                Memory::WriteFloat32(tate + 0x4C, tateW);
            }
            if (yoko != 0) {
                Memory::WriteFloat32(yoko + 0x4C, yokoW);
            }
            DrawGridDividers(ctx, pass, tate, yoko);
            return;
        }
        // 3x2 has no vertical line at the centre: the game's "tate_line" is drawn 0 wide.
        const uint32_t centre = page == g_dividerPage && GridColumns() == 3 && IsGuestPointer(g_dividerCtrl)
                                    ? FindChildPane(Memory::Read32(g_dividerCtrl + kCtrlRootPane), "tate_line")
                                    : 0;
        const float centreWidth = centre != 0 ? Memory::ReadFloat32(centre + 0x4C) : 0.0f;
        if (centre != 0) {
            Memory::WriteFloat32(centre + 0x4C, 0.0f);
        }
        // 4x3 (12 screens): no horizontal line at the centre but two, between rows 1-2 and 2-3. The game's own
        // draw puts its "yoko_line" on the upper edge, the two extra draws (which add the column lines) on the
        // lower one; together the extra draws span the width, as they do for the 4x2 centre line.
        const uint32_t rowLine = page == g_dividerPage && GridRows() == 3 && IsGuestPointer(g_dividerCtrl)
                                     ? FindChildPane(Memory::Read32(g_dividerCtrl + kCtrlRootPane), "yoko_line")
                                     : 0;
        const float rowLineY = rowLine != 0 ? Memory::ReadFloat32(rowLine + kPaneTrans + 4) : 0.0f;
        float rowStep = 0.0f; // a third of the layer's height, in the line's units (its root's scale)
        if (rowLine != 0) {
            const float halfH = g_projectionVector[3] != 0.0f ? 1.0f / std::fabs(g_projectionVector[3]) : 228.0f;
            const float rootScale = Memory::ReadFloat32(Memory::Read32(g_dividerCtrl + kCtrlRootPane) + kPaneScale + 4);
            rowStep = (2.0f * halfH / 3.0f) / (rootScale != 0.0f ? rootScale : 1.0f);
            Memory::WriteFloat32(rowLine + kPaneTrans + 4, rowLineY + rowStep * 0.5f);
        }
        MKW_GUEST_NEXT(8060235C)(ctx);
        if (centre != 0) {
            Memory::WriteFloat32(centre + 0x4C, centreWidth);
        }
        if (page == g_dividerPage) {
            if (rowLine != 0) {
                Memory::WriteFloat32(rowLine + kPaneTrans + 4, rowLineY - rowStep * 0.5f);
            }
            DrawExtraDividers(ctx, pass);
        }
        if (rowLine != 0) {
            Memory::WriteFloat32(rowLine + kPaneTrans + 4, rowLineY);
        }
        return;
    }
    if (!g_state.active && g_inRaceScene && WidenGameDivider(ctx)) {
        return;
    }
    if (!g_drawingSharedHud || g_hudPage == 0 || ctx->gpr[3] != g_hudPage) {
        MKW_GUEST_NEXT(8060235C)(ctx);
        return;
    }
    DumpHudControls();
    DrawSharedHud(ctx);
    g_hudLogNow = false;
}
REGISTER_NATIVE_WRAPPER_AS(0x8060235C, Page_Draw_8060235c, "Page_Draw_8060235c");
