# 76. Race haptics through Intiface (Dec 10, 2026)

Part of the [8-player research notes](README.md). **Design only; nothing in this document is built.** This proposes
an optional output path from Mario Kart Wii's own race feedback to Buttplug-compatible devices through Intiface
Central, with a small set of custom skill and outcome cues. It builds on [19](19-rumble.md), which routes the
game's native rumble to players 5-8's controllers.

## The design in one sentence

Let the game remain the authority on race events: forward its per-racer rumble pattern to that player's selected
device, and add a low, rising cue only while the game's actual mini-turbo charge is growing; resolve that cue with
a short release pulse when the mini-turbo fires.

## What the current code already gives us

Verified in `docs/8-player/19-rumble.md`, `runtime/src/hle/eight_view/race_input.part.h` and
`runtime/src/hle/input/pad.cpp`:

- The game's own rumble path already responds to item hits, blasts, boosts, walls and camera shake. A
  `ControllerHolder` queues patterns per racer; its `RumbleController` plays them, then calls
  `PAD__ControlMotor_HLE` with an on/off command.
- Players 5-8 keep rumble patterns and timing from the base game. The runtime routes motor channels 4-7 to the
  physical controller assigned to those racers.
- The final motor command is binary. It preserves the game's timing and ownership, but it does not expose a rich
  event label or an analogue charge level by itself.
- The base game's menu rumble path only covers its first four menu players. A controller-assignment cue for
  players 5-12 belongs in the runtime's own connection/assignment flow, not in a pretend race rumble event.

This makes the native rumble output the right first signal to reuse. It is already contextual and player-specific;
we should not reproduce the game's item, collision and boost rules in a second event system.

## What should feel good in Mario Kart Wii

The game's signature rhythm is **build, release, surprise, recover**: build a drift and cash out a mini-turbo,
catch a clean start or recovery boost, then deal with an item hit or a fall. The haptics should make skillful
outcomes feel earned and setbacks feel different, without shaming the player or buzzing constantly.

That contrast is a big part of Mario Kart Wii: precise execution matters for rocket starts, mini-turbos, tricks and
recovery boosts, while items and falls can suddenly wreck a clean run. Give the skillful action a clear rising
reward, and let the chaotic setback interrupt it with a shorter, rougher cue. The feedback should make the game's
comeback-friendly chaos more legible, not turn it into a constant stream of noise.

| Moment | Proposed response | Source |
|---|---|---|
| Controller assigned to a player | A small, distinct two- or three-pulse acknowledgment. Play once when assignment settles; do not repeat during transient disconnect/reconnect churn. | Runtime connect/assignment transition |
| Item hit, blast, boost, wall or camera-shake rumble | Forward the game's existing on/off pattern to the same player's selected device. Keep the pattern's timing; let the device profile scale its strength. | Native `RumbleController` output |
| Rocket start | Give no cue for no boost; use one of a few ascending quality cues for a short, medium or long boost; use a short sputter for burnout. Grade the outcome after GO, not the player's button press. | Game's start-boost charge/outcome |
| Valid manual drift | Let a quiet cue rise in a few steps as real mini-turbo charge grows. On release, resolve it with a clean pulse that matches the awarded boost. For karts, the orange Super Mini-Turbo tier can be stronger than the blue Mini-Turbo; bikes never get that extra tier. | Game-side drift/mini-turbo state |
| Drift cancelled or charge lost | Cut the rising cue short. No success pulse. If a hit or fall caused the cancellation, the setback cue takes priority. | Game-side drift state transition and cause |
| Fall / out-of-bounds | A brief falling-away or damped cue, distinct from the rising drift reward. Do not make the recovery itself feel like another punishment. | Game-side fall/rescue transition |
| Lakitu recovery boost | At touchdown, give a crisp recovery reward only if the game actually granted its respawn boost after the player's timed accelerate input. If the timing missed, no reward cue; do not penalize the miss. | Game-side respawn-boost state, not raw button timing |
| Finish line | After the player's finishing place is final, give a short result cue: bright/resolved for podium, neutral for the middle, subdued for the back of the field. Use race-size-aware bands; do not make last place a harsh buzz. | Final result/rank for that racer |

MKWii has more than one way to go fast: mini-turbos, trick/landing boosts, start boosts, respawn boosts, mushrooms
and boost panels. The output should reward **the result the game granted**, not every input that might earn it.
For example, pressing accelerate at a recovery landing is not itself a recovery boost; the game has to award one.

