# Input / device / rumble audit (read-only), Dec 10 2026

Repo `D:\mariokart_8_player\Wiicompiled`, branch `eight-player-split-screen` (fork base f46a7bf0), submodule
`aurora-main` (fork base ea13f1d). Nothing was edited, built or run. Every claim is marked **[V]** (verified: I read
the code at the cited lines) or **[I]** (inferred from what I read; not traced end to end or not run).

Paths: `A/` = `aurora-main/`, `R/` = `runtime/src/`.

Fork size in this area: aurora +1889/-254 over 10 files (pad_cache.cpp 1233 new, gamepad.cpp 451 changed,
pad.cpp 143, adapter.cpp 52); runtime `hle/input/` +2070 (pad.cpp 709 changed, simple_controls 943 new,
trigger_feel 210 new, pad_health 174 new). `R/wiimote/*` and `R/hle/bluetooth/*` have **no fork changes** [V]
(`git diff --stat f46a7bf0 HEAD` lists only the five `hle/input` files); `steam_input_layout.cpp` +4 lines,
`input_bindings.cpp` 21, `motion_trick.cpp` 29.

---

## 0. Defects found while reading (report first: these are behavior, not cleanup)

### 0.1 Players 9-12 rumble: wrong pad for player 9, out-of-bounds writes for players 10-12 [V by reading, not run]
- `R/hle/eight_view/race_input.part.h:297,324` gives extra controllers channel `4 + slot`, slot up to
  `PadSlotCount()` = 8 in a 9-12 player game (`pads.part.h:74-83`), so channels 4..11.
- `R/hle/input/pad.cpp:553-555` sends channel 4..11 to `PadExtraControlMotor(chan - 4)` = extra 0..7.
- `pad.cpp:694` guard is `if (extra > kExtraLocals) return;` and `kExtraLocals` is now 8
  (`R/hle/eight_view_counts.h:27`), so 0..8 pass.
- `pad.cpp:698-699`: `extra == 4` is still the MKW_EXP_SWAP_PAD1_PAD5 special case ("port 1's motor on pad 5"):
  `index = ExtraPadIndex(0)`. Player 9's rumble therefore goes to **player 5's controller**.
- `pad.cpp:664`: `std::array<SDL_JoystickID, 5> g_extraMotorPad`; `pad.cpp:709,715` index it with `extra` 5..7 for
  players 10-12: reads and writes past the array (undefined behavior, silent memory corruption of whatever follows).
- `PAD_HLE_StopExtraMotors` (`pad.cpp:725-733`) only walks the 5 entries, so 10-12 are never stopped by it.
- Cause: the 12-player commit (9a7024e0) grew `kExtraLocals` 4 -> 8 and this block kept the "4 = the swap test" encoding.
- Fix is small and also a simplification, see 2.5.

### 0.2 `EightViewPads::SectionReset` marks players 9-12's pads "present" after every section change [V code, I impact]
- `R/hle/eight_view_pads.cpp:27-31` `std::array<uint32_t, kExtraLocals> g_missing` (8 entries), filled with `kMissingReads`.
- `eight_view_pads.cpp:186` `g_missing = {kMissingReads, kMissingReads, kMissingReads, kMissingReads};` sets entries
  4..7 to **0**, and `Present()` (`:90-92`) is `g_missing[extra] < kMissingReads`. So for up to 6 input updates after
  each `SectionMgr::ExitSection`, players 9-12 read as present with no pad.
- Possible effect [I]: `UpdateExtraPadDriver` (`pads.part.h:146-155`) sets `hadPad = true` on a present read; when the
  debounce then runs out the racer is "disconnected" (reconnect screen, race paused) instead of "no pad: races as a CPU".
  Whether 6 updates pass before the race's extra pads exist was not traced.
- This is exactly what `FilledArray` (`eight_view_counts.h:49-56`) was added for. One-line fix.

### 0.3 Leftover 8s in a 12-slot world (inconsistent, low impact) [V]
- `pad.cpp:796` test pads' A: `index < 8`; `menu_texts.part.h:400` `PAD_HLE_TestPadsActive() ? 8u : PADCount()`;
  but `eight_view_pads.cpp:66` uses `PAD_MAX_CONTROLLERS` (12).
- `simple_controls.cpp:62` `constexpr uint32_t kPorts = 8` (state, MKW_TEST_SIMPLE, MKW_TEST_STICK): players 9-12
  cannot have Simple controls; `SetPortRacer(kNativeLocals + slot, ...)` (`race_input.part.h:349`) silently returns
  for slot >= 4 (`simple_controls.cpp:841`).
- `trigger_feel.cpp:103-104` MKW_TEST_HOLD rejects pads > 8; `pad.cpp:381-383` logs 8 ports.
- Stale comments: `pad.cpp:566` "PAD_MAX_CONTROLLERS is 8"; `pad.cpp:550-552` "aurora only knows ports 0-3" (false
  since slots became ports, see 2.5); `pad.cpp:228,247` "pad 0-7"; file headers say "pads 5-8" throughout.

---

## 1. Data path, SDL event to guest PADStatus

### Stages (all players unless noted)

