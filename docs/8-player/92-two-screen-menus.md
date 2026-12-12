# 92. Menus for two TVs: design study and mockups

Status: **design, not built** (Dec 12, 2026). Pictures: `92-two-screen-menus/` (start with `a0-flow.jpg`; the
base game's own pages are on `base-pages.jpg`). The race split itself is doc 91
(`MKW_DUAL_DISPLAY`, branch `w/dual-display`); this doc is about the menus around it.

The goal (user, Dec 12): with two TVs, the whole game flow should work and feel like the base game, "constructed how
Nintendo was constructing GUI on the Wii at the time". Pick 8 or 12 players, then choose how many screens. Controller
pairing can't know which TV a controller is at, so pairing stays shared. Each TV's character, vehicle and drift pages
show only that TV's own players, and players can still see what the other TV is hovering over and picking.

## 1. How the base game builds these menus

All of the multiplayer menus are one section (0x54). The main menu's Multiplayer box sets the player count (our fork
adds 5-8 and 9-12 buttons there, `main_menu.part.h`); there is no separate player-count page. Page by page, with the
page ids the code uses (`mkw/guest_types.h`, `boot_menu.cpp`):

| Page | Id | What Nintendo puts on it | On `base-pages.jpg` |
|---|---|---|---|
| Controller Registration | 98 / 100 | One box per player in the player's colour (yellow, blue, red, green) with a controller picture and lamps; "press A" panel; then **OK / Revise** | 1, 2 |
| Multiplayer (VS / Battle) | 128 | Two big **picture buttons** (a race screenshot fading into the flag, a word on it), the chosen one framed in yellow and larger | 3 |
| Solo / Team Race | 114 | The same two picture buttons, Rules at the top right | 4 |
| Characters | 107 | Players' figures with a **name tag** (a glow bar in their colour) at the sides, the **2 x 6 roster** in the middle; a picked button shows **OK** in the picker's colour | 5 |
| Team Settings | 131 | Per player: figure plus two tall **flag buttons** (Red Team / Blue Team) framed in the player's colour | 6 |
| Check Teams | 116 | Two columns of **plates** (character face, name; red / blue), at most **6 a team**; a long **OK bar**; hint text in the bottom band | 7 |
| Vehicles | 129 | Kart with a **name box** over its wheels, arrows on both sides while choosing, box framed in the player's colour | 8 |
| Drift | 130 | Kart plus two buttons (Modern / Classic in our fork), the picked one lit in the player's colour | 9 |
| Cups / Courses | 110 / 111 | Shared; players' karts at the edges | 10 |
| Start Race | 75 | One OK | - |

What every page shares, and what we reuse as is:

- **Frame:** white title bar with the page name in grey at the top left. The black striped field with the waving
  chequered flag. The white bottom bar with **Back** at the left and the checker corner at the right. On pages that
  explain themselves, an **instruction band** in the bottom bar with white outlined text, right-aligned.
- **Player colour** frames everything a player owns: their box, cursor, name tag, name box, lit buttons. Players 5-12
  use the fork's colours (purple, orange, teal, pink, brown, lime, white, black; doc 67).
- **Picture buttons** for a choice between two modes (VS / Battle, Solo / Team).
- **Plates in two columns** for "who is on which side", with 6 a side (Check Teams).
- **Picked = lit**, **choosing = dark with arrows** (Vehicles, Drift, team flags).
- **One text size** on the pick pages (doc 85): 12 layout units of capital height, about 28 px at 1080p.

Layout space: menus are 608 x 456 units, origin in the middle. At 16:9 the menu layer is still +-304 units wide and
panes are drawn about 0.73 as wide; above 16:9 the layer grows (to +-608 at 32:9, `MenuLayerHalfWidth`). One unit
is 2.37 px of height at 1080p.

Not found in the code or docs: the online lobby and vote rows. The nearest rows the code knows are the race results'
`CtrlRaceResult` (`result/ctrl/ResultVS.brctr`: place, face, name, player-coloured highlight) and Check Teams' plates.
The mockups use Check Teams plates.

### How our 5-12 pages already reuse them

- Players 5-12 get the page's own controls, built natively with the page's constructors and recoloured; the page's
  "next page" call is held until everyone has picked (`menu_extra_players.part.h`).
