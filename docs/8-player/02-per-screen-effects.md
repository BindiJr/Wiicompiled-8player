# 2. Per-screen effects and EFB copies

Part of the [8-player research notes](README.md).

Several effects copy part of the framebuffer (the EFB) into a texture and draw with it later. In split-screen many of those copies run once per screen, so they're the effects most likely to break or slow down at 8 screens.

**How to read the tables:** PAL addresses come from [`projects/mkwii/MAP.txt`](../../projects/mkwii/MAP.txt); use them in runtime hooks. USA addresses match the generated code in `BuildWorkspace\generated\build_shards\base_common\` (search `func_<USA address in capitals>`). The translated code calls functions in two forms, `InvokeDirectCpu<0x…u>` and `MKW_STATIC_TRANSLATED_CALL(0x…u, …)`, so grep for both. **[V]** means checked in code, **[I]** means inferred from names or call patterns.

## How a copy flows through the system

```
game effect code
  └─ EGG::CapTexture::copyFromEFB          (most effects)
       └─ GX::SetTexCopySrc / SetTexCopyDst / CopyTex
            └─ runtime gx_copy.cpp          GX_SYNC_INLINE  ← drains the GX worker thread
                 └─ aurora GXCopyTex → copy_tex
                      ├─ source rect scaled from guest coords to internal resolution
                      ├─ copy texture stored at internal resolution, keyed by (dest, w, h, fmt)
                      └─ small depth copies (≤256 bytes) → read back to guest RAM a few frames late