| # | Stage | Thread | Owner |
|---|---|---|---|
| 1 | `SDL_UpdateJoysticks()` every 1 ms; opens new pads; device add/remove noted by an SDL event watch | aurora input thread | `A/lib/input/pad_cache.cpp:755-780` (`run`), `:463-478` (`watch_devices`), `:495-577` (`open_and_close`) |
| 2a | SDL queues `GAMEPAD_BUTTON_*` / `GAMEPAD_AXIS_MOTION` events | input thread pushes, game thread drains | SDL |
| 2b | In parallel: polled snapshot of every pad (buttons, axes, sensors, type, labels, power, vid/pid, guid) | input thread writes, any thread reads under `g_snapMutex` | `pad_cache.cpp:590-655` (`take_snapshot`), accessors `:939-1138` |
| 3 | Event pump once per game frame: `SDL_PumpEvents` + `SDL_PeepEvents` loop; `GAMEPAD_ADDED` held until the input thread finished opening; lost add/remove events reconciled against the snapshot | game thread | `A/lib/window.cpp:767-862` (`poll_events`), `:530-688` (`process_event`), `:482-527` (`reconcile_gamepads`) |
| 4 | Device registry + **port (player) assignment**: `add_controller` -> `place_new_controllers`; `move_to_port` swaps | game thread | `A/lib/gamepad.cpp:445-522, 343-407, 582-608` |
| 5 | Event -> per-source state in the input router (layers, capture) | game thread | `A/lib/input/sdl_input.cpp:225-242` -> `A/lib/input/router.cpp` |
| 6 | Port bindings: mapping (`.controller` file / defaults), keyboard, alt buttons, trigger emulation; radial dead zone; build `PADStatus` | game thread | `A/lib/dolphin/pad/adapter.cpp:170-200, 296-345, 377-400, 487-505` |
| 7 | `PADRead(statuses[0..3])` and `PADReadSlots(4, 8, statuses+4)`: same `read_slot()` for all 12 | game thread | `A/lib/dolphin/pad/pad.cpp:784-837` |
| 8 | Runtime pipeline on all 12 statuses (order matters): FillTriggersHeldByButtons -> InputBindings -> MotionTrick -> SwapPad1WithPad5 -> A-pulse mask (ports 1-4 only) -> HOLD_A -> PAD1_SCRIPT -> MKW_TEST_PADS -> solo testing -> test stick/trigger -> TriggerFeel (+MKW_TEST_HOLD) -> SimpleControls -> presence log -> EightViewRouteRead (may trade ports inside the read) -> keep copy -> health | game thread | `R/hle/input/pad.cpp:405-530` (`PAD__Read_HLE`) |
| 9 (1-4) | `WritePadStatus` x4 into the guest's PADRead buffer, with `GameMainStickAxis` / `GameSubstickAxis` re-encoding to cancel the game's own clamp | game thread | `pad.cpp:97-131, 520-527` |
| 9 (5-12) | Statuses kept in `g_slotStatus` (`pad.cpp:603-632`). Later in the same `Input::Manager::Update`, each extra `GCNController` is updated; the hook on the manager's status copy answers with `PAD_HLE_WriteExtraStatus(extra)` into a scratch buffer, runs the guest's `PAD::Clamp` on it, copies the result | game thread | `R/hle/eight_view/race_input.part.h:362-396, 495-588`; menus: `eight_view_picks.cpp` via `EightViewUpdateExtraController` (`race_input.part.h:457-486`) |
| 10 (5-12) | Presence debounce (6 updates) and A-press tracking by SDL instance id | game thread | `R/hle/eight_view_pads.cpp:55-94` |

### Where 1-4 and 5-12 diverge
- **Not in aurora** [V]: slots 4-11 are ordinary ports (`PAD_MAX_CONTROLLERS 12`, `A/include/dolphin/pad.h:31`);
  `read_slot` is shared (`pad.cpp:784-837`). `PADRead` vs `PADReadSlots` differ only in the device-rumble bit and
  the return mask.
- **Not in the runtime pipeline** [V]: one loop over 12 statuses (stage 8). Exceptions: `g_maskAReads` is
  `PAD_CHANMAX` wide (`pad.cpp:164, 420-431`) and SimpleControls is 8 wide (0.3).
- **Diverges at stage 9: necessary** [V]. The guest's PADRead buffer has 4 entries and `Input::Manager` has 4 real
  holders; players 5-12 need their own guest `GCNController` + `RealControllerHolder` (`race_input.part.h:279-358`)
  fed through the status-copy hook. This is the irreducible part.
- **Historical divergences that are no longer necessary** [V]:
  1. Rumble: channels 4-11 go through `PadExtraControlMotor` -> `PADControlMotorForIndex` with its own tracking
     array; aurora's `PADControlMotor(chan)` has no 4-port limit any more (2.5).
  2. Presence: extras use `EightViewPads::Present` (debounced, `eight_view_pads.h:27`); ports 1-4 use the game's
     SectionPad. Necessary only because the game has no SectionPad slots for 5-12.
  3. The whole "extra" vocabulary (`PAD_HLE_ExtraStatus(extra)`, `GetExtraPadIndex`, `SetExtraPadChoice`,
     `ExtraPadIndex`) is `slot - 4` arithmetic over the same 12-slot table. `PAD_HLE_SetExtraPadChoice(extra, c)` is
     `PADSetPortForIndex(c, 4 + extra)` plus a test-pad branch (`pad.cpp:826-845`); `PAD_HLE_GetExtraPadIndex` is
     `PortPadIndex(4 + extra)` (`eight_view_menu.cpp:56` already has that helper).
- **Hidden second source of truth** [V]: gameplay state comes from SDL *events* through the router (stages 2a, 5, 6),
  but several runtime steps read the *snapshot* (2b) directly: `FillTriggersHeldByButtons` (`pad.cpp:33-39, 68`),
  `LeftBumperHeld` (`simple_controls.cpp:308-316`), `PAD_HLE_ControllerAHeld` for unnumbered pads
  (`pad.cpp:804-806`), `PAD_HLE_LabelFaceButton` (`pad.cpp:594`). The two can disagree by up to a frame, and they
  bypass mapping, capture layers and `InputBlocked` unless each call site re-checks (some do: `pad.cpp:44, 805`;
  `LeftBumperHeld` does not check `InputBindings::InputBlocked()`) [V]. Also `trim_event_backlog`
  (`pad_cache.cpp:731-753`) protects add/remove events but a full queue can still drop gamepad button events, which
  would leave the router with a stale button while the snapshot is right [I].

---

## 2. Responsibilities implemented in more than one place

### 2.1 Slot / player assignment: 7 places
| Where | What | Lines |
|---|---|---|
| aurora registry (**authoritative for port**) | `place_new_controllers`, `move_to_port`, `set_player_index`, `g_leftPort`, `forget_left_controllers` | `A/lib/gamepad.cpp:339-407, 571-623` |
| runtime pad.cpp | `PAD_HLE_TradePorts`, `PAD_HLE_SetExtraPadChoice`, `SwapPad1WithPad5`, and a parallel virtual table `g_testPortPad` that replicates the swap rule for test pads | `R/hle/input/pad.cpp:240-246, 373-399, 646-650, 826-845` |
| menu, inside the pad read | `EightViewRouteRead`: title press -> port 1; take-over of a gone player; join -> next port | `R/hle/eight_view/menu_texts.part.h:286-360` |
| menu, after SectionPad update | `PressOrderJoin` (unnumbered pads and players 5+), `EightViewMenuTitlePress`, `SpareWithoutNumberTakesOver` | `menu_texts.part.h:363-451, 493-576` |
| picks | `PAD_HLE_SetExtraPadChoice` again | `R/hle/eight_view_picks.cpp:758` |
| F10 | player rows: `PADSetPortForIndex`, `PADClearPort` | `R/settings_overlay.cpp:1556-1573` |
| guest | SectionPad slots 0-3 (+ borrowed slot 4) | `eight_view_pads.cpp:103-172`, `pads.part.h:228-276`, `menu_connect.part.h:64-74` |

- The same three decisions (first press on title = player 1; A takes over a missing player; next A = next player) are
  each coded **twice**: once for a pad that has a port (trade inside the read, `EightViewRouteRead`) and once for a
  pad with no port (move + replay the press with `PAD_HLE_MaskAButton`: `EightViewMenuTitlePress`,
  `SpareWithoutNumberTakesOver`, `PressOrderJoin:418-438`) [V]. Comments cross-reference each other
  (`menu_texts.part.h:265, 422, 491, 515, 567`).
