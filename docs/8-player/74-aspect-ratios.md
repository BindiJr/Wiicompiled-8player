# 74 — Every window and display shape: grids, field of view, HUD and menus (design study, Dec 9, 2026)

Question (user, via the conductor, after the Dec 9 event): FINISH! sat in the wrong place on another PC's window
shape (B22). Aspect ratios and ultrawide should be designed **together with** the HUD layout rule (H2, doc 73), so
the rule and the menus are built once for every shape: 16:9, 16:10, 4:3, 21:9, 32:9, TVs at odd sizes, and
fullscreen surfaces whose shape differs from the window. **Design only: no game code changed.**

Read with [66](66-twelve-player-plan.md) sections 8-10 (the screen interface, the grids), 71 (HUD sizes per grid,
branch `w/hud-scaling-study`) and 73 (the HUD layout rule, branch `w/hud-layout-study`). Marks as in those notes:
**[V]** checked (read the code, measured a capture or a log), **[E]** arithmetic, **[I]** judgement,
**[U]** not verified.

Throwaway scripts (not in the repo): `capture.ps1` (headless races at forced window sizes), `cells.py` /
`choose.py` (cell shapes, field of view, grid choice), `shapes.py` (doc 73's `solve.py` run at other layer
sizes and grids). Their outputs are the tables below.

## Summary

- **Today the game follows any window shape with no crop and no stretch [V]:** Hor+ above 16:9 (the canvas and
  the HUD layer get wider at the same height), Vert+ below it (taller at the same width). Every split-screen cell
  is a fixed share of that canvas, and each camera is Hor+ by its own cell's shape at a fixed vertical FOV of
  55° (55-60° with speed, the same at every shape and count: LOD dump).
- **Captures at 4:3, 16:9, 21:9 and 32:9 × 1, 4, 6, 8, 12 players (section 1):** our grids (6, 8, 12) and their
  HUD hold up at every shape; **21:9 is the best shape for 8-12 players** (cells 1.19-1.78). Problems are at the
  edges of the range: at 32:9 the 1-player and 4-player views reach 123° across (edges smeared 4.5x), **the
  game's own 1-4P HUD stays at its 16:9 spots** (mid-cell at 4P), the 4P "+" divider stops short of the screen
  edges, and the 8-screen HUD is drawn at its 16:9 size (0.72) in cells that are full 4P quadrants.
- **Grids:** keep each count's 16:9 grid (the user's picks) from 4:3 to 21:9; switch only when cells pass 2.4
  wide: at 32:9, **9 -> 5x2 + TV, 10 -> 5x2, 11-12 -> 6x2**, and **2 players side by side from 21:9**. Bars stay
  a setting, not the default.
- **3D view:** Hor+ up to 110° across, then Vert- (crop top and bottom, never smear); Vert+ below 16:9 as today.
- **HUD (for H2, doc 73):** sizes from the cell, not the player count (16:9 values × sqrt of the usable-area
  ratio, capped at 4P size: 8 screens at 32:9 get the 4P size); one margin from the cell's **shorter** side;
  STACK-first placement in narrow cells for the user to compare at 16:9 (user, Dec 9: the corner is fine, the
  16:9 look is the weaker one); every centred pop-up placed from the cell centre (why FINISH! moved: section 4).
- **Menus:** keep the game's centred 16:9 layouts; extend banners and backdrops to the full width above 16:9; fix
  the 8-player menu parts that drift at 32:9.
