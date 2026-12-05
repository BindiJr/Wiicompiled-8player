# 9. Best-practices audit of the 8-player code (Nov 30, 2026)

Part of the [8-player research notes](README.md).

A read-only review of the uncommitted `eight-player-split-screen` working tree:
[eight_view_mode.cpp](../../runtime/src/hle/eight_view_mode.cpp),
[input/pad.cpp](../../runtime/src/hle/input/pad.cpp),
[split_screen_experiment.cpp](../../runtime/src/hle/split_screen_experiment.cpp) and
[boot_race.cpp](../../runtime/src/hle/boot_race.cpp), checked against notes 06–08. No code was changed.

What I looked for: places where a symptom was patched and the cause left alone, values picked by feel, timers and grace
periods, leftover test switches, values faked on every call where one correct state would do, duplicated logic, guest
memory written without checks, hook-ordering assumptions nobody wrote down, and plain correctness risks.

Findings are ranked by risk: **A** can corrupt memory, hang the game or break a race; **B** is a workaround that hides a
cause or will break when something nearby changes; **C** is cleanup. Line numbers refer to the working tree as of this
review.

"Verified" means I followed the code path and am sure of it. "Plausible" means the reasoning holds, but it depends on
game behaviour I couldn't check without running the game.

## Status (Nov 30, 2026, after the first round of fixes)

Line numbers in the findings below refer to the code before these fixes.

