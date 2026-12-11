# 22. A TV director for the spare screen (ideas, Dec 1, 2026)

**Status, checked Dec 10, 2026 (doc 79):** Built and in the game: the camera director and the tower (the sections dated Dec 2-3 below are headed "built"). The older status paragraph below predates that.

Part of the [8-player research notes](README.md). It follows [21. Six-screen layout](21-six-screen-layout.md),
where 5- and 7-player races get a spare "TV" screen.

**Status:** the recommended first step (ideas 1–3) is written: `DirectTvCamera` in
[eight_view_mode.cpp](../../runtime/src/hle/eight_view_mode.cpp), on by default with `MKW_EIGHT_VIEW_SIX=1`;
`MKW_EIGHT_VIEW_TV_DIRECTOR=0` brings back the 10 s rotation. It compiles. It has not been built into the game or
playtested yet. Each cut is logged as `TV director (<time> s): ...` with its reason.

**Timing tower (wilder idea 5), Dec 2:** drawn by the runtime's overlay over the TV cell (`DrawTvBoard` in
[settings_overlay.cpp](../../runtime/src/settings_overlay.cpp)), from a snapshot that `UpdateTvBoard` in
eight_view_mode.cpp builds each race step ([eight_view_tv_board.h](../../runtime/src/hle/eight_view_tv_board.h)).
It only reads the game. It shows:
- a red header (GRID, LAP x/y, FINAL LAP, FINISH) and one row per racer: position, player colour, `P3` and a
  three-letter character code (CPUs: code only), and the interval to the kart ahead in seconds (completion gap ÷
  the kart's smoothed speed), `+1 LAP`, `LEADER` or `FIN`. The row the TV camera follows is white.
- a LIVE bug in the top right.
- a lower third at each new shot, sliding in for ~4.5 s: "BATTLE FOR 3RD / P5 BOW CHASING P2 LUI +0.4s" for a
  director fight cut, or "P2 MAR / RUNNING 4TH" (and "FINAL LAP") for a solo shot.

[I] to check in the playtest: the lap count byte (settings `+0x25`, community layout), the character-id order
behind the codes, and that the cell rectangle matches with "force aspect" on. It also draws over the pause menu,
since nothing hides it there yet.

**Native tower, Dec 2 (replaces the ImGui tower when built).** The tower is now made of the game's own results
rows (`CtrlRaceResult`, `result/ctrl/ResultVS.brctr`): "1st"–"12th", character face, name in the game's font,
and the player-coloured bar (players 5–8 recoloured by the existing results-row code). Checked in a 5-player test
race: every human row matches that player's HUD position. How it is built (eight_view_mode.cpp, search
`BuildTower`):
- `RaceHUD::GetCtrlRaceBaseCount` (PAL `0x80857B08`) returns 12 more, so `RaceHUD::OnInit` sizes the page's
  control group for them. After `InitCtrlRaceBase` the 12 rows are built as `GPVSLeaderboardUpdate::OnInit`
  builds them: `new(408)`, `LayoutUIControl::__ct`, the `CtrlRaceResult` vtable (PAL `0x808D3EE8`), row number at
  `+372` (picks the layout variant), then `Page::AddControl` and the virtual `Load` (vtable `+60`).
- Their depth is set to the HUD's (UIControl position z `-150`; the results page uses `+50`).
- Each race step `FillTower` calls `CtrlRaceResult::Fill(row, position, racer)` and `FillName(row, racer)`
  (PAL `0x807F5FEC`, `0x807F52F4`), only when a row's racer changes, since `Fill` restarts the row's highlight.