The release cue must not double the game's boost rumble. If the native pattern already gives a clear pulse at the
same moment, let that be the release cue. A per-player event arbiter should coalesce simultaneous signals rather
than adding their strengths together. A setback cancels the drift-charge layer; a later successful recovery can
then earn its own clean cue.

## A small reward and setback language

Keep the vocabulary small and consistent:

- **Earned speed:** rising or ascending texture, then one clean release pulse. Reserve the strongest version for
  outcomes with a clear grade (longer rocket start, Super Mini-Turbo), not routine acceleration.
- **Setback:** brief, lower and more damped than a reward. A fall should feel like a loss of momentum; an item hit
  can keep its native impact pattern. Avoid prolonged or escalating punishment.
- **Neutral state:** silence. Ordinary steering, engine speed, item roulette and every small animation do not need
  their own output.
- **Result:** one short, final cue based on actual finishing place. Do not continuously update the device as racers
  trade positions during the race.

This gives the player understandable contrasts without inventing a separate vibration for every Mario Kart event.

## Drift-charge rule

The charge signal is the one new gameplay-specific effect. It should follow the game's accepted state, not predict
it from controller input. Raw input can say that the player is steering or holding a drift button when the kart
has not actually begun a charge; it can also miss a charge driven through a different control scheme.

Before implementation, trace the translated game code to find:

1. The per-kart value or state transition that represents accumulated mini-turbo charge.
2. The threshold or event that means a mini-turbo will be granted on release.
3. The cancellation/reset paths, including a hit, loss of drift, landing or other interruption.
4. Whether manual/automatic drift or a selected control scheme changes these states. The game manual says
   mini-turbos require Manual drift; Super Mini-Turbos require Manual drift and a kart.

Use the game's real thresholds if they are available. If only a state transition is exposed, use a few charge bands
derived from the observed progression and mark those bands as an approximation. The output should rise gently,
hold while charged, then resolve at release; it should not be a rapidly pulsing meter that competes with ordinary
race rumble. The game's blue-to-orange kart spark transition is a possible natural tier boundary, not a substitute
for verifying the actual guest state.

## Other outcomes to trace

Before wiring these to a device, find the underlying game result/state rather than keying off approximate timing:

| Outcome | What to observe | Design cue |
|---|---|---|
| Rocket start | The per-frame `start boost charge` and the boost or burnout result at countdown end. Existing reverse-engineering notes describe boost-duration bands from charge, including no boost and burnout near the top of the range. | One of three success strengths, or a brief sputter for burnout. Do not pulse every countdown numeral. |
| Lakitu recovery | The respawn/landing transition, whether accelerate was pressed in the valid window, and whether the separate respawn boost was actually granted. | A short reward at boost activation/ground contact, not a cue at the button press. |
| Fall without recovery boost | The out-of-bounds/fall event and later Lakitu set-down, distinct from ordinary collision rumble. | One damped setback cue; no repeated cue while Lakitu carries the racer. |
| Race result | The final racer-to-place result when the race stops accepting position changes. | Three broad outcome bands (podium / middle / back), scaled for the number of racers. |

The countdown research records five nonzero rocket-start durations plus no boost and burnout. There is no need to
make seven device patterns: group nearby durations into a few perceptible tiers. Likewise, do not grade recovery
boost timing more finely than the game itself does.

## Routing and runtime shape

- Identify the race owner first: `ScreenRacerAt` / the live race table identifies who is on a screen, while the
  controller rules identify which physical pad belongs to a player. Do not route by screen number alone; a player
  may move to a different screen or pad.
- Keep the user's real gamepad rumble unchanged. Intiface is a second output sink, not a replacement for the
  controller motor.
- Connect to Intiface Central rather than embedding or starting its device-management engine. The official
  integration guide recommends leaving device discovery and configuration to Intiface Central.
- Send device work through a small host-side queue/worker. Never wait for Bluetooth, USB or WebSocket I/O on the
  game thread. Coalesce charge updates and rate-limit them; disconnects or unavailable hardware must drop output
  without affecting race simulation or frame pacing.
- When no Intiface client/device is connected, the haptic path has no output and the game behaves as it does now.
  Connecting/assigning a device is the user's deliberate action; no hardware is assumed.
- In 12-player mode, a device follows its selected racer/pad. One player's item event must not be sent to every
  device, and a spectator or CPU screen must not acquire a player's device by sharing a screen.

