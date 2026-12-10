// 8-player menus: every player on screen at once (docs/8-player/18-menu-flow.md).
//
// Part 1, the controller-connect screen. After a 5-8 Players pick, the multiplayer section's
// connect screen (Pages::RegisterPad, "press a button", over Pages::RegisteredPads, the player
// boxes) shows one box per player in a 4x2 grid instead of 4 boxes in a 2x2 grid. Players 1-4 join
// as in the game (SectionPad slots 0-3); players 5-N join by pressing A on pads 5-8, and the screen
// doesn't move on until all N have joined.
//
// Addresses: USA in comments, PAL in hooks (MKW_GADDR / REGISTER_* take PAL).

#include "abi_bridge.h"
#include "env_switches.h"
#include "eight_view_pads.h"
#include "eight_view_layout.h"
#include "eight_view_picks.h"
#include "guest_abi/guest_region.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "mkw/guest_types.h"
#include "runtime_log.h"

#include <dolphin/pad.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

uint32_t EightViewMenuPlayers(); // eight_view_mode.cpp: the main menu's 2-8 Players pick (0 = none)
uint32_t EightViewMenuTwelvePlayers(); // eight_view_mode.cpp: a 9-12 Players pick (0 = none; menus then run as 8)
void EightViewMenuModelsB(bool on);        // below: players 5-8's model manager in or out
bool InFiveToEightMenus();                 // below: a 5-8 player game's menus with 4 menu players
bool IsExtraModelControl(uint32_t control); // below: one of players 5-8's model controls
void EightViewSlotColours(uint32_t slot, int16_t a[4], int16_t b[4]); // eight_view_mode.cpp: players 5-8's colours
extern "C" bool PAD_HLE_ExtraStatus(uint32_t extra, PADStatus* status); // input/pad.cpp: pad 5-8
extern "C" void PAD_HLE_MaskAButton(uint32_t port, uint32_t reads);        // input/pad.cpp
extern "C" void PAD_HLE_SetExtraPadChoice(uint32_t extra, int32_t choice); // input/pad.cpp (a swap, as F10)
extern "C" int32_t PAD_HLE_GetExtraPadIndex(uint32_t extra);              // input/pad.cpp
extern "C" bool PAD_HLE_TestPadsActive(); // input/pad.cpp: MKW_TEST_PADS virtual controllers
extern "C" bool PAD_HLE_SoloTesting();     // input/pad.cpp: F10's solo testing (CPUs play players 2-8)
extern "C" void PAD_HLE_SoloPress(uint32_t slot, uint16_t buttons, uint32_t reads); // input/pad.cpp
bool EightViewPicksRoundSlots(uint32_t* first, uint32_t* count); // eight_view_picks.cpp: a round's players
uint32_t EightViewPicksPlayers();                                 // eight_view_picks.cpp: players 1-N with race picks
bool EightViewPicksRoundFromHeld(CpuContext* ctx);                // eight_view_picks.cpp: a 9-12 game's round
void KeepExtrasHiddenInRound();                                   // menu_drift_select.part.h: players 5-8's, then
void HideExtrasControls(bool hide);                               // menu_drift_select.part.h
// The controller index on port 0-3: with MKW_TEST_PADS, virtual pad 1-4 is port 1-4's.
extern "C" int32_t PAD_HLE_TestPortPad(uint32_t port);            // input/pad.cpp
extern "C" void PAD_HLE_TradePorts(uint32_t from, uint32_t to);     // input/pad.cpp
inline int32_t PortPadIndex(uint32_t port) {
    return PAD_HLE_TestPadsActive() ? PAD_HLE_TestPortPad(port) : PADGetIndexForPort(port);
}
// eight_view_mode.cpp: the results rows' recolouring tools.
void EightViewRetint(float& r, float& g, float& b, int extraSlot);
void EightViewCollectPanes(uint32_t root, std::vector<uint32_t>& out);
uint32_t EightViewVtxColourOffset(uint32_t pane);

