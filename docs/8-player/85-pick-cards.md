# 81. Pick pages: how the cards and figures are sized

The character, vehicle, drift and course select pages share one card per player (`EightViewCardFor`,
`runtime/src/hle/eight_view_layout.cpp`). `MKW_PICK_CARDS=0` brings back the older per-page layouts.

## Before (Dec 11, 2026, first build): why it overlapped at 12

- Card height was a fraction of the row pitch (`0.86 * pitch`). The gap between cards therefore shrank as the
  player count grew: about 7 units at 12 players.
- Figures were scaled from a **nominal** size: Mario standing (31 x 87), and an 83-unit-wide standard kart. They
  were also scaled to fill about 95-100% of the card.
- The real figures are bigger. In the captures, Bowser and Donkey Kong stand about 120 units tall and 90 wide, and
  their karts with the driver are about 115 x 90. They spilled about 30-40% past the card, through the small gap,
  and into the next player's card.

## Now: fit to the cell

1. **Cell.** The grid has 2 columns and ceil(N/2) rows inside the band between the title bar and the bottom bar.
   Each cell is the row pitch minus a **fixed gutter** of 6 units (`card_gutter`), so cards never touch. The outer
   end keeps a 7-unit **safe-area margin** from the window edge (`card_edge`). The inner end stops at the
   character roster.
2. **Picture box.** It takes the outer 40% of the card (`card_picture`), but always leaves the text area at least
   92 units wide (`card_text_min`). The **inner box** is the picture box minus 2 units of padding on every side
   (`card_pad`).
3. **Figure scale.** `scale = min(innerW / figW, innerH / figH)` (`EightViewFitScale`), where figW and figH are
   the **measured** largest bounds at scale 1, over all characters and vehicles and their idle moves:
   - Character standing: the picture box is sized for the big ones, 95 x 125 (`kCardCharacterW/H`). Each
     character is then fitted by its own size class, so small characters aren't dots next to Bowser: small
     50 x 85 (babies, Toad, Toadette, Koopa Troopa, Dry Bones), medium 65 x 115 (Mario to Peach), big 95 x 125.
     The shown character comes from the game's model control (+380) for players 1-4.
   - Vehicle-page kart with its driver: 115 x 90 (`kCardKartW/H`). The drift and course pages draw the same kart
     at 77/83 of that size, so they use the vehicle scale x 83/77. A player's kart therefore keeps its size and
     place from the vehicle page through to course select.

   Nothing is sized from the screen size or the player count directly; only the cell is.

   After the fit, the picture box is narrowed to the fitted figure (`EightViewCardFitFigure`). The width it doesn't
   need goes to the text area, so names come out bigger. The vehicle, drift and course pages all do this the same
   way, so they stay alike.
4. **Text.** Each label is fitted to its slot: `min(1, slotW / labelW, slotH / labelH)`.
   - The character name tag is 107 x 20.
   - The vehicle name is 132 x 36, with the game's arrows on each side. The name and the arrows are all as tall as
     the box (fitted to the card's inner height or the area's width, whichever is tighter), so they read on a TV.
   - The drift buttons are two 152 x 72 buttons, Modern | Classic side by side (`MKW_DRIFT_SIDE_BY_SIDE=stacked`
     puts them one over the other).

   The first card build stacked the drift buttons because the text area is narrow, about 95 units at 16:9. Side by
   side, the two buttons (about 310 units) come out at about 0.3 scale, against about 0.5 stacked at 8 players. At
   12 players the two are about the same. The user prefers side by side.

   A label scales down rather than overflowing. The text area's minimum width keeps names readable.

## Reaching in toward the middle

The vehicle, drift and course pages have no roster in the middle, so their text area can stretch inward
(`EightViewCardReachIn`). The picture box doesn't change, so karts keep their place and size.

- **Drift:** the buttons reach in to 20 units from the middle (`card_inner_drift`). At 12 players, 16:9, they are
  about twice the size they were.
- **Vehicle:** the name stays at the roster's edge (`card_inner_vehicle` = 138). **Open problem, parked Dec 11,
  2026 (not verified, please playtest):** with the name nearer the middle, some players' name boxes are cut off.
  What the test runs showed (NOCPU12, 12 players):
  - It hits the same four players every run: 6, 7, 10 and 12. Players 1-5, 8, 9 and 11 are fine.
  - The outer arrow stays. The name frame, its text and the inner arrow are cut by a vertical line, from the
    middle side. How much is cut grows as the box moves in and gets bigger: nothing at 138 (scale 0.57), about a
    third of the name at 90 (scale 0.84), all of it at 60 and at 20 (scale 1.03 and 1.19).
  - For cut and uncut players these are all the same: the box's, up-down control's and parts' places and scales
    (local, screen, final), the root panes' flags and sizes, the picked state, the anim group, and the draw-order
    value (+124: models -10, boxes 0, up-down 10).
  - It is not tied to who has picked, and the flag behind shows through where the name should be.
  - It already shows a little in the current build at 12 players, 21:9 (name scale 1.13 at the roster's edge):
    players 6, 10 and 12 lose the inner edge of the frame and the inner arrow, player 7 its inner arrow.
  - Not checked: whether those four are the players whose test input stepped to another vehicle (the name control
    slides between two texts on a change), and whether players 1-4 show it after stepping.

  Once that is fixed, set `card_inner_vehicle` lower and the names can grow.

The character page's figures come out smaller than the karts on the later pages, because standing characters are
tall. The user is fine with that.

Tuning keys (layout tuning file): `card_band_top`, `card_band_bottom`, `card_gutter`, `card_pad`, `card_edge`,
`card_inner`, `card_inner_drift`, `card_inner_vehicle`, `card_picture`, `card_text_min`, `roster_scale`.
