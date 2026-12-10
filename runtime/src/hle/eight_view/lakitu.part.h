// Part of eight_view_mode.cpp: Lakitu for the spectator screens.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// ---- Lakitu for the spectator screens ----------------------------------------------------------
// Lakitu::Manager::CreatePlayers (USA 0x8071A050) loops over the race screens, and for screen i
// makes a Lakitu for the racer hudPlayerIds[i] only when its kart is local (in VS), loading its
// graphics for screen i (Player::LoadGraphics enables model screen bit 16 + i, which
// ModelDirector::UpdateVisibility checks, so a Lakitu only shows on its own screen). The manager is
// a 40-byte object with room for four (players at +0x14, count at +0x24), and its disposer always
// destroys the global instance, so a second real manager cannot be made safely.
//
// Instead the spectated racers' Lakitus live in bare 40-byte holders, one per bank of 4 screens (4-7,
// and 8-11 with 12 screens): after the game's Init, CreatePlayers runs on each with only that bank's
// karts marked local and each new Lakitu is initialised, and the manager calls that just loop over the
// players (Update, StartCountdownAnm, ToggleVisible) run on them too. The holders' Lakitus are destroyed
// through their own virtual destructor just before the real manager's.
namespace {
const uint32_t kKartObjectManager = MKW_GADDR(809C18F8); // KartObjectManager*: +0x20 KartObject*[]
// The Lakitu manager and its players: mkw::lakitu::Manager / Player (mkw/guest_types.h). The holder
// is a bare copy of the manager, mkw::lakitu::Manager::kSize bytes with room for kMaxPlayers.

uint32_t g_lakituManager = 0; // the game's manager the holders are attached to
std::array<uint32_t, kExtraBanks> g_lakituHolders{}; // bank b + 1's holder, 0 when none
// A holder has the game manager's kMaxPlayers Lakitus: one bank.
static_assert(kBankSize <= mkw::lakitu::Manager::kMaxPlayers);
bool AnyLakituHolder() {
    return std::any_of(g_lakituHolders.begin(), g_lakituHolders.end(), [](uint32_t h) { return h != 0; });
}

// The kart flags of racer playerId (KartStatus +0x14: CPU / local bits); invalid if unreadable.
mkw::KartStatus KartStatusOf(uint32_t playerId) { return mkw::KartObjectManager::Get().Status(playerId); }

struct SavedRegs {
    std::array<uint32_t, 32> gpr;
    uint32_t lr;
    uint32_t cr;
};

SavedRegs SaveRegisters(const CpuContext* ctx) {
    SavedRegs s;
    std::memcpy(s.gpr.data(), ctx->gpr, sizeof(uint32_t) * 32);
    s.lr = ctx->lr;
    s.cr = ctx->cr;
    return s;
}

void RestoreRegisters(CpuContext* ctx, const SavedRegs& s) {
    std::memcpy(ctx->gpr, s.gpr.data(), sizeof(uint32_t) * 32);
    ctx->lr = s.lr;
    ctx->cr = s.cr;
}

// Free bytes in the expanded heap holding addr (MEM::FindContainHeap, PAL 0x80198658; its free list at
// +0x3C, a block's size at +4), or 0 if it isn't one.
uint32_t HeapFreeBytes(CpuContext* ctx, uint32_t addr) {
    const SavedRegs regs = SaveRegisters(ctx);
    ctx->gpr[3] = addr;
    MKW_GUEST_FUNC(80198658)(ctx);
    const uint32_t heap = ctx->gpr[3];
    RestoreRegisters(ctx, regs);
    if (!IsGuestPointer(heap) || Memory::Read32(heap) != 0x45585048u) { // "EXPH"
        return 0;
    }
    uint32_t sum = 0;
    uint32_t n = 0;
    for (uint32_t b = Memory::Read32(heap + 0x3C); IsGuestPointer(b) && n < 200000; b = Memory::Read32(b + 0x0C), ++n) {
        sum += Memory::Read32(b + 4);
    }
    return sum;
}

// The race scene's MEM2 heap (GameScene +3224, as the menus' kart heaps use, menu_models.part.h) and what it can
// still give (EGG::Heap::getAllocatableSize, vtable +36, alignment 4); 0 when missing or locked.
uint32_t SceneMem2Heap(CpuContext* ctx, uint32_t* allocatable) {
    const SavedRegs regs = SaveRegisters(ctx);
    MKW_GUEST_FUNC(8051BED0)(ctx); // GameScene::GetCurrent
    const uint32_t scene = ctx->gpr[3];
    uint32_t heap = IsGuestPointer(scene) ? Memory::Read32(scene + 3224) : 0;
    if (IsGuestPointer(heap) && (Memory::Read16(heap + 28) & 1u) != 0) {
        heap = 0; // locked (GameScene::FinalizeEnter)
    }
    uint32_t size = 0;
    if (IsGuestPointer(heap)) {
        const uint32_t fn = Memory::Read32(Memory::Read32(heap) + 36);
        ctx->gpr[3] = heap;
        ctx->gpr[4] = 4;
        ctx->gpr[12] = fn;
        ctx->ctr = fn;
        InvokeIndirectCpu(fn, ctx);
        size = ctx->gpr[3];
    }
    RestoreRegisters(ctx, regs);
    if (allocatable != nullptr) {
        *allocatable = size;
    }
    return IsGuestPointer(heap) ? heap : 0;
}

// EGG::Heap::BecomeCurrentHeap(heap) (PAL 0x80229D74): the previous current heap.
uint32_t BecomeCurrentHeap(CpuContext* ctx, uint32_t heap) {
    const SavedRegs regs = SaveRegisters(ctx);
    ctx->gpr[3] = heap;
    MKW_GUEST_FUNC(80229D74)(ctx);
    const uint32_t previous = ctx->gpr[3];
    RestoreRegisters(ctx, regs);
    return previous;
}

// The model heaps: ModelDirector::LinkAnimation (USA 0x80559A6C) allocates with new(size, heap, 4), heap =
// *(holder + 16), holder = a global pair at PAL 0x809C1850 (USA 0x809BD090) by the director's +60 (0 or 1), not the
// current heap. So a bank built in MEM2 also has holder 0's heap pointed at the MEM2 heap for the call (L1, Dec 10).
constexpr uint32_t kModelHeapHolderOffset = 16;
// ... and the g3d animation objects (AnmObjChrRes / AnmObjChrBlend::Construct, through
// ModelTransformator::LinkAnimationByName) take the holder's allocator at +24, an EGG::Allocator over its heap.
constexpr uint32_t kModelAllocatorOffset = 24;
constexpr uint32_t kEggAllocatorSize = 64; // EGG::Allocator is 28 bytes (MEMAllocator, vtable, heap, alignment)
uint32_t g_mem2ModelAllocator = 0;         // an EGG::Allocator over the scene's MEM2 heap, made once per race
uint32_t g_mem2ModelAllocatorHeap = 0;
uint32_t Mem2ModelAllocator(CpuContext* ctx, uint32_t mem2) {
    if (g_mem2ModelAllocator != 0 && g_mem2ModelAllocatorHeap == mem2) {
        return g_mem2ModelAllocator;
    }
    const SavedRegs regs = SaveRegisters(ctx);
    ctx->gpr[3] = kEggAllocatorSize;
    MKW_GUEST_FUNC(80229DCC)(ctx); // operator new (the current heap: MEM2 here)
    const uint32_t block = ctx->gpr[3];
    if (IsGuestPointer(block)) {
        ctx->gpr[3] = block;
        ctx->gpr[4] = mem2;
        ctx->gpr[5] = 32;
        MKW_GUEST_FUNC(8020F62C)(ctx); // EGG::Allocator::__ct(allocator, heap, alignment)
    }
    RestoreRegisters(ctx, regs);
    g_mem2ModelAllocator = IsGuestPointer(block) ? block : 0;
    g_mem2ModelAllocatorHeap = g_mem2ModelAllocator != 0 ? mem2 : 0;
    return g_mem2ModelAllocator;
}
uint32_t ModelHeapHolder(uint32_t i) {
    const uint32_t holder = Memory::Read32(MKW_GADDR(809C1850) + i * 4);
    return IsGuestPointer(holder) ? holder : 0;
}

// For one call: the current heap, model heap holder 0's heap and its g3d allocator all the scene's MEM2 heap
// (mem2 0: nothing changes); put back when the scope ends.
struct Mem2ModelScope {
    CpuContext* ctx;
    uint32_t mem2, previousHeap = 0, holder = 0, heap = 0, allocator = 0;
    Mem2ModelScope(CpuContext* c, uint32_t m) : ctx(c), mem2(m) {
        if (mem2 == 0) {
            return;
        }
        previousHeap = BecomeCurrentHeap(ctx, mem2);
        holder = ModelHeapHolder(0);
        if (holder != 0) {
            heap = Memory::Read32(holder + kModelHeapHolderOffset);
            allocator = Memory::Read32(holder + kModelAllocatorOffset);
            Memory::Write32(holder + kModelHeapHolderOffset, mem2);
            if (const uint32_t a = Mem2ModelAllocator(ctx, mem2); a != 0) {
                Memory::Write32(holder + kModelAllocatorOffset, a);
            }
        }
    }
    ~Mem2ModelScope() {
        if (mem2 == 0) {
            return;
        }
        if (holder != 0) {
            Memory::Write32(holder + kModelHeapHolderOffset, heap);
            Memory::Write32(holder + kModelAllocatorOffset, allocator);
        }
        BecomeCurrentHeap(ctx, previousHeap);
    }
    Mem2ModelScope(const Mem2ModelScope&) = delete;
    Mem2ModelScope& operator=(const Mem2ModelScope&) = delete;
};

// Before each set of Lakitus is built: the race heap's free space (the manager's) and the model heaps' (B33).
void LogLakituHeaps(CpuContext* ctx, uint32_t manager, const char* which) {
    uint32_t model[2] = {};
    for (uint32_t i = 0; i < 2; ++i) {
        const uint32_t h = ModelHeapHolder(i);
        const uint32_t heap = h != 0 ? Memory::Read32(h + kModelHeapHolderOffset) : 0;
        model[i] = IsGuestPointer(heap) ? HeapFreeBytes(ctx, heap) / 1024 : 0u;
    }
    RT_LOGF("eight-view", "Lakitu: building %s: race heap %u KB free, model heaps %u / %u KB%c", which,
            HeapFreeBytes(ctx, manager) / 1024, model[0], model[1], 10);
}

void CreateSpectatorLakitus(CpuContext* ctx, uint32_t manager, uint32_t gameBytes) {
    const uint32_t scenario = RaceScenario();
    if (!HudForSpectators() || !g_state.assigned || scenario == 0) {
        RT_LOGF("eight-view", "Lakitu: spectator screens not ready (assigned %d); none made for them\n",
                g_state.assigned ? 1 : 0);
        return;
    }
    // Which karts count as local while CreatePlayers runs: the spectated racers on screens 4-7 only.
    // The holder has room for four Lakitus; a spectator on screen 3 (3 local players) gets its Lakitu
    // from the game's own manager instead (see LakituManager_Init).
    // The flags are put back when the block ends (also if CreatePlayers throws).
    constexpr uint32_t kLocal = mkw::KartStatus::kFlagLocal;
    g_lakituManager = manager;
    // Test switch MKW_TWELVE_LAKITU=0: no Lakitus for screens 9-12 (measuring the race heap's headroom).
    static const bool s_noBank2 = [] {
        const char* v = EnvSwitches::Get("MKW_TWELVE_LAKITU");
        return v != nullptr && std::strcmp(v, "0") == 0;
    }();
    // A bank's Lakitus load their graphics into the heap the game's manager lives in (MEM1, ~7 MB): with 12
    // screens it has ~400 KB left, less than four more Lakitus need, and the load failed inside
    // ModelDirector::LinkAnimation (Dec 9, 2026). So a bank is only made when the heap has room for what the
    // previous bank took, plus a margin.
    // The first bank is measured against what the game's own four took (B33, Dec 10, 2026: on Toad's Factory with 12
    // screens the race heap had 377 KB left for screens 5-8's, four Lakitus take ~590 KB, and the load crashed in
    // ModelTransformator::PlayAnmNoBlend; Luigi Circuit had 822 KB).
    uint32_t bankBytes = gameBytes;
    for (uint32_t bank = 1; bank < kBanks && bank * kBankSize < g_state.screens && !(s_noBank2 && bank > 1); ++bank) {
    const uint32_t freeBefore = HeapFreeBytes(ctx, manager);
    const uint32_t wanted = bankBytes + bankBytes / 4 + 64u * 1024u;
    // A bank, when the race heap (MEM1) is short: built in the scene's MEM2 heap (L1; every bank since B33). When MEM2
    // is short too, that bank's screens get no Lakitu (logged) rather than a crash.
    uint32_t mem2 = 0, mem2Free = 0;
    if (freeBefore < wanted) {
        mem2 = SceneMem2Heap(ctx, &mem2Free);
        for (uint32_t i = 0; i < 2; ++i) {
            const uint32_t h = ModelHeapHolder(i);
            const uint32_t heap = h != 0 ? Memory::Read32(h + kModelHeapHolderOffset) : 0;
            RT_LOGF("eight-view", "Lakitu: model heap holder %u %08X heap %08X (%u KB free)%c", i, h, heap,
                    IsGuestPointer(heap) ? HeapFreeBytes(ctx, heap) / 1024 : 0u, 10);
        }
        if (mem2 == 0 || mem2Free < wanted || ModelHeapHolder(0) == 0) {
            RT_LOGF("eight-view", "Lakitu: none for screens %u-%u: their heap has %u KB free, the scene's MEM2 heap %u KB, the last "
                    "bank took %u KB%c", bank * kBankSize + 1, std::min(g_state.screens, (bank + 1) * kBankSize), freeBefore / 1024,
                    mem2Free / 1024, bankBytes / 1024, 10);
            break;
        }
    }
    uint32_t holder = 0;
    {
        std::array<std::optional<mkw::ScopedGuestWrite<uint32_t>>, kMaxScreens> flagsLocal;
        for (uint32_t screen = 0; screen < g_state.screens && screen < flagsLocal.size(); ++screen) {
            const uint32_t playerId = static_cast<uint8_t>(ScreenRacerAt(screen));
            const mkw::KartStatus kart = playerId < kPlayerCount ? KartStatusOf(playerId) : mkw::KartStatus();
            if (!kart.Valid()) {
                continue;
            }
            const uint32_t flags = kart.Flags().Get();
            // A TV screen gets no Lakitu (as the 3-player race's 4th screen: its racer is a CPU).
            const bool local = BankOf(screen) == bank && !IsTvScreen(screen);
            flagsLocal[screen].emplace(kart.Flags(), local ? (flags | kLocal) : (flags & ~kLocal));
        }
        // Banks past 1 (screens 8-11) are built as screens 4-7: Lakitu::Player::LoadGraphics keeps a table
        // per screen that ends at 8 (screen 8 read garbage there, Dec 9, 2026). For the call the race has 8
        // screens and hudPlayerIds[4..7] hold this bank's racers; each Lakitu gets its real screen after.
        std::optional<mkw::ScopedGuestWrite<uint8_t>> asEight;
        std::array<std::optional<mkw::ScopedGuestWrite<int8_t>>, kBankSize> lentRacers;
        const uint32_t shift = (bank - 1) * kBankSize; // 0 for screens 4-7, 4 for screens 8-11
        if (shift != 0) {
            const mkw::RaceScenario race(scenario);
            asEight.emplace(race.ScreenCount(), static_cast<uint8_t>(kBankedScreens));
            for (uint32_t k = 0; k < kBankSize; ++k) {
                const uint32_t screen = bank * kBankSize + k;
                lentRacers[k].emplace(race.Settings().HudPlayerId(kNativeLocals + k),
                                      static_cast<int8_t>(screen < g_state.screens ? ScreenRacerAt(screen) : -1));
            }
        }

        LogLakituHeaps(ctx, manager, bank == 1 ? "screens 5-8's" : "screens 9-12's");
        const SavedRegs regs = SaveRegisters(ctx);
        ctx->gpr[3] = mkw::lakitu::Manager::kSize;
        MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
        holder = ctx->gpr[3];
        if (IsGuestPointer(holder)) {
            for (uint32_t off = 0; off < mkw::lakitu::Manager::kSize; off += 4) {
                Memory::Write32(holder + off, Memory::Read32(manager + off));
            }
            const mkw::lakitu::Manager copy(holder);
            for (uint32_t i = 0; i < mkw::lakitu::Manager::kMaxPlayers; ++i) {
                copy.PlayerPointer(i).Set(0);
            }
            copy.Count().Set(0);
            {
                const Mem2ModelScope inMem2(ctx, mem2);
                ctx->gpr[3] = holder;
                MKW_GUEST_NEXT(8071E480)(ctx); // CreatePlayers
            }
            for (uint32_t i = 0; shift != 0 && i < std::min(copy.Count().Get(), mkw::lakitu::Manager::kMaxPlayers); ++i) {
                const mkw::lakitu::Player lakitu(copy.PlayerPointer(i).Get());
                if (lakitu.Valid()) {
                    lakitu.Screen().Set(static_cast<uint8_t>(lakitu.Screen().Get() + shift));
                }
            }
        }
        RestoreRegisters(ctx, regs);
    }
    if (!IsGuestPointer(holder)) {
        RT_LOGF("eight-view", "Lakitu: could not allocate the spectator holder for screens %u-%u\n", bank * kBankSize + 1,
                bank * kBankSize + kBankSize);
        continue;
    }
    g_lakituHolders[bank - 1] = holder;
    const uint32_t freeAfter = HeapFreeBytes(ctx, manager);
    // What this bank took, for the next bank's check: from MEM2 when it was built there (MEM1 barely moves then).
    const uint32_t mem1Bytes = freeBefore > freeAfter ? freeBefore - freeAfter : 0u;
    uint32_t mem2Bytes = 0;
    if (mem2 != 0) {
        uint32_t mem2After = 0;
        SceneMem2Heap(ctx, &mem2After);
        mem2Bytes = mem2Free > mem2After ? mem2Free - mem2After : 0u;
        RT_LOGF("eight-view", "Lakitu: screens %u-%u's bank built in the MEM2 heap: MEM1 %u KB -> %u KB, MEM2 %u KB -> %u KB%c",
                bank * kBankSize + 1, std::min(g_state.screens, (bank + 1) * kBankSize), freeBefore / 1024, freeAfter / 1024,
                mem2Free / 1024, mem2After / 1024, 10);
    }
    bankBytes = std::max(bankBytes, mem1Bytes + mem2Bytes); // (never less than an earlier bank's)
    RT_LOGF("eight-view", "Lakitu: %u made for screens %u-%u (game made %u)\n", mkw::lakitu::Manager(holder).Count().Get(),
            bank * kBankSize + 1, std::min(g_state.screens, (bank + 1) * kBankSize), mkw::lakitu::Manager(manager).Count().Get());
    }
}

// Runs fn with the karts of the spectated racers on screens [first, last) flagged local (Lakitu
// checks its kart's flag). The holder's calls use screens 4-7. The game's manager's calls use the
// spectator screens below 4 (only screen 3, with 3 local players; none otherwise), whose Lakitu the
// game's manager holds.
template <typename Fn>
void WithSpectatorKartsLocal(uint32_t first, uint32_t last, Fn&& fn) {
    const uint32_t scenario = RaceScenario();
    std::array<std::optional<mkw::ScopedGuestWrite<uint32_t>>, kMaxScreens> saved;
    uint32_t n = 0;
    for (uint32_t screen = std::max(first, g_state.nativeScreens);
         g_state.active && g_state.assigned && scenario != 0 && screen < std::min(last, g_state.screens) &&
         n < saved.size();
         ++screen) {
        const uint32_t playerId = static_cast<uint8_t>(
            ScreenRacerAt(screen));
        const mkw::KartStatus kart =
            playerId < kPlayerCount && !IsTvScreen(screen) ? KartStatusOf(playerId) : mkw::KartStatus();
        if (kart.Valid()) {
            saved[n++].emplace(kart.Flags(), kart.Flags().Get() | mkw::KartStatus::kFlagLocal);
        }
    }
    fn(); // the flags are put back when `saved` goes out of scope, also if fn throws
}

// Runs a manager call, then the same call with the same arguments on each holder (its bank's karts local).
void AlsoOnHolder(CpuContext* ctx, void (*next)(CpuContext*)) {
    const uint32_t manager = ctx->gpr[3];
    const SavedRegs before = SaveRegisters(ctx);
    WithSpectatorKartsLocal(0, kNativeLocals, [&] { next(ctx); });
    if (!AnyLakituHolder() || manager != g_lakituManager) {
        return;
    }
    const SavedRegs after = SaveRegisters(ctx);
    for (uint32_t b = 0; b < kExtraBanks; ++b) {
        if (g_lakituHolders[b] == 0) {
            continue;
        }
        RestoreRegisters(ctx, before);
        ctx->gpr[3] = g_lakituHolders[b];
        WithSpectatorKartsLocal((b + 1) * kBankSize, (b + 2) * kBankSize, [&] { next(ctx); });
    }
    RestoreRegisters(ctx, after);
}
} // namespace

