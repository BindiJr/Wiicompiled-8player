// 8-player menu layout (eight_view_layout.cpp): players 1-N's rows on a menu page.
#pragma once

#include <cstdint>

struct EightViewLayoutTuning {
    float bandTop = 168.0f;     // under the page title
    float bandBottom = -132.0f; // clear of the bottom bar (playtested)
    float modelScale = 1.0f;    // models a little bigger than their row (they may overlap names)
    float nameScale = 0.82f;
    float modelGap = 72.0f;     // 4 players: picture middles 65 (top row) / 80 (bottom) above the names
    float nameHalf = 12.0f;     // half a name bar's height at the game's size
    // The drift select: two columns as on the character select (left 1, 3, 5, 7; right 2, 4, 6, 8) in
    // the same band. The vehicle select: the middle, two rows (the game's), ceil(N/2) columns.
    float kartColumnStep = 215.0f; // drift: the columns' middles, left and right of the screen's middle
    float kartScale = 0.8f;        // at most this against the game's 4-player size (rows/columns may need less)
    float kartRowLift = 0.0f;      // drift/vehicle: the boxes' middles above their row's middle
    float kartGridWidth = 800.0f;  // vehicle: the width the columns share
};

struct EightViewRow {
    float x = 0;      // the column's middle (from the game's own 4-player column)
    float nameY = 0;  // the name bar's middle
    float modelY = 0; // the model picture's middle
    float shrink = 1; // the row's size against a 4-player row
    float modelScale = 1; // the model picture's scale against the game's own
};

const EightViewLayoutTuning& EightViewLayoutTuningNow();
bool EightViewColumnRow(uint32_t players, uint32_t p, float leftX, float rightX, EightViewRow& out);
