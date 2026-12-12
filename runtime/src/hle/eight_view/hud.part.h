// Part of eight_view_mode.cpp: race HUD in the grid.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// ---------------------------------------------------------------------------------------------
// HUD
// ---------------------------------------------------------------------------------------------
// The race HUD for players 1-4 is laid out by the 4-player HUD pages in the quadrants of the full
// screen, not in the GameScreen cells. In the 4x2 layout, each human HUD is redrawn into its own
// cell at half size, in three horizontal bands so it reads like a compact per-cell HUD: the top
// third of the quadrant (item box) at the cell's top, the middle third (countdown, banners)
// centred, the bottom third (lap, position) at the bottom.

extern "C" void GX__SetViewport_801733b4(float l, float t, float w, float h, float nz, float fz);
extern "C" void GX__SetScissor_80173430(uint32_t l, uint32_t t, uint32_t w, uint32_t h);
extern float g_viewportState[6];
extern float g_projectionVector[7];
extern int32_t g_scissorLeft;
extern int32_t g_scissorTop;
extern int32_t g_scissorWidth;
extern int32_t g_scissorHeight;

// ---- Race HUD in the 4x2 grid --------------------------------------------------------------
// The multiplayer VS HUD page has two kinds of layers (found with MKW_EIGHT_VIEW_HUDLOG):
//  - the shared layer 0, drawn full-screen once per frame by RendererRaceUIOrtho. It holds every
//    player's rank, lap, item window and countdown at that player's 4-player quadrant position,
//    plus the minimap;
//  - per-player layers 2-5, drawn by RendererRaceUIScreen with the player's screen as viewport
//    and a projection the game already sizes to that screen. They hold the racer name balloons.
//
// Spectators: the page builds its per-player controls in a loop over the local player count and
// loads each with the layout variant "CtrlRace<Name>_<count>_<slot>". Building with the count
// raised to 8 makes controls for slots 4-7 too; their variant names are rewritten to a human
// slot's (the only variants that exist), and they keep their own HUD slot (+0x190), so they
// show hudPlayerIds[4..7].
//
// Placement: while the shared layer draws, each per-player control's root pane is moved and
// scaled from its quadrant into its own cell, then put back. Controls are never clipped: they
// keep their shape and are scaled uniformly by cell width / quadrant width, anchored to the top
// or bottom edge they were designed against (the middle for the countdown). The minimap is
// scaled down around the screen centre.
namespace {
// Controls and panes: mkw::ui::UIControl / Pane (mkw/guest_types.h). The raw offsets below stay while
// divider.part.h, wipe.part.h and reconnect.part.h still read them (docs/8-player/27-typed-structs.md).
using mkw::ui::Pane;
using mkw::ui::UIControl;
constexpr uint32_t kCtrlPass = 0x84;     // u32, UIControl draw pass (UIControl::Pass)
constexpr uint32_t kCtrlRootPane = 0xBC; // nw4r::lyt::Pane*, LayoutUIControl (UIControl::RootPanePointer)
constexpr uint32_t kPaneTrans = 0x2C;    // vec3 (Pane::TransX/TransY)
constexpr uint32_t kPaneScale = 0x44;    // vec2 (Pane::ScaleX/ScaleY)
// The minimap is shrunk around the screen centre (its size per grid: the grid table, screens.part.h) so it
// stays off the karts in the middle cells. The racer icons on it are child controls
// (CtrlRace2DMapCharacter) in the map control's own group with panes of their own, so they are scaled the
// same way.
// Cell layout after Mario Kart 8 Deluxe's 8-player HUD, in 4-player quadrant units before the
// cell scale: the item window at the top and the place at the bottom with the lap counter under
// it, all on the cell's outer side (left for the left half of the screen, right for the right
// half), away from the minimap in the middle. Rank, lap and item are drawn larger than the cell
// scale so they stay readable (their size per grid: the grid table's element, screens.part.h). Margins
// come from the 4-player layout (rank 86 units from a left quadrant's edge and 61 from a right one's,
// lap 91/66, item window 66).
constexpr float kRankFromLeft = 86.0f;
constexpr float kRankFromRight = 61.0f;
constexpr float kLapFromLeft = 91.0f;
constexpr float kLapFromRight = 66.0f;
constexpr float kItemFromSide = 70.0f;
constexpr float kRankFromBottom = 105.0f;
constexpr float kLapFromBottom = 32.0f;
constexpr float kItemFromTop = 70.0f;
// 4x3 (12 screens): the cells are two thirds as tall, so at the 4x2 margins the place sat near the middle of
// the cell (user, Dec 9, 2026: "should be closer to the edge"). There it goes nearer the outer bottom corner,
// just above the lap counter.
constexpr float kRankMarginTwelve = 0.6f;      // share of the left-side margin
constexpr float kRankMarginTwelveRight = 0.9f; // right side: the "th" ends past the anchor (0.6 clipped it)
constexpr float kRankFromBottomTwelve = 78.0f;
constexpr float kPlaceBesideLap = 118.0f;        // compact grids: the place's centre from the outer edge
constexpr float kPlaceFromBottomCompact = 50.0f; // and from the bottom, level with the "1/3"
// Battle (no rank or lap): the balloon / coin count (CtrlRacePoint) takes the place's corner, 88
// units from the side as in the 4-player layout (x -350 in a 438-wide quadrant); its "+1 / -1"
// pop-up (BattleAddPoint) sits 142 units further in and 45 up, also as in the 4-player layout.
constexpr float kPointFromSide = 88.0f;
constexpr float kPointFromBottom = 60.0f;
constexpr float kAddPointIn = 142.0f;
constexpr float kAddPointUp = 45.0f;
float ElementScale() { return TunedElement(); } // the grid table (screens.part.h, doc 71 option B), as F10 tunes it
// The race HUD size setting (F10, [eight_player] hud_size; MKW_HUD_SIZE wins for a run): one factor on the item,
// lap and place sizes the solver aims for at 6-12 screens (hud_layout.part.h); the solver still shrinks what doesn't
// fit its cell. 100% is the sizes as before. Read each frame, so F10 changes show at once. (doc 40 H1)
float HudSizeFactor() {
    static const uint32_t s_env = [] {
        const char* v = EnvSwitches::Get("MKW_HUD_SIZE");
        const uint32_t n = v != nullptr ? static_cast<uint32_t>(std::strtoul(v, nullptr, 10)) : 0u;
        return n == 85u || n == 100u || n == 120u || n == 140u ? n : 0u;
    }();
    return static_cast<float>(s_env != 0 ? s_env : EightPlayerSettingHudSize()) / 100.0f;
}

struct HudControl {
    uint32_t ctrl = 0;
    std::string name;  // formatted layout variant or file name ("" if none)
    int32_t owner = -1; // HUD slot whose cell the control belongs in, -1 for shared controls
};

// The TV timing tower (see BuildTower below): 12 result rows, HudControl owner kTowerOwner.
constexpr uint32_t kTowerRows = 12;
constexpr int32_t kTowerOwner = -2;
uint32_t TowerRow(uint32_t i); // below; 0 when the tower isn't built
uint32_t TowerCaptionRow(uint32_t i); // below; the lower third's rows
uint32_t g_captionSlide = 0xFFFFFFFFu; // race steps since the TV shot began (UpdateTvBoard); slides the caption
std::array<float, 4> g_efbFrame{};     // the whole frame in EFB units (x, y, w, h), from DrawSharedHud
// The tower's motion (LayoutTower): each row's slot (0 = top, fractional while gliding) and opacity.
std::array<float, kTowerRows> g_towerSlot{};
std::array<float, kTowerRows> g_towerFade{};
float TowerSlot(uint32_t i) { return i < kTowerRows ? g_towerSlot[i] : 0.0f; }
float TowerFade(uint32_t i) { return i < kTowerRows ? g_towerFade[i] : 1.0f; }

// ---- HUD size at 1-4 players (doc 40 H1) ------------------------------------------------------
// Outside 8-view the game places each player's place, lap and item window in that player's screen. The HUD size
// setting scales each of them about the corner of its screen it is designed against (the item window the top,
// place and lap the bottom; left or right by which half it sits in) while the HUD page draws, and puts them back
// after. The controls are recorded as the page builds them, through the same hooks as 8-view's (tv_tower_rows.part.h,
// recording only: nothing the game builds is changed). At 100% nothing is touched.
bool g_hud14Build = false;
uint32_t g_hud14Page = 0;
std::vector<HudControl> g_hud14Controls;
struct Hud14Saved {
    uint32_t pane;
    float x, y, sx, sy;
};
std::vector<Hud14Saved> g_hud14Saved;
void ClearHud14() {
    g_hud14Build = false;
    g_hud14Page = 0;
    g_hud14Controls.clear();
    g_hud14Saved.clear();
}
// The region of the shared layer slot `slot`'s controls are laid out in, at the game's 1-4 screen count.
Rect Hud14Region(uint32_t slot, uint32_t screens, float halfW, float halfH) {
    if (screens <= 1) {
        return {-halfW, halfH, 2.0f * halfW, 2.0f * halfH};
    }
    if (screens == 2) {
        return {-halfW, slot == 0 ? halfH : 0.0f, 2.0f * halfW, halfH};
    }
    return {(slot & 1u) ? 0.0f : -halfW, slot < 2 ? halfH : 0.0f, halfW, halfH};
}

bool g_hudBuild = false;
uint32_t g_hudBuildLocals = 0;
int32_t g_hudBuildSlot = -1; // slot of the per-player control group being built
uint32_t g_hudPage = 0;      // Pages::RaceHUD instance the controls belong to
std::vector<HudControl> g_hudControls;
// The HUD layout's half extent (x and y units from the centre to the edge) at the last shared-layer draw,
// for placing what follows a control outside that draw (coin_stacks.part.h). 0 before the first draw.
float g_hudHalfW = 0.0f;
float g_hudHalfH = 0.0f;

bool HudForSpectators() { return g_state.active && g_state.screens > kNativeLocals && g_state.spectatedCount > 0; }

// The human slot whose layout variant (and so quadrant) a slot's controls use.
uint32_t QuadrantOf(uint32_t slot) {
    return slot < g_state.nativeScreens ? slot : (slot - g_state.nativeScreens) % g_state.nativeScreens;
}

bool IsSlotFormat(const std::string& fmt) { return fmt.size() > 6 && fmt.compare(fmt.size() - 6, 6, "_%d_%d") == 0; }
// A per-player control's variant name: "CtrlRace<Name>_%d_%d", and battle's "+1 / -1" pop-up
// "BattleAddPoint_%d_%d" (CtrlRaceBattleAddPoint), built in the same per-slot loop.
bool IsPerPlayerFormat(const std::string& fmt) {
    return IsSlotFormat(fmt) && (fmt.rfind("CtrlRace", 0) == 0 || fmt.rfind("BattleAddPoint", 0) == 0);
}

std::string ReadGuestString(uint32_t address, uint32_t max = 48) {
    std::string out;
    for (uint32_t i = 0; i < max; ++i) {
        const char c = static_cast<char>(Memory::Read8(address + i));
        if (c == '\0') {
            break;
        }
        out.push_back(c);
    }
    return out;
}

template <typename Fn>
void WithHudLocalsRaised(bool build, Fn&& fn) {
    const uint32_t scenario = RaceScenario();
    if (!HudForSpectators() || scenario == 0) {
        fn();
        return;
    }
    mkw::ScopedGuestWrite<uint8_t> raised(mkw::RaceScenario(scenario).LocalCount(),
                                           static_cast<uint8_t>(HudSlots()));
    const uint8_t saved = raised.Saved();
    mkw::ScopedValue<bool> building(g_hudBuild, build); // off again even if fn throws
    if (build) {
        g_hudControls.clear();
        g_hudBuildLocals = saved;
        g_hudBuildSlot = -1;
    }
    fn();
    building.Restore();
    raised.Restore();
    if (build) {
        RT_LOGF("eight-view", "race HUD built for %u slots (%zu controls)\n",
                HudSlots(), g_hudControls.size());
    }
}

bool g_hudLogNow = false; // MKW_EIGHT_VIEW_HUDLOG: log this frame's placements
void DumpPaneTree(uint32_t pane, int depth); // below
struct HudControl;
bool ApplyHudSolver(uint32_t pane, const HudControl& c, uint32_t owner, const Rect& cell, float baseScale); // hud_layout.part.h
void NoteMapForSolver(uint32_t ctrl, float x, float y, float scale, float mapScale, float mapY);             // hud_layout.part.h
void NoteTopCentreForSolver(uint32_t pane, const std::string& name); // hud_layout.part.h
void NewFrameForSolver();                                           // hud_layout.part.h

// Rect (layout units, y up) and the cells: screens.part.h.

// Moves one control from its quadrant into a cell, uniformly scaled by k.
void PlaceInCell(uint32_t pane, const Rect& quad, const Rect& cell, float k) {
    const float x = Pane(pane).TransX().Get();
    const float y = Pane(pane).TransY().Get();
    const float fromTop = quad.top - y;
    float ny;
    if (std::fabs(fromTop - quad.h / 2.0f) < 1.0f) {
        ny = (cell.top - cell.h / 2.0f) + (y - (quad.top - quad.h / 2.0f)) * k; // centred (countdown)
    } else if (fromTop < quad.h / 2.0f) {
        ny = cell.top - fromTop * k; // designed against the top edge (item window)
    } else {
        ny = (cell.top - cell.h) + (y - (quad.top - quad.h)) * k; // bottom edge (rank, lap)
    }
    Pane(pane).TransX().Set(cell.x + (x - quad.x) * k);
    Pane(pane).TransY().Set(ny);
    Pane(pane).ScaleX().Set(Pane(pane).ScaleX().Get() * k);
    Pane(pane).ScaleY().Set(Pane(pane).ScaleY().Get() * k);
}

// The countdown and FINISH! (count_*): centred in the cell at any window shape. The game moves the control from
// (0, 0) to its quadrant's spot when it shows: x the quadrant's middle, y a fixed +-114 units, the quadrant's middle
// only on a 16:9 canvas (456 high). On a taller canvas (a 4:3 window: 608) PlaceInCell read 114 as near an edge, and
// FINISH! sat low in the cells using a top quadrant's layout (columns 1-2 of 4x2) and high in the others (B22, user
// Dec 9, 2026). Left at (0, 0), not shown yet, it stays as PlaceInCell put it.
void CentreCountInCell(uint32_t pane, const std::string& name, const Rect& quad, const Rect& cell, float fromX, float fromY,
                       float k) {
    if (name.rfind("count", 0) != 0 || (fromX == 0.0f && fromY == 0.0f)) {
        return;
    }
    Pane(pane).TransX().Set(cell.x + cell.w / 2.0f + (fromX - (quad.x + quad.w / 2.0f)) * k);
    Pane(pane).TransY().Set(cell.top - cell.h / 2.0f);
}

// Scales the 1-4 player HUD (above) by k for one draw of the HUD page; RestoreHud14 puts it back.
void ScaleHud14(float k, uint32_t screens) {
    g_hud14Saved.clear();
    const float halfW = g_projectionVector[1] != 0.0f ? 1.0f / std::fabs(g_projectionVector[1]) : 416.0f;
    const float halfH = g_projectionVector[3] != 0.0f ? 1.0f / std::fabs(g_projectionVector[3]) : 228.0f;
    for (const HudControl& c : g_hud14Controls) {
        if (c.owner < 0 || static_cast<uint32_t>(c.owner) >= screens ||
            !(c.name.rfind("CtrlRaceRankNum", 0) == 0 || c.name.rfind("CtrlRaceLap", 0) == 0 ||
              c.name.rfind("CtrlRaceItemWindow", 0) == 0)) {
            continue;
        }
        const uint32_t pane = UIControl(c.ctrl).RootPanePointer().Get();
        if (!IsGuestPointer(pane)) {
            continue;
        }
        const Pane p(pane);
        const Hud14Saved saved{pane, p.TransX().Get(), p.TransY().Get(), p.ScaleX().Get(), p.ScaleY().Get()};
        g_hud14Saved.push_back(saved);
        const Rect r = Hud14Region(static_cast<uint32_t>(c.owner), screens, halfW, halfH);
        const float ax = saved.x < r.x + r.w / 2.0f ? r.x : r.x + r.w;
        const float ay = r.top - saved.y < r.h / 2.0f ? r.top : r.top - r.h;
        p.TransX().Set(ax + (saved.x - ax) * k);
        p.TransY().Set(ay + (saved.y - ay) * k);
        p.ScaleX().Set(saved.sx * k);
        p.ScaleY().Set(saved.sy * k);
    }
}
void RestoreHud14() {
    for (const Hud14Saved& s : g_hud14Saved) {
        const Pane p(s.pane);
        p.TransX().Set(s.x);
        p.TransY().Set(s.y);
        p.ScaleX().Set(s.sx);
        p.ScaleY().Set(s.sy);
    }
    g_hud14Saved.clear();
}

// L3 (doc 40): the game's 2-player race side by side (MKW_TWO_PLAYER_VERTICAL). The 2-player HUD is laid out for a
// top or bottom half (832 x 228 units at 16:9); each player's controls move into their left or right half (416 x 456,
// the same area, so the same size, times the HUD size setting): every control keeps its offset from the corner of its
// half it is nearest to, now measured from the same corner of the tall half, mirrored for player 2 so the outer edge
// stays outer. The countdown and FINISH! are centred in the half. The shared minimap goes to the divider's centre,
// near the bottom. RestoreHud14 puts everything back after the draw.
void LayoutTwoVertical(float k) {
    g_hud14Saved.clear();
    const float halfW = g_projectionVector[1] != 0.0f ? 1.0f / std::fabs(g_projectionVector[1]) : 416.0f;
    const float halfH = g_projectionVector[3] != 0.0f ? 1.0f / std::fabs(g_projectionVector[3]) : 228.0f;
    constexpr float kMapFromBottom = 0.30f; // the minimap's centre, as a share of the half height above the bottom
    // Player 2 mirrors player 1: the game's 2-player layout differs between its halves (player 1's lap counter at the
    // top, player 2's at the bottom), so each player-2 control takes its player-1 twin's place in its half.
    const auto baseName = [](const std::string& n) {
        const size_t a = n.rfind('_');
        const size_t b = a == std::string::npos || a == 0 ? std::string::npos : n.rfind('_', a - 1);
        return b == std::string::npos ? n : n.substr(0, b);
    };
    std::vector<std::pair<std::string, std::pair<float, float>>> twins; // player 1's controls: name -> (x, y)
    for (const HudControl& c : g_hud14Controls) {
        const uint32_t pane = UIControl(c.ctrl).RootPanePointer().Get();
        if (c.owner == 0 && IsGuestPointer(pane)) {
            twins.push_back({baseName(c.name), {Pane(pane).TransX().Get(), Pane(pane).TransY().Get()}});
        }
    }
    for (const HudControl& c : g_hud14Controls) {
        const uint32_t pane = UIControl(c.ctrl).RootPanePointer().Get();
        if (!IsGuestPointer(pane)) {
            continue;
        }
        const bool map = c.owner < 0 && c.name.rfind("map_", 0) == 0;
        if (!map && (c.owner < 0 || c.owner > 1)) {
            continue;
        }
        const Pane p(pane);
        const Hud14Saved saved{pane, p.TransX().Get(), p.TransY().Get(), p.ScaleX().Get(), p.ScaleY().Get()};
        g_hud14Saved.push_back(saved);
        if (map) {
            p.TransX().Set(0.0f);
            p.TransY().Set(-halfH + 2.0f * halfH * kMapFromBottom);
            continue;
        }
        const uint32_t slot = static_cast<uint32_t>(c.owner);
        const Rect half = Hud14Region(slot, 2, halfW, halfH);                      // where the game laid it out
        const Rect cell{slot == 0 ? -halfW : 0.0f, halfH, halfW, 2.0f * halfH};   // where it goes
        if (c.name.rfind("count", 0) == 0) {
            p.TransX().Set(cell.x + cell.w / 2.0f + (saved.x - (half.x + half.w / 2.0f)) * k);
            p.TransY().Set(cell.top - cell.h / 2.0f + (saved.y - (half.top - half.h / 2.0f)) * k);
            p.ScaleX().Set(saved.sx * k);
            p.ScaleY().Set(saved.sy * k);
            continue;
        }
        // Player 2's control is placed as its player-1 twin is (in player 1's half), then mirrored below.
        float sx = saved.x, sy = saved.y;
        Rect from = half;
        if (slot == 1) {
            const std::string name = baseName(c.name);
            for (const auto& [twin, xy] : twins) {
                if (twin == name) {
                    sx = xy.first;
                    sy = xy.second;
                    from = Hud14Region(0, 2, halfW, halfH);
                    break;
                }
            }
        }
        const bool fromLeft = sx < from.x + from.w / 2.0f;
        const bool fromTop = from.top - sy < from.h / 2.0f;
        const float dx = fromLeft ? sx - from.x : (from.x + from.w) - sx;      // in from its side
        const float dy = fromTop ? from.top - sy : sy - (from.top - from.h);   // in from top / bottom
        const bool left = slot == 0 ? fromLeft : !fromLeft;                             // player 2 mirrored
        p.TransX().Set(left ? cell.x + dx * k : cell.x + cell.w - dx * k);
        p.TransY().Set(fromTop ? cell.top - dy * k : cell.top - cell.h + dy * k);
        p.ScaleX().Set(saved.sx * k);
        p.ScaleY().Set(saved.sy * k);
    }
}

void ScaleAboutOrigin(uint32_t pane, float k) {
    const Pane p(pane);
    for (const mkw::GuestRef<float> v : {p.TransX(), p.TransY(), p.ScaleX(), p.ScaleY()}) {
        v.Set(v.Get() * k);
    }
}

// A direct child of a pane by name (Pane: child list, name); 0 if none.
uint32_t FindChildPane(uint32_t pane, const char* name) {
    const uint32_t count = Pane(pane).ChildCount().Get();
    const uint32_t head = Pane(pane).ChildListHead();
    uint32_t node = Memory::Read32(head); // ut::LinkList node: +0 next
    for (uint32_t i = 0; i < count && i < 64 && node != head && node >= 0x80000000u; ++i) {
        const uint32_t child = node - Pane::kLinkOffset;
        bool match = true;
        for (uint32_t k = 0;; ++k) {
            const char want = name[k];
            if (static_cast<char>(Memory::Read8(Pane(child).NameAddress() + k)) != want) {
                match = false;
                break;
            }
            if (want == '\0') {
                break;
            }
        }
        if (match) {
            return child;
        }
        node = Memory::Read32(node);
    }
    return 0;
}

// The battle timer (CtrlRaceTime) and team score (total_point): one each for the whole screen, at its
// top centre. At their 4-player size they ran across the top row's cells and over the item windows
// there (user playtest Dec 3, 2026), so in the grid they are shrunk about the top centre (same centre,
// same share of the way down from the top edge). In 3x2 the middle cell's item window, which sits right
// under them, moves down while they show.
bool IsTopCentreShared(const std::string& name) {
    return name.rfind("CtrlRaceTime", 0) == 0 || name.rfind("total_point", 0) == 0;
}
float TopCentreScale() { return RaceGrid().topCentre; }
bool g_topCentreShown = false;             // a timer or team score is visible this frame
constexpr float kItemBelowTopCentre = 100.0f; // 3x2 middle cell: item window this much lower (quadrant units)

// Positions for the rank, lap and item window (see the constants above); other per-player
// controls (the countdown) keep the proportional placement from PlaceInCell.
void PlaceOuterEdge(uint32_t pane, const std::string& name, const Rect& cell, uint32_t screen) {
    const bool rank = name.rfind("CtrlRaceRankNum", 0) == 0;
    const bool lap = name.rfind("CtrlRaceLap", 0) == 0;
    const bool item = name.rfind("CtrlRaceItemWindow", 0) == 0;
    const bool point = name.rfind("CtrlRacePoint", 0) == 0;
    const bool addPoint = name.rfind("BattleAddPoint", 0) == 0;
    if (!rank && !lap && !item && !point && !addPoint) {
        return;
    }
    const float k = CellScale();
    // 4x2: the cell's outer side. 3x2: the left side in every cell (user playtest Dec 1, 2026: the
    // right column should match the others).
    const bool leftHalf = GridColumns() == 3 || ColumnSide(screen) < 0;
    const float left = cell.x;
    const float right = cell.x + cell.w;
    const float top = cell.top;
    const float bottom = cell.top - cell.h;
    float x = 0.0f;
    float y = 0.0f;
    if (rank && RaceGrid().compact) {
        // Compact grids (8 and 12 screens): the place beside the "1/3" on the bottom line, not stacked on it (user,
        // Dec 9, 2026: the two fought over the corner). The lap keeps the outer corner, the place sits inward of it,
        // as Mario Kart 8 Deluxe's split screens keep position and lap apart.
        x = leftHalf ? left + kPlaceBesideLap * k : right - kPlaceBesideLap * k;
        y = bottom + kPlaceFromBottomCompact * k;
    } else if (rank) {
        const bool twelve = GridRows() == 3;
        x = leftHalf ? left + kRankFromLeft * (twelve ? kRankMarginTwelve : 1.0f) * k
                     : right - kRankFromRight * (twelve ? kRankMarginTwelveRight : 1.0f) * k;
        y = bottom + (twelve ? kRankFromBottomTwelve : kRankFromBottom) * k;
    } else if (lap) {
        x = leftHalf ? left + kLapFromLeft * k : right - kLapFromRight * k;
        y = bottom + kLapFromBottom * k;
    } else if (point || addPoint) {
        const float side = kPointFromSide + (addPoint ? kAddPointIn : 0.0f);
        x = leftHalf ? left + side * k : right - side * k;
        y = bottom + (kPointFromBottom + (addPoint ? kAddPointUp : 0.0f)) * k;
    } else {
        x = leftHalf ? left + kItemFromSide * k : right - kItemFromSide * k;
        y = top - kItemFromTop * k;
        if (g_topCentreShown && GridColumns() == 3 && ColumnSide(screen) == 0) {
            y -= kItemBelowTopCentre * k;
        }
    }
    Pane(pane).TransX().Set(x);
    Pane(pane).TransY().Set(y);
    // PlaceInCell already scaled the pane by the cell scale; enlarge to the element scale.
    const float grow = ElementScale() * HudSizeFactor() / k;
    Pane(pane).ScaleX().Set(Pane(pane).ScaleX().Get() * grow);
    Pane(pane).ScaleY().Set(Pane(pane).ScaleY().Get() * grow);
}

// Race logic steps since the race stage (Raceinfo +0x28: 0 intro, 1 countdown, 2 race, 4 finished)
// reached 2, counted by EightViewRaceTick. "GO!" shows for about 1.5 s (90 steps at 60 Hz logic,
// which the race keeps at both 30 and 60 fps).
uint32_t g_countdownSteps = 0;
constexpr uint32_t kGoSteps = 90;

// A tower row keeps only its left part: position, character face and name (the results row is
// 600 units wide, with the finish time and points on the right). The bar and highlight panes are
// shortened to that part; time and points are hidden. Our own controls, so set every frame.
constexpr float kTowerRowLeft = -305.0f;  // left edge of the row's content (the "position" pane)
// Right end of the trimmed row: past the longest names ("Koopa Troopa", "Donkey Kong"), which the
// centred name pane (x -116.6, 166 wide) lets run to about +48 (user playtest Dec 2, 2026: the bars
// stopped before the text at -20).
constexpr float kTowerRowRight = 60.0f;
constexpr float kTowerLineLeft = -297.9f; // the separator "line" is anchored at its left edge
// The caption title's text box width, in its own units: the caption rows' width (kTowerRowRight -
// kTowerRowLeft at the row scale kc) over the title scale (a row's 34-unit height x 1.4 / the text's 52).
constexpr float kTitleBoxWidth = (60.0f + 305.0f) * 52.0f / (34.0f * 1.4f);
void TrimTowerRow(uint32_t root) {
    const uint32_t row = FindChildPane(root, "ranking_null");
    if (row == 0) {
        return;
    }
    for (const char* name : {"grade", "select_base", "select_gold_01", "select_gold_02", "team_color_c",
                             "hight_light"}) {
        const uint32_t p = FindChildPane(row, name);
        if (p != 0) {
            Pane(p).TransX().Set((kTowerRowLeft + kTowerRowRight) * 0.5f);
            Pane(p).Width().Set(kTowerRowRight - kTowerRowLeft);
        }
    }
    if (const uint32_t line = FindChildPane(row, "line"); line != 0) {
        Pane(line).TransX().Set(kTowerLineLeft);
        Pane(line).Width().Set(kTowerRowRight - kTowerLineLeft);
    }
    for (const char* name : {"time", "get_point", "total_score", "total_point", "handle_text"}) {
        const uint32_t p = FindChildPane(row, name);
        if (p != 0) {
            Pane(p).Flags().ClearBits(Pane::kFlagVisible); // not visible
        }
    }
}

// Draws the HUD page's shared layer with every per-player control in its own cell.
void DrawSharedHud(CpuContext* ctx) {
    const uint32_t pass = ctx->gpr[4];
    // The minimap's "race_null" parks 360 units from its place; from 300 on (most of the way out, the
    // end of a slide included) the map and its icons aren't drawn.
    constexpr float kMapParkedFrom = 300.0f;
    bool mapParked = false;
    // Layout extent from the current orthographic projection (x_ndc = v1 * x + v2).
    const float halfW = g_projectionVector[1] != 0.0f ? 1.0f / g_projectionVector[1] : 416.0f;
    const float halfH = g_projectionVector[3] != 0.0f ? 1.0f / g_projectionVector[3] : 228.0f;
    g_hudHalfW = halfW;
    g_hudHalfH = halfH;
    const auto quadrant = [&](uint32_t q) {
        return Rect{(q & 1u) ? 0.0f : -halfW, (q < 2) ? halfH : 0.0f, halfW, halfH};
    };
    const auto cell = [&](uint32_t s) { return CellInLayer(s, halfW, halfH); };
    // The minimap: shrunk around the screen centre, as in Mario Kart 8 Deluxe's split screens (user
    // playtest Dec 1, 2026: not in the TV cell). Smaller in the 3-column layout.
    const float mapScale = RaceGrid().map;
    const float mapY = RaceGrid().mapY * halfH; // the map's centre above the screen centre (4x3: a cell corner)
    const auto moveMap = [&](uint32_t p) {
        ScaleAboutOrigin(p, mapScale);
        Pane(p).TransY().Set(Pane(p).TransY().Get() + mapY);
    };

    struct Saved {
        uint32_t pane;
        float v[4];
    };
    // The TV tower's rows keep their layout's spacing (row 1 to row 12), shrunk to a share of the TV
    // cell's height and moved so row 1 sits at a point in the cell. As fractions of the cell: X the rows'
    // left edge, Y row 1's top, H rows 1 to 12 (fixed values since Dec 3, 2026; they were tuning switches).
    constexpr float s_towerX = 0.02f;
    constexpr float s_towerY = 0.05f;
    constexpr float s_towerH = 0.64f;
    bool tower = false;
    float towerK = 0.0f, towerX0 = 0.0f, towerY0 = 0.0f, towerAx = 0.0f, towerAy = 0.0f, towerPitch = 0.0f;
    if (TowerRow(0) != 0 && TowerRow(kTowerRows - 1) != 0 && g_tvFirst < g_state.screens) {
        const uint32_t first = UIControl(TowerRow(0)).RootPanePointer().Get();
        const uint32_t last = UIControl(TowerRow(kTowerRows - 1)).RootPanePointer().Get();
        if (first != 0 && last != 0) {
            towerX0 = Pane(first).TransX().Get();
            towerY0 = Pane(first).TransY().Get();
            const float span = std::fabs(towerY0 - Pane(last).TransY().Get());
            const Rect tv = cell(g_tvFirst);
            // Row 1's root is at the row's centre line; a row is span / 11 tall and, trimmed
            // (TrimTowerRow), starts kTowerRowLeft units left of its root.
            const float pitch = span / static_cast<float>(kTowerRows - 1);
            towerPitch = pitch;
            towerK = span > 1.0f ? tv.h * s_towerH / (span + pitch) : 0.3f;
            towerAx = tv.x + tv.w * s_towerX - kTowerRowLeft * towerK;
            towerAy = tv.top - tv.h * s_towerY - pitch * 0.5f * towerK;
            tower = true;
        }
    }

    // Whether the battle timer or team score shows (the 3x2 middle cell's item window then moves down).
    g_topCentreShown = false;
    NewFrameForSolver();
    for (const HudControl& c : g_hudControls) {
        if (c.owner < 0 && IsTopCentreShared(c.name) && UIControl(c.ctrl).Hidden().Get() == 0) {
            g_topCentreShown = true;
        }
    }

    struct SavedTag;
    ScratchVector<Saved, SavedTag> savedScratch;
    std::vector<Saved>& saved = savedScratch.Get();
    saved.reserve(g_hudControls.size());
    // Dual display (doc 91): the shared controls' root panes (minimap, its icons, battle timer, team score), drawn
    // once per display, each time moved to the centre of that display's half.
    const bool perDisplayShared = DualDisplay() && g_state.active;
    struct SharedTag;
    ScratchVector<uint32_t, SharedTag> sharedScratch;
    std::vector<uint32_t>& sharedPanes = sharedScratch.Get();
    for (const HudControl& c : g_hudControls) {
        if (UIControl(c.ctrl).Pass().Get() != pass) {
            continue;
        }
        const uint32_t pane = UIControl(c.ctrl).RootPanePointer().Get();
        if (pane == 0) {
            continue;
        }
        if (c.owner == kTowerOwner) {
            if (!tower) {
                continue;
            }
            const bool caption0 = c.name == "caption0", caption1 = c.name == "caption1", title = c.name == "title";
            if (caption0 || caption1 || title) {
                // The lower third, bottom left of the TV cell: one row (a solo shot) or two (a fight, ahead
                // first) a little larger than the tower's, the title above them in the LIVE text's style.
                // It slides in from the left over 14 steps, holds, and slides out (g_captionSlide).
                const Rect tvc = cell(g_tvFirst);
                const float pitchUnits = 34.0f;      // a result row's height (rows 1-12 span 374 units)
                const float kc = towerK * 1.25f;     // row scale
                const float rowH = pitchUnits * kc;
                const float margin = tvc.h * 0.04f;
                const bool two = TowerCaptionRow(1) != 0 && UIControl(TowerCaptionRow(1)).Hidden().Get() == 0;
                const float bottom = tvc.top - tvc.h;
                const float row1Y = bottom + margin + rowH * 0.5f;         // the lower row
                const float topRowY = two ? row1Y + rowH : row1Y;           // the upper (or only) row
                const float t = static_cast<float>(g_captionSlide);
                float show = 1.0f;
                if (t < 14.0f) {
                    show = t / 14.0f;
                } else if (t > 284.0f) {
                    show = std::max(0.0f, 1.0f - (t - 284.0f) / 14.0f);
                }
                show = 1.0f - (1.0f - show) * (1.0f - show) * (1.0f - show); // ease out
                const float slide = -(1.0f - show) * tvc.w;
                saved.push_back({pane,
                                 {Pane(pane).TransX().Get(), Pane(pane).TransY().Get(),
                                  Pane(pane).ScaleX().Get(), Pane(pane).ScaleY().Get()}});
                if (title) {
                    constexpr float kTextH = 52.0f; // the LIVE layout's text pane ("menu_text", 220 x 52)
                    const float kt = rowH * 1.4f / kTextH;
                    // Centred over the rows, its text box widened to their width: the LIVE layout's 220
                    // units clipped longer titles ("BIGGEST CO...", user test Dec 2, 2026).
                    const float rowsWidth = (kTowerRowRight - kTowerRowLeft) * kc;
                    if (const uint32_t text = FindChildPane(pane, "menu_text"); text != 0) {
                        Pane(text).Width().Set(kTitleBoxWidth); // = rowsWidth / kt
                    }
                    Pane(pane).TransX().Set(tvc.x + margin + rowsWidth * 0.5f + slide);
                    Pane(pane).TransY().Set(topRowY + rowH * 0.5f + kTextH * 0.5f * kt);
                    Pane(pane).ScaleX().Set(kt);
                    Pane(pane).ScaleY().Set(kt);
                } else {
                    Pane(pane).TransX().Set(tvc.x + margin - kTowerRowLeft * kc + slide);
                    Pane(pane).TransY().Set(caption0 ? topRowY : row1Y);
                    Pane(pane).ScaleX().Set(kc);
                    Pane(pane).ScaleY().Set(kc);
                    TrimTowerRow(pane);
                }
                continue;
            }
            if (c.name == "live") {
                // The LIVE graphic (one text pane, "menu_text", 220 x 52 units) sits at the full screen's top
                // left in Live View; here it goes in the TV cell's top-right corner, its height
                // a tenth of the cell's.
                constexpr float s_liveH = 0.10f;
                constexpr float kLiveW = 220.0f, kLiveH = 52.0f;
                const Rect tvc = cell(g_tvFirst);
                const float k = tvc.h * s_liveH / kLiveH;
                const float margin = tvc.h * 0.03f;
                saved.push_back({pane,
                                 {Pane(pane).TransX().Get(), Pane(pane).TransY().Get(),
                                  Pane(pane).ScaleX().Get(), Pane(pane).ScaleY().Get()}});
                Pane(pane).TransX().Set(tvc.x + tvc.w - margin - kLiveW * 0.5f * k);
                Pane(pane).TransY().Set(tvc.top - margin - kLiveH * 0.5f * k);
                Pane(pane).ScaleX().Set(k);
                Pane(pane).ScaleY().Set(k);
                continue;
            }
            saved.push_back({pane,
                             {Pane(pane).TransX().Get(), Pane(pane).TransY().Get(),
                              Pane(pane).ScaleX().Get(), Pane(pane).ScaleY().Get()}});
            // Row i (position i + 1) sits in its slot (TowerSlot: glides between slots as the tower
            // collapses to the leaders and the karts in the shot), with its fade as the pane's alpha.
            uint32_t rowIndex = 0;
            while (rowIndex < kTowerRows && TowerRow(rowIndex) != c.ctrl) {
                ++rowIndex;
            }
            Pane(pane).TransX().Set(towerAx + (Pane(pane).TransX().Get() - towerX0) * towerK);
            Pane(pane).TransY().Set(towerAy - TowerSlot(rowIndex) * towerPitch * towerK);
            Pane(pane).Alpha().Set(static_cast<uint8_t>(std::lround(TowerFade(rowIndex) * 255.0f)));
            Pane(pane).ScaleX().Set(Pane(pane).ScaleX().Get() * towerK);
            Pane(pane).ScaleY().Set(Pane(pane).ScaleY().Get() * towerK);
            TrimTowerRow(pane);
            continue;
        }
        const bool isMap = c.name.rfind("map_", 0) == 0;
        if (c.owner < 0 && IsTopCentreShared(c.name)) {
            saved.push_back({pane,
                             {Pane(pane).TransX().Get(), Pane(pane).TransY().Get(),
                              Pane(pane).ScaleX().Get(), Pane(pane).ScaleY().Get()}});
            const float k = TopCentreScale();
            Pane(pane).TransX().Set(Pane(pane).TransX().Get() * k);
            Pane(pane).TransY().Set(halfH - (halfH - Pane(pane).TransY().Get()) * k);
            Pane(pane).ScaleX().Set(Pane(pane).ScaleX().Get() * k);
            Pane(pane).ScaleY().Set(Pane(pane).ScaleY().Get() * k);
            if (UIControl(c.ctrl).Hidden().Get() == 0) {
                NoteTopCentreForSolver(pane, c.name); // hud_layout.part.h: the solver's obstacle, where it is drawn
            }
            if (perDisplayShared) {
                sharedPanes.push_back(pane);
            }
            continue;
        }
        if (c.owner < 0 && !isMap) {
            continue;
        }
        Saved s{pane,
                {Pane(pane).TransX().Get(), Pane(pane).TransY().Get(),
                 Pane(pane).ScaleX().Get(), Pane(pane).ScaleY().Get()}};
        saved.push_back(s);
        if (isMap) {
            NoteMapForSolver(c.ctrl, s.v[0], s.v[1], s.v[3], mapScale, mapY); // hud_layout.part.h: the solver's obstacle
            moveMap(pane);
            if (perDisplayShared) {
                sharedPanes.push_back(pane);
            }
            // Like the rank and lap, the map slides in by animating its "race_null" child (parked
            // 360 units down before the countdown). Shrunk with the map, that parked spot was
            // partly on screen, so its offset keeps the 4-player size.
            const uint32_t slide = FindChildPane(pane, "race_null");
            if (slide != 0) {
                saved.push_back({slide,
                                 {Pane(slide).TransX().Get(), Pane(slide).TransY().Get(),
                                  Pane(slide).ScaleX().Get(),
                                  Pane(slide).ScaleY().Get()}});
                // A little further than the 4-player distance: at the 3x2 size the parked map's top
                // still peeked out at the bottom before the start (user playtest Dec 1, 2026). The
                // slide ends at 0, so only the parked spot and the slide-in path move.
                constexpr float kMapParkExtra = 1.3f;
                const float slideY = Pane(slide).TransY().Get();
                Pane(slide).TransY().Set(slideY * kMapParkExtra / mapScale);
                // Parked (before the start, and slid out for the pause menu): not drawn at all. How
                // far a parked map must go depends on how tall the map is (battle arenas' maps
                // still showed at the bottom on pause and at the start, user playtest Dec 3,
                // 2026), and a parked map is never meant to be seen, so no distance is needed.
                if (std::fabs(slideY) >= kMapParkedFrom) {
                    mapParked = true;
                }
            }
            const mkw::ui::ControlGroup group = UIControl(c.ctrl).Children();
            const uint32_t data = group.Data().Get();
            const uint32_t count = group.Count().Get();
            for (uint32_t i = 0; data != 0 && i < count && i < 64; ++i) {
                const uint32_t child = Memory::Read32(data + i * 4); // UIControl*[i]
                const uint32_t childPane = child != 0 ? UIControl(child).RootPanePointer().Get() : 0;
                if (childPane == 0) {
                    continue;
                }
                saved.push_back({childPane,
                                 {Pane(childPane).TransX().Get(),
                                  Pane(childPane).TransY().Get(),
                                  Pane(childPane).ScaleX().Get(),
                                  Pane(childPane).ScaleY().Get()}});
                // The icons are controls of their own placed in the same layer units as the map, so
                // they are scaled and moved with it. One parked below the screen before the start
                // stays where it is: scaled toward the centre, it peeked out at the bottom (user
                // playtest Dec 1, 2026).
                const float parkedY = Pane(childPane).TransY().Get();
                moveMap(childPane);
                if (parkedY < -halfH) {
                    // Twice as far: at its own distance the icon's highlight cone still showed.
                    Pane(childPane).TransY().Set(parkedY * 2.0f);
                }
                if (perDisplayShared) {
                    sharedPanes.push_back(childPane);
                }
            }
        } else {
            const uint32_t owner = static_cast<uint32_t>(c.owner);
            const Rect q = quadrant(QuadrantOf(owner));
            const Rect cl = cell(owner);
            const float fromX = Pane(pane).TransX().Get(), fromY = Pane(pane).TransY().Get();
            PlaceInCell(pane, q, cl, CellScale());
            CentreCountInCell(pane, c.name, q, cl, fromX, fromY, CellScale());
            PlaceOuterEdge(pane, c.name, cl, owner);
            // (MKW_EIGHT_VIEW_HUDLOG: the countdown / FINISH control's placement, once per slot at the countdown and
            // once after the finish, with its panes.)
            static uint32_t s_countLogged = 0, s_finishLogged = 0;
            const mkw::Raceinfo raceinfo = mkw::Raceinfo::Get();
            const bool finished = raceinfo.Valid() && raceinfo.RaceStage().Get() >= 4;
            uint32_t& logged = finished ? s_finishLogged : s_countLogged;
            if (c.name.rfind("count", 0) == 0 && owner < 32 && (logged & (1u << owner)) == 0 &&
                EnvSwitches::Get("MKW_EIGHT_VIEW_HUDLOG") != nullptr) {
                logged |= 1u << owner;
                DumpPaneTree(pane, 1);
                RT_LOGF("eight-view", "hud: %s slot %u: quadrant x %.1f top %.1f w %.1f h %.1f, from %.1f %.1f -> %.1f %.1f "
                        "(cell x %.1f top %.1f w %.1f h %.1f)%c", c.name.c_str(), owner, q.x, q.top, q.w, q.h, fromX, fromY,
                        Pane(pane).TransX().Get(), Pane(pane).TransY().Get(), cl.x, cl.top, cl.w, cl.h, 10);
            }
            // Compact grids (8 and 12 screens, doc 71 option C): the lap counter shows "1/3" without the word
            // LAP (race_null's "lap_text", the widest thing in the cell), the digits a little smaller so the place
            // stays the biggest thing in the cell (user, Dec 9, 2026: 1.3x felt too large next to the place), and
            // on the left-hand side moved out into the word's place so they keep to the cell's outer edge.
            if (RaceGrid().compact && c.name.rfind("CtrlRaceLap", 0) == 0) {
                const uint32_t group = FindChildPane(pane, "race_null");
                const uint32_t word = group != 0 ? FindChildPane(group, "lap_text") : 0;
                if (word != 0) {
                    saved.push_back({word,
                                     {Pane(word).TransX().Get(), Pane(word).TransY().Get(), Pane(word).ScaleX().Get(),
                                      Pane(word).ScaleY().Get()}});
                    Pane(word).ScaleX().Set(0.0f);
                    Pane(word).ScaleY().Set(0.0f);
                    constexpr float kLapDigitsGrow = 0.85f;
                    const float k = Pane(pane).ScaleX().Get();
                    const bool leftSide = GridColumns() == 3 || ColumnSide(owner) < 0;
                    // The word's left edge and the digits' (the group's other children), in the group's units.
                    const auto left = [](uint32_t p) {
                        return Pane(p).TransX().Get() - 0.5f * Pane(p).Width().Get() * Pane(p).ScaleX().Get();
                    };
                    float digitsLeft = 1e9f;
                    const uint32_t count = Pane(group).ChildCount().Get();
                    const uint32_t head = Pane(group).ChildListHead();
                    uint32_t node = Memory::Read32(head);
                    for (uint32_t i = 0; i < count && i < 16 && node != head && node >= 0x80000000u; ++i) {
                        const uint32_t child = node - Pane::kLinkOffset;
                        if (child != word) {
                            digitsLeft = std::min(digitsLeft, left(child));
                        }
                        node = Memory::Read32(node);
                    }
                    const float wordLeft = left(word);
                    // 60% of the gap: the current lap's digit is drawn left of the slash, past the panes measured
                    // here (the full gap put it over the cell's edge, Dec 9, 2026 captures).
                    constexpr float kLapSlideShare = 0.7f;
                    if (leftSide && digitsLeft < 1e8f && wordLeft < digitsLeft) {
                        Pane(pane).TransX().Set(Pane(pane).TransX().Get() - kLapSlideShare * (digitsLeft - wordLeft) * k);
                    }
                    // Further into the cell's outer bottom corner (user, Dec 9, 2026), in 4-player quadrant units:
                    // down, and out on the right-hand side (the left-hand slide above already reaches the edge).
                    constexpr float kLapCornerDown = -10.0f; // negative: up; 14 down touched the black border (user, Dec 9)
                    constexpr float kLapCornerOut = 12.0f;
                    const float cellK = CellScale();
                    Pane(pane).TransY().Set(Pane(pane).TransY().Get() - kLapCornerDown * cellK);
                    if (!leftSide) {
                        Pane(pane).TransX().Set(Pane(pane).TransX().Get() + kLapCornerOut * cellK);
                    }
                    Pane(pane).ScaleX().Set(k * kLapDigitsGrow);
                    Pane(pane).ScaleY().Set(Pane(pane).ScaleY().Get() * kLapDigitsGrow);
                }
            }
            // The place, lap and item window of a compact grid (8-12 screens) are placed by their measured boxes instead
            // (hud_layout.part.h, doc 73; MKW_EIGHT_VIEW_HUD_SOLVER=0 keeps the placement above).
            ApplyHudSolver(pane, c, owner, cl, s.v[2]);
            // The rank, lap and item window slide in and out by animating their "race_null"
            // child (parked 360 units up before the countdown, and for an empty item window).
            // That offset is in the control's own units, so shrinking and moving the control made
            // the parked spot land inside the cell (a small "LAP" at its top during the intro).
            // The vertical offset is scaled so the parked spot clears the cell's top edge by the
            // same margin as it clears the quadrant's in the 4-player layout (the slide in between
            // stays linear); sideways offsets are halved like the cell width.
            constexpr float kParkedSlide = 360.0f;
            const uint32_t slide = FindChildPane(pane, "race_null");
            const float scaleBefore = s.v[2];
            const float scaleAfter = Pane(pane).ScaleX().Get();
            if (slide != 0 && scaleAfter > 0.0f && scaleBefore > 0.0f) {
                saved.push_back({slide,
                                 {Pane(slide).TransX().Get(), Pane(slide).TransY().Get(),
                                  Pane(slide).ScaleX().Get(),
                                  Pane(slide).ScaleY().Get()}});
                const float margin = s.v[1] + kParkedSlide * scaleBefore - q.top; // above the quadrant
                const float yAfter = Pane(pane).TransY().Get();
                const float fy = std::max(0.0f, (cl.top + margin - yAfter) / (kParkedSlide * scaleAfter));
                const float fx = scaleBefore / scaleAfter * CellScale();
                Pane(slide).TransX().Set(Pane(slide).TransX().Get() * fx);
                Pane(slide).TransY().Set(Pane(slide).TransY().Get() * fy);
            }
        }
        if (g_hudLogNow) {
            RT_LOGF("eight-view", "  place %-26s owner %2d hidden %u (%.1f %.1f s %.2f) -> (%.1f %.1f s %.2f) children %u\n",
                    c.name.c_str(), c.owner, UIControl(c.ctrl).Hidden().Get(), s.v[0], s.v[1], s.v[2],
                    Pane(pane).TransX().Get(), Pane(pane).TransY().Get(),
                    Pane(pane).ScaleX().Get(),
                    Memory::Read32(UIControl(c.ctrl).Children().Address() + 0x4)); // group +4, logged as "children"
        }
    }
    // Draw the page once per cell, clipped to that cell with only its controls visible, so
    // nothing a control animates outside its own area (the item window parks itself 360 units
    // up when empty, further than a half-height cell) shows up in a neighbour; then once more,
    // unclipped, for the shared controls (minimap).
    const uint32_t page = ctx->gpr[3];
    const float vx = g_viewportState[0];
    const float vy = g_viewportState[1];
    const float vw = g_viewportState[2];
    const float vh = g_viewportState[3];
    g_efbFrame = {vx, vy, vw, vh};
    const int32_t sl = g_scissorLeft, st = g_scissorTop, sw = g_scissorWidth, sh = g_scissorHeight;
    struct HiddenTag;
    ScratchVector<uint8_t, HiddenTag> hiddenScratch;
    std::vector<uint8_t>& hidden = hiddenScratch.Get();
    hidden.resize(g_hudControls.size());
    for (size_t i = 0; i < g_hudControls.size(); ++i) {
        hidden[i] = UIControl(g_hudControls[i].ctrl).Hidden().Get();
    }
    // The controls' Hidden flags, the moved panes and the scissor go back when this scope ends, also if a
    // draw throws: a control left hidden or a pane left moved would stay that way for the rest of the race
    // (audit A5).
    struct RestoreAfterDraw {
        const std::vector<uint8_t>& hidden;
        const std::vector<Saved>& saved;
        int32_t sl, st, sw, sh;
        ~RestoreAfterDraw() {
            try {
                GX__SetScissor_80173430(static_cast<uint32_t>(sl), static_cast<uint32_t>(st),
                                        static_cast<uint32_t>(sw), static_cast<uint32_t>(sh));
                for (size_t i = 0; i < g_hudControls.size() && i < hidden.size(); ++i) {
                    UIControl(g_hudControls[i].ctrl).Hidden().Set(hidden[i]);
                }
                for (const Saved& s : saved) {
                    Pane(s.pane).TransX().Set(s.v[0]);
                    Pane(s.pane).TransY().Set(s.v[1]);
                    Pane(s.pane).ScaleX().Set(s.v[2]);
                    Pane(s.pane).ScaleY().Set(s.v[3]);
                }
            } catch (...) {
            }
        }
    } restore{hidden, saved, sl, st, sw, sh};
    const auto drawWith = [&](int32_t owner) {
        for (size_t i = 0; i < g_hudControls.size(); ++i) {
            const bool mine = g_hudControls[i].owner == owner;
            const bool parkedMap = mapParked && g_hudControls[i].name.rfind("map_", 0) == 0;
            UIControl(g_hudControls[i].ctrl).Hidden().Set(mine && !parkedMap ? hidden[i] : 1);
        }
        ctx->gpr[3] = page;
        ctx->gpr[4] = pass;
        MKW_GUEST_NEXT(8060235C)(ctx);
    };
    // The countdown (count_*) is only started for the human slots, and it is the same for every
    // racer, so a spectator cell shows the countdown of the human slot whose layout it borrows.
    // Only until "GO!" has gone: the same control later shows that human's FINISH, which the
    // spectator cell below showed too. Raceinfo +0x28: race stage (0 intro, 1 countdown, 2 race,
    // 4 finished); "GO!" shows for about a second after the race stage starts.
    // Counted in race logic steps (EightViewRaceTick), so it lasts the same at 30 and 60 fps.
    const bool countdownRunning = g_countdownSteps < kGoSteps;
    const auto drawBorrowedCountdown = [&](uint32_t screen) {
        const int32_t from = static_cast<int32_t>(QuadrantOf(screen));
        bool any = false;
        for (size_t i = 0; i < g_hudControls.size(); ++i) {
            const HudControl& c = g_hudControls[i];
            const bool borrow = c.owner == from && c.name.rfind("count", 0) == 0 &&
                                UIControl(c.ctrl).Pass().Get() == pass;
            UIControl(c.ctrl).Hidden().Set(borrow ? hidden[i] : 1);
            if (!borrow) {
                continue;
            }
            const uint32_t pane = UIControl(c.ctrl).RootPanePointer().Get();
            for (const Saved& sv : saved) {
                if (sv.pane != pane) {
                    continue;
                }
                Pane(pane).TransX().Set(sv.v[0]);
                Pane(pane).TransY().Set(sv.v[1]);
                Pane(pane).ScaleX().Set(sv.v[2]);
                Pane(pane).ScaleY().Set(sv.v[3]);
                PlaceInCell(pane, quadrant(static_cast<uint32_t>(from)), cell(screen), CellScale());
                CentreCountInCell(pane, c.name, quadrant(static_cast<uint32_t>(from)), cell(screen), sv.v[0], sv.v[1], CellScale());
                PlaceOuterEdge(pane, c.name, cell(screen), screen);
                any = true;
            }
        }
        if (any) {
            ctx->gpr[3] = page;
            ctx->gpr[4] = pass;
            MKW_GUEST_NEXT(8060235C)(ctx);
        }
    };
    for (uint32_t screen = 0; screen < g_state.screens; ++screen) {
        if (IsTvScreen(screen)) {
            continue; // no HUD of its own
        }
        ScissorToCell(screen, vx, vy, vw, vh);
        drawWith(static_cast<int32_t>(screen));
        if (screen >= g_state.nativeScreens && countdownRunning) {
            drawBorrowedCountdown(screen);
        }
    }
    // The TV cell has no HUD of its own; it gets the tower's rows, clipped to the cell.
    if (tower) {
        ScissorToCell(g_tvFirst, vx, vy, vw, vh);
        drawWith(kTowerOwner);
    }
    GX__SetScissor_80173430(static_cast<uint32_t>(sl), static_cast<uint32_t>(st), static_cast<uint32_t>(sw),
                            static_cast<uint32_t>(sh));
    if (!perDisplayShared) {
        drawWith(-1);
        return;
    }
    // Dual display (doc 91, user's pick Dec 12, 2026: one map per display): the shared controls twice, each time
    // centred in one half (+-halfW / 2 from the canvas centre, where a single screen centres them) and clipped to
    // that half. The moved panes go back with `restore`.
    struct SharedXTag;
    ScratchVector<float, SharedXTag> sharedXScratch;
    std::vector<float>& sharedX = sharedXScratch.Get();
    for (const uint32_t p : sharedPanes) {
        sharedX.push_back(Pane(p).TransX().Get());
    }
    for (const int side : {-1, 1}) {
        for (size_t i = 0; i < sharedPanes.size(); ++i) {
            Pane(sharedPanes[i]).TransX().Set(sharedX[i] + static_cast<float>(side) * halfW * 0.5f);
        }
        const float x0 = side < 0 ? vx : vx + vw * 0.5f;
        GX__SetScissor_80173430(static_cast<uint32_t>(x0 + 0.5f), static_cast<uint32_t>(vy + 0.5f),
                                static_cast<uint32_t>(vw * 0.5f + 0.5f), static_cast<uint32_t>(vh + 0.5f));
        drawWith(-1);
    }
}

bool g_drawingSharedHud = false; // inside RendererRaceUIOrtho::Draw with the 8-view HUD active

// MKW_EIGHT_VIEW_HUDLOG=1: once the race has run a while, log every HUD control (developer aid).
void DumpPaneTree(uint32_t pane, int depth) {
    if (pane < 0x80000000u || depth > 5) {
        return;
    }
    const Pane p(pane);
    const std::string name = ReadGuestString(p.NameAddress(), Pane::kNameLength);
    RT_LOGF("eight-view", "    %*s%-16s vis %u alpha %3u pos %.1f %.1f scale %.2f %.2f size %.0f %.0f\n", depth * 2, "",
            name.c_str(), p.Flags().Get() & Pane::kFlagVisible, p.Alpha().Get(), p.TransX().Get(), p.TransY().Get(),
            p.ScaleX().Get(), p.ScaleY().Get(), p.Width().Get(), p.Height().Get());
    const uint32_t count = p.ChildCount().Get();
    const uint32_t head = p.ChildListHead();
    uint32_t node = Memory::Read32(head); // ut::LinkList node: +0 next
    for (uint32_t i = 0; i < count && i < 32 && node != head && node >= 0x80000000u; ++i) {
        DumpPaneTree(node - Pane::kLinkOffset, depth + 1);
        node = Memory::Read32(node);
    }
}

void DumpHudControls() {
    static const bool enabled = [] {
        const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_HUDLOG");
        return v != nullptr && std::strcmp(v, "0") != 0;
    }();
    static uint32_t frames = 0;
    ++frames;
    if (enabled && (frames == 700 || frames == 1000 || frames == 1300)) {
        for (const HudControl& c : g_hudControls) {
            if ((c.name.rfind("CtrlRaceItemWindow", 0) == 0 || c.name.rfind("CtrlRaceLap", 0) == 0 ||
                 c.name.rfind("CtrlRaceRankNum", 0) == 0) &&
                (c.owner == 0 || c.owner == 1 || c.owner == 5)) {
                RT_LOGF("eight-view", "  item window owner %d (frame %u):\n", c.owner, frames);
                DumpPaneTree(UIControl(c.ctrl).RootPanePointer().Get(), 0);
            }
            if (c.name.rfind("map_", 0) == 0) {
                RT_LOGF("eight-view", "  minimap (frame %u):%c", frames, 10);
                DumpPaneTree(UIControl(c.ctrl).RootPanePointer().Get(), 0);
            }
        }
    }
    // MKW_EIGHT_VIEW_HUDLOG=1 logs HUD frame 600; a larger number logs that HUD frame instead.
    static const uint32_t logFrame = [] {
        const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_HUDLOG");
        const long n = v != nullptr ? std::strtol(v, nullptr, 10) : 0;
        return n > 1 ? static_cast<uint32_t>(n) : 600u;
    }();
    if (!enabled || frames != logFrame) {
        return;
    }
    g_hudLogNow = true;
    RT_LOGF("eight-view", "hud projection extent %.1f x %.1f\n",
            g_projectionVector[1] != 0.0f ? 1.0f / g_projectionVector[1] : 0.0f,
            g_projectionVector[3] != 0.0f ? 1.0f / g_projectionVector[3] : 0.0f);
    for (size_t i = 0; i < g_hudControls.size(); ++i) {
        const HudControl& c = g_hudControls[i];
        const uint32_t pane = UIControl(c.ctrl).RootPanePointer().Get();
        RT_LOGF("eight-view", "  ctrl %2zu %-26s owner %2d pass %u hidden %u pos %.1f %.1f scale %.3f %.3f\n", i,
                c.name.c_str(), c.owner, UIControl(c.ctrl).Pass().Get(), UIControl(c.ctrl).Hidden().Get(),
                pane ? Pane(pane).TransX().Get() : 0.0f,
                pane ? Pane(pane).TransY().Get() : 0.0f,
                pane ? Pane(pane).ScaleX().Get() : 0.0f,
                pane ? Pane(pane).ScaleY().Get() : 0.0f);
    }
}
} // namespace

void ResetDivider();

void ClearHudControls() {
    g_hudControls.clear();
    g_hudPage = 0;
    ResetDivider();
}
