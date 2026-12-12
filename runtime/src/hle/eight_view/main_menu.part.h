// Part of eight_view_mode.cpp: main menu 5-8 and 9-12 Players buttons.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// Main menu: 5-8 player buttons.
//
// The main menu (Pages::MainMenu) builds its Multiplayer box in CreateControl(page, 1) (USA
// 0x80830F6C): a control group (page +1732 + 372) of three PushButtons, loaded from Title.szs
// button/ctrl/TopMenuMulti.brctr with the variants ButtonMulti2P/3P/4P (button ids 1-3, kept at
// page +3220 + 4 * id). OnButtonClick (USA 0x80831AF8) turns id 1-3 into a local player count of
// id + 1 (MainMenu::ResetSectionParamsAndRacedataScenario1) and goes to the multiplayer section
// (0x54). This adds a "5-8 Players" button to the box, which turns the four buttons into 5-8 Players
// (ids 8-11, which the game's own handler ignores), built the way the 4P button is. Clicking one runs the
// 4P click (4 players join as usual) and records the pick, which turns this mode on for the race
// with players 5-N on pads 5-8. Their text is the 4P text ("4", a size tag, "Players") with the
// digit changed, given out under message ids the BMG lookups below answer.
// A "9-12 Players" button sits to the right of 5-8 and works the same way (ids 13-16 for 9-12 Players):
// a 9-12 pick plays as an 8-player game on the menus (players 5-8 join on pads 5-8) and races on the
// 12-screen grid (TwelveViewSwitch, screens.part.h). Players 9-12 have no pads yet (the 12-player work,
// docs/8-player/66-twelve-player-plan.md): their connect boxes show, and screens 9-12 follow the CPUs.
namespace {
constexpr uint32_t kMainMenuGroups = 1732;
constexpr uint32_t kMainMenuGroupSize = 372;
constexpr uint32_t kMainMenuButtons = 3220; // button pointers by id
constexpr uint32_t kPushButtonWrapper = 24; // the PushButton inside its 620-byte allocation
constexpr uint32_t kPushButtonSize = 620;
constexpr uint32_t kPushButtonId = 576;
constexpr uint32_t kFirstExtraButtonId = 8;
constexpr uint32_t kFourPlayersMessage = 0x900;
constexpr uint32_t kExtraMessageBase = 0x00EE0000; // + player count
constexpr uint32_t kSyntheticIndex = 0x40000000;   // | (index of the 4P text << 4) | player count

bool g_buildingMulti = false;
std::array<uint32_t, 6> g_multiLoadArgs{}; // PushButton::Load r4-r9 of the last Multiplayer button
bool g_multiLoadSeen = false;
uint32_t g_multiCropName = 0;
std::array<double, 4> g_multiCrop{};
bool g_multiCropSeen = false;
uint32_t g_extraTextBuffer = 0; // kTextSlots x 256 bytes in the system heap (TextSlot below)
int32_t g_lastExtraButton = -1;    // 5-8 player button last clicked (0-3), to select it again
uint32_t g_instructionPlayers = 0; // while the instruction line is set for a 5-8 player button
constexpr uint32_t kSyntheticInstruction = 0x20000000; // with kSyntheticIndex: instruction text
constexpr uint32_t kExtraTextSlot = 256;
std::array<uint32_t, 4> g_extraButtons{}; // this page's 5-8 (or 9-12) player buttons
// The count buttons are the Multiplayer box's first 4 slots, one per player of a range of 4.
static_assert(kEightLocals - kNativeLocals == 4 && kMaxLocals - kEightLocals == 4,
              "the Multiplayer box holds 4 buttons per range: 5-8 and 9-12");
uint32_t g_extraButtonsPage = 0;

// The in-box layout:
// the Multiplayer box holds five buttons, 2, 3, 4 Players, "5-8 Players" and "9-12 Players". Clicking
// 5-8 turns the first four into 5, 6, 7 and 8 Players and the fifth into "9-12 Players"; clicking 9-12
// turns them into 9, 10, 11, 12 Players and "5-8 Players" (their ids and texts change; nothing is hidden
// or added, so moving between them stays the game's own); B turns them back.
constexpr uint32_t kMoreButtonId = 12;           // "5-8 Players"
constexpr uint32_t kFirstTwelveButtonId = 13;    // 9, 10, 11, 12 Players: ids 13-16
constexpr uint32_t kTwelveButtonId = 17;         // "9-12 Players"
constexpr uint32_t kTwelvePlayers = 12;          // the largest pick
constexpr uint32_t kMorePlayers = 13;    // the "player count" that stands for the 5-8 button's texts
constexpr uint32_t kTwelveRange = 14;    // ... and for the 9-12 button's (both fit the 4-bit field)
constexpr uint32_t kBoxButtons = 5;
// The texts made here, one 256-byte slot each: buttons 5-12, their instructions, the two range buttons'.
constexpr uint32_t kTextSlots = 2 * (kTwelvePlayers - kNativeLocals) + 4;
uint32_t TextSlot(uint32_t players, bool instruction) {
    if (players >= kMorePlayers) {
        return 2 * (kTwelvePlayers - kNativeLocals) + (players - kMorePlayers) * 2 + (instruction ? 1 : 0);
    }
    return (instruction ? kTwelvePlayers - kNativeLocals : 0) + players - (kNativeLocals + 1);
}
bool IsMadeText(uint32_t players) { // a player count (5-12) or range token (13, 14) this file makes texts for
    return players > kNativeLocals && players <= kTwelveRange;
}
enum class BoxMode { Normal, FiveToEight, NineToTwelve };
BoxMode g_boxMode = BoxMode::Normal;
uint32_t g_twelvePick = 0;   // 9-12 picked on the main menu (0: none); the menus then run as 8 players
std::array<uint32_t, kBoxButtons> g_boxButtons{}; // 2P, 3P, 4P (the game's), 5-8 and 9-12 (ours)
std::array<uint32_t, 3> g_gameMessages{};  // the 2P, 3P, 4P buttons' own texts
std::vector<std::pair<uint32_t, uint32_t>> g_multiMessages; // (control, message) set while building
uint32_t g_extraButtonsFourP = 0;
uint32_t g_extraButtonsThreeP = 0;
} // namespace

