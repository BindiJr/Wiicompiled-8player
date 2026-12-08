# 57. Bloom: how the game draws it, and gentler settings (Dec 8, 2026)

The user finds Mario Kart Wii's bloom looks like vaseline smeared on the screen, worse in split screen, and
asked for an in-between that keeps what the game is going for. This page first studies how the game draws
bloom, then adds three Graphics settings, each off by default and the same on every screen.

## How the game draws bloom

The bloom is `EGG::DrawPathBloom` (PAL `DrawImpl` `8021ccc0`, USA `8021cc20`). Its settings come from the
course's post-effect file and are refreshed each frame by `DrawPathBloom::CalcImpl` (PAL `8021ca44`).
`DrawImpl` runs per screen, once for each of three passes:

| Pass | What it does |
|---|---|
| 0 | builds the glow texture: threshold, ring blurs, combine (all in a corner of the EFB, then copied out) |
| 1 | releases the screen capture taken in pass 0 |
| 2 | draws the glow texture over the whole screen with the course's tint, strength and blend mode |

Read from the translated code (`DrawImpl`, `PostEffectBlur::Draw` / `SetupTevStages`, `TexThreshold::drawSetup`):

<!-- STUDY-TABLE -->

## Settings

<!-- SETTINGS -->
