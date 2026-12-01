# 12. Input and controllers for 8 players: inventory and design (Nov 30, 2026)

Part of the [8-player research notes](README.md). The game's input was written for at most 4 local players
(5 menu slots). Pads 5–8 reached racers 5–8 one hook at a time (extra holders, status copy, stick parameters,
rumble, reconnect screen, pause). This note lists every place the input subsystem keeps per-player or per-channel
state, what the 8-player code covers today, and one design to replace the per-call fixes. It follows the format of
[note 10](10-audio-inventory.md).

Addresses are USA unless marked PAL (the runtime's hook macros take PAL). "Verified" means read in the translated code
(`base_common` shards) or in the runtime/aurora source; "inferred" means a reading not yet confirmed in play.

## How input is put together

```
SDL gamepads ── aurora PAD (4 ports, by SDL player index) ── PAD__Read_HLE ──► Input::Manager +16672 (4 PADStatus)
                                                                                 │ PAD::Clamp (mode 2)
   Input::Manager::Update (0x8051F47C) ── UpdateControllers (0x8051F374) ──► 4 Wii, 4 GCN, 4 ghost controllers
                                       └─ 4 RealControllerHolders (vtable +0xC) + the holder at +5556
   RaceinfoPlayer +0x48 (holder*) ──► kart                         SectionPad slot i holder ──► menu player i
pads 5-8: ExtraPadIndex (pad.cpp) ── BuildStatus ── CopyPADStatus hook ──► extra GCNController ──► extra holder
```

### Input::Manager layout (verified, `Input::Manager::__ct` 0x8051EE7C; instance pointer at USA `0x809B8F4C`, PAL `0x809BD70C`)

| Offset | Contents | Count × size | Notes |
|---|---|---|---|
| +4 | `RealControllerHolder` | **4** × 236 | holder index = scenario player `+0x6` (the "controller channel") |
| +948 | `AIControllerHolder` | 12 × 384 | one per racer; `EndRace` and CPUs use them |
| +5556 | `ControllerHolder` | 1 × 220 | bound to the dummy controller; **SectionPad slot 4's holder** (`GetControllerHolderByIdx` 0x805EBD80) |
| +5776 | `DummyController` | 1 × 144 | |
| +5920 | `WiiController` | **4** × 2336 | channel at controller `+2260` |
| +15264 | `GCNController` | **4** × 176 | channel at `+0x9C` (0–3), status copy at `+0x90`, connected byte `+80`, previous buttons `+0xA8` |
| +15968 | `GhostController` | 4 × 168 | updated only when the flag passed to `UpdateControllers` is set |
| +16640 | `KRMMgr` (rumble patterns) | 1 | `+16644/+16648/+16652` read by `RequestRumble` |
| +16672 | `PADStatus` | **4** × 12 | error byte at `+10` |
| +16724 | flag passed to every holder update | byte | |

A holder: `+4` controller, `+8` active controller (ghost or `+4`), `+0x20`/`+0x24` two `RumbleController`s, `+200`
`ControllerParams` (type, Wii BT address, channel at `+12`), `+228`/`+232` ghost writer.

## Inventory

### Game structures and loops sized for 4 (or 5)

| Where | Bound | What it does | Pads 5–8 today |
|---|---|---|---|
| `Manager::Update` 0x8051F47C | 4 statuses, 4 holders + `+5556` | `PADRead`, `PAD::Clamp`, controllers, holders (verified) | **Covered by hand**: after it, each extra controller and holder is updated by the hook (`InputManager_Update`, PAL `805238F0`) |
| `Manager::UpdateControllers` 0x8051F374 | 4 Wii, 4 GCN, 4 ghost | also `PAD::Reset(mask)` for channels whose status is "no controller" (verified) | Not run for pads 5–8 (not needed with the current hook) |
| `GCNController::UpdateImpl` 0x8051BD3C | `channel <= 3` | skips channels above 3, copies its channel's status (verified) | **Covered**: channel reads 0 during the update, the copy is answered from `PAD_HLE_WriteExtraStatus` |
| `Manager::CopyPADStatus` 0x805201B4 | index × 12 into `+16672` | returns **0 ok, 2 no controller (−1), 1 any other error** (verified) | **Hook maps it the other way** (see finding 1) |
| `Manager::InitControllerHolders` 0x8051FE64 | holders 0–3 | binds connected Wii controllers first, then connected GCN ones, rest to the dummy; `ControllerParams::Fill` each (verified) | Extra holders bound by hand in `RaceinfoPlayer::__ct` hook |
| `RacedataScenario::InitControllers` 0x8052A1E0 | 12 racers, then 4 | `PrepareRealControllerHolderForRace(channel)` for local racers with channel ≥ 0 (verified) | Racers 5–8 have channel −1, skipped; `PrepareForRace` called by hand |
| `RaceinfoPlayer::__ct` 0x8052F390 | channel 0–3 | `+0x48` = `manager + 4 + channel × 236`, else the AI holder (note 08, verified there) | Hook replaces `+0x48` after the constructor |
| `RaceinfoPlayer::EndRace` 0x8052FCAC | channel ≠ −1 | gives a finished racer the AI holder | Hook does it for racers 5–8 |
| `ControllerParams::Fill` 0x8051DEF0 | — | stores type and channel (`+12`); WPAD probe for Wii types only (verified). The "4-entry per-channel table" the 8-view comment blames for the oversteer is **not in Fill** | Filled with channel 0 (works); the table itself was not located (open) |
| `SectionPad` (SectionMgr `+0x34`) | **5** slots | `Update` 0x805EAEE4, `GetFirstDeactivatedPad` 0x805EB980 (loop of 5 over mask `+0x58`), `GetControllerHolder` 0x805EB35C, `GetControllerHolderByIdx` 0x805EBD80 (0–3 real holders, 4 → `+5556`), `CalculateID` 0x805EBE04 (`(channel+1)<<8 | type`, 0x24 GC; reads the controller's connected byte `+80`) (verified) | **Covered**: slot 4 borrowed for the reconnect screen and the pause menu (`EightViewAfterSectionPadUpdate`) |
| `ControlsManipulatorManager` | **5** players | `Update` 0x805D746C loops `< 5` over SectionPad holders, 92-byte player entries from `+84`; player masks `+4`/`+8` (verified) | Menu player 5 = slot 4 (pause menu); players 6–8 have no menu input |
| `CMM::CheckActions` 0x805D63C0 → `Manager::RequestRumbleByDuration` 0x8052053C | player `< 4` | menu rumble by `manager + 4 + player × 236` (verified the `< 4` guard) | Safe: menu player 5 never rumbles |
| `Pages::RaceHUD::InitActions` 0x80834BD4 | pads 1–4 | pause action (per the 8-view code comment, not re-read) | **Covered**: Start on pad 5–8 calls `OnPause` from `BeforeControlUpdate` 0x8083525C |
| `Pages::RaceMenu::OnActivate` 0x80837F9C | racedata `+38` | menu mask `(1 << count) − 1` (per comment) | Count raised to 5 for the call |

### Rumble

| Step | Function | Channel-dependent? |
|---|---|---|
| Request | `Kart::Link::ActivateRumble` 0x80589BF8/0x80589C54 → holder from `RaceinfoPlayer +0x48` → `ControllerHolder::RequestRumble` 0x8051D5C0 → (4 args) 0x8051D658 → `RumbleController::Request` 0x80521500 / 0x80521600 | No (verified): uses the holder's `+0x20`/`+0x24`, the controller's type (`ConvertType`) and the KRM tables at manager `+16644..` |
| Gate | `GCNController::HasRumble` 0x8051C288 | No: reads the save-data rumble option |
| Play | `ControllerHolder::Update` 0x8051CD24 → `RumbleController::Update` 0x80521298 → owner holder `ActivateRumble` 0x8051DC04 → controller vtable `+24` → `GCNController::ActivateRumble` 0x8051E3E4 → `PAD::ControlMotor(channel +0x9C, 1)` | **Only here** (verified) |
| Runtime | `PAD__ControlMotor_HLE` (PAL `801AF908`) → aurora `PADControlMotor(chan)` → `get_controller_for_player(chan)` | aurora picks the controller whose **SDL player index** equals `chan` (verified, `lib/dolphin/pad/pad.cpp:856`); channel 4–7 reaches whatever controller SDL numbered 4–7, not pad 5–8's |

Today the extra holders get their rumble parts (`CreateRumbleController` 0x8051CA48, reached only through indirect
dispatch) and every request on them is dropped at `RumbleController::Request(float)` (PAL hook `80525A74`).

### Runtime and aurora (4-port limits)

| Where | Limit | Pads 5–8 today |
|---|---|---|
| aurora `PAD_CHANMAX`/`PAD_MAX_CONTROLLERS`, `PADRead`, port = SDL player index (`ensure_player_index` claims ports 0–3 only) | 4 | Runtime reads SDL directly (`PAD_HLE_ExtraStatus`) |
| aurora controller "index" = iteration position in an `absl::flat_hash_map` (`PADGetIndexForPort`, `PADGetSDLGamepadForIndex`) | — | Index order is hash order, not connect order (verified); see T3 |
| `pad.cpp` `FillTriggersHeldByButtons`, `InputBindings::Apply`, `MotionTrick::Apply` | `PAD_CHANMAX` | **Not applied**: pads 5–8 use `BuildStatus`/`AxisToStick`, a copy of aurora's defaults (B3) |
| `runtime_config.h` `kControllerPortCount = 4`, `controllerPortButtons[4]`, key parser `'1'..` | 4 | Not grown; F10 rows 5–8 only pick a controller (`player5_controller`…) |
| `settings_overlay.cpp` `static_assert(kControllerPortCount == PAD_MAX_CONTROLLERS)`, port loops | 4 | Separate "Players 5-8" rows (`DrawExtraPlayerRow`) |
| `bt_controller.h` `kRemoteSlots = 4`, `wiimote_host` | 4 | Wii Remotes not supported on 5–8 |
| `eight_view_mode.cpp` `g_extraPads[4]`, loops `i < 4` with channel `4 + i` | 4 extra | Fine for 4 local + 4; wrong with 3 local players (A2) |

### Decided once, while the race is built

| State | Set by | Racers 5–8 today |
|---|---|---|
| scenario player `+0x6` (channel / holder index) | menus, `InitScreens` | −1 (built as CPUs); `+0x48` patched instead |
| scenario `+0x10` type, kart status `+0x14` bits 0x1/0x2 | `InitRace`, kart build | Switched to local on the first input update (`InputManager_Update`), restored at race end |
| holder `ControllerParams`, `PrepareForRace`, rumble parts | `InitControllerHolders`, `InitControllers`, holder vtable | Done by hand in the `RaceinfoPlayer::__ct` hook, with channel 0 for `Fill` |

## Findings

1. **The status-copy result codes are reversed (verified, regression from audit A4).** `CopyPADStatus` returns 2 for
   `PAD_ERR_NO_CONTROLLER` (−1) and 1 for other errors; `GCNController::UpdateImpl` clears the controller's connected
   byte (`+80`) only on 2 and keeps it on 1. Note 08 documented the codes the wrong way round, and the A4 "fix"
   (`err == -1 ? 1 : 2`, eight_view_mode.cpp `InputManager_CopyStatus`) followed it. Effect: an unplugged pad 5–8 stays
   "connected" in the game (`Controller::Update` never calls `ResetSelf`, `CalculateID` keeps a valid id), while a
   momentary not-ready/transfer error marks it disconnected for a frame. The runtime's own driver logic uses the raw
   error, so play is mostly unaffected today, but any design that lets `SectionPad` compute slot ids itself needs the
   game's mapping: −1 → 2, others → 1.
2. **Rumble (B2): the channel only reaches `PAD::ControlMotor` (verified).** No guest table is indexed by the channel
   on the rumble path, so channel 4–7 can't explain the "jump to 0" crash after the rumble parts were added. The
   crash cause is still unknown. What channel 4–7 *does* do: aurora rumbles the controller SDL numbered 4–7, which
   need not be pad 5–8's, so simply un-dropping requests would rumble the wrong pad or none.
3. **The per-channel stick table is not where the comment says (verified negative).** `ControllerParams::Fill` only
   stores the channel at `+12`; `Controller::Update` and `GCNController::UpdateImpl` index no table. The oversteer seen
   with channel 4–7 comes from some later reader of the channel or of params `+12` (not located). Filling with
   channel 0 works; the comment in `RaceinfoPlayer_ct` should say the reader is unknown.
4. **Five menu slots and five menu players are hard-coded (verified).** `SectionPad` (5 slots, loops of 5, slot 4 →
   manager `+5556`) and `ControlsManipulatorManager` (loops `< 5`, 92-byte entries) can't be grown without rewriting
   their loops. Slot 4 is the game's own "extra controller" slot, so lending it (as now) is the right tool; players
   6–8 can never work a menu at the same time.
5. **Two input pipelines (B3, verified).** Ports 1–4: aurora mapping (per-port files, F10 rebinds) →
   `FillTriggersHeldByButtons` → `InputBindings::Apply` → `MotionTrick` → guest buffer → game `PAD::Clamp`. Pads 5–8:
   `BuildStatus` (label-matched face buttons, own dead zone and 150/255 trigger cut, RB/D-pad up as trick) → scratch
   `PAD::Clamp`. The open "tricks harder on screens 5–8" report was shown to follow the screen, not the controller,
   so this is not its cause, but every difference here is a "feels different" risk.

## T3: player 6 not driving with 6 controllers

What is known: racer 6 was neither CPU-driven nor following its pad. With the code above that means its `+0x48`
held the pad's holder (`onPad` true), i.e. the first input updates saw a status with err 0. If `ExtraPadIndex(1)`
had returned −1 from the start, `UpdateExtraPadDriver` would have made racer 6 a CPU and logged
`pads: racer 6 has no pad; it races as a CPU`.

**Hypothesis (inferred):** pad 6's slot was given a controller that is open in SDL but is not the one player 6 was
holding, so it reports "there" with neutral input. Two concrete routes:

- **Automatic mapping by aurora index.** Automatic hands out "the next controller no port uses" in aurora's index
  order, which is `flat_hash_map` iteration order (verified), not connect order. With 6 pads the two leftovers can
  be swapped between players 5 and 6, or one can be a controller SDL opened that nobody holds (a virtual/duplicate
  device, or a pad the user meant for a port).
- **Saved pick by `<guid>#n` (identical pads).** `#n` counts same-GUID controllers in that same hash order, so after
  a reconnect the ordinal can point at the other identical pad. `ResolveSavedPad` does not skip controllers that are
  on ports 1–4, so a saved pick can also resolve to a port player's pad (racer 6 would then copy that player).

**Next check:** reproduce with 6 pads and read, from one run: the aurora `Added controller` lines (names, instances),
pad.cpp's `[pad] player 6: <name>` line (printed whenever the index changes), the `pads: racer … driven by extra pad 2`
line and the absence of the "races as a CPU" line, and the F10 player 5 and 6 rows (their "(Player N)" tags). Then
press buttons on each spare pad with `MKW_EXP_TRICK_LOG=1` to see which one moves racer 6. If the name in the log is
not the pad player 6 holds, the fix is in the mapping: order Automatic by connect time (aurora instance id) rather than
hash order, and make saved picks skip controllers on ports 1–4.

## Proposed design: a second Input::Manager as bank 1

Growing the game's arrays in place is not possible: the manager's offsets are fixed (`CopyPADStatus` with channel 4–7
would read `+16720..`, the flag byte and the field after it), and the menu side has 5 hard-coded slots. Banking fits
the input subsystem well, because almost everything reaches the manager through one global pointer.

1. **One bank-1 manager.** When an 8-player race is built, allocate a second `Input::Manager` and run the game's own
   `__ct` on it (operator new + 0x8051EE7C). Its 4 GCN controllers have channels 0–3, its 4 real holders are real
   holders with rumble parts, its 4 statuses live at bank 1 `+16672`.
2. **One swap.** `EnterBank(1)` points the global (USA `0x809B8F4C`, PAL `0x809BD70C`) at the bank-1 manager and
   copies the shared bytes it needs from bank 0 (`+5772`, `+16724`, `+16726`, the KRM pointers `+16644..`);
   `LeaveBank()` restores. After the game's `Manager::Update(bank 0)`, run `Manager::Update(bank 1)` inside the bank.
3. **The PAD layer knows the bank.** While bank 1 is in: `PAD__Read_HLE` writes pads 5–8's statuses through the same
   pipeline as ports 1–4 (grown to 8 logical ports, see 5); `PAD__ControlMotor_HLE` maps channel 0–3 to pads 5–8's SDL
   gamepads (rumble then works, finding 2); `PAD__Reset_HLE` does nothing. The game's own `PAD::Clamp`,
   `CopyPADStatus` (correct result codes) and `ControllerParams::Fill` run unchanged.
4. **Racers 5–8 point at bank-1 holders.** `+0x48` = bank 1 `+4 + i × 236`, a stable address the kart reads at any
   time, prepared with `PrepareRealControllerHolderForRace(bank 1, i)` (0x805200E4) inside the bank. Keep scenario
   `+0x6` at −1 (it indexes bank 0 everywhere else) and keep the `EndRace` hook. The reconnect screen and pause menu
   lend `SectionPad` slot 4 a bank-1 holder, as now; with finding 1 fixed, `SectionPad::Update` could compute the slot's
   ids itself.
5. **One status pipeline for 8 ports.** `kControllerPortCount` → 8, `controllerPortButtons[8]`, `InputBindings`
   `g_bindings[8]` and the trigger fill for ports 5–8 driven from `ExtraPadIndex`, so F10 rebinds reach pads 5–8 and
   `BuildStatus` goes away. aurora's per-port mapping files stay 4; ports 5–8 use the label-matched layout as the
   base mapping.

What it removes: the channel-0 swap, the `CopyPADStatus` hook, the scratch-stack `PAD::Clamp`, the per-pad
`Controller::Update`/holder update calls, `Fill` with channel 0, and the rumble drop.

### Costs and risks

- **Other readers of the global during the bank-1 update.** Verified so far: `GCNController::UpdateImpl` (manager
  for `CopyPADStatus`), `ControllerHolder::Update` (`+5772`, `+16726`), `RequestRumble` (`+16644..`). Any reader not in
  that list sees bank 1's copy; list each with a guard before relying on it.
- **Wii controllers in bank 1.** `UpdateControllers` updates 4 Wii controllers; in bank 1 they must not consume the
  real remotes' KPAD/WPAD data (inferred risk; check `WiiController::UpdateImpl`'s data source, and leave bank 1's
  Wii controllers unbound or with channel −1).
- **Rumble outside the bank.** `StopAllRumble`/`StopRumble` can be called outside `Manager::Update` (pause, race end)
  with channel 0–3 from a bank-1 controller, which would stop ports 1–4. Route by controller address instead of the
  bank flag if that shows up (log `PAD::ControlMotor` callers with bank 1 out).
- **Lifetime.** The bank-1 manager must be created and freed with the race scene (`RaceScene::CreateAndInitInstances`
  0x8054E1E8 / `OnExit` 0x8054E990 already call `InitRumble`/`ResetRumble` on bank 0), and `__ct` re-registers the
  WPAD sync callback (0x801BF5A0; harmless, inferred).
- Hooks must avoid indirect-dispatch targets (`CreateRumbleController`, holder vtable methods); hook
  `Input::Manager::Update` and creation functions, and boot-test every build.

## Open questions

- Where the channel or params `+12` is read with a 4-entry table (finding 3).
- The rumble crash's faulting guest PC (re-enable requests in a test build, log `RumbleController::Request` and
  `ActivateRumble` per extra holder).
- `WiiController::UpdateImpl`'s data source, for the bank-1 Wii controllers.
- Readers of scenario `+0x6` and of the kart local bit that index by local-player number (A6's sweep), before giving
  racers 5–8 a channel of their own.
