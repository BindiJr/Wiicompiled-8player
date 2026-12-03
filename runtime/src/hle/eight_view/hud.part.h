// Part of eight_view_mode.cpp: race HUD in the grid.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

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
constexpr uint32_t kCtrlPass = 0x84;     // u32, UIControl draw pass (the Section layer it draws in)
constexpr uint32_t kCtrlRootPane = 0xBC; // nw4r::lyt::Pane*, LayoutUIControl
constexpr uint32_t kPaneTrans = 0x2C;    // vec3
constexpr uint32_t kPaneScale = 0x44;    // vec2
// The minimap is shrunk around the screen centre so it stays off the karts in the middle cells.
// The racer icons on it are child controls (CtrlRace2DMapCharacter) in the map control's own
// group with panes of their own, so they are scaled the same way.
constexpr float kMapScale = 0.55f;
constexpr uint32_t kCtrlChildren = 0x68; // UIControl: ControlGroup of child controls
// Cell layout after Mario Kart 8 Deluxe's 8-player HUD, in 4-player quadrant units before the
// cell scale: the item window at the top and the place at the bottom with the lap counter under
// it, all on the cell's outer side (left for the left half of the screen, right for the right
// half), away from the minimap in the middle. Rank, lap and item are drawn a little larger than
// half size so they stay readable. Margins come from the 4-player layout (rank 86 units from a
// left quadrant's edge and 61 from a right one's, lap 91/66, item window 66).
constexpr float kElementScale = 0.62f; // size of rank, lap and item relative to the 4-player HUD
constexpr float kRankFromLeft = 86.0f;
constexpr float kRankFromRight = 61.0f;
constexpr float kLapFromLeft = 91.0f;
constexpr float kLapFromRight = 66.0f;
constexpr float kItemFromSide = 70.0f;
constexpr float kRankFromBottom = 105.0f;
constexpr float kLapFromBottom = 32.0f;
constexpr float kItemFromTop = 70.0f;
// Battle (no rank or lap): the balloon / coin count (CtrlRacePoint) takes the place's corner, 88
// units from the side as in the 4-player layout (x -350 in a 438-wide quadrant); its "+1 / -1"
// pop-up (BattleAddPoint) sits 142 units further in and 45 up, also as in the 4-player layout.
constexpr float kPointFromSide = 88.0f;
constexpr float kPointFromBottom = 60.0f;
constexpr float kAddPointIn = 142.0f;
constexpr float kAddPointUp = 45.0f;
// Size of rank, lap and item: kElementScale in 4x2, larger in 3x2's wider cells.
constexpr float kElementScaleSix = 0.72f;
float ElementScale() { return GridColumns() == 3 ? kElementScaleSix : kElementScale; }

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
uint32_t TowerReplayScreen();          // below: the control that shows replays, 0 if none
// The tower's motion (LayoutTower): each row's slot (0 = top, fractional while gliding) and opacity.
std::array<float, kTowerRows> g_towerSlot{};
std::array<float, kTowerRows> g_towerFade{};
float TowerSlot(uint32_t i) { return i < kTowerRows ? g_towerSlot[i] : 0.0f; }
float TowerFade(uint32_t i) { return i < kTowerRows ? g_towerFade[i] : 1.0f; }

bool g_hudBuild = false;
uint32_t g_hudBuildLocals = 0;
int32_t g_hudBuildSlot = -1; // slot of the per-player control group being built
uint32_t g_hudPage = 0;      // Pages::RaceHUD instance the controls belong to
std::vector<HudControl> g_hudControls;

bool HudForSpectators() { return g_state.active && g_state.screens > 4 && g_state.spectatedCount > 0; }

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
    const uint8_t saved = Memory::Read8(scenario + kLocalCount);
    Memory::Write8(scenario + kLocalCount, static_cast<uint8_t>(HudSlots()));
    if (build) {
        g_hudControls.clear();
        g_hudBuild = true;
        g_hudBuildLocals = saved;
        g_hudBuildSlot = -1;
    }
    fn();
    g_hudBuild = false;
    Memory::Write8(scenario + kLocalCount, saved);
    if (build) {
        RT_LOGF("eight-view", "race HUD built for %u slots (%zu controls)\n",
                HudSlots(), g_hudControls.size());
    }
}