- `DrawSharedHud` draws them in an extra pass clipped to the TV cell (the page is drawn once per cell with only
  that cell's controls visible; the TV cell had none, so at first the rows were drawn nowhere). A row's root pane is
  the whole 640×480 layout and the rows sit at y +187 … −187. They are scaled to 70% of the cell height from 5%
  below its top, left-aligned. `TrimTowerRow` keeps only position, face and name: the bar panes are shortened,
  and time and points are hidden. The position is fixed: X 0.02, Y 0.05, H 0.64 of the cell (the
  `MKW_EIGHT_VIEW_TV_TOWER_X/_Y/_H` tuning switches were removed on Dec 3, and `MKW_EIGHT_VIEW_TV_TOWER` on Dec 11: the tower
  comes and goes with `MKW_EIGHT_VIEW_TV_GRAPHICS`).

**Native LIVE, Dec 2.** The TV cell's "LIVE" is the game's own `CtrlRaceLive` from Live View (online
spectating): `LiveViewHUD::GetEnabledCtrlRaceBases` is `0x20A`, and bit `0x200` makes `InitCtrlRaceBase` build it
(`new(408)`, `LayoutUIControl::__ct`, vtable, `Page::AddControl`, `initLayout` at vtable `+80`: loads
`game_image/Live.brctr`, one text pane `menu_text` 220×52 at the screen's top left, message 1337). The bit isn't
switched on, because the same bit also builds `CtrlRaceLiveMessage`, which shows message 1338/1339 with the online
room's player count (`RKNetController`), not whose view is on screen. So `BuildTower` builds `CtrlRaceLive` alone, the
way `InitCtrlRaceBase` does. Its vtable has no entry in guest_versions.inc. It is taken as `CtrlRaceLiveMessage`'s
(PAL `0x808D3CC8`) + 0x54 (USA `0x808D532C`), and used only if its `initLayout` is 0x88 bytes before the message
control's, as in both PAL and USA (logged "CtrlRaceLive vtable … found"). It is drawn with the tower rows, in the TV
cell's top-right corner at 10% of the cell height (fixed; the `MKW_EIGHT_VIEW_TV_LIVE_SCALE` switch was removed on Dec 11). The ImGui LIVE bug is drawn
only when it isn't built.

**Native lower third, Dec 2.** At each new shot, the bottom left of the TV cell slides in, holds ~4.5 s and slides
out:
- A title in the "LIVE" text's style, from a second `CtrlRaceLive`: BATTLE for a fight, LEADER, FINAL LAP or
  ON BOARD for a solo shot.
- Under it, one or two more `CtrlRaceResult` rows: the karts in the shot, ahead first, with their live
  positions.

The title text comes from the runtime's custom messages (eight_view_menu.cpp, styled after message 1337), with a
twist. The race HUD's text path (`Text::PaneHandler::GetBMGInfo`, USA `0x805C23F0`) treats a negative BMG index
as "not found" and hides the pane, and the menus' custom-text index has bit 31 set. Texts asked for through
`EightViewCustomMessage` therefore get ids `+0x8000` and a positive index tag (`0x20000000`); the menus' texts are
unchanged. The overlay draws nothing on the TV cell any more when all the game controls are built.

**Fixes from the playtest:** the tower bars stopped before long names: rows are now trimmed at +60 instead of −20,
and the separator line keeps its left anchor. The rows played the results screen's appear sounds off screen at
the race start: `CtrlRaceResult::Load` sets `UIControl::SetSoundIds(0xDF, 0xE0)`, and every control we build is
now set to −1, like the HUD's own.

**Today:** `RotateTvCamera` ([eight_view_mode.cpp](../../runtime/src/hle/eight_view_mode.cpp)) copies MKWii's
3-player 4th screen. Every 600 race steps (10 s) it writes the next human's racer index into the TV screen's
`RaceCamera +0x9C`, and the game's `AutoCameraMoverRace` films that kart with the course's fixed cameras
(KMP `CAME`). It is fair but blind: it can show player 2 alone in last place while players 4 and 5 swap the lead.

**Goal:** make that screen feel like a sports broadcast. F1 TV cuts to the closest fight for a position, the
leader on the last lap, and incidents. Tour de France coverage stays on the group where something is happening
and uses wide shots to show the gaps.

## The key point: we only need to choose *who*

The game already acts as the camera crew. The automatic camera picks which course camera to use from where the
followed kart is (the course's camera areas point to `CAME` entries; [I] from the KMP format, the mover's
choice is not traced yet). So changing `+0x9C` gives a real cut to whichever camera covers that kart, and the
shots are the ones the course designers made for the replay/TV view. The director only has to decide **which racer**
to follow and **when** to switch. That fits the project rule. `+0x9C` is the field the game's own 3-player
rotation (USA `0x8059E3F8`) changes, and `RotateTvCamera` already writes it mid-race. No game function sees made-up
data.

## Data available (per race step, all cheap)

| Signal | Where | Status |
| --- | --- | --- |
| Position of each racer | `RaceinfoPlayer +0x20` (u8) | [V] used by `RaceMgr_UpdateLocalPlayerParams` |
| Racer in each position | `Raceinfo +0x18` (racer id per position) | [V] note 13 |
| Lap | `RaceinfoPlayer +0x26` (u8) | [V] note 13, audio code |
| Finished | `RaceinfoPlayer +0x38` bit `0x2` | [V] `RaceinfoPlayer::Finished()` |
| Race stage (intro, countdown, race, finished) | `Raceinfo +0x28` | [V] |
| Distance along the race (for gaps) | `RaceinfoPlayer +0xC` (f32) = lap (s16 `+0x24`) + lap fraction; `+0x10` its maximum | [V] written by `RaceinfoPlayer::Update` (USA `0x805307BC`) |
| Lakitu respawn starts | `Lakitu::Manager::DoEnableRespawnAction` (PAL `0x8071E734`, already hooked) | [V] hook exists |
| Item hit | `Kart::Collision::CheckItemCollision` (`0x8056D72C`) or the kart's damage state | [I] which flag to read |
| Blue shell in flight and its target | item object list (`ItemObjKouraAo`), target racer | [I] not traced |
| Human or CPU | `hudPlayerIds[0..N)` | [V] |
| Lap count of the race | Racedata settings | [I] field to confirm |

Computing all of this is about 12 racers × 4 reads per step, so it costs nothing next to the frame.

## Making the TV graphics look like the game's own (Dec 2, plan)

The first tower is ImGui (the runtime's settings font, flat rectangles). It works, but it doesn't look like Mario
Kart. How the game's HUD is made:

- **NW4R layouts.** Every HUD element is a `LayoutUIControl` loaded from a `.brctr` (control description)
  that names a `.brlyt` (panes: pictures, text boxes, windows) and `.brlan` animations, from `Scene/UI/Race.szs`.
  `Pages::RaceHUD::InitCtrlRaceBase` builds the controls the page's `GetEnabledCtrlRaceBases` bitmask asks for
  (VS multi `0x87C`, docs/8-player/24).
- **Fonts** are BRFNT bitmap fonts in `Scene/UI/Font.szs`: `tt_kart_font_rodan_ntlg_pro_b` (the bold rounded HUD
  and menu font), `kart_kanji_font`, `indicator_font`, and the number fonts `mario_font_number_red/blue`. Text
  goes through the BMG message system (`LayoutUIControl::SetMessage`). The runtime can already inject custom
  messages (eight_view_menu.cpp "custom texts").
- **Numbers** in the race HUD (rank, lap, times) are textures (`tt_*.tpl`), not font text.

What the game already has that fits a broadcast:

| Game control | Files in Race.szs | Use on the TV cell |
| --- | --- | --- |
| `CtrlRaceLive` | `game_image/ctrl/Live.brctr`, `blyt/live.brlyt` | the game's own **LIVE** graphic from online spectating (Live View) |
| `CtrlRaceLiveMessage` | `LiveMessage.brctr`, `live_message.brlyt` | Live View's caption (whose view is shown); a native lower third |
| `CtrlRaceResult` | `result/ctrl/ResultVS.brctr` | the results-screen row: position, character face, name, player-coloured highlight, time. 12 of them, scaled into the cell, are a native timing tower; the time field can show the interval |
| `Pages::LiveViewHUD` | (page) | its `GetEnabledCtrlRaceBases` mask says which bits build Live/LiveMessage |
| `chara_name`, `character_64x64_common` | `game_image/blyt` | name plate and character face, if a smaller row than `ResultVS` is wanted |

**Native route (recommended):**
1. Read `LiveViewHUD::GetEnabledCtrlRaceBases` (PAL `0x806335B0`) to find the Live bits, and OR them into the VS
   multi mask in a race with a TV screen. The game then builds `CtrlRaceLive` and `CtrlRaceLiveMessage` itself.
   Place them in the TV cell with the existing per-cell placement (`DrawSharedHud` / root-pane move). Find what
   `CtrlRaceLiveMessage::onUpdate` (PAL `0x807EFB90`) reads for "whose view"; it is presumably Live View's
   watched player. Give it the TV camera's racer.
2. The tower: build 12 `CtrlRaceResult` rows on the race HUD page (as `GPVSLeaderboardUpdate::OnInit` does on
   the results page) and refill them every few frames with `CtrlRaceResult::Fill` / `FillName` /
   `FillFinishTime` from the standings. The results row hooks (colour remap for players 5–8) already exist.
   Risks: row size (they are made for a full screen, so need a scale of about 0.35 in a 3×2 cell), HUD heap
   memory for 12 more controls, and the rows' slide-in animations.
3. Keep ImGui only for what has no game control, drawn in the game's font: convert
   `tt_kart_font_rodan_ntlg_pro_b.brfnt` (RFNT glyph sheets + width/char-map blocks) into an ImGui font atlas
   at startup.

**Hybrid route (cheaper, close but not exact):** keep the ImGui drawing, but load the game's BRFNT font and a
few textures (character faces, the rounded window frame) into ImGui, and copy the HUD's colours and outlines.
About a third of the work, no game-side risk, and it never quite matches the game's animations.

## Ideas, ranked (value ÷ cost)

### 1. Battle for position: follow the closest fight (high value, low cost)
Use the race-completion gap between neighbouring positions (`Raceinfo +0x18` order). Score each pair `k, k+1`
with at least one human in it by how close they are (for example, gap under ~0.02 lap is a battle). Follow the
**chasing** kart: the fixed cameras usually show the kart ahead in the same shot, which is the F1 "attacker"
framing. Battles between two humans count double. A CPU can be followed only when a human is next to it in the
fight.
*Needs:* positions, completion float (one offset to confirm). *Cost:* about 60 lines in `RotateTvCamera`.

### 2. Shot timing rules (high value, trivial cost; needed by every other idea)
- **Minimum shot 4 s** (240 steps): no cut sooner unless there is a top-priority event (idea 4).
- **Maximum shot 15 s**: then cut to the next-best target even if the current one is still interesting.
- **Hysteresis:** switch only if the new target's score beats the current one by a margin, so the camera
  doesn't flicker between two equally close fights.
- The game's own cuts between course cameras happen on top of ours. That is fine, and it is what the 3-player
  mode does too.

### 3. Airtime fairness (high value for a party game, trivial cost)
F1 can ignore a back-marker for an hour; a living room can't. Each human's score gains a bonus that grows with
time since they were last on the TV screen, so everyone appears within about 45 s even if nothing happens around them.
With no battles at all, this turns back into today's rotation.
*Needs:* nothing new.

### 4. Final lap and finish (high value, low cost)
On the leader's final lap (lap = lap count), raise the leader's score, plus anyone in a battle for first. When a
human is a few seconds from the line (completion close to the lap count), stay on them through the finish line.
Afterwards the auto camera keeps filming the finished kart; cut away after about 3 s.
*Needs:* lap, lap count, completion, finished flag.

### 5. Blue shell incoming (high drama, medium cost)
This is the one event we can see coming. While a blue shell is in flight, cut to its target (usually the leader)
and hold until the hit. Viewers get the explosion live, without a replay.
*Needs:* walk the item object list for the blue shell and read its target ([I]: find the struct). Takes
priority over the minimum shot length.

### 6. Pack shot (Tour de France "group"), medium value, low cost
Group racers by completion gaps (a gap over ~0.05 lap splits the groups). If no battle qualifies, follow the
middle kart of the group with the most humans. The fixed course cameras are often wide, so a pack in one shot
looks like a helicopter shot. For a lone breakaway leader with a big gap, a short "leader alone" shot every
so often works like the moto cam on the breakaway.
*Needs:* completion only.

### 7. Incidents: item hits and Lakitu (low–medium value)
A hit lasts about a second. By the time we cut, it is over, and there is no replay buffer (idea 10). Use these
as **cut-away** signals instead: a racer being carried by Lakitu is a dull shot, so lower their score while the
respawn runs. A hit on a racer who was already on screen can extend the shot by ~2 s for the recovery. The Lakitu
hook already exists. Item hits need a flag to read ([I]).

### 8. Caption: "P3 vs P4", "FINAL LAP", "LEADER" (medium value, medium cost)
A small line at the top of the TV cell. Two ways to do it:
- **Runtime overlay** (as `settings_overlay.cpp` draws): easy, but it looks like the port, not the game, and has
  to follow the cell rectangle from `Grid`.
- **A game text control** in the TV cell (the TV screen has no per-player controls today, note 21): it looks
  native but needs a layout and message entries. Much more work.
Start with the overlay and player colours (note 11), for example "P4 ▸ P5" in the two players' colours. It
carries no game data, so it doesn't conflict with the project rule.

### 9. Onboard / chase shots (medium value, uncertain cost)
Mix in a few seconds of the normal chase camera, like an F1 onboard. The game decides automatic or chase
through the Racedata helper (PAL `0x80531FC8`, already hooked). `RaceCamera::Update` calls it, but only on one branch
(USA `0x805977BC`), so it may not be asked every frame. The camera may also keep its mover once built. **Spike
first:** flip the hook's answer for the TV screen mid-race and see whether the screen switches cleanly. If it
does, a battle shot can alternate between the course camera and the attacker's chase camera. It is still the
game's code with a consistent answer ("this screen is now a player's view"), but check the other readers of that
helper, such as HUD and sound, before relying on it.

### 10. Incident replays (low feasibility)
VS races keep no replay buffer. Only time-trial ghosts record input. A replay would need our own recording of
kart transforms and a second renderer pass that feeds the game state it didn't produce, which goes against the
project rule. **Not recommended.** Idea 5 (seeing the blue shell coming) gets most of the effect.

## Suggested director loop (per race step)

```
if stage != race: keep today's behaviour (start on player 1)
score every candidate racer:
    battle(1) + final lap(4) + fairness(3) + pack(6) − Lakitu(7)
    top priority: blue-shell target(5), human about to finish(4)
if top-priority target differs and the shot is ≥ 1 s old → cut
else if shot ≥ 4 s and best beats current by margin, or shot ≥ 15 s → cut to best
write the racer index to the TV camera's +0x9C (as today)
```

Keep `MKW_EIGHT_VIEW_TV_DIRECTOR=0` to fall back to the plain 10 s rotation. Log each cut with its reason
(`"TV: P4 (battle for 3rd with P5, gap 0.01 lap)"`) so a playtest can be read afterwards.

## Recommended first step

Ideas **1 + 2 + 3** together, only in `RotateTvCamera`:
1. Confirm the race-completion float's offset in `RaceinfoPlayer` (read it next to `+0x20` and `+0x26` in a test
   race log), and add it to `guest_types.h` with the source.
2. Replace the fixed 600-step counter with the scoring above, using only position, lap, finished and completion.
3. Shot rules: minimum 4 s, maximum 15 s, hysteresis margin. Each cut and its reason goes to the log.

This needs no new hooks, no new game structs beyond one float, and no HUD work, and it falls back to the current
behaviour when nothing is close. Then add the final lap (4), the caption overlay (8), and the blue-shell watch (5),
in that order. Do the chase-camera spike (9) separately whenever someone is in the camera code.

## Open questions
- How does `AutoCameraMoverRace` pick its `CAME`? If it holds a shot for a minimum time, our cut may land in
  the middle of one of its shots. Check if cuts look abrupt.
- Should the TV screen ever follow only CPUs (for example a CPU-only fight for the lead)? The proposal says no; it
  stays on humans or a human's opponent.
- Some courses have few `CAME` entries (note 21). There the racer choice matters even more, since it is the only
  thing that changes the shot.

## Wilder ideas: how broadcasters actually get you into the race (Dec 2, 2026)

A brainstorm. Nothing below is built. Each idea says which **lever** it pulls. The four levers, from most
faithful to the game to least:

- **A. Course data.** Add `CAME`/`AREA` entries to the loaded KMP so the game's own `AutoCameraMoverRace` films
  new shots. This is fully within the project rule: the game gets consistent data and runs its own code.
  The KMP camera types ([I], community KMP docs) already cover a broadcast kit: fixed camera looking at the kart
  (`FixSearch`), camera moving along a path looking at the kart (`PathSearch`, a dolly or crane), `KartFollow`,
  `KartPathFollow`, and zoom from/to (`zoomStart`/`zoomEnd`, so a camera can push in).
- **B. Our own camera mover for the TV screen.** After the game's mover runs, the runtime writes the TV camera's
  position, target and field of view. Only rendering, culling and the sound listener read a camera, so if we
  write it before the view is built, every reader sees one consistent camera. This opens up any shot, but it is
  our code choosing the shot rather than the game's.
- **C. The renderer** (aurora / `gx_copy.cpp`). Copy, hold or blend pixels that were already rendered:
  picture-in-picture, replays from a video buffer, post effects on the TV cell. It never touches game state.
- **D. Extra hidden views.** Note 05 measured an extra scene draw at about 0.5 ms, and note 07 leaves about 12 ms
  spare. A hidden screen that renders a camera nobody sees live (a broadcaster's "ISO" feed) is affordable.

### Tier 1: biggest effect for the work

1. **Onboard replays from the players' own screens (C).** Every player's chase camera is already rendered every
   frame. Keep a ring buffer of the last ~4 s of the full framebuffer at reduced resolution (about 180 MB of video
   memory at half resolution and 30 fps; less at 15 fps or quarter resolution). When something happens
   (blue-shell hit, a lead change, a fall, a photo finish), the TV cell plays back that player's cell from the
   buffer at half speed, with a "REPLAY" label and a wipe in and out. This gives instant replays without
   re-simulating anything, and the slow motion is real because those frames exist. The director already knows
   *when* (ideas 4–7 above).
2. **Battle split (C).** In a fight between two humans, the TV cell shows both players' live onboard views side by
   side (copies of their own cells) with the interval between them: the F1 "battle for P3" split. It costs almost
   nothing, because the pixels already exist.
3. **Generated trackside cameras (A).** Courses have few `CAME` entries, but every course has an enemy route
   (`ENPT`) and item route (`ITPT`). At course load, generate a camera kit from the route's shape:
   - **Apex cams:** a fixed camera low and outside each sharp corner (where the route's curvature peaks), with a
     narrow field of view, like the long-lens corner shot.
   - **Crane over the start/finish:** a `PathSearch` path rising over the line.
   - **Helicopter:** a path 100+ units above the route, slightly behind the pack, wide field of view.
   - Camera areas (`AREA` type 0) chained along the route so the game cuts between them on its own.
   A per-course override file lets someone hand-tune the best courses later. This is the most "real broadcast"
   lever that still lets the game do the filming.
4. **Rear-facing onboard (game feature).** The kart camera already has a look-back view (the button that shows
   what's behind you; [I]: find the flag). On a fight, show the defender's look-back view so the attacker fills
   the frame: the classic F1 rear onboard.
5. **Timing graphics (overlay).** An F1-style timing tower down one side of the TV cell (positions, names in
   player colours, interval to the kart ahead from the completion gap ÷ speed), a "FASTEST LAP" flag, and a
   lower third on every cut ("P4 ▸ P5 · gap 0.3 s") that slides in.

### Tier 2: cinema

6. **Our own camera moves (B).** These need lever B, but each is a small piece of maths once it exists:
   - **Two-shot:** aim at the midpoint of attacker and defender and pull back until both are in frame.
   - **Dolly zoom ("vertigo"):** when a blue shell locks on the leader, the camera tracks back while the field of
     view narrows. One second, extremely dramatic.
   - **Whip pan between cuts:** a 6-frame motion-blurred pan instead of a hard cut. This needs lever C too.
   - **Drone FPV:** a follow camera with lag, roll into turns and a lifted horizon. It looks great on jumps.
   - **Orbit on the winner:** a slow 360° around the winner after the finish line.
   - **Jump cam:** on a big ramp (kart airborne at speed), cut to a low wide shot from below the landing.
7. **Opening titles (A or game).** During the intro and countdown, the TV cell runs the course's own opening
   flyover cameras (`OP_*` `CAME` types, the 1-player intro), then a low grid shot at "lights out", with a title
   card overlay: course name, lap count, the grid in player colours.
8. **Lens and film look on the TV cell only (C).** Letterbox to 2.39:1 during replays, a vignette, a hint of
   grain, light chromatic aberration on fast cuts, a "LIVE" bug and a clock. The game's own depth of field
   (note 02) could give a rack-focus from attacker to defender, if it can be turned on for one screen [I].
9. **Freeze-frame finish (C).** When the winner crosses the line, hold that TV frame for 1.5 s with the result
   stamped on it ("P1 · Player 3"), then cut to the orbit. Holding a frame also *saves* that frame's render.
10. **Predictive director.** Broadcasters cut *before* the overtake. Use closing speed (completion gained per
    second, attacker vs defender) to predict a pass a few seconds out and cut early. Watch homing items (red and
    blue shells), Bullet Bill, a star or mega plowing into a pack, lightning (a wide shot of everyone shrinking).

### Tier 3: out of the box

11. **ISO feeds for replays of anything (D).** One or two hidden views always running a wide trackside camera on
    the hottest fight, recorded into the replay buffer, never shown live. Replays then show *both* the onboard
    and the trackside angle ("let's see that again from the apex camera"). About 0.5 ms per hidden view, if the
    screen-count work allows a screen that isn't in the grid.
12. **Broadcast window (D + renderer).** A second OS window (or an output OBS can capture) that shows only the TV
    feed at full resolution, for a second monitor or a stream. The most expensive idea: a full-resolution view on
    top of 8.
13. **Director's cut takeover.** When every human has finished, all cells merge into one full-screen broadcast:
    the remaining CPUs, the podium, and a highlights reel of the race's top-scored moments from the replay buffer.
14. **Player-called cameras.** Anyone can "call" the TV to themselves once per race with a button combo. It adds
    banter.
15. **Sound for the TV shot.** Duck the music for a beat on a big cut, a whoosh on whip pans, a short "REPLAY"
    sting. The audio already has per-screen listeners (note 10); the TV cell's could follow the TV camera, mixed
    in quietly.

### Suggested order
1. Timing graphics and lower thirds (5): the TV cell reads as a broadcast at once, and it's all overlay.
2. Battle split (2): live pixels only, no buffering.
3. Replay buffer (1): the moment people will cheer for. Needs a video-memory ring buffer in aurora; start with the
   full framebuffer at quarter resolution.
4. Generated trackside cameras (3): needs the KMP structs in memory, but it is the cleanest lever and improves
   every shot the game already makes.
5. Lever B (our own camera mover) only when the shots above leave a clear gap; it is where the project rule bends
   most.

## The compact tower (Dec 2)

Twelve solid rows were distracting (user playtest). On TV the tower tells the story; it isn't a scoreboard.
Every player already sees their own place on their own screen. So, like F1's graphics:
- **Compact most of the time:** 1st–3rd, a small gap, then the karts in the TV shot.
- **The full order when it matters:** on the grid and during the countdown, the first 10 s of the race, 6 s
  each time the leader starts a lap, and after the finish.
- **Motion:** rows glide to their slots and fade in and out over 12 steps.
- **Opacity:** the tower is drawn at 82% (pane alpha of each row's root; the layouts already pass alpha to their
  children); the caption stays solid.

Code: `LayoutTower` (slots, fades) and the row branch of `DrawSharedHud`. The opacity is fixed at
0.82 (`MKW_EIGHT_VIEW_TV_TOWER_FULL` and `_OPACITY` were removed on Dec 3). Checked in a 5-player race: full order at the
start and at a new lap, compact in between.

**Still to try:** desaturating the CPU rows. The game's pre-race grid list looks paler than the results screen;
the results-row recolour code (`RecolourResultRow`) could blend a CPU row's materials toward grey the same way
it tints the rows of players 5–8.

## Making the camera more dynamic: the next round (Dec 2)

The director chooses *who*; the course cameras choose *how*. Today the "how" is the weak part: whatever `CAME`
entry covers that kart, often a slow or distant shot. Ideas, the boldest first:

1. **The camera has a point of view, not a schedule.** Real directors don't rotate, they follow a story. Give
   the director "storylines" that last a whole lap or more: *the comeback* (a human who was last and is
   climbing), *the duel* (two humans swapping places twice in 30 s), *the runaway leader*. A storyline raises
   those karts' scores for as long as it is alive, and the caption names it ("COMEBACK", "DUEL", "RUNAWAY").
   It is cheap (positions over time) and makes the TV feel like it understands the race.
2. **Cut on action, not on a timer.** Cut the instant something happens: an overtake (positions swap), a hit, a
   boost pad, a big jump. Editors cut on movement because the eye forgives a cut during motion. The game
   tells us all of these: position changes, item hits (`CheckItemCollision`), the kart's jump/trick state. A
   cut timed to an overtake is the difference between "camera switched" and "TV".
3. **Our own camera rig, one shot at a time (lever B).** Not a free camera: three or four shots done well.
   - *Low tracking shot:* a camera beside the track at kart height, panning with the kart as it passes,
     placed from the enemy route at the next straight. It is the classic motorsport shot and the course
     cameras don't have it.
   - *The pass cam:* while an overtake is predicted (closing speed), frame both karts from slightly
     ahead and above, the attacker growing in the frame.
   - *The helicopter for lap 1:* high, slow and wide over the whole field until the pack spreads.
   - *The finish-line still:* a fixed camera on the line for the winner, then a slow push-in.
   Each is a position plus a look-at point computed from the route and the karts, written to the TV camera
   after the game's mover. Only the TV screen's render, culling and listener read it (see lever B above).
4. **Replays from the players' own screens** (Tier 1 idea 1 above) are still the single biggest step, and the
   cut-on-action events are exactly what would trigger them.
5. **The TV cell as a picture-in-picture "director's monitor":** during a fight, a small inset in the corner
   shows the attacker's own screen (already drawn: a copy of their cell), like F1's onboard inset.
6. **Sound follows the cut:** when the TV cuts to a fight, briefly lift that pair's engine sounds in the mix;
   on a big hit, a 1-frame duck. It costs almost nothing, and sound sells a cut more than picture.
7. **Weather-report honesty:** when nothing is happening, say so in style. A wide shot with the caption
   "GAP TO LEADER 4.2s" counting live. Silence is a choice; the camera should look calm, not lost.

**Recommended next step:** cut on action (idea 2) plus storylines (idea 1). Both are director-only (no camera
code, no renderer), they use data we already read, and they change how the TV *feels* more than any new shot
type. After that, lever B with just the low tracking shot.

## Cut on action, storylines, the pack, the blue shell (Dec 2, built)

All in `DirectTvCamera`; each cut is logged as `TV director (<time> s): <STORY>, racer a with racer b`.

- **Cut on action.** An overtake is detected as a kart up one place, with the kart it passed now right behind
  it (the two swapped), and it counts only when a human is involved. A new leader, or a pass between two humans,
  cuts after 2 s of the current shot; other passes wait 4 s (bot packs swap constantly). If the two karts already
  on screen swap, there is no cut, only a new caption word. No events in the first 10 s.
- **Storylines** (they add to a shot's score and name its caption): COMEBACK, a human up 3+ places in 20 s;
  DUEL, two humans who swapped places twice in 30 s (a pass between duellists is titled DUEL); RUNAWAY, a human
  leader 0.12 lap clear.
- **THE PACK.** About every 25 s, when nothing scores higher: the middle kart of the biggest group (karts within
  0.02 lap of each other, at least 4), so the course camera frames a crowd. The caption shows the title alone.
  This is the "zoom out" we can do without our own camera. A real helicopter shot needs lever B (camera
  position and field of view).
- **BLUE SHELL.** `Item::Manager` holder 5 is the blue shell (`+20` = out, checked with `MKW_EXP_GIVE=7`).
  While one flies, the TV follows the kart nearest to the shell (its ClipInfo position against the karts',
  re-picked every 0.75 s). The shot hops up the field with the shell until it reaches the leader, and the
  caption shows that kart and the leader. After the shell is gone, the leader is held 2.5 s for the hit. It
  beats every other shot. Seen once with a natural blue shell (it hopped racer 3 → 1 → 2); a re-cut-every-frame
  bug from that run is fixed but not re-tested on a real shell.

**Tower:** rows now snap into one seamless stack: no gliding, no gap, rows that leave go at once and only
arrivals fade in (user playtest: mid-change rows were misaligned and unevenly spaced).

**Found on the way:** handing out blue shells with `MKW_EXP_GIVE=7` hangs the 8-player game, in 3×2 and in 4×2,
with or without the TV features; green shells don't, and a single natural blue shell didn't. A separate session
("Blue shell hangs 8-player races") is investigating.

## Item moments, arbitration, and never getting stuck (Dec 3, built)

From the user's playtest:
- the camera sat on one bumped human for minutes while nobody else moved;
- "which items should be interesting enough for the camera to switch to" (Mega Mushroom included);
- "a way to decide which ones should win out over each other ... stick to its choices but also be open to
  changing."

### Why it got stuck
Two holes in the old rules (`DirectTvCamera`, eight_view_mode.cpp):
1. **The closing stretch never ended.** It is the leader's last 15% of the race, and it turns off the 15 s max
   shot (only a new leader cuts). It was computed from the leader's race completion, which stays past the line
   after the leader finishes. So for the rest of the race, however long, the max shot never fired.
2. **Only humans are candidates.** Shots are fights with a human in them, or a human alone. When the other humans
   have finished (or sit idle), a bumped or stuck human is the only candidate left, and nothing ever beats it.

### Fixes
- The closing stretch lasts only while the leader is still racing.
- The max shot always applies: 15 s, or 30 s in the closing stretch.
- **The fallback ladder,** used when no other shot exists at the max shot:
  1. the closest fight still racing (CPUs too);
  2. else the best-placed racing kart;
  3. else the best-placed kart at all (the winner, after the finish).
- **Parked karts score less.** A racer that moved less than 0.004 lap in 3 s is "still": its solo shot scores 1
  less, and a fight between two still karts scores 30%. A stalled start or an idle player no longer looks like
  a close fight.

### Item moments
Use = the racer's inventory count going down (`Item::Player` +0x88). Lightning takes everyone else's items, so
losses in the 1.5 s after a Lightning are not uses.

| Item | Shot | Score (human / CPU user) | Held |
| --- | --- | --- | --- |
| Bullet Bill | the user, riding through the field | 6 / 3.5 | 7 s |
| Mega Mushroom | the user | 5.5 / 3.5 | 8 s |
| Star | the user | 5 / 3 | 7 s |
| Lightning | the user if human, else the best-placed human (shrunk) | 5 | 4 s |
| Blooper, POW | the user if human, else the best-placed human (hit) | 3 | 3 s |
| Red shell (single or triple) at the kart ahead | the target, with the thrower | 4 (only with a human in it) | 2.5 s |
| Bob-omb | the thrower | 2.5 (only with a human in it) | 2.5 s |
| Blue shell | (already) the kart nearest the shell, then the leader | must-show | while it flies + 2.5 s |

Not yet (needs the kart's damage state, not found yet): "a hit on a human" as its own moment. Item hits show up
today through the red shell and Bob-omb shots and through the places lost.

### Arbitration: which moment wins, and how the director commits
Every candidate shot has a **tier** (what may interrupt what) and a **score** (rank within a tier):

| Tier | Shots | Interrupts |
| --- | --- | --- |
| 3 must-show | blue shell, new leader, final lap | anything lower, after 1 s (the blue shell at once) |
| 2 moment | item moments, passes with a human, a duel pass | tiers 0–1 after 2 s (4 s for a pass with one human); another moment only after 3 s of it and at 1.5× its score |
| 1 story | fights, storylines (comeback, duel, runaway), threats, the pack | by score, with commitment (below) |
| 0 filler | a human for airtime, the fallback ladder | by score, with commitment |

- **Commitment.** A story or filler challenger needs the min shot (4 s; 5 s in lap 1; 15 s in the closing stretch)
  and a score above the current shot's by a margin that shrinks as the shot ages: 2.0 at the min shot, down to
  0.25 at the max shot. Early in a shot, the director sticks with its choice; later, it's more and more open to
  something better.
- **Moments expire.** A moment is tier 2 only while it lasts (an item's hold, 4 s for a pass). After that, it
  counts as an ordinary story shot and can be replaced the normal way.
- **No ping-pong.** After cutting away from a racer, the director can't come back to them with a story or filler
  shot for 6 s (moments and must-shows still can).
- **The max shot** (15 s, 30 s closing) takes the best other shot whatever it is, or the fallback ladder.

### Tests (Dec 3)
A traced, headless 3-lap race with 12 racers (5 players, 6-screen):
- **Idle and stalled case:** player 5's pad was idle the whole race. Racers 1–4 were CPU-driven by the test boot
  but still count as humans for the director.
- **Items:** every racer got a Bullet, Mega, Star and Lightning in turn (`MKW_EXP_GIVE=15,11,9,8`).
- **Long finish:** no early end, so the race went on ~3½ minutes after every CPU finished, with only the parked
  player 5 still "racing".

The cut log was checked with `MKW_RACE_TRACE=1`, which now also logs every cut, not just the first 80.

| Build | Longest shot | What happened |
| --- | --- | --- |
| before (expected from the code) | for good | after the leader finished, "closing" never ended; only player 5 was a candidate |
| fixes only | 15 s | stuck case gone. A moment could still be cut by an equal one after 2 s, and the idle player was re-picked every other shot |
| fixes + arbitration (final) | **15 s** | no moment cut short by an equal one; after the finish the fallback rotated through player 5, the winner and second place; FINAL LAP waits 1 s instead of cutting 0.3 s after a cut |

Item cuts in the final run:
- Bullet ×4, Mega ×3, Star ×2, Lightning ×1, a red shell at a human ×1, Blooper ×1;
- plus the blue shell, which hops kart to kart about every 0.75 s as it climbs, by design.

No crash. Still to try in a real playtest: whether 15 s is the right max for a finished race, and whether the
blue shell's hops should be slower.

## Real racing, red shells on impact, typed structures (Dec 3, second round)

User playtest (6-screen, 5 players, "nothing happening"):
- the director thought idle players were a pack or a fight and held on them;
- "if someone or two players are just messing around, that's not interesting";
- it cut to red shells that the course ate before they hit;
- "even highlighting Bloopers is just dumb";
- a red shell should get a cut only "when it knows it's about to hit, or follow it on its arc".

### Active racing
A kart is **active** when its progress over the last 3 s is at least half the field's median. Idle,
wandering, stuck or reversing karts fall below that.
- **Fights** need both karts active (two parked or dawdling players side by side aren't a fight).
- **The pack** splits at any inactive kart, so idle players never form a group.
- **A human's solo shot** scores 1 less while they aren't active (it used to be only when completely still).

The field's median adapts to the course and the class, so no speed constant is tuned per track.

### Red shell: on impact, not on the throw
No cut when a red shell leaves someone's inventory. Instead, every red-shell object (item holder 1) is tracked
each step:
- **Moving:** pooled shells don't move, so a shell that moves is flying.
- **Closing:** the director tracks the nearest racing kart and the distance to it.
- **Cut:** when the shell has under 1 s to impact at its closing speed, and the target or a kart next to it in
  the order is human. The cut is a moment (tier 2), on the target, captioned RED SHELL, held 2.5 s.

A shell the course eats never gets near a kart, so it never cuts.

The first test showed one more case: triple red shells circle their owner, the owner is always the nearest kart, and
the wobble of that distance looked like a shell closing in (cuts 2 s into the race). So a shell must get nearer to
the same kart for **10 steps in a row, by at least 500 units**, before it can fire. Each firing logs its numbers
(`red shell closing on racer N: … units away, … a step, … steps from …`). In the retest (12 racers, everyone
given triple red shells), 29 approaches were detected, at 18–55 units a step over 10–62 steps from 700–3,200
units away, and 9 became cuts (the rest had no human in them, or a higher moment was on). Following the shell along its arc (as the blue
shell does) is the other option the user mentioned. It's not built: the impact cut shows the payoff without
following shells that go nowhere.

### Dropped
- **Blooper and POW** are no longer moments. Lightning stays (everyone shrinks; the camera shows the user or the
  best-placed human).

### Typed structures (docs/8-player/27)
`DirectTvCamera`, `WriteTvRacer`, `RotateTvCamera` and all of `race_determinism.cpp` now go through `mkw::`
views. Added to `mkw/guest_types.h`, each with its evidence, and checked in `guest_types_check.cpp`:
- **`RaceinfoPlayer`:** `Completion`, `Position`, `Lap`.
- **`Raceinfo`:** `FrameCounter`.
- **Input:** `input::ControllerHolder` (vtable, current and previous input) and `input::RaceInputState` (the 20
  bytes ghosts record, every field named).
- **Items:**
  - `item::Player` (inventory id and count), with `item::Manager::PlayerFor`;
  - `ObjHolder::OutCount` and `ObjHolder::Get`, `item::Object::PositionAddress`;
  - item ids and holder indexes.
- **Culling:** `ClipInfo::PositionPointer`.
- **Cameras:** `RaceCamera::Racer` and `RaceCameraMgr`.
- **OS and random:** `os::Thread` (stack and list links), and `Random` (state and seed).
