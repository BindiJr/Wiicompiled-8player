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

SUMMARY-PLACEHOLDER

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

CAPTURES-PLACEHOLDER

## 2. The cells the current grids give, per shape

CELLS-PLACEHOLDER

## 3. The 3D view per cell

FOV-PLACEHOLDER

## 4. HUD at each shape

HUD-PLACEHOLDER

## 5. Menus and 2D screens

MENUS-PLACEHOLDER

## 6. The aspect setting

SETTING-PLACEHOLDER

## 7. Recommendation table

TABLE-PLACEHOLDER

## 8. Changes, in order

CHANGES-PLACEHOLDER

## 9. Risks

RISKS-PLACEHOLDER