- Pick pages: one card grid, 2 columns x ceil(N/2) rows between the bars, figures fitted to the cell, one text size
  (`EightViewCardForPage`, doc 85). At 12 players the rows are 6 deep: figures small, the roster squeezed.
- Team Settings at 12 players is the weakest page: small flag buttons beside small figures
  (`base-pages.jpg`, last picture). Check Teams at 12 is good: two columns of 6.
- No menu code knows which screen a player is on. Doc 91's race split puts players 1..N/2 on the left TV in number
  order; menus show one image, mirrored whole on the second TV.

## 2. The flow with two TVs

`a0-flow.jpg` shows it at 12 players. Pink = new page, blue = changed page, grey = the game's page as it is.

1. **Main menu, Multiplayer box:** 2-12 players, as today.
2. **Controller Registration** (shared): unchanged. Pairing can't know where a controller sits, so it stays one page.
3. **How many screens?** (new, shared; `a1-how-many-screens.jpg`): the game's own two-picture-button page (VS /
   Battle), with "Two Screens" over a picture of the split race and "One Screen" over the 12-screen grid. It comes
   right after the controllers are confirmed, because the next page sorts those same controllers. Only shown at 5+
   players and when a second display is there (or the switch is on); otherwise skipped.
4. **Screen Settings** (new, shared; `b2-screen-settings-12.jpg`, `b1-screen-settings-8.jpg`): every player's
   Controller Registration box, the one they just saw, in one of two panels, "Screen 1" and "Screen 2". Each panel
   is laid out like that TV's race grid (3 x 2 at 9-12 players, 2 x 2 at 5-8; doc 91), so a player sees where their
   screen will be. Left and right move your box to the other panel; A confirms it, B takes it back. A box still
   moving is dimmed with the Vehicles page's arrows beside it, like a kart still being chosen. Default: players
   1..N/2 on Screen 1, the rest on Screen 2 (doc 91's order). The OK bar (Check Teams') lights when everyone has
   confirmed; then the game goes on. A panel can't take more than its grid has cells (6, or 4 at 5-8 players), the
   same rule as the team page's 6 a team.
5. **VS / Battle, Solo / Team, Rules** (shared): unchanged.
6. **Characters, Team Settings, Vehicles, Drift** (per TV; `c1`-`c3`): each TV shows only its own players, laid out as
   the game already lays out that many players (6 players at 12, 4 at 8), plus a **strip** of the other TV's players
   (section 3). Both TVs are on the same page at the same time and move on together.
7. **Check Teams** (shared): unchanged, everyone on one page: it is the moment to see both TVs' teams.
8. **Cups / Courses** (shared), **Start Race**, then the race split across the two TVs (doc 91).

## 3. Mockups

All pictures are one TV, 1920 x 1080. Each starts from a frame the game drew (Mark, `MKW_TEST_RESOLUTION=3`, so
2675 x 1368 frames, scaled down): parts are moved and scaled, not redrawn. The small pink lines at the top right
of each picture say which frame and which parts. What isn't the game's is listed in section 4. Scripts:
`92-two-screen-menus/src/` (they read the captures from `D:\mariokart_8_player\two-screen-work`; the captures come
from `Launcher\Remote-Check.ps1 -Only TEAM12` with `MKW_TEST_MENU_PLAYERS=6` or 12, `MKW_TEST_RESOLUTION=3` and
`MKW_CAPTURE_FRAMES`, or locally from `Launcher\Capture-MenuPages.ps1`).

