// Part of eight_view_mode.cpp: out-of-bounds wipe.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// ---- Out-of-bounds wipe ------------------------------------------------------------------------
// When a racer goes out of bounds (Kart::Link::StartOobWipe) its screen closes and opens with a
// black blinds wipe. The wipes are their own page (Pages::Wipe): one WipeControl per human screen
// (screen index at +0x174), whose layout covers that screen's quarter of the TV in the game's 2x2
// grid. In 8-view mode that quarter is two cells, so one racer's fall blacked out a neighbour too.
//
// The quarter comes from the child panes (the control's root pane sits at the origin), and the
// layout is animated and its matrices recomputed inside LayoutUIControl::Draw, just before
// MainLayout::Draw (USA 0x805D2B7C). So the fix is in MainLayout::Draw: for a wipe control, every
// pane's global matrix (+0x84) is mapped from the quarter onto the screen's cell (half the width,
// the same height) for the draw, and put back after it.
namespace {
constexpr uint32_t kWipeScreen = 0x174;
constexpr uint32_t kMainLayoutInCtrl = 0xA8; // LayoutUIControl -> MainLayout
constexpr uint32_t kPaneGlobalMtx = 0x84;    // nw4r::lyt::Pane: Mtx34 global matrix

std::vector<std::pair<uint32_t, uint32_t>> g_wipeControls; // control, screen
int32_t g_wipeTarget = -1;   // while a wipe control is redrawn for a spectator screen: that screen
bool g_wipeRedrawing = false; // WipeControl::OnUpdate calls made for the redraw leave the list alone

void CollectPanes(uint32_t pane, int depth, std::vector<uint32_t>& out) {
    if (!IsGuestPointer(pane) || depth > 8 || out.size() > 512) {
        return;
    }
    out.push_back(pane);
    const uint32_t count = Memory::Read32(pane + kPaneChildCount);
    if (count > 64) {
        return;
    }
    const uint32_t head = pane + kPaneChildHead;
    uint32_t node = Memory::Read32(head);
    for (uint32_t i = 0; i < count && node != head && IsGuestPointer(node); ++i) {
        CollectPanes(node - 4, depth + 1, out);
        node = Memory::Read32(node);
    }
}
} // namespace

// WipeControl::OnUpdate reads the racer's out-of-bounds wipe from its Kart::Link (KartObject ->
// +0 -> +4): +0x90 state (0 = wiping, -1 = none) and +0x98 progress (0-1, AnimationGroup::PlayAnimationAtPercent).
// Test switch MKW_EXP_WIPE_FRAME=<0-1> shows every screen's wipe (or MKW_EXP_WIPE_SCREEN's) at that progress, for checking where it is drawn without falling off.
int32_t g_wipeUpdateScreen = -1; // the screen a borrowed update is for (screens 9-12 update as a screen 5-8)
void RunWipeUpdate(CpuContext* ctx) {
    static const float s_frame = [] {
        const char* v = EnvSwitches::Get("MKW_EXP_WIPE_FRAME");
        return v != nullptr && *v != 0 ? static_cast<float>(std::atof(v)) : -1.0f;
    }();
    // MKW_EXP_WIPE_SCREEN=<1-12> limits it to that screen's racer, like a real fall.
    static const long s_only = [] {
        const char* v = EnvSwitches::Get("MKW_EXP_WIPE_SCREEN");
        return v != nullptr ? std::strtol(v, nullptr, 10) : 0L;
    }();
    uint32_t link = 0;
    const uint32_t forScreen =
        g_wipeUpdateScreen >= 0 ? static_cast<uint32_t>(g_wipeUpdateScreen) : Memory::Read32(ctx->gpr[3] + kWipeScreen) & 0xFFu;
    if (s_frame >= 0.0f && (s_only <= 0 || forScreen + 1 == static_cast<uint32_t>(s_only))) {
        const uint32_t screen = forScreen;
        const uint32_t racedata = Memory::Read32(MKW_GADDR(809BD728));
        const uint32_t mgr = Memory::Read32(kKartObjectManager);
        if (IsGuestPointer(racedata) && IsGuestPointer(mgr) && screen < kMaxScreens) {
            const int8_t racer =
                static_cast<int8_t>(ScreenRacerAt(screen));
            const uint32_t list = Memory::Read32(mgr + 0x20);
            const uint32_t obj = racer >= 0 && IsGuestPointer(list) ? Memory::Read32(list + racer * 4) : 0;
            const uint32_t a = IsGuestPointer(obj) ? Memory::Read32(obj) : 0;
            link = IsGuestPointer(a) ? Memory::Read32(a + 4) : 0;
        }
    }
    if (!IsGuestPointer(link)) {
        MKW_GUEST_NEXT(80651D8C)(ctx);
        return;
    }
    const uint32_t state = Memory::Read32(link + 0x90);
    const uint32_t frame = Memory::Read32(link + 0x98);
    Memory::Write32(link + 0x90, 0);
    Memory::WriteFloat32(link + 0x98, s_frame);
    MKW_GUEST_NEXT(80651D8C)(ctx);
    Memory::Write32(link + 0x90, state);
    Memory::Write32(link + 0x98, frame);
}

