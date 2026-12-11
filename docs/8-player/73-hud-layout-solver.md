# 73 — One rule for the split-screen race HUD: measure, anchor, prioritise, solve per cell (design study, Dec 9, 2026)

**Status, checked Dec 10, 2026 (doc 79):** Partly built: steps 1-2 are done (section 10; `eight_view/hud_layout.part.h`). "Design only" below was true on Dec 9.

Question (user, via the conductor): every playtest note about the race HUD at 8 and 12 screens (place too far in,
lap too big, place and lap fighting over the corner, lap clipping the black border) moved one hand-tuned constant,
and the next capture showed a new collision. "There ought to be a more elegant way to make sure their placement
makes sense and is scaled correctly." This study designs that way. **Design only: no game code changed.** The
files it would change (`eight_view/hud.part.h`, `screens.part.h`) belong to the 12-player worker (`w/twelve-m2`)
this round, so the implementation is a separate task after that branch merges.

Read with [71](71-hud-scaling-study.md) (the per-grid sizes B, the compact HUD C, the HUD-size setting A) and
[66](66-twelve-player-plan.md) sections 8-9 (the grid table, the cell interface). Marks as in those notes:
**[V]** checked (read the code or file, measured), **[E]** arithmetic, **[I]** judgement, **[U]** not verified.

Prototype on this branch: `docs/8-player/73-proto/` (Python, throwaway). `u8.py`, `brlyt.py`, `brctr.py`,
`mats.py` and `tpl_ink.py` read the game's own layout, variant and texture files; `solve.py` is the per-cell rule.
Every table below comes out of those scripts. To repeat: `python u8.py <GameAssets>/DATA/files/Scene/UI/Race.szs out`
(and `Race_U.szs`), then `brlyt.py` / `brctr.py` / `mats.py` on the files under `out/game_image`, `tpl_ink.py` for the
textures' ink (`HUD_EXTRACT` = the folder holding the extracted trees), `solve.py` for the tables (`game4p` and `overlay` for
the checks).

## Summary

- **Why the constants keep colliding [V]:** the code places each control by its root pane, a point that is not the
  middle or any edge of what is drawn, with offsets in 4-player quadrant units that are then multiplied by the cell
  scale and the element scale. Nobody knows each element's drawn box, so no line of code can say "these two touch".
  And the one place that measures (the compact lap) measures the wrong panes: the current-lap digit is the group
  pane `race_null` itself, outside the children it walks, and the `LAP` pane is 216 units wide with its ink only in
  its right 76 units. `kLapSlideShare` (0.6, then 0.7) has been absorbing both errors.
- **Measure:** an element's box is the union of its visible panes, every level, with each pane's own origin,
  translation and scale, shrunk by its texture's transparent border (a small table from the textures, section 2).
  Checked against the game: on the 4-player quadrant the solver places the measured `LAP 1/3` box on the game's
  own box to the unit (section 5).
