# 66. Twelve local players: the plan (Dec 8, 2026)

Part of the [8-player research notes](README.md). Research only: nothing here is built, and no game was run for it.
Branch `w/twelve-plan`. Goal from project memory: 12 local players (every racer human) at 60 fps, for group
events; parity for players 5-8 comes first ([20](20-local-parity.md)).

**Markers.** **[V]** = read in the code or measured in an earlier doc (file and line, or doc number, given).
**[I]** = inferred (from names, neighbouring code or arithmetic); treat as a lead to confirm.
**[E]** = an estimate or projection from measured numbers; not measured at 12.

## The short version

- **12 is the game's own ceiling.** Every racer table in the game is 12 wide (`kRacerCount = 12`,
  `mkw/guest_types.h:269` [V]); 12 humans means 0 CPUs. Nothing above 12 is in reach without rewriting the race.
- **One true blocker in the game's data:** `hudPlayerIds[4]` (race settings `+0x1C`). The mod already stores screens
  4-7 over the cup id; screens 8-11 would land on `RaceNumber`, `LapCount` and the teams flag, so the accessor
  throws past 8 (`guest_types.h:337-349` [V], audit A3 in [44](44-technical-audit.md)). Screens 4+ have to leave
  guest memory and live only in the race table ([38](38-race-screen-table.md)). That is step 1 of the real work.
- **Most other limits are "the game's 4-wide table, plus our copy for screens 4-7".** The mod calls the copy a
  *bank*. Going to 12 means a third bank (screens 8-11) everywhere a second one exists today, and making each
  bank mechanism loop over `kMaxScreens / 4` banks instead of hard-coding "bank 1". That is the bulk of the work,
  wide but mostly mechanical.
- **Layout: 4x3** (cells 4:3, exactly 152 x 152 EFB units, whole numbers) for 10-12 players, **3x3** (cells exactly
  16:9) for 9. 6x2 and 3x4 are worse on every count (section 3).
- **Frame time [E]:** the game thread breaks 16.7 ms first, as at 8. Projected **about 12-13.5 ms at 12 screens**
  on the current PC (8.3 today), so 60 fps looks reachable on this machine with ~3-4 ms to spare, and tight on a
  PC with a 25% slower core. The GX worker (~6 ms), aurora's FIFO processor (~6-7 ms) and the render worker
  (~5 ms) stay well under (section 5).
- **Memory [I]:** guest MEM2 is at its 256 MiB maximum and **nobody has measured the race heaps' headroom at 8**.
  The extra per-screen guest structures are kilobytes; the unknown is the per-local-player hi-detail kart and
  driver archives. Measuring that is step 0. Host side, the 24 MB aurora staging buffer already overflows at 8
  screens with 240 Hz interpolation (B15) and will overflow sooner at 12.
- **First milestone:** a headless boot race with **12 screens in a 4x3 grid, players 1-4 on pads and screens 5-12
  following the other 8 racers as spectators** (no pads 9-12, no menus). It needs only the counts, the 4x3
  layout, cameras for screens 8-11 without `hudPlayerIds`, and a third culling pass (or culling off for the test).
  Size: about a week (section 7).

---

## 1. Every place the count is fixed

INVENTORY_PLACEHOLDER

---

## 2. What grows cleanly and what is a hard limit

GROWS_PLACEHOLDER

---

## 3. Screen layouts for 12 on 16:9

The race EFB is **608 x 456 units** (`screens.part.h:459` [V]); the window shows it stretched to 16:9. Cell
aspect below is on a 16:9 display; pixels at 1920x1080. "vs 4x2" compares a cell's area with today's 8-player
cell.

| Grid | Cell (px at 1080p) | Cell aspect | EFB units per cell | Area vs 4x2 | Notes |
|---|---|---|---|---|---|
| **4x3** | 480 x 360 | **1.33 (4:3)** | 152 x 152, whole | 67% | Same width as a 4x2 cell, two thirds the height. The shape the Wii's own 4:3 screens were made for. Whole-unit edges, so the dividers stay crisp (the 3x2 layout's are soft because its edges fall between pixels, [21](21-six-screen-layout.md) [V]) |
| 6x2 | 320 x 540 | 0.59 (tall) | 101.3 x 228, fractional | 67% | Very narrow horizontal view (a 4x2 cell is already 0.89); HUD side margins collide; soft edges. Not recommended |
| 3x4 | 640 x 270 | 2.37 (wide) | 202.7 x 114, fractional | 67% | Letterbox strips like the game's 2-player split, but very short: little road ahead/behind visible vertically, HUD stacks run out of height. Not recommended |
| 3x3 (9 players) | 640 x 360 | **1.78 (16:9)** | 202.7 x 152 | 100% | Best for exactly 9: each cell is a small full screen. Fractional columns (like 3x2) |
| 4x3 with spare cells (10, 11) | 480 x 360 | 1.33 | 152 x 152 | 67% | Spare cells get the TV camera, as screens 6 (5 players) and 8 (7 players) do today ([21](21-six-screen-layout.md) [V]) |

