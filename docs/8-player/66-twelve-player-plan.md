# 66. Twelve local players: the plan (Dec 8, 2026)

**Status, checked Dec 10, 2026 (doc 79):** Milestones 1-3 are built (sections 8-10); 12-screen races and the 9-12 player menus are in the game. "Research only: nothing here is built" below was true on Dec 8.

Part of the [8-player research notes](README.md). Research only: nothing here is built, and no game was run for it.
Branch `w/twelve-plan`. Goal from project memory: 12 local players (every racer human) at 60 fps, for group
events; parity for players 5-8 comes first ([20](20-local-parity.md)).

**Markers.** **[V]** = read in the code or measured in an earlier doc (file and line, or doc number, given).
**[I]** = inferred (from names, neighbouring code or arithmetic); treat as a lead to confirm.
**[E]** = an estimate or projection from measured numbers; not measured at 12.

## The short version

- **12 is the game's own ceiling.** Every racer table in the game is 12 wide (`kRacerCount = 12`,
  `mkw/guest_types.h:269` [V]); 12 humans means 0 CPUs. Nothing above 12 is in reach without rewriting the race.
- **One true blocker in the game's data:** `hudPlayerIds[4]` (race settings `+0x1C`). The mod already stores screens
  4-7 over the cup id; screens 8-11 would land on `RaceNumber`, `LapCount` and the teams flag, so the accessor
  throws past 8 (`guest_types.h:337-349` [V], audit A3 in [44](44-technical-audit.md)). Screens 4+ have to leave
  guest memory and live only in the race table ([38](38-race-screen-table.md)). That is step 1 of the real work.
- **Most other limits are "the game's 4-wide table, plus our copy for screens 4-7".** The mod calls the copy a
  *bank*. Going to 12 means a third bank (screens 8-11) everywhere a second one exists today, and making each
  bank mechanism loop over `kMaxScreens / 4` banks instead of hard-coding "bank 1". That is the bulk of the work,
  wide but mostly mechanical.
- **Layout: 4x3** (cells 4:3, exactly 152 x 152 EFB units, whole numbers) for 10-12 players, **3x3** (cells exactly
  16:9) for 9. 6x2 and 3x4 are worse on every count (section 3).
- **Frame time [E]:** the game thread breaks 16.7 ms first, as at 8. Projected **about 12-13.5 ms at 12 screens**
  on the current PC (8.3 today), so 60 fps looks reachable on this machine with ~3-4 ms to spare, and tight on a
  PC with a 25% slower core. The GX worker (~6 ms), aurora's FIFO processor (~6-7 ms) and the render worker
  (~5 ms) stay well under (section 5).
- **Memory [I]:** guest MEM2 is at its 256 MiB maximum and **nobody has measured the race heaps' headroom at 8**.
  The extra per-screen guest structures are kilobytes; the unknown is the per-local-player hi-detail kart and
  driver archives. Measuring that is step 0. Host side, the 24 MB aurora staging buffer already overflows at 8
  screens with 240 Hz interpolation (B15) and will overflow sooner at 12.
- **First milestone:** a headless boot race with **12 screens in a 4x3 grid, players 1-4 on pads and screens 5-12
  following the other 8 racers as spectators** (no pads 9-12, no menus). It needs only the counts, the 4x3
  layout, cameras for screens 8-11 without `hudPlayerIds`, and a third culling pass (or culling off for the test).
  Size: about a week (section 7).

---

## 1. Every place the count is fixed