| Picture | What | Sizes at 1080p |
|---|---|---|
| `a1-how-many-screens` | The Multiplayer page with two new pictures and words | Buttons as the game's: 1146 x 314 (chosen) and 1036 x 282 px; words 50 / 44 px capitals; title "Multiplayer (12P)" |
| `b2-screen-settings-12` | 6 + 6; players 6 and 9 still choosing | Boxes 164 x 167 px (0.72 of Controller Registration's 229 x 232); panels 590 x 460 px; headers 30 px capitals; OK bar 860 x 113 px, dim until all have confirmed |
| `b1-screen-settings-8` | 4 + 4 in 2 x 2; player 4 still choosing | As above |
| `c1-characters-tv1` | TV 1 at 12 players: its 6 players as the game draws 6 today, the other TV's 6 in the strip (7, 9, 10, 12 picked; 8 and 11 choosing) | Own name tags 28 px capitals (doc 85, unchanged); strip at y 826-890, 6 slots of 290 x 64 px from x 110, TV glyph at x 58; plates 290 x 48 px, names about 23 px capitals |
| `c2-vehicles-tv1` | The same TV on Vehicles; the strip shows 7-12's name boxes from the 12-player page, arrows on those still choosing | Boxes 290 x 56 px in the strip, names about 22 px capitals |
| `c3-drift-tv1` | The same TV on Drift; the strip shows 7-12's Modern / Classic pair | Pairs 290 x 46 px; text about 14 px capitals (too small, see section 5) |
| `d1-waiting-tv1` | TV 1 has all picked; Screen 2 hasn't | Check Teams' OK bar at 640 x 96 px, y 600-696, between the card rows; "Waiting for Screen 2", 32 px capitals |

What the 6-player pages already show (the game's own drawing, `c1`): the card grid gives each of 6 players a 3-row
cell, but the **figures are drawn about 80 px tall at the screen's edges**, far smaller than the game's own 1-4
player page (about 230 px, figure above its name tag, `base-pages.jpg` picture 5). The cards are fitted for 12; at 6
they have room for the game's 4-player arrangement with three rows a side. That is a change to doc 85's fit, not
new art, and is the first thing to try once per-TV pages exist (open question 2).

Also seen: at `MKW_TEST_RESOLUTION=3` every menu frame has a 1 px grey line at x 534 in the title bar (painted out in
the mockups). Not checked at the user's settings.

## 4. What is new, and why

Everything else on the pictures is the game's, in place or moved.

| New | Why | Built from |
|---|---|---|
| "How many screens?" pictures and words | No page asks this | The VS / Battle page and its buttons |
| Screen Settings page | Pairing can't tell which TV a controller is at, so players must say | Controller Registration boxes, Vehicles arrows, Check Teams OK bar, bottom-band hint |
| The two panels and their "Screen 1 / Screen 2" headers with a TV glyph | The game has no "screen" idea or icon. The panels are a dark fill with a thin dim-gold line, like the Revise button | New |
| TV glyph with the screen number beside each per-TV page's title | So nobody wonders which TV they are reading | New, in the title's grey |
| The other TV's strip | The user's ask: see what the other TV is hovering over and picking | The game's own parts for those players: Check Teams plates (recoloured to the player's colour, darker while choosing), the 12-player page's name boxes and drift buttons |
| "Waiting for Screen 2" | Neither page has a waiting state; the fork already holds the page until everyone has picked | Check Teams' OK bar, dimmed |

Words on the pictures are in Arial Rounded MT Bold, standing in for the game's font. A real build would add message
ids as `menu_texts.part.h` does and the game's font would draw them.

## 5. How it could be built (outline, not a plan)

- **Stage 1, menus stay one picture.** Ask "How many screens?" and run Screen Settings, then give doc 91 an
  assignment map instead of its fixed 1..N/2 order (`CellAt` in `screens.part.h` orders by player number). That
  alone lets players choose their TV; the menus stay mirrored as today.
- **Stage 2, per-TV pick pages.** Keep the double-wide canvas on in the menus too (doc 91 turns it on at race
  Activate only). The menu layer already widens above 16:9 (`MenuLayerHalfWidth`, up to +-608 units at 32:9). Each
  half is then laid out as a 16:9 page: the card grid per half, and a second copy of the shared parts (title, bars,
  roster), built natively as players 5-12's controls are now. Both TVs stay on the same page, so "everyone picked"
  is the existing hold (`menu_extra_players.part.h`); the waiting bar is drawn by the half that is done.
- Shared pages (Check Teams, Courses) draw once and are shown on both halves, as the mirror does today.

## 6. Open questions

1. **When to offer two screens.** Only with a second display connected, or always at 5+ players? Is 2 screens
   worth it at 5-6 players (2 x 2 per TV, 1-2 empty cells), or only from 7?
2. **Own figures at 6 a TV.** Use the game's 1-4 player arrangement (figure above name tag, about 230 px) instead
   of the card grid's 80 px figures at the edge? That changes doc 85's fit for 6 or fewer players a page.
3. **Odd counts.** 11 players: 6 + 5 or 5 + 6, and does the spare cell become a TV screen on the short side (doc 91
   puts spare TV screens at the end, right TV)? 9: 5 + 4 or 6 + 3?
4. **Moving into a full screen.** At 8 players each TV has 4 cells: should left / right swap with someone, or must
   someone leave first? (The team page refuses a full team with the dull sound.)
5. **Who drives the shared pages** (VS / Battle, rules, Cups / Courses): player 1 as now, or anyone? On which TV
   does the cursor show, both?
6. **Changing screens later.** Between races, from the race-end menu ("Change screens" beside "Next race"), or only
   by backing out to Screen Settings?
7. **Results and awards.** Doc 91 shows menus and results as one picture mirrored. Keep the results shared (both
   TVs see the whole standings), or a per-TV results row for each TV's players?
8. **The strip's size.** Character and vehicle names in it are about 22-23 px capitals; drift's Modern / Classic
   about 14 px, below the 28 px rule. Two rows of three (each slot twice as wide) would need about 70 px more
   height, taken from the card band. Or show only "picked" / "choosing" on the drift page.
9. **Battle and Coin Runners** follow the same route (Team Settings per TV); arena select is shared like courses.
10. **Online lobby / vote rows** were asked for as a model, but no code or doc has them; the mockups use Check
    Teams plates, which say the same thing (face, name, player colour).

## 7. Getting from mockup to the game faster (the user's question, Dec 12)

The wall today: every new menu element is C++ that builds the game's controls by hand and places them in layout
units, and every change except the tuning file's numbers needs a rebuild. A new kind of element (a panel, a strip, an
icon, a new word) has no home, because the game's look lives in its archives, which we don't edit.

