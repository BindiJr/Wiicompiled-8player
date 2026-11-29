# 1. Split-screen: how the game decides and draws its screens

Part of the [8-player research notes](README.md).

There is no single "for each player, draw the scene" loop. When a race starts, the game builds a list of renderer objects, two per screen. Every frame it walks that list in order. To support 8 screens you change how the list is built and how each screen's rectangle is computed. The draw code itself already works one screen at a time.

PAL addresses are from [`projects/mkwii/MAP.txt`](../../projects/mkwii/MAP.txt) (use these in runtime hooks). "USA" addresses match `func_<ADDR>` in the generated code. **[V]** = read in the generated code, **[I]** = inferred from names, neighbours or address deltas.

```
race start
  RacedataScenario::ComputePlayerCounts   → screenCount (1, 2 or 4; 3 becomes 4)
  RacedataScenario::InitScreens           → each local racer gets a screen index + controller
  ScnMgrCreator::CreateRace               → for each screen: GameScreen + RendererRaceModels + RendererRaceUIScreen
                                            then one full-screen RendererRaceUIOrtho
every frame
  GameScene::draw
    ScnMgr::DrawMain                      → walk the renderer list:
      [3D screen 0] [HUD screen 0] [3D screen 1] [HUD screen 1] … [full-screen UI]
```

## Step 1: how many screens

| Function | PAL | What it does |
| --- | --- | --- |
| `RacedataScenario::ComputePlayerCounts` | `0x8052F788` | Fills in `(playerCount, screenCount, localCount)` through pointer arguments. `screenCount = min(local humans, 4)`, at least 1, **3 becomes 4** (3 players share the 2×2 grid). The game type at settings+0xC can override it (2 → 1, 3 → 2, 4 → 4) **[V]** |
| `RacedataScenario::InitScreens` | `0x8052F4E8` | r3 = scenario, r4 = minimum screens. For each real local racer (type 0): +0x5 = screen index, +0x6 = controller index, +0xD0 = controller id, and records `hudPlayerIds[screen] = racer`. If there are fewer humans than r4, it fills the remaining screens with other racers **[V]**. Already wrapped in [boot_race.cpp](../../runtime/src/hle/boot_race.cpp) |
| `RaceScene::GetScreenCount` | `0x80554F68` | Returns the byte at Racedata+0x25 **[V]** |

**Where the counts are stored:** Racedata (pointer at PAL `0x809BD728`) holds the race scenario at +0x20. Inside it: +0x24 player count, **+0x25 screen count**, +0x26 local player count. The renderer also reads a global copy at USA `0x808B0540`, estimated PAL `0x808B4BF0` **[I]**. It's not yet known which code writes that copy.

**Racer entries:** 12 entries of 0xF0 bytes starting at scenario+0x8. `hudPlayerIds[4]` sits at scenario+0xB64 **[V]**. That array is a hard 4-screen limit.

## Step 2: building the renderer list

`ScnMgrCreator::CreateRace` (PAL `0x805AF774`) **[V]**:

1. Creates the `ScnMgrRace`.
2. For each screen `i` from 0 to screenCount − 1:
   - `GameScreen` (ctor PAL `0x8056581C`, 0x10C bytes) with mode 1 and index `i`, then `GameScreen::Init` (`0x80566CA0`);
   - a 3D renderer: `RendererRaceModels` (ctor `0x805B431C`); unnamed variants at `0x805B450C` (game mode 11) and `0x805B48AC` (battle);
   - a HUD renderer: `RendererRaceUIScreen` (ctor `0x805B4110`);
   - both added with `Renderer::RegisterAndAppendScreen` (`0x80565164`).
3. Adds one `RendererRaceUIOrtho` (`0x805B423C`) on a full-screen `GameScreen` with index −1, via `Renderer::Register(bool Append)` (`0x805652E8`).

### The renderer list (registry at PAL `0x809C1830`)

The runtime already uses this address as `kMkwGfxDrawList` in [dynamic_aspect.cpp:36](../../runtime/src/dynamic_aspect.cpp).