// WipeControl::OnUpdate: remember which controls are wipes, and for which screen.
extern "C" void WipeControl_OnUpdate_80651d8c(CpuContext* ctx) {
    const uint32_t ctrl = ctx->gpr[3];
    RunWipeUpdate(ctx);
    if (g_wipeRedrawing) {
        return;
    }
    const uint32_t screen = Memory::Read32(ctrl + kWipeScreen);
    for (auto& [c, s] : g_wipeControls) {
        if (c == ctrl) {
            s = screen;
            return;
        }
    }
    if (g_wipeControls.size() < 16) {
        g_wipeControls.emplace_back(ctrl, screen);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80651D8C, WipeControl_OnUpdate_80651d8c, "WipeControl_OnUpdate_80651d8c");

// Results rows of players 5-8: their row runs player 1's highlight animation (CtrlRaceResult_Fill),
// and just before it is drawn every material colour that differs from a plain CPU row's (the
// highlight's colours) is given the hue and saturation of the player's HUD colour, keeping its
// brightness: purple, brown, teal and silver like their HUD (ControlManipulator_GetHudSlotIdColor).
namespace {
// Rows filled for spectated racers (row -> HUD slot 4-7), and one plain (CPU) row to compare with
// (set by CtrlRaceResult_Fill below).
std::vector<std::pair<uint32_t, uint32_t>> g_spectatorRows;
uint32_t g_plainRow = 0;
std::array<uint32_t, kNativeLocals> g_humanRows{}; // rows of the local players on screens 0-3
// End-of-cup award rows (AwardDemoResultItem) by award slot: slots 0-3 are coloured by the game,
// 4-7 are recoloured like the rows above (results_music.part.h, AwardDemoResultItem_SetValues).
std::array<uint32_t, kMaxLocals> g_awardRows{};
} // namespace
void ClearResultRows() {
    g_spectatorRows.clear();
    g_plainRow = 0;
    g_humanRows = {};
    g_awardRows = {};
}
void NoteAwardRow(uint32_t item, uint32_t slot) {
    if (slot < g_awardRows.size()) {
        g_awardRows[slot] = item;
    }
}
namespace {
constexpr uint32_t kPaneMaterial = 0x28;  // nw4r::lyt::Pane: Material*
constexpr uint32_t kMatTevColours = 0x10; // nw4r::lyt::Material: 3 x GXColorS10 (s16 RGBA)
constexpr uint32_t kMatKColours = 0x28;   // 4 x GXColor (u8 RGBA)


void RgbToHsv(float r, float g, float b, float& h, float& sat, float& v) {
    const float mx = std::max({r, g, b});
    const float mn = std::min({r, g, b});
    v = mx;
    const float d = mx - mn;
    sat = mx > 0.0f ? d / mx : 0.0f;
    if (d <= 0.0f) {
        h = 0.0f;
    } else if (mx == r) {
        h = std::fmod((g - b) / d, 6.0f);
    } else if (mx == g) {
        h = (b - r) / d + 2.0f;
    } else {
        h = (r - g) / d + 4.0f;
    }
    if (h < 0.0f) {
        h += 6.0f;
    }
}

void HsvToRgb(float h, float sat, float v, float& r, float& g, float& b) {
    const float c = v * sat;
    const float x = c * (1.0f - std::fabs(std::fmod(h, 2.0f) - 1.0f));
    const float m = v - c;
    float rr = 0, gg = 0, bb = 0;
    if (h < 1) { rr = c; gg = x; } else if (h < 2) { rr = x; gg = c; } else if (h < 3) { gg = c; bb = x; }
    else if (h < 4) { gg = x; bb = c; } else if (h < 5) { rr = x; bb = c; } else { rr = c; bb = x; }
    r = rr + m;
    g = gg + m;
    b = bb + m;
}

// Gives (r, g, b) player slot 0-11's colour's hue, and its saturation and brightness scaled by the
// slot colour's (so the gradient keeps its shape, and grey or dark slot colours come out grey or dark).
void Retint(float& r, float& g, float& b, uint32_t slot) {
    float h, sat, v, th, ts, tv;
    RgbToHsv(r, g, b, h, sat, v);
    if (sat < 0.15f) {
        return; // white, black, grey: leave
    }
    const int16_t* hud = HudColourA(slot); // the HUD's own colour (divider.part.h)
    RgbToHsv(static_cast<float>(hud[0]), static_cast<float>(hud[1]), static_cast<float>(hud[2]), th, ts, tv);
    HsvToRgb(th, sat * ts, v * (tv / 255.0f), r, g, b);
}

// Offset of a pane's vertex (or, for a TextBox, text) colours, found from which GetVtxColor its
// vtable holds: Picture +0xD8, TextBox +0xDC, Window +0xE8; 0 for other panes.
uint32_t VtxColourOffset(uint32_t pane) {
    const uint32_t vtable = Memory::Read32(pane);
    if (!IsGuestPointer(vtable)) {
        return 0;
    }
    for (uint32_t i = 0; i < 48; ++i) {
        const uint32_t fn = Memory::Read32(vtable + i * 4);
        if (fn == MKW_GADDR(8007B180)) return 0xD8;
        if (fn == MKW_GADDR(8007B7B0)) return 0xDC;
        if (fn == MKW_GADDR(8007D110)) return 0xE8;
    }
    return 0;
}

// One colour field (3 RGB components) in four rows: the spectated row, two human rows of different
// colours and a plain row. Fields the highlight doesn't touch are left; fields every highlight sets
// the same (gold frame, white text) are copied; player-colour fields get the slot's hue.
struct ColourField {
    bool s16; // GXColorS10 (s16 RGBA) or GXColor (u8 RGBA)
    uint32_t addr[4]; // row, human A, human B, plain
};

int ReadComp(const ColourField& f, int row, uint32_t k) {
    return f.s16 ? static_cast<int16_t>(Memory::Read16(f.addr[row] + k * 2)) : Memory::Read8(f.addr[row] + k);
}

void WriteComp(const ColourField& f, uint32_t k, int value) {
    if (f.s16) {
        Memory::Write16(f.addr[0] + k * 2, static_cast<uint16_t>(static_cast<int16_t>(value)));
    } else {
        Memory::Write8(f.addr[0] + k, static_cast<uint8_t>(std::clamp(value, 0, 255)));
    }
}

void RecolourField(const ColourField& f, uint32_t slot) {
    bool aPlain = true, bPlain = true, ab = true;
    for (uint32_t k = 0; k < 4; ++k) {
        aPlain = aPlain && ReadComp(f, 1, k) == ReadComp(f, 3, k);
        bPlain = bPlain && ReadComp(f, 2, k) == ReadComp(f, 3, k);
        ab = ab && ReadComp(f, 1, k) == ReadComp(f, 2, k);
    }
    if (aPlain && bPlain) {
        return;
    }
    if (ab) {
        for (uint32_t k = 0; k < 4; ++k) {
            WriteComp(f, k, ReadComp(f, 1, k));
        }
        return;
    }
    float rgb[3];
    for (uint32_t k = 0; k < 3; ++k) {
        rgb[k] = static_cast<float>(std::clamp(ReadComp(f, 1, k), 0, 255));
    }
    Retint(rgb[0], rgb[1], rgb[2], slot);
    for (uint32_t k = 0; k < 3; ++k) {
        WriteComp(f, k, static_cast<int>(std::lround(rgb[k])));
    }
    WriteComp(f, 3, ReadComp(f, 1, 3));
}

// Recolours `row` (running human A's colour animation) for player slot 0-11, comparing it with two
// rows of players in different colours (A, B) and a plain row. Without a plain row, pass B again:
// every field where A and B differ is then a player colour. A row of player 1-4 is recoloured in place
// (row = human A): its animation sets its colours again before each draw.
void RecolourRowFrom(uint32_t row, uint32_t slot, uint32_t humanA, uint32_t humanB, uint32_t plainRow) {
    if (slot >= kColouredPlayers || humanA == humanB || !IsGuestPointer(humanA) || !IsGuestPointer(humanB) || !IsGuestPointer(plainRow)) {
        return;
    }
    std::array<std::vector<uint32_t>, 4> panes;
    const uint32_t rows[4] = {row, humanA, humanB, plainRow};
    for (int r = 0; r < 4; ++r) {
        CollectPanes(Memory::Read32(rows[r] + kCtrlRootPane), 0, panes[static_cast<size_t>(r)]);
    }
    const size_t n = panes[0].size();
    if (panes[1].size() != n || panes[2].size() != n || panes[3].size() != n) {
        return;
    }
    const uint32_t s = slot;
    for (size_t i = 0; i < n; ++i) {
        uint32_t mats[4];
        bool ok = true;
        for (int r = 0; r < 4; ++r) {
            mats[r] = Memory::Read32(panes[static_cast<size_t>(r)][i] + kPaneMaterial);
            ok = ok && IsGuestPointer(mats[r]);
        }
        if (ok && mats[0] != mats[3]) {
            for (uint32_t c = 0; c < 3; ++c) {
                ColourField f{true, {}};
                for (int r = 0; r < 4; ++r) f.addr[r] = mats[r] + kMatTevColours + c * 8;
                RecolourField(f, s);
            }
            for (uint32_t c = 0; c < 4; ++c) {
                ColourField f{false, {}};
                for (int r = 0; r < 4; ++r) f.addr[r] = mats[r] + kMatKColours + c * 4;
                RecolourField(f, s);
            }
        }
        // Panes only highlighted rows show (the gold frame): visibility and alpha as the human rows have them.
        {
            const uint32_t pa = panes[1][i], pb = panes[2][i], pp = panes[3][i], pr = panes[0][i];
            const uint8_t va = Memory::Read8(pa + 0xBB) & 1u, vb = Memory::Read8(pb + 0xBB) & 1u, vp = Memory::Read8(pp + 0xBB) & 1u;
            if (va == vb && va != vp) {
                Memory::Write8(pr + 0xBB, static_cast<uint8_t>((Memory::Read8(pr + 0xBB) & ~1u) | va));
            }
            const uint8_t aa = Memory::Read8(pa + 0xB8), ab = Memory::Read8(pb + 0xB8), ap = Memory::Read8(pp + 0xB8);
            if (aa == ab && aa != ap) {
                Memory::Write8(pr + 0xB8, aa);
            }
        }
        const uint32_t vtx = VtxColourOffset(panes[0][i]);
        if (vtx != 0) {
            for (uint32_t c = 0; c < 4; ++c) {
                ColourField f{false, {}};
                for (int r = 0; r < 4; ++r) f.addr[r] = panes[static_cast<size_t>(r)][i] + vtx + c * 4;
                RecolourField(f, s);
            }
        }
    }
}

void RecolourResultRow(uint32_t row, uint32_t slot) {
    uint32_t humanA = 0, humanB = 0;
    for (const uint32_t h : g_humanRows) {
        if (!IsGuestPointer(h)) {
            continue;
        }
        if (humanA == 0) {
            humanA = h;
        } else if (humanB == 0) {
            humanB = h;
        }
    }
    // With no CPU in the race (every racer a player: M15, user Dec 10, 2026: the rows kept the game's four colours,
    // repeated) there is no plain row: human B stands in for it, as RecolourRowFrom allows.
    RecolourRowFrom(row, slot, humanA, humanB, IsGuestPointer(g_plainRow) ? g_plainRow : humanB);
}
} // namespace

// For eight_view_menu.cpp (players 5-8's menu boxes recoloured like the results rows).
void EightViewRetint(float& r, float& g, float& b, int extraSlot) {
    if (extraSlot >= 0 && extraSlot < static_cast<int>(std::size(kExtraHudColours))) {
        Retint(r, g, b, kNativeLocals + static_cast<uint32_t>(extraSlot));
    }
}
void EightViewCollectPanes(uint32_t root, std::vector<uint32_t>& out) {
    CollectPanes(root, 0, out);
}
uint32_t EightViewVtxColourOffset(uint32_t pane) {
    return VtxColourOffset(pane);
}

void EightViewMenuBeforeLayoutDraw(uint32_t control); // eight_view_menu.cpp
// MainLayout::Draw(mainLayout), called by LayoutUIControl::Draw with the control's MainLayout.
// The menus' top and bottom banners (MenuMulti bg/obi_top, obi_bottom; B27, doc 74 section 5): a menu layout's projection
// is 304 units either side of the centre at 16:9 (the layout's own 608) and wider on a wider window (608 at 32:9), but
// the banners only reach about 325 units each way (cut-off bars at 32:9). On a layer wider than 16:9 each banner's end
// pieces grow out to the window's edges by (half width - 304): the left piece (obi_base_l, white under the title and the
// Back button) moves left and widens by that much, its children (the curve obi_base_c, the right piece obi_base_r) stay
// where they were, the right piece widens by that much, and the checkered end moves right with it. So the curve stays
// right of the Back button as at 16:9 (user, Dec 10, 2026: stretching the whole bar about the centre slid the curve under
// the button at 32:9). The layout works out its pane matrices before it draws, so the values stay on the panes: each
// pane's own value is kept and own + change written every draw (a value the game's animation wrote since becomes the own
// one; a 16:9 or narrower layer gets the own values back).
struct WidenedValue {
    float own = 0.0f, written = 0.0f;
    bool seen = false;
};
std::unordered_map<uint32_t, WidenedValue> g_widenedValues; // by the field's guest address
void AddToField(const mkw::GuestRef<float>& field, float change) {
    const uint32_t address = field.Address();
    const float now = field.Get();
    WidenedValue& w = g_widenedValues[address];
    if (!w.seen || now != w.written) {
        w.own = now; // first time, or the game set it since
        w.seen = true;
    }
    w.written = w.own + change;
    field.Set(w.written);
}
void WidenBanner(uint32_t ctrl) {
    if (!IsGuestPointer(ctrl) || g_projectionVector[0] != 1.0f || g_projectionVector[1] <= 0.0f) {
        return; // (only under an orthographic projection: a layout's)
    }
    const uint32_t root = Memory::Read32(ctrl + kCtrlRootPane);
    if (!IsGuestPointer(root)) {
        return;
    }
    uint32_t holder = 0; // the pane the left piece and the checkered end hang from
    if (const uint32_t top = FindChildPane(root, "obi_top"); top != 0) {
        holder = FindChildPane(top, "title_null");
    } else if (const uint32_t all = FindChildPane(root, "bottom_all_null"); all != 0) {
        holder = FindChildPane(all, "obi_bottom");
    }
    const uint32_t left = holder != 0 ? FindChildPane(holder, "obi_base_l") : 0;
    const uint32_t right = left != 0 ? FindChildPane(left, "obi_base_r") : 0;
    const uint32_t curve = left != 0 ? FindChildPane(left, "obi_base_c") : 0;
    if (left == 0 || right == 0 || curve == 0) {
        return;
    }
    const float out = std::max(0.0f, (1.0f / g_projectionVector[1]) - 304.0f); // layout units each side
    const float scale = Pane(left).ScaleX().Get();
    const float inLeft = scale > 0.0f ? out / scale : 0.0f; // the same in the left piece's own units
    const Pane l(left), r(right), c(curve);
    AddToField(l.TransX(), -out);   // (its origin is its left edge: it moves out ...)
    AddToField(l.Width(), inLeft);  // (... and widens back to where it ended)
    AddToField(c.TransX(), inLeft); // its children stay put
    AddToField(r.TransX(), inLeft);
    AddToField(r.Width(), inLeft); // the right piece reaches out as far on its side
    if (const uint32_t check = FindChildPane(holder, "check"); check != 0) {
        AddToField(Pane(check).TransX(), out);
    }
}
void EightViewResultsCaptureTick(); // results_music.part.h: MKW_TEST_RESULTS_PAGES
extern "C" void MainLayout_Draw_805e9268(CpuContext* ctx) {
    EightViewResultsCaptureTick();
    WidenBanner(ctx->gpr[3] - kMainLayoutInCtrl); // (B27: menu banners across a wide window)
    EightViewMenuBeforeLayoutDraw(ctx->gpr[3] - kMainLayoutInCtrl); // players 5-8's menu boxes
    if (!g_spectatorRows.empty()) {
        const uint32_t ctrl = ctx->gpr[3] - kMainLayoutInCtrl;
        for (const auto& [row, slot] : g_spectatorRows) {
            if (row == ctrl) {
                RecolourResultRow(row, slot);
            }
        }
    }
    // Players 1-4's rows in an 8- or 12-player race: their own animation's colours (P1 orange, P3
    // pink-red) become their HUD colours, as player 6 is orange now (docs/8-player/11-player-colours.md).
    // g_humanRows is only filled in those races (NoteResultRow); 2-4 player races keep the game's rows.
    // (No plain row when every racer is a player: the other player row stands in for it.)
    if (IsGuestPointer(g_plainRow) || !g_spectatorRows.empty()) {
        const uint32_t ctrl = ctx->gpr[3] - kMainLayoutInCtrl;
        for (uint32_t s = 0; s < kNativeLocals; ++s) {
            if (g_humanRows[s] != ctrl) {
                continue;
            }
            for (const uint32_t other : g_humanRows) {
                if (IsGuestPointer(other) && other != ctrl) {
                    RecolourRowFrom(ctrl, s, ctrl, other, IsGuestPointer(g_plainRow) ? g_plainRow : other);
                    break;
                }
            }
        }
    }
    if (g_awardRows[kNativeLocals] != 0) {
        const uint32_t ctrl = ctx->gpr[3] - kMainLayoutInCtrl;
        for (uint32_t slot = 0; slot < g_awardRows.size(); ++slot) {
            if (g_awardRows[slot] == ctrl) {
                // Award rows have no plain row on screen: A and B (slots 0 and 1) differ only in colour.
                // Slots 0 and 1 compare with each other (row = A, recoloured in place).
                const uint32_t a = slot == 0 ? g_awardRows[0] : (slot == 1 ? g_awardRows[1] : g_awardRows[0]);
                const uint32_t b = slot == 0 ? g_awardRows[1] : (slot == 1 ? g_awardRows[0] : g_awardRows[1]);
                RecolourRowFrom(ctrl, slot, a, b, b);
            }
        }
    }
    if (!g_state.active || g_state.screens <= kNativeLocals || g_state.nativeScreens < 3 || g_wipeControls.empty()) {
        MKW_GUEST_NEXT(805E9268)(ctx);
        return;
    }
    const uint32_t ctrl = ctx->gpr[3] - kMainLayoutInCtrl;
    uint32_t screen = 0xFFFFFFFFu;
    for (const auto& [c, s] : g_wipeControls) {
        if (c == ctrl) {
            screen = s;
        }
    }
    const uint32_t root = Memory::Read32(ctrl + kCtrlRootPane);
    if (screen >= kNativeLocals || screen >= g_state.nativeScreens || !IsGuestPointer(root)) {
        MKW_GUEST_NEXT(805E9268)(ctx);
        return;
    }
    const float halfW = g_projectionVector[1] != 0.0f ? 1.0f / g_projectionVector[1] : 416.0f;
    const float halfH = g_projectionVector[3] != 0.0f ? 1.0f / g_projectionVector[3] : 228.0f;
    const float quadX = (screen & 1u) ? 0.0f : -halfW;
    const float quadTop = (screen < 2) ? halfH : 0.0f;
    const uint32_t target = g_wipeTarget >= 0 ? static_cast<uint32_t>(g_wipeTarget) : screen;
    const Rect cell = CellInLayer(target, halfW, halfH);
    const float cellW = cell.w;
    const float cellX = cell.x;
    const float cellH = cell.h; // halfH in the 2-row grids
    const float cellTop = cell.top;
    const float rowScale = cellH / halfH; // cell height / quarter height: 1 in the 2-row grids
    // The wipe doesn't quite reach the quarter's outer (TV) edge, which in a cell leaves a strip
    // uncovered on one side (about 5% of the cell, more in wider windows), so it is drawn 25% larger about the cell's
    // centre and clipped to the cell with the scissor.
    constexpr float kGrow = 1.25f;
    const float cx = cellX + cellW / 2.0f;
    const float cy = cellTop - cellH / 2.0f;
    const float sx = CellScale() * kGrow; // cell width / quarter width, grown
    const float sy = rowScale * kGrow;
    const float bx = kGrow * (cellX - CellScale() * quadX) + (1.0f - kGrow) * cx;
    const float by = kGrow * (cellTop - rowScale * quadTop) + (1.0f - kGrow) * cy;

    struct PanesTag;
    ScratchVector<uint32_t, PanesTag> panesScratch;
    std::vector<uint32_t>& panes = panesScratch.Get();
    CollectPanes(root, 0, panes);
    struct SavedTag;
    ScratchVector<std::array<uint32_t, 12>, SavedTag> savedScratch;
    std::vector<std::array<uint32_t, 12>>& saved = savedScratch.Get();
    saved.resize(panes.size());
    for (size_t i = 0; i < panes.size(); ++i) {
        const uint32_t m = panes[i] + kPaneGlobalMtx;
        for (uint32_t k = 0; k < 12; ++k) {
            saved[i][k] = Memory::Read32(m + k * 4);
        }
        for (uint32_t k = 0; k < 4; ++k) { // rows 0 (x) and 1 (y) scaled, then offset
            Memory::WriteFloat32(m + k * 4, Memory::ReadFloat32(m + k * 4) * sx);
            Memory::WriteFloat32(m + 16 + k * 4, Memory::ReadFloat32(m + 16 + k * 4) * sy);
        }
        Memory::WriteFloat32(m + 12, Memory::ReadFloat32(m + 12) + bx);
        Memory::WriteFloat32(m + 28, Memory::ReadFloat32(m + 28) + by); // row 1 translation
    }
    const int32_t sl = g_scissorLeft, st = g_scissorTop, sw = g_scissorWidth, sh = g_scissorHeight;
    // The panes' matrices and the scissor go back when this scope ends, also if the draw throws: a pane
    // left scaled into one cell would be drawn that way on every later frame (audit A5).
    struct RestoreAfterDraw {
        const std::vector<uint32_t>& panes;
        const std::vector<std::array<uint32_t, 12>>& saved;
        int32_t sl, st, sw, sh;
        ~RestoreAfterDraw() {
            try {
                GX__SetScissor_80173430(static_cast<uint32_t>(sl), static_cast<uint32_t>(st),
                                        static_cast<uint32_t>(sw), static_cast<uint32_t>(sh));
                for (size_t i = 0; i < panes.size(); ++i) {
                    for (uint32_t k = 0; k < 12; ++k) {
                        Memory::Write32(panes[i] + kPaneGlobalMtx + k * 4, saved[i][k]);
                    }
                }
            } catch (...) {
            }
        }
    } restore{panes, saved, sl, st, sw, sh};
    ScissorToCell(target, g_viewportState[0], g_viewportState[1], g_viewportState[2], g_viewportState[3]);
    MKW_GUEST_NEXT(805E9268)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805E9268, MainLayout_Draw_805e9268, "MainLayout_Draw_805e9268");

// LayoutUIControl::Draw(control, pass). After a wipe control draws for its own screen, it is drawn
// again for each spectator screen that borrows its layout: a wipe holds no state of its own (its
// update sets the animation from the racer's out-of-bounds progress, Kart +0x90/+0x98), so the
// control is pointed at the spectator screen (+0x174; the spectator screens' HUD player ids are set
// in the race scenario), updated, drawn into that screen's cell, then pointed back and updated again.
void EightViewMenuBeforeControlDraw(uint32_t control); // eight_view_menu.cpp
void EightViewMenuAfterControlDraw(uint32_t control);  // eight_view_menu.cpp
extern "C" void LayoutUIControl_Draw_8063db84(CpuContext* ctx) {
    const uint32_t ctrl = ctx->gpr[3];
    EightViewMenuBeforeControlDraw(ctrl); // players 5-8's menu model controls
    const SavedRegs regs = SaveRegisters(ctx);
    MKW_GUEST_NEXT(8063DB84)(ctx);
    EightViewMenuAfterControlDraw(ctrl);
    if (g_wipeRedrawing || !HudForSpectators() || g_state.nativeScreens < 3) {
        return;
    }
    int32_t own = -1;
    for (const auto& [c, screen] : g_wipeControls) {
        if (c == ctrl) {
            own = static_cast<int32_t>(screen);
        }
    }
    if (own < 0 || own >= static_cast<int32_t>(g_state.nativeScreens)) {
        return;
    }
    const SavedRegs after = SaveRegisters(ctx);
    g_wipeRedrawing = true;
    for (uint32_t j = g_state.nativeScreens; j < g_state.screens; ++j) {
        if (QuadrantOf(j) != static_cast<uint32_t>(own) || IsTvScreen(j)) {
            continue;
        }
        // WipeControl::OnUpdate finds the screen's racer in the race's HUD player ids, which end at screen 8: screens
        // 9-12 read past them and showed some other racer's fall in their cell (a black sweep across a 12-screen race,
        // user playtest Dec 10, 2026). They update as a screen 5-8 whose id is theirs for the call, as the Lakitus do.
        uint32_t asScreen = j;
        std::optional<mkw::ScopedGuestWrite<int8_t>> lentRacer;
        // (Kill switch MKW_WIPE_TWELVE_FIX=0: the old way, for before/after pictures.)
        static const bool s_fixOff = [] {
            const char* v = EnvSwitches::Get("MKW_WIPE_TWELVE_FIX");
            return v != nullptr && std::strcmp(v, "0") == 0;
        }();
        if (j >= kBankedScreens && !s_fixOff) {
            const uint32_t scenario = RaceScenario();
            if (scenario == 0) {
                continue;
            }
            asScreen = kNativeLocals + (j - kBankedScreens) % kBankSize;
            lentRacer.emplace(mkw::RaceScenario(scenario).Settings().HudPlayerId(asScreen), static_cast<int8_t>(ScreenRacerAt(j)));
        }
        Memory::Write32(ctrl + kWipeScreen, asScreen);
        RestoreRegisters(ctx, regs);
        g_wipeUpdateScreen = static_cast<int32_t>(j);
        RunWipeUpdate(ctx); // WipeControl::OnUpdate for the spectated racer
        g_wipeUpdateScreen = -1;
        lentRacer.reset();
        g_wipeTarget = static_cast<int32_t>(j);
        RestoreRegisters(ctx, regs);
        MKW_GUEST_NEXT(8063DB84)(ctx);
        g_wipeTarget = -1;
    }
    Memory::Write32(ctrl + kWipeScreen, static_cast<uint32_t>(own));
    RestoreRegisters(ctx, regs);
    RunWipeUpdate(ctx); // back to its own racer
    g_wipeRedrawing = false;
    RestoreRegisters(ctx, after);
}
REGISTER_NATIVE_WRAPPER_AS(0x8063DB84, LayoutUIControl_Draw_8063db84, "LayoutUIControl_Draw_8063db84");