- **Anchor and prioritise:** the item window in the cell's top outer corner; the lap in the bottom outer corner;
  the place beside it on the bottom line (8 and 12 screens) or on top of it (6 screens). Priority place > item >
  lap > name balloons. One margin from the cell edge, the same at the divider and at the screen edge: 6.6% of the
  cell height (the game's own 4-player margin), never under 6 units.
- **Solve per cell:** place by anchors at the grid's size, then fix what breaks in a fixed order: slide back inside
  the margin, try the grid's next arrangement, and only then shrink, lowest priority first, never below a
  readability floor. At 100% the 8- and 12-screen grids need **no shrinking at all**: the room was always there.
  The 6-screen grid's middle cells meet the minimap (today they overlap it); that is the one real decision left.
- **One table per grid** holds the arrangement, the sizes (doc 71's B) and the margins. The HUD-size setting (doc
  71's A) is one more factor on the sizes; the solver keeps every size collision-free, up to 140% at 8 and 12
  screens.
- **Code shape:** about **+190 / -125 lines** in `hud.part.h` and the grid table; **22 constants** go (every
  `kRank*`, `kLap*`, `kPlace*`, `kItemFrom*`, `kPoint*`, `kAddPoint*`, `kItemBelowTopCentre`, `kLapSlideShare`,
  `kLapCornerDown/Out`, `kLapDigitsGrow`, `kRankMarginTwelve*`) and so do `PlaceOuterEdge` and the compact-lap
  block. 1-4 players keep the game's own positions (parity); only the HUD-size factor touches them.

---

## 1. How the HUD is placed today, and why each fix moved the problem

`DrawSharedHud` (`hud.part.h` on `w/twelve-m2`, becb72ef) does, for every per-player control [V]:

1. `PlaceInCell`: move the root pane from its 4P quadrant into the cell, scale by `CellScale()` (2 / columns).
2. `PlaceOuterEdge`: for rank, lap, item, battle points, set the root pane's position to
   `cell edge ± k(FromLeft/Right/Bottom/Top) × CellScale()` and grow the scale to `ElementScale()` (the grid table).
3. Compact grids (8, 12): hide the `LAP` word (scale 0), slide the lap left by `kLapSlideShare × (gap between the
   word's left edge and the digits' left edge)`, nudge by `kLapCornerDown/Out`, scale by `kLapDigitsGrow`.

The trouble is structural [I]:

| Cause | Where it shows |
|---|---|
| The position set is the **root pane's**, a point the artist chose (the lap's root is 18 units right of its digit, 14 below; the place's 2 left, 8 below). Distance from the edge to the drawn edge = constant + an offset nobody wrote down. | "Place too far in" / "the th clipped on the right" → `kRankMarginTwelveRight` 0.9 vs left 0.6 |
| Three factors multiply each offset: the constant (quadrant units), `CellScale` (0.5 / 0.67), and the element growth (`ElementScale / CellScale`). A size change moves positions too. | Raising the element scale (doc 71 B) pushed the place and lap into each other the same day |
| Place and lap are placed **independently**; "beside" or "above" is encoded as two unrelated numbers (`kPlaceBesideLap` 105 → 118, `kPlaceFromBottomCompact` 50, `kLapCornerOut` 24 → 12). | "The two fought over the corner" |
| The one measurement (compact lap) walks only `race_null`'s **children**, but `race_null` is itself the current-lap digit picture, and the `LAP` pane's box is mostly empty texture (section 2). | "Full gap put it over the cell's edge" → share 0.6 → 0.7, then `kLapCornerDown` 14 → -10 ("touched the black border") |
| Nothing knows the minimap's or the battle timer's box. | 3x2 middle cell: `kItemBelowTopCentre` 100; 3x2 middle bottom: overlaps the map today (section 5) |

22 constants in all; 9 of them were added or changed on Dec 9 alone, most of them three times (`git log -p w/twelve-m2 -- hud.part.h`).

## 2. Measuring each control's real drawn box

### What the files say [V]

Decoded from `Race.szs` / `Race_U.szs` (`game_image/blyt`, `ctrl`, `timg`) with the prototype scripts. Layout units,
y up, each pane at its centre (origin 4, the only origin these panes use):

| Control | Panes (position, scale, size) | Texture ink (share of the texture left / right / top / bottom that is transparent) |
|---|---|---|
| Lap (`game_image_lap`) | **`race_null` = the current-lap digit picture**, 64 × 64 at (-18.1, 13.6); its children `slash` 40 × 40 at (+23.9, -12.4), `lap_riight` (the total) 64 × 64 × 0.5 at (+43.1, -14.0), `lap_text` 240 × 40 × 0.9 at (-135.9, -7.1) | digits `tt_d_number_3d_0x`: ~0.11 / 0.17 / 0.05 / 0.08 ("1": 0.47 left); slash 0.20 / 0.23 / 0.12 / 0.11; **`tt_lap_E` (the word): 0.63 / 0.02**: the word is drawn in the right 35% of its pane |
| Place (`game_image_position_multi`) | `race_null` (a null pane) at (2, 8); `position` 90 × 64; `position_sha` 90 × 64 at (-6, -7), alpha 150 (drawn, so it counts); `position_l_00` alpha 0 (skipped) | `tt_multi_position_no_st_64x64_01..12` (180 × 128): "1st"-"9th" ~0.15 / 0.18, **"10th"-"12th" 0.03 / 0.04** (they fill the texture) |
| Item window (`item_window`) | `race_null` 30 × 40 (null); `item_next_null` → `hilight_next` 50 × 50 (the glass box) and `item_next` 40 × 40 (the item); `item_curr_null` at (0, +100), same two pictures | glass box `tt_item_box_glass_type_02`: 0.08 / 0.08 / 0.07 / 0.10 |
| Minimap (`common_w040_map_set_position`) | `race_null` picture 220 × 220 (the course map); `coin` hidden | course-dependent [U] |
| Name balloon (`chara_name`) | `chara_name_null`; `chara_name` **text** box 113.5 × 31.7 at (66, 31.3); `chara` face 40 × 40; `handle_text` (Mii name) 46 × 56 × 1.2; `line` 196 × 26 | text: the drawn string, not the box (long names run past it: "Baby Mario") |

Variant scales (`*.brctr`, 16:9) [V]: place 1.6 / 1.2 / 0.9 (1P / 2P / 4P), lap 0.8 / 0.7 / 0.6, item 2.1 / 1.7 / 1.5,
battle points 2.0 / 1.6 / 1.3, map `map_4` 1.3.

**Ink boxes** relative to each control's root pane, at its own 4P scale (what `solve.py` starts from) [E]:

| Element | x | y | Size | Note |
|---|---|---|---|---|
| Place | -41.7 .. 39.1 | -26.7 .. 34.8 | 81 × 62 | worst case ("10th"-"12th"); the box is not centred on the root |
| Lap "1/3" | -25.9 .. 21.4 | -8.6 .. 25.4 | 47 × 34 | **the digit, at x -25.9, is the left edge** |
| Lap "LAP 1/3" | -75.7 .. 21.4 | -8.6 .. 25.4 | 97 × 34 | the pane box would say -157 .. 25 (182 wide) |
| Item window | -31.5 .. 31.5 | -30.0 .. 32.3 | 63 × 62 | the `next` box; see quirks |

### The rule at run time [I]

`MeasureControl(rootPane) -> Box` (in the root's own units), once per control when the HUD is built:

1. Walk **every descendant and the starting pane itself** (not just direct children; `race_null` can be a picture).
2. Skip panes that are hidden (`Flags & kFlagVisible == 0`) or fully transparent (alpha 0, e.g. `position_l_00`).
3. For each picture pane: its rect from size and origin, shrunk by its texture's ink inset (a small table keyed by
   texture name, filled from `tpl_ink.py`; unknown textures: no inset, i.e. the pane box), then transformed by the
   chain of translations and scales up to the root. Rotation: none of these panes rotate; assert it.
4. Text panes: width = the drawn string's width (sum of the font's advances × the text scale; the game has
   `nw4r::ut::TextWriter::CalcStringRect`), aligned as the pane's text alignment says, not the box.
5. Use the **layout's rest values** for panes the game animates, not this frame's: `race_null` slides 360 units
   for the intro and an empty item window (measuring mid-slide would move everything), and texture patterns swap
   "1st" for "11th" (take the widest pattern). Reading at build time, before any animation runs, gives the rest
   values for free.
6. Cache the box per control. Log it under `MKW_EIGHT_VIEW_HUDLOG` next to today's pane dump.

### Quirks to handle [V unless marked]

- **`race_null` is a picture in the lap layout and a null pane in the others.** Today's compact-lap code misses the
  digit because of this. A walk that includes the start pane has no special case.
- **The `LAP` pane is 216 units wide for 76 units of ink.** Any pane-box measurement is 2.4× too wide here.
- **Place textures change width by count**: the box must be the widest pattern (10th-12th), or the place will move
  when someone drops from 9th to 10th.
- **The item window has two boxes**, `next` at the root and `curr` 100 units above it; which one shows at rest,
  and how the roulette animates between them, is not checked [U]. Measure the `next` box (it sits on the root, as
  the 4P variant expects) and confirm with the live pane dump (step 1).
- **The shadow pane (alpha 150) is drawn** and offsets the place 6 units left and 7 down.
- **I could not reproduce today's lap position offline** [U]: from the layout values, `kLapSlideShare` 0.7 should
  put the digit about 30 units past the cell's left edge, but the Dec 9 capture shows it ~6 units inside. Some
  pane value differs at run time from the file (an animation, or a field read). This is exactly why step 1 logs
  the measured boxes from the live panes before anything is placed by them.

## 3. Anchors, priorities and margins

Per element, one anchor (where its box is pinned) and one priority (who gives way) [I]:

| Element | Anchor | Priority | Notes |
|---|---|---|---|
| Place | bottom line: **beside the lap, inward** (8, 12 screens) or **on top of the lap** (6 screens); the game's own spot at 1-4 | 0 (never shrinks while anything else can) | the largest thing in the cell |
| Item window | **top outer corner** | 1 | moves down only for a shared obstacle (battle timer) |
| Lap | **bottom outer corner** | 2 | at 8 and 12: "1/3", no word (doc 71 C) |
| Battle points | the place's anchor | 0 | `+1/-1` pop-up: the lap's anchor (it is transient, priority 2) |
| Name balloons | the racer's projected point (the game's) | 3 | after the solve: clamped into the safe rect, faded where they cover a solved box |
| Minimap, battle timer, team score | shared: screen centre / top centre | fixed | **obstacles** for the cells they reach |

