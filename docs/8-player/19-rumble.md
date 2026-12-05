# 19. Rumble for players 5–8: design (Dec 1, 2026)

Part of the [8-player research notes](README.md). **Status: built (option C, steps 1–3) and tested headless on
Dec 1, 2026; not yet played with people.** See "What was built" at the end. Before this, every rumble
request for players 5–8 was dropped. The goal is for pads 5–8 to rumble exactly as ports 1–4 do (items hitting you,
Bob-omb blasts, boosts, walls, camera shake), driven by the game's own rumble code.

Addresses are USA unless marked PAL (the hook macros take PAL). "Verified" means read in the translated code
(`base_common` shard `shard_fee8f49c…`, BuildWorkspace) or in the runtime/aurora source.

## How the game's rumble works (verified)

```
event (item hit, blast, boost, wall, camera shake RaceCameraMgr::ApplyShaking 0x8059E034)
  └─ Kart::Link::ActivateRumble 0x80589BF8 / 0x80589C54 / 0x80589D4C
       gates: racedata(0x809B8F68)+2932 != 1, kart status +0xC bit 0x80000 set, status +0x4 bit 0x10 clear
       holder = Raceinfo(0x809B8F70)+12 [racer] -> +0x48
  └─ ControllerHolder::RequestRumble(3 args) 0x8051D5C0           (PAL 80521A34)
       a global state check (0x80387C48 -> +84 -> +36, vtable +12), then
  └─ ControllerHolder::RequestRumble(4 args) 0x8051D658           (PAL 80521ACC)
       holder +0x20 == 0 -> return; controller(+4) vtable +20 HasRumble == 0 -> return
       controller vtable +16 type -> KRM table (manager +16648 / +16652, loaded by InitRumble)
       pattern priority bookkeeping in holder +16/+20/+24
  └─ RumbleController::Request(KRMEntry) 0x80521500 or Request(float) 0x80521600 (PAL 80525A74)  on holder +0x20
                                   ...  queued in the RumbleController, nothing reaches hardware yet ...
ControllerHolder::Update 0x8051CD24 (each frame, holder vtable +0xC)
  └─ RumbleController::Update 0x80521298 -> owner holder ActivateRumble 0x8051DC04 / StopRumble 0x8051DC1C
  └─ controller vtable +24 / +28: GCNController::ActivateRumble 0x8051E3E4 / StopRumble 0x8051E3D8
  └─ PAD::ControlMotor(controller +0x9C, 1 / 0)  0x801AF868  ==  PAL 801AF908 = PAD__ControlMotor_HLE (pad.cpp)
  └─ aurora PADControlMotor(chan) -> controller whose SDL *player index* == chan -> SDL_RumbleGamepad
```

- `CreateRumbleController` 0x8051CA48 makes two `RumbleController`s (48 bytes each) at holder `+0x20`/`+0x24`, each
  initialised with the holder as owner. The extra holders already get them (`RaceinfoPlayer_ct_80533ed8`).
