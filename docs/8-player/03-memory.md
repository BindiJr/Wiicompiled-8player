# 3. Memory and heaps

Part of the [8-player research notes](README.md).

Every extra local player adds a camera, HUD layout, effect buffers and sometimes model instances. The game's heaps were sized for the Wii, so this is where an 8-player mod is most likely to fail with an out-of-memory error. The good news: the runtime already gives the game more MEM2 than a retail Wii, and the race heaps grow automatically with the space available.

PAL addresses are from [`projects/mkwii/MAP.txt`](../../projects/mkwii/MAP.txt) and USA addresses match the generated code. **[V]** = checked in code, **[I]** = inferred.

## Guest memory regions (runtime)

| What | Where | Value |
| --- | --- | --- |
| MEM1 size | [guest_abi/memory.h:14](../../runtime/include/guest_abi/memory.h) `kMem1Size` | 24 MiB (same as retail) |
| MEM2 size | [guest_abi/memory.h:15](../../runtime/include/guest_abi/memory.h) `kMem2Size` | **256 MiB** in this checkout (raised from upstream's 128 MiB; retail is 64 MiB). This is the maximum: the uncached view then ends exactly at the locked cache at `0xE0000000` |
| Region bases | same file, lines 16–27 | MEM1 at 0x0 / 0x80… / 0xC0…, MEM2 at 0x10… / 0x90… / 0xD0… (physical / cached / uncached) |
| Region mapping | [memory.cpp:502-563](../../runtime/src/memory.cpp) `Config::WiiDefaults` | Maps MEM1, MEM2, a 2 MiB Kamek mod overlay at `0x81800000` (above the game's MEM1, so mods no longer shrink the race heaps), and the locked cache |
| Alias masks | [guest_flat_memory.cpp:396-399](../../runtime/src/guest_flat_memory.cpp) | 32 MiB MEM1 window, 256 MiB MEM2 window |
| Translator's MEM1 view | [projects/mkwii/recomp.yml:12-16](../../projects/mkwii/recomp.yml) | base `0x80000000`, size `0x01A00000` (24 MiB + 2 MiB overlay) |
| Developer-kit console type | [os_init.cpp:132-145](../../runtime/src/hle/os/os_init.cpp) | `OSGetConsoleType` reports a dev kit whenever MEM2 isn't 64 MiB, so the game accepts the larger MEM2 |

### OS arena (what the game's heaps are carved from)

[system_bridge.cpp:489-619](../../runtime/src/system_bridge.cpp) `SeedLowMemDefaults` writes the low-memory globals the game's OS reads at boot:

| Item | Low-memory address | Value |
| --- | --- | --- |
| MEM1 arena low | `0x80000030` / `0x8000310C` | End of the game's static data: PAL `0x80399180`, USA `0x80394E00`, JPN `0x80398B00` (`guest_region.h:151-155`) |
| MEM1 arena high | `0x80000034` / `0x80003110` | `0x817F0520` (system_bridge.cpp:505), lowered by any mod `MemoryReservations` (:536-547) |
| MEM2 arena low | `0x80003124` | `0x90000800` |
| MEM2 arena high | `0x80003128` | MEM2 end − 128 KiB IOS − 128 KiB IPC − 2 MiB disc file-table reserve (:515-588) |

The game's own arena getters/setters are translated game code, not runtime replacements: PAL `801a10a4`–`801a1104` (`OS::Get/SetMEM1/MEM2ArenaLo/Hi`).

### Can it grow? [I]

- **MEM2: now at its 256 MiB maximum.** Going higher would push the uncached view (`0xD0000000` + size) into the locked cache at `0xE0000000`, which game code uses at that fixed address, and past the 256 MiB MEM2 alias mask in `guest_flat_memory.cpp:399`. The 256 MiB change touched:
  - `guest_abi/memory.h`: `kMem2Size`. The alias mask, backing store, arena seeding, AX audio and the GX write tracker all derive from it. It has to stay a power of two because of the `kMem2Size - 1` masks in `ax_internal.h` and `ax_memory.cpp:136`.
  - `memory.cpp:372`: crash-dump hexdump bound raised to `0xA0000000` (diagnostics only).
  - `system_bridge.cpp:440`: memory snapshot tries 256 MiB first (diagnostics only).
  - The translator's `GuestAddressWindowEnd = 0x94000000` (`CxxLinearCodeGenerator.Expressions.cs:69`) only controls whether constants print as hex, so it was left alone.
- **MEM1: not usefully.** The Kamek overlay is fixed at `0x81800000` and has to stay within branch range (±32 MiB) of its hook sites, and arena high `0x817F0520` is hard-coded.

## Game heaps

The heap creation functions are `EGG::ExpHeap::Create(parentMBlock)` (PAL `80226a1c`, USA `80226698`) and `EGG::ExpHeap::Create(heap)` (PAL `80226ac8`, USA `80226744`). Arguments: size, parent, attributes. Setting a breakpoint or logging hook on these two shows every heap the game makes.

### Boot-time heaps

| Function | PAL | USA | What it does |
| --- | --- | --- | --- |
| `EGG::TSystem::InitMemory` | `80242504` | `80241648` | Creates the root heaps from the OS arenas **[V calls, I purpose]** |
| `RKSystem::Initialize` | `80009194` | `80009154` | Two child heaps: one of a fixed **10 MiB** (`0xA00000`) from the parent at RKSystem+0x18, one of (value + 0x400) from RKSystem+0x1C **[V]**. +0x18/+0x1C are probably the MEM1/MEM2 roots **[I]** |
| `RKSystem::GetSystemHeap` | `80008fac` | | Accessor; `rkSystem` instance at PAL `802a4080` |
| `EGG::SceneManager::createScene` | `8023b0e4` | | Creates each scene's heaps (four `Create` calls) |
| `RootScene::CreateInstances` | `80542d4c` | `8053d810` | **Eight** heaps whose sizes come from a table pointed to from USA `0x8089D5A0`, each + 0x100. Parent at RootScene+0x34 **[V]** |
| `RootScene::SetHeapsGroupId` | `80542a10` | | |
| `ExpHeapGroup::CalculateGroupSizeRecords` | `80009c24` | | |

### Scene heaps (menus and races)

| Function | PAL | USA | What it does |
| --- | --- | --- | --- |
| `GameScene::enter` | `8051ab58` | `805166e4` | Asks the scene's parent heaps (this+0x14/+0x18/+0x1C) how much they can still allocate and creates five child heaps from those amounts **[V]** |
| `GameScene::CreateHeap` | `8051b8e4` | `80517470` | Picks a parent from a per-mode heap array, sizes the new heap from what the parent has free, creates it, and counts it at this+0x253C **[V]** |
| `GameScene::DestroyHeap` | `8051b988` | | |
| `RaceScene::OnEnter` | `80553c50` | `8054dc30` | Creates a heap sized by a field at +0x18D4 of a config object **[V]** |
| `RaceScene::CreateAndInitInstances` | `80554208` | `8054e1e8` | Same pattern, size field at +0xC98; also calls `GameScene::CreateHeap` **[V]** |
| `MenuScene::CreateAndInitInstances` | `80555154` | | |

Other heap creators **[V]**: `RootScene::CreateAudioMgr` (`80542ae0`), `ArchiveMgr::InitAllkartArchivesLoaders` (`805422cc`), `ArchiveMgr::CreateEarthHeap` (`80542524`), `AsyncCourseArchiveLoader::Init` (`80541a70`), `RKNet::Controller::__ct` (`80657004`), `EGG::AudioFxMgr::InitializeFx` (`80211cd8`), `EGG::CoreControllerMgr::__ct` (`80216ab4`).

## What this means for 8 players

- **Race and menu scene heaps take whatever space is left** in their parents (`GameScene::enter`), so more MEM2 or a higher arena high grows them without patching any constants. Whether the extra 128 MiB actually reaches the race heaps depends on how the root heaps in `EGG::TSystem::InitMemory` are sized. Logging `ExpHeap::Create` will show it.
- The **fixed sizes** to watch are the 10 MiB `RKSystem` child heap, the `RootScene` size table, and the RaceScene size fields (+0x18D4, +0xC98).
- Still unmapped: the PAL address of the `RootScene` size table, which objects own the RaceScene size fields, and exactly which root heap is MEM1 versus MEM2.
- **A practical first step:** log every `ExpHeap::Create` call (size + parent) and the free space left in each race heap during a 4-player race. That shows how much headroom 4 players leave before you try 8.
