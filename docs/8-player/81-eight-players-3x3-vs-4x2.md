# 81 — 8 players at 16:9: 4x2 or 3x3 with a TV screen? (L2, Dec 10, 2026)

**Question (doc 40 L2, from Codex's doc 80):** on an ordinary 16:9 screen, is the 4x2 grid the best default for 8
players, or would 3x3 (8 player cells plus one TV screen) read better? Test switch for the comparison:
`MKW_EIGHT_VIEW_EIGHT_3X3=1` (branch `w/l2-3x3`, 7c0b8b75; nothing changes without it).

## Side by side (1920 × 1080 window, race step 1500, same race)

Game pictures are not kept in the repo (doc 79 D4). They are on the PC in
`D:\mariokart_8_player\session-notes\l2-3x3-vs-4x2\`: `sheet.html` (this page with the pictures, for the user) and
`81-0x08.jpg` (Luigi Circuit), `81-0x06.jpg` (DK Summit), `81-0x0A.jpg` (Moonview Highway), `81-0x05.jpg` (Coconut
Mall), each 4x2 on the left and 3x3 on the right.

## The numbers

| | 4x2 (today) | 3x3 + TV screen |
|---|---|---|
| Cell at 1920 × 1080 | 480 × 540 px (taller than wide, 0.89) | 640 × 360 px (16:9) |
| Cell at 2560 × 1440 | 640 × 720 px | 853 × 480 px |
| Pixels per player | 100% | 89% |
| View across / up (the per-cell camera rule) | 64° / 69° (widened from the game's 50° by the rule) | 87° / 55° (the game's own 16:9 view) |
| Camera height | 1.35× | 1.35× |
| HUD size (share of the 4-player size) | 0.72 | 0.66 |
| Shared minimap | where the 4 middle cells meet | over the middle cell (player 5's view) |
| Ninth cell | none | TV screen (the director's camera, no HUD) |
| Game thread per frame, median (one 8-player run each; not a timing run) | Luigi 9.7, DK 9.4, Moonview 11.0, Coconut 9.8 ms | 10.7, 11.0, 11.7, 11.2 ms (+0.7 to +1.6) |

Timed on the second PC (Mark), Luigi Circuit, 8 players, alternating 4x2 then 3x3 (pass/fail slot, not the
timing slot): pair 1, game thread median **7.61 ms (4x2) against 8.55 ms (3x3), +0.94 ms**. Pair 2 pending.

## What the pictures show

- **3x3 sees much more of the track to the sides** (87° against 64°): every cell looks like a small 4-player
  quadrant, and corners and the road ahead read better. This is the "where does the track go" problem, solved by the
  shape of the cell rather than by the camera.
- **4x2 has the bigger picture per player** (12% more pixels) and taller cells; karts and the HUD are a bit larger.
- **3x3's minimap covers part of player 5's view** in the middle cell. Moving it into the TV cell would be the fix if
  3x3 is kept (not done here).
- **Cost:** one more camera (the TV screen) and wider views: about 1 ms more game-thread time per frame, well inside
  60 fps on this PC; frame times were measured on single runs, not timed pairs.

## Recommendation

Keep **4x2 as the default** (Mario Kart 8 Deluxe's split, bigger pictures, no shared minimap over a player, the
layout already playtested), and offer **3x3 + TV screen as an option** for 8 players ("Wide view"), because it
gives every player a normal 16:9 view of the track. Try both on the event TV before deciding; if the group prefers
3x3, it can become the 16:9 default and 4x2 stays the 32:9 layout (doc 74: 4x2 cells are exact 16:9 quadrants there).
Making it an option needs: the setting (`settings_overlay.cpp` owner), the minimap moved into the TV cell, and a
check of the 9-cell HUD sizes for 8 players.

Captures: headless, deterministic boot races (`MKW_RACE_DETERMINISTIC`, 4 local players + 4 CPU-driven pads), build
of main 7b96c503 plus the switch (7c0b8b75); course ids 0x08 / 0x06 / 0x0A / 0x05. 2560 × 1440 sizes are the same layout scaled.