| Finding | Status |
| --- | --- |
| A1 Lakitu holder overflow with 3 local players | **Fixed.** The holder only takes screens 4–7. A spectator on screen 3 gets its Lakitu from the game's own manager: its kart is flagged local during `Lakitu::Manager::Init` and the forwarded calls. Not yet run with 3 native screens: the boot route gives 4 screens even with `--race-players=3`, so it needs a 3-controller menu race |
| A2 Loops assuming spectator `i` is screen `4+i` | **Fixed:** karts kept up to date, FINISH! and the 3D-audio fold work by screen. The pad log names the real screen. Pads still go to the first 4 spectated racers |
| A3 Missing pad makes the race unable to end | **Fixed, revised after playtest.** A racer whose pad isn't there from the start races as a real CPU: the AI holder in `+0x48` **and** the kart's CPU flag (status `+0x14` bit `0x1`), exactly as a spectated CPU. (A first version instead made `boot_race.cpp`'s IsCPU hooks answer "CPU". That hook answers with the local bit, `2`, and the game's own callers read it inconsistently.) If a pad turns up later, the player takes over. A pad that **drops out mid-race** pauses the race and the kart waits; there's no CPU takeover, as in the base game. Racer 5's disconnect paused the race in a playtest. **Reconnect screen fixed (playtested):** a pad 5–8 that drops out borrows `SectionPad` slot 4 (unused in a local race) after each `SectionPad::Update`: its holder, its controller id as current id, and as new id only while the pad is there, plus the slot's bit in the mask (`+0x58`). The game then shows its own `Pages::RecognizePad` and closes it when the pad is back. If slot 4 is already in use, the pause menu is the fallback. The slot is put back at race end (`EightViewAfterSectionPadUpdate`). Its icon showed `???` (the indicator font only has ports 1–4). **8-player icon done (playtested):** a 4×2 grid per player (top row 1–4, bottom 5–8) in the HUD colours, made from the font's own bars when the reconnect screen first opens (`MakeIndicatorGrids`, in place of the unused white set). Pads 5–8: slot 4 carries a GameCube id for channel 0–3, so the game's own escape picks the white bar holding their grid. Players 1–4: the bar the game picks for them holds their grid while the screen is up and is put back after (`ShowGridOnGlyph`). See note 11 |
| T-posed drivers on screens 5–8 (playtest, menu route) | **Fixed (my regression).** A menu race loads the kart archives in a first scene, then rebuilds the race in a "Scene Restart" without loading them again. The new per-race reset (A7) cleared the record of which racers have the full archive at that restart, so the drivers were set up for low detail while their full model was still drawn unanimated. The record is no longer reset, and one function (`FullDetailDriver`) now decides full detail for the kart model, the driver setup and the driver's model pair, so a driver without full-detail setup keeps the game's own low-detail pair instead of a T-posed full model. The boot route has no restart, which is why the headless runs didn't show it. Needs a playtest from the menus |
| A4 Error codes reversed | **Fixed again (the first fix was itself reversed).** `Input::Manager::CopyPADStatus` (USA `0x805201B4`) returns 0 ok, **2 for no controller** (PAD error −1) and 1 for other errors; `GCNController::UpdateImpl` clears the controller's connected byte `+80` only on 2. The status-copy hook now answers the same (verified in the game code; found by the input inventory, note 12) |
| A5 hudPlayerIds/cupId overlap | Open. Needs the search of the generated code for readers |
| A6 Racers left local after the race | **Restore fixed:** `RestoreRacerTypes` puts the saved scenario type back when the race scene exits or a new race is set up. Searching the game for 4-entry arrays indexed by local players is still open |
| A7 Per-race state not reset | **Fixed:** `ResetPerRaceState()` at race scene exit (wipe controls, clip data, POW/Blooper pointers, listeners, hidden driver models, FINISH flags, archive kinds); `g_extraStartHeld` is cleared with the pads. The Lakitu holder and the 8-warning manager stay until their destructor hooks have run |
| B1 Auto frame rate and the controller stall | The cause was fixed in another session (SDL DirectInput backend off in `main.cpp`). There is no grace period; auto mode is unchanged |
| B2 Rumble on pads 5–8 | Open (dropped as before). Next step: check whether the holder update reads channel 4–7 |
| B3 Separate input mapping for pads 5–8 | Open. The stale comment is fixed, and the comment now says F10 rebinds don't reach pads 5–8 |
| B5 Spectator rule duplicated | **Fixed:** one `PickSpectated`, used by `Activate` and the archive prediction. `MKW_EIGHT_VIEW_SPECTATE` now gets full detail on the menu route too |
| B6 Lakitu shadow by address range | **Fixed:** matched by `Lakitu::Player +0x28` |
| B7 Radii by feel | Open |
| B8 Frame-rate-dependent timers | **Countdown fixed:** counted in race logic steps (`EightViewRaceTick`, called after `RaceScene::OnCalc`), 90 steps = 1.5 s at both 30 and 60 fps. The pause-request expiry is open |
| B9 Order-dependent hooks | `ShowSpectatorFinish` moved from `PowMgr::Update` to the race tick. The POW and Blooper allocations are now checked (the grown block must carry the race's screen count, otherwise an `ERROR` line). The `snprintf` naming and shadow sound manager are open |
| B10 Test switches | Kept for now: the trick and swap switches are in use for the open trick bug |
| T1 Trick sounds on screens 5–8 (playtest) | Open. Tricking off a boost panel works on screens 5–8 (easy to do), but **makes no sound**. Tricks off ramps without a boost panel are still hard to do there. The missing sound may mean other sounds for racers 5–8 are missing too: a sound audit (each sound a racer makes, on each screen) is worth doing |
| T5 Tricks off small ramps on screens 5–8 (playtest) | **Explained (rendering session):** in scripted tests on bikes, racers 5–8 trick exactly as often as 1–4. On a bike an early trick press starts a wheelie instead (kart status `0x100000`), and players 5–8 always race the CPU's vehicle pick, often a bike. The fix is a character and vehicle pick for players 5–8 (note 14, ranked step 5). The missing trick *effect* is separate: the effect is loaded for all 8 racers identically (verified), so it is a firing or drawing problem on screens 5–8, still open |
| T6 Trick reaction for racers 5–8 (playtest) | **Animation and effect fixed (playtested):** the game skips a driver's trick animation when the driver is far from every camera, and measured only screens 1–4's cameras. The rendering session's hook (PAL `0x80787D18`) also measures screens 5–8. Player 5's trick and drift/mini-turbo **voice lines fixed (playtested):** `Audio::RaceMgr::SortAndToggleActors` muted actors by distance to screens 1–4's listeners only. The rendering session's sound-budget fix ranks by the nearest of all 8 (kill switch `MKW_EIGHT_VIEW_AUDIO_BUDGET=0`). **Intermittent voice lines (Dec 1, 2026), fixed (playtested Dec 1: trick and drift voices on screen 5):** the ranking was right but the budget was too small. After ranking, the sort keeps the first N actors of each kind and mutes the rest (`LinkedRaceActor::Toggle`, actor `+29`), N read from a byte table indexed by the screen count (USA `0x8089D488`, one row per kind). For 4 screens it keeps 5 karts (KartActor, kind 5/6: each player's + 1) and 6 voices (CharacterActor, kind 4: each player's + 2). With 8 human racers, 8 karts and 8 voices sit next to a camera, so which 2 voices and 3 karts lost their place changed from one ranking to the next. Evidence: the user's Dec 1 trick log (`MKW_EXP_TRICK_LOG`): racer 6 (pad) had its voice muted (`CharacterActor +177` = 1) at each of its 3 tricks, and racers 1–8's voices were muted and back 11–35 times each in one race; the trick voice (USA `0x808621F8`) gives up when `+177` is set. Racers 1–4 lost lines too. Drift and boost sounds come from the KartActor, so they dropped out the same way. **Fix:** while the sort runs on 8 screens, the 4-screen bytes of the kart and voice rows hold the same rule for 8 players (one more place per screen 5–8 player: 9 karts, 10 voices), put back after. The other kinds (shared, not one per player) are unchanged. The table's address is read from the sort's own `lis`/`addi r31` and checked against the expected bytes (log line `audio: sound budget sizes at …`). Kill switch `MKW_EIGHT_VIEW_AUDIO_BUDGET_SIZE=0`. Headless check (boot route, 150 s, pad 5 held, trick log on): with the fix no voice of racers 1–8 was muted once; with `MKW_EIGHT_VIEW_AUDIO_BUDGET_SIZE=0` racers 1–5 were muted 52–91 times each. Deployed to `Experiment` Dec 1, 09:30 (old exe kept as `WiiCompiled.exe.bak-trickvoice`). Not measured: AX voice use with 4 more actors sounding |
| T7 Intro flyover on screens 5–8 (playtest) | (a) **Fixed (playtested, rendering session):** the menu route plays the flyover in a scene built before 8-view is on (screen count 1). There, `DriverMgr::IsPlayerComputer` answered low detail for racers 5–8 although their full archives were loaded, so their full models were drawn unanimated. The hook now answers full detail in that scene too (kill switch `MKW_EIGHT_VIEW_FLYOVER_DETAIL=0`; note 16). Original report: the drivers shown on the bottom 4 screens T-posed during the flyover, likely the 8-view's spectator visibility and animation pass for screens 4–7 not running during the intro stage (raceinfo `+0x28` = 0), so full-detail drivers are drawn unanimated. (b) A on pad 5–8 didn't skip the flyover. **Fixed (playtested Dec 1, 2026: pad 5's A skips the flyover):** the flyover is its own run of the race (racedata camera mode `+0xB74` = 5, set by `Pages::MultiPlayer`), and it ends with a scene restart into the real race (camera mode 0), where 8-view comes on. The skip is in `Raceinfo::Update` (USA 0x8052E66C): once the intro timer (`+0x1E`) passes 60, it checks every racer's `+0x48` holder for a fresh A (`+92 & 1 & ~+144`), sets `+0x2C` and restarts. Racers 5–8 only got their pads' holders once 8-view was on, so in the flyover their `+0x48` was the AI holder. They now get their pads in the flyover scene too (`FlyoverPadSlot`, `RaceinfoPlayer_ct`; the input hook updates their controllers and holders there, with no driver switching or pause). Kill switch `MKW_EIGHT_VIEW_FLYOVER_PADS=0`. Earlier attempt (SectionPad slot 4, page input managers) removed: the skip isn't a menu action. The boot route (`MKW_BOOT_SECTION`) can't play the flyover: camera mode 5 crashes there even without 8-view (`CtrlRaceNameBalloon::UpdatePosition`), so this was checked only by reading the code and the user's logs (flyover ~970 frames, then "2 Scene Restart") |
| Test switch `MKW_TEST_END_RACE` (F9) | **Fixed (playtested):** F9 used to only answer `GMDataVS::CanRaceEnd`, which the game asks only when a racer finishes. It now finishes every racer still racing through the game's CPU-finish routine (USA `0x80530184`). F9 → results → Next Race works |
| T2 Drift sound (playtest) | Open, to look into later. The drift sound seems tinnier than in the base game, and charging a mini-turbo gives a sharp crack. It happens on the top screens too, so it may not come from racers 5–8; the 8-screen audio changes (folded 3D listeners, extra voices) are a suspect. Compare with 8-view off. (The pops heard on Moo Moo Meadow are the course's Monty Moles and are fine) |
| T3 Player 6 not driving with 6 controllers (playtest) | Open. With 6 controllers connected, racer 6 was neither driven by the AI nor by its pad: its pad's inputs didn't reach the kart. A pad that is there keeps the racer on the pad (`UpdateExtraPadDriver`), so the likely cause is on the input side: which host controller F10 maps to player 6 (`ExtraPadIndex`, B3), or the pad reporting "there" with no input. Next step: the `pads:` log lines and the F10 player 6 row during such a race |
| T4 Course pops in during the intro (playtest) | **Fixed** (confirmed in a playtest, Nov 30). **Not ours:** shader compilation, not the screens 5–8 culling (ClipInfo culling only covers objects, not the course model). A headless 8-player race builds about 140 pipelines in the first frames of the intro (race stage 0). With F10 "Skip draws while shaders compile" on (the default; boot-race runs turn it off), every draw whose pipeline isn't built yet is dropped, so the course shows up piece by piece. Normally the persistent cache (`%LOCALAPPDATA%\WiiCompiled\Cache\pipeline_cache.db`, seeded from `initial_pipeline_cache.db`) has them ready at boot. **But both cache databases (`pipeline_cache.db`, `dawn_cache.db`) have been corrupt since Nov 30 19:44**, after a headless test run crashed (pid 14148) with them open. Aurora then ignores the Dawn cache and fails every pipeline-cache write ("database disk image is malformed") and never repairs either, so every launch compiled every shader again. **Fix:** aurora's `sqlite::open_cache_db` (`lib/sqlite_utils.hpp`) runs `PRAGMA quick_check` on open; a damaged cache is moved aside (`*.damaged`) and rebuilt, and the bundled seed is merged back in. **Signal:** `[popin]` log lines (`runtime/src/hle/pipeline_popin_log.cpp`) give the race stage and, every 30 frames, how many pipelines were queued and built and how many draws were skipped. Deployed at 21:33. The first launch with it (AuditTest) moved both damaged caches aside, and they now pass quick_check (2152 and 6411 rows). The player's next game built all 2152 shaders behind the startup screen and started the intro with 0 queued and no skipped draws. Healthy-cache note: about 900 cached shaders are compiled in the background at boot, and the startup screen waits up to 3 minutes for them, so with a healthy cache the intro only pops in for a course or kart combination never seen before. The player confirmed in a playtest that the intro no longer pops in. Headless tests share the player's cache folder, so a crashed test can corrupt it again; giving them their own cache would prevent that |
| Test switch `MKW_TEST_END_RACE` | Added: F9 ends the race for everyone (GMDataVS::CanRaceEnd answers yes), for testing Next Race without finishing; a number N ends it N seconds after GO |
| C | `IsRamPointer` now accepts MEM2 like `IsGuestPointer`; pads 5–8's controller lookup is cached and rebuilt only when controllers or picks change; stale comments, the file header, `<chrono>` and the dead branch in `pad.cpp` are fixed. The rest is open |

### Subsystem inventories (Nov 30, 2026, evening)

Each subsystem was inventoried for 4-player assumptions, in the format of the audio note: [10 audio](10-audio-inventory.md) (rendering session), [12 input](12-input-inventory.md), [13 race state](13-race-state-inventory.md), [14 UI](14-ui-inventory.md). The direction they share is to **grow** a 4-entry structure where the game allocates by count, and otherwise **bank** it: a second copy for screens 5–8, swapped in around the game's own unchanged code. Per-call fakes are to go.

What they changed in the plan:
- **A4 was reopened and fixed** (the status-copy codes were reversed; see A4).
- **A5 is harmless in VS:** the only cupId readers act in GP only (note 13). The HUD for players 5–8 relies on the 8-entry `hudPlayerIds`, so the fix is to guard the cupId readers (or bank `hudPlayerIds[4..7]`), not to stop the overlap (notes 13, 14).
- **No new overflow in race state** (note 13). The 4-entry structures are already grown or banked. Keep the local count (racedata `+38`) at 4: the race HUD's per-slot arrays (page `+0x60`, `+468`, flag bytes `+96..+99`) loop over it.
- **T1 (part):** `Item::Player +564` (screen) is guarded `< 4`, so racers 5–8 get no item roulette or item-get sounds (note 13; for the audio work).
- **T3:** a likely cause in which host controller "Automatic" or a saved pick hands out, with the exact check to run (note 12).
- **B2 (rumble):** the channel only reaches `PAD::ControlMotor`, so channels 4–7 don't explain the crash. Un-dropping would rumble the wrong pad (note 12).
- **Menus are fixed at 5 players** (SectionPad, ControlsManipulatorManager). Lending slot 4 is the right tool, and only one pad 5–8 can work a menu at a time (notes 12, 14).
- **Players 5–8 make no character or kart picks**, and the race-end menu has no change-character option (note 14).

Ranked next steps:
1. Playtest the current build: the reconnect icon (game-drawn grid), the audio stage 2 sounds, the A4 fix.
2. T3 check (note 12's 6-pad log comparison), then fix.
3. One bank switch `EnterBank(1)`/`LeaveBank()` shared by audio and race state; move `hudPlayerIds[4..7]` and the ClipInfo / Lakitu passes onto it (notes 10, 13).
4. Item roulette and item-get sounds for racers 5–8 (`Item::Player +564`), with the audio banks.
5. Picks for players 5–8: run the character, kart and drift pages a second time with banked `SectionParams` picks (note 14).
6. Input bank: a second `Input::Manager` for pads 5–8. It brings F10 rebinding (B3) and correct rumble (B2), and removes the channel-0 swap (note 12).
7. Guards after the 4- and 5-entry arrays named in notes 13 and 14 while the banks are built.

---

## A. High risk

### A1. Three local players: the spectator Lakitu holder can overflow (plausible)

[eight_view_mode.cpp:2387-2411](../../runtime/src/hle/eight_view_mode.cpp:2387)

`CreateSpectatorLakitus` flags as local every kart on a screen `>= nativeScreens`. It then calls the original
`CreatePlayers` (`MKW_GUEST_NEXT(8071E480)`) directly, which skips the `WithScreenCountCapped` wrapper on the
`CreatePlayers` hook. The holder is a 40-byte copy of the manager with room for **4** players (`+0x14..+0x20`, count at
`+0x24`).

- With 4 local players, screens 4–7 get 4 Lakitus, which fit.
- With **3** local players (`MKW_EIGHT_VIEW=1`, menu route), screens 3–7 hold **5** spectated racers. A 5th Lakitu would
  be written over the count field at `+0x24` and then past the 40-byte block.

The 4-player menu route and the 5–8 Players buttons (which always register 4) never reach this, which is probably why it
hasn't been seen.

**Why it matters:** heap corruption, the same kind as the POW, Blooper and item-warning overruns that were already
fixed.

**Better fix:** decide what screen 3 is when there are 3 local players. Then either:
- flag only screens 4–7 as local for the holder call, or
- run the holder call with the screen count capped and size the holder from the number of spectator screens.

Add `assert(count <= 4)` after the call.

### A2. Three local players: several loops assume spectator `i` is screen `4 + i` (verified)

`g_state.spectated[i]` sits on screen `nativeScreens + i`. With 3 local players that is screens 3–7, five racers. Several
places cap at 4 or index as if `nativeScreens == 4`:

| Where | Effect with 3 local players |
| --- | --- |
| [:795](../../runtime/src/hle/eight_view_mode.cpp:795) karts kept up to date near spectators (`k < 4`) | Covers screens 3–6. Screen 7's racer never has its nearby objects kept up to date |
| [:2203](../../runtime/src/hle/eight_view_mode.cpp:2203) `ShowSpectatorFinish` (`i < 4`) | Screen 8 never shows FINISH! |
| [:4146](../../runtime/src/hle/eight_view_mode.cpp:4146), [:4197](../../runtime/src/hle/eight_view_mode.cpp:4197), [:4221](../../runtime/src/hle/eight_view_mode.cpp:4221) pads (`i < 4`, channel `4 + i`) | Pad 5 drives the racer on screen 4 (index 3), screen 8 gets no pad, and the log line says "screen 5" for the racer on screen 4 |
| [:2796](../../runtime/src/hle/eight_view_mode.cpp:2796) `FullListenerSet` needs `nativeScreens == 4` | The 4 extra listeners are still updated every frame ([:2680](../../runtime/src/hle/eight_view_mode.cpp:2680)) but never mixed, so screens 5–8 make no 3D sound |

**Better fix:** have one helper that maps a screen to its spectator index (screen `s` → `s - nativeScreens`), with a
separate "screens 4–7 slot" index (`s - 4`) for the 4-entry spectator tables, and use only those two. Or drop 3 local
players from 8-view: give them 4 screens like 2 players, or force a 4th spectated slot so `nativeScreens` is always 4
when `screens == 8`. Most of the file already assumes that.

### A3. A pad slot with no controller makes the race unable to end (verified)

[eight_view_mode.cpp:4226](../../runtime/src/hle/eight_view_mode.cpp:4226),
[:2234](../../runtime/src/hle/eight_view_mode.cpp:2234),
[boot_race.cpp:389](../../runtime/src/hle/boot_race.cpp:389)

`RaceinfoPlayer_ct` installs a pad holder for every slot below `PadSlotCount()`. It never checks that the slot has a
controller: F10 set to "None", a saved pad that isn't connected, or fewer than 4 spare pads with `MKW_EIGHT_VIEW_PADS=1`.
That kart then gets `err = NO_CONTROLLER` every frame and stays on the grid. `CanRaceEnd` waits for every spectated racer
to finish, so the race never ends. The game's own players 1–4 get a "controller disconnected" popup in this case;
players 5–8 get nothing.

**Better fix:**
- At build time, give a slot with no controller the AI holder (it is already known: `manager + 948 + racer*384`).
- Mid-race, while `PAD_HLE_ExtraStatus` returns no controller, either swap that racer to the AI holder (and back when
  the pad returns), or show the game's own disconnect popup for that racer.
- Separately, `EightViewSpectatorsFinished` should only wait for racers that someone is actually driving.

**Broken again since racers 5-8 are built as local players (found Dec 3, 2026).** A pad-less racer 5-8 still
gets the AI holder in `+0x48` and the kart's CPU flag (log: "racer N has no pad; it races as a CPU"), but it sits on
the grid: in a headless `--race-players=4 --race-cpu` run its progress stays at ~0.96 for the whole race while racers
1-4 and 9-12 drive. The same build with the old switch `MKW_EXP_LOCAL_AT_BUILD=0` (build `PgoExperiment`, from before
the switch was removed in f06b492) drives them (progress 1.11 at 5 s, 1.41 at 15 s). Cause: the AI only works out
input for a kart that `KartAIController::IsCPU` (PAL 0x8072624C) calls a CPU, and that reads the **race scenario's
player type**, not the kart flag. `MakeSpectatorsLocalAtBuild` sets that type to local for racers 5-8, so the AI holder
is never filled and the kart gets no input. The kart flag only changes `Kart::Link::IsCPU`. Before local-at-build the
type stayed CPU, which is why it worked on Nov 30. `boot_race.cpp`'s IsCPU hook doesn't help: `CpuDrivesLocal` returns
"not CPU" for them because `EightViewPadDriven` only checks that a pad holder was built, not that the pad is there.
After the finish the AI does drive them (as for players 1-4), but they never get there, and `CanRaceEnd` waits for them.

When it happens in real play: only when a player 5-8 slot has no controller **at race start** (F10 "None", a saved
pad unplugged between the menus and the race). Players who joined through the connect screen have pads, and a pad
that drops out mid-race pauses the race (not affected). With fewer than 8 players only slots up to `PadSlotCount()`
are made local, so the rest are plain CPUs and drive. Not tried in a menu race; the menu route takes the same code
path, and nothing there makes `IsCPU` answer CPU either.

**Fixed (Dec 3, 2026, not playtested with pads):** `boot_race.cpp`'s `KartAIController_IsCPU_8072624c` also answers
CPU for a racer that `EightViewAiDriven(racer)` reports (in `eight_view/race_input.part.h`: a pads 5-8 racer on its AI
holder because no pad has been there this race, not finished). `Kart::Link::IsCPU` is left to the kart flag. Checked
headless (build `NoPadCpuTest`, the test above): racers 5-8 drive from the start, with the same per-second progress
as the old CPU-built run, all 12 finish and the race goes on to stage 4 (finished). Not checked yet: a pad plugged in
after the start taking over (the hook then answers local again, as `onPad` turns true).

### A4. The status copy hook reverses "no controller" and "other error" (verified against note 08)

[eight_view_mode.cpp:4309](../../runtime/src/hle/eight_view_mode.cpp:4309), [pad.cpp:500](../../runtime/src/hle/input/pad.cpp:500)

Note 08 documents `0x805201B4` as returning "0 ok, 1 no controller, 2 other error". The hook maps
`PAD_ERR_NO_CONTROLLER` (−1) to **2** and every other error (`NOT_READY` −2, `TRANSFER` −3) to **1**. That looks the
wrong way round.

**Why it matters:** `GCNController::UpdateImpl` may handle "no controller" and "error" differently (keep the last
status, clear it, or report the pad as connected). That is directly relevant to how players 5–8 behave when a pad drops
out and comes back.

**Better fix:** map −1 → 1 and other errors → 2. To be sure, read what `0x805201B4` itself returns for the
`Input::Manager` status error byte at `+10`, and match it.

### A5. Screens 5–8's player ids overwrite `settings.cupId` (verified; open-ended)

[eight_view_mode.cpp:44](../../runtime/src/hle/eight_view_mode.cpp:44),
[:148-160](../../runtime/src/hle/eight_view_mode.cpp:148),
[:191-196](../../runtime/src/hle/eight_view_mode.cpp:191),
[:340-344](../../runtime/src/hle/eight_view_mode.cpp:340),
[:407-425](../../runtime/src/hle/eight_view_mode.cpp:407)

`hudPlayerIds` is a `u8[4]`. Entries 4–7 are written over `settings.cupId`, and the real value is swapped back around
the readers found so far: race finish, `Kart::Manager::__ct` and scene exit. Every other reader of `cupId` during the
race (results pages, GP and VS standings, anything keyed on the cup) sees four racer ids instead. This is the workaround
pattern the user flagged: each newly found reader gets another wrapper. Note 06's open "team-battle style score screen"
bug sits right next to this state. The fake value also has to be hidden from the kart and archive builders (the
`assigned` dance in `Kart_Manager_ct`).

**Better fix:** stop writing past the array. Keep screens 4–7's player ids in a runtime table, and hook the few readers
of `hudPlayerIds[screen]` (`RaceCameraMgr::__ct`, the `0x80531FC8` helper, `RaceCamera::Update`, the Lakitu and wipe
screen lookups) to read from it when `screen >= 4`. Since this is a static recompilation, the generated code can be
searched for `+0xB64`/`+0xB84` loads with a variable index to list every reader. Then `WithRealCupId` and the
`savedCupId` save/restore can go.

### A6. Making racers 5–8 local mid-race puts 4-entry arrays in reach (plausible; needs a sweep)

[eight_view_mode.cpp:4333-4362](../../runtime/src/hle/eight_view_mode.cpp:4333)

On the first input update, pads mode changes the scenario type to local and swaps the kart's CPU/local bits. Note 08
asked to "watch for 4-entry local arrays this exposes". The code is still missing two things:
- an inventory of who reads the scenario type or kart local bit each frame and then indexes by the racer's screen
  (`+0x5`, now 4–7) or local-player number;
- a restore: `Deactivate` ([:166-181](../../runtime/src/hle/eight_view_mode.cpp:166)) puts the screen field back to −1
  but leaves the type **local**. Until the next `InitRace`, anything that reads the race scenario after the race scene
  exits sees local players with no screen.

**Better fix:**
- In `Deactivate`, restore the type (and the kart bits, if the karts are still alive).
- Sweep the generated code for readers of `scenario + 8 + i*0xF0 + 0x10` and the kart flag `+0x14 & 2` inside loops that
  then index a fixed array, the same way A5's search would.
- Until that is done, keep `MKW_EIGHT_VIEW_PADS_LOCAL=0` as the safe default.

### A7. Several per-race lists are never reset, and one is capped at 16 (verified)

`Deactivate` (run at every `InitRace` and scene exit) resets `g_state`, the HUD list and the pads. It does not touch:

| State | Problem |
| --- | --- |
| `g_wipeControls` ([:2986](../../runtime/src/hle/eight_view_mode.cpp:2986), filled at [:3062](../../runtime/src/hle/eight_view_mode.cpp:3062)) | Never cleared and capped at 16. Each race scene builds new wipe controls, so after about 4 races new ones can't be added and the per-cell wipe stops working (unless the heap happens to reuse the same addresses). Stale entries can also match an unrelated control at a reused address in `MainLayout_Draw` ([:3287](../../runtime/src/hle/eight_view_mode.cpp:3287)), which then draws scaled into a cell |
| `g_spectatorClipValid`, `g_clipPool`, `g_spectatorClip`, `g_slot0Unculled`, `g_itemClip` ([:694-717](../../runtime/src/hle/eight_view_mode.cpp:694)) | Stay valid from the last race until the next `ClipInfoMgr::Update`. Any model hook that runs before then reads flags from the old pool |
| `g_powMgr8`/`g_powModels`, `g_gessoMgr8`/`g_gessoModels` ([:3554](../../runtime/src/hle/eight_view_mode.cpp:3554), [:3666](../../runtime/src/hle/eight_view_mode.cpp:3666)) | Point into the last race's freed heap until the next `CreateInstance`. `PowScreenAt` reads through them |
| `g_extraStartHeld` ([:4119](../../runtime/src/hle/eight_view_mode.cpp:4119)) | A Start held as one race ends swallows the first press of the next |
| `g_hiddenDriverModels` ([:509](../../runtime/src/hle/eight_view_mode.cpp:509)) | Only cleared in `Kart::Manager::__ct`. `RunCulledIfHiddenDriver` doesn't check `g_state.active` |

**Better fix:** a single `ResetRaceState()` called from `Deactivate` that clears every per-race global, with each new
global added to it as it is written. The global state is currently spread over about 40 file-scope variables; grouping
the per-race ones in one struct (like `g_state`) makes this hard to forget.

---

## B. Workarounds that hide a cause, or are fragile

### B1. Auto frame rate drops for the whole session on any stall

[split_screen_experiment.cpp:218-286](../../runtime/src/hle/split_screen_experiment.cpp:218),
[aurora_events.h:183-205](../../runtime/include/aurora_events.h:183)

The grace period around controller disconnects is no longer in the working tree. What's left still treats any
wall-clock gap between `RaceScene::OnCalc` calls as the machine being too slow: a controller being opened (793 ms seen),
a window drag, a shader compile, a log flush. Two bad 2-second windows in a row drop to 30 fps **for the rest of the
session**.

Note 08 already found the cause: `aurora_update` opens and closes SDL gamepads on the game thread.

**Better fix, in order:**
1. Take device open/close off the game thread: pump SDL on the main or a helper thread and hand the game thread the
   finished state, or defer `SDL_OpenGamepad` to a worker and attach the pad once it is open.
2. Make auto mode judge sustained cost, not the interval between steps. Use the game-thread busy time `perf_stats`
   already measures (median or p90 over the window), skip windows that contain a pump longer than one frame, and
   re-check at each race start instead of latching for the session.

The `> 16.0` ms log threshold in `aurora_events.h` is fine as a diagnostic.

### B2. Rumble for pads 5–8 is dropped, not fixed

[eight_view_mode.cpp:4406-4421](../../runtime/src/hle/eight_view_mode.cpp:4406)

Every rumble request for the extra holders is thrown away because the game "jumped to address 0". A likely cause the
notes don't mention: `InputManager_Update` puts the controller's channel back to 4–7
([:4378](../../runtime/src/hle/eight_view_mode.cpp:4378)) **before** it calls the holder's update
([:4392](../../runtime/src/hle/eight_view_mode.cpp:4392)). The holder and rumble code can then index 4-entry per-channel
tables with 4–7. The stick parameters had exactly this bug (note 08), and it was solved by reporting channel 0.

**Better fix:** check whether the rumble path reads the channel. If it does, run the holder update with channel 0 as
well, and drive SDL rumble for pads 5–8 directly from a hook on the request (the runtime knows which SDL pad belongs to
each extra player). Then rumble works on pads 5–8 instead of being muted.

### B3. Pads 5–8 have their own copy of the input mapping

[pad.cpp:228-287](../../runtime/src/hle/input/pad.cpp:228)

`BuildStatus` and `AxisToStick` re-create aurora's stick scaling, the dead zone, the 150/255 trigger threshold and the
default face-button layout. They skip `InputBindings::Apply`, `FillTriggersHeldByButtons` and the F10 bindings that
ports 1–4 go through. Any difference between the two paths shows up as "feels different on screens 5–8", which is what
the open trick report is. The comment at lines 228–230 ("dead zone rescaled so the stick still reaches full tilt")
contradicts the code below it ("no rescale").

**Better fix:** extend the binding pipeline to 8 ports, so ports 5–8 are fed by the same `PADButtonMapping` and
`InputBindings::Apply` code with port numbers 4–7, and build `PADStatus` in one place. F10 already has rows 5–8, so that
part of the work is done.

### B4. Values faked on every call where one correct state would do

The spectated racers are "local" in some places and "CPU" in others, each decided by a per-call swap:
- type set to local around `CtrlRaceNameBalloon::UpdateInfo` ([:2176](../../runtime/src/hle/eight_view_mode.cpp:2176)),
  the minimap ([:2267](../../runtime/src/hle/eight_view_mode.cpp:2267)) and `CtrlRaceResult::Fill`
  ([:3921](../../runtime/src/hle/eight_view_mode.cpp:3921));
- the kart's local bit set around every Lakitu manager call
  ([:2429](../../runtime/src/hle/eight_view_mode.cpp:2429));
- the sound actor's `+0xE0` around `SetNonLocalVolumeAndPriority`
  ([:4021](../../runtime/src/hle/eight_view_mode.cpp:4021));
- `IsPlayerComputer` answered as 1 ([:586](../../runtime/src/hle/eight_view_mode.cpp:586)).

In pads mode the type is also made **permanently** local ([:4341](../../runtime/src/hle/eight_view_mode.cpp:4341)), so
both mechanisms run at once and the per-call swaps write "local" over "local".

**Better fix:** one per-racer role table (human pad 1–4, human pad 5–8, spectated CPU), set once when the race is built.
The hooks consult the table instead of rediscovering the role through `IsSpectated` loops and temporary guest writes.
Where the guest state can safely be made permanent (A6), set it once and delete the per-call hooks.

### B5. The rule for who gets spectated is written twice and has drifted

`Activate` ([:251-260](../../runtime/src/hle/eight_view_mode.cpp:251)) and `WillBeSpectated`
([:531-560](../../runtime/src/hle/eight_view_mode.cpp:531)) both decide which racers the extra screens follow, and they
disagree:
- `Activate` skips racers that already have a screen and honours `MKW_EIGHT_VIEW_SPECTATE`;
- `WillBeSpectated` skips local types and returns `false` whenever `MKW_EIGHT_VIEW_SPECTATE` is set, so on the menu route
  with that variable the spectated racers silently get low-detail archives;
- `WillBeSpectated` also reads `MKW_EIGHT_VIEW_KART_DETAIL` a second time
  ([:532](../../runtime/src/hle/eight_view_mode.cpp:532)) instead of calling `SpectatorDetail()`.

**Better fix:** compute the spectated set once, as soon as the menu scenario is known (the first `InitRace` or the menu
pick), store it, and have both `Activate` and the archive hook read it.

### B6. Lakitu's shadow is found by heap address range, though its field is known

[eight_view_mode.cpp:1201-1218](../../runtime/src/hle/eight_view_mode.cpp:1201)

A spectator Lakitu's shadow is identified as "an owner-only shadow allocated between that Lakitu's lowest and highest
model addresses". This depends on heap layout and allocation order, and fails when a Lakitu has fewer than two models
(`lo == hi`). The constants block 1,100 lines further down already says "`+0x28` is its shadow"
([:2335-2336](../../runtime/src/hle/eight_view_mode.cpp:2335)).

**Better fix:** when the Lakitus are created ([:2487-2502](../../runtime/src/hle/eight_view_mode.cpp:2487)), record
`Player + 0x28` with its screen and match the shadow by pointer.

### B7. Distances and radii picked by feel to get around skipped updates

| Constant | Where | What it patches over |
| --- | --- | --- |
| `kNearSpectated = 2500` | [:804](../../runtime/src/hle/eight_view_mode.cpp:804) | Objects only screens 5–8 see are culled on all 4 game slots, so the game skips their *update*. The radius limits how many get un-culled |
| `kMaxShadowOffset = 1000` | [:1193](../../runtime/src/hle/eight_view_mode.cpp:1193) | Hides kart shadows the game stopped updating |
| `kGrow = 1.25` | [:3307](../../runtime/src/hle/eight_view_mode.cpp:3307) | Wipe mapped from quadrant to cell doesn't reach the edge (10% wasn't enough, so 25%) |

All three come from one gap: the game links "should update" to "is visible on slots 0–3", and the quadrant-to-cell
mapping assumes the layout exactly fills its quadrant.

**Better fixes:**
- Un-cull by **what** an object is rather than how far away: racers' karts, item objects (already done), and objects
  owned by or attached to a spectated racer (held and trailing items, via the item's owner field). The radius then only
  covers scenery, if anything.
- For shadows: find which shadow update is skipped (note 06 says one of a kart's two shadows), and either drive it for
  spectated karts or never draw that shadow on screens 5–8. Hiding shadows that look stale is a guess that can hide
  correct ones on large jumps or respawns.
- For the wipe: compute the mapping from the wipe layout's own bounding box (pane sizes after the animation) instead of
  the nominal quadrant, so no grow factor is needed.

### B8. Timers counted in frames that depend on the frame rate

- **Countdown borrow:** `kGoFrames = 90` HUD draws after race stage 2
  ([:1654-1659](../../runtime/src/hle/eight_view_mode.cpp:1654)). The HUD draws at 30 or 60 fps depending on the
  frame-rate mode, so "GO!" lasts 3 s or 1.5 s, and auto mode can switch rates mid-countdown. The counter is also a
  function-level static. **Better:** stop borrowing when the human count control's animation finishes or its message
  changes (that is the event that matters, since FINISH! is message 1205), or count with the race's own logic-frame
  counter in Raceinfo.
- **Pause from pads 5–8:** a request expires after 3 input updates
  ([:4382](../../runtime/src/hle/eight_view_mode.cpp:4382), [:4363](../../runtime/src/hle/eight_view_mode.cpp:4363)).
  **Better:** check directly whether the pause page is open, or whether `OnPause` accepted the request, and drop the
  request on edge detection only.

### B9. Hooks on very common game functions that depend on call order

- **`operator new`** ([:3418-3432](../../runtime/src/hle/eight_view_mode.cpp:3418)) changes the next allocation of
  exactly 68, 40 or 84 bytes while a flag is set. If `CreateInstance` ever allocates something else of that size first
  (a helper, a different game version), the wrong block grows and the manager overruns again. **Better:** hook the
  instruction that loads the size in each `CreateInstance` (or wrap the allocation call site), or after `CreateInstance`
  check that the returned instance is the block that grew.
- **HUD control naming:** `Page::AddControl` and `snprintf`
  ([:1809-1858](../../runtime/src/hle/eight_view_mode.cpp:1809)) name a control after the *next* formatted string, and
  rewrite any `%d` argument equal to the raised count. Nothing checks either assumption; a reordered build would mislabel
  controls silently. **Better:** read the variant name back from the loaded layout (the control's resource name) after
  the build, and assert the expected number of controls per slot.
- **Ticks riding on other updates:** `ShowSpectatorFinish` and four test switches run from `PowMgr::Update`
  ([:3753-3869](../../runtime/src/hle/eight_view_mode.cpp:3753)), and `LogTrickInputs` runs from `Input::Manager::Update`.
  Nothing states that `PowMgr::Update` runs every race frame, or in which stage. **Better:** one explicit per-frame race
  tick (`RaceScene::OnCalc` is already hooked in split_screen_experiment.cpp) that calls these in a stated order.
- **Lakitu holder:** a byte copy of the game's manager ([:2404-2409](../../runtime/src/hle/eight_view_mode.cpp:2404))
  driven by forwarding each method by hand. Any manager method not forwarded (one added later, or one already missed)
  quietly doesn't reach the spectator Lakitus. List the forwarded methods next to the vtable and note which ones were
  checked and left out.
- **Shadow sound manager:** `kSoundMgrPtr` is pointed at `block - 0x6E4`
  ([:2616-2619](../../runtime/src/hle/eight_view_mode.cpp:2616), [:2730](../../runtime/src/hle/eight_view_mode.cpp:2730)).
  This relies on `UpdatePlayerMatrix` reading only the listener array and `+0x8BC` through that pointer; any other field
  it reads comes from whatever lies 0x6E4 bytes before the block. **Better:** check this once against the generated
  code and record it in a comment with the address list, or allocate a full-size shadow (0x8C0 bytes) so stray reads
  stay inside our own memory.

### B10. Test switches mixed into the shipping hook paths

These run (cheaply) in every build, inside the hooks that real races use:

| File | Switch |
| --- | --- |
| eight_view_mode.cpp | `MKW_EXP_POW_FRAME`, `MKW_EXP_THUNDER_SCREEN`, `MKW_EXP_ITEM`, `MKW_EXP_GIVE` (writes item ids straight into the inventory; note 06 says triples froze the game), `MKW_EXP_PAD5_HOLD`, `MKW_EXP_WIPE_FRAME`/`_SCREEN`, `MKW_EXP_TRICK_LOG` (3 hooks), `MKW_EIGHT_VIEW_PADS_CPU`, `MKW_EIGHT_VIEW_HUDLOG` with hard-coded frames 700/1000/1300 and owners 1 and 5 ([:1751](../../runtime/src/hle/eight_view_mode.cpp:1751)) |
| pad.cpp | `MKW_EXP_PAD_HOLD_A`, `MKW_EXP_PAD1_SCRIPT`, `MKW_EXP_SWAP_PAD1_PAD5`, `MKW_EXP_PAD5_HOLD`, `MKW_EXTRA_PADS_FROM_PORT1` |
| split_screen_experiment.cpp | `MKW_EXP_SLOW_MS` (busy wait), `MKW_EXP_LOGIC_RATE` |

The trick hooks and `MKW_EXP_SWAP_PAD1_PAD5` were for the open trick investigation. `pad.cpp:473` still has an
unreachable `s_fromPort1 ||` branch (the function already returned for it).

**Better:** move the test and diagnostic switches into a `eight_view_test.cpp` (and a `pad_test.cpp`) built only with a
developer CMake option, and register the trick-log hooks only when the switch is set. Remove the trick and swap switches
once the trick report is closed.

---

## C. Cleanup and smaller risks

- **Three guest-pointer checks with different ranges:** `IsGuestPointer`
  ([:1874](../../runtime/src/hle/eight_view_mode.cpp:1874), MEM1 plus all of 0x90000000–0x9FFFFFFF), `IsRamPointer`
  ([:2344](../../runtime/src/hle/eight_view_mode.cpp:2344), MEM1 only, used for karts and Lakitus) and
  `boot_race.cpp IsRam` ([:70](../../runtime/src/hle/boot_race.cpp:70), MEM1 only; `AttachFirstGcnController` adds
  0x90–0x94). A kart or Lakitu object in MEM2 would be silently skipped by the Lakitu code. Put one check in `memory.h`
  with the real MEM1/MEM2 bounds.
- **Saving and restoring without RAII:** `WithScreenCountCapped`, `WithRealCupId`, `WithHudLocalsRaised`, the
  type-local swaps and the shadow and audio passes restore guest state after the call. `Memory` throws
  `AccessViolation` (pad.cpp catches it), so a fault inside the guest call leaves the screen count, cupId, local count
  or listener list changed. Only one place uses a scope guard (`RestoreMask`,
  [:1017](../../runtime/src/hle/eight_view_mode.cpp:1017)). Use a small `ScopedGuestWrite<T>` everywhere.
- **Scratch memory below the guest stack:** used in three places (shadows
  [:1225](../../runtime/src/hle/eight_view_mode.cpp:1225), `PAD::Clamp` [:4292](../../runtime/src/hle/eight_view_mode.cpp:4292),
  and the camera matrix), each with its own offsets. It works because `r1` is moved below the scratch area before each
  call. A single helper that takes stack space would keep the offsets in one place.
- **Guest writes without checks:** HUD placement (`pane != 0` only, [:1548](../../runtime/src/hle/eight_view_mode.cpp:1548)),
  name balloons ([:2148](../../runtime/src/hle/eight_view_mode.cpp:2148)), the spectated karts' clip read
  ([:796](../../runtime/src/hle/eight_view_mode.cpp:796)) and `RecolourResultRow` write through pointers taken from
  guest memory without `IsGuestPointer`. Elsewhere in the file it is checked. Use it everywhere.
- **`kClipMaxEntries = 512`** ([:65](../../runtime/src/hle/eight_view_mode.cpp:65)) is not read from the manager. Past
  512 ClipInfos, screens 4–7 quietly borrow screens 0–3's culling. Read the pool size from `ClipInfoMgr`, or log once
  when `used` hits the cap.
- **`ExtraPadIndex` runs per pad per input update** ([pad.cpp:369-408](../../runtime/src/hle/input/pad.cpp:369)). In
  automatic mode it calls `ResolveSavedPad` → `PadIdentity` → `SDL_GUIDToString` for every earlier index, under a mutex
  and with string allocations. Cache the mapping and recompute it on `AURORA_CONTROLLER_ADDED`/`REMOVED`. Also, the
  `#n` part of `PadIdentity` (the n-th pad with that GUID, in aurora's order) can swap between two identical pads after
  a reconnect; say so in the F10 text or note 08.
- **Stale comments:**
  - [:1971-1974](../../runtime/src/hle/eight_view_mode.cpp:1971) still describes purple/orange/cyan/magenta;
  - [:320](../../runtime/src/hle/eight_view_mode.cpp:320) is the `HandleRaceFinish` comment, but sits above
    `LogRaceEndSettings`;
  - the file header ([:1-6](../../runtime/src/hle/eight_view_mode.cpp:1)) doesn't mention pads 5–8 or the menu buttons;
  - [pad.cpp:228-230](../../runtime/src/hle/input/pad.cpp:228), see B3.
- **Missing include:** `std::chrono` is used at [:4052](../../runtime/src/hle/eight_view_mode.cpp:4052) without
  `#include <chrono>`. It compiles only through another header.
- **Magic offsets repeated:** `racedata + 0xB84` (the same field as `kHudPlayerIds`) appears in three test switches and
  in boot_race.cpp. The AI holder address `manager + 948 + racer*384` is in one place now; keep it as a named helper if
  B3 or A3 adds a second use.
- **Item warning manager lifetime (to check):** its comment says `CreateInstance` "returns the instance, made on first
  call" ([:3435](../../runtime/src/hle/eight_view_mode.cpp:3435)). If the instance can outlive a race (built in a
  4-screen race, reused in an 8-view race), `Init` would set up 8 warnings in the 68-byte block again. The `__dt` hook
  suggests it is rebuilt per race; confirm this and add a size check in `Init`.
- **Item window colours and HUD margins set by eye** (`kRank*`, `kLap*`, `kItem*`, `kElementScale`, `kBalloonScale`,
  divider width 0.7, inner pan 0.4). Note 06 already lists these as to do; they are cosmetic, not risks.

---

## Suggested order

1. **A1, A2:** either support 3 local players properly or force `nativeScreens == 4` whenever there are 8 screens.
   Forcing it removes a whole class of index bugs.
2. **A3, A4:** pad slots with no controller, and the error-code mapping. Both are small and affect every pads-mode race.
3. **A7:** add `ResetRaceState()`. Small, and it stops the wipe fix from failing after a few races.
4. **B1:** move controller open/close off the game thread, then simplify auto mode.
5. **A5, A6:** search the generated code for `hudPlayerIds`/`cupId` and scenario-type readers, and replace the cupId
   overlap. Larger, but it explains the open results-screen bug and makes B4 possible.
6. **B2, B3:** rumble on channel 0, and one input pipeline for 8 ports.
7. Then the B5–B10 cleanup and C items as the code is next touched.
