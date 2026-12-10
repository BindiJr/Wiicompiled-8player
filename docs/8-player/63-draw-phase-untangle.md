# 63. Making the draw phase read-only: what it writes besides draw data (Dec 8, 2026)

Part of the [8-player research notes](README.md). Backlog row P9 in [doc 40](40-backlog.md) (the code-reading
half; the timing half is still P9's). Research only: no code, builds or test games. Branch `w/draw-untangle`.

**Marks.** **[V]** = verified in code: read in the translated C++ (`draw-threads-ws\generated\build_shards\base_common`,
NTSC-U), in the runtime source, or in doc 53's write-watch probe data (`m8c.csv`, shared notes `draw-threads/`).
**[I]** = inferred: a reading of names, structure or probe classes that no code read here confirms.
Addresses: **USA** = NTSC-U, as in the generated code (`func_<USA>`); **PAL** = what runtime hooks use
(`projects/mkwii/MAP.txt`). Doc 53 section 1 labels some PAL addresses as USA (`RendererRaceModels::vf_0x1c`
"USA 0x805B43BC" is PAL; USA is `0x805A9494`); the tables here give both.

## Short version

- **The draw phase changes very little game state, and one thing matters most.** The effect simulation for
  two effect groups (14 and 15) runs *inside* the draw: `Effects::Mgr::Draw` advances them, and garbage-collects
  dead effects, when it is called for **screen index 0**, and only then. Screens 1-7 then draw the advanced
  state. That is the order dependency that parked doc 53 stage 3. **[V]**
- **It is not "the first screen that draws an emitter"** (doc 53's reading). It is a fixed test on the screen
  index, and it advances whole groups, not single emitters, so it does not depend on per-screen culling. **[V]**
  Moving it out of the draw is therefore one call moved, not a culling-dependent rewrite. The game already
  advances the other groups (player effects) in its update phase, through the same function. **[V]**
- **Everything else the draw writes falls into four kinds** that need no move for parallel screens once each
  draw thread has its own memory view (doc 53 stage 2's machinery): scratch (dead after the draw), per-screen
  outputs (each screen its own slot), idempotent caches (every screen writes the same value) and transient
  writes (written and put back in the same call, mostly our own 8-player hooks). **[V]** for the list, **[I]** that
  the list is complete (the probe sampled 20 frames of two races).
- **For parallel screens (doc 53 stage 3): go for a small prototype**: move the group 14/15 advance to just
  before the draw phase, behind a switch, and check it exactly. About **2-4 days**. It is cheap and removes the
  one blocker for correctness; it does not remove stage 3's speed problems (view-ring wait, render side).
- **For pipelining (draw frame N on another core while frame N+1 updates): no-go for now.** Making the draw's
  *writes* harmless is the easy half. The hard half is its *reads*: frame N+1's update rewrites, in place, most
  of what frame N's draw reads (world matrices, animation, culling flags, effect particles, HUD layouts, and our
  runtime's own host-side tables). That needs a frame-N snapshot of the draw's read set, which nothing measured
  so far prices. And pipelining and parallel screens hit the same ceiling (the GX worker and aurora's FIFO
  processor, doc 53 section 4), where parallel screens get there for less. Revisit only if P9 shows the draw at
  40% or more *and* a snapshot probe (section 6) shows the update rewrites few of the draw's pages.

## 1. What "read-only draw" has to mean

The two goals need different things, and it is worth keeping them apart.

**(a) The 8 screens drawing in parallel (doc 53 stage 3).** Each screen's draw must not depend on what another
screen's draw wrote this frame, and the merged result must equal the sequential one. Writes are allowed as
long as they are (1) scratch, (2) the screen's own output slot, (3) idempotent, or (4) transient and private to
the thread. With per-thread copy-on-write views (stage 2/3, built), classes 1, 3 and 4 are private for free and
need no change; class 2 is written back in screen order. What must move is any write a **later screen reads**.

**(b) Pipelining update and draw.** Draw N runs while update N+1 runs. Now the draw must also not feed the
next update (no draw-to-update data flow), and, much harder, **everything the draw reads must hold frame N's
values while update N+1 overwrites them**. A read-only draw is necessary but far from sufficient.

So the write sites below are sorted by **who reads them afterwards**, which decides what each needs:

| Consumer of a draw write | Parallel screens (a) | Pipelining (b) |
|---|---|---|
| nobody (scratch) | private view: nothing to do | discard: nothing to do |
| the same screen later / the GX worker (per-screen output) | written back in screen order (stage 3 does this) | must outlive the draw until the GX worker consumes it |
| **a later screen this frame** | **must move before the phase** | must move to the update |
| **the next frame's update or draw** | fine (serial between phases) | **must move to the update**, or be double-buffered |
| the same call (transient write and restore) | private view: nothing to do | private view: nothing to do |

## 2. The draw phase, for reference

One `ScnMgr::DrawMain` (USA `0x805609E0`, PAL `0x80564D60`) walks the renderer list: per screen a
`RendererRaceModels` (3D) and a `RendererRaceUIScreen` (HUD layer), then the shared `RendererRaceUIOrtho` (doc 53
section 1). The current node is stored at the renderer registry +0x18 (USA `0x809BD088`, PAL `0x809C1848`), and
the node's screen index is read as `*(*(node + 0x10) + 0x68)`: `ScnMgrRace::Draw` (USA `0x805A6DB0`) passes that
word to its per-screen calls and indexes per-screen tables with it. **[V]**

The per-screen 3D draw calls, in `ScnMgr::DrawModelsImpl` (USA `0x8055E228`, PAL `0x805625A8`): the camera,
`ModelDirector::SetDisableDrawScnOptionsFromClipInfo` and `ModelDirector::UpdateVisibility` for every model
(through our hooks), `EGG::ScnRootEx::CalcView` and `DrawBeforeCalcViewThenCalc` (both `ScnRoot::CalcView`),
`GatherDrawScnObj`, `ZSort`, `DrawOpa`, `DrawXlu`, with `EGG::ScnRenderer::Attach`/`Detach` around them. Effects
are drawn as scene procs (`ScnProcEffects::Draw`, USA `0x805A8B74`, PAL `0x805B3A9C`) and again after the 3D
pass (`RendererRaceModels::vf_0x1c` -> USA `0x8067926C`). **[V]** (static call graph of the translated code)

## 3. The write sites

### W1. Effect groups 14 and 15 advanced inside the draw (the blocker)

**Where.** `ScnProcEffects::Draw` first copies the lens-flare EFB textures, then calls
`Effects::Mgr::Draw(*(0x809BDA10))` (USA `0x80678AEC`, PAL `0x8067CF74`). **[V]** In its first block
(USA `0x80678AEC`-`0x80678BA8`), with `mgr` = the `Effects::Mgr`:

```
if (screen index of the current node, low byte, != 0)  -> skip to drawing      [V]
if (mgr+0x41 != 0)                                      -> skip to drawing      [V]
if (byte 0x809BDA18 == 0) {                                                     [V]
    EGG::EffectManager::CalcEffect(effMgr, 14);   twice if RKSystem+0x69 != 0   [V]
    EGG::EffectManager::CalcEffect(effMgr, 15);   twice if RKSystem+0x69 != 0   [V]
}
EGG::EffectManager::GarbageCollection(effMgr);                                  [V]
... then draw (camera from the node, EffectManager::Draw per group)
```

`effMgr` is `*(0x809BDA14)` (the EGG effect manager; `0x809BDA18` sits right after it), `RKSystem` is the system
instance at `0x8029FD00`. `CalcEffect` is USA `0x80225040` / PAL `0x802250E0`; `GarbageCollection` USA
`0x80225108` / PAL `0x802251A8`. **[V]** What the three gating bytes mean is **[I]**: `0x809BDA18` a "paused" flag
(calc skipped, collection kept), `mgr+0x41` a "frozen" flag the logic also honours (`CalcPlayerEffects` reads the
same byte), `RKSystem+0x69` the 30 fps flag (two steps per frame).

**What it writes.** The emitters and particles of groups 14 and 15 (positions, life counters, emission state,
new particles) and the effect heap's free lists when dead effects are collected. In doc 53's probe these are the
~600 12- and 4-byte ranges in `.bss` `0x809C7xxx`-`0x80A3Cxxx`, written by **screen 1 only** (mask `01`) and
changed again before the next draw phase. **[V]** (probe ranges and the mask) / **[I]** (that those ranges are
exactly the groups' particles; the probe does not name them)

**Why it breaks parallel screens.** Today screen 0 advances the groups and screens 1-7 draw the advanced
particles. On draw threads every job starts from the same memory: screen 0's job advances them in its own view,
the others draw the old frame's particles. That is the 0.0004-1.0% of pixels, all dust and smoke, that doc 53
section 8 saw. **[V]** for the mechanism (one fixed screen calcs, the others only read) / **[I]** that it explains
all of those pixels.

**The game already does this in the update for other groups.** `Effects::Mgr::Update` (USA `0x80678700`, called
from `RaceScene::UpdateRaceInstances`) runs `CalcPlayerEffects` (USA `0x80678818`, PAL `0x8067CCA0`), which calls
`CalcEffect` for group 0 and, in a loop, groups 2 and up (per player, **[I]**), sets the process camera through USA `0x80225068` (PAL `0x80225108`,
`EffectSystem::SetProcessCamera`), tests the same `mgr+0x41` byte and garbage-collects. **[V]** Groups 14 and 15
are the ones left to the draw. Why is **[I]**: most likely because they want something only the draw has, which
is the main risk below.

**Move.** Run the same block once per frame **before any screen draws**, with the same three gates: at the start
of the first `RendererRaceModels::Draw` of the frame (the point doc 53 stage 3 starts its jobs from; doc 53
section 8 found the effect managers not yet set at `DrawMain`'s own entry, so `DrawMain`'s per-frame set-up has to
have run first **[V]** from doc 53, what it sets is **[I]**), or, for pipelining, at the end of the update, and stop the draw from running it: during screen 0's
`Effects::Mgr::Draw`, a hook holds `mgr+0x41` at 1 (`ScopedGuestWrite`, the existing hook style), which skips
calc and collection and nothing else (the draw part branches on `mgr+0x10` and `mgr+0x0C`). **[V]** for the skip
path.

**When the move is exact.** When nothing that runs between the new point and screen 0's `ScnProcEffects::Draw`
(screen 0's own camera set-up and drawing up to its effects) reads what the advance writes, or writes what it reads. Candidates, all **[I]**, all caught by the check in
section 5:
1. **The camera.** Doc 53 found the draw writing each screen's camera view matrix (`0x810F86xx`-`0x810F89xx`)
   before drawing. If the group 14/15 advance reads screen 0's camera (camera-following effects such as weather
   would), moving it earlier reads the matrix before screen 0's draw rewrites it. If the draw rewrites the same
   value the camera update computed, there is no difference; if not, the move point must come after screen 0's
   camera set-up (still before any screen draws effects), or the camera write must move first.
2. **Effects drawn on screen 0 before `ScnProcEffects`.** `ScnProcEffectsSelfItem::Draw` (`Effects::Mgr::DrawSelfItem`,
   USA `0x8067966C`) draws through `EffectManager::Draw` too. If it draws groups 14/15 before the main effects
   proc on screen 0, screen 0 shows them one step behind today, and the move would change that one screen's
   picture (screens 1-7 are unchanged). The order of the two procs in the scene group is not read here.
3. **Opaque models of screen 0** that sample effect state (none known).

**Size.** Small: one pre-draw hook that calls three guest functions under the same gates, one `ScopedGuestWrite`
in an `Effects::Mgr::Draw` hook, one switch. **1-2 days** with checks; **2-4** if candidate 1 bites and the
camera write has to move or be reproduced.

### W2. Lazy effect matrix caches, filled by whichever screen draws first

**Where.** The particle draw strategies (`DrawBillboardStrategy`, `DrawDirectionalStrategy`, `DrawFreeStrategy`,
`DrawLineStrategy`, `DrawPointStrategy`, `DrawStrategyImpl::AheadContext::__ct`) call
`nw4r::ef::ParticleManager::CalcGlobalMtx` (USA `0x800351C0`, PAL `0x80035260`), which calls
`Emitter::CalcGlobalMtx` (USA `0x800299C0`, PAL `0x80029A60`). **[V]** Both are memoised: the particle manager
recomputes its matrix into `pm+0x90..0xBF` only while its dirty byte `pm+0x8D` is set, then clears it; the emitter
likewise with `emitter+0x106`. Every later caller copies the cached matrix out. **[V]**

**Consumer.** Later screens (they read the cache) and the next calc (which sets the dirty bytes again). The value
does not depend on the screen, so every order gives the same bytes: in doc 53's classes this is "same value all
screens" / "one screen". **[V]** for the memo, **[I]** that the inputs (emitter and effect root matrices) do not
change during the draw phase.

**Move.** For parallel screens with private views: **nothing**; each thread fills its own copy with the same
values and the write-back writes identical bytes. For shared-memory threads or pipelining: right after W1's moved
advance, walk the effects' emitters and particle managers and call `CalcGlobalMtx` on each, so the draw finds every
cache clean and only reads. Exact if the memo inputs are as above. **Size:** 1-2 days (walking nw4r's effect,
emitter and particle-manager lists from `EffectSystem`). Optional for (a).

### W3. The effect system's camera block and effect sort (not taken in races)

`Effects::Mgr::Draw`, when `mgr+0x40` is set, writes 156 bytes of camera and draw parameters into nw4r's static
block at USA `0x802A70CC`-`0x802A7167` (beside `EffectSystem` at `0x802A7178`) and calls
`EffectSystem::SortEffect` (USA `0x80027790`), which relinks the effect list by depth for this screen's camera. The
sort would be a real problem (the last screen's order would decide the next frame's calc order), but the probe
saw **no write** in `0x802A0000`-`0x802AFFFF` in 20 sampled race frames, so the branch is not taken in races. **[V]**
(code and probe) / **[I]** (that no course or mode sets `mgr+0x40`). A one-line assert in the W1 hook would keep
watch.

### W4. Per-screen model visibility (ScnObj option words)

**Where.** `ScnMgr::DrawModelsImpl` calls, per screen and model, `ModelDirector::SetDisableDrawScnOptionsFromClipInfo`
(USA `0x805591D4`, PAL `0x8055D554`) and `ModelDirector::UpdateVisibility` (USA `0x8055888C`, PAL `0x8055CC0C`),
which set the g3d `ScnObj` options through `ScnMdl::SetScnObjOption` (doc 60: ~6,000 calls a frame). **[V]** In the
probe: the 4-byte words in the race heap `0x8114xxxx`-`0x8125xxxx`, three per model at fixed offsets, written by
screens 2-8 (mask `FE`) and rewritten by the logic before the next draw. **[V]** (calls, probe) / **[I]** (that
these words are the option fields, that screen 1 writes none because the logic's values already suit it, and that
the logic's rewrite is `SetAllScnOptionsFromClipInfo`).

**Consumer.** The same screen's `GatherDrawScnObj`/`DrawOpa`/`DrawXlu`; the next screen overwrites them. For
(a): per-screen scratch in a private view, nothing to do. For (b): the next update writes the same words, and in
nw4r one option word also carries the calc bits the update reads (**[I]**), so the draw must work on its own copy.

### W5. View matrices, view rings and cameras (per-screen outputs)

`ScnRoot::CalcView` (USA `0x8006F9B0`, PAL `0x8006FA50`, hooked by the runtime) writes every visible model's view
matrices into that model's view ring slot for this screen, and the camera's view matrix (`0x810F86xx`-`0x810F89xx`,
3 x 48 bytes in the probe). **[V]** (doc 53 probe and stage 3) The GX worker and aurora read the ring slots when
they process the screen's records, after the draw. Consumer: the GX side; the next frame's camera update rewrites
the camera matrix. For (a): stage 3 already writes these back per screen, and the open problem there is the ring
*position* (all jobs write the same slot), which wants per-job ring positions (doc 53 section 8). For (b): the
slots must stay alive until the GX worker has consumed frame N while update N+1 runs, which they do today (the
ring exists for that), **[I]**.

### W6. Transient writes: written, used and put back in the same call

These are exact today and harmless in a private view, but they are races on shared memory (another draw thread,
or the update thread, can read the temporary value). **[V]** for each site:

| Site | What is held temporarily |
|---|---|
| `ModelDirector_ScreenCheck_8055d2f4` (`detail_culling.part.h`) | the model's owner bits (`md+4`, bits 16-23 cleared), its ClipInfo pointer (aimed at `g_distanceScratch`) or the spectator distance |
| `SetDisableDrawScnOptionsFromClipInfo` hook | a ClipInfo screen slot holds the screens 4-7 flag from `g_spectatorClip` for the call |
| POW and Blooper hooks (`items.part.h`) | ModelDirector screen bits 4-7 put back to their default flag values after the game's calls |
| HUD page draw (`hud.part.h`, `Page::Draw` hook) | every HUD control's `Hidden` flag and the moved panes' translation and scale, per cell, restored by `RestoreAfterDraw` |
| `EGG::ScnRenderer::Attach`/`Detach` (USA `0x8023BCC8`/`0x8023BD54`) | the renderer's scene procs inserted into the scene group for the draw and removed after |
| renderer registry +0x18 | the node being drawn |

### W7. Scratch

g3d's `G3DState` block and its neighbours (`0x802B31E0`-`0x802B6xxx`), the per-model "current view" matrices,
nw4r's `DrawInfo` and particle `AheadContext`s on the stack, the game thread's stack, the runtime's GX guest words
(`0x802D1544`, `0x8034D584`, ...). Dead after the draw or rebuilt before use. **[V]** (doc 53 probe classes)

### W8. Small items the probe saw and that are not named yet

- **"phase+logic"**: 14 words, 60 bytes, written outside the 3D draws (HUD, effects, frame end) and by the logic:
  `0x80394D7C`, `0x910768B0`, `0x910768D0` and a few race-heap words (`0x810F8724`, `0x8115B184`, ...). Frame
  counters by their look **[I]**. If any is a counter the next update reads (an animation frame advanced in
  `Section::Draw`, for instance), it belongs with W1. Cheap to pin down: a watchpoint on each in one headless run.
- **"screen+logic" globals**: `0x802B9xxx` (36 bytes, masks `01`/`03`/`FF`), `0x80305xxx`, `0x8032Dxxx`-`0x8033Fxxx`,
  `0x80343xxx`, `0x80425xxx`: mostly the runtime's OS/VI/GX guest words (doc 53) **[I]** for the ones it did not name.
- **"phase-only"**: ~12 KB, HUD pane matrices in MEM2 (`0x9243xxxx`-`0x924Cxxxx`) and the race heap, recomputed
  as the HUD is drawn per cell **[I]**; HUD drawing stays on the game thread in stage 3, so this matters only for (b).
- **Lens flare**: `CopyEFBToLensFlareTextures` runs at the start of every `ScnProcEffects::Draw`; aurora reads the
  small depth copies back into guest memory a few frames late (doc 02). Visual only; for (b) the readback has to
  land where the draw reads, **[I]**.

### Not draw writes, but in the way of pipelining

- **Our runtime's host-side state** is shared between logic hooks and draw hooks: `ClipInfoMgr_Update` (logic,
  called from `ScnMgrRace::CalcSelf`, USA `0x805A6D50`) fills `g_spectatorClip` / `g_spectatorDistance`, which the
  draw's culling hooks read per screen; the HUD's `g_hudControls` and `g_countdownSteps` (advanced per race step)
  are read in the HUD draw. **[V]** None of these is in guest memory, so no guest snapshot covers them: every
  such table would need a frame-N copy for the draw. **[I]** that there are more (not every hook was read).
- **Everything the update writes and the draw reads**: world matrices, material and texture animation results
  (`ScnMgr::UpdateScnRoot` / `CalcAll`), ClipInfo flags, particle state, HUD layout animation. Not measured.

## 4. What can move, and how much work

| Site | Blocks (a)? | Blocks (b)? | Move | Size |
|---|---|---|---|---|
| W1 group 14/15 advance + collection | **yes** | **yes** | before the draw phase (a) / end of update (b), same gates; skip in draw via `mgr+0x41` | 1-2 days, 2-4 if the camera bites |
| W2 effect matrix caches | no (private views) | yes on shared memory | warm all caches after W1 | 1-2 days, optional for (a) |
| W3 effect camera block + sort | no (not taken in races) | no (same) | assert it stays off | hours |
| W4 ScnObj option words | no | yes | draw on its own copy | part of (b)'s snapshot |
| W5 view rings, cameras | the ring position (doc 53 §8) | ring lifetime | per-job ring positions (doc 53) | 3-5 days, already on stage 3's list |
| W6 transient writes | no (private views) | no (private views) | nothing, or host-side state if views are dropped | weeks if views are dropped |
| W7 scratch | no | no | nothing | - |
| W8 counters | check | check | watchpoint run, then like W1 | 1 day to identify |
| host-side runtime state | no | **yes** | double-buffer every logic-to-draw table | 1-2 weeks, open-ended |
| the draw's read set | no | **yes** | snapshot of frame N (section 6) | unknown; weeks to months |

**For (a), parallel screens:** W1 (and W8 once identified) on top of doc 53 stage 3, plus stage 3's own items
(per-job view-ring positions, the finish-sequence seeds, the render side). The untangling itself is about
**a week** including W2 and W8; stage 3's own items are separate and larger.

**For (b), pipelining:** W1 + W2 + W8 (a week), double-buffering our host-side tables (1-2 weeks), and the read
snapshot, which is the real cost and not sized (section 6). Realistically **months**, with the same ceiling as (a).

## 5. The smallest prototype and how to check it exactly

**What.** W1 alone, behind `MKW_EFFECT_CALC_EARLY=1` (off by default), races only:
1. a hook at the frame's first `RendererRaceModels::Draw` (before screen 0's draw; not at `ScnMgr::DrawMain`'s
   entry, where doc 53 found the effect managers not yet set): if the scene is a race, evaluate the three gates exactly as
   `Effects::Mgr::Draw` does (with "screen index 0" read as "the frame's draw phase is starting") and run
   `CalcEffect(14)`, `CalcEffect(15)` (each twice under the 30 fps flag) and `GarbageCollection` through
   `MKW_GUEST_FUNC`;
2. a hook on `Effects::Mgr::Draw` (PAL `0x8067CF74`) that, for the screen 0 call, holds `mgr+0x41` at 1 for the call.
   (A frame in which screen 0's `ScnProcEffects::Draw` does not run would advance today and not after; log it if it
   ever happens.)

**Checks, in order:**
1. **Visual-Check, switch off vs on: all captures identical** (max channel difference 0). This is the decisive
   exact check for a sequential build: same particles, same pixels. If screen 0 alone differs, it is candidate 2
   (self-item effects drawn first); if all screens differ, candidate 1 (the camera).
2. **Test-SimDiff: PASS**, on = off. Effects should not feed race logic, but collection frees heap memory, so this
   is worth the run.
3. **A frame-by-frame GX hash, off vs on**: per frame and screen, a hash of the gather-pipe bytes and recorded GX
   calls (the stage 1 recorder already decodes both), logged in a headless race; the two runs must match at every
   frame. Stronger than Visual-Check's 7 captures; about a day to add if Visual-Check alone is judged too sparse.
4. **The write-watch probe** (`MKW_DRAW_THREADS_PROBE`) with the switch on: the `.bss` effect ranges with mask `01`
   should be gone from the 3D draws.
5. **The payoff test**: doc 53 stage 3 (`MKW_DRAW_THREADS=3`, N=4) with the switch on: Visual-Check's dust and smoke
   differences should disappear. If some remain, W2 or W8 is the next suspect, and the probe says which.

`Pre-Playtest-Check -Only M8` on and off as the routine guard.

## 6. What pipelining would still need to know

Before any pipelining work, one measurement that is not P9's: **how many pages does the update write per frame,
and how many of those does the draw read?** That is the snapshot cost. The stage 2 alt-view machinery can count
it: at the frame boundary write-protect the shared view and count first-write faults during the update (pages the
update writes), and fault on first read in a draw-thread view (pages the draw reads); the intersection is what a
snapshot would copy. Copy-on-write by page faults costs a few microseconds per page on Windows, so a few hundred
pages a frame would be fine and a few thousand would eat the gain. (Write-watch, `MEM_WRITE_WATCH`, works only on
`VirtualAlloc` memory, not on the section guest RAM is mapped from, **[I]** from the Windows API, not tried.)

## 7. Go / no-go (pending P9's timing)

- **W1 prototype: go**, as groundwork for doc 53 stage 3. It is small, exact by construction if the candidates in
  W1 come out clean, checkable with the existing tools, and it removes the correctness blocker stage 3 was parked
  on. It does not make stage 3 faster by itself, so schedule it **with** stage 3's resumption (after the render
  side is faster), not as a standalone speed item. If P9 puts the draw near 15% of the game thread, stage 3 and this
  prototype both drop down the list.
- **Parallel screens (a), the untangling part: go** when stage 3 resumes: about a week on top of stage 3's own work.
- **Pipelining (b): no-go now.** The write sites are the easy part; the read snapshot and our runtime's host-side
  state are the hard part, and neither is sized. Its ceiling is the same as (a)'s (GX worker and FIFO processor,
  ~6.5-7 ms on the 5900X, doc 53), and (a) gets there with less. Reconsider only if P9 shows the draw at 40% or
  more of the game thread **and** the section 6 count shows the update rewrites only a few hundred of the draw's
  pages per frame.

## 8. Stage 3 after this doc: two retries, where it stands (Dec 9-10, 2026)

None of the stage 3 code is on `eight-player-split-screen`. It is parked on three branches, each built on the one
before:

| Branch | Tip | What it adds |
|---|---|---|
| `w/draw-threads` | 12d9c59 | Stages 1-3 of doc 53 (doc 53 itself lives on these branches, not on main) |
| `w/stage3-effects` | 8178254 | `MKW_EFFECT_CALC_EARLY` (W1 above), bloom seeds, the particle-axis guard, a mutex in the stale-view check |
| `w/stage3-private` | e0a6adb0 | `MKW_PARTICLE_AXIS_PER_SCREEN`, the check mode `MKW_DRAW_THREADS=3check`. Base 5d8df21, aurora 1c10711 |

The last built and tested commit of `w/stage3-private` is fe8bf374. e0a6adb0 on top of it (it logs the GX tokens
around the first stream difference) was **never built**: its build stopped during configure, before any compile,
for a reason not looked into.

### What the retries found

- **W1 is built and exact on its own.** `MKW_EFFECT_CALC_EARLY=1`: Visual-Check identical against off, Test-SimDiff
  PASS, M8 and B8 PASS. **[V]** No speed value by itself (three pairs with the playtest switches: off 8.50 / 8.62 /
  8.61 ms, on 8.34 / 8.60 / 8.57 ms; the first two off runs were disturbed).
- **W9, new: the particles' previous axis.** nw4r::ef keeps a "previous axis" in every particle (+0xCC, three
  floats) that the directional, free, point and stripe draw strategies read and rewrite on every draw
  (`DrawDirectionalStrategy::DrawDirectional`, USA `0x80040A90`). Each screen's draw continues from what the
  screen before it left, so the screens depend on each other in order. **[V]** Section 3 missed it: the probe had
  it under per-screen scratch. With an exact guard, stage 3 redid 19,996 of 41,320 screen draws.
