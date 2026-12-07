# 42 — Optional controller layouts (proposal, Dec 6, 2026)

Design only, nothing implemented. The **default stays the base game's GameCube layout** (the
layout-base-game session makes it exact). This note proposes an *optional* layout a player can pick
for their own controller, because "D-pad tricking sucks": the D-pad sits under the thumb that steers,
so a trick means letting go of steering at a ramp.

## 0. Decision (user, Dec 6, 2026): two schemes on the drift screen

The game's **Manual / Automatic** drift page (per player: the game's page for players 1-4,
`menu_drift_select.part.h` for 5-8) becomes the **input scheme** choice. The game's own automatic
drift goes away (nobody uses it). Underneath, the game is in **Manual drift for both**: mini-turbos
work in both, and the runtime only changes what the buttons send. Labels become roughly
"Manual: full control" and "Simple: easier, like Mario Kart 8".

### Manual = full control

Rule: **every base-game input stays reachable on its own, timed by the player.** Buttons may move,
nothing is merged or automated, so low tricks, firehops, wheelie tricks and drift timing behave
exactly as in the base game. Starting layout (Xbox; Switch Pro in the same places):

| Action | Xbox | GC input |
|---|---|---|
| Steer, aim items | Left stick | Stick |
| Gas | RT (right index stays there) | A |
| Hop / drift; brake when off the gas | LT (left index), like the real GC R | R |
| Item, hold to drag | A face (right thumb), LB too | L |
| Trick with direction; wheelie up / down | Right stick flick (~50 %, dominant axis) | D-pad |
| Trick | RB (the friends' habit; in the air a lift off RT should barely matter: check) | D-pad up |
| Tricks (also) | D-pad | D-pad |
| Brake | B | B |
| Rear view | X, View | X / Z |
| Pause | Menu | Start |

Why: gas and drift are the held actions, so they get the triggers; an item on a bumper would make a
trigger finger let go (gas = speed loss, drift = drift ends). Expressions + bindings only.

**Where the exact base-game layout lives:** an F10 option "Manual uses: Modern / Original
GameCube", default **Original**, so nothing changes for anyone until they opt in.

### Simple (replaces Automatic)

**Built Dec 6, 2026; on the drift page the buttons are labelled "Modern" (Simple) and "Classic" (Manual),
the user's names.** What was built and checked: [43](43-simple-controls-research.md) section 8.

Allowed to drop advanced techniques; the game is still fine.

| Action | Xbox | How |
|---|---|---|
| Gas | A (optional auto-gas) | GC A |
| Brake / reverse | B — really brakes: cancels gas, never hops | GC B with A suppressed |
| Hop / drift | RT **or** RB (as MK8DX: R or ZR) | GC R |
| Trick | **RT/RB on a trick ramp or in the air**, direction from the left stick | runtime sends a D-pad press instead of R (note 43 §3) |
| Item, hold to drag | LT **or** LB (as MK8DX: L or ZL) | GC L |
| Wheelie (bikes) | **Automatic** (note 43 §4); D-pad up still works | D-pad up |
| Rear view | X | GC X |
| Pause | Menu | Start |

Full research and the exact rules: [43-simple-controls-research.md](43-simple-controls-research.md).

**RT on a trick ramp (decided Dec 6).** MK8 players press the button *at the lip*; here a press a
moment before leaving the ramp would be a ground hop and can lose the trick. So while the racer is on
a trickable surface (the course collision marks trick ramps), an RT press does **not** hop: the
runtime holds it and sends it as a D-pad trick (direction from the left stick, up if centred) the
moment the game's trick window opens. Off ramps, RT on the ground = hop/drift, RT in the air = trick.
This is the piece to prototype first: it decides whether Simple feels good. Needs: the racer's
current collision flags and the trick-window state, read per racer (players 1-8).

**Auto-wheelie on bikes (decided Dec 6).** Wheelie can't share RT: both wheelie and hop happen on
the ground, and players start drifts by hopping *then* steering, so "RT with stick straight =
wheelie" would turn drift starts into wheelies; "tap vs hold" would delay every hop ~100 ms. Instead
the runtime starts a wheelie (D-pad up pulse) after the bike has gone fairly straight for a moment
(stick near centre, not drifting, on the ground, gas held), and leaves ending it to the game (hard
steering, drift, brake, its own timer). RB stays a manual wheelie. Thresholds (straight-for time,
stick dead zone) to tune in playtest; check it doesn't fire right before a corner so often that
it hurts turning.

- Code needed for Simple: ramp RT → trick (above), auto-wheelie, auto-gas latch (reset at race
  start, off in menus). Brake-suppresses-gas is an expression.
- Gives up: exact trick timing, low tricks, frame-tight tricks, firehops, manual wheelie control
  (unless RB is used).

### Implementation steps (later)

1. Drift page: relabel both options (players 1-4 game page text, 5-8 runtime page), store the
   scheme per player; game drift mode = Manual for both.
2. Manual: per-player mapping + right-stick expressions; F10 "Manual uses" option.
3. Simple: prototype ramp RT → trick first; then RT in the air → trick, auto-wheelie (+ RB
   manual), brake-suppresses-gas expression, optional auto-gas.
4. Playtest: low tricks and firehops on Manual (must match base game), bikes with right stick.

Sections 1-7 below are the research and the earlier candidates that led here.

## 1. What the game can take

Everything has to arrive as a GameCube pad. How the game reads one in a race
(`Input::GCNController::UpdateImpl`, note 04):

| GameCube input | Race action |
|---|---|
| Stick | Steer (also aims items: up = throw forward, down = drop/throw back) |
| A | Accelerate (digital: no analog throttle exists in this game) |
| B **or** R (R digital, or analog R past 150/255) | One flag: **brake/reverse without A, hop/drift with A held** |
| L (or analog L past 150/255) | Use item; hold to drag it behind |
| X **or** Z | Rear view |
| D-pad, any direction | Trick in that direction during the trick window after a ramp (direction is cosmetic as far as we know) |
| D-pad up / down on the ground, bikes only | Start / end a wheelie (karts ignore the D-pad on the ground) |
| Start | Pause |
| C-stick, Y | Nothing in a race |

Two facts shape every layout below:

- **Drift is "brake while accelerating".** There is no separate drift button; any input mapped to
  GC B or R brakes when you're off the gas and hops/drifts when you're on it.
- **The trick only matters at ramps and for bike wheelies.** A stray D-pad press on a kart on the
  ground does nothing, so accidental trick input costs little except on bikes (a wheelie you didn't
  want: it stops you turning sharply).

What the runtime's input layer can already do, without new code (`input_bindings.cpp`,
`input_expr.cpp`, F10 → Controllers, `settings_overlay.cpp`):

