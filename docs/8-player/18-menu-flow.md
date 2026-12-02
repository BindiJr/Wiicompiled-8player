# 18. Menu flow for 5–8 players: design (Dec 1, 2026)

Part of the [8-player research notes](README.md). Design only, nothing built. Goal from the user:
picking 5P–8P on the main menu should work like the game's own 2P–4P flow. The game shows one
"connect controller" spot per player in a proper layout, lets that many controllers join, then
has every player pick character, vehicle and drift before the race.

Addresses are USA. "Verified" means read in the translated code or the layout files
(`Scene/UI/MenuMulti.szs`); "inferred" means read from names and offsets, not yet confirmed.

## 1. How the game builds these pages for 1–4 players

### The limits every multiplayer page shares (verified)

| Limit | Where | Value |
|---|---|---|
| Menu players per page | `ControlsManipulatorManager`, inline in every page: 5 player blocks of 92 B, loops `< 5` | 5 (4 players + the extra-controller slot) |
| Controller slots | `SectionPad` (SectionMgr `+0x34`): 5 slots of 16 B, mask `+0x58`; menu player *i* reads slot *i*'s holder | 5 |
| Real controller holders | `Input::Manager`: 4 holders of 236 B (channels 0–3, Wii Remote or GC) | 4 |
| Menu player count | `SectionParams +292`, read by ~70 callers (`GetLocalPlayerCount` `0x8083B9B0`) | 1–4 |
| Picks | `SectionParams +300` characters, `+316` vehicles, `+340` Miis, `+356` drift, `+372` teams: 4 × u32 each | 4 |

### Controller connect page (`Pages::RegisterPad` `0x805DEE84`, then `Pages::ConfirmPads`)

- `OnInit` (`0x805DF0C4`) reads the count (`+292`) and loads one `EntryPlayerPad` box per player
  (`PadControl`, 388 B each). The layout file has a placement for each count:
  `Pad1P_Div2`, `Pad2P_Div2` (2 players) and `Pad1P_Div4`..`Pad4P_Div4` (3–4 players).
- Each box shows the player's colour (animations `color_change`: yellow, blue, red and green
  `.brlan`, i.e. **4 colours only**), the controller type (`PadType`: Wii Remote `Core`, Nunchuk
  `FreeStyle`, `Classic`, GameCube `Dolphin`, or `?`), connected or not, and an "entry" light.
- `AfterControlUpdate` (`0x805DF2C4`) asks `SectionPad::RequestPad` for the next unassigned
  controller and gives it to the next box (`PadControl::RegisterPad` `0x805DCC8C`). Joining order =
  player order. `ConfirmPads` shows the result with OK / Change.

### Character select (`Pages::CharacterSelect`, `CtrlMenuCharacterSelect`)

- **One roster grid shared by all players**, with one cursor per player on it (button colours per
  player: `ButtonDriver::SetButtonColours` `0x807DE0A0` through `GetHudSlotIdColor`).
- **The grid's size follows the roster, not the player count (verified).**
  `CtrlMenuCharacterSelect::Load` (`0x807DC518`) counts the unlocked characters in each of the 3
  weight classes (8 each, from the table at `0x808A3108`; Mii A/B are 24/26), and stores a row count
  at `+424`, taken from the fullest class (about half of it, kept within 3–4 when Miis are there).
  The row count picks the button size: `CharacterSelect2_*` (`common_w026_chara_large`),
  `CharacterSelect3_*` (`chara_middle`) or `CharacterSelect4_*` (`common_w006_chara`). One file
  per weight class (`_0`, `_1`, `_2`, each with `Button0..8`) and one for Miis (`_3_Mii`). So the grid
  gets denser as characters unlock. That is the "the menu changes size as the roster grows" the
  user saw. It is the same for 2, 3 or 4 players. (The mapping from row count to button size is
  inferred from the names.)
- **What depends on the player count:** the 3D model previews (`CharacterSelectModel`: `1P_2Div`,
  `2P_2Div`, `1P_4Div`..`4P_4Div`), the name tags (`CharacterSelectName1P2`..`4P4`), and the per-player
  controls (`OnInit` `new[]`s of count × 376 B at `+2320` and count × 392 B at `+2324`), plus a
  4-entry inline array at `+2292` with the count at `+2308`.
- Next page by count: 1 player → `KartSelect` (108), 2+ → `MultiKartSelect` (129); teams → 116.

### Vehicle and drift select (`MultiKartSelect` 129, `MultiDriftSelect` 130)