bool g_hudLogNow = false; // MKW_EIGHT_VIEW_HUDLOG: log this frame's placements

struct Rect {
    float x, top, w, h; // layout units, y up: the rect spans [x, x + w] x [top - h, top]
};

// Moves one control from its quadrant into a cell, uniformly scaled by k.
void PlaceInCell(uint32_t pane, const Rect& quad, const Rect& cell, float k) {
    const float x = Memory::ReadFloat32(pane + kPaneTrans);
    const float y = Memory::ReadFloat32(pane + kPaneTrans + 4);
    const float fromTop = quad.top - y;
    float ny;
    if (std::fabs(fromTop - quad.h / 2.0f) < 1.0f) {
        ny = (cell.top - cell.h / 2.0f) + (y - (quad.top - quad.h / 2.0f)) * k; // centred (countdown)
    } else if (fromTop < quad.h / 2.0f) {
        ny = cell.top - fromTop * k; // designed against the top edge (item window)
    } else {
        ny = (cell.top - cell.h) + (y - (quad.top - quad.h)) * k; // bottom edge (rank, lap)
    }
    Memory::WriteFloat32(pane + kPaneTrans, cell.x + (x - quad.x) * k);
    Memory::WriteFloat32(pane + kPaneTrans + 4, ny);
    Memory::WriteFloat32(pane + kPaneScale, Memory::ReadFloat32(pane + kPaneScale) * k);
    Memory::WriteFloat32(pane + kPaneScale + 4, Memory::ReadFloat32(pane + kPaneScale + 4) * k);
}

void ScaleAboutOrigin(uint32_t pane, float k) {
    for (uint32_t off : {kPaneTrans, kPaneTrans + 4u, kPaneScale, kPaneScale + 4u}) {
        Memory::WriteFloat32(pane + off, Memory::ReadFloat32(pane + off) * k);
    }
}

