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
#include "eight_view_layout.h"
#include "guest_abi/guest_region.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "mkw/guest_types.h"
#include "runtime_log.h"

#include <dolphin/pad.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

uint32_t EightViewMenuPlayers(); // eight_view_mode.cpp: the main menu's 2-8 Players pick (0 = none)
void EightViewMenuModelsB(bool on);        // below: players 5-8's model manager in or out
bool InFiveToEightMenus();                 // below: a 5-8 player game's menus with 4 menu players
bool IsExtraModelControl(uint32_t control); // below: one of players 5-8's model controls
void EightViewSlotColours(uint32_t slot, int16_t a[4], int16_t b[4]); // eight_view_mode.cpp: players 5-8's colours
extern "C" bool PAD_HLE_ExtraStatus(uint32_t extra, PADStatus* status); // input/pad.cpp: pad 5-8
extern "C" bool PAD_HLE_ControllerAHeld(uint32_t index);                  // input/pad.cpp
extern "C" void PAD_HLE_MaskAButton(uint32_t port, uint32_t reads);        // input/pad.cpp
extern "C" void PAD_HLE_SetExtraPadChoice(uint32_t extra, int32_t choice); // input/pad.cpp (saved, as F10)
extern "C" int32_t PAD_HLE_GetExtraPadIndex(uint32_t extra);              // input/pad.cpp
extern "C" bool PAD_HLE_TestPadsActive(); // input/pad.cpp: MKW_TEST_PADS virtual controllers
// The controller index on port 0-3: with MKW_TEST_PADS, virtual pad 1-4 is port 1-4's.
inline int32_t PortPadIndex(uint32_t port) {
    return PAD_HLE_TestPadsActive() ? static_cast<int32_t>(port) : PADGetIndexForPort(port);
}
// eight_view_mode.cpp: the results rows' recolouring tools.
void EightViewRetint(float& r, float& g, float& b, int extraSlot);
void EightViewCollectPanes(uint32_t root, std::vector<uint32_t>& out);
uint32_t EightViewVtxColourOffset(uint32_t pane);

namespace {

bool IsGuestPointer(uint32_t p) {
    return mkw::IsGuestPointer(p); // MEM1, MEM2 (mkw/guest_types.h)
}

// Pages::RegisteredPads (USA ctor 0x805DE624): 4 PadControl boxes of 388 bytes inline from +68,
// the count at +1636 (from SectionParams +292). PadControl (USA 0x805DC9DC): +372 player index
// (its colour, 0-3), +376 controller id (SetPadID, USA 0x805DCC84, redraws the type icon),
// RegisterPad (USA 0x805DCC8C) lights the box's "entry" light.
constexpr uint32_t kRegisteredBoxes = 68;
constexpr uint32_t kPadControlSize = 388;
constexpr uint32_t kGcnTypeId = 0x24;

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
    std::array<uint32_t, 4> box{};
    std::array<bool, 4> joined{};
    std::array<bool, 4> aHeld{};
    std::array<bool, 4> there{};
    uint32_t prompted = 0xFFFFFFFFu; // the player 5-8 the instruction line last asked for
    std::array<bool, 4> claimed{};   // a controller pressed A for this player 5-8 (joins this update)
    std::array<bool, 32> controllerA{}; // each controller's A last update (press order)
    std::array<uint32_t, 4> portHeld{};  // updates a port stays reserved for a controller just moved there
    // PadControl::Load arguments of the game's own boxes (dir, control file, then 3 flags).
    bool loadSeen = false;
    uint32_t loadDir = 0, loadCtrl = 0, loadFlag8 = 0, loadFlag9 = 0, loadFlag10 = 0;
};
ConnectScreen g_connect;
// Players 5-8 who have joined, kept like players 1-4's controller ids in SectionPad: across visits to
// the connect page and sections, until the game clears every pad (SectionPad::ResetAllPads: the title
// screen, or ConfirmPads' Reset) or the player's controller goes away.
std::array<bool, 4> g_extrasRegistered{};
uint32_t g_padControlVtable = 0; // PadControl's vtable, to know reconnect windows
bool g_buildingConnect = false;

uint32_t ExtraPlayers() {
    const uint32_t players = EightViewMenuPlayers();
    return players > 4 && players <= 8 ? players - 4 : 0;
}

uint32_t ExtraPadControllerId(uint32_t padIndex) { return ((1u + padIndex) << 8) | kGcnTypeId; }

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

// The 4x2 grid: players 1-4 on the top row, 5-8 below, across the whole screen (the Wii Remote
// pairing panel on the right is hidden in this mode, see RegisterPad_OnInit). Box size and place
// come from the control's position and scale (UIControl +0x4; the root pane's scale is reset by the
// layout); the values were set by eye from screenshots.
constexpr uint32_t kCtrlRoot = 0xBC;     // LayoutUIControl: root nw4r::lyt::Pane
constexpr uint32_t kPaneScale = 0x44;    // nw4r::lyt::Pane: scale (x, y)
struct GridLook {
    float centreX = -112.0f, stepX = 88.0f, rowY = 60.0f, scale = 0.68f; // left of the OK / Change buttons
};
GridLook ConnectGridLook() {
    return GridLook{};
}

void PlaceGrid(uint32_t page) {
    std::array<uint32_t, 8> boxes{};
    for (uint32_t i = 0; i < 4; ++i) {
        boxes[i] = page + kRegisteredBoxes + i * kPadControlSize;
    }
    for (uint32_t i = 0; i < g_connect.extras; ++i) {
        boxes[4 + i] = g_connect.box[i];
    }
    RT_LOGF("eight-view", "menu: connect boxes 2x2 at x %.1f/%.1f y %.1f/%.1f%c", Memory::ReadFloat32(boxes[0] + kControlPos),
            Memory::ReadFloat32(boxes[1] + kControlPos), Memory::ReadFloat32(boxes[0] + kControlPos + 4),
            Memory::ReadFloat32(boxes[2] + kControlPos + 4), 10);
    const GridLook look = ConnectGridLook();
    for (uint32_t k = 0; k < 4 + g_connect.extras; ++k) {
        const uint32_t col = k % 4;
        const float x = look.centreX + (static_cast<float>(col) - 1.5f) * look.stepX;
        const float y = k < 4 ? look.rowY : -look.rowY;
        SetPos(boxes[k], x, y, look.scale, look.scale);
    }
}

// ---- Custom menu texts ----------------------------------------------------------------------------
// Text the game has no message for ("the fifth player's controller"). Each gets a message id from
// kCustomMessageBase on; the BMG lookups (hooked in eight_view_mode.cpp, which call in here first)
// answer it with the style (font, colour tags) of a game message of the same kind and our text.
constexpr uint32_t kCustomMessageBase = 0x00EF0000;
constexpr uint32_t kCustomIndexTag = 0x80000000; // index: tag | style index << 8 | text number
// Text::PaneHandler::GetBMGInfo (USA 0x805C23F0), the race HUD's text path, takes a negative index as
// "not found" (it then tries the second BMG and hides the text pane). Texts asked for through
// EightViewCustomMessage (the TV caption title) get message ids kPositiveIdFlag higher and a
// positive index tag; the menus' texts keep the tag above.
constexpr uint32_t kPositiveIdFlag = 0x8000;
constexpr uint32_t kPositiveIndexTag = 0x20000000;
constexpr uint32_t kCustomStyleMask = 0x0FFFFF00u; // the style index field of either tag
constexpr uint32_t kCustomSlotBytes = 256;
constexpr uint32_t kCustomSlots = 32;
struct CustomText {
    uint32_t styleMessage = 0;
    std::array<uint16_t, 120> text{}; // UTF-16, 0-terminated
};
std::array<CustomText, kCustomSlots> g_customTexts{};
uint32_t g_customCount = 0;
uint32_t g_customBuffer = 0; // kCustomSlots x 256 bytes in the system heap, UTF-16

// A message id for this text (UTF-16), styled like styleMessage (the same id for the same text).
uint32_t CustomMessage16(uint32_t styleMessage, const std::array<uint16_t, 120>& text) {
    for (uint32_t k = 0; k < g_customCount; ++k) {
        if (g_customTexts[k].styleMessage == styleMessage && g_customTexts[k].text == text) {
            return kCustomMessageBase + k;
        }
    }
    if (g_customCount >= kCustomSlots) {
        return styleMessage;
    }
    g_customTexts[g_customCount] = {styleMessage, text};
    return kCustomMessageBase + g_customCount++;
}

uint32_t CustomMessage(uint32_t styleMessage, const char* text) {
    std::array<uint16_t, 120> t{};
    for (uint32_t i = 0; text[i] != 0 && i + 1 < t.size(); ++i) {
        t[i] = static_cast<uint8_t>(text[i]);
    }
    return CustomMessage16(styleMessage, t);
}

const char* Ordinal(uint32_t player) {
    static const char* const kNames[8] = {"first", "second", "third", "fourth", "fifth", "sixth", "seventh", "eighth"};
    return player >= 1 && player <= 8 ? kNames[player - 1] : "next";
}
} // namespace

// For eight_view_mode.cpp (the TV screen's caption title): a message id for text, styled like styleMessage.
// A message id whose text can change (the TV story card's lines): slot (0-3) claims one custom text entry
// the first time and then has its text replaced in place; the BMG lookup reads the text at each SetMessage.
uint32_t EightViewDynamicMessage(uint32_t slot, uint32_t styleMessage, const char* text) {
    static std::array<int32_t, 4> s_entry{-1, -1, -1, -1};
    if (slot >= s_entry.size()) {
        return styleMessage;
    }
    std::array<uint16_t, 120> t{};
    for (uint32_t i = 0; text[i] != 0 && i + 1 < t.size(); ++i) {
        t[i] = static_cast<uint8_t>(text[i]);
    }
    if (s_entry[slot] < 0) {
        if (g_customCount >= kCustomSlots) {
            return styleMessage;
        }
        s_entry[slot] = static_cast<int32_t>(g_customCount);
        g_customTexts[g_customCount++] = {styleMessage, t};
    }
    g_customTexts[static_cast<size_t>(s_entry[slot])] = {styleMessage, t};
    return kCustomMessageBase + static_cast<uint32_t>(s_entry[slot]) + kPositiveIdFlag;
}

uint32_t EightViewCustomMessage(uint32_t styleMessage, const char* text) {
    const uint32_t id = CustomMessage(styleMessage, text);
    return id >= kCustomMessageBase ? id + kPositiveIdFlag : id; // (the style message itself when the slots are full)
}

