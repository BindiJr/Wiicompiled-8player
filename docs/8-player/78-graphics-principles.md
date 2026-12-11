# 78. Graphics principles: extend the game, don't replace it (Dec 10, 2026)

The rules every graphics change follows, written after the Clean-glow mistake. The guiding question: what
would Nintendo do for an HD re-release of Mario Kart Wii? Fix what the higher resolution reveals, and keep the
game's look.

## What went wrong with Clean glow

Doc 57 added two bloom options, and U3 (doc 77) made them the default as "Clean". On a bright course like DK
Summit, Clean washes the snow out to white. The causes:

1. **It replaced the game's math instead of extending it.** The game's bloom threshold is a ramp the course data
   sets (`TexThreshold`: glow starts at luma 0.19 and is full at 0.69 on the studied course, with its own tint).
   The soft threshold threw that ramp away for a fixed knee in linear light (luma 0.44), and the modern blur
   replaced the game's ring blurs with its own levels and a gain set by eye (0.6). Every course then glows by
   our numbers, not by its artist's.
2. **Night was guessed, not looked up.** G7's night racer lighting decides "night" by how bright the course's key
   light is (capped at a daylight level), not by which course is running. A bright day light and a night light
   can't be told apart that way on every course.
3. **A default changed after testing one course.** The bloom captures were of Moonview at night (doc 57). Snow,
   dusk and colourful courses were never captured before Clean became the default.
4. **It was judged by numbers, not by looking.** The luma tables (cap, ring, open road) improved, and nobody looked
   at DK Summit before it shipped. The user found it in a playtest.

## The rules

1. **Extend the game's own math and data; don't replace it.** Start from what the game computes (its threshold
   ramp, its blur radii, its course lights, its course id) and adjust it: scale, clamp, roll off. A new formula
   that ignores the course's numbers needs a strong reason, written in its doc.
2. **"Original" stays pixel-identical and always selectable.** Every look setting has an Original choice that
   draws exactly what the game draws (Visual-Check: identical), and it never goes away.
3. **No new graphics default without the course matrix plus pictures the user has seen.** Run
   `Launcher\Look-Matrix.ps1` (DK Summit, Moonview, Coconut Mall, Daisy Circuit at 1, 8 and 12 screens), look at
   every sheet yourself, then show the user the sheets. A default changes only after the user has seen them.
4. **Readability fixes may become defaults; new looks stay optional.** A change that helps players read the race
   (racers visible at night, HUD legible) can be the default once it passes rule 3. A change of style (a different
   glow, colour grade or atmosphere) stays a choice, off by default.
5. **Fix what high resolution reveals before adding new looks.** At 4x and above the Wii's shortcuts show: halos
   around cut-outs, clipped highlights, colour banding in skies and fades, shimmer on fences and distant edges,
   pop-in of objects and shadows. Those come first (backlog G13); new effects come after.
6. **Decide by course id, not by guessing from the picture.** When something should differ per course (night,
   snow, indoor), use the course id or the course's own data, not a brightness test.

## The course matrix (Look-Matrix.ps1)

```powershell
# a build against main (MergePlay on this PC), the same settings on both sides
.\Launcher\Look-Matrix.ps1 -ExeDir "$env:LOCALAPPDATA\Programs\WiiCompiled\<YourBuild>"
# a switch or config key against main's default
.\Launcher\Look-Matrix.ps1 -ExeDir <dir> -Switch MKW_GLOW=clean -BaseSwitch MKW_GLOW=original
.\Launcher\Look-Matrix.ps1 -ExeDir <dir> -Config video.bloom_strength=50
# on Mark (it compares with C:\mkw\test\main, built there by Remote-Build -Name main from main)
.\Launcher\Remote-Build.ps1 -Name w-<task> -Script Look-Matrix.ps1 -Env @{ MKW_LOOK_SWITCHES = 'MKW_GLOW=clean' } -Fetch C:\mkw\test\w-<task>-look -FetchTo D:\look
```

- **Courses:** DK Summit (bright snow), Moonview Highway (night), Coconut Mall (colourful, indoor), Daisy Circuit
  (dusk). `-Courses` adds others (koopa, luigi, rainbow, or an id like 0x0D).
- **Screens:** 1, 8 and 12 (`-Screens 1,4,8,12`). Each case is a deterministic headless boot race at native 60 with
  CPU racers, captured at race steps 900 and 2400 (`-Steps`).
- **Output** (`<build>-look` by default): `sheet-<course>.png` (main | candidate | changed pixels in red, one row per
  screen count and step), `summary.txt`, and the frames. Each row gives the share of changed pixels, the mean
  brightness (0-255) and the share of clipped pixels (a channel at 255, per mille): washing out shows as brightness
  and clipping going up.
- **Exit code** 0 when every frame matches main, so main against itself is a check of the matrix itself.
- 24 games, two at a time in the pass/fail slots: about 30 minutes on this PC.

## First runs (Dec 10, 2026)

See the end of this doc for the results of main against itself and of Glow Clean against Original.