// Lakitu::Manager::Init: CreatePlayers, then each Lakitu's Init (vtable +0xC). The spectator
// Lakitus are made here, right after the game's own (Init's direct call to CreatePlayers is
// bound to the translated function, so a CreatePlayers hook would not see it).
extern "C" void LakituManager_Init_8071e638(CpuContext* ctx) {
    const uint32_t manager = ctx->gpr[3];
    g_mem2ModelAllocator = 0; // (made in a race scene's heap: the last race's is gone)
    g_mem2ModelAllocatorHeap = 0;
    // A spectator on screen 3 (3 local players) has a slot of its own in the game's manager (room for
    // four), so the game makes its Lakitu there: its kart counts as local for the call.
    // (A 12-screen battle, MKW_TWELVE_BATTLE=1, still crashes in the game's own Lakitu::Player::LoadGraphics with ~450 KB
    // of the race heap free, also with them built in MEM2 (Dec 10, 2026): not memory alone; battles with a 9-12 pick
    // stay at 8 screens, screens.part.h TwelveBattleCapped.)
    const uint32_t gameFreeBefore = g_state.active ? HeapFreeBytes(ctx, manager) : 0u;
    if (g_state.active) {
        LogLakituHeaps(ctx, manager, "the game's own");
    }
    // The game's own four in the scene's MEM2 heap too when a race of more than 8 screens leaves the race heap (MEM1)
    // short (B33 sweep, Dec 10, 2026: 516 KB left on course 0x0E, four Lakitus take ~590 KB, and the load crashed; 0x0A had
    // 679 KB, built them, then 91 KB was too little for the rest of the scene). Under 1.2 MB: MEM2.
    constexpr uint32_t kGameLakitusInMem1From = 1200u * 1024u;
    uint32_t gameMem2 = 0, gameMem2Free = 0;
    if (g_state.active && g_state.screens > kBankedScreens && gameFreeBefore < kGameLakitusInMem1From) {
        gameMem2 = SceneMem2Heap(ctx, &gameMem2Free);
        if (gameMem2 != 0 && (gameMem2Free < 4u * 1024u * 1024u || ModelHeapHolder(0) == 0)) {
            gameMem2 = 0; // (MEM2 short too, or no model heap holder: as the game does)
        }
    }
    {
        const Mem2ModelScope inMem2(ctx, gameMem2);
        WithSpectatorKartsLocal(0, kNativeLocals, [&] { MKW_GUEST_NEXT(8071E638)(ctx); });
    }
    uint32_t gameMem2Bytes = 0; // (what the game's own took from MEM2: the measure for the banks after)
    if (gameMem2 != 0) {
        uint32_t after = 0;
        SceneMem2Heap(ctx, &after);
        gameMem2Bytes = gameMem2Free > after ? gameMem2Free - after : 0u;
        RT_LOGF("eight-view", "Lakitu: the game's own built in the MEM2 heap: MEM1 %u KB -> %u KB, MEM2 %u KB -> %u KB%c",
                gameFreeBefore / 1024, HeapFreeBytes(ctx, manager) / 1024, gameMem2Free / 1024, after / 1024, 10);
    }
    const uint32_t gameFreeAfter = g_state.active ? HeapFreeBytes(ctx, manager) : 0u;
    g_lakituManager = 0;
    g_lakituHolders = {};
    g_spectatorLakituModels.clear();
    g_spectatorLakituShadows.clear();
    if (!g_state.active) {
        return;
    }
    CreateSpectatorLakitus(ctx, manager, (gameFreeBefore > gameFreeAfter ? gameFreeBefore - gameFreeAfter : 0u) + gameMem2Bytes);
    if (!AnyLakituHolder()) {
        return;
    }
    const SavedRegs regs = SaveRegisters(ctx);
    for (const uint32_t holderAddress : g_lakituHolders) {
    if (holderAddress == 0) {
        continue;
    }
    const mkw::lakitu::Manager holder(holderAddress);
    const uint32_t count = std::min(holder.Count().Get(), mkw::lakitu::Manager::kMaxPlayers);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t player = holder.PlayerPointer(i).Get();
        const uint32_t vtable = IsGuestPointer(player) ? Memory::Read32(player) : 0;
        if (!IsGuestPointer(vtable)) {
            continue;
        }
        ctx->gpr[3] = player;
        InvokeIndirectCpu(Memory::Read32(vtable + 0xC), ctx);
        const mkw::lakitu::Player lakitu(player);
        const uint32_t screen = lakitu.Screen().Get();
        for (uint32_t m = 0; screen >= kNativeLocals && screen < kMaxScreens && m < mkw::lakitu::Player::kModelSlots; ++m) {
            const uint32_t md = lakitu.ModelPointer(m).Get();
            if (IsGuestPointer(md)) {
                g_spectatorLakituModels.emplace_back(md, screen);
            }
        }
        const mkw::ModelDirector shadow = lakitu.Shadow();
        if (screen >= kNativeLocals && screen < kMaxScreens && shadow.Valid()) {
            g_spectatorLakituShadows.emplace_back(shadow.Address(), screen);
        }
    }
    }
    g_spectatorLakituVisible.fill(true);
    RestoreRegisters(ctx, regs);
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E638, LakituManager_Init_8071e638, "LakituManager_Init_8071e638");

