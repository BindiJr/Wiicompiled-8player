# 77. Settings audit: what every option does, where they clash, and a clearer F10 menu (U3)

**Status, checked Dec 10, 2026 (doc 79):** Built Dec 10 (see "What was built" near the end): the F10 menu is reorganized as proposed here. "No code changes yet" below was true when the audit was written.

Task U3 (Dec 10, 2026). The user asked: "many of our settings are seemingly contradictory or unintuitive, like we have two
bloom settings ... If you have base-game bloom off but bloom only on bloomy objects, does bloom still apply?"

This doc is the inventory (part 1), the problems (part 2) and a proposed menu (part 3, with a mockup) for the user's
OK. **No code changes yet.** Read from main at `412d3d89` (after G7, night racer lighting).

## The bloom question, answered from the code

**No. With "Disable bloom" ticked, no bloom is drawn at all, and the other three bloom options do nothing.**

- "Disable bloom" removes the game's bloom step before the game builds it. The game asks for its picture steps
  (`ScnRenderer::createPath`, a bit mask), and our filter takes bit `0x10` (bloom) out of that mask
  (`game_graphics_options.h`). The bloom object is never made, so its draw function (`DrawPathBloom::DrawImpl`) never
  runs.
- All the other bloom options work inside that draw function: strength scales its final pass (`gx_bloom.cpp`), and
  "only on real highlights" and "smoother blur" change how aurora redraws its glow texture (`bloom.cpp`). With bloom
  removed there is nothing for them to change.
- "Night racer lighting" has a bloom part too ("kept out of the bloom", the racer mask). With bloom off that part also
  does nothing. Its other part, the colour and strength of the light on the drivers, still applies.
- When it takes effect: "Disable bloom" applies when the next scene starts (the next menu or race), so ticking it
  mid-race changes nothing until then. The others apply at once.

A second overlap: **"Bloom strength: None" looks the same as "Disable bloom"** but works differently. With None, the
game still builds the glow every frame and then adds it at zero strength, so it costs the same GPU time as full bloom.
It does apply at once. Two controls give the same picture, at different costs and at different times.

## Part 1: Inventory

Each line gives the label, what it does in code, its default, and which other options it depends on. "Saved as" is
the `Config.toml` key. "At once" means the change shows on the next frame.

### Top bar

| Label | What it does | Default | Saved as | Depends on / clashes with |
|---|---|---|---|---|
| Resolution: Auto / 1x (Wii) / 1.5x / 2x / 3x / 4x / 6x / 8x | How large the game is drawn, as a multiple of the Wii's 640x528. Auto = the window's size. Shows the pixel size; one choice is marked "recommended" (about twice the window width) | 1x | `[video] resolution_multiplier` | 6x and 8x are greyed out while race frame interpolation is above 60 fps, and picking such a rate **silently drops 6x/8x to 4x** (`LimitResolutionForFrameRate`). Auto is not the same as "recommended" |
| Report problem (F8), Report on GitHub..., Hide (F10), X | Actions | | | |

### Graphics menu

