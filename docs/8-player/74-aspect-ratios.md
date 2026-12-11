# 74 — Every window and display shape: grids, field of view, HUD and menus (design study, Dec 9, 2026)

**Status, checked Dec 10, 2026 (doc 79):** Built Dec 10 (section 11: the camera and grid changes). "Design only" below was true on Dec 9.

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
- **Camera readability (section 10):** MK8DX's 4x2 cells are the same shape as ours; its camera is higher,
  pitched down and much wider vertically. Captured with data-only mods: a higher camera shows the most road for
  the least change; a minimum of 64° across per cell (Vert+ in tall cells) shows the curve. Rule for 5-12 screens
  only, behind a switch, proven visual-only with Test-SimDiff.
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
| 1 | *(picture removed from the repo: 1 player, `74-race-1p.jpg`)* | 4:3 gains sky (Vert+). At 21:9 and 32:9 the view widens (102° / 123° across); at 32:9 the trees and kerbs at the edges are smeared. **The HUD stays at its 16:9 spots**: at 32:9 the place sits a quarter in from the left edge, time and lap near the centre. |
| 4 | *(picture removed from the repo: 4 players, `74-race-4p.jpg`)* | The game's 2x2. At 21:9 and 32:9 the game's own controls keep their 16:9 quadrant offsets: lap and place drift into the middle of each wide cell. **At 32:9 the "+" divider's horizontal line stops short of both screen edges** (the game's control is 832 units wide; our 4x2 extension doesn't run at 4P). |
| 6 | *(picture removed from the repo: 6 players, `74-race-6p.jpg`)* | 3x2 at every shape; the HUD follows the cell edges. Cells 0.89 (4:3) to 2.37 (32:9); 32:9 is the widest view that still looks natural. |
| 8 | *(picture removed from the repo: 8 players, `74-race-8p.jpg`)* | 4x2: tall cells at 4:3, square-ish at 16:9, a perfect 16:9 quadrant per cell at 32:9 (where the HUD, at its 16:9 size, looks small: the user's note). |
| 12 | *(picture removed from the repo: 12 players, `74-race-12p.jpg`)* | 4x3: 1.00 (4:3), 1.33 (16:9), **1.78 at 21:9: every cell a 16:9 picture**, 2.67 at 32:9 (long, low cells: the 6x2 case). |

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

*(picture removed from the repo: Menus at 32:9 and 4:3, `74-menus.jpg`)*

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

| Players | Shape | Grid (cell shape) | Field of view (camera: section 10) | HUD | Menus |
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

| 11 | Per-cell camera (section 10): minimum 64° across, height × 1.35 at 8-12 screens, switch `MKW_EIGHT_VIEW_CAMERA`; Test-SimDiff identical | a hook on `Kart::LoadCameraParam` (new file or `screens.part.h` neighbour) | ~50 lines, full LocalBuild | 5 (the grid known at load) |

1-4, 8-9 and 11 are independent of each other; 5-6 touch `screens.part.h` (one owner per round).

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

## 10. Camera readability per cell shape

Question (user, via the conductor, Dec 10): in small cells, especially tall ones, players can't tell where the
track goes. Does Mario Kart 8 Deluxe do something different with the camera, and what could we do?

### What MK8DX appears to do (the user's reference picture) [I, read from one screenshot]

*(picture removed from the repo: MK8DX 8-player reference, `74-mk8dx-8player-reference.jpg`)*

- **The same cell shape as ours:** a 4x2 grid of ~247 × 278 px cells (0.89), so the difference is the camera,
  not the grid.
- **Camera higher and pitched down:** the horizon sits ~25-35% from the cell's top (ours ~40-45%, with grandstand
  and sky above it); the road ahead fills roughly the lower 60% of the cell.
- **A wide vertical view:** buildings and pillars lean strongly toward the bottom (cells 1, 4, 6): the look of a
  wide vertical field of view (~75-85°, against our 55°) pointed down. In a 0.89 cell that is roughly 70-80°
  across, against our 50°.