extern "C" void LakituManager_Update_8071e6c0(CpuContext* ctx) {
    AlsoOnHolder(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8071E6C0)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E6C0, LakituManager_Update_8071e6c0, "LakituManager_Update_8071e6c0");

// ToggleVisible(manager, playerId, visible): the race cameras show or hide each camera target's
// Lakitu. For the spectator Lakitus the screen bit it toggles collides with other flags, so the
// wanted state is remembered here and applied in ModelDirector::UpdateVisibility.
extern "C" void LakituManager_ToggleVisible_8071e7ac(CpuContext* ctx) {
    const uint32_t playerId = ctx->gpr[4];
    const bool visible = (ctx->gpr[5] & 0xFF) != 0;
    const uint32_t scenario = RaceScenario();
    for (uint32_t screen = g_state.nativeScreens; AnyLakituHolder() && scenario != 0 && screen < g_state.screens; ++screen) {
        if (static_cast<uint8_t>(ScreenRacerAt(screen)) == playerId &&
            screen - kNativeLocals < g_spectatorLakituVisible.size()) {
            g_spectatorLakituVisible[screen - kNativeLocals] = visible;
        }
    }
    AlsoOnHolder(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8071E7AC)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E7AC, LakituManager_ToggleVisible_8071e7ac, "LakituManager_ToggleVisible_8071e7ac");

