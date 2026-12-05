# 23. A Mario Kart broadcast, from first principles (Dec 2, 2026)

Part of the [8-player research notes](README.md). It follows [22. TV director](22-tv-director-ideas.md), which
covers what is built. This note is about direction: what the TV screen is *for*, and where it leads (a second
monitor, replays, the film of a race).

## Who is watching, and what they want

The TV cell isn't for the players. Each player has their own screen. It is for the people in the room who
aren't driving: the friend waiting for the next race, the partner on the couch, the kids watching their parents.
Later it may be a whole second monitor or a stream. Sports TV assumes strangers watching athletes; here the
viewers **know every driver personally**. That one fact changes most conventions:

| Sports broadcast assumes | Mario Kart in a living room |
| --- | --- |
| The audience follows the *sport*: positions, gaps, strategy | The audience follows *people*: "Mum just got blue-shelled" |
| Skill decides; the lead erodes slowly, so gaps are the story | Chaos decides; the lead is fragile and **threat** is the story: who holds a red shell 0.5 s behind whom |
| Hours long, slow build-up, dead time is normal | 2–3 minutes. A race is a short film with three acts and no dead time |
| Live is the product; replays fill gaps | The best moments are instant and unpredictable; **replays are the product**, live sets them up |
| CPUs don't exist; every competitor matters | CPUs are extras: they matter only when they touch a human |
| The broadcast is neutral | The broadcast can take sides with the story: the underdog, the comeback, the revenge |

## Principles

1. **People, not positions.** Every shot, caption and replay is about a human. A CPU appears only as a
   human's rival, obstacle or attacker. Name the person ("P3", later their Mii or profile name), not
   only the character.
2. **Dramatic irony is Mario Kart's engine.** It's Hitchcock's bomb under the table: show the audience the
   danger the driver can't see. A red shell locked on, a blue shell on its way, a banana just dropped
   behind a corner, a human holding a star right behind the leader. The game knows every held item and every
   item in flight. Showing that *before* it lands is the single best idea specific to this game. (The blue-shell
   chase is the first instance.)
3. **Three acts per race, paced like a film.**
   - *Act 1, the start (lap 1 to the first item fight):* wide and energetic. The pack, the grid, the scramble.
     Establish who is where.
   - *Act 2, the middle:* intimate. Duels, item fights, comebacks; cut on action, follow storylines.
   - *Act 3, the final lap:* tight and focused. Only fights that can change the human finishing order, the
     leader's last corners, the line. The final 10 s are the climax: never cut away from a close finish.
4. **Clarity over completeness.** One story at a time, said once, clearly. The tower stays small, and the
   caption says one word. Silence (no caption, a calm wide shot) is a choice the director can make.
5. **Replays are where the meaning is.** Live coverage can't anticipate a shell hit; a replay can show it
   properly: slower, from the victim's own view, with the attacker's view beside it. Every big moment
   deserves a replay within seconds, and the race deserves a highlight reel at the end.
