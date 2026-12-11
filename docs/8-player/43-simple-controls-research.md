# 43 — "Simple" controls: research (Dec 6, 2026)

Research for the **Simple** scheme decided in [42-controller-layout-proposals.md](42-controller-layout-proposals.md)
§0. Goal (user): a player who knows **Mario Kart 8 Deluxe** picks Simple and it behaves the way their hands
expect, so they don't feel like the losers at the couch. **Built Dec 6, 2026** (section 8); the drift page's
buttons say **Modern** (this scheme) and **Classic** (the base game's layout), the user's names.

## 1. MK8 Deluxe habits and how Simple meets each one

| MK8DX habit (Pro Controller) | What MKW does by itself | Simple does |
|---|---|---|
| A gas, B brake/reverse | A gas; B is brake **and** drift (same flag): B while on the gas hops | B clears gas while held, so it always brakes (expression) |
| R **or** ZR: hop, hold + steer = drift, release = mini-turbo | Same (GC R), manual drift. Charge +2/frame, +3/frame while steering into the drift | RT **and** RB send GC R. Same feel; no change |
| Trick = press the drift button **at the ramp lip** (any direction on the stick, cosmetic) | Trick is a separate input (D-pad); a hop button press at the lip just hops | On a trick ramp, an RT/RB press is sent as the trick, not a hop (§3) |
| Hold drift through a jump, land into a drift | Drift press in the air is buffered and starts on landing (`SlipdriftBuffered`) | Same, plus: a press used as a trick still drifts on landing if held (§3) |
| L **or** ZL: item, hold to drag, stick down throws back | Same (GC L, stick aims) | LT **and** LB send GC L |
| X: look behind | X or Z | X |
| Rocket start: hold A from "2" | Similar timing; too early = burnout | Nothing to do |
| No wheelies | Bikes wheelie on D-pad up for +15 % soft speed limit | Auto-wheelie (§4); D-pad up still works |
| Optional auto-accelerate | None | Optional auto-gas (§5) |
| Jump boost off **any** edge or bump | Only trickable surfaces and jump pads | Not faked: off a plain edge RT hops, as in MK8 when there's no trick |

What a Simple player still won't get: tricks off plain bumps (the game has no trick there), MK8's third
mini-turbo tier, smart steering. Advanced MKW play (low tricks, firehops, manual wheelie timing) belongs to
Manual.

## 2. Game facts this relies on

From the repo's own trick logger (removed, last in commit `7827c6e`, `eight_view_mode.cpp` "MKW_EXP_TRICK_LOG")
and from Kinoko, an open reimplementation of MKW kart physics ([vabold/Kinoko](https://github.com/vabold/Kinoko):
`KartState`, `KartJump`, `KartMove`, `RaceInputState`). Kinoko's status flags are bit indices into five words at
KartStatus `+0x4..+0x17`. **Checked in game on Dec 6, 2026** (§7): the column "In game" says what the runs showed.

### KartStatus (`KartPointers +4`)

| Offset / bit | Name (Kinoko) | In game (§7) | Use in Simple |
|---|---|---|---|
| `+0x4` `0x1` | Accelerate | yes | gas held |
| `+0x4` `0x2` | Brake | seen, not checked further | — |
| `+0x4` `0x4` | DriftInput | yes: on with the press, also in the air (buffered) | — |
| `+0x4` `0x8` | DriftManual (drifting) | yes: follows Hop 374 of 388 times | no auto-wheelie while drifting |
| `+0x4` `0x40000` | TouchingGround | **yes: set exactly when airtime = 0** (15,000 samples) | ramp/ground tests |
| `+0x4` `0x80000` | Hop | yes, only on the ground | no auto-wheelie in a hop |
| `+0x4` `0x200` / `0x800000` | GroundStart / AirStart (this frame) | **yes**: GroundStart at every landing, AirStart at airtime 1 | landing → release a held drift; takeoff → re-send a pending trick |
| `+0x4` `0x100000` | Boost | seen | — |
| `+0x4` `0x20000000` | **Wheelie** | **yes**: on the same step as a D-pad up press on a bike, with `+0xC 0x10` (WheelieRot); CPUs never wheelie | auto-wheelie state |
| `+0x8` `0x100000` | (not Wheelie) | turns on in kart races too: **notes 08/09's wheelie guess was wrong** | — |
| `+0x4` `0x40000000` | JumpPad | never seen on Moo Moo Meadows (no jump pads there) | trick allowed |
| `+0x8` `0x1` | InAction (hit, spinning) | yes | do nothing |
| `+0x8` `0x20` / `0x40` | TrickStart / InATrick | TrickStart never visible (set and cleared within one step); **InATrick on at airtime 3**, every time | trick happened: stop re-sending |
| `+0x8` `0x400` | OverZipper | not seen | do nothing |
| `+0x8` `0x40000000` | **Trickable** | **yes**: set on the ground before trick jumps; all 48 tricks came off a Trickable takeoff | RT = trick |
| `+0x14` `0x1` / `0x2` | CPU / local (already typed) | — | only act for local players |
| `+0x14` `0x20` | AutoDrift | not logged | must be clear: Simple runs on Manual |
| `+0x1C` u32 | airtime (frames; 0 on the ground) | **yes** | air tests |
| `+0x74` s32 | ramp type (Kinoko boostRampType): `-1`, `1` on Moo Moo's trick ramps | seen | trick allowed when `>= 0` |
| holder `+58` u8 | trick press 1 up / 2 down / 3 left / 4 right | **yes**: scripted UP = 1, DOWN = 2; CPUs press at airtime 1 | — |

### Trick (`Kart::Trick`, first word = KartPointers*)

- `+20` current trick (non-zero while tricking), `+24` buffered direction, `+26` s16 leniency timer.
- Input: the GC controller turns a **newly pressed** D-pad direction into trick 1 up / 2 down / 3 left / 4 right
  for one update (holder `+58`). The game buffers it: timer = 14, counting down only on frames a trick isn't
  allowed. Allowed at airtime 3-10 when the takeoff was Trickable or a jump pad, and speed ratio > 0.5.
  So **a press up to ~13 frames before takeoff already counts** (that's MKW's own lip window).
- Bikes: up/down tricks are the same basic stunt; left/right are side stunts. Karts: up/down flips,
  left/right spins. All cosmetic; boost on landing depends only on the ramp.
- `Kart::Trick::TryStart` USA `0x8056F518` (hooked at `0x80575D7C` in this build), `Kart::Trick::Start`
  USA `0x8056F684`, `TrickBike::Start` USA `0x8056FEF4`; `UpdateNext` can't be hooked (indirect dispatch).

### Hop and wheelie (Kinoko)

- Hop: rising edge of the drift flag (GC B or R) while accelerating, on the ground, speed ≥ 0.55 × base.
  A hop **cancels a wheelie**. Drift direction comes from stick X during the hop.
- Wheelie (bikes only): trick **Up on the ground**; needs speed ratio ≥ 0.3, not drifting/hopping, cooldown 0.
  Ends on trick Down (then 20-frame cooldown), a hop, a trick start, or after up to 180 frames.
  Effect: soft speed limit +15 %.
- Stick: 15 steps (raw 0-14, centre 7).

### Drift page

`SectionParams +356 + p*4` (typed: `mkw::SectionParams::Drift`): 2 = first button (Automatic), 1 = Manual.
Players 5-8's copy lives in `menu_drift_select.part.h`. The single-player drift page needs the same treatment.

## 3. Simple: the hop button near ramps (per racer, per input update)

Input side: ports 1-4 in `pad.cpp` after the bindings, pads 5-8 in `BuildStatus`. Game state is from the last
physics frame (one frame behind input), which the game's 14-frame buffer absorbs.

1. **Not a local Simple racer, InAction, OverZipper, or race not running** → pass input through.
2. **New RT/RB press while Trickable on the ground, or in the air at airtime ≤ 10 after a Trickable/jump-pad
   takeoff:** don't send GC R for this press. Send a one-update D-pad press in the left stick's direction
   (dominant axis past 50 %; centred = up for karts, **down for bikes**, so it can't start a wheelie on the ramp).
   Mark "trick pending".
3. **Trick pending at AirStart** (long ramp, press older than the buffer) and no TrickStart/InATrick yet →
   send the D-pad press again (it needs a release update in between: the game reads new presses).
4. **TrickStart or InATrick seen, or landed** → clear pending.
5. **Landing (GroundStart) with RT/RB still held from that press** → start sending GC R from this update: a
   fresh rising edge, so the game hops into a drift, like MK8's land-into-drift.
6. Everywhere else RT/RB = GC R unchanged (hop/drift; drift in the air buffers to landing by itself).

## 4. Auto-wheelie (bikes)

Send a one-update D-pad up when all hold for ~0.5 s (to tune): bike (kart id ≥ 18 [verify]), TouchingGround,
Accelerate, not Wheelie/Hop/DriftManual/InAction, not Trickable floor, |stick X| < 0.35. The game itself
refuses it if too slow or in cooldown. Leave ending to the game (hop, trick, 180 frames); additionally send
D-pad down when |stick X| > 0.85 for ~15 frames, as the game's automatic-drift mode does for its own wheelies.
D-pad up stays a manual wheelie.

## 5. Brake and auto-gas

- B held → GC A cleared, GC B set: a real brake, never a hop.
- Auto-gas (per player, optional): GC A on from the first A press of a race (a press at "2" still gives the
  rocket start); A again toggles; B pauses it; reset at race start and never active outside a race (a held A
  would confirm menus).

## 6. Typed structures to add (do it with the implementation)

Per the user: whatever Simple reads goes into [guest_types.h](../../runtime/src/hle/mkw/guest_types.h) as typed
fields, not raw offsets ([27-typed-structs.md](27-typed-structs.md)), each with its source:

- `KartStatus`: `Flags0()` `+0x4`, `Flags1()` `+0x8`, the existing `Flags()` `+0x14`, `Airtime()` `+0x1C`,
  `JumpPadType()` `+0x74`, and named bit constants from the table in §2 (comment: Kinoko name, [verify]).
- `KartPointers`: `+64` sub-object → `+100` collision data (floor flags `+24/+28`, trickable `0x200`), from the logger.
- New `KartTrick` view: `Pointers()` `+0`, `Current()` `+20`, `NextDirection()` `+24`, `LeniencyTimer()` `+26`.
- `RealControllerHolder`: `TrickPress()` `+58` (u8 1-4).
- Then delete the raw copies wherever these offsets appear today.

## 7. Checked in game (Dec 6, 2026)

Probe (removed on Dec 11, 2026 after the Simple controls shipped; it is in git history): `runtime/src/hle/kart_flags_probe.cpp` (`MKW_EXP_KART_FLAGS=1`, read only, called once per race step from
`RaceScene::OnCalc` in `split_screen_experiment.cpp`, no hook of its own). It logs each change of KartStatus
`+0x4..+0x10` for racers 1-12, a line per jump and each trick press. Test folder `Programs\WiiCompiled\KartFlagsTest`
(MergePlay copy), Moo Moo Meadows (`--race=0x01`), headless:

| Run | Racers | Result |
|---|---|---|
| karts, all CPU (`--race-players=1 --race-cpu`) | 12, karts 00-02 | 418 jumps, 25 tricks (all Trickable), 199 hops |
| bikes, all CPU (+ `MKW_EXP_BOOT_BIKES=1`) | 12, bikes 12-14 | 486 jumps, 23 tricks, 189 hops, **no wheelies** (CPUs don't) |
| bike, racer 1 scripted (`--race-human`, `MKW_TEST_PADS` A held, UP every 5 s, DOWN every 15 s) | 1 + 11 CPUs | UP on the ground → Wheelie on the same step, twice (once during the countdown, which failed after 14 steps as Kinoko's 15-frame failed wheelie). Later presses didn't wheelie: the unsteered bike was against a wall |

Not checked yet (do it while building Simple, with a steered scripted drive or a real pad):
- A press **before** takeoff on a trick ramp (5 / 10 / 13 / 16 steps early): which still trick.
- A bike pressing down on a ramp: trick, no wheelie.
- JumpPad / ramp type on a course with jump pads (Mushroom Gorge, `--race=0x02`).
- Bike kart ids: `0x12-0x14` are the standard bikes (boot_race.cpp); the full range still needs a check.

Note: `--race-players=N` alone makes racer 1 CPU driven; `--race-human` gives it the (test) controller.
## 8. Built (Dec 6, 2026, branch `w/simple-controls`)

- Input: [simple_controls.cpp](../../runtime/src/hle/input/simple_controls.cpp), called from the PAD read
  (`pad.cpp`) on all 8 statuses, so players 5-8 (their slots) go through the same code as ports 1-4. Only during
  the countdown and the race; menus, flyover and results keep the normal layout. Manual (Classic) players'
  input is not touched.
- The pick: `RaceinfoPlayer_ct` ([race_input.part.h](../../runtime/src/hle/eight_view/race_input.part.h)). A
  racer's holder that says Automatic (players 1-4: or `SectionParams` drift 2, which keeps the pick between
  races) is set to Manual through `RealControllerHolder::SetDriftType`, and its port is marked Simple. The kart
  reads its drift type after this: every test run logs "game drift manual" (KartStatus `+0x14 0x20` clear).
- Labels: the drift page's buttons say "Modern" / "Classic" for players 1-8 (`menu_drift_select.part.h`).
  The single-player drift page (1-player GP / TT) is not relabelled yet; its pick should still work (same holder path, unchecked).
- Layout on Simple: GC R and GC Z (RB on aurora's default layouts) are the hop button; B clears A; LB (read
  from the pad, unbound by default) is the item; X stays rear view.
- Typed in `guest_types.h`: `KartStatus::Flags0/Flags1/Airtime/RampType` and the bit names of section 2,
  `KartTrick`, `ControllerHolder::TrickPress()` (holder `+58` is `CurrentInput().Trick()`: the RaceInputState
  trick byte), `RealControllerHolder::DriftType()`. `kart_flags_probe.cpp` and `eight_view_picks.cpp` still
  use raw offsets (not this task's files).

Checked headless with [Test-SimpleControls.ps1](../../Launcher/Test-SimpleControls.ps1) (player 1 scripted,
`MKW_TEST_SIMPLE=1`):

| Case | Course | Result |
|---|---|---|
| TRICK | Grumble Volcano (`0x03`), driving straight from the start, RT every 12 reads | RT **on the ramp, before takeoff** → trick sent on the ramp, game's InATrick at airtime 3, 66-frame trickable jump |
| (scan) | GCN Waluigi Stadium (`0x12`) | RT in the air at airtime 1 → trick at airtime 3 (80-frame jump) |
| WHEELIE | Luigi Circuit (`0x08`), bike, gas held | automatic wheelie sent after 30 reads straight, Wheelie on; again after each ends |
| DRIFT | Luigi Circuit, RT with the stick left | hop into drift (DriftManual), no trick |

Section 7's open points: a press **before takeoff** works (above; the exact earliest step not measured). Still
not checked: jump pads (`kJumpPad` / Mushroom Gorge), the bike-down-on-ramp case, LB on a real pad, the hard-steer
wheelie end. To tune in playtest: wheelie after 18 reads straight (|stick x| < 0.45; round 2), retry 60 reads.

### Round 2 (Dec 6, 2026, after the first playtest)

- **Why tricks "didn't work" in the playtest:** Simple was off for the whole race. A 1-player race from the menus
  restarts its scene after the course intro and sets its racers up again. The first setup had already put the
  holder to Manual, and the 1-player drift page leaves no pick in `SectionParams`, so the second setup saw
  Manual. The log showed it: one "drives racer 1 with Simple" line, then no "races with Simple controls" line.
  Fix: a hook on `RealControllerHolder::SetDriftType` (PAL `0x80520F2C`) keeps the game's own pick per real
  holder. Our own calls go through `MKW_GUEST_FUNC` (the base translation) and skip the hook, and so do players
  5-8's round. The headless test missed it because a `--race` boot has no restart: it now sets every racer up
  twice (`MKW_TEST_SIMPLE_RESETUP`).
- **The test drives the real-pad route:** port 1 through `PAD__Read_HLE` with no virtual test pads, A from
  `MKW_EXP_PAD_HOLD_A`, RT as trigger travel with aurora's click bit (`MKW_TEST_TRIGGER`), all before
  `trigger_feel`. Note: a real controller plugged into the test PC sits on port 1 then, and `trigger_feel`
  scales its travel under the click (150). An analog R without the click bit is never a press on a real pad,
  as on a GameCube pad.
- `MKW_SIMPLE_LOG=1` logs each action (trick sent / seen, hop sent, land into drift, drifting, wheelie);
  `=2` adds kart state every 30 reads. The setup lines are always logged.
- Wheelie: after 18 reads (~0.3 s) with |stick x| < 0.45.
- A "Modern" tag on the race HUD: not done. It needs a new text pane per player screen on the race HUD
  (`hud.part.h`, not this task's file). That's a few hours of layout work for 8 screens, so not cheap.

### Round 3 (Dec 6, 2026, after the second playtest)

- **Boost ramps didn't trick:** a boost ramp (dash ramp) sets **RampBoost** (`+4 0x80000000`) and a ramp type
  `>= 0`, but never Trickable (`+8 0x40000000`). Simple only looked at Trickable and the jump pad bit, so RT on a
  boost ramp went out as a hop. Seen with `MKW_EXP_KART_FLAGS` in an all-CPU race on Wario's Gold Mine
  (`0x07`): RampBoost from the ramp until the middle of the jump, CPU trick press at airtime 1, InATrick at 3.
  RT now counts RampBoost like Trickable, with the same timing as the D-pad trick (on the ramp, buffered, or in
  the air up to airtime 10, re-sent at takeoff).
  Test case BOOSTRAMP: Bowser's Castle (`0x0C`), straight from the start, reaches a boost ramp (ramp type 1);
  RT in the air at airtime 3 → trick at 4. Jump pads (Mushroom Gorge's mushrooms, all-CPU race) set JumpPad
  `+4 0x40000000` **and** Trickable, so they were already covered; no straight-drive route reaches one, so no
  test case. The speed ratio reads 1.00 at top speed (0.02-0.10 against a wall), as expected.
- **Wheelie, reworked** ("too sudden, not intelligent enough"): two parts.
  - The player's own: **flick the stick up** to wheelie, flick it down to end it (the D-pad up / down the game
    reads, one per flick: the stick must come back under 40 % first). Holding the stick up while turning
    doesn't count (|x| < 50 %). A flicked wheelie ends on a flick down, the game's own end, or steering hard
    (|x| > 85 % for 15 steps).
  - The automatic one, careful: only after ~1 s (60 steps) of a really straight line (|x| < 20 %) on the gas,
    on the ground, near top speed (speed ratio >= 0.9, `Kart::Move` `+176`, reached as kart pointers `+40`),
    not drifting, hopping, hit or on a ramp; any of those starts the count again, so never just after a landing
    or a hit. It ends as soon as the stick turns past 35 % for 4 steps, and no automatic wheelie for 2 s after
    any wheelie ends.
  - Why both: the flick is the natural one (MK8 has no wheelie button, and pushing "up" to lean back reads
    right), and it puts the player in charge. The careful automatic one keeps the speed a bike gets from
    wheelies on long straights for a player who never flicks, and it now stays out of the way in turns.

### Round 4 (Dec 6, 2026, after the third playtest: "shit works")

The user: a timer alone is the wrong basis; good play is nearly always either a wheelie or a mini-turbo. The
automatic wheelie now runs on driving conditions (the stick flick stays as the manual override):
- **Out of a mini-turbo:** a mini-turbo shows as Boost (`+4 0x100000`, with `+8 0x100000`) on the very step the
  drift (DriftManual) ends: seen 19 times on Wario's Gold Mine and 16 on DK Summit in all-CPU races (most other
  drift ends had no mini-turbo). Within 40 steps of a drift's end, with Boost on and the stick back under 35 %, the wheelie is sent at
  once: no straight-line wait, no speed gate, no cooldown. Test MINITURBO: boost on at step 305, wheelie on at 306.
- **Again after the game's time limit:** the game ends a wheelie after 180 steps. When one ends after 178+ steps
  and the bike is still on the gas, on the ground, near straight and at least half speed, it's sent again at once
  (re-sent every 4 steps for 30 steps if refused), with no cooldown. The game takes it on the next step (test
  AGAIN). The 2 s cooldown is kept for wheelies ended any other way (turning, a hit, a hop, a flick down).
  A wheelie ended by a wall at step 174 at speed 0.01 is not a time-limit end (seen in a test run).
- **Speed gate per engine class** (straight-line wheelie only): 50cc and battle 0.80, 100cc 0.85, 150cc and
  mirror 0.90, from the race scenario's EngineClass / GameMode / ModeFlags (mirror bit `0x1`, unverified). The
  speed ratio (`Kart::Move` `+176`) is relative to the class's own top speed (1.00 at top speed in 150cc), so
  one number already scales with the class; the per-class numbers are tuning, not game constants: slower
  classes reach top speed in less time and have longer gaps between turns, so the wheelie can start a bit
  earlier there. The game's own floor for any wheelie is 0.3 in every class. Only 150cc can be tested headless
  (a `--race` boot is always 150cc; battle 50cc). The setup line logs the class and gate.

## 9. Simple, as one system (round 5 design pass, Dec 7, 2026)

Round 4's playtest: "feeling whack; the different systems are not flowing into each other". Tricks missed on
the blue side ramps, trick timing felt stricter than the base game, and the automatic wheelie out of a drift got
in the way of lining up the next turn. Rounds 1-4 added one helper per complaint; this section sets one rule set.

### How Nintendo handled assists

- **MKWii Automatic drift:** the assist takes a skill away (no mini-turbo) in exchange for ease. It never acts
  on its own: you still press to drift.
- **Wii Wheel:** one gesture, a shake, does a trick in the air or on a ramp and a wheelie on the ground. It goes
  through the same 14-frame buffer as the button, so it is never stricter than the button.
- **MK8 Deluxe Smart Steering / auto-accelerate:** they keep you on the track and hold the gas, nothing more.
  They never start a move you didn't ask for, they're per player, and you can see they're on (the antenna).
- **Principle:** one input, one predictable result. Context may pick *which* result (shake: trick or wheelie;
  R: hop or trick), but the player always starts it.

Rounds 3-4 broke that principle twice. The automatic wheelies start a move with no input, which is the opposite
of Smart Steering. And RT near a ramp is stricter than the D-pad, which the Wheel never was.

### The two trick bugs (evidence)

**Timing.** The base game (Kinoko `KartJump::calcInput`, doc 43 section 2): a D-pad press arms a 14-frame
buffer. The buffer counts down on every frame a trick isn't allowed, and the trick starts on the first allowed
frame: airtime 3-10 after a Trickable / boost ramp / jump pad takeoff, not InAction. So a press counts from about
11 steps **before takeoff, on any surface, even the plain road before the ramp**, up to airtime 10: about 21
steps. Simple decides at the moment of the press, from the kart state one step behind. It's a trick only on
Trickable ground (from the ramp's second step) or at airtime 10 or less after a trickable takeoff; anything
earlier goes out as a **hop**. For a ramp the kart is on for 3 steps, that's about 12 steps against the game's
21, and the missing part is exactly the "press at the lip" moment players aim for. On long ramps (Grumble
Volcano, 20+ steps) Simple's window is wider than the game's. Probe (Grumble Volcano, RT every 12 reads,
`MKW_EXP_KART_FLAGS`): an RT press 3 steps before the ramp surface became a hop (step 258). The hop landed on
the ramp (Trickable on at step 261), the kart took off at 266, and only the *next* press (airtime 4) tricked.
The game's own D-pad pressed at step 258 would have tricked at airtime 3 (step 268, inside its 14 frames).

**Side ramps.** All-CPU races with the flag probe on 8 courses (Mario Circuit, Moo Moo Meadows, Mushroom
Gorge, DK Summit, Wario's Gold Mine, Daisy Circuit, Maple Treeway, Rainbow Road): about 5,950 takeoffs, 664 off
a trick surface (none on Mario Circuit or Daisy Circuit in these runs). **Every CPU
trick came off a takeoff Simple already recognises:** Trickable, RampBoost or JumpPad. There's no half-pipe,
zipper or edge flag on these ramps (one Rainbow Road "trick without a surface" was a bounce mid-trick). What
differs is how long the kart is on the ramp: many trickable takeoffs had only **1-3 or 4-8 ground steps** on
the Trickable surface (Maple Treeway 16 of 69 at 1-3 steps; Mushroom Gorge's mushrooms 115 of 243). Side
ramps are short, and you usually reach them steering or drifting, so the press lands on the road just before
the ramp: Simple hops. The hop then carries the kart over most of a short ramp, so there's no trickable takeoff
at all. The D-pad would have tricked. Same cause as the timing bug: Simple guesses at press time instead of
letting the game's buffer decide. Not proven on a side ramp itself (no straight-from-the-start route reaches
one), but the CPU data rules out a missing flag.

**Fix (both):** every RT press that hops also sends the trick press (D-pad pulse, direction from the stick, never
up for a bike on the ground). The game's own 14-frame buffer then decides, exactly as for the D-pad, so it can
never be stricter than the base game. On a trick surface or in the trick window RT stays trick-only (no hop), as
now. Vague Rant's MK8-style hack does the same (hop + trick down on one button) and is played that way.

### What each input is for

| Input | Result | Serves |
|---|---|---|
| RT / RB press | hop; held = drift. Near a ramp: trick (game's buffer). Held through a trick: drift on landing | everyone |
| RT / RB release | ends the drift: the mini-turbo fires | everyone; MT play |
| Stick up (push) | wheelie (bikes), as the Wii Wheel's shake on the ground | MT/wheelie play; anyone curious |
| Stick down (push) | ends the wheelie | MT/wheelie play |
| B | brake (never a hop) | everyone |
| LB / LT | item | everyone |

Handovers, all the game's own: a hop (RT) ends a wheelie and starts the next drift, so "wheelie down the
straight, RT into the turn" is one motion. A trick ends a wheelie. Landing with RT held drifts. MT then stick up
is the expert loop from the playtest (always wheelie or MT), with no wait for any timer.

### Variants

- **A: Plain.** The trick fix above. Wheelie only from the stick (push up / down). No automatic wheelie of any
  kind. Casual players never get a move they didn't ask for; the expert loop costs one push up after each MT
  (same thumb, no button change). Risk: casual bike players never wheelie and lose the straight-line speed.
- **B: Plain + lean (recommended).** A, and the wheelie **stays on while the stick is held up**: when the game's
  3 s limit ends it and the stick is still up (and straight, on the gas), it's sent again at once. A quick flick
  is a normal wheelie; holding up keeps it going ("it should continue"); letting go lets the game end it;
  pushing down or pressing RT ends it now. Still no automatic start. One input, one result: up = lean back, for
  as long as you hold it. Risk: holding up while steering slightly reduces the steering (the stick is a circle);
  a wheelie can't turn hard anyway.
- **C: Plain + cruise.** A, and a gentle automatic wheelie only on long straights (~1.5 s really straight near
  top speed, never within ~1 s after a drift ends, ends as soon as the stick turns). For casual bike players
  who'd never push up. Risk: it is still a move nobody asked for, the thing this playtest disliked; per player,
  it would need a menu option to be fair.

**Recommendation: B.** It's the Wii Wheel's idea (the gesture is the wheelie) on a modern stick, it keeps the
expert loop as fast as the D-pad (MT, push up), it makes the wheelie continue as asked, and it adds nothing
that moves on its own. If casual bike players turn out to never wheelie, C's cruise can come later as a
per-player option on the drift page.

### Built: variant B (round 6, Dec 7, 2026; the user's pick)

- **Hop + trick press.** Every RT press that goes out as a hop also sends the trick D-pad press (direction from
  the stick; a bike on the ground never gets up). Sent on the hop's read, or the next free read if a D-pad pulse
  was just sent. On a trick surface or in the trick window RT is still the trick alone. Log: "hop sent (...;
  trick press X with it)", and "trick seen (..., hop press)" when the game starts a trick within 30 steps.
- **Wheelie = the stick up.** A flick up (past 0.75, after coming back under 0.4) sends it at once. While the
  stick stays held up (y ≥ 0.75, |x| < 0.5) and the bike is free (on the ground, on the gas, no hop, drift,
  trick surface or action) at speed ratio ≥ 0.3 (the game's floor), a wheelie that ended is sent again, at most
  every 10 steps: the game's 3 s limit, a bump, a hop. A flick down or 15 steps of steering past 0.85 ends it.
- **Gone:** the straight-line, mini-turbo and "again" automatic starts, and the per-class speed gate (the setup
  log line no longer names the class).
- Tests: HOPTRICK (one press on the road before the Grumble Volcano jump: hop, then the game's trick), HOLD,
  FLICK, NOAUTO (straight, stick centred: no wheelie), NOMT (out of a mini-turbo: no wheelie) replace WHEELIE,
  MINITURBO and AGAIN. DRIFT also refuses a trick seen (the trick press on flat ground does nothing).

### Ideas from other MK8-style layouts (user, Dec 6, 2026; not built)

The user pointed at Vague Rant's 2024 "Mario Kart 8-style" Classic Controller hack (gbatemp): RT = hop / drift /
trick, LT = item, **RB = start wheelie, LB = cancel wheelie**, Y = rear view. It combines drift with a trick
**down** (not up), so a landing can't start a wheelie; Simple already sends down for a bike with the stick
centred, for the same reason. Where Simple differs: RB is a second hop button and LB a second item button, and
wheelies come from a stick flick (or the careful automatic one). Options for a later round, each a decision:
- a "wheelie on the bumpers" variant (RB start, LB cancel) for players who want a button, not a flick;
- three presets on the drift page or the controller screen (Classic = original, Modern = Simple, Custom =
  per-action bindings), with menu inputs kept apart from race inputs and the on-screen button prompts to match.
  Custom needs a bindings screen and saved per-player settings, so it's a project of its own.

## 10. Tricks on the left stick (round 7, Dec 7, 2026)

The user on variant B: "Feels better". Next, in their words: "moving everything to the left stick, so tricks
too ... obviously left stick still needs to be able to do air control after you choose trick direction".

### Rules (settled)

- **A flick is the only trick input on the stick.** The stick goes from near the centre (under 30 %, the larger
  axis) to past 70 % within **4 steps**. Its direction is the larger axis at that moment: up = flip, left / right
  = spin, down. A slow push (more than 4 steps from 30 % to 70 %) is steering, never a flick. One flick per
  return to the centre.
- **Where it counts.** On a trick surface (Trickable, a boost ramp or a jump pad) or in the trick window in the
  air (airtime up to 10 after a trickable takeoff), the flick's D-pad press is sent **at once**. On the road it
  is sent only if the stick **comes straight back** (under 40 % within 12 steps of the flick); a stick still out
  after 12 steps was a steer, and nothing is sent. So a held steer, even a fast one into a ramp, never tricks;
  a quick out-and-back flick just before the lip does, through the game's buffer.
- **The game decides.** Only the D-pad press is added, as in round 6. The game's own 14-frame trick buffer
  starts the trick or doesn't. The stick itself always goes to the game unchanged, so it steers on the ramp and
  in the air during and after the trick (air control). The flick also steers for its few frames, as any stick
  move does.
- **Stick up: wheelie or trick.** The game's trick state decides. On the road an up-flick is the bike's wheelie
  (variant B, unchanged); the wheelie's D-pad up also arms the game's trick buffer, so an up-flick just before
  a ramp tricks too (the trick ends the wheelie, as in the base game). On a trick surface or in the air an
  up-flick is the trick, never a wheelie (the wheelie needs the road: no trick surface, on the ground). A bike on
  the ground is sent down instead of up (round 3: up on the ground is the wheelie). Holding the stick up isn't a
  flick, and the lean doesn't fire on a trick surface; a lean re-send on the road in the last few steps before a
  ramp still arms the game's buffer, exactly as the D-pad up would.
- **RT.** Hop and drift only by default. The round-6 RT tricks (a trick on a trick surface / in the window, and
  the trick press with every hop) are behind `MKW_SIMPLE_RT_TRICK=1` (opt-in switch), so this round tests the
  stick on its own.

### Tests

TRICKUP, TRICKLEFT, TRICKRIGHT, TRICKDOWN (a flick on the Grumble Volcano jump gives a trick, the log names the
direction and "stick flick"); HELDSTEER (a slow push to a full steer held through the jump: no trick);
AIRSTEER (steering after the trick reaches the game: logged in the air during the trick); BIKEUP (a bike's
up-flick on the jump tricks and doesn't wheelie); HOLD, FLICK, NOAUTO, NOMT (variant B wheelie on the road,
unchanged). TRICK, PLAIN, HOPTRICK, BOOSTRAMP run with `MKW_SIMPLE_RT_TRICK=1`.

## 11. Flick direction (round 8, Dec 7, 2026)

Playtest of round 7: "I am getting a lot of down tricks when I mean to do up ones" (the user starts a flick by
moving a little the other way first).

### What the log showed

The SimpleTest log of that playtest (one race, player 1 **on a bike**): 13 trick-surface takeoffs and 10 down
tricks. **9 of the 10 were the round-7 bike rule**: "stick flick down: trick press down sent (on the ramp)", an
up-flick on the ramp's ground sent as down so it couldn't start a wheelie. The 10th was a down flick in the air
at airtime 3 right after takeoff, which fits a rebound or a wind-up (the log has no stick values to tell which).
The other flicks were left / right, 34 of them "out and back" on the road (steering), harmless away from ramps.

### The detector (one for every flick: tricks and the bike's wheelie)

Built to the usual practice for stick gestures (conductor's brief, Dec 7, 2026). Each rule, where it comes from,
and its number in `simple_controls.cpp`:

| Rule | Practice it follows | Setting |
|---|---|---|
| A flick starts when the stick is past 70 % having moved 55 % of its travel within 4 steps (~67 ms). Where it started doesn't matter, so a wind-up from off the centre still counts. | Smash Bros' smash input: speed, not start position (a tilt is the same stick position reached slowly) | `kFlickTo` 0.7, `kFlickTravel` 0.55, `kFlickSteps` 4 |
| The direction is decided over a short peak window: each 90° sector's reach past 70 %, added up over the window; the biggest wins. Never the first step past the line. | Skate's flick-it (the gesture's whole path, not its first sample) | `kPeakWindowGround` 4 steps, `kPeakWindowAir` 2 (the air's trick window is only airtime 3-10) |
| Four ±45° sectors, with stickiness: another sector than the first needs 0.3 more reach, so a diagonal doesn't flip between two. | Common d-pad-from-stick practice (sector hysteresis) | `kSectorStick` 0.3 |
| Snapback lockout: after a flick, the opposite way is locked out until the stick has settled near the centre (3 steps under 30 %) or 8 steps (~133 ms) after it ended. | Smash's snapback (GameCube pads bounce back past the centre after a release) | `kSettleSteps` 3, `kOppositeSteps` 8 |
| During the lockout, on the ground an opposite flick held longer than the first takes over (the first was a wind-up); otherwise it's ignored. In the air (the first flick is already with the game) it's always ignored. | Ours, from this playtest ("I start by flicking in another direction") | |
| Out past 40 % for more than 9 steps (~150 ms) is a hold, not a flick: a held steer never tricks, and a held stick up is the bike's lean. | Tilt vs smash / tap vs hold, ~150 ms | `kHoldSteps` 9 |
| The wheelie takes its flicks up and down from the same detector (it used its own thresholds before), so a rebound down after a flick up no longer ends the wheelie. | One gesture model for the whole scheme | |
| The raw stick is logged around every flick (4 steps before to 10 after, 60 a second): "stick path, flick up (x,y per step; it crossed at #5): ...". | Tune from data | `kPathBefore`, `kPathAfter` |

Where the press goes is unchanged from the first round-8 fix: on the ground it waits for the takeoff (sent at
airtime 1; a bike's up stays up, no wheelie on the ramp), a flick on the road is kept 14 steps (the game's own
buffer) for a trick surface, and a flick in the air's window is sent once decided. Driving off a trick surface
on the ground drops a held trick. RT (`MKW_SIMPLE_RT_TRICK=1`) is unchanged.

**Not tuned from the user's own flicks yet.** Today's log has only the decisions ("stick flick left: ..."), not
the stick values, so the thresholds are the round-7 ones turned into the new form. The next playtest's log has
the raw path of every flick. GameCube pads bounce more than Xbox or Switch Pro pads; there is one set of
thresholds for now, and per-type ones (like the dead zone table) only if the logs show the need.

### Tests

New: WINDUP (2 reads down, back to the centre, then up held 5 reads: up wins as a wind-up), WINDUPFAST (one read
down swung straight on to up: the peak window picks up, no down at all), REBOUND (up on the ramp, bounce down
in the air: ignored), REBOUNDROAD (up on the road, bounce down on the ramp: ignored). BIKEUP now expects an up
trick held for the takeoff and no down. TRICKUP and TRICKRIGHT expect the press sent at takeoff; TRICKUP also
expects the raw stick path line.

### The 8-player drift page's labels (same round)

The playtest: the 8-player drift buttons showed no text. Commit 8104208 set them with
`LayoutUIControl::SetMessage` and a custom message whose BMG index is the menus' negative tag. The buttons' text
panes go through `Text::PaneHandler::GetBMGInfo`, which takes a negative index as "not found" and hides the
pane: the same trap the TV caption title hit, and fixed the same way (`EightViewCustomMessage`, a positive index).
Checked with `MKW_CAPTURE_DRIFT_PAGE=1` (frames of the page 20, 45 and 90 updates after it opens). The
1-player drift page's labels are pictures (the base game's automatic / manual image) and stay as they are; its
buttons aren't found by name (`0 buttons` in the log), so nothing there changed.

## 12. A trick flick doesn't steer (round 9, Dec 7, 2026)

Playtest of round 8: "the changes to the simple controls feel good", but "sometimes you can kind of feel you get
out of position from tricking to the left or right ... it almost takes it at an angle".

### What the log showed

The MergePlay log of that playtest (player 1 on a bike) has the raw stick around each flick (round 8). A trick
flick's X reached the game as a steer: a left flick held at -127 through the takeoff, and down flicks whose X
drifts sideways as the thumb comes back (a down flick ending at "66,-91", logged as "steering in the trick
(air 5, stick x 66 to the game)"). The base game's trick is a D-pad press, which doesn't steer at all.

### The rule

While a flick is a trick flick (on a trick surface or in the air's trick window: from its start until the stick
is back under 40 %), the game gets the steer from before the flick instead of the stick's X (0 if that was a hard
steer itself). The first steps of the stick leaving the centre fast there, before it's known to be a flick, are
held the same way (at most 4 steps). The stick steers again as soon as it:

- comes back under 40 % (the flick is over: air control as before);
- moves on to another direction than the flick's (a steer: the player means it);
- or is held for 20 steps (a third of a second: a held steer, not a flick).

Y is passed through (it doesn't steer). Flicks on the road are untouched: quick steering taps stay steering. The
log says "trick flick: steer held at x N (stick x M, ...)" once per flick.

### Tests

TRICKSIDE (the user's left flick path, crossing on the ramp) and TRICKDIAG (the user's down flick drifting to
x 66): a trick, the hold logged, and no "steering in the trick" line. AIRSTEER still steers after the flick.
Heading itself isn't measured: the tests check what X reaches the game.

## 13. Half-pipe tricks (round 10, Dec 7, 2026)

Playtest of round 9: "seems better", but "tricking still doesn't work on those side tricks, the tricks on the side
of mountains, the half-pipes" (round 4's "can't trick on the sides of surfaces" was likely the same).

### The game's half-pipe state

Seen with the state probe (`MKW_SIMPLE_LOG=3`: racers 1-3's state words, logged on change) on DK Summit (0x06) and
Rainbow Road (0x0D), CPU racers riding the half-pipes about 12 s into the race:

| Word | Bit | When |
|---|---|---|
| KartStatus +0x8 | 0x400 (Kinoko `eOverZipper`) | set at the launch off the half-pipe wall (with AirStart, +0x4 0x800000), on until the landing |
| KartStatus +0x8 | 0x4000 | set with 0x400 at the launch |
| KartStatus +0x8 | 0x8000 | the half-pipe trick: set 3 steps after a CPU's launch; absent when the CPU didn't trick |

No Trickable bit and no InATrick: that's why Simple never tricked there. Its stick window counted OverZipper
as "busy" (as Kinoko's half-pipe takes the kart over) and threw the flick away.

### The rule

Over a half-pipe in the air (+0x8 0x400, airtime > 0), until the half-pipe trick starts (0x8000), is a trick
window: a flick is sent at once as the trick press in its direction, as a D-pad press would be, and the game
decides. A flick on the wall just before the launch (kept from the road) is sent at the launch. A trick seen there
is logged "trick seen (air N, half-pipe, stick flick)". The round 9 steering hold applies (a trick flick there
doesn't steer). RT tricks (`MKW_SIMPLE_RT_TRICK`) are unchanged.

### Not tested headless

A headless player 1 can't be steered onto a half-pipe easily (driving straight on DK Summit hits the first
chevron wall at the side, below the launch). The bits come from CPU racers; the trick itself is for the
playtest: flick on a half-pipe and the log should show "trick press X sent (half-pipe" then "trick seen
(... half-pipe".

## Sources

- [vabold/Kinoko](https://github.com/vabold/Kinoko) (`source/game/kart/KartState.hh`, `KartJump.cc`, `KartMove.cc`,
  `source/game/system/RaceInputState.hh`)
- MK8DX controls: [Nintendo Life](https://www.nintendolife.com/guides/mario-kart-8-deluxe-controls-all-control-options-and-assists-explained),
  [MarioWiki: Jump Boost](https://www.mariowiki.com/Jump_Boost), [MarioWiki: Smart Steering](https://www.mariowiki.com/Smart_Steering),
  [Nintendo tips](https://play.nintendo.com/news-tips/tips-tricks/mario-kart-8-deluxe-tips-tricks)
- Repo: `git show 7827c6e:runtime/src/hle/eight_view_mode.cpp` (trick logger), [08-eight-controllers.md](08-eight-controllers.md)