extern "C" void LakituManager_StartCountdownAnm_8071e8a4(CpuContext* ctx) {
    AlsoOnHolder(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8071E8A4)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E8A4, LakituManager_StartCountdownAnm_8071e8a4,
                           "LakituManager_StartCountdownAnm_8071e8a4");

// The TV's race event log (docs/8-player/23): what happened, to whom, when; defined with the TV director.
enum TvEventType : uint32_t { kTvPass = 1, kTvLeadChange, kTvBlueShell, kTvBlueShellHit, kTvFall, kTvComeback, kTvDuel, kTvItem };
void EightViewTvEvent(uint32_t type, int32_t a, int32_t b);
uint32_t EightViewDynamicMessage(uint32_t slot, uint32_t styleMessage, const char* text); // eight_view_menu.cpp

// Lakitu::Manager::DoEnableRespawnAction(manager, playerId): Kart::Movement::DoRespawn asks the
// manager to send the Lakitu of the respawning racer. The game's manager only holds the local racers'
// Lakitus, so for a spectated CPU it is the holder that has one.
extern "C" void LakituManager_DoEnableRespawnAction_8071e734(CpuContext* ctx) {
    const uint32_t playerId = ctx->gpr[4];
    EightViewTvEvent(kTvFall, static_cast<int32_t>(playerId), -1);
    AlsoOnHolder(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8071E734)(c); });
    static const bool s_log = EnvSwitches::Get("MKW_EIGHT_VIEW_LAKITULOG") != nullptr;
    if (!s_log || g_lakituHolders[0] == 0) {
        return;
    }
    // The respawn action flag is a byte at +5 of the object at Player +0x1FC. (Screens 5-8's holder only.)
    const mkw::lakitu::Manager holder(g_lakituHolders[0]);
    const uint32_t count = std::min(holder.Count().Get(), mkw::lakitu::Manager::kMaxPlayers);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t player = holder.PlayerPointer(i).Get();
        const uint32_t action = IsGuestPointer(player) ? Memory::Read32(player + 0x1FC) : 0;
        if (IsGuestPointer(action) && Memory::Read8(action + 5) != 0) {
            RT_LOGF("eight-view", "Lakitu: spectator Lakitu %u (screen %u) sent for racer %u%c", i,
                    mkw::lakitu::Player(player).Screen().Get(), playerId, 10);
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E734, LakituManager_DoEnableRespawnAction_8071e734,
                           "LakituManager_DoEnableRespawnAction_8071e734");

