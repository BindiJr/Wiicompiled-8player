# 32. Draw-replay study: how much of 8-screen drawing is the same work repeated?

Part of the [8-player research notes](README.md). Measurement only: nothing drawn changes. Written Dec 3, 2026, as groundwork for the rendering decision in [25](25-performance-roadmap.md) (phases 5 and 6).

## The question

At 8 screens the game draws every model once per screen. Drawing grows from ~3.0 ms at 4 screens to ~6.7 ms at 8 ([17](17-performance.md)). The idea, short of rewriting g3d natively: **draw the world once and replay the recorded GX commands for the other screens**, swapping in each screen's camera. That only works if a model's GX output on screens 2–8 differs from screen 1's in nothing but camera-dependent data (matrices, and maybe lights).

## Method

`MKW_DRAW_REPLAY_STUDY=1` (`runtime/src/hle/draw_replay_study.cpp`) wraps `nw4r::g3d::DrawResMdlDirectly` (PAL `0x80069000`, US `0x80068F60`; one call draws one model's opaque or translucent shapes) and records everything it sends to the GX layer with the GX recorder (`runtime/include/gx_record.h`):
- gather-pipe commands (CP, BP, XF register writes, indexed loads, display-list calls),
- `GXCallDisplayList`,
- every native GX setter, through `GxWorker::Submit` (one entry per call: which call, by its source line, and a hash of its arguments),
- `GXSetArray` with its attribute, so matrix and light arrays can be told from vertex data.

Within a frame, a call with the same model and draw arguments as an earlier one (r3 model, r7/r8 byte code, r9 replacement, r10 draw mode; r4–r6 are the per-screen matrix arrays) is compared with the first:

| Class | Meaning |
| --- | --- |
| identical | the same GX stream |
| matrices | differs only in matrix loads (XF `0x000`–`0x5FF`, indexed position/normal/texture matrix loads, `GXSetArray` of the matrix arrays): replayable by swapping each screen's matrices |
| matrices+lights | also in light registers (XF `0x600`–`0x67F`, indexed light loads, the light array) |
| other | something else differs; the first differing command is counted by name |

`MKW_DRAW_REPLAY_STUDY=time` skips recording (which inflates the times) and only splits the time into first draws and repeats.

## Results (Dec 3, 2026, Luigi Circuit, deterministic boot race, 60 fps, PGO build)

**Time** (`=time`, no recording; ms per frame, ~28 windows of 240 frames each):

| | 4 screens | 8 screens |
| --- | --- | --- |
| Model draws per frame (`DrawResMdlDirectly` calls) | 161 | 335 |
| ‣ first time this model is drawn this frame | 69 calls, 0.62 ms | 104 calls, 0.82 ms |
| ‣ repeats (the same model for another screen) | 91 calls, 0.84 ms | 231 calls, **1.99 ms** |
| All model drawing | 1.46 ms | **2.81 ms** |

A model is drawn ~3.2 times per frame at 8 screens, not 8: screens cull what they can't see. So "screen 1's draws" doesn't cover everything; the right unit is **the first draw of each model in the frame**, whichever screen it's on.

**What differs in the repeats** (`=1`, recorded; shares of recorded time, which recording inflates evenly):

| Class | 8 screens | 4 screens |
| --- | --- | --- |
| first draw | 28% | 41% |
| repeat, identical | 0% | 0% |
| repeat, **matrices only** | **42%** | 41% |
| repeat, matrices + lights/fog | 13% | 8% |
| repeat, state caching only | 7% | 4% |
| repeat, something else | 10% | 6% |

- **No repeat is identical**, as expected: each screen has its own camera.
- **Matrices only** (the per-screen view matrix arrays g3d indexes, set with `GXSetArray`, and matrix loads): the biggest share. That's replayable *exactly*: re-emit the recorded commands with the other screen's matrix arrays.
- **Lights and fog** (`GXLoadLightObjImm` with view-space light positions, `GXSetFog` ranges, channel light masks): per-screen view state. Also replayable, by re-sending those few commands from the screen's own values.
- **State caching:** one stream has extra state commands (texture loads, z-compare location, BP mask) that the other skipped because the model drawn just before it had already set them (g3d skips redundant state). A replay that starts each model from known state handles that.
- **Something else** (~10%): mostly the same caching effect in a different order (texture loads vs display-list calls). The study's check ignores order, so it can't tell these apart. Plus a few models whose call-list address differs per screen. These would simply be drawn normally.

**So at 8 screens, about 62 of the 72 points of repeat time are replayable in principle:** roughly **1.7 ms per frame** of the 1.99 ms, before the replay's own cost. At 4 screens it's ~0.7 ms.

## What that means for the rendering decision

All drawing is ~6.7 ms per frame at 8 screens and grows +3.7 ms from 4 to 8 ([17](17-performance.md), Dec 1 profile). Model drawing is 2.8 ms of it. The rest is particles (~0.7 ms), HUD (~0.9 ms), shadows, and the 2D/EFB work around them. Light maps were ~0.7 ms on Dec 1 but are ~0.1 ms now (see the light-map section below). None of the options below touches particles or HUD; those need their own fixes ([25](25-performance-roadmap.md): HUD shared parts drawn once). Particles are camera-facing quads built on the CPU per screen, so their vertex data differs per screen and a command replay wouldn't fit them.

| | A. Per-model command replay | B. Native g3d drawing ([25](25-performance-roadmap.md) phase 5, option B) |
| --- | --- | --- |
| Idea | The first draw of a model in a frame runs as today and is recorded. Later draws of that model for other screens skip the game's draw code and replay the recording with that screen's matrix arrays, lights and fog swapped in. | Rewrite `DrawResMdlDirectly` and the material/shape loaders natively, setting aurora's state directly. |
| What gets faster | Repeats only (~2 ms at 8P) | First draws and repeats (all ~2.8 ms), at every screen count |
| Expected gain at 8P | ~1.0–1.5 ms (ideal 1.7, minus replay cost and fallbacks) | ~1.5–2 ms if native code is 2–3× faster than translated (the native loaders tried so far were not faster, [25](25-performance-roadmap.md)) |
| Gain at 4P | ~0.5 ms | ~0.7–1 ms |
| Exactness | By construction for matrices (same commands, other screen's arrays); checked with a check mode comparing replay against the real draw, and with [31](31-visual-check.md) | Checked piece by piece with check modes and [31](31-visual-check.md) |
| Effort | ~1 week: recorder (exists), replay with patching, check mode, fallbacks | Weeks |
| Risk | Medium: anything a model's draw reads that differs per screen and isn't in the patched set would draw wrong. The study shows what that set is (matrices, lights, fog), and the check mode catches the rest | High: a large rewrite, but contained by the piece-by-piece order |
| Combines with | B later (replay what B draws) | A |

**Outcome (Dec 3, 2026):** A was chosen and built: [33](33-draw-replay.md). It is exact, but gives no net gain (about −0.2 ms of idle per frame at 8P), because a replay still has to send the draw's GX output, which is most of the draw's cost. The expected gain in the table below did not hold.

**Recommendation at the time:** A first. It targets exactly the part that grows with the screen count, the study already shows what has to be patched, and the tools to prove it exact now exist ([31](31-visual-check.md), the GX recorder, check modes). B is the longer road for 4P and for first draws; it remains possible afterwards. Not yet measured for A: the replay's own cost, and how the GX worker's load changes (it receives the same commands either way, so it should stay about the same).

## Light maps: identical per screen, and no longer expensive

The same study also wraps `EGG::LightTexture::Draw` (PAL `0x8022DCE8`), `EGG::LightTexture::CopyFromEFB` (PAL `0x8022E410`) and `EGG::DrawPathLightMap::DrawImpl` (PAL `0x802218EC`), 8 screens:

- **16 light-texture draws per frame** (2 light textures × 8 screens), **0.07 ms** in total (time mode). Every repeat sends the same GX commands as the first screen's. The only recorded difference is `GXInitTexObj`'s snapshot of the texture object's *previous* bytes, which isn't drawn.
- **16 copies per frame, 0.02 ms.** They differ only in the destination: each screen has its own light-texture buffer, filled from identical drawing.
- `DrawPathLightMap::DrawImpl` isn't called during the race.

So "light maps once per frame" (roadmap 3c) would be exact, not a visual change. But it would save about 0.1 ms, not the ~0.7 ms in [17](17-performance.md)'s Dec 1 profile: most of that was the game thread waiting on the GX worker for each copy, and deferred EFB copies (on by default since Dec 3) removed it. Not worth doing now.

## HUD: where its ~0.8 ms goes (8 screens)

Sampler focus on `Section::Draw` and `LayoutUIControl::Draw`, with a link-map relink of the same objects to name the runtime addresses (ms per frame):

| Part | ms |
| --- | --- |
| `Section::Draw` (all HUD cells) | ~0.8 |
| ‣ `LayoutUIControl::Draw` | ~0.65 |
| ‣‣ `MainLayout::Draw` | 0.37, of which `PicturePaneManager::Draw` 0.32, `TextPaneManager::Draw` 0.04 |
| ‣‣ `MainLayout::Update` | 0.15 |
| ‣‣ `MainLayout::Animate` | 0.10 |

- The "unnamed runtime function" seen earlier at `exe+0xAB660` is only the call thunk into `MainLayout::Draw` (`InvokeDirectCpu<0x805D2B7C>`), not runtime overhead. The same holds for `ControlGroup::Draw`, `Page::Draw` and `Section::Draw` thunks.
- Layouts update and animate inside their draw. The study's `MainLayout::Update` site (PAL `0x805E91BC`, time mode) counts **60–68 layout updates per frame, 0.14 ms**. Only ~6 are a layout updated a second time in the same frame (~3% of that time), so that isn't wasted work worth chasing. Those few might animate twice per frame, which is a possible correctness lead rather than a performance one.
- So the HUD cost is ~60 layouts across 8 cells, mostly drawing picture panes. There's no quick exact fix. Drawing shared parts once would need to know which panes are the same in every cell: a separate study.

## Tools left in place

- `MKW_DRAW_REPLAY_STUDY=1|time` (this study; off by default, `runtime/src/hle/draw_replay_study.cpp`). Hooks: `DrawResMdlDirectly`, `LightTexture::Draw`, `LightTexture::CopyFromEFB`, `DrawPathLightMap::DrawImpl`, `MainLayout::Update` (`MainLayout::Draw` is already wrapped by the 8-view wipe code). Each logs its own summary line every 240 frames with draws. Another site is one wrapper with a key.
- The GX recorder in `runtime/include/gx_record.h`, now also recording native GX setters (through `GxWorker::Submit`, with their source line) and `GXSetArray`. A replay implementation would start from it.
- The camera-dependent calls are recognised by their recorded lambda's source line (`gx_lighting.cpp:69`, `gx_pixel.cpp:71`, all of `gx_transform.cpp`); update `SubmitMask` in the study if those files change.