- Any SDL input on any GC button, with a primary and an alternate per GC button, per player 1-8.
- A stick or trigger direction as a button with a threshold (1-100 %, `PADEncodeAxisButton`).
- Dolphin-style expressions per GC control: `& | ! > <`, `abs min max clamp if`, `toggle hold tap
  pulse timer smooth deadzone`. So "right stick right, past 60 %, and more right than up/down" can
  be written as one expression for D-pad right.
- Shake-to-trick (`motion_trick`) for pads with gyros, already in F10.

What it can't do yet: change mappings **only during a race** (menus see the same mapping). That
matters for trigger layouts (§4).

## 2. How other games do it

| Game | Gas | Brake / reverse | Drift / hop | Items | Rear view | Tricks |
|---|---|---|---|---|---|---|
| Mario Kart 8 Deluxe (Pro Controller) | A (auto-accelerate assist available) | B | R / ZR | L / ZL | X | Hop button (R) at the ramp lip; no direction needed |
| Sonic Racing CrossWorlds (Xbox) | A | B | RT | LT | X | **Left stick** in the air |
| Crash Team Racing Nitro-Fueled | Cross (alt. preset: R2) | Square | R1 / L1 (alt. preset: on a face button) | Circle | — | — |
| Forza / Gran Turismo (sim, for contrast) | RT, analog | LT, analog | handbrake on a face button | — | Right-stick click (Forza Horizon) | — |

Takeaways:

- **Kart games keep gas on a face button** and put drift on the right shoulder/trigger, items on the
  left. Triggers-as-throttle is the sim/racer convention (where throttle is analog and matters).
  CTR offers both as presets, which is the model here: an alternative, not a replacement.
- **Nobody makes you take your thumb off steering to trick.** MK8 uses the drift button, CrossWorlds
  uses the steering stick itself.
- **Accessibility norms:** auto-accelerate (MK8D), hold-or-toggle options for held actions, remapping
  per player, no essential action on a stick click (hard to press reliably, easy to press by accident).

## 3. The core conflict

Right-stick tricks and face-button gas fight over the **right thumb**: to flick the right stick you
lift off A, and lifting off A mid-air also means you can't be holding A+drift on landing. Right-stick
tricks only make sense when gas leaves the right thumb, which means **gas on a trigger** (or
auto-gas). That's why the user's two ideas belong together.

## 4. Candidates

All three: menus keep the normal layout (A confirm, B back, sticks/D-pad move) — see "race-only"
below. GameCube pads (adapter, NSO GC) and sideways Joy-Cons are excluded; they have their real
layout. "Bottom face button" = Xbox A / Switch B / PlayStation Cross.

### Candidate 1 — "Kart modern" (MK8-like, smallest change)

