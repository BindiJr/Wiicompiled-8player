# 82. HD remaster pass (G13): what high resolution shows

Date: Dec 11, 2026. Study only, no code yet.

**Rule (doc 78).** Extend the game's own maths and data. Original stays pixel-identical. Nothing becomes a default
without the course matrix and pictures the user has seen.

## How it was looked at

- **Look-Matrix on the second PC:** DK Summit, Moonview Highway, Coconut Mall and Daisy Circuit, at 1, 8 and 12
  screens, steps 900 and 2400.
- **Two sides, same build:** the base side at `resolution_multiplier = 1` (892x456 frames), the other side at 4
  (3570x1824).
- **Look:** Original, the default.
- **Pictures** (notes folder `g13/`): `g13-artefacts-1x-vs-4x.png`, with each crop at 1x (enlarged) beside the same
  crop at 4x.

**What stills can't show.** Shimmer and pop-in are motion artefacts. The stills show their cause (hard cutout edges,
sub-pixel detail); judging them needs short frame runs (next step).

## Ranking (most visible first)

| # | Artefact | Where | 1 screen | 8 screens | 12 screens |
|---|---|---|---|---|---|
| 1 | **Cutout edges stay jagged at any resolution.** Fences, trusses, foliage and decal outlines are alpha-tested (TEV alpha compare, aurora `discard`), and MSAA doesn't smooth them, so they show stair-steps at 4x and shimmer in motion. | Moonview bridge truss, DK Summit snow trees and icicle fence, car taillight outlines; any course with fences or trees | high | high (distant fences become sub-pixel lattices) | highest (small cells) |
| 2 | **Low-resolution textures magnified.** Decals and signs are 16-64 texels, so at 4x a taillight is a soft blob with a stair-stepped rim. | Moonview traffic, signs, Coconut Mall shop fronts | high | low | low |
| 3 | **Dither and banding in texture gradients.** Wii textures (RGB565 / RGB5A3) store gradients as a speckled dither; at 4x it reads as grain on walls and skies. | Daisy Circuit walls, sky gradients | medium | low | low |
| 4 | **(Retracted, see the end.)** **Bloom looks different at each resolution.** At 1x, DK Summit's Original glow is visibly cyan; at 4x it is faint. The glow textures follow the render size, but the game's thresholds and ring sizes were set for 1x. | DK Summit and other bloomed courses | medium | medium | medium |
| 5 | Hard-clipped highlights | — | not seen in these frames (G7's cap covers the night racers) | | |
| 6 | Object and shadow pop-in | — | needs frame runs; doc 06 already keeps karts in low detail at any distance | | |

## Proposed fixes for the top 3 (each behind a setting, off = Original pixel-identical)

### 1. Smooth cutouts (alpha to coverage)

**What it does.** With MSAA on, a draw whose alpha compare is a plain threshold (`GREATER` / `GEQUAL` with one
reference, alpha op off), and which doesn't blend, gets alpha-to-coverage instead of `discard`.

**How.**
- The shader outputs a sharpened alpha: `clamp((a - ref) / max(fwidth(a), 1e-4) + 0.5, 0, 1)`, so the edge is one
  pixel wide at every resolution.
- The pipeline turns `alphaToCoverageEnabled` on.
- The game's own threshold (`ref`) is the 50% point, so shapes don't grow or shrink.

**Without MSAA:** unchanged.

**Cost:** none beyond MSAA.

**Risks:**
- Draws that use alpha compare for effects other than cutouts; the plain-threshold test excludes most of them.
- Depth writes on partial coverage.

**Check:** the course matrix with MSAA 4x, plus a short frame run on Moonview's bridge and DK Summit's trees for
shimmer.

### 2. Sharper magnification of small textures

A per-pixel filter for magnified world textures only (not the UI), sampled when one texel covers more than about 2
pixels. Two options:

- **(a)** A cubic (Catmull-Rom) sample in place of bilinear. Cheap, and edges read crisper.
- **(b)** The texture replacement packs aurora already loads (`texture_replacement.cpp`), for hand-picked decals.
  Data, not maths, so it's a content task.

**Visible:** at 1-4 screens only. **Suggestion:** (a) as an option, measured at 1 screen.

### 3. Smoothed texture dither (deband on decode)

**What it does.** When a 16-bit texture (RGB565 / RGB5A3) is decoded to RGBA8, a small edge-preserving smoothing
fills in the dither of slow gradients and leaves real edges alone. It runs once per texture at load, with no cost per
frame.

**Risk:** fine detail that looks like dither (noise textures).

**Check:** the course matrix at 1 screen, with the changed pixels shown.

## Next steps

1. Prototype fix 1, since it helps at every screen count, then the course matrix with MSAA 4x.
2. Short frame runs, about 30 consecutive frames, on the Moonview bridge and DK Summit's trees: shimmer before and
   after.
3. Item 4 (bloom at each resolution) is a follow-up for doc 57: scale the glow's ring radii with the resolution so 4x
   looks like 1x.
## Prototype 1 result: smooth cutouts (Dec 11, 2026)

**What was built.** `AURORA_SMOOTH_CUTOUTS=1` (aurora `aurora_set_smooth_cutouts`).
- **Which draws:** plain alpha-threshold draws. A compare that can't fail counts as "always", so MKW's own cutouts,
  `GEQUAL 128 AND LEQUAL 255`, qualify. They qualify without blending, or blended with a mid-range reference (16-240).
- **What it does:** with MSAA on, the alpha past the game's reference, in screen-space steps (`fwidth`), sets an MSAA
  `sample_mask` in place of `discard`.
- **Off:** unchanged.

**Results.** One build, smooth cutouts off against on (Look-Matrix `MKW_LOOK_BASE=self`):

| Run | Pixels changed | Flicker change |
|---|---|---|
| Course matrix: 4x resolution, MSAA 4x, 4 courses at 1/8/12 screens | 0.1-5% (all at cutout edges); brightness unchanged | — |
| 16 consecutive frames at 4x, 1 screen: Moonview bridge truss / DK Summit trees | — | -0.9% / -0.3% |
| 16 consecutive frames at 12 screens, 1x, MSAA 4x: Moonview / DK Summit | 0.35% | -0.25% / -0.33% |

Flicker is measured on luma, each frame against the mean of its neighbours. Sheet: notes `g13/g13-smooth-cutouts.png`.
Up close the edges are slightly softer; the car taillights' stair-steps are baked into their texture and don't change.

**Verdict: not worth a setting.**
- MKW's cutout textures are mostly near-binary alpha, so the band where alpha crosses the threshold is about one pixel
  wide.
- MSAA plus the higher render size already hides most of it.
- The shimmer in motion comes from sub-pixel geometry and texture detail, not from the alpha threshold.

Left on branch w/hd-remaster, unmerged in effect: the switch is off and there is no setting. Look-Matrix gained
`MKW_LOOK_BASE=self`, `MKW_LOOK_COURSES` / `SCREENS` / `STEPS` (ranges) and a fix for two config items in one section.

**Next:** finding 4. Original's glow depends on the render size: DK Summit's cyan glow, tuned at 1x, fades at 4x.
## Finding 4 retracted: the glow does not depend on render size (Dec 11, 2026)

**The finding was a comparison error.** The study's 1x side was Mark's older main build (`C:\mkw\test\main`, the
Look-Matrix default before `MKW_LOOK_BASE=self`), whose glow defaults differed. It was not the same build at 1x.

**One build, 1x against 4x** (`MKW_LOOK_BASE=self`): DK Summit, Daisy Circuit and Coconut Mall at 1 and 8 screens.
The mean colour matches within 0.003 at 1 screen and 0.01 at 8 screens, the same as with the Wii-size bloom copies
switched on (`AURORA_BLOOM_NATIVE=1`, prototype). So Original's glow already looks the same at every render size, and
the prototype is dropped: it stays only on aurora branch w/hd-remaster.

**Lesson.** A look comparison runs one build against itself with `MKW_LOOK_BASE=self`. Mark's `C:\mkw\test\main` is
only right when it is rebuilt from current main first.
## Texture detail: Original / Sharp (setting, Dec 11, 2026)

**User, Dec 11, 2026:** "Sure create it as an option".

**Setting:** F10 > Picture > **Texture detail**, `[video] texture_detail = "original" | "sharp"`, default Original.
**Sharp** is prototypes 2 and 3 together:
- sharper magnification of 3D textures (Catmull-Rom colour, alpha unchanged, perspective draws only);
- deband on decode of RGB565 / RGB5A3 / CMPR textures.

**Switches:**
- `aurora_set_texture_detail` is applied at start and from the menu. A change re-queues the pipeline warm-up.
- The deband part reaches textures as they load: the help line says "from the next course".
- Testing: `MKW_TEXTURE_DETAIL=original|sharp` (runtime), `AURORA_TEXTURE_DETAIL=1` (aurora).

The prototype switches `AURORA_SHARP_MAGNIFY` and `AURORA_DEBAND_TEXTURES` are gone.

**Cost.** None measured: 12 screens, 1x, timing pair above.