**Recommendation:** 3x3 for 9 players, 4x3 for 10-12 (spare cells TV). [I] for the judgement; the geometry is
arithmetic.

**What each layout costs per screen [I/E].**
- **CPU:** the game thread pays per draw, not per pixel (opaque/translucent model drawing, materials, particles,
  [17](17-performance.md), half-rate notes [V]), so a 12-cell grid costs about the same per screen whichever grid
  it is. The one layout effect is the frustum: the game derives each camera's projection from its `GameScreen`
  width and height ([21](21-six-screen-layout.md) [V]), so a wider cell sees more objects to the sides. A 4x3 cell
  (1.33) sees wider than a 4x2 cell (0.89); expect **somewhat more draws per screen than at 8, maybe 5-15%** [E].
  A 6x2 cell would be cheaper for the same reason, and that is the only thing it has going for it.
- **GPU:** the cells share one framebuffer, so total pixels do not change with the screen count (the resolution
  multiplier is per window, backlog G2 [V]). What does grow is per-cell effect copies (bloom, depth of field, light
  maps: one set per screen, [02](02-per-screen-effects.md)): 12 sets instead of 8, each smaller. The GPU is mostly
  idle at normal settings today; at the high-resolution settings of G2 it may become the limit [I].
- **HUD:** the 4x2 HUD draws rank, lap and item at 0.62 of the 4-player size, the 3x2 at 0.72
  ([21](21-six-screen-layout.md) [V]). A 4x3 cell is as wide as a 4x2 cell but 2/3 as tall, so about **0.5** of the
  4-player size [E], placed on the cell's outer side as in 4x2. Readability at 0.5 on a 1080p TV across a room is
  the open design question; a playtest decides it.
- **Minimap:** today it sits at the screen centre (0.55 in 4x2). In 4x3 the centre is the edge between cells 6 and
  7 in the middle row, so it would cover two players' inner corners. Options: smaller at the centre, or in a TV cell
  when there is one (the user preferred the centre for 6, [21](21-six-screen-layout.md) [V]). Design call for the
  user.
- **The `CalcDimensions` hook assumes two rows** (`height = Height() / 2`, `screens.part.h:479` [V]) and only
  handles counts 6 and 8. It needs a rows parameter from one grid table (`eight_view_layout.h` already has a
  `Grid` description for the HUD, [21](21-six-screen-layout.md)).

---

## 4. Memory budget at 12

### Guest memory (the game's RAM)

