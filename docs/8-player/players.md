# For players

How to play WiiCompiled 8P with 5 to 12 people, what the settings do, and what is known to be wrong. Installing is
on the [front page](../../README.md#install). This page describes the `eight-player-split-screen` branch on
Dec 11, 2026; the published release (v0.9.6-8p.4) stops at 8 players.

## Starting a game

1. Connect one controller per player before or after starting the game. Xbox, DualSense, Switch Pro and similar
   pads work. Press **F10 > Controllers** to see which pad is which player and to change it.
2. In the game's main menu choose **Multiplayer**. Next to "2 Players", "3 Players" and "4 Players" there are
   **"5-8 Players"** and **"9-12 Players"**; choosing one turns the buttons into the exact counts.
3. Each player joins on the connect page with their own pad, then picks a character, a vehicle and a drift type.
   Everyone picks on the same page at once, each on their own card.
4. Choose **VS Race**, **Balloon Battle** or **Coin Runners**, the rules and the course as usual.

Grand Prix, Time Trials and online stay at 1 to 4 players.

## What you see

| Players | Screens | Spare cells |
|---|---|---|
| 5 | 3 x 2 | 1 TV screen |
| 6 | 3 x 2 | none |
| 7 | 4 x 2 | 1 TV screen |
| 8 | 4 x 2 | none |
| 9 | 3 x 3 | none |
| 10 | 4 x 3 | 2 TV screens |
| 11 | 4 x 3 | 1 TV screen |
| 12 | 4 x 3 | none |

- Each screen has its player's place, lap and item box, and everything the game shows a player in a 4-player
  race: Blooper ink, the POW block, Lakitu, name tags, the item warning.
- A **TV screen** fills a spare cell. Its camera cuts between racers (overtakes, item hits, a blue shell on its way
  to the leader). Its broadcast-style standings board is off by default.
- A window much wider than 16:9 (about 32:9) uses two wide rows for 9 to 12 players instead of 3 x 3 and 4 x 3.
- With 12 players there are no computer racers: the game has 12 karts.

## Settings (F10)

Press **F10** in the game. Changes are saved at once.

| Tab | Worth knowing |
|---|---|
| Picture | Resolution, sharpness, smooth edges, screen shape. Glow, shadows and "Racers at night" each have an **Original** choice, which is the game's own look and the default. |
| Frame rate | **Split-screen frame rate**: Auto (the default) runs at 60 while the PC keeps up, otherwise the game runs at 30 and is smoothed to 60. You can fix it to 60, "60 smoothed" or 30. "Smooth motion in races" (120 fps and up) is experimental and off. |
| Players | **Race HUD size** (85 to 140%), "5-6 players on six screens", "Battle with 5-8 players", "Unlock everything". |
| Controllers | Which pad is which player, button mapping, vibration, "Right bumper does tricks", "Shake to trick", Wii Remote setup. |
| Audio | Volume, mute, music ducking. |

Other keys: **F12** saves a screenshot to `%LOCALAPPDATA%\WiiCompiled8P\Screenshots`. **F8** writes a problem
report.

**Classic or Modern controls** are chosen per player on the drift page, next to Automatic and Manual.

## Known issues

Bigger gaps are on the [front page](../../README.md#what-doesnt-work-yet). Smaller ones, with their backlog ids:

- Teams at 9 to 12 players: no team select page (M16), a stray team marker in 12-player Coin Runners (M17), and
  "Check Teams" lists only players 1-4 (M18).
- Some vehicle names are cut off on the vehicle page on a 16:9 screen.
- Computer racers sometimes use the same character as one of players 5 and up (B21).
- When everyone else has finished, the last player is not finished automatically if they are player 5 or higher
  (B23).
- "FINISH!" sits too low on the left-hand screens with 8 players (B22).
- A purple box sometimes appears on the TV screen (B4).
- The join sound's rising notes sound bad with many players (B2).
- GameCube adapters have not been tried with more than 4 players (B10). Rumble for players 9 to 12 is built but has
  not been felt on real pads.

The full list is the [backlog](40-backlog.md).

## When something goes wrong

- Press **F8** right after it happens, or use **F10 > Report on GitHub**.
- Logs are in `%LOCALAPPDATA%\WiiCompiled8P\Logs`. Attach the newest one to an
  [issue in this repository](https://github.com/BindiJr/Wiicompiled-8player/issues), not upstream's.
- Say how many players, which mode and which course.