void EightViewMenuDriftButtonLoaded(CpuContext* ctx, uint32_t button, uint32_t variant); // menu_drift_select.part.h
// PushButton::Load(button, dir, ctrl, variant, playerFlags, ...): remember the Multiplayer buttons'.
extern "C" void PushButton_Load_805bd518(CpuContext* ctx) {
    if (g_buildingMulti) {
        for (uint32_t i = 0; i < g_multiLoadArgs.size(); ++i) {
            g_multiLoadArgs[i] = ctx->gpr[4 + i];
        }
        g_multiLoadSeen = true;
    }
    const uint32_t button = ctx->gpr[3], variant = ctx->gpr[6];
    MKW_GUEST_NEXT(805BD518)(ctx);
    EightViewMenuDriftButtonLoaded(ctx, button, variant); // the drift pages' Modern / Classic (Simple controls)
}
REGISTER_NATIVE_WRAPPER_AS(0x805BD518, PushButton_Load_805bd518, "PushButton_Load_805bd518");

// LayoutUIControl::CropMovie(control, pane, 4 floats): the part of the menu movie a button shows.
extern "C" void LayoutUIControl_CropMovie_8063e5c4(CpuContext* ctx) {
    if (g_buildingMulti) {
        g_multiCropName = ctx->gpr[4];
        for (uint32_t i = 0; i < 4; ++i) {
            g_multiCrop[i] = ctx->fpr[1 + i].d;
        }
        g_multiCropSeen = true;
    }
    MKW_GUEST_NEXT(8063E5C4)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8063E5C4, LayoutUIControl_CropMovie_8063e5c4, "LayoutUIControl_CropMovie_8063e5c4");

// UIControl::InitControlGroup(group, count): room for the 5-8 and 9-12 buttons in the Multiplayer group.
extern "C" void UIControl_InitControlGroup_8063d268(CpuContext* ctx) {
    if (g_buildingMulti && ctx->gpr[4] == 3) {
        ctx->gpr[4] = kBoxButtons;
    }
    MKW_GUEST_NEXT(8063D268)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8063D268, UIControl_InitControlGroup_8063d268, "UIControl_InitControlGroup_8063d268");