| Item | At 8 today | At 12 | Basis |
|---|---|---|---|
| MEM2 size | 256 MiB, the maximum (the uncached view ends at the locked cache, `0xE0000000`) | same, cannot grow | [03](03-memory.md) [V] |
| MEM1 | 24 MiB, fixed | same | [03](03-memory.md) [V] |
| Race heaps | take whatever their parents have free (`GameScene::enter`) | same mechanism | [03](03-memory.md) [V] |
| **Headroom left in the race heaps at 8** | **never measured** | unknown | no doc has it [V: searched docs 03, 17, 44, 62] |
| Per-screen game structures: `GameScreen` 0x10C B, camera, ClipInfo slots, HUD controls (2 x 408 B per slot), `RaceBalloons` 196 B x 2 per slot, Pow/Gesso screen entries, Lakitu holder 40 B, audio listener 88 B | a few KB per screen | +4 screens: tens of KB | sizes from [46](46-localcount-inventory.md), [38](38-race-screen-table.md), `guest_types.h` [V]; total [E] |
| Per-screen EFB copies in guest RAM (bloom, depth of field, light textures) | one set per screen, sized by the cell | 12 smaller sets; total roughly flat (cells shrink to 67%) | [02](02-per-screen-effects.md) [I] |
| **Per-local-player kart/driver archives** | racers typed local load the player-detail archive (`RaceScene_OnEnter` types spectated racers local for the archive choice, [38](38-race-screen-table.md) 1b [V]) | 12 player-detail archives instead of 8 (and instead of the game's 4) | size per archive **not measured** [I] |
| Draw-threads alt view (if doc 53 ships) | ~830 private pages (3.3 MB) host-side copy-on-write | ~1.5x [E] | draw-threads stage 2 notes [V] |

**Verdict [I]:** the per-screen structures are noise. The only items that could matter are the per-player
archives, and the game sized them for 4 players on a 64 MiB console; the mod gives it 256 MiB. Likely fine, but
**measure before building**: log `EGG::ExpHeap::Create` (PAL `80226a1c` / `80226ac8`) and each race heap's free
space at the end of a race at 4 and 8 players, and the size of one player-detail archive. The guest heap check
(`MKW_GUEST_HEAP_CHECK`, [46](46-localcount-inventory.md)) catches overruns but does not report headroom.

### Host memory (aurora and runtime)

| Buffer | Size today | Use at 8 | At 12 [E] | Basis |
|---|---|---|---|---|
| Vertex buffer | 16 MiB (upstream 5) | ~2.1 MB of vertex streams a frame, less with the geometry cache | ~3.2 MB: fits | `aurora-buffer-sizes.patch`, [58](58-render-side-profile.md) [V] |
| Index buffer | 8 MiB (upstream 2) | well under | fits | same |
| Storage (uniform) buffer | 16 MiB (upstream 8) | 3-4 MB of uniforms a frame | ~5-6 MB: fits | [58](58-render-side-profile.md) [V] |
| **Staging buffer** | **24 MB** | **overflows at 240 Hz interpolation** (25,166,688 B asked), fine at 120 | overflow at about 160 Hz and up [E] | backlog B15 [V] |
| GX worker draw segments (draw threads) | 1.1-1.4 MB a frame | | ~1.7-2.1 MB | draw-threads stage 1 notes [V] |

**B15 has to be fixed (grow or chunk the staging buffer) before 12 screens with interpolation.** The rest has room.

---

## 5. Frame-time projection per link

**Inputs [V]:** at 8 screens today (conductor's numbers, geometry cache on): game thread **8.3 ms**, GX worker
**~4 ms**, aurora FIFO processor **~4.6 ms**, render worker **~3.3 ms**, GPU mostly idle. How each link grew from 4
to 8 screens, from earlier measurements:

| Link | 4 screens | 8 screens | Share that grows with screens | Source |
|---|---|---|---|---|
| Game thread | 6.4 | 10.8 | ~80% | [17](17-performance.md) Dec 1 profile pair |
| Game thread | ~4.6 | ~8.8-11 | ~90-100% | half-rate notes, Dec 6 (PC not quiet) |
| GX worker | 3.4 | 7.2 | ~100% | [07](07-profiling.md) (culling kept) |
| Render worker | 3.7 | 6.7 | ~90% | [07](07-profiling.md) |
| Audio (AX callback, inside the game thread) | 1.38 | 1.38 | 0% | [17](17-performance.md) |

The game thread's growth is drawing (+4 ms per 4 screens: models 3.5, particles 0.5, HUD 0.7), plus per-screen
view and world matrices (+0.5). Race logic grows only +0.4 for four more players; audio not at all (half-rate
notes, [17](17-performance.md) [V]).

**Model [E]:** `T(12) = T(8) x (1 + 0.5 x share)`, plus the pieces that grow faster than the screen count.

| Link | At 8 (now) | At 12 [E] | 16.7 ms reached at about [E] |
|---|---|---|---|
| **Game thread (busy)** | 8.3 | **11.6-12.5** from the slope; **+0.3-0.6** HUD (`ControlGroup::Draw` sorts all players' controls in every cell: x11 from 4 to 8 screens, [17](17-performance.md)); +0.2 race logic for 4 more players; +5-15% draws from the wider 4x3 frustum (on the drawing share) → **about 12-13.5** | **15-16 screens** |
| Game thread end-of-frame wait | ~0.6 | ~0.8 | |
| GX worker | ~4.0 | ~6.0 | ~22 screens |
| Aurora FIFO processor | ~4.6 | ~6.0-6.9 (repeats across screens are what the cache reuses, so it grows less than 1.5x) | ~20 screens |
| Render worker | ~3.3 | ~4.8 | ~27 screens |
| GPU (normal settings) | mostly idle | mostly idle; 12 effect-copy sets | not a limit at normal settings [I] |

**Which link breaks first: the game thread**, as at 8. On this PC (Ryzen 9 5900X) 12 screens at 60 fps leaves
roughly 3-4.5 ms of slack [E]. On a PC whose single core is ~25% slower, the same frame is ~15-17 ms: right at
the limit. Group-event PCs are not known; that is the real risk.

**What changes the picture:**
- The current performance tracks all cut the game thread's per-screen cost, which is exactly what 12 multiplies:
  per-screen draw threads (doc 53, P4), the draw-phase untangling (doc 63) and parallel karts (doc 64). Per-screen
  draw threads move most of the ~1 ms per screen off the one thread.
- Fallback if a PC can't hold 60: the game's own 30 fps split-screen rate with frame interpolation to 60
  ([28](28-wild-performance-ideas.md)); 12 screens at 30 fps has ~20 ms of slack [E]. Must apply to all screens equally
  (memory: no second-class screens).
- Cores: the busy threads are game, GX worker, FIFO processor, render worker (plus sound and, with draw threads,
  draw workers). Event PCs need at least 6 real cores [I].

---

## 6. Order of work

Sizes: S = up to 2 days, M = up to a week, L = 1-3 weeks. All [E].

ORDER_PLACEHOLDER

---

## 7. First milestone: 12 screens running at all

MILESTONE_PLACEHOLDER
