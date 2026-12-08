# 57. Bloom: how the game draws it, and gentler settings (Dec 8, 2026)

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

