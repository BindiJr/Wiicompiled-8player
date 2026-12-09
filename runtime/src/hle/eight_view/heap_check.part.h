// Part of eight_view_mode.cpp: the guest heap check (MKW_GUEST_HEAP_CHECK, for test runs).
// Included once from eight_view_mode.cpp, after items.part.h and audio_3d.part.h (it reads their
// managers), so it is compiled in that file. Not a standalone header: don't include it anywhere else.
//
// Why: guest memory is one flat host allocation, so AddressSanitizer can't see a guest object written
// past its end. The 8-view code grows game objects the game sized for 4 screens (POW, Blooper and item
// warning managers, the race audio managers) and makes racers 5-8 "local" where the game sized buffers
// for 4; a miss writes past a heap block into the next block's header and fails much later, somewhere
// else (docs/8-player/44-technical-audit.md A1, A2). This check walks the heaps those objects live in
// and says at once when a block header is no longer what the heap's lists say.
//
// The heaps are the RVL SDK's expanded heaps (MEMiExpHeap, under EGG::ExpHeap):
//   MEMiHeapHead      +0x00 u32 signature "EXPH"   +0x18 heapStart  +0x1C heapEnd
//   MEMiExpHeapHead   (right after it) +0x3C free list head, +0x40 tail; +0x44 used list head, +0x48 tail
//   MEMiExpBlockHead  +0x00 u16 "UD" (used) or "FR" (free); +0x02 u16 attribute (bit 15 allocDir,
//                     bits 14-8 alignment padding before the header, bits 7-0 group); +0x04 u32 payload
//                     size; +0x08 prev; +0x0C next; the payload follows the 16-byte header.
// (Used header 0x55440002 seen in a camera-list overrun, detail_culling.part.h.) The blocks of both lists
// must tile [heapStart, heapEnd) exactly: each block's region is [header - padding, header + 16 + size).
// Any overrun that reaches the next block's header breaks its signature, its size (a gap or overlap)
// or a list link.
//
// MKW_GUEST_HEAP_CHECK=1 checks at race scene exit; =N (N > 1) also every N race logic steps.
// Lines: "heap-check: ok ..." once per race, "heap-check: ERROR ..." on a problem (Pre-Playtest-Check
// fails a case on any ERROR line). Off by default: a walk reads every block of the race heap.
namespace {
constexpr uint32_t kExpHeapSignature = 0x45585048u; // "EXPH"
constexpr uint16_t kUsedBlock = 0x5544u;            // "UD"
constexpr uint16_t kFreeBlock = 0x4652u;            // "FR"
constexpr uint32_t kHeapStart = 0x18, kHeapEnd = 0x1C;
constexpr uint32_t kFreeList = 0x3C, kUsedList = 0x44;
constexpr uint32_t kBlockHeader = 0x10;
constexpr uint32_t kMaxBlocks = 200000; // a list longer than this loops

uint32_t HeapCheckSteps() {
    // 0: off; 1: at race scene exit only; N: also every N race logic steps.
    static const uint32_t steps = [] {
        const char* v = EnvSwitches::Get("MKW_GUEST_HEAP_CHECK");
        return v != nullptr && *v != 0 ? static_cast<uint32_t>(std::strtoul(v, nullptr, 10)) : 0u;
    }();
    return steps;
}

// MEM::FindContainHeap (PAL 0x80198658, projects/mkwii/MAP.txt): the MEMiHeapHead whose range holds addr.
uint32_t FindContainHeap(CpuContext* ctx, uint32_t addr) {
    const SavedRegs regs = SaveRegisters(ctx);
    ctx->gpr[3] = addr;
    MKW_GUEST_FUNC(80198658)(ctx);
    const uint32_t heap = ctx->gpr[3];
    RestoreRegisters(ctx, regs);
    return IsGuestPointer(heap) ? heap : 0;
}

struct HeapRegion {
    uint32_t start = 0;
    uint32_t end = 0;
    uint32_t header = 0;
};

// Empty when the heap is consistent (or isn't an expanded heap, which isn't checked).
std::string CheckExpHeap(uint32_t heap, uint32_t& blocks) {
    char text[160];
    if (Memory::Read32(heap) != kExpHeapSignature) {
        return {};
    }
    const uint32_t start = Memory::Read32(heap + kHeapStart);
    const uint32_t end = Memory::Read32(heap + kHeapEnd);
    if (!IsGuestPointer(start) || end <= start) {
        std::snprintf(text, sizeof(text), "heap %08X: bounds %08X-%08X", heap, start, end);
        return text;
    }
    std::vector<HeapRegion> regions;
    for (const bool used : {false, true}) {
        const uint32_t list = heap + (used ? kUsedList : kFreeList);
        uint32_t prev = 0;
        uint32_t count = 0;
        for (uint32_t b = Memory::Read32(list); b != 0; b = Memory::Read32(b + 0x0C)) {
            if (++count > kMaxBlocks) {
                std::snprintf(text, sizeof(text), "heap %08X: %s list loops", heap, used ? "used" : "free");
                return text;
            }
            if (b < start || b + kBlockHeader > end) {
                std::snprintf(text, sizeof(text), "heap %08X: %s block %08X outside %08X-%08X (after %08X)", heap,
                              used ? "used" : "free", b, start, end, prev);
                return text;
            }
            const uint16_t signature = Memory::Read16(b);
            const uint16_t attribute = Memory::Read16(b + 2);
            const uint32_t size = Memory::Read32(b + 4);
            if (signature != (used ? kUsedBlock : kFreeBlock)) {
                std::snprintf(text, sizeof(text), "heap %08X: %s block %08X: signature %04X (header %08X %08X)", heap,
                              used ? "used" : "free", b, signature, Memory::Read32(b), size);
                // The block just below the broken header is the likely writer: its size and first words (a vtable
                // names the object).
                uint32_t below = 0;
                for (const bool u : {false, true}) {
                    uint32_t n = 0;
                    for (uint32_t c = Memory::Read32(heap + (u ? kUsedList : kFreeList)); c != 0 && c != b && n < kMaxBlocks;
                         c = Memory::Read32(c + 0x0C), ++n) {
                        if (c < b && c > below) {
                            below = c;
                        }
                    }
                }
                if (below != 0) {
                    const uint32_t p = below + kBlockHeader;
                    RT_LOGF("eight-view", "heap-check: block below %08X: %08X size %08X ends %08X; words %08X %08X %08X %08X "
                            "%08X %08X %08X %08X%c", b, below, Memory::Read32(below + 4), p + Memory::Read32(below + 4),
                            Memory::Read32(p), Memory::Read32(p + 4), Memory::Read32(p + 8), Memory::Read32(p + 12),
                            Memory::Read32(p + 16), Memory::Read32(p + 20), Memory::Read32(p + 24), Memory::Read32(p + 28), 10);
                    for (const uint32_t at : {p, p + 4, b, b + 4, b + 8, b + 12}) {
                        const uint32_t v = Memory::Read32(at);
                        const uint32_t vt = IsGuestPointer(v) ? Memory::Read32(v) : 0u;
                        RT_LOGF("eight-view", "heap-check: word at %08X = %08X -> %08X %08X %08X; vtable %08X %08X %08X %08X%c", at, v,
                                vt, IsGuestPointer(v) ? Memory::Read32(v + 4) : 0u, IsGuestPointer(v) ? Memory::Read32(v + 8) : 0u,
                                IsGuestPointer(vt) ? Memory::Read32(vt + 8) : 0u, IsGuestPointer(vt) ? Memory::Read32(vt + 12) : 0u,
                                IsGuestPointer(vt) ? Memory::Read32(vt + 16) : 0u, IsGuestPointer(vt) ? Memory::Read32(vt + 20) : 0u, 10);
                    }
                    for (uint32_t w = b + kBlockHeader; w < b + kBlockHeader + 32; w += 16) {
                        RT_LOGF("eight-view", "heap-check: broken block %08X +%02X: %08X %08X %08X %08X%c", b, w - b,
                                Memory::Read32(w), Memory::Read32(w + 4), Memory::Read32(w + 8), Memory::Read32(w + 12), 10);
                    }
                }
                return text;
            }
            if (Memory::Read32(b + 0x08) != prev) {
                std::snprintf(text, sizeof(text), "heap %08X: block %08X: prev %08X, list says %08X", heap, b,
                              Memory::Read32(b + 0x08), prev);
                return text;
            }
            const uint32_t padding = used ? (attribute >> 8) & 0x7Fu : 0u;
            if (size > end - b - kBlockHeader) {
                std::snprintf(text, sizeof(text), "heap %08X: block %08X: size %08X runs past the heap", heap, b, size);
                return text;
            }
            regions.push_back({b - padding, b + kBlockHeader + size, b});
            prev = b;
        }
        if (Memory::Read32(list + 4) != prev) {
            std::snprintf(text, sizeof(text), "heap %08X: %s list tail %08X, last block %08X", heap,
                          used ? "used" : "free", Memory::Read32(list + 4), prev);
            return text;
        }
    }
    std::sort(regions.begin(), regions.end(), [](const HeapRegion& a, const HeapRegion& b) { return a.start < b.start; });
    uint32_t cursor = start;
    for (const HeapRegion& r : regions) {
        if (r.start != cursor) {
            // A gap: some block's size or header moved (an overrun into a header usually shows here).
            std::snprintf(text, sizeof(text), "heap %08X: %s at %08X: block %08X starts at %08X", heap,
                          r.start > cursor ? "gap" : "overlap", cursor, r.header, r.start);
            return text;
        }
        cursor = r.end;
    }
    if (cursor != end) {
        std::snprintf(text, sizeof(text), "heap %08X: blocks end at %08X, heap at %08X", heap, cursor, end);
        return text;
    }
    blocks = static_cast<uint32_t>(regions.size());
    return {};
}

// The heaps holding the objects the 8-view code grows or extends for this race.
std::vector<uint32_t> HeapsToCheck(CpuContext* ctx) {
    std::vector<uint32_t> heaps;
    const uint32_t objects[] = {g_powMgr8, g_gessoMgr8, g_itemWarningMgr8,
                                g_shadowSoundMgrs[0] != 0 ? g_shadowSoundMgrs[0] + kSoundListeners : 0u,
                                g_shadowSoundMgrs[kExtraBanks - 1] != 0 ? g_shadowSoundMgrs[kExtraBanks - 1] + kSoundListeners : 0u};
    for (const uint32_t object : objects) {
        if (!IsGuestPointer(object)) {
            continue;
        }
        const uint32_t heap = FindContainHeap(ctx, object);
        if (heap != 0 && std::find(heaps.begin(), heaps.end(), heap) == heaps.end()) {
            heaps.push_back(heap);
        }
    }
    return heaps;
}

bool g_heapCheckFailed = false; // one ERROR line per race: what follows a broken header is noise
bool g_heapCheckLoggedOk = false;

void CheckGuestHeaps(CpuContext* ctx, const char* when) {
    if (HeapCheckSteps() == 0 || g_heapCheckFailed) {
        return;
    }
    uint32_t total = 0;
    const std::vector<uint32_t> heaps = HeapsToCheck(ctx);
    for (const uint32_t heap : heaps) {
        uint32_t blocks = 0;
        const std::string problem = CheckExpHeap(heap, blocks);
        if (!problem.empty()) {
            g_heapCheckFailed = true;
            RT_LOGF("eight-view", "heap-check: ERROR (%s): %s%c", when, problem.c_str(), 10);
            return;
        }
        total += blocks;
    }
    if (!g_heapCheckLoggedOk && !heaps.empty()) {
        g_heapCheckLoggedOk = true;
        // Headroom (doc 66 step 0): the free blocks of each checked heap, total and largest.
        std::string free;
        for (const uint32_t heap : heaps) {
            uint32_t sum = 0, largest = 0, n = 0;
            for (uint32_t b = Memory::Read32(heap + kFreeList); b != 0 && n < kMaxBlocks; b = Memory::Read32(b + 0x0C), ++n) {
                const uint32_t size = Memory::Read32(b + 4);
                sum += size;
                largest = std::max(largest, size);
            }
            char part[96];
            std::snprintf(part, sizeof(part), " %08X: %u KB free (largest %u KB) of %u KB;", heap, sum / 1024, largest / 1024,
                          (Memory::Read32(heap + kHeapEnd) - Memory::Read32(heap + kHeapStart)) / 1024);
            free += part;
        }
        RT_LOGF("eight-view", "heap-check: ok (%s): %zu heap(s), %u blocks;%s%c", when, heaps.size(), total, free.c_str(), 10);
    }
}
} // namespace