- SectionPad slot 4 has two writers: `EightViewPads::BorrowSlot/WriteSlot` ("one lender", `eight_view_pads.h:16-18`)
  and `PointSlot4AtGrid` with its own `g_slot4Saved/g_slot4SavedId` (`menu_connect.part.h:21-22, 64-74, 132-139`) [V].
- To have one: keep aurora as the only port table; move the join policy out of `menu_texts.part.h` into one unit with
  one entry per decision that takes "controller (by instance id), has port or not"; make test pads real aurora ports
  (2.8) so `g_testPortPad` and every `PAD_HLE_TestPadsActive() ? ... : ...` branch goes.

### 2.2 Dead zones and stick shaping: 4 layers
1. aurora radial dead zone + 5% outer zone: `A/lib/dolphin/pad/adapter.cpp:377-400, 494-498`. **Authoritative** for the zone.
2. Per-type zone values and "is it still a default" test (magic 8000 / 3900 / 5900 / 2000 / 2600):
   `R/settings_overlay.cpp:545-582`; aurora's default 8000 in `A/lib/gamepad.hpp:20-21`. Policy lives in the UI file.
3. Cancel the game's own clamp: `GameMainStickAxis` / `GameSubstickAxis`, `R/hle/input/pad.cpp:97-114`.
4. The guest's `PAD::Clamp`, run natively for 1-4 and called by hand for 5-12 (`race_input.part.h:365-385`).
- Layers 3 and 4 are a matched pair and must stay together; layer 2 belongs beside layer 1 (or in a runtime
  `controller_defaults` unit), not in `settings_overlay.cpp`.
- `SimpleControls::Axis` (`simple_controls.cpp:256`) reads the pre-layer-3 value; fine today because SimpleControls
  runs before `WritePadStatus`, but it is an ordering dependency nobody states [V].

### 2.3 Trigger handling: 5 places, one shared magic number
- aurora activation zone 31150 and `emulateTriggers`: `A/lib/gamepad.hpp:22-23`, `adapter.cpp:327-345`.
- `FillTriggersHeldByButtons`: `pad.cpp:43-85` (a digital button bound to L/R gives 255).
- `PAD_HLE_TriggerFeel` / `ShapeTrigger`: `trigger_feel.cpp:74-79, 182-205`.
- SimpleControls re-derives "hop" from the R bit or analog >= 150 and rewrites triggerR: `simple_controls.cpp:327-337`.
- The game's threshold 150 is declared twice (`trigger_feel.cpp:60`, `simple_controls.cpp:327`); aurora's click point
  as 0-255 (242) three times (`trigger_feel.cpp:61`, `simple_controls.cpp:873`, comment `simple_controls.cpp:16`).
- `PADStatus` has both `triggerLeft/triggerRight` and `triggerL/triggerR` (`A/include/dolphin/pad.h:102-107`) and the
  fork uses both spellings (`trigger_feel.cpp:148, 202` vs `pad.cpp:123-124`, `simple_controls.cpp:330`).