| Action | Xbox | Switch Pro | GC input |
|---|---|---|---|
| Steer | Left stick | Left stick | Stick |
| Accelerate | A | B (bottom) | A |
| Brake / reverse | B | A (right) | B |
| Hop / drift (with gas) | RT (also B) | ZR (also A) | R |
| Use item / hold to drag | LT, LB | ZL, L | L |
| Rear view | X | Y (left) | X |
| **Trick, with direction** | **RB + left stick direction** (stick near centre = up) | **R + left stick** | D-pad dir |
| Wheelie / end wheelie (bike) | RB (stick centred or up) / RB + stick down | R / R + down | D-pad up / down |
| Tricks (also) | D-pad, right stick | D-pad, right stick | D-pad |
| Pause | Menu | + | Start |

- **Gains:** almost nothing to relearn; matches the friends' RB-trick habit and MK8D's "shoulder +
  stick" trick; the trick never takes a thumb off anything; directions kept. Pure expressions.
- **Costs:** trick direction follows your steering, so a ramp taken while steering left spins left
  (cosmetic). Bike wheelies need the stick fairly centred: sideways must be pushed further
  (say 70 %) than "up" before RB counts as left/right, or steering bikers lose wheelies. Right-stick
  tricks still mean leaving A, so they're a bonus here, not the main way.

### Candidate 2 — "Triggers" (racing-game style; the user's idea)

| Action | Xbox | Switch Pro | GC input |
|---|---|---|---|
| Steer | Left stick | Left stick | Stick |
| Accelerate | **RT** (past ~35 %) | **ZR** (digital) | A |
| Brake / reverse | **LT** (off the gas) | **ZL** | R |
| Hop / drift | **LT while holding RT** | **ZL while holding ZR** | R + A |
| Use item / hold to drag | **RB**, bottom face (A) | **R**, bottom face (B) | L |
| Rear view | **LB**, X | **L**, Y | X |
| **Trick, with direction** | **Right stick flick** | **Right stick flick** | D-pad dir |
| Wheelie / end (bike) | Right stick up / down | Right stick up / down | D-pad up / down |
| Tricks (also) | D-pad | D-pad | D-pad |
| Brake / drift (also) | B | A (right) | B |
| Pause | Menu | + | Start |

- **Gains:** right thumb is free, so tricks go on the right stick with direction, no steering lost.
  LT doing "brake, or drift when on the gas" is the game's own rule (the Wii Wheel works the same
  way: 1 while holding 2), so drift needs no extra button. Familiar to anyone who plays Forza/GT.
  Items on the bottom face button sit under the now-idle right thumb, so firing an item mid-drift
  doesn't mean lifting off RT.
- **Costs:**
  - Racing-game players expect LT+RT to brake hard; here it hops. Drift-braking the MK8 way isn't a
    thing in this game, so the loss is only expectation.
  - Drift is on the left, items on the right: mirrored from MK8D (items left, drift right).
  - No analog throttle gain: the game's gas is on/off, RT is just a big button with a threshold.
  - **Needs race-only mapping (code):** in menus RT/LT would otherwise confirm/go back (an LT
    resting finger backs out of character select). Menus must keep A/B; the trigger mapping applies
    only while racing. Without that, it's an expression-only layout with that menu hazard.
  - Switch Pro triggers are digital — fine here, the game is digital anyway.

### Candidate 3 — "Auto-gas" (casual / accessibility)

| Action | Xbox | Switch Pro | GC input |
|---|---|---|---|
| Accelerate | **On by itself** after the first A press of the race; A again = coast | same, bottom face | A (latched) |
| Brake / reverse | B or LT, gas pauses while held | A (right) or ZL | B, A suppressed |
| Hop / drift | RT, RB | ZR, R | R (gas kept on) |
| Use item / hold to drag | LB, X | L, Y | L |
| Rear view | Y | X | X |
| Trick, with direction | Right stick flick (thumb is free) | Right stick | D-pad dir |
| Pause | Menu | + | Start |

- **Gains:** the hardest thing for a new player (holding gas forever, drift = gas + brake) disappears;
  right-stick tricks without any finger conflict. Good for the casual end of an 8-person couch.