The study below says the game's own data format already is the "page description" we want, and the runtime can
already load changed archives without a rebuild.

### 7.1 How the game describes a page (found Dec 12)

- **Archives.** Each menu section loads a pair from `Scene/UI/`: `MenuMulti.szs` (layouts, controls, animations,
  textures; 1081 entries) and `MenuMulti_U.szs` (US English text and its message files; `_M` and `_Q` are the
  other American languages). The same pairs exist for `Title`, `MenuSingle`, `MenuOther`, `Race`, `Award`,
  `Channel`, `Event`, `Globe`, `Present`, plus `Font.szs`. Inside: `<dir>/blyt/*.brlyt` (layouts),
  `<dir>/anim/*.brlan` (animations), `<dir>/ctrl/*.brctr` (controls), `<dir>/timg/*.tpl` (textures), with `<dir>`
  one of `bg`, `button`, `control`, `pad_recognize`, and so on.
- **A control file (`.brctr`) is a small page description.** `button/ctrl/TeamSelect_4.brctr` (1021 bytes) names
  its layout (`common_w112_team_select_multi_4P`), its animation groups (`Loop`, `Select`, `Free`, `FreeToSelect`,
  `OK`, ...) and its **variants**: `ButtonRed` at x -40, y 0, scale 1, with message 3502, and `ButtonBlue` at x +40,
  with 3501. Each variant holds the position twice (one for 4:3, one for 16:9). Code asks for a control by
  directory, file and variant: `PushButton::Load(button, "button", "TeamSelect_4", "ButtonRed", ...)`
  (`main_menu.part.h`). Our players 5-12 controls already load this way.
- **Text** is BMG message files in the `_U` archive; a variant names its message ids.
- **Tools.** Wiimm's SZS tools (`wszst` 2.23a, on this PC under `D:\wiimmfi-patcher-v7.5\bin\cygwin64`) list,
  extract and rebuild archives, decode textures to PNG and back, and decode BMG text. They don't decode layouts or
  controls, but `.brctr` is simple (header, groups, variants of position / scale / message ids, a string table), and
  `.brlyt` is documented and used by every Mario Kart Wii mod. A small Python reader and writer for both is a few
  hundred lines.
- **Loading changed archives needs no code.** `MKW_MODS_DIR` (doc 51 section 4) replaces or adds whole disc files:
  `<mods>/<mod>/Scene/UI/MenuMulti.szs` replaces the disc's. Retro Rewind ships its whole menu this way.

### 7.2 Proof (Dec 12): a layout change with no rebuild

