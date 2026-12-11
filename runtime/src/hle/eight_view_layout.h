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
    float cardGutter = 6.0f;        // the fixed gap between two cards (and half of it at the band's ends)
    float cardPad = 2.0f;           // a picture box's padding: the figure fits the box less this all round
    float cardTextMin = 92.0f;      // the text / button area's least width (names stay readable; the picture gives way)
    // One text size on the character, vehicle and drift selects (doc 85): each page's label scale that gives the
    // same capital height on screen (12 units = about 28 px at 1080p), times one shared factor (EightViewCardForPage).
    float cardTextTag = 1.0f;       // the character select's name tag (its text is 12 units tall at the game's size)
    float cardTextVehicle = 0.75f;  // the vehicle select's name label (16 units)
    float cardTextDrift = 0.6f;     // the drift select's buttons (20 units)
    float cardEdge = 7.0f;          // the outer end from the window's edge
    float cardInner = 138.0f;       // the inner end from the middle: the character roster (at roster_scale) + a gap
    float cardInnerDrift = 20.0f;   // the drift select's buttons reach in to here (no roster there)
    float cardInnerVehicle = 138.0f; // the vehicle select's name reaches in to here. Nearer the middle some players'
                                     // names are cut off by a clip rectangle (about 120-145 from the middle at 12
                                     // players; cause not found, doc 85), so it stays at the roster's edge for now.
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
    float innerW = 0, innerH = 0;     // the picture box less its padding: what a figure is fitted into
    float textX = 0, textW = 0;       // the name / button area's middle and width
    // Filled by EightViewCardForPage: textX / textW above are then the page's label group (its natural width at
    // textScale, beginning right beside the picture); areaX / areaW the whole room it was fitted into.
    float figureScale = 0;            // the page's figure fitted to the picture box (the kart; the biggest characters)
    float textScale = 0;              // the page's label scale: its card_text_* times the shared factor
    float textShared = 1;             // the shared factor (1 when every page's labels fit)
    float areaX = 0, areaW = 0;
};
// halfWidth: the menu layer's half width (the window's edge; 304 at 16:9).
bool EightViewCardFor(uint32_t players, uint32_t p, float halfWidth, EightViewCard& out);
// The text area stretched in toward the middle, to `inner` from it (pages without the roster in the middle). The
// picture box stays: a player's kart keeps its place and size on every page.
void EightViewCardReachIn(EightViewCard& c, float inner);
// The whole card for one page: the cell, the picture box fitted to that page's figure (the picture gives way to the
// name tag on the character select; the kart pages share one box, so a kart never moves), the label group's place
// right beside the picture, and the label scale. The scale is the page's own (card_text_*) times ONE factor shared
// by the three pages: the largest (at most 1) at which the name tag, the vehicle name with its arrows and the two
// drift buttons all fit their rooms. If one page can't fit, all three shrink together.
enum class EightViewCardPage { Characters, Vehicles, Drift, Courses };
bool EightViewCardForPage(uint32_t players, uint32_t p, float halfWidth, EightViewCardPage page, EightViewCard& out);
// The labels' sizes at the game's scale, layout units: the name tag; the vehicle name with an arrow each side
// (arrows as tall as the name: 32 x 73 at their own size, so 15.8 wide each) and 2-unit gaps; a drift button.
constexpr float kCardTagW = 107.0f, kCardTagH = 20.0f;
constexpr float kCardVehicleNameW = 132.0f, kCardVehicleNameH = 36.0f, kCardArrowW = 32.0f, kCardArrowH = 73.0f;
constexpr float kCardVehicleGap = 2.0f, kCardDriftButtonW = 152.0f, kCardDriftButtonH = 72.0f, kCardDriftGap = 4.0f;
bool EightViewCardsOn(); // MKW_PICK_CARDS=0 puts the older per-page layouts back
// Fit to the cell (docs/8-player/85-pick-cards.md): the scale that fits a figure of the given MEASURED size (its
// largest on-screen bounds at scale 1, over all characters / vehicles and their idle moves) into the card's
// picture box, the same factor both ways: min(innerW / w, innerH / h).
float EightViewFitScale(const EightViewCard& c, float w, float h);
// Fits the figure (as EightViewFitScale) and narrows the picture box to it, giving the width it doesn't need to the
// text area (bigger names). Returns the scale. Pages that show the same figure call it alike, so they stay alike.
float EightViewCardFitFigure(EightViewCard& c, float w, float h);
// The figures' measured bounds at scale 1, layout units. Measured Dec 11, 2026 from a calibration run that drew all
// 12 test figures at one small scale with their anchors (model_null) at the cards' middles (doc 85):
// - Characters standing: the tallest reach above the anchor is Waluigi's (75), below it Bowser's (70.5); the widest
//   reach is Bowser's / Yoshi's (53.5 outward, 58 inward). With a few units over for the characters not in the
//   test: 120 x 153. The anchor goes kCardCharacterLift below the card's middle so that span is centred.
// - The vehicle select's kart with its driver: about 116 x 87, hanging below its anchor (from the anchor down to
//   85-87 under it). With a little over: 120 x 92, its middle kCardKartDown under the anchor. The drift / course
//   selects show the same kart drawn 77/83 as big.
constexpr float kCardCharacterW = 120.0f, kCardCharacterH = 153.0f, kCardCharacterLift = -2.25f;
constexpr float kCardKartW = 120.0f, kCardKartH = 92.0f, kCardKartDown = 43.5f;
// The whole card for one page: the cell, the picture box fitted to that page's figure (the picture gives way to the
// name tag on the character select; the kart pages share one box, so a kart never moves), the label group's place
// right beside the picture, and the label scale. The scale is the page's own (card_text_*) times ONE factor shared
// by the three pages: the largest (at most 1) at which the name tag, the vehicle name with its arrows and the two
// drift buttons all fit their rooms. If one page can't fit, all three shrink together.
enum class EightViewCardPage { Characters, Vehicles, Drift, Courses };
bool EightViewCardForPage(uint32_t players, uint32_t p, float halfWidth, EightViewCardPage page, EightViewCard& out);
// The labels' sizes at the game's scale, layout units: the name tag; the vehicle name with an arrow each side
// (arrows as tall as the name: 32 x 73 at their own size, so 15.8 wide each) and 2-unit gaps; a drift button.
constexpr float kCardTagW = 107.0f, kCardTagH = 20.0f;
constexpr float kCardVehicleNameW = 132.0f, kCardVehicleNameH = 36.0f, kCardArrowW = 32.0f, kCardArrowH = 73.0f;
constexpr float kCardVehicleGap = 2.0f, kCardDriftButtonW = 152.0f, kCardDriftButtonH = 72.0f, kCardDriftGap = 4.0f;
bool EightViewCardsOn(); // MKW_PICK_CARDS=0 puts the older per-page layouts back
// Fit to the cell (docs/8-player/85-pick-cards.md): the scale that fits a figure of the given MEASURED size (its
// largest on-screen bounds at scale 1, over all characters / vehicles and their idle moves) into the card's
// picture box, the same factor both ways: min(innerW / w, innerH / h).
float EightViewFitScale(const EightViewCard& c, float w, float h);
// Fits the figure (as EightViewFitScale) and narrows the picture box to it, giving the width it doesn't need to the
// text area (bigger names). Returns the scale. Pages that show the same figure call it alike, so they stay alike.
float EightViewCardFitFigure(EightViewCard& c, float w, float h);
// The figures' measured bounds at scale 1, layout units (captures of all 12 at 12 players, 16:9 and 21:9, Dec 11,
// 2026; Bowser / Donkey Kong are the widest and tallest). Characters stand with model_null at their middle;
// the vehicle select's kart (with its driver) is the kart-page picture; the drift / course select show the same
// kart drawn 77/83 as big.
constexpr float kCardCharacterW = 95.0f, kCardCharacterH = 125.0f; // the big ones: the picture box is sized for these
// Each character is then fitted by its own height (menu_character_select.part.h CharacterCardScale).
constexpr float kCardKartW = 115.0f, kCardKartH = 90.0f;

struct EightViewRow {
    float x = 0;      // the column's middle (from the game's own 4-player column)
    float nameY = 0;  // the name bar's middle
    float modelY = 0; // the model picture's middle
    float shrink = 1; // the row's size against a 4-player row
    float modelScale = 1; // the model picture's scale against the game's own
};

const EightViewLayoutTuning& EightViewLayoutTuningNow();
bool EightViewColumnRow(uint32_t players, uint32_t p, float leftX, float rightX, EightViewRow& out);
