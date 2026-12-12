#pragma once

// Menu layout data (docs/8-player/92-two-screen-menus.md section 7): our own control files (.brctr) inside the
// game's menu archives, built by tools/ui-assets/build_ui_assets.py from the user's disc and loaded through
// MKW_MODS_DIR. MKW_MENU_LAYOUT_DATA=1 (off by default) lets the menus load them by name, as the game loads its own.

// True when MKW_MENU_LAYOUT_DATA is on and the archive the game reads for `archive` (a disc path such as
// "/Scene/UI/MenuMulti.szs", after mod overlays) holds `entry` (such as "button/ctrl/TeamSelect_12.brctr").
// Read once per entry and cached; logs the answer the first time. False with the switch off, without reading.
bool MenuLayoutDataHas(const char* archive, const char* entry);
