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
| Base game, 4 players (`MKW_TEST_MENU_PLAYERS=4`) | *(picture removed from the repo: base join, `67-base4-join.png`)* | *(picture removed from the repo: base confirm, `67-base4-confirm.png`)* |
| Ours, 8 players, 4 joined | *(picture removed from the repo: ours join, `67-ours8-join.png`)* | *(picture removed from the repo: ours confirm, `67-ours8-confirm.png`)* |

## How the base game builds it

- Page `Pages::RegisterPad` / `RegisteredPads` (USA `0x805DE708` OnInit), one `PadControl` per player, loaded
  from `MenuMulti.szs` → `pad_recognize/ctrl/EntryPlayerPad.brctr`, layout
  `pad_recognize/blyt/common_w055_message_connect.brlyt` (layout 608 × 456).
- The box (panes of that layout): `waku` frame 180 × 180 (texture `tt_gccon_waku`, IA8 256²: the frame's
  opaque part covers 229 of 256 pixels, so the **visible frame is ~161 units wide**), `borderline` 156 × 156
  (the striped fill), the controller picture and `text_set_p` (the player lamps / our 4 × 2 grid).
  *(picture removed from the repo: frame texture, `67-frame-texture.png`)*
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
*(picture removed from the repo: 8 block, `67-mock8-block.png`)*

**B. Base-game columns (4 × 2, touching top to bottom only).** Scale 0.68 as now, side step 88 as now,
top-to-bottom step 109.5. The smallest change; reads like four copies of the base game's columns.
*(picture removed from the repo: 8 columns, `67-mock8-columns.png`)*

The study recommended A; the user chose **B** (closest to the base game as it looks in widescreen).

### 12 players

**4 × 3 block, all touching.** Scale 0.62, steps 73.0 × 99.8, centred at (x -112, y 0). Top and bottom edges
stay inside the header and footer bars (top frame edge ~148 units up, footer starts ~155 down).
*(picture removed from the repo: 12 block, `67-mock12-block.png`)*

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
| Base game, 4 players | *(picture removed from the repo: base join, `67-base4-join.png`)* | *(picture removed from the repo: base confirm, `67-base4-confirm.png`)* |
| Before (d45d9880), 8 players | *(picture removed from the repo: before join, `67-ours8-join.png`)* | *(picture removed from the repo: before confirm, `67-ours8-confirm.png`)* |
| After, 8 players | *(picture removed from the repo: after join, `67-cols8-join.png`)* | *(picture removed from the repo: after confirm, `67-cols8-confirm.png`)* |

Measured (full-resolution captures, 2432 × 1182): the gap between the rows went from 38 px to **11 px**: the
frames' dark rims meet, as the base game's 16 px seam at full size (16 × 0.68 = 11). Column gaps unchanged (43 px).

Checks (builds of d45d9880 and of the change from the same private workspace, no LTO): Visual-Check 7/7
identical (race unaffected: a menu-only change), Pre-Playtest-Check M8 and B8 PASS.

How the mockups were made (no code change): box crops from the 8-player capture, scaled, pasted on the same
background with the steps above (scratchpad scripts, not kept). Numbers in this note are layout units unless
marked px.

## 12 players: menus and colours (`w/twelve-menus`, Dec 9, 2026)

**Main menu.** The Multiplayer box holds five buttons: 2, 3, 4, "5-8" and "9-12 Players" (each at 3/5 of the
game's size, side by side where its three were). 9-12 works like 5-8: it turns the first four buttons into 9, 10,
11, 12 Players, and the fifth becomes "5-8 Players" (in 5-8 mode the fifth is "9-12"), so you can switch range;
B goes back. Instruction line: "Race with 9 to 12 players on 12 screens. Players 5-12 use extra controllers."
(`main_menu.part.h`.) **Not captured:** the headless checks can't get past the title screen (neither test pads
nor the port-1 script were taken there, in a window or headless), so the box was only checked through its log
line ("added the 5-8 and 9-12 player buttons"). It needs a look in the playtest build.

**What a 9-12 pick does.** The menus run as an 8-player game (players 5-8 join and pick on pads 5-8, as now);
the count (9-12) is kept apart (`EightViewMenuTwelvePlayers`) and turns on the 12-screen race
(`TwelveViewSwitch`, as `MKW_TWELVE_VIEW=1`). `MKW_TEST_MENU_PLAYERS=9..12` is the same as a test pick.
**What the race side still lacks:** pads 9-12. Players 9-N's connect boxes are shown but can't be joined, the
connect page moves on once players 1-8 are in, and screens 9-12 follow the CPUs (racers 9-12), as in M12. A 9-
or 10-player pick still races on the 4x3 grid (no 3x3 grid yet).
Checked: menu route with solo testing and `MKW_TEST_MENU_PLAYERS=12`: "connect screen with 12 boxes", players 5-8
join, "race screens 4 -> 12", cameras 9-12 built, no fault.

**Connect page, 4 × 3.** Base-style columns at scale 0.62: rows 161 × 0.62 = 99.8 apart (touching top to
bottom), column step 88 × 0.62 / 0.68 = 80.2 (`ConnectGridLook(true)`). Players 9-12's boxes are recoloured like
5-8's; player 12's black box gets a light rim (black alone vanished on the screen's black). The players' grid
icon is 4 × 3 in a 9-12 game (three rows squeezed into the font glyph's 50 rows).

*(picture removed from the repo: 12 join, `67-twelve-join.png`)*
*(picture removed from the repo: 12 confirm, `67-twelve-confirm.png`)*
*(picture removed from the repo: 4x3 icon, `67-twelve-icon.png`)*

**Colours** (user-approved; doc [11](11-player-colours.md)): 5 purple, 6 orange (was brown), 7 teal, 8 pink (was
silver), 9 brown, 10 lime, 11 white, 12 black. In 8- and 12-player races players 1-4's results rows take their HUD
colours (P1 yellow, not the game's orange, which is now player 6's; P3 red, not pink-magenta); 2-4 player races
keep the game's rows. A side effect: rows 1-4 lose the game's two-hue gradient (orange to amber, blue to cyan) and
keep only its light-to-dark shading.

| | Before | After |
|---|---|---|
| Results, 8 players | *(picture removed from the repo: `67-results8-before.png`)* | *(picture removed from the repo: `67-results8-after.png`)* |
| HUD, 8 screens | *(picture removed from the repo: `67-hud8-before.png`)* | *(picture removed from the repo: `67-hud8-after.png`)* |

Character select (12-player pick, menus as 8): cursors of players 6 and 8 in orange and pink.
*(picture removed from the repo: characters, `67-characters8-colours.png`)*

**Checks** (build of `w/twelve-menus` vs `7e0ec3a9`): M8 PASS, B8 PASS, Test-SimDiff PASS (on = off over 2811
ticks); Visual-Check 4 players: 7 of 7 identical; 8 players: differences only on the minimap's player icons
(0.05-0.18 % of pixels; that race is team VS, whose HUD uses team colours).