## First implementation stages

1. **Trace only.** Log per-frame drift state and charge transitions for one racer, plus native rumble requests and
   motor on/off edges. Confirm the actual mini-turbo threshold and whether the native rumble already cues drift
   release. No device output yet.
2. **Native mirror.** Add a host-side output sink at the point where `PAD__ControlMotor_HLE` has the resolved player
   and command. Mirror its on/off edges for one selected player through Intiface Central. Preserve the current pad
   output and prove reassignment, unplug, race exit and device disconnect cannot leave output running.
3. **Drift layer.** Add the charge cue from the confirmed game-side value. Test ordinary release, cancelled drift,
   being hit while charging, bike Mini-Turbo vs kart Mini-Turbo/Super Mini-Turbo, frame interpolation and
   Modern/Classic controls.
4. **Outcome layer.** Add rocket start quality, fall vs successful Lakitu recovery boost, and final-place cue.
   Confirm each from an awarded game state, then test missed inputs and unusual race endings.
5. **Tune with people.** Start with conservative intensity, a small number of tiers, and distinct reward/setback
   textures. Tune with players who have the hardware; do not infer satisfaction from a signal trace alone.

## Acceptance criteria

- Native Mario Kart rumble keeps the same timing and controller routing with the feature disconnected or connected.
- A connection cue happens once per settled player/device assignment, not on every input poll.
- Drift feedback starts only for a real mini-turbo charge, follows charge progression without per-frame device
  traffic, resolves on a real boost, and stops without a success pulse when charge is cancelled.
- Rocket start, Lakitu recovery and finish cues follow the game's actual awarded outcome/result, not approximate
  wall-clock timing or raw controller input.
- A fall, a missed recovery boost and a successful drift/recovery boost have clearly different patterns; low-value
  or ordinary states remain silent.
- Native impact/boost rumble and the custom drift cue do not stack into an unexpectedly strong continuous output.
- A device disconnect, Intiface exit or unsupported command cannot stall, crash or alter the race.
- Each output is routed to its selected player; no other local player's events affect it.

## Open questions

- Which guest-side fields and transitions expose drift charge and release most reliably? The threshold source is
  **not yet verified**.
- Does the native rumble pattern already communicate mini-turbo charge or only the resulting boost? The answer
  determines whether the custom layer needs a baseline cue, a charge ramp, or just a release accent.
- Which native game states expose the rocket-start duration tier, respawn-boost grant, and stable finish place?
  The wiki references below are leads; implementation must confirm each from this game's translated code.
- Should output use only vibration initially, or should device capabilities be queried for richer command types?
  Start with the common vibration path; do not make stroking/rotation support a dependency.
- Is there enough value to maintain direct Intiface support in WiiCompiled, versus documenting a generic gamepad
  rumble router as an external alternative? The direct path can preserve per-player semantics and add drift state;
  the router is a lower-effort prototype.

## References

- [19: Rumble for players 5-8](19-rumble.md) — verified guest rumble path and current channel routing.
- [39: Controller rules](39-controller-rules.md) — physical pad to local player ownership.
- [66: Twelve local players](66-twelve-player-plan.md) — race-screen table and 12-player architecture.
- [Buttplug and Games](https://buttplug.io/docs/dev-guide/cookbook/games/intro/) — recommends checking whether the feature is worthwhile, using existing rumble as a first pass, and connecting to Intiface Central.
- [Intiface Game Haptics Router](https://github.com/intiface/intiface-game-haptics-router) — lower-effort route for forwarding existing game rumble.
- [MKWii TAS Wiki: countdown and start-boost charge](https://wiki.mkwtas.com/wiki/Countdown) — documents the charge value, boost-duration bands, and burnout outcome.
- [MKWii TAS Wiki: boost information](https://wiki.mkwtas.com/wiki/Boost_information) — separates mini-turbo, trick, mushroom and respawn boosts.
- [Mario Kart Wii instruction manual](https://www.mariomayhem.com/downloads/mario_instruction_booklets/Mario_Kart_Wii-WII.pdf) — describes Rocket Start, Mini-Turbo, kart-only Super Mini-Turbo, tricks and landing boosts.
- [GameFAQs shortcut/technique FAQ](https://gamefaqs.gamespot.com/wii/942008-mario-kart-wii/faqs/64541) — describes the timed accelerate input for a Lakitu recovery boost; treat as a gameplay lead until confirmed in translated game code.
