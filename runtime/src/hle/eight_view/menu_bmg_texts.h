#pragma once

// Our menu texts as real game messages (docs/8-player/92-two-screen-menus.md section 7.7).
//
// tools/ui-assets/build_ui_assets.py reads this table (one entry a line, as written here) and adds each text to
// message/Menu.bmg of the Title, MenuMulti and MenuSingle text archives (_U, _M, _Q), with the style message's
// attributes, plus the marker file kMenuBmgMarker. With MKW_MENU_LAYOUT_DATA on and the marker in the archives,
// the menus ask for these ids (menu_layout_data.cpp: MenuBmgTextId and friends) instead of making the texts in
// code; the wording is the same either way. A text "#4P:<n>" is the style message (the game's "4 Players") with
// its leading 4 replaced by <n>, so it keeps the game's size tag in every language.

#include <cstdint>

struct MenuBmgText {
    uint32_t id;
    uint32_t style; // the game message whose attributes (and, for "#4P:", text) it takes
    const char* text;
};

inline constexpr const char* kMenuBmgMarker = "message/WiiCompiled12P-texts.txt";
inline constexpr uint32_t kMenuBmgButtonBase = 12000;      // + player count (5-12), 13 = "5-8", 14 = "9-12"
inline constexpr uint32_t kMenuBmgInstructionBase = 12020; // the same counts: the main menu's instruction line

inline constexpr MenuBmgText kMenuBmgTexts[] = {
    {12005, 2304, "#4P:5"},
    {12006, 2304, "#4P:6"},
    {12007, 2304, "#4P:7"},
    {12008, 2304, "#4P:8"},
    {12009, 2304, "#4P:9"},
    {12010, 2304, "#4P:10"},
    {12011, 2304, "#4P:11"},
    {12012, 2304, "#4P:12"},
    {12013, 2304, "#4P:5-8"},
    {12014, 2304, "#4P:9-12"},
    {12025, 2503, "Race with 5 players. Player 5 uses an extra controller."},
    {12026, 2503, "Race with 6 players. Players 5-6 use extra controllers."},
    {12027, 2503, "Race with 7 players. Players 5-7 use extra controllers."},
    {12028, 2503, "Race with 8 players. Players 5-8 use extra controllers."},
    {12029, 2503, "Race with 9 players. Players 5-9 use extra controllers."},
    {12030, 2503, "Race with 10 players. Players 5-10 use extra controllers."},
    {12031, 2503, "Race with 11 players. Players 5-11 use extra controllers."},
    {12032, 2503, "Race with 12 players. Players 5-12 use extra controllers."},
    {12033, 2503, "Race with 5 to 8 players. Players 5-8 use extra controllers."},
    {12034, 2503, "Race with 9 to 12 players on 12 screens. Players 5-12 use extra controllers."},
    {12045, 2503, "Press the A Button on the fifth player's controller."},
    {12046, 2503, "Press the A Button on the sixth player's controller."},
    {12047, 2503, "Press the A Button on the seventh player's controller."},
    {12048, 2503, "Press the A Button on the eighth player's controller."},
    {12049, 2503, "Press the A Button on the ninth player's controller."},
    {12050, 2503, "Press the A Button on the tenth player's controller."},
    {12051, 2503, "Press the A Button on the eleventh player's controller."},
    {12052, 2503, "Press the A Button on the twelfth player's controller."},
    {12060, 2503, "Modern"},
    {12061, 2503, "Classic"},
};

// With MKW_MENU_LAYOUT_DATA on and the texts in the archives: the message id for this text (0: make it in code).
uint32_t MenuBmgTextId(const char* text);
// The same for the main menu's count buttons and their instruction lines (count 5-12, 13 = "5-8", 14 = "9-12").
uint32_t MenuBmgButtonId(uint32_t count);
uint32_t MenuBmgInstructionId(uint32_t count);
