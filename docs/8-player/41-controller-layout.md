# 41. Controller layout: the base game's GameCube controls on every pad (Dec 6, 2026)

Goal: a modern pad's default layout plays like a GameCube pad does in the base game. The user reported that
holding the right trigger far enough at low speed stopped the kart, which they and their friends felt did not
match the base game.

## The base game's GameCube controls

From the game's own manual table, checked against the code that reads a GameCube pad in a race
(`Input::GCNController::UpdateImpl`, USA `0x8051BD3C`):

| GameCube | Race action | What the code does |
| --- | --- | --- |
| Control stick | Steer / select | |
| A | Accelerate / confirm | bit 1 |
| B | Brake, reverse / cancel; hop and drift when pressed while A is held | `B or R` sets bit 2; a new press of either while A is held latches the drift bit 8 until A or B/R is let go |
| R | Hop / drift (while holding A) | **the same action as B**: the R bit, or the analog R at **150/255 or more** |
| L | Use item | the L bit, or the analog L at 150/255 or more |
| X or Z | Look behind | bit 32 |
| D-pad up / down | Wheelie / end wheelie; air trick | |
| D-pad left / right | Air trick (spin) | |
| Start | Pause | |

Two consequences of the code:

- R without A brakes and reverses, just like B. That is the base game, on a real GameCube pad too.
- The game turns the analog trigger into a press itself, at 150 of 255. The game's `PADClamp` (USA
  `0x801AE73C`) clamps only the sticks, so the trigger value reaches that test as it is. On a GameCube pad
  that point is deep in a stiff trigger, close to the click. On an Xbox-style trigger, which aurora passes through 1:1,
  it was 59% of a light trigger: a resting finger reached it, and a trigger resting near it went on and off. Each new
  press while accelerating is another hop, and a press that started before A is a brake.

## The layout before this change, per pad type

Ports 1-8 all get it from `ApplyLabelMatchedRaceDefaults` (settings_overlay.cpp) when nothing is set in F10
"Customize buttons"; players 5-8 use the same mappings through aurora's slots 5-8. The face buttons go by printed
letter (`PAD_HLE_LabelFaceButton`), and pads without letters (PlayStation) by the Xbox positions.

| Game input | Xbox / generic SDL | Switch Pro, 8BitDo (Switch mode) | PlayStation | GameCube pad (adapter, NSO GC) | Base game |
| --- | --- | --- | --- | --- | --- |
| A (accelerate) | A (bottom) | A (right) | Cross | A | A |
| B (brake / drift) | B (right) | B (bottom) | Circle | B | B |
| X (look behind) | X | X | Square | X | X |
| Y | Y | Y | Triangle | Y | Y (nothing in a race) |
| Z (look behind) | **View** | **Minus** | **Create** | Z | Z, the right shoulder button |
| L (item) | LT, analog | ZL (digital) | L2, analog | L, analog | L, analog |
| R (hop / drift) | RT, analog, **press at 59%** | ZR (digital) | R2, analog, **press at 59%** | R, analog | R, analog |
| Trick (D-pad up) | D-pad up **and RB** | D-pad up **and R** | D-pad up **and R1** | D-pad up | D-pad up |
| Start | Menu | Plus | Options | Start | Start |
| (unused) | LB, sticks' clicks, right stick | L, ... | L1, ... | | |

The GameCube pads keep aurora's own table (their real layout), and so does a single sideways Joy-Con.

### Differences from the base game

1. The analog triggers (LT / RT, L2 / R2) pressed L and R at 59% of their travel, where a GameCube pad presses at
   the end of its stiff travel. This is the right-trigger stop: RT is B to the game.
2. Z was on View / Minus / Create instead of the right bumper, where the GameCube has it.
3. The right bumper was a second trick button. That isn't in the base game; the user's friends liked it, so
   it stays as an option.
4. (Not changed) The face buttons go by letter, not by the GameCube's positions (the GameCube's B sits lower
   left of A, X right of it). By letter keeps "A accelerates, B brakes" true on every pad.
5. (Not changed) Switch-style pads have digital ZL / ZR, which press L / R fully, as the GameCube's click does.

## What changed

- **Triggers press at the click** (new `runtime/src/hle/input/trigger_feel.cpp`, called from `PAD__Read_HLE` in
  pad.cpp after every input source, for all 8 players). For every pad that isn't a GameCube pad, the trigger's
  travel short of the click reaches the game scaled below 150. It is still analog, but it never presses. The click
  is aurora's activation zone (95% of the travel, which also sets the digital L / R bit), and it reaches the game
  as 255. So a half-pulled RT does nothing, and a full pull is R as on a GameCube pad. GameCube pads and ports
  without an SDL pad (keyboard) are left alone. `MKW_TRIGGER_CLICK=0` turns it off for a run.
- **Default layout = the base game's**: Z goes back on the right bumper (RB / R / R1) and the bumper is no longer
  a trick button. The log line now ends `(GameCube: B brake/drift, X look behind, RB Z look behind)`.
- **The friends' layout is an option**: F10 > Controls > "Right bumper does tricks" (`[controller]
  right_bumper_trick = true`): RB also does tricks and wheelies (D-pad up), and Z moves to View / Minus. It applies
  to every player whose buttons aren't customized, at once. The log line then says `RB trick, View Z`.

After the change:

| Game input | Xbox / generic | Switch-style | PlayStation | Base game |
| --- | --- | --- | --- | --- |
| A / B / X / Y | by letter | by letter | Cross / Circle / Square / Triangle | A / B / X / Y |
| Z (look behind) | RB | R | R1 | Z (right shoulder) |
| L (item) | LT, at the click | ZL | L2, at the click | L |
| R (hop / drift) | RT, at the click | ZR | R2, at the click | R |
| Trick | D-pad up | D-pad up | D-pad up | D-pad up |
| With "Right bumper does tricks" | RB trick, View Z | R trick, Minus Z | R1 trick, Create Z | |

## Test

`Launcher/Test-TriggerStop.ps1 -ExeDir <test folder>` runs three headless 1-player races, with port 1 a scripted
pad holding A (`MKW_TEST_PADS` plus `MKW_TEST_HOLD`, which can also set an analog trigger level; see
trigger_feel.cpp). The races are a control, one with RT ramped to 200/255 (78%, short of the click) 1 s after GO
and held there, and the same with the old feel (`MKW_TRIGGER_CLICK=0`, the reproduction). It passes when the
game never sees R in the new run and the kart keeps 90% of the control's progress. `MKW_TEST_TRIGGER_LOG=1` logs
port 1's status as the game gets it, and racer 0's completion, every 30 reads.