| Label | What it does | Default | Saved as | Depends on / clashes with |
|---|---|---|---|---|
| Aspect ratio: 16:9 / 4:3 | The game's widescreen flag | 16:9 | `widescreen` | Applies at the next menu or race |
| Force aspect ratio | Black bars when the window has another shape | off | `force_aspect` | |
| Disable bloom | Removes the game's bloom step (above) | off (bloom on) | `disabled_post_processing_paths = 16` | Turns off all of the next three, plus the bloom part of night racer lighting. Applies at the next scene. Double negative |
| Bloom strength: Game's own / Half / None | Scales the glow's final pass to 100/50/0% | Game's own | `bloom_strength` | Needs bloom on. None = same look as Disable bloom, full cost |
| Bloom only on real highlights (soft threshold) | Aurora redraws the glow's source: only bright pixels glow, so the road and grass stop glowing | off | `bloom_soft_threshold` | Needs bloom on. Has no effect at strength None |
| Smoother bloom blur, sized to each screen | Aurora redraws the blur: tighter glow, the same share of each screen at 1 and 8 screens | off | `bloom_modern_blur` | Needs bloom on. Has no effect at strength None |
| Night racer lighting: Original / Balanced / Subtle | A preset (G7). Original: the game's look. Balanced: caps the course's warm key light on drivers and makes it neutral white, and keeps racers out of the bloom. Subtle: dimmer, nearly grey, soft light-map highlights, also out of the bloom | Balanced | `night_racer_lighting` (old `racer_light` is mapped to it) | Despite the name, the "out of the bloom" part and Subtle's soft highlights apply on **every** course. The key-light cap is at a daylight level, so it only changes night courses. The bloom part needs bloom on |
| Display mode: Windowed / Borderless / Exclusive | Window type. Exclusive picks the display refresh closest to 60 Hz or the interpolation target | Windowed | `display_mode` | Exclusive's refresh follows frame interpolation |
| Race frame interpolation (experimental): Off / 120-360 FPS | Aurora makes in-between frames during races (off on menus since B31) | Off | `frame_interpolation_fps` | Can be overridden in races with 3+ screens (next row). Above 60 it greys out 6x/8x resolution. Above the monitor's refresh with VSync off, an "uneven pacing" warning shows. Also used for Exclusive fullscreen's refresh |
| Split-screen frame rate (3+ screens): Auto / Native 60 / 60 (30 interpolated) / 30 (game default) | Races with 3 or more screens. Auto moves between native 60, 30 interpolated to 60, and plain 30 as the PC keeps up | not set = Auto for 5-12 players, **30 for 3-4** | `split_screen_frame_rate` | **Overrides race frame interpolation.** At "30" (and Auto's 30 step) interpolation is forced **off**. At "60i" it is raised to at least 60. With the default, a 3-4 player race ignores a 240 FPS interpolation choice |
| MetalFX spatial upscaling (Mac only) | Apple upscaler | off | `metalfx_spatial_upscaling` | Only works when the resolution is below the window size |
| Disable copy filter | Turns off the Wii's vertical blur on screen copies (its anti-flicker filter) | **on** (filter off) | `disable_copy_filter` | Double negative; on is the sharper picture |
| Skip draws while shaders compile | Instead of freezing while a new shader compiles, aurora leaves that object out for a few frames | on | `skip_unready_pipelines` | Jargon. Off = hitches the first time things appear |
| VSync | Waits for the monitor's refresh | off | `vsync` | Interacts with interpolation (pacing warning above) |
| Anti-aliasing: Off / 2x / 4x / 8x MSAA | Smooths edges | Off (the hint recommends 4x) | `msaa` | **Silently turns off** "Softer shadow edges" and "Shadows fade on walls" (both skip MSAA, doc 55); their labels say "(not with MSAA)", but they stay clickable |
| Sharper textures (16x anisotropic filtering) | Sharper floors at an angle | on | `force_anisotropy` | |
| Per-pixel lighting | Smoother shading on karts and characters | off | `per_pixel_lighting` | |
| Softer shadow edges (not with MSAA) | Blurs the inside of shadow edges | off | `shadow_soft_edges` | Needs MSAA off |
| Shadows fade out instead of popping | Kart shadows fade with distance and height | off | `shadow_fade` | |
| Shadows fade on walls (not with MSAA) | Shadows fade where they fall on steep surfaces | off | `shadow_wall_fade` | Needs MSAA off |
| Show FPS | Frame counter top right | on | `show_fps` | Locked on (greyed) while the debug overlay is on |
| Low-latency input (may stutter on slower PCs) | Reads input just before each frame (about 10 ms less lag) | off | `late_tick_start` | |
| Advanced debug overlay (only with `debug_options = true`) | Frame-time graphs and renderer stats | off | `debug_overlay` | Forces Show FPS on |
| Graphics API: ... | Read-only line | | `graphics_api` (file only) | |

### 8 players menu

| Label | What it does | Default | Saved as | Depends on / clashes with |
|---|---|---|---|---|
| Six-screen layout for 5-6 players | 3x2 grid for 5-6 players (spare screen = TV view at 5). Off: 4x2 with chase cameras | on | `[eight_player] six_screen` | `MKW_EIGHT_VIEW_SIX` overrides |
| Battle for 5-8 players | 8-player screens in Balloon Battle and Coin Runners | on | `battle` | |
| Race HUD size: 85 / 100 / 120 / 140% | Item box, lap and place size **at any player count** | 100% | `hud_size` | Not an 8-player-only setting |
| HUD tuning (debug, not saved) | Live sliders for the HUD layout | | | A developer tool in a player menu |
| Solo testing: CPUs play players 2-8 | Test mode: other players join and pick by themselves, and the CPU drives them | off | `solo_testing` | A test tool; the label says 2-8 but it now covers 12 players. Shows a warning banner while on |
| Drive as player | Which player you drive in solo testing | 1 | `solo_player` | Needs solo testing on (greyed otherwise) |
| Unlock everything | All cups, courses, characters and vehicles, without changing the save | off | `[game] unlock_all` | Not an 8-player setting |

### Controller settings menu

| Label | What it does | Default | Depends on |
|---|---|---|---|
| Player 1-12 rows: device picker (controller, keyboard and mouse, None) | Which device plays as which player | auto | |
| Customize keys / Customize buttons / Advanced: Dolphin expressions / Import from Dolphin | Mapping per player | game layout | |
| Shake to trick + Sensitivity | Motion tricks on controllers with a gyro | off | Sensitivity needs Shake on (not greyed now) |
| Right bumper does tricks | R as a trick button | off | |
| Controller setup wizard list | Set up unknown controllers | | |
| Wii Remote setup: Pair a Wii Remote, Look for Wii Remotes automatically, Sensor bar, Pointer sensitivity, **Use Wii Remotes** | Bluetooth pairing and pointer | Use: off | The on/off switch comes **last**, under the options it controls, and those stay active while it is off. Needs a restart |
| Controller vibration | Rumble on/off | on | |
| Older controllers (DirectInput) | Old DirectInput pads | off | Needs a restart |
| Controller connection: Measure each controller's connection | Diagnostic numbers | off | A diagnostic tool |
| Wireless-friendly rumble (fewer rumble messages) | Sends rumble less often for Bluetooth | | Under "connection", away from "Controller vibration"; does nothing with vibration off |

### Audio menu

| Label | What it does | Default | Depends on |
|---|---|---|---|
| Master, Music, Sound Effects, UI, Voices | Volumes | 100% | |
| Mute + Mute shortcut | Mute, with a hotkey (`\`) | off | |
| Mix audio on a worker thread | Performance: mixes sound off the game thread | on | Jargon |
| Mute game music while external media is playing | Spotify etc. pauses the game music | off | Shows status text |

### Config.toml only (no menu)

| Key | What it does | Default |
|---|---|---|
| `[video] graphics_api` | auto / d3d12 / vulkan (Windows) | auto |
| `[video] gx_worker` | Renderer on its own thread | on |
| `[video] window_x/y/width/height` | Window position and size, saved automatically | |
| `[video] texture_replacements`, `texture_dumps` | Texture packs and dumping | off |
| `[video] debug_options` | Shows the debug overlay checkbox | off |
| `[video] racer_light` | Old pre-G7 racer light bits, mapped to `night_racer_lighting` | |
| `[eight_player] spectator_screens`, `spectator_pads` | Old 2-4 player spectator screens (menu rows removed Dec 6); still read by the split-screen frame rate default | off |
| `[controller] steam_input_override`, `steam_input_app_id` | Steam Input handling (Steam takes the Switch player lights while on) | |
| `[controller] wii_speaker_volume`, `wii_rumble` | Wii Remote speaker and rumble | |
| `[network] enabled`, `[discord] enabled / client_id` | Online and Discord presence | on |
| `[paths] nand_root, dvd_root, retro_rewind_root, overlay_roots` | Where the game files are | |

## Part 2: Problems

### Contradictions (an option does nothing because of another one)

1. **"Disable bloom" switches off three or four other options without saying so** (strength, highlights only, smoother
   blur, the bloom part of night racer lighting). Nothing greys out.
2. **"Bloom strength: None" and "Disable bloom" give the same picture.** None costs full GPU time; Disable applies
   only at the next scene.
3. **"Highlights only" and "Smoother blur" do nothing at strength None.**
4. **Anti-aliasing switches off two shadow options.** "Softer shadow edges" and "Shadows fade on walls" stay ticked
   and clickable but are skipped with MSAA. The anti-aliasing hint recommends 4x, which is exactly the setting that
   turns them off.
5. **Split-screen frame rate overrides race frame interpolation.** With the default (30 for 3-4 players) or Auto's
   30 step, interpolation is forced off. Someone who picks 240 FPS sees no change in a 3-4 player race, and nothing in
   the menu says why.
6. **Frame interpolation above 60 changes the resolution** (6x/8x become 4x) with no message.
7. **Wii Remote options work while "Use Wii Remotes" is off**, and the on/off switch is last.
8. **"Wireless-friendly rumble" does nothing with "Controller vibration" off**, and the two are in different places.
9. **Motion "Sensitivity" stays active with "Shake to trick" off.**

### Overlaps (two or more controls doing parts of one job)

- **Bloom:** four controls (disable, strength, highlights only, smoother blur) plus part of a fifth (night racer
  lighting's "out of the bloom") for one question: "how much glow, and what kind?"
- **Night racer lighting vs bloom:** the "racers out of the bloom" part is a bloom setting inside a lighting preset,
  and it applies on day courses too.
- **Frame rate:** four places: race frame interpolation, split-screen frame rate, VSync, and Exclusive fullscreen's
  refresh, plus low-latency input. Only the debug overlay shows which one wins.
- **Resolution:** in the top bar, apart from the rest of the picture settings. "Auto" vs "recommended" differ, and
  anti-aliasing is a second way to smooth edges, in another menu.
- **Shadows:** three separate checkboxes for "make shadows look better", two of them tied to MSAA.

### Jargon labels

"soft threshold", "MSAA", "16x anisotropic filtering", "Per-pixel lighting", "copy filter" (and as a double
negative), "Skip draws while shaders compile", "VSync", "Mix audio on a worker thread", "DirectInput", "Dolphin
expressions", "Race frame interpolation", "60 (30 interpolated)", "Applied when the next scene renderer is created".

### Options in the wrong place, or that should be hidden

- **Developer and test tools in player menus:** Solo testing, Drive as player, HUD tuning, Measure each controller's
  connection. At an event, a curious player can turn on solo testing, and then the CPU drives players 2-8.
- **Not 8-player settings, but in the 8 players menu:** Race HUD size (any player count), Unlock everything.
- **Performance switches nobody should touch:** Skip draws while shaders compile, Mix audio on a worker thread,
  Disable copy filter.
- **Stale text:** "Solo testing: CPUs play players 2-8" (it covers up to 12).

## Part 3: Proposal

### Principles

1. **One question, one control.** Where several knobs answer one question (how much glow? how smooth are shadows?
   how fast in split screen?), use one choice list with named steps, and put the separate knobs under Advanced.
2. **An option that does nothing is greyed out, with the reason**: "Needs Glow on", "Not with anti-aliasing".
3. **Plain names, with one hint line each.** The technical name goes in the hint, in brackets, for people who know it.
4. **The top bar is for players; tools move down.** Test tools go to a "Testing" menu shown only with
   `debug_options = true` (like the debug overlay today).
5. **Say when a change applies** when it isn't at once: "From the next race", "After a restart".
6. **Nothing is lost.** Every current option is still reachable (under Advanced if needed), and every saved
   `Config.toml` value keeps meaning the same thing.

### The new bar

```
 WiiCompiled | Picture | Frame rate | Players | Controllers | Audio: 100% | Report problem (F8) ...  Hide (F10)  X
```

- **Picture** = today's Resolution and Graphics, minus the frame-rate options.
- **Frame rate** = interpolation, split-screen rate, VSync, low latency, and the FPS readout.
- **Players** = today's "8 players", minus the test tools, plus Unlock everything (the menu's name now covers 2-12).
- **Testing** (only with `debug_options = true`): solo testing, drive as player, HUD tuning, connection
  measurement, debug overlay.

### Mockup: Picture

```
 Picture ───────────────────────────────────────────────────────────────
  Sharpness        [ 3x (1920x1584)  recommended ▾]
                   Higher is sharper and costs more. Split screen shares it.
  Smooth edges     [ 4x ▾]       Off / 2x / 4x / 8x
                   Removes jagged edges and shimmer on floors.  (MSAA)
  Screen shape     [ 16:9 ▾]     [x] Black bars if the window is another shape
  Window           [ Borderless fullscreen ▾]

 ── Look ───────────────────────────────────────────────────────────────
  Glow             [ Clean ▾]     Off / Original / Soft / Clean
                   The halo around bright things.
                   Original: the game's.  Soft: half as strong.
                   Clean: only real highlights glow, in a tighter halo.
  Racers at night  [ Balanced ▾]  Original / Balanced / Subtle
                   How drivers are lit on night courses.
                   Original: the game's warm orange.  Balanced: moonlit white.
                   Subtle: dimmer still.
  Shadows          [ Smooth ▾]    Original / Smooth
                   Smooth: shadows fade out instead of popping, and soften.
  [x] Sharper floors and walls at an angle            (16x anisotropic)
  [ ] Smoother shading on karts and drivers           (per-pixel lighting)

  ▸ Advanced picture
      Glow strength        [ 100% ▾]              (greyed: "Needs Glow on")
      [ ] Only real highlights glow                (greyed: "Needs Glow on")
      [ ] Tighter glow, sized to each screen       (greyed: "Needs Glow on")
      [x] Keep racers out of the glow              (greyed: "Needs Glow on")
      [ ] Shadow edges blurred    (greyed with AA: "Not with smooth edges")
      [ ] Shadows fade on walls   (greyed with AA: "Not with smooth edges")
      [x] Shadows fade with distance
      [ ] The Wii's slight vertical blur           (copy filter; off = sharper)
      [x] Hide new objects until ready (no hitch)  (skip draws while shaders compile)
      MetalFX (Mac)
      Graphics API: Direct3D 12
```

How the presets map to today's keys, so old configs keep working:

| Glow | `disabled_post_processing_paths` | `bloom_strength` | `bloom_soft_threshold` | `bloom_modern_blur` |
|---|---|---|---|---|
| Off | 16 (bloom removed: saves its cost) | | | |
| Original | 0 | 100 | off | off |
| Soft | 0 | 50 | off | off |
| Clean | 0 | 100 | on | on |
| Custom (shown when the Advanced values match none) | as set | as set | as set | as set |

- "Strength None" goes away as its own choice: Glow Off covers it and saves the work. (`bloom_strength = 0` in an old
  config reads as Off.)
- "Keep racers out of the glow" moves from the night lighting preset to the Glow group, since it is a glow setting
  and applies on every course. Racers at night keeps the light colour and strength only. If the user prefers G7's
  one-choice preset, the alternative is to keep it there and grey that part out when Glow is Off.
- Glow Off should apply at once, not at the next scene. Until it can, its hint says "From the next race".

| Shadows | `shadow_fade` | `shadow_soft_edges` | `shadow_wall_fade` |
|---|---|---|---|
| Original | off | off | off |
| Smooth | on | on (skipped with AA) | on (skipped with AA) |
| Custom | as set | as set | as set |

### Mockup: Frame rate

```
 Frame rate ────────────────────────────────────────────────────────────
  Races with 1-2 screens
    Smooth motion      [ 240 fps ▾]   Off / 120 / 180 / 240 / 300 / 360
                       Adds in-between frames so motion looks smoother.
                       Your monitor: 240 Hz. Above that, pick VSync off.
  Races with 3-12 screens
    Frame rate         [ Auto ▾]      Auto / 60 / 60 smoothed / 30
                       Auto: 60 while this PC keeps up, else 30 smoothed to 60,
                       else 30. At 30, smooth motion is off.
                       Smooth motion above applies here only at "60".
  [ ] Wait for the monitor (VSync)   Even frame pacing; may add a little lag.
  [ ] Lower input lag (about 10 ms)  Turn off if you see stutter.
  [x] Show FPS
```

- The interplay is written next to the controls instead of found by surprise. The "3-12 screens" hint changes
  with the choice (for example "Smooth motion is off at 30").
- When smooth motion above 60 limits Sharpness to 4x, the Picture menu says so on the greyed 6x/8x rows ("Not with
  smooth motion above 60 fps"). Picking such a rate shows a one-line note instead of changing the resolution
  silently.
- Today's split-screen default is 30 for 3-4 players and Auto for 5-12. A decision for the user: make it Auto for
  every split-screen race.

### Mockup: Players

```
 Players ───────────────────────────────────────────────────────────────
  Race HUD size        [ 100% ▾]   Item box, lap and place, any player count.
  [x] 5-6 players on six screens   Off: the 8-screen grid with spare TV views.
  [x] Battle with 5-8 players
  [ ] Unlock everything            Your save isn't changed.
```

### Mockup: Controllers and Audio (small changes)

```
 Controllers ───────────────────────────────────────────────────────────
  Player 1  [ Xbox Controller ▾]   Ready to play.
    ▸ Customize buttons      ▸ Tricks: [ ] Right bumper  [ ] Shake  Sensitivity (greyed: "Needs Shake on")
  ...
  [x] Vibration
      [ ] Fewer rumble messages (for wireless)        (greyed: "Needs Vibration on")
  ▸ Wii Remotes
      [ ] Use Wii Remotes   (restart)                 <- first, controls the rest
      Pair a Wii Remote / Look automatically / Sensor bar / Pointer   (greyed: "Needs Use Wii Remotes on")
  ▸ Advanced
      [ ] Older controllers (DirectInput)  (restart)
      Dolphin expressions, Import from Dolphin

 Audio ─────────────────────────────────────────────────────────────────
  Master / Music / Sound effects / Menus (UI) / Voices,  Mute  (shortcut: \)
  [ ] Pause game music while other music plays
  ▸ Advanced:  [x] Mix sound on its own thread (smoother on most PCs)
```

### What moves to Testing (shown only with `debug_options = true`)

Solo testing (relabelled "CPUs play the other players"), Drive as player, HUD tuning, Measure each controller's
connection, Advanced debug overlay. The solo testing banner stays, so a setting left on is still seen.

## Decisions for the user

1. **Glow as one choice** (Off / Original / Soft / Clean), with the separate knobs under Advanced? Which should be the
   default: Original (today) or Clean?
2. **"Keep racers out of the glow"**: move it into the Glow group (the proposal), or keep it in Racers at night and grey
   that part out when Glow is off?
3. **Split-screen frame rate default:** Auto for every split-screen race, or keep 30 for 3-4 players?
4. **Test tools** (solo testing, HUD tuning) hidden behind `debug_options`: OK for event PCs?

## How it would be built (after the OK)

- One worker owns `settings_overlay.cpp` for the round (it is a shared file). Mostly layout, labels, greying and the
  two preset lists. The keys stay the same, plus no new key, or at most a `glow` key if a preset name is wanted in
  the file.
- Small code changes: make Glow Off apply at once (today: next scene); read `bloom_strength = 0` as Off; note instead
  of silent drop for 6x/8x.
- Check: the F10 menu can't be captured headless (the overlay isn't in frame captures), so a desktop screenshot or the
  user's playtest is the check, plus M8 for safety.

## What was built (Dec 10, 2026, branch `w/settings-menu`)

The user approved the proposal with these answers: Glow as one choice, default **Clean**; "Keep racers out of the glow"
moves into the Glow group; split-screen frame rate **Auto** for every split-screen race; test tools in a **Testing**
menu shown only with `debug_options` (and while solo testing is on, so it can be turned off).

- **Bar:** Picture | Frame rate | Players | Controllers | Audio | (Testing) | Report problem ... The top-bar
  Resolution menu is now "Sharpness" in Picture.
- **Glow** (`settings_overlay.cpp`, `runtime_config.h`): Off / Original / Soft / Clean, Custom when the Advanced
  values match none. The keys are unchanged. **Default: Original** (`bloom_soft_threshold` and `bloom_modern_blur` off
  when a config never set them). Clean was the default from this merge until later on Dec 10, when the course matrix
  (doc 78) showed it washing out DK Summit and turning karts cyan; the conductor set it back to Original
  (`w/glow-default-original`). A config that saved Clean keeps it. `bloom_strength = 0` reads as Off. Off applies at once: the bloom hook
  draws the glow at zero while the bloom step is removed (`gx_bloom.cpp` Strength), and the step itself goes at the
  next scene. Turning it back on shows from the next menu or race (the hint says so).
- **Racer mask** is its own key, `[video] bloom_racer_mask`. When it is missing, it follows what the old setting did:
  `night_racer_lighting` Balanced or Subtle = on, Original = off; an old `racer_light` uses its bit 4; on by default.
  The night presets no longer set it (`kNightPresets`: Balanced 4 -> 0, Subtle 5 -> 1).
- **Shadows:** Original / Smooth / Custom. Soft edges and wall fade are greyed with "not with Smooth edges" when
  MSAA is on.
- **Frame rate menu:** the hints say how smooth motion and the split-screen rate combine, and show the monitor's
  refresh rate. Picking smooth motion above 60 with 6x/8x still lowers the sharpness to 4x, but now a note says so
  in both menus. The 6x/8x rows say "(not with smooth motion above 60 fps)".
- **Split-screen default:** Auto for every split-screen race (`split_screen_experiment.cpp`; 3-4 players were plain 30).
- **Controllers:** "Use Wii Remotes" comes first and greys out the rest while off. The wireless rumble option sits
  under "Controller vibration" and is greyed while vibration is off. DirectInput is under Advanced. Measuring the
  connection moved to Testing.
- **Audio:** "Sound effects", "Menu sounds", "Mute game music while other music plays"; the mix-thread switch is
  under Advanced.
- **Test switch:** `MKW_GLOW=off|original|soft|clean|game` (game = original without the racer mask). The night
  readability captures' `GAME` bloom now sets `MKW_GLOW=original`.
- **Visual-Check baselines:** clean settings draw Original glow again (as before U3); only builds from the Clean-default
  window (Dec 10) differ, and `-ExtraEnv @{ MKW_GLOW = 'original' }` compares across it.