Paths are under `runtime/src/hle/` unless given otherwise. "aurora" paths are in the aurora submodule (read in the
BuildWorkspace copy, since the worktree's submodule is not checked out). Class: **A** = just raise a constant,
**B** = needs a design change in our code, **C** = set by the game's data. Every row was read in the code [V],
except where it says [I].

### 1a. Where the counts start

`eight_view_counts.h:16-25` [V]: `kNativeLocals = 4`, `kMaxLocals = 8`, `kExtraLocals = 4`, `kMaxScreens = 8`,
`kExtraScreens = 4`. The header says the 12-player work should begin by changing `kMaxLocals` and `kMaxScreens` and
following the compiler. That works, because **ten `static_assert`s stop the build at 12** and each one marks a
design change:

| static_assert | What it guards | Class |
|---|---|---|
| `eight_view/main_menu.part.h:43` `kExtraLocals == 4` | the Multiplayer box has 4 button slots (2/3/4/"5-8") | B |
| `eight_view/menu_connect.part.h:26` `kExtraLocals <= 4` | the white controller-icon set has 4 bars | B |
| `eight_view/menu_kart_select.part.h:343` `kMaxLocals <= 8` | menu kart archives in ArchiveMgr holder `4+i` | C [I: the holder count, likely 12 for 12 racers, was not checked] |
| `eight_view/menu_models.part.h:56` `kExtraLocals <= kNativeLocals` | one menu model bank copying the game's 4 slots | B |
| `eight_view/items.part.h:24` `kMaxScreens <= 8` | POW/Blooper visibility through ModelDirector bit `0x10000 << screen` | C/B |
| `eight_view/audio_3d.part.h:45` `kExtraScreens <= kNativeLocals` | one shadow sound manager with 4 listener slots | B |
| `eight_view_audio.cpp:199` `kExtraScreens <= kFaders` | ambience fader shadow, 4 slots | B |
| `eight_view/detail_culling.part.h:505` `kExtraScreens <= ClipInfo::kScreenSlots` | one extra culling pass into ClipInfo's 4 slots | B |
| `eight_view/lakitu.part.h:27` `kExtraScreens <= Lakitu kMaxPlayers` | one 40-byte Lakitu holder for 4 screens | B |
| `eight_view/menu_texts.part.h:54, 263`; `src/settings_overlay.cpp:219` | ordinal names, pad ports vs player tables, F10 ports | A |

### 1b. By area

| Area | Where | Fixed at | Class |
|---|---|---|---|
| **Race: racers** | `mkw/guest_types.h:269` `kRacerCount = 12`; `kNoRacer = 12` sentinels (`:1222, :1245`); `eight_view_mode.cpp:51` | 12 | C: the ceiling |
| **Race: screens the game follows** | `hudPlayerIds[4]` at settings `+0x1C` (`guest_types.h:337-349`, `screens.part.h:166-171`); 4-7 sit on `cupId`, 8-11 would hit `RaceNumber`, `LapCount`, `ModeFlags` (throws) | 4 (8 with overlap) | C: **blocker**, fix by keeping screens 4+ off the game's array (audit A3) |
| Race: local count | Racedata `+38`, kept at 4 on purpose: AI sizes its CPU work from it ([46](46-localcount-inventory.md), [38](38-race-screen-table.md)) | 4 | C, but already worked around; no change at 12 |
| Race: screen count | Racedata `+37` set to 6/8, capped to 4 around game code with 4-entry arrays; scenario `+0x7` stays 2-4 (8 crashed `LoadBones`) (`screens.part.h:281-282`) | 4 inside game code | C, worked around; the cap list is unchanged at 12 |
| Race: CPU behaviour | AI "near a player" / target picks only see players 1-4 ([46](46-localcount-inventory.md)) | 4 | C; moot with 12 humans (no CPUs), matters at 9-11 |
| Race table | `race_table.part.h:19,159,176,221` `std::array<…, 8>` literals; `eight_view_race_table.h:60-70` `bank`, `padSlot` (int8) | 8 | A |
| Spectators | `screens.part.h:199-250` `PickSpectated` | — | A (returns 0 at 12 humans) |
| Teams | `menu_team_select.part.h:32` `kTeamMax = 6` | 6 per team | C, fits 6v6 |
| **Cameras / layout** | `screens.part.h:180-188, 277-283, 463-479` `ScreensFor` returns 8, `CalcDimensions` handles 6 and 8 with `height / 2`; HUD, coin stacks, wipe, TV tower, dividers all assume **2 rows** (`screens.part.h:30-34`, `hud.part.h:318-320, 672-690`, `coin_stacks.part.h:111-115`, `wipe.part.h:374-376`, `tv_tower.part.h:187-189`, `divider.part.h:88-89`) | 2 rows, 3-4 columns | B: one grid table with rows |
| Culling | `detail_culling.part.h:478-505, 944, 1011`: second `ClipInfoMgr` pass with the camera list shifted by 4; slot = `screen % 4`; `g_spectatorClip`/`g_spectatorDistance` sized `kExtraScreens` | 2 passes | B: a pass per bank |
| Culling: "don't draw here" mask | `detail_culling.part.h:973-987` u16 `1 << screen` | 16 | A |
| Driver view rings | `detail_culling.part.h:1295-1330`, grown to screens + 1 | — | A (heap cost) |
| **Model screen bits** | ModelDirector flags `+0x4`, bit `16 + screen` for 0-3; bits for 4-7 are other default flags (0x00B00000), so side tables are used (`guest_types.h:867-871`, `screens.part.h:323-338`, `items.part.h:7-25`, Gesso `:132`) | 4 | C (bit width) → B: side tables for a third bank |
| Lakitu | `lakitu.part.h:17-27`, one holder for screens 4-7 | 4 per holder | B: two holders |
| Items: Pow/Gesso screen arrays | `items.part.h` (Pow 40 B, screens at `+0x18`; Gesso 84 B at `+0x44`), regrown for 8 | 8 | A, plus the screen-bit row above |
| **Audio: 3D listeners** | `eight_view/audio_3d.part.h:15-68, 184-208`: native pass plus one shadow sound manager | 2 banks | B: a third pass |
| Audio: ambience | `audio_3d.part.h:337-424` `passA`/`passB`, `screen % 4`; `eight_view_audio.cpp:197-379` | 2 banks | B |
| Audio: item sounds | `eight_view_audio.cpp:466-498`, `race_input.part.h:33-69`: a bool "bank" means screen + 4; `Item::Player +564` must be < 4 | 2 banks | B + C |
| Audio: sound budget table | `audio_3d.part.h:555-604`, `guest_types.h:588`: one row per kind, 8 screen counts per row | 8 columns | C: keep passing 4 and patch, as now |
| Audio: triggers, `EchoMgr`, `ItemWarningMgr` | `eight_view_audio.cpp:68-74`, `audio_2d.part.h:20-21`, sized `kMaxScreens` | 8 | A |
| Audio: pan | `screens.part.h:58`, `audio_2d.part.h:188` `kPan4` by column | 4 columns | B (follows the grid; 4x3 keeps 4 columns) |
| Audio: `LocalsRacing` | `guest_types.h:577`, at most 4 | 4 | C, worked around |
| **Input: aurora** | `include/dolphin/pad.h:31` `PAD_MAX_CONTROLLERS 8` (`PAD_CHANMAX 4` console ports); `lib/dolphin/pad/pad.cpp:813-819` rumble bits in a u32 | 8 | A |
| Input: port memory | aurora `lib/gamepad.cpp:48, 182-197` `controller_ports.dat` v4: 4 records + a counted extra block (≤ 64) | 64 | A: already fits 12 |
| Input: Switch lights | aurora `lib/input/pad_cache.cpp:210, 227` `kPattern[8]`, `index % 8` (4 LEDs) | 8 | B: patterns for 9-12 (4 LEDs allow 15) |
| Input: config | `include/runtime_config.h:129, 932` `[…][8]`, `kControllerPortCount = 8`; `:475-482` key `a_<n>` parses **one digit** `1..8`; `:557` `solo_player ≤ 8` | 8 | A, plus a two-digit key parse (small B) |
| Input: runtime pads | `hle/input/pad.cpp:240` `g_testPortPad{0..7}` listed by hand; `:405-407, 596` `PADReadSlots`; `src/input_bindings.cpp:28`, `trigger_feel.cpp:190`; `eight_view_pads.cpp:26, 67` (`kMaxControllers = 16`, test count `8u`); `pads.part.h:51` literal 4 | 8 | A |
| Input: game holders | `guest_types.h:1112` `Input::Manager` 4 real holders; the mod builds extra holders; GameCube id `(1+extra) << 8 \| 0x24`, channel `4 + slot` (`race_input.part.h:296, 323`) | 4 (game) | C, worked around; the id nibble fits 15 |
| Input: menu pads | `eight_view_pads.h:104-106`: one borrowed SectionPad slot (the game has 5) | 5 | C, enough (one slot lent at a time) |
| **Menus** | `main_menu.part.h:28-55, 134` 4-button box, player count in a 4-bit field (13 fits); `menu_connect.part.h:27` + `reconnect.part.h:109-130, 216, 252` icon of 4 bars, lights as two rows; `menu_models.part.h:40-56` one model bank; `eight_view_layout.cpp:120-128` 2 columns x ceil(N/2) rows; `menu_texts.part.h:53` "first".."eighth" | 8 | B (picker, icon, model bank), A (layout, names) |
| Menus: game pages | `ControlsManipulatorManager` 5 player blocks per page ([18](18-menu-flow.md)); `SectionParams kPicksInGame = 4` (`guest_types.h:414`) | 4-5 | C, worked around by banks of 4 |
| HUD colours | `divider.part.h:109-114`, `wipe.part.h:176` `kExtraHudColours[kExtraLocals]`; `src/settings_overlay.cpp:2865-2868, 1685-1689` `kRgb[8]`, players 1..8 | 8 | A + four new colours to design |
| Results rows | `results_music.part.h:6-12`, `wipe.part.h:114-117`: rows animate as players 1-4, screens 4-7 use screen - 4 then a retint | 2 bands | B (one more band); the game's results are 12-row already |
| HUD drawing | `hle/hud_control_group.cpp:5-8`: drawn once per cell | — | perf only (section 5) |
| **Rendering** | aurora `lib/gx`, runtime `hle/gx`, `gx_worker.h`: no limit on views, viewports or EFB-copy pools found; frame interpolation keyed by viewport (`lib/gx/frame_interpolation.cpp:157`) | none | perf only; staging buffer B15 (section 4) |
| Replays | `hle/race_determinism.cpp:184-185, 643-649, 819` humans as a u32 racer mask, `racer >= 32` guard; `:233` `racer & 0xFF` | 32 | A |
| Ghost / save / network | No per-player save or ghost file sized at 8 found. The game's online structures are 12-player rooms and unused offline [I] | — | — |
| TV / director | `tv_director.part.h:183`, `audio_3d.part.h:501`, `detail_culling.part.h:1718`: arrays of 12 | 12 | A |

---

## 2. What grows cleanly and what is a hard limit

**Hard limits in the game's data (C), and what each means at 12:**

| Limit | At 12 |
|---|---|
| 12 racers | Exactly enough. 12 humans = 0 CPUs, so spectated-CPU screens and the CPU-only quirks (AI sees players 1-4) disappear at 12 and stay only for 9-11 players [V/I] |
| `hudPlayerIds[4]` | **Blocks 12 outright.** Screens 4+ must be answered from host state (race table) at every game reader. Already planned as audit A3 [V] |
| ModelDirector screen bits (4) | Bits for screens 4+ belong to other flags. Screen-exclusive models (POW, Blooper, Lakitu, Boo, drivers) need a side table per bank; today's side tables become arrays over banks [V] |
| ClipInfo 4 slots, Lakitu 4 players, sound manager 4 listeners, ambience 4 faders, 4 real input holders, 4-5 menu player blocks | All already handled by "the game's code run again for bank 1". At 12, run it for banks 1 and 2. Same mechanism, one more loop [V for the mechanisms, I that the third pass works unchanged] |
| Local count and screen count kept at 4 inside game code | No change: the caps are scoped and stay at 4 [V] |
| Sound budget table (8 screen counts a row) | Keep passing 4 as now [V] |
| `Item::Player +564 < 4` | Item sounds keep bank + slot, the slot stays < 4 [V] |
| Team size 6 | 6v6 fits [V] |

**Grows cleanly (A):** the counts header, aurora's `PAD_MAX_CONTROLLERS`, F10 port tables, `controller_ports.dat`
(already a counted block), pad slots and holders, race-table arrays, Pow/Gesso/trigger/Echo/ItemWarning arrays
(sized by `kMaxScreens`), the u16 culling mask, the u32 replay mask, HUD colour arrays (once four colours are
picked), menu ordinals, the vehicle-page 2-column layout, everything already sized 12 (TV director, budget lists),
and aurora's renderer (no view limits).

**Needs our own design change (B), smallest first:** two-digit `a_10..a_12` config keys; Switch light patterns
9-12; the results-row retint band; grid rows (`CalcDimensions`, HUD, wipe, dividers, coin stacks, tower); a
pass per bank for culling, listeners, ambience, item sounds, Lakitu; the menu model bank; the Multiplayer picker
("9-12 Players"); the connect/reconnect icon (4 bars per set).

**Pattern worth naming:** today "bank 1" is written as `screen - 4`, `screen % 4`, `screen < 4 ? A : B`, or one
shadow object. The safe route to 12 is to give the bank a type (`bank = screen / 4`, `slot = screen % 4`,
`kBanks = kMaxScreens / 4`) in step 2, so step 3 is a loop, not twelve hand edits.

---

## 3. Screen layouts for 12 on 16:9

The race EFB is **608 x 456 units** (`screens.part.h:459` [V]); the window shows it stretched to 16:9. Cell
aspect below is on a 16:9 display; pixels at 1920x1080. "vs 4x2" compares a cell's area with today's 8-player
cell.

| Grid | Cell (px at 1080p) | Cell aspect | EFB units per cell | Area vs 4x2 | Notes |
|---|---|---|---|---|---|
| **4x3** | 480 x 360 | **1.33 (4:3)** | 152 x 152, whole | 67% | Same width as a 4x2 cell, two thirds the height. The shape the Wii's own 4:3 screens were made for. Whole-unit edges, so the dividers stay crisp (the 3x2 layout's are soft because its edges fall between pixels, [21](21-six-screen-layout.md) [V]) |
| 6x2 | 320 x 540 | 0.59 (tall) | 101.3 x 228, fractional | 67% | Very narrow horizontal view (a 4x2 cell is already 0.89); HUD side margins collide; soft edges. Not recommended |
| 3x4 | 640 x 270 | 2.37 (wide) | 202.7 x 114, fractional | 67% | Letterbox strips like the game's 2-player split, but very short: little road ahead/behind visible vertically, HUD stacks run out of height. Not recommended |
| 3x3 (9 players) | 640 x 360 | **1.78 (16:9)** | 202.7 x 152 | 100% | Best for exactly 9: each cell is a small full screen. Fractional columns (like 3x2) |
| 4x3 with spare cells (10, 11) | 480 x 360 | 1.33 | 152 x 152 | 67% | Spare cells get the TV camera, as screens 6 (5 players) and 8 (7 players) do today ([21](21-six-screen-layout.md) [V]) |