namespace {

bool IsGuestPointer(uint32_t p) {
    return mkw::IsGuestPointer(p); // MEM1, MEM2 (mkw/guest_types.h)
}

// Milliseconds on a steady clock, for timing menu work that may hitch a frame (kart archive loads).
double MenuNowMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Pages::RegisteredPads (USA ctor 0x805DE624): 4 PadControl boxes of 388 bytes inline from +68,
// the count at +1636 (from SectionParams +292). PadControl (USA 0x805DC9DC): +372 player index
// (its colour, 0-3), +376 controller id (SetPadID, USA 0x805DCC84, redraws the type icon),
// RegisterPad (USA 0x805DCC8C) lights the box's "entry" light.
constexpr uint32_t kRegisteredBoxes = 68;
constexpr uint32_t kPadControlSize = 388;

// A control's position (UIControl): +0x4 its own (x, y, z, scale x, scale y), +0x1C the same in
// screen terms; top-level page controls have no parent, so both are written alike.
constexpr uint32_t kControlPos = 0x4;
constexpr uint32_t kControlScreenPos = 0x1C;

// Page: +8 state, +12 "state change requested", +16 next state, +24 its delay (Page::EndState).
constexpr uint32_t kPageState = 8;
constexpr uint32_t kPageEndRequested = 12;
constexpr uint32_t kPageNextState = 16;
constexpr uint32_t kPageEndDelay = 24;

// Pages::RegisterPad: +2680 the instruction line (CtrlMenuInstructionText); the game sets message
// 2502 + player for "Press the A Button on the second player's controller." and so on.
constexpr uint32_t kRegisterPadInstruction = 2680;
constexpr uint32_t kInstructionStyleMessage = 2503;

struct ConnectScreen {
    uint32_t page = 0;   // RegisteredPads
    uint32_t extras = 0; // boxes for players 5-N
    uint32_t portPlayers = 0; // players 1-4 who join on ports 1-4 here (2-4; 0 = no press-order join)
    std::array<uint32_t, kExtraLocals> box{};
    std::array<bool, kExtraLocals> joined{};
    std::array<bool, kExtraLocals> aHeld{};
    std::array<bool, kExtraLocals> there{};
    uint32_t prompted = 0xFFFFFFFFu; // the player 5-8 the instruction line last asked for
    std::array<bool, kExtraLocals> claimed{};   // a controller pressed A for this player 5-8 (joins this update)
    std::array<uint32_t, kNativeLocals> portHeld{};  // updates a port stays reserved for a controller just moved there
    uint32_t routeReads = 0;             // pad reads left in which EightViewRouteRead joins (the page is up)
    uint32_t joinNotes = 0;              // join sounds on this page so far (the next one's note step)
    // PadControl::Load arguments of the game's own boxes (dir, control file, then 3 flags).
    bool loadSeen = false;
    uint32_t loadDir = 0, loadCtrl = 0, loadFlag8 = 0, loadFlag9 = 0, loadFlag10 = 0;
};
ConnectScreen g_connect;
// Players 5-8 who have joined, kept like players 1-4's controller ids in SectionPad: across visits to
// the connect page and sections, until the game clears every pad (SectionPad::ResetAllPads: the title
// screen, or ConfirmPads' Reset) or the player's controller goes away.
std::array<bool, kExtraLocals> g_extrasRegistered{};
uint32_t g_padControlVtable = 0; // PadControl's vtable, to know reconnect windows
bool g_buildingConnect = false;

// A 9-12 player game where players 9-N pick on the shared character, vehicle and drift pages with players 1-8 (M13,
// Dec 10, 2026; user: two columns of six). MKW_TWELVE_PICK_ROUND=1: their separate round after players 1-8's, as before.
} // namespace
bool EightViewMenuTwelveShared() {
    static const bool s_round = EnvSwitches::Get("MKW_TWELVE_PICK_ROUND") != nullptr;
    const uint32_t twelve = EightViewMenuTwelvePlayers();
    return !s_round && twelve > kEightLocals && twelve <= kMaxLocals;
}
namespace {
} // namespace
extern "C" void AuroraGetSurfaceSize(uint32_t* width, uint32_t* height); // aurora GXAurora.h
namespace {
// The menu layer's half width in layout units: 304 at 16:9 (and narrower), growing with a wider window (608 at 32:9).
float MenuLayerHalfWidth() {
    uint32_t w = 0, h = 0;
    AuroraGetSurfaceSize(&w, &h);
    const float aspect = w != 0 && h != 0 ? static_cast<float>(w) / static_cast<float>(h) : 16.0f / 9.0f;
    return 304.0f * std::max(1.0f, aspect / (16.0f / 9.0f));
}
// How far the side columns of the 12-player pick pages move out on a window wider than 16:9 (M13: at the window's
// edges); 0 with 8 players or fewer (their pages stay in the centred 16:9 frame).
uint32_t ExtraPlayers(); // below
float SideColumnsOut() {
    return ExtraPlayers() > kEightLocals - kNativeLocals ? MenuLayerHalfWidth() - 304.0f : 0.0f;
}

// The extra players on the menu pages: players 5-N (5-8, or 5-12 with EightViewMenuTwelveShared).
uint32_t ExtraPlayers() {
    if (EightViewMenuTwelveShared()) {
        return EightViewMenuTwelvePlayers() - kNativeLocals;
    }
    const uint32_t players = EightViewMenuPlayers();
    return players > kNativeLocals && players <= kMaxLocals ? players - kNativeLocals : 0;
}
// Players 5-N on the connect page: all of a 9-12 player game's (they join with pads 5-N), where the pick pages
// that follow have players 5-8 only (ExtraPlayers, kMenuExtraLocals; docs/8-player/66 section 10).
uint32_t ConnectExtras() {
    const uint32_t twelve = EightViewMenuTwelvePlayers();
    return twelve > kEightLocals ? std::min<uint32_t>(twelve - kNativeLocals, kExtraLocals) : ExtraPlayers();
}

// The notes of the join sound (connect screen) and the pick sound (select pages) in a 5-8 player game,
// by the order of joining / picking (step 0 = the first): semitones from the game's own player 1 note.
// Which pattern, for choosing by ear, is the test switch MKW_EIGHT_VIEW_NOTES (Dec 5, 2026: the straight
// scale climbed too high; up-then-down sounded sad, as it ends falling). Original patterns that end
// rising on the home note, within an octave: "fanfare" (default) do mi so mi so do' so do'; "hop" so,
// do re mi so mi so do'. Also: "updown" do re mi fa so fa mi re; "arch" do mi so do' so mi re do; "low"
// the scale from a fifth below, so la ti do re mi fa so; "scale" do re mi fa so la ti do'.
struct NotePattern {
    const char* name;
    std::array<int16_t, 8> steps;
};
const NotePattern& MenuNotePattern() {
    static const NotePattern kPatterns[] = {
        {"fanfare", {0, 4, 7, 4, 7, 12, 7, 12}},
        {"hop", {-5, 0, 2, 4, 7, 4, 7, 12}},
        {"updown", {0, 2, 4, 5, 7, 5, 4, 2}},
        {"arch", {0, 4, 7, 12, 7, 4, 2, 0}},
        {"low", {-5, -3, -1, 0, 2, 4, 5, 7}},
        {"scale", {0, 2, 4, 5, 7, 9, 11, 12}},
    };
    static const NotePattern* s_pattern = [] {
        const char* v = EnvSwitches::Get("MKW_EIGHT_VIEW_NOTES");
        for (const NotePattern& p : kPatterns) {
            if (v != nullptr && std::strcmp(v, p.name) == 0) {
                return &p;
            }
        }
        return &kPatterns[0];
    }();
    return *s_pattern;
}
int16_t MenuNote(uint32_t step) {
    return MenuNotePattern().steps[std::min<uint32_t>(step, 7u)];
}


void PutGuestString(uint32_t at, const char* text) {
    for (uint32_t k = 0; k <= std::strlen(text); ++k) {
        Memory::Write8(at + k, static_cast<uint8_t>(text[k]));
    }
}

void SetPos(uint32_t control, float x, float y, float sx, float sy) {
    Memory::WriteFloat32(control + kControlPos, x);
    Memory::WriteFloat32(control + kControlPos + 4, y);
    Memory::WriteFloat32(control + kControlPos + 0xC, sx);
    Memory::WriteFloat32(control + kControlPos + 0x10, sy);
    Memory::WriteFloat32(control + kControlScreenPos, x);
    Memory::WriteFloat32(control + kControlScreenPos + 4, y);
    Memory::WriteFloat32(control + kControlScreenPos + 0xC, sx);
    Memory::WriteFloat32(control + kControlScreenPos + 0x10, sy);
}

// The 4x2 grid (4x3 with players 9-12): players 1-4 on the top row, 5-8 below, left of the Wii Remote panel (join page) and
// the OK / Revise buttons (confirm page). Box size and place come from the control's position and
// scale (UIControl +0x4; the root pane's scale is reset by the layout).
// Base-game columns (docs/8-player/67-connect-menu-study.md): the game's own boxes are one frame apart
// (EntryPlayerPad.brctr: 160 x 161 layout units at scale 1), and widescreen draws each box narrower
// while positions stay, so its boxes touch top to bottom and its columns stand apart. Here the rows are
// one frame apart at this scale (161 x 0.68 = 109.5, so rowY is half that) and the columns keep the gap.
// 12 boxes (4x3): the same look at scale 0.62 (doc 67, "12 players"): rows 161 x 0.62 = 99.8 apart, the
// column step scaled with the boxes (88 x 0.62 / 0.68 = 80.2); the top and bottom rows stay inside the
// header and footer bars.
constexpr uint32_t kCtrlRoot = 0xBC;     // LayoutUIControl: root nw4r::lyt::Pane
constexpr uint32_t kPaneScale = 0x44;    // nw4r::lyt::Pane: scale (x, y)
struct GridLook {
    float centreX = -112.0f, stepX = 88.0f, rowY = 54.75f, scale = 0.68f;
    uint32_t rows = 2;
};
GridLook ConnectGridLook(bool threeRows) {
    if (threeRows) {
        constexpr float kScale = 0.62f;
        return GridLook{-112.0f, 88.0f * kScale / 0.68f, 161.0f * kScale, kScale, 3};
    }
    return GridLook{};
}

void PlaceGrid(uint32_t page) {
    std::array<uint32_t, kMaxLocals> boxes{};
    for (uint32_t i = 0; i < kNativeLocals; ++i) {
        boxes[i] = page + kRegisteredBoxes + i * kPadControlSize;
    }
    for (uint32_t i = 0; i < g_connect.extras; ++i) {
        boxes[kNativeLocals + i] = g_connect.box[i];
    }
    RT_LOGF("eight-view", "menu: connect boxes 2x2 at x %.1f/%.1f y %.1f/%.1f%c", Memory::ReadFloat32(boxes[0] + kControlPos),
            Memory::ReadFloat32(boxes[1] + kControlPos), Memory::ReadFloat32(boxes[0] + kControlPos + 4),
            Memory::ReadFloat32(boxes[2] + kControlPos + 4), 10);
    const uint32_t count = kNativeLocals + g_connect.extras;
    const GridLook look = ConnectGridLook(count > kEightLocals);
    for (uint32_t k = 0; k < count; ++k) {
        if (!IsGuestPointer(boxes[k])) {
            continue;
        }
        const uint32_t col = k % 4;
        const uint32_t row = k / 4;
        const float x = look.centreX + (static_cast<float>(col) - 1.5f) * look.stepX;
        // Rows top to bottom, centred on y 0 (rowY is the half step with 2 rows, the full step with 3).
        const float y = look.rows == 3 ? (1.0f - static_cast<float>(row)) * look.rowY : (row == 0 ? look.rowY : -look.rowY);
        SetPos(boxes[k], x, y, look.scale, look.scale);
    }
}
} // namespace

// The rest of the 8-player menus, split by topic on Dec 3, 2026 (docs/8-player/README.md, "Code layout").
// The parts are compiled here, in this order, as one translation unit: they share this file's state
// and helpers, and later parts use what earlier ones define.
#include "eight_view/menu_texts.part.h"
#include "eight_view/menu_box_colours.part.h"
#include "eight_view/menu_texts_bmg.part.h"
#include "eight_view/menu_connect.part.h"
#include "eight_view/menu_extra_players.part.h"
#include "eight_view/menu_character_select.part.h"
#include "eight_view/menu_models.part.h"
#include "eight_view/menu_kart_select.part.h"
#include "eight_view/menu_drift_select.part.h"
#include "eight_view/menu_team_select.part.h"
#include "eight_view/menu_course_select.part.h"