// Lakitu::Manager::SetSignal (unnamed, USA 0x8071A4DC; r4 = lamp step): the race start code lights
// the start lamps on every Lakitu's signal board through this, playing animation r4 of the board.
extern "C" void LakituManager_SetSignal_8071e90c(CpuContext* ctx) {
    AlsoOnHolder(ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8071E90C)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E90C, LakituManager_SetSignal_8071e90c, "LakituManager_SetSignal_8071e90c");

// Lakitu::Manager::__dt: destroy the holder's Lakitus (virtual dtor at vtable +8, delete = 1) first.
extern "C" void LakituManager_Destroy_8071e390(CpuContext* ctx) {
    const uint32_t manager = ctx->gpr[3];
    for (uint32_t& holderRef : g_lakituHolders) {
        if (holderRef == 0 || manager != g_lakituManager) {
            continue;
        }
        const uint32_t holder = holderRef;
        holderRef = 0;
        const SavedRegs regs = SaveRegisters(ctx);
        const mkw::lakitu::Manager players(holder);
        const uint32_t count = std::min(players.Count().Get(), mkw::lakitu::Manager::kMaxPlayers);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t player = players.PlayerPointer(i).Get();
            const uint32_t vtable = IsGuestPointer(player) ? Memory::Read32(player) : 0;
            if (!IsGuestPointer(vtable)) {
                continue;
            }
            ctx->gpr[3] = player;
            ctx->gpr[4] = 1;
            InvokeIndirectCpu(Memory::Read32(vtable + 8), ctx);
            players.PlayerPointer(i).Set(0);
        }
        ctx->gpr[3] = holder;
        MKW_GUEST_FUNC(80229E14)(ctx); // operator delete
        RestoreRegisters(ctx, regs);
        RT_LOGF("eight-view", "Lakitu: %u spectator Lakitus destroyed%c", count, 10);
    }
    if (manager == g_lakituManager) {
        g_lakituManager = 0;
        g_spectatorLakituModels.clear();
        g_spectatorLakituShadows.clear();
    }
    MKW_GUEST_NEXT(8071E390)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E390, LakituManager_Destroy_8071e390, "LakituManager_Destroy_8071e390");
