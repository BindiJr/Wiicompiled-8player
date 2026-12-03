# 21. Six-screen layout (3×2) and the TV camera screen (Dec 1, 2026)

Part of the [8-player research notes](README.md). Code: [eight_view_mode.cpp](../../runtime/src/hle/eight_view_mode.cpp)
(search for "Grid", `IsTvScreen` and `SixScreens`).

**Switch:** on by default since the user's playtest (Dec 3, 2026). `[eight_player] six_screen = false` in
`Config.toml` (the F10 bar has it too) or `MKW_EIGHT_VIEW_SIX=0` turns it off: every race then gets the layout it had
before (4×2 for 5–8 players, every extra screen with a chase camera).

## What changes

| Players | Before | With the switch |
| --- | --- | --- |
| 5 | 4×2, screens 6–8 follow CPUs with a chase camera | **3×2**, screen 6 is a TV camera |
| 6 | 4×2, screens 7–8 follow CPUs | **3×2**, no spare screen |
| 7 | 4×2, screen 8 follows a CPU | 4×2, screen 8 is a TV camera |
| 8 | 4×2 | unchanged |

The models are Mario Kart 8 Deluxe's 6-player 3×2 split and MKWii's own 3-player mode, where the 4th quadrant
shows the race through the automatic TV camera.

## How the game does its 3-player 4th screen (checked in the recompiled code)

- **Who gets the screen.** The routine that hands out screens (USA `0x8052A9A0`, called from
  `Racedata::InitRace`) first gives each local racer the next screen. If fewer screens were handed out than the
  screen count (4 in a 3-player race), it walks racers 0–11 in order and gives the next screen to the first one
  that is present (type ≠ 5) and has no screen: racer `+0x5` = screen, `hudPlayerIds[screen]` = racer. That is the
  rule `PickSpectated` already uses by default, so the TV screen is built for the same racer the game would pick.
- **Its camera.** `RaceCamera::Update` asks the Racedata helper PAL `0x80531FC8` (USA `0x8052D480`) per screen.
  It returns 1 ("automatic camera") when `settings.cameraMode` (racedata `+0xB74`) is 1 or 2–4, when
  `hudPlayerIds[screen]` is negative, or when that racer's type is neither local (0) nor 3. For a CPU on the
  screen it returns 1, and the camera becomes `AutoCameraMoverRace`, which cuts between the course's fixed
  cameras (KMP `CAME`) like the replay TV view. Our hook used to force 0 (chase camera) for every extra screen.
  With the switch, the TV screen keeps the game's own answer.
- **Its racer.** The automatic camera itself only follows one kart: `AutoCameraMoverRace::vf_0x10` (USA `0x805A060C`)
  follows the kart `RaceCamera::Update` (USA `0x80597198`) pushes into it every frame from the camera's racer
  index (`RaceCamera +0x9C`, s8, written only by the constructor). In the 3-player race `RaceCameraMgr::__ct`
  (USA `0x8059D430`) builds three extra TV cameras for screen 4, one on each human (`hudPlayerIds[0..2]`), and
  USA `0x8059E3F8` (from `Kart::Manager::Update`) switches the screen to the next one every 600 frames (10 s),
  starting with player 1. That mode is on only when 3 local players race on 4 screens (manager `+0x26`), and its
  indices are hard-wired to screen 3, so it can't be reused. **Ours:** `RotateTvCamera` (in `EightViewRaceTick`)
  writes the next player's racer index into the TV screen's camera `+0x9C` every 600 race steps, cycling through
  every player (1–5 or 1–7), starting with player 1. `hudPlayerIds[tv]` keeps the CPU the screen was built for.
  That plain rotation is now the fallback (`MKW_EIGHT_VIEW_TV_DIRECTOR=0`). By default a small director picks
  the racer instead (close fights, airtime for every human, shots of 4–15 s): see
  [22. TV director](22-tv-director-ideas.md).
- **Its HUD.** `Pages::RaceHUD` builds per-player controls (rank, lap, item window, countdown) in a loop over
  the *local* player count, so a 3-player race has none for slot 3: the TV quadrant shows only the picture and
  the shared layer (the minimap). There is no Lakitu for it either: `Lakitu::Manager::CreatePlayers` only makes
  one for a local racer's kart.

## Screen count rule

`ScreensFor(locals)`: 4 for 2 local players; with the switch and a 5- or 6-player pick, **6**; otherwise 8.
Players 5–N always sit on screens 4…N−1; a spare screen (5 players on 6 screens, 7 players on 8) goes to the next
racer by the game's rule, and is the TV screen. `PadSlotCount` now reads the player pick through
`EightViewMenuPlayers()`, so the `MKW_TEST_MENU_PLAYERS` test boot gives the same count as the menu buttons.

