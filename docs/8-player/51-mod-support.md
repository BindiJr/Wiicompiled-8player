# 51. Mod support by re-translation (Dec 7, 2026)

Part of the [8-player research notes](README.md). Owner: worker `w/mod-support`.

The user's decision (Dec 7): plan for mod compatibility, favouring **strategy A, re-translation**. A mod's code
changes are applied to the game's code image, then the translator and compiler run over the combined image.
The result is a normal native build: it runs as fast as the stock build, it is cached by a fingerprint of the
patched image, and big packs can ship prebuilt. **Strategy B** (a slow runtime path for patched functions) is a
later option only. Data mods (tracks, models, textures, music, text) only need a file overlay and never touch
the translator.

## 0. What already exists (upstream WiiCompiled)

Most of strategy A is already in the code. This plan builds on it rather than starting over.

| Piece | Where | What it does today |
| --- | --- | --- |
| Kamek/Pulsar reader | `translator/src/Translator.Core/Parsing/Kamek/` | Parses `Code.pul` (module code plus patch commands) |
| Patch planner | `Mods/KamekPatchPlanner.cs` | Sorts every Kamek command: module command, write into base code, write into base data, dropped, unsupported |
| Overlay functions | `Mods/OverlayFunctionBuilder.cs`, `ModFunctionDiscovery.cs`, `ContinuationPlanner.cs` | For each base function a patch lands in: builds the **patched bytes of that whole function** and translates them again; also finds and translates the module's own functions |
| Data patches | `Mods/ModDataPatchWriter.cs` | Emits C++ initializers that write data patches at start-up (memory phase and post-REL phase) and register the module's code ranges as executable |
| CLI | `Translator.Cli/Program.cs` `translate-mod`, `TranslationProjectConfig.cs` `profiles:` in `recomp.yml` | One profile per pack (Retro Rewind today), pinned to a `requires_dol_sha256` |
| Dispatch | `runtime/include/guest_abi/dispatch.h` `FunctionKind` | At each address the winner is chosen by priority: **Native (10000) > ModTranslated (100+) > BaseTranslated (0)** |
| Hook chaining | `abi_bridge.h` `REGISTER_NATIVE_WRAPPER_AS` + `MKW_GUEST_NEXT` | A native wrapper calls the next one down, so a mod's version of the function still runs under our hook |
| File overlay | `hle/storage/riivolution.cpp`, `dvd.cpp`, `[paths] overlay_roots` | Folders layered over the disc; Riivolution XML `<file>`/`<folder>` honoured; `<memory>` ignored |
| Base-reuse record | `Mods/BaseTranslationModAwareness.cs` | Records which patched addresses land inside translated functions, so a new `Code.pul` only forces a re-translation when needed |
| Write guard | `recomp_mod_loader.cpp` | Any run-time write to code is fatal ("Runtime executable patches are not supported") |

So upstream already re-translates at **function granularity**: a patched function is translated again from its
patched bytes and registered at the same address as an overlay. That is strategy A in all but name. What is
missing for general mods:

1. **Other patch formats.** Gecko codes and Riivolution `<memory>` patches are ignored. Only Kamek is read.
2. **One patched image as the input.** Today the base translation reads a pinned, clean `main.dol`, and the
   mod is a separate pass over a separate module image. A general pipeline wants one step, "apply all patches
   to the image", then one translation.
3. **Caching by fingerprint.** A profile is pinned by hand in `recomp.yml`. Nothing caches a build per mod set.
4. **Knowing when a mod collides with an 8-player hook.** Natives win silently. A mod that rewrites a function
   we replace (rather than wrap) is dropped without a word, and a wrapper may pass bad state to the mod's code.
5. **A per-user mods folder for data.** `overlay_roots` exists but lives in `Config.toml`, with no notion of
   several mods and no log of what replaced what.

This worker ships (5), the fingerprint check for (4), and a manual proof of (2). (1) and (3) are the
automation plan in section 8.

## 1. The A pipeline end to end

```
 clean disc ──► main.dol, StaticR.rel (sha256 pinned, as today)
                     │
 mod set ──────► [1] patch applier ──► patched image + patch manifest
 (Code.pul,          │                    (every write: address, old bytes, new bytes, source mod)
  Gecko .gct,        │
  Riivolution        ▼
  <memory>)     [2] fingerprint = sha256(patched dol ‖ patched rel ‖ added modules ‖ translator version
                     │                    ‖ runtime native index digest ‖ compiler id)
                     ▼
                [3] cache lookup  ── hit ──► reuse the built game (exe + data init)
                     │ miss
                     ▼
                [4] translator over the patched image (same commands as stock:
                     │  generate-data-init, translate-recursive, emit-build-shards)
                     ▼
                [5] clang/ninja (the bundled LLVM-MinGW, same as first-time setup)
                     ▼
                [6] store under cache/<fingerprint>/, record the patch manifest beside it
```