```

## Game side: who copies

Only five functions call `GX::CopyTex` (PAL `0x8016FD74`, USA `0x8016FCD4`) directly **[V]**:

| Function | PAL | USA | Notes |
| --- | --- | --- | --- |
| `EGG::CapTexture::copyFromEFB` | `80214c74` | `80214bd4` | Shared wrapper; nearly every effect goes through it |
| (unnamed, in the ScnMgrRace area) | `805b36e8` | `805a87c0` | Sets a g3d camera viewport, then copies. No static callers, so it's reached through a vtable. Likely the shadow/projection capture **[I]** |
| `RFLiSetupCopyTex` | `800c2550` | | Mii face rendering (offscreen, not per player) |
| `RFLiCapture` | `800c4300` | | Mii, two copies |
| (unnamed, after `RFLMakeIcon`) | `800c4e80` | `800c4de0` | Mii icon |

### How `CapTexture::copyFromEFB` picks its rectangle [V]

- The EFB **origin** (left, top) is passed in by the caller.
- The **size** is the CapTexture's own width/height (u16 at +0 and +2), doubled when its downsample flag is set.
- The size is fixed when the texture is configured (`EGG::CapTexture::configure`, PAL `80214bd0`).

So in split-screen, each caller chooses where on screen to copy from, but the copy size is whatever the texture was set up with. That's the first thing to check for each effect at 8 screens: is the CapTexture sized per screen, or for a full or quarter screen?

### Callers of `CapTexture::copyFromEFB` [V]

| Function | PAL | USA |
| --- | --- | --- |
| `EGG::DrawPathBloom::DrawImpl` | `8021ccc0` | `8021cc20` |
| `EGG::EGG_DOF_DrawMode1` | `8021ef8c` | `8021eeec` |
| (unnamed, next to DOF) | | `8021faa8` |
| `EGG::DrawPathShadowVolume::DrawImpl` | `80220d7c` | `80220cdc` |
| `EGG::DrawPathLightMap::DrawImpl` | `802218ec` | `8022184c` |
| `EGG::LightTexture::CopyFromEFB` | `8022e410` | `8022e08c` |
| `EGG::LightMap::SendToGPU` | `8022ed20` | `8022e99c` |
| `EGG::OutlineEffect::SetupDraw` | `8023e90c` | `8023e588` |
| (unnamed) | | `8023f698` |
| `EGG::EGG__GlobalScreenCapture_Take` | `80240358` (doesn't line up with USA; double-check) | `80244274` |
| `GameScene::draw` | `8051bc78` | `80517804` |
| `LensFlare::Texture::CopyFromEFB` | `8054b1a8` | `80545c6c` |
| `LensFlare::CopyEFBToTexture` | `8054be94` | `80546958` |
| `LensFlareMgr::CopyEFBToTextures` | `8054c834` | `805472f8` |
| `GameScreenEffectsMgr::CopyEFBToLensFlareTextures` | `8054f8e0` | `8054a3a4` |
| `TextureHolder::CopyFromEFB` | `80563db0` | `8055fa30` |
| `MiiRenderMgr::AddMii` | `80781290` | `8076b764` |
| `MiiRenderMgr::CreateAndDraw` | `80781694` | `8076bb68` |
| (unnamed, two functions) | | `8076b5fc`, `8076c09c` |
| `MinimapMgr::Draw` | `807e0028` | `807cfa08` |

### Effect by effect

**Bloom, depth of field, outline (post effects)**
- `DrawPathBloom::DrawImpl` reads the current screen's EFB rectangle with `EGG::Screen::GetEFBParams` (PAL `8023dbd8`; `GetPosSizeInEFB` is `8023d934`) **[V]**. It also uses `EGG__UpdateViewport2` (`80240c78`), `ScreenEffect::SetupGX` (`80240988`) and `TextureBuffer::Alloc` (`8024319c`).
- So the copy follows each split viewport **[I]**. Each pass allocates scratch from the `TextureBuffer` pool, which is a memory cost that grows with the screen count **[I]**.
- DOF uses the part of the 640×528 EFB below the visible image as scratch space (aurora's `dolphin/vi/vi.cpp:39-41`). With 8 screens packed into the framebuffer, check that scratch area isn't covered by a screen.
- Loaded by `ScnMgrRace::LoadPostEffects` (PAL `805b14e0`) and `ScnMgr::LoadPostEffects` (`80562350`). Classes: `EGG::PostEffect*`, PAL `80234a54`–`80236bd8`.

**Lens flare**
- `LensFlareMgr::GetScreenPosition` (PAL `8054cc44`) projects the sun with `GameScreen::GetAbsoluteToScreen` (`80566fc4`), so the probe position follows each screen's camera **[V]**.
- The copies are tiny depth probes that aurora reads back a few frames late (see below).
- **Open question:** whether each screen has its own lens-flare destination buffer. Aurora keys probe readback streams by destination pointer only, so if screens share one buffer their results get mixed **[I]**. `GameScreenEffectsMgr::GetRootScreenWidth/Height` (`8054adb4` / `8054add0`) are a good place to start.

**Shadows**
- `DrawPathShadowVolume::DrawImpl` copies through CapTexture.
- The unnamed race function at `805b36e8` does its own copy after setting a camera viewport.
- Related classes: `EGG::ShadowTextureManager` (PAL `8023ff24`–`80240048`), `ShadowTextureDirector` (`802384fc`…).

**Other copies**
- `MinimapMgr::Draw` copies once per minimap draw.
- `GameScene::draw` makes a full-screen capture, probably for the HOME menu or pause screen **[I]**.
- `XfbManager::CopyEFB` (PAL `80244268`) is the display copy (`GXCopyDisp`), not a texture copy.

## Runtime side

[gx_copy.cpp](../../runtime/src/hle/gx/gx_copy.cpp):

| Lines | What |
| --- | --- |
| 128–140 | `GX__SetTexCopySrc` / `SetTexCopyDst` pass values through and mirror them into `g_texCopyState` |
| 188–213 | `GX__CopyTex`: begins the frame if needed, **`GX_SYNC_INLINE()`** (waits for the worker thread to finish everything queued), `GXFlush`, passes the guest-coordinate rectangle to aurora, then records the destination |
| 51–107 | Destination tracking: address → size map plus a 64 KiB bucket index. When the CPU writes over a destination (`DCStoreRange`), the GPU copy is destroyed |
| 165–183 | `GX__CopyDisp`: end of frame and present |
| 202–206 | **Stale comment:** mentions `efb_ram::schedule` and `aurora_flush_efb_copies_to_ram`, which no longer exist in aurora or the runtime |

**Performance note:** because `CopyTex` waits for the worker thread, every per-screen copy is a point where the game thread and the GX worker stop overlapping. At 8 screens with bloom, lens flare and shadows each copying per screen, that's a lot of drains per frame. If profiling shows the game thread waiting here, this sync is the first thing to look at.

## Aurora side

Paths are in `BuildWorkspace\aurora-main\lib\` (the repo's `aurora-main/` is an empty submodule until you run `git submodule update --init --recursive`).

| Topic | Where | Behaviour |
| --- | --- | --- |
| EFB size | `dolphin/vi/vi.cpp:35-42` `render_mode_size_locked` | At least 640×528, the fixed GX EFB workspace. `configured_fb_size()` (:72), `visible_fb_size()` (:76-82) |
| Guest → internal resolution | `gx/gx.cpp:265` `logical_fb_size`, `:269` `map_logical_viewport`, `:292-315` `map_logical_scissor` | Scales guest rectangles by render-target size ÷ logical size, with pixel-centre rounding |
| Render target size | `gfx/recording.cpp:818-826` `get_render_target_size` | Current pass's colour attachment, else the window size |
| Copy commands | `dolphin/gx/GXFrameBuffer.cpp:309-318` (`GXSetTexCopyDst`), `:400-410` (`GXCopyTex`); decoded in `gx/command_processor.cpp:902-916`, BP 0x52 in `gx/regs.cpp:292` | |
| Copy execution | `GXFrameBuffer.cpp:158-191` `copy_tex` | Source = scaled scissor. Destination size scaled the same way (`scale_copy_dst`, :59-74), so **copy textures live at internal resolution**. Texture cache: `gx/texture.cpp:581` `resolve_copy_texture` |
| Display copy | `GXFrameBuffer.cpp:119-156` `copy_disp` | |
| Probe readback | `GXFrameBuffer.cpp:23-57` `read_back_probe`; `gx/readback.cpp:252` | Depth copies ≤ 256 bytes, at most 32 streams (`MaxProbes`), keyed by destination pointer. First use fills 0xFF (far depth, "visible"); later results arrive a few frames late |
| Z peeks | `dolphin/gx/GXCpu2Efb.cpp:9-24` | `GXPeekZ` reads the latest depth snapshot |

**8-screen implications:**
- **32 probe streams.** If each screen has a few lens-flare probes, 8 screens could reach the limit.
- **Screen size.** With 8 screens in a 640×528 EFB, each screen is about 160×264 or 320×132 guest pixels. The internal-resolution scaling keeps them sharp, but any effect whose CapTexture is sized for a bigger screen will copy past its own screen's edge.
- **Copy texture memory** grows with internal resolution × number of per-screen copies.