| Offset | Contents |
| --- | --- |
| +0x00 | List 0 (main), an `nw4r::ut::List` (+0 head, +4 tail, +8 count, +0xA link offset) |
| +0x0C | List 1 (offscreen / secondary) |
| +0x18 / +0x1C | **Node currently being drawn** for each list |
| +0x20 / +0x24 | The ScnMgr for each list |
| +0x44 | Flags (bit 1 = lights enabled) |

Each renderer node: +0x10 = its `GameScreen*`, +0x20 = its `ScnMgr*`.

## Step 3: drawing each frame

| Function | PAL | What it does |
| --- | --- | --- |
| `GameScene::draw` | `0x8051BC78` | Calls `ScnMgr::DrawMain`, then `HomeMenuMgr::Draw` (`0x8051E7E8`) and the fader **[V]** |
| `ScnMgr::DrawMain` | `0x80564D60` | Optional `DrawLights` (`0x805624CC`), then **walks list 0**: stores each node at registry+0x18 and calls its `Draw` virtual (vtable+0x10). Ends with `DoneDraw` (`0x80562520`) and `SwitchScnRoot` (`0x805635E4`) **[V]**. **This walk is the per-screen loop** |
| `ScnMgr::Draw(idx)` | `0x80564C64` | Same walk for list 0 or 1 (a list index, not a player index) |
| `RendererRaceModels::Draw` | `0x805B4488` | The per-screen 3D draw. Calls its own vtable+0x18 (the `RendererWithModels::Draw` chain), then `TextureHolder::CopyFromEFB` if ScnMgr+0x84 is set **[V]** |
| `RendererWithModels::Draw` | `0x80564458` | `GameScreen::SetProjection` (`0x805661E8`), then ScnMgr vtable+0x18 **[V]** |
| `ScnMgrRace::Draw` | `0x805B1CD8` | Gets the screen index **from the current list node** (registry+0x18 → +0x10 GameScreen → +0x68), not from its arguments. Then per-screen fog, an unnamed per-screen call, `Item::Manager::DoSomethingWithFIBObjTevColors` (`0x8079A5F4`), and `ScnMgr::DrawModelsImpl` **[V]** |
| `ScnMgr::DrawModelsImpl` | `0x805625A8` | Marks the last screen (`idx + 1 == screenCount`), sets up the camera through ScnMgr vtable+0x3C **[I]**, then draws each scene group's opaque and translucent passes through `EGG::ScnRenderer` **[V]** |
| `RendererRaceModels::vf_0x1c` | `0x805B43BC` | Reloads the screen, `GameScreenEffectsMgr::Draw` (`0x8054F41C`), then a per-player overlay through `hudPlayerIds[screen]` **[V]** |

**Per-screen culling and update** runs earlier, in the calc phase: `ScnMgr::Calc(idx)` (`0x80564B7C`) and `ClipInfoMgr::UpdateScreenInfo` (`0x8078707C`) **[I]**.

## Step 4: screen rectangles, viewport and projection

**`GameScreen` fields** (an `EGG::Screen` subclass; vtable pointer at +0x38 = PAL `0x808B4C20`) **[V]**:

| Offset | Field |
| --- | --- |
| +0x00 | Projection type |
| +0x08 / +0x0C | Width / height |
| +0x34 | u16 flags; bit 0 = dirty (recompute). [dynamic_aspect.cpp](../../runtime/src/dynamic_aspect.cpp) also names 0x8 (framebuffer canvas) and 0x40 (keep frustum scale) |
| +0x40 / +0x44 | X / Y position in the EFB |
| +0x68 | Screen index (−1 for the full-screen UI) |
| +0x70 | Camera/matrix loader sub-object |
| +0x108 | Mode (1 = split-screen layout) |