- **Setting:** "Game layout 16:9 / 4:3" (today's option) plus "Picture: Fill / up to 21:9 / 16:9 / 4:3" in place
  of "Force aspect ratio".
- **Ten changes, ordered (section 8);** H2 takes changes 1-4 (~55 lines on top of doc 73's plan); grids by shape
  ~40 lines; the FOV cap is the one new hook.

---

## 1. How the game meets the window today

### The pipeline [V]

| Stage | Where | What it does with the window's shape `A` (width / height) |
|---|---|---|
| Window and surface | `main.cpp:1590`, `aurora_events.h:135` | Window size from `Config.toml` (`[video] window_width/height`); the surface size is re-read **every frame** (`ApplyPendingMkwDynamicAspectSurface`), so a resize, a fullscreen switch or a TV that reports another mode is picked up live. |
| Presentation | `dynamic_aspect.cpp:175`, aurora `GXAurora.h:181` | `viewportPolicy=stretch`: the game's picture fills the whole surface (no bars). "Force aspect ratio" switches to `AURORA_VIEWPORT_16_9` (16:9 with bars) or `FIT` + `VILockAspectRatio(4, 3)` (4:3 with bars). |
| The game's canvas (`EGG::Screen` records) | `gx_dynamic_aspect.h`, `ApplyEggScreenRecords` | `k = A / (16:9)` (or `/ (4:3)` with the 4:3 setting). **Hor+ above the reference**: the canvas record is 832·k wide (608·k for 4:3), 456 high. **Vert+ below it**: the record stays 832 wide and `gScreenScaleY` (the projection's vertical scale) becomes `1/k`, up to 6x. Every 3D camera and every 2D layout reads these records, so the whole game, menus included, follows the window with no crop and no stretch. |
| HUD layer | `hud.part.h:338` | The orthographic layer is the canvas: **832·k × 456** units above 16:9, **832 × 456/k** below it (log: `hud projection extent 416.0 x 228.0` at 1920 × 1080; 4:3 gives 416 × 304, B22). |
| Split-screen cells | `screens.part.h` `kGrids`, `CellInLayer`, `CalcDimensions` hook | A cell is a fixed share of the canvas (1/columns × 1/rows), **whatever the window shape**. Each camera's projection comes from its `GameScreen` width and height (doc 21), so a cell's 3D view is Hor+ by its own shape. |
| The aspect setting | `settings_overlay.cpp:1769`, `MkwWidescreenForSceneLoad` | 16:9 / 4:3 picks the game's own layout variants (`SCGetAspectRatio`) and the reference shape `k` is measured from. Applies at the next menu or race load since Dec 9 (doc 55). |

Two consequences that drive everything below:

- **Above 16:9 every cell gets wider, at the same height.** The HUD layer's height stays 456 units, so the HUD
  keeps its size against the screen height; the cells' width grows with the window.
- **Below 16:9 (16:10, 4:3) every cell gets taller, at the same width.** The layer is 832 units wide and taller
  than 456, so the HUD keeps its size against the screen **width** and looks smaller against the height (at 4:3 by
  0.75). The 3D view gains sky and road above and below (Vert+), not width.

### What the captures are

Headless boot races (`MKW_RACE_DETERMINISTIC`, Luigi Circuit, race step 1500, CPU drivers), forced window sizes in
the test copy's own `Config.toml` (windowed, resolution 2x), build 9dec15e0 (the `PlaytestCheck` exe). The runtime
saves the **present source** (the content framebuffer before it is stretched to the window: 1783 × 912 at 16:9,
3567 × 912 at 32:9), so every picture here is resized to the window's shape, i.e. as the player sees it. 16:10 and
the user's 2560 × 1360 were not captured (between 4:3 and 16:9, and 6% wider than 16:9: the cells tables cover
them). 8 screens at 16:9 = the 4x2 grid as playtested; 6 = `MKW_TEST_MENU_PLAYERS=6` (3x2); 12 = `MKW_TWELVE_VIEW`.