"Outer" is the screen-edge side in a mirrored grid (left half: left, right half: right; MK8D's split screens), and
always left in the 3x2 grid (user, Dec 1). The box's **edge** is pinned, not its centre or its root: "15 units in
from the left" means the ink starts 15 units in.

**One margin rule** [I]: `margin = max(6 units, 0.066 × cell height)`, the same at the divider and at the screen
edge. 0.066 is the game's own: in the 4P quadrant the `LAP 1/3` ink starts 15.3 units from the screen edge and the
place 18 units above the divider [V, from the variants]. That gives 15 units in 4x2 and 3x2 cells, 10 in 4x3
(about 25 px at 1080p, 33 at 1440p). The divider itself is 1.5 units [V, `divider.part.h`], well inside it.
**Gap** between two elements: 0.02 × cell height (4.6 units at 8 screens, 3 at 12).

## 4. The per-cell solver

Inputs: the cell rect (from `CellInLayer`), the grid row (below), the measured boxes, the obstacles (minimap and
top-centre boxes from their measured boxes and their current scale), the HUD-size factor. Output per element: an
anchor point and a scale. Pure arithmetic, about 24 boxes per frame at 12 screens; cache by (grid, cell, halfW,
HUD size) and it runs only when one of those changes [E].

```
want[e]  = grid.size[e] × hudSize          // doc 71 B row × doc 71 A setting
for arrangement in grid.arrangements:       // e.g. [ROW, STACK] at 8 screens
    boxes = Place(arrangement, want)        // corners first, then "beside"/"above" from their base
    if Fits(boxes): return boxes            // inside the safe rect, no two within a gap, off the obstacles
s = want; arrangement = grid.arrangements[0]
repeat:                                     // ≤ ~30 rounds in practice
    boxes = Place(arrangement, s)
    (e, why) = FirstProblem(boxes)          // margin, overlap (blame the lower priority), obstacle
    if none: return boxes
    shrink the lowest-priority element that is above its floor by 3%   // e itself first
```

`Place` pins each box's edge on its anchor line and, for a box centred on its base (1-4P style stacks), **slides it
back inside the margin before anything shrinks**. Floors: 11 units of ink height for place and lap digits (26 px at
1080p, XAG's minimum, doc 71 section 3), 20 for the item window. If every element is at its floor and something
still collides, it is drawn as solved and logged once (it cannot happen at the sizes below).

Obstacles: the minimap's box (its measured 220-unit picture × 1.3 × the grid's map scale, × an ink share for the
course outline, 0.85 [U]) and, while shown, the battle timer and team score. This replaces `kItemBelowTopCentre`:
the 3x2 middle item window moves down because its box meets the timer's, by exactly as much as needed.

Name balloons, after the solve [I]: scale = the grid's balloon size × HUD size; the balloon's measured box (text
width, not the text box) is clamped into the cell's safe rect (today the cell scissor cuts it: "Baby Ma|"), and its
alpha fades to 30% where it covers the place or item box. Two balloons on top of each other ("Baby MaLuigi") is a
balloon-to-balloon problem; stacking the farther one above the nearer is a later step, not needed for the solver.

## 5. The tables

### The grid table, one row per grid [I]

| Grid | Arrangements tried | Sizes (place / item / lap, × 4P; doc 71 B and C) | Word LAP | Mirrored | Map |
|---|---|---|---|---|---|
| 1P, 2P | game's own positions | game's (1.6/0.9, 2.1/1.5, 0.8/0.6 and 2P's) | yes | - | game's |
| 3-4P | game's own positions | 1.0 | yes | yes | 1.0 (centre) |
| 6 (3x2) | STACK, then ROW | 0.80 / 0.80 / 0.80 | yes | no (all left) | 0.50 |
| 8 (4x2) | ROW, then STACK | 0.72 / 0.72 / 0.61 | no | yes | 0.55 |
| 12 (4x3) | ROW | 0.62 / 0.62 / 0.53 | no | yes | 0.45 |

ROW = lap in the bottom outer corner, place beside it inward on the same bottom line. STACK = lap in the corner,
place on top of it. The lap at 0.85 of the place at 8 and 12 is the user's Dec 9 call ("1.3 felt too large"),
kept as data.

### What the solver gives, 16:9 (832 × 456 layer) [E, `solve.py`]

Each box's ink, measured from the cell's outer bottom corner (left cells; right cells mirrored), HUD size 100%:

| Grid | Cell | Margin | Item window | Lap | Place | Shrunk |
|---|---|---|---|---|---|---|
| 6 (3x2), side columns | 277 × 228 | 15 | 15 in, top 15 down; 50 × 50 | 15 in, 15 up; 78 × 27 | 15 in, 47 up; 65 × 49 | none |
| 6 (3x2), middle column | 277 × 228 | 15 | as above | 57 × 20 (lap at 74%) | 57 × 44 (place at 89%) | **minimap** |
| 8 (4x2) | 208 × 228 | 15 | 15 in, top 15 down; 45 × 45 | 15 in, 15 up; 29 × 21 | 49 in, 15 up; 58 × 44 | none |
| 12 (4x3) | 208 × 152 | 10 | 10 in, top 10 down; 39 × 39 | 10 in, 10 up; 25 × 18 | 38 in, 10 up; 50 × 38 | none |

With the HUD-size setting (the worst cell; the user's 2560 × 1360 window, Hor+ 858 × 456, gives the same or more
room):

| Grid | 85% | 100% | 120% | 140% |
|---|---|---|---|---|
| 1P / 2P | fits | fits | fits | 2P: item 78% (meets the place) |
| 4P (solver, for checking only) | fits | fits | lap 97% | lap 32% (the stack is out of height) |
| 6 (3x2) | lap 86% (map) | place 89%, lap 74% (map) | place 74%, item 94%, lap 61% | place 63%, item 81%, lap 53% |
| 8 (4x2) | fits | fits | fits | fits (switches to STACK in some cells) |
| 12 (4x3) | fits | fits | fits | fits |

So at 8 and 12 screens every collision seen on Dec 9 came from wrong boxes, not from missing room [E].

### Checks of the measurement

**Against the game's own 4P layout** (`python solve.py game4p`; quadrant 0, units from its left and bottom edges):

| Element | Game 4P ink box | Solver (margin 15, flush) | Difference x / y |
|---|---|---|---|
| Lap "LAP 1/3" | x 15..112, y 81..115 | x 15..112, y 81..115 | **0 / 0** |
| Place | x 44..125, y 18..80 | x 15..96, y 15..77 | -29 / -3 |
| Item | x 34..98, y 150..212 | x 15..78, y 151..213 | -19 / +1 |

The lap matches to the unit, so the measured lap box (digit included, word ink only) is right. The game sets its
place and item further in than its lap (it centres the column rather than aligning edges); that is a style the
solver does not copy, which is why 1-4P keep the game's positions.

**Against a capture**: the solved boxes drawn over the 12-screen capture from `w/twelve-m2` (`solve.py overlay`;
red place, cyan lap, yellow item, white the safe rect, magenta the minimap). The drawn "10th", "7th", item and map
are the size of their boxes; the drawn "1/3" sits in the margin, against the border the user saw it touch, where the solver puts it 10 units in.

*(picture removed from the repo: Solved boxes on the 12-screen capture, `73-solver-boxes-on-12.jpg`)*

### The one decision left: the 3x2 middle column and the minimap

In the 3x2 grid the minimap (0.50) sits at the screen centre, on the bottom edge of the top middle cell and the top
edge of the bottom one. The middle cells' bottom group (lap "LAP 1/3" plus the place, left-aligned) reaches 15-26
units into the map's box. **Today they overlap** (place at x -81 ± 33 against the map's -61) [E]; probably the map's
empty corners hide it [U]. Options:

1. Let the solver shrink the middle cells' lap and place (lap 74%, place 89%): correct, but two cells look
   different from the other four.
2. Map 0.42 instead of 0.50 at 6 screens: everything fits at 100% (lap 97%) [E].
3. Accept the overlap (map ink share ~0.7 instead of 0.85): fits at 100%; at a larger HUD size the overlap comes back.

Recommendation [I]: **2** (a smaller map at 6 screens, one table value), with the solver as the guarantee.

## 6. The HUD-size setting (doc 71 A) as the final factor

One factor, `hudSize` (85 / 100 / 120 / 140%), multiplies every wanted size before the solve, so it needs nothing
else: the solver keeps the larger sizes collision-free and the floors keep the smaller ones readable. For 1-4P it
scales each control about its anchor corner (the edge that touches the screen edge), with the same box check. The
balloon size and the minimap take the same factor (map capped by its obstacle role). The setting itself (overlay,
`Config.toml`) stays a separate task in `settings_overlay.cpp`, as doc 71 planned.

## 7. Proposed code shape

New `eight_view/hud_layout.part.h` (or a section in `hud.part.h`), plus columns in the grid table:

```cpp
struct InkBox { float x0, x1, y0, y1; };                 // in the control's root units
enum class Elem : uint8_t { Place, Item, Lap, Points, AddPoint, kCount };
struct Anchor { enum Kind : uint8_t { Corner, Beside, Above } kind; bool top, outer; Elem base; };
struct Arrangement { std::array<Anchor, size_t(Elem::kCount)> at; };
// GridShape gains: arrangements (1-2), lapRel, lapWord, mirror; element/map/balloon stay.

InkBox MeasureControl(uint32_t rootPane);               // section 2: walk, visibility, origin, scale, ink table
struct Solved { float x, y, scale; };                    // the root pane's position and scale in the layer
const std::array<Solved, kElems>& SolveCell(uint32_t screen, float halfW, float halfH); // cached
void ApplySolved(uint32_t pane, Elem e, uint32_t screen); // replaces PlaceOuterEdge + the compact-lap block
```

`DrawSharedHud` keeps its structure (save, place, draw per cell, restore); the `race_null` parked-slide fix and the
countdown borrowing are untouched. `HudControl` gets an `Elem` and a cached `InkBox`, filled where it is built.

| Goes | Lines |
|---|---|
| `kRankFromLeft/Right`, `kLapFromLeft/Right`, `kItemFromSide`, `kRankFromBottom`, `kLapFromBottom`, `kItemFromTop`, `kRankMarginTwelve`, `kRankMarginTwelveRight`, `kRankFromBottomTwelve`, `kPlaceBesideLap`, `kPlaceFromBottomCompact`, `kPointFromSide`, `kPointFromBottom`, `kAddPointIn`, `kAddPointUp`, `kItemBelowTopCentre`, `kLapDigitsGrow`, `kLapSlideShare`, `kLapCornerDown`, `kLapCornerOut` (22) + `ElementScale()` uses | ~35 |
| `PlaceOuterEdge` | ~50 |
| the compact-lap block in `DrawSharedHud` (word hidden stays, as a 3-line "hide `lap_text`") | ~45 |
| **Removed** | **~125** |
| `MeasureControl` + the texture ink table | ~70 |
| `SolveCell` (place, check, shrink, cache) | ~90 |
| grid table columns, `Elem` tagging at build, `ApplySolved`, HUDLOG lines | ~30 |
| **Added** | **~190** |

New constants: the margin share (0.066), the minimum margin (6), the gap share (0.02), the floors (11, 20), the map
ink share (0.85), the texture ink table (6 rows). Each is a rule with a source, not a position.

## 8. Step plan

Each step: a ninja build (a full LocalBuild if a step adds a dispatch hook; none should), one headless capture per
grid (`MKW_CAPTURE_STEPS` / `MKW_CAPTURE_DIR`, boot section 0x23), M8 / M12 / Visual-Check 4P.

1. **Measure only** (after `w/twelve-m2` merges): `MeasureControl` and the ink table, logged under
   `MKW_EIGHT_VIEW_HUDLOG` for every control; nothing placed by it. Compare the logged boxes with section 2 and
   settle the two [U]s (item `curr` box, today's lap position). ~0.5 day.
2. **Solver beside the old code**: `SolveCell` behind a test switch (`MKW_EIGHT_VIEW_HUD_SOLVER=1`), 8 and 12
   screens; captures of both, old and new side by side for the user. ~1 day.
3. **6 screens**: the minimap decision (section 5), the timer obstacle replacing `kItemBelowTopCentre`, battle
   points and the `+1/-1` pop-up on their anchors (one battle capture). ~0.5 day.
4. **Switch over**: solver on by default, the 22 constants and `PlaceOuterEdge` removed; one playtest on the event
   TV at couch distance. ~0.5 day + playtest.
5. **Balloons**: clamp into the safe rect, fade over solved boxes. ~0.5 day.
6. **HUD-size setting** (doc 71 A): one factor into `want`, 1-4P scaling about anchors, the overlay entry. Its own
   task (`settings_overlay.cpp` owner).

## 9. Risks

- **Game pane quirks** (section 2): `race_null` as picture or null; mostly-empty texture panes; texture patterns
  of different widths; animated panes measured mid-animation; the item window's two boxes. Mitigation: measure at
  build (rest values), worst-case patterns, the live dump in step 1 before anything depends on it.
- **4P parity**: 1-4 players keep the game's positions, so nothing changes there unless the HUD size is not 100%.
  Visual-Check's 4P frames must stay identical with the setting at 100% (it already guards this).
- **Text width**: balloon names and battle point digits change width per frame; measure the string, not the box,
  and for the points use the widest value ("+10") so the layout does not breathe.
- **Hor+ windows**: the layer's width changes with the window (858 units at the user's 2560 × 1360, 1064 at 21:9);
  the solver reads `halfW` every frame and re-solves on change (cached otherwise).
- **Look**: aligning ink edges to one margin is MK8D's look, not the Wii game's centred column (section 5's 4P
  check). At 6-12 screens that is what the user asked for in playtests; worth one look on the TV in step 2.
- **Map ink share** is a guess per course [U]; at worst the map and a lap meet over the map's transparent corner.
- **Performance**: none to speak of (cached; a few dozen boxes when the window or the setting changes) [E].

## 10. Steps 1-2 done (Dec 9, 2026, `w/hud-layout`)

- **Step 1 (measure):** `eight_view/hud_layout.part.h` `MeasureControl` + the ink table (keyed by control and pane
  name). Logged under `MKW_EIGHT_VIEW_HUDLOG` (`hud-measure:` lines). The live boxes equal section 2's tables times
  the 4-player variant scale [V]: place x -46.3..43.4 (x 0.9 = -41.7..39.1), lap "LAP 1/3" -125.9..35.6 (x 0.6 =
  -75.5..21.4), item next box +-21 (x 1.5 = +-31.5). The [U]s: today's lap position matches the file; the item's
  `curr` box (100 units up) is drawn at rest and is left out (`item_curr_null`). The lap's panes rest at 1800
  degrees (whole turns from the intro spin), not rotated. **But the live root scale at draw time is 1.0**, not the
  variant's 0.9 / 0.6 / 1.5, so the drawn sizes are today's: element 0.72 (8 screens) / 0.62 (12), lap 0.85 of it,
  on a root scale of 1. Section 5's predicted box sizes are smaller than what the game draws; the solver keeps
  today's sizes.
- **Step 2 (solver):** `SolveCell` behind `MKW_EIGHT_VIEW_HUD_SOLVER=1` for the compact grids (8, 9, 10, 12
  screens). Margin max(6, 0.066 x cell height): 15 units at 4x2, 10 at 4x3, 20 in a 4:3 window's 4x2 cells. Every
  cell fits without shrinking at 16:9 and 4:3 (8 screens) and 16:9 (12).
- **The user's layout (Dec 9):** after comparing ROW (lap in the bottom outer corner, place beside it) with the lap
  at the top, the user picked **the lap at the top** of the cell on its inner side, across from the item window, and
  the place alone in the bottom outer corner ("the visual hierarchy of the place versus the lap counter feels
  weird"; "the places are too far on the inside of the cell"). The solver's default; `MKW_EIGHT_VIEW_HUD_LAP_TOP=0`
  gives ROW. Where the inner top corner meets the minimap (the middle cells), the lap sits beside the item window.
  The minimap is an obstacle: its measured box where `DrawSharedHud` puts it, x 0.85 ink share.
- Open: battle and the 6-screen grid (solver off there, step 3); a round star icon seen low in two 12-screen cells
  on the second PC's capture is not explained yet [U] (the item window's in-use state, or a child moved by the
  placement); switch-over (step 4) after a playtest.

### Dec 10, 2026: the layout settled

The user saw layout c (the lap at the top inner side) in the game and turned it down ("looks awful ... keep the
layout like base game ... making sure the hierarchy in that bottom corner looks right is what's important"). The
default is now the base game's arrangement: the place stacked on the lap in the bottom outer corner (STACK first),
by measured boxes with one margin, at 6, 8-12 screens and in battle (points on the place's anchor, +1/-1 on the
lap's; the battle timer / team score and the minimap are obstacles, the item window moves below the timer). The
user approved it from the captures ("Looks right"). Commit fc228d97. `MKW_EIGHT_VIEW_HUD_SOLVER=0` brings back the
old placement (kept as the kill switch until a playtest on the event TV; then the 22 constants and `PlaceOuterEdge`
go); `MKW_EIGHT_VIEW_HUD_LAP_TOP=1` and `MKW_EIGHT_VIEW_HUD_ROW=1` keep the tried layouts. Correction to section
10: the variant scales (place 0.9, lap 0.6, item 1.5) are on the root at draw time (1.0 only at build); the solver
multiplies by the live value, so the drawn sizes are today's.

## Battle HUD audit (Dec 11, 2026, branch `w/battle-hud`)

User report: in 12-player Coin Runners the "+1" pop-ups hugged or crossed their screen's edge. The battle HUD went
through the same rule as the race HUD, but three things were off. All three are fixed in `hud_layout.part.h`.

1. **The pop-up had no box.** `BattleAddPoint` is hidden when the HUD is measured at race start, and its one drawn
   pane is a text box of no size (the text is drawn from a point), so its box came out empty. The solver skipped
   it, and the old fixed offset from the count put it on the outer side of the count, over the cell's edge.
   - It now has a measured box: 47 x 32 units at its own size, from 6 to 53 right of its root and 28 to 60 above
     it (read from a 12-screen capture with the pop-up held on screen).
   - In battle the count keeps the bottom outer corner and the pop-up goes beside it on the inner side, level
     with it. If that spot is taken (the minimap, in the 6-screen top-middle cell), it stacks on top of the count.
2. **The timer and team score were avoided in the wrong place.** Their boxes measured at race start were put at
   the root's place read mid-frame, which came out across the middle of the screen. In the 6-screen grid that
   phantom box covered the top-middle cell's bottom corner, and its count was shrunk to about 60%.
   `DrawSharedHud` now notes each one's box after it has placed it, measured from the panes as they stand; the
   solver uses last frame's notes.
3. **Shrinking went the wrong way in battle.** When the pop-up could not sit beside the count, the cell shrank
   the pop-up, then the item window, then the count until they fit side by side. Battle now shrinks with the
   pop-up stacked on the count, which only needs the count to fit its corner. The overlap test also allows a
   hair under the gap, so a box pinned exactly one gap from another does not count as touching it.

Checked at 6, 8, 9 and 12 screens in Coin Runners and at 6, 8 and 12 in balloon battle, 16:9, plus 6 and 12 screens
at 21:9: counts, pop-ups, item windows, timer and team score all inside their cells. Check cases B6, B8, B12, C6,
C8, C9, C12 and M8 pass. `MKW_TEST_HUD_POPUP=1` keeps a pop-up shown once it has popped, for pictures.

Not looked at: the balloon pictures above each kart and the name tags (drawn in the 3D scene, not by this rule).
Not measured at other HUD sizes than 100%.