- **W9 is solved by giving each screen its own copy.** `MKW_PARTICLE_AXIS_PER_SCREEN=1`: a host-side table per
  screen holds every particle's axis (keyed by the particle's address, checked against its object id at +8);
  the hook on `ParticleManager::Draw` (PAL `0x80034F80`) puts the screen's axes in before the draw and puts the
  particle's own bytes back after it, so no draw leaves a change in a particle. **[V]** Results:
  - Sequential drawing with the switch on is pixel-identical to off in all 7 Visual-Check captures, and costs
    nothing measurable (8.54 / 8.57 / 8.47 ms against off above).
  - Stage 3 at N=4 redoes 286 of 34,600 screen draws (0.8%), all for the vertex-copy seam; none for the axis.
- **Timing, first sign of a gain.** With `AURORA_GEOMETRY_REUSE=1` only, two pairs: game-thread busy off 9.26 /
  9.32 ms, stage 3 N=4 8.06 (disturbed) / 7.45 ms. Frame rate 59.74 / 59.86 fps against 59.97 / 59.99. Per
  parallel frame the stage's own counters give 3.3-3.7 ms for the phase and 4.2-4.4 ms waiting for the GX worker
  between merges (doc 53's view-ring wait, unchanged). Two pairs are not a verdict.
- **Stage 3 crashes with `MKW_DRAW_REPLAY=1`** (6 of 6 runs, N=2 and N=4, a corrupted GX stream in the log:
  "draw vertex data overrun", then an access violation). With `MKW_GX_DL_DIGEST=generation` alone it runs
  (7.46 ms, 59.84 fps). Not looked into. **[V]**
- **Simulation and races are fine:** Test-SimDiff PASS at N=4; M8 and B8 PASS at N=4.

### Why it is not pixel-exact yet

All six Visual-Check runs (three at N=4, three at N=2, baseline = sequential with both switches) differ.

1. **A fixed difference.** Capture `step-005100` differs by the same 6,449 pixels in every run, and the N=2 and
   N=4 captures are byte-identical to each other: on one screen a distant kart is drawn in a slightly different
   pose. `step-002400` differs by the same 1,010 pixels in four of six runs. So at least one cause does not
   depend on timing. **[V]**
2. **Run-to-run differences**, from a few pixels to 12.9% of the frame (one N=4 run, `step-004200`). **[V]**
3. **Ruled out for the fixed one:** the stale-view check. With `MKW_VIEW_CHECK=0` (baseline and stage 3 both) the
   `step-005100` difference is still there. **[V]** (Those runs were noisier than the others and came out at a
   larger capture size, so nothing else is read from them.)

### The lead: the GX stream differs near its start

`MKW_DRAW_THREADS=3check` uses no job: every screen is drawn by a job and again in order on the game thread, the
picture shown is the in-order one, and the two are compared (the words each leaves in guest memory, and the GX
stream token by token). One M8 race, N=4, 8,590 jobs: **[V]**

- 7,518 jobs (seven in eight, so most likely every screen but the first) have a different GX stream, and the
  first difference is on average at **token 73 of 24,530**. Something at the very start of a screen's draw
  depends on the screens drawn before it.
- 7,819 jobs leave different words in memory, 69,984 distinct words in 3,856 ranges. Most are expected: the
  models' view rings (a job writes the slot the frame started at, the in-order draw the next one; ranges of
  hundreds of words of matrix floats, and one-word ring counters that differ by the screen number).
