# Rendering / GX / graphics-enhancement audit (read-only)

Repo `D:\mariokart_8_player\Wiicompiled`, branch `eight-player-split-screen` (HEAD f6ef17a1), fork base f46a7bf0.
Submodule `aurora-main`, fork base ea13f1d (100 commits, 60 files, +7898 / -633; the rendering part is
39 files, +5845 / -375).

Marking: **[V]** = verified by reading the code at the cited lines. **[I]** = inferred (estimate, or a
conclusion drawn from code I read without tracing every caller). Line numbers are for HEAD on Dec 10, 2026.
Paths are relative to the repo root; aurora paths start with `aurora-main/`.

Line counts that differ from the brief: `draw_replay.cpp` is 1867 lines (brief: 1783),
`detail_culling.part.h` is 2545 (brief: 2425), `pipeline_popin_log.cpp` lives in `runtime/src/hle/`
(64 lines), not `runtime/src/`.

---

## 0. One premise in the brief does not match the tree

The brief says doc 33 calls draw replay "parked, candidate for retirement". What the tree says:

- `docs/8-player/33-draw-replay.md:3` "Off by default (`MKW_DRAW_REPLAY`)"; `:128` "It does not make
  8-screen drawing faster on this build, so it stays off"; `:621` (Dec 7) "the game thread is faster, the
  frame is not". `docs/8-player/36-performance-attempts.md:25-26` status "experiment (off)". [V]
- Backlog P14 (`docs/8-player/40-backlog.md:87`) lists `MKW_DRAW_REPLAY` as a *later* candidate to become
  the default, i.e. the opposite direction of "retire". [V]
- It is switched **on** in the check and training configurations: `Launcher/Merge-Branch.ps1:96`,
  `Launcher/Remote-Build.ps1:104` (`MKW_CHECK_SWITCHES = 'AURORA_GEOMETRY_REUSE=1,MKW_GX_DL_DIGEST=generation,MKW_DRAW_REPLAY=1'`)
  and `Launcher/Train-Pgo.ps1:105` (PGO training runs with all three). [V]
- `runtime/src/hle/draw_replay.cpp` was last committed Dec 10, 2026 (4c38efcd "cheaper recording,
  compiling and checking"). [V]

So draw replay is not parked: it is opt-in in code, on in the merge check and in PGO training, and still
being worked on. Removing it would change the configuration the playtest build is checked and
profile-trained with. Whether the user's own launcher sets it I did not verify (P14's wording implies it
does) [I]. **Needs a decision before any removal**; the sizes below say what each choice costs.

---

## 1. Experiments and studies compiled in

All four files are always compiled and their hooks always registered (`REGISTER_NATIVE_WRAPPER_AS` is
unconditional); "off" means the wrapper forwards after one cached mode check. [V]

### 1a. `runtime/src/hle/draw_replay.cpp` (1867 lines)

- **What:** records the GX output of a model's first draw in a frame on a tape and re-sends it for the
  other screens with that screen's camera data (`:1-34`). [V]
- **Default:** off. `MKW_DRAW_REPLAY` unset/0 = off, `check`, `survey`, `1` (`:94-116`). NTSC-U only: any
  other region forces it off (`:100-103`). Sub-switches `MKW_DRAW_REPLAY_PROFILE` (`:358`),
  `_NATIVE` (`:597`), `_BYREF` (`:762`); all five names registered in `runtime/src/env_switches.cpp:42-46`. [V]
- **Hooks: 5** – `DrawResMdlDirectly` 0x80069000 (`:1771`), `G3DState::LoadFog` (`:1827`), three
  texture-SRT loaders (`:1842`, `:1856`, `:1867`). [V]
- **What it drags into the GX layer** (this is the real cost, not the file itself):
  - `runtime/include/gx_record.h` (266 lines, new in the fork) is included by `runtime/include/gx_worker.h:12`,
    and **every** `GxWorker::Submit` now starts with `if (GxRecord::Active())` and carries a second copy of
    its body for the recording case (`gx_worker.h:63-87`), plus `SubmitRecorded` (`:99-106`). [V]
  - Tape taps in upstream GX entry points: `gx_dl.cpp:1482-1483`, `gx_fifo.cpp:935-943`,
    `gx_stubs.cpp:17-28`, `gx_vertex.cpp:233-237`, `gx_transform.cpp:147,166,182,190,213`,
    `gx_lighting.cpp:66`, `gx_pixel.cpp:70`, `gx_texture.cpp:714`. [V]
  - `GX_HLE_FIFO_WriteBurstByRef` (`gx_fifo.cpp:965-985`): the worker reads a burst from the tape's own
    memory by raw pointer; only draw replay calls it. [V]
  - Unguarded `__builtin_ia32_rdtsc()` at `draw_replay.cpp:364,367,823,826,1392,1561,1674` (x86 only). [V]
- **Verdict:** cannot be removed without the decision in section 0. If retired: delete the file, the tape
  half of `gx_record.h`, `SubmitRecorded`, `WriteBurstByRef`, the `TapeNative` taps, 5 switches.
  **About 2,150-2,250 lines** [I]. If kept: it is correctness-checked (`check` mode, 16 trust checks then
  every 64th repeat re-checked, `:118-121`) and that check mode must stay with it.
- **Dependency that blocks a blind delete:** the `DrawResMdlDirectly` wrapper is the only caller of
  `DrawReplayStudyModel` (`:83`), and `vi.cpp:945` calls `DrawReplayStudyEndFrame()`.

### 1b. `runtime/src/hle/draw_replay_study.cpp` (505 lines)

- **What:** measurement only (`:1-20`); classifies how much of model drawing is repeated per screen. The
  question is answered (doc 36 line 24: "done (measurement)"). [V]
