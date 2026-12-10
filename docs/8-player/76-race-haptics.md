# 76. Race haptics through Intiface (Dec 10, 2026)

Part of the [8-player research notes](README.md). **Design only; nothing in this document is built.** This proposes
an optional output path from Mario Kart Wii's own race feedback to Buttplug-compatible devices through Intiface
Central, with one custom signal for mini-turbo charge. It builds on [19](19-rumble.md), which routes the game's
native rumble to players 5-8's controllers.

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

The game's signature rhythm is **build, release, surprise**: hold a drift and build toward the mini-turbo, cash it
out into a burst of speed, then get interrupted by an item or collision. Feedback should make that rhythm legible
without adding a constant engine buzz.

| Moment | Proposed response | Source |
|---|---|---|
| Controller assigned to a player | A small, distinct two- or three-pulse acknowledgment. Play once when assignment settles; do not repeat during transient disconnect/reconnect churn. | Runtime connect/assignment transition |
| Item hit, blast, boost, wall or camera-shake rumble | Forward the game's existing on/off pattern to the same player's selected device. Keep the pattern's timing; let the device profile scale its strength. | Native `RumbleController` output |
| Valid drift begins | Introduce a quiet baseline cue, only after the game confirms that the kart is in an active manual drift and accumulating mini-turbo charge. | Game-side drift/mini-turbo state; exact field or function still to be identified |
| Drift charge grows | Raise the cue in a few perceptible steps as actual charge crosses confirmed game thresholds. Do not emit one device command per rendered frame. | Game-side charge progress, not raw stick position or elapsed time |
| Mini-turbo released | Stop the charge cue cleanly and give one crisp discharge pulse at the game's mini-turbo activation. | Game-side mini-turbo release event |
| Drift cancelled or charge lost | Stop the charge cue without a success pulse. | Game-side drift state transition |

The release pulse must not double the game's boost rumble. If the native pattern already produces a clear pulse at
the same moment, treat that as the release cue; add a custom pulse only when it is missing or indistinguishable.

## Drift-charge rule

The charge signal is the one new gameplay-specific effect. It should follow the game's accepted state, not predict
it from controller input. Raw input can say that the player is steering or holding a drift button when the kart
has not actually begun a charge; it can also miss a charge driven through a different control scheme.

Before implementation, trace the translated game code to find:

1. The per-kart value or state transition that represents accumulated mini-turbo charge.
2. The threshold or event that means a mini-turbo will be granted on release.
3. The cancellation/reset paths, including a hit, loss of drift, landing or other interruption.
4. Whether manual/automatic drift or a selected control scheme changes these states.

Use the game's real thresholds if they are available. If only a state transition is exposed, use a few charge bands
derived from the observed progression and mark those bands as an approximation. The output should rise gently,
hold while charged, then resolve at release; it should not be a rapidly pulsing meter that competes with ordinary
race rumble.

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
   being hit while charging, mini-turbo on different surfaces, frame interpolation, and Modern/Classic controls.
4. **Tune with people.** Start with conservative intensity, a small number of charge steps and one crisp release.
   Tune with players who have the hardware; do not infer satisfaction from a signal trace alone.

## Acceptance criteria

- Native Mario Kart rumble keeps the same timing and controller routing with the feature disconnected or connected.
- A connection cue happens once per settled player/device assignment, not on every input poll.
- Drift feedback starts only for a real mini-turbo charge, follows charge progression without per-frame device
  traffic, resolves on a real boost, and stops without a success pulse when charge is cancelled.
- Native impact/boost rumble and the custom drift cue do not stack into an unexpectedly strong continuous output.
- A device disconnect, Intiface exit or unsupported command cannot stall, crash or alter the race.
- Each output is routed to its selected player; no other local player's events affect it.

## Open questions

- Which guest-side fields and transitions expose drift charge and release most reliably? The threshold source is
  **not yet verified**.
- Does the native rumble pattern already communicate mini-turbo charge or only the resulting boost? The answer
  determines whether the custom layer needs a baseline cue, a charge ramp, or just a release accent.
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