namespace {
// A control's position (UIControl): +0x4 its own (translation x, y, z, scale x, y) relative to its
// parent, +0x1C the same in screen terms (parent applied), worked out when the button is loaded, so
// both are set. The 4P button gives the parent's offset and scale.
constexpr uint32_t kControlPos = 0x4;
constexpr uint32_t kControlScreenPos = 0x1C;

// A control's own place and size, and its screen place and size from its parent's (taken from a
// reference control with the same parent).
void SetControlPlace(uint32_t button, float x, float y, float sx, float sy, float parentX, float parentY,
                     float parentScale) {
    Memory::WriteFloat32(button + kControlPos, x);
    Memory::WriteFloat32(button + kControlPos + 4, y);
    Memory::WriteFloat32(button + kControlPos + 0xC, sx);
    Memory::WriteFloat32(button + kControlPos + 0x10, sy);
    Memory::WriteFloat32(button + kControlScreenPos, parentX + x * parentScale);
    Memory::WriteFloat32(button + kControlScreenPos + 4, parentY + y * parentScale);
    Memory::WriteFloat32(button + kControlScreenPos + 0xC, sx * parentScale);
    Memory::WriteFloat32(button + kControlScreenPos + 0x10, sy * parentScale);
}

// The five box buttons side by side where the game's three were: the same total width, each at
// 3/5 of its size (uniform, so the text and the movie in it keep their shape), centred on the 3P
// button's place.
void PlaceBoxButtons(const std::array<uint32_t, kBoxButtons>& buttons) {
    const uint32_t threeP = buttons[1], fourP = buttons[2];
    const float x3 = Memory::ReadFloat32(threeP + kControlPos);
    const float y3 = Memory::ReadFloat32(threeP + kControlPos + 4);
    const float sx = Memory::ReadFloat32(threeP + kControlPos + 0xC);
    const float sy = Memory::ReadFloat32(threeP + kControlPos + 0x10);
    const float step = Memory::ReadFloat32(fourP + kControlPos) - x3;
    if (!(sx > 0.0f) || !(step > 0.0f)) {
        return;
    }
    const float parentScale = Memory::ReadFloat32(threeP + kControlScreenPos + 0xC) / sx;
    const float parentX = Memory::ReadFloat32(threeP + kControlScreenPos) - x3 * parentScale;
    const float parentY = Memory::ReadFloat32(threeP + kControlScreenPos + 4) - y3 * parentScale;
    constexpr float k = 3.0f / kBoxButtons;
    for (uint32_t i = 0; i < kBoxButtons; ++i) {
        const float x = x3 + (static_cast<float>(i) - 0.5f * (kBoxButtons - 1)) * step * k;
        SetControlPlace(buttons[i], x, y3, sx * k, sy * k, parentX, parentY, parentScale);
    }
}

// Moves player 1's cursor to a button with PushButton::Select (USA 0x805B5EA0, PAL 0x805BDB44): it
// leaves a request in the menu input manager (button +432, per player +168), which moves the cursor
// on its next update and deselects the old button the usual way. (The page's select call, vtable
// +120, lights the new button directly and left the old one lit too.)
void MoveCursorTo(CpuContext* ctx, uint32_t button) {
    if (!IsGuestPointer(button) || !IsGuestPointer(Memory::Read32(button + 432))) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = button;
    ctx->gpr[4] = 0; // player 1
    MKW_GUEST_FUNC(805BDB44)(ctx); // PushButton::Select
    *ctx = saved;
}

// Turns the box's buttons into 5-8 Players, 9-12 Players, or back into 2, 3, 4, 5-8 and 9-12 Players.
void SetBoxMode(CpuContext* ctx, BoxMode mode) {
    for (const uint32_t b : g_boxButtons) {
        if (!IsGuestPointer(b)) {
            return;
        }
    }
    g_boxMode = mode;
    const CpuContext saved = *ctx;
    for (uint32_t k = 0; k < kBoxButtons; ++k) {
        const uint32_t button = g_boxButtons[k];
        uint32_t id = 0, message = 0;
        if (mode == BoxMode::Normal) {
            id = k < 3 ? k + 1 : (k == 3 ? kMoreButtonId : kTwelveButtonId);
            message = k < 3 ? g_gameMessages[k] : kExtraMessageBase + (k == 3 ? kMorePlayers : kTwelveRange);
        } else if (k == kBoxButtons - 1) {
            // The last button takes you to the other range.
            id = mode == BoxMode::FiveToEight ? kTwelveButtonId : kMoreButtonId;
            message = kExtraMessageBase + (mode == BoxMode::FiveToEight ? kTwelveRange : kMorePlayers);
        } else {
            const bool twelve = mode == BoxMode::NineToTwelve;
            id = (twelve ? kFirstTwelveButtonId : kFirstExtraButtonId) + k;
            message = kExtraMessageBase + (twelve ? kEightLocals : kNativeLocals) + 1 + k;
        }
        Memory::Write32(button + kPushButtonId, id);
        ctx->gpr[3] = button;
        ctx->gpr[4] = message;
        ctx->gpr[5] = 0;
        MKW_GUEST_FUNC(8063DDB4)(ctx); // LayoutUIControl::SetMessage
    }
    *ctx = saved;
}
} // namespace