### 1.1 Applying patches to the image

The applier works on the **loaded image**, not the files: the DOL sections at their load addresses and the
REL **after relocation** at its load address (`RelFile.Load(...).BuildImage(loadAddress, applyRelocations: true)`
is already how `generate-data-init` embeds it). Patches name guest addresses, so the applier maps an address to
(section, offset) and writes there.

| Patch kind | Source | Applied as |
| --- | --- | --- |
| Write 8/16/32 bits, write a run of bytes | Gecko `00/02/04/06`, Riivolution `<memory offset value>`, Kamek `Addr32/16/8`, `Patch` | Bytes written in place |
| Branch to added code | Gecko `C2` (insert ASM), Kamek `Branch`/`BranchLink` | Write a `b`/`bl` at the site; the inserted body becomes added code (below) |
| Added code module | Kamek/Pulsar module, Gecko `C2` bodies | A new executable section at a free address (Pulsar uses `0x81800000` today), translated like any other code |
| Conditional / pointer codes | Gecko `2x`, `4x`, `Ex`... | **Not static.** These run each frame and read memory. Reject them with a clear message; they are a B-only feature |

After applying, the applier writes a **patch manifest** (JSON): every write with address, old bytes, new
bytes and the mod it came from. The manifest drives conflict reports (section 3) and lets two mods that write
the same bytes be caught **before** translating ("mod X and mod Y both write 0x805A1234").

The existing Kamek path already holds most of the applier: `KamekPatchPlanner` sorts commands into code
writes, data writes and module commands. The change is to apply the code writes to one image instead of
building one overlay per function. Keeping the overlay path as a mode is also fine: it is the same idea with
a smaller translation unit.

### 1.2 How the translator takes the patched image

The translator reads `inputs.dol.path` and `inputs.rel.path` from `recomp.yml` and checks their `sha256`.
For a patched image:

- a generated `recomp.yml` beside the patched files, with the **patched** hashes and `base_sha256` naming the
  clean image it came from. The clean-hash check stays: the applier only starts from a clean, pinned disc.
- added modules: one more input section per module (`inputs.modules[]: path, load_address`), plus their entry
  points added to `translation.entry_points` (or found by `ModFunctionDiscovery`, which does this today).
- the function map (`MAP.txt`) stays valid for the base code, since branch inserts don't move functions.
  Added modules get function starts from discovery.
- **Translator optimizations stay derived from the code itself.** One known exception today is the hand-written
  address list in `TranslatedBuildShardEmitter.RequiresGenericDirectCall` (section 6). It only keeps some calls
  on the generic path, so a mod can't break it, but it should move to the hook map.

### 1.3 Caching by fingerprint

The fingerprint covers everything that changes the output: the patched images, the added modules, the
translator build, the runtime's native index digest (the hooks decide which addresses are skipped) and the
compiler identity. It works like a shader cache:

- `cache/<fingerprint>/` holds the built game, the patch manifest and the translation provenance.
- The same mod set on another PC gives the same fingerprint, so **prebuilt builds** for big packs are a
  download keyed by that hash. They are only a convenience: the user can always build locally.
- The existing `BaseTranslationModAwareness` record is a finer cache key for the overlay mode: if only bytes
  outside translated functions changed, the base translation is reused and only data init is rebuilt.

### 1.4 Where the compiler comes from

The same place as first-time setup: the install already ships the translator and the LLVM-MinGW toolchain
(`Launcher/Build-Installer.ps1`, `build-cache.sh`), because every user builds their game once. A mod build is
the same build with different inputs. Cost is the full first-time setup time on a cache miss (tens of
minutes on a desktop), and nothing on a hit. A partial rebuild (only the shards whose functions changed) is a
later speed-up: shard sources are content-addressed, so ninja already skips shards whose text did not change.

## 2. Our HLE hooks on a modded image: one name/address map

Every 8-player feature is a native registered at a guest address. The address is written as the PAL address
and converted per region by `GuestRegion::Map` / `MKW_GADDR` (table `guest_abi/guest_versions.inc`, test
`mkw_region_address_tests`). That map already solves "same function, different address". For mods it needs
one more column:

