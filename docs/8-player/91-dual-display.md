# 91. Players split across two displays (L5 prototype)

December 12, 2026. Branch `w/dual-display` (main and aurora). Opt-in switch `MKW_DUAL_DISPLAY=1`, off by default,
Windows desktop, SDR. Builds on the L4 mirror window (doc 86).

## What it does

A 5-12 player race is split across two displays so each player gets a bigger view:

- **One double-wide image, two windows.** While a split race runs, aurora renders a frame twice the player window's
  width: two window-shaped halves side by side (32:9 for 16:9 windows). The player window shows the left half; the
  mirror window, which this switch opens, shows the right half. It goes on another display when there is one. Each
  half fills its window as an ordinary 16:9 picture. No second simulation, no second world render, one GPU device.
- **Who goes where:** screens 1 to N/2 on the left display, N/2+1 to N on the right, row by row within each half.
- **Grids:** 9-12 players always get 12 screens in 6x2, which is **3x2 per display**. With 9-11 players the extra
  screens are TV screens; they come last, so they all land on the right display (11 players: 5 + 1 TV there). 5-8
  players get 8 screens in 4x2, **2x2 per display**. The six-screen 3x2 switch is ignored under dual display
  (3 columns don't split in two). 2-4 players keep the game's own layouts and are not split.
- **Menus, loading, results:** the double-wide canvas is on only from race setup (`Activate`) to race exit
  (`Deactivate`). Everything else is the normal single image, and the mirror shows it whole (both displays the
  same, as with L4).
- HUD, name balloons and dividers are per cell as before. The grid line on the seam is at the edge of both displays.
- **One minimap per display** (user's pick, Dec 12, 2026): the shared controls (minimap and its icons, battle timer,
  team score) are drawn twice, each copy centred in one display's half the way a single screen centres them, and
  clipped to that half. Same size as the grid's single map (the 6x2 / 4x2 rows' map and topCentre scales).

## How it is built

| Part | Where | What |
|---|---|---|
| Switch, grids, order | `runtime/src/hle/eight_view/screens.part.h` | `DualDisplay()`; `WideGrids()` forced on; `TwelveGridScreens` 12 always; `CellAt` half-major order; `AuroraSetDualCanvas` on at `Activate`, off at `Deactivate` |
| Canvas | `aurora-main/lib/window.cpp`, `GXAurora.cpp/.h` | `set_dual_canvas`: `frame_buffer_size` doubles the window width and shown aspect (render target 2W x H); `AuroraGetSurfaceSize` reports the double width, so the game's canvas (dynamic aspect, EGG screen records) follows it at the next frame boundary |
| Left half | `aurora-main/lib/aurora.cpp` | when the present source is double-wide (`mirror::is_split_source`), the player window presents a copy of its left half; the rest of the present path (resample, upscale, brightness, capture, probes) is unchanged |
| Map per display | `hud.part.h` (`DrawSharedHud`), `hud_layout.part.h` (`GatherObstacles`) | the shared panes are moved +-halfW/2 and drawn once per half under a half-wide scissor; the HUD solver's map and top-centre obstacles are doubled the same way |
| Right half | `aurora-main/lib/mirror.cpp/.hpp` | `MKW_DUAL_DISPLAY=1` also opens the mirror; `Frame::rightHalf` makes it present the right half; `half_of` copies a half (one `CopyTextureToTexture` per half per frame) |

F7 and `MKW_CAPTURE_STEPS` captures of the player window save the whole double-wide frame; `-mirror.bmp` is the
right display as shown.

## Checks (Dec 12, this PC, dev build)

- Full LocalBuild: pass.
- Switch off: M8 PASS (83 s), M12 PASS (72 s).
- Switch on: M12 PASS (66 s), M8 PASS (85 s).
- Pictures (shared notes, `dual-display/`): `12p-step001200.png` (the whole 12-player frame, 6x2: players 1-6 left
  in 3x2, 7-12 right), `12p-step001200-mirror.png` (the right display); same for 8 players (2x2 a side) and other
  steps. HUD colours confirm the order (P1 yellow, P2 blue, P3 pink, P4 green on the left).

**Map per display (branch `w/dual-display-map`, Dec 12):** switch on: M12 PASS, M8 PASS, B8 PASS (battle timer and
team score). Switch off: M8 PASS, M12 PASS. Visual-Check (deterministic race) against a build of the merge
`2d34338`, switch off: 8 screens 7/7 steps identical, 12 screens 7/7 identical (max channel difference 0). Pictures
in the shared notes, `dual-display/map/` (`12p-`, `8p-`, `b8-` frames, whole frame and `-mirror` right display):
a whole map at the centre of each display, and the battle timer and team score at the top centre of each.

## Timing, 12 screens, switch off vs on

Bench-Race, 3 alternating pairs, headless, 60 fps, Timing slot, undisturbed runs only. Window 2560x1417.

**With the user's MergePlay settings (resolution x4, MSAA 4x, per-pixel lighting):** render 3816x2112 off, 7631x2112 on.

| | game busy (median) | render worker | gx-end wait | fps |
|---|---|---|---|---|
| off | 11.14 ms | 11.44 ms | 0.30 ms | 60.0 |
| on | 11.17 ms | 30.17 ms | 14.03 ms | 33.1 |

The game thread does not change. The render worker (GPU-bound) goes from 11.4 to 30.2 ms per frame: the doubled
pixel count at x4 supersampling with 4x MSAA is about 16 M samples x 4, and the frame rate falls to 33. The mirror's
own work is 0.30 ms per frame (acquire 0.01, encode+submit 0.14). **At these settings dual display is not playable.**

**With resolution Auto (one pixel per window pixel; MSAA 4x and lighting as above):** render 2695x1641 off,
5389x1641 on.

| | game busy (median) | render worker | gx-end wait | fps |
|---|---|---|---|---|
| off | 11.06 ms | 11.38 ms | 0.33 ms | 59.99 |
| on | 10.91 ms | 12.47 ms | 0.38 ms | 59.98 |

Game busy: no change (noise). Render worker: +1.1 ms per frame for twice the pixels, with about 4 ms to spare under
16.67. **At Auto, dual display holds 60 fps at 12 screens on this PC (RTX-class GPU).** So the rule for an event:
dual display with resolution Auto (or x1-x2), not x4. A GPU-bound budget check on the event PC (Mark, RTX 3070) is
still to do. The `DualDisplay` test folder is left at resolution Auto.

## Not done, not tested

- **A real second display.** This PC has one; all runs were headless (the mirror hidden). Which display the mirror
  opens on, fullscreen on the second display, and two displays at different refresh rates are untested.
- The per-display map keeps the grid's map scale (0.55 of the 4-player size at 6x2 and 4x2). A 3x2 display in the
  single-screen six-screen layout uses 0.40; whether the dual map should be smaller is for the user's playtest.
- Odd player counts are not balanced: TV screens fill the right display's last cells.
- 2-4 players are not split. 6 players with the six-screen switch race in 4x2 instead of 3x2.
- Interpolation (120 fps) with dual display, vsync/FIFO, MetalFX, battle and Coin Runners, results screens after a
  split race (they are single-image by design), RmlUI screens: not checked.
- Present interval traces (p99 etc.) were not taken; only the Bench-Race means above.
- No settings menu entry; switch only.