`e1-data-only-flags.jpg`: the Team Settings page at 6 players, top as shipped, bottom with one edited archive. In a
copy of `MenuMulti.szs` the four position floats of `TeamSelect_4.brctr` were changed from +-40 to +-120 (offsets
0xC0, 0xD4, 0xFC, 0x110). The archive was rebuilt with `wszst create`, put in `<mods>/flags-test/Scene/UI/` and run
with `MKW_MODS_DIR` on the **unchanged MergePlay build** (Mark, TEAM12 case at `MKW_TEST_MENU_PLAYERS=6`, frame
1350). Every player's flag moved outward, including players 5 and 6, whose controls our code builds. So the
game's own data decides where our controls go too.

### 7.3 What it would take

1. **A UI asset build step** (`tools/ui-assets/`, Python): read the user's own disc archives, add or change our
   files, write `Scene/UI/*.szs` into a mods folder. Nintendo's files never go in the repo; only our changes do:
   new `.brctr` variants, new `.brlyt` layouts made from the game's own textures, new `.tpl` textures and our BMG
   text. Run at install or first start, like the shader cache.
2. **New pages as data.** Screen Settings, for example, becomes `ScreenSettings.brctr`. It would reuse
   `EntryPlayerPad`'s layout, with variants `S1_0`..`S1_5` and `S2_0`..`S2_5` carrying the positions from section 3,
   and a panel layout built from the game's window parts. The C++ keeps only the behaviour: which variant each
   player's box takes, input, the hold.
3. **Our text as BMG**, instead of the synthetic message ids answered in code today (`main_menu.part.h`), so the
   game's font and shadow draw it.
4. **A preview boot**: `MKW_MENU_BOOT=page:<id>` with players in set states. Mockups become captures of the game
   with the edited archive, with no rebuild between tries.

### 7.4 Prototype (w/menu-layout-data, Dec 12)

- `tools/ui-assets/build_ui_assets.py --data <dvd_root DATA> --out <mods>` reads the disc's `MenuMulti.szs` (its
  own Yaz0 and U8 code, no outside tools, about 7 s), adds `button/ctrl/TeamSelect_12.brctr` (the game's
  `TeamSelect_4` with Red above Blue, scale 0.8) and writes `<mods>/12p-menu-data/Scene/UI/MenuMulti.szs`.
  `wszst` reads the result.
- To use it:

  ```powershell
  python tools\ui-assets\build_ui_assets.py --data "$env:LOCALAPPDATA\Programs\WiiCompiled\GameAssets\DATA" --out D:\mkw-mods
  ```

  then run the game with `MKW_MODS_DIR=D:\mkw-mods` and `MKW_MENU_LAYOUT_DATA=1`. `--data` is the extracted disc's
  `DATA` folder (`[paths] dvd_root`). The script holds no game data: it reads the disc's own archive.
- `MKW_MENU_LAYOUT_DATA=1` (opt-in, doc 47): `menu_layout_data.cpp` checks that the archive the game will read
  holds that file. If it does, players 5-12's team buttons load from it and keep its places
  (`menu_team_select.part.h`, 2 lines); if not, it logs and the game's own file is used.
- `e2-own-control-file.jpg`: Team Settings at 12, top as shipped, bottom with the switch on. Players 5-12's
  buttons sit where our file says.
- Checks (Mark): M8 and M12 pass with the switch off; TEAM12 passes with it on; with it off, frames 660, 1560,
  1890, 2250 and 2490 of the 12-player menus are pixel-identical to MergePlay's.

### 7.5 Editing the game's menu files as text (w/ui-assets-tools, Dec 12)

`tools/ui-assets/` turns the menu archives into files a person can edit and packs them back. Plain Python, no
outside tools:

```powershell
python tools\ui-assets\ui_assets.py unpack "$env:LOCALAPPDATA\Programs\WiiCompiled\GameAssets\DATA\files\Scene\UI\MenuMulti.szs" work\MenuMulti
python tools\ui-assets\ui_assets.py pack work\MenuMulti D:\mkw-mods\my-mod\Scene\UI\MenuMulti.szs
python tools\ui-assets\roundtrip.py --data "$env:LOCALAPPDATA\Programs\WiiCompiled\GameAssets\DATA"
```