Example row (illustrative values):

| Name | PAL | NTSC-U | NTSC-J | Size | Stock fingerprint | Kind |
| --- | --- | --- | --- | --- | --- | --- |
| `RaceInfo::update` | `0x80532F48` | ... | ... | `0x1A4` | `sha256[..16]` | wrapper / replacement |

- **Name → address** stays the single source of truth. Our code keeps naming PAL addresses and the region
  map converts them. A base-code patch never moves functions (branch inserts and in-place writes keep every
  address), so the map stays valid on a modded image. Only the **contents** at the address change, and that
  is what the fingerprint watches.
- The rows come from what already exists: the translator's **native index** (`emit-native-index`, every
  `REGISTER_NATIVE_*` / `PPC_NATIVE_OVERRIDE*` with its source file) for the hooked addresses, and `MAP.txt`
  for sizes (next function start minus this one).
- A mod's **added** code never collides with our hooks: it lives at new addresses that we never register.
- If a future mod format did move functions (a full relink), the map would have to come from symbols. None of
  the formats in scope (Kamek, Gecko, Riivolution) does this.

## 3. Conflict detection: hook fingerprints

**Rule:** for every hooked address, hash the original guest bytes of the whole function and compare with a
committed table. A mismatch means a mod changed a function we hook.

- **Table:** `runtime/src/mods/hook_fingerprints_<region>.inc`, one row per hooked address: PAL address,
  byte count, FNV-1a 64 of the bytes, whether the source file is an 8-player file (`hle/eight_view*`,
  `eight_view_*.cpp`, ...). Generated offline from the clean image by a translator front-end command
  (`emit-hook-fingerprints`) and committed. Regions without a table skip the check with one log line.
- **At start-up:** at the start of `DVDInit`, before the overlays are applied. DOL hooks are hashed from guest
  memory: it still holds the image the build embedded (`InitializeDataSections` copies `.text` too, and
  run-time writes to code are fatal). REL hooks are hashed from the embedded REL image itself (`kData_StaticR`).
  The runtime copies the REL above the MEM1 arena start, and OSInit's ClearArena zeroes that before
  `DVDInit`. The first M8 run read guest memory for them and reported all 223 REL hooks as changed on a stock
  build. Stock build: every row matches, and the log has one summary line. Modded build:
  ```
  [mod] CONFLICT: the code at 0x8054DC30 (RaceScene_OnEnter_80553c50, 8-player hook) differs from the stock game (a mod changed it); the mod's version runs inside our wrapper
  [mod] hook fingerprints: 817 hooked function(s) checked, 816 match the stock game, 1 changed (1 of them 8-player hooks), 0 unreadable
  ```
- **Offline, before translating:** the same table against the patch manifest gives the report with the mod's
  name: "mod *Retro Rewind* changes 8-player hook *RaceInfo::update* (3 writes)". That is the version users
  see in a mod manager. The run-time check is the safety net for builds made by hand.
- What a conflict means depends on the hook kind:
  - **wrapper** (`REGISTER_NATIVE_WRAPPER_AS` + `MKW_GUEST_NEXT`): the mod's version runs inside our hook.
    Usually fine, worth a playtest.
  - **replacement** (`PPC_NATIVE_OVERRIDE*`, `REGISTER_NATIVE_FUNCTION*`): the mod's change is **lost**. This
    is the case to report loudly. Many replacements are OS/GX/DVD HLE that no game mod should touch; DVD is the
    exception (Pulsar replaces `DVDOpen`, which upstream already handles by excluding it).
- New hooks without a table row are caught by the test: the table generator lists every native index entry,
  so a stale table shows up as a row-count difference.

## 4. Data overlay rules

`MKW_MODS_DIR=<folder>` (default off). Each **immediate subfolder** of that folder is one mod:

- A mod folder shaped like the disc's `files/` tree replaces disc files of the same path
  (`<mods>/MyTrack/Race/Course/castle_course.szs` replaces `/Race/Course/castle_course.szs`).
- A mod folder with Riivolution XML (`riivolution/*.xml` or `xml/*.xml`) is read as a Riivolution pack:
  `<file>`, `<folder>` and by-name folder mappings apply, `<memory>` is ignored (it is a code patch: section 1.1).
- **Order:** mod folders apply in name order, so a later name wins on the same file
  (`10-base` < `20-fixes`). The log names every file two mods both replace.
- **Precedence** against other roots: command line / `Config.toml` `overlay_roots` > `MKW_MODS_DIR` > the
  canonical Retro Rewind root > a mod manifest compiled into the build.