// A direct child of a pane by name (nw4r::lyt::Pane: child list at +0x10 count / +0x14 sentinel,
// a child's node at pane+4, name at +0xBC); 0 if none.
uint32_t FindChildPane(uint32_t pane, const char* name) {
    const uint32_t count = Memory::Read32(pane + 0x10);
    const uint32_t head = pane + 0x14;
    uint32_t node = Memory::Read32(head);
    for (uint32_t i = 0; i < count && i < 64 && node != head && node >= 0x80000000u; ++i) {
        const uint32_t child = node - 4;
        bool match = true;
        for (uint32_t k = 0;; ++k) {
            const char want = name[k];
            if (static_cast<char>(Memory::Read8(child + 0xBC + k)) != want) {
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
float TopCentreScale() { return GridColumns() == 3 ? 0.6f : 0.55f; }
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
    if (rank) {
        x = leftHalf ? left + kRankFromLeft * k : right - kRankFromRight * k;
        y = bottom + kRankFromBottom * k;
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
    Memory::WriteFloat32(pane + kPaneTrans, x);
    Memory::WriteFloat32(pane + kPaneTrans + 4, y);
    // PlaceInCell already scaled the pane by the cell scale; enlarge to the element scale.
    const float grow = ElementScale() / k;
    Memory::WriteFloat32(pane + kPaneScale, Memory::ReadFloat32(pane + kPaneScale) * grow);
    Memory::WriteFloat32(pane + kPaneScale + 4, Memory::ReadFloat32(pane + kPaneScale + 4) * grow);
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
            Memory::WriteFloat32(p + kPaneTrans, (kTowerRowLeft + kTowerRowRight) * 0.5f);
            Memory::WriteFloat32(p + 0x4C, kTowerRowRight - kTowerRowLeft);
        }
    }
    if (const uint32_t line = FindChildPane(row, "line"); line != 0) {
        Memory::WriteFloat32(line + kPaneTrans, kTowerLineLeft);
        Memory::WriteFloat32(line + 0x4C, kTowerRowRight - kTowerLineLeft);
    }
    for (const char* name : {"time", "get_point", "total_score", "total_point", "handle_text"}) {
        const uint32_t p = FindChildPane(row, name);
        if (p != 0) {
            Memory::Write8(p + 0xBB, Memory::Read8(p + 0xBB) & ~0x01u); // not visible
        }
    }
}

// Draws the HUD page's shared layer with every per-player control in its own cell.
void DrawSharedHud(CpuContext* ctx) {
    const uint32_t pass = ctx->gpr[4];
    // Layout extent from the current orthographic projection (x_ndc = v1 * x + v2).
    const float halfW = g_projectionVector[1] != 0.0f ? 1.0f / g_projectionVector[1] : 416.0f;
    const float halfH = g_projectionVector[3] != 0.0f ? 1.0f / g_projectionVector[3] : 228.0f;
    const auto quadrant = [&](uint32_t q) {
        return Rect{(q & 1u) ? 0.0f : -halfW, (q < 2) ? halfH : 0.0f, halfW, halfH};
    };
    const float cellW = 2.0f * halfW / static_cast<float>(GridColumns());
    const auto cell = [&](uint32_t s) {
        return Rect{-halfW + static_cast<float>(GridColumn(s)) * cellW, GridRow(s) == 0 ? halfH : 0.0f, cellW, halfH};
    };
    // The minimap: shrunk around the screen centre, as in Mario Kart 8 Deluxe's split screens (user
    // playtest Dec 1, 2026: not in the TV cell). Smaller in the 3-column layout.
    const float mapScale = GridColumns() == 3 ? 0.5f : kMapScale;
    const auto moveMap = [&](uint32_t p) {
        ScaleAboutOrigin(p, mapScale);
    };

    struct Saved {
        uint32_t pane;
        float v[4];
    };
    // The TV tower's rows keep their layout's spacing (row 1 to row 12), shrunk to a share of the TV
    // cell's height and moved so row 1 sits at a point in the cell. Fractions of the cell, overridable
    // for tuning: MKW_EIGHT_VIEW_TV_TOWER_X / _Y (row 1's root pane) and _H (row 1 to 12).
    const auto towerSetting = [](const char* name, float fallback) {
        const char* v = std::getenv(name);
        return v != nullptr && *v != 0 ? static_cast<float>(std::atof(v)) : fallback;
    };
    // X: the rows' left edge; Y: row 1's top; H: rows 1 to 12, all as fractions of the cell.
    static const float s_towerX = towerSetting("MKW_EIGHT_VIEW_TV_TOWER_X", 0.02f);
    static const float s_towerY = towerSetting("MKW_EIGHT_VIEW_TV_TOWER_Y", 0.05f);
    static const float s_towerH = towerSetting("MKW_EIGHT_VIEW_TV_TOWER_H", 0.64f);
    bool tower = false;
    float towerK = 0.0f, towerX0 = 0.0f, towerY0 = 0.0f, towerAx = 0.0f, towerAy = 0.0f, towerPitch = 0.0f;
    if (TowerRow(0) != 0 && TowerRow(kTowerRows - 1) != 0 && g_tvFirst < g_state.screens) {
        const uint32_t first = Memory::Read32(TowerRow(0) + kCtrlRootPane);
        const uint32_t last = Memory::Read32(TowerRow(kTowerRows - 1) + kCtrlRootPane);
        if (first != 0 && last != 0) {
            towerX0 = Memory::ReadFloat32(first + kPaneTrans);
            towerY0 = Memory::ReadFloat32(first + kPaneTrans + 4);
            const float span = std::fabs(towerY0 - Memory::ReadFloat32(last + kPaneTrans + 4));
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
    for (const HudControl& c : g_hudControls) {
        if (c.owner < 0 && IsTopCentreShared(c.name) && Memory::Read8(c.ctrl + 0x80) == 0) {
            g_topCentreShown = true;
        }
    }

    std::vector<Saved> saved;
    saved.reserve(g_hudControls.size());
    for (const HudControl& c : g_hudControls) {
        if (Memory::Read32(c.ctrl + kCtrlPass) != pass) {
            continue;
        }
        const uint32_t pane = Memory::Read32(c.ctrl + kCtrlRootPane);
        if (pane == 0) {
            continue;
        }
        if (c.owner == kTowerOwner) {
            if (!tower) {
                continue;
            }
            if (c.name == "replayscreen") {
                const Rect tvc = cell(g_tvFirst);
                saved.push_back({pane,
                                 {Memory::ReadFloat32(pane + kPaneTrans), Memory::ReadFloat32(pane + kPaneTrans + 4),
                                  Memory::ReadFloat32(pane + kPaneScale), Memory::ReadFloat32(pane + kPaneScale + 4)}});
                Memory::WriteFloat32(pane + kPaneTrans, tvc.x + tvc.w * 0.5f);
                Memory::WriteFloat32(pane + kPaneTrans + 4, tvc.top - tvc.h * 0.5f);
                Memory::WriteFloat32(pane + kPaneScale, 1.0f);
                Memory::WriteFloat32(pane + kPaneScale + 4, 1.0f);
                if (const uint32_t row = FindChildPane(pane, "ranking_null"); row != 0) {
                    Memory::WriteFloat32(row + kPaneTrans, 0.0f);
                    Memory::WriteFloat32(row + kPaneTrans + 4, 0.0f);
                    // Only the picture: every other pane of the row is hidden.
                    const uint32_t head = row + 0x14;
                    uint32_t node = Memory::Read32(head);
                    for (uint32_t i = 0; i < Memory::Read32(row + 0x10) && i < 40 && node != head && IsGuestPointer(node); ++i) {
                        const uint32_t child = node - 4;
                        const bool keep = ReadGuestString(child + 0xBC, 16) == "chara_icon_null";
                        Memory::Write8(child + 0xBB, keep ? (Memory::Read8(child + 0xBB) | 1u) : (Memory::Read8(child + 0xBB) & ~1u));
                        node = Memory::Read32(node);
                    }
                    if (const uint32_t iconNull = FindChildPane(row, "chara_icon_null"); iconNull != 0) {
                        Memory::WriteFloat32(iconNull + kPaneTrans, 0.0f);
                        Memory::WriteFloat32(iconNull + kPaneTrans + 4, 0.0f);
                        Memory::WriteFloat32(iconNull + kPaneScale, 1.0f);
                        Memory::WriteFloat32(iconNull + kPaneScale + 4, 1.0f);
                        if (const uint32_t shadow = FindChildPane(iconNull, "chara_icon_sha"); shadow != 0) {
                            Memory::Write8(shadow + 0xBB, Memory::Read8(shadow + 0xBB) & ~1u);
                        }
                        if (const uint32_t icon = FindChildPane(iconNull, "chara_icon"); icon != 0) {
                            Memory::WriteFloat32(icon + kPaneTrans, 0.0f);
                            Memory::WriteFloat32(icon + kPaneTrans + 4, 0.0f);
                            Memory::WriteFloat32(icon + kPaneScale, 1.0f);
                            Memory::WriteFloat32(icon + kPaneScale + 4, 1.0f);
                            Memory::WriteFloat32(icon + 0x4C, tvc.w);
                            Memory::WriteFloat32(icon + 0x50, tvc.h);
                            Memory::Write8(icon + 0xB8, 255);
                        }
                    }
                }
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
                const bool two = TowerCaptionRow(1) != 0 && Memory::Read8(TowerCaptionRow(1) + 0x80) == 0;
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
                                 {Memory::ReadFloat32(pane + kPaneTrans), Memory::ReadFloat32(pane + kPaneTrans + 4),
                                  Memory::ReadFloat32(pane + kPaneScale), Memory::ReadFloat32(pane + kPaneScale + 4)}});
                if (title) {
                    constexpr float kTextH = 52.0f; // the LIVE layout's text pane ("menu_text", 220 x 52)
                    const float kt = rowH * 1.4f / kTextH;
                    // Centred over the rows, its text box widened to their width: the LIVE layout's 220
                    // units clipped longer titles ("BIGGEST CO...", user test Dec 2, 2026).
                    const float rowsWidth = (kTowerRowRight - kTowerRowLeft) * kc;
                    if (const uint32_t text = FindChildPane(pane, "menu_text"); text != 0) {
                        Memory::WriteFloat32(text + 0x4C, kTitleBoxWidth); // = rowsWidth / kt
                    }
                    Memory::WriteFloat32(pane + kPaneTrans, tvc.x + margin + rowsWidth * 0.5f + slide);
                    Memory::WriteFloat32(pane + kPaneTrans + 4, topRowY + rowH * 0.5f + kTextH * 0.5f * kt);
                    Memory::WriteFloat32(pane + kPaneScale, kt);
                    Memory::WriteFloat32(pane + kPaneScale + 4, kt);
                } else {
                    Memory::WriteFloat32(pane + kPaneTrans, tvc.x + margin - kTowerRowLeft * kc + slide);
                    Memory::WriteFloat32(pane + kPaneTrans + 4, caption0 ? topRowY : row1Y);
                    Memory::WriteFloat32(pane + kPaneScale, kc);
                    Memory::WriteFloat32(pane + kPaneScale + 4, kc);
                    TrimTowerRow(pane);
                }
                continue;
            }
            if (c.name == "live") {
                // The LIVE graphic (one text pane, "menu_text", 220 x 52 units) sits at the full screen's top
                // left in Live View; here it goes in the TV cell's top-right corner, its height
                // MKW_EIGHT_VIEW_TV_LIVE_SCALE (default 0.1) of the cell's.
                static const float s_liveH = towerSetting("MKW_EIGHT_VIEW_TV_LIVE_SCALE", 0.10f);
                constexpr float kLiveW = 220.0f, kLiveH = 52.0f;
                const Rect tvc = cell(g_tvFirst);
                const float k = tvc.h * s_liveH / kLiveH;
                const float margin = tvc.h * 0.03f;
                saved.push_back({pane,
                                 {Memory::ReadFloat32(pane + kPaneTrans), Memory::ReadFloat32(pane + kPaneTrans + 4),
                                  Memory::ReadFloat32(pane + kPaneScale), Memory::ReadFloat32(pane + kPaneScale + 4)}});
                Memory::WriteFloat32(pane + kPaneTrans, tvc.x + tvc.w - margin - kLiveW * 0.5f * k);
                Memory::WriteFloat32(pane + kPaneTrans + 4, tvc.top - margin - kLiveH * 0.5f * k);
                Memory::WriteFloat32(pane + kPaneScale, k);
                Memory::WriteFloat32(pane + kPaneScale + 4, k);
                continue;
            }
            saved.push_back({pane,
                             {Memory::ReadFloat32(pane + kPaneTrans), Memory::ReadFloat32(pane + kPaneTrans + 4),
                              Memory::ReadFloat32(pane + kPaneScale), Memory::ReadFloat32(pane + kPaneScale + 4)}});
            // Row i (position i + 1) sits in its slot (TowerSlot: glides between slots as the tower
            // collapses to the leaders and the karts in the shot), with its fade as the pane's alpha.
            uint32_t rowIndex = 0;
            while (rowIndex < kTowerRows && TowerRow(rowIndex) != c.ctrl) {
                ++rowIndex;
            }
            Memory::WriteFloat32(pane + kPaneTrans, towerAx + (Memory::ReadFloat32(pane + kPaneTrans) - towerX0) * towerK);
            Memory::WriteFloat32(pane + kPaneTrans + 4, towerAy - TowerSlot(rowIndex) * towerPitch * towerK);
            Memory::Write8(pane + 0xB8, static_cast<uint8_t>(std::lround(TowerFade(rowIndex) * 255.0f)));
            Memory::WriteFloat32(pane + kPaneScale, Memory::ReadFloat32(pane + kPaneScale) * towerK);
            Memory::WriteFloat32(pane + kPaneScale + 4, Memory::ReadFloat32(pane + kPaneScale + 4) * towerK);
            TrimTowerRow(pane);
            continue;
        }
        const bool isMap = c.name.rfind("map_", 0) == 0;
        if (c.owner < 0 && IsTopCentreShared(c.name)) {
            saved.push_back({pane,
                             {Memory::ReadFloat32(pane + kPaneTrans), Memory::ReadFloat32(pane + kPaneTrans + 4),
                              Memory::ReadFloat32(pane + kPaneScale), Memory::ReadFloat32(pane + kPaneScale + 4)}});
            const float k = TopCentreScale();
            Memory::WriteFloat32(pane + kPaneTrans, Memory::ReadFloat32(pane + kPaneTrans) * k);
            Memory::WriteFloat32(pane + kPaneTrans + 4, halfH - (halfH - Memory::ReadFloat32(pane + kPaneTrans + 4)) * k);
            Memory::WriteFloat32(pane + kPaneScale, Memory::ReadFloat32(pane + kPaneScale) * k);
            Memory::WriteFloat32(pane + kPaneScale + 4, Memory::ReadFloat32(pane + kPaneScale + 4) * k);
            continue;
        }
        if (c.owner < 0 && !isMap) {
            continue;
        }
        Saved s{pane,
                {Memory::ReadFloat32(pane + kPaneTrans), Memory::ReadFloat32(pane + kPaneTrans + 4),
                 Memory::ReadFloat32(pane + kPaneScale), Memory::ReadFloat32(pane + kPaneScale + 4)}};
        saved.push_back(s);
        if (isMap) {
            moveMap(pane);
            // Like the rank and lap, the map slides in by animating its "race_null" child (parked
            // 360 units down before the countdown). Shrunk with the map, that parked spot was
            // partly on screen, so its offset keeps the 4-player size.
            const uint32_t slide = FindChildPane(pane, "race_null");
            if (slide != 0) {
                saved.push_back({slide,
                                 {Memory::ReadFloat32(slide + kPaneTrans), Memory::ReadFloat32(slide + kPaneTrans + 4),
                                  Memory::ReadFloat32(slide + kPaneScale),
                                  Memory::ReadFloat32(slide + kPaneScale + 4)}});
                // A little further than the 4-player distance: at the 3x2 size the parked map's top
                // still peeked out at the bottom before the start (user playtest Dec 1, 2026). The
                // slide ends at 0, so only the parked spot and the slide-in path move.
                constexpr float kMapParkExtra = 1.3f;
                Memory::WriteFloat32(slide + kPaneTrans + 4,
                                     Memory::ReadFloat32(slide + kPaneTrans + 4) * kMapParkExtra / mapScale);
            }
            const uint32_t group = c.ctrl + kCtrlChildren;
            const uint32_t data = Memory::Read32(group);
            const uint32_t count = Memory::Read32(group + 0x10);
            for (uint32_t i = 0; data != 0 && i < count && i < 64; ++i) {
                const uint32_t child = Memory::Read32(data + i * 4);
                const uint32_t childPane = child != 0 ? Memory::Read32(child + kCtrlRootPane) : 0;
                if (childPane == 0) {
                    continue;
                }
                saved.push_back({childPane,
                                 {Memory::ReadFloat32(childPane + kPaneTrans),
                                  Memory::ReadFloat32(childPane + kPaneTrans + 4),
                                  Memory::ReadFloat32(childPane + kPaneScale),
                                  Memory::ReadFloat32(childPane + kPaneScale + 4)}});
                // The icons are controls of their own placed in the same layer units as the map, so
                // they are scaled and moved with it. One parked below the screen before the start
                // stays where it is: scaled toward the centre, it peeked out at the bottom (user
                // playtest Dec 1, 2026).
                const float parkedY = Memory::ReadFloat32(childPane + kPaneTrans + 4);
                moveMap(childPane);
                if (parkedY < -halfH) {
                    // Twice as far: at its own distance the icon's highlight cone still showed.
                    Memory::WriteFloat32(childPane + kPaneTrans + 4, parkedY * 2.0f);
                }
            }
        } else {
            const uint32_t owner = static_cast<uint32_t>(c.owner);
            const Rect q = quadrant(QuadrantOf(owner));
            const Rect cl = cell(owner);
            PlaceInCell(pane, q, cl, CellScale());
            PlaceOuterEdge(pane, c.name, cl, owner);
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
            const float scaleAfter = Memory::ReadFloat32(pane + kPaneScale);
            if (slide != 0 && scaleAfter > 0.0f && scaleBefore > 0.0f) {
                saved.push_back({slide,
                                 {Memory::ReadFloat32(slide + kPaneTrans), Memory::ReadFloat32(slide + kPaneTrans + 4),
                                  Memory::ReadFloat32(slide + kPaneScale),
                                  Memory::ReadFloat32(slide + kPaneScale + 4)}});
                const float margin = s.v[1] + kParkedSlide * scaleBefore - q.top; // above the quadrant
                const float yAfter = Memory::ReadFloat32(pane + kPaneTrans + 4);
                const float fy = std::max(0.0f, (cl.top + margin - yAfter) / (kParkedSlide * scaleAfter));
                const float fx = scaleBefore / scaleAfter * CellScale();
                Memory::WriteFloat32(slide + kPaneTrans, Memory::ReadFloat32(slide + kPaneTrans) * fx);
                Memory::WriteFloat32(slide + kPaneTrans + 4, Memory::ReadFloat32(slide + kPaneTrans + 4) * fy);
            }
        }
        if (g_hudLogNow) {
            RT_LOGF("eight-view", "  place %-26s owner %2d hidden %u (%.1f %.1f s %.2f) -> (%.1f %.1f s %.2f) children %u\n",
                    c.name.c_str(), c.owner, Memory::Read8(c.ctrl + 0x80), s.v[0], s.v[1], s.v[2],
                    Memory::ReadFloat32(pane + kPaneTrans), Memory::ReadFloat32(pane + kPaneTrans + 4),
                    Memory::ReadFloat32(pane + kPaneScale), Memory::Read32(c.ctrl + 0x68 + 0x4));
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
    std::vector<uint8_t> hidden(g_hudControls.size());
    for (size_t i = 0; i < g_hudControls.size(); ++i) {
        hidden[i] = Memory::Read8(g_hudControls[i].ctrl + 0x80);
    }
    const auto drawWith = [&](int32_t owner) {
        for (size_t i = 0; i < g_hudControls.size(); ++i) {
            const bool mine = g_hudControls[i].owner == owner;
            Memory::Write8(g_hudControls[i].ctrl + 0x80, mine ? hidden[i] : 1);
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
                                Memory::Read32(c.ctrl + kCtrlPass) == pass;
            Memory::Write8(c.ctrl + 0x80, borrow ? hidden[i] : 1);
            if (!borrow) {
                continue;
            }
            const uint32_t pane = Memory::Read32(c.ctrl + kCtrlRootPane);
            for (const Saved& sv : saved) {
                if (sv.pane != pane) {
                    continue;
                }
                Memory::WriteFloat32(pane + kPaneTrans, sv.v[0]);
                Memory::WriteFloat32(pane + kPaneTrans + 4, sv.v[1]);
                Memory::WriteFloat32(pane + kPaneScale, sv.v[2]);
                Memory::WriteFloat32(pane + kPaneScale + 4, sv.v[3]);
                PlaceInCell(pane, quadrant(static_cast<uint32_t>(from)), cell(screen), CellScale());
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
        const float cw = vw / static_cast<float>(GridColumns());
        const float ch = vh / 2.0f;
        const float cl = CellEdge(vx, vw, GridColumn(screen));
        GX__SetScissor_80173430(static_cast<uint32_t>(cl + 0.5f),
                                static_cast<uint32_t>(vy + GridRow(screen) * ch + 0.5f),
                                static_cast<uint32_t>(CellEdge(vx, vw, GridColumn(screen) + 1) - cl + 0.5f),
                                static_cast<uint32_t>(ch + 0.5f));
        drawWith(static_cast<int32_t>(screen));
        if (screen >= g_state.nativeScreens && countdownRunning) {
            drawBorrowedCountdown(screen);
        }
    }
    // The TV cell has no HUD of its own; it gets the tower's rows, clipped to the cell.
    if (tower) {
        const float cw = vw / static_cast<float>(GridColumns());
        const float ch = vh / 2.0f;
        const float cl = CellEdge(vx, vw, GridColumn(g_tvFirst));
        GX__SetScissor_80173430(static_cast<uint32_t>(cl + 0.5f),
                                static_cast<uint32_t>(vy + GridRow(g_tvFirst) * ch + 0.5f),
                                static_cast<uint32_t>(CellEdge(vx, vw, GridColumn(g_tvFirst) + 1) - cl + 0.5f),
                                static_cast<uint32_t>(ch + 0.5f));
        drawWith(kTowerOwner);
    }
    GX__SetScissor_80173430(static_cast<uint32_t>(sl), static_cast<uint32_t>(st), static_cast<uint32_t>(sw),
                            static_cast<uint32_t>(sh));
    drawWith(-1);
    for (size_t i = 0; i < g_hudControls.size(); ++i) {
        Memory::Write8(g_hudControls[i].ctrl + 0x80, hidden[i]);
    }
    for (const Saved& s : saved) {
        Memory::WriteFloat32(s.pane + kPaneTrans, s.v[0]);
        Memory::WriteFloat32(s.pane + kPaneTrans + 4, s.v[1]);
        Memory::WriteFloat32(s.pane + kPaneScale, s.v[2]);
        Memory::WriteFloat32(s.pane + kPaneScale + 4, s.v[3]);
    }
}

bool g_drawingSharedHud = false; // inside RendererRaceUIOrtho::Draw with the 8-view HUD active

// MKW_EIGHT_VIEW_HUDLOG=1: once the race has run a while, log every HUD control (developer aid).
void DumpPaneTree(uint32_t pane, int depth) {
    if (pane < 0x80000000u || depth > 5) {
        return;
    }
    std::string name;
    for (uint32_t i = 0; i < 16; ++i) {
        const char c = static_cast<char>(Memory::Read8(pane + 0xBC + i));
        if (c == '\0') {
            break;
        }
        name.push_back(c);
    }
    RT_LOGF("eight-view", "    %*s%-16s vis %u alpha %3u pos %.1f %.1f scale %.2f %.2f size %.0f %.0f\n", depth * 2, "",
            name.c_str(), Memory::Read8(pane + 0xBB) & 1u, Memory::Read8(pane + 0xB8), Memory::ReadFloat32(pane + 0x2C),
            Memory::ReadFloat32(pane + 0x30), Memory::ReadFloat32(pane + 0x44), Memory::ReadFloat32(pane + 0x48),
            Memory::ReadFloat32(pane + 0x4C), Memory::ReadFloat32(pane + 0x50));
    const uint32_t count = Memory::Read32(pane + 0x10);
    const uint32_t head = pane + 0x14;
    uint32_t node = Memory::Read32(head);
    for (uint32_t i = 0; i < count && i < 32 && node != head && node >= 0x80000000u; ++i) {
        DumpPaneTree(node - 4, depth + 1);
        node = Memory::Read32(node);
    }
}

void DumpHudControls() {
    static const bool enabled = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_HUDLOG");
        return v != nullptr && std::strcmp(v, "0") != 0;
    }();
    static uint32_t frames = 0;
    ++frames;
    if (enabled && (frames == 700 || frames == 1000 || frames == 1300)) {
        for (const HudControl& c : g_hudControls) {
            if (c.name.rfind("CtrlRaceItemWindow", 0) == 0 && (c.owner == 1 || c.owner == 5)) {
                RT_LOGF("eight-view", "  item window owner %d (frame %u):\n", c.owner, frames);
                DumpPaneTree(Memory::Read32(c.ctrl + kCtrlRootPane), 0);
            }
        }
    }
    // MKW_EIGHT_VIEW_HUDLOG=1 logs HUD frame 600; a larger number logs that HUD frame instead.
    static const uint32_t logFrame = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_HUDLOG");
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
        const uint32_t pane = Memory::Read32(c.ctrl + kCtrlRootPane);
        RT_LOGF("eight-view", "  ctrl %2zu %-26s owner %2d pass %u hidden %u pos %.1f %.1f scale %.3f %.3f\n", i,
                c.name.c_str(), c.owner, Memory::Read32(c.ctrl + kCtrlPass), Memory::Read8(c.ctrl + 0x80),
                pane ? Memory::ReadFloat32(pane + kPaneTrans) : 0.0f,
                pane ? Memory::ReadFloat32(pane + kPaneTrans + 4) : 0.0f,
                pane ? Memory::ReadFloat32(pane + kPaneScale) : 0.0f,
                pane ? Memory::ReadFloat32(pane + kPaneScale + 4) : 0.0f);
    }
}
} // namespace

void ResetDivider();

void ClearHudControls() {
    g_hudControls.clear();
    g_hudPage = 0;
    ResetDivider();
}