| Players | 4:3 / 16:9 / 21:9 / 32:9 (top to bottom) | What the captures show [V] |
|---|---|---|
| 1 | ![1 player](images/74-race-1p.jpg) | 4:3 gains sky (Vert+). At 21:9 and 32:9 the view widens (102° / 123° across); at 32:9 the trees and kerbs at the edges are smeared. **The HUD stays at its 16:9 spots**: at 32:9 the place sits a quarter in from the left edge, time and lap near the centre. |
| 4 | ![4 players](images/74-race-4p.jpg) | The game's 2x2. At 21:9 and 32:9 the game's own controls keep their 16:9 quadrant offsets: lap and place drift into the middle of each wide cell. **At 32:9 the "+" divider's horizontal line stops short of both screen edges** (the game's control is 832 units wide; our 4x2 extension doesn't run at 4P). |
| 6 | ![6 players](images/74-race-6p.jpg) | 3x2 at every shape; the HUD follows the cell edges. Cells 0.89 (4:3) to 2.37 (32:9); 32:9 is the widest view that still looks natural. |
| 8 | ![8 players](images/74-race-8p.jpg) | 4x2: tall cells at 4:3, square-ish at 16:9, a perfect 16:9 quadrant per cell at 32:9 (where the HUD, at its 16:9 size, looks small: the user's note). |
| 12 | ![12 players](images/74-race-12p.jpg) | 4x3: 1.00 (4:3), 1.33 (16:9), **1.78 at 21:9: every cell a 16:9 picture**, 2.67 at 32:9 (long, low cells: the 6x2 case). |

Logs [V]: `hud projection extent 416.0 x 228.0` (16:9), `416.0 x 304.0` (4:3), `832.0 x 228.0` (32:9); render
size 1877 × 1056 at 16:9 and 3755 × 1056 at 32:9 (2x).

## 2. The cells the current grids give, per shape

Each entry: **cell shape** (width / height as seen) · cell size in HUD layer units · horizontal / vertical field of
view at the game's base vertical FOV (55°, section 3) [E, `cells.py`]. Below 16:9 the layer grows taller (Vert+), so
the vertical FOV grows and the horizontal stays the 16:9 one.

| Grid | 4:3 | 16:10 | 16:9 | 2560x1360 | 21:9 | 32:9 |
|---|---|---|---|---|---|---|
| 1 | 1.33 · 832×608 · 86°/70° | 1.60 · 832×507 · 86°/60° | 1.78 · 832×456 · 86°/55° | 1.88 · 881×456 · 89°/55° | 2.37 · 1109×456 · 102°/55° | 3.56 · 1664×456 · 123°/55° |
| 2 (game: stacked) | 2.67 · 832×304 · 123°/70° | 3.20 · 832×253 · 123°/60° | 3.56 · 832×228 · 123°/55° | 3.76 · 881×228 · 126°/55° | 4.74 · 1109×228 · 136°/55° | 7.11 · 1664×228 · 150°/55° |
| 3-4 (game: 2x2) | 1.33 · 416×304 · 86°/70° | 1.60 · 416×253 · 86°/60° | 1.78 · 416×228 · 86°/55° | 1.88 · 440×228 · 89°/55° | 2.37 · 555×228 · 102°/55° | 3.56 · 832×228 · 123°/55° |
| 5-6 (3x2) | 0.89 · 277×304 · 63°/70° | 1.07 · 277×253 · 63°/60° | 1.19 · 277×228 · 63°/55° | 1.25 · 294×228 · 66°/55° | 1.58 · 370×228 · 79°/55° | 2.37 · 555×228 · 102°/55° |
| 7-8 (4x2) | 0.67 · 208×304 · 50°/70° | 0.80 · 208×253 · 50°/60° | 0.89 · 208×228 · 50°/55° | 0.94 · 220×228 · 52°/55° | 1.19 · 277×228 · 63°/55° | 1.78 · 416×228 · 86°/55° |
| 9 (3x3) | 1.33 · 277×203 · 86°/70° | 1.60 · 277×169 · 86°/60° | 1.78 · 277×152 · 86°/55° | 1.88 · 294×152 · 89°/55° | 2.37 · 370×152 · 102°/55° | 3.56 · 555×152 · 123°/55° |
| 10-12 (4x3) | 1.00 · 208×203 · 70°/70° | 1.20 · 208×169 · 70°/60° | 1.33 · 208×152 · 70°/55° | 1.41 · 220×152 · 73°/55° | 1.78 · 277×152 · 86°/55° | 2.67 · 416×152 · 108°/55° |

What stands out [E]:

- **2 players (the game's stacked screens) are the exception to the 55° rule [U]:** at 55° their 3.56 cells would
  be 123° across, which the game cannot have shipped; its 2P camera presumably uses a narrower vertical FOV. Not
  captured (no 2P run): the first check of change 6.

- **Nothing breaks below 16:9.** At 16:10 and 4:3 every cell keeps the width (and the horizontal view) it has at
  16:9 and only gains height. The 4x2 cells get tall (0.67 at 4:3), but they see what they see at 16:9 plus more
  road and sky.
- **21:9 is comfortable for every grid.** The widest cells are the game's own 2x2 and our 3x3 (2.37); every split
  grid's cells get *closer* to a 16:9 picture than at 16:9 (4x2: 0.89 -> 1.19, 4x3: 1.33 -> 1.78).
- **32:9 makes the 8-screen cell exactly a 16:9 four-player quadrant** (416 × 228 units): the best case of any
  shape. But the 1-screen, 2x2, 3x3 and 4x3 cells reach 2.7-3.6 (and the 2-player stack 7.1): too wide for one
  rectilinear view (section 3).

### Should ultrawide use other grids? [E, `choose.py`, then I]

A pure "cells closest to 1.5" rule (`choose.py`: score = |ln(cell / 1.5)| + 0.12 per TV cell) picks the grids the
user already chose at 16:9 for 5-6, 10-12 and 9, but 3x3 with a TV cell for 7-8 players at 16:9 and 4:3. The user
chose 4x2 for 8 on purpose (MK8D's split, doc 71), so the rule here is narrower: **keep each count's 16:9 grid,
and switch only when its cells leave a band of 0.75-2.4** (2.4 is where the field-of-view cap of section 3 starts
to bite). That switches grids at 32:9-class windows only:

| Players | 16:9 grid | Its cell at 32:9 | At 32:9 instead | Cell | Spare (TV) cells |
|---|---|---|---|---|---|
| 1 | full | 3.56 | full, FOV capped (section 3) | 3.56 | - |
| 2 | stacked 1x2 (game) | 7.11 | **side by side 2x1** (also at 21:9: 1.19 vs 4.74) | 1.78 | - |
| 3-4 | 2x2 (game) | 3.56 | 2x2, FOV capped (keeps the game's own layout; 4x1 at 0.89 is the alternative) | 3.56 | 1 at 3P (the game's spare camera) |
| 5-6 | 3x2 | 2.37 | 3x2 (inside the band) | 2.37 | 1 at 5P |
| 7-8 | 4x2 | 1.78 | 4x2 | 1.78 | 1 at 7P |
| 9 | 3x3 | 3.56 | **5x2** | 1.42 | 1 |
| 10 | 4x3 + 2 TV | 2.67 | **5x2** | 1.42 | none |
| 11-12 | 4x3 | 2.67 | **6x2** | 1.19 | 1 at 11P |

8x1 at 32:9 (0.44 cells, 208 × 456 units) and 6x2 at 21:9 (0.79) were looked at and lose to 4x2 / 4x3: taller,
narrower cells than the user's 16:9 grids, and doc 73's solver needs margins of 30 units in 456-tall cells.
**Bars instead of other grids** (pillarbox the race to 21:9 at 32:9) are the simple fallback and stay a setting
(section 6): they cost a third of a 32:9 screen.

## 3. The 3D view per cell

**How it works today [V].** The game builds each camera's projection from its fixed vertical field of view and its
`GameScreen` width / height (doc 21). The LOD dump (`MKW_LOD_STUDY`, every capture run: 1, 4, 6, 8, 12 screens at 4:3, 21:9, 32:9) reads the
vertical FOV as **55.0° at rest, up to ~58-60° with speed**, the same at every shape and count: so the vertical view is fixed
and the horizontal view follows the cell's shape (Hor+ per cell). Below 16:9 the global `gScreenScaleY` widens
the vertical view instead (Vert+), so horizontal stays the 16:9 cell's.

**Where it starts to look stretched [E].** A flat projection magnifies the picture at its left and right edge by
`1 / cos²(hfov / 2)` against its centre:

| Cell shape | hfov (55° vertical) | Edge stretch | Where it happens |
|---|---|---|---|
| 0.89 | 50° | 1.2x | 4x2 at 16:9 |
| 1.33 | 69° | 1.6x | 4x3 at 16:9 |
| 1.78 | 86° | 2.1x | **the game's own 1P and 4P quadrant at 16:9: the look it was made for** |
| 2.37 | 102° | 2.7x | 1P / 2x2 / 3x3 at 21:9, 3x2 at 32:9 |
| 2.67 | 109° | 3.0x | 4x3 at 32:9 |
| 3.56 | 123° | 4.5x | 1P / 2x2 at 32:9 |
| 7.11 | 150° | 15x | 2P stacked at 32:9 |

The 32:9 1-player and 4-player captures (section 1) show it: the trackside trees and the near road at the edges are smeared,
karts at the edge look twice as wide as at the centre. 21:9 (2.7x) still reads as a normal wide view (most PC
racing games ship Hor+ to 21:9 unchanged) [I].

**Rule [I]: Hor+ up to a horizontal FOV of 110°, then Vert-.** Above a cell shape of `tan(55°) / tan(vfov/2)`
(2.73 at 55°, 2.5 at 58°), keep the horizontal FOV at 110° and narrow the vertical one instead (the picture is
cropped at the top and bottom rather than stretched at the sides). Below 16:9 keep today's Vert+. One function of
the cell's shape, so every grid, every shape and the TV cells get it the same way. Effect: 21:9 unchanged
everywhere; at 32:9 the 1P view, the 2x2 cells and 4x3 (if kept) lose some sky. The cap also limits how much more
the wide cells draw (section 9).

Speed FOV: the game widens the vertical FOV with speed (55 -> ~58°). With the cap the horizontal one is pinned in
capped cells, so the speed effect shows only vertically there; fine for a cap that rarely applies [I].

**Where it goes [U, to check when implementing]:** the cap is a scale on the projection's x (or y) term per
screen. `dynamic_aspect.cpp` already rewrites the canvas records and `gScreenScaleY` globally; a per-cell cap needs
the per-screen projection (the `GameScreen` / `EGG::Screen` projection build, or `ClipInfoMgr::UpdateScreenInfo`'s
frustum must follow, or culling will cut what the narrower view no longer shows: the opposite is safe, the frustum
being wider than the view).

## 4. HUD at each shape

### What doc 73's rule needs [E, `shapes.py`: doc 73's `solve.py` run at each shape's layer]

Doc 73 places every element from the cell's edges, so it already follows any shape; the solver at HUD size 100%:

| Grid | 4:3: cell, margin, kept | 16:10: cell, margin, kept | 16:9: cell, margin, kept | 21:9: cell, margin, kept | 32:9: cell, margin, kept |
|---|---|---|---|---|---|
| 6 (3x2) | 277 x 304, 20: place 78%, lap 65% (minimap) | 277 x 260, 17: place 86%, lap 69% (minimap) | 277 x 228, 15: place 89%, lap 74% (minimap) | 370 x 228, 15: all 100% | 555 x 228, 15: all 100% |
| 6 (6x1) | 139 x 608, 40: place 89%, lap 74% (margin) | 139 x 520, 34: lap 89% (margin) | 139 x 456, 30: all 100% | 185 x 456, 30: all 100% | 277 x 456, 30: all 100% |
| 8 (4x2) | 208 x 304, 20: all 100% | 208 x 260, 17: all 100% | 208 x 228, 15: all 100% | 277 x 228, 15: all 100% | 416 x 228, 15: all 100% |
| 8 (8x1) | 104 x 608, 40: place 40%, item 51%, lap 81% (margin) | 104 x 520, 34: place 60%, item 76% (margin) | 104 x 456, 30: place 74%, item 94% (margin) | 139 x 456, 30: all 100% | 208 x 456, 30: all 100% |
| 9 (3x3) | 277 x 203, 13: place 72% (minimap) | 277 x 173, 11: place 72% (minimap) | 277 x 152, 10: place 76% (minimap) | 370 x 152, 10: all 100% | 555 x 152, 10: all 100% |
| 12 (4x3) | 208 x 203, 13: all 100% | 208 x 173, 11: all 100% | 208 x 152, 10: all 100% | 277 x 152, 10: all 100% | 416 x 152, 10: all 100% |
| 12 (6x2) | 139 x 304, 20: all 100% | 139 x 260, 17: all 100% | 139 x 228, 15: all 100% | 185 x 228, 15: all 100% | 277 x 228, 15: all 100% |

(The solver's 6-screen row still uses map 0.50; today's 0.40 removes the minimap clash at 16:9, doc 40 H2. 8x1 and
6x1 are the alternatives looked at in section 2.) **At 21:9 and 32:9 every grid fits at full size; below 16:9 the
only losses are the minimap in 3x2 / 3x3 and the margins of tall cells** (fixed by change 2 below) [E].

Read with the user's note on the 32:9 capture (Dec 9, late): *"the place location seems fine [at 32:9], sizing
you could take an issue with ... looks worse at 16:9 ... corner position ain't the worst thing"*. Three changes to
H2 come out of it:

1. **Sizes from the cell, not the player count.** Today (and in doc 73) the element size is one number per grid
   (0.80 / 0.72 / 0.66 / 0.62 of 4P). At 32:9 an 8-screen cell *is* a 4P quadrant but its HUD is drawn at 0.72
   (the capture: a small place and a tiny "1/3" in a large cell). Rule: keep the user's 16:9 values and multiply
   by `sqrt(usable area / usable area at 16:9)`, the usable area being the cell's height × its width up to a 16:9
   shape (a wider cell's extra width is room, not size), capped at the 4P size:

   | Grid (16:9 size) | 4:3 | 16:10 | 16:9 | 2560x1360 | 21:9 | 32:9 |
   |---|---|---|---|---|---|---|
   | 6, 3x2 (0.80) | 0.92 | 0.85 | 0.80 | 0.82 | 0.92 | 0.98 |
   | 8, 4x2 (0.72) | 0.83 | 0.77 | 0.72 | 0.74 | 0.83 | 1.00 |
   | 9, 3x3 (0.66) | 0.76 | 0.70 | 0.66 | 0.66 | 0.66 | 0.66 (5x2 there: 0.75) |
   | 12, 4x3 (0.62) | 0.72 | 0.66 | 0.62 | 0.64 | 0.72 | 0.72 |
   | 12, 6x2 (0.62) | | | | | | 0.88 |
   
   (Sizes in layer units; below 16:9 a layer unit is smaller against the screen height, so "0.83 at 4:3" is about
   the same on screen as 0.72 at 16:9 against the height, and larger against the width: the cells there are tall.)

   The square root is the game's own curve (doc 71: element ∝ area share^0.4-0.55); at 16:9 it reproduces today's
   table within 7% even without the per-grid numbers (0.82 / 0.71 / 0.67 / 0.58), so the table could later become
   the formula alone [E].
2. **One margin from the shorter side.** `margin = max(6, 0.066 × min(cell height, cell width × 228/416))`. Doc
   73's `0.066 × cell height` gives 30-40-unit margins in tall cells (8x1, 6x1, every grid below 16:9) and pushes
   elements off the corners (the solver shrinks the place to 40% in 8x1 at 4:3 for that reason alone).
3. **Placement in portrait cells.** The user finds the 16:9 8-screen look worse than 32:9. The 16:9 4x2 cell is
   208 × 228 units (0.89), narrower than tall; ROW (lap in the corner, place beside it inward) spends the cell's
   short side. Proposal for H2's step 2 captures: the arrangement order follows the cell's shape, **STACK first
   when the cell is narrower than ~1.2** (place in the outer bottom corner, lap above it, the way the game's own 4P
   quadrant stacks them), ROW first in wider cells. Shown to the user side by side, not decided here.

### Shared pieces [V unless marked]

| Piece | Today | At other shapes | Change |
|---|---|---|---|
| Minimap | one, at the layer centre, scaled by the grid's `map` | stays centred; its size follows the layer height, so it is the same on screen at 16:9-32:9 and 25% smaller at 4:3 | none for the shape. 4:3 / 16:10 6-screen cells meet it more (the solver: place 78% at 4:3) -> the size factor above also scales the map about the centre |
| Battle timer, team score | top centre, `TopCentreScale` | centred, fine | none |
| Dividers | `divider.part.h` reads `halfW` every frame, lines at `CellEdge` | fine at any width (32:9 captures) | 5x2 / 6x2 grids need `kGrids` rows only (the 3-2-3-2 path draws per line already) |
| TV cell and tower | sized from `cell(g_tvFirst)` | fine | tower rows from the cell's height: at 32:9 the 5x2 TV cell is wider, rows stay readable [U] |
| Countdown, FINISH! | centred in the cell from the cell's centre (`CentreCountInCell`, B22) | **why it moved:** the game moves the control to its 4P quadrant's middle x and a fixed y of ±114 units. 114 is half of 228, the quadrant's middle only when the layer is 456 high (16:9 and wider). At 4:3 the layer is 608 high (Vert+), so 114 sat at 0.375 of the quadrant, and `PlaceInCell`, which maps a quadrant point into the cell by "near the top / near the bottom / centred", read it as an edge-anchored point: FINISH! low in cells mapped from a top quadrant, high in the others. Fixed Dec 9 by placing from the cell centre. | H2 rule: **every centred pop-up is placed from the cell centre, never from a quadrant point** (Lakitu's signs, "Wrong way", item warnings: check each at 4:3) |
| Name balloons | per-player layers, drawn in the cell's viewport | follow the cell | doc 73 step 5 (clamp into the cell) is shape-independent |
| 1-4 players' HUD | the game's 16:9 variants at their 832-layer positions | **at 21:9 / 32:9 the corners stay at the 16:9 spots** (1P at 32:9: the place sits a quarter in from the left edge, the lap and time near the centre) | for 1-4P above 16:9: corner controls move out with the layer edges, up to a centred 21:9 safe area (at 32:9 the HUD stays inside the middle 21:9, where the eyes are). Needs the 1-4P hook doc 71 A planned |

## 5. Menus and 2D screens

Captures (`MKW_BOOT_SECTION=54`, solo testing with 8 players through the menus, `MKW_CAPTURE_FRAMES`), 32:9 and 4:3:

![Menus at 32:9 and 4:3](images/74-menus.jpg)

What the game does [V]: its menu layouts are drawn in the same canvas, so they follow the window like the race:

- **Below 16:9 (4:3):** the layouts keep their width and gain empty bands above and below; the scanline backdrop
  fills them. Looks right.
- **Above 16:9 (21:9, 32:9):** the layouts stay in the middle 832 units (16:9). The backdrop fills the width, but
  the **top and bottom banners end at the 16:9 edges** (cut-off bars at 32:9), and the 3D models behind
  (the flag) are centred. The course intro and every 3D scene fill the width.
- **Our 8-player parts at 32:9:** on the drift page, players 5-8's Modern / Classic labels sit far left of their
  karts. `eight_view_layout.cpp` places parts in layout units (two side columns); one of its inputs follows the
  layer width and another doesn't [U, which one]. Fine at 4:3 (same frame).

Treatment [I]:

| Part | Below 16:9 | Above 16:9 |
|---|---|---|
| The game's menu layouts | as today (bands) | as today: a centred 16:9 frame. Stretching menus distorts them; moving their corners out leaves holes in hand-made panels |
| Banners (title bar, Back bar) and backdrops | as today | widen to the layer: scale the banner panes' x about the centre by `halfW / 416` (the divider already does this kind of thing per frame) |
| Our 8-player menu parts | as today | placed in the same centred 16:9 frame as the game's (fix the drift page at 32:9) |
| Race HUD 1-4P | as today | corners out to the edges, up to a centred 21:9 area (section 4) |
| F10 settings overlay | ImGui in window pixels at the OS scale (`aurora/lib/imgui.cpp`), independent of the game's shape | same; its "Picture" row is the new setting (section 6) |

## 6. The aspect setting

Today (`settings_overlay.cpp:1769`) [V]: **Aspect ratio 16:9 / 4:3** (which of the game's layout variants and which
reference shape Hor+ / Vert+ is measured from; applies at the next menu or race since Dec 9) and **Force aspect
ratio** (bars to keep exactly that shape). Window resizes are applied every frame without a reload.

Proposal [I]:

| Setting | Choices | Notes |
|---|---|---|
| Game layout | 16:9 (default) / 4:3 | today's "Aspect ratio", renamed: it picks the game's own layout variants. Next load, as now |
| Picture | **Fill the window** (default) / Up to 21:9 / 16:9 / 4:3 | replaces "Force aspect ratio": bars only beyond the chosen shape. "Up to 21:9" is the 32:9 player's choice for 1-4 players; the grids of section 2 make it unneeded at 5-12. Live (it is a surface size change, which already applies per frame) |

The field-of-view cap (section 3) and the HUD sizes (section 4) need no setting: they follow the cell. The HUD
size setting (doc 71 A) stays one factor on top.

**Fullscreen whose shape differs from the window [V].** The game reads the surface every frame
(`ApplyPendingMkwDynamicAspectSurface`), so borderless or exclusive fullscreen is simply a new surface shape; a TV
mode with non-square pixels (an odd scaler resolution) is the one case the game cannot see: it assumes square
pixels. "Picture: 16:9" with bars is the answer there [I].

## 7. Recommendation table

Grids per section 2, field of view per section 3 (Hor+ to 110°, then Vert-; Vert+ below 16:9), HUD per section 4
(the size factor; margins from the shorter side), menus per section 5.

| Players | Shape | Grid (cell shape) | Field of view | HUD | Menus |
|---|---|---|---|---|---|
| 1 | 4:3, 16:10 | full (1.33, 1.60) | Vert+ (today) | game's | game's; bars-free |
| 1 | 16:9 | full (1.78) | as today | game's | game's |
| 1 | 21:9 | full (2.37) | Hor+ (102°) | corners out to the edges (safe area = the window) | centred 16:9, wide backdrop |
| 1 | 32:9 | full (3.56) | **capped at 110° horizontal, Vert- beyond** | corners out to a centred 21:9 area | centred 16:9 |
| 2 | ≤ 16:9 | game's stacked (2.67-3.56) | as today [U: 2P vertical FOV not measured] | game's | game's |
| 2 | 21:9, 32:9 | **side by side 2x1** (1.19, 1.78) | Hor+ | 2P controls through `PlaceInCell` | centred 16:9 |
| 3-4 | ≤ 16:9 | game's 2x2 (1.33-1.78) | as today | game's (parity) | game's |
| 3-4 | 21:9 | 2x2 (2.37) | Hor+ (102°) | game's, corners move out with the cell | centred 16:9 |
| 3-4 | 32:9 | 2x2 (3.56) | capped at 110° | the game's HUD sits mid-cell today: corners out to each cell's edges; the "+" divider must span the full width (it stops at ±416 today) | centred 16:9 |
| 5-6 | all | 3x2 (0.89 at 4:3 ... 2.37 at 32:9) | Hor+, Vert+ below 16:9; no cap reached | size × the cell factor (0.92 at 4:3, 0.80 at 16:9, 0.98 at 32:9); smaller map below 16:9 | 8-player menus (two side columns) inside the centred 16:9 |
| 7-8 | all | 4x2 (0.67 at 4:3 ... 1.78 at 32:9) | as today | size × cell factor (0.83 / 0.72 / 0.83 / **1.00 = 4P size at 32:9**); STACK-first in cells under 1.2 for the user to compare | as 5-6 |
| 9 | ≤ 21:9 | 3x3 (1.33-2.37) | Hor+ (102° at 21:9) | size × cell factor; minimap meets the middle cells (solver: place 72-76%) -> map 0.40 as at 6 | as 5-6 |
| 9 | 32:9 | **5x2 + 1 TV** (1.42) | Hor+ | as 10 | as 5-6 |
| 10 | ≤ 21:9 | 4x3 + 2 TV (1.00-1.78) | Hor+ / Vert+ | size × cell factor | as 5-6 |
| 10 | 32:9 | **5x2** (1.42) | Hor+ | 5 columns: the middle column unmirrored (as 3x2's) | as 5-6 |
| 11-12 | ≤ 21:9 | 4x3 (+1 TV at 11) (1.00-1.78) | Hor+ / Vert+ | size × cell factor (0.72 at 4:3 and 21:9, 0.62 at 16:9) | as 5-6 |
| 11-12 | 32:9 | **6x2** (+1 TV at 11) (1.19) | Hor+ | size × cell factor (0.88) | as 5-6 |

"16:9" includes the user's 2560 × 1360 window (1.88: everything as at 16:9, cells 6% wider). TVs at odd sizes
fall in the row of their shape; the grid is chosen from the surface shape at race setup.

## 8. Changes, in order

| # | Change | Where | Size | Depends on |
|---|---|---|---|---|
| 1 | Every centred pop-up placed from the cell centre (the B22 fix's rule): Lakitu signs, wrong way, item warning, checked at 4:3 and 32:9 | `hud.part.h` | ~20 lines | H2 step 1 (part of its pane dump) |
| 2 | H2 margin from the cell's shorter side; size factor `sqrt(usable area ratio)` capped at 4P, as columns in `kGrids` (16:9 values kept) | doc 73's `SolveCell`, `kGrids` | ~25 lines on top of H2 | H2 step 2 |
| 3 | H2 arrangement order by cell shape (STACK first below ~1.2) as a test switch beside ROW, captures at 16:9 for the user | doc 73's grid table | ~10 lines | 2 |
| 4 | Captures at 4:3, 16:9, 21:9, 32:9 in H2's check (this doc's `capture.ps1` as a Launcher script: `-Shapes`) | `Launcher/` | ~80 lines | none |
| 5 | Grid by shape: `GridFor(count)` becomes `GridFor(count, surface shape)`; rows for 5x2 and 6x2 in `kGrids`; the choice made at race setup (the grid cannot change mid-race: cameras, banks and TV cells are per screen) | `screens.part.h` (`kGrids`, `GridFor`, `RaceGrid`), the race table's TV screens | ~40 lines | none (cells, dividers, scissors, HUD already come from `kGrids`) |
| 6 | 2 players side by side at 21:9 and wider: `CalcDimensions` count 2 with a 2x1 row (the game's own 2P HUD variants are for stacked screens: its controls go through `PlaceInCell` like 5-8's) | `screens.part.h`, `hud.part.h` (2P path) | ~60 lines + a playtest | 5 |
| 7 | Field-of-view cap per cell (hfov ≤ 110°), frustum included | `dynamic_aspect.cpp` or the camera / `GameScreen` projection hook; `ClipInfoMgr` frustum | ~60 lines, one new hook | none; full LocalBuild if a dispatch hook |
| 8 | "Picture" setting (Fill / up to 21:9 / 16:9 / 4:3), replacing "Force aspect ratio" | `settings_overlay.cpp`, `dynamic_aspect.cpp`, aurora viewport policy (a 21:9 letterbox policy) | ~50 lines + aurora ~20 | `settings_overlay.cpp` owner |
| 9 | 1-4P HUD corners out to a centred 21:9 safe area above 16:9 | the 1-4P HUD hook of doc 71 A | ~40 lines | doc 71 A's hook |
| 10 | Menus above 16:9: banners widened to the layer; 8-player menu parts in the centred 16:9 frame (drift page at 32:9); 4P divider across the full width at 32:9 | menu parts of `eight_view_*` (one owner), `divider.part.h` | ~40 lines | menu owner this round |

1-4 and 8-9 are independent of each other; 5-6 touch `screens.part.h` (one owner per round).

## 9. Risks

- **4-player parity.** Nothing above changes 1-4 players at 16:9: the grids, FOV cap (1.78 is far under it) and
  size factor (1.0) leave them as they are, and Visual-Check's 4P frames must stay identical. 1-4P change only at
  32:9 (FOV cap) and with the 21:9 HUD safe area (change 9), which are visible by design. Side-by-side 2P (change
  6) is a new layout for the game's 2P HUD: its variants were drawn for stacked screens [U].
- **The game's own 2D layouts.** They were drawn for 608 × 456 with 16:9 variants that only move corner items
  out to x ±416 (doc 71). Above 16:9 they stay inside the middle 832 units: fine for the race HUD (section 4's
  safe area turns it into a choice), and for menus a centred 16:9 frame is the safe answer (section 5). Below 16:9 (Vert+) the layouts get empty bands above and below
  and keep their size against the width.
- **Performance at 32:9.** Same EFB height, so the framebuffer doubles at the same multiplier (render size
  3755 × 1056 at 2x for 2400 × 675 against 1877 × 1056 at 16:9 [V, log]); at the user's 4x on a 5120 × 1440 monitor
  that is ~7500 × 2100, inside aurora's 8192 / 8K-pixel limits, but 8x clamps [E]. The wider views draw more of
  the course per cell: up to +60% horizontal field at 32:9 with 4x2 (93° vs 50° at 16:9) [E], which raises the
  GPU's work and the culling-surviving objects on the game thread [U, not measured: one MKW_PERF_STATS pair at
  12 screens 16:9 vs 32:9 belongs in change 5's check]. The FOV cap and the 5x2 / 6x2 grids keep the widest
  cells under 1.8 at 32:9, so the worst case is the 8-screen 4x2 (a 4P quadrant per cell, 8 times).
- **Mid-race window changes.** The grid is fixed at race setup (change 5); dragging a window from 16:9 to 32:9
  mid-race keeps the old grid with wider cells (FOV cap and HUD follow per frame). Acceptable [I].
- **Vert+ at 4:3 makes the HUD 25% smaller against the screen height.** By design (the HUD keeps its share of
  the width); the HUD size setting is the answer for a 4:3 TV.
