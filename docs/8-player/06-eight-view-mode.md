# 6. Experimental 8-view mode

Part of the [8-player research notes](README.md).

A playable prototype for getting a feel for 8 split-screen views, using the normal menus.

- **When it activates:** start a **VS race with 2, 3 or 4 local players** while `MKW_EIGHT_VIEW=1` is set.
- **What changes:** the screen count doubles. 2 players get 4 views (the game's own 2×2 layout); 3 or 4 players get 8 views in a 4×2 grid.
- **Who's on the extra views:** the first CPU racers without a screen. You still have at most 4 controllers; the extra views spectate CPUs, which is the closest thing to 8 players the game can show without the input work in [04-input.md](04-input.md).

Code: [runtime/src/hle/eight_view_mode.cpp](../../runtime/src/hle/eight_view_mode.cpp). With the variable unset, every hook passes straight through.

## Running it

**From the menus:** run `%LOCALAPPDATA%\Programs\WiiCompiled\Play-8View.cmd`. It sets `MKW_EIGHT_VIEW=1` (and `MKW_PERF_STATS=1`) and starts the build in `Experiment\`. Then choose Multiplayer → VS with 2–4 controllers.

**Without four controllers:** `--race-players=N` (added to [boot_race.cpp](../../runtime/src/hle/boot_race.cpp)) boots straight into a VS race on Luigi Circuit with N local racers, all driven by the CPU:

```powershell
$env:MKW_EIGHT_VIEW = "1"; & "$env:LOCALAPPDATA\Programs\WiiCompiled\Experiment\WiiCompiled.exe" --race-players=4
```

It still boots through the 1-player VS section, so the HUD for players 2–4 may be missing in that mode; the menu route doesn't have that problem. `MKW_BOOT_SECTION=27` boots the 4-player VS section instead, with the full HUD.

**One controller, seven CPUs:**
- **Boot shortcut:** add `--race-human`, and racer 1 is driven by GameCube port 1 while the other local racers stay CPU driven:

  ```powershell
  $env:MKW_EIGHT_VIEW = "1"; $env:MKW_BOOT_SECTION = "27"; & "$env:LOCALAPPDATA\Programs\WiiCompiled\Experiment\WiiCompiled.exe" --race-players=4 --race-human
  ```

- **From the menus:** set `MKW_HUMAN_PLAYERS=1` (1–3), join with as many controllers as you want local players, and local players above that number are driven by the CPU while keeping their screens.

**Why the boot shortcut needed more than a channel (fixed Nov 29, 2026):** a race slot in `SectionPad` is `{current id, new id, status, controller holder}`. Each frame `SectionPad::Update` (PAL `0x8061AF20`) asks the slot's holder which controller it has and recomputes the new id (`(port + 1) << 8 | 0x24` for a GameCube pad). The slot is live only while the two ids match; otherwise it shows "Communication with the controller has been interrupted". Joining from the menus attaches the controller that pressed A to the holder (`Input::Manager::ConnectController`, USA `0x8051FA48`). The boot skips the menus, and the race section resets the holders, so the boot's `SectionPad::Update` hook attaches GameCube port 1 (`Input::Manager` `+0x3BA0`) to holder 0 the same way (`RealControllerHolder::SetController`, PAL `0x80521554`) whenever slot 0 expects it. This also fixed the plain 1-player `--race` boot, which showed the popup too.

**Test switch:** `MKW_EXP_PAD_HOLD_A=1` makes port 1 report a connected pad that taps A, then holds it (no controller needed; [pad.cpp](../../runtime/src/hle/input/pad.cpp)).

The log (`%LOCALAPPDATA%\WiiCompiled\Logs\<run>\console.log`) shows `[eight-view]` lines when the mode activates and assigns screens.

## How it works

The mode raises the race screen count (Racedata+0x25) when `Racedata::InitRace` sets up the race, and lets the game build the extra screens itself: the renderer list, cameras, fog, post effects, lens flare and per-screen effect arrays all size themselves from that count ([01-split-screen.md](01-split-screen.md)). Everything else in the file works around a place that assumes at most 4 screens.

| Hook (PAL) | Problem at 8 screens | What the hook does |
| --- | --- | --- |
| `Racedata::InitRace` `0x805302C4` | Entry point | Doubles the screen count for VS races with 2–4 local players and picks the CPUs to spectate. The raw count at +0x7 is left alone (8 there overran a driver table) |
| `RaceScene::OnEnter` `0x80553C50` | Archives are loaded by racer type: CPUs get only the low-detail `_4` kart/driver archive, but once a CPU has a camera the kart and driver code treat it as a screen owner and look for hi-detail data | Loads the spectated CPUs' archives as a local racer's (type temporarily 0), with the native screen count |
| `RaceCameraMgr::__ct` `0x805A8468` | Cameras follow `hudPlayerIds[screen]`, a 4-byte array; entries 4–7 overlap `settings.cupId` | Writes the spectated racers into `hudPlayerIds[4..7]` and their screen index, just before the cameras are made |
| Racedata helper `0x80531FC8` (MAP name `LoadNextGPTrack`, called only by `RaceCamera::Update`) | Returns "automatic camera" when `hudPlayerIds[screen]` isn't a local racer: the race-end TV camera (`AutoCameraMoverRace`), which cuts between fixed track cameras (KMP `CAME`), so the spectated racer was often tiny or out of shot | Returns 0 for screens 4–7: they get the normal chase camera |
| `Racedata::HandleRaceFinish?` `0x80531F80`, `RaceScene::OnExit` `0x805549B0` | cupId overwritten by `hudPlayerIds[4..7]` | Restores the real cupId around race-finish code and when the race scene exits |
| `Kart::Manager::__ct` `0x8058FB2C` | Driver and kart setup index small tables with the screen count | Builds karts with the native count (and the real cupId) |
| `DriverController::Load` `0x807C8758` | Same, through the global screen-count copy | Global copy temporarily 4 |
| `Kart::BRRESHandle::__ct` `0x80576B3C` | A screen owner gets two kart models toggled per screen with ModelDirector bits that collide above screen 3 | Spectated CPUs get the single all-screens model (the game's own 3-player filler setup) |
| `GameScreen::CalcDimensions` `0x80566E38` | No layout above 4 screens | 4×2 grid for 8 |
| `ClipInfoMgr::Update` `0x80787774` | Fixed 4-entry frustum array (heap overflow at 8) and 4 flag bytes per object | Runs twice with the global count at 4: first with the camera list (`0x809C1868`) shifted to cameras 4–7, saving each object's flags for screens 4–7, then normally for screens 0–3 |
| `ModelDirector::SetDisableDrawScnOptionsFromClipInfo` `0x8055D554` | Screens 4–7 read the next object's bytes as flags | Screen folded to 0–3, with that slot's flag swapped for the saved screen 4–7 flag during the call |
| `ModelDirector::SetAllScnOptionsFromClipInfo` `0x8055D448` | A model culled on screens 0–3 is switched off entirely (no calc, no draw anywhere) | Treated as visible while any of screens 4–7 sees it. Without this, spectated karts far from the 4 humans vanished |
| ObjFIB per-screen `0x807A7D90` | Screen index past the 4-entry array | Folded into 0–3 |
| `ModelDirector::UpdateVisibility` `0x8055CC0C` | Screen bits 4–7 collide with the "visible", "init" and default flags | Screens 4–7 map to a screen 0–3 the model is visible on, or hidden on for screen-exclusive models |
| `ShadowModelsMgr::Draw/Draw2` `0x805B8E70` / `0x805B8F40` | Same bits, read from the current screen | Screen index temporarily 0 while shadows draw on screens 4–7 |
| `Lakitu::Manager::CreatePlayers` `0x8071E480`, `Item::GessoMgr::__ct` `0x807A90A0`, `Item::PowMgr::__ct` `0x807B1D18`, `Audio::RaceMgr::__ct` `0x80710688` | Fixed 4-entry arrays sized from the screen count | Built with the count at 4: screens 4–7 get no blooper or POW overlay (their Lakitus and audio listeners are made separately, see the HUD section and "Known limitations") |
| `Audio::ItemWarningMgr::CreateInstance` `0x806F7EE8`, its `__dt` `0x806F80AC`, `operator new` `0x80229DCC` | A 4-entry per-screen array that `Init` fills for every screen (memory overrun at 8) | Allocated with room for 8 (see "Item warning sounds" below) |
| `Pages::RaceHUD::GetCtrlRaceBaseCount` `0x80857B08`, `InitCtrlRaceBase` `0x80857CC0`, `Page::AddControl` `0x8060246C`, `snprintf` `0x80011938` | Per-player HUD controls (rank, item window, lap, …) are built for the local player count only, and layout variants `CtrlRace<Name>_<count>_<slot>` exist for slots 0–3 | The HUD is built with the local count at 8. Controls for slots 4–7 get a human slot's variant name (so they load that quadrant's positions) but keep their own slot (+0x190), so they show `hudPlayerIds[4..7]`. The built controls, their variant names and owning slots are recorded for the placement code |
| `RendererRaceUIScreen::Draw` `0x805B41AC` | Per-player layers (name balloons) exist for screens 0–3 only; others draw player 1's | Human screens draw unchanged (the game sizes the layer to the cell); spectator screens draw nothing |
| `RendererRaceUIOrtho::Draw` `0x805B42D8`, `Page::Draw` `0x8060235C` | The shared HUD layer puts each player's HUD in a 4-player quadrant; the divider is a `+` | While the race HUD page draws, each per-player control is moved into its own cell (see "HUD"); the divider control is drawn twice more, shifted |
| `ControlManipulator::GetHudSlotIdColor` `0x805F0440` | Player colours exist for slots 0–3 only | Slots 4–7 get purple, orange, cyan and magenta (the complements of the players above them) |

`aurora` also needed bigger per-frame GPU buffers: with culling off, an 8-view frame overran the 2 MiB index buffer ([aurora-buffer-sizes.patch](aurora-buffer-sizes.patch)).

## First results (Nov 28, 2026, NTSC-U, `--race-players=4`, Luigi Circuit)

- **Runs:** 8 views in a 4×2 grid, each following its own racer. A 90-second headless run and a windowed run finished with no crash and no unmapped memory reads.
- **Game-thread busy time per frame** (`MKW_PERF_STATS`, steady state):

  | Case | avg | p95 |
  | --- | --- | --- |
  | 4 players, normal (headless) | ~9.1 ms | ~10.7 ms |
  | 4 players, 8 views (headless) | ~14.5 ms | ~16.5 ms |
  | 4 players, 8 views (windowed, 854×480) | ~13 ms | ~14.5 ms |

- **Windowed frame rate:** 30 fps, the same as the normal 4-player race: the game runs 3–4 player split-screen at 30 fps by design. Every thread finishes well inside the 33.3 ms frame; see [07-profiling.md](07-profiling.md).
- **HUD:** fixed; see "HUD" below. The first version left the human HUDs in the 2×2 quadrants.

## HUD

**How the multiplayer VS HUD is built** (found with `MKW_EIGHT_VIEW_HUDLOG=1`, which logs every HUD control):
- **Shared layer 0**, drawn full-screen once per frame by `RendererRaceUIOrtho`. Layout units are x ±416, y ±228 (y up), read from the orthographic projection. It holds every player's place (`CtrlRaceRankNum_4_N`), lap (`CtrlRaceLap_4_N`), item window (`CtrlRaceItemWindow_4_N`) and countdown (`count_4.brctr` ×2) at that player's 4-player quadrant position, plus the minimap (`map_4`).
- **Per-player layers 2–5**, drawn by `RendererRaceUIScreen` with the player's screen as viewport. The game already sizes their projection to the screen: ±104 × ±114 units for a portrait cell. They hold only the racer name balloons (`balloon_4_N`) and chase icons.
- The divider is a separate layout control in another page of layer 0, with panes `tate_line` (vertical) and `yoko_line` (horizontal).

**What the mode does:**
- **Controls for players 5–8.** The HUD is built with the local count at 8, so the page makes per-player controls for slots 4–7. Their layout variant names are rewritten to a human slot's (only `_4_0`..`_4_3` exist), while they keep their own slot (+0x190) and so show `hudPlayerIds[4..7]`. Every count formatted into a variant name is put back to the real one, which is how `map_4` loads instead of `map_8`.
- **Placement.** While layer 0 draws, each per-player control's root pane (control +0xBC; pane translate +0x2C, scale +0x44) is moved into its own cell, then put back after the draw. The layout follows Mario Kart 8 Deluxe's 8-player HUD:
  - the item window sits at the top, and the place with the lap counter under it at the bottom, all on the cell's outer side (left half of the screen on the left, right half on the right), away from the minimap;
  - place, lap and item are drawn at 0.62 of their 4-player size; the countdown is centred at half size;
  - the minimap is scaled to 0.55 around the screen centre, together with its racer icons, which are separate child controls (`CtrlRace2DMapCharacter`, in the map control's group at +0x68) with panes of their own.
- **Clipping per cell.** The HUD page is drawn once per cell, scissored to that cell with only its controls visible, then once more for shared controls (the minimap). This is needed because the item window hides itself by sliding its `race_null` pane 360 units up (further than a half-height cell), and its item-get animation moves `item_curr_null` 100 units up; without the clip, bottom-row item windows showed up in the top row.
- **Colours.** `ControlManipulator::GetHudSlotIdColor` (`0x805F0440`) only knows slots 0–3 (yellow, blue, red, green), so slots 4–7 get the complement of the player above them in the grid: purple under yellow, orange under blue, cyan under red, magenta under green. These colour the lap text, place number and the spectated racers' name balloons (`CtrlRaceNameBalloon::UpdateInfo`, `0x807F0044`, only colours local racers, so spectated racers are updated as local with their screen as colour slot). The item frame colour comes from the borrowed layout variant.
- **Divider.** The `partition_line` control is drawn twice more, shifted a quarter of the screen left and right.
- **Name balloons.** `Pages::VSMultiHUD::GetCtrlRaceNameBalloonCount` (`0x806339F8`) returns 16 instead of 4: two per screen, so slots 4–7 get balloons in layers 6–9. `Pages::RaceHUD::UpdateRaceBalloons` (`0x80858AE4`) runs with the count raised, spectator screens draw their own layer, and `CtrlRaceNameBalloon::UpdatePosition` (`0x807F1094`) shrinks each balloon to 0.65 around its anchor. The incoming-item alerts (`CtrlRaceItemBalloon`, layout `chase_icon`) are shrunk to 0.6 at draw time through their root pane, shifted so the icon stays at its projected position (their icon pane's scale is driven by an animation, so it cannot be changed in the update). What a balloon says (`CtrlRaceNameBalloon::UpdateInfo`): CPUs get their character's name. A local human gets its character's name when the global context's local player count (`SectionMgr`+0x98 → +0x124, set by the multiplayer menus) is above 1 and the character is not a Mii character (id < 24); otherwise it gets the player's Mii name, if a Mii is loaded. So in multiplayer, human tags show character names unless a player races as a Mii. The multiplayer Mii-select page (`Pages::MiiSelect`) stores one Mii per player number. `--race-players` skips the menus, so [boot_race.cpp](../../runtime/src/hle/boot_race.cpp) sets +0x124 itself; before that, human tags were empty.
- **Countdown.** The 3-2-1-GO controls (`count_*`) are only started for the human slots (`RaceHUD::BeforeControlUpdate` loops over the real local count, and the per-slot flags at page +0x60 have room for four). The countdown is the same for every racer, so each spectator cell draws the countdown of the human slot whose layout it borrows, placed in its own cell.
- **Lakitu.** `Lakitu::Manager::CreatePlayers` only makes a Lakitu for a local racer's kart, and the manager (40 bytes, room for four) cannot be duplicated: its disposer always destroys the global instance. After the game's `Lakitu::Manager::Init` (`0x8071E638`), a bare 40-byte holder is allocated, `CreatePlayers` runs on it with only the spectated karts flagged local (bit 1 of the kart's flags), and each new Lakitu's `Init` is called. The manager's `Update`, `StartCountdownAnm`, `ToggleVisible`, `DoEnableRespawnAction` (PAL `0x8071E734`) and the unnamed signal setter (USA `0x8071A4DC`, PAL `0x8071E90C`) then run on the holder too, with the spectated karts flagged local during the call. The holder's Lakitus are destroyed through their virtual destructor before the game's manager (`__dt`, `0x8071E390`). Each Lakitu's screen bit (`0x10000 << screen`) collides with other ModelDirector flags for screens 4–7, so `ModelDirector::UpdateVisibility` draws the spectator Lakitu models only on their own screen, as `ToggleVisible` last asked. `MKW_EIGHT_VIEW_LAKITU=0` turns spectator Lakitus off. Note: `Init`'s call to `CreatePlayers` does not reach a `CreatePlayers` hook (one already exists, capping the screen count), which is why the work is done in the `Init` hook.
  - **Start lamps.** The board's lit lamps are not driven by the Lakitu's own countdown update. The race start code calls the manager's signal setter with the lamp step. That setter loops over the manager's players and plays the matching animation (`hg_signal_light1`–`3`, `hg_signal_start`) on each Lakitu's signal model (Player +0x0C, loaded from `jugemu_signal.brres`). Before it was forwarded to the holder, the spectator boards stayed in their unlit state. Ruled out on the way: visibility, culling, lights, bloom and the models' screen and hidden bits.
- Only the race HUD page is remapped (`Page::Draw` `0x8060235C`), so the pause and post-race menus in the same layer draw full-screen as usual.

**Race sections** (found with `MKW_BOOT_SECTION`, a developer override in [boot_race.cpp](../../runtime/src/hle/boot_race.cpp)):

| ID | What it boots into |
| --- | --- |
| `0x20` | 1-player VS: one TIME bar, every player's HUD in the full-screen layer |
| `0x24` | Shows a TIME bar (probably 2-player GP) |
| `0x25`, `0x26`, `0x27` | Multiplayer VS. `0x27` draws the 4-player divider lines, so it is the 4-player VS section |
| `0x28`–`0x2B` | Battle (team scores, balloons) |
| `0x2C`, `0x2D` | Score-based battle (coin runners) |

To test the menu-style HUD without four controllers:

```powershell
$env:MKW_EIGHT_VIEW = "1"; $env:MKW_BOOT_SECTION = "27"; & "$env:LOCALAPPDATA\Programs\WiiCompiled\Experiment\WiiCompiled.exe" --race-players=4
```

## HUD: still to do

| Problem | Notes |
| --- | --- |
| Item frames use the borrowed slot's colour for players 5–8 | The colour is baked into the layout variant (`CtrlRaceItemWindow_4_N`); the frame pane's colour would need overriding |
| Margins and sizes were set by eye | `kRank*`, `kLap*`, `kItem*`, `kElementScale`, `kBalloonScale` in the code |

## Known limitations

- **Culling for screens 4–7 rides on the 4-entry tables** by running `ClipInfoMgr::Update` twice per frame (see the hook table). `MKW_EIGHT_VIEW_CULL=0` turns culling off on every screen instead, for comparison.
- **Spectator screens** show lap, position, item, the countdown and Lakitu, but have no blooper ink or POW overlay. Their 3D audio is mixed in by extra listeners (see below).
- **Spectator Lakitu respawns (Nov 29, 2026):** `Kart::Movement::DoRespawn` calls `Lakitu::Manager::DoEnableRespawnAction(manager, playerId)`, which looks for the Lakitu of that racer. The game's manager only holds the local racers' Lakitus, so the call is forwarded to the holder too. Tested on Rainbow Road (`--race=0x0D`): with `MKW_EIGHT_VIEW_LAKITULOG=1` the log shows `spectator Lakitu N (screen S) sent for racer R`, and the bottom screen shows its Lakitu fetching the racer. The respawn actions also play the Lakitu's own sounds, so the extra Lakitus make their respawn sound now.
- **3D audio for screens 5–8 (Nov 29, 2026):** four extra listeners follow cameras 4–7, and every sound is mixed for all 8, folded into left and right.
  - **How the game does it:** `Audio::RaceMgr::UpdatePlayerMatrix` (USA `0x807096F4`, PAL `0x80711198`) moves one `nw4r::snd::Sound3DListener` per screen to that screen's camera. The listeners live in a fixed array of four in the game's sound manager (pointer at PAL `0x809C2898`; array at `+0x6E4`, 88 bytes each, linked into the nw4r `Sound3DManager` at `+0x6BC`).
  - **The limit:** `Audio::Engine3D::UpdateAmbientParam` (USA `0x806F296C`, PAL `0x806F6DF4`) walks the listener list with no bound and gives each listener one of the sound's four voice outputs (`SoundAmbientParam` `+0x1C`, 24 bytes each: volume, pitch, pan, …). In split screen the game hard-pans output k: outputs 0 and 2 left, 1 and 3 right. So the list must never hold more than four.
  - **Extra listeners:** a 0x1E0-byte block is allocated right after `Audio::RaceMgr::__ct` (allocating in the per-frame update trips the heap panic "DAME DAME"). Each frame, `UpdatePlayerMatrix` runs a second time with the camera array (camera manager at PAL `0x809C19B8`, `+0x18`) shifted four entries on, the sound manager pointer aimed at the block minus `0x6E4`, and `RaceMgr`'s screen count set to 4. `RaceMgr`'s per-screen matrices and positions (`+0x84`–`+0x177`) are saved and restored around it; the spectator cameras' positions (`+0x144`, read for pan and Doppler) are kept.
  - **Mixing (the fold):** the engine hook runs the engine twice per sound: once with the normal list (screens 1–4), once with the list relinked to the extra listeners and `RaceMgr`'s positions swapped for the spectators' (screens 5–8). The 8 voice outputs are folded into two: left = the screens in the left two columns of the 4×2 grid, right = the right two. Volumes are summed (capped at 1); pitch and the other fields come from the loudest screen on that side. Outputs 0 and 1 carry the result, 2 and 3 are silenced, and the pan is set to ±`MKW_EIGHT_VIEW_AUDIO_SPLIT` percent (default 100). Every listener is heard every time, so no sound depends on which listeners happen to be nearest.
  - **Priority:** `Sound3DManager::detail_GetAmbientPriority` (PAL `0x8009DA00`) is answered for the nearest 4 of the 8 listeners, so sounds near a spectated racer keep their voice when voices run short.
  - **Switches:** `MKW_EIGHT_VIEW_AUDIO=0` turns it off. `MKW_EIGHT_VIEW_AUDIOLOG=1` logs, every 2000 sound updates, how many reached a spectator listener and how many only one.
  - **Not handled:** course-object sounds that pick the nearest player themselves (USA `0x80716208`) only look at screens 1–4.
- **Item warning sounds overran memory (fixed Nov 29, 2026):** `Audio::ItemWarningMgr` (the "item incoming" warning) holds one 12-byte `ItemWarning` per screen, a fixed array of four at `+0x14` of a 68-byte object (`CreateInstance` USA `0x80714148`). `Init` takes the race's screen count and sets up one warning per screen, and `GetItemWarning(screen)` has no bound. With 8 screens, warnings 5–8 lived past the end of the object: their nw4r `SoundHandle`s were attached to sounds from inside whatever the heap put next. Those sounds later read and cleared "their" handle there, which showed up as `unmapped guest touch` warnings in `nw4r::snd::detail::SeqSound::Shutdown`, 100–300 per race. It probably also caused the sounds that went silent (a Mega Mushroom with no sound). Found by bisecting the audio hooks and logging the heap around the corruption.
  - **Fix:** while `CreateInstance` runs, its `operator new` (PAL `0x80229DCC`) allocation grows to 8 warnings; warnings 5–8 are constructed like the game's (screen byte −1, no sound), so spectator screens get item warnings too. `ItemWarningMgr::__dt` (USA `0x8071430C`) destroys 4, so the hook destroys the extra 4 first, which detaches their sounds. Afterwards: 0 bad reads on Rainbow Road and Moo Moo Meadows.
- **Out-of-bounds wipe per cell (fixed Nov 29, 2026):** when a racer falls off, its screen closes and opens with a black blinds wipe (`Pages::Wipe`, one `WipeControl` per human screen, screen index at `+0x174`). Its layout covers that screen's quarter of the TV, which in the 4×2 grid is two cells, so one racer's fall blacked out the neighbour too; spectator screens had no wipe at all.
  - The quarter comes from the child panes (the control's root pane sits at the origin), and the layout is animated and its matrices recomputed inside `LayoutUIControl::Draw` (PAL `0x8063DB84`) just before `MainLayout::Draw` (PAL `0x805E9268`). The `MainLayout::Draw` hook maps every pane's global matrix (`+0x84`) from the quarter onto the screen's cell (half width, same height) for the draw and puts it back after.
  - Spectator screens: after a human screen's wipe control draws, `LayoutUIControl::Draw` runs it again for each spectator screen in the same quarter. It sets `+0x174` to the spectator screen, calls `WipeControl::OnUpdate` (PAL `0x80651D8C`, stateless: it reads that racer's out-of-bounds state) and draws into the spectator's cell, then restores the index and state. Checked on Rainbow Road: a fall blacks out only the faller's cell, spectator cells included.
- **Frame rate:** with `MKW_EIGHT_VIEW` set (and neither `MKW_FRAMERATE` nor `MKW_FORCE_60FPS`), the frame-rate mode defaults to Auto, so the 3- and 4-player race runs at 60 fps instead of the game's 30 ([split_screen_experiment.cpp](../../runtime/src/hle/split_screen_experiment.cpp)).
- **Spectator Lakitu sound (checked Nov 29, 2026):** no doubled countdown beeps from the extra Lakitus. Each Lakitu's sound actor (Player +0x214) is only used in `Lakitu::Player::Init` (setup) and the respawn actions (now forwarded, see above). The countdown update and the signal setter play no sounds; the beeps come from the race HUD.
- **Race teardown (checked Nov 29, 2026, partly):** leaving the race scene runs the `Lakitu::Manager::__dt` hook. It logs `Lakitu: 4 spectator Lakitus destroyed`, frees the holder, and the game's own teardown continues. The check was done by forcing a restart through `SectionMgr::RequestSceneReinit` (PAL `0x80635B2C`; the section manager pointer is at PAL `0x809C1E38` and points into MEM2). That forced restart then crashes while rebuilding the race. It crashes in the plain 4-player game too (8-view off), at a different point, so the restart shortcut is what's broken, not the 8-view teardown. A restart or exit through the game's own menus, and a race finished to the results screen, have not been tested yet.
- **Spectator kart detail:** the spectated racers use the low-detail kart model, which shows up close in the chase camera. Full detail was tried and backed out (Nov 28, 2026). What is known:
  - `RaceScene::OnEnter` picks each racer's kart archive by racer+0x5 (has a screen), not by type: full archive plus LOD for screen owners, only the `_4` LOD archive otherwise. The spectated racers get their screens later, so they get `_4` only.
  - `Kart::BRRESHandle` +0x11 = LOD model only (CPUs in multiplayer), +0x12 = two models (screen owners), neither = single player. The owner's models are enabled for its screen by `Kart::Part::CreateModelDirectors`/`Create2ndModelDirector` with `ModelDirector::EnableScreen2`, i.e. screen bits.
  - Setting +0x11=0 for the spectated racers, with or without +0x12=1 and with their screens set during `OnEnter` so the full archive loads, crashed in `Kart::BodyKart::UpdateMatrix` → part `SetScale`: a model director with no model. Some body part is built from state those flags don't cover. Next step: trace `Kart::BodyKart` construction for a human owner and compare.
- A spectated CPU hit by a blooper or POW may index the 4-entry Gesso/Pow screen arrays out of range (not seen yet; `ApplyBlooper`/`DeployPow` would need guards).
- Lens flare: each screen probes depth, and aurora tracks at most 32 probes ([02-per-screen-effects.md](02-per-screen-effects.md)).
- VS only. Battle, GP and Time Trial are left alone.
- PAL/NTSC-J: the global screen-count address is derived from a neighbouring symbol and checked before use; only NTSC-U has been run.