- **One box per player**, not a shared grid: a scrolling vehicle list (`MachineUpDownBase` /
  `MachineUpDownBase4`, `Value` / `Value4`, arrows `ButtonArrowLeft` / `ButtonArrowLeft4`) and the
  model preview (`MachineSelectModel`, same `nP_mDiv` placements). Drift: `drift_2` / `drift_4`
  (2 buttons per player, `common_w113/114_drift_select_multi_2P/4P`).
- Layouts exist for 2 and for 4 players; 3 uses the 4-player one.

## 2. Options for 5–8

### A. Grow the pages to 8 at once

Every player is on screen and picks at the same time, like the game's 4P.

- Needs 8 menu players on one page. The 5-player `ControlsManipulatorManager` is inline in every
  page and its loops are `< 5`, so this means running each page's input update twice per frame
  with its player blocks banked (players 1–4, then 5–8). That's the menu version of the HUD's
  `BeforeControlUpdate` problem in [14](14-ui-inventory.md).
- Needs SectionPad slots for 8. That's the same per-frame double pass, with slots 0–3 swapped.
- Grows by count: the per-player control arrays (`+2320`, `+2324`, kart and drift boxes) are
  `new[]`'d from the count, so building the page with the count raised to 8 sizes them. The inline
  `+2292` array (4 entries, count after it) does not grow: banked or moved.
- New placements for 8: there's no `Pad5P_Div8`, no `5P_8Div` model slot, no `Base8`. They'd be
  made at draw time by moving the 4-player panes (as `DrawSharedHud` does for the race HUD), or by
  shipping edited layout files.
- 8 colours: `color_change` has 4 colour animations; boxes 5–8 recoloured like the results rows
  (`RecolourField`, note 11).

**Cost:** high. Every select page needs the double update, a bank of its inline state, and
placement code; each one is its own crash risk. **Look:** closest to "the game, with 8".

### B. Second round of the same pages (what note 15 built for picks)

Players 1–4 do a page, then players 5–8 do it with bank 1 (count N − 4, SectionPad slots 0–3 =
pads 5–8, picks swapped), using the game's own 2P/4P layouts unchanged.

- Fits every limit above (never more than 4 players on a page).
- Players 5–8 wait while 1–4 pick (and the other way round).
- Each round is the game's 1–4 player screen, so it needs:
  - a "Players 5–8" title;
  - colours 5–8 for cursors, boxes and name tags, so player 5 isn't shown in player 1's yellow;
  - the right labels ("P5" not "P1").

**Cost:** low to medium; built and boot-tested for character, vehicle and drift.

### C. Hybrid: shared pages for 8, banked logic

Show all 8 players on one screen, while the logic runs in two banks per frame.

- **Character select:** the roster grid is already shared, so 8 cursors on one grid fit. The
  per-player parts (8 previews, 8 name tags) are placed at draw time.
- **Vehicle and drift:** 8 boxes are needed. On a 4:3 menu each box is half the width of the 4P
  ones; possible, but cramped.
- **Connect page:** 8 boxes in a 4×2 grid. This is the easiest page to grow, because a box only
  shows state and takes no menu input.

**Cost:** medium to high; the double update is still needed for the select pages.

## 3. The connect page for 5–8

Today pads 5–8 never join in the menus: the runtime maps pads 5–8 itself (F10, raw input), and
the 5–8 buttons click as 4P. What's needed, in either option:

1. **Show N boxes.** Simplest correct form: after players 1–4 join, a second `RegisterPad` round
   with count N − 4 (B). Option C: one page with 8 boxes in a 4×2 grid, the 4×2 placement made at
   draw time from `Pad1P_Div4`..`Pad4P_Div4` (top row = 1–4 as now, bottom row = 5–8, half height).
