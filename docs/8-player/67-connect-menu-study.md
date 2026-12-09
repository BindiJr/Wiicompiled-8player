# 67 — Controller-connect screen: matching the base game's look (study and change, Dec 9, 2026)

**Decision (user, Dec 9): layout B, base-game columns, for 8 players. Built on `w/connect-columns`: see
"Result" below.** Question (user, via the conductor): the base game's
controller-connect boxes touch each other as one block; ours don't. How does the base game build the
screen, why does ours differ, and how could 8 and 12 boxes look like the base game?

## Captures

Headless, the current MergePlay build in a private copy, `MKW_BOOT_SECTION=54`, scripted pads
(`MKW_TEST_PADS`), frames saved with `MKW_CAPTURE_FRAMES`. Window 2432 × 1182. Images are scaled to 1/3.

| | Join page | Confirm page |
|---|---|---|
| Base game, 4 players (`MKW_TEST_MENU_PLAYERS=4`) | ![base join](images/67-base4-join.png) | ![base confirm](images/67-base4-confirm.png) |
| Ours, 8 players, 4 joined | ![ours join](images/67-ours8-join.png) | ![ours confirm](images/67-ours8-confirm.png) |

## How the base game builds it

- Page `Pages::RegisterPad` / `RegisteredPads` (USA `0x805DE708` OnInit), one `PadControl` per player, loaded
  from `MenuMulti.szs` → `pad_recognize/ctrl/EntryPlayerPad.brctr`, layout
  `pad_recognize/blyt/common_w055_message_connect.brlyt` (layout 608 × 456).
- The box (panes of that layout): `waku` frame 180 × 180 (texture `tt_gccon_waku`, IA8 256²: the frame's
  opaque part covers 229 of 256 pixels, so the **visible frame is ~161 units wide**), `borderline` 156 × 156
  (the striped fill), the controller picture and `text_set_p` (the player lamps / our 4 × 2 grid).
  ![frame texture](images/67-frame-texture.png)
- Box positions are the brctr's variants, all at scale 1:

  | Variant | x | y |
  |---|---|---|
  | `Pad1P_Div2` / `Pad2P_Div2` | -110 | 88 / -73 |
  | `Pad1P_Div4` … `Pad4P_Div4` | -200 / -40 | 88 / -73 |

  So the centres are **160 apart side to side and 161 apart top to bottom**: exactly one frame. The
  design is a block of touching frames.

## Why it doesn't look like one block (base game too) and why ours differs

Measured on the captures (frame edges, full resolution):

| | Box (px) | Step side to side | Gap side to side | Step top to bottom | Gap top to bottom |
|---|---|---|---|---|---|
| Base, 4 players | 430 × 401 | 608 px (160 units) | **178 px** | 417 px (161 units) | **16 px**: the dark rims meet, reads as touching |
| Ours, 8 players | 292 × 273 | 335 px (88 units) | **43 px** | 311 px (120 units) | **38 px** |

1. **Widescreen.** The game draws every pane about 0.73 × as wide in widescreen mode (measured: a box is
   113 layout units wide and 155 high at scale 1), but box *positions* stay in 4:3 layout units. Top to
   bottom nothing changes, so the base game's boxes still touch vertically. Side to side the frames shrink
   while the centres stay 160 apart, so the two columns drift apart. On a 4:3 TV the base 2 × 2 is one
   block; in widescreen (what this port always uses) it's two touching columns with a wide gap. That's the
   look to match.
2. **Ours was placed by eye.** `ConnectGridLook()` in `eight_view_menu.cpp` (`PlaceGrid`) uses
   step 88 × 120 units at scale 0.68 for both the join and the confirm page. At scale 0.68 a frame is
   ~80 × 109.5 units, so both steps are a little too big: gaps of 8 and 10.5 units in both directions,
   where the base game has none top to bottom.

Rules that make boxes touch like the base game, at box scale `s`, in layout units:
**step top to bottom = 161 s**, **step side to side = 117.7 s** (161 × the measured 0.731 widescreen width).

## Layouts

### 8 players

**A. One block (4 × 2, all touching).** Scale 0.72, steps 84.7 × 115.9, centred where the grid is now
(x -112, y 0). Boxes are 6 % bigger than now and still clear the Wii Remote panel and the OK / Revise buttons.
![8 block](images/67-mock8-block.png)

**B. Base-game columns (4 × 2, touching top to bottom only).** Scale 0.68 as now, side step 88 as now,
top-to-bottom step 109.5. The smallest change; reads like four copies of the base game's columns.
![8 columns](images/67-mock8-columns.png)

The study recommended A; the user chose **B** (closest to the base game as it looks in widescreen).

### 12 players

**4 × 3 block, all touching.** Scale 0.62, steps 73.0 × 99.8, centred at (x -112, y 0). Top and bottom edges
stay inside the header and footer bars (top frame edge ~148 units up, footer starts ~155 down).
![12 block](images/67-mock12-block.png)

(Mockup: row 3 reuses players 5-8's boxes; players 9-12 need colours of their own.)
A 6 × 2 block also fits, but only at scale 0.50: boxes 20 % smaller than 4 × 3, so 4 × 3 is better.

## Work estimate

| Change | Files | Effort |
|---|---|---|
| 8 players, layout A or B | `eight_view_menu.cpp` `ConnectGridLook()`: 3 numbers (scale, step x, step y), plus the comment there that said the Wii Remote panel is hidden in this mode (both captures show it) | ~1 hour with a capture check (join + confirm page, 8 players; and 4 players still the game's own). B: done, below |
| 12 players, 4 × 3 | `PlaceGrid` (3 rows), `eight_view_counts.h` (box count; owned by the 12-player worker, w/twelve-m1), `menu_box_colours.part.h` (colours for 9-12), `menu_connect.part.h`: the 4 × 2 player grid icon is a glyph of the indicator font with 4 bars for 8 players (`static_assert(kExtraLocals <= 4)` there); 12 needs a new 4 × 3 icon or a drawn one | 2-3 days, mostly the icon and colours; after w/twelve-m1 |

## Result: layout B in the game (`w/connect-columns`)

One number: `ConnectGridLook().rowY` 60 → 54.75 (row step 120 → 109.5 = 161 × 0.68); scale 0.68 and side step 88
unchanged. Players 2-4 games don't use this grid (the game's own layout, unchanged).

| | Join page | Confirm page |
|---|---|---|
| Base game, 4 players | ![base join](images/67-base4-join.png) | ![base confirm](images/67-base4-confirm.png) |
| Before (d45d9880), 8 players | ![before join](images/67-ours8-join.png) | ![before confirm](images/67-ours8-confirm.png) |
| After, 8 players | ![after join](images/67-cols8-join.png) | ![after confirm](images/67-cols8-confirm.png) |

Measured (full-resolution captures, 2432 × 1182): the gap between the rows went from 38 px to **11 px**: the
frames' dark rims meet, as the base game's 16 px seam at full size (16 × 0.68 = 11). Column gaps unchanged (43 px).

Checks (builds of d45d9880 and of the change from the same private workspace, no LTO): Visual-Check 7/7
identical (race unaffected: a menu-only change), Pre-Playtest-Check M8 and B8 PASS.

How the mockups were made (no code change): box crops from the 8-player capture, scaled, pasted on the same
background with the steps above (scratchpad scripts, not kept). Numbers in this note are layout units unless
marked px.
