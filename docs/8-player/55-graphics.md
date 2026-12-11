# 55. Graphics: realistic improvements that keep the game's look (Dec 7, 2026)

> **Rules for graphics changes: [doc 78](78-graphics-principles.md).** Extend the game's own math, keep Original
> pixel-identical, and no new default without the course matrix (`Launcher\Look-Matrix.ps1`) and pictures the
> user has seen.
**Status, checked Dec 10, 2026 (doc 79):** Some of these settings are on by default now (see "Defaults since Dec 8" below, and doc 77 for the F10 menu as it is today). "Nothing here is on by default" below was true on Dec 7.

The user asked for graphics improvements that keep Mario Kart Wii's look: sharper and cleaner, not new
effects. This page checks six candidates against what aurora already does, measures what can be switched,
and adds settings only where something was missing. Nothing here is on by default.

HDR output is a separate piece of work (the native-hdr session; its notes are `hdr-output.md` in the shared
session notes, `[video] hdr`); it changes only the swapchain, not the game's colours, and is not repeated here.

## Summary

| Candidate | What aurora does today | Change size | GPU cost (8 screens) | CPU cost (game thread / FIFO processor) | What it looks like |
|---|---|---|---|---|---|
| (a) Internal resolution | Already a setting: `[video] resolution_multiplier`, Settings > Resolution (Auto, 1x–8x). Auto = the window's size. | none | 8x + area: GPU busy 37% vs 33%, board power 36 W vs 22 W (see Cost) | none measured | Above the window size (6x, 8x at 2560×1369) it is supersampling: smoother edges, finer distant detail. |
| (a) Supersampling downscale | 6x/8x were shrunk to the window with one bilinear tap per pixel, which skips pixels past 2x. **New:** averaged over every covered pixel (aurora's existing area resampler, which nothing selected); automatic since Dec 8, `AURORA_PRESENT_AREA=0` turns it off. | small (aurora `d4cfc95`) | part of the 8x figure; one extra full-window pass | none (render worker only) | 6x: visibly cleaner edges than 6x bilinear; 8x: the smoothest of all candidates. |
| (a) MSAA | Already a setting: `[video] msaa` 1/2/4/8, Settings > anti-aliasing (next start); `AURORA_MSAA` overrides. | none | 4x: GPU busy 45% vs 33% | none in game or FIFO busy; end-of-frame wait 0.40 vs 0.25 ms (2 runs, recheck) | Smooth polygon edges at the window's resolution; textures unchanged. |
| (b) Anisotropic filtering | Already a setting: Settings > "Sharper textures (16x anisotropic filtering)", `[video] force_anisotropy`; `AURORA_FORCE_ANISO`. | none | not measurable (27% vs 33%, noise) | none measured | Road, grass and Rainbow Road panels stay sharp at a slant instead of blurring a few metres out. The biggest visible change for its cost. |
| (c) EFB copies at full resolution | Already done: `scale_copy_dst` (`GXFrameBuffer.cpp`) sizes every texture copy (bloom, blur, light textures, shadow copies, item effects) by the internal resolution over the Wii's frame buffer size. Only the `AURORA_VIEWPORT_NATIVE` policy keeps Wii sizes. | none | follows (a) | none | Already part of the current look. |
| (d) Dithering / colour depth | No Wii dither pattern is drawn (aurora ignores `GXSetDither`), and the colour combiner (TEV) runs in floats. The frame buffer is 8-bit RGBA, copies are 8-bit, and vertex lighting rounds to 8 bits like the hardware. | none for dither; a 16-bit frame buffer would be the HDR session's work | — | — | Nothing to remove: the dither pattern is already gone. Remaining banding (sky gradients) comes from the 8-bit frame buffer. |
| (e) Per-pixel lighting | Lighting runs per vertex (`lighting_func`, `shader.cpp`) in the hardware's 8-bit fixed point; the fragment stage gets the interpolated colour. | medium: varyings for view-space position and normal, the light loop moved to the fragment stage, one config bit (new pipelines, one-time compile hitches) | small (up to 8 lights × 2 channels per lit pixel) | none per draw once built | Smoother shading and highlights on low-polygon karts and characters; same lights. Not built. |
| (f) Shadows from full-resolution copies | Kart shadows are shadow **models** drawn by `ShadowModelsMgr` (textured meshes, [06](06-eight-view-mode.md)), not copies. The copy-based shadows (`DrawPathShadowVolume`, `EGG::ShadowTexture*`) already get internal-resolution copies through (c). | — | — | — | Better kart shadows would need new shadow techniques: out of scope (new effects). |

## Measurements

### Captures (shared notes, `gfx-captures`)

8 screens (`MKW_BOOT_SECTION=27`, racers 5-8 CPU-driven), deterministic race, steps 900, 2400 and 4200, window
2560x1369, every frame saved as shown in the window (`AURORA_CAPTURE_PRESENTED=1`). Courses: Luigi Circuit
(`luigi`) and Rainbow Road (`--race=0x0D`, `c0D`). One folder per setting:

| Folder | Setting |
|---|---|
| `base` | today's defaults (Auto resolution, no MSAA, no forced anisotropy) |
| `aniso16` | `AURORA_FORCE_ANISO=1` (= Settings "Sharper textures") |
| `msaa4` | `AURORA_MSAA=4` |
| `res6` | resolution 6x (3840 wide), bilinear downscale (today's behaviour) |
| `res6area` | resolution 6x + `AURORA_PRESENT_AREA=1` |
| `res8area` | resolution 8x (5120 wide) + `AURORA_PRESENT_AREA=1` |

`sheets/` puts the six side by side: `<course>-<step>.png` is screen 1 at 1:1, `<course>-<step>-zoom.png` a
part of screen 2 at 2x. Every setting changes the picture against `base` (Visual-Check: 7-31% of pixels for
anisotropy and MSAA, 58-81% for the resolutions).

What they show: anisotropic filtering is the clearest win on the road and Rainbow Road's panels; MSAA and 8x
smooth the poles, sign edges and kart outlines; 6x with bilinear downscale is only slightly better than base
and 6x with the area downscale is clearly cleaner.

### Cost (`gfx_perf_m8.ps1`, 2 alternating rounds of 110 s each, 8 screens, 60 fps)

Mean over the race and menu windows of both rounds (first window dropped), ms per frame unless marked. GPU busy
and board power from `nvidia-smi` once a second, 50-105 s into each run (RTX 4070 SUPER; the GPU runs at low
clocks at this load, so read power alongside busy %).

| Setting | Game busy | GX worker busy | Render worker busy | EndFrameSync | FIFO processor busy | GPU busy | Board power | fps |
|---|---|---|---|---|---|---|---|---|
| base | 9.14 | 4.73 | 7.30 | 0.25 | 32.5% | 33% | 22 W | 60.0 |
| aniso16 | 9.04 | 4.68 | 6.74 | 0.23 | 32.0% | 27% | 24 W | 60.0 |
| msaa4 | 8.79 | 4.71 | 7.00 | 0.40 | 32.5% | 45% | 23 W | 59.9 |
| res8area | 8.92 | 4.64 | 6.78 | 0.28 | 31.6% | 37% | 36 W | 60.0 |

- Game thread and FIFO processor: no setting costs anything measurable (all within the 0.3-0.5 ms run noise;
  FIFO share within 1 point). None of them touches game code or the command processor: anisotropy is a sampler
  field, MSAA a render-target sample count, resolution and the downscale are GPU sizes.
- MSAA's end-of-frame wait is 0.15 ms higher. Aurora's asynchronous readback is off with MSAA
  (`readback/gpu.cpp`), so depth probes (lens flare) may read back synchronously; recheck before recommending it.
- All three keep 60 fps at 8 screens on this PC.

### M8 with each setting on

`Pre-Playtest-Check -Only M8` with `aniso16`, `msaa4` and `res8area` (+ area downscale): **PASS** each (Dec 8, 00:00-00:03).

## Defaults since Dec 8, 2026 (user's choice)

- **Area downscale is automatic** whenever the frame is larger than the window (resolution above the window
  size). `AURORA_PRESENT_AREA=0` turns it off (kill switch), `=1` forces it always. At window size and below
  nothing changes: the new default captures at Auto resolution are pixel-identical to the earlier
  anisotropy-only captures (Visual-Check, both courses, 3 steps each).
- **16x anisotropic filtering is on by default** (`[video] force_anisotropy` now defaults to true; an explicit
  `false` in Config.toml still turns it off, and so does the Settings checkbox).
- **Resolution stays Auto by default** (event PCs vary). The Resolution menu marks the choice that renders about
  twice the window's width as "recommended": 8x on a 2560-wide window, 6x at 1920, 4x at 1280.
- This PC: `MergePlay` and `Live` `Config.toml` set to `resolution_multiplier = 8` (backups `Config.toml.bak-before-8x`
  beside them). Their current builds shrink 8x with the old bilinear tap (exact at 2x, so fine); the area
  downscale arrives with the next deployed build.
- Checks: M8 PASS on the new defaults. Captures of the default look: `gfx-captures/<course>/default` (Auto) and
  `default8x` (8x, automatic area downscale).

## Recommendation

1. Anisotropic filtering: the most visible change for no measured cost. A candidate for on by default
   after the user's playtest.
2. Resolution 8x with the area downscale: the cleanest picture, at about 1.6x the GPU power; for PCs with GPU
   room. To offer it in the menu, the area downscale should follow the resolution choice (on whenever the
   frame is larger than the window) rather than an environment variable; that is a `settings_overlay.cpp`
   change for its owner.
3. MSAA 4x: smooth edges at window resolution; recheck the end-of-frame wait first.
4. Per-pixel lighting (e): built as an off-by-default setting (see below); subtle on karts, no cost.

## How to try them

Settings that already exist are in the in-game Settings (F10) or `Config.toml`. The new switch is an
environment variable for now:

```powershell
$env:AURORA_PRESENT_AREA = '1'   # with Resolution 6x or 8x
```

`AURORA_CAPTURE_PRESENTED=1` (testing only) makes `MKW_CAPTURE_STEPS` save the frame as shown in the window
instead of the rendered frame, so captures at different internal resolutions compare at one size.

## Per-pixel lighting (setting, Dec 8, 2026)

**What it is:** Graphics menu checkbox "Per-pixel lighting" (applies at next start), `[video] per_pixel_lighting`,
off by default; `AURORA_PER_PIXEL_LIGHTING=1` forces it for tests. Shaders for lit materials compute the GX
light channels per pixel from interpolated view-space position and normal instead of per vertex. Same lights,
same formulas; only where they are evaluated changes. With the setting off the pipeline keys and shaders are
unchanged (one spare ShaderConfig bit).

**Look (captures `gfx-captures/ppl/<course>/{off,on}`, Luigi Circuit, Rainbow Road 0x0D, a night course 0x0A,
steps 900/2400/4200, 8 screens, window-size frame):**

| Course | Pixels changed | Changed by more than 16/255 | Mean change |
|---|---|---|---|
| Luigi Circuit | 2.5-4.8% | 0.01-0.02% | 0.07-0.13 |
| Rainbow Road (0x0D) | 1.5-10.1% | 0.02-0.06% | 0.04-0.13 |
| Night course (0x0A) | 2.0-2.9% | 0.01-0.03% | 0.05-0.08 |

- Only karts and drivers change; the track is baked lighting and stays identical. Average brightness is the
  same to 0.1/255 everywhere.
- On karts the shading follows the curved surfaces a little more smoothly, and small specular highlights sit
  slightly sharper (largest single change 46/255, on a kart edge highlight on the night course). In an
  eight-way split the difference is hard to see without the difference image.
- Toon-style and emissive materials (Rainbow Road, night course): no banding, seams or missing lighting found;
  no shader errors in any log.

**Cost (2 alternating rounds of 110 s, 8 screens, 60 fps; `ppl_perf` logs):**

| | Game busy ms | GX worker ms | Render worker ms | End-of-frame wait ms | FIFO processor busy |
|---|---|---|---|---|---|
| Off | 9.08 | 4.63 | 6.54 | 0.30 | 32.7% |
| On | 8.80 | 4.59 | 6.74 | 0.40 | 33.3% |

Game thread and FIFO processor are unchanged within run-to-run noise (off varied 8.5-9.6 ms between its own
two rounds). GPU busy was within noise (GPU logger missed the first "off" round, which ran just before the
night hold). M8 passes with it on.

**Verdict:** works and is cheap, but the gain is small in 8-screen play. Keep it off by default; it is a
"try it" option for players on large single screens.

## Shadow models (study, Dec 8, 2026)

**Why they were out of scope at first:** the brief excluded new shadows. The game's shadows are its own art and
technique, though, so improving them without new art is in scope. Full study with model tables and the
draw sequence: `shadow-study.md` in the shared session notes (decoded from the disc's archives and the
translated code; items marked there as verified or not).

### How they are made and drawn

- **Shadow volumes, not blobs.** Each shadow is a small closed mesh hanging below its owner (kart shadows: an
  MDL0 named `shadow` inside each kart's `kart_model.brres`, 72-388 triangles, reaching 200 units below the
  kart; objects: `<name>-shadow` or `*_s` models, e.g. item box 44 triangles, shells 54). No textures, UVs or
  colours.
- `ShadowModelsMgr::Draw/Draw2` draw every volume twice (back faces, then front faces, Z test on, no Z write,
  blend ONE+ONE add then subtract), counting into the EFB alpha. `EGG::DrawPathShadowVolume::DrawImpl` then
  copies that alpha as a mask (A8/R8), restores the saved colour and depth, and draws **one full-screen tint
  quad through the mask**. So every shadowed pixel gets the same tint, and overlapping shadows don't darken
  further.
- **Correction (GPU probe in a race, Dec 8):** in races the copy-based path above is **not used**. The probe
  (`AURORA_SHADOW_PROBE`, temporary) saw no A8/R8 copy in a whole 8-screen race. What happens per screen:
  the volume passes (colour writes off, alpha writes on, Z test on, no Z write; blend add then subtract,
  ONE/ONE) each add the TEV register A0 to the EFB alpha, and right after `ShadowModelsMgr::Draw2` the game
  draws **one quad blended with DSTALPHA / INVDSTALPHA** in the shadow colour (it also resets the alpha). So
  the "mask" is the EFB alpha itself, read by the blender; there is no texture to blur. Overlapping volumes
  add up (up to saturation). Consequences: the soft-edge setting as first built (blur the A8/R8 mask copy)
  changes nothing (off and on captures pixel-identical on Luigi Circuit and Moo Moo Meadows), and the
  real-shadow design below should write into the EFB alpha before that quad rather than into a mask copy.
- **No fade anywhere** (`Object::UpdateShadowScale` copies the scale only). A kart shadow is hidden beyond
  4,000 units (doc 34; the removed `MKW_LOD_SCALE` experiment moved this), object shadows disappear with their ClipInfo culling,
  and a kart more than ~200 units above the ground loses its shadow at once (the volume stops reaching the
  ground).
- **No distance models.** `_4` (4-player) archives carry the same shadow as 1-player; `_2` archives carry a
  2-4x lighter one.

### Where they look worst

- **Hard, faceted edges** (`gfx-captures/shadows/luigi-2400-screen1.png`): the outline is the volume's
  silhouette, so a low-polygon shape with a hard step between lit and shadowed, at any resolution.
- **Walls and ledges:** a volume darkens every surface inside it, so near a wall the shadow climbs the wall;
  at a ledge it wraps down onto the lower ground.
- **Popping:** shadows switch off whole at 4,000 units, on culling, and at the top of jumps. These are changes
  over time; stills don't show them, a playtest does.

### What could improve them without new art

| Goal | How | Where | Size |
|---|---|---|---|
| Softer edges | Blur the shadow mask copy before the tint samples it (a few taps, stopping at depth edges so the kart gets no halo); radius scaled by depth for a wider soft edge far away | aurora, plus a runtime hook on `DrawImpl` step 2 to mark which copy is the mask | low-medium |
| No popping | Fade instead of switching off: per-shadow strength (the alpha each pass adds) from distance to the camera (3,000-4,000) and height above the ground | runtime hook at `ShadowModelsMgr::Draw`, where 8-view already recomputes shadow views | medium |
| Wall and ledge fade | Fade the tint where the surface faces sideways (normal from depth); ledge wrap needs the same per-shadow strength or a shorter volume | aurora (walls); runtime (ledges) | medium / medium-high |
| More detail where `_2` archives are loaded | Use the base archive's `shadow` model (same art, 2-4x more triangles) | runtime | low |

### Real shadows for moving things (later opt-in)

A shadow map for karts, drivers and items only (about 12 casters), shared by all 8 screens and resolved once
per screen, is affordable on the GPU (estimated under 0.5 ms), but aurora only sees GX draws. It would need
the runtime to mark the kart, driver and item draws, each screen's camera, a light direction per course, and
the game's own volumes for those objects switched off. That is a project of its own. Ray tracing isn't
possible: aurora runs on WebGPU (Dawn), which has no ray-tracing API.

**Suggested order:** softer edges first (most visible, all screens), then fading instead of popping.

## Shadow settings (built Dec 8, 2026)

Three Graphics-menu checkboxes, all off by default, each with its own `[video]` key. Built on what the GPU
probe showed (the race shadows darken through the EFB alpha, see the correction above), not on a mask copy.

| Setting | Key | What it does | Where |
|---|---|---|---|
| Shadows fade out instead of popping | `shadow_fade` | Kart shadows get a strength from the distance to the screen's camera (full up to 2,800, gone at 3,800; the game cuts at 4,000) and the height above the point where the kart left the ground (full up to 90, gone at 180; the volume reaches 200). Faded shadows are drawn one by one with aurora scaling the alpha their volume passes add (`GX_AURORA_SHADOW_STRENGTH`, the TEV register alpha in the uniform). Object shadows are unchanged. | runtime shadow hook (`detail_culling.part.h`), aurora `shader_info.cpp` |
| Softer shadow edges (not with MSAA) | `shadow_soft_edges` | After the game's last shadow volumes (`ShadowModelsMgr::Draw2`) and before its tint, aurora copies the screen's alpha with a 17-tap disc blur (2 Wii pixels, scaled with the resolution), **inward only** so nothing next to a shadow darkens (no halo on karts), and writes it back with a custom draw. | aurora `shadow_soft.cpp`, `tex_copy_conv.cpp`; runtime marker after Draw2 |
| Shadows fade on walls (not with MSAA) | `shadow_wall_fade` | The same write-back also copies the depth, rebuilds each pixel's position with the scene's projection, takes the surface direction from its screen derivatives and fades the shadow where the surface is steep (facing the world's up direction by less than about 0.35-0.65); depth jumps (silhouettes) are left alone. The runtime sends the up direction in view space (`GX_AURORA_SHADOW_VIEW_UP`). | same |

Notes:
- Both alpha settings skip MSAA for now (the write-back into a multisampled target is untested); the menu says so.
- The fade covers screens 1-4 as well as 5-8 (the hook already handles both); on screens 5-8 it uses the same
  per-screen camera the shadow-view fix computes.
- The height fade measures from the takeoff point, so a jump off a cliff (ground falling away) can still pop.
- `push_custom_draw` drains the FIFO, so from the FIFO thread it deadlocked: aurora now has
  `push_custom_draw_from_fifo` for its own draws.

**Captures** (`gfx-captures/shadows-fade` and `shadows-final`, Luigi Circuit and Moo Moo Meadows, steps
900/2400/4200, 8 screens, window-size frame), each against the same build with every shadow setting off:

| Setting on | Pixels changed | Direction | What changes |
|---|---|---|---|
| none (final build vs the fade build) | 0 | - | pixel-identical: the settings off change nothing |
| Fade | 0.01-0.05% | only lighter | shadows of distant or airborne karts, fully or partly faded |
| Soft edges | 1.1-1.4% | only lighter | a 2-3 pixel soft band inside every shadow outline (largest change 51/255) |
| Wall fade | 0.02-0.07% | only lighter | shadow pixels on steep surfaces; few walls carry shadows in these frames |

**Checks:** M8 passes with all three off and with all three on. A race with all three on runs with no shader
errors. Cost was not measured (GPU only: per screen one small alpha copy, one depth copy with the wall fade,
and one full-screen pass; the fade adds one game shadow-draw call per faded kart shadow).

## Real shadows for moving things: study (Dec 8, 2026)

The user asked to consider shadow-mapped shadows for karts, characters and items, cast along each course's
sun direction, with the baked course lighting left alone.

### Design that fits the game's own shadow step

The game already has one place per screen where shadows become darkness: `DrawPathShadowVolume::DrawImpl`
step 2 copies the counted volume alpha as a mask and draws one tint quad through it, in the path's own shadow
colour. A shadow map should feed **that mask**, not add a second darkening pass:

1. **Casters** (marked by the runtime) are rendered once per frame into a depth atlas from the sun: one
   512x512 tile per kart+driver (12) and a few for large items (Bullet Bill, Mega/Thunder-sized karts are just
   bigger tiles). The light view doesn't depend on any camera, so **one atlas serves all 8 screens equally**.
2. At step 2 of each screen, before the mask is copied, a full-screen pass rebuilds each pixel's world position
   from the restored depth and that screen's camera, looks it up in the atlas (PCF for a soft edge), and
   writes the result into the EFB alpha with **max**, so it merges with the volume count.
3. The game's own tint then darkens volume shadows and shadow-map shadows the same way, in the course's own
   shadow colour. Overlaps don't double-darken (max), and the look stays the game's.

### What the runtime must mark

- **Caster draws:** begin/end markers around the kart, driver and item `ScnMdl` draws (`ModelDirector` for
  racers and item objects), with an id, recorded by aurora as "this draw is caster N". The 8-view code already
  walks racers' ClipInfos and models per screen, so the markers sit at an existing seam.
- **Each screen's camera** (`Camera::GetCameraMtx`, already read for the shadow fix on screens 5-8) and the
  **sun direction** (the course light set read through the game's light manager, or a table per course).
- **Turning the matching volumes off:** in the `ShadowModelsMgr::Draw` hook, skip the directors of casters
  that get map shadows (kart, driver, items). Volumes stay for everything else (item boxes, course objects),
  so **nothing is shadowed twice** and nothing loses its shadow.
- No game state changes: markers and the volume skip only touch drawing, so race traces stay identical.

### Cost model

- **GPU:** 12 tiles of 3-5k triangles depth-only (replayed from the recorded caster draws) plus one
  full-screen lookup per screen (8 x 640x684 pixels, 9-tap PCF). Estimated well under 0.5 ms on this PC's
  RTX 4070 SUPER; it doesn't grow with the screen count except for the 8 lookups.
- **CPU, game thread:** the markers (a few calls per racer per frame). Nothing measurable expected.
- **CPU, FIFO processor:** recording roughly 120 caster draws a second time with a depth-only pipeline
  (about 5% more draws), and one extra pass per screen at step 2.

### Hard parts and risks

- Replaying recorded draws in a light view needs a depth-only GX pipeline variant that takes the light's view
  and projection instead of the game's, and skinned drivers (matrix palettes) must use the same matrices.
- World position from depth needs each screen's projection and viewport. 8-view sets these per screen, so
  they must be captured at the right moment.
- The sun direction must match the baked course lighting, or shadows point the wrong way. A table per course
  is the safe start.

### Go / no-go and size

**No-go as the next step; go as its own project once soft edges and fading are in and playtested.** Those two
fix most of what looks wrong today, at a fraction of the work, and the map design above reuses their hook
(the mask copy at step 2).
- Prototype (one screen, karts only, fixed sun per course, no item casters): about 3-5 days.
- Full version (8 screens, items, per-course sun table, check modes, captures): about 2-3 weeks.
- Ray tracing stays out: WebGPU (Dawn) has no ray-tracing API.

## Per-pixel lighting flicker (B17, Dec 8, 2026)

**Report:** Dec 8 playtest of 1fa0582, 1 player, 8x resolution, 8x MSAA, per-pixel lighting and both bloom options
on, geometry cache on: something on the karts and drivers flickered every few seconds. It stopped when the user
turned per-pixel lighting and MSAA off.

**Cause: draws skipped while their pipeline compiles.** "Skip draws while shaders compile" (F10, on by default)
leaves a draw out until its pipeline is built. At start aurora warms up every pipeline config the game has used
before (the bundled `initial_pipeline_cache.db` plus the player's own cache), oldest first. Two things made the
race hit pipelines that were not built yet:

1. **Per-pixel lighting:** a saved config keeps the per-pixel lighting bit of the run that first used it. With the
   setting on, the warm-up compiled the saved per-vertex configs, which no draw asks for, so **no lit material was
   warmed up**: every lit kart, driver and item part compiled the first time it appeared (a new detail level of a
   distant kart, an item) and dropped out for 1-3 frames. This went on all session, every 10-20 s.
2. **MSAA:** every config is warmed up twice (multisampled scene and single-sample offscreen layout), about 4,200
   pipelines at the user's settings, and the first run after switching MSAA has none of them in the shader cache.
   A race started in the first minutes reaches its own pipelines before the warm-up does. This one ends when the
   warm-up does, and happens only on the first run after a change.

**Reproduction** (headless boot race, Luigi Circuit, 1 player, 8x + 8x MSAA, `AURORA_PER_PIXEL_LIGHTING=1`,
`AURORA_GEOMETRY_REUSE=1`, frames saved as shown; boot races normally turn skipping off, so a test-only switch in
the workspace kept it on; the cache was the one left by a run with the setting off, like the player's):

| Build | Skipped draws in an 80 s race | Warm-up queue empty at frame |
|---|---|---|
| before | 149: frames 900-1560 while the warm-up runs, then 3060, 4230, 4440 with the queue empty | 2010 |
| after | **0** | 3750 |

With the same setup and the setting off, both builds skip 0. With skipping off (as in the earlier
per-pixel-lighting captures), nothing flickers: on/off differs only by the usual small shading change. Dense
captures (every 2nd step) of the two builds are pixel-identical except steps 2688-2692, where the old build left
out the POW block above the player's head for 3 frames (`gfx-captures/ppl/B17-fix-vs-old-step2690.png` in the
shared notes).

**Fix (aurora `lib/gfx/pipeline_cache.cpp`, `lib/gx/gx.cpp`):**

- The warm-up applies the current per-pixel lighting setting to each saved config
  (`gx::apply_per_pixel_lighting`, the same rule `populate_pipeline_config` uses), so it compiles what draws will
  look up.
- With MSAA, all scene pipelines are queued before the offscreen ones (they were interleaved). With a warm cache and
  the setting off the queue now empties at frame 1140 instead of 2820.
- Not changed: the first run after switching MSAA (or after the first start with per-pixel lighting) still drops
  draws for its first minutes while the new pipelines compile, as for any new pipeline with skipping on. The
  F10 box decides between that and a hitch.

**Also: centroid inputs (`lib/gx/shader.cpp`).** With MSAA a pixel on a triangle's edge is shaded once, at its
centre, which can lie outside the triangle; per-pixel lighting then lit it from an extrapolated position and normal.
Its inputs now use centroid interpolation. Without MSAA nothing changes (per-pixel-lighting captures at window
size, 8 screens, steps 900/2400/4200: identical); at 8x MSAA 0.3-0.5% of pixels change, all on edges, at most 44/255.

**Checks:** Visual-Check (8 screens, steps 900/2400/4200, setting off): identical to the build before. M8 PASS with
per-pixel lighting on. No shader errors at 8x MSAA.

### Follow-up: no blinking after an MSAA change (Dec 9, 2026)

The user wanted the remaining case gone too: the first minutes after switching MSAA (or anything else that
invalidates the saved pipelines). Now **the game starts only once the start-up warm-up is built**, behind a
"Preparing shaders" box with a progress bar (`runtime/src/main.cpp`, `WaitForShaderWarmup`, drawn before the GX
worker starts). Extra start-up threads (all but two hardware threads, 18 on the 24-thread test PC) help build it
and exit when it is done (aurora `pipeline_cache.cpp`). The log says how long it took:
`shader warm-up: N pipelines waited for, S s before the game started`.

| Start (1 player, 8x resolution, headless) | Pipelines | Wait before the game starts | Skipped draws in the race |
|---|---|---|---|
| Cold cache, 4x MSAA | 4,344 | 27 s | 0 |
| Cold cache, 8x MSAA | 4,344 | 31 s | 0 |
| Cold cache, 8x MSAA, per-pixel lighting | 4,344 | 25 s (77 s with only the 4 regular compile threads) | 0 |
| Warm cache, 8x MSAA | 4,321 | 1.5 s | 0 |

"Cold" is an empty shader cache (the bundled list only), which is harder than a real MSAA switch: the player's own
cache then still has the shader code. Without MSAA the list is about half as long (no second layout).

- Switches: `MKW_SHADER_WARMUP_WAIT=0` starts the game at once (the warm-up then runs during play, as before);
  `AURORA_WARMUP_THREADS=<n>` sets the extra threads (0 = none).
- Checks: Visual-Check (8 screens, steps 900/2400/4200, default settings) identical to the build before; M8 PASS.
- Not seen on a real screen: all runs were headless, so the box itself has not been looked at yet.
- MSAA and per-pixel lighting apply at the next start, so the start-up is the only place the wait is needed. A
  render-target change during play (`rebuild_pipeline_cache` from `begin_pipeline_frame`) still warms up in the
  background as before.

## GPU cost of each setting at 8x, and the MSAA depth resolve (G2, Dec 9, 2026)

The user saw about 42 fps at 1 player, resolution 8x, 8x MSAA, per-pixel lighting and both bloom options on.
Asked: what each setting costs on the GPU, and make the expensive ones cheaper without changing the picture.

**How it was measured:** `AURORA_GPU_TIMING=<frames>` (new, aurora `gpu_prof.cpp`, works in every build, off by
default) logs the GPU time of every pass from GPU timestamps, averaged over <frames> frames, plus the busy time
(the sum of the passes). Headless boot race, Luigi Circuit, 1 player, resolution 8x on a 2560x1369 window, race
windows of 300 frames after the start (4-6 per run), RTX 4070 SUPER. Busy time is the cost. The frame's first-to-last
span is not: it includes waiting for the window to take the frame.

Caveat: the GPU clocks down when it has little to do, so the same work takes longer at light load (the fixed-size
present pass: 0.77 ms without MSAA, 0.24 ms with it). Settings are compared at the same MSAA level. Totals at
different MSAA levels are not directly comparable, and the cost of MSAA itself is larger than the difference shows.

| Setting (1 player, 8x) | No MSAA: busy ms | 8x MSAA: busy ms | Cost of the setting itself |
|---|---|---|---|
| base (all new settings off) | 6.17 | 10.15 | — |
| per-pixel lighting | 6.14 | 10.13 | not measurable (< 0.1 ms) |
| bloom soft threshold | 6.15 | 10.15 | 0.03-0.05 ms (its own pass) |
| modern bloom blur | 6.18 | 10.19 | 0.07-0.22 ms (its own passes) |
| 4x MSAA (base) | — | 5.79 | — |

So none of the new graphics settings is what costs at 8x. The cost is MSAA on top of the 8x resolution:

- the game's passes (`EFB`): 4.1 ms without MSAA, 4.4 ms at 4x, 8.4 ms at 8x;
- the MSAA depth resolve: 0.8-1.3 ms per frame at 8x MSAA, run twice a frame.

### Saving: the MSAA depth resolve (exact)

With MSAA, depth reads need a single-sampled copy of the depth. Aurora resolved **the whole frame** every time a
pass was marked for a depth snapshot, even though `depth_peek` takes a snapshot only when the game asks (at most
30 times a second; none were taken in these races). It also resolved the whole frame for depth copies, though the
only ones in a race are the lens flare's 4x4 probes. Now the snapshot path resolves only when a snapshot will be
taken (`depth_peek::snapshot_due`), and a depth copy resolves only its rectangle plus a 2-pixel margin.

| 1 player, 8x | Depth resolve before | after |
|---|---|---|
| 8x MSAA | 0.8-1.3 ms | 0.001 ms |
| 4x MSAA | 0.5-0.8 ms | 0.001 ms |

Captures at 8x and 4x MSAA (step 2100): pixel-identical before and after.

### Declined: 8x MSAA using 4x when the resolution already supersamples

Tried and measured, then **declined by the user (too hacky)**. When the frame is at least twice the window's size
both ways, 8x MSAA on top barely shows: shown at window size, 8x vs 4x MSAA at resolution 8x differs by at most
14/255, and only 0.04% of pixels change by more than 4/255 (`gfx-captures/ppl/G2-msaa8-vs-4-at-8x.png`: 8x, 4x,
difference x12). Using 4x automatically there halved the game's passes (busy 9.1 -> 5.1 ms with the depth fix).
It is not in the code: the MSAA choice is used as set. Choosing 4x MSAA by hand at 6x/8x resolution gives the same
saving. MSAA at 6x on a 2560-wide window costs 4.9 ms busy with 8x MSAA.

### "Auto" resolution per screen

(Corrected in the next section: the frame was the window's size, but the picture shown was only part of it, enlarged.)
Already there: Resolution "Auto (window size)" renders the frame at the window's size. All screens are parts of
that one frame, so each screen matches its share of the window at any screen count. Nothing to add. A supersampled
"Auto" (for example twice the window) would only replace the fixed multipliers by window-relative ones.
The menu's "recommended" mark already points at about twice the window's width.

### Before and after (this branch)

| 1 player, 8x resolution, 8x MSAA (busy ms, 5 windows of 300 frames) | before (timer only) | after |
|---|---|---|
| GPU busy per frame | 10.16 | **9.14** |
| of which depth resolve | 0.8-1.3 | 0.001 |

### Checks

- Visual-Check 7/7 at default settings (Auto resolution, no MSAA): identical to a 5d8df212 build.
- 1 player, 8x resolution, 8x and 4x MSAA (step 2100): pixel-identical to the build before.
- Visual-Check at 8x resolution + 8x MSAA, 8 screens: **not pixel-repeatable even between two runs of the same
  5d8df212 build** (7-1668 pixels of 27 million differ, up to 52/255, scattered single pixels). The branch differs
  from the base by the same amount (1-1167 pixels), so nothing beyond that noise; a strict 7/7 is not possible at
  this setting.
- M8 PASS, B8 PASS (default settings).
- Default settings unchanged: without MSAA the resolve code does not run, and the timing log is off unless asked.

## Auto resolution draws the picture at the window's size (Dec 9, 2026)

The user saw heavy floor shimmer and a doubled, "3D without glasses" look at resolution Auto with MSAA off on a
2560x1369 window; 2x or 3x with MSAA fixed it. The log said `Using framebuffer size 1659x1369`, which looked like
Auto keeping the Wii's 640x528 shape and stretching it 1.54x.

**What was really happening.** The 1659x1369 size lasts only until the game sets its display policy (a frame or two);
from then on the old build rendered 2560x1369 (new log line `Render size WxH for window WxH` after every change). The
real cause is the display copy: the picture on screen is the game's copy of **608x456 of its 640x528 frame** (MKW
races), so at Auto that copy was 2432x1182 and was enlarged unevenly, 1.05x wide and 1.16x tall, to fill the window.
That enlargement softens everything and makes fine floor textures crawl. At 2x/3x the copy is larger than the window
and is shrunk instead, which is why those looked right.

**Fix (aurora `window.cpp`).** Auto now sizes the frame from the area the picture is shown in and the display copy's
source size (recorded at each display copy, `set_display_copy_source`): frame = shown size x 640/608 by 528/456. On
2560x1369 that is 2695x1585, and the copy comes out at exactly 2560x1369, one pixel per window pixel. The shown area
follows the display setting: the whole window (stretch), 16:9 bars, or 4:3. The multipliers (1x-8x) are unchanged.
One resize happens when the first display copy arrives, none after.

| Auto, window 2560x1369 (headless, step 600) | render size | picture (display copy) |
|---|---|---|
| before, any screen count | 2560x1369 | 2432x1182, enlarged to 2560x1369 |
| 1, 4 and 8 screens, windowed and borderless, stretch | 2695x1585 | 2560x1369 |
| 1 and 8 screens, 16:9 setting | 2562x1585 | 2434x1369 (the 16:9 area) |
| 1 and 8 screens, 4:3 setting | 1931x1585 | 1834x1369 (the 4:3 area) |

All screens are parts of the one frame, so each screen gets its share of the window at any screen count.

Capture, 1 player, Auto, no MSAA, step 1800, as shown (`ppl-flicker-out/auto-res-before-after.png`, top before,
bottom after, 2x crop of the kart and floor): the floor and kart edges are visibly sharper; the image's average edge
contrast rose from 7.10 to 8.93.

**GPU cost** (`AURORA_GPU_TIMING=300`, 1 player, Auto, 2560x1369, busy ms over 5 windows). Auto now draws 22% more
pixels. At this light load the GPU clocks down, so single windows swing widely (1.3-5.3 ms):

| 1 player, Auto | before | after |
|---|---|---|
| no MSAA | 4.59 | 4.31 |
| 4x MSAA (two runs each) | 2.90, 3.12 | 4.06, 4.92 |

So roughly 1-2 ms more at 4x MSAA, about 5 ms of a 16.7 ms frame in all.

**Settings page.** The Resolution menu shows each choice with the size it renders at in this window ("Auto
(2695x1585)", "3x (2962x1584)", ...; `aurora_get_render_size_for_scale`) and a line under the list on how the chosen
size reaches the screen: one pixel per screen pixel, drawn larger and shrunk (sharper, more GPU work), or drawn
smaller and enlarged (softer), plus the sideways stretch where the Wii's pixel shape is kept (the multipliers in
stretch mode, about 1.10x). "Native (1x)" is now "1x (Wii)". With MSAA off the anti-aliasing setting notes that
edges and distant floors shimmer and that 4x smooths them.

**Defaults for new setups:** a newly written Config.toml has `resolution_multiplier = 0` (Auto) and `msaa = 4`
(was 1x, no MSAA). Existing configs keep their values.

**Checks:** Visual-Check 7/7 identical at a non-Auto setting (2x, no MSAA, 8 screens) against the base build
(a5a0851a + aurora 6b4f335); M8 PASS, B8 PASS (Auto, no MSAA).

## Video settings that apply without a restart (Dec 9, 2026)

**MSAA and per-pixel lighting now change during play.** Picking another anti-aliasing level or turning per-pixel
lighting on or off in F10 > Graphics takes effect at once: the game pauses behind the same "Preparing shaders"
box as at start-up until every pipeline it has used is built for the new setting, then carries on. No model drops
out or draws with an old pipeline afterwards.

How (aurora): `aurora_set_msaa(samples)` is applied at the next frame begin
(`window::apply_pending_surface_changes` -> `webgpu::apply_pending_msaa`) once the render worker is idle: the frame
buffer, its resolve target and the depth buffer are made again with the new sample count, GPU readback is switched
off or on (it exists only without MSAA) and the single-sampled normal buffer is dropped (the recorder asks for it
again). The scene's render-target layout key changes with the sample count, so `begin_pipeline_frame` queues the
warm-up of every known pipeline for it. `aurora_set_per_pixel_lighting` re-queues the warm-up too
(`request_pipeline_rewarm`), and the per-pixel setting is mixed into the draw path's render-target key so materials
whose registers don't change still pick up the new pipelines. A live warm-up gets the same extra threads as the
start-up one. The MSAA depth resolve pipeline is now made at start-up even without MSAA (it was missing when MSAA
was turned on later: "Depth tex copies from multisampled EFB targets are not supported").

How (runtime, `settings_overlay.cpp`): the menu records the change; it is applied between two presented frames
(`AdvancePresentedFrame`), on the game thread, and the wait draws frames that carry only the progress box (game
audio held meanwhile). `MKW_SHADER_WARMUP_WAIT=0` applies it without waiting, as at start-up.

**Aspect ratio (16:9 / 4:3) applies at the next menu or race load.** The game asks `SCGetAspectRatio` when it sets
up a scene's screens; the answer now comes from `MkwWidescreenForSceneLoad` (`dynamic_aspect.cpp`), which takes a
change made in the menu at that moment, never in the middle of a scene. The menu says "Applies at the next menu or
race." until then. Wii Remotes and older controllers (DirectInput) stay restart-only.

Test switch: `MKW_TEST_LIVE_VIDEO=<frame>:<change>,...` (msaa1/2/4/8, ppl0/ppl1, ws0/ws1) makes those changes at
the given presented frames, turns "Skip draws while shaders compile" on as players have it, and logs the skipped
draw count every 60 frames.

| Live change, 1 player race, Auto 2560x1369 | pipelines waited for | wait |
|---|---|---|
| MSAA off -> 4x | 2122 | 1.1 s |
| per-pixel lighting on (4x) | 2383 | 13.7 s (new shaders, never built before) |
| 4x -> 8x | 2123 | 2.6 s |
| per-pixel lighting off (8x) | 1185 | 1.3 s |
| 8x -> off | 0 (already built) | 0.1 s |

Checks: the 1-player race above and an 8-screen race (MSAA off -> 4x before the race, per-pixel lighting on and
4x -> 8x during it): no crash, no skipped draw at any point (skip-unready on), the frames right before and after
each switch are complete pictures (`ppl-flicker-out/live-switch-montage.png`), and the change from one frame to the
next across a switch is the size of normal motion (mean 10-16/255 per pixel, the same as frames without a switch).
Aspect: 4:3 chosen before a race in the M8 menu run was taken at the race's load ("aspect ratio 4:3 from this load
on"); M8 passed with an MSAA switch during the race intro (2115 pipelines, 0.7 s).