- **Default:** off; `MKW_DRAW_REPLAY_STUDY=1|time` (`:44-53`). [V]
- **Hooks: 4** – `LightTexture::Draw` (`:462`), `DrawPathLightMap::DrawImpl` (`:475`),
  `LightTexture::CopyFromEFB` (`:491`), `MainLayout::Update` (`:505`). [V]
- **Trap:** two of these hooks carry **production** behaviour. `LightTexture_Draw_8022dce8` calls
  `GxBloomMarkLightTextureDraw` (`:449-460`) and `LightTexture_CopyFromEFB_8022e410` calls
  `GxBloomMarkLightmapCopy` (`:479-489`): the night racer lighting and the light-map marking for aurora
  run through a file named "study". `gx_bloom.cpp:103` even documents it ("draw_replay_study.cpp holds the
  hook"). Deleting the file as-is silently breaks racer lighting. [V]
- **Verdict:** remove outright after moving those two hooks (about 25 lines) into `gx_bloom.cpp`. The
  other two hooks (`DrawPathLightMap_DrawImpl`, `MainLayout_Update`) exist only for the study and go away,
  which removes two wrappers from per-frame hot paths. **About 470 lines** plus `GxRecord::Note`/`Scope`
  (the non-tape half of `gx_record.h`, about 60 lines) if draw replay's `survey` mode does not need it [I].

### 1c. `runtime/src/hle/lod_study.cpp` (422 lines)

- **What:** CSV dump / trace of model directors and clip infos (`MKW_LOD_STUDY`), a distance-scale
  prototype (`MKW_LOD_SCALE`, `MKW_LOD_SCALE_CULL`) and `MKW_LOD_KART_FAR=hide` (`:1-33`). The file states
  "Developer switches only: with none of [them] set, nothing here changes anything" (`:1-3`). [V]
- **Default:** all off (`:61-95`, `:336-346`). [V]
- **Hooks: 2** – `ClipInfoMgr::UpdateScreenInfo` (`:387`), `ClipInfo::Init` (`:399`); plus
  `LodStudyAfterScnRoot` called from the production `ScnMgr_UpdateScnRoot` hook
  (`eight_view/detail_culling.part.h:2491,2525`). [V]
- `MKW_LOD_KART_FAR` is parsed twice, here (`:338`) and in `detail_culling.part.h:2484`. [V]
- **Verdict:** the dump/trace (about 250 lines) is disposable. `MKW_LOD_SCALE` is a behaviour-changing
  prototype behind an `OptIn` tier (`env_switches.cpp:121-123`); doc 36 line 32 lists distance culling as
  "parked (visual change, needs OK)". Either remove outright (**about 420 lines**, 5 switches, 2 hooks, one
  call in `detail_culling`) or move behind a compile-time `MKW_DEV_STUDIES` option. Nothing else depends
  on it. [I for the sizes]

### 1d. `runtime/src/hle/split_screen_experiment.cpp` (590 lines) – **not an experiment; misnamed**

- **What it is now:** the shipping split-screen frame-rate controller (native 60 / 60i / 30, Auto with
  windows, backoff and learning; `:1-56`, `JudgeWindow` `:259`), the `GameScene::SetFramerate` hook
  (`:550`) and the **`RaceScene::OnCalc` hook (`:590`) that drives the whole 8-view race tick**
  (`EightViewRaceTick`, `PAD_HLE_NoteRaceTick`, `FrameCaptureRaceStep`, `:557-565`). Its own header says
  the original experiment "is history" (`:1-3`). [V]
- **Default:** on (Auto for 5-8 player races). `MKW_FRAMERATE` is tier `Setting`. [V]
- It also hosts eight unrelated config accessors (`EightPlayerSettingSpectatorScreens` ...
  `GameSettingUnlockAll`, `:63-71`) that only forward to `RuntimeConfigFile`. [V]
- Still logs under the tag `"exp"` (`:111`). [V]
- **Verdict: must stay.** Rename to `race_frame_rate.cpp`, move the accessors to where the config lives,
  move the `RaceScene_OnCalc` hook to `eight_view_mode.cpp`. Removable: only the test scaffolding
  (`MKW_EXP_SLOW_*`, `MKW_TEST_FRAMERATE_FLIP`, `MKW_EXP_LOGIC_RATE`, `:368-425`, about 60 lines), and
  those are used by tests, so keep unless the tests go. [I]

### 1e. Similar files

- `runtime/src/hle/kart_flags_probe.cpp` (104 lines): `MKW_EXP_KART_FLAGS` read-only probe, no hook of its
  own, called from the `RaceScene_OnCalc` hook. Disposable. [V]
- `runtime/src/hle/pipeline_popin_log.cpp` (64 lines): named a log, but it also sets policy
  (`aurora_set_small_copies_wait_for_pipelines`, `:36`). [V]
- aurora `AURORA_PIPE_IDENT` (`aurora-main/lib/gx/command_processor.cpp:270-437` plus about 90 lines
  inside `push_gx_draw`, `:1038-1185`): an off-by-default second pipeline-lookup accelerator that
  *replaces* the on-by-default front table when enabled (`:1044`). Two mechanisms for one job, one of them
  never on. **About 250 lines** removable if it is not adopted. [V for the code, I for the size]
- aurora draw-skipping diagnostics inlined at the top of `push_gx_draw`
  (`AURORA_SKIP_ADDITIVE`, `AURORA_TRACE_ADDITIVE`, `AURORA_SKIP_BLEND`, `AURORA_TRACE_DSTALPHA`,
  `command_processor.cpp:807-890`, about 85 lines): one-off "G7 Moonview glow" investigation code that
  can drop draws, sitting in the hottest function of the renderer. Disposable. [V]

---

## 2. Optimizations with an old path behind a switch

Tier names are from `runtime/src/env_switches.cpp`. "Fallback size" = what disappears if the switch is
retired in the direction the project is heading; all sizes [I].

| Switch | Where read | Default | Check mode | Fallback that could go | Note |
|---|---|---|---|---|---|
| `AURORA_GEOMETRY_REUSE` | `command_processor.cpp:258-266`; path `handle_draw_run` `:1574-1801` | **off** (on in check/PGO scripts) | `check` (`:1404`, `:1786-1800`) **keep** | Almost nothing: the per-primitive path is still needed for lines, points, merges, >65535 vertices (`:216-218`, `:1586`). Retiring = flip the default, delete about 10 lines of mode parsing | Forces `INDEX_ONCE` on (`:202`) |
| `AURORA_INDEX_ONCE` | `command_processor.cpp:200-208` | off unless geometry reuse | `check` (`:1377-1391`, `:1529`) **keep** | If on becomes the only mode: the merged-primitive branch of `draw_prim` `:1516-1555` (about 40 lines) | Doc 58: worth 0.2 ms |
| `AURORA_PIPE_INCREMENTAL` | `command_processor.cpp:946-951` | **on** | `check` (`:964-984`) **keep** | `sIncremental == 0` branch: 2 lines | Already the default; only the kill value is left |
| `AURORA_PIPE_FRONT` | `command_processor.cpp:1029-1034` | **on** | `check` **keep** | `0` value: a few lines | |
| `AURORA_PIPE_IDENT` | `command_processor.cpp:1038-1043` | off | `check` | The whole feature, about 250 lines (see 1e) | Decide: adopt or delete |
| `MKW_GX_DL_DIGEST` | `runtime/src/hle/gx/gx_dl.cpp:939-949` | hash always (`OptIn` tier; `generation` in scripts) | `check` (`:989-996`) **keep** | The hash-on-every-call branch is 3-4 lines in each of the two caches; the digest fields stay for `check` | Small code win; it is a trust-policy change, not a cleanup |
| `MKW_GX_LAYOUT_HASH` | `gx_dl.cpp:553-557` | by parts (on) | `check` **keep** | `full` mode: one condition | |
| `MKW_GX_VTX_SHADOW` | `runtime/src/hle/gx/gx_vtx_shadow.cpp:29-42` | on | `check` **keep** (this is the proof the game-thread copy is exact) | `Off` mode: scattered early-outs, about 20 lines | Upstream feature the fork reworked (`gx_vtx_shadow.h` 350 lines upstream; `.cpp` 598 new) |
| `MKW_GX_VTX_SHADOW_FAST` | `gx_vtx_shadow.cpp:299-305` | on | – | Byte-at-a-time parser branch in `FeedFifo`, about 30-40 lines | |
| `MKW_GX_VTX_SHADOW_INLINE` | `gx_vtx_shadow.cpp:417-420`, applied `gx_init.cpp:29` | on | – | a flag and one branch | |
| `MKW_GX_VTX_SHADOW_DL` | `gx_vtx_shadow.cpp:473-479` | on | forced on by check | one branch | |
| `MKW_GX_VTX_SHADOW_DLCACHE` | `gx_dl.cpp:971-977` | on | – | uncached walk stays (needed for lists that load vertex registers) | Nothing to delete |
| `MKW_GX_FIFO_FAST` | `runtime/src/hle/gx/gx_stubs.cpp:34-52` | on | – | 4 lines (`:49-52`) | |
| `MKW_DRAW_REPLAY_NATIVE`, `_BYREF` | `draw_replay.cpp:597`, `:762` | on | via `MKW_DRAW_REPLAY=check` | The "call the game's matrix code again" and "copy every burst" paths inside draw replay; about 100-150 lines | Only matters if draw replay stays |
| `MKW_FRAMERATE_SWITCH_AT_FRAME_END` | `split_screen_experiment.cpp:332-338` | on | – | a few lines | |
| `AURORA_UNIFORM_SHRINK` / `_MIN_MIB` / `_FIXED_MIB` | `aurora-main/lib/gfx/frame.cpp:490-530` | new rule | – | "the old rule" (`frame.cpp:525`) | testing |
| `AURORA_DEVICE_LOCK` | `aurora-main/lib/webgpu/gpu.cpp:1160-1169` | on | – | none; `0` reintroduces a known crash (comment `:1156-1159`) | Should not be a switch at all |

Reading: **the switch retirement pass (P14) will remove many names but few lines**, except for
`AURORA_PIPE_IDENT` and draw replay. The check modes (`GEOMETRY_REUSE=check`, `INDEX_ONCE=check`,
`PIPE_INCREMENTAL=check`, `PIPE_FRONT=check`, `GX_DL_DIGEST=check`, `GX_LAYOUT_HASH=check`,
`GX_VTX_SHADOW=check`, `DRAW_REPLAY=check`) are the validation infrastructure and must stay; they are
what makes the "exact" claims in docs 33/58/59 repeatable. The render profile
(`aurora-main/lib/render_profile.hpp`, `AURORA_RENDER_PROFILE`) and GPU timing (`gpu_prof.cpp`) are
profiling infrastructure and should stay too.

A cleanliness problem inside the kept code: mode parsing is a function-local `static const int sMode =
[] { getenv ... }()` lambda repeated at every site (five of them inside `push_gx_draw` alone,
`command_processor.cpp:811, 816, 846, 861, 946, 1029, 1038`). [V]

---

## 3. Mechanism vs policy

### 3a. aurora reads the environment directly: 41 switches, none upstream

- Upstream aurora at ea13f1d has **one** `getenv` (`HOME`, `lib/card/DolphinCardPath.cpp:120`). The fork
  has 41 distinct `AURORA_*` names read by `std::getenv`/`SDL_getenv` across 13 files:
  `aurora.cpp` (7), `command_processor.cpp` (9), `bloom.cpp` (8), `gx.cpp` (3), `frame.cpp` (3),
  `gpu.cpp` (4), `gpu_prof.cpp`, `encoding.cpp`, `pipeline_cache.cpp`, `presentation.cpp`, `texture.cpp`,
  `render_profile.hpp`, `window.cpp`, `input/pad_cache.cpp`. [V]
- They bypass the runtime's registry: `runtime/src/env_switches.cpp` lists only `MKW_*`, so a misspelled
  `AURORA_*` is never reported and has no tier. `docs/8-player/47-env-switches.md:8` says "plus 9
  `AURORA_*`"; the real count is 41. [V]
- Every enhancement option exists twice: a setter with an atomic *and* an env override that wins or ORs
  in. Examples: `gx.cpp:523-534` (per-pixel lighting), `gx.cpp:561-574` (pixel light maps),
  `gx.cpp:581-592` (shadow soft radius), `bloom.cpp:49-63` (soft threshold, modern blur),
  `gpu.cpp:455-463` (racer mask), `texture.cpp:26` (anisotropy), `aurora.cpp:286-291` (MSAA). [V]

### 3b. Game-specific knowledge inside aurora

- `aurora-main/lib/gx/bloom.cpp` recognises the game's bloom by **the order and formats of texture
  copies**: first RGBA8 copy in phase 0 = screen capture, an I8/IA8 copy = luminance, the next RGBA8 =
  threshold, the last RGBA8 = glow (`bloom.cpp:605-632`, described `:5-7`). The runtime only sends a phase
  number. This is a pattern matcher for `EGG::DrawPathBloom` living in the GX translator. [V]
- "Racer" is defined in aurora as "any material with a normalized normal-sourced texgen"
  (`gx.cpp:553-560`, `gx.hpp:540-542`) and the concept is threaded through eight files:
  `webgpu/gpu.cpp:435-485`, `webgpu/gpu.hpp:16,56-60`, `gfx/frame.cpp:631-636`, `gfx/clear.cpp:52,113`,
  `gfx/recording.cpp:131-134,1015`, `gx/gx.cpp:491,552-560`, `gx/shader.cpp:1987-1995,2452-2460`,
  `gx/shader_info.cpp:458-465`. [V]
- Racer key light ("Moonview's warm 1.0/1.0/0.59 key light") is applied in `shader_info.cpp:464-465`;
  shadow strength likewise (`shader_info.cpp:458-461`). [V]
- `bloom.cpp` holds three features under one name: bloom (`:43-700`), light maps (`namespace lightmap`,
  `:702-870`) and the key light (`:871-940`). [V]

### 3c. Policy scattered on the runtime side

- Presets and config-to-aurora application live in three places: `runtime/src/hle/gx/gx_bloom.cpp`
  (night presets `:126-136`, 9 setter calls), `runtime/src/settings_overlay.cpp` (14 `aurora_set_*`
  calls; a UI file applying renderer policy), `runtime/src/main.cpp` (1). [V]
- Four aurora entry points are not in any public header and are declared ad hoc with `extern "C"` in
  `gx_bloom.cpp:104-106,117`: `aurora_set_lightmap_mode`, `aurora_set_lightmap_pixel`,
  `aurora_set_bloom_racer_mask`, `aurora_set_racer_key_light` (defined `bloom.cpp:981-1000`). [V]
- `GxApplyRacerLight` (`gx_bloom.cpp:113-117`) has **no callers**; only `GxApplyNightRacerLighting` and
  `GxApplyBloomRacerMask` are used (`settings_overlay.cpp:2167,2228`). Dead code, and its comment still
  describes the mask as bit 2. [V]
- `gx_bloom.cpp:144-149` applies config to aurora from a namespace-scope static initializer
  (`s_racerLightAtStart`), i.e. before `main`, reading `RuntimeConfigFile` at static-init time. Order
  between translation units is unspecified. [V that it is a static initializer; I that it is fragile]
- `EGG_DrawPathBloom_DrawImpl` patches the game's intensity float around the call and restores it
  (`gx_bloom.cpp:207-214`); fine as mechanism, but the strength policy (`Strength()`, `:88-98`) mixes
  env, "post-processing disabled" bit 0x10 and config in the hook file. [V]

### 3d. Smallest seam

1. **One options struct, one setter.** `AuroraEnhancements { msaa, perPixelLighting, pixelLightMaps,
   shadowSoftRadius, shadowWallFade, bloomSoftThreshold, bloomModernBlur, auxMask, lightmapMode,
   keyLight{gain,sat,cap,cool}, forceAniso }` in `include/aurora/gfx.h`, applied by
   `aurora_set_enhancements(const AuroraEnhancements*)`. The fourteen setters and four undeclared externs
   collapse to it; aurora keeps one atomically swapped copy instead of a dozen separate atomics.
2. **Env parsing moves to the runtime.** A single `ApplyGraphicsOptions()` (new
   `runtime/src/graphics_options.cpp`) builds the struct from `Config.toml` + `EnvSwitches` and is the
   only caller; `settings_overlay.cpp` and `gx_bloom.cpp` call it instead of aurora. The
   enhancement `AURORA_*` names become `MKW_*` entries in the registry (or stay as names but are read in
   the runtime). That removes about 15 `getenv` sites from aurora.
3. **Diagnostics behind one aurora function.** The remaining test/trace switches go through one
   `aurora::debug_flag("NAME")` in a new `lib/debug_flags.cpp`, so upstream files carry a call, not a
   lambda, and the list is in one place (and can be exported to the runtime's unknown-switch check).
4. **Rename, don't redesign, the game concepts in aurora:** "racer mask" -> "aux mask attachment",
   written when a material flag is set; the runtime (or a tiny classifier callback) decides which
   materials set it. Same for the bloom copies: have the runtime tag each copy's role in
   `GX_AURORA_BLOOM_PHASE` (it already wraps `DrawImpl`) instead of aurora inferring roles from copy order.

---

## 4. Overlapping mechanisms

- **Bloom: one implementation, two halves, not two implementations.** `runtime/src/hle/gx/gx_bloom.cpp`
  marks passes and scales strength in guest memory; `aurora-main/lib/gx/bloom.cpp` does the image work.
  The overlap is *within* racer lighting: `GxApplyRacerLight` (dead) vs `GxApplyNightRacerLighting`
  both drive `aurora_set_lightmap_mode/pixel`, and "Glow Off" is implemented twice (strength forced to 0
  in the hook, `gx_bloom.cpp:95-97`, and the game's own post-processing path bit). [V]
- **Shadows: three mechanisms.** (1) shadow fade: runtime redraws shadows one by one with
  `AuroraSetShadowStrength` (`detail_culling.part.h:1972-2292`) and aurora scales a TEV register
  (`shader_info.cpp:458-461`); (2) soft edges: aurora blurs the mask copy (`shadow_soft.cpp`,
  `tex_copy_conv.cpp` +164); (3) wall fade: aurora rebuilds from depth using `GX_AURORA_SHADOW_VIEW_UP`.
  Plus the screen-remap in `DrawShadowsWithScreenRemapped` (`detail_culling.part.h:2141`, 151 lines).
  They are complementary, but the options clash (soft edges/wall fade are skipped under MSAA,
  `shadow_soft.cpp:199-203`) and the code is split across a culling file, aurora and a copy converter. [V]
- **Frame pacing: five layers.** `vi.cpp` `PaceToRetraceBoundary` + present schedule anchor
  (`:803-920`); `PresentLeadNanos` (`vi.cpp:629-`, `MKW_FRAME_PACE_EARLY`, off, "could not be measured",
  `:639-641`); upstream late tick start (`vi.cpp:960-963`, explicitly skipped at 30 fps); the Auto
  frame-rate controller (`split_screen_experiment.cpp`); aurora's presentation pacing and frame
  interpolation. Interpolation rate has three writers: the user's setting, `SetRaceInterpolationOverride`
  (`split_screen_experiment.cpp:72`), and `aurora_set_frame_interpolation_source_fps` per frame
  (`vi.cpp:870`). `VI_HLE_PresentFrame` grew from 109 to 191 lines to host this. [V]
- **Scissor/viewport save-restore and layout-unit maths repeated per part.** The expression
  `g_projectionVector[1] != 0 ? 1/g_projectionVector[1] : 416` (and `[3]`/`228`) appears at
  `divider.part.h:79,108-109,290-291,356,437`, `hud.part.h:236-237,421-422,922-923`,
  `wipe.part.h:457-458` (some with `fabs`, some without); the "save `g_scissor*`, set, restore" pattern at
  `divider.part.h:114-149`, `hud.part.h:768-864`, `wipe.part.h:499-519`. `screens.part.h:192` declares
  itself "the one place for where is screen N", and has `ScissorToCell` (`:215-220`), but the callers
  still hand-roll the rest. A 30-line `LayoutSpace`/`ScopedScissor` helper would replace about 12 copies. [V]
- **Frame capture vs recording: no duplication.** aurora `gfx/recording.cpp` is draw-command recording
  for the render worker, not image capture. Image capture is one path: `runtime/src/frame_capture.cpp`
  -> `aurora_capture_next_frame` -> `aurora.cpp:547-650`. A second, separate readback exists for the
  glitch recorder's brightness probe (`aurora.cpp:659-818`); they share no code but could share the
  staging-buffer readback. [V]
- **Timing sources:** `rprof::ticks()` (`render_profile.hpp:76-82`), `draw_replay.cpp` `Ticks()`,
  `perf_stats.cpp:251`, `core_placement.cpp:582` each read the TSC their own way. [V]

---

## 5. `eight_view/detail_culling.part.h` (2545 lines, 37 hooks)

The name covers about a quarter of the file. Responsibilities, in file order [V from the section
comments and hook list]:

| Lines | What | Belongs in |
|---|---|---|
| 8-177 | Full-detail karts/drivers for spectated CPUs: archive kind, `IsPlayerComputer`, **item roll fix** (`ItemPlayer_Init`, `:126-145`) | `spectator_detail.part.h` |
| 179-478 | Item hold points and throw animations for full-detail CPU drivers (gameplay parity, `MKW_EIGHT_VIEW_ITEM_PARITY`) | `items.part.h` (exists) or `spectator_items.part.h` |
| 480-943 | Culling for screens 4-11: double `ClipInfoMgr::Update` pass (185-line hook at `:675`), real-view culling (`MKW_EIGHT_VIEW_CULL_VIEW`), driver near distance | `culling.part.h` (the actual subject) |
| 945-1023 | Driver animation randomness kept off the race RNG (determinism) | `determinism` / `race_determinism.cpp` |
| 1024-1321 | Per-screen visibility: `ModelDirector` scn options, `ObjFIB`, Ghost Valley Boos, `UpdateVisibility` | `culling.part.h` |
| 1330-1950 | Stale-view check and fix (B9): view rings, `MKW_VIEW_CHECK`, `MKW_TEST_STALE_VIEW`, view-matrix batch; `ViewCheckAfterCalcView` 188 lines | `view_check.part.h` (validation infrastructure: keep) |
| 1952-2332 | Shadows: screen remap, **shadow fade setting**, aurora shadow markers | `shadows.part.h` (graphics option, not culling) |
| 2334-2363 | Four-entry array caps: Lakitu, Blooper, POW, CoinMgr | `screens.part.h` (count plumbing) |
| 2365-2459 | Coin Runners coin piles and stacks | `coin_stacks.part.h` (exists) |
| 2465-2470 | `Audio_RaceMgr_ct` | `audio_3d.part.h` (exists) |
| 2472-2527 | Far karts (no floating drivers), `ScnMgr_UpdateScnRoot`, the call into `lod_study.cpp` | `culling.part.h` |
| 2529-2545 | A "HUD" banner and GX `extern`s for the *next* part | `hud.part.h` |

A cohesive split is five files (`spectator_detail`, `culling`, `view_check`, `shadows`, plus moving four
small groups into parts that already exist). It is mechanical only if order is preserved: these are
`.part.h` fragments of one translation unit (`:1-4`) sharing anonymous-namespace state from
`eight_view_mode.cpp`, so a symbol defined in one section and used in a later one must stay earlier in
include order. Because the hooks are registered by static initializers, splitting does not change
behaviour [I].

---

## 6. Fork changes to upstream aurora files

**Localized (good):** `lib/gx/bloom.cpp` (new, 1008), `lib/gx/shadow_soft.cpp` (new, 248),
`lib/render_profile.hpp` (new, 142), the `GX_AURORA_*` 0x60-0x63 commands (`include/dolphin/gx/GXAurora.h`
+29), `include/aurora/gfx.h` (+88, additive). [V]

**Smeared (painful to merge), worst first:**

1. `lib/gx/command_processor.cpp`: +1160 / -10 in 24 hunks; the file more than doubled (about 1000 ->
   2154). `push_gx_draw` went from 151 to **537 lines** with five mode switches, the pipeline front table,
   pipe-ident, check modes, diagnostics and profiling counters woven through the upstream body; `process`
   134 -> 157; `draw_prim` rewritten around index-once; `handle_draw_run` (228) new. Any upstream change to
   draw submission conflicts here. [V]
2. `lib/gx/gx.cpp`: +217 / -109. `populate_pipeline_config` (155 lines upstream) was rewritten into
   `populate_pipeline_config_sections` (171); a rewrite of an upstream function is the worst kind of diff.
   `lib/gx/regs.cpp` (+40 / -26) changes every register table row to carry a section mask. [V]
3. `lib/window.cpp`: +390 / -71, 14 hunks (display policy, gamepad handling, pump profile). [V]
4. `lib/gfx/frame.cpp`: +343 / -20 in 21 hunks (uniform staging sizing, glitch-recorder waits). [V]
5. `lib/aurora.cpp`: +457 / -8 in 23 hunks, but 323 lines are one contiguous block (frame capture BMP
   writer `:547-650`, brightness probe `:659-818`, present trace `:826-865`). [V]
6. `lib/webgpu/gpu.cpp`: +213 in 16 hunks; the racer mask threads through init, resize, shutdown. [V]
7. `lib/gx/shader.cpp`: +138 / -19 in 9 hunks inside `build_shader_source` (1321 -> 1422 lines). [V]
8. `lib/gfx/presentation.cpp` (+216, DWM/DXGI), `recording.cpp` (+195 in 22 small hunks),
   `tex_copy_conv.cpp` (+164), `pipeline_cache.cpp` (+105 / -18, 13 hunks). [V]

**How to shrink the diff surface** (no behaviour change intended; all [I]):

- Move contiguous fork blocks to new files, leaving a call in the upstream file:
  `aurora.cpp:547-865` -> `lib/gfx/frame_capture.cpp`, `brightness_probe.cpp`, `present_trace.cpp`
  (removes about 320 lines from the diff of an upstream file); `window.cpp:688-816` pump profile ->
  `lib/pump_profile.cpp`; `presentation.cpp` DWM/DXGI block -> `lib/gfx/display_info_win32.cpp`;
  `frame.cpp` uniform sizing (`:447-570`) -> `lib/gfx/uniform_sizing.cpp`; racer mask in `gpu.cpp:431-485`
  -> `lib/webgpu/aux_mask.cpp`.
- In `command_processor.cpp`: move `GeometryCache` + `handle_draw_run` + `PendingIndices` +
  `flush_pending_indices` to `lib/gx/geometry_cache.cpp`; move the pipeline lookup (front table,
  incremental, ident, checks; `push_gx_draw:926-1250`) to `lib/gx/pipeline_front.cpp` behind one
  `resolve_pipeline(cache, prim, fmt, lineMode)`; delete the draw-skip diagnostics. That would take
  `push_gx_draw` back to roughly its upstream shape plus two calls, and the diff of the upstream file from
  +1160 to an estimated +150.
- Offer `populate_pipeline_config_sections` and the register section masks upstream: it is a
  game-independent optimization with a byte-exact check mode, and it is the hunk that will otherwise
  conflict on every upstream TEV/XF change.
- Apply section 3d so 41 env lambdas stop being hunks in 13 upstream files.

---

## 7. Portability

- **Windows-only, but guarded with a fallback (fine):** DWM refresh rate and DXGI video-memory budget
  (`lib/gfx/presentation.cpp:27-32, 323-337, 384-450, 478-510`; libraries loaded at run time), the
  pump-profile window procedure (`lib/window.cpp:695-738`), thread priority in `input/pad_cache.cpp`. On
  other systems the stats read 0. [V] The `videoMemoryBudgetMiB` etc. fields are exposed in the public
  `AuroraStats` with DXGI named in the comment (`include/aurora/gfx.h`), so the *interface* is
  Windows-shaped; the uniform shrink rule depends on those readings (`frame.cpp:~519-530` comment) and so
  behaves differently where they are 0. [V for the fields, I for the behavioural consequence]
- **x86-only without a guard:** `__builtin_ia32_rdtsc()` in `runtime/src/hle/draw_replay.cpp` (7 sites,
  listed in 1a). Upstream ships macOS sources (`guest_flat_memory_macos.cpp`, `external_audio_macos.cpp`),
  so an Apple-silicon build of this file fails [I]. `perf_stats.cpp:251` uses `__rdtsc()` under
  `_WIN32` only (assumes Windows = x86). `render_profile.hpp:15-17,76-82` is guarded but returns 0 on
  non-x86, so `AURORA_RENDER_PROFILE` silently reports nothing there. [V]
- **Compiler-specific:** `__PRETTY_FUNCTION__` in `runtime/include/gx_worker.h:64` (clang/gcc only) used
  as a type name registry for the recorder. [V]
- **Region-specific:** draw replay is NTSC-U only (`draw_replay.cpp:100-103`; small-data offset
  `kSmallDataStart = -27328`, `:133`), yet it is in the default check configuration. [V]
- **Backend/driver assumptions:** `ImplicitDeviceSynchronization` is required to avoid a known crash in
  Dawn's D3D12 sampler-heap cache (`lib/webgpu/gpu.cpp:1153-1169`); when the adapter lacks the feature
  the code only warns and runs with the race (`:1166-1168`). Racer mask adds an R8 colour attachment with
  MSAA resolve (`gpu.cpp:440-452`); shadow soft edges are disabled under MSAA (`shadow_soft.cpp:199-203`).
  I found no GPU-vendor checks in the fork's diff (the only "vendor" hits are gamepad vendor ids and the
  DXGI adapter match). [V]
- **Thread affinity / core placement:** aurora's FIFO thread asks for `Affinity::SharedCache`
  (`lib/gx/fifo.cpp:157`, upstream). The fork's core placement is `runtime/src/core_placement.cpp`
  (730 lines, Windows CPU sets, `__rdtsc`), outside this audit's area but tied to the "slow start"
  finding in doc 33. [V for existence, not audited]

---

## 8. Global state and thread ownership

Threads in the render path: game thread -> runtime GX worker (`gx_worker.cpp`) -> aurora FIFO thread
(`lib/gx/fifo.cpp`, upstream) -> render worker (`render_worker.cpp`) -> pipeline compile threads.
Ownership is stated in comments only; nothing asserts it.

- `aurora-main/lib/gx/gx.hpp:595-631`: `gProj`, `gProjPerspective`, `gViewport`, `gUp`, `gStrength`,
  `bloom::gPhase`, `lightmap::gTraceDraws` are plain `inline` globals. They are written in
  `handle_aurora`/`set_phase` and read in `push_gx_draw`, `GXFrameBuffer.cpp:202-206`,
  `shader_info.cpp:458`; all of those appear to run on the FIFO thread, so it is consistent, but only by
  convention. [V for the sites, I that all are the FIFO thread]
- **Raw pointers across threads with a heuristic lifetime:** bloom payloads carry `gfx::TextureRef*` and
  `WGPUTextureView` from the FIFO thread to the render worker; lifetime is "kept in a deque of the last
  512 textures" (`bloom.cpp:76-82`) and "the last 8 mask views" (`:106-124`). Correct while a frame queues
  fewer than that; nothing checks it. [V]
- `GX_HLE_FIFO_WriteBurstByRef` (`gx_fifo.cpp:965-985`): the GX worker reads tape memory owned by the game
  thread; the contract ("`GxWorker::Sync` before changing or freeing") is a comment. [V]
- **Unbounded caches:** `shadow_soft.cpp:53-54` `g_masks` / `g_depths`, keyed by screen rectangle, are
  never erased (only two uses, both inserts, `:218`, `:229`). Every window resize or resolution-scale
  change adds entries holding textures. The bloom equivalents are capped at 16 / 8 with FIFO eviction
  (`bloom.cpp:451-452, 484-485, 782-783`). [V]
- `lightmap::g_dests` (`bloom.cpp:752, 808-809`): light-map destinations are remembered by guest pointer,
  capped at 64, never cleared between scenes; a later texture at a reused address is treated as a light
  map (`:842`). [V for the code, I for the consequence]
- Function-local statics in `push_gx_draw` (`sScratchConfig` `:939`, `sCheckConfig` `:965`,
  `sPipeFront` `:1028`, trace counters `:815-868`), file statics `sDrawCache`, `sPendingIdx` (a 4096-entry
  array), `sGeometry`, `sInterpolationUniform`: single-threaded by assumption (FIFO thread). They make the
  command processor non-reentrant and untestable in isolation. [V]
- Options are individually atomic (`sPerPixelLighting`, `sPixelLightMaps`, `sRadius`, `sWallFade`,
  `sSoftThreshold`, `sModernBlur`, `sRacerMaskOn`, `lightmap::sMode`), so a settings change is not atomic
  across options and takes effect mid-frame at different points; per-pixel lighting is folded into the
  pipeline key by XOR constants (`command_processor.cpp:923-928`) to compensate. [V]
- `ensure_racer_mask` reads `racer_mask_enabled()` at frame setup while `apply_per_pixel_lighting` reads
  it per material (`gx.cpp:552`); a toggle between the two gives one frame where shaders write an
  attachment that the layout may not have, or the reverse. The layout key covers the attachment
  (`shader.cpp:2452-2460`), which probably makes this safe. [I]
- Runtime side: `gx_bloom.cpp:190-191` (`calls`, `tracedPass2` statics), the static-init config push
  (`:144-149`), `GxVtxShadow` inline globals (`gx_vtx_shadow.h:29,42,50`) are game-thread only and guarded
  by `GxWorker::OnWorker()` early-outs (`gx_vtx_shadow.cpp:423, 440, 448`). `GxRecord` state is
  `thread_local` (`gx_record.h:30-31, 86, 90`): good. [V]
- `VI_HLE_PresentFrame` uses function-local statics for cross-frame state (`s_lastPresent`
  `vi.cpp:853`, `PresentLeadNanos` `:649-651`) next to file-scope "producer-thread only" statics
  (`:620, 625`). [V]

---

## 9. Largest functions (>150 lines) added or grown by the fork

Measured with a brace-matching script on HEAD and on the two merge bases; counts are approximate by a
few lines. [V for the measurement, the tool is a heuristic]

| Function | File:line | Now | Upstream | Note |
|---|---|---|---|---|
| `push_gx_draw` | `aurora-main/lib/gx/command_processor.cpp:797` | 537 | 151 | the main offender |
| `build_shader_source` | `aurora-main/lib/gx/shader.cpp:1010` | 1422 | 1321 | upstream giant, +101 |
| `end_frame_gx` | `aurora-main/lib/aurora.cpp:867` | 368 | 314 | +54 |
| `initialize` | `aurora-main/lib/webgpu/gpu.cpp:948` | 358 | 335 | +23 |
| `handle_aurora` | `aurora-main/lib/gx/command_processor.cpp:1803` | 265 | 245 | +20 |
| `handle_draw_run` | `aurora-main/lib/gx/command_processor.cpp:1574` | 228 | new | geometry reuse |
| `GX__CallDisplayList_80172f64` | `runtime/src/hle/gx/gx_dl.cpp:1481` | 216 | 206 | +10 |
| `VI_HLE_PresentFrame` | `runtime/src/hle/vi.cpp:803` | 191 | 109 | +82 |
| `initialize` | `aurora-main/lib/aurora.cpp:253` | 190 | 167 | +23 |
| `ViewCheckAfterCalcView` | `runtime/src/hle/eight_view/detail_culling.part.h:1736` | 188 | new | |
| `ClipInfoMgr_Update_80787774` | `runtime/src/hle/eight_view/detail_culling.part.h:675` | 185 | new | |
| `populate_pipeline_config_sections` | `aurora-main/lib/gx/gx.cpp:612` | 171 | 155 (as `populate_pipeline_config`) | rewritten |
| `process` | `aurora-main/lib/gx/command_processor.cpp:564` | 157 | 134 | +23 |
| `DrawShadowsWithScreenRemapped` | `runtime/src/hle/eight_view/detail_culling.part.h:2141` | 151 | new | |
| `initialize` | `aurora-main/lib/gfx/frame.cpp:728` | 151 | 161 | not grown |

Unchanged upstream giants for context: `finalize_frame_interpolation` 560, `HleFifoWriteGeneral` 336,
`LoadTexObjImpl` 194. The script does not see into lambdas, so `draw_replay.cpp` (whose logic is spread
over many mid-sized functions) does not show; its `DrawResMdlDirectly` wrapper ends at `:1771`.

---

## Ranked recommendations (benefit / risk)

1. **Decide draw replay's fate first** (section 0). It is the single largest item (about 2,200 lines plus
   taps in 9 GX files and a branch in every `GxWorker::Submit`), and the docs, the backlog and the
   launcher scripts disagree about its status. High benefit either way, risk only in the decision.
2. **Rescue the two bloom hooks out of `draw_replay_study.cpp`, then delete the study** (about 470 lines,
   2 hot-path wrappers). Low risk once the hooks are moved; high risk if someone deletes the file first.
3. **Delete `AURORA_PIPE_IDENT` or adopt it** (about 250 lines in the hottest function), and delete the
   draw-skip diagnostics in `push_gx_draw` (about 85 lines). Low risk: off by default.
4. **Split `push_gx_draw`** into geometry cache + pipeline resolve in new files. Largest single cut to
   the upstream-merge surface. Medium risk; the existing check modes cover it.
5. **One enhancement-options struct; env parsing out of aurora** (41 switches, 13 files, 18 entry points).
   Medium benefit, low risk; also fixes doc 47's count and the missing unknown-switch check.
6. **Move the contiguous fork blocks out of `aurora.cpp`, `window.cpp`, `presentation.cpp`, `frame.cpp`,
   `gpu.cpp`** into new files. Pure code motion, low risk, about 800 lines off upstream-file diffs.
7. **Split `detail_culling.part.h`** into five cohesive parts. Low risk if include order is kept.
8. **Rename `split_screen_experiment.cpp`** and move the config accessors and the race-tick hook out.
   Trivial risk; removes a standing trap (a file called "experiment" that the race depends on).
9. **Remove `lod_study.cpp`** (or compile-time gate it) and `kart_flags_probe.cpp`; delete the dead
   `GxApplyRacerLight`. About 540 lines, low risk.
10. **Fix the small hazards found on the way:** unbounded `g_masks`/`g_depths` in `shadow_soft.cpp`,
    unguarded `rdtsc` in `draw_replay.cpp`, the static-init config push in `gx_bloom.cpp:144-149`,
    `AURORA_DEVICE_LOCK=0` existing as a switch. These are behaviour-adjacent, so they belong in their own
    change, not in the cleanup pass.

Not recommended for removal: every `check` mode in section 2, `MKW_VIEW_CHECK` and the stale-view test
switch, `AURORA_RENDER_PROFILE`, `AURORA_GPU_TIMING`, the brightness probe and present trace (they are the
evidence chain for the performance and glitch docs).