- **Costs:** needs code, not just expressions: the latch has to reset at each race start and be off
  in menus (a latched A held into the results screen would confirm menus), and rocket starts need the
  first press at "2" to latch. Brake must suppress gas while drift must not, so brake and drift are
  separate buttons (the game's merged flag is split by which button you pressed). Experienced
  players won't want it.

## 5. Specific questions

**Right-stick tricks, avoiding accidents.**
- Fire at 60 % deflection, only on the **dominant axis** (|x| > |y| for left/right), so a diagonal
  gives one trick, not two D-pad directions at once. Up (wheelie on bikes) at 70 %, since an
  unwanted wheelie is the one accident that costs anything.
- The D-pad direction stays held while the stick is out; the game reads presses, so one flick = one
  press. Re-arm needs the stick back under the threshold (no extra hysteresis possible in pure
  expressions; add it in code if testers see double tricks).
- Karts on the ground ignore it entirely; in menus it just moves the cursor like the D-pad.
- To verify in game: whether a direction held *before* the ramp lip still counts in the trick window
  (if not, players must flick after take-off, as with the D-pad today),
  and that only up starts a wheelie.

**Throttle/brake on triggers vs A/B.** Triggers are better only once tricks move to the right stick
(Candidate 2); with tricks elsewhere, A/B is the kart-genre norm and what MK8 players know. There is
no analog benefit: this game's gas and brake are on/off. Threshold the trigger low (~35 %) so a
light squeeze counts, and Switch pads' digital ZL/ZR work identically.

**Where drift goes if the triggers are taken.** On LT itself: hold RT + press LT = hop/drift,
because the game already treats brake-while-accelerating as drift. No extra button needed. (If
someone wants a dedicated drift button anyway: LB, mapped to GC R.)

**Rear view on a stick click?** No. The right stick is the trick stick (clicking while flicking
triggers it by accident) and the left-stick click gets pressed by hard steering. Rear view goes on a
bumper or face button (LB / X in Candidate 2).

## 6. User's revision (Dec 6, 2026) — "Triggers" v2, the one to build

User feedback on Candidate 2: braking on LT is probably too much; **LT stays item**; the right
index finger is always on the gas, so rear view goes on a bumper. Kart modern (Candidate 1) is a
good *eventual* second preset.

Which bumper for rear view: **LB.** The right index never leaves RT, so anything on RB means
lifting off the gas (the game's gas is on/off: a lift is a real speed loss). Rear view is mostly
used together with an item thrown backwards (LT): index on LB + middle on LT, or LB then LT, both
work without touching the gas. RB is left as an optional second drift button for players who hold
RT with their middle finger.

| Action | Xbox | Switch Pro | GC input |
|---|---|---|---|
| Steer | Left stick | Left stick | Stick |
| Accelerate | **RT** (past ~35 %) | **ZR** | A |
| Use item / hold to drag | **LT** (as base game) | **ZL** | L |
| Rear view | **LB**, also X | **L**, also Y | X |
| Brake / reverse (off the gas) | **A / B** (bottom or right face) | **B / A** | B |
| Hop / drift (gas held) | **A / B while holding RT**; RB also | **B / A while holding ZR**; R also | B or R, + A |
| Trick, with direction | **Right stick flick** | **Right stick flick** | D-pad dir |
| Wheelie / end (bike) | Right stick up / down | Right stick up / down | D-pad up / down |
| Tricks (also) | D-pad | D-pad | D-pad |
| Pause | Menu | + | Start |

- Drift goes under the right thumb, which the trigger gas freed up. The game's merged flag still
  does the work: thumb button alone = brake/reverse, with RT held = hop/drift. The thumb leaves the
  drift button only to flick a trick, which happens in the air, before you drift on landing.
- Menu risk is now small: LT is GC L (harmless in menus); RT is GC A, so it also confirms in menus.
  Race-only mapping is a nice-to-have, not required: this can ship as bindings + expressions.
- **Open point for the user:** drift on the thumb (above) vs on RB (needs a middle-finger grip on RT).

## 7. Original recommendation (before the revision)

**Candidate 2 ("Triggers") as the optional layout**, picked per player in F10 → Controllers
(e.g. "Layout: Base game / Triggers"), default Base game for everyone. It's what the user asked for,
it's the only layout where right-stick tricks don't fight the gas thumb, and drift falls out of the
game's own rule instead of a new button. Implementation needs the race-only mapping (menus keep
A/B); the rest is the existing binding + expression system.

Fallback if testers dislike triggers: Candidate 1 (RB + steering direction) is expressions-only and
closest to MK8D. Candidate 3 (auto-gas) is worth adding later as a per-player assist toggle on top of
any layout, not as a layout of its own.

## Sources

- Mario Kart 8 Deluxe controls: [Nintendo Life](https://www.nintendolife.com/guides/mario-kart-8-deluxe-controls-all-control-options-and-assists-explained), [MarioWiki](https://www.mariowiki.com/Mario_Kart_8_Deluxe)
- CTR Nitro-Fueled presets: [Activision support](https://support.activision.com/ko/crash-team-racing/articles/crash-team-racing-nitro-fueled-gameplay-tips), [Push Square](https://www.pushsquare.com/news/2019/07/guide_ctr_nitro-fueled_-_tips_and_tricks_for_beginners)
- Sonic Racing CrossWorlds: [GamerBlurb](https://gamerblurb.com/articles/sonic-racing-crossworlds-controls-guide-ps5-xbox-and-switch)
- Game's GC race read: note 04 (`docs/8-player/04-input.md`, "Xbox pad layout")