- `GCNController::HasRumble` 0x8051C288 reads one global save-data flag (the license's rumble option), the same for
  every player. `RequestRumbleByDuration` and `…NoFaderCheck` null-check `+0x24` the same way.
- `Manager::InitRumble` / `ResetRumble` (called from `RaceScene::CreateAndInitInstances` / `OnExit`) only load and
  clear the KRM pattern table; they do not loop over holders. Outside a race the table is null and every request
  returns early.
- **The controller channel is read in exactly one place: `GCNController::ActivateRumble/StopRumble` → `PAD::ControlMotor`.**
  Everything before it is per holder, not per channel (agrees with note 12, finding 2).
- Menu rumble (`CMM::CheckActions` → `Manager::RequestRumbleByDuration`) has a `player < 4` guard, so menu player 5
  (SectionPad slot 4) never rumbles, in the base game too. Nothing to do for menus.

### Where a request from player 5–8 ends up today and without the drop

Extra controllers keep their real channel 4–7 at `+0x9C`; it reads 0 only during `Input::Controller::Update`
(`UpdateExtraController`). `RumbleController::Update` runs later, inside the holder update (`UpdateExtraHolder`),
after the channel is restored. So with the drop removed the motor call would be `PAD::ControlMotor(4..7, cmd)`.
aurora then looks for a controller whose SDL player index is 4–7. aurora only assigns indices 0–3
(`ensure_player_index`), so normally nothing rumbles. A controller another app or SDL numbered 4–7 would rumble
instead, which is the wrong pad. It does not crash. Channels 0–3 are never used by the extra controllers on this
path, so un-dropping can't rumble players 1–4's pads by mistake.

## The old crash

History: `7c9364f` added the rumble parts (a Bob-omb's camera shake had "jumped to address 0" without them). Then
`006d669` said it "still crashed with a pad on player 5" and dropped the requests at `ControllerHolder::RequestRumble*`.
That hook stopped the game at start (stale indirect dispatch: the memory note says dispatch-table hooks need a full
LocalBuild). `34af115` moved the drop to `RumbleController::Request(float)` (PAL `80525A74`, today's hook).

The code doesn't explain the crash:

- Every rumble entry point null-checks `+0x20`/`+0x24` before using them, so missing parts can't jump to 0 on this path.
- With parts present, the only new indirect calls are the extra `GCNController`'s vtable `+16/+20/+24/+28`. These
  are the same vtable that ports 1–4's GCN controllers use every race, and they are fine as long as holder `+4` holds
  the controller (`RealControllerHolder::SetController` sets it; worth asserting).
- Reading a vtable through a null `+4` would read guest address `0x14`, which is likely 0, and jump to 0. That is the
  one plausible "jump to 0" on this path. It would happen if a request reached a holder whose controller pointer was
  0 (for example an extra holder used before `SetController`, or after the race freed something).
- Inferred: the crash may also have come from a ninja-only build (indirect-dispatch tables out of date), which was
  being worked around at the same time. It was never caught with a guest PC.

- **Today's drop is only partial (verified).** `RequestRumble(4 args)` calls `Request(KRMEntry)` (0x80521500) for
  KRM entries whose first byte is 0, and `Request(float)` (0x80521600, the hooked one) only for entries whose first
  byte is 1. `RequestRumbleByDuration` also only uses `Request(float)`. So since `34af115` the `KRMEntry` half of the
  requests for players 5–8 has been running: queued, played by `RumbleController::Update`, and sent to
  `PAD::ControlMotor(4..7)`, which reaches no pad. Races with pads on 5–8 have run since then without the crash,
  which is evidence that the playback half is safe. What's still blocked is the float branch: KRM entries with first
  byte 1, whose strength is computed from the caller's float and the entry's range, plus `RequestRumbleByDuration`.

So the cause is **unknown, not disproved**. The plan below turns the drop into a logged guard first (step 1) so the
crash, if it is still there, shows up with a PC and a holder, not as a silent drop.

## Options

| | What | Parity | Verdict |
|---|---|---|---|
| A | Keep dropping (today) | None: 5–8 never rumble | No |
| B | Hook `Kart::Link::ActivateRumble` / `RequestRumble` and call `SDL_RumbleGamepad` with our own strengths and durations | Fake: re-implements the KRM patterns, priorities and stops, and misses every caller we don't hook | No (per-call fake) |
| C | **Let the game's rumble run unchanged on the extra holders, and teach the PAD driver layer that motor channels 4–7 are pads 5–8** | Exact: same patterns, priorities, timing, stops and save-data option as ports 1–4 | **Recommended** |
| D | Bank-1 `Input::Manager` (note 12): extra controllers report channel 0–3 inside the bank, motor routing by bank flag | Exact | Later. Its own risk list says stops issued outside the bank would hit ports 1–4. C's routing by channel 4–7 is unambiguous at any time and stays valid under D if bank-1 controllers keep channel 4–7 outside their update |

C follows the project rule. The game keeps consistent data: each controller has its own channel, 4–7, and its own
rumble parts. Its own code decides everything. The runtime only does what `PADControlMotor` already does for ports
1–4: turn "motor on/off for channel N" into the right physical controller.

## Recommended plan (option C)

1. **Turn the drop into a guard, not a block.** Replace `RumbleController_Request_80525a74`'s unconditional return.
   Pass the request on when the extra holder is sane: holder `+4` is a guest pointer whose vtable is the GCN
   controller vtable, and `+0x20`/`+0x24` are guest pointers. Otherwise drop it and log once with the holder, `+4` and
   `LR`. Same hook, same address, no new indirect-dispatch hooks. `MKW_EIGHT_VIEW_RUMBLE=0` keeps today's drop as
   the escape hatch.
   - `Request(KRMEntry)` (0x80521500, PAL `80525974`) already runs unguarded for 5–8 (see "The old crash"). Give it
     the same guard and log, so both entries behave alike and a bad holder is caught on either. It's called
     directly, so the hook is safe.
2. **Route motor channels 4–7 in `PAD__ControlMotor_HLE` (pad.cpp).** `chan` 4–7 → `ExtraPadIndex(chan − 4)` →
   that controller. Keep the existing `g_rumbleEnabled` (F10) check in front, so the F10 switch covers 5–8 with no
   extra code. Respect `SwapPad1Pad5()` (pad 5's motor goes to port 1's controller while swapped, and the reverse),
   and send nothing for `MKW_EXP_PAD5_HOLD` / `MKW_EXTRA_PADS_FROM_PORT1`, or log it (see testing).
   - To rumble the pad *the same way* aurora does for ports 1–4 (GameCube-adapter on/off, the controller's own
     low/high intensity from its mapping, the GC Pocket+ ordinary-stop workaround), add one small aurora function
     next to `PADControlMotor`: `PADControlMotorForIndex(u32 index, u32 cmd)`. It holds the same body, looked up by
     controller index instead of player index (`g_GameControllers` iteration as `PADGetSDLGamepadForIndex`). This
     avoids copying aurora's internals into the runtime. Fallback without touching aurora: `SDL_RumbleGamepad(
     PADGetSDLGamepadForIndex(i), low, high, 0)` with aurora's default strengths, and on/off for
     `PADGetControllerTypeForIndex` = GameCube. This is less exact (it ignores per-controller intensity).
   - Remember per extra pad which SDL controller is rumbling. If `ExtraPadIndex` changes mid-rumble (F10 re-pick,
     reconnect), stop the old controller first.
3. **Stop everything wherever ports 1–4 are stopped by the runtime.** `DrawRumbleSettings` (checkbox off) and the
   shutdown path (`settings_overlay.cpp` ~line 2010) call `PADControlAllMotors` for 4 ports. Add a
   `PAD_HLE_StopExtraMotors()` that hard-stops the controllers remembered in step 2. Also call it when 8-view
   leaves a race (where the extra pads are cleared) and when a racer 5–8 is handed back to its AI holder (`EndRace`
   hook, pad dropped to CPU). The game's own stops can't reach a holder it no longer updates.
4. **Check the kart-side gates for racers 5–8.** `Kart::Link::ActivateRumble` needs kart status `+0xC` bit `0x80000`
   (unknown meaning; it decides who may rumble). Racers 5–8 are built as CPUs and only have `+0x14` bits swapped
   (`InputManager_Update_805238f0`). If bit `0x80000` is a "local player" bit set at build, kart events will never
   ask to rumble for them even with steps 1–3, and only the camera-shake path would. Log `+0x4`/`+0xC` for racer 1
   vs racer 5 in the first test. If they differ, find who sets `0x80000` for local karts and set it in the same
   place `+0x14` is swapped (as consistent data, like the existing local switch), not by forcing the request.
   Long-term this goes away when racers 5–8 are built as local players (bank 1 / note 13).
5. **F10.** Nothing new is needed for the on/off switch (step 2 puts it in front). Optional: show "vibration" next
   to each Players 5–8 row once `PADControlMotorForIndex` exists, and use the same per-controller intensity as the
   port rows if the aurora mapping UI is reachable for that controller.
6. **Wii Remotes.** Not relevant now: `kRemoteSlots = 4` and players 5–8 can only be SDL gamepads. Wii Remote
   players on ports 1–4 are unchanged (`WiiController::ActivateRumble` → WPAD). If remotes are ever allowed on 5–8,
   the same rule applies: route by the controller's real channel at the WPAD layer.

Expected size: about 40 lines in pad.cpp, 20 in eight_view_mode.cpp, about 30 in aurora (one function), and 2 call
sites in settings_overlay.cpp. Needs a **full LocalBuild** (no new indirect hooks, but the existing `80525A74` hook
changes) and must follow the build-lock rules.

## Risks

- **The old crash comes back.** Step 1's guard and log is the mitigation, and `MKW_EIGHT_VIEW_RUMBLE=0` restores
  today's behaviour. Test with Bob-ombs and Blue Shells first (the original trigger), on a full build.
- **Wrong pad rumbles.** Ruled out for ports 1–4 (the extra controllers never use channels 0–3). Within 5–8 it depends
  on `ExtraPadIndex`, the same mapping that already decides who drives, so rumble follows the pad that steers. The
  hash-order caveat in note 12 (T3) applies to both alike.
- **Stuck rumble.** A holder the game stops updating (racer finished → AI holder, pad unplugged, race exit) keeps its
  motor on. Step 3 covers the runtime-owned transitions. Pause: the holder updates keep running from the
  `InputManager_Update` hook, so the game's own pattern timers expire as for ports 1–4. Confirm in test.
- **Rumble on CPU-driven 5–8 racers** (no pad, `UpdateExtraPadDriver` gave the AI holder). Requests go to the AI
  holder (no rumble parts → early return), as for real CPUs. Correct.
- **Threading.** `PAD__ControlMotor_HLE` runs on the game thread, the same as ports 1–4. `ExtraPadIndex` is already
  called there (status reads). No new locking.

## How to test

Headless (no controllers, no humans):

- `MKW_EIGHT_VIEW_PADS=1 MKW_EXP_PAD5_HOLD=1 MKW_EXP_GIVE=6` (Bob-ombs) or `…=7` (Blue Shell): player 5 drives and
  picks up items. Add a log line in step 2: `[pad] motor ch 4 cmd 1 -> pad 5 (<controller>|none)`. Expect motor
  on/off pairs for channel 4 when racer 5 is hit or near a blast, the same cadence as channel 0 for racer 1 in the
  same race. No crash, and no "rumble guard" line from step 1.
- The step 4 log: kart status `+0xC` / `+0x4` for racers 1 and 5 after the local switch.
- `MKW_EIGHT_VIEW_RUMBLE=0`: the old drop; the motor log for channel 4 stays empty.

With pads:

- Pad on player 5 (F10 Players 5–8 row): get hit by a red shell, drive into a wall, take a boost pad, sit near a
  Bob-omb blast. Pad 5 should rumble like pad 1 does for the same events. Try an Xbox pad and a GameCube adapter pad.
- F10 "Controller vibration" off mid-rumble: pads 1–8 all stop. Back on: rumble resumes on the next event.
- Re-pick player 5's pad in F10 mid-race, unplug and replug pad 5, finish the race while rumbling, quit to menu while
  rumbling: nothing stays buzzing.
- `MKW_EXP_SWAP_PAD1_PAD5=1`: rumble follows the swap.

## Open questions

- What kart status `+0xC` bit `0x80000` means, and whether racers 5–8 have it (step 4).
- The guest PC of the old crash, if step 1's guard ever fires.
- Whether pause or race end calls a holder stop (`StopAllRumble` 0x8051DBA0, `StopCurrentRumble` 0x8051DC30)
  through the holder vtable for ports 1–4. No direct race-code callers were found, so 5–8 may need step 3's
  runtime stop at the same moments.

## What was built (Dec 1, 2026)

- **aurora** `PADControlMotorForIndex(index, cmd)` (`lib/dolphin/pad/pad.cpp`, `include/dolphin/pad.h`):
  `PADControlMotor`'s per-controller code moved into a shared `control_controller_motor`, used by both.
  Pads 5–8 have no port mapping, so they use aurora's default intensity (32767/32767).
- **pad.cpp:** `PAD__ControlMotor_HLE` sends channels 4–7 to `PadExtraControlMotor(chan − 4)`, which drives
  `ExtraPadIndex`'s controller. The F10 switch is checked first. `MKW_EXP_SWAP_PAD1_PAD5` swaps channel 0 and 4.
  The controller left rumbling is remembered (by `SDL_Gamepad*`, since indices shift), and is stopped if the
  player's controller changes. `PAD_HLE_StopExtraMotors()` stops all of them. `MKW_EXP_RUMBLE_LOG=1` logs
  every channel 4–7 command.
- **eight_view_mode.cpp:** the drop is now a guard on both `RumbleController::Request(KRMEntry)` (PAL `80525974`, an
  indirect-dispatch target: full build needed) and `Request(float)` (PAL `80525A74`). A request goes ahead when
  holder `+4` is the pad's controller with a vtable and both rumble parts exist. Otherwise it is dropped and logged
  once (`rumble: dropped a … request`). `MKW_EIGHT_VIEW_RUMBLE=0` restores the old drop. `ClearExtraPads` stops the
  pads.
- **settings_overlay.cpp:** vibration switched off and shutdown also stop pads 5–8.
- Not done: step 4 (kart status bits). Not needed: the motor log shows racers 5–8 get kart and camera-shake rumble.
  A log of the bits at the "local players now" point read 0 even for racer 1 (too early), so it was removed.

### Test (headless, full LocalBuild, 150 s)

`MKW_EIGHT_VIEW=1 MKW_BOOT_SECTION=27 MKW_EIGHT_VIEW_PADS=1 MKW_EXP_PAD5_HOLD=1 MKW_EXP_GIVE=6 MKW_EXP_RUMBLE_LOG=1`,
`--race-players=4`, with a Switch Pro and two Xbox pads connected:

- Players 5 and 6 (each with a controller) got 616/562 motor-on and 80/68 motor-off commands, sent to their own
  controllers. Players 7 and 8 had no pad (CPU, AI holder) and got none, as for real CPUs.
- No `rumble: dropped` line (the guard never had to fire). No crash. Both pads ended stopped.
- **The old "jumped to address 0" is explained.** A Bob-omb blast logged a register dump with `PC=0x00000000`
  under `RaceCameraMgr::ApplyShaking` → `RequestRumble(3 args)`. It is the game's own non-fatal warning
  (`nw4r::db::VWarning`, "arithmetic.h … Object not valid.", the one note 06 lists). The runtime's warning report
  prints a stale PC of 0. The game carried on rumbling afterwards. The earlier "crash" was most likely this dump
  (plus the stale-dispatch crashes of the hooks at the time).
- Note for tests: `MKW_EXP_PAD5_HOLD` fakes player 5's *input* only, and the rumble still goes to the controller
  Automatic picks for player 5, if one is connected.

Still to check with people: the feel matches pads 1–4 (red shell hit, wall, boost, blast), on a GameCube adapter
pad too; F10 off mid-rumble; re-pick or unplug pad 5 mid-rumble; quit to menu while rumbling.
