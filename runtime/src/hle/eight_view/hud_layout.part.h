// Part of eight_view_mode.cpp: the HUD layout rule (docs/8-player/73-hud-layout-solver.md).
// Included once from eight_view_mode.cpp, after hud.part.h, so it is compiled in that file. Not a standalone
// header: don't include it anywhere else.
//
// Step 1 (measure only): each race HUD control's drawn box, measured from its panes once the HUD is built (the
// layouts' rest values, before any animation runs), and logged under MKW_EIGHT_VIEW_HUDLOG. Nothing is placed by
// it yet; the solver (step 2) places each control's box, not its root pane.
//
// A control's box is the union of its drawn panes, every level and the root itself (the lap's race_null is the
// current-lap digit picture, not a null pane), each pane's rect from its size and origin, through the chain of
// translations and scales up to the root, and shrunk by its texture's transparent border (the ink table). Panes
// hidden or at alpha 0 are skipped; null panes (nw4r::lyt::Pane itself) draw nothing. The box is in the root pane's
// own units: in the layer, a point p of the box is at root translation + root scale * p.
namespace {
struct InkBox {
    float x0 = 0.0f, x1 = 0.0f, y0 = 0.0f, y1 = 0.0f; // y up
    uint32_t panes = 0;                               // drawn panes in it
    bool rotated = false;                             // a pane with a rotation (none expected)
    bool Empty() const { return panes == 0; }
    float W() const { return x1 - x0; }
    float H() const { return y1 - y0; }
};

// nw4r::lyt pane kinds, by the DrawSelf in their vtable (PAL, projects/mkwii/MAP.txt): Pane::DrawSelf 80079280
// (draws nothing), Picture 8007B220, TextBox 8007B870, Window 8007D1B0.
enum class PaneKind : uint8_t { Null, Picture, Text, Window, Other };
constexpr uint32_t kPaneVtableScan = 48;           // vtable entries searched for DrawSelf
constexpr uint32_t kPaneRotate = 0x38;             // vec3 rotation (degrees)
constexpr uint32_t kPaneBasePosition = 0xBA;       // u8 origin: h + 3 * v (h 0 left, 1 centre, 2 right; v 0 top..2 bottom)

PaneKind KindOf(uint32_t pane) {
    const uint32_t vtable = Memory::Read32(pane);
    if (!IsGuestPointer(vtable)) {
        return PaneKind::Other;
    }
    for (uint32_t i = 0; i < kPaneVtableScan; ++i) {
        const uint32_t fn = Memory::Read32(vtable + i * 4);
        if (fn == MKW_GADDR(80079280)) return PaneKind::Null;
        if (fn == MKW_GADDR(8007B220)) return PaneKind::Picture;
        if (fn == MKW_GADDR(8007B870)) return PaneKind::Text;
        if (fn == MKW_GADDR(8007D1B0)) return PaneKind::Window;
    }
    return PaneKind::Other;
}

// The ink table: how much of a pane's texture is transparent at each side (share of the pane's width / height),
// from the textures' alpha (docs/8-player/73 section 2, 73-proto/tpl_ink.py). Keyed by the control (its name's
// start) and the pane, as race_null is a picture in one layout and a null pane in others. Place digits: the widest
// patterns ("10th"-"12th"), so the box doesn't change when a racer drops from 9th to 10th.
struct InkInset {
    const char* control;
    const char* pane;
    float left, right, top, bottom;
};
constexpr InkInset kInkTable[] = {
    {"CtrlRaceLap", "race_null", 0.11f, 0.17f, 0.05f, 0.08f},  // the current-lap digit
    {"CtrlRaceLap", "lap_riight", 0.11f, 0.17f, 0.05f, 0.08f}, // the lap total (the layout's own spelling)
    {"CtrlRaceLap", "slash", 0.20f, 0.23f, 0.12f, 0.11f},
    {"CtrlRaceLap", "lap_text", 0.63f, 0.02f, 0.0f, 0.0f},     // the word LAP: ink in the right 35% of its pane
    {"CtrlRaceRankNum", "position", 0.03f, 0.04f, 0.0f, 0.0f},
    {"CtrlRaceRankNum", "position_sha", 0.03f, 0.04f, 0.0f, 0.0f},
    {"CtrlRaceItemWindow", "hilight_next", 0.08f, 0.08f, 0.07f, 0.10f}, // the glass box
    {"CtrlRaceItemWindow", "hilight_curr", 0.08f, 0.08f, 0.07f, 0.10f},
};
const InkInset* InkFor(const std::string& control, const std::string& pane) {
    for (const InkInset& e : kInkTable) {
        if (control.rfind(e.control, 0) == 0 && pane == e.pane) {
            return &e;
        }
    }
    return nullptr;
}

struct Xform {
    float tx = 0.0f, ty = 0.0f, sx = 1.0f, sy = 1.0f;
};

// Panes left out of a box: the item window's second box ("curr", 100 units above the root: the roulette's, parked
// above the cell at rest; the window shows the "next" box on its root), and for the compact lap ("1/3", doc 71 C)
// the word LAP, which the compact grids hide.
bool Excluded(const std::string& control, const std::string& pane, bool compactLap) {
    if (control.rfind("CtrlRaceItemWindow", 0) == 0 && pane == "item_curr_null") {
        return true;
    }
    return compactLap && control.rfind("CtrlRaceLap", 0) == 0 && pane == "lap_text";
}

void MeasurePane(uint32_t pane, const Xform& parent, bool isRoot, const std::string& control, InkBox& box, int depth,
                 bool log, bool compactLap, bool hiddenToo = false) {
    if (!IsGuestPointer(pane) || depth > 8) {
        return;
    }
    const Pane p(pane);
    if (!hiddenToo && (p.Flags().Get() & Pane::kFlagVisible) == 0) {
        return; // a hidden pane hides its children too
    }
    if (Excluded(control, ReadGuestString(p.NameAddress(), Pane::kNameLength), compactLap)) {
        return;
    }
    // The root's own translation and scale place the control in the layer: the box is in the root's units.
    Xform x = parent;
    if (!isRoot) {
        x.tx = parent.tx + parent.sx * p.TransX().Get();
        x.ty = parent.ty + parent.sy * p.TransY().Get();
        x.sx = parent.sx * p.ScaleX().Get();
        x.sy = parent.sy * p.ScaleY().Get();
    }
    const std::string name = ReadGuestString(p.NameAddress(), Pane::kNameLength);
    const PaneKind kind = KindOf(pane);
    const bool drawn = kind != PaneKind::Null && (hiddenToo || p.Alpha().Get() != 0);
    if (drawn) {
        const float w = p.Width().Get(), h = p.Height().Get();
        const uint8_t origin = Memory::Read8(pane + kPaneBasePosition);
        const float ox = (origin % 3u) == 0 ? 0.0f : ((origin % 3u) == 1 ? -w / 2.0f : -w);
        const float oy = (origin / 3u) == 0 ? -h : ((origin / 3u) == 1 ? -h / 2.0f : 0.0f);
        float l = ox, r = ox + w, b = oy, t = oy + h;
        const InkInset* ink = kind == PaneKind::Picture ? InkFor(control, name) : nullptr;
        if (ink != nullptr) {
            l += w * ink->left;
            r -= w * ink->right;
            t -= h * ink->top;
            b += h * ink->bottom;
        }
        const float x0 = x.tx + x.sx * l, x1 = x.tx + x.sx * r, y0 = x.ty + x.sy * b, y1 = x.ty + x.sy * t;
        if (box.panes == 0) {
            box.x0 = std::min(x0, x1), box.x1 = std::max(x0, x1), box.y0 = std::min(y0, y1), box.y1 = std::max(y0, y1);
        } else {
            box.x0 = std::min(box.x0, std::min(x0, x1));
            box.x1 = std::max(box.x1, std::max(x0, x1));
            box.y0 = std::min(box.y0, std::min(y0, y1));
            box.y1 = std::max(box.y1, std::max(y0, y1));
        }
        ++box.panes;
        float rot[3];
        for (uint32_t k = 0; k < 3; ++k) {
            rot[k] = Memory::ReadFloat32(pane + kPaneRotate + k * 4);
            // (the lap's panes rest at 1800 degrees, whole turns left from their intro spin: not rotated)
            box.rotated |= std::fmod(std::fabs(rot[k]), 360.0f) > 0.01f;
        }
        if (log) {
            static constexpr const char* kKinds[] = {"null", "picture", "text", "window", "other"};
            RT_LOGF("eight-view", "hud-measure:   %*s%-14s %-7s ink x %.1f..%.1f y %.1f..%.1f%s rot %.1f %.1f %.1f%c", depth * 2, "",
                    name.c_str(), kKinds[static_cast<uint32_t>(kind)], std::min(x0, x1), std::max(x0, x1), std::min(y0, y1),
                    std::max(y0, y1), ink != nullptr ? " (ink table)" : "", rot[0], rot[1], rot[2], 10);
        }
    }
    const uint32_t count = p.ChildCount().Get();
    const uint32_t head = p.ChildListHead();
    uint32_t node = Memory::Read32(head);
    for (uint32_t i = 0; i < count && i < 32 && node != head && IsGuestPointer(node); ++i) {
        MeasurePane(node - Pane::kLinkOffset, x, false, control, box, depth + 1, log, compactLap, hiddenToo);
        node = Memory::Read32(node);
    }
}

// A control's drawn box in its root pane's units (section 2's rule).
InkBox MeasureControl(uint32_t rootPane, const std::string& control, bool log, bool compactLap = false, bool hiddenToo = false) {
    InkBox box;
    MeasurePane(rootPane, Xform{}, true, control, box, 0, log, compactLap, hiddenToo);
    return box;
}

bool HudLogOn() {
    static const bool on = [] {
        const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_HUDLOG");
        return v != nullptr && std::strcmp(v, "0") != 0;
    }();
    return on;
}

// Each control's box, measured once when the HUD is built (keyed by control); the lap's also without the word.
struct MeasuredControl {
    uint32_t ctrl = 0;
    InkBox box, compact;
};
std::vector<MeasuredControl> g_inkBoxes;

const MeasuredControl* MeasuredOf(uint32_t ctrl) {
    for (const MeasuredControl& m : g_inkBoxes) {
        if (m.ctrl == ctrl) {
            return &m;
        }
    }
    return nullptr;
}

// After RaceHUD::InitCtrlRaceBase: measure every per-player control (and the shared ones), log slot 0's in full and
// one line for each of the others.
void MeasureHudControls() {
    g_inkBoxes.clear();
    const bool log = HudLogOn();
    for (const HudControl& c : g_hudControls) {
        const uint32_t root = UIControl(c.ctrl).RootPanePointer().Get();
        if (!IsGuestPointer(root) || c.owner == kTowerOwner) {
            continue;
        }
        const bool full = log && c.owner <= 0; // slot 0 and the shared controls in full
        if (full) {
            RT_LOGF("eight-view", "hud-measure: %s owner %d (root scale %.2f %.2f):%c", c.name.c_str(), c.owner,
                    Pane(root).ScaleX().Get(), Pane(root).ScaleY().Get(), 10);
        }
        MeasuredControl m;
        m.ctrl = c.ctrl;
        // The battle "+1 / -1" pop-up is hidden until a point changes: measured as if shown. (Measured only as
        // drawn it came out empty, the solver skipped it, and the old fixed offset put it on the cell's edge at 12
        // screens; user, Dec 11, 2026.)
        const bool popUp = c.name.rfind("BattleAddPoint", 0) == 0;
        m.box = MeasureControl(root, c.name, full, false, popUp);
        if (popUp && (m.box.Empty() || m.box.W() < 1.0f)) {
            // Its one drawn pane is a text box of no size: the text is drawn from a point, up and to the right of it.
            // So the box is the "+1" itself, measured in a 12-screen Coin Runners capture with the pop-up held
            // (MKW_TEST_HUD_POPUP) against where the solver had put a centred guess: about 47 x 32 units at the
            // control's own size, from 6 to 53 right of the root and 28 to 60 above it (Dec 11, 2026).
            m.box.x0 = 6.0f, m.box.x1 = 53.0f, m.box.y0 = 28.0f, m.box.y1 = 60.0f;
            m.box.panes = 1;
        }
        m.compact = c.name.rfind("CtrlRaceLap", 0) == 0 ? MeasureControl(root, c.name, false, true) : m.box;
        g_inkBoxes.push_back(m);
        if (log) {
            const InkBox& box = m.box;
            RT_LOGF("eight-view", "hud-measure: %s owner %d box x %.1f..%.1f y %.1f..%.1f (%.0f x %.0f, %u panes%s); compact x %.1f..%.1f "
                    "y %.1f..%.1f%c", c.name.c_str(), c.owner, box.x0, box.x1, box.y0, box.y1, box.W(), box.H(), box.panes,
                    box.rotated ? ", ROTATED" : "", m.compact.x0, m.compact.x1, m.compact.y0, m.compact.y1, 10);
        }
    }
}
} // namespace
namespace {
// ---- The per-cell solver (docs/8-player/73 sections 3-4): on for the compact grids; MKW_EIGHT_VIEW_HUD_SOLVER=0 ----
// brings back the old placement (PlaceOuterEdge and the compact-lap block, which still place the 6-screen grid and
// battle).
// The compact grids (8 screens and up): the place, lap ("1/3") and item window are placed by their measured boxes,
// not their root panes. Sizes as today (the grid table's element scale; the lap at 0.85 of it, the user's Dec 9
// call), times each control's own 4-player scale. One margin from every cell edge, the divider's and the screen's
// alike: max(6 units, 0.066 x cell height) (the game's own 4-player margin); a gap of 0.02 x cell height between
// elements. Anchors: the item window in the cell's top outer corner, the lap in the bottom outer corner, the place
// beside the lap inward on the bottom line (ROW), else on top of it (STACK). "Outer" is the screen-edge side
// (the left in 3-column grids, as today). If neither arrangement fits, the lowest-priority element above its
// floor shrinks 3% at a time (lap, then item, then place; floors: 11 units of ink height for place and lap, 20 for
// the item window). The cell comes from the screen interface (CellInLayer), so any grid shape and window shape
// gets the same rule.
enum class HudElem : uint8_t { Place, Lap, Item, kCount };
struct LayerBox {
    float x0, x1, y0, y1;
};
// Margin and gap shares, least margin and the compact lap size: F10's live tuning (g_hudTune, screens.part.h;
// built in: 0.066, 6 units, 0.02, 0.85).
constexpr float kFloorInk[3] = {11.0f, 11.0f, 20.0f}; // place, lap, item: least ink height
constexpr float kShrinkStep = 0.97f;

// Where the place and lap go. The default is the base game's: both in the bottom outer corner, the place stacked on
// top of the lap (STACK), so the place reads first (user, Dec 10, 2026, after seeing the lap at the top in the
// game: "maybe we should keep the layout like the base game ... making sure the hierarchy in that bottom corner looks
// right is what's important"; before that, Dec 9: the place beside the lap made an odd hierarchy and sat too far
// into the cell). MKW_EIGHT_VIEW_HUD_LAP_TOP=1: the lap at the top inner side and the place alone in the corner
// (layout c, tried Dec 9-10); MKW_EIGHT_VIEW_HUD_ROW=1: the place beside the lap on the bottom line first.
bool HudLapTop() {
    static const bool on = [] {
        const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_HUD_LAP_TOP");
        return v != nullptr && std::strcmp(v, "0") != 0;
    }();
    return on;
}
bool HudRowFirst() {
    static const bool on = [] {
        const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_HUD_ROW");
        return v != nullptr && std::strcmp(v, "0") != 0;
    }();
    return on;
}

// The minimap as an obstacle: its measured box (map_4's 220-unit course picture) where DrawSharedHud puts it
// (shrunk about the screen centre by the grid's map scale, lifted by its mapY), its course outline taking about
// 0.85 of the picture (doc 73 section 4, [U] per course). Noted each frame as the map is placed (hud.part.h).
constexpr float kMapInkShare = 0.85f;
struct MapObstacle {
    bool valid = false;
    LayerBox box{};
};
MapObstacle g_mapObstacle;
// This frame's obstacles for the solver: the minimap, and the battle timer / team score while they show (shared
// controls at the top centre, drawn where the game puts them; their measured box at their root's place).
std::array<LayerBox, 8> g_obstacles{}; // dual display: each shared obstacle twice
uint32_t g_obstacleCount = 0;
// The battle timer and team score as they were drawn last frame (noted by DrawSharedHud after it has shrunk them
// about the top centre): each one's box measured from its panes as they stand, at its root's place and scale. (Their
// boxes measured at race start, put at the root's place read mid-frame, came out across the middle of the screen:
// the top-middle cell's count at 6 screens was shrunk to get out of a box that wasn't there. Dec 11, 2026.)
struct TopCentreNotes {
    std::array<LayerBox, 3> box{};
    uint32_t count = 0;
};
TopCentreNotes g_topCentreNow, g_topCentreLast;
void NewFrameForSolver() {
    g_topCentreLast = g_topCentreNow;
    g_topCentreNow.count = 0;
}
void NoteTopCentreForSolver(uint32_t pane, const std::string& name) {
    if (g_topCentreNow.count >= g_topCentreNow.box.size()) {
        return;
    }
    const InkBox b = MeasureControl(pane, name, false);
    if (b.Empty() || b.W() < 1.0f) {
        return;
    }
    const float x = Pane(pane).TransX().Get(), y = Pane(pane).TransY().Get();
    const float sx = Pane(pane).ScaleX().Get(), sy = Pane(pane).ScaleY().Get();
    g_topCentreNow.box[g_topCentreNow.count++] = {x + b.x0 * sx, x + b.x1 * sx, y + b.y0 * sy, y + b.y1 * sy};
}
void GatherObstacles() {
    g_obstacleCount = 0;
    if (g_mapObstacle.valid) {
        g_obstacles[g_obstacleCount++] = g_mapObstacle.box;
    }
    for (uint32_t k = 0; k < g_topCentreLast.count && g_obstacleCount < g_obstacles.size(); ++k) {
        g_obstacles[g_obstacleCount++] = g_topCentreLast.box[k];
    }
    if (DualDisplay() && g_state.active) {
        // The shared controls are drawn once per display, centred in each half (DrawSharedHud): the boxes noted at the
        // canvas centre stand for a copy a quarter of the canvas to each side.
        const uint32_t n = g_obstacleCount;
        const float dx = g_hudHalfW * 0.5f;
        g_obstacleCount = 0;
        std::array<LayerBox, 8> centred = g_obstacles;
        for (uint32_t k = 0; k < n && g_obstacleCount + 2 <= g_obstacles.size(); ++k) {
            for (const float d : {-dx, dx}) {
                LayerBox b = centred[k];
                b.x0 += d;
                b.x1 += d;
                g_obstacles[g_obstacleCount++] = b;
            }
        }
    }
}

void NoteMapForSolver(uint32_t ctrl, float x, float y, float scale, float mapScale, float mapY) {
    const MeasuredControl* m = MeasuredOf(ctrl);
    if (m == nullptr || m->box.Empty()) {
        g_mapObstacle.valid = false;
        return;
    }
    const float s = scale * mapScale;
    const float cx = x * mapScale + 0.5f * (m->box.x0 + m->box.x1) * s;
    const float cy = y * mapScale + mapY + 0.5f * (m->box.y0 + m->box.y1) * s;
    const float hw = 0.5f * m->box.W() * s * kMapInkShare, hh = 0.5f * m->box.H() * s * kMapInkShare;
    g_mapObstacle = {true, {cx - hw, cx + hw, cy - hh, cy + hh}};
}

bool HudSolverOn() {
    static const bool on = [] {
        const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_HUD_SOLVER");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    return on && g_state.active && g_state.screens > kNativeLocals; // every grid past the game's 4 screens
}

// Battle has no place or lap: its point count (balloons / coins) takes the place's anchor and its "+1 / -1"
// pop-up the lap's (doc 73 section 3).
int ElemOf(const std::string& name) {
    if (name.rfind("CtrlRaceRankNum", 0) == 0 || name.rfind("CtrlRacePoint", 0) == 0) return static_cast<int>(HudElem::Place);
    if (name.rfind("CtrlRaceLap", 0) == 0 || name.rfind("BattleAddPoint", 0) == 0) return static_cast<int>(HudElem::Lap);
    if (name.rfind("CtrlRaceItemWindow", 0) == 0) return static_cast<int>(HudElem::Item);
    return -1;
}

// Each element's 4-player root scale, as last seen before placement (the variant's, e.g. place 0.9, lap 0.6,
// item 1.5), per HUD slot. 0 until seen.
std::array<std::array<float, 3>, kMaxScreens> g_baseScale{};

struct SolvedElem {
    float x = 0.0f, y = 0.0f, scale = 0.0f; // the root pane's translation and scale in the layer
    LayerBox ink{};
};

// The ink box of a measured box `b` at scale `s` with its left (or right) and bottom (or top) edge on a point.
SolvedElem Pin(const InkBox& b, float s, bool byLeft, float xEdge, bool byBottom, float yEdge) {
    SolvedElem e;
    e.scale = s;
    e.x = byLeft ? xEdge - b.x0 * s : xEdge - b.x1 * s;
    e.y = byBottom ? yEdge - b.y0 * s : yEdge - b.y1 * s;
    e.ink = {e.x + b.x0 * s, e.x + b.x1 * s, e.y + b.y0 * s, e.y + b.y1 * s};
    return e;
}

// (A hair under the gap: a box pinned exactly one gap from another must not count as touching it. Rounding made the
// battle pop-up stacked on its count "overlap" it, and the cell shrank everything instead; Dec 11, 2026.)
bool Overlaps(const LayerBox& a, const LayerBox& b, float gap) {
    const float g = gap - 0.01f;
    return a.x0 < b.x1 + g && b.x0 < a.x1 + g && a.y0 < b.y1 + g && b.y0 < a.y1 + g;
}
bool Inside(const LayerBox& a, const LayerBox& safe) {
    return a.x0 >= safe.x0 - 0.01f && a.x1 <= safe.x1 + 0.01f && a.y0 >= safe.y0 - 0.01f && a.y1 <= safe.y1 + 0.01f;
}

// Solves slot `owner`'s cell. `have` says which elements are there (their boxes measured and base scales seen).
std::array<SolvedElem, 3> SolveCell(uint32_t owner, const Rect& cell, const std::array<const InkBox*, 3>& box,
                                    const std::array<float, 3>& base, bool* fits, bool* stacked, bool battle = false) {
    const float margin = std::max(g_hudTune.marginMin, g_hudTune.marginShare * cell.h);
    const float gap = g_hudTune.gapShare * cell.h;
    const bool outerLeft = GridColumns() == 3 || ColumnSide(owner) < 0;
    const float left = cell.x, right = cell.x + cell.w, top = cell.top, bottom = cell.top - cell.h;
    const LayerBox safe{left + margin, right - margin, bottom + margin, top - margin};
    const float element = ElementScale() * HudSizeFactor(); // the HUD size setting (hud.part.h)
    // The compact grids' lap is "1/3" at 0.85 of the place (user, Dec 9); the 6-screen grid keeps "LAP 1/3" at the
    // element size, as before.
    std::array<float, 3> size{element, element * (RaceGrid().compact && !battle ? g_hudTune.lapRel : 1.0f), element}; // x the 4-player scale
    const auto place = [&](bool stack) {
        std::array<SolvedElem, 3> out{};
        const float outerX = outerLeft ? safe.x0 : safe.x1;
        const auto P = [&](HudElem e) { return static_cast<size_t>(e); };
        const bool lapTop = HudLapTop();
        const auto hitsObstacle = [&](const LayerBox& b) {
            for (uint32_t k = 0; k < g_obstacleCount; ++k) {
                if (Overlaps(b, g_obstacles[k], gap)) {
                    return static_cast<int>(k);
                }
            }
            return -1;
        };
        if (box[P(HudElem::Item)] != nullptr) {
            const float itemScale = base[P(HudElem::Item)] * size[P(HudElem::Item)];
            out[P(HudElem::Item)] = Pin(*box[P(HudElem::Item)], itemScale, outerLeft, outerX, false, safe.y1);
            // Under a shared box at the top (the 3x2 middle cell's battle timer): just below it (replaces
            // kItemBelowTopCentre).
            for (int k = hitsObstacle(out[P(HudElem::Item)].ink), n = 0; k >= 0 && n < 4; k = hitsObstacle(out[P(HudElem::Item)].ink), ++n) {
                out[P(HudElem::Item)] = Pin(*box[P(HudElem::Item)], itemScale, outerLeft, outerX, false,
                                            g_obstacles[static_cast<uint32_t>(k)].y0 - gap);
            }
        }
        if (battle) {
            // Battle: the count (balloons / coins) keeps the bottom outer corner; its "+1 / -1" pop-up goes beside
            // it on the inner side, level with it (or on top of it when stacked), so it can't reach the cell's edge.
            if (box[P(HudElem::Place)] != nullptr) {
                out[P(HudElem::Place)] = Pin(*box[P(HudElem::Place)], base[P(HudElem::Place)] * size[P(HudElem::Place)], outerLeft, outerX,
                                             true, safe.y0);
            }
            if (box[P(HudElem::Lap)] != nullptr) {
                const float popScale = base[P(HudElem::Lap)] * size[P(HudElem::Lap)];
                const float popH = box[P(HudElem::Lap)]->H() * popScale;
                if (box[P(HudElem::Place)] == nullptr) {
                    out[P(HudElem::Lap)] = Pin(*box[P(HudElem::Lap)], popScale, outerLeft, outerX, true, safe.y0);
                } else if (!stack) {
                    const LayerBox& count = out[P(HudElem::Place)].ink;
                    out[P(HudElem::Lap)] = Pin(*box[P(HudElem::Lap)], popScale, outerLeft, outerLeft ? count.x1 + gap : count.x0 - gap, true,
                                               0.5f * (count.y0 + count.y1) - 0.5f * popH);
                } else {
                    out[P(HudElem::Lap)] = Pin(*box[P(HudElem::Lap)], popScale, outerLeft, outerX, true, out[P(HudElem::Place)].ink.y1 + gap);
                }
            }
            return out;
        }
        if (box[P(HudElem::Lap)] != nullptr) {
            const float lapScale = base[P(HudElem::Lap)] * size[P(HudElem::Lap)];
            if (lapTop) {
                const float innerX = outerLeft ? safe.x1 : safe.x0;
                out[P(HudElem::Lap)] = Pin(*box[P(HudElem::Lap)], lapScale, !outerLeft, innerX, false, safe.y1);
                if (hitsObstacle(out[P(HudElem::Lap)].ink) >= 0) {
                    // The inner top corner is the map's: beside the item window, on the same top line.
                    const float itemEdge = box[P(HudElem::Item)] != nullptr
                                               ? (outerLeft ? out[P(HudElem::Item)].ink.x1 + gap : out[P(HudElem::Item)].ink.x0 - gap)
                                               : outerX;
                    out[P(HudElem::Lap)] = Pin(*box[P(HudElem::Lap)], lapScale, outerLeft, itemEdge, false, safe.y1);
                }
            } else {
                out[P(HudElem::Lap)] = Pin(*box[P(HudElem::Lap)], lapScale, outerLeft, outerX, true, safe.y0);
            }
        }
        if (box[P(HudElem::Place)] != nullptr) {
            const float s = base[P(HudElem::Place)] * size[P(HudElem::Place)];
            if (box[P(HudElem::Lap)] == nullptr || lapTop) {
                out[P(HudElem::Place)] = Pin(*box[P(HudElem::Place)], s, outerLeft, outerX, true, safe.y0);
            } else if (!stack) {
                const LayerBox& lap = out[P(HudElem::Lap)].ink;
                out[P(HudElem::Place)] = Pin(*box[P(HudElem::Place)], s, outerLeft, outerLeft ? lap.x1 + gap : lap.x0 - gap, true,
                                             safe.y0);
            } else {
                out[P(HudElem::Place)] = Pin(*box[P(HudElem::Place)], s, outerLeft, outerX, true, out[P(HudElem::Lap)].ink.y1 + gap);
            }
        }
        return out;
    };
    // The first problem: an element out of the safe rect or two within a gap; returns the element to shrink
    // (the lower priority of the two: lap < item < place), or -1.
    const auto problem = [&](const std::array<SolvedElem, 3>& out) {
        static constexpr HudElem kByPriority[3] = {HudElem::Lap, HudElem::Item, HudElem::Place}; // lowest first
        for (HudElem e : kByPriority) {
            const size_t i = static_cast<size_t>(e);
            bool blocked = false;
            for (uint32_t k = 0; box[i] != nullptr && k < g_obstacleCount; ++k) {
                blocked |= Overlaps(out[i].ink, g_obstacles[k], gap);
            }
            if (box[i] != nullptr && (!Inside(out[i].ink, safe) || blocked)) {
                return static_cast<int>(i);
            }
        }
        for (size_t a = 0; a < 3; ++a) {
            for (size_t b = a + 1; b < 3; ++b) {
                if (box[a] != nullptr && box[b] != nullptr && Overlaps(out[a].ink, out[b].ink, gap)) {
                    for (HudElem e : kByPriority) { // the lower-priority of the two gives way
                        const size_t i = static_cast<size_t>(e);
                        if (i == a || i == b) {
                            return static_cast<int>(i);
                        }
                    }
                }
            }
        }
        return -1;
    };
    *stacked = false;
    const bool first = battle ? false : !HudRowFirst(); // STACK first, the base game's; battle: beside the count first
    for (const bool stack : {first, !first}) {
        const auto out = place(stack);
        if (problem(out) < 0) {
            *fits = true;
            *stacked = stack;
            return out;
        }
    }
    // Shrink: lowest priority above its floor first, 3% a round.
    // (Battle shrinks in the stacked arrangement, the pop-up on top of the count: that one only needs the count to fit
    // its corner. Shrinking them side by side made the count, the pop-up and the item window all small in the 6-screen
    // top-middle cell, where the minimap sits beside the count.)
    const bool shrinkStacked = battle ? true : first;
    std::array<SolvedElem, 3> out = place(shrinkStacked);
    for (int round = 0; round < 60; ++round) {
        const int bad = problem(out);
        if (bad < 0) {
            *fits = true;
            *stacked = shrinkStacked;
            return out;
        }
        static constexpr HudElem kByPriority[3] = {HudElem::Lap, HudElem::Item, HudElem::Place};
        bool shrunk = false;
        for (const int i : {bad, static_cast<int>(kByPriority[0]), static_cast<int>(kByPriority[1]), static_cast<int>(kByPriority[2])}) {
            if (box[i] != nullptr && box[i]->H() * base[i] * size[i] * kShrinkStep >= kFloorInk[i]) {
                size[i] *= kShrinkStep;
                shrunk = true;
                break;
            }
        }
        if (!shrunk) {
            break;
        }
        out = place(shrinkStacked);
    }
    *fits = problem(out) < 0;
    return out;
}

// MKW_TEST_HUD_POPUP=1 (testing, for pictures): the battle "+1 / -1" pop-up stays shown once it has popped (its panes
// visible and opaque every frame), so a capture shows where it sits.
bool HudPopUpShownForTest() {
    static const bool on = [] {
        const char* v = EnvSwitches::Get("MKW_TEST_HUD_POPUP");
        return v != nullptr && std::strcmp(v, "0") != 0;
    }();
    return on;
}
void ForcePaneShown(uint32_t pane, int depth) {
    if (!IsGuestPointer(pane) || depth > 8) {
        return;
    }
    const Pane p(pane);
    p.Flags().Set(static_cast<uint8_t>(p.Flags().Get() | Pane::kFlagVisible));
    p.Alpha().Set(255);
    const uint32_t count = p.ChildCount().Get();
    const uint32_t head = p.ChildListHead();
    uint32_t node = Memory::Read32(head);
    for (uint32_t i = 0; i < count && i < 32 && node != head && IsGuestPointer(node); ++i) {
        ForcePaneShown(node - Pane::kLinkOffset, depth + 1);
        node = Memory::Read32(node);
    }
}

// From DrawSharedHud, after today's placement of a control (hud.part.h): with the solver on, the place, lap and item
// window of a compact grid go where SolveCell puts their boxes. `baseScale`: the control's root scale before
// placement (its 4-player variant scale). True when it placed the control.
bool ApplyHudSolver(uint32_t pane, const HudControl& c, uint32_t owner, const Rect& cell, float baseScale) {
    const int elem = ElemOf(c.name);
    if (!HudSolverOn() || elem < 0 || owner >= kMaxScreens) {
        return false;
    }
    g_baseScale[owner][static_cast<size_t>(elem)] = baseScale;
    std::array<const InkBox*, 3> box{};
    std::array<float, 3> base{};
    bool battle = false;
    for (const HudControl& o : g_hudControls) {
        const int e = o.owner == static_cast<int32_t>(owner) ? ElemOf(o.name) : -1;
        battle |= e >= 0 && (o.name.rfind("CtrlRacePoint", 0) == 0 || o.name.rfind("BattleAddPoint", 0) == 0);
        const MeasuredControl* m = e >= 0 ? MeasuredOf(o.ctrl) : nullptr;
        if (m != nullptr && g_baseScale[owner][static_cast<size_t>(e)] > 0.0f) {
            const InkBox& b = e == static_cast<int>(HudElem::Lap) && RaceGrid().compact ? m->compact : m->box;
            if (!b.Empty()) {
                box[static_cast<size_t>(e)] = &b;
                base[static_cast<size_t>(e)] = g_baseScale[owner][static_cast<size_t>(e)];
            }
        }
    }
    if (box[static_cast<size_t>(elem)] == nullptr) {
        return false;
    }
    bool fits = false, stacked = false;
    GatherObstacles();
    const auto solved = SolveCell(owner, cell, box, base, &fits, &stacked, battle);
    const SolvedElem& s = solved[static_cast<size_t>(elem)];
    if (HudPopUpShownForTest() && c.name.rfind("BattleAddPoint", 0) == 0) {
        ForcePaneShown(pane, 0);
    }
    Pane(pane).TransX().Set(s.x);
    Pane(pane).TransY().Set(s.y);
    Pane(pane).ScaleX().Set(s.scale);
    Pane(pane).ScaleY().Set(s.scale);
    // (Battle: logged from the pop-up, which comes last, so the count and the pop-up are both in.)
    static uint32_t s_logged = 0;
    const int logFrom = battle ? static_cast<int>(HudElem::Lap) : static_cast<int>(HudElem::Item);
    static uint32_t s_loggedUnfit = 0; // (and once more the first time a cell doesn't fit or had to shrink)
    const bool shrunk = solved[0].scale > 0.0f && base[0] > 0.0f && solved[0].scale < base[0] * ElementScale() * HudSizeFactor() * 0.99f;
    const bool again = (!fits || shrunk) && owner < 32 && (s_loggedUnfit & (1u << owner)) == 0 && (s_logged & (1u << owner)) != 0;
    if (HudLogOn() && elem == logFrom && owner < 32 && ((s_logged & (1u << owner)) == 0 || again)) {
        if (again) {
            s_loggedUnfit |= 1u << owner;
        }
        s_logged |= 1u << owner;
        for (uint32_t k = 0; k < g_obstacleCount; ++k) {
            RT_LOGF("eight-view", "hud-solve: slot %u obstacle %u x %.0f..%.0f y %.0f..%.0f%s%c", owner, k, g_obstacles[k].x0, g_obstacles[k].x1,
                    g_obstacles[k].y0, g_obstacles[k].y1, k == 0 && g_mapObstacle.valid ? " (map)" : "", 10);
        }
        const auto& p = solved[0];
        const auto& l = solved[1];
        const auto& i = solved[2];
        RT_LOGF("eight-view", "hud-solve: slot %u cell x %.0f top %.0f %.0f x %.0f: place ink x %.0f..%.0f y %.0f..%.0f s %.2f | lap "
                "x %.0f..%.0f y %.0f..%.0f s %.2f | item x %.0f..%.0f y %.0f..%.0f s %.2f | %s%s%c", owner, cell.x, cell.top, cell.w,
                cell.h, p.ink.x0, p.ink.x1, p.ink.y0, p.ink.y1, p.scale, l.ink.x0, l.ink.x1, l.ink.y0, l.ink.y1, l.scale, i.ink.x0,
                i.ink.x1, i.ink.y0, i.ink.y1, i.scale, stacked ? "STACK" : "ROW", fits ? "" : " (does not fit)", 10);
    }
    return true;
}
} // namespace