- **Kart close and low:** the kart is larger in the frame than ours (about a quarter to a third of the cell's
  width), in the bottom third; the wide view keeps the road around it visible anyway.
- **HUD:** item circles in the top outer corner (mirrored by half), place in the bottom outer corner, coins and lap
  as one small line along the bottom edge; one shared map in the centre. Doc 73's anchors match this.

### What our game does in tall and narrow cells today [V]

The game's chase camera comes from `Race/Common.szs` `kartCameraParam.bin`: 36 tuples of **(vertical FOV,
distance, height, aim height)** (decoded for this study; the 55° every capture logs is one of its values, and the
mod captures below change it). The vertical FOV is fixed, so with Hor+ the horizontal view **shrinks with the
cell**: 86° in a 16:9 4P quadrant, **50° in a 4x2 cell at 16:9**, still 50° in 4x2 at 4:3 (Vert+ adds height, not
width: 70° tall), 69° in 4x3 at 16:9. A 50° view in a corner sees the road leave the frame within a kart length or two:
that is the "don't know where the track goes" feeling [I]. The camera height and distance are the 4P values in
every grid.

### Candidate tricks, captured [V]

Data-only mods (the tuples scaled in a copy of `Common.szs`, loaded with `MKW_MODS_DIR`; no game code), 8 screens,
headless M8 race on the second PC (Mark), race step 1500. The vertical FOV logged per run confirms each mod took
(55 -> 70°).

*(picture removed from the repo: Camera variants at 8 screens, `74-camera-8p-001500.jpg`)*