`GameScreen::CalcDimensions` (PAL `0x80566E38`) gets a 3×2 case for a count of 6, made the same way as the 4×2
one: the full-screen size from the game's own count-1 layout, divided into cells.

## Cell sizes and camera aspect

| Grid | Cell (fraction of the screen) | Cell aspect at 16:9 | at 4:3 |
| --- | --- | --- | --- |
| 4×2 | ¼ × ½ | 0.89 (portrait) | 0.67 |
| 3×2 | ⅓ × ½ | **1.19** | 0.89 |
| 2×2 (game) | ½ × ½ | 1.78 | 1.33 |

The game derives each camera's projection and each per-player HUD layer's extent from its `GameScreen`'s width
and height, as it already does for the 4×2 cells, so the 3×2 cameras get the 1.19 aspect with nothing else
changed. A 3×2 cell is 33% wider than a 4×2 cell at the same height, which is the main reason for the layout: the
picture is much less cramped for 5 and 6 players.

## Screen order and colours

Screens fill row by row: column = screen mod columns, row = screen ÷ columns.

```
3×2:  P1 P2 P3        4×2:  P1 P2 P3 P4
      P4 P5 P6/TV           P5 P6 P7 P8/TV
```

Player colours belong to the player, not the cell, so they stay as they are (P1–P4 the game's yellow, blue,
red/pink, green; P5–P8 purple, brown, teal, silver, [11-player-colours.md](11-player-colours.md)). In 3×2 that
puts green under yellow, purple under blue and brown under red: each pair is distinct by hue. The TV screen has no
HUD and so no colour.

## HUD

Everything is placed from one grid description (`Grid`: columns, rows; cell rectangles in layout units).

- **Scale.** A cell is `2 / columns` of a 4-player quadrant's width: 0.5 in 4×2, 0.667 in 3×2. Positions move
  by that factor. Rank, lap and item are drawn at 0.62 of their 4-player size in 4×2 (unchanged) and **0.72** in
  3×2. Margins from the cell edge (rank 86/61, lap 91/66, item 70 units, from the 4-player layout) are scaled
  by the cell factor, as before.
- **Side.** 4×2 (unchanged): rank, lap and item on the cell's outer side. 3×2: on the left side in every cell
  (item top-left, rank and lap bottom-left), as the user asked after the first playtest.
- **Minimap.** At the screen centre, as in MK8DX's split screens: 0.55 of the 4-player size in 4×2 (unchanged),
  0.5 in 3×2. (A first version moved it into the TV cell; the user preferred the centre.)
- **Clipping.** Each cell's HUD draw is scissored to its cell rectangle from the grid (it was `¼ × ½`).
- **Divider.** The game's `+` divider control is drawn shifted so a vertical line falls on every column
  border: in 4×2 at ±¼ of the screen (unchanged), in 3×2 on the two column edges, with the game's own
  centre line hidden for that draw (3 columns have no centre border). The horizontal line is the game's own.
  All lines are the game's 4 px black bar (06-eight-view-mode.md, "Which lines show").
- **Column edges on whole EFB units (Dec 3, 2026).** The screen fields `GameScreen::CalcDimensions` writes are in
  an 880-unit canvas that the game scales to the 608-unit EFB, keeping x's fraction but cutting the width to
  whole units. Equal 293.33-unit columns became 202 units wide at x 202.67 and 405.33, so the whole-unit scissors
  left uncovered strips: black bars 4 and 7 px wide at 2560 px (thicker than the 4 px divider, and different from
  each other) and a 4 px strip at the right edge. The columns now start on whole EFB units (0, 203, 405; 203,
  202 and 203 wide), placed through the canvas with a small margin so the game's rounding lands on them
  (`CellEdge` in eight_view_mode.cpp, also used for the per-cell HUD and wipe scissors and the divider positions).
  The cells now meet exactly, and each border is just the divider. Because the 3×2 edges fall between
  pixels, the 6-screen bars have slightly softer edges than the 4- and 8-screen ones (3 solid pixels and two
  partial ones instead of 4 solid).
- **TV screen.** No per-player controls are built for it (the HUD's local count is raised to the player count,
  not the screen count), no borrowed countdown, no name balloons layer of its own, and no Lakitu.
- **Black-screen wipe** (fall-off / respawn), already redrawn per cell for players 5–8: cell size from the grid.

