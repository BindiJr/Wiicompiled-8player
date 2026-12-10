# 75. Vertex-state copy: upstream #459 against ours

Dec 10, 2026. Study for the user's question "should we study theirs versus our implementation to see
which is better?" (U1 left upstream #459 unmerged as a design decision; see the U1 notes in doc 40).
Throwaway branch: `w/vtx-shadow-459` (commit 925a18d0), not for merge.

**Recommendation: keep ours, and take upstream's ideas.** Three small correctness fixes are worth
porting now (all edge cases the game doesn't hit today). Upstream's fixed-size list memo is a tidier
cache, but its speed is mostly the digest policy, which we already have behind
`MKW_GX_DL_DIGEST=generation`. Switching to upstream's design would mean rebuilding the check mode,
the drop reasons, the draw-replay hooks and our two parser shortcuts on top of it, for no measured gain.

## What the copy is for

The particle renderer (`nw4r::ef::DrawStrategyImpl::SetupGP`) asks `GXGetVtxDesc` / `GXGetVtxAttrFmt`
before every emitter. Without a game-thread copy each question waits for the GX worker to finish
everything recorded so far: about 5 ms per frame at 8 screens (doc 17). Both designs keep a copy of the
vertex descriptor and the 8 attribute-format tables on the game thread, follow every setter, gather-pipe
byte and display list that could change them, and drop the copy (one worker sync on the next query)
when they can't follow something.

## The two designs side by side

| | Ours (8266f513, c220a3c5, 896b3825; `gx_vtx_shadow.cpp` + `gx_dl.cpp`) | Upstream #459 (adbcb5fc; all in `gx_vtx_shadow.h`) |
|---|---|---|
| Shape | free functions + a `Shadow` struct; owner thread recorded; `g_copyValid`/`g_inPrimitive` in the header for inline checks | one `Tracker` class (`g_tracker`) with a `ListMemo` member, header-only |
| Refill | after a synced query, only if the worker is between commands (no vertices or partial command buffered), else stays dropped | `Resync(desc, fmts, parserIdle)`: always refilled; the FIFO side stays "not idle" until a payload ends |
| Gather-pipe parse | byte state machine plus two shortcuts: whole commands framed in one step (`_FAST`), vertex writes of the open primitive skipped inline in the write path (`_INLINE`) | byte state machine; vertex payload counted down in `FifoWrite` before the bytes are split |
| Primitive size (FIFO) | `VertexSize`, fallbackComps 0 (the display-list sizing) | `FifoVertexBytes`, fallbackComps 1, the FIFO parser's own sizing; an invalid type gives 0 like the parser |
| Display lists: walk | the worker's own `WalkDisplayList` with a visitor; nested lists walked (depth 8); unknown command = drop | its own loop; the first unframeable byte (unknown, nested call, a draw whose size the worker paths disagree on) ends the walk, and the rest (up to 4 KiB) is scanned for any byte pattern that could be a VCD/VAT load or call; none = still valid |
| Display lists: what is cached | per list address: its VCD/VAT writes in order, the vertex sizes of the formats it draws with, and failed walks. Not cached: lists that draw after a vertex-table write, lists with nested calls | per (address, size): lists that only draw (checked by vertex bytes per format) or only write (≤ 6 writes, replayed). Not cached: lists that both write and draw, lists not framed to the end |
| Cache storage | `unordered_map<uint32_t, entry>` with a heap `vector` of writes per entry; cleared at 32,768 entries | fixed 2048 × 2-way table, 64-byte entries with the writes inline, LRU per set, allocated once |
| When a cached list counts as unchanged | same write generation, and (default) the same XXH3 of its bytes on every call; with `MKW_GX_DL_DIGEST=generation` the generation alone | lists with draws ≤ 64 KiB: same write generation **and the same whole-layout hash** (what the worker's cache keys on); lists without draws or > 64 KiB: XXH3 on every call |
| A list called inside an open primitive | followed as usual (payload sizing not rechecked) | followed; if it changes the tables the copy is dropped |
| XF loads longer than the parser's 4 KiB buffer | payload skipped | copy dropped (the parser overflows when the load arrives split) |
| FIFO list call vs frame begin | frame begin before the copy sees the bytes (already so in `gx_stubs.cpp` / `gx_fifo.cpp`) | moved the same way in #459; also drops the copy when a list call from the FIFO parser runs on the game thread and begins the frame |
| Correctness test in the running game | `MKW_GX_VTX_SHADOW=check`: answers from the worker, compares the copy and the whole table on every query, counts misses by drop reason and by inline-scope caller | none in the game; unit tests only (`gx_vtx_shadow_tests.cpp`, +396 lines) |
| Switches | `MKW_GX_VTX_SHADOW` (0/check), `_DL`, `_DLCACHE`, `_FAST`, `_INLINE`; `MKW_GX_DL_DIGEST` | none |

## What our three features need from it

- **Draw replay (`MKW_DRAW_REPLAY`)** feeds the copy in two ways that upstream has no hook for:
  `GX_HLE_FIFO_WriteBurstByRef` hands it only the CP-load and list-call spans of a by-reference burst
  (`ClassifyBurst` in `draw_replay.cpp` frames bursts the same way `FeedFifo` does), and `SendClosure`
  drops the copy only for recorded closures that touch the vertex state (`ClosureTouchesVertexState`,
  the fix that saved ~15 syncs a frame). Upstream's `FifoBytes` would take the spans (they start on
  command boundaries), but every hook and the closure rule would have to be re-added.
- **Display-list digest (`MKW_GX_DL_DIGEST=generation`)**: ours applies one trust policy to both list
  caches (the worker's scan cache and the copy's). Upstream hard-codes generation trust for lists with
  draws, which matches upstream's worker cache (it skips the digest by write generation by default) but
  **not our default**: our worker hashes every call unless the switch is on (audit C3). Taking upstream's
  memo as it is would make the copy trust a signal the worker doesn't, so it would have to follow
  `DlDigestMode()`; with the switch on, the two policies are the same.
- **Geometry cache (`AURORA_GEOMETRY_REUSE`)** lives in aurora's command processor, on the render side,
  after the worker. It doesn't read the copy and the copy doesn't read it; either design is fine for it.
  Its only link is indirect: the copy decides how often the game thread waits for the worker.

## Cost per display list call (game thread)

- **Ours, default:** a hash lookup (`unordered_map::find`), then XXH3 over the whole list, then a size
  check per used format and the writes replayed from a heap vector. A miss walks the list with the
  worker's walker and allocates the writes vector. Measured (doc 17, doc 33): `FollowDisplayListInVtxShadow`
  0.42 ms/frame at 8P with the cache; the XXH3 part is about 0.17 ms, which `MKW_GX_DL_DIGEST=generation`
  removes (game thread -0.20 ms on Dec 8).
- **Upstream:** a set index and at most two 64-byte entry compares (one cache line on a hit in the first
  way), plus the layout hash, recomputed only after a vertex-table write. No hash of the list for lists
  that draw. Lists that only write are hashed each call, like ours today.
- So most of upstream's advantage per call is the digest policy, which we have as a switch. What is left
  is the container: a fixed table instead of `unordered_map` + `vector`, a few tens of nanoseconds per call
  over a few thousand calls a frame, i.e. well under 0.1 ms. That is below what a whole-frame benchmark
  resolves (run-to-run spread 0.3 ms, doc 33) but near the 0.05 ms merge rule, so it needs the
  alternating pairs below.

## Correctness: what each catches that the other doesn't

Upstream catches, ours doesn't (none seen in the game: check mode 0 mismatches in 15 M+ queries):
1. Gather-pipe primitives sized with the FIFO parser's fallback (1 component) for attributes without a
   component layout. Ours uses the display-list fallback (0). Only an XF-array attribute set to
   `GX_DIRECT` would differ, which the setters and CP decode can't produce from the game.
2. An XF load longer than the parser's 4 KiB buffer arriving split.
3. A list that changes the vertex tables while a `GXBegin` payload is still open.

Ours catches, upstream doesn't:
1. Refill only when the worker is between commands (upstream assumes its tables are current but must
   track parser idleness separately; equivalent in effect, ours is simpler to check).
2. A partial vertex at `GXEnd` (audit C2): upstream also handles it (`End()` resets the parser to not
   idle), so this one is a tie.
3. Nested display lists are walked instead of ending the walk, so lists with nested calls keep the copy
   (upstream drops it unless the scan proves no load).
4. The in-game check mode, which is how every change to the copy has been proven exact here.

## The hybrid tried on `w/vtx-shadow-459`

Our design with upstream's three correctness rules and its cache layout:
- the display-list cache is a fixed 2048 × 2 table with up to 6 VCD/VAT writes inline (only those
  registers are kept; `DecodeVtxCpRegWrite` ignores the rest), no heap per entry; same keys and the same
  `MKW_GX_DL_DIGEST` policy as before;
- gather-pipe primitives sized with fallbackComps 1;
- an XF load longer than 4093 bytes drops the copy;
- a list's vertex-table write inside an open primitive drops the copy.

Results (built and run on Mark, Dec 10):
- **M8: pass** (85 s) with the copy on as shipped.
- **Test-SimDiff: pass**, 8-view equal to 4-view over 2,811 ticks.
- **Check mode (`MKW_GX_VTX_SHADOW=check`) in M8: no mismatch logged, but the race didn't finish** in
  195 s. Check mode syncs on every query, and Mark is the slower PC (event pumps of 120-320 ms). It got
  through fewer than 200,000 queries (no stats line), so this isn't the usual multi-million-query proof.
  To redo on this PC in a quiet slot: check mode with a longer race limit.
- **4P Visual-Check: not run.** It needs a baseline from a main build on the same PC. The hybrid changes
  only what the game thread's copy answers, and it can only add drops, never other answers, so pictures
  can change only through a wrong answer, which check mode and SimDiff would show first.

## Timing plan (quiet window, Mark or this PC alone)

- `Bench-Race.ps1`, 8P Luigi Circuit headless, `AURORA_GEOMETRY_REUSE=1`, draw replay on as in the
  user's launcher; two configs with their own `EXE`: `main` (eight-player-split-screen at the branch
  point) and `hybrid` (`w/vtx-shadow-459`). 5 alternating pairs of 110 s.
- Run it twice: with `MKW_GX_DL_DIGEST` unset (default hashing) and with `=generation`, since the cache
  change and the digest policy overlap.
- Read `busy_median` of the game thread. Merge the cache change only if it is at least 0.05 ms better in
  both runs with 3+ pairs agreeing (the small-speedup rule); the three correctness rules can go in
  regardless (they only add drops, and check mode shows they don't fire in a race).

## Port size, either way

- **Upstream's design into ours (switch):** about 650 lines of header replacing ~700 lines of ours, plus
  re-adding check mode (~200 lines), drop reasons, the inline-scope keep, the two parser shortcuts, the
  draw-replay span and closure hooks, and making its memo follow `MKW_GX_DL_DIGEST`. Our 687-line test
  file would be swapped for upstream's (different API). Two to three days with re-measurement; the upstream
  merge conflicts (5 hunks in the header, 4 in the tests, plus gx_worker/gx_dl/gx_fifo/gx_stubs) go away.
- **Upstream's ideas into ours (recommended):** the hybrid branch: about 100 lines in two files. When we
  merge upstream #459 later, resolve every conflict as "ours" and keep this port.