6. **Memory across races.** A Grand Prix or an evening of races is a season: rivalries ("P2 has beaten P4
   three times running"), revenge ("P4 passes P2 for the first time tonight"), streaks, the points table.
   The broadcast should remember.
7. **The race tells its own story afterwards.** A results screen lists places; a broadcast closes with the
   story: "14 lead changes · comeback of the race: P2, 11th → 2nd · 3 blue shells, all on P1".

## What that means for the system

Everything above rests on three building blocks. Each is useful on its own and unlocks the next.

### 1. The event log (the race's memory), small, now
A per-race list of timestamped events with the people involved: overtakes, lead changes, item fired / hit /
dodged (who → whom), falls (Lakitu), finish, plus the storylines as they start and end. The director already
detects most of these each step (doc 22). Writing them down gives:
- the end-of-race **story card** (principle 7),
- the **season memory** (principle 6: rivalries carried between races),
- the **index** for replays and the highlight reel (which seconds matter, and why).

Data: Raceinfo positions and completion (have), `Item::Manager` holders (have, for the blue shell), each
racer's held item (`Item::Player +0x88`: +4 item, +8 count, from the test switch code), item hits
(`Kart::Collision::CheckItemCollision`, or the kart's damage state), Lakitu respawns (`DoEnableRespawnAction`,
already hooked).

### 2. The replay buffer (the camera that can look back), medium, the big one
A ring buffer of the last ~6 s of every frame the game already renders, kept by the renderer (aurora) at
reduced resolution: every player's cell and the TV cell. When the log records a big event, the TV cell plays
the seconds *before* it ("pre-roll") and the moment itself, at half speed, from the victim's own view, then
from the attacker's (or the TV angle), then back to live with a "REPLAY" frame.
- Nothing is re-simulated, and no game state is touched (lever C in doc 22).
- Cost: GPU memory and one copy per frame. 6 s × 30 fps of a 1280×720 frame is about 650 MB at RGBA8; at half
  resolution about 160 MB, or less with a compressed format or a lower rate. Measure before choosing.
- It is the same machinery as the highlight reel (3) and, later, video export.

### 3. The film of the race (the highlight reel), after 2
At the finish, while the results show on the players' screens, the TV (or the second monitor) cuts a
30–45 s reel from the buffer, chosen by the event log's scores: the start, the best fight, the biggest hit,
the lead changes, the finish, with the story card over it. Keeping a second, longer buffer (the whole race at
low resolution, or only the marked seconds) makes this possible after the race. Later it can be written out
as a video file (an encoder in the runtime) so every race leaves a shareable clip.

### The second monitor (the long-term goal)
A separate window or output on its own display, full resolution, which shows only the broadcast: live
direction, graphics, replays, reels. Two paths, not exclusive:
- **The TV cell, enlarged.** The same picture the 6th/8th cell shows, drawn at full resolution in a second
  window. Cheapest: one more view of a camera the game already updates, rendered at a larger size (doc 07
  says an extra full view costs ~0.5 ms of game thread plus GPU time).
- **A director's camera of its own (lever B).** Once the broadcast has its own screen, it deserves its own
  cameras: the low trackside pan, the pass cam, the helicopter, the finish-line still (doc 22, "the next
  round"). These matter more full-screen than in a small cell.
Graphics move from the HUD layer into that window's own layer (the native rows and the LIVE text still work:
they are HUD controls drawn with a different projection).

## Roadmap

| Step | What | Size | Depends on |
| --- | --- | --- | --- |
| A | Event log + end-of-race story card (one caption over the results: lead changes, the comeback, the hits) | small | — |
| B | Threat graphics: held items of the karts in the shot; "shell locked on" and "star behind you" as shots and captions | small–medium | item reads (have most) |
| C | Acts: the director's weights change by act (wide in lap 1, duels in the middle, only human-order fights in the final lap, never cut away in the last 10 s) | small | — |
| D | Replay buffer in aurora + instant replays with pre-roll on the TV cell | large | aurora changes (the submodule's changes stay local: fork it properly first, MIT, keep credits) |
| E | Highlight reel after the finish | medium | D, A |
| F | Season memory: rivalries and revenge across races in a session | small | A |
| G | Second-monitor broadcast window | large | the renderer; benefits from D |
| H | Director cameras (lever B) | medium each | — |

**Recommended order:** A → C → B (cheap, and they change how the TV *thinks*), then D, which is the leap: it
turns the TV from "a camera that picks well" into "a broadcast that tells you what happened". Everything about
the film of the race grows out of D.

## Step A built: the event log and the story card (Dec 2, 2026)

- **Event log** (`g_tvEvents` in eight_view_mode.cpp, written by the director each race step):
  - every pass involving a human (who passed whom), and lead changes after the first 10 s (any racer);
  - blue shells fired, and blue-shell hits (the leader when the shell is gone);
  - Lakitu falls (from the `DoEnableRespawnAction` hook, any racer);
  - COMEBACK and DUEL storylines when the TV cuts to them;
  - plus each racer's worst place after the first 10 s.
  A 45 s test race logs 70–105 events.
- **Story card:** when the race stage becomes 4 (all humans finished), the event log becomes up to three cards,
  most telling first: COMEBACK (the human who rose the most from their worst place, 3+), TOP PASSER (most
  passes, 3+), SHELLS x*n* (over the human hit most), LEADS x*n* (more than one lead change), MOST FALLS (2+).
  Each card is the caption's title over that player's results row, 2 s each, because the race HUD stays only a
  few seconds after the finish. The cards are logged as `TV story: ...`.
- Card titles change every race, so they use a reusable custom-text slot (`EightViewDynamicMessage` in
  eight_view_menu.cpp) instead of a new entry each time.
- **Limit found:** the game's text drawing for the LIVE layout's text pane stops at 10 characters. Neither the
  nw4r string buffer (grown with `TextBox::AllocStringBuffer`, PAL 0x8007C3A0) nor the box width is the limit;
  it is the game's own per-pane text handling. So every title is 10 characters or fewer. A longer title needs
  that limit found (Text::PaneHandler) or a different layout.

**Next on the roadmap:** C (pacing by act), then B (threat graphics), then D (the replay buffer).

## Step C built: pacing by act (Dec 2, 2026)

The director (`DirectTvCamera`) knows the act from the leader's race completion and the lap count
(settings `+0x25` [I]; an unknown count means act 2 throughout), and logs each change (`TV director (t): act n`).
- **Act 1, the leader's first lap:** shots last at least 5 s, and THE PACK can come every 10 s with a higher score
  (a wide look while the field settles).
- **Act 2, the middle:** as before (cut on action, storylines, the pack every ~25 s).
- **Act 3, the leader's final lap:** as it starts the TV cuts to the leader with FINAL LAP. Fights between two
  humans count 1.5×, fights with a CPU 0.6×, and THE PACK and RUNAWAY are off: the final lap is about the
  humans' order.
- **The closing stretch** (the leader 85% round the final lap): shots last at least 15 s, the 15 s maximum is
  off, and only a NEW LEADER can cut.

Checked in a full 3-lap 5-player race: act 1 for the first 33 s, act 2 until 72 s, FINAL LAP at 72 s, then
DUELs between humans, and one held shot from 102 s through the finish.

**Next on the roadmap:** B (threat graphics: held items, shells locked on), then D (the replay buffer).

## Step B built: threats (Dec 2, 2026)

The director reads every racer's held item: `Item::Manager` (PAL 0x809C3618) `+0x14` points to one
`Item::Player` per racer (0x248 bytes each), whose inventory is at `+0x88` (+4 item id, +8 count). If the kart
behind in a fight holds something that will hit the kart ahead, the fight's score gets +1.5 and its caption
title is the weapon. This applies to fights with a human in them, as before. The weapons:

| Item | Id | Title |
| --- | --- | --- |
| red shell | 1 | RED SHELL |
| triple red shells | 17 | RED SHELL |
| star | 9 | STAR |
| Mega Mushroom | 11 | MEGA |
| Bullet Bill | 15 | BULLET |

A storyline (DUEL, COMEBACK) still takes the title when it applies. Checked with `MKW_EXP_GIVE=1,9`: the TV
opened on RED SHELL fights, e.g. "RED SHELL — 3rd Wario / 4th Mario" with Mario holding the shell.

**Not done yet:**
- Shells in flight towards a human: a red shell is a short flight and the kart nearest to it is first the
  thrower, so "INCOMING" needs the shell's target.
- Defensive items (a banana held behind the leader).
- An item icon next to the row (the game's item-window textures).

**Next on the roadmap:** D, the replay buffer.

## Step D built: the replay buffer and instant replays (Dec 2, 2026)

**In aurora** (`aurora-main`, the submodule; its changes stay local until it is forked properly, MIT, keeping
the credits):
- `lib/aurora.cpp` and `include/aurora/gfx.h` get two C functions:
  - `aurora_replay_set_capture(seconds)`: keep the last *seconds* of the game picture; 0 frees it.
  - `aurora_replay_show(secondsAgo, src rect, dst rect)`: for the frames from now on, draw a region of the
    picture from *secondsAgo* over a region of the picture; < 0 stops.
- **Capture:** on the render worker, once per game frame before the presents, at most 30 times a second
  (timestamped, so 30 and 60 fps races are alike). `presentSource` (the display copy) is drawn at half size,
  capped at 800 px wide, into a ring of render textures with the existing XFB copy pipeline. 4.5 s = 135 frames
  of 800×386, about 165 MB of video memory.
- **Playback:** the requested region of the newest frame at or before the asked moment is copied out of the
  ring (`CopyTextureToTexture`), then drawn with the same copy pipeline into the destination rectangle of the
  surface, after the game picture and before ImGui.

**In the runtime** (`RunReplay`, `MaybeScheduleReplay` in eight_view_mode.cpp):
- Capture runs while a race with a TV screen is on (stage 1–3).
- These events schedule a replay, at most one every 15 s and none in the first 2.5 s:
  - a blue shell landing on a player;
  - a player taking the lead;
  - a player falling.
- Half a second after the moment, the TV cell plays the 2 s around it (from 1.5 s before to 0.5 s after) at
  half speed, from **the player's own screen**. It fills the top 78% of the TV cell (the source is cropped the
  same way, which trims that player's rank and lap). Below it is the native caption: "REPLAY" over the player's
  row.
- Only players' moments are replayed. The TV cell's own past carries its tower and LIVE graphic burned in
  (seen in the first test), and a CPU's moment was on the TV live already.
- Removed on Dec 3, 2026 (with `MKW_EIGHT_VIEW_TV_REPLAY`): replays are re-simulated from recorded inputs
  ([29](29-race-replays.md)).

Checked in 5-player races with blue shells handed out: replays of a player being hit and of a player taking
the lead, at 60 fps with capture on.

**Next:**
- The highlight reel (E): the event log's top moments replayed back to back at the finish. It needs a longer
  buffer, or keeping only the marked seconds.
- Replays from the attacker's view as well as the victim's.
- A proper REPLAY wipe in and out.