void NoteMultiplayerMessage(uint32_t control, uint32_t message) {
    if (g_buildingMulti) {
        g_multiMessages.emplace_back(control, message);
    }
}

// Pages::MainMenu::CreateControl(page, group index).
extern "C" void MainMenu_CreateControl_80850580(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    const uint32_t which = ctx->gpr[4];
    if (which != 1) {
        MKW_GUEST_NEXT(80850580)(ctx);
        return;
    }
    g_buildingMulti = true;
    g_multiLoadSeen = false;
    g_multiCropSeen = false;
    g_multiMessages.clear();
    g_boxMode = BoxMode::Normal;
    g_boxButtons = {};
    MKW_GUEST_NEXT(80850580)(ctx);
    g_buildingMulti = false;
    const uint32_t fourP = Memory::Read32(page + kMainMenuButtons + 3 * 4);
    const uint32_t threeP = Memory::Read32(page + kMainMenuButtons + 2 * 4);
    if (!g_multiLoadSeen || !IsGuestPointer(fourP) || !IsGuestPointer(threeP)) {
        RT_LOGF("eight-view", "menu: 5-8 player buttons not added (no 4P button)%c", 10);
        return;
    }
    const uint32_t fourPWrapper = fourP - kPushButtonWrapper;
    const uint32_t group = page + kMainMenuGroups + kMainMenuGroupSize;
    const CpuContext saved = *ctx;
    for (uint32_t k = 0; k < kBoxButtons - 3; ++k) { // 5-8, then 9-12
        ctx->gpr[3] = kPushButtonSize;
        MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
        const uint32_t wrapper = ctx->gpr[3];
        if (!IsGuestPointer(wrapper)) {
            break;
        }
        const uint32_t button = wrapper + kPushButtonWrapper;
        Memory::Write32(wrapper, Memory::Read32(fourPWrapper));
        Memory::Write8(wrapper + 12, 0);
        Memory::Write32(wrapper + 16, 0);
        ctx->gpr[3] = button;
        MKW_GUEST_FUNC(805BD3A8)(ctx); // PushButton::__ct
        Memory::Write32(wrapper, Memory::Read32(fourPWrapper));
        Memory::Write32(button, Memory::Read32(fourP));
        ctx->gpr[3] = group;
        ctx->gpr[4] = 3 + k;
        ctx->gpr[5] = button;
        MKW_GUEST_FUNC(8063D278)(ctx); // UIControl::AddControl
        ctx->gpr[3] = button;
        for (uint32_t i = 0; i < g_multiLoadArgs.size(); ++i) {
            ctx->gpr[4 + i] = g_multiLoadArgs[i];
        }
        MKW_GUEST_NEXT(805BD518)(ctx); // PushButton::Load (as the 4P button)
        ctx->gpr[3] = page;
        ctx->gpr[4] = button;
        const uint32_t setup = Memory::Read32(Memory::Read32(page) + 140);
        ctx->ctr = setup;
        InvokeIndirectCpu(setup, ctx); // the page's button setup, as for its own
        Memory::Write32(button + kPushButtonId, k == 0 ? kMoreButtonId : kTwelveButtonId);
        if (g_multiCropSeen) {
            ctx->gpr[3] = button;
            ctx->gpr[4] = g_multiCropName;
            for (uint32_t i = 0; i < 4; ++i) {
                ctx->fpr[1 + i].d = g_multiCrop[i];
            }
            MKW_GUEST_NEXT(8063E5C4)(ctx); // LayoutUIControl::CropMovie
        }
        ctx->gpr[3] = button;
        ctx->gpr[4] = kExtraMessageBase + (k == 0 ? kMorePlayers : kTwelveRange);
        ctx->gpr[5] = 0;
        MKW_GUEST_FUNC(8063DDB4)(ctx); // LayoutUIControl::SetMessage
        g_boxButtons[3 + k] = button;
    }
    g_extraButtonsPage = page;
    g_extraButtonsFourP = fourP;
    g_extraButtonsThreeP = threeP;
    if (IsGuestPointer(g_boxButtons[3]) && IsGuestPointer(g_boxButtons[4])) {
        const uint32_t twoP = Memory::Read32(page + kMainMenuButtons + 1 * 4);
        g_boxButtons[0] = twoP;
        g_boxButtons[1] = threeP;
        g_boxButtons[2] = fourP;
        // Their own texts, to put back after 5-8 mode (the 4P text is message 0x900; the others
        // are taken from what the page set while building, else the two before it).
        for (uint32_t k = 0; k < 3; ++k) {
            g_gameMessages[k] = kFourPlayersMessage - (2 - k);
            for (const auto& [control, message] : g_multiMessages) {
                if (control == g_boxButtons[k]) {
                    g_gameMessages[k] = message;
                }
            }
        }
        for (uint32_t k = 0; k < g_extraButtons.size(); ++k) {
            g_extraButtons[k] = g_boxButtons[k]; // in 5-8 / 9-12 mode the 5..8 / 9..12 Players buttons
        }
        PlaceBoxButtons(g_boxButtons);
        // Back from a 5-8 or 9-12 player race: the box opens in that mode (MainMenu::OnActivate then
        // selects the button last clicked).
        if (g_lastExtraButton >= 0 && g_menuPlayers > kNativeLocals) {
            SetBoxMode(ctx, g_twelvePick != 0 ? BoxMode::NineToTwelve : BoxMode::FiveToEight);
        }
    }
    *ctx = saved;
    RT_LOGF("eight-view", "menu: added the 5-8 and 9-12 player %s (2P/3P/4P texts %X %X %X)%c",
            "buttons in the Multiplayer box", g_gameMessages[0], g_gameMessages[1],
            g_gameMessages[2], 10);
}
REGISTER_NATIVE_WRAPPER_AS(0x80850580, MainMenu_CreateControl_80850580, "MainMenu_CreateControl_80850580");

