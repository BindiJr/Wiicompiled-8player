# 34. Level of detail and distance hiding: the floating drivers

Part of the [8-player research notes](README.md). Written Dec 3, 2026. **Decided Dec 3, 2026 (the user): option A, `keep`, is on by default**, in every race (8-player mode, the game's own split screen and single player); `MKW_LOD_KART_FAR=0` gives the game's own behaviour back. The other options stay switches, off by default.

## The problem

At a distance, another player's kart disappears and its driver stays: a driver floating over the road. At the Wii's 480i a kart that far was two or three pixels and nobody saw it. In WiiCompiled the screens are drawn at the window's resolution, so the same kart is 10–15 pixels tall at 1440p, and the missing kart is obvious.

*(picture removed from the repo: default / keep / hide, Luigi Circuit step 1500, `34-far-kart-step1500.png`)*

*Race step 1500 of the visual-check race, one spectator cell, 3× zoom. Left: today, Mario, Peach and Luigi float with no kart. Middle: `MKW_LOD_KART_FAR=keep`. Right: `MKW_LOD_KART_FAR=hide`.*

*(picture removed from the repo: default / keep / hide, step 2400, `34-far-kart-step2400.png`)*

## How the game decides what to draw at a distance

Three layers, all driven by one number per object and screen: the **camera distance** in each object's `ClipInfo`. (US addresses; the PAL ones for hooks are in `runtime/src/hle/lod_study.cpp`.)

1. **The distance.** `ClipInfoMgr::UpdateScreenInfo` (US `0x80782C4C`) builds each screen's frustum and a distance scale at frustum `+88`: `(c · min(fovy, limit))²`. In a race it reads **exactly 1.0** on every screen (fovy 55–67°), so in practice the distance is the plain **squared world distance**. `ClipInfoMgr::Update` (US `0x80783344`) writes it per object and screen slot into `ClipInfo +0x0C + 4·slot`.
2. **Distance hiding (culling).** The same pass marks an object culled (flags `+0x20 + slot`, bit 0) when that distance is beyond the ClipInfo's own limit (`+0x08`, the square of the far distance given to `ClipInfo::Init`, US `0x807837F4`), or when it is outside the frustum. A culled object's models are all hidden together.
3. **Model detail switches.** The ModelDirector screen check (US `0x80558F74`, run for every model and screen by `ScnMgr::UpdateScnRoot`) compares the same distance with a per-model threshold (`[md + 0x48] + 0`, a squared distance) and sets a "don't draw on this screen" bit (`[md + 0x48] + 4`, `1 << screen`). By the model's flags (`md + 4`):

| Flags | Meaning |
| --- | --- |
| `0x20` alone | one model, **hidden beyond** the threshold |
| `0x100` | the near model of a pair: drawn within the threshold |
| `0x200` | the far model of a pair: drawn beyond the threshold |
| `0x2000` with `0x100`/`0x200` | the same, and also by owner: `0x100` only on its owner's screen (`0x10000 << screen` set), `0x200` only on the others, and **then** the distance test: a `0x2200` model is hidden beyond its threshold |
| `0x1000` | skip the check |

Nothing here depends on the output resolution, the window size or the size of a screen cell. The distances are world units.

### What each racer has (dumped with `MKW_LOD_STUDY=1`, 8-screen race)

Thresholds are given as distances (the game stores their squares). Every racer's models share one ClipInfo with radius 120–185 and a far limit of **40,000**: beyond that the whole racer is culled, kart and driver together.

| Racer | Kart | Driver | Other |
| --- | --- | --- | --- |
| **Human (screens 1–4)** | `body` + 4 `tire_*` (`0x2120`): owner's screen only, body within 8,000. Kart `model_lod` (`0x2220`, **8,000**): every other screen, **hidden beyond 8,000** | `model` (`0x100`, 4,000) near, `model_lod` (`0x200`) far, **no upper limit** | `shadow` (`0x20`, hidden beyond 4,000); Bullet Bill `kart_killer` |
| **Spectated (screens 5–8)** | `body` + 4 `tire_*` as one full model on every screen (`0x20`, threshold 100,000: never) | full `model` on every screen (8-view's `MakeSpectatorDriverSingle`) | same |
| **Other CPUs** | `model_lod` only (`0x20`, 100,000: never) | `model_cpu`, no switch | same |

So the floating driver is exactly this: **a human racer's kart seen from another screen, farther than 8,000 units.** The kart's low-detail model (`0x2220`) is hidden there, while the driver's low-detail model (`0x200`) has no limit. CPU and spectated karts never float. The same thresholds would apply in the game's own 4-player split screen (not run yet: `DriverController::Load` uses a different driver limit when the race has one local player); at 480i it was invisible.

Other detail and distance limits seen in the same dump (ClipInfo far distances): items (shells, bananas, mushrooms) **17,000**, item boxes 40,000, `dokan_sfc` pipes 20,000, course flags (`FlagB2-low`) 80,000. Course objects come as `-low` models in this race (`itembox-low`, `FlagB2-low`) with no distance switch. The course model itself has no ClipInfo and is always drawn.

**The driver's own "far" flag.** `DriverController` sets `+180` each frame when the nearest camera is farther than its limit `+172` (4,000 here, the same number as the driver pair's threshold; `DriverController::Load` writes `+172²` into the pair's thresholds). A far driver skips its animation, since the game draws the unanimated-looking low model then.

### How the 8-player mode's culling fits in

Screens 5–8 have no slot in the ClipInfo (4 slots). The spectator culling pass (`detail_culling.part.h`, "Culling for screens 4-7") runs `ClipInfoMgr::Update` a second time with cameras 5–8 and keeps their flags and distances (`g_spectatorDistance`). The screen-check hook puts screen 5–8's distance in place for the call, so **the same 8,000 rule applies on screens 5–8**, and owner bits are cleared there, so a human's kart is always its `0x2220` low-detail model on a spectator cell. That is why most floating drivers are on screens 5–8 (below). The spectator pass changes nothing about the thresholds; it only makes screens 5–8 answer the same question with their own camera. The driver "far" helper (`Driver_NearestCameraDistance`) also counts screens 5–8's distances.

The distance culling idea in [28](28-wild-performance-ideas.md) section B3 (hide more on screens 5–8) would add to this; whatever it does, it should hide a racer's kart and driver together.

### How often it happens

`MKW_LOD_STUDY=trace` counts, per racer and screen, the frames where a driver model is drawn and no kart model is (screens 1–4 also respect culling; 5–8 by the detail bits only). Luigi Circuit boot race, 8 screens, first 4,800 frames (80 s):

| Screen | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| driver without kart (racer-frames) | 5,437 | 762 | 330 | 36 | 10,571 | 12,786 | 13,640 | 13,154 |

56,716 in all: **about 12 floating drivers per frame** across the 8 screens, ~16% as many as karts drawn. With either fix below the count is 0.

## Options

A (the default) is in `eight_view/detail_culling.part.h`; B and C are developer switches in `runtime/src/hle/lod_study.cpp`, off unless set. Times: `Launcher/Bench-Race.ps1`, 8 screens, 60 fps, interleaved runs, PGO+LTO build; pictures: `Launcher/Visual-Check.ps1`, same race (`MKW_RACE_DETERMINISTIC=1`), 7 frames, compared with the default.

**Measured cost (Dec 3, 2026, `Bench-Race.ps1`, 8 screens, Luigi Circuit, undisturbed runs only; "busy" = game thread ms per frame):**

| Switch | Clean runs (busy ms) | Change in what's drawn |
| --- | --- | --- |
| default | 11.66, 10.29 (earlier batch: 10.62) | — |
| `MKW_LOD_KART_FAR=keep` | 12.35, 10.31 (earlier: 10.08) | +~12 low-detail kart draws per frame |
| `MKW_LOD_KART_FAR=hide` | 10.56 (earlier: 10.55) | −~12 driver draws per frame |
| `MKW_LOD_SCALE=3`, `MKW_LOD_SCALE_CULL=0` | 10.38 | more full-detail karts and drivers |

Other sessions were building the whole time, so most runs were marked disturbed and dropped, and **two clean runs of the same setting differ by up to 1.4 ms**. None of the options shows a cost above that noise, and the draw counts say why: a repeated model draw costs ~8.6 µs at 8 screens ([32](32-draw-replay-study.md): 1.99 ms over 231 repeats), so ±12 small draws per frame is **about ±0.1 ms**, too little to measure here. Re-run on a quiet machine to put a number on C (the bench command is in this doc's Files section).

### A. Keep the low-detail kart at any distance (`MKW_LOD_KART_FAR=keep`, the default)

Sets the threshold of every `0x2200` model (a human's low-detail kart) to 100,000, as the game already does for the CPUs' karts. A human's kart is then drawn (low detail) wherever its driver is, up to the racer's far limit of 40,000, where both go.

- **Look:** the kart is there; middle column above. Pixel difference from today: 0.003–0.014% of the frame per step (the floating drivers get karts), nothing else changes.
- **Cost:** about 12 more low-detail kart draws per frame at 8 screens, ~0.1 ms by the draw cost above; not measurable against the noise.
- **Fits the game:** it's how the game treats the other 8 racers.

### B. Hide the driver with its kart (`MKW_LOD_KART_FAR=hide`)

After the screen checks, a racer's driver models get the "don't draw" bit on every screen where none of its kart models is drawn. True to the original ("nothing at that distance"), only consistent.

- **Look:** right column above. The racer vanishes at 8,000; on a large cell that is a 10-pixel kart popping out of view, which is the visible problem in another form. A thin shadow stays (drawn by `ShadowModelsMgr`, not a model; see step 1500).
- **Cost:** saves about the same (~0.1 ms); not measurable.

### C. Move every detail switch out with the resolution (`MKW_LOD_SCALE=k`, `MKW_LOD_SCALE_CULL=0`)

Divides each screen's distance scale (frustum `+88`) by k², so every detail switch (kart full/low at 8,000, driver full/low and its animation at 4,000, the kart shadow model at 4,000) happens k times farther away. With `MKW_LOD_SCALE_CULL=0` the far limits (`ClipInfo::Init`'s distance, scaled by k too) stay where the game has them, so nothing is drawn farther than today; without it, distance culling moves out by k as well (items at 51,000 instead of 17,000 at k = 3).

A resolution-based k: a kart at distance D is `L·H / (2·D·tan(fovy/2))` pixels tall on a cell H pixels tall. The Wii's 4-player cell was ~228 lines; a 1440p window at 8 screens has 720-line cells (k ≈ 3.2), at 1080p 540 (k ≈ 2.4). Same pixel size at the switch ⇒ k = H / 228.

*(picture removed from the repo: default / scale 3, step 1500, `34-scale3-step1500.png`)*

- **Look:** full-detail karts and animated drivers out to 24,000 (k = 3); 0.4–3.4% of pixels change per step, mostly nearer racers now drawn in full detail and their drivers animated. Floating drivers still happen, but only beyond 24,000 (k·8,000), where a kart is 3–5 pixels.
- **Cost:** the one clean run (10.38 ms) is inside the default's range. Full-detail karts and drivers are heavier than the low ones and more drivers animate, so expect a few tenths of a ms at most; needs a quiet-machine bench before it becomes a setting.
- **Side effect:** the driver's `+180` "far" flag also moves out, so more drivers run their animation (CPU time, and their tricks show from farther away).

### D. Combinations

A and C don't overlap: A removes the floating driver at every distance; C raises detail. "A alone" is the smallest change that fixes what the user sees; "A + C" also makes distant karts full detail at high resolutions.

## Recommendation

**A (`keep`) as the default fix. Done: the user agreed on Dec 3, 2026.** Checked after the change with the trace on the 8-screen race: 0 floating drivers with no switch set, and with `MKW_LOD_KART_FAR=0` the same 56,716 as before. It is the smallest change that removes exactly what you saw, it costs about 0.1 ms, it makes human karts behave like the other 8 racers' karts already do, and the captures show nothing else changing. B is consistent too, but it turns "floating driver" into "racer vanishing at 8,000", which is just as visible on large cells. C is a separate choice about sharpness (full-detail karts and animated drivers farther out). If you want it, make it a setting scaled by the cell height (k = cell lines / 228, about 3 at 1440p, 8 screens) after a quiet-machine bench, together with A, not instead of it.

Not checked yet: the game's own 4-player mode and 1-player races with these switches (only the 8-screen boot race was run), and other courses.

## Files

- `runtime/src/hle/eight_view/detail_culling.part.h`, "Far karts": the default fix (A). Hook `ScnMgr::UpdateScnRoot` (PAL `0x80562888`, reached through indirect dispatch: a build adding it needs a full `LocalBuild.ps1`); before the screen checks it raises every `0x2200` model's threshold to 100,000, and logs one `eight-view` line the first time. It applies in every race, not only in 8-player mode. `MKW_LOD_KART_FAR=0` turns it off.
- `runtime/src/hle/lod_study.cpp`: the study and the other options, developer switches only (nothing changes unless one is set). Hooks: `ClipInfoMgr::UpdateScreenInfo` (PAL `0x8078707C`, indirect dispatch), `ClipInfo::Init` (PAL `0x80787C24`); its per-frame work runs from the `UpdateScnRoot` hook above (`LodStudyAfterScnRoot`). The trace and `hide` check 6 or 8 screens whenever 8-player mode is on (`EightViewScreenCount`), however the race was started, else the game's own screen count.
- Switches: `MKW_LOD_STUDY=1` (dump `lod-study.csv` into `MKW_LOD_STUDY_DIR`), `MKW_LOD_STUDY=trace` (floating-driver counts in the log), `MKW_LOD_KART_FAR=keep|hide|0` (keep is the default; `0` the game's own), `MKW_LOD_SCALE=k`, `MKW_LOD_SCALE_CULL=0`.
- Bench used: `.\Launcher\Bench-Race.ps1 -Exe <build>\WiiCompiled.exe -Runs 2 -Configs ([ordered]@{ default = @{}; keep = @{ MKW_LOD_KART_FAR = 'keep' }; hide = @{ MKW_LOD_KART_FAR = 'hide' }; scale3 = @{ MKW_LOD_SCALE = '3'; MKW_LOD_SCALE_CULL = '0' } })`. Build tested: `%LOCALAPPDATA%\Programs\WiiCompiled\LodStudy` (not deployed to Experiment).
- Pictures (`34-*.png`, no longer in the repo): cut from `Visual-Check.ps1` captures (2432×1182 window, so cells of 608×591).