**Loading a screen:** helpers at `0x80565BC8`, `0x80565CB8`, `SetAndLoadOrthoProj` (`0x80565DA0`) and `SetAndLoadProjection` (`0x80566020`) call a projection-mode helper (`0x805654EC`), then the Screen's vtable+0xC, then the sub-object's vtable+0x18 **[V]**. The vtable+0xC slot probably issues `GXSetViewport` / `GXSetScissor` from `EGG::Screen::GetPosSizeInEFB` (`0x8023D934`) **[I]**. Those calls land in the runtime at [gx_transform.cpp:42-51](../../runtime/src/hle/gx/gx_transform.cpp) (viewport) and :95-109 (scissor).

**The layouts:** there's no table of rectangles. `GameScreen::CalcDimensions(screen, count)` (PAL `0x80566E38`) computes them from the TV-mode size table (USA `0x8029FB80`, 12-byte entries) **[V]**:

| Screen count | Each screen | Position |
| --- | --- | --- |
| 1 | full | 0, 0 |
| 2 | W × H/2 | stacked: y = idx · H/2 |
| 3 or 4 | W/2 × H/2 | 2×2 grid: x = (idx % 2) · W/2, y = (idx / 2) · H/2 |
| 5 or more | **full screen** (falls through to the default) | 0, 0 |

`GameScreen::Init` calls it when +0x108 == 1. Aspect helpers: `GameScreen::Set16_9AspectRatio` / `Set4_3AspectRatio` (`0x80566BB8` / `0x80566C20`). The runtime's widescreen handling ([dynamic_aspect.cpp](../../runtime/src/dynamic_aspect.cpp), [gx_dynamic_aspect.h](../../runtime/src/hle/gx/gx_dynamic_aspect.h)) rewrites the EGG canvas (608×456) and walks the same renderer list, so an 8-screen layout has to work with it.

## Step 5: HUD

| Function | PAL | What it does |
| --- | --- | --- |
| `RendererRaceUIScreen::Draw` | `0x805B41AC` | One per screen, right after that screen's 3D renderer. Loads the ortho screen and maps screen 0/1/2/3 to UI layer 2/3/4/5, then `Section::Draw(layer)` (`0x80622764`). **Screen 4 and above fall back to layer 2, i.e. player 1's HUD** **[V]** |
| `RendererRaceUIOrtho::Draw` | `0x805B42D8` | Full-screen UI: `Section::Draw(0)` **[V]** |
| `Pages::RaceHUD::*` | around `0x80856xxx` | HUD page logic; `GetLocalPlayerCount` around `0x80856CCC` **[I]** |

## Places that assume 4 local players

| Where | Limit | Status |
| --- | --- | --- |
| `hudPlayerIds[4]` at scenario+0xB64 | 4 entries | **[V]** |
| `ComputePlayerCounts` | Caps screens at 4, turns 3 into 4 | **[V]** |
| `GameScreen::CalcDimensions` | No layout above 4; falls back to full screen | **[V]** |
| `RendererRaceUIScreen::Draw` | UI layers 2–5 only | **[V]** |
| Section UI layers | Probably sized for 0–5 | **[I]** |
| `RaceCameraMgr::__ct` (`0x805A8468`) | Allocates cameras from the counts; compares against 4 and 7 | **[I]**, cap not fully checked |
| `ModelDirector::EnableScreen` / `IsVisibleOnScreen` (`0x8055CCE0` / `0x8055CD10`), `Lakitu::PlayerBase::ToggleModelsScreenVisibility` | Per-screen visibility bitmasks, possibly 4 bits wide | **[I]** |
| `Kart::Link::GetScreenIdx` (`0x80590E04`), `Pages::*::GetLocalPlayerCount` | Other code that reads the screen index | worth auditing |
| Controller index at racer+0x6 | Indexes the input manager's 0xEC-byte entries | **[V]**; see [04-input.md](04-input.md) |

## Still unknown

- Which code writes the renderer's global screen count (estimated PAL `0x808B4BF0`).
- The exact `EGG::Screen` vtable slot that issues `GXSetViewport`.
- Names for the unnamed functions at PAL `0x805B450C`, `0x805B48AC` and USA `0x805B4A0C`.