## Things that assumed 4 or 8 screens (all checked)

| Place | Assumption | With 6 screens |
| --- | --- | --- |
| `CalcDimensions` | 8 → 4×2 | 6 → 3×2 |
| `DrawSharedHud`, `PlaceOuterEdge`, wipe redraw | `screen & 3`, `screen >> 2`, `/ 4` | grid column/row and cell size |
| `HudForSpectators`, `RendererRaceUIOrtho::Draw`, colours, reconnect icon, item-sound bank | `screens == 8` | `screens > 4` |
| Stereo of 3D sounds (`UpdateAmbientParam` fold), item and per-player pans, ambience | left = columns 1–2 of 4 | by column: in 3×2 left, middle (both sides, 0 pan), right |
| Extra 3D listeners (`UpdatePlayerMatrix`, listener relink, priority) | exactly 4 extra | `screens − 4` extra (2 for 6 screens) |
| Clip info (`ClipInfoMgr::Update` second pass), `ModelDirector` screen bits, shadows | screens 4–7 | already loop to `screens`; 4–5 only |
| Lakitu screen bits (`0x10000 << screen`), holder | screens 4–7 | already per screen; the TV screen is left out |
| Model culling for far karts (`SetAllScnOptionsFromClipInfo`) | spectator bits `0xF0` | mask from the screen count (already `(1 << screens) − 1`) |
| `PadSlotCount` | menu pick only | also the test pick |
| Race end (`EightViewSpectatorsFinished`), results rows, minimap cones, name-balloon colours | every extra screen's racer is a player | TV racer excluded. Results rows: the game colours a row by the racer's screen, so the TV racer's row is filled with its screen hidden (−1), as a plain CPU row (it showed a blue player highlight in the first test) |
| Test boot (`MKW_TEST_MENU_PLAYERS=5..8`) | the mode was only switched on by the menu buttons, so test boots raced in the plain 4-player split | `Enabled()` and `PadsForSpectators()` also read the test pick |

## Not done / to check in the playtest

- HUD sizes and the minimap scale and place in 3×2 were set from the numbers above, not by eye in a real window.
- The reconnect screen's icon is the 4×2 grid icon in a 6-screen race too.
- The TV camera's cuts are the game's (course cameras); if a course has few `CAME` entries the TV screen may sit
  on one shot for a while, as in the 3-player game.

## Test runs (Dec 1, 2026, build `SixTest`, deployed to Experiment)

Menu route with virtual pads (`MKW_TEST_MENU_PLAYERS=N`, `MKW_BOOT_SECTION=54`, `MKW_TEST_PADS` joining and picking
for N players, `MKW_TEST_END_RACE=45`), windowed. `--headless` doesn't get through the menus, so these ran in a window.

| Players | Result |
| --- | --- |
| 5 | 3×2, screens 1–5 players (5 local from the build), screen 6 TV with the game's automatic camera. Rotation, then the TV director, cut between players. Results: only the 5 players' rows highlighted, the TV racer's row plain. 2 extra 3D listeners. Three races in a row, no fault. |
| 6 | 3×2, no TV screen, 6 HUD slots, 2 spectator Lakitus, 60 fps (auto). |
| 7 | 4×2, screen 8 TV, no HUD and no Lakitu there, minimap at the centre. |

The test pick now switches the mode on by itself (before, a test boot raced in the plain 4-player split at 30 fps).
To play it: any launch (it is on by default since Dec 3; `Play-8View-Six.cmd` predates that).
The fix for the minimap icons peeking out before the start was built but not checked on screen.

**Regression on the combined build (Dec 3, 2026, `SixTest`):** 5, 6, 7 and 8 players through the menus, three
races in a row each (race, results, Next Race): no fault, no guard report.

## Battle timer and team score in the grid (Dec 3, 2026)

User playtest: at 6 and 8 screens the battle timer (`CtrlRaceTime_4`, one shared control at the top centre, at
0.9 of its 4-player size) ran across the top row's cells and over the item windows there; the team score
(`total_point_4`, the "1–2" under it) likewise. `DrawSharedHud` now shrinks both about the top centre in the grid
(`IsTopCentreShared`, `TopCentreScale`: 0.55 in 4×2, 0.6 in 3×2): same centre, same share of the way down from the
top edge. In 3×2 the middle cell's item window, which sits right under them, moves down 100 quadrant units while
either is visible (`g_topCentreShown`). Checked in 8- and 6-screen balloon battles (`--race-battle=balloon`):
timer and score small and centred; the moved item window was not seen holding an item yet.