- **New files** (paths not on the disc) are added. The runtime FST is rebuilt with them, as Riivolution
  `create="true"` does today.
- **Logging:** one line per mod with its count of replaced and added files, and up to the first 8 paths.
- Save data and NAND are not overlaid.
- Data mods never need a rebuild and are independent of the translator. They can combine with a code mod build.

## 5. Strategy B, later: a slow path for patched functions

B keeps the stock native build and gives patched functions a run-time fallback. Clang's
`-fpatchable-function-entry=N` leaves N NOPs at each translated function's entry. At start-up, for each
function whose guest bytes differ from the stock fingerprint (section 3 already finds them), the runtime
rewrites that entry into a jump to an interpreter (or a small JIT) that runs the patched guest code.

| Cost | Size |
| --- | --- |
| Every translated function, always | a few NOPs at entry: about 0.5-1 % code size, near-zero time (NOPs are decoded but cheap; worth one benchmark) |
| A patched function | interpreter speed, ~20-50x slower than translated code for that function only. Fine for menu code, bad for per-frame physics |
| Engineering | a PowerPC interpreter with paired singles, matching our float behaviour bit-exactly (the float-emu work), plus writable code pages on Windows |
| Per-frame codes (Gecko `2x/4x/Ex`) | only B can do these: a per-frame hook runs the code list |

B is worth it only for many small or per-frame codes where waiting for a rebuild is the real cost. A covers
the packs people actually use (Pulsar/Kamek) at full speed.

## 6. Code that assumes stock addresses

These need the name/address map (or the patch manifest) before mods are general:

| Where | Assumption | Fix |
| --- | --- | --- |
| ~818 hook registrations (`PPC_NATIVE_OVERRIDE*` 552, `REGISTER_NATIVE_WRAPPER_AS` 233, `REGISTER_NATIVE_FUNCTION*` 31, `REPLACEMENT_AS` 1) | The function at the address is stock code | Fingerprint table (section 3) |
| 273 `MKW_GADDR(...)` uses in 55 files | Data globals and code addresses sit at their stock place | Valid for patch-type mods (nothing moves); revisit only for relinking formats |
| ~850 raw `0x80xxxxxx` literals under `runtime/src/hle` (8-player parts, audio, boot race, draw replay) | Stock data layout and, in some, stock code addresses | Move code addresses to `MKW_GADDR`; leftovers already listed in [typed structs](27-typed-structs.md) |
| `system_bridge.cpp` constructor ranges (`0x80244DE0-0x80244EA0`, `0x8088F400-0x8088F704`) | Stock `.ctors` bounds | Read from the DOL/REL section table at translate time |
| `recomp_mod_loader.cpp` `IsKnownBaseRelLoaderWrite` (LR ranges) | Stock REL loader location | Fine for patch mods; listed for completeness |
| `TranslatedBuildShardEmitter.RequiresGenericDirectCall` (25 addresses) | Diagnostic hooks at stock addresses | Derive from the native index (hooks with a runtime toggle) |
| `recomp.yml` `inputs.*.sha256`, `requires_dol_sha256` | Clean image only | Section 1.2: clean hash pins the base, patched hash pins the build |
| PGO profiles `runtime/pgo/*.profdata.gz` | Stock function bodies | A modded build skips PGO for changed functions (clang ignores mismatched profiles; warns) |
| `projects/*/data_addresses.txt`, `region_port.json` | Stock data addresses per region | Valid for patch mods |
| `Mods/Mkwii/RetroRewindRegionPatches.cs`, Retro WFC planners | Retro Rewind specifics | Already per-pack; stays |

## 7. Proof of concept (offline)

See section 9 for the result and the exact steps.

## 8. Automation plan

Built from the manual steps in section 9, in order:

1. `translator patch-image --project <recomp.yml> --mod <file>... --out <dir>`: apply Kamek/Gecko/Riivolution
   writes to the loaded image, write the patched DOL/REL, the patch manifest and a derived `recomp.yml`.
2. `translator mod-fingerprint --project <derived recomp.yml>`: print the cache key (section 1.3).
3. The launcher: on a mod set change, compute the fingerprint, reuse `cache/<fp>` or run the normal
   LocalBuild against the derived project in its own workspace, then point the game at the built exe.
4. `emit-hook-fingerprints` against the patch manifest: the "mod X changes 8-player hook Y" report before
   building.
5. Later: prebuilt downloads keyed by fingerprint; a Gecko reader; partial rebuilds.

