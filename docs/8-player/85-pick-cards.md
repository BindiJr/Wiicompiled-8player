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
   - Character standing: 120 x 153 (`kCardCharacterW/H`), one scale for every character (step 4 below).
   - Vehicle-page kart with its driver: 120 x 92 (`kCardKartW/H`). The drift and course pages draw the same kart
     at 77/83 of that size, so they use the vehicle scale x 83/77. A player's kart therefore keeps its size and
     place from the vehicle page through to course select.

   Nothing is sized from the screen size or the player count directly; only the cell is.

   After the fit, the picture box is narrowed to the fitted figure (`EightViewCardFitFigure`). The width it doesn't
   need goes to the text area, so names come out bigger. The vehicle, drift and course pages all do this the same
   way, so they stay alike.
4. **Text.** One size on the three pages: see "One text size" below. The drift buttons are Modern | Classic
   side by side (`MKW_DRIFT_SIDE_BY_SIDE=stacked` puts them one over the other, fitted to its room on its own).

## Reaching in toward the middle

The vehicle, drift and course pages have no roster in the middle, so their text area can stretch inward
(`EightViewCardReachIn`). The picture box doesn't change, so karts keep their place and size.

- **Drift:** the buttons reach in to 20 units from the middle (`card_inner_drift`). At 12 players, 16:9, they are
  about twice the size they were.
- **Vehicle:** the name reaches in to 60 units from the middle (`card_inner_vehicle`). It was held at the roster's
  edge (138) for most of Dec 11, 2026 by this problem, now closed (see the end of this item): with the name nearer the middle, some players' name boxes are cut off.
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

  Second look (Dec 11, 2026, 45 minutes), what is now known:
  - **The cut line is the frame buffer's middle 256-pixel square** (+-128 units at 16:9, +-168 at 21:9). That is
    where the game draws each menu kart / driver picture before copying it into its 256 x 256 texture
    (`RendererMenu::DrawModels`, hooked in `menu_models.part.h`).
  - **It needs all 12 pictures in one frame.** With only pictures 1-6 or 1-8 drawn (the count at `mgr + 33`), every
    name shows, even with the names moved to 40 units from the middle. Players 6, 7, 10 and 12 lose theirs only
    when pictures 9-12 are drawn too.
  - Nobody had stepped to another vehicle in the test, so the name's slide between its two texts is not it.
  - A try at "at most 8 pictures a frame" (players 5-8 and 9-12 taking turns, texture array entries swapped for
    the frame) brought every name back, but players 5-8 then showed players 9-12's pictures on the turn frames:
    the game ties a picture to its index in the array inside `DrawModels`. Not kept.
  - Suspect, not checked: aurora's copied-texture cache has a 64 MB budget (`RenderTextureCacheLimits`,
    `lib/gfx/lru_cache.hpp`); twelve copies at a high internal resolution may pass it where eight fit.

  **Closed Dec 11, 2026 (branch `w/vehicle-names`): it no longer happens on main.** After the day's merges
  (12-screen battle, Boos, ink scale, aurora 76a4c2e) the same test, all 12 pictures drawn with the names moved in,
  shows every name whole at 16:9 and 21:9, in a run that cycled 9-12 pictures and in a clean run of 10 vehicle-page
  frames each. Which merge removed it was not found. `card_inner_vehicle` is now 60, so the name with its arrows has
  its 127 units beside the picture and the shared text size is full at 16:9. If names are ever cut again at 12
  players, set `card_inner_vehicle` back to 138 (layout tuning file) and start from the notes above.

## One text size (step 3)

`EightViewCardForPage` gives each page its whole card: the picture box, the label group's place (it begins right
beside the picture on every page) and the label scale.

- Target: 12 units of capital height, about 28 px at 1080p. The label scales that give it: name tag 1.00
  (`card_text_tag`), vehicle name 0.75 with arrows as tall as the label (`card_text_vehicle`), drift buttons 0.60
  (`card_text_drift`).
- One shared factor (at most 1) multiplies all three: the largest at which the name tag, the vehicle name with its
  arrows and the two drift buttons all fit their rooms. If one page can't fit, all three shrink together.
- On the character page the picture box gives way so the name tag keeps its width.
- The factor is 1 at 16:9 and 21:9 at 8-12 players since the vehicle name reaches inward again (Dec 11, 2026; it
  was about 0.73, 21 px at 1080p, while the clipped-names problem above held the name at the roster's edge).

## Figure sizes (step 4)

Measured, not guessed: a calibration run drew all 12 test figures at one small scale with their anchors at the
cards' middles, and a script read each one's real reach above, below and beside its anchor.

- **Characters: one scale for everyone** (the user's call, Dec 11, 2026): the scale at which the tallest fits its
  card. Tallest reach above the anchor: Waluigi, 75 units. Below: Bowser, 70.5. Widest: Bowser and Yoshi, about 55
  each side. The box is 120 x 153 with a little over for characters not in the test. Characters keep their sizes
  against each other, so the small ones are small.
- **Karts:** 116 x 87 measured, hanging below the anchor; the box is 120 x 92.
- A first try sized each character from its model's bounding box. It was dropped: the menu draws big characters
  bigger per model unit, the anchor is not at a fixed share of the height, and it still overlapped.

**The overlap check:** `python Launcher/Check-PickCards.py <capture.bmp> <players> [chars|karts]` fails when any
figure's pixels cross the gap between two cards. The menu test cases (M8, MBCHARS, SOLO12, TEAM12) only check that
the menus work, not how they look, so this is the check for the layout. Run it on captures of every player count
and aspect before a sheet goes to the user.

The character page's figures come out smaller than the karts on the later pages, because standing characters are
tall. The user is fine with that.

Tuning keys (layout tuning file): `card_band_top`, `card_band_bottom`, `card_gutter`, `card_pad`, `card_edge`,
`card_inner`, `card_inner_drift`, `card_inner_vehicle`, `card_picture`, `card_text_min`, `card_text_tag`,
`card_text_vehicle`, `card_text_drift`, `roster_scale`.
