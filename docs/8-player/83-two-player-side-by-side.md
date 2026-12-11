# 83 — 2 players side by side (L3, Dec 11, 2026)

**Request (user, via the conductor; someone at an event asked for it):** a side-by-side 2-player split, two tall
screens left and right, as a switch. The game's own 2-player split is top/bottom. Layout reference: Mario Kart 8
Deluxe's vertical 2-player split (layout only).

**Switch:** `MKW_TWO_PLAYER_VERTICAL=1` (off by default; branch `w/two-player-vertical`). It applies to the game's own
2-player race (the normal 2-player menus and the `--race-players=2` boot race). It does nothing in an 8-view race (the
M2 check, which races 2 players plus 2 watched screens in the game's 2x2).

## What it does

| Part | Side by side | How |
|---|---|---|
| Screens | two tall halves, left and right, on whole EFB columns (304 + 304) | `GameScreen::CalcDimensions` for 2 screens (`screens.part.h`) |
| 3D view | the per-cell camera rule (doc 74 s10/s11): the halves are 0.91 wide, so the view is widened to 64° across (vertical 55° → 68.8°), like the 8-screen 4x2 cells; at 21:9 (1.17 wide) the same minimum | `ApplyRaceCamera` (the 2x1 grid) |
| HUD | each player's place, lap counter and item window keep their offset from the nearest corner of their half, now in the tall half; player 2 mirrors player 1 (outer edges stay outer); same size as the game's 2-player HUD (same area per player), times the HUD size setting; countdown and FINISH! centred in each half | `LayoutTwoVertical` (`hud.part.h`), in the 1-4 player HUD draw used by the HUD size setting |
| Divider | the game's own "+" drawn with only its vertical line, at full height | `DrawTwoVerticalDivider` (`divider.part.h`) |
| Minimap | **shared, on the divider**, its centre 30% of the height above the bottom (the game's map can be placed there; it keeps the racers' icons on it) | `LayoutTwoVertical` |

So: the per-grid HUD **solver** (doc 73, H2) is not used here. It runs on the 8-view HUD page; the 2-player race keeps
the game's 2-player page, so its controls are moved by the same corner-anchor rule the HUD size setting uses. Result
differs from MK8DX in one way: the game puts the place in the bottom outer corner and the lap counter at the top
(MK8DX: coins and lap bottom-left, place bottom-right). Moving to MK8DX's arrangement means running these controls
through the solver's anchors; a follow-up if wanted.

## Captures

Pictures are not kept in the repo (doc 79 D4); they are in
`D:\\mariokart_8_player\\session-notes\\l3-two-player-side-by-side\\`. Headless boot races on the second PC, 16:9
(1920 × 1080) and 21:9 (1680 × 720), Luigi Circuit, DK Summit, Moonview Highway, race step 1500.

Files: `83-<course>-<shape>.jpg` (top/bottom left, side by side right) and `83-camera-cap-fix.jpg`. The top/bottom
pictures except DK Summit at 16:9 were taken before the camera-cap fix below, so their view is slightly narrowed (110°
instead of the game's 123° at 16:9); they are labelled so.

What they show: two tall views with the wider 64° view (no stretching), the place in each half's outer bottom corner,
the lap counters at the top on the divider side, one minimap on the divider near the bottom with the racers' icons,
a single vertical divider. At 21:9 the halves are 1.17 wide and look like ordinary 4-player quadrants.

## Frame times

Single runs on the second PC while its other slot was busy, so only a rough note: game thread median 2.9-5.2 ms in
both layouts on these three courses; nothing to choose between them (each player's view covers the same area in
both).

## Found on the way: the camera cap narrowed the game's own 2-player view

Task #6's 110° cap (doc 74 s11) applied to the game's own top/bottom 2-player race at 16:9: its halves are 3.65 wide,
so the view went from 123° across to 110° (vertical 55° → 42.7°), against the rule that 1-4 players keep the game's
cameras. Fixed on this branch (136cbcef): the cap never narrows a view below what the same cells show on a 16:9
window, so 16:9 and narrower windows are untouched and only wider ones are held at the larger of 110° and that 16:9
view (the 1-player race at 32:9: still 110°).

## Checks

- M2 PASS with the switch off and on (the switch does not reach the 8-view M2 race; it applies to the plain 2-player
  race, which the captures cover).
- Side by side: the switch's race ran on all three courses at both shapes with no errors.