// Page::InitControlGroup(page, count) (USA 0x805DDB7C): room for players 5-N's boxes on the
// RegisteredPads page.
bool EightViewMenuGrowCharacterGroup(CpuContext* ctx); // below: the character select's name tags
bool EightViewMenuGrowKartGroup(CpuContext* ctx);      // below: the vehicle select's extra boxes
bool EightViewMenuGrowDriftGroup(CpuContext* ctx);     // below: the drift select's
bool EightViewMenuGrowCourseGroup(CpuContext* ctx);    // below: the cup / course selects' pictures
extern "C" void Page_InitControlGroup_8060245c(CpuContext* ctx) {
    if (EightViewMenuGrowCharacterGroup(ctx) || EightViewMenuGrowKartGroup(ctx) || EightViewMenuGrowDriftGroup(ctx) ||
        EightViewMenuGrowCourseGroup(ctx)) {
        MKW_GUEST_NEXT(8060245C)(ctx);
        return;
    }
    if (g_buildingConnect && ctx->gpr[4] == 4) {
        ctx->gpr[4] = 4 + ExtraPlayers();
    }
    MKW_GUEST_NEXT(8060245C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8060245C, Page_InitControlGroup_8060245c, "Page_InitControlGroup_8060245c");

// PadControl::Load(box, dir, control, variant, player, flag, flag, flag) (USA 0x805DCA70): the
// arguments of the game's own boxes, to build players 5-N's the same way.
extern "C" void PadControl_Load_80601350(CpuContext* ctx) {
    if (g_buildingConnect) {
        g_connect.loadSeen = true;
        g_connect.loadDir = ctx->gpr[4];
        g_connect.loadCtrl = ctx->gpr[5];
        g_connect.loadFlag8 = ctx->gpr[8];
        g_connect.loadFlag9 = ctx->gpr[9];
        g_connect.loadFlag10 = ctx->gpr[10];
    }
    MKW_GUEST_NEXT(80601350)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80601350, PadControl_Load_80601350, "PadControl_Load_80601350");

// Pages::RegisteredPads::OnInit(page) (USA 0x805DE708): players 5-N's boxes, then the 4x2 grid.
extern "C" void RegisteredPads_OnInit_80602fe8(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    const uint32_t extras = ExtraPlayers();
    g_connect = {};
    // Test boot with MKW_TEST_MENU_PLAYERS=2..4: a plain 2-4 player game (none of the 5-8 code runs),
    // to check those still behave as the game's own.
    if (const char* n = std::getenv("MKW_TEST_MENU_PLAYERS"); extras == 0 && n != nullptr && std::atoi(n) >= 2 && std::atoi(n) <= 4) {
        const uint32_t sectionMgr = Memory::Read32(MKW_GADDR(809C1E38));
        const uint32_t params = IsGuestPointer(sectionMgr) ? Memory::Read32(sectionMgr + 0x98) : 0;
        if (IsGuestPointer(params)) {
            Memory::Write32(params + 292, static_cast<uint32_t>(std::atoi(n)));
        }
    }
    if (extras > 0 && std::getenv("MKW_TEST_MENU_PLAYERS") != nullptr) {
        // Test boot straight into the section (MKW_BOOT_SECTION): the main menu's 4P count.
        const uint32_t sectionMgr = Memory::Read32(MKW_GADDR(809C1E38));
        const uint32_t params = IsGuestPointer(sectionMgr) ? Memory::Read32(sectionMgr + 0x98) : 0;
        if (IsGuestPointer(params)) {
            Memory::Write32(params + 292, 4);
        }
        // ... and fresh from the title screen, every pad cleared (so the press-A page opens).
        if (IsGuestPointer(sectionMgr)) {
            const CpuContext saved = *ctx;
            ctx->gpr[3] = sectionMgr + 0x34;
            MKW_GUEST_FUNC(8061BCC8)(ctx); // SectionPad::ResetAllPads
            *ctx = saved;
        }
    }
    g_buildingConnect = extras > 0;
    MKW_GUEST_NEXT(80602FE8)(ctx);
    g_buildingConnect = false;
    if (extras == 0) {
        return;
    }
    g_connect.joined = g_extrasRegistered; // still registered from before, as players 1-4 are
    if (!g_connect.loadSeen || Memory::Read32(page + 1636) != 4) {
        RT_LOGF("eight-view", "menu: connect screen for %u players not built (count %u)%c", 4 + extras,
                Memory::Read32(page + 1636), 10);
        return;
    }
    const CpuContext saved = *ctx;
    const uint32_t scratch = (ctx->gpr[1] - 0x200u) & ~0xFu; // the variant name, below the stack
    ctx->gpr[1] = scratch - 0x100u;
    for (uint32_t i = 0; i < extras; ++i) {
        ctx->gpr[3] = kPadControlSize;
        MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
        const uint32_t box = ctx->gpr[3];
        if (!IsGuestPointer(box)) {
            break;
        }
        ctx->gpr[3] = box;
        MKW_GUEST_FUNC(806012BC)(ctx); // PadControl::__ct
        ctx->gpr[3] = page;
        ctx->gpr[4] = 4 + i;
        ctx->gpr[5] = box;
        ctx->gpr[6] = 0;
        MKW_GUEST_FUNC(8060246C)(ctx); // Page::AddControl
        char variant[16];
        std::snprintf(variant, sizeof(variant), "Pad%uP_Div4", i + 1);
        for (uint32_t c = 0; c < sizeof(variant); ++c) {
            Memory::Write8(scratch + c, static_cast<uint8_t>(variant[c]));
        }
        ctx->gpr[3] = box;
        ctx->gpr[4] = g_connect.loadDir;
        ctx->gpr[5] = g_connect.loadCtrl;
        ctx->gpr[6] = scratch;
        ctx->gpr[7] = i; // the box colour of player 1+i (5-8 have none of their own yet)
        ctx->gpr[8] = g_connect.loadFlag8;
        ctx->gpr[9] = g_connect.loadFlag9;
        ctx->gpr[10] = g_connect.loadFlag10;
        MKW_GUEST_FUNC(80601350)(ctx); // PadControl::Load
        g_connect.box[i] = box;
        g_connect.extras = i + 1;
        g_padControlVtable = Memory::Read32(box);
    }
    *ctx = saved;
    g_connect.page = page;
    PlaceGrid(page);
    RT_LOGF("eight-view", "menu: connect screen with %u boxes%c", 4 + g_connect.extras, 10);
}
REGISTER_NATIVE_WRAPPER_AS(0x80602FE8, RegisteredPads_OnInit_80602fe8, "RegisteredPads_OnInit_80602fe8");

// Press order, as in the game: whichever controller presses A next is the next player, 1 to N.
// The game's own joining (Pages::RegisterPad) gives players 1-4 the first presses on its 4 controller
// ports (SectionPad slots 0-3 take the channel that pressed). So a controller off those ports that
// presses A while players 1-4 aren't all in is moved onto a port whose controller hasn't joined
// (aurora's PADSetPortForIndex, as F10 does; the controller there loses the port), and the game
// takes it as the next player; once 1-4 are in, the next presses become players 5, 6, ... (their
// pad picked as in F10). Both are remembered, so F10 shows the same assignment afterwards.
namespace {
constexpr uint32_t kSectionPadSlotIds = 0x34 + 4; // SectionMgr: SectionPad slot i's current id at + i * 16

// Which of ports 1-4 have joined (a SectionPad slot 0-3 holds their channel), and how many slots.
uint32_t JoinedPorts(uint32_t& slotsFilled) {
    uint32_t ports = 0;
    slotsFilled = 0;
    const uint32_t mgr = Memory::Read32(MKW_GADDR(809C1E38));
    if (!IsGuestPointer(mgr)) {
        return 0;
    }
    for (uint32_t slot = 0; slot < 4; ++slot) {
        const uint32_t id = Memory::Read32(mgr + kSectionPadSlotIds + slot * 16);
        if (id == 0) {
            continue;
        }
        ++slotsFilled;
        const uint32_t channel = ((id >> 8) & 0xFu) - 1u;
        if (channel < 4) {
            ports |= 1u << channel;
        }
    }
    return ports;
}

void PressOrderJoin() {
    uint32_t filled = 0;
    const uint32_t joinedPorts = JoinedPorts(filled);
    for (uint32_t p = 0; p < 4; ++p) {
        if ((joinedPorts & (1u << p)) != 0) {
            g_connect.portHeld[p] = 0;
        } else if (g_connect.portHeld[p] > 0) {
            --g_connect.portHeld[p];
        }
    }
    const uint32_t count = std::min<uint32_t>(PAD_HLE_TestPadsActive() ? 8u : PADCount(),
                                              static_cast<uint32_t>(g_connect.controllerA.size()));
    for (uint32_t c = 0; c < count; ++c) {
        const bool a = PAD_HLE_ControllerAHeld(c);
        const bool pressed = a && !g_connect.controllerA[c];
        g_connect.controllerA[c] = a;
        if (!pressed) {
            continue;
        }
        int32_t port = -1;
        for (uint32_t p = 0; p < 4; ++p) {
            if (PortPadIndex(p) == static_cast<int32_t>(c)) {
                port = static_cast<int32_t>(p);
            }
        }
        bool isExtra = false;
        for (uint32_t i = 0; i < g_connect.extras; ++i) {
            isExtra |= (g_connect.joined[i] || g_connect.claimed[i]) && PAD_HLE_GetExtraPadIndex(i) == static_cast<int32_t>(c);
        }
        if (isExtra || (port >= 0 && (joinedPorts & (1u << port)) != 0)) {
            continue; // already a player
        }
        if (filled < 4) {
            if (port >= 0) {
                continue; // on a port: the game takes it as the next player itself
            }
            // Off the ports: onto one whose controller hasn't joined (an empty one first), and not one
            // another controller was just moved to and is still being taken by the game (portHeld).
            int32_t free = -1;
            for (uint32_t p = 0; p < 4 && free < 0; ++p) {
                if ((joinedPorts & (1u << p)) == 0 && g_connect.portHeld[p] == 0 && PortPadIndex(p) < 0) {
                    free = static_cast<int32_t>(p);
                }
            }
            for (uint32_t p = 0; p < 4 && free < 0; ++p) {
                if ((joinedPorts & (1u << p)) == 0 && g_connect.portHeld[p] == 0) {
                    free = static_cast<int32_t>(p);
                }
            }
            if (free >= 0) {
                g_connect.portHeld[static_cast<uint32_t>(free)] = 30; // half a second
                PADSetPortForIndex(c, static_cast<uint32_t>(free));
                // Its press came before it was on the port: on the new port A reads up once, then down
                // for four reads, so the game (which takes a new press) sees this one, even a tap.
                PAD_HLE_MaskAButton(static_cast<uint32_t>(free), 5);
                RT_LOGF("eight-view", "menu: controller %u pressed A; on port %d to join as player %u%c", c + 1, free + 1,
                        filled + 1, 10);
            }
            continue;
        }
        // Players 1-4 are in: the next player 5-8.
        for (uint32_t i = 0; i < g_connect.extras; ++i) {
            if (g_connect.joined[i] || g_connect.claimed[i]) {
                continue;
            }
            if (port >= 0) {
                PADClearPort(static_cast<uint32_t>(port)); // not one of players 1-4 (it hasn't joined)
            }
            PAD_HLE_SetExtraPadChoice(i, static_cast<int32_t>(c));
            g_connect.claimed[i] = true;
            RT_LOGF("eight-view", "menu: controller %u pressed A; it is player %u%c", c + 1, 5 + i, 10);
            break;
        }
    }
}
} // namespace

// Pages::RegisteredPads::AfterControlUpdate(page) (USA 0x805DE978): players 5-N's boxes show their
// pad (a GameCube controller while one is there) and light up when it presses A.
void TestJumpFromConfirmPads(CpuContext* ctx); // below
void TestJumpFromCharacterSelect(CpuContext* ctx, uint32_t page); // below
extern "C" void RegisteredPads_AfterControlUpdate_80603258(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(80603258)(ctx);
    TestJumpFromConfirmPads(ctx);
    if (page != g_connect.page || g_connect.extras == 0) {
        return;
    }
    const CpuContext saved = *ctx;
    PressOrderJoin();
    for (uint32_t i = 0; i < g_connect.extras; ++i) {
        PADStatus status{};
        const bool there = PAD_HLE_ExtraStatus(i, &status) && status.err == PAD_ERR_NONE;
        const bool a = there && (status.button & PAD_BUTTON_A) != 0;
        const uint32_t box = g_connect.box[i];
        if (!there && g_connect.joined[i]) {
            g_connect.joined[i] = false; // unplugged: has to join again
            g_extrasRegistered[i] = false;
            RT_LOGF("eight-view", "menu: player %u's pad went away%c", 5 + i, 10);
        }
        const bool joining = g_connect.claimed[i] && !g_connect.joined[i];
        if (joining) {
            g_connect.joined[i] = true;
            g_extrasRegistered[i] = true;
            g_connect.claimed[i] = false;
        }
        // As for players 1-4, a box stays empty until its player has pressed A: only then does it
        // show the controller (and its grid icon).
        const uint32_t shown = g_connect.joined[i] ? ExtraPadControllerId(i) : 0u;
        if (there != g_connect.there[i] || Memory::Read32(box + 376) != shown) {
            g_connect.there[i] = there;
            ctx->gpr[3] = box;
            ctx->gpr[4] = shown;
            MKW_GUEST_FUNC(80601564)(ctx); // PadControl::SetPadID
        }
        if (joining) {
            ctx->gpr[3] = box;
            MKW_GUEST_FUNC(8060156C)(ctx); // PadControl::RegisterPad
            // The join sound (SE_UI_CTRL_ON, a sequence transposed by its variable 0: players 1-4 are
            // 0-3, a semitone each). Player -1 (no Wii Remote speaker; the game's table has 4), then
            // variable 0 = 4 + i, so players 5-8 keep rising, as Audio::Manager::WriteSeqVariable does
            // it for players 1-4 right after the start (scratchpad study_join_sound.md).
            ctx->gpr[3] = page;
            ctx->gpr[4] = 32;
            ctx->gpr[5] = 0xFFFFFFFFu;
            MKW_GUEST_FUNC(80602CF8)(ctx); // Page::PlaySound
            if (ctx->gpr[3] == 1) {
                ctx->gpr[3] = MKW_GADDR(809C282C); // the menu sound player's SoundHandle
                ctx->gpr[4] = 4 + i;               // value
                ctx->gpr[5] = 0;                   // variable 0
                MKW_GUEST_FUNC(80717C48)(ctx);     // Audio::Manager::WriteSeqVariable
            }
            RT_LOGF("eight-view", "menu: player %u joined (pad %u)%c", 5 + i, 5 + i, 10);
        }
        g_connect.aHeld[i] = a;
    }
    *ctx = saved;
}
REGISTER_NATIVE_WRAPPER_AS(0x80603258, RegisteredPads_AfterControlUpdate_80603258,
                           "RegisteredPads_AfterControlUpdate_80603258");

// Pages::RegisterPad::OnActivate(page) (USA 0x805DF2B0): players 5-N's joining starts over. (The game
// keeps players 1-4's controller ids here; only the title screen and ConfirmPads' Reset clear them.)
namespace {
bool g_testJumped = false; // MKW_TEST_JUMP_PAGE went on without players 5-8 joining
uint32_t g_testJumpPage = 0; // ... to this page, once the connect page is up
bool g_testJumpFromRegister = false;
} // namespace
// The test jump from ConfirmPads (page 100) too: with controllers plugged in, the game fills players
// 1-4's slots itself and goes on to ConfirmPads, past RegisterPad.
void TestJumpFromConfirmPads(CpuContext* ctx) {
    // ConfirmPads (page 100) up: "press OK" the way its OK button does (Page::EndState: next state 0,
    // no delay), and the game goes on to the character select by itself; MKW_TEST_JUMP_PAGE=129 then
    // goes on from there (CharacterSelect_AfterControlUpdate).
    (void)ctx;
    if (g_testJumpPage == 0 || PAD_HLE_TestPadsActive()) { // (MKW_TEST_PADS presses OK itself)
        return;
    }
    const uint32_t mgr = Memory::Read32(MKW_GADDR(809C1E38));
    const uint32_t section = IsGuestPointer(mgr) ? Memory::Read32(mgr) : 0;
    const uint32_t confirm = IsGuestPointer(section) ? Memory::Read32(section + 8 + 100 * 4) : 0;
    if (!IsGuestPointer(confirm) || Memory::Read32(confirm + kPageState) != 4 || Memory::Read8(confirm + 12) != 0) {
        return;
    }
    Memory::Write32(confirm + 16, 0);
    Memory::WriteFloat32(confirm + 24, 0.0f);
    Memory::Write8(confirm + 12, 1);
    RT_LOGF("eight-view", "test: OK on the confirm page%c", 10);
    if (g_testJumpPage == 107) {
        g_testJumpPage = 0;
    }
}

// MKW_TEST_JUMP_PAGE past the character select (e.g. 129): from it, once it's up.
void TestJumpFromCharacterSelect(CpuContext* ctx, uint32_t page) {
    static uint32_t s_frames = 0;
    if (g_testJumpPage == 0 || g_testJumpPage == 107 || ++s_frames < 30) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = page;
    ctx->gpr[4] = g_testJumpPage;
    ctx->fpr[1].d = 0.0;
    MKW_GUEST_NEXT(8083761C)(ctx); // Menu::LoadNextPageWithDelayById
    *ctx = saved;
    RT_LOGF("eight-view", "test: on from the character select to page %u%c", g_testJumpPage, 10);
    g_testJumpPage = 0;
}
extern "C" void RegisterPad_OnActivate_80603b90(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    g_connect.prompted = 0xFFFFFFFFu;
    MKW_GUEST_NEXT(80603B90)(ctx);
    // Test switch MKW_TEST_JUMP_PAGE=<page id> (with MKW_TEST_MENU_PLAYERS and MKW_BOOT_SECTION):
    // straight on to that page of the section, to look at it without controllers.
    static const uint32_t s_jump = [] {
        const char* v = std::getenv("MKW_TEST_JUMP_PAGE");
        return v != nullptr ? static_cast<uint32_t>(std::strtoul(v, nullptr, 10)) : 0u;
    }();
    static bool s_jumped = false;
    if (s_jump != 0 && !s_jumped) {
        s_jumped = true;
        const uint32_t mgr = Memory::Read32(MKW_GADDR(809C1E38));
        const uint32_t section = IsGuestPointer(mgr) ? Memory::Read32(mgr) : 0;
        const uint32_t target = IsGuestPointer(section) ? Memory::Read32(section + 8 + s_jump * 4) : 0;
        if (IsGuestPointer(target)) {
            g_testJumpPage = s_jump; // once the page is up (RegisterPad_AfterControlUpdate)
            g_testJumped = true;     // (the wait for players 5-8 to press A would hold it)
        } else {
            RT_LOGF("eight-view", "test: page %u is not in this section%c", s_jump, 10);
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80603B90, RegisterPad_OnActivate_80603b90, "RegisterPad_OnActivate_80603b90");

// SectionPad::ResetAllPads(sectionPad) (USA 0x805EBC8C): every controller id cleared (the title screen,
// ConfirmPads' Reset): players 5-8 have to join again too.
extern "C" void SectionPad_ResetAllPads_8061bcc8(CpuContext* ctx) {
    g_extrasRegistered = {};
    g_connect.joined = {};
    g_connect.claimed = {};
    MKW_GUEST_NEXT(8061BCC8)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8061BCC8, SectionPad_ResetAllPads_8061bcc8, "SectionPad_ResetAllPads_8061bcc8");

// Pages::RegisterPad::OnInit(page) (USA 0x805DF0C4): in a 5-8 player game the Wii Remote pairing
// panel on the right ("Add a Wii Remote", +804, and the 4 remotes, +1176: 4 x 376) is hidden, so
// the 8 boxes can use the whole width. (Pairing a Wii Remote still works with the S button.)
namespace {
constexpr uint32_t kRegisterPadPairTitle = 804;
constexpr uint32_t kRegisterPadRemotes = 1176;
constexpr uint32_t kConnectControllerSize = 376;
constexpr uint32_t kPaneFlags = 0xBB; // nw4r::lyt::Pane: bit 0 visible
void HidePairingPanel(uint32_t page) {
    for (uint32_t k = 0; k < 5; ++k) {
        const uint32_t control = k == 0 ? page + kRegisterPadPairTitle : page + kRegisterPadRemotes + (k - 1) * kConnectControllerSize;
        const uint32_t root = Memory::Read32(control + kCtrlRoot);
        if (IsGuestPointer(root)) {
            Memory::Write8(root + kPaneFlags, static_cast<uint8_t>(Memory::Read8(root + kPaneFlags) & ~1u));
        }
    }
}
uint32_t g_registerPadPage = 0;
} // namespace

extern "C" void RegisterPad_OnInit_806039a4(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(806039A4)(ctx);
    g_registerPadPage = ExtraPlayers() > 0 ? page : 0;
    if (g_registerPadPage != 0 && std::getenv("MKW_EIGHT_VIEW_HIDE_PAIRING") != nullptr) {
        HidePairingPanel(page);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x806039A4, RegisterPad_OnInit_806039a4, "RegisterPad_OnInit_806039a4");

// Pages::ConfirmPads' OK button handler (USA 0x805E0980; names.tsv has OK and Reset swapped, checked
// against the page's handler table: 0x805E0924 is Reset, which clears every pad and asks again). The
// game goes straight to OK / Reset when players 1-4's controllers are still registered from before
// (vanilla keeps them until the title screen). Players 5-N join there too, by pressing A, and OK waits.
extern "C" void ConfirmPads_OnOkButtonClick_80605260(CpuContext* ctx) {
    bool all = true;
    for (uint32_t i = 0; i < g_connect.extras; ++i) {
        all &= g_connect.joined[i];
    }
    if (!all && IsGuestPointer(g_connect.page)) {
        RT_LOGF("eight-view", "menu: OK waits for players 5-%u to press A%c", 4 + g_connect.extras, 10);
        return;
    }
    MKW_GUEST_NEXT(80605260)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80605260, ConfirmPads_OnOkButtonClick_80605260, "ConfirmPads_OnOkButtonClick_80605260");

// Pages::RegisterPad::AfterControlUpdate(page) (USA 0x805DF2C4): it moves on (Page::EndState with
// next state 0) once players 1-4's slots are filled; with players 5-N not all in yet, that is held
// back until they are.
extern "C" void RegisterPad_AfterControlUpdate_80603ba4(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    const uint8_t requested = Memory::Read8(page + kPageEndRequested);
    const uint32_t next = Memory::Read32(page + kPageNextState);
    const uint32_t delay = Memory::Read32(page + kPageEndDelay);
    MKW_GUEST_NEXT(80603BA4)(ctx);
    if (g_testJumpPage == 107 && !PAD_HLE_TestPadsActive() && !g_testJumpFromRegister &&
        Memory::Read32(page + kPageState) == 4) {
        const CpuContext saved = *ctx;
        ctx->gpr[3] = page;
        ctx->gpr[4] = g_testJumpPage;
        ctx->fpr[1].d = 0.0;
        MKW_GUEST_NEXT(8083761C)(ctx); // Menu::LoadNextPageWithDelayById
        *ctx = saved;
        RT_LOGF("eight-view", "test: jumped to page %u%c", g_testJumpPage, 10);
        g_testJumpFromRegister = true; // (once; ConfirmPads may still come, see TestJumpFromConfirmPads)
        return;
    }
    if (page == g_registerPadPage && std::getenv("MKW_EIGHT_VIEW_HIDE_PAIRING") != nullptr) {
        HidePairingPanel(page); // (the Wii Remote panel is back by default: the 8 boxes fit on the left)
    }
    if (g_testJumped || g_connect.extras == 0 || !IsGuestPointer(g_connect.page) || Memory::Read32(page + kPageState) != 4) {
        return;
    }
    bool all = true;
    for (uint32_t i = 0; i < g_connect.extras; ++i) {
        all &= g_connect.joined[i];
    }
    if (!all && requested == 0 && Memory::Read8(page + kPageEndRequested) != 0 &&
        Memory::Read32(page + kPageNextState) == 0) {
        Memory::Write8(page + kPageEndRequested, requested);
        Memory::Write32(page + kPageNextState, next);
        Memory::Write32(page + kPageEndDelay, delay);
        // The instruction line, as the game's for players 2-4 (message 2502 + player): "Press the A
        // Button on the fifth player's controller."
        uint32_t waiting = 0;
        while (waiting < g_connect.extras && g_connect.joined[waiting]) {
            ++waiting;
        }
        // Set when it changes (the game clears the line when player 4 joins, before this runs).
        if (waiting != g_connect.prompted) {
            g_connect.prompted = waiting;
            char line[96];
            std::snprintf(line, sizeof(line), "Press the A Button on the %s player's controller.", Ordinal(5 + waiting));
            const CpuContext saved = *ctx;
            const uint32_t control = page + kRegisterPadInstruction;
            const uint32_t message = CustomMessage(kInstructionStyleMessage, line);
            ctx->gpr[3] = control;
            ctx->gpr[4] = message;
            ctx->gpr[5] = 0;
            MKW_GUEST_FUNC(807E9A38)(ctx); // CtrlMenuInstructionText::SetMessage, as the game's own
            *ctx = saved;
            RT_LOGF("eight-view", "menu: instruction line for player %u (message %08X)%c", 5 + waiting, message, 10);
        }
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            RT_LOGF("eight-view", "menu: players 1-4 are in; waiting for players 5-%u%c", 4 + g_connect.extras, 10);
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80603BA4, RegisterPad_AfterControlUpdate_80603ba4, "RegisterPad_AfterControlUpdate_80603ba4");

// ---- Colours of players 5-8's boxes ----------------------------------------------------------------
// A box's player colour comes from its "color_change" animation, which has players 1-4's colours
// only (and white for the reconnect window of the extra slot), so players 5-8's boxes are loaded
// with 1-4's and recoloured each time they're drawn (the animation is applied just before, in
// LayoutUIControl::Draw), as the results rows are. Which colours are player colours is learned once
// from the connect screen: those that differ between player 1's and player 2's box. The same map
// recolours the reconnect window (same layout, common_w055_message_connect) when a pad 5-8 holds it.
int32_t EightViewBorrowedSlotPad(); // eight_view_mode.cpp: the pad 5-8 (0-3) in SectionPad slot 4, or -1
namespace {
constexpr uint32_t kCtrlRootPane = 0xBC;   // LayoutUIControl: root nw4r::lyt::Pane
constexpr uint32_t kPaneMaterial = 0x28;   // nw4r::lyt::Pane: Material*
constexpr uint32_t kMatTevColours = 0x10;  // Material: 3 x GXColorS10 (s16 RGBA)
constexpr uint32_t kMatKColours = 0x28;    // 4 x GXColor (u8 RGBA)
constexpr uint32_t kPadControlPlayer = 372;

struct ColourSpot {
    uint32_t pane;   // index in the pane tree
    uint8_t kind;    // 0 material TEV colour (s16), 1 material K colour (u8), 2 vertex colour (u8)
    uint8_t index;
    int rgb[3];      // player 1's colour there
};
std::vector<ColourSpot> g_colourMap;
size_t g_colourMapPanes = 0;

uint32_t SpotAddress(uint32_t pane, uint8_t kind, uint8_t index) {
    if (kind == 2) {
        const uint32_t vtx = EightViewVtxColourOffset(pane);
        return vtx != 0 ? pane + vtx + index * 4u : 0u;
    }
    const uint32_t mat = Memory::Read32(pane + kPaneMaterial);
    if (!IsGuestPointer(mat)) {
        return 0;
    }
    return kind == 0 ? mat + kMatTevColours + index * 8u : mat + kMatKColours + index * 4u;
}

int ReadComponent(uint32_t addr, uint8_t kind, uint32_t k) {
    return kind == 0 ? std::clamp(static_cast<int>(static_cast<int16_t>(Memory::Read16(addr + k * 2))), 0, 255)
                     : static_cast<int>(Memory::Read8(addr + k));
}

void WriteComponent(uint32_t addr, uint8_t kind, uint32_t k, int v) {
    v = std::clamp(v, 0, 255);
    if (kind == 0) {
        Memory::Write16(addr + k * 2, static_cast<uint16_t>(v));
    } else {
        Memory::Write8(addr + k, static_cast<uint8_t>(v));
    }
}

// The player-colour spots, from player 1's and 2's boxes on the connect screen.
void LearnColourMap(uint32_t one, uint32_t two) {
    std::vector<uint32_t> a, b;
    EightViewCollectPanes(Memory::Read32(one + kCtrlRootPane), a);
    EightViewCollectPanes(Memory::Read32(two + kCtrlRootPane), b);
    if (a.empty() || a.size() != b.size()) {
        return;
    }
    g_colourMap.clear();
    for (uint32_t i = 0; i < a.size(); ++i) {
        for (uint8_t kind = 0; kind < 3; ++kind) {
            const uint8_t count = kind == 0 ? 3 : 4;
            for (uint8_t c = 0; c < count; ++c) {
                const uint32_t pa = SpotAddress(a[i], kind, c);
                const uint32_t pb = SpotAddress(b[i], kind, c);
                if (pa == 0 || pb == 0 || pa == pb) {
                    continue;
                }
                ColourSpot spot{i, kind, c, {}};
                bool differs = false;
                for (uint32_t k = 0; k < 3; ++k) {
                    spot.rgb[k] = ReadComponent(pa, kind, k);
                    differs |= spot.rgb[k] != ReadComponent(pb, kind, k);
                }
                if (differs) {
                    g_colourMap.push_back(spot);
                }
            }
        }
    }
    g_colourMapPanes = a.size();
    RT_LOGF("eight-view", "menu: %u player-colour spots in a connect box%c", static_cast<uint32_t>(g_colourMap.size()), 10);
}

// Gives a box (connect box or reconnect window) player 5+slot's colour. ownShade: keep the box's
// own shade of the colour (a connect box, loaded in a player 1-4 colour); else player 1's colour
// is the base (the reconnect window, which is white).
void RecolourBox(uint32_t box, int slot, bool ownShade) {
    std::vector<uint32_t> panes;
    EightViewCollectPanes(Memory::Read32(box + kCtrlRootPane), panes);
    if (panes.size() != g_colourMapPanes) {
        return;
    }
    for (const ColourSpot& spot : g_colourMap) {
        const uint32_t addr = SpotAddress(panes[spot.pane], spot.kind, spot.index);
        if (addr == 0) {
            continue;
        }
        float rgb[3];
        for (uint32_t k = 0; k < 3; ++k) {
            rgb[k] = static_cast<float>(ownShade ? ReadComponent(addr, spot.kind, k) : spot.rgb[k]);
        }
        EightViewRetint(rgb[0], rgb[1], rgb[2], slot);
        for (uint32_t k = 0; k < 3; ++k) {
            WriteComponent(addr, spot.kind, k, static_cast<int>(rgb[k] + 0.5f));
        }
    }
}
} // namespace

int32_t ConnectBoxPlayerOf(uint32_t control); // below
void PointSlot4AtGridFor(int32_t player);        // below
void EightViewMenuBeforeLayoutDraw(uint32_t control) {
    if (!IsGuestPointer(control)) {
        return;
    }

    if (g_connect.extras != 0 && IsGuestPointer(g_connect.page)) {
        for (uint32_t i = 0; i < g_connect.extras; ++i) {
            if (g_connect.box[i] == control) {
                if (g_colourMap.empty()) {
                    const uint32_t one = g_connect.page + kRegisteredBoxes;
                    LearnColourMap(one, one + kPadControlSize);
                }
                RecolourBox(control, static_cast<int>(i), true);
                return;
            }
        }
    }
    // The reconnect window of SectionPad slot 4 (a PadControl with player index 4) while a pad 5-8
    // holds the slot.
    if (g_padControlVtable != 0 && !g_colourMap.empty() && Memory::Read32(control) == g_padControlVtable &&
        Memory::Read32(control + kPadControlPlayer) == 4) {
        const int32_t pad = EightViewBorrowedSlotPad();
        if (pad >= 0 && pad < 4) {
            RecolourBox(control, pad, false);
        }
    }
}

// ---- Custom texts: the BMG lookups (called first by eight_view_mode.cpp's hooks) ----------------
// BMGHolder::GetMsgId(holder, id) -> index.
bool EightViewMenuGetMsgId(CpuContext* ctx) {
    const uint32_t message = ctx->gpr[4];
    const bool positive = message >= kCustomMessageBase + kPositiveIdFlag;
    const uint32_t plain = positive ? message - kPositiveIdFlag : message;
    if (plain < kCustomMessageBase || plain >= kCustomMessageBase + g_customCount) {
        return false;
    }
    const uint32_t k = plain - kCustomMessageBase;
    ctx->gpr[4] = g_customTexts[k].styleMessage;
    MKW_GUEST_NEXT(805F8C88)(ctx);
    const int32_t index = static_cast<int32_t>(ctx->gpr[3]);
    static uint32_t s_logged = 0;
    if (s_logged < 4) {
        ++s_logged;
        RT_LOGF("eight-view", "menu: custom text %u looked up (style index %d)%c", k, index, 10);
    }
    ctx->gpr[3] = index < 0 ? 0xFFFFFFFFu
                            : (positive ? kPositiveIndexTag : kCustomIndexTag) | (static_cast<uint32_t>(index) << 8) | k;
    return true;
}

bool IsCustomIndex(uint32_t index) {
    return (index & 0xC0000000u) == kCustomIndexTag || (index & 0xF0000000u) == kPositiveIndexTag;
}

// BMGHolder::GetMessageById(holder, index) -> UTF-16 text.
bool EightViewMenuGetMessageById(CpuContext* ctx) {
    const uint32_t index = ctx->gpr[4];
    if (!IsCustomIndex(index)) {
        return false;
    }
    const uint32_t k = index & 0xFFu;
    if (g_customBuffer == 0) {
        const CpuContext saved = *ctx;
        MKW_GUEST_FUNC(80008E84)(ctx); // RKSystem::GetStaticInstance
        const uint32_t heap = Memory::Read32(ctx->gpr[3] + 100); // system heap
        ctx->gpr[3] = kCustomSlots * kCustomSlotBytes;
        ctx->gpr[4] = 4;
        ctx->gpr[5] = heap;
        MKW_GUEST_FUNC(80229814)(ctx); // EGG::Heap::Alloc
        g_customBuffer = IsGuestPointer(ctx->gpr[3]) ? ctx->gpr[3] : 0;
        *ctx = saved;
    }
    if (g_customBuffer == 0 || k >= g_customCount) {
        ctx->gpr[4] = (index & kCustomStyleMask) >> 8;
        MKW_GUEST_NEXT(805F8CF0)(ctx);
        return true;
    }
    const uint32_t out = g_customBuffer + k * kCustomSlotBytes;
    const auto& text = g_customTexts[k].text;
    uint32_t i = 0;
    for (; text[i] != 0 && i < kCustomSlotBytes / 2 - 1 && i + 1 < text.size(); ++i) {
        Memory::Write16(out + i * 2, text[i]);
    }
    Memory::Write16(out + i * 2, 0);
    ctx->gpr[3] = out;
    return true;
}

// BMGHolder::GetFontIndex(holder, index): the style message's.
bool EightViewMenuGetFontIndex(CpuContext* ctx) {
    const uint32_t index = ctx->gpr[4];
    if (!IsCustomIndex(index)) {
        return false;
    }
    ctx->gpr[4] = (index & kCustomStyleMask) >> 8;
    MKW_GUEST_NEXT(805F8D2C)(ctx);
    return true;
}


// ---- The 4x2 player grid in each connect box -------------------------------------------------------
// A box's controller icon is message 9502 (PadControl::UpdateFromParams -> LayoutUIControl::
// SetMessage with a Text::Info holding the box's player at +120): its escape 0x14 is drawn, at each
// draw, as a character of the indicator font: colour set 0xF108 + 8 * slot, bar from SectionPad
// slot <slot>'s controller id (0-3 Wii Remote channel, 4-7 GameCube channel). eight_view_mode.cpp
// turns the white set (slot 4, codes 0xF128-0xF12F) into the 4x2 grids of players 1-8, as on the
// reconnect screen. So in a 5-8 player game each box's icon is set again with slot 4, and slot 4's id
// made, just for that, the one whose bar is that box's player (slot 4 is the extra controller's, not
// used by a local multiplayer menu); it is put back when the section ends.
uint16_t EightViewIndicatorGrids(CpuContext* ctx, uint32_t control); // eight_view_mode.cpp
namespace {
constexpr uint32_t kTextInfoSize = 0xD0;
constexpr uint32_t kTextInfoSlot = 120;
constexpr uint32_t kTextInfoFlag = 192;
constexpr uint32_t kPadControlFlag = 380;
constexpr uint32_t kSectionPadSlot4Id = 0x34 + 4 + 4 * 16; // SectionMgr: SectionPad slot 4 current id
bool g_slot4Saved = false;
uint32_t g_slot4SavedId = 0;
bool g_settingGridIcon = false;

// The controller id whose bar in the white set is player <player>'s grid.
uint32_t GridIconId(uint32_t player) {
    return player < 4 ? (((player + 1u) << 8) | 0x11u) : (((player - 3u) << 8) | 0x24u);
}

int32_t ConnectBoxPlayer(uint32_t control) {
    if (g_connect.extras == 0 || !IsGuestPointer(g_connect.page)) {
        return -1;
    }
    for (uint32_t k = 0; k < 4; ++k) {
        if (control == g_connect.page + kRegisteredBoxes + k * kPadControlSize) {
            return static_cast<int32_t>(k);
        }
    }
    for (uint32_t i = 0; i < g_connect.extras; ++i) {
        if (control == g_connect.box[i]) {
            return static_cast<int32_t>(4 + i);
        }
    }
    return -1;
}

void PointSlot4AtGrid(uint32_t player) {
    const uint32_t mgr = Memory::Read32(MKW_GADDR(809C1E38));
    if (!IsGuestPointer(mgr)) {
        return;
    }
    if (!g_slot4Saved) {
        g_slot4Saved = true;
        g_slot4SavedId = Memory::Read32(mgr + kSectionPadSlot4Id);
    }
    Memory::Write32(mgr + kSectionPadSlot4Id, GridIconId(player));
}
} // namespace

// After LayoutUIControl::SetMessage(box, 9502, info) (eight_view_mode.cpp): set again with slot 4.
void EightViewMenuAfterPadIcon(CpuContext* ctx, uint32_t control) {
    if (g_settingGridIcon) {
        return;
    }
    const int32_t player = ConnectBoxPlayer(control);
    if (player < 0 || EightViewIndicatorGrids(ctx, control) == 0) {
        return;
    }
    const CpuContext saved = *ctx;
    const uint32_t info = ((ctx->gpr[1] - 0x400u) & ~0xFu);
    ctx->gpr[1] = info - 0x100u;
    ctx->gpr[3] = info;
    MKW_GUEST_FUNC(805CD94C)(ctx); // Text::Info::__ct
    Memory::Write32(info + kTextInfoSlot, 4);
    Memory::Write8(info + kTextInfoFlag, Memory::Read8(control + kPadControlFlag));
    // The escape 0x14 picks its bar from SectionPad slot <info slot>'s id while the message is set
    // (Text::PaneHandler::SetMessage, USA 0x805C1B10), so slot 4 holds this player's id just now.
    PointSlot4AtGrid(static_cast<uint32_t>(player));
    ctx->gpr[3] = control;
    ctx->gpr[4] = 9502;
    ctx->gpr[5] = info;
    g_settingGridIcon = true;
    MKW_GUEST_NEXT(8063DDB4)(ctx); // LayoutUIControl::SetMessage
    g_settingGridIcon = false;
    *ctx = saved;
}

void EightViewMenuForgetCharacterMarks(); // below: the section's pages go, and their marks
// SectionMgr::ExitSection (eight_view_picks.cpp's hook): slot 4's id back.
void EightViewMenuSectionExit() {
    if (g_slot4Saved) {
        const uint32_t mgr = Memory::Read32(MKW_GADDR(809C1E38));
        if (IsGuestPointer(mgr)) {
            Memory::Write32(mgr + kSectionPadSlot4Id, g_slot4SavedId);
        }
        g_slot4Saved = false;
    }
    g_connect = {};
    EightViewMenuForgetCharacterMarks();
}

int32_t ConnectBoxPlayerOf(uint32_t control) { return ConnectBoxPlayer(control); }
void PointSlot4AtGridFor(int32_t player) { PointSlot4AtGrid(static_cast<uint32_t>(player)); }

// LayoutUIControl::Draw(control, pass) (eight_view_mode.cpp's hook, before the game's): nothing to do
// for now (kept for draw-time changes to the connect boxes).
void EightViewMenuBeforeControlDraw(uint32_t control) {
    (void)control;
}
void EightViewMenuAfterControlDraw(uint32_t control) {
    (void)control;
}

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
    std::array<uint32_t, 4> tag{};
    std::array<int32_t, 4> shownCharacter{-1, -1, -1, -1};
    uint32_t modelName = 0;              // DriverModelControl::Load's control name, captured
    std::array<uint32_t, 4> model{};     // players 5-8's 3D model controls
    std::array<int32_t, 4> modelCharacter{-1, -1, -1, -1};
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
bool MenuModelsForExtras() {
    // On unless MKW_EIGHT_VIEW_MENU_MODELS=0 (players 5-8's second bank of model slots, below).
    static const bool s_on = std::getenv("MKW_EIGHT_VIEW_MENU_MODELS") == nullptr ||
                             std::strcmp(std::getenv("MKW_EIGHT_VIEW_MENU_MODELS"), "0") != 0;
    return s_on;
}

void BuildExtraModels(CpuContext* ctx, uint32_t page) {
    if (!MenuModelsForExtras()) {
        return;
    }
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
        ctx->gpr[5] = i; // placed as player 1+i's (its layout variant), moved below
        MKW_GUEST_FUNC(805F32DC)(ctx); // DriverModelControl::Load
        Memory::Write8(control + kDriverModelSlot, static_cast<uint8_t>(i)); // slot i of players 5-8's manager
        const uint32_t above = models + i * kDriverModelSize; // player 1+i's
        const float x0 = Memory::ReadFloat32(above + kControlPos);
        const float y = Memory::ReadFloat32(above + kControlPos + 4);
        const float scale = ModelPairLook().scale;
        const float sx = Memory::ReadFloat32(above + kControlPos + 0xC) * scale;
        const float sy = Memory::ReadFloat32(above + kControlPos + 0x10) * scale;
        SetPos(control, x0, y, sx, sy); // (then placed by the 8-player layout)
        g_names.model[i] = control;
    }
    *ctx = saved;
    RT_LOGF("eight-view", "menu: models for players 5-%u%c", 4 + extras, 10);
}

void SetModel(CpuContext* ctx, uint32_t i, uint32_t character) {
    const uint32_t control = g_names.model[i];
    if (!IsGuestPointer(control) || g_names.modelCharacter[i] == static_cast<int32_t>(character)) {
        return;
    }
    g_names.modelCharacter[i] = static_cast<int32_t>(character);
    const CpuContext saved = *ctx;
    ctx->gpr[3] = control;
    ctx->gpr[4] = character;
    EightViewMenuModelsB(true); // the request goes to players 5-8's model manager
    MKW_GUEST_FUNC(805F3494)(ctx); // DriverModelControl::RequestModel
    EightViewMenuModelsB(false);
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
        Memory::Write32(tag + kCharaNamePlayer, 4 + i);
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
        MKW_GUEST_FUNC(805C2C60)(ctx); // ControlLoader::Load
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
    RT_LOGF("eight-view", "menu: name tags for players 5-%u%c", 4 + extras, 10);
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
    std::array<Place, 4> baseTag{}; // players 1-4's name tags as built
    std::array<uint32_t, 8> modelPane{}; // each model control's model_null pane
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
    if (p < 4) {
        const uint32_t names = Memory::Read32(page + kCharSelectNames);
        return IsGuestPointer(names) ? names + p * kCharaNameSize : 0;
    }
    return g_names.tag[p - 4];
}
uint32_t ModelControl(uint32_t page, uint32_t p) {
    if (p < 4) {
        const uint32_t models = Memory::Read32(page + kCharSelectModels);
        return IsGuestPointer(models) ? models + p * kDriverModelSize : 0;
    }
    return g_names.model[p - 4];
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
    for (uint32_t p = 0; p < 4; ++p) {
        g_layout.baseTag[p] = ReadPlace(TagControl(page, p));
    }
    g_layout.ready = g_layout.baseTag[0].set && g_layout.baseTag[1].set;
}

void ApplyEightLayout(CpuContext* ctx, uint32_t page) {
    if (!g_layout.ready || page != g_layout.page || !InFiveToEightMenus()) {
        return;
    }
    const uint32_t players = 4 + ExtraPlayers();
    const EightViewLayoutTuning& tuning = EightViewLayoutTuningNow();
    const Place& left = g_layout.baseTag[0];
    const Place& right = g_layout.baseTag[1];
    for (uint32_t p = 0; p < players && p < 8; ++p) {
        EightViewRow row;
        if (!EightViewColumnRow(players, p, left.x, right.x, row)) {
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
    ctx->gpr[4] += (MenuModelsForExtras() ? 2u : 1u) * ExtraPlayers(); // a name tag (and a model) each
    return true;
}

// Pages::CharacterSelect::OnInit(page) (USA 0x80822AFC).
// Whether the menus are in a 5-8 player game's multiplayer section: the pick (or test switch), and the
// game's own menu player count 4 (a 1-player section reached with a 5-8 pick, e.g. by the test
// switch, gets nothing of this).
bool InFiveToEightMenus() {
    const uint32_t mgr = Memory::Read32(MKW_GADDR(809C1E38));
    const uint32_t params = IsGuestPointer(mgr) ? Memory::Read32(mgr + 0x98) : 0;
    return ExtraPlayers() > 0 && IsGuestPointer(params) && Memory::Read32(params + 292) == 4;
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
// picked too; their characters go to racers 5-8 (eight_view_picks.cpp), whose own round then skips
// its character page. Mii characters are for players 1-4.
namespace {
constexpr uint32_t kPageCharacterSelect = 107;
constexpr uint32_t kCharSelectGrid = 1732;
constexpr uint32_t kGridButtonCount = 428;
constexpr uint32_t kGridButtons = 432;
constexpr uint32_t kGridButtonSize = 608;
constexpr uint32_t kButtonCharacter = 576;
constexpr uint32_t kFirstMiiCharacter = 24;
constexpr uint8_t kHoverAlpha = 180, kPickedAlpha = 255;

struct ExtraCursor {
    int32_t button = -1;
    bool picked = false;
    uint32_t character = 0;
    bool aHeld = false, bHeld = false;
    int32_t shown = -1;  // the button last shown as this player's
    bool stacked = false; // started on a button someone is on: not shown until the first move (as 2-4)
    uint32_t dirBits = 0;          // direction held (1 up, 2 down, 4 right, 8 left)
    int32_t held = -1;             // updates a direction has been held (-1 none)
    bool aLocked = false, bLocked = false; // held through a move: not counted until released
};
struct CharacterScreen {
    uint32_t page = 0;
    uint32_t grid = 0;
    std::array<ExtraCursor, 4> cursor{};
    bool holding = false;  // the page's own "next page" call is held back
    uint32_t heldNext = 0; // its page id
    double heldDelay = 0.0;
    std::array<uint32_t, 4> lastPick{}; // remembered between visits (cursor start)
    std::array<bool, 4> hasLastPick{};
};
CharacterScreen g_chars;

uint32_t GridButton(int32_t index) {
    return Memory::Read32(g_chars.grid + kGridButtons) + static_cast<uint32_t>(index) * kGridButtonSize;
}
uint32_t GridCount() {
    const uint32_t n = Memory::Read32(g_chars.grid + kGridButtonCount);
    return n <= 64 ? n : 0;
}
bool Selectable(int32_t index) {
    const uint32_t button = GridButton(index);
    if (Memory::Read32(button + kButtonCharacter) >= kFirstMiiCharacter) {
        return false;
    }
    const uint32_t root = Memory::Read32(button + kCtrlRootPane);
    return IsGuestPointer(root) && (Memory::Read8(root + 0xBB) & 1u) != 0;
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
    if (std::getenv("MKW_TEST_NO_VOICE") != nullptr) {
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
    if (std::getenv("MKW_TEST_NO_POSE") != nullptr) {
        return;
    }
    EightViewMenuModelsB(true);
    const uint32_t mgr = Memory::Read32(MKW_GADDR(809C1988));
    const uint32_t drivers = IsGuestPointer(mgr) ? Memory::Read32(mgr + 20) : 0;
    const uint32_t model = IsGuestPointer(drivers) ? Memory::Read32(drivers + 24 + i * 12) : 0;
    if (IsGuestPointer(model)) {
        const CpuContext saved = *ctx;
        ctx->gpr[3] = model;
        ctx->gpr[4] = i;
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
    const uint32_t players = page != 0 ? std::min<uint32_t>(Memory::Read32(page + 2308), 4u) : 4u;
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
// UIControl::PlaySound(control, sound, player) (USA 0x8060C32C), player 1-4's table for 5-8.
void ButtonSound(CpuContext* ctx, int32_t index, uint32_t sound, uint32_t extra) {
    if (sound == 0 || sound > 0x1000) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = GridButton(index);
    ctx->gpr[4] = sound;
    ctx->gpr[5] = extra;
    MKW_GUEST_FUNC(8063D74C)(ctx);
    *ctx = saved;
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
        if (!g_chars.cursor[i].picked) {
            return false;
        }
    }
    return true;
}

void ReleaseHeldNext(CpuContext* ctx) {
    if (!g_chars.holding) {
        return;
    }
    g_chars.holding = false;
    const CpuContext saved = *ctx;
    ctx->gpr[3] = g_chars.page;
    ctx->gpr[4] = g_chars.heldNext;
    ctx->fpr[1].d = g_chars.heldDelay;
    MKW_GUEST_NEXT(8083761C)(ctx); // Menu::LoadNextPageWithDelayById, as the page asked
    *ctx = saved;
    RT_LOGF("eight-view", "menu: players 5-%u have picked; the character select moves on%c", 4 + ExtraPlayers(), 10);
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

void UpdateExtraCursors(CpuContext* ctx) {
    const uint32_t extras = ExtraPlayers();
    for (uint32_t i = 0; i < extras; ++i) {
        ExtraCursor& c = g_chars.cursor[i];
        PADStatus status{};
        bool there = PAD_HLE_ExtraStatus(i, &status) && status.err == PAD_ERR_NONE;
        // A controller already playing as one of players 1-4 isn't player 5+i's as well (players 5-8
        // fall back to F10's saved controllers when nobody joined; that one may be on a port).
        const int32_t index = PAD_HLE_GetExtraPadIndex(i);
        for (uint32_t port = 0; there && index >= 0 && port < 4; ++port) {
            there = PortPadIndex(port) != index;
        }
        const uint16_t b = there ? status.button : 0;
        const bool a = (b & PAD_BUTTON_A) != 0, back = (b & PAD_BUTTON_B) != 0;
        ShowExtraModel(i, there);
        if (!there) {
            // As for players 2-4 without a controller: no cursor (the button left), no model.
            if (c.button >= 0 && c.shown >= 0) {
                const int32_t old = c.button;
                c.button = -1;
                UntintButton(ctx, old);
            }
            c.button = -1;
            c.shown = -1;
            c.picked = false;
            continue;
        }
        // Direction bits as the game reads them: the D-pad if any of it is down, else the stick.
        uint32_t dirBits = 0;
        if (b & (PAD_BUTTON_UP | PAD_BUTTON_DOWN | PAD_BUTTON_LEFT | PAD_BUTTON_RIGHT)) {
            dirBits |= (b & PAD_BUTTON_UP) ? 1u : (b & PAD_BUTTON_DOWN) ? 2u : 0u;
            dirBits |= (b & PAD_BUTTON_RIGHT) ? 4u : (b & PAD_BUTTON_LEFT) ? 8u : 0u;
        } else if (there) {
            const int32_t on = 40, hold = 30; // pressed past 40, held while past 30
            const bool wasUp = (c.dirBits & 1u) != 0, wasDown = (c.dirBits & 2u) != 0;
            const bool wasRight = (c.dirBits & 4u) != 0, wasLeft = (c.dirBits & 8u) != 0;
            if (status.stickY > (wasUp ? hold : on)) dirBits |= 1u;
            else if (status.stickY < -(wasDown ? hold : on)) dirBits |= 2u;
            if (status.stickX > (wasRight ? hold : on)) dirBits |= 4u;
            else if (status.stickX < -(wasLeft ? hold : on)) dirBits |= 8u;
        }
        if (c.button < 0 || !Selectable(c.button)) {
            // As players 2-4 start (CtrlMenuCharacterSelect::InitSelf): on their last picked
            // character, else on the one the game starts a player who hasn't picked on (player 2's
            // SectionParams +300 + 4). On a button someone is already on, the cursor isn't shown until
            // its first move, as the game's own players stacked on one button.
            uint32_t start = 0;
            if (g_chars.hasLastPick[i]) {
                start = g_chars.lastPick[i];
            } else {
                const uint32_t sectionMgr = Memory::Read32(MKW_GADDR(809C1E38));
                const uint32_t params = IsGuestPointer(sectionMgr) ? Memory::Read32(sectionMgr + 0x98) : 0;
                start = IsGuestPointer(params) ? Memory::Read32(params + 300 + 4) : 0;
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
        }
        // Held direction: a move on the first frame, then every 15 (the count runs on while any
        // direction is held, as the game's does).
        bool moved = false;
        if (dirBits == 0) {
            c.held = -1;
        } else {
            c.held = c.held < 0 ? 0 : c.held + 1;
            if (!c.picked && (c.held == 0 || (c.held >= 15 && c.held % 15 == 0))) {
                const int32_t next = Neighbour(c.button, dirBits, static_cast<int32_t>(i));
                if (next >= 0) {
                    const int32_t old = c.button;
                    const bool wasStacked = c.stacked;
                    c.button = next;
                    c.stacked = false;
                    if (!wasStacked) {
                        UntintButton(ctx, old);
                    }
                    moved = true;
                    c.aLocked = c.aLocked || a; // A and B count again once released
                    c.bLocked = c.bLocked || back;
                    ButtonSound(ctx, c.button, 7, i); // as PushButton::HandleSelect
                }
            }
        }
        c.dirBits = dirBits;
        if (c.stacked) {
            ShowExtraModel(i, false);
            c.aHeld = a;
            c.bHeld = back;
            continue; // not shown, can't pick until it moves off the shared button
        }
        if (!a) c.aLocked = false;
        if (!back) c.bLocked = false;
        if (!moved) { // the frame a cursor moves, its other actions wait (as the game's)
            if (a && !c.aHeld && !c.aLocked && !c.picked) {
                c.picked = true;
                c.character = Memory::Read32(GridButton(c.button) + kButtonCharacter);
                g_chars.lastPick[i] = c.character;
                g_chars.hasLastPick[i] = true;
                ButtonSound(ctx, c.button, Memory::Read32(GridButton(c.button) + 592), i); // its click sound
                // As PushButton::HandleClick: the click animations (groups 2 and 3), and the model
                // "decided" as OnButtonDriverClick sets it.
                PlayGroupAnim(ctx, GridButton(c.button), 2, 0);
                PlayGroupAnim(ctx, GridButton(c.button), 3, 0);
                SwitchExtraModel(ctx, i, 1);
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
                PlayPickVoice(ctx, c.character, i & 3u);
                RT_LOGF("eight-view", "menu: player %u picks character %u%c", 5 + i, c.character, 10);
            } else if (back && !c.bHeld && !c.bLocked && c.picked) {
                c.picked = false;
                ButtonSound(ctx, c.button, 6, i); // as the page's B
                SwitchExtraModel(ctx, i, 0);
                ShowPickedOk(ctx, GridButton(c.button), false);
            }
        }
        c.aHeld = a;
        c.bHeld = back;
        const uint32_t groups = Memory::Read32(GridButton(c.button) + kButtonAnimGroups);
        const uint32_t selectAnim = IsGuestPointer(groups) ? Memory::Read32(groups + kAnimGroupSize + 56) : 2u;
        const bool reshow = c.shown != c.button || selectAnim == 0 || selectAnim == 3; // a player 1-4 left it
        TintButton(ctx, c.button, 4 + i, c.picked ? kPickedAlpha : kHoverAlpha, reshow);
        if (c.picked) {
            // As CtrlMenuCharacterSelect::OnUpdate: the OK only once the click's group 3 animation has
            // moved on to its anim 1 (the flash first); each update, as the page's OnUpdate may hide it.
            const uint32_t clickAnim = IsGuestPointer(groups) ? Memory::Read32(groups + 3 * kAnimGroupSize + 56) : 1u;
            ShowPickedOk(ctx, GridButton(c.button), clickAnim == 1);
        }
        c.shown = c.button;
        SetNameTag(ctx, i, Memory::Read32(GridButton(c.button) + kButtonCharacter));
        SetModel(ctx, i, Memory::Read32(GridButton(c.button) + kButtonCharacter));
    }
    MarkExtraButtons();
    if (g_chars.holding && AllExtrasPicked()) {
        ReleaseHeldNext(ctx);
    }
}
} // namespace

// For eight_view_picks.cpp: players 5-8's characters from this screen (all picked), to skip the
// character page of their own round.
bool EightViewMenuExtraCharacters(std::array<uint32_t, 4>& out) {
    if (ExtraPlayers() == 0 || !IsGuestPointer(g_chars.page) || !AllExtrasPicked()) {
        return false;
    }
    for (uint32_t i = 0; i < 4; ++i) {
        out[i] = g_chars.cursor[i].character;
    }
    return true;
}

// Menu::LoadNextPageWithDelayById from the character select (eight_view_picks.cpp's hook calls in
// first): held back while players 5-8 haven't all picked. Returns whether it was held.
bool EightViewMenuHoldKartNext(CpuContext* ctx); // below: the vehicle select's way on, likewise
bool EightViewMenuHoldCharacterNext(CpuContext* ctx) {
    if (EightViewMenuHoldKartNext(ctx)) {
        return true;
    }
    const uint32_t page = ctx->gpr[3];
    if (ExtraPlayers() == 0 || page != g_chars.page || page == 0 || Memory::Read32(page + 4) != kPageCharacterSelect ||
        AllExtrasPicked()) {
        return false;
    }
    g_chars.holding = true;
    g_chars.heldNext = ctx->gpr[4];
    g_chars.heldDelay = ctx->fpr[1].d;
    RT_LOGF("eight-view", "menu: players 1-4 have picked; waiting for players 5-%u%c", 4 + ExtraPlayers(), 10);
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
    if (g_chars.page != page) {
        g_chars.lastPick = {};
        g_chars.hasLastPick = {};
    }
    g_chars.grid = page + kCharSelectGrid;
    if (g_skipPage == page) {
        UnmarkExtraButtons(); // left marked from the last visit
    }
    g_chars.page = page;
    g_chars.cursor = {};
    g_chars.holding = false;
    RT_LOGF("eight-view", "menu: character select with players 5-%u on the roster (%u buttons)%c", 4 + ExtraPlayers(),
            GridCount(), 10);
}
REGISTER_NATIVE_WRAPPER_AS(0x8083DA78, CharacterSelect_OnActivate_8083da78, "CharacterSelect_OnActivate_8083da78");

// Pages::CharacterSelect::AfterControlUpdate(page) (USA 0x8082335C): players 5-8's cursors.
extern "C" void CharacterSelect_AfterControlUpdate_8083ddbc(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(8083DDBC)(ctx);
    ApplyEightLayout(ctx, page);
    TestJumpFromCharacterSelect(ctx, page);
    if (PAD_HLE_TestPadsActive()) { // (test: the game's own players 1-4 on this page, once)
        static uint32_t s_frames = 0;
        if (++s_frames == 90) {
            const uint32_t cmm = page + 1072;
            const uint32_t sectionMgr = Memory::Read32(MKW_GADDR(809C1E38));
            const uint32_t pad = IsGuestPointer(sectionMgr) ? sectionMgr + 0x34 : 0;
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
    if (page == g_chars.page && g_chars.page != 0 && GridCount() > 0) {
        UpdateExtraCursors(ctx);
    }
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

// ---- Players 5-8's 3D models: a second bank of model slots -----------------------------------------
// The menu's models live in MenuModelMgr (64 bytes, its pointer at USA 0x809BD378). The 24 character
// models are loaded once and shared; each player has a slot pointing at one (MenuDriverModelMgr, an
// inline array of 4 slots of 12 bytes at +16: character, shown, model), a block in the ModelRenderer
// page (an inline array of 4 of 12 bytes at +84) and a 256x256 texture (TextureHolder*, array at
// MenuModelMgr +36). RendererMenu::DrawModels draws model i (MenuModelMgr::Draw(mgr, i): every model
// off, then slot i's on) into the middle of the frame buffer for each i < +33 and copies it into
// texture i; each player's model control shows its texture. The inline arrays can't grow (live fields
// follow them), so players 5-8 get a second "bank" of those slots and blocks, kept here and swapped in
// while their model controls (slots 0-3 in bank 1) request and update, and while their models are
// drawn (indexes 4-7, with 4 more textures). Players 5-8 can't be Miis, so Mii state isn't banked.
// MKW_EIGHT_VIEW_MENU_MODELS=0 leaves players 5-8 without models.
namespace {
const uint32_t kMenuModelMgrPtr = MKW_GADDR(809C1988);
constexpr uint32_t kDriverSlots = 16;    // MenuDriverModelMgr: 4 slots x 12
constexpr uint32_t kRendererBlocks = 84; // ModelRenderer page: 4 blocks x 12
constexpr uint32_t kBankBytes = 48;
constexpr uint32_t kModelRendererPage = 127;
// Kart models (study_kart_drift.md section 2): MenuKartModelMgr (MenuModelMgr +24) has 4 inline records
// of 16 bytes at +8 (+0 its 12 MenuKartModels, +4 the selected one, +8 requested, +9 loaded, +10 hidden,
// +12 type); ArchiveMgr has 4 inline AllkartArchivesLoaders of 24 at +1452 (+4 own heap, +8 load-buffer
// heap, +12 state (4 loaded), +16 character, +20 type) for its kart holders 0-3 (28 bytes each at +8).
// Players 5-8's archives go into holders 4-7 (the race's racers 5-8, free in the menus), from heaps of
// their own made while the scene is set up (its heaps refuse allocations after that).
const uint32_t kArchiveMgrPtr = MKW_GADDR(809BD738);
constexpr uint32_t kKartRecords = 8, kKartRecordBytes = 64;
constexpr uint32_t kKartLoaders = 1452, kKartLoaderBytes = 96;
constexpr uint32_t kKartHolders = 8, kKartHolderSize = 28;
constexpr uint32_t kKartHeapSize = 0xE1000, kKartBufferHeapSize = 0xC8000; // as InitAllkartArchivesLoaders
constexpr uint32_t kKartHeapMargin = 0x100000; // left in the scene heap for whatever comes later

struct ModelBank {
    uint32_t mgr = 0;          // the menu's MenuModelMgr
    uint32_t textures = 0;     // a guest array of 8 TextureHolder*: the game's 4, then players 5-8's
    uint32_t gameTextures = 0; // the game's own array (+36)
    std::array<uint8_t, kBankBytes> driver{};
    std::array<uint8_t, kBankBytes> renderer{};
    bool rendererCopied = false;
    bool in = false;
    uint32_t inRenderer = 0; // the renderer page swapped while in
    // Players 5-8's karts: their 4 kart records and 4 archive loaders (bank 1), their heaps.
    bool karts = false;
    std::array<uint8_t, kKartRecordBytes> kart{};
    std::array<uint8_t, kKartLoaderBytes> loader{};
    std::array<uint32_t, 4> kartHeap{};
    uint32_t kartBuffer = 0;
    std::array<int32_t, 4> kartCharacter{-1, -1, -1, -1}; // in holder 4+i
    std::array<uint32_t, 4> kartType{};
    bool loadingKarts = false; // bank 1's MenuKartModelMgr::Update: kart holder p is 4+p
    bool picksPut = false;     // players 5-8's earlier picks put in this bank (PutEarlierPicks)
};
ModelBank g_bank;
bool LoadExtraKart(CpuContext* ctx, uint32_t i, uint32_t character); // Part 3: player 5+i's kart archive

uint32_t ModelRendererPage() {
    const uint32_t sectionMgr = Memory::Read32(MKW_GADDR(809C1E38));
    const uint32_t section = IsGuestPointer(sectionMgr) ? Memory::Read32(sectionMgr) : 0;
    const uint32_t page = IsGuestPointer(section) ? Memory::Read32(section + 8 + kModelRendererPage * 4) : 0;
    return IsGuestPointer(page) && Memory::Read32(page + 4) == kModelRendererPage ? page : 0;
}
uint32_t DriverModels() { return g_bank.mgr != 0 ? Memory::Read32(g_bank.mgr + 20) : 0; }

template <std::size_t N>
void SwapBytes(uint32_t guest, std::array<uint8_t, N>& native) {
    for (uint32_t k = 0; k < N; ++k) {
        const uint8_t g = Memory::Read8(guest + k);
        Memory::Write8(guest + k, native[k]);
        native[k] = g;
    }
}
void SwapDriverSlots() {
    const uint32_t drivers = DriverModels();
    if (IsGuestPointer(drivers)) {
        SwapBytes(drivers + kDriverSlots, g_bank.driver);
    }
}
bool BankReady() {
    return g_bank.mgr != 0 && IsGuestPointer(g_bank.textures) && Memory::Read32(kMenuModelMgrPtr) == g_bank.mgr &&
           IsGuestPointer(DriverModels());
}

// Bank 1's kart records where players 1-4's are (and back): with the driver slots (EightViewMenuModelsB)
// and around each use while the bank is out (Draw, a reload, the end).
void SwapKartRecords() {
    const uint32_t karts = g_bank.karts && g_bank.mgr != 0 ? Memory::Read32(g_bank.mgr + 24) : 0;
    if (IsGuestPointer(karts)) {
        SwapBytes(karts + kKartRecords, g_bank.kart);
    }
}
// Bank 1's archive loaders where players 1-4's are: only around bank 1's MenuKartModelMgr::Update (the
// only reader of the loaders besides the game's own async loads for players 1-4, which never run inside
// that call).
void SwapKartLoaders() {
    const uint32_t archives = Memory::Read32(kArchiveMgrPtr);
    if (g_bank.karts && IsGuestPointer(archives)) {
        SwapBytes(archives + kKartLoaders, g_bank.loader);
    }
}
void PutBE32(uint8_t* at, uint32_t v) {
    at[0] = static_cast<uint8_t>(v >> 24);
    at[1] = static_cast<uint8_t>(v >> 16);
    at[2] = static_cast<uint8_t>(v >> 8);
    at[3] = static_cast<uint8_t>(v);
}
uint32_t GetBE32(const uint8_t* at) {
    return (uint32_t{at[0]} << 24) | (uint32_t{at[1]} << 16) | (uint32_t{at[2]} << 8) | at[3];
}
uint32_t CallHeapVirtual(CpuContext* ctx, uint32_t heap, uint32_t offset, uint32_t arg) {
    const uint32_t fn = Memory::Read32(Memory::Read32(heap) + offset);
    if (!IsGuestPointer(fn)) {
        return 0;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = heap;
    ctx->gpr[4] = arg;
    ctx->gpr[12] = fn;
    ctx->ctr = fn;
    InvokeIndirectCpu(fn, ctx);
    const uint32_t r = ctx->gpr[3];
    *ctx = saved;
    return r;
}

// From MenuModelMgr::Init (the scene still being set up, so its MEM2 heap +3224 still gives memory, as
// for the game's own kart loaders just before; GameScene::FinalizeEnter locks it after): players 5-8's
// kart heaps (0xE1000 each, as ArchiveMgr::InitAllkartArchivesLoaders makes players 1-4's) and their own
// 0xC8000 load buffer (the game's +1552 is emptied by players 1-4's async loads, which may run while ours
// waits on the disc). Bank 1's kart records start as the fresh ones Init just made, its loaders as the
// game's with these heaps.
void InitExtraKarts(CpuContext* ctx, uint32_t mgr, uint32_t extras) {
    const uint32_t karts = Memory::Read32(mgr + 24);
    const uint32_t archives = Memory::Read32(kArchiveMgrPtr);
    if (!IsGuestPointer(karts) || !IsGuestPointer(archives) || extras == 0) {
        return;
    }
    const CpuContext saved = *ctx;
    MKW_GUEST_FUNC(8051BED0)(ctx); // GameScene::GetCurrent
    const uint32_t scene = ctx->gpr[3];
    *ctx = saved;
    const uint32_t parent = IsGuestPointer(scene) ? Memory::Read32(scene + 3224) : 0;
    if (!IsGuestPointer(parent) || (Memory::Read16(parent + 28) & 1u) != 0) {
        RT_LOGF("eight-view", "menu: no kart heaps for players 5-8 (scene heap %08x locked or missing)%c", parent, 10);
        return;
    }
    const uint32_t free = CallHeapVirtual(ctx, parent, 36, 4); // getAllocatableSize(4)
    const uint32_t needed = extras * kKartHeapSize + kKartBufferHeapSize;
    RT_LOGF("eight-view", "menu: scene MEM2 heap has %u KB free; players 5-8's karts need %u KB%c", free >> 10,
            needed >> 10, 10);
    if (free < needed + kKartHeapMargin) {
        return; // (players 5-8's pictures then show their driver standing)
    }
    const auto create = [&](uint32_t size) {
        ctx->gpr[3] = size;
        ctx->gpr[4] = parent;
        ctx->gpr[5] = 0;
        MKW_GUEST_FUNC(80226AC8)(ctx); // EGG::ExpHeap::Create(size, parent, 0)
        const uint32_t heap = ctx->gpr[3];
        *ctx = saved;
        return IsGuestPointer(heap) ? heap : 0u;
    };
    g_bank.kartBuffer = create(kKartBufferHeapSize);
    bool ok = g_bank.kartBuffer != 0;
    for (uint32_t i = 0; ok && i < extras && i < 4; ++i) {
        g_bank.kartHeap[i] = create(kKartHeapSize);
        ok = g_bank.kartHeap[i] != 0;
    }
    if (!ok) {
        RT_LOGF("eight-view", "menu: players 5-8's kart heaps not made%c", 10);
        for (uint32_t heap : g_bank.kartHeap) {
            if (heap != 0) {
                CallHeapVirtual(ctx, heap, 28, 0); // destroy
            }
        }
        if (g_bank.kartBuffer != 0) {
            CallHeapVirtual(ctx, g_bank.kartBuffer, 28, 0);
        }
        g_bank.kartHeap = {};
        g_bank.kartBuffer = 0;
        return;
    }
    for (uint32_t k = 0; k < kKartRecordBytes; ++k) {
        g_bank.kart[k] = Memory::Read8(karts + kKartRecords + k);
    }
    for (uint32_t k = 0; k < kKartLoaderBytes; ++k) {
        g_bank.loader[k] = Memory::Read8(archives + kKartLoaders + k); // (+0, the vtable, kept)
    }
    for (uint32_t i = 0; i < 4; ++i) {
        uint8_t* l = g_bank.loader.data() + i * 24;
        PutBE32(l + 4, g_bank.kartHeap[i]);
        PutBE32(l + 8, g_bank.kartHeap[i] != 0 ? g_bank.kartBuffer : 0);
        PutBE32(l + 12, 0); // nothing loaded
        PutBE32(l + 16, 0xFFFFFFFFu);
        PutBE32(l + 20, 0);
    }
    g_bank.karts = true;
    RT_LOGF("eight-view", "menu: kart heaps for players 5-%u%c", 4 + extras, 10);
}

// Bank 1's MenuKartModelMgr::Update, after the game's (MenuModelMgr::Update): Load builds a record's 12
// karts once its loader says loaded (holder 4+p through the GetKartArchiveFile hook), then each loaded
// record's karts update and its selected one shows. Its turntable counter (+80) moves once a frame.
void UpdateExtraKarts(CpuContext* ctx) {
    const uint32_t karts = g_bank.karts ? Memory::Read32(g_bank.mgr + 24) : 0;
    if (!IsGuestPointer(karts) || g_bank.in) {
        return;
    }
    const uint16_t turn = Memory::Read16(karts + 80);
    EightViewMenuModelsB(true);
    if (!g_bank.in || g_bank.inRenderer == 0) {
        // (without the renderer page in, ModelRenderer::PrepareParams would mark players 1-4's blocks)
        EightViewMenuModelsB(false);
        return;
    }
    SwapKartLoaders();
    g_bank.loadingKarts = true;
    const CpuContext saved = *ctx;
    ctx->gpr[3] = karts;
    MKW_GUEST_FUNC(8083300C)(ctx); // MenuKartModelMgr::Update
    *ctx = saved;
    g_bank.loadingKarts = false;
    SwapKartLoaders();
    EightViewMenuModelsB(false);
    Memory::Write16(karts + 80, turn);
}

// With the scene's models (MenuModelMgr::DestroyInstance): players 5-8's karts out of the scene
// (MenuKartModelMgr::Reset, as the game does before reloading a player's), their archives unmounted from
// holders 4-7 (the race loads its racers 5-8 there), their heaps destroyed.
void FreeExtraKarts(CpuContext* ctx) {
    // Only kart holders 4-7 are let go of (the race loads racers 5-8's karts there). The kart models and
    // their heaps are the scene's (children of its MEM2 heap) and go with it; resetting the records
    // here (MenuKartModelMgr::Reset) touched models the menu's own teardown still walks.
    if (!g_bank.karts) {
        return;
    }
    const uint32_t archives = Memory::Read32(kArchiveMgrPtr);
    const CpuContext saved = *ctx;
    for (uint32_t i = 0; i < 4 && IsGuestPointer(archives); ++i) {
        const uint32_t holder = archives + kKartHolders + kKartHolderSize * (4 + i);
        ctx->gpr[3] = holder;
        MKW_GUEST_FUNC(8052A800)(ctx); // ArchivesHolder::HasArchives
        const bool has = (ctx->gpr[3] & 0xFF) != 0;
        *ctx = saved;
        if (has) {
            ctx->gpr[3] = holder;
            MKW_GUEST_FUNC(8052AA88)(ctx); // ArchivesHolder::UnmountArchives
            *ctx = saved;
        }
    }
    g_bank.karts = false;
    RT_LOGF("eight-view", "menu: players 5-8's kart holders let go of%c", 10);
}

// Every menu scene makes a new MenuModelMgr, so a new bank 1 with empty driver slots and nothing in kart
// holders 4-7. Players 1-4's slots are filled from their picks by the game; players 5-8's were filled by
// the character and vehicle selects (SetModel, LoadExtraKart), which the menus after a race ("Next race":
// straight to the cup and course selects) don't have, so their pictures there stayed empty. Their picks
// from earlier go into the new bank the same way, once it has started: the driver slot (the game's
// MenuDriverModel::SetPlayerCharacter, what RequestDriverModel ends in) and the kart archive.
void PutEarlierPicks(CpuContext* ctx) {
    g_bank.picksPut = true;
    std::array<uint32_t, 4> characters{};
    if (!EightViewMenuExtraCharacters(characters)) {
        return; // (none picked yet: the character select fills the slots)
    }
    const uint32_t drivers = DriverModels();
    for (uint32_t i = 0; i < ExtraPlayers() && i < 4; ++i) {
        const uint32_t character = characters[i];
        if (character >= kFirstMiiCharacter || !IsGuestPointer(drivers)) {
            continue;
        }
        if (GetBE32(g_bank.driver.data() + i * 12) != character) {
            const CpuContext saved = *ctx;
            SwapDriverSlots(); // bank 1's slots in
            ctx->gpr[3] = drivers;
            ctx->gpr[4] = i;
            ctx->gpr[5] = character;
            MKW_GUEST_FUNC(80830D00)(ctx); // MenuDriverModel::SetPlayerCharacter
            *ctx = saved;
            SwapDriverSlots();
        }
        LoadExtraKart(ctx, i, character); // (nothing when this character's are already in)
        RT_LOGF("eight-view", "menu: player %u's earlier pick (character %u) in the new model bank%c", 5 + i, character, 10);
    }
}
} // namespace

// Players 5-8's bank in (their slots, renderer blocks and textures where players 1-4's are) or out.
void EightViewMenuModelsB(bool on) {
    if (on == g_bank.in || (on && !BankReady())) {
        return;
    }
    if (on) {
        const uint32_t renderer = ModelRendererPage();
        if (renderer != 0 && !g_bank.rendererCopied) {
            for (uint32_t k = 0; k < kBankBytes; ++k) {
                g_bank.renderer[k] = Memory::Read8(renderer + kRendererBlocks + k);
            }
            g_bank.rendererCopied = true;
        }
        g_bank.inRenderer = g_bank.rendererCopied ? renderer : 0;
        Memory::Write32(g_bank.mgr + 36, g_bank.textures + 16); // texture [slot] = players 5-8's
    } else {
        Memory::Write32(g_bank.mgr + 36, g_bank.gameTextures);
    }
    SwapDriverSlots();
    SwapKartRecords();
    if (g_bank.inRenderer != 0) {
        SwapBytes(g_bank.inRenderer + kRendererBlocks, g_bank.renderer);
        if (on) {
            // Players 5-8's characters in their renderer blocks (+0 of each), whenever the blocks were
            // first copied (from players 1-4's, if the renderer page came later than their picks): later
            // pages' pictures (NoteModelControl) ask the block which character to show.
            for (uint32_t i = 0; i < ExtraPlayers() && i < 4; ++i) {
                if (g_names.modelCharacter[i] >= 0) {
                    Memory::Write32(g_bank.inRenderer + kRendererBlocks + i * 12, static_cast<uint32_t>(g_names.modelCharacter[i]));
                }
            }
        }
    }
    if (!on) {
        g_bank.inRenderer = 0;
    }
    g_bank.in = on;
}

bool IsExtraModelControl(uint32_t control) {
    for (uint32_t c : g_names.model) {
        if (c != 0 && c == control) {
            return true;
        }
    }
    return false;
}

// MenuModelMgr::Init(mgr, count, ...) (USA 0x805B3238): bank 1 starts as a copy of the game's slots,
// and 4 more textures are made the way Init makes its own (TextureHolder(256, 256, RGB5A3)).
extern "C" void MenuModelMgr_Init_8059e250(CpuContext* ctx) {
    const uint32_t mgr = ctx->gpr[3];
    MKW_GUEST_NEXT(8059E250)(ctx);
    g_bank = {};
    const uint32_t extras = ExtraPlayers();
    if (extras == 0 || !InFiveToEightMenus() || !MenuModelsForExtras() || mgr != Memory::Read32(kMenuModelMgrPtr) ||
        Memory::Read8(mgr + 33) != 4) {
        return;
    }
    const uint32_t drivers = Memory::Read32(mgr + 20);
    const uint32_t game = Memory::Read32(mgr + 36);
    if (!IsGuestPointer(drivers) || !IsGuestPointer(game)) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[1] = ((ctx->gpr[1] - 0x100u) & ~0xFu) - 0x100u;
    ctx->gpr[3] = 8 * 4;
    MKW_GUEST_FUNC(80229DF0)(ctx); // new[]
    const uint32_t textures = ctx->gpr[3];
    bool ok = IsGuestPointer(textures);
    for (uint32_t i = 0; ok && i < 4; ++i) {
        Memory::Write32(textures + i * 4, Memory::Read32(game + i * 4));
        ctx->gpr[3] = 40;
        MKW_GUEST_FUNC(80229DCC)(ctx); // new
        const uint32_t holder = ctx->gpr[3];
        if (!IsGuestPointer(holder)) {
            ok = false;
            break;
        }
        ctx->gpr[4] = 256;
        ctx->gpr[5] = 256;
        ctx->gpr[6] = 5;
        ctx->gpr[7] = 0;
        MKW_GUEST_FUNC(80563CE4)(ctx); // TextureHolder::__ct
        Memory::Write32(textures + (4 + i) * 4, holder);
    }
    *ctx = saved;
    if (!ok) {
        RT_LOGF("eight-view", "menu: no textures for players 5-8's models%c", 10);
        return;
    }
    g_bank.mgr = mgr;
    g_bank.textures = textures;
    g_bank.gameTextures = game;
    for (uint32_t k = 0; k < kBankBytes; ++k) {
        g_bank.driver[k] = Memory::Read8(drivers + kDriverSlots + k);
    }
    RT_LOGF("eight-view", "menu: models for players 5-%u in a second bank of model slots%c", 4 + extras, 10);
    InitExtraKarts(ctx, mgr, extras);
}
REGISTER_NATIVE_WRAPPER_AS(0x8059E250, MenuModelMgr_Init_8059e250, "MenuModelMgr_Init_8059e250");

// MenuModelMgr::Update(mgr) (USA 0x805B3490): MenuDriverModel::Update turns every character model's
// animation off and then each slot's model on (vtable +20); players 5-8's models are turned on too
// (and Toadette's hair, as the game does for her), then bank 1's kart records update (UpdateExtraKarts).
extern "C" void MenuModelMgr_Update_8059e4a8(CpuContext* ctx) {
    const uint32_t mgr = ctx->gpr[3];
    MKW_GUEST_NEXT(8059E4A8)(ctx);
    if (mgr != g_bank.mgr || g_bank.in || !BankReady() || Memory::Read8(mgr + 32) == 0) {
        return;
    }
    if (!g_bank.picksPut) {
        PutEarlierPicks(ctx);
    }
    const uint32_t drivers = DriverModels();
    const CpuContext saved = *ctx;
    SwapDriverSlots();
    for (uint32_t s = 0; s < ExtraPlayers() && s < 4; ++s) {
        const uint32_t slot = drivers + kDriverSlots + s * 12;
        const uint32_t character = Memory::Read32(slot);
        const uint32_t model = Memory::Read32(slot + 8);
        if (character >= kFirstMiiCharacter || !IsGuestPointer(model) || Memory::Read32(model + 4) == 0) {
            continue;
        }
        const uint32_t fn = Memory::Read32(Memory::Read32(model) + 20);
        if (IsGuestPointer(fn)) {
            ctx->gpr[3] = model;
            ctx->gpr[4] = 1;
            ctx->gpr[12] = fn;
            ctx->ctr = fn;
            InvokeIndirectCpu(fn, ctx);
        }
        const uint32_t hair = character == 13 ? Memory::Read32(drivers + 76) : 0;
        if (IsGuestPointer(hair)) {
            const uint32_t hairFn = Memory::Read32(Memory::Read32(hair) + 12);
            if (IsGuestPointer(hairFn)) {
                ctx->gpr[3] = hair;
                ctx->gpr[4] = 1;
                ctx->gpr[12] = hairFn;
                ctx->ctr = hairFn;
                InvokeIndirectCpu(hairFn, ctx);
            }
        }
    }
    SwapDriverSlots();
    *ctx = saved;
    UpdateExtraKarts(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8059E4A8, MenuModelMgr_Update_8059e4a8, "MenuModelMgr_Update_8059e4a8");

// MenuModelMgr::Draw(mgr, i) (USA 0x805B34E4): for i 4-7, players 5-8's slot i-4 with their kart
// (bank 1's record i-4; players 1-4's karts hidden). MenuKartModelMgr::Draw only shows or hides its own
// records, and the last kart shown stays visible, so for i 0-3 players 5-8's karts are hidden first.
extern "C" void MenuModelMgr_Draw_8059e4fc(CpuContext* ctx) {
    const uint32_t mgr = ctx->gpr[3];
    const uint32_t index = ctx->gpr[4];
    if (index >= 8 || mgr != g_bank.mgr || g_bank.in || !BankReady() || Memory::Read8(mgr + 32) == 0) {
        MKW_GUEST_NEXT(8059E4FC)(ctx);
        return;
    }
    const uint32_t karts = Memory::Read32(mgr + 24);
    const auto drawKarts = [&](uint32_t which) {
        ctx->gpr[3] = karts;
        ctx->gpr[4] = which;
        MKW_GUEST_FUNC(808331C4)(ctx); // MenuKartModelMgr::Draw (0xFF: none)
    };
    const CpuContext saved = *ctx;
    if (index < 4) {
        if (g_bank.karts && IsGuestPointer(karts)) {
            SwapKartRecords();
            drawKarts(0xFF);
            SwapKartRecords();
            *ctx = saved;
        }
        MKW_GUEST_NEXT(8059E4FC)(ctx);
        return;
    }
    const uint32_t drivers = DriverModels();
    SwapDriverSlots();
    const uint32_t s = index - 4;
    if (IsGuestPointer(Memory::Read32(drivers + kDriverSlots + s * 12 + 8))) {
        ctx->gpr[3] = drivers;
        ctx->gpr[4] = s;
        MKW_GUEST_FUNC(80830A80)(ctx); // MenuDriverModel::Draw
    }
    SwapDriverSlots();
    if (IsGuestPointer(karts)) {
        drawKarts(0xFF); // players 1-4's
        if (g_bank.karts) {
            SwapKartRecords();
            drawKarts(s); // player 5+s's
            SwapKartRecords();
        }
    }
    *ctx = saved;
}
REGISTER_NATIVE_WRAPPER_AS(0x8059E4FC, MenuModelMgr_Draw_8059e4fc, "MenuModelMgr_Draw_8059e4fc");

// RendererMenu::DrawModels(renderer) (USA 0x80595044): 4 more models into the 4 more textures.
extern "C" void RendererMenu_DrawModels_8059ed68(CpuContext* ctx) {
    if (g_bank.in || !BankReady()) {
        MKW_GUEST_NEXT(8059ED68)(ctx);
        return;
    }
    const uint32_t mgr = g_bank.mgr;
    const uint8_t count = Memory::Read8(mgr + 33);
    Memory::Write32(mgr + 36, g_bank.textures);
    Memory::Write8(mgr + 33, static_cast<uint8_t>(4 + std::min<uint32_t>(ExtraPlayers(), 4)));
    MKW_GUEST_NEXT(8059ED68)(ctx);
    Memory::Write8(mgr + 33, count);
    Memory::Write32(mgr + 36, g_bank.gameTextures);
}
REGISTER_NATIVE_WRAPPER_AS(0x8059ED68, RendererMenu_DrawModels_8059ed68, "RendererMenu_DrawModels_8059ed68");

// MenuModelMgr::DestroyInstance (USA 0x805B3034): the bank goes with the scene's models (the textures'
// memory is the scene's). The game's texture array goes back first, for its destructor; players 5-8's
// karts go out of the scene and out of kart holders 4-7 (FreeExtraKarts).
extern "C" void MenuModelMgr_DestroyInstance_8059e04c(CpuContext* ctx) {
    EightViewMenuModelsB(false);
    FreeExtraKarts(ctx);
    g_bank = {};
    MKW_GUEST_NEXT(8059E04C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8059E04C, MenuModelMgr_DestroyInstance_8059e04c, "MenuModelMgr_DestroyInstance_8059e04c");

// DriverModelControl::OnUpdate(control) (USA 0x80636688): players 5-8's with their bank in.
extern "C" void DriverModelControl_OnUpdate_805f356c(CpuContext* ctx) {
    const bool extra = IsExtraModelControl(ctx->gpr[3]);
    if (extra) {
        EightViewMenuModelsB(true);
    }
    MKW_GUEST_NEXT(805F356C)(ctx);
    if (extra) {
        EightViewMenuModelsB(false);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x805F356C, DriverModelControl_OnUpdate_805f356c, "DriverModelControl_OnUpdate_805f356c");

// ---- Part 3: the vehicle select (MultiKartSelect, page 129), players 5-8 on the same page -----------
// (scratchpad study_kart_drift.md.) Each of players 1-4 has a box (MultiKartBox, "MultiNULL4S" variant
// "<n>P") holding an UpDownControl (left / right through that player's vehicles, A picks) with its
// TextUpDownValueControl (the vehicle's name), and a VehicleModelControl (the driver picture). The
// page's arrays and handlers are for 4 (OnTextChange finds the player among 4, OnUpDownClick writes
// SectionParams +316 + 4p), so players 5-8 get the same controls built natively with no handlers and
// no place in the page's cursor manager, and are driven from pads 5-8 here: left / right move the
// list (UpDownControl::HandleLeft/RightPress), the name and picture follow, A picks, B un-picks. The
// page's way on (LoadNextPageWithDelayById to the drift select) waits for them. Their pictures are
// drawn from the second bank of model slots, their karts from kart holders 4-7 (LoadExtraKart, when the
// page activates).
// Layout: 8 boxes in 2 rows of 4 (players 1-4 on top, 5-8 below), each player's box and picture moved
// together from their 4-player cell, smaller (eight_view_layout.cpp: kart_* tuning).
namespace {
constexpr uint32_t kKartBoxSize = 372, kUpDownSize = 1480, kTextValueSize = 1140, kVehicleModelSize = 388;
constexpr uint32_t kKartPageBoxes = 1984, kKartPageModels = 16244, kKartPageUnlock = 1944;

struct KartPlayer {
    uint32_t box = 0, updown = 0, text = 0, model = 0;
    std::array<int32_t, 12> karts{};
    uint32_t count = 0;
    uint32_t index = 0;
    uint32_t character = 0; // their character (for the vehicle voice)
    bool picked = false;
    bool aHeld = true, bHeld = true; // (A from the character select may still be down)
    int32_t held = -1;
    uint32_t dirBits = 0;
};
struct KartScreen {
    uint32_t page = 0;
    bool building = false, grown = false;
    uint32_t groupCount = 0;
    uint32_t strings = 0; // a guest block with the layout names
    std::array<KartPlayer, 4> player{};
    std::array<Place, 4> baseBox{}; // players 1-4's boxes as built
    bool holding = false;
    uint32_t heldNext = 0;
    double heldDelay = 0.0;
    std::array<int32_t, 4> lastKart{-1, -1, -1, -1};
};
KartScreen g_kart;

// The layout names (written once into a guest block from the scene's heap).
enum KartString : uint32_t {
    kStrControl = 0, kStrMultiNull = 16, kStrVariant = 32, kStrUpDownBase = 40, kStrUpDownBase4 = 64,
    kStrArrowRight = 88, kStrButtonArrowRight4 = 112, kStrArrowLeft = 136, kStrButtonArrowLeft4 = 160,
    kStrValue = 184, kStrValue4 = 208, kStrUpDownText = 216, kStrText = 240, kStrModel = 248, kStringsSize = 280
};
void PutString(uint32_t at, const char* text) {
    for (uint32_t k = 0; k <= std::strlen(text); ++k) {
        Memory::Write8(at + k, static_cast<uint8_t>(text[k]));
    }
}
uint32_t KartStrings(CpuContext* ctx) {
    if (g_kart.strings != 0) {
        return g_kart.strings;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = kStringsSize;
    MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
    const uint32_t s = ctx->gpr[3];
    *ctx = saved;
    if (!IsGuestPointer(s)) {
        return 0;
    }
    PutString(s + kStrControl, "control");
    PutString(s + kStrMultiNull, "MultiNULL4S");
    PutString(s + kStrUpDownBase, "MachineUpDownBase");
    PutString(s + kStrUpDownBase4, "MachineUpDownBase4");
    PutString(s + kStrArrowRight, "MachineArrowRight");
    PutString(s + kStrButtonArrowRight4, "ButtonArrowRight4");
    PutString(s + kStrArrowLeft, "MachineArrowLeft");
    PutString(s + kStrButtonArrowLeft4, "ButtonArrowLeft4");
    PutString(s + kStrValue, "MachineUpDownValue");
    PutString(s + kStrValue4, "Value4");
    PutString(s + kStrUpDownText, "MachineUpDownText");
    PutString(s + kStrText, "Text");
    PutString(s + kStrModel, "MachineSelectModel");
    g_kart.strings = s;
    return s;
}

uint32_t NewObject(CpuContext* ctx, uint32_t size, uint32_t ct) {
    ctx->gpr[3] = size;
    MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
    const uint32_t object = ctx->gpr[3];
    if (!IsGuestPointer(object)) {
        return 0;
    }
    ctx->gpr[3] = object;
    ctx->gpr[12] = ct;
    ctx->ctr = ct;
    InvokeIndirectCpu(ct, ctx); // the constructor
    return object;
}

void BuildKartControls(CpuContext* ctx, uint32_t page) {
    const uint32_t extras = ExtraPlayers();
    const uint32_t s = KartStrings(ctx);
    if (extras == 0 || !g_kart.grown || s == 0) {
        RT_LOGF("eight-view", "menu: players 5-8's vehicle boxes not built%c", 10);
        return;
    }
    const CpuContext saved = *ctx;
    const uint32_t loader = (ctx->gpr[1] - 0x300u) & ~0xFu;
    ctx->gpr[1] = loader - 0x100u; // (stack arguments at r1 +8..)
    for (uint32_t i = 0; i < extras; ++i) {
        KartPlayer& kp = g_kart.player[i];
        // The box, as MultiKartSelect::CreateControl builds player 1+i's (variant "<1+i>P", moved later).
        kp.box = NewObject(ctx, kKartBoxSize, MKW_GADDR(8062B828)); // MultiKartBox::__ct
        kp.updown = NewObject(ctx, kUpDownSize, MKW_GADDR(8063E960)); // UpDownControl::__ct
        kp.text = NewObject(ctx, kTextValueSize, MKW_GADDR(806405D0)); // TextUpDownValueControl::__ct
        if (kp.box == 0 || kp.updown == 0 || kp.text == 0) {
            break;
        }
        ctx->gpr[3] = page;
        ctx->gpr[4] = g_kart.groupCount + i;
        ctx->gpr[5] = kp.box;
        ctx->gpr[6] = 0;
        MKW_GUEST_FUNC(8060246C)(ctx); // Page::AddControl
        char variant[8];
        std::snprintf(variant, sizeof(variant), "%uP", i + 1);
        PutString(s + kStrVariant, variant);
        Memory::Write32(loader, kp.box);
        ctx->gpr[3] = loader;
        ctx->gpr[4] = s + kStrControl;
        ctx->gpr[5] = s + kStrMultiNull;
        ctx->gpr[6] = s + kStrVariant;
        ctx->gpr[7] = 0;
        MKW_GUEST_FUNC(805C2C60)(ctx); // ControlLoader::Load
        ctx->gpr[3] = loader;
        ctx->gpr[4] = 0xFFFFFFFFu;
        MKW_GUEST_FUNC(805C2C20)(ctx); // ControlLoader::__dt
        ctx->gpr[3] = kp.box;
        ctx->gpr[4] = 1;
        MKW_GUEST_FUNC(8063D268)(ctx); // UIControl::InitControlGroup
        ctx->gpr[3] = kp.box;
        ctx->gpr[4] = 0;
        ctx->gpr[5] = kp.updown;
        MKW_GUEST_FUNC(8063D278)(ctx); // UIControl::AddControl
        // UpDownControl::Load(updown, 3, 0, "control", "MachineUpDownBase", "MachineUpDownBase4",
        //   "MachineArrowRight", "ButtonArrowRight4", | "MachineArrowLeft", "ButtonArrowLeft4", value,
        //   1, 0, 0, 1, 1), as the game's for 3-4 players (the last 8 on the stack).
        const uint32_t sp = ctx->gpr[1];
        Memory::Write32(sp + 8, s + kStrArrowLeft);
        Memory::Write32(sp + 12, s + kStrButtonArrowLeft4);
        Memory::Write32(sp + 16, kp.text + 372);
        Memory::Write32(sp + 20, 1);
        Memory::Write32(sp + 24, 0);
        Memory::Write32(sp + 28, 0);
        Memory::Write32(sp + 32, 1);
        Memory::Write32(sp + 36, 1);
        ctx->gpr[3] = kp.updown;
        ctx->gpr[4] = 3;
        ctx->gpr[5] = 0;
        ctx->gpr[6] = s + kStrControl;
        ctx->gpr[7] = s + kStrUpDownBase;
        ctx->gpr[8] = s + kStrUpDownBase4;
        ctx->gpr[9] = s + kStrArrowRight;
        ctx->gpr[10] = s + kStrButtonArrowRight4;
        MKW_GUEST_FUNC(8063EBDC)(ctx); // UpDownControl::Load
        Memory::Write32(kp.updown + 1476, 8); // its click sound, as the page sets
        ctx->gpr[3] = kp.text;
        ctx->gpr[4] = s + kStrControl;
        ctx->gpr[5] = s + kStrValue;
        ctx->gpr[6] = s + kStrValue4;
        ctx->gpr[7] = s + kStrUpDownText;
        ctx->gpr[8] = s + kStrText;
        MKW_GUEST_FUNC(806406B0)(ctx); // TextUpDownValueControl::Load
        // The driver picture: a VehicleModelControl in slot i of players 5-8's model bank.
        if (MenuModelsForExtras()) {
            kp.model = NewObject(ctx, kVehicleModelSize, MKW_GADDR(805F39BC)); // VehicleModelControl::__ct
            if (kp.model != 0) {
                ctx->gpr[3] = page;
                ctx->gpr[4] = g_kart.groupCount + extras + i;
                ctx->gpr[5] = kp.model;
                ctx->gpr[6] = 0;
                MKW_GUEST_FUNC(8060246C)(ctx); // Page::AddControl
                EightViewMenuModelsB(true);
                ctx->gpr[3] = kp.model;
                ctx->gpr[4] = s + kStrModel;
                ctx->gpr[5] = i;
                MKW_GUEST_FUNC(805F3A50)(ctx); // VehicleModelControl::Load
                EightViewMenuModelsB(false);
            }
        }
    }
    *ctx = saved;
    for (uint32_t p = 0; p < 4; ++p) {
        const uint32_t box = page + kKartPageBoxes + p * kKartBoxSize;
        g_kart.baseBox[p] = ReadPlace(box);
        const uint32_t updown = page + 3472 + p * kUpDownSize, text = page + 9392 + p * kTextValueSize;
        RT_LOGF("eight-view", "menu: vehicle box %u at %.1f,%.1f x%.2f; up-down %.1f,%.1f x%.2f; name %.1f,%.1f x%.2f%c", p + 1,
                g_kart.baseBox[p].x, g_kart.baseBox[p].y, g_kart.baseBox[p].sx, ReadPlace(updown).x, ReadPlace(updown).y,
                ReadPlace(updown).sx, ReadPlace(text).x, ReadPlace(text).y, ReadPlace(text).sx, 10);
    }
    RT_LOGF("eight-view", "menu: vehicle boxes for players 5-%u%c", 4 + extras, 10);
}

bool AllKartsPicked() {
    for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
        if (!g_kart.player[i].picked) {
            return false;
        }
    }
    return true;
}

int32_t CallInt(CpuContext* ctx, uint32_t fn, uint32_t a, uint32_t b = 0) {
    const CpuContext saved = *ctx;
    ctx->gpr[3] = a;
    ctx->gpr[4] = b;
    ctx->gpr[12] = fn;
    ctx->ctr = fn;
    InvokeIndirectCpu(fn, ctx);
    const int32_t r = static_cast<int32_t>(ctx->gpr[3]);
    *ctx = saved;
    return r;
}

// Player 5+i's vehicles, as MultiKartSelect::FillPossibleKarts lists player p's: karts 0-35 of the
// character's weight class that are unlocked (in battle only karts 0-2 and 18-20).
void FillExtraKarts(CpuContext* ctx, uint32_t page, uint32_t i, uint32_t character) {
    KartPlayer& kp = g_kart.player[i];
    kp.karts.fill(-1);
    kp.count = 0;
    const int32_t weight = CallInt(ctx, MKW_GADDR(8081CD3C), character); // GetCharacterWeightClass
    const bool battle = CallInt(ctx, MKW_GADDR(80860A8C), 0) != 0;      // IsBattle
    for (uint32_t k = 0; k < 36 && kp.count < 12; ++k) {
        if (CallInt(ctx, MKW_GADDR(8081CB70), k) != weight) { // GetKartWeightClass
            continue;
        }
        if (CallInt(ctx, MKW_GADDR(8081CFB4), k, Memory::Read32(page + kKartPageUnlock)) == 0) { // IsKartUnlocked
            continue;
        }
        if (battle && !(k <= 2 || (k >= 18 && k <= 20))) {
            continue;
        }
        kp.karts[kp.count++] = static_cast<int32_t>(k);
    }
}

void ShowExtraKart(CpuContext* ctx, uint32_t i) {
    KartPlayer& kp = g_kart.player[i];
    if (kp.count == 0) {
        return;
    }
    const int32_t kart = kp.karts[std::min<uint32_t>(kp.index, kp.count - 1)];
    const CpuContext saved = *ctx;
    ctx->gpr[3] = static_cast<uint32_t>(kart);
    MKW_GUEST_FUNC(808334E0)(ctx); // the vehicle's name message
    const uint32_t message = ctx->gpr[3];
    // TextUpDownValueControl's two texts (+380, +752: it slides from one to the other on a change).
    for (uint32_t inner : {380u, 752u}) {
        ctx->gpr[3] = kp.text + inner;
        ctx->gpr[4] = message;
        ctx->gpr[5] = 0;
        MKW_GUEST_FUNC(8063DDB4)(ctx); // LayoutUIControl::SetMessage
    }
    if (kp.model != 0) {
        EightViewMenuModelsB(true);
        ctx->gpr[3] = kp.model;
        ctx->gpr[4] = static_cast<uint32_t>(kart);
        MKW_GUEST_FUNC(805F3BC4)(ctx); // VehicleModelControl::RequestNewModel
        EightViewMenuModelsB(false);
    }
    *ctx = saved;
}

// Player 5+i's kart archive (Scene/Model/Kart/<prefix>-allkart, -allkart_BT in battle: all 12 of the
// character's vehicles) into ArchiveMgr kart holder 4+i, now and from here, as
// ArchiveMgr::LoadKartArchiveAsync (USA 0x8053C908) does for players 1-4 on the archive thread after
// ModelRenderer::LoadKartModelsByCharacter has reset their kart record. Bank 1's loader i then says
// loaded, and bank 1's MenuKartModelMgr::Update builds the 12 models (MenuModelMgr::Update hook).
bool LoadExtraKart(CpuContext* ctx, uint32_t i, uint32_t character) {
    static const char* const kPrefix[24] = {"mr", "bpc", "wl", "kp", "bds", "ka", "bmr", "lg",
                                            "ko", "dk",  "ys", "wr", "blg", "kk", "nk",  "ds",
                                            "pc", "ca",  "dd", "kt", "jr",  "bk", "fk",  "rs"};
    if (!g_bank.karts || g_bank.in || i >= 4 || character >= 24) {
        return false;
    }
    const uint32_t archives = Memory::Read32(kArchiveMgrPtr);
    const uint32_t karts = Memory::Read32(g_bank.mgr + 24);
    const uint32_t heap = g_bank.kartHeap[i];
    if (!IsGuestPointer(archives) || !IsGuestPointer(karts) || heap == 0 || g_bank.kartBuffer == 0) {
        return false;
    }
    // Bank 1's driver slot i must be this character: MenuKartModelMgr::Load lists the 12 vehicles from it.
    if (GetBE32(g_bank.driver.data() + i * 12) != character) {
        RT_LOGF("eight-view", "menu: player %u's driver slot isn't character %u; no kart models%c", 5 + i, character, 10);
        return false;
    }
    const bool battle = CallInt(ctx, MKW_GADDR(80860A8C), 0) != 0; // IsBattle
    const uint32_t type = battle ? 0u : 2u;
    if (g_bank.kartCharacter[i] == static_cast<int32_t>(character) && g_bank.kartType[i] == type) {
        return true;
    }
    const CpuContext saved = *ctx;
    // The record first (its 12 models live in the heap about to be emptied): out of the scene, requested.
    SwapKartRecords();
    ctx->gpr[3] = karts;
    ctx->gpr[4] = i;
    MKW_GUEST_FUNC(808332E8)(ctx); // MenuKartModelMgr::Reset
    *ctx = saved;
    SwapKartRecords();
    PutBE32(g_bank.kart.data() + i * 16, 0); // (its models' array is in the heap below)
    uint8_t* loader = g_bank.loader.data() + i * 24;
    PutBE32(loader + 12, 3); // loading
    g_bank.kartCharacter[i] = -1;
    const uint32_t holder = archives + kKartHolders + kKartHolderSize * (4 + i);
    ctx->gpr[3] = holder;
    MKW_GUEST_FUNC(8052A800)(ctx); // ArchivesHolder::HasArchives
    const bool had = (ctx->gpr[3] & 0xFF) != 0;
    *ctx = saved;
    if (had) {
        ctx->gpr[3] = holder;
        MKW_GUEST_FUNC(8052AA88)(ctx); // ArchivesHolder::UnmountArchives
        *ctx = saved;
    }
    for (uint32_t h : {heap, g_bank.kartBuffer}) {
        ctx->gpr[3] = h;
        MKW_GUEST_FUNC(80226EBC)(ctx); // EGG::ExpHeap::FreeAll
        *ctx = saved;
    }
    char path[64];
    std::snprintf(path, sizeof(path), "Scene/Model/Kart/%s-allkart%s", kPrefix[character], battle ? "_BT" : "");
    const uint32_t name = (ctx->gpr[1] - 0x200u) & ~0xFu;
    PutGuestString(name, path);
    ctx->gpr[1] = name - 0x100u;
    ctx->gpr[3] = holder;
    ctx->gpr[4] = name;
    ctx->gpr[5] = heap;
    ctx->gpr[6] = g_bank.kartBuffer;
    ctx->gpr[7] = 0;
    MKW_GUEST_FUNC(8052A954)(ctx); // ArchivesHolder::LoadArchives
    *ctx = saved;
    ctx->gpr[3] = holder;
    MKW_GUEST_FUNC(8052A800)(ctx); // ArchivesHolder::HasArchives
    const bool ok = (ctx->gpr[3] & 0xFF) != 0;
    *ctx = saved;
    PutBE32(loader + 12, ok ? 4u : 0u);
    PutBE32(loader + 16, character);
    PutBE32(loader + 20, type);
    g_bank.kartCharacter[i] = ok ? static_cast<int32_t>(character) : -1;
    g_bank.kartType[i] = type;
    RT_LOGF("eight-view", "menu: player %u's karts (%s) %s%c", 5 + i, path, ok ? "loaded" : "NOT loaded", 10);
    return ok;
}

bool ExtraKartShown(uint32_t i) { return i < 4 && g_bank.karts && g_bank.kartCharacter[i] >= 0; }

// Player 5+i's vehicle box in its "selected" look, as UpDownControl::HandleSelect (USA 0x8060E274) gives
// players 1-4's when their cursor lands on it (without its sound): group 0 FreeToSelect (anim 1), group
// 1 anim 0, and the value text's select (*(+532) vtable +16 with 1: the brighter, shining text).
void KartBoxSelected(CpuContext* ctx, uint32_t updown) {
    PlayGroupAnim(ctx, updown, 0, 1);
    PlayGroupAnim(ctx, updown, 1, 0);
    const uint32_t value = Memory::Read32(updown + 532);
    const uint32_t fn = IsGuestPointer(value) ? Memory::Read32(Memory::Read32(value) + 16) : 0;
    if (IsGuestPointer(fn)) {
        const CpuContext saved = *ctx;
        ctx->gpr[3] = value;
        ctx->gpr[4] = 1;
        ctx->gpr[12] = fn;
        ctx->ctr = fn;
        InvokeIndirectCpu(fn, ctx);
        *ctx = saved;
    }
}

void ActivateKartPlayers(CpuContext* ctx, uint32_t page) {
    std::array<uint32_t, 4> characters{};
    if (!EightViewMenuExtraCharacters(characters)) {
        if (std::getenv("MKW_TEST_JUMP_PAGE") == nullptr) {
            RT_LOGF("eight-view", "menu: vehicle select without players 5-8's characters%c", 10);
            return;
        }
        characters = {1, 4, 7, 10}; // test jump straight here: stand-in characters
    }
    for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
        KartPlayer& kp = g_kart.player[i];
        if (kp.updown == 0) {
            continue;
        }
        kp.character = characters[i];
        FillExtraKarts(ctx, page, i, characters[i]);
        if (kp.model != 0) {
            LoadExtraKart(ctx, i, characters[i]); // (nothing when this character's are already in)
        }
        RT_LOGF("eight-view", "menu: player %u (character %u) has %u vehicles%c", 5 + i, characters[i], kp.count, 10);
        if (kp.count == 0) {
            continue; // (an empty list would loop forever in UpDownControl)
        }
        kp.index = 0;
        for (uint32_t k = 0; k < kp.count; ++k) {
            if (kp.karts[k] == g_kart.lastKart[i]) {
                kp.index = k;
            }
        }
        kp.picked = false;
        kp.aHeld = kp.bHeld = true;
        kp.held = -1;
        const CpuContext saved = *ctx;
        ctx->gpr[3] = kp.updown;
        ctx->gpr[4] = 0; // no player of the page's cursor manager drives it
        MKW_GUEST_FUNC(8063F160)(ctx); // UpDownControl::SetPlayerBitfield
        ctx->gpr[3] = kp.updown;
        ctx->gpr[4] = kp.count;
        ctx->gpr[5] = kp.index;
        MKW_GUEST_FUNC(8063F0C0)(ctx); // UpDownControl::SelectInitial
        *ctx = saved;
        Memory::Write32(kp.updown + 524, 0); // (the player its sounds play for)
        Memory::Write8(kp.updown + 529, 1);  // active
        KartBoxSelected(ctx, kp.updown);
        ShowExtraKart(ctx, i);
    }
}

// A control's children (its ControlGroup at +104: controls at +0, count +16) placed again from their own
// places against it, as UIControl::PositionFromBasePosition does (child +28.. = parent +28.. + child
// +4.. * parent scale +40/+44), all the way down. Moving a box doesn't move what's in it otherwise.
void PlaceChildren(uint32_t control, uint32_t depth = 0) {
    const uint32_t group = control + 104;
    const uint32_t controls = Memory::Read32(group);
    const uint32_t count = Memory::Read32(group + 16);
    if (depth > 4 || !IsGuestPointer(controls) || count > 32) {
        return;
    }
    const float px = Memory::ReadFloat32(control + 28), py = Memory::ReadFloat32(control + 32);
    const float psx = Memory::ReadFloat32(control + 40), psy = Memory::ReadFloat32(control + 44);
    for (uint32_t k = 0; k < count; ++k) {
        const uint32_t child = Memory::Read32(controls + k * 4);
        if (!IsGuestPointer(child)) {
            continue;
        }
        Memory::WriteFloat32(child + 28, px + Memory::ReadFloat32(child + 4) * psx);
        Memory::WriteFloat32(child + 32, py + Memory::ReadFloat32(child + 8) * psy);
        Memory::WriteFloat32(child + 40, Memory::ReadFloat32(child + 16) * psx);
        Memory::WriteFloat32(child + 44, Memory::ReadFloat32(child + 20) * psy);
        PlaceChildren(child, depth + 1);
    }
}

// Players 1-8's boxes and pictures. The box (its own place: (-120, 70) (120, 70) (-120, -85) (120, -85);
// arrows and name inside it) is moved and scaled, its children with it (PlaceChildren); the picture
// control (at 0,0; the game moves its "model_null" pane to the player's spot) to place - k * box place,
// so the picture keeps its place against the box. Players 5-8's were loaded as players 1-4's.
void LayOutKartPage(CpuContext* ctx, uint32_t page) {
    (void)ctx;
    static const bool s_off = std::getenv("MKW_EIGHT_VIEW_KART_LAYOUT") != nullptr &&
                              std::strcmp(std::getenv("MKW_EIGHT_VIEW_KART_LAYOUT"), "0") == 0;
    if (s_off) {
        return; // (to look at the game's own 4-player places)
    }
    // For now (MVP) the drift select's two columns (left 1, 3, 5, 7; right 2, 4, 6, 8), each player's box
    // and picture together as in the game's own cells; the middle-of-the-screen grid is for later.
    const EightViewLayoutTuning& t = EightViewLayoutTuningNow();
    const uint32_t players = 4 + ExtraPlayers();
    const uint32_t rows = (players + 1) / 2;
    const float pitch = (t.bandTop - t.bandBottom) / static_cast<float>(rows);
    constexpr float kFourPlayerPitch = 155.0f; // the game's 4-player rows (boxes at 70 and -85)
    const float k = std::min(t.kartScale, pitch / kFourPlayerPitch);
    const uint32_t models = Memory::Read32(page + kKartPageModels);
    for (uint32_t p = 0; p < players && p < 8; ++p) {
        const Place& base = g_kart.baseBox[p & 3u];
        if (!base.set) {
            continue;
        }
        const float nx = (p % 2 == 0 ? -1.0f : 1.0f) * t.kartColumnStep;
        const float ny = t.bandTop - pitch * (static_cast<float>(p / 2) + 0.5f) + t.kartRowLift - 20.0f; // (as playtested)
        const uint32_t box = p < 4 ? page + kKartPageBoxes + p * kKartBoxSize : g_kart.player[p - 4].box;
        if (IsGuestPointer(box)) {
            SetPos(box, nx, ny, k * base.sx, k * base.sy);
            PlaceChildren(box);
        }
        const uint32_t model = p < 4 ? (IsGuestPointer(models) ? models + p * kVehicleModelSize : 0) : g_kart.player[p - 4].model;
        if (IsGuestPointer(model)) {
            // A player 5-8 without kart models shows their driver standing: taller than a kart
            // picture, so a little smaller, about the box's middle.
            const float km = p < 4 || ExtraKartShown(p - 4) ? k : k * 0.75f;
            SetPos(model, nx - km * base.x, ny - km * base.y + (k - km) * 40.0f, km, km);
        }
    }
}

// A pane's material colour registers +16 / +24 (Pane::GetMaterial, vtable +104).
void SetPaneColours(CpuContext* ctx, uint32_t pane, const int16_t first[4], const int16_t second[4]) {
    if (!IsGuestPointer(pane)) {
        return;
    }
    const uint32_t fn = Memory::Read32(Memory::Read32(pane) + 104);
    if (!IsGuestPointer(fn)) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = pane;
    ctx->gpr[12] = fn;
    ctx->ctr = fn;
    InvokeIndirectCpu(fn, ctx);
    const uint32_t material = ctx->gpr[3];
    *ctx = saved;
    if (!IsGuestPointer(material)) {
        return;
    }
    for (uint32_t k = 0; k < 4; ++k) {
        Memory::Write16(material + 16 + k * 2, static_cast<uint16_t>(first[k]));
        Memory::Write16(material + 24 + k * 2, static_cast<uint16_t>(second[k]));
    }
}

// Player 5+i's vehicle box in their colour, as UpDownControl::Update (USA 0x8060DE88) colours players
// 1-4's from their colour table entry (A, B) and single colour S: each arrow's panes *(+1068 + 392n)
// (A, B) and *(+1076 + 392n) (A with alpha 0, B), the frame *(+684) (A, B), the arrows' *(+1072 + 392n)
// and the frame *(+688) (S, S), and the value text (*(+532) vtable +44 with S).
void ColourKartBox(CpuContext* ctx, uint32_t updown, uint32_t slot) {
    int16_t a[4], b[4];
    EightViewSlotColours(slot, a, b);
    int16_t clear[4] = {a[0], a[1], a[2], 0};
    int16_t single[4] = {a[0], a[1], a[2], static_cast<int16_t>(Memory::Read16(MKW_GADDR(80895CC0) + 24 + 16 + 6))};
    for (uint32_t n = 0; n < 2; ++n) {
        SetPaneColours(ctx, Memory::Read32(updown + 1068 + 392 * n), a, b);
        SetPaneColours(ctx, Memory::Read32(updown + 1076 + 392 * n), clear, b);
        SetPaneColours(ctx, Memory::Read32(updown + 1072 + 392 * n), single, single);
    }
    SetPaneColours(ctx, Memory::Read32(updown + 684), a, b);
    SetPaneColours(ctx, Memory::Read32(updown + 688), single, single);
    const uint32_t value = Memory::Read32(updown + 532);
    // The text's two colours first (value vtable +40 with A, B), as Update does; without it the text
    // keeps the "nobody on it" grey the game's own Update gave it this frame.
    const uint32_t fnPair = IsGuestPointer(value) ? Memory::Read32(Memory::Read32(value) + 40) : 0;
    if (IsGuestPointer(fnPair)) {
        const CpuContext saved = *ctx;
        const uint32_t first = (ctx->gpr[1] - 0x100u) & ~0xFu;
        const uint32_t second = first + 8;
        for (uint32_t k = 0; k < 4; ++k) {
            Memory::Write16(first + k * 2, static_cast<uint16_t>(a[k]));
            Memory::Write16(second + k * 2, static_cast<uint16_t>(b[k]));
        }
        ctx->gpr[1] = first - 0x100u;
        ctx->gpr[3] = value;
        ctx->gpr[4] = first;
        ctx->gpr[5] = second;
        ctx->gpr[12] = fnPair;
        ctx->ctr = fnPair;
        InvokeIndirectCpu(fnPair, ctx);
        *ctx = saved;
    }
    const uint32_t fn = IsGuestPointer(value) ? Memory::Read32(Memory::Read32(value) + 44) : 0;
    if (IsGuestPointer(fn)) {
        const CpuContext saved = *ctx;
        const uint32_t colour = (ctx->gpr[1] - 0x100u) & ~0xFu;
        for (uint32_t k = 0; k < 4; ++k) {
            Memory::Write16(colour + k * 2, static_cast<uint16_t>(single[k]));
        }
        ctx->gpr[1] = colour - 0x100u;
        ctx->gpr[3] = value;
        ctx->gpr[4] = colour;
        ctx->gpr[12] = fn;
        ctx->ctr = fn;
        InvokeIndirectCpu(fn, ctx);
        *ctx = saved;
    }
}

void ReleaseHeldKartNext(CpuContext* ctx) {
    if (!g_kart.holding) {
        return;
    }
    g_kart.holding = false;
    const CpuContext saved = *ctx;
    ctx->gpr[3] = g_kart.page;
    ctx->gpr[4] = g_kart.heldNext;
    ctx->fpr[1].d = g_kart.heldDelay;
    MKW_GUEST_NEXT(8083761C)(ctx); // Menu::LoadNextPageWithDelayById, as the page asked
    *ctx = saved;
    RT_LOGF("eight-view", "menu: players 5-%u have picked their vehicles; on to the drift select%c", 4 + ExtraPlayers(), 10);
}

void UpdateKartPlayers(CpuContext* ctx) {
    for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
        KartPlayer& kp = g_kart.player[i];
        if (kp.updown == 0 || kp.count == 0) {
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
        uint32_t dirBits = 0;
        if (b & (PAD_BUTTON_LEFT | PAD_BUTTON_RIGHT)) {
            dirBits = (b & PAD_BUTTON_RIGHT) ? 4u : 8u;
        } else if (there) {
            const bool wasRight = (kp.dirBits & 4u) != 0, wasLeft = (kp.dirBits & 8u) != 0;
            if (status.stickX > (wasRight ? 30 : 40)) dirBits = 4u;
            else if (status.stickX < -(wasLeft ? 30 : 40)) dirBits = 8u;
        }
        bool moved = false;
        if (dirBits == 0) {
            kp.held = -1;
        } else {
            kp.held = kp.held < 0 ? 0 : kp.held + 1;
            if (!kp.picked && (kp.held == 0 || (kp.held >= 15 && kp.held % 15 == 0))) {
                const CpuContext saved = *ctx;
                ctx->gpr[3] = kp.updown;
                ctx->gpr[4] = 0; // the sound's player
                if (dirBits == 4u) {
                    MKW_GUEST_FUNC(8063FB64)(ctx); // UpDownControl::HandleRightPress
                } else {
                    MKW_GUEST_FUNC(8063FC90)(ctx); // UpDownControl::HandleLeftPress
                }
                *ctx = saved;
                kp.index = Memory::Read32(kp.updown + 516) % kp.count;
                ShowExtraKart(ctx, i);
                moved = true;
            }
        }
        kp.dirBits = dirBits;
        if (!moved) {
            if (a && !kp.aHeld && !kp.picked) {
                kp.picked = true;
                g_kart.lastKart[i] = kp.karts[kp.index];
                Memory::Write8(kp.updown + 529, 0);
                const CpuContext saved = *ctx;
                ctx->gpr[3] = kp.updown;
                ctx->gpr[4] = 8; // the click, as UpDownControl::HandleClick plays it
                ctx->gpr[5] = 0;
                MKW_GUEST_FUNC(8063D74C)(ctx); // UIControl::PlaySound
                *ctx = saved;
                // As MultiKartSelect::OnUpDownClick for players 1-4: the character's vehicle voice
                // (USA 0x80863F58 -> 0x80864038(soundMgr, 1, character, player)) and the model's state 3
                // (the kart's spin).
                PlayPickVoice(ctx, kp.character, i & 3u, 1);
                SwitchExtraModel(ctx, i, 3);
                RT_LOGF("eight-view", "menu: player %u picks vehicle %d%c", 5 + i, kp.karts[kp.index], 10);
            } else if (back && !kp.bHeld && kp.picked) {
                kp.picked = false;
                Memory::Write8(kp.updown + 529, 1);
                const CpuContext saved = *ctx;
                ctx->gpr[3] = kp.updown;
                ctx->gpr[4] = 6;
                ctx->gpr[5] = 0;
                MKW_GUEST_FUNC(8063D74C)(ctx); // UIControl::PlaySound
                *ctx = saved;
                SwitchExtraModel(ctx, i, 2); // as MultiKartSelect::OnBackPress
            }
        }
        kp.aHeld = a;
        kp.bHeld = back;
        // Players 1-4's boxes stay in their Select state (group 0 anim 2) while their cursor is on them;
        // the page's activation sets 5-8's back to Free (0) after ActivateKartPlayers, and Update dims a
        // Free box (its +124). Back into Select whenever it is Free.
        const uint32_t groups = Memory::Read32(kp.updown + kButtonAnimGroups);
        if (IsGuestPointer(groups) && Memory::Read32(groups + 56) == 0) {
            KartBoxSelected(ctx, kp.updown);
        }
        ColourKartBox(ctx, kp.updown, 4 + i);
    }
    if (g_kart.holding && AllKartsPicked()) {
        ReleaseHeldKartNext(ctx);
    }
}
} // namespace

bool IsExtraVehicleControl(uint32_t control) {
    for (const KartPlayer& kp : g_kart.player) {
        if (kp.model != 0 && kp.model == control) {
            return true;
        }
    }
    return false;
}

// Page::InitControlGroup for the vehicle select being built: room for players 5-8's boxes and pictures.
bool EightViewMenuGrowKartGroup(CpuContext* ctx) {
    if (!g_kart.building || g_kart.grown) {
        return false;
    }
    g_kart.grown = true;
    g_kart.groupCount = ctx->gpr[4];
    ctx->gpr[4] += (MenuModelsForExtras() ? 2u : 1u) * ExtraPlayers();
    return true;
}

// For eight_view_picks.cpp: players 5-8's vehicles from this page (all picked).
bool EightViewMenuExtraVehicles(std::array<uint32_t, 4>& out) {
    if (ExtraPlayers() == 0 || g_kart.page == 0 || !AllKartsPicked()) {
        return false;
    }
    for (uint32_t i = 0; i < 4; ++i) {
        const KartPlayer& kp = g_kart.player[i];
        out[i] = kp.count > 0 ? static_cast<uint32_t>(kp.karts[kp.index]) : 0u;
    }
    return true;
}

// Menu::LoadNextPageWithDelayById from the vehicle select: held while players 5-8 are still picking.
bool EightViewMenuHoldKartNext(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    if (ExtraPlayers() == 0 || page != g_kart.page || page == 0 || Memory::Read32(page + 4) != 129 || AllKartsPicked()) {
        return false;
    }
    g_kart.holding = true;
    g_kart.heldNext = ctx->gpr[4];
    g_kart.heldDelay = ctx->fpr[1].d;
    RT_LOGF("eight-view", "menu: players 1-4 have picked vehicles; waiting for players 5-%u%c", 4 + ExtraPlayers(), 10);
    return true;
}

// Pages::MultiKartSelect::OnInit(page) (USA 0x8082C7CC).
extern "C" void MultiKartSelect_OnInit_808496a4(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    const std::array<int32_t, 4> last = g_kart.lastKart;
    g_kart = {};
    g_kart.lastKart = last;
    // On unless MKW_EIGHT_VIEW_SHARED_KARTS=0 (then players 5-8 pick their vehicles and drift in a round
    // of their own, eight_view_picks.cpp).
    static const bool s_shared = std::getenv("MKW_EIGHT_VIEW_SHARED_KARTS") == nullptr ||
                                 std::strcmp(std::getenv("MKW_EIGHT_VIEW_SHARED_KARTS"), "0") != 0;
    g_kart.building = s_shared && InFiveToEightMenus() && !EightViewPicksRoundActive();
    MKW_GUEST_NEXT(808496A4)(ctx);
    const bool build = g_kart.building;
    g_kart.building = false;
    if (build) {
        g_kart.page = page;
        BuildKartControls(ctx, page);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x808496A4, MultiKartSelect_OnInit_808496a4, "MultiKartSelect_OnInit_808496a4");

// Pages::MultiKartSelect::OnActivate(page) (USA 0x8082CD4C).
extern "C" void MultiKartSelect_OnActivate_80849c24(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(80849C24)(ctx);
    if (page == g_kart.page && page != 0 && !EightViewPicksRoundActive()) {
        g_kart.holding = false;
        ActivateKartPlayers(ctx, page);
        LayOutKartPage(ctx, page);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80849C24, MultiKartSelect_OnActivate_80849c24, "MultiKartSelect_OnActivate_80849c24");

// Pages::MultiKartSelect::AfterControlUpdate(page) (USA 0x8082CEA8).
extern "C" void MultiKartSelect_AfterControlUpdate_80849d80(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(80849D80)(ctx);
    if (page == g_kart.page && page != 0 && !EightViewPicksRoundActive()) {
        LayOutKartPage(ctx, page);
        UpdateKartPlayers(ctx);
        if (std::getenv("MKW_TEST_KART_DIFF") != nullptr && g_kart.player[0].updown != 0) {
            // (test: player 1's vehicle box against player 5's, the fields that differ, once)
            static uint32_t s_frames = 0;
            if (++s_frames == 60) {
                auto diff = [](const char* what, uint32_t x, uint32_t y, uint32_t size) {
                    for (uint32_t o = 0; o < size; o += 4) {
                        const uint32_t vx = Memory::Read32(x + o), vy = Memory::Read32(y + o);
                        if (vx != vy && !(IsGuestPointer(vx) && IsGuestPointer(vy))) {
                            RT_LOGF("eight-view", "test: %s +%u: p1 %08X p5 %08X%c", what, o, vx, vy, 10);
                        }
                    }
                };
                const uint32_t u1 = page + 3472, u5 = g_kart.player[0].updown;
                diff("updown", u1, u5, 1480);
                diff("value", Memory::Read32(u1 + 532), Memory::Read32(u5 + 532), 1140);
                for (uint32_t g = 0; g < 4; ++g) {
                    const uint32_t g1 = Memory::Read32(u1 + 152) + g * 68, g5 = Memory::Read32(u5 + 152) + g * 68;
                    RT_LOGF("eight-view", "test: group %u anim p1 %u p5 %u%c", g, Memory::Read32(g1 + 56), Memory::Read32(g5 + 56), 10);
                }
            }
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80849D80, MultiKartSelect_AfterControlUpdate_80849d80,
                           "MultiKartSelect_AfterControlUpdate_80849d80");

// VehicleModelControl::OnUpdate / InitSelf / SetModelPositionOnAnim(control) (USA 0x80636E14 / 0x80636DA8
// / 0x8063722C): players 5-8's with their model bank in.
#define EIGHT_VIEW_VEHICLE_BANKED(pal, name)                                                    \
    extern "C" void name(CpuContext* ctx) {                                                     \
        const bool extra = IsExtraVehicleControl(ctx->gpr[3]);                                  \
        if (extra) {                                                                            \
            EightViewMenuModelsB(true);                                                         \
        }                                                                                       \
        MKW_GUEST_NEXT(pal)(ctx);                                                               \
        if (extra) {                                                                            \
            EightViewMenuModelsB(false);                                                        \
        }                                                                                       \
    }
// VehicleModelControl::OnUpdate (USA 0x80636E14) shows the picture only once the slot's kart is in
// (ModelRenderer block +8, i.e. renderer +92 + 12 * slot: ModelRenderer::PrepareParams sets it when
// MenuKartModelMgr::Load is done, in bank 1 for players 5-8). A player 5-8 without kart models (no heaps,
// or the load failed) gets the flag set anyway, so the picture shows their driver.
extern "C" void VehicleModelControl_OnUpdate_805f3cf8(CpuContext* ctx) {
    const bool extra = IsExtraVehicleControl(ctx->gpr[3]);
    if (!extra) {
        MKW_GUEST_NEXT(805F3CF8)(ctx);
        return;
    }
    EightViewMenuModelsB(true);
    const uint32_t slot = Memory::Read8(ctx->gpr[3] + 372) & 3u;
    if (g_bank.inRenderer != 0 && !ExtraKartShown(slot)) {
        Memory::Write8(g_bank.inRenderer + kRendererBlocks + slot * 12 + 8, 1);
    }
    MKW_GUEST_NEXT(805F3CF8)(ctx);
    EightViewMenuModelsB(false);
}
REGISTER_NATIVE_WRAPPER_AS(0x805F3CF8, VehicleModelControl_OnUpdate_805f3cf8, "VehicleModelControl_OnUpdate_805f3cf8");
EIGHT_VIEW_VEHICLE_BANKED(805F3C8C, VehicleModelControl_InitSelf_805f3c8c)
REGISTER_NATIVE_WRAPPER_AS(0x805F3C8C, VehicleModelControl_InitSelf_805f3c8c, "VehicleModelControl_InitSelf_805f3c8c");

// MenuModelMgr::RequestKartModel (USA 0x805B3568): with players 5-8's kart records banked it sets theirs;
// nothing while their bank is in without them (it would change players 1-4's).
extern "C" void MenuModelMgr_RequestKartModel_8059e580(CpuContext* ctx) {
    if (g_bank.in && !g_bank.karts) {
        return;
    }
    MKW_GUEST_NEXT(8059E580)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8059E580, MenuModelMgr_RequestKartModel_8059e580, "MenuModelMgr_RequestKartModel_8059e580");

// ArchiveMgr::GetKartArchiveFile(mgr, holder, name, ...) (USA 0x8053BE8C, called directly by
// MenuModelBRRESHandle::BindKartBRRES): while bank 1's MenuKartModelMgr::Update builds players 5-8's
// karts (record p = player 5+p), their files come from kart holder 4+p.
extern "C" void ArchiveMgr_GetKartArchiveFile_805413c8(CpuContext* ctx) {
    if (g_bank.loadingKarts && ctx->gpr[4] < 4) {
        ctx->gpr[4] += 4;
    }
    MKW_GUEST_NEXT(805413C8)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805413C8, ArchiveMgr_GetKartArchiveFile_805413c8, "ArchiveMgr_GetKartArchiveFile_805413c8");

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
        if (MenuModelsForExtras()) {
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
    ctx->gpr[4] += (MenuModelsForExtras() ? 2u : 1u) * ExtraPlayers();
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
    std::array<uint32_t, 4> model{};
    std::array<uint32_t, 8> pane{}; // each picture's model_null pane
};
std::array<CoursePage, 2> g_course; // 0 the cup select, 1 the course select

void BuildCourseModels(CpuContext* ctx, CoursePage& cp) {
    const uint32_t extras = std::min<uint32_t>(ExtraPlayers(), 4);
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
        EightViewMenuModelsB(true);
        ctx->gpr[3] = model;
        ctx->gpr[4] = name;
        ctx->gpr[5] = i;
        MKW_GUEST_FUNC(805F4348)(ctx); // NoteModelControl::Load
        EightViewMenuModelsB(false);
        cp.model[i] = model;
    }
    *ctx = saved;
    RT_LOGF("eight-view", "menu: page %u has pictures for players 5-%u%c", Memory::Read32(cp.page + 4), 4 + extras, 10);
}

// The drift select's rows (LayOutDriftPage: ceil(N/2) rows in the band, scale min(kart_scale, pitch /
// 155)), each picture at its side's edge where the game shows players 1-4's. The picture shows at control
// place + control scale * model_null's place, so the control goes to (wanted - k * pane place) at scale k.
void LayOutCoursePage(CpuContext* ctx, CoursePage& cp) {
    const EightViewLayoutTuning& t = EightViewLayoutTuningNow();
    const uint32_t players = 4 + std::min<uint32_t>(ExtraPlayers(), 4);
    const uint32_t rows = (players + 1) / 2;
    const float pitch = (t.bandTop - t.bandBottom) / static_cast<float>(rows);
    constexpr float kFourPlayerPitch = 155.0f; // the game's two rows (pictures at 95 and -60)
    const float k = std::min(t.kartScale, pitch / kFourPlayerPitch);
    const uint32_t models = Memory::Read32(cp.page + kMenuModels);
    const uint32_t count = Memory::Read32(cp.page + kMenuModelCount);
    for (uint32_t p = 0; p < players; ++p) {
        const uint32_t model =
            p < 4 ? (IsGuestPointer(models) && p < count ? models + p * kNoteModelSize : 0) : cp.model[p - 4];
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
        const float paneX = Memory::ReadFloat32(pane + 44), paneY = Memory::ReadFloat32(pane + 48);
        const float y = t.bandTop - pitch * (static_cast<float>(p / 2) + 0.5f) + t.kartRowLift;
        SetPos(model, paneX - k * paneX, y - k * paneY, k, k);
        // ... and its final place (+76/+80, scale +88/+92), which only UIControl::SetPositionAnim works
        // out from the above, and only while a page slides in or out: the course select comes over the
        // cup select with its entrance already done (CourseSelect::BeforeEntranceAnimations), so there
        // it never would (scratchpad notes: page 111's pictures kept the 4-player places).
        // (Only there: elsewhere it would cut the slide offset SetPositionAnim adds while sliding.)
        if (&cp == &g_course[1]) {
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
        if (Memory::Read8(cp.page + kMenuHasModels) == 0 || Memory::Read32(cp.page + kMenuModelCount) != 4) {
            return false;
        }
        cp.grown = true;
        cp.groupCount = ctx->gpr[4];
        ctx->gpr[4] += std::min<uint32_t>(ExtraPlayers(), 4);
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
        cp.building = InFiveToEightMenus() && MenuModelsForExtras();                           \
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
    const uint32_t sectionMgr = Memory::Read32(MKW_GADDR(809C1E38));
    const uint32_t params = IsGuestPointer(sectionMgr) ? Memory::Read32(sectionMgr + 0x98) : 0;
    std::array<uint32_t, 4> characters{}, vehicles{};
    const bool have = IsGuestPointer(params) && EightViewMenuExtraCharacters(characters) && EightViewMenuExtraVehicles(vehicles);
    uint32_t savedCharacter = 0, savedVehicle = 0;
    if (have) {
        savedCharacter = Memory::Read32(params + 300 + slot * 4);
        savedVehicle = Memory::Read32(params + 316 + slot * 4);
        Memory::Write32(params + 300 + slot * 4, characters[slot]);
        Memory::Write32(params + 316 + slot * 4, vehicles[slot]);
    }
    EightViewMenuModelsB(true);
    MKW_GUEST_NEXT(805F45F8)(ctx);
    EightViewMenuModelsB(false);
    if (have) {
        Memory::Write32(params + 300 + slot * 4, savedCharacter);
        Memory::Write32(params + 316 + slot * 4, savedVehicle);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x805F45F8, NoteModelControl_OnUpdate_805f45f8, "NoteModelControl_OnUpdate_805f45f8");
// SetModelPositionOnAnim moves a picture's model_null pane every frame it animates, also while its page
// plays its way out (when the page's AfterControlUpdate, where the 8-player layout is put back, no longer
// runs): the layout again right after it, for the cup / course and drift selects' pictures.
extern "C" void NoteModelControl_SetModelPositionOnAnim_805f4e4c(CpuContext* ctx) {
    const uint32_t control = ctx->gpr[3];
    const bool extra = IsExtraNoteControl(control);
    if (extra) {
        EightViewMenuModelsB(true);
    }
    MKW_GUEST_NEXT(805F4E4C)(ctx);
    if (extra) {
        EightViewMenuModelsB(false);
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
                          (IsGuestPointer(models) && control >= models && control < models + 4 * kNoteModelSize);
        if (mine) {
            LayOutCoursePage(ctx, cp);
        }
    }
    if (g_drift.page != 0) {
        const uint32_t models = Memory::Read32(g_drift.page + kDriftPageModels);
        bool mine = IsGuestPointer(models) && control >= models && control < models + 4 * kNoteModelSize;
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