**Recommendation:** 3x3 for 9 players, 4x3 for 10-12 (spare cells TV). [I] for the judgement; the geometry is
arithmetic.

**What each layout costs per screen [I/E].**
- **CPU:** the game thread pays per draw, not per pixel (opaque/translucent model drawing, materials, particles,
  [17](17-performance.md), half-rate notes [V]), so a 12-cell grid costs about the same per screen whichever grid
  it is. The one layout effect is the frustum: the game derives each camera's projection from its `GameScreen`
  width and height ([21](21-six-screen-layout.md) [V]), so a wider cell sees more objects to the sides. A 4x3 cell
  (1.33) sees wider than a 4x2 cell (0.89); expect **somewhat more draws per screen than at 8, maybe 5-15%** [E].
  A 6x2 cell would be cheaper for the same reason, and that is the only thing it has going for it.
- **GPU:** the cells share one framebuffer, so total pixels do not change with the screen count (the resolution
  multiplier is per window, backlog G2 [V]). What does grow is per-cell effect copies (bloom, depth of field, light
  maps: one set per screen, [02](02-per-screen-effects.md)): 12 sets instead of 8, each smaller. The GPU is mostly
  idle at normal settings today; at the high-resolution settings of G2 it may become the limit [I].
- **HUD:** the 4x2 HUD draws rank, lap and item at 0.62 of the 4-player size, the 3x2 at 0.72
  ([21](21-six-screen-layout.md) [V]). A 4x3 cell is as wide as a 4x2 cell but 2/3 as tall, so about **0.5** of the
  4-player size [E], placed on the cell's outer side as in 4x2. Readability at 0.5 on a 1080p TV across a room is
  the open design question; a playtest decides it.
- **Minimap:** today it sits at the screen centre (0.55 in 4x2). In 4x3 the centre is the edge between cells 6 and
  7 in the middle row, so it would cover two players' inner corners. Options: smaller at the centre, or in a TV cell
  when there is one (the user preferred the centre for 6, [21](21-six-screen-layout.md) [V]). Design call for the
  user.
- **The `CalcDimensions` hook assumes two rows** (`height = Height() / 2`, `screens.part.h:479` [V]) and only
  handles counts 6 and 8. It needs a rows parameter from one grid table (`eight_view_layout.h` already has a
  `Grid` description for the HUD, [21](21-six-screen-layout.md)).

---

## 4. Memory budget at 12

### Guest memory (the game's RAM)