| Variant | Change | What it does in a 4x2 cell |
|---|---|---|
| today | 55° vertical | 50° across; kart large; horizon ~40% down; the corner cuts off the curve |
| **A: minimum horizontal view** | vertical FOV +15° (55 -> 70; in a 4x2 cell 50° -> 64° across, the 21:9 cell's view) | the curve and the kerbs on both sides show; karts smaller; more sky too |
| **B: higher camera** | height × 1.4 (aim point unchanged, so it pitches down) | the most road ahead for the least change: horizon higher, less grandstand, kart the same size |
| C: farther | distance, height and aim × 1.25 | smaller kart, a little more road; the least useful. **Its M8 race did not end in time on Mark [U]**: either a slow run or the camera reaching the simulation (some objects update only where a camera sees them); a reason to run Test-SimDiff on any camera change |
| **D: A + B** | 70° and height × 1.35 | closest to MK8DX's framing: wide, pitched down, the track ahead readable; the kart is smaller than MK8DX's (it pulls closer as well) |

Not captured (they need code): **a look-ahead yaw** (the camera turns a little into the corner: its aim point
leads by a share of the kart's yaw rate or of the route's curvature ahead; MKW's camera already swings on drifts,
this would add a lead on every turn), and **Vert+ only in tall cells** (A applies the wider view everywhere; the
rule below applies it per cell). How other split-screen racers handle narrow cells was not verifiable tonight
[U]; MK8DX is the one evidence.

### Rule [I]

One per-cell camera rule, in the 5-12 screen grids only (1-4 players keep the game's cameras unless the user opts
in), behind a switch to compare (`MKW_EIGHT_VIEW_CAMERA = off / fov / full`):

1. **Minimum horizontal view 64°** (the 21:9 4x2 cell's): where the cell's Hor+ view is narrower, widen the
   vertical FOV until it reaches 64° across (Vert+ per cell). Together with section 3's 110° cap, every cell then
   sees between 64° and 110° across.
2. **Camera height × 1.35 at 8-12 screens** (× 1.2 at 6), aim point kept: pitched down, more road.
3. **Look-ahead yaw** later, as its own test switch, if 1 + 2 are not enough at the TV.

How: scale the tuples per race at load (`Kart::LoadCameraParam`, PAL 0x80592718: one hook, the race's grid known
by then), so the camera code itself is untouched. **Visual-only must be proven**: Test-SimDiff identical with
the switch on (variant C's unfinished race is the warning), and the frustum used for culling follows the wider
view automatically (it is built from the same FOV).

Applied per shape (the camera column of section 7) [E, 55° base]:

| Grid | 4:3 | 16:9 | 21:9 | 32:9 |
|---|---|---|---|---|
| 3x2 (6) | 70° (Vert+ keeps the 16:9 width): none | 70°: none | 86°: none | 109°: none |
| 4x2 (7-8) | 50° -> vertical 86° (70° today) | 50° -> vertical 70° | 64°: none | 93°: none |
| 3x3 (9) | 86°: none | 86°: none | 102°: none | 5x2: 72°, none |
| 4x3 (10-12) | 69°: none | 69°: none | 86°: none | 6x2: 64°, none |
| height | × 1.35 at 8-12, × 1.2 at 6, every shape | | | |

## 11. Built: camera per cell, wide grids, dividers (Dec 10, 2026, branch `w/camera-grids`)

Task #6 from sections 3, 7 and 10. Built and checked on the second PC (Mark, its window 854 × 480, 16:9) during
this PC's quiet hours; the 32:9 captures and Test-SimDiff ran here after 05:00.

### What changed

| Piece | How | Where |
|---|---|---|
| **Camera per cell** | `kartCameraParam.bin` is found in memory when the race builds its karts (`Kart::Manager` ctor) and rewritten from a kept copy of the original for this race's cells: the 36 vertical FOVs scaled in tan so the rest view is at least **64° across at 5-12 screens** and at most **110° across in every race**; heights × **1.35 at 8-12 screens, × 1.2 at 6** (aim kept, so pitched down). The game's own camera code does the rest (speed widening, projection, culling). Log: `camera: 4x2 cells 0.91 wide, 8 screens: vertical 55.0 -> 68.8, across 64.0, height x1.35 (full, 1 table)` | `screens.part.h` (`ApplyRaceCamera`) |
| Switch | `MKW_EIGHT_VIEW_CAMERA = full` (default) / `fov` / `off` | `env_switches.cpp` |
| **Grids on 32:9-class windows** (wider than 2.9:1, taken at race setup) | 9-10 players **5x2** (one TV screen at 9), 11-12 **6x2** (one at 11); dividers drawn line by line. `MKW_EIGHT_VIEW_WIDE_GRIDS=0` keeps the 16:9 grids | `screens.part.h` (`kWideGrids`, `GridFor`, `TwelveGridScreens`) |
| **Dividers on wide windows** | the game's own 2-4 player "+" and our line-by-line grids: the horizontal line lengthened to the layer's width while it draws | `divider.part.h` (`WidenGameDivider`, `DrawGridDividers`) |
| Culling log | `MKW_EIGHT_VIEW_CAMERALOG=1`: the frustum table, the cameras, and an object count (below) | `detail_culling.part.h` |
| Switch table | `MKW_EIGHT_VIEW_HUDLOG` was out of order (the table's search missed it: "switch table out of order" in every log) | `env_switches.cpp` |

The view's shape uses canvas units: each camera projects with its cell's canvas width / height (`GameScreen` +8 /
+12: 208.3 × 228 in a 4x2 cell at 16:9), and the 16:9 canvas is 832 units, 2.6% wider than the picture.

**Not done: 2 players side by side from 21:9.** The game's 2-player HUD is laid out for stacked screens; a side by
side split needs the 2P HUD placed per cell (H2's work), so it stays a follow-up (doc 40).

### Captures (16:9, Mark; same build, `MKW_EIGHT_VIEW_CAMERA=off` vs default)

*(picture removed from the repo: 8 screens before / after, `74-camera-8p-before-after.jpg`)*

*(picture removed from the repo: 12 screens before / after, `74-camera-12p-before-after.jpg`)*

8 screens: 50° -> 64° across and pitched down: the curve and the road ahead show in every cell. 12 screens: the
4x3 cells already see 71° across, so only the height changes.

### Captures at 32:9 (this PC, 2400 × 675, build a2ed2585; "off" = `MKW_EIGHT_VIEW_CAMERA=off` and `MKW_EIGHT_VIEW_WIDE_GRIDS=0`)

*(picture removed from the repo: 8 screens at 32:9, `74-wide-8.jpg`)*

*(picture removed from the repo: 12 screens at 32:9: 4x3 before, 6x2 after, `74-wide-12.jpg`)*

*(picture removed from the repo: 9 players in 5x2 with a TV screen; 4 players with the divider across the width, `74-wide-9-4.jpg`)*

- 8 screens: the cells are 16:9 quadrants (93° across), so the minimum doesn't apply; the camera is higher.
- 12 screens: 4x3's long, low cells (2.67) become **6x2** (1.19, 64° across); dividers line by line.
- 9 players: **5x2** with the tenth cell a TV screen (the game's spectator camera); the minimap sits on the
  middle column's edge.
- 4 players: the game's "+" now spans the width, and the **110° cap** takes out the smeared edges the doc 74
  section 1 capture showed (123° across before).

### The culling frustum against the cell (item d) [V]

Read from the frustum table (`ClipInfoMgr` +0x1C → 96 bytes a screen: eye position, near, then six unit normals)
in three runs (8 screens at 68.8°, 12 at 55°, battle at 57.1°): the angle between the top and bottom planes is
180° − 2·fovy and between the left and right planes 180° − 2·atan(tan(fovy) · aspect), to the tenth of a degree
in all three. **The game culls with tan(fovy) where the view uses tan(fovy / 2)**: the culling volume is twice
the view's angle each way (about 2.6× wider in tan at 55°). So:

- **No pop-in** from the wider view or from Vert+ at 4:3 (the volume follows the camera's own FOV and aspect, and
  stays 2.6× wider until a cell is ~2.7× taller than 16:9). Checked: the same deterministic frame drawn with the
  game's culling and with nothing culled (`MKW_EIGHT_VIEW_CULL=0`) differs only in the karts' particles and wheel
  animation (run-to-run), nothing at any cell's edge.
- **Objects drawn for nothing (corrected Dec 10, B28 on `w/cull-view`):** the "inside the view" column first
  printed here (18 of 26 at 8 screens, 6 of 22 at 12, "30-70% off view") came from a plane model that misread the
  frustum's orientation (it rebuilt one forward axis from all four normals; with the pairs taken apart, it still put
  player 1's own kart outside screen 0). It is withdrawn. The working measure asks the game itself: one extra
  `ClipInfoMgr::Update` pass with each camera's FOV narrowed to the real view + 10%, before the game's own passes.
  Model draws per frame the game's culling keeps, and how many are outside their cell's view (headless, Luigi
  Circuit, deterministic, 600-frame windows):

| Screens | Draws per frame (game's culling) | Outside the view + 10% |
|---|---|---|
| 8 (4x2, camera 68.8°) | 674-767 | 115-205 (17-30%) |
| 12 (4x3, 55°) | 1008-1011 | 136-141 (13-14%) |

  B28 (`MKW_EIGHT_VIEW_CULL_VIEW=1`) skips those draws, drawing only; the game's flags, which gate updates, are
  untouched. Frames with it on are pixel-identical to off at 8 and 12 screens; Test-SimDiff passes with it on at 8 screens
  (2262 ticks) and 12 screens (2811 ticks). Timing:
  doc 40 P16 (tonight's quiet window).

### Checks

**Test-SimDiff PASS** on Mark (`Remote-Build.ps1 -Script Test-SimDiff.ps1`, build 311fe214): 8-view with the camera
on (default `full`: 68.8° vertical, height × 1.35) races identically to the game's own 4-player race, "on = off over
2811 ticks". The FOV and height changes reach only the camera. (Section 10's variant C also changed the distance, which
this build doesn't; why its race didn't finish on Mark is still not known.)
M8, M12, B8 PASS on Mark with the camera on (and M8, M12 again for the captures and counts). After merging main
b73914e5 (b29771ed), on this PC: **M8, M12, B8 PASS; Test-SimDiff PASS** again (on = on2 = off over 2811 ticks;
the script notes one random draw made only in the 4-player run at tick 680, with no effect on any racer). One B8 on
Mark at 03:16 timed out with frames of ~440 ms while Mark was loaded; it passed here in 55 s.