// Pages::MainMenu::OnButtonClick(page, button, ...): record the player count; 5-8 click as 4P.
extern "C" void MainMenu_OnButtonClick_8085110c(CpuContext* ctx) {
    const uint32_t button = ctx->gpr[4];
    const uint32_t id = IsGuestPointer(button) ? Memory::Read32(button + kPushButtonId) : 0;
    if (id == kMoreButtonId || id == kTwelveButtonId) {
        // 5-8 (9-12) Players: the box's first four buttons become 5-8 (9-12) Players, the cursor on 5 (9).
        SetBoxMode(ctx, id == kMoreButtonId ? BoxMode::FiveToEight : BoxMode::NineToTwelve);
        MoveCursorTo(ctx, g_boxButtons[0]);
        RT_LOGF("eight-view", "menu: %s Players opened%c", id == kMoreButtonId ? "5-8" : "9-12", 10);
        return;
    }
    const bool fiveToEight = id >= kFirstExtraButtonId && id < kFirstExtraButtonId + 4;
    const bool nineToTwelve = id >= kFirstTwelveButtonId && id < kFirstTwelveButtonId + 4;
    if (fiveToEight || nineToTwelve) {
        const uint32_t k = id - (fiveToEight ? kFirstExtraButtonId : kFirstTwelveButtonId);
        // A 9-12 pick runs the menus as an 8-player game (players 5-8 on pads 5-8) and remembers the
        // count for the 12-screen race and the connect screen's boxes 9-12.
        g_twelvePick = nineToTwelve ? kEightLocals + 1 + k : 0;
        g_menuPlayers = nineToTwelve ? kEightLocals : kNativeLocals + 1 + k;
        g_lastExtraButton = static_cast<int32_t>(k);
        RT_LOGF("eight-view", "menu: %u players picked (4 on the menus, %u on pads 5-8%s)%c",
                nineToTwelve ? g_twelvePick : g_menuPlayers, g_menuPlayers - kNativeLocals,
                nineToTwelve ? ", 12 screens" : "", 10);
        Memory::Write32(button + kPushButtonId, 3);
        MKW_GUEST_NEXT(8085110C)(ctx);
        Memory::Write32(button + kPushButtonId, id);
        return;
    }
    g_menuPlayers = id >= 1 && id <= 3 ? id + 1 : 0;
    g_twelvePick = 0;
    g_lastExtraButton = -1;
    MKW_GUEST_NEXT(8085110C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8085110C, MainMenu_OnButtonClick_8085110c, "MainMenu_OnButtonClick_8085110c");

#include "menu_bmg_texts.h"
// eight_view_menu.cpp's custom menu texts: each answers for its own ids and indexes first.
bool EightViewMenuGetMsgId(CpuContext* ctx);
bool EightViewMenuGetMessageById(CpuContext* ctx);
bool EightViewMenuGetFontIndex(CpuContext* ctx);

// BMGHolder::GetMsgId(holder, message id) -> index: the extra buttons' ids get an index that
// carries the 4P text's index and the player count.
extern "C" void BMGHolder_GetMsgId_805f8c88(CpuContext* ctx) {
    if (EightViewMenuGetMsgId(ctx)) {
        return;
    }
    const uint32_t message = ctx->gpr[4];
    // MKW_MENU_LAYOUT_DATA with our texts in the archives (menu_bmg_texts.h): the same texts as game messages.
    const uint32_t realId = g_instructionPlayers != 0 ? MenuBmgInstructionId(g_instructionPlayers)
                            : message >= kExtraMessageBase && IsMadeText(message - kExtraMessageBase)
                                ? MenuBmgButtonId(message - kExtraMessageBase)
                                : 0;
    if (realId != 0) {
        ctx->gpr[4] = realId;
        MKW_GUEST_NEXT(805F8C88)(ctx);
        return;
    }
    if (g_instructionPlayers != 0) {
        // The instruction line of a 5-8 player button: the 4P button's line is looked up; its index
        // is kept for the text attributes and the text is replaced.
        MKW_GUEST_NEXT(805F8C88)(ctx);
        const int32_t index = static_cast<int32_t>(ctx->gpr[3]);
        if (index >= 0) {
            ctx->gpr[3] = kSyntheticIndex | kSyntheticInstruction | (static_cast<uint32_t>(index) << 4) | g_instructionPlayers;
        }
        return;
    }
    if (message < kExtraMessageBase || !IsMadeText(message - kExtraMessageBase)) {
        MKW_GUEST_NEXT(805F8C88)(ctx);
        return;
    }
    ctx->gpr[4] = kFourPlayersMessage;
    MKW_GUEST_NEXT(805F8C88)(ctx);
    const int32_t index = static_cast<int32_t>(ctx->gpr[3]);
    ctx->gpr[3] = index < 0 ? 0xFFFFFFFFu
                            : kSyntheticIndex | (static_cast<uint32_t>(index) << 4) | (message - kExtraMessageBase);
}
REGISTER_NATIVE_WRAPPER_AS(0x805F8C88, BMGHolder_GetMsgId_805f8c88, "BMGHolder_GetMsgId_805f8c88");

// BMGHolder::GetMessageById(holder, index) -> text: the 4P text with its digit changed.
extern "C" void BMGHolder_GetMessageById_805f8cf0(CpuContext* ctx) {
    if (EightViewMenuGetMessageById(ctx)) {
        return;
    }
    const uint32_t index = ctx->gpr[4];
    if ((index & 0xC0000000u) != kSyntheticIndex) {
        MKW_GUEST_NEXT(805F8CF0)(ctx);
        return;
    }
    const uint32_t players = index & 0xFu;
    const bool instruction = (index & kSyntheticInstruction) != 0;
    ctx->gpr[4] = (index & 0x0FFFFFF0u) >> 4;
    MKW_GUEST_NEXT(805F8CF0)(ctx);
    const uint32_t text = ctx->gpr[3];
    if (!IsGuestPointer(text) || !IsMadeText(players)) {
        return;
    }
    if (g_extraTextBuffer == 0) {
        const CpuContext saved = *ctx;
        MKW_GUEST_FUNC(80008E84)(ctx); // RKSystem::GetStaticInstance
        const uint32_t heap = Memory::Read32(ctx->gpr[3] + 100); // system heap
        ctx->gpr[3] = kTextSlots * kExtraTextSlot;
        ctx->gpr[4] = 4;
        ctx->gpr[5] = heap;
        MKW_GUEST_FUNC(80229814)(ctx); // EGG::Heap::Alloc
        g_extraTextBuffer = IsGuestPointer(ctx->gpr[3]) ? ctx->gpr[3] : 0;
        *ctx = saved;
        if (g_extraTextBuffer == 0) {
            return;
        }
    }
    if (instruction) {
        char line[128];
        if (players == kMorePlayers) {
            std::snprintf(line, sizeof(line), "Race with 5 to 8 players. Players 5-8 use extra controllers.");
        } else if (players == kTwelveRange) {
            std::snprintf(line, sizeof(line), "Race with 9 to 12 players on 12 screens. Players 5-12 use extra controllers.");
        } else if (players == 5) {
            std::snprintf(line, sizeof(line), "Race with 5 players. Player 5 uses an extra controller.");
        } else {
            std::snprintf(line, sizeof(line), "Race with %u players. Players 5-%u use extra controllers.", players, players);
        }
        const uint32_t out = g_extraTextBuffer + TextSlot(players, true) * kExtraTextSlot;
        uint32_t i = 0;
        for (; line[i] != 0; ++i) {
            Memory::Write16(out + i * 2, static_cast<uint16_t>(line[i]));
        }
        Memory::Write16(out + i * 2, 0);
        ctx->gpr[3] = out;
        return;
    }
    const uint32_t out = g_extraTextBuffer + TextSlot(players, false) * kExtraTextSlot;
    // Copy up to the terminating 0; a tag (0x1A, then its length in bytes in the next unit's high
    // byte) is copied whole, as its parameters can hold zeros. The leading '4' becomes the player
    // count ("5-8" / "9-12" for the range buttons).
    char digits[8];
    if (players == kMorePlayers) {
        std::snprintf(digits, sizeof(digits), "5-8");
    } else if (players == kTwelveRange) {
        std::snprintf(digits, sizeof(digits), "9-12");
    } else {
        std::snprintf(digits, sizeof(digits), "%u", players);
    }
    uint32_t i = 0;
    uint32_t o = 0;
    while (i < 31 && o < 120) {
        const uint16_t c = Memory::Read16(text + i * 2);
        if (c == 0) {
            break;
        }
        uint32_t units = 1;
        if (c == 0x1A) {
            units = std::max<uint32_t>(2u, (Memory::Read16(text + i * 2 + 2) >> 8) / 2u);
        }
        for (uint32_t u = 0; u < units && i < 31; ++u, ++i) {
            const uint16_t v = Memory::Read16(text + i * 2);
            if (i == 0 && v == '4') {
                for (const char* d = digits; *d != 0; ++d) {
                    Memory::Write16(out + o++ * 2, static_cast<uint16_t>(*d));
                }
            } else {
                Memory::Write16(out + o++ * 2, v);
            }
        }
    }
    Memory::Write16(out + o * 2, 0);
    ctx->gpr[3] = out;
}
REGISTER_NATIVE_WRAPPER_AS(0x805F8CF0, BMGHolder_GetMessageById_805f8cf0, "BMGHolder_GetMessageById_805f8cf0");

// BMGHolder::GetFontIndex(holder, index): the 4P text's attributes.
extern "C" void BMGHolder_GetFontIndex_805f8d2c(CpuContext* ctx) {
    if (EightViewMenuGetFontIndex(ctx)) {
        return;
    }
    const uint32_t index = ctx->gpr[4];
    if ((index & 0xC0000000u) == kSyntheticIndex) {
        ctx->gpr[4] = (index & 0x0FFFFFF0u) >> 4;
    }
    MKW_GUEST_NEXT(805F8D2C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805F8D2C, BMGHolder_GetFontIndex_805f8d2c, "BMGHolder_GetFontIndex_805f8d2c");


// Pages::MainMenu::OnExternalButtonSelect(page, button, ...): the instruction line for a button,
// from a table by button id (ids 8-11 would read past it). A 5-8 player button gets the 4P button's
// line with its own text (see BMGHolder::GetMsgId above).
extern "C" void MainMenu_OnExternalButtonSelect_8085151c(CpuContext* ctx) {
    const uint32_t button = ctx->gpr[4];
    const uint32_t id = IsGuestPointer(button) ? Memory::Read32(button + kPushButtonId) : 0;
    if (id == kMoreButtonId) {
        g_instructionPlayers = kMorePlayers;
    } else if (id == kTwelveButtonId) {
        g_instructionPlayers = kTwelveRange;
    } else if (id >= kFirstExtraButtonId && id < kFirstExtraButtonId + 4) {
        g_instructionPlayers = kNativeLocals + 1 + (id - kFirstExtraButtonId);
    } else if (id >= kFirstTwelveButtonId && id < kFirstTwelveButtonId + 4) {
        g_instructionPlayers = kEightLocals + 1 + (id - kFirstTwelveButtonId);
    } else {
        MKW_GUEST_NEXT(8085151C)(ctx);
        return;
    }
    Memory::Write32(button + kPushButtonId, 3);
    MKW_GUEST_NEXT(8085151C)(ctx);
    Memory::Write32(button + kPushButtonId, id);
    g_instructionPlayers = 0;
}
REGISTER_NATIVE_WRAPPER_AS(0x8085151C, MainMenu_OnExternalButtonSelect_8085151c, "MainMenu_OnExternalButtonSelect_8085151c");

// Pages::MainMenu::OnActivate(page): it selects the button last clicked, by the id the click stored
// (the 4P id for a 5-8 player button, which clicks as 4P). Select the 5-8 player button instead,
// with the page's own select call (vtable +120, as OnActivate uses).
extern "C" void MainMenu_OnActivate_80850db0(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(80850DB0)(ctx);
    if (g_lastExtraButton < 0 || page != g_extraButtonsPage || g_menuPlayers <= kNativeLocals) {
        return;
    }
    const uint32_t button = g_extraButtons[static_cast<uint32_t>(g_lastExtraButton)];
    if (!IsGuestPointer(button)) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = page;
    ctx->gpr[4] = button;
    const uint32_t select = Memory::Read32(Memory::Read32(page) + 120);
    ctx->ctr = select;
    InvokeIndirectCpu(select, ctx);
    *ctx = saved;
}
REGISTER_NATIVE_WRAPPER_AS(0x80850DB0, MainMenu_OnActivate_80850db0, "MainMenu_OnActivate_80850db0");

// Pages::MainMenu::OnBackPress(page, ...) (USA 0x80832098): in 5-8 mode, B turns the box's buttons
// back into 2, 3, 4 and 5-8 Players (with 5-8 selected) instead of leaving the main menu.
extern "C" void MainMenu_OnBackPress_808516ac(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    if (g_boxMode != BoxMode::Normal && page == g_extraButtonsPage) {
        const bool twelve = g_boxMode == BoxMode::NineToTwelve;
        SetBoxMode(ctx, BoxMode::Normal);
        MoveCursorTo(ctx, g_boxButtons[twelve ? 4 : 3]); // back on 5-8 / 9-12 Players
        RT_LOGF("eight-view", "menu: back from %s Players%c", twelve ? "9-12" : "5-8", 10);
        return;
    }
    MKW_GUEST_NEXT(808516AC)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x808516AC, MainMenu_OnBackPress_808516ac, "MainMenu_OnBackPress_808516ac");

// The 9-12 Players pick (9-12; 0 = none): the main menu's, else the test pick MKW_TEST_MENU_PLAYERS=9..12.
// The menus run as an 8-player game meanwhile (EightViewMenuPlayers() is 8).
uint32_t EightViewMenuTwelvePlayers() {
    static const uint32_t s_test = [] {
        const char* v = EnvSwitches::Get("MKW_TEST_MENU_PLAYERS");
        const uint32_t n = v != nullptr ? static_cast<uint32_t>(std::strtoul(v, nullptr, 10)) : 0u;
        return n > kEightLocals && n <= kTwelvePlayers ? n : 0u;
    }();
    if (g_menuPlayers != 0) {
        return g_twelvePick;
    }
    return s_test;
}

// Players 9-12's colours (divider.part.h): in a 9-12 player game, or a race with more than 8 screens.
bool TwelveColoursWanted() {
    return EightViewMenuTwelvePlayers() != 0 || (g_state.active && g_state.screens > kBankedScreens);
}