## 9. Status (w/mod-support)

Checked on NTSC-U (RMCE01), the only clean image on the build PC, with a full LocalBuild in the worker's own
workspace.

- **Data overlay `MKW_MODS_DIR`:** done.
  - M8 passes with the switch off, with an empty folder (`mods: 0 mod folder(s)`), and with one mod.
  - The mod was `10-luigi-is-meadows/Race/Course/beginner_course{,_d}.szs`, copies of `farm_course{,_d}.szs`.
    The log said `mods: 10-luigi-is-meadows replaces 2 disc file(s), adds 0` and named both files.
  - The headless capture at step 1500 shows the M8 race (Luigi Circuit) running on Moo Moo Meadows.
- **Hook fingerprints:** done for NTSC-U. PAL and NTSC-J still need their tables, generated on a PC that has
  those discs.
  - `hook_fingerprints_ntsc_u.inc` has 817 hooked functions; 207 come from 8-player files, and all 207 are
    wrappers.
  - At start-up, the stock build logs `817 hooked function(s) checked, 817 match the stock game`.
  - The first run read REL hooks from guest memory and showed 223 false conflicts (see section 3). REL hooks
    now read the embedded image.
  - The host test `mkw_hook_fingerprint_tests` covers hashing, conflict lines, unreadable rows, table shape
    and the mods-folder survey.
  - Offline report: `emit-hook-fingerprints --compare` on the lap patch gives 0 of 817 changed (exit 0). On an
    image with `RaceScene::OnEnter` patched it prints one `CONFLICT: this image changes 8-player hook
    RaceScene_OnEnter_80553c50 ...; the mod's version runs inside our wrapper` line (exit 4).
- **Proof of concept:** done. One constant changed, then re-translated and built. The race HUD shows **LAP
  1/2** instead of 1/3, the start-up check reports 817/817 (the patched function is not hooked) and M8 passes.

### 9.1 The manual steps (each becomes a line of section 8)

The scripts are in [51-mod-support-poc/](51-mod-support-poc/) (`patch.py`, `build-poc.ps1`; the workspace paths in them are the worker's).

1. **Pick the change.** In the NTSC-U map, `Raceinfo::GetLapCount` is at 0x8052EB5C. The translated code
   (`generated/build_shards/.../func_8052EB5C`) has `r3 = 3;` (`li r3,3`, the default lap count) at
   0x8052EB60. The function is not in the hook table.
2. **Find it in the file.** It is in StaticR.rel section 1, so the file offset is the address minus the load
   address: 0x8052EB60 - 0x8050BF60 = 0x22C00. Check the bytes `38 60 00 03` (the only match of that word
   followed by `lwz r0,0xB90(r4)`), then write `38 60 00 02`. Relocated fields must not be patched in the raw
   file: they are rewritten at load. `patch-image` should patch the loaded image and write back only
   unrelocated bytes.
3. **Derive the project.** Copy `projects/mkwii-ntsc-u/recomp.yml` with `inputs.rel.sha256` replaced by the
   patched file's digest. LocalBuild picks the project by the `main.dol` digest, then requires the REL digest
   to match. Nothing else pins it (no C++ or C# copy of the REL digest).
4. **Optional offline report.** Run `translator emit-hook-fingerprints --project <derived recomp.yml>
   --native-source-dir runtime/src --compare runtime/src/mods/hook_fingerprints_ntsc_u.inc`. Exit 0 means no
   hook is touched.
5. **Build.** Run a normal `LocalBuild.ps1 -Profile base` over the workspace that holds the patched
   `Assets/StaticR.rel` and the derived project. This took 5 minutes on a warm workspace. The translator saw
   the new input digest and translated again, and ninja rebuilt the changed shards and the data blob.
6. **Check.** The translated function now has `r3 = 2;`. A headless race with `MKW_CAPTURE_STEPS=1500` shows
   LAP 1/2.
7. **Put it back.** Restore the clean REL and project file, so the next stock build in that workspace
   translates the clean image again. The automated version keeps a workspace per fingerprint instead.

What was learned for the automation:
- The patched image is the only input that changes. The translator, the native index and the compiler stay
  the same, so the fingerprint in section 1.3 is enough as a cache key.
- A per-fingerprint workspace avoids step 7 and keeps the stock build warm.
- Hand-written step 2 is the fragile part. Gecko/Kamek addresses are guest addresses, so `patch-image` has to
  map them through the DOL section table / REL section 1 and must refuse writes into relocated fields.