| File | Comes out as | What can be edited |
|---|---|---|
| `.brctr` (control) | JSON | Layout name; animation groups (pane, animations); animations (file, the one that plays next, speed); **variants**: name, place and scale for 4:3 and 16:9, their message ids and pictures. Adding a variant is adding an entry |
| `.brlyt` (layout) | JSON | Every pane's name, place, rotation, scale, size, alpha, visibility; text boxes' text shown. Other sections (materials, textures, fonts, groups) kept as they are. A new pane is a copied section with a new name |
| `.bmg` (messages) | JSON | Every message's text, with the game's control codes kept as `[1a:...]`. `bmg_add` adds our words under new ids, in id order |
| textures, animations, fonts | as they are | (textures: `wszst` makes PNGs; not needed yet) |

Checks (`roundtrip.py`, all 41 archives in `Scene/UI`): **all 841 control, 656 layout and 72 message files come back
byte for byte** through JSON, and every archive rebuilds with the same files in the same order. `TeamSelect_12`
made through the JSON form is the same file the game loaded in 7.4. `build_ui_assets.py` now uses the same code.
Unpacked game files are the user's: they stay in a work folder, never in the repo.

### 7.6 Preview boot (w/menu-preview-boot, Dec 12)

`MKW_MENU_BOOT=page:<id>`, or by name `vsbattle`, `mode`, `teams` (with `MKW_MENU_RULES=mode=teams`), `checkteams`,
`drift`, `courses`: port 1 walks the menus to that page and stops there; the stand-ins make their picks, so the page
holds with everyone else done. Checked on Mark at 12 players: `drift` is up and holding from frame 2400 to 4000 (of
4000 captured). Together with 7.5: edit a file, pack it into the mods folder, boot straight to its page, capture.
No rebuild between tries.

### 7.7 Our texts as game messages (w/menu-bmg-texts, Dec 12)

`menu_bmg_texts.h` lists our menu texts with ids 12005-12061: the main menu's 5-12, "5-8" and "9-12" Players
buttons and their instruction lines, the connect page's "Press the A Button on the fifth ... twelfth player's
controller.", and Modern / Classic. `build_ui_assets.py` reads that table and adds each text to `message/Menu.bmg` of
the Title, MenuMulti and MenuSingle text archives (`_U`, `_M`, `_Q`) with its style message's attributes, plus the
marker file `message/WiiCompiled12P-texts.txt`. The buttons are the game's own "4 Players" message with the digit
changed, so they keep its size tag and come out in French and Spanish too (`5 joueurs`). With
`MKW_MENU_LAYOUT_DATA=1` and the marker in all three `_U` archives, `CustomMessage` and the main menu's `GetMsgId`
hook hand out the real ids; otherwise nothing changes. The wording is the same, so the pages look the same.

- **The size tag.** The game's "4 Players" message carries `[1a:080000000046]`: the text after it at 70% (French
  and Spanish 50%). Messages can therefore set their own text size. That's the way to bring our texts to the drift
  page's size where a text box is too big, without touching the layout.
- Checks (Mark, 12 players): M8 and M12 pass. With the switch off, connect page (frames 420-660), Characters, Team
  Settings, Vehicles and Drift are pixel-identical to MergePlay's. With it on, the log shows the marker found in all
  three archives and the players 5-12 lines asked for as messages 12045-12052; Drift's Modern / Classic labels are
  the same pixels. The main menu was not captured (the menu boot starts past it).
- **Faster check (w/menu-data-check-fast).** The check first unpacked whole archives, and with the switch on the
  animations ran about a frame later. It now unpacks only the archive's file list, at the start of the archive:
  0.1-2.5 ms for all four checks (Mark's log). With the switch on, the 12-player frames match the switch-off ones
  except Team Settings (our button places) and the connect page's line below.
- **Found: the players 5-12 connect line never showed.** With the switch off, "Press the A Button on the fifth
  player's controller." is set (the log says so) but the bottom band stays empty, in MergePlay too. The code-made
  text's index is read as "not found" and the line is hidden, the same thing round 8 hit on the drift buttons. As a
  game message it shows (`g2-fifth-player-line.jpg`: frame 480, top switch off, bottom on).

What stays code: anything with behaviour (counts, holds, which player a box belongs to), and drawing on two TVs at
once (section 5).

Not recommended: a separate UI layer drawn by the runtime (ImGui-style). It is fast to build but would never look
like the game.
