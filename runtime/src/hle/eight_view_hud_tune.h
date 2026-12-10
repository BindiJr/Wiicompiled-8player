// Live tuning of the 6-12 screen race HUD (doc 40 T7): the HUD solver's margin, gap and lap size
// (eight_view/hud_layout.part.h) and each grid's element size (eight_view/screens.part.h), changed from
// F10 > 8 players > HUD tuning while a race runs. Debug only: the values start at the built-in ones and are
// not saved; "Copy values" puts them on the clipboard for the code.
#pragma once

#include <cstdint>

struct EightViewHudTuning {
    float marginShare;  // margin from every cell edge, as a share of the cell height ...
    float marginMin;    // ... but at least this many layout units
    float gapShare;     // gap between two elements, as a share of the cell height
    float lapRel;       // the compact grids' lap size relative to the place
    static constexpr uint32_t kGrids = 5;
    uint32_t gridScreens[kGrids]; // the grid each element belongs to (6, 8, 12, 9, 10 screens)
    float element[kGrids];        // its element size (share of the 4-player size)
};

// The live values (eight_view_mode.cpp); never null.
EightViewHudTuning* EightViewHudTune();
// Back to the built-in values.
void EightViewHudTuneReset();