// Race scene exit, before ResetPerRaceState drops the managers (screens.part.h).
void EightViewHeapCheckAtExit(CpuContext* ctx) {
    CheckGuestHeaps(ctx, "race scene exit");
    g_heapCheckFailed = false;
    g_heapCheckLoggedOk = false;
}

// Each race logic step (tv_tower.part.h EightViewRaceTick).
void EightViewHeapCheckTick(CpuContext* ctx) {
    // Test switch MKW_TEST_HEAP_OVERRUN=1 (with MKW_GUEST_HEAP_CHECK): once, 600 race steps in, writes 8
    // bytes past the POW manager's block, the overrun audit A1 is about, so a run shows the check catches it.
    // Corrupts the race heap for real: test runs only.
    static const bool s_overrun = [] {
        const char* v = EnvSwitches::Get("MKW_TEST_HEAP_OVERRUN");
        return v != nullptr && std::strcmp(v, "1") == 0;
    }();
    static uint32_t s_overrunSteps = 0;
    if (s_overrun && g_powMgr8 != 0 && s_overrunSteps != UINT32_MAX && ++s_overrunSteps == 600) {
        s_overrunSteps = UINT32_MAX;
        const uint32_t end = g_powMgr8 + Memory::Read32(g_powMgr8 - kBlockHeader + 4);
        RT_LOGF("eight-view", "heap-check: test: writing 8 bytes past the POW manager (%08X, at %08X)%c", g_powMgr8,
                end, 10);
        Memory::Write32(end, 0x5A5A5A5Au);
        Memory::Write32(end + 4, 0x5A5A5A5Au);
    }
    static uint32_t s_steps = 0;
    const uint32_t every = HeapCheckSteps();
    if (every > 1 && g_state.active && ++s_steps >= every) {
        s_steps = 0;
        CheckGuestHeaps(ctx, "race");
    }
}
