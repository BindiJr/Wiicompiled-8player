# 18. Menu flow for 5–8 players: design (Dec 1, 2026)

**Status, checked Dec 10, 2026 (doc 79):** Built since this was written (the 5-8 player menu flow is in the game); the "second round" part was later replaced by everyone picking together. Read as the design record.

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

> **Superseded (Dec 2–3, 2026).** The user chose 8 at once (§7): players 5–8 now pick on the same
> character, team, vehicle and drift pages as players 1–4. The round below is kept only behind
> `MKW_EIGHT_VIEW_SHARED_KARTS=0` ([15](15-player-picks.md)). The recommendation and steps that follow
> are the plan of the time.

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
  - Every menu scene makes a new `MenuModelMgr`, so a new bank 1 with empty driver slots and
    nothing in kart holders 4–7. The character and vehicle selects fill them (`SetModel`,
    `LoadExtraKart`), but "Next race" after a race goes straight to the cup and course selects,
    so from the second race on players 5–8's pictures there were empty (user report, Dec 2,
    2026: "the 5th player disappears"). Now the first `MenuModelMgr::Update` of each new bank
    puts their earlier picks in (`PutEarlierPicks`: `MenuDriverModel::SetPlayerCharacter` in
    bank 1, then the kart archive). Log: "player N's earlier pick (character C) in the new
    model bank".
  - Studies: `study_models.md` and `study_cursors.md` in the session scratchpad. The findings
    are summarised here.
- **Vehicle, drift and team for 8 at once** followed (parts `menu_kart_select`, `menu_drift_select`,
  `menu_team_select`). Since Dec 5, 2026, all four pages read pads 5–8 the same way and keep their
  picks in one store (`menu_extra_players.part.h`, `eight_view_picks.h`; rules in
  [15](15-player-picks.md)). The banked second round is only used with
  `MKW_EIGHT_VIEW_SHARED_KARTS=0`.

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

## 9. Main menu: 5–8 Players inside the Multiplayer box (Dec 2, 2026)

The first version put four small 5/6/7/8 Players buttons in a 2×2 grid beside the Multiplayer box. It looked
out of place, so the box now holds four buttons: **2, 3, 4 and 5-8 Players**, each at 3/4 of the game's size
(uniform, so the text and the movie each button shows keep their shape), side by side in the space the three
used. Code: `MainMenu_CreateControl`, `PlaceBoxButtons`, `SetMoreMode` in `eight_view_mode.cpp`.

- **5-8 Players** (button id 12) turns the same four buttons into **5, 6, 7 and 8 Players** (ids 8–11, which
  click as the 4P button and record the pick, as before). Only ids and texts change; nothing is hidden or added,
  so moving between the buttons stays the game's own.
- **B** (`Pages::MainMenu::OnBackPress`, PAL `0x808516AC`, USA `0x80832098`) turns them back while in 5-8 mode,
  instead of leaving the main menu.
- The cursor goes to 5 Players on opening and back to 5-8 Players on B, with `PushButton::Select` (USA
  `0x805B5EA0`, PAL `0x805BDB44`): it leaves a request in the menu input manager (button `+432`, per player
  `+168`), which moves the cursor on its next update and deselects the old button the usual way. The page's own
  select call (vtable `+120`, `SelectInitial`) lights the new button directly, and left the old one lit too.
- Coming back from a 5–8 player game, the box opens in 5-8 mode with the last pick selected.
- Texts: the 4P text with its digit changed ("5-8" for the new button); the instruction line reads "Race with
  5 to 8 players. Players 5-8 use extra controllers." The game's own 2P/3P/4P texts (`0x8FE`, `0x8FF`, `0x900`)
  are put back after 5-8 mode.
- The old 2×2 grid beside the box (`MKW_EIGHT_VIEW_MENU_GRID=1`) was removed on Dec 3, 2026.

Checked in a window with `MKW_TEST_PADS`: open, move, back, reopen, pick 6 Players (log: "6 players picked"),
pick 3 and 4 Players after going back. One highlight at a time.

## 10. Rare crash as the 5–8 connect screen opens (found and fixed, Dec 3, 2026)

About 1 boot in 100 that reached the 5–8 connect screen stopped with a native crash right after the log
line "connect screen with N boxes" (Dec 1 with 5 players, Dec 2 with 8; read at host address 0x41, at
an offset ending in `…1FF3` both times). Not specific to 5–8 players: it is a Dawn data race that can hit
whenever two threads create or free bind groups with samplers at the same moment; a scene change that
loads many new textures while EFB copies run made it likeliest there.

- **Cause.** Dawn's D3D12 backend keeps a device-wide *sampler heap cache* (a hash set keyed by a bind
  group's samplers). Every bind group with samplers adds to it when created and removes from it when
  freed, with no lock unless the device has the `ImplicitDeviceSynchronization` feature. Aurora didn't
  ask for it, yet creates such bind groups on two threads: the GX producer (`bind_group_ref`, textured
  draws) and the render worker (`tex_copy_conv::execute`, one per EFB copy). Two threads changing the set
  at once corrupted it.
- **Evidence.** A crash caught with the new crash report (below), boot 168 of an overnight loop:
  `webgpu_dawn.dll +0x1C1FF3` on aurora's render worker, stack `render` → `tex_copy_conv::execute` →
  `wgpuDeviceCreateBindGroup`; the instruction is the slot compare of a hash-set probe that met a
  garbage slot. `AURORA_TEST_BINDGROUP_STRESS=1` (a thread creating and freeing sampler bind groups
  while the game runs) crashes the same way within seconds to a minute: twice at `+0x1C2690` and
  `+0x1C1FF3`, the very instruction.
- **Fix** (`aurora-main/lib/webgpu/gpu.cpp`, local aurora change): the device asks for
  `ImplicitDeviceSynchronization` when the adapter has it, so Dawn locks the device in its API calls.
  The stress test then ran 5 minutes (127 million bind groups) with no crash. `AURORA_DEVICE_LOCK=0`
  turns it off for comparison. (The "Enabling features" log line prints it as a blank line: the
  logger can't name that value.)
- **Red herrings, for the record.** The popup's "while executing func_800060A4" is `__start`, printed
  for whichever thread faults; it was never the game thread. The faulting address was in no loaded
  module at first glance because our bundled DLLs (`webgpu_dawn`, `SDL3`, `dxcompiler`, …) load at a
  different base each run. DXC itself is created once at device creation (no race there).
- **Crash report** (`runtime/src/main.cpp`): now names the module + offset and the thread, and writes
  the stack, a minidump (`crash.dmp`, all threads, loaded and unloaded modules) and the crash files
  before the popup. `MKW_TEST_NATIVE_CRASH=<seconds>` crashes a host thread on purpose to check it.