- Short ranges that are not rings, in order of how often they differ:
  - `0x91076690`-`0x910768B0` and the words that point at them (`0x810F9A20`, `0x810F9D38`, `0x810F9DB8`,
    `0x80382BE0`): they look like a heap's block headers and free-list links, so the draw allocates and frees
    there and the result depends on the order. **[I]** A guess at the owner: `EGG::TextureBuffer` (the
    bloom / post-effect buffers).
  - `0x80394718` (12 words) and `0x803946D8` (6 words): floats that differ on **all** screens including the
    first, written by the job and not by the in-order draw. A job of screen 0 starts from the same memory as
    the in-order draw of screen 0, so this one is not an order effect: the job runs a path the game thread
    does not, or the other way round. **[I]** Possibly g3d's state block.
  - `0x803809C8`: a pair of counters.

  The full list is in the shared notes (below).

### What a fresh session should try first

1. **Build e0a6adb0 and read the tokens at the first stream difference** (the `stream screen N first difference`
   lines, job against in order, 40 tokens each side). A gather-pipe byte run decodes as GX commands; whether the
   difference is an address (a buffer or ring slot: harmless by itself) or a value says where to look next.
2. **Name `0x80394718` / `0x803946D8`** (USA addresses; `projects/mkwii-ntsc-u` map) and find why a job writes
   them and the in-order draw does not. This is the only difference seen on screen 0, where order cannot be the
   reason, so it is the cleanest one to explain.