| Item | At 8 today | At 12 | Basis |
|---|---|---|---|
| MEM2 size | 256 MiB, the maximum (the uncached view ends at the locked cache, `0xE0000000`) | same, cannot grow | [03](03-memory.md) [V] |
| MEM1 | 24 MiB, fixed | same | [03](03-memory.md) [V] |
| Race heaps | take whatever their parents have free (`GameScene::enter`) | same mechanism | [03](03-memory.md) [V] |
| **Headroom left in the race heaps at 8** | **never measured** | unknown | no doc has it [V: searched docs 03, 17, 44, 62] |
| Per-screen game structures: `GameScreen` 0x10C B, camera, ClipInfo slots, HUD controls (2 x 408 B per slot), `RaceBalloons` 196 B x 2 per slot, Pow/Gesso screen entries, Lakitu holder 40 B, audio listener 88 B | a few KB per screen | +4 screens: tens of KB | sizes from [46](46-localcount-inventory.md), [38](38-race-screen-table.md), `guest_types.h` [V]; total [E] |
| Per-screen EFB copies in guest RAM (bloom, depth of field, light textures) | one set per screen, sized by the cell | 12 smaller sets; total roughly flat (cells shrink to 67%) | [02](02-per-screen-effects.md) [I] |
| **Per-local-player kart/driver archives** | racers typed local load the player-detail archive (`RaceScene_OnEnter` types spectated racers local for the archive choice, [38](38-race-screen-table.md) 1b [V]) | 12 player-detail archives instead of 8 (and instead of the game's 4) | size per archive **not measured** [I] |
| Draw-threads alt view (if doc 53 ships) | ~830 private pages (3.3 MB) host-side copy-on-write | ~1.5x [E] | draw-threads stage 2 notes [V] |

**Verdict [I]:** the per-screen structures are noise. The only items that could matter are the per-player
archives, and the game sized them for 4 players on a 64 MiB console; the mod gives it 256 MiB. Likely fine, but
**measure before building**: log `EGG::ExpHeap::Create` (PAL `80226a1c` / `80226ac8`) and each race heap's free
space at the end of a race at 4 and 8 players, and the size of one player-detail archive. The guest heap check
(`MKW_GUEST_HEAP_CHECK`, [46](46-localcount-inventory.md)) catches overruns but does not report headroom.

### Host memory (aurora and runtime)

| Buffer | Size today | Use at 8 | At 12 [E] | Basis |
|---|---|---|---|---|
| Vertex buffer | 16 MiB (upstream 5) | ~2.1 MB of vertex streams a frame, less with the geometry cache | ~3.2 MB: fits | `aurora-buffer-sizes.patch`, [58](58-render-side-profile.md) [V] |
| Index buffer | 8 MiB (upstream 2) | well under | fits | same |
| Storage (uniform) buffer | 16 MiB (upstream 8) | 3-4 MB of uniforms a frame | ~5-6 MB: fits | [58](58-render-side-profile.md) [V] |
| **Staging buffer** | **24 MB** | **overflows at 240 Hz interpolation** (25,166,688 B asked), fine at 120 | overflow at about 160 Hz and up [E] | backlog B15 [V] |
| GX worker draw segments (draw threads) | 1.1-1.4 MB a frame | | ~1.7-2.1 MB | draw-threads stage 1 notes [V] |

**B15 has to be fixed (grow or chunk the staging buffer) before 12 screens with interpolation.** The rest has room.

---

## 5. Frame-time projection per link

**Inputs [V]:** at 8 screens today (conductor's numbers, geometry cache on): game thread **8.3 ms**, GX worker
**~4 ms**, aurora FIFO processor **~4.6 ms**, render worker **~3.3 ms**, GPU mostly idle. How each link grew from 4
to 8 screens, from earlier measurements:

| Link | 4 screens | 8 screens | Share that grows with screens | Source |
|---|---|---|---|---|
| Game thread | 6.4 | 10.8 | ~80% | [17](17-performance.md) Dec 1 profile pair |
| Game thread | ~4.6 | ~8.8-11 | ~90-100% | half-rate notes, Dec 6 (PC not quiet) |
| GX worker | 3.4 | 7.2 | ~100% | [07](07-profiling.md) (culling kept) |
| Render worker | 3.7 | 6.7 | ~90% | [07](07-profiling.md) |
| Audio (AX callback, inside the game thread) | 1.38 | 1.38 | 0% | [17](17-performance.md) |

The game thread's growth is drawing (+4 ms per 4 screens: models 3.5, particles 0.5, HUD 0.7), plus per-screen
view and world matrices (+0.5). Race logic grows only +0.4 for four more players; audio not at all (half-rate
notes, [17](17-performance.md) [V]).

**Model [E]:** `T(12) = T(8) x (1 + 0.5 x share)`, plus the pieces that grow faster than the screen count.

| Link | At 8 (now) | At 12 [E] | 16.7 ms reached at about [E] |
|---|---|---|---|
| **Game thread (busy)** | 8.3 | **11.6-12.5** from the slope; **+0.3-0.6** HUD (`ControlGroup::Draw` sorts all players' controls in every cell: x11 from 4 to 8 screens, [17](17-performance.md)); +0.2 race logic for 4 more players; +5-15% draws from the wider 4x3 frustum (on the drawing share) → **about 12-13.5** | **15-16 screens** |
| Game thread end-of-frame wait | ~0.6 | ~0.8 | |
| GX worker | ~4.0 | ~6.0 | ~22 screens |
| Aurora FIFO processor | ~4.6 | ~6.0-6.9 (repeats across screens are what the cache reuses, so it grows less than 1.5x) | ~20 screens |
| Render worker | ~3.3 | ~4.8 | ~27 screens |
| GPU (normal settings) | mostly idle | mostly idle; 12 effect-copy sets | not a limit at normal settings [I] |

**Which link breaks first: the game thread**, as at 8. On this PC (Ryzen 9 5900X) 12 screens at 60 fps leaves
roughly 3-4.5 ms of slack [E]. On a PC whose single core is ~25% slower, the same frame is ~15-17 ms: right at
the limit. Group-event PCs are not known; that is the real risk.

**What changes the picture:**
- The current performance tracks all cut the game thread's per-screen cost, which is exactly what 12 multiplies:
  per-screen draw threads (doc 53, P4), the draw-phase untangling (doc 63) and parallel karts (doc 64). Per-screen
  draw threads move most of the ~1 ms per screen off the one thread.
- Fallback if a PC can't hold 60: the game's own 30 fps split-screen rate with frame interpolation to 60
  ([28](28-wild-performance-ideas.md)); 12 screens at 30 fps has ~20 ms of slack [E]. Must apply to all screens equally
  (memory: no second-class screens).
- Cores: the busy threads are game, GX worker, FIFO processor, render worker (plus sound and, with draw threads,
  draw workers). Event PCs need at least 6 real cores [I].

---

## 6. Order of work

Sizes: S = up to 2 days, M = up to a week, L = 1-3 weeks. All [E].

The rule from memory still holds: players 5-8 parity comes first, so none of this should take a worker from parity
work. Steps 0-3 are groundwork that also makes the 8-player code cleaner, so they are worth doing early.

| # | Step | What it is | Size | Depends on |
|---|---|---|---|---|
| 0 | **Measure** | Race-heap headroom at 4 and 8 players (log `ExpHeap::Create` and free space), one player-detail archive's size; game-thread time at 4, 6 and 8 screens on today's build for a clean per-screen slope (fold into P9). Measurement only | S | — |
| 1 | **Screens 4+ out of guest memory** (audit A3) | Finish the race table ([38](38-race-screen-table.md) steps) so no mod code reads `hudPlayerIds[4..]` or the racer `+0x5` screen byte back; hook the game's few readers of `hudPlayerIds` (`RaceCameraMgr::__ct`, `Racedata_IsAutoCameraSlot`, the screen hand-out at USA `0x8052A9A0`) to answer screens 4+ from the table. Fixes the cup-id overlap at 8 as a bonus | M-L | — |
| 2 | **Finish the counts pass** (audit D7) | Replace the remaining literal 4s and 8s in menus, HUD, TV and culling with `eight_view_counts.h` names, and give "bank" a name (`kBankSize = 4`, `kBanks = kMaxScreens / 4`). A mechanical sweep: alone, right after a merge (CLAUDE.md) | M | — |
| 3 | **Banks for N** | Turn every "bank 1" mechanism into a loop over banks 1..`kBanks-1`: the ClipInfo spectator pass and its 4 slots, `g_spectatorClip`/`g_spectatorDistance`, the shadow sound manager listeners, ambience faders, `EchoMgr`, `ItemWarningMgr`, Lakitu holders, Pow/Gesso screen arrays (sized from `kMaxScreens`), model screen-bit side tables, the menu model bank. Each one flagged by a `static_assert` today (section 1) | L | 2 |
| 4 | **Layout** | A grid table for 9 (3x3), 10-12 (4x3); `CalcDimensions` with rows; HUD scale and sides per grid; dividers, minimap place, wipe, reconnect icon; spare cells as TV | M | — |
| 5 | **Pads 9-12** | Runtime pad slots 9-12, F10 rows, `controller_ports.dat` layout, holders for racers 9-12, rumble, player lights (4 LEDs: patterns for 9-12), HUD colours 9-12 (four new distinguishable colours, [11](11-player-colours.md)) | M | 2 |
| 6 | **Race build for 12 humans** | Racers 9-12 built local; 0 CPUs (the AI tables already hold racers filed as CPU, clamp 0..12, [46](46-localcount-inventory.md)); results rows (the game's results are already 12-row, [11](11-player-colours.md)); finish, Lakitu, FINISH!, name balloons; race table kinds for 12 | M | 1, 3, 5 |
| 7 | **Audio for 12** | Third bank of listeners and per-screen sound state; stereo pan by column for 4 columns (as 4x2 today) | M | 3 |
| 8 | **Menus** | "9-12 Players" (the Multiplayer box's 4 slots are used: another picker level), connect page with 12 boxes (4x3), 12 cursors on the shared roster, 12 vehicle boxes, drift/team pages, a third menu model bank, the connect icon glyph | L | 2, 5 |
| 9 | **Battle at 12** | Balloon and coin HUD, 6v6 teams, coin manager pointers ([24](24-battle-mode.md)) | M-L | 3, 6 |
| 10 | **TV for spare cells** | 9-player 3x3 has none; 10 and 11 players get 2 and 1 TV cells; the director picks for more than one | S-M | 4 |
| — | **Performance track** (separate) | Per-screen draw threads (doc 53), draw-phase untangling (doc 63), parallel karts (doc 64): each multiplies by 12/8 in value. Fix B15 (staging buffer) before 12 with interpolation | — | — |

**Total to a playable 12-player race from the menus:** steps 0-8, roughly **6-10 weeks of worker time** [E], with
1-3 parallel to 4-5. Battle and TV add 2-3 weeks.

---

## 7. First milestone: 12 screens running at all

**What it shows:** 12 screens in a 4x3 grid, all moving, at whatever frame rate they get, in a headless boot race.
It answers "does the engine draw 12 screens" and gives the first measured 12-screen frame times. It is not
playable by 12 people.

**Setup:** the boot race (`MKW_BOOT_SECTION`, `--race-players=4 --race-cpu`) with 8-view in spectator mode
(`MKW_EIGHT_VIEW=1`, no pads 5+): players 1-4 on screens 1-4, the 8 CPUs on screens 5-12 with chase cameras. That
avoids pads, menus, local typing, items-per-player and results for racers 9-12.

**Smallest set of changes (an experiment branch, behind a switch, `kMaxScreens = 12`):**
1. `kMaxScreens = 12`; `ScreensFor` returns 12 in spectator mode (keep `kMaxLocals = 8`, so the menu, pad and
   model-bank asserts stay quiet).
2. `CalcDimensions` 4x3 (rows parameter).
3. Cameras for screens 8-11 **without** writing `hudPlayerIds[8..11]`: build the cameras with the array as today
   (screens 8-11 reading a safe value), then write each camera's racer index (`RaceCamera +0x9C`) after the
   constructor, as `RotateTvCamera` already does for the TV screen (`tv_director.part.h:836` [V]). [I] that the
   constructor tolerates it; that is the main thing the milestone tests.
4. Culling for screens 8-11: run the second `ClipInfoMgr` pass a second time with the camera list shifted by 8, or
   for the milestone use the existing kill switch `MKW_EIGHT_VIEW_CULL=0` (doc 47 [V]) and accept the extra draws.
5. Screens 8-11 with no HUD, no Lakitu, no POW/Blooper and no listener (the asserts for those are left alone
   because the features stay 8-wide; their hooks must skip screens ≥ 8).

**Done means:** the race runs to the finish with 12 moving screens; a `MKW_CAPTURE_STEPS` frame shows the grid;
`MKW_PERF_STATS=2` gives game, GX worker, FIFO processor and render worker times at 12 to check against section 5.
**Size: about a week** [E], most of it in step 3 and in making the 8-wide hooks skip screens 8-11 safely.

**Then:** the second milestone is 12 humans in a race from the boot path (steps 1-6 of section 6: race table,
banks, pads 9-12, race build), and the third is the menus (step 8).

---

## 8. First milestone built (Dec 9, 2026, branch `w/twelve-m1`)

**What runs.** `MKW_TWELVE_VIEW=1` (test switch) with the boot race of 4 local players (`MKW_EIGHT_VIEW=1`,
pads 5-8 CPU-driven, boot section 0x23): 12 screens in a 4x3 grid, 152 x 152 EFB units a cell. Screens 1-8 are
exactly the 8-player race (HUD, Lakitu, listeners, pads 5-8); screens 9-12 follow racers 9-12 with chase cameras,
their own culling pass, POW/Blooper and flyover routes, the stale-view and shadow fixes. Headless case **M12** in
`Launcher/Pre-Playtest-Check.ps1` passes (race screens 4 -> 12, race ends, heap check clean, no unmapped touch).

**Game thread [V, one run each, 60 fps, no playtest perf switches, same build]:** 8 screens 8.67 ms median game
busy, 12 screens **12.57 ms** (11.7-13.6): about +1 ms per added screen, inside section 5's 12-13.5 ms.

**What the game itself needed for 12 (found by running it):**
- `hudPlayerIds[8..11]` stay off the game's array. `RaceCameraMgr::__ct` gets screens 9-12's racers in the 4 bytes
  after `[4..7]` for the length of the call only, then each camera's racer (`RaceCamera +0x9C`) is written again.
- `RouteHolder::Init` (USA 0x806DC884) sizes its two arrays (routes; routes x screens of controllers) with **8
  spare slots**, and `OpeningPan::Init` (the course flyover) adds one route per screen into them: 12 screens wrote
  4 routes past both arrays. Its two `new[]` get one slot more per screen past 8 (hooks on `RouteHolder::Init` and
  `new[]`, PAL 0x806F0AD8 / 0x80229DF0). Raising the KMP count instead made Init read past the course's routes.
- POW, Blooper, item warning, sound trigger and echo managers: grown to one entry per race screen (8 as before at
  6 and 8 screens).
- The six-screen TV rule is off in the 4x3 grid (it had turned screens 9-12 into TV screens).

**Still 8 wide (screens 9-12 have none of these yet, the next milestone):** HUD slots and colours, name balloons,
FINISH!, Lakitu, 3D listeners and per-screen audio, ambience, item sounds, the results rows, Boo groups. The race
table gives screens 9-12 `kEvChaseCamera | kEvRaceWaits` only (`FlagsFor`); every hook for those features checks
`screen < kBankedScreens`. The minimap sits on the centre edge between cells 6 and 7 (section 3's open question).
HUD: elements at 0.5 of the 4-player size, place numbers nearer the outer bottom corner (user, Dec 9).

### The screen interface (the tidy, same change)

One place answers each of "how many screens", "which racer is on screen N" and "where is screen N":

| Question | Where | Notes |
|---|---|---|
| Counts | `eight_view_counts.h`: `kNativeLocals` 4, `kMaxLocals` 8, `kBankedScreens` 8 (screens with every feature), `kMaxScreens` 12 (the grid), `kExtraScreens` = 8 - 4 | Bank tables are sized `kExtraScreens` and indexed `screen - kNativeLocals` behind `screen < kBankedScreens` |
| This race's count | `g_state.screens`; `EightViewScreenCount()` for files outside the unity build | |
| Racer on screen N | `ScreenRacerAt(screen)` (`race_table.part.h`): the race table, else the game's `hudPlayerIds` (screens 0-7 only) | Replaces the `ScreenRacer(i, settings.HudPlayerId(i))` pattern in items, Lakitu, balloons, wipe, TV director/tower |
| Kind / features of screen N | the race table (`RaceTableLive().At(s)`, `FlagsFor`) | 12 entries |
| Grid shape | `kGrids` / `GridFor(count)` / `RaceGrid()` (`screens.part.h`): 6 -> 3x2, 8 -> 4x2, 12 -> 4x3; `GridColumns/Rows/Column/Row` | `CalcDimensions` reads the same table |
| Cell of screen N | `CellInLayer(s, halfW, halfH)` (HUD layer, y up), `CellInViewport(s, x, y, w, h)` and `ScissorToCell` (EFB, whole-unit columns) | HUD, wipe, coin stacks use them; the dividers draw a second horizontal line for 3 rows |
| Screens per pick | `ScreensFor(locals)` | named counts, no literals |

**Outside it still (later work):** the menus' own layout (`eight_view_layout.cpp`, 2 columns), the divider's column
positions (`CellEdge` directly), the TV tower's normalised board cell, `ColumnPan`'s 4-column table, and the banks
themselves (one shadow object per feature for screens 4-7: section 2's "a pass per bank" is done only for culling).
The literal 4s left in the touched files are the game's own 4-entry tables (ClipInfo slots, colour RGBA, pane
vectors), not screen counts.

---

## 9. Milestone 2: screens 9-12 like 1-8, HUD per grid (Dec 9, 2026, branch `w/twelve-m2`)

**Banks for N.** `eight_view_counts.h` has `kBankSize` (4), `kBanks` (3), `BankOf(screen)`, `BankSlot(screen)`. Every
"bank 1" mechanism now loops over banks 1..2: the culling pass (milestone 1), the Lakitu holder (one per bank), the
shadow sound manager with its 4 listeners (one per bank; the mixing hook runs the 3D engine once per bank and folds
all 12 into left/right by column), ambience faders (one shadow per bank), the item-sound bank (a number now, not a
bool), the sound budget (+1 kart and voice place per extra screen, up to 8). The race table gives screens 9-12 the
same flags as 5-8; HUD slots, name balloons and the results rows go to 12.

**What the game needed (found by running it) [V]:**
- `Racedata::GetPlayerIdOfLocalPlayer` (USA 0x8052D428, PAL 0x80531F70) is `hudPlayerIds[slot]` with no bound: the
  HUD controls of slots 8-11 showed other racers' places. Slots 8-11 now answer from the race table (hook).
- `Lakitu::Manager::CreatePlayers` reads `hudPlayerIds[screen]` and `Lakitu::Player::LoadGraphics` keeps a per-screen
  table that ends at 8: bank 2's Lakitus are built as screens 4-7 (racers 9-12 lent into `hudPlayerIds[4..7]`, the
  screen count 8 for the call) and get their real screen afterwards.
- Results rows ask the row animation for "screen 8-11" (only 0-6 exist; crash at the 12-screen results): mapped to
  the bank slot like 5-8. Rows 9-12 keep players 1-4's colours until players 9-12 have colours (menu worker).

**Lakitu for screens 9-12: not yet (memory) [V].** A bank of 4 Lakitus loads 587 KB into the MEM1 race heap (7.2 MB):
**1246 KB free at 8 screens, 396 KB at 12** (heap check, M8/M12). Loading bank 2 failed inside
`ModelDirector::LinkAnimation`. The holder is now made only when the heap has room (log line "Lakitu: none for
screens 9-12: ..."). Next step: load bank 2's Lakitu graphics from a MEM2 scene heap (the scene's heap fields aren't
mapped in our types yet), or free ~200 KB of MEM1 elsewhere. This is section 4's "measure the race heaps" answered:
MEM1, not MEM2, is the limit at 12.

**HUD per grid (doc 71 options B and C; user's pick).** The grid table (`kGrids`, `screens.part.h`) holds each grid's
HUD sizes: element (rank, lap, item, battle points) 0.80 / 0.72 / 0.62 of the 4-player size at 6 / 8 / 12 screens
(was 0.72 / 0.62 / 0.5), minimap 0.40 / 0.55 / 0.45 (6 screens: smaller, user Dec 9), battle timer 0.60 / 0.55 / 0.50, balloons 0.75 / 0.70 / 0.65.
At 8 and 12 screens (`compact`): the lap counter is "1/3" without the word LAP (pane `lap_text` drawn at scale 0),
the digits at 0.85 so the place stays the biggest thing in the cell (user: 1.3x felt too large), in the cell's
outer bottom corner; the place beside it on the same bottom line, inward of it, not stacked on it (user: the two
fought over the corner; as in Mario Kart 8 Deluxe's split screens); name balloons only for racers on a screen
(CPUs' at scale 0). The minimap stays
at the screen centre in 4x3 too (user; a corner-of-cells spot was tried and dropped).

**Checks [V]:** M12 PASS (HUD, balloons, places on 9-12; heap clean), M8 PASS, B8 PASS, Test-SimDiff PASS (races
unchanged), Visual-Check 7/7 identical on the 4P case (1-4 screens unchanged; 8-screen frames change by design).
**Game busy at 12 screens, 60 fps, one run: 13.3 ms median (12.4-14.4)**, 8 screens 8.6 ms, 6 screens 6.7 ms on the
same build (milestone 1: 12.6 ms without screens 9-12's HUD, listeners and balloons).

**Seen in passing (pre-existing, also on d45d9880 and the MergePlay exe):** in the boot test race the place of the
two leaders (Mario, Funky Kong) is missing at race step 1500 and back by 1800; not seen in the Visual-Check race.

---

## 10. Milestone 3: 9-12 players (Dec 9, 2026, branch `w/twelve-m3`)

### Grids per player count (step a)

The user's rules (Dec 9): "9 player should be a 3 by 3 layout, 10 player should either have 2 spectator cams or a
3 2 3 2 layout, and 11 should be 3 by 4 with spectator cam, and then 4 by 3 for 12 player... 4 should be on the
width". The grid table (`kGrids`, `screens.part.h`) describes a grid as equal-width columns, each with its own
number of rows (`columnRows`), so every cell, divider, scissor, HUD cell and `CalcDimensions` come from one place.

| Players | Grid | TV screens | Picture (headless, step 1500) |
|---|---|---|---|
| 9 | 3x3, cells 16:9 | none | *(picture removed from the repo: 9, `66-grid-9.png`)* |
| 10 | 4x3 (default) | 2: the TV director's shot, and the best-placed racer the first isn't showing | *(picture removed from the repo: 10, `66-grid-10.png`)* |
| 10 | 3-2-3-2 (`MKW_TWELVE_TEN=3232`, for comparison) | none; columns of 3 and 2 cells, so cells differ in height (1:1.5) | *(picture removed from the repo: 10x, `66-grid-10x.png`)* |
| 11 | 4x3 | 1 | *(picture removed from the repo: 11, `66-grid-11.png`)* |
| 12 | 4x3 | none | (section 8) |

Recommendation [I]: 4x3 with 2 TV cells for 10 (equal cells, the same size as 11 and 12); the user decides.
3-2-3-2's dividers are drawn line by line (`DrawGridDividers`); the other grids shift the game's "+".

**Found on the way:** a results row (and the TV tower's rows, filled directly) asked the row animation for "screen
8-11" (a row has 7: players 1-4, plain, team red, team blue): crash at the end of 10-11 player races. Every fill
now maps an out-of-range request to the bank slot, and the tower fills through the same hook.

**Open [V]:** 9 players at 4x MSAA run at 27 fps: the render worker takes 21 ms a frame with the 3x3 grid only
(6, 10, 12 screens at 60 fps with MSAA on; 3x3 at 60 fps with MSAA off, render 9 ms). An MSAA path in aurora with
the 3x3 cells; reported to the conductor (graphics).

### Players 9-12 (step b, first part)

- **Counts:** `kMaxLocals` 12 (`kExtraLocals` 8). `kEightLocals` (8) names the 5-8 / 9-12 menu ranges, which used
  `kMaxLocals` before; `kMenuExtraLocals` (4) is the pick pages' bank (players 5-8 pick, the game's 4 slots copied
  once).
- **Pads:** aurora `PAD_MAX_CONTROLLERS` 12 (aurora `c6e7f4e`), Switch light patterns for players 9-12 (0xA, 0xB,
  0xE, 0xC), test pads 1-12 (`MKW_TEST_PADS`), config ports 1-12 (`<button>_10` .. `_12` keys), solo player up to 12.
- **Race:** a 9-12 pick gives players 5-N pads (`PadSlotCount`): racers 9-12 are local from the build and driven by
  pads 9-12 (extra pads 5-8), as players 5-8 are by pads 5-8. Without a pick (`MKW_TWELVE_VIEW` alone) all eight.
- **Connect page:** players 9-12's boxes are ordinary extras: they join with their pads (press A), in their
  colours. Their grid icon shows player 8's (the indicator font has 8 grid glyphs; writing 12 overran the font).
- **Pick pages (step b2):** players 1-8 pick on the shared pages as in an 8-player game, then players 9-N pick in a
  round of their own on the same three pages (the older "round" way of `eight_view_picks.cpp`: bank 1 = players 9-N
  on SectionPad slots 0-3, driven by pads 9-N; the menu count is N - 8). It starts from the shared drift select's
  way on, also when players 5-8 finish after players 1-4 (the held call). Their picks are kept after players 5-8's
  and written into racers 9-N at every race setup. While the round runs, players 5-8's tags, figures and boxes are
  hidden. `MKW_TWELVE_NO_PICKS` skips the round (players 9-N then race the CPUs' picks).
  Open: the round's cursors have players 1-4's colours, not 9-12's; the course page after it shows players 1-8's
  karts only; team VS with 9-12 players has no round yet (they race the CPUs' picks).
- **No CPU with a player's character (B21):** the check that re-picks a CPU with a player's character ran only
  when players 5-8 finished picking; a CPU re-rolled after that kept it. It now also runs at every race setup
  (Racedata::InitRace) over players 1-N with picks (1-12 after the round), with a last-resort swap to a free
  character of the same weight class, and logs the verdict (`cpu picks: race setup: ...`). Check case CPUPICK
  plants a clash (`MKW_TEST_CPU_CLASH`); SOLO and SOLO12 expect the verdict.
- **FINISH! too low on the left (B22):** a window-shape bug. The game moves the countdown / FINISH! control to its
  quadrant's middle x and a fixed y of +-114 units, the quadrant's middle only on a 16:9 canvas (456 high). On a 4:3
  window (canvas 608 high) the quadrant-to-cell mapping read 114 as near an edge: FINISH! sat low in the cells
  using a top quadrant's layout (columns 1-2 of 4x2) and high in the others. Fixed: the control is centred in its
  cell from the cell's own centre (`CentreCountInCell`), checked at 4:3 and 16:9 (8 screens) and 16:9 (12), the
  countdown too. The HUD layout rule (doc 73, H2) should place every element this way, from the cell, at any
  resolution (user, Dec 9).

**Checks:** M12 (pads on racers 9-12), M9, M10, M11, SOLO12 (12 players through the menus: all 12 join, players 9-12
pick in their round, pads 9-12 drive racers 9-12 with those picks, no CPU with a player's character) PASS.

### Lakitu for screens 9-12 (step c): not done

Bank 2's four Lakitus need about 590 KB in the race's MEM1 heap, which has about 230-400 KB left with 12 screens,
so the bank is skipped (logged "Lakitu: none for screens 9-12"); screens 9-12 have no Lakitu at the start, after
a fall or when reversing. Tried (Dec 9): building the bank with the scene's MEM2 heap (GameScene +3224) as the current
heap. It crashed in Lakitu::Player::LoadGraphics -> ModelTransformator::PlayAnmNoBlend as the short MEM1 heap
did, so LoadGraphics allocates from a fixed heap, not the current one. Next: find the heap LoadGraphics and its
model loads use and give bank 2 a MEM2 heap there, or free about 200 KB of MEM1 elsewhere in a 12-screen race.

### Leftovers (step d)

The divider's column edges and the stereo pan by column read the grid table for any column count. The TV tower's
board cell already came from the cell (step a). The menus' own layout (`eight_view_layout.cpp`) keeps its 8 places:
players 9-12 pick in a round of their own on players 1-4's places.

### The 12-player leftovers (Dec 10, 2026, `w/twelve-left`)

- **(a) The round's colours:** while players 9-N's pick round runs, the menus' player colour table (PAL 0x80895CC0,
  24 bytes a player: colour A, B and the single colour S, s16 RGBA; the select pages colour players 1-4's boxes and
  cursors from it) holds players 9-N's colours in its entries 1-4; the table is put back when the round ends
  (finished, backed out, or a section exit).
- **(b) The course page with players 9-12's karts: not done.** Their pictures need a third menu model bank (kart
  records, archive loaders in holders 8-11, driver slots and 4 more render textures); `menu_models.part.h` is written
  for one extra bank (its static_assert says so). Memory is not the limit (the scene's MEM2 heap has ~151 MB free;
  four more karts need ~4.4 MB). A refactor of that file to N banks, best done with local test runs.
- **(c) Team VS:** players 9-N's round also runs in team VS (from the shared drift select, before the team page;
  the team page then places them as before). Check case TEAM12.
- **(d) Results and settings:** players 9-12's result rows already get their colours (`RecolourResultRow` covers
  every colour slot up to 12); solo testing's "Drive as player" goes to 12. The F10 controller rows already list 12.
- Found on the second PC: its save has VS "CPU: None", so SOLO12 there needs `w/no-cpu-vs` c5610365 (fills racers
  9-12 from their picks) to get 12 screens; with main's fill, racers 9-12 stay empty and the race has 8.
### L1 (Lakitu for screens 9-12): two tries, not solved (Dec 10, 2026, `w/lakitu`)

- `Lakitu::Player::LoadGraphics` (USA 0x8071E0D4) allocates its object with plain `new` (the current heap), binds the
  BRRES (`ModelDirector::BindBRRES`, `LoadWithOption`) and links five animations (`ModelDirector::LinkAnimation`,
  USA 0x80559A6C). `LinkAnimation` allocates with `new(68, heap, 4)`, heap = `*(holder + 16)`, holder = a global pair
  at PAL 0x809C1850 (USA 0x809BD090), picked by the director's +60 (0 or 1). At 12 screens holder 0 is 810E9934
  (heap 810E985C, MEM1) and holder 1 is null.
- Try 1: the scene's MEM2 heap (GameScene +3224) as the current heap during bank 2's `CreatePlayers`: crash in
  `ModelTransformator::PlayAnmNoBlend` (reads 0x524D4379, the low-memory game ID: a null result dereferenced).
- Try 2: also holder 0's heap pointer set to the MEM2 heap for the call. `LinkAnimation`'s object now comes from MEM2
  (0x925C9F54), but the same crash follows: something else in the animation setup fails (the g3d animation objects'
  own allocator, or a resource lookup), not that heap. Reverted.
- Next, with local runs: trace `ModelTransformator::LinkAnimationByName` / `Bind` (0x805515FC / 0x80553838) for the
  null, or measure which MEM1 users at 12 screens could move (the race heap has 230-400 KB left; a bank needs ~590 KB).
- Meanwhile the B24 guard keeps a 9-12 pick in battle at 8 screens (players 9-12 sit out; logged; check case B12).
- **Try 3 works (Dec 10, 03:10):** the model heap holder also carries the g3d allocator at +24 (an EGG::Allocator over
  its heap), which `LinkAnimationByName` passes to `AnmObjChrRes::Construct` / `AnmObjChrBlend::Construct`; try 2 had
  moved only +16. With both (+16 the scene's MEM2 heap, +24 an EGG::Allocator made over it, PAL 0x8020F62C) and the
  MEM2 heap current for bank 2's `CreatePlayers` (`Mem2ModelScope`, `lakitu.part.h`), screens 9-12 have Lakitu:
  "screens 9-12's bank built in the MEM2 heap: MEM1 234 KB -> 234 KB, MEM2 154351 KB -> 153763 KB" (M12 on the
  second PC, Lakitu in all 12 cells at the countdown). The race heap is untouched.
- **12-screen battle still crashes** (test switch `MKW_TWELVE_BATTLE=1`): in the game's own `LoadGraphics` for players
  1-4, with ~450 KB of the race heap free, and also when those four were built in MEM2 the same way. So it is not
  memory alone (an object the crash reads is still in MEM1: another heap holder or a missing resource in battle).
  The B24 guard stays: a 9-12 pick in battle has 8 screens.
- **12-screen battle works; the guard is off (Dec 11, 2026, user's decision, `w/battle-12`).** The Lakitu crash above
  was already gone after the B33 change (the game's own four in MEM2 when the race heap is short); no one had run a
  12-screen battle since. What still crashed was time-up: the end-of-battle point hook (`KMP_GetHolderMSPT`,
  `screens.part.h`) lent points to racers 5-8 only, so racer 9 read address 0 as its point. Racers 9-12 now share
  players 1-4's points on the other side from 5-8, and Coin Runners makes a coin stack for screens 9-12 too.
  Balloon battle and Coin Runners both ran clean at 12 screens on all 10 arenas with the heap check on (30-40 s,
  CPU-driven; race heap free 216-737 KB in balloon battle, lowest on arenas 0x26, 0x28 and 0x24). A 9-12 pick in
  battle now has 12 screens; `MKW_TWELVE_BATTLE=0` puts the 8-screen cap back. Check cases B12, C12, B12CAP.
  Not looked at: a full-length battle with real pads; the Boos (built for at most 8 local players).
### (b) Players 9-12's karts on the course page: the design (Dec 10, 2026, not built)

Read through on `w/course-bank`; stopped after the first box (the brief's "if the menu model code fights you,
write it up"): it is a careful ~300-line change across five menu files, better built with local test runs.

What assumes one extra bank today (`menu_models.part.h`, `menu_kart_select.part.h`, `menu_course_select.part.h`):
- **One global bank** `g_bank` (driver slots, renderer blocks, kart records, archive loaders, heaps), swapped in by
  `EightViewMenuModelsB(bool)` from ~15 call sites (character, kart, drift, team and course pages; the
  `NoteModelControl` / `DriverModelControl` hooks).
- **Textures:** `MenuModelMgr_Init` makes 4 more (`new[kMaxLocals * 4]` already holds 12 pointers, only 8 filled);
  `RendererMenu_DrawModels` raises the model count to 8; `MenuModelMgr_Draw` maps indexes 4-7 to bank 1's slot i-4.
- **Kart archives:** players 5-8 load into ArchiveMgr kart holders 4-7 (`LoadExtraKart`, the
  `GetKartArchiveFile` hook adds 4; a static_assert guards going past 8); `FreeExtraKarts` unmounts 4-7. The ArchiveMgr
  has 12 holders (the race's racers), so 8-11 are free in the menus too.
- **Earlier picks** (`PutEarlierPicks`) refill bank 1 from players 5-8's picks after each new menu scene; players
  9-12's picks sit after them in the store (index 4-7, `EightViewPicksForRace` already returns 8).

The change:
1. `g_bank` becomes `g_banks[kExtraBanks]` (bank 1 = players 5-8, bank 2 = players 9-12); `EightViewMenuModelsB(bool)`
   stays as `EightViewMenuModels(1, on)`; a control's bank comes from a small table filled where the control is made.
2. Textures 8-11 made in `MenuModelMgr_Init` for a 9-12 pick; `DrawModels` count up to 12; `Draw` index 8-11 -> bank 2.
3. Bank 2's kart heaps (4 x 0xE1000 + a 0xC8000 buffer from the scene's MEM2 heap, ~4.4 MB; ~151 MB free), loaders
   for holders 8-11 (the hook adds 4 x bank), `FreeExtraKarts` unmounts 8-11.
4. `PutEarlierPicks` for bank 2 from picks 4-7 (players 9-12 only have picks after their round, so bank 2 fills when
   the course page's scene starts).
5. Course page: `BuildCourseModels` adds 4 more `NoteModelControl`s for players 9-12 (bank 2, slots 0-3);
   `LayOutCoursePage` lays out 12 (6 rows a side; the row pitch already scales with the count).
Checks: SOLO12 reaches the course page (capture its frame), M8 / SOLO unchanged (bank 2 only with a 9-12 pick).
- **Built (Dec 10, 2026, `w/course-bank`):** the bank code runs on a current bank (`Bank()` over `g_banks`,
  `BankScope`); bank 2 = players 9-12 (kart holders 8-11, models and textures 8-11, refilled from their picks once
  their round has given them picks). The course page shows all 12 with their karts. One step the design missed: the
  pictures need a chosen kart (`MenuKartModelMgr::SetKartModel`), which the vehicle select gives players 5-8; bank 2
  (and bank 1 after "Next race") now asks for its pick's vehicle once its kart models are built. Checks: SOLO12
  (capture of the course page), M8, SOLO pass.