- To have one: a small `trigger_constants` in a shared runtime header; fold `FillTriggersHeldByButtons` into
  `TriggerFeel` (both walk every port's gamepad and mapping).

### 2.4 Button remapping / schemes: 5 layers
1. aurora per-type default tables + `.controller` files: `A/lib/dolphin/pad/pad.cpp:483-520, 621-776`.
2. `ApplyLabelMatchedRaceDefaults` + `[controller]` config bindings: `R/settings_overlay.cpp:466-530, 586-631`
   (uses `PAD_HLE_LabelFaceButton`, defined in `pad.cpp:582-599`).
3. `InputBindings::Apply` (expressions), `R/input_bindings.cpp`. 4. `MotionTrick::Apply`.
5. SimpleControls (the "Modern" scheme): `simple_controls.cpp`.
- 1 is authoritative for the mapping table; 2 overwrites it per port when the controller on the port changes
  (`g_configuredControllerIndices`, `settings_overlay.cpp:229, 589-592`), triggered from overlay code paths
  (`:1312, 1557, 1572, 3178, 3214, 3445`). A gameplay default that only applies because the overlay's per-frame code
  runs is the wrong owner. Move 2 (with 2.2's zone table) to `R/hle/input/controller_defaults.cpp`.

### 2.5 Rumble dispatch, gating, stop tracking, throttling
- Gate: `g_rumbleEnabled` atomic (`pad.cpp:31, 547`) mirrored by a second `g_rumbleEnabled` bool in
  `settings_overlay.cpp:113`; Wii Remotes read the first (`R/wiimote/wiimote_host.cpp:27`).
- Dispatch 1-4: `PAD__ControlMotor_HLE` -> `PADControlMotor(chan)` (`A/.../pad.cpp:869-894`) -> `control_controller_motor`
  (`:913-934`) -> `gamepad::controller_rumble` (`A/lib/gamepad.cpp:639-651`) -> `aurora_RumbleGamepad` queue
  (`pad_cache.cpp:1140-1165`) -> `send_rumble` -> `SDL_RumbleGamepad` (`:657-709`).
- Dispatch 5-12: `PadExtraControlMotor` (`R/.../pad.cpp:693-722`): port -> controller index -> `SDL_Gamepad*` -> instance
  id -> `PADControlMotorForIndex(index)` (`A/.../pad.cpp:896-903`, added by the fork for this) -> same tail.
- **`PADControlMotor(chan)` already works for chan 4..11** [V]: it calls `get_controller_for_player(chan)` with no
  `PAD_CHANMAX` check (`A/.../pad.cpp:869-894`; `gamepad.cpp:425-433`). So `PadExtraControlMotor`,
  `PADControlMotorForIndex`, `IndexOfGamepad` (`pad.cpp:669-680`, an O(n^2) walk) and the comment at `pad.cpp:550-552`
  are historical. The only thing the extra path adds is "stop the pad left rumbling when the player's controller
  changes / race ends" (`g_extraMotorPad`), which ports 1-4 do not have at all (the overlay calls
  `PADControlAllMotors(stop)` for 4 ports plus `PAD_HLE_StopExtraMotors`, `settings_overlay.cpp:1099-1100, 3273-3274`).
- One implementation: `std::array<SDL_JoystickID, PAD_MAX_CONTROLLERS> g_motorPad` for all 12 slots, one
  `ControlMotor(slot, cmd)` that calls `PADControlMotor(slot, cmd)`, one `StopAllMotors()`. Removes ~90 lines, fixes
  0.1, gives ports 1-4 the same stop-on-change behavior (that last part is a behavior change: flag it).
- Throttling, two layers, both in `pad_cache.cpp`: always-on coalescing "newest request per pad" (`:1151-1159`);
  optional wireless-friendly (`:124-133, 663-708`). The on/off flag is stored twice (`pad_cache.cpp:132` atomic,
  `R/hle/input/pad_health.cpp:163-174` plain bool) and lives in the *health* file although it is a rumble setting.
- Intensity: per-controller in the mapping (`gamepad.hpp:27-28`), device-level in `controller_ports.dat`
  (`gamepad.cpp:653-664`). The GC Pocket+ "ordinary stop" quirk is in `controller_rumble` (`gamepad.cpp:646-648`),
  the GameCube on/off mapping in `control_controller_motor`: two layers of per-device rumble quirks.

### 2.6 Connect / disconnect detection: 6 mechanisms
1. SDL event watch -> `g_added/g_removed/g_opening` (`pad_cache.cpp:463-478`).
2. Event pump `GAMEPAD_ADDED/REMOVED` with `g_heldGamepads` (`A/lib/window.cpp:610-630, 847-855`).
3. `reconcile_gamepads` (1 s mismatch against the snapshot, `window.cpp:472-527`). 1-3 exist because acquisition moved
   to a thread while the registry stayed event-driven; a registry rebuilt from the snapshot's id list each frame
   would make 2 and 3 unnecessary [I, not attempted].
4. Game level, ports 1-4: `PAD_ERR_NO_CONTROLLER` -> SectionPad (guest).
5. Game level, 5-12: `EightViewPads::Present` debounce (`eight_view_pads.cpp:55-64`) -> `UpdateExtraPadDriver`
   (`pads.part.h:115-171`) -> borrowed SectionPad slot.
6. Loggers that each keep their own present/absent state: `pad.cpp:507-515` (`s_present`), `pad_health.cpp:35-43,
   131-142` (`g_seen`), `pad.cpp:774-785` (`s_logged`), `pad_cache.cpp:433-439, 518-531` (`g_lastInput`).
   Four trackers of "is a pad on this slot" for logging alone.

### 2.7 Player lights: one writer, pattern table duplicated
- Writer: `keep_player_lights` + lights thread (`pad_cache.cpp:194-420`); requests from `flush_player_indexes`
  (`gamepad.cpp:302-312`); re-assert from `R/steam_input_layout.cpp:454`. Clean single owner.
- The 12 light patterns exist twice and must match by hand: `pad_cache.cpp:262` `kPattern[12]` and
  `R/hle/eight_view/reconnect.part.h:154` `kLightPattern` (the menu icons; the comment names the aurora file) [V].
  Expose one `aurora_player_light_pattern(int player)` or put the table in `pad_cache.h`.
- RGB LED (`aurora_SetGamepadLED`, `m_ledRed...`, `m_isColorDirty`, `A/.../pad.cpp:796-800`) is upstream plumbing the
  runtime never calls (`PADSetColor`: no runtime caller) [V].

### 2.8 Test / virtual pads: three systems, four read counters
- aurora's own virtual status (`PADSetVirtualStatus`, `A/.../pad.cpp:841-857`, `adapter.cpp:449-470`): **not used by the
  runtime at all** (no caller in `R/`) [V], and limited to `PAD_CHANMAX`.
- Runtime status overwrites inside `PAD__Read_HLE`, each with its own parser, each compiled into the production read:
  - MKW_TEST_PADS + OFF/ON + `g_testPortPad`: `pad.cpp:183-273, 475-483`.
  - MKW_EXP_PAD_HOLD_A: `pad.cpp:432-442`. MKW_EXP_PAD1_SCRIPT: `pad.cpp:444-473` (same grammar as TEST_PADS for one
    pad; the button-name chain is written out twice, `:210-212` and `:462-469`; a third in `trigger_feel.cpp:121-122`).
  - Solo testing stand-ins: `pad.cpp:275-368, 484-501`.
  - MKW_TEST_STICK / MKW_TEST_TRIGGER: `simple_controls.cpp:214-254, 859-883`.
  - MKW_TEST_HOLD: `trigger_feel.cpp:81-155`.
  - MKW_EXP_PAD5_HOLD, MKW_EXTRA_PADS_FROM_PORT1: `pad.cpp:743-770` (on the 5-12 read side, so they bypass stage 8).
  - MKW_EXP_SWAP_PAD1_PAD5: `pad.cpp:154-155, 419, 557-560, 634-650, 698-701`.
  - MKW_TEST_PAD_DROP / MKW_TEST_PAD_START: `race_input.part.h:398-451`.
- Four independent "PAD read number" counters that the test grammars index by: `g_testPadReads` (`pad.cpp:227`, only
  counts when TEST_PADS is on), `s_reads` (`:435`), `s_scriptReads` (`:448`), `SimpleControls::g_reads`
  (`simple_controls.cpp:182`), `s_reads` in `PAD_HLE_TriggerFeel` (`trigger_feel.cpp:183`) [V]. They can differ by
  construction (some only count when their switch is set).
- `PAD_HLE_TestPadsActive()` is referenced 38 times across the runtime; most are `TestPads ? virtual : real` branches
  at the *consumers* (`pad.cpp:378, 623, 772, 795, 831`; `eight_view_pads.cpp:47, 66`; `pad_health.cpp:54`;
  `simple_controls.cpp:309`; `trigger_feel.cpp:185-201`; `menu_texts.part.h:400, 494, 543`; `settings_overlay.cpp`).
- One implementation: a single `TestInput` source that produces the 12 statuses *and* answers "which controller is on
  port p / is controller c present / did c press A" behind the same functions real pads use, with one read counter.
  Then the consumers lose their branches. Cheapest step first: one counter and one script parser (pure refactor).

### 2.9 Device identity / quirk checks: 7 copies
"GameCube adapter 057e:0337 or NSO GameCube 2073", "Switch pad", "Wii U Pro" are tested independently in:
`A/lib/gamepad.cpp:485, 503-504`; `A/lib/dolphin/pad/adapter.cpp:254-259`; `A/lib/dolphin/pad/pad.cpp:483-487, 508,
1901`; `A/lib/input/pad_cache.cpp:333-354`; `R/hle/input/trigger_feel.cpp:44-56`; `R/settings_overlay.cpp:477-485,
549-562, 606-609` [V]. Table-driven candidate (section 7).

### 2.10 "Gamepad on port" lookup
`PADGetIndexForPort(port)` then `PADGetSDLGamepadForIndex(index)`: 21 and 15 call sites in `R/` (`pad.cpp` x6,
`settings_overlay.cpp` x8, `trigger_feel.cpp:196-197`, `simple_controls.cpp:312-313`, `pad_health.cpp:57-58`, ...).
Both walk `g_GameControllers`, an `absl::flat_hash_map`, by iteration position (`A/.../pad.cpp:398-415, 440-454`), so
"controller index" is an unstable handle (the fork already had to add instance-id keys around it:
`pad.cpp:661-680`, `eight_view_pads.cpp:46-52, 67-84`). One `SDL_Gamepad* PADGetSDLGamepadForPort(u32)` /
`SDL_JoystickID PADGetInstanceForPort(u32)` would remove most index use.

---

## 3. Are acquisition, assignment and gameplay input separated?

- **Acquisition: yes, cleanly** [V]. `pad_cache.cpp` + `pad_cache.h` is a self-contained unit with a C API that mirrors
  SDL's. Its only leak is that lights policy (Switch HID writes) and health statistics live in the same 1233-line file.
- **Assignment: mostly, in aurora** (`gamepad.cpp`), but the *policy* of who becomes which player is in a menu file
  (`menu_texts.part.h:225-576`) that is textually included into `eight_view_menu.cpp`, and it is entered from inside the
  pad read (`pad.cpp:516` calls `EightViewRouteRead`, which calls `PAD_HLE_TradePorts`, which calls aurora). So the
  acquisition-side read mutates assignment mid-read.
- **Gameplay input: mixed** [V]. `R/hle/input/pad.cpp` (851 lines) holds: the guest PAD overrides, the 12-status
  pipeline, three test-pad systems, solo testing (including "is a race running" timing, `:329-336`), port trades, A-pulse
  masking, label-based face buttons, the 5-12 status store, 5-12 motors, and "extra pad" assignment setters. Default
  layouts and dead-zone policy are in `settings_overlay.cpp`. There is **no header**: 27 functions are shared by
  hand-copied prototypes (section 5).

### Minimal boundary (files and signatures, no new layers)
1. `A/include/dolphin/pad.h`: add `SDL_Gamepad* PADGetSDLGamepadForPort(u32 port);` (and keep everything else).
   Remove `PADControlMotorForIndex` once 2.5 is done.
2. New `R/hle/input/pad_hle.h` (declarations only, the one place for the cross-file API):
   ```cpp
   // slots 0..PAD_MAX_CONTROLLERS-1; slot == player - 1
   bool     PAD_HLE_SlotStatus(uint32_t slot, PADStatus* out);        // replaces PAD_HLE_ExtraStatus(extra)
   int32_t  PAD_HLE_WriteSlotStatus(uint32_t slot, uint32_t guest);   // replaces WriteExtraStatus
   void     PAD_HLE_ControlMotor(uint32_t slot, uint32_t command);    // all 12
   void     PAD_HLE_StopMotors();                                     // all 12
   void     PAD_HLE_TradePorts(uint32_t from, uint32_t to);
   void     PAD_HLE_MaskAButton(uint32_t port, uint32_t reads);
   bool     PAD_HLE_ControllerAHeld(uint32_t index);
   bool     PAD_HLE_RumbleEnabled(); void PAD_HLE_SetRumbleEnabled(bool);
   SDL_GamepadButton PAD_HLE_LabelFaceButton(SDL_Gamepad*, uint16_t padButton);
   bool     PAD_HLE_IsGameCubePad(SDL_Gamepad*);
   ```
   Pick one linkage: today 18 are `extern "C"` and 9 are C++ (`LabelFaceButton`, `IsGameCubePad`, `TriggerFeel`,
   `HealthOnRead`, `HealthLines`, `Set/HealthMeasuring`, `Set/WirelessFriendly`) for no stated reason [V].
3. Split `pad.cpp` by responsibility, same TU count +2:
   - `pad.cpp`: `PAD__*_HLE` overrides, the pipeline, `WritePadStatus`, slot store, motors.
   - `pad_test_input.cpp`: every test/virtual source, one read counter:
     `void PadTestInput::Apply(PADStatus statuses[PAD_MAX_CONTROLLERS], uint32_t read);`
     `bool PadTestInput::Active();` plus solo testing (`PAD_HLE_SoloTesting*`, `SoloPress`).
   - `controller_defaults.cpp` (out of `settings_overlay.cpp:445-631`):
     `void ControllerDefaults::ApplyForPort(uint32_t port, SDL_Gamepad* pad);`
4. Join policy out of `menu_texts.part.h` into `R/hle/eight_view_join.cpp` with
   `void EightViewJoin::RouteRead(PADStatus*); void EightViewJoin::AfterSectionPadUpdate();`
   (needs `g_connect` state passed or owned there; this is the one step with real risk).

---

## 4. Global state and threads

Thread model: **input thread** (`pad_cache.cpp run`), **lights thread** (`light_thread`), **game thread** = the main
thread, which runs the SDL event pump (`aurora::update` -> `poll_events`), guest code on fibers, the PAD HLE, and the
F10 overlay (`R/hle/vi.cpp:488` calls `settings_overlay::Draw`) [I: I did not trace every caller; no other thread was
found calling into `hle/input`]. Wii Remote reader/writer/scanner threads exist in `wiimote_host.cpp:96-171` (upstream).

### `A/lib/input/pad_cache.cpp`
| State | Line | Threads | Sync |
|---|---|---|---|
| `g_snap`, `g_names` | 142, 153 | input writes; game reads | `g_snapMutex` OK |
| `g_rumble, g_leds, g_added, g_removed, g_opening, g_toClose, g_playerIndexes, g_sensorSwitches, g_opened` | 157-166, 428, 452 | both | `g_workMutex` OK |
| `g_health` / `g_loopMaxNs` / `g_healthOn` | 94-97 | input (event watch) + game | mutex / atomics OK |
| `g_wirelessFriendly`, `g_active`, `g_stop`, `g_relightAllAt` | 132-136, 204 | both | atomics OK |
| `g_wanted`, `g_sentRumble`, `g_lastInput`, `g_justOpened` | 203, 133, 439, 454 | input only | none needed; `g_wanted.clear()` at thread exit `:785` |
| `g_ownRefs` | 442 | input only | **never inserted into** (only erased `:532-536` and closed `:781-784`): dead [V]. The comment at `:482` ("the input thread keeps one [reference] until the device is removed") is therefore untrue |
| `g_lightJobs`, `g_lightStop` | 214-215 | input + lights + game (stop) | `g_lightMutex` OK |
| `g_unusedWereEnabled` | 82 | game (start/stop) | lifecycle mutex OK |
| function statics `s_nextCheck` (382), `s_logged` (290), `s_nextCheck/s_nextLog` (732-733) | | input / lights only | OK, but hidden state that survives a stop/start |
- `aurora_pad_cache_stop` (`:866-915`) replays queued `SDL_SetGamepadPlayerIndex` / sensor / LED work on the game thread
  after the join; pads queued in `g_toClose` are closed after those, so order is right [V].
- `watch_devices` runs on whichever thread calls `SDL_UpdateJoysticks` (input thread while active) [I].
- Snapshot entries are keyed by `SDL_Gamepad*` address; the file explains the reuse hazard at `:480-485` and callers
  keep ids across frames. Sound, but every accessor does a linear `find` under a mutex per call (12 pads x many calls
  per read); fine at this size.

### `A/lib/gamepad.cpp`, `A/lib/window.cpp`
`g_GameControllers` (23), `g_portPreferences` (76), `g_devicePreference` (77), `g_portPreferencesLoaded` (78),
`g_connectSlots` (81), `g_settlingPorts` (298), `g_leftPort` (339), `g_MouseStatus` (691), `g_wpadUpdate/Shutdown`
(24-25); `window.cpp`: `g_heldGamepads` (445), `g_gamepadsTried` (448), `g_gamepadMismatches` (480). Game thread only,
no locks [V no locks; I single-threaded]. `g_GameControllers` is `extern` in `gamepad.hpp:101` and iterated directly
from `window.cpp:494-503` and `pad.cpp`.

### `R/hle/input/pad.cpp`
| State | Line | Note |
|---|---|---|
| `g_rumbleEnabled` atomic | 31 | read by Wii Remote threads: atomic is needed |
| `g_port1Status` | 161 | **non-static, external linkage, no lock**; written `:517`, read `:768` |
| `g_maskAReads` atomics | 164 | |
| `g_testPadReads` atomic, `g_testPortPad` plain array | 227, 240 | mixed |
| `g_soloRaceTickMs`, `g_soloButtons`, `g_soloReads` atomics; function-static atomics `s_race` x2, `s_logged` | 331, 358-359, 300, 312, 348 | |
| `g_slotStatus` + `g_slotMutex` | 603-610 | |
| `g_extraMotorPad` + `g_extraMotorMutex` | 660-664 | size bug, 0.1 |
| function statics `s_holdA/s_reads` (434-435), `s_script/s_scriptReads` (447-448), `s_present` (507), `s_log` (717), `s_hold` (745), `s_fromPort1/s_logged1` (757-762), `s_logged` (774) | | plain |
- Inconsistent: `g_slotStatus` and the motor table take mutexes and half the counters are atomics, while
  `g_port1Status`, `g_testPortPad`, `s_present` and everything in the sibling files are plain. If everything is on the
  game thread [I], the two mutexes and ~10 atomics are unneeded; if something else does call in, the plain ones are
  races. Decide once and document it in `pad_hle.h`.
- `PAD_HLE_SoloTesting()` / `PAD_HLE_SoloPlayer()` mutate latches as a side effect of being *asked* (`:299-319,
  337-356`), keyed on a 250 ms wall-clock "race tick" (`:331-336`); 24 + 12 references. Doc 44 already notes this.

### Other runtime files (all game thread, no locks) [V no locks]
- `simple_controls.cpp`: `g_ports` (181), `g_reads` (182), function statics in `Apply` (`s_was`, 900).
- `trigger_feel.cpp`: `s_reads` atomic (183), lazily parsed `Holds()`.
- `pad_health.cpp`: `g_seen` (43), `g_windowStartMs` (44), `g_lines` + `g_linesMutex` (45-46), `g_wirelessFriendly` (164),
  `s_started` (112).
- `eight_view_pads.cpp`: `g_missing` (27), `g_pressedA` (32), `g_aHeld` (33), `g_slot` (41), static `held` (69).
- `pads.part.h`: `g_extraPads` (45), `g_extraStartHeld`, `g_extraPausePending`, `g_extraPausePad`, `g_extraPadUpdating`,
  `g_extraPadUpdatingController`, `g_extraPadErr`, `g_madeLocal`, `g_madeLocalCount` (53-61), `g_pauseSlotPad`,
  `g_pauseMenuSeen`, `g_pauseWait` (190-192).
- `race_input.part.h`: `g_itemSoundBank` (34), `g_simplePick` (137), statics `s_testPicked` (218), test-drop statics (437-438).
- `reconnect.part.h`: `g_patchedFonts` (51), `g_swappedGlyph` (65). `menu_connect.part.h`: `g_slot4Saved`,
  `g_slot4SavedId`, `g_settingGridIcon` (21-23). `menu_texts.part.h`: `g_routeA`, `g_titleUp`, `g_titleIgnore`,
  `g_titleTaken` (266-269), several function statics (376, 464, 532-533, 617).
- `g_extraPadUpdating` / `g_extraPadUpdatingController` / `g_extraPadErr` are an implicit parameter channel between
  `UpdateExtraController` and the status-copy hook (`race_input.part.h:363-390, 466-472, 498-504`), duplicated in two
  functions that do the same thing (`EightViewUpdateExtraController` vs `UpdateExtraController`+`UpdateExtraHolder`).

---

## 5. Dead code, leftovers, test hooks in production paths, hand-copied prototypes

### PAD_HLE_* prototypes: doc 44's "17" is now 47 [V, by grep]
- 27 distinct `PAD_HLE_*` functions are defined (`pad.cpp` 19, `pad_health.cpp` 6, `trigger_feel.cpp` 2). There is
  **no header**.
- **47 hand-written prototypes in 15 files**: `settings_overlay.cpp` 12 (`:60-64, 83-87, 1725-1727`),
  `hle/eight_view_menu.cpp` 9 (`:40-46, 53-54`), `eight_view_picks.cpp` 4 (`:51, 663-665`), `boot_race.cpp` 3
  (`:124-125, 444`), `eight_view_pads.cpp` 3 (`:19-21`), `eight_view/pads.part.h` 3 (`:6-7, 22`), `race_determinism.cpp`
  2 (`:346-347`), `input/pad.cpp` 2 (`:402-403`), `input/pad_health.cpp` 2 (`:29, 108`), `input/simple_controls.cpp` 2
  (`:40, 57`), `input/trigger_feel.cpp` 1 (`:39`), `eight_view/reconnect.part.h` 1 (`:352`),
  `eight_view/results_music.part.h` 1 (`:59`), `split_screen_experiment.cpp` 1 (`:558`), `wiimote/wiimote_host.cpp` 1 (`:27`).
- Several are repeated inside one translation unit because `.part.h` files are included into the `.cpp` that already
  declares them. The same pattern exists for non-PAD cross-file functions in these files (e.g. `pad.cpp:154-157, 281-283,
  327-328, 401`; `race_input.part.h:116-121, 134-135, 488-489, 527, 591`; `reconnect.part.h:19, 241, 333-334`).
  `SimpleControls`' three functions are re-declared by hand in `race_input.part.h:117-121` although
  `simple_controls.h` exists.

### Dead or vestigial [V unless marked]
- `pad_cache.cpp:442` `g_ownRefs` and its two loops (see section 4).
- `A/lib/gamepad.cpp`: `g_portPreferences` is never assigned an element (decl `:76`; only read at `:242, 246-249`), so
  `save_port_preferences` always writes 12 empty records and `read_port_preferences_file` parses records into a local
  that is thrown away (`:211-221`). `PortPreferenceState`, `PortPreference`, the "extra slots" block, `g_connectSlots` /
  `m_slot` / `kScoreSlot` only serve a file whose one live content is two `uint16` rumble strengths (`:244-245`). Kept
  for file compatibility with upstream, per the comment `:216-217`. About 110 lines.
- `A/lib/gamepad.cpp:557` `is_gamecube()`: no caller. `aurora_GetGamepadGUID` (`pad_cache.cpp:1082`): no caller.
  `m_ledRed/Green/Blue`, `m_isColorDirty`: no runtime caller sets a colour.
- `PADSetVirtualStatus` family: unused by the runtime (2.8).
- `reconnect.part.h:58-101, 362-378`: the `SwappedGlyph` machinery. `ShowGridOnGlyph` is `[[maybe_unused]]` with no
  caller; `g_swappedGlyph.page` is never set, so `EightViewReconnectGlyphTick` (called every input update,
  `race_input.part.h:535`) always returns at `:364`, and `RestoreSwappedGlyph` never has anything to restore. The
  comment at `:288-290` says the approach was replaced. About 60 lines plus a per-frame call.
- `reconnect.part.h:237-239` `ReconnectGridsWanted()` returns `true`.
- `menu_connect.part.h:148-155` `EightViewMenuBeforeControlDraw` / `AfterControlDraw`: empty bodies, still called from
  `wipe.part.h:529-530`'s draw hook. `:145-146` two one-line forwarding wrappers.
- `pad.cpp:154-155, 419, 557-560, 634-650, 698-701` MKW_EXP_SWAP_PAD1_PAD5: an experiment switch threaded through the
  read, the motor path and the motor table's 5th slot; it is the direct cause of 0.1.
- `simple_controls.cpp:897-923`: a "POW probe" (round 9 research) that reads racers 1-3's state words at log level 3,
  inside the production `Apply`.
- `simple_controls.cpp:258-265, 449-463, 480-485` MKW_SIMPLE_RT_TRICK: "off by default from round 7"; a retired variant
  still woven through `ApplyPort`.
- `reconnect.part.h:498-520` `AI_Manager_Init` hook: log-only wrapper on a production function.
- `race_input.part.h:254-259` MKW_TEST_SIMPLE_RESETUP: calls `SimpleForPortRacer` twice in the constructor hook.

### Test hooks compiled into production paths
All of section 2.8 runs (as cheap checks) inside `PAD__Read_HLE` and `PAD_HLE_ExtraStatus` on every read; none is
behind a build flag. `PAD_HLE_TestPadsActive()` calls `EnvSwitches::Get("MKW_TEST_PADS")` on every call
(`pad.cpp:273`; doc 44 already lists it) and is called many times per read (`pad.cpp:475`, per-port in
`simple_controls.cpp:309`, `pad_health.cpp:54`, `eight_view_pads.cpp:47` per controller, ...).

---

## 6. Portability (Linux / Steam Deck)

| Item | Where | Guarded? | Note |
|---|---|---|---|
| COM init + thread priority for the input thread | `pad_cache.cpp:26-30, 219-221, 756-760, 794-798` | `#if defined(_WIN32)` yes | fine |
| Pump profiler: `SetWindowLongPtrW`, `CallWindowProcW`, `SDL_SetWindowsMessageHook` | `A/lib/window.cpp:695-735, 747-749, 780-811` | yes | fine |
| Raw Input device listing + `hid.dll` `HidD_GetProductString` ("controller Windows sees but SDL did not open") | `R/settings_overlay.cpp:52-56, 1128-1215` | yes | feature simply absent elsewhere |
| `SDL_HINT_JOYSTICK_DIRECTINPUT`, `SDL_HINT_JOYSTICK_RAWINPUT` | `R/main.cpp:1670-1677` | no `#ifdef`, but SDL ignores them off Windows | harmless; the F10 "Older controllers (DirectInput)" option should be hidden off Windows [I] |
| Steam Input layout override (registry, `CreateProcessW`, `steam://forceinputappid`) | `R/steam_input_layout.cpp` | upstream file with `_WIN32` / `__APPLE__` / `__linux__` branches (`:21-50, 60-65, 92-96, 119-127, 240-298`) | fork adds 4 lines (`aurora_ReassertPlayerLights`, `:454`) |
| Wii Remote host | `R/wiimote/wiimote_platform_windows.cpp`, `wiimote_platform_unix.cpp` | platform files, upstream, untouched | fine |
| **Switch player lights over a second HID handle** | `pad_cache.cpp:218-320, 333-410` | **not guarded; behavior is Windows-HIDAPI-shaped** | see below |
| `AuroraOpenedGamepad::path[260]` | `A/include/aurora/pad_cache.h:36` | n/a | MAX_PATH-sized; long enough for hidraw paths |
| The reason the input thread exists (DirectInput rescans, 100-300 ms under SDL's lock) | `pad_cache.h:5-16` | n/a | Windows-specific cause; the thread is portable and `AURORA_INPUT_THREAD=0` disables it (`pad_cache.cpp:835-838`) |

- **Lights thread risks off Windows** [I, not tested]:
  - It classifies a pad as "Switch, HID" when `is_switch_pad && SDL_GetGamepadPath` is non-empty (`:361-362`), then
    forces SDL's player index to -1 for it (`:396-398`, which turns SDL's own lights off) and writes subcommand 0x30
    itself with `SDL_hid_open_path(path)`. On Linux, when the kernel `hid-nintendo` driver owns the pad, SDL uses
    evdev: the path is `/dev/input/eventN`, `SDL_hid_open_path` fails, the code logs and gives up (`:252-257`), and the
    pad is left with lights off. Needs a "can we open it" check before taking the pad away from SDL.
  - Under Steam Input (the Deck default) pads arrive as virtual Xbox pads: no Switch detection, lights go "through
    SDL" (`:406-407`), which is the correct fallback.
  - The 49 / 64 byte report lengths (`:281`) follow Windows' fixed-length HID write rule; hidraw accepts them.
- No XInput, SetupAPI, WinUSB or `timeBeginPeriod` calls in the input area [V by grep]. XInput is only reached through
  SDL. No buttplug / intiface code anywhere in the repo; "haptic" hits are SDL's haptic subsystem in upstream
  `A/lib/device.cpp` (handheld device rumble) and `SDL_INIT_HAPTIC` (`gamepad.cpp:671`).
- Steam Input assumptions in fork code: only the lights re-assert after a layout switch (`pad_cache.cpp:168-171`,
  `steam_input_layout.cpp:454`) and overlay text (`settings_overlay.cpp:1334`). The label-based face-button rule
  (`pad.cpp:582-599`) depends on `SDL_GetGamepadButtonLabel`, which under Steam Input reports an Xbox layout for every
  pad: a Switch Pro through Steam Input gets Xbox positions [I].

---

## 7. Largest functions and table-driven candidates

Measured by brace matching (>150 lines marked *):
| Lines | Function | File:line | Fork? |
|---|---|---|---|
| 519* | `SimpleControls::ApplyPort` | `R/hle/input/simple_controls.cpp:318-836` | fork |
| 329* | `Controller::HandleLinkControl` | `R/hle/bluetooth/bt_controller.cpp:260` | upstream, untouched (HCI opcode switch) |
| 159* | `process_event` | `A/lib/window.cpp:530` | mostly upstream |
| 138 | `Controller::HandleControllerBaseband` | `bt_controller.cpp:636` | upstream |
| 128 | `RaceinfoPlayer_ct_80533ed8` | `R/hle/eight_view/race_input.part.h:231-358` | fork |
| 125 | `PAD__Read_HLE` | `R/hle/input/pad.cpp:405-530` | fork |
| 120 | `read_mapping` | `A/lib/dolphin/pad/pad.cpp:620` | upstream |
| 103 | `light_thread` | `A/lib/input/pad_cache.cpp:218-320` | fork |

- `ApplyPort` is the only fork function over 150 lines and it is 3.5x the limit. It holds five things with one shared
  60-field `Port` struct (`:122-180`): layout rewrite (`:323-337`), takeoff/landing/trick-seen tracking (`:379-444`),
  RT trick (`:446-475`, retired variant), the flick detector as six nested lambdas (`:498-748`), wheelie (`:776-824`).
  The flick detector is a pure function of (stick history, kart flags) -> (flick event, steer hold) and is the natural
  first extraction (and the first thing here that could have a unit test). About one third of the lines are
  `SIMPLE_LOG` calls with the same "player %u (racer %u):" prefix.
- `RaceinfoPlayer_ct` mixes solo-testing AI holder swap, Simple controls setup, and building the extra guest
  controller (`:282-325`, a fixed 8-call guest sequence that `eight_view_picks.cpp` needs too [I]).
- `PAD__Read_HLE`: becomes about 40 lines once the test sources move out (2.8).

Table-driven candidates:
1. **Device quirk table** (2.9): one `struct PadQuirks { vid, pid, sdlType; bool gameCube, nativeTriggers, switchHidLights,
   keepsAuroraLayout; uint16_t stickZone; }` consulted by aurora and runtime replaces 7 hand-written checks and the
   magic-number list in `IsDefaultStickDeadZone` (`settings_overlay.cpp:564-567`).
2. **Test button names**: `{"A", PAD_BUTTON_A}, ...` once, instead of three ternary chains (`pad.cpp:210-212, 462-469`,
   `trigger_feel.cpp:121-122`).
3. **Player light patterns**: one table (2.7).
4. **Pipeline stages** in `PAD__Read_HLE` are already a fixed list of `void(PADStatus*)` calls; an array of
   `{name, fn}` would make the order explicit and loggable. Optional.
5. `PAD_HLE_LabelFaceButton` (`pad.cpp:582-599`): a 4-row `{padButton, label, position}` table.
6. aurora `default_buttons` switch + 12 `g_defaultButtons*` arrays (`A/.../pad.cpp:490-520, 1663-1708`): upstream; leave.

---

## 8. controller-bridge/

**Standalone study, not wired into anything** [V]:
- Contents: `README.md` (140 lines, "Stage 1 ... The game integration is a later stage"), `game-integration.md` (126,
  "proposed path ... no game files were changed"), `firmware/protocol.h` + `protocol.c` (32 + 31 lines: CRC-8 and one
  `bridge_write_frame`), `tools/bridge_monitor.py` (294 lines, a serial monitor). 623 lines total, 4 commits.
- No reference from any CMake file, launcher script, runtime source or aurora source (grep for `controller-bridge`,
  `controller_bridge`, `bridge_monitor`, `BRIDGE_` outside the folder: none). The firmware folder has no build file
  and no Bluepad32 / Pico SDK glue; it is the protocol encoder only.
- The integration note proposes feeding bridge pads into "the existing SDL/Aurora input path" (`game-integration.md:
  18-25`). Given section 1, the seam that exists today for that is the snapshot in `pad_cache.cpp` plus the registry in
  `gamepad.cpp`, both of which are keyed on `SDL_Gamepad*` / `SDL_JoystickID`; a non-SDL source would need either SDL
  virtual joysticks (`SDL_AttachVirtualJoystick`, fits unchanged) or a second key type through ~20 `aurora_*`
  accessors [I]. Worth deciding before stage 2.

---

## Ranked findings (benefit / risk)

1. Fix players 9-12 rumble routing and the out-of-bounds motor table (0.1); do it by collapsing to one 12-slot motor
   path over `PADControlMotor(slot)` (2.5). High benefit, low risk for 5-12; the "stop on controller change for 1-4"
   part is a behavior change to flag.
2. `SectionReset` initializer (0.2): one line, use `FilledArray`.
3. One header `hle/input/pad_hle.h` for the 27 `PAD_HLE_*` functions; delete 47 prototypes in 15 files; pick one
   linkage. Zero behavior risk; a signature mismatch today links silently for the `extern "C"` ones.
4. Rename/re-index "extra 0..7" APIs to "slot 0..11" and delete `SetExtraPadChoice` / `GetExtraPadIndex` /
   `ExtraPadIndex` in favour of port functions (1, 2.1). Mechanical, removes the class of bug in 0.1 and 0.3.
5. One test-input unit with one read counter and one parser (2.8); then remove `TestPadsActive()` branches from
   consumers. Medium effort; test scripts depend on read numbers, so keep the counter semantics of MKW_TEST_PADS.
6. Move default layout and dead-zone policy out of `settings_overlay.cpp` (2.2, 2.4) and add a device quirk table (2.9).
7. Delete dead code: `g_ownRefs`; `SwappedGlyph` machinery + per-frame tick; empty draw hooks; `ReconnectGridsWanted`;
   MKW_EXP_SWAP_PAD1_PAD5; POW probe; RT-trick variant (confirm with the user); about 250 lines.
8. Add `PADGetSDLGamepadForPort` and stop using the hash-map iteration index as a controller handle (2.10).
9. Split `SimpleControls::ApplyPort` (519 lines): extract the flick detector as a pure function first (7).
10. Portability: guard the Switch lights thread so a pad is only taken from SDL after its HID path opens (6); share the
    light-pattern table (2.7). Join-policy extraction from `menu_texts.part.h` (2.1, section 3 step 4) is the highest
    structural value but also the highest risk, so it ranks after these.