3. **Name the heap at `0x91076xxx`.** If it is the texture-buffer pool, every job allocates the same buffer (all
   start from the frame's first state) where the in-order draws would get different ones: two screens' EFB copies
   then go to one address.
4. **Make the check mode quieter before reading more of it:** leave the view-ring ranges out (compare a job's
   ring slot with the slot the in-order draw used), then the short list is the whole list.
5. Only then time it again. For the pairs: stage 3 cannot run with the playtest switch `MKW_DRAW_REPLAY=1` yet.

Still true from doc 53 section 9: the merge is by difference in 8-byte words against the frame's first memory,
which is not the same as drawing in order (a job that changes 4 bytes of a word writes all 8 back; a job that
writes a word back to its first value is not seen as a write); and the 4 ms a frame of waiting for the GX worker
between merges needs per-job ring positions.

### Section 7, updated

- **W1:** done, exact, keep it off; it only matters with stage 3.
- **Parallel screens (a):** the particle blocker is gone and the first timing is in stage 3's favour, but it is
  not pixel-exact and the cause is not found. **Not ready; worth one more round** on the list above.
- **Pipelining (b):** unchanged, no-go.
- Section 3's claim that host-side hook state does not block parallel screens was wrong: the stale-view check's
  records are shared between the draw threads (an M8 race crashed in them; fixed with a mutex on
  `w/stage3-effects`). Other hooks under the 3D draw have not been audited for it.

**Where things are.** Build workspace `D:\mariokart_8_player\stage3-ws`, toolkit `D:\mariokart_8_player\stage3-toolkit`
(its translator is published from `w/stage3-private`; the draw-alt seed option needs it), test build
`%LOCALAPPDATA%\Programs\WiiCompiled\Stage3P` (fe8bf374). Shared notes folder `stage3-private\`: the check-mode
console log and range list, the Visual-Check crops, the timing CSVs and the scripts.

## Sources

- Translated code: `D:\mariokart_8_player\draw-threads-ws\generated\build_shards\base_common` (NTSC-U), functions
  `func_80678AEC` (`Effects::Mgr::Draw`), `func_80678818`, `func_805A8B74`, `func_805A6DB0`, `func_8055E228`,
  `func_800351C0`, `func_800299C0`, `func_80027790`; a static call graph over all 28,891 translated functions
  (direct calls only; vtable calls are not visible to it).
- Runtime: `runtime/src/hle/eight_view/detail_culling.part.h`, `items.part.h`, `hud.part.h`, `name_balloons.part.h`.
- Doc 53 (branch `w/draw-threads`), sections 2 and 8, and its probe data (`m8c.csv`, shared notes `draw-threads/`);
  doc 60 (branch `w/gt-profile`); doc 02.
