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
    // The pick pages' cards (EightViewCardFor): one rule for the character, vehicle, drift and course selects.
    float cardBandTop = 168.0f;     // the rows' band: under the title bar ...
    float cardBandBottom = -150.0f; // ... and over the bottom bar
    float cardHeight = 0.86f;       // a card against its row's pitch
    float cardEdge = 7.0f;          // the outer end from the window's edge
    float cardInner = 138.0f;       // the inner end from the middle: the character roster (at roster_scale) + a gap
    float cardPicture = 0.4f;       // the picture box's share of the card (outer end); the rest is text / buttons
    float rosterScale = 0.75f;      // the character select's roster against the game's (room for the cards)
};

// One card per player on the pick pages (character, vehicle, drift and course selects; user's design, Dec 11, 2026):
// the same rows, card, picture box and text place on every page, so nothing moves or resizes between them. Rows:
// ceil(N/2) a side in the band (left 1, 3, 5, ...; right 2, 4, 6, ...). A card runs from the window's edge in to
// the character roster; its outer part holds the picture (character, kart), the inner part the name or buttons.
// Layout units (x across, y up, 0 in the middle).
struct EightViewCard {
    bool left = true;
    float cy = 0, h = 0;              // the card's middle and height
    float pictureX = 0, pictureW = 0; // the picture box's middle and width
    float textX = 0, textW = 0;       // the name / button area's middle and width
};
// halfWidth: the menu layer's half width (the window's edge; 304 at 16:9).
bool EightViewCardFor(uint32_t players, uint32_t p, float halfWidth, EightViewCard& out);
bool EightViewCardsOn(); // MKW_PICK_CARDS=0 puts the older per-page layouts back

struct EightViewRow {
    float x = 0;      // the column's middle (from the game's own 4-player column)
    float nameY = 0;  // the name bar's middle
    float modelY = 0; // the model picture's middle
    float shrink = 1; // the row's size against a 4-player row
    float modelScale = 1; // the model picture's scale against the game's own
};

const EightViewLayoutTuning& EightViewLayoutTuningNow();
bool EightViewColumnRow(uint32_t players, uint32_t p, float leftX, float rightX, EightViewRow& out);