2. **Let pads 5–8 join by pressing a button**, in the order they press, instead of the fixed F10
   order. The page's own join logic asks `SectionPad::RequestPad` for an unassigned controller from
   the 4 real holders, so pads 5–8 can't come through it. Their round instead assigns pad *k* to the
   next box when its menu controller (note 15's menu holders) reports A. F10 stays as the saved
   default and as an override.
3. **Controller icon in each box:** pads 5–8 report as GameCube controllers (`Dolphin`), which is
   the right icon for raw-input pads; the box's colour is recoloured to the player's (note 11,
   `kColours`).
4. **Disconnects:** the reconnect screen for pads 5–8 already works (slot 4 borrow, 4×2 grid icon).

## 4. Colours, labels and the controller icon

- **Cursors and buttons** (`SetButtonColours`, `GetHudSlotIdColorSingle` callers): during bank 1,
  menu player *i* is player 5 + *i*, so the colour lookup should answer `kColours[i]` for it. That
  is one bank-aware check in the existing `GetHudSlotIdColor` hook, plus one for
  `GetHudSlotIdColorSingle` (which reads the table directly, note 11 §1).
- **Name tags and "1P".."4P" labels:** these are message ids. During bank 1, use the "5P".."8P"
  text (there are no such messages; they'd be added the way the main-menu 5–8 buttons were).
- **Boxes with baked colours** (connect boxes, results rows): recolour panes at draw time.
- **Page title:** during bank 1, set the title control's message to a "Players 5–8" string.

## 5. The roster grid

Nothing to scale: it is shared and sized by the roster (section 1). In B each round shows the
same grid. In A/C, 8 cursors can sit on one button; the game draws per-player markers on a
button. With 8 the markers overlap more, but the grid itself stays the same. The only roster
concern is **Miis for players 5–8** (not offered today, note 15): the Mii slots
(`SectionParams +340`, MiiGroup `+392`) hold allocated Miis and need a bank of their own.

## 6. Recommendation

Do B now and polish it until it reads as one flow. Keep C (one 8-box connect page) as the visual
upgrade, and leave A for later, if ever.

Why: B already runs on the game's own code with no layout or input-loop changes, and the
user's priority is the race. A's per-frame double update of every menu page is the riskiest
change in this project for a menu that's on screen for a minute. B's main weakness, the
waiting, is small for picks that take seconds.

### Steps

1. **Playtest note 15** (picks round), fix what it shows. Its open risks are a 1-player round
   (N = 5) and missing pads.
2. **Bank-aware colours.** During a bank-1 round, menu player *i* gets player 5 + *i*'s colour in
   `GetHudSlotIdColor` and `GetHudSlotIdColorSingle`. Cursors, name tags and stats then show
   purple, brown, teal and silver.
3. **Labels and title.** Bank-1 rounds show "Players 5–8" in the page title and 5P–8P on the
   player tags. Add the messages like the 5–8 main-menu buttons.
4. **Connect round for 5–8.** After `ConfirmPads` for 1–4, a `RegisterPad` round with count N − 4
   where pads 5–8 join by pressing A, in press order; boxes recoloured; F10 as the default. Back
   returns to 1–4's connect page.
5. **Order of rounds.** Either keep one round per group (1–4: character → vehicle → drift, then
   5–8: the same), as now; or alternate per page (characters for 1–4, characters for 5–8, then
   vehicles...). Alternating means less waiting, but the bank changes at three page edges instead
   of one. Recommended: keep it as now, revisit after playtests.
6. **Miis for 5–8.** Bank the MiiGroup slots.
7. **Optional (C):** a single 8-box connect page drawn as a 4×2 grid. Then, if wanted, an 8-cursor
   character select. The grid is shared already; the work is the double input update and 8
   preview/name placements.
8. Team VS: a team round for 5–8 (`MultiTeamSelect`, the same bank) once VS works.

### Open questions

- The row-count → button-size mapping (2 = large .. 4 = small) is inferred: confirm by
  unlocking characters, or by reading `CtrlMenuCharacterSelect::Load` past `+424`.
- Whether `RegisterPad` can run a second time in the same section without reinitialising
  `SectionPad` (its `OnActivate` and `ConfirmPads::OnOkButtonClick` paths).
- Whether the menu's 5 players can be raised for one page by running
  `ControlsManipulatorManager::Update` (`0x805D746C`) twice with banked player blocks. A small
  experiment on the connect page would show whether option A/C is feasible at all.

## 7. What was built: all 8 on one character select (option C)

The user chose 8 at once. The connect page has 8 boxes (press order, white grid icons, OK waits
for 5–8). The character select has 8 cursors on the shared roster:

- **Cursors 5–8** are driven from pads 5–8 in `CharacterSelect::AfterControlUpdate`. They copy
  how the game moves players 1–4 (`ControlsManipulatorManager::CheckActions` with
  `CalcDistanceBothWrapping`, USA `0x805D6264`/`0x805D78B0`):
  - Score is distance along + (distance across)², with wrap by one layout width or height. Ties
    go to the higher button, then the one further left.
  - The cursor moves on the first frame, then every 15 frames while held. Diagonals are allowed.
  - A and B are locked through a move, and nothing else happens on the frame the cursor moves.
  - Sounds: 7 on a move, the button's click sound on A, and 6 on B. The cursor plays the game's
    FreeToSelect and SelectToFree animations.
- **Exclusive buttons, both ways.**
  - Cursors 5–8 skip any button another player is on: the five `CMM` holders at `+84 + 92p`,
    and each other.
  - Players 1–4 skip buttons 5–8 are on. Those buttons' manipulator byte `+117` ("skip in
    navigation") is set while a 5–8 cursor is on them. It is put back when they leave, when the
    page activates again, and on section exit.
  - Picked buttons stay taken, as in the game.
- **Models 5–8: a second bank of model slots** in the one `MenuModelMgr`, not a second manager.
  The 24 character models are shared, so the per-player state is what gets banked:
  - `MenuDriverModelMgr +16` 4×12 slots, and the ModelRenderer page's `+84` 4×12 blocks.
  - Both are swapped in while 5–8's model controls (slots 0–3 in bank 1) request and update.
    `MenuModelMgr +36` then points at 4 extra `TextureHolder(256,256,RGB5A3)`.
  - `RendererMenu::DrawModels` runs with `+33` = 4 + extras and an 8-texture array.
  - `MenuModelMgr::Draw(i ≥ 4)` draws bank 1's slot i − 4 and hides the karts.
  - After `MenuModelMgr::Update`, bank 1's models are switched on (vtable `+20`), which the
    game's Update had switched off.
  - Players 5–8 can't pick Miis, so Mii state is not banked.
  - Studies: `study_models.md` and `study_cursors.md` in the session scratchpad. The findings
    are summarised here.
- **Still to do:** vehicle and drift for 8 at once. The banked second round handles 5–8 there.
  Vehicles need 4 more `ArchiveMgr` kart loaders of 900 KB each from heap `+3220`, so measure
  that heap first.

## 8. One layout system for 5–8 (eight_view_layout.cpp)

Hand-placing each screen kept going wrong, so every 5–8 menu now goes through one module.

- **Rows.** Players are laid out as Mario Kart 8 Deluxe does: one column a side, reading left to
  right, top to bottom (left 1, 3, 5, 7; right 2, 4, 6, 8). The space between the page title and
  the bottom bar is cut into ceil(N/2) rows. `EightViewColumnRow(players, p, leftX, rightX)` gives
  each player's column x, name-bar y, model y and scales. The columns are the game's own 4-player
  columns, at x = ±240 in 16:9.
- **Numbers come from the game, not from screenshots** (study_model_panes.md):
  - Layout units have the origin in the middle of the screen and y pointing up.
  - Name tags (`CharaName`, `CharacterSelectName%dP4`) sit at (±240, 30) and (±240, −140), scale
    0.65. Nothing moves them after they are built.
  - A model picture is a `DriverModelControl` at 0,0. The game moves that control's
    `model_null` pane (`SetModelPositionOnAnim`, a constant table; there is no per-character
    framing) to (±240, 95) or (±240, −60), scale 0.75. The 256×256 picture then shows at
    *control place + control scale × pane place*. So the layout reads the pane's place live,
    using `GetPaneByName(control + 168, "model_null")`, and places the control at
    *wanted − scale × pane*.
- **Tuning without rebuilding.** Values go in `%LOCALAPPDATA%\WiiCompiled\eight_view_layout.txt`,
  one "key value" per line, and the file is read again whenever it changes. The keys are
  `band_top`, `band_bottom`, `model_scale`, `name_scale`, `model_gap` and `name_half`.
- **Checking.** `MKW_TEST_MENU_PLAYERS=5..8` + `MKW_BOOT_SECTION=0x54` + `MKW_TEST_JUMP_PAGE=107`
  boots straight to the character select. The jump now happens on the connect page's first active
  update. Take a screenshot for each count before handing out a build.
- **Next pages.** The vehicle select uses `VehicleModelControl`, which works the same way (its pane
  goes from k = 1 to k = 2), and the drift select only has buttons and labels. Both get their rows
  from the same function.

### Controller registration (study_register.md)
- **The game keeps players 1–4's controller ids** across visits to the connect page and the main
  menu. Only the title screen and ConfirmPads' Reset (`SectionPad::ResetAllPads`) clear them.
  Players 5–8 now do the same: once joined they stay registered until that reset, or until their
  controller is unplugged.
- **ConfirmPads' OK handler is USA `0x805E0980`.** names.tsv swaps it with Reset (`0x805E0924`).
  The "OK waits for players 5–N" guard is now on the real OK.
