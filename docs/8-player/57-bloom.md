# 57. Bloom: how the game draws it, and gentler settings (Dec 8, 2026)

> **Rules for graphics changes: [doc 78](78-graphics-principles.md).** Extend the game's own math, keep Original
> pixel-identical, and no new default without the course matrix (`Launcher\Look-Matrix.ps1`) and pictures the
> user has seen.
**Status, checked Dec 10, 2026 (doc 79):** The defaults changed: Glow is one choice (Off / Original / Soft / Clean) and defaults to Original (the game's own bloom); Clean was the default for part of Dec 10 (doc 77) and went back to Original after the course matrix showed it washing out DK Summit (doc 78). "Each is off by default" below was true on Dec 8.

The user finds Mario Kart Wii's bloom looks like vaseline smeared on the screen, worse in split screen, and
asked for an in-between that keeps what the game is going for. This page studies how the game draws bloom,
then adds three Graphics settings. Each is off by default (the game's own look) and the same on every screen.

## How the game draws bloom

The bloom is `EGG::DrawPathBloom` (PAL `DrawImpl` `8021ccc0`, USA `8021cc20`). Its settings come from the
course's post-effect file and are refreshed each frame by `DrawPathBloom::CalcImpl`. `DrawImpl` runs once
per screen for each of three passes:

| Pass | What it does |
|---|---|
| 0 | builds the glow texture in a scratch corner of the frame buffer (threshold, ring blurs, combine), copying each step out |
| 1 | releases the screen copy taken in pass 0 |
| 2 | draws the glow texture over the whole screen with the course's tint and strength |

Method: the translated code (`DrawImpl`, `PostEffectBlur::Draw` / `SetupTevStages`, `TexThreshold::drawSetup`,
`PostEffectBloom::PreDraw`), then a trace of every draw and copy of the bloom passes (`MKW_BLOOM_TRACE=<first
call>,<count>` in the runtime has aurora log them; testing only). Numbers below are Luigi Circuit, the same at
1 and 8 screens except for the sizes.

### Passes, sizes, threshold and blend

| Step | Buffer (1 screen, 608x456) | Buffer (8 screens, 152x228 cell) | What it does |
|---|---|---|---|
| Screen copy | 304x228 | 76x114 | the screen at half size (RGBA8) |
| Shrink | 152x114 | 38x57 | the screen copy drawn at quarter size into the scratch corner |
| Luminance | 152x114 I8 | 38x57 I8 | copy of that as luminance |
| **Threshold** | 152x114 | 38x57 | `colour x clamp(2 x (luma - 0.188))`: the colour is multiplied by a ramp that starts at luma 0.19 and is full at 0.69 (blend ZERO / DSTCLR) |
| Blur 1 | 152x114 | 38x57 | one ring of 8 taps at **2 texels**, weight 0.8 each (sum 6.4, no centre tap), so any lit pixel saturates into a ring |
| Half copy | 76x57 | 19x28 | box-filtered copy of blur 1 |
| Blur 2 | 76x57 | 19x28 | rings of 8 + 8 + 8 taps at **3 texels** (weights 0.094 / 0.047 / 0.047, halved): total 0.75 |
| Combine | 152x114 | 38x57 | 0.098 x blur 1 + 0.498 x blur 2: the **glow texture** |
| Add to screen (pass 2) | full screen | full cell | glow x course tint (Luigi Circuit `8A8060`, warm) x intensity 1.0, **screen blend**: `src x (1 - dst) + dst` (blend INVDSTCLR / ONE) |

So: **2 blur passes** (3 ring draws in the second), at **quarter and eighth size** of each screen, a **hard
per-pixel threshold at luma 0.19** reaching full glow at 0.69, and a **screen blend** with the course tint.
The course file sets the threshold (`TexThreshold` colour), the ring radii, tap counts and weights, the combine
weights, the tint and the intensity; aurora's copies run at the internal resolution, so the textures are larger
than the Wii sizes above, but every offset is in the game's texels.

### Why it smears, and why split screen is worse

- **Mid-tones glow.** Anything brighter than 19% luma (most of the road, grass and sky) gets some glow, and
  half the screen is at full glow by 69%.
- **Blur 1 saturates.** Eight taps of 0.8 add up to 6.4x: a lone bright pixel becomes a solid ring of glow.
- **The blur radius does not follow the screen size.** The glow textures are a quarter and an eighth of each
  screen, but the ring radii are fixed in texels. The radius in Wii pixels is therefore the same at every screen
  count: 8 px for blur 1, 24 px for blur 2. Relative to the screen:

  | | Screen | Blur 2 ring | as a share of width / height |
  |---|---|---|---|
  | 1 screen | 608x456 | 24 px | 4% / 5% |
  | 8 screens | 152x228 | 24 px | **16% / 10.5%** |

  So the user is right: at 8 screens the glow is 4x as wide and 2x as tall for the size of the picture, and
  lopsided (wider than tall), because each cell is narrow. 2-4 screens sit in between.

## Settings (Graphics menu, `[video]`)

| Setting | Key | Off (default) | On |
|---|---|---|---|
| Bloom strength: Game's own / Half / None | `bloom_strength` (percent: 100 / 50 / 0) | 100 | pass 2's intensity is scaled for that call (screen blend, so the glow scales exactly); 0 adds nothing. Runtime only: the bloom hook (`runtime/src/hle/gx/gx_bloom.cpp`) |
| Bloom only on real highlights (soft threshold) | `bloom_soft_threshold` | false | aurora redraws the threshold texture from the game's screen copy: luminance in linear light with a soft knee at the game's half-glow point (luma 0.44, linear 0.16), knee width half that; colour kept |
| Smoother bloom blur, sized to each screen | `bloom_modern_blur` | false | aurora redraws the glow texture from the threshold texture: 4 levels down and 4 up (dual filter), RGBA16F, in linear light, each level a fraction of that screen, so the glow is the same share of the screen at any screen count |

The game's own pass 2 still adds the result, so the course's tint, strength and blend stay. The older "Disable
bloom" box (removes the bloom when the scene renderer is created) is unchanged; "None" here is live.

How it works:

- The runtime hooks `DrawPathBloom::DrawImpl` and sends aurora the pass (`GX_AURORA_BLOOM_PHASE`, aurora
  `lib/gx/bloom.cpp`).
- Aurora tells the copies of pass 0 apart by order:
  1. the first RGBA8 copy is the screen copy;
  2. the first RGBA8 copy after the luminance copy is the threshold result;
  3. the last RGBA8 copy is the glow texture.
- Each redraw is an encoder task between two render passes.

## Results (Dec 8, 2026)

**Captures:** shared notes, `gfx-captures/bloom`.

- One folder per `<screens>-<course>-<setting>`:
  - screens: `p1` / `p8`;
  - course: `luigi`, or `c05` = Coconut Mall;
  - setting: `off`, `s50`, `s0`, `soft`, `modern`, `both`.
- Steps 900 and 2400, deterministic race, window 2560x1369, frame as shown (`AURORA_CAPTURE_PRESENTED=1`).
- `sheet-<screens>-<course>-<step>.png` puts the six settings side by side, left to right as listed above.

| Setting on (vs off, 8 screens, Luigi Circuit, step 900) | Largest change | What it looks like |
|---|---|---|
| Strength half / none | 46 / 64 of 255 | the grey veil over road and sky halves / goes; colours get deeper |
| Soft threshold | 28 | less veil: road and grass no longer glow, white and bright surfaces still do |
| Modern blur | 58 | the glow stays tight around bright things instead of a wide wash; the same share of each screen at 1 and 8 screens |
| Both | 58 | close to no bloom on mid-tones, a soft glow only on the brightest surfaces (barriers, sky, signs) |

**Checks:**

- Visual-Check, 8 screens, Luigi, steps 900/2400/4200, every setting off: pixel-identical to a build of the
  branch start (ede1cf0), both after step 1 and with steps 2-3.
- `Pre-Playtest-Check -Only M8` passes with every setting off and with all on (half strength, soft threshold,
  modern blur).
- No shader errors.

**Not done:**

- Cost not measured. Per screen, the soft threshold adds one small pass and the modern blur nine (all at a
  quarter of the screen size or smaller).
- The modern blur's overall gain (`GAIN` in `bloom.cpp`, 0.6) was set by eye from these captures; the user
  may want it stronger.
- Not checked with MSAA, and not checked on courses with different bloom files (e.g. night courses).


## Night courses: why racers glow, and the racer light options (Dec 10, 2026, G6)

The user found the bloom makes Moonview Highway look "bizarre" and guessed that the game brightens the
racers artificially so they read on screen. Branch `w/night-readability` (aurora `w/night-readability`).

### The mechanism

- **What boosts the racers: EGG light maps.** Each frame and screen, `EGG::LightTexture::Draw` renders
  the course's light set onto a disc of normals. `LightTexture::CopyFromEFB` (PAL `8022E410`) copies it out.
  - Moonview has two light maps: **32x32 RGBA8** in Wii texels (47x32 in aurora at 1x). They are copied
    from the scratch strip under the screen (`src 0,456` and `32,456`).
- **How drivers use them.** Drivers sample the light maps through a texgen built from the normal:
  - `GX_TG_MTX3x4` from `GX_TG_NRM`, normalize on, texture matrix 30 (33 and 36 for the two-map materials),
    post matrix 64 (67 and 70);
  - on top of a lit colour channel with a warm ambient (0.82, 0.75, 0.71).
  - Trace: `AURORA_LIGHTMAP_TRACE=N`.
- **Proof.** Replacing the light maps with flat grey (`AURORA_LIGHTMAP_MODE=1`) washes the drivers out and
  leaves karts and course unchanged. Showing only the light map's facing value (mode 3) turns Mario's cap a
  flat dark red. So the orange highlight band and the pale edge on caps, heads and shoulders are this light
  map.
- **Why it looks crude at high resolution.**
  - The map is 32 texels across.
  - It is looked up once per vertex and then interpolated, so on low-poly heads it shows as streaky bands
    that follow the triangles, not the surface.
- **How it reaches the bloom.**
  - On a dark course the lit drivers are among the brightest things on screen, so the bloom threshold keeps them.
  - The game's own bloom spreads its veil evenly. Around the driver it adds as much as on the open road:
    +7.8 vs +7.9 luma at 4x, step 500.
  - With soft threshold + modern blur, the road veil drops to +2.8 but the ring around the driver keeps +6.7.
    So the glow is now concentrated around the racers, which reads as a halo.

### Options built (all off by default; with them off, 4 and 8 screens are pixel-identical to the branch start, Moonview steps 500/1000/1600)

| Option | Switch | What it does |
|---|---|---|
| Soft racer light | `[video] racer_light` bit 0, `AURORA_LIGHTMAP_MODE=5` (`AURORA_LIGHTMAP_SOFT=knee,limit`, default 0.2 / 0.4 linear) | each light-map copy is redrawn with its highlights rolled off in linear light, so the lift stays but the hot orange top end goes |
| Crisp racer light | `[video] racer_light` bit 1, `AURORA_LIGHTMAP_PIXEL=1` | normalized normal-based texgens run per pixel: the light-map lookup follows the surface at full resolution instead of the vertices (ShaderConfig::pixelNrmTexgen, only set while on) |
| Both | `racer_light = 3` | crisp shape, softer intensity |

Diagnostics only: `AURORA_LIGHTMAP_MODE` 1 flat, 2 gain (`AURORA_LIGHTMAP_GAIN`), 3 facing value only,
4 facing value plus a fresnel rim (`AURORA_LIGHTMAP_RIM=power,strength`).

- **Plumbing.** The runtime marks light-map copies with bloom phase 0x10 (the CopyFromEFB wrapper in
  `draw_replay_study.cpp`).
- **Applying the setting.** `[video] racer_light` is applied at the first light map.
- **No menu entry yet.** `GxApplyRacerLight(style)` (`gx_bloom.cpp`) is the call for one.

**Test switches:**

- `MKW_BLOOM_STRENGTH=<percent>` and `MKW_TEST_RESOLUTION=<multiplier>`.
- Pre-Playtest-Check cases `NR<1|4|8>-<lightmap>-<bloom>` (opt-in, Moonview, deterministic). They capture
  into per-case folders. They report FAIL because they never end the race; only the captures matter.

### Results (4x internal resolution, 1 screen, new bloom on; captures in the shared notes, `night-readability/`)

| Variant | Driver cap luma vs no bloom | Ring around driver | Open road |
|---|---|---|---|
| Game's light, game's bloom | +9.5 | +7.8 | +7.9 |
| Game's light, new bloom | +7.1 | +6.7 | +2.8 |
| Soft (0.2 / 0.4) | +5.6 | +6.4 | +2.7 |
| Softer (0.12 / 0.3) | +3.6 | +6.1 | +2.6 |
| Crisp | +17.6 | (silhouette changes; not comparable) | +3.2 |
| Crisp + soft | +12.7 | (as above) | +2.8 |

What the captures show:

- **Crisp** replaces the banded highlight with a smooth one and a clean bright edge. It reads better, but it
  is brighter overall.
- **Soft** calms the orange. Softer goes towards flat.

**Honest limit:** neither option removes the halo. The bloom spreads the whole lit driver, not only the light
map's peak, so the ring drops only ~10%.

The direct fix is a bloom mask: leave racer pixels out of the bloom source. The racer draws are now
identifiable from their pipeline config (normalized `GX_TG_NRM` texgen), so it is buildable. It needs a mask
target or stencil bit and a lookup in the soft-threshold pass. Not built tonight.

Not checked: MSAA, other night courses (Rainbow Road, Bowser's Castle), cost (soft: two passes on two 47x32
textures per screen; crisp: one normalize and matrix per pixel on driver draws).
### Racer mask: bloom leaves the racers out (Dec 10, 2026)

`racer_light` bit 2 (value 4), `AURORA_BLOOM_RACER_MASK=1`:

- **What it writes.** An R8 scene attachment (MSAA plus resolve), written 1 by light-mapped racer draws
  (`ShaderConfig::racerMask`) and 0 by every other draw that writes depth.
- **How the bloom uses it.** The bloom threshold (soft or the game's own) multiplies by (1 - mask).
- **Off by default.** With it off, render-target layouts and shader keys are unchanged.
- **Interpolated frames.** It is replayed in them too (B30).

Captures:

- Moonview, step 500, 4x, MSAA 4, at 1, 4 and 8 screens. Shared notes:
  `night-readability/racer-mask-comparison-moonview.png`.
- Columns: game bloom, new bloom, new bloom + mask, then + soft, + crisp, + crisp + soft (all with the mask).

| 1 screen, luma | Cap | Ring around the driver | Open road |
|---|---|---|---|
| Game bloom | 96.3 | 97.3 | 123.8 |
| New bloom | 93.7 | 96.1 | 118.7 |
| New bloom + mask | 90.0 | 92.8 | 118.3 |
| + soft | 89.1 | 92.7 | 118.3 |
| + crisp | 99.6 | 87.4 (silhouette differs) | 118.3 |

What it does:

- The mask takes 3.3 off the ring and leaves the road unchanged. The new bloom's extra glow around a racer, beyond
  what it adds to the road, was ~3.9 at 4x, so most of the halo is gone.
- In the captures the cap edge loses its haze and stays crisp.
- Crisp makes the cap highlight brighter, which goes against the user's dislike of the brightening.

Checks:

- 4P Visual-Check with everything off: identical to main c4cb1159 at steps 300/900/1500.
- M8 passes.
- No GPU validation errors in the mask runs at 1, 4 and 8 screens with MSAA 4.

**Recommendation:** new bloom + `racer_light = 5` (mask + soft): no halo, calmer orange, the racers' look otherwise
the game's own. Crisp is optional for a sharper look.

Not done: no menu entry yet (`GxApplyRacerLight`), mask cost not measured.
## Night racer lighting (G7, Dec 10, 2026)

The user still saw a strong glow on every racer on Moonview at 4x, even with racer light 5.

**What it is (not bloom).**

- **It isn't bloom.** At 1x and 4x with bloom fully off, the orange cap highlight and glow on every driver
  stay.
- **It isn't an additive sprite.** Dropping every draw that blends with the screen's alpha (shadow
  volumes) only removes the kart's drop shadow.
- **It is the course's light set.** EGG::LightTexture::Draw renders it into every driver's 32x32 light map
  each frame, one additive pass per light, with each light's colour in a TEV register. Moonview has three:
  - 0.43/0.40/0.49, a cool fill;
  - 1.0/1.0/0.59, a full-strength warm key light;
  - 0.50/0.50/0.25, a dim yellow.

The warm key light is the "light fixture on every character". At high resolution, its orange band stands
out on the low-poly heads, and bloom then spreads it.

The bright pool on the road around each kart is the course's own lamp lighting on the start straight: it
stays with additive and dst-alpha draws dropped.

**What was built.**

- **The marker.** The runtime marks EGG::LightTexture::Draw (bloom phase 0x11, draw_replay_study.cpp wrapper).
- **The key light change.** While a light map is drawn, aurora changes any TEV colour register brighter than
  0.7 luminance (the key light) in the uniforms. In order: saturation, gain, a cap on its luminance, and a
  cool tint (`aurora_set_racer_key_light`).
- **The setting.** One setting, `[video] night_racer_lighting`, in F10 > video:

  | Preset | Key light | Racers out of bloom | Soft racer light |
  |---|---|---|---|
  | 0 Original (the game's look) | as the course has it | no | no |
  | 1 Balanced (default) | capped at 0.55 luminance, grey, cool moonlit tint | yes | no |
  | 2 Subtle | 0.6 gain, mostly grey, capped at 0.45, cool | yes | yes |

- **Old configs.** A config with only `racer_light` maps to the nearest preset: 0 to Original, racers out of
  bloom to Balanced, otherwise Subtle.
- **Test switches.** `MKW_NIGHT_RACER_LIGHTING`, `AURORA_KEY_LIGHT=gain:saturation:cap:cool`,
  `AURORA_SKIP_ADDITIVE`, `AURORA_SKIP_BLEND`, `AURORA_TRACE_ADDITIVE`, `AURORA_TRACE_DSTALPHA`.

**Captures.** Shared notes: `night-readability/g7-*.png` (Moonview, 4x, 1 and 8 screens).

- **Cap + neutral** keeps the cap red with a natural white highlight, and the orange glow is gone.
- **Half gain** barely changes the look.
- **Key light off** looks flat and dark.

**Checks.**

- Original vs main with racer_light 0: pixel-identical on Moonview and Luigi Circuit, at 4 and 8 screens.
- M8 passes.

**Not measured:** cost. The key light adds a few multiplies in the uniform build of the light-map passes only.
## Clean glow on bright courses (bright-fix, Dec 10, 2026)

**What the user saw.** With Clean glow, DK Summit at 12 screens washed out to pale cyan, karts included.

**Cause.** Clean's modern blur used a fixed gain (0.6) and ignored the course's own ring weights. DK Summit's bloom
file asks for a faint glow with a cyan tint (`00FFFF`). At full strength, the screen blend tinted the whole picture.

**Fix.**
- **Strength:** the modern blur's glow is scaled to the game glow's light per unit of thresholded light. Both
  textures are brought down 4 levels and averaged on the GPU (`fs_ratio`), so Clean holds the same light as Original,
  in a tighter shape.
- **Threshold:** the soft threshold follows the game's own ramp, `(c - t) * slope`, with a rounded knee.

**Night racer lighting.** It acts only on night courses, decided by course id: Wario's Gold Mine, Moonview, Rainbow
Road, Waluigi Stadium, DK's Jungle Parkway, Ghost Valley 2, Skyscraper and Twilight House.

**Default: Original.** User, Dec 10, 2026: "Keep Original default, I'll monkey with Clean to see if I prefer it on my
own time."

**Course matrix** (brightness / saturation; Clean before, Clean fixed, Original):

| Course | Screens | Clean before | Clean fixed | Original |
|---|---|---|---|---|
| DK Summit | 1 | 0.887 / 0.151 | 0.856 / 0.122 | 0.855 / 0.119 |
| DK Summit | 8 | 0.854 | 0.821 | 0.820 |
| DK Summit | 12 | 0.836 | 0.803 | 0.799 |
| Daisy Circuit | 8 | 0.513 | 0.572 | 0.553 |

Daisy Circuit and Coconut Mall come out slightly warmer than Original. Pictures: notes folder `bright-fix/final-*.png`.

**Split screen draws no bloom on Moonview and Coconut Mall: the base game does that.**
- The game's own 4-player split (no 8-view code) already draws none on Moonview: game and new glow are
  pixel-identical at 4 screens and differ at 1.
- The split-screen archives (`*_course_d.szs`) carry the same `posteffect.bblm` as the normal ones.
- Nothing of ours touches bloom.
- DK Summit, Luigi Circuit and Daisy Circuit do bloom at 8 and 12 screens.
- The switch inside the game is not identified yet.