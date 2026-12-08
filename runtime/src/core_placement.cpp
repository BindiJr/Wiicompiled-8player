// Keeps the busiest threads of the game on physical cores that nothing else is using.
//
// Why: two threads on the two hyper-threads of one core each run much slower. On a busy PC
// Windows sometimes leaves a game thread next to somebody else's busy thread, and an 8-screen
// race then drops below 60 fps (docs/8-player/33, "Busy PC"). With the background load kept on
// other cores the same race held 60 fps in every run.
//
// How: a watcher wakes once a second. It finds the threads of this process that used a
// large share of a core in that second (at most kMaxHot), and gives each one a physical core of
// its own (both hyper-threads of it). If other work shows up on such a core, the thread is moved
// to a core that was idle. A thread that stops being busy gets the whole process mask back.
//
// Only the runtime's own busy threads are placed: the game thread (the one that starts this) and the
// threads named in kPlacedThreads. Others of the process (GPU driver, audio, SDL and HID threads) keep
// the whole process mask whatever they use (docs/8-player/44-technical-audit.md B4).
//
// The placed threads are also kept under one last-level cache where the processor has more than one
// (see g_together below).
//
// It changes where threads run, never what they compute. On by default; MKW_CORE_PLACEMENT=0
// turns it off, MKW_CORE_PLACEMENT=log also logs every move and, every ten seconds, where the busy
// threads are and the state of the PC that could slow a start (see LogState).
#if defined(_WIN32)

#include <windows.h>
#include "env_switches.h"
#include <tlhelp32.h>
#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <thread>
#include <unordered_map>
#include <vector>

#include "runtime_log.h"

namespace {

constexpr int kMaxHot = 4; // game thread, GX worker, aurora's FIFO processor and render worker
// Thread names (SetThreadDescription) of the runtime's threads that may be placed, besides the game
// thread: gx_worker.cpp, and aurora's thread.cpp names (gx/fifo.cpp, gfx/render_worker.cpp, aurora.cpp).
constexpr const wchar_t* kPlacedThreads[] = {L"GX worker", L"Aurora FIFO processor", L"Aurora render worker",
                                             L"Main thread"};
constexpr double kHotShare = 0.25;      // of one logical CPU, to be given a core
constexpr double kColdShare = 0.10;     // below this for kColdTicks: mask given back
constexpr int kColdTicks = 3;
constexpr double kForeignMove = 0.30;   // other work on the thread's core that triggers a move
constexpr double kIdleCore = 0.12;      // a core counts as free below this
constexpr DWORD kTickMs = 1000;
constexpr int kRescanTicks = 5;         // thread list refresh

struct Core {
    DWORD_PTR mask = 0;
    double busy = 0.0; // sum over its logical CPUs, last tick
    DWORD owner = 0;   // thread id placed here, 0 = none
    int rank = 0;      // Windows' scheduling class: higher = a faster (preferred) core
    int cache = 0;     // which last-level cache the core shares
    ULONG cpuSetIds[8] = {}; // Windows CPU set ids of its logical CPUs (group mode)
    int cpuSetCount = 0;
};

struct ThreadInfo {
    HANDLE handle = nullptr;
    ULONG64 cycles = 0;
    double share = 0.0;
    int core = -1; // index into cores, -1 = not placed
    int domain = -1; // group mode: the cache group it is limited to, -1 = none
    int coldTicks = 0;
    bool seen = false;
    bool ours = false; // the game thread or one named in kPlacedThreads: may be placed
};

bool g_log = false;
// The placed threads hand work to each other all frame long (game thread -> GX worker -> FIFO
// processor -> render worker). On a processor with two last-level caches (Ryzen 9 5900X: six cores
// under each) a start that left the GX worker under the other cache than the game thread ran the
// whole race about 3 ms per frame slower at 8 screens (docs/8-player/33, "Slow starts"); the
// emptiest-core rule did that in about one start in five. So the placed threads are kept under one
// cache: new ones go there when a core is free, strays are brought over as soon as one is, and when
// that cache has no room the whole set moves to one that has. MKW_CORE_PLACEMENT=any (or anylog)
// is the old rule, any free core. "flat" and "flatlog" used to name that old rule when it was the
// default; launch scripts still pass them, so they now mean the default (this rule) and nobody is
// left on the rule with the slow starts by an old setting.
bool g_together = true;
int g_home = -1;      // the cache the placed threads are kept under, -1 = none placed yet
int g_homeStuck = 0;  // ticks in a row a stray found no free core under g_home
constexpr int kHomeStuckTicks = 3;
// The emptiest free core is the default. MKW_CORE_PLACEMENT=ranked (or rankedlog) prefers cores by
// Windows' rank and cache instead; as written that rule can leave the four threads split over a
// processor's two cache groups, which measured about 3 ms per frame slower at 8 screens on a
// Ryzen 9 5900X (20 of 24 quiet runs, Dec 6, 2026; docs/8-player/33), so it is opt-in.
bool g_ranked = false;
// MKW_CORE_PLACEMENT=group (or grouplog): the busy threads are kept under ONE last-level cache, chosen
// together after start-up, with Windows CPU sets instead of one fixed core each, so the scheduler
// still spreads them inside that cache. Opt-in until measured. On a processor with a single
// last-level cache there is nothing to choose and the default rule runs.
bool g_group = false;
int g_groupCache = -1;  // the cache the group is on, -1 = not decided yet
int g_groupBadTicks = 0;
constexpr int kGroupSettleTicks = 6; // seconds after start before the first decision
constexpr int kGroupBadTicks = 3;    // seconds of too little room before the group moves
using SetThreadCpuSetsFn = BOOL(WINAPI*)(HANDLE, const ULONG*, ULONG);
SetThreadCpuSetsFn g_setThreadCpuSets = nullptr;
DWORD_PTR g_processMask = 0;
DWORD g_gameThread = 0;              // the thread that started placement (main: the game's fibers run on it)
std::atomic<bool> g_stop{false};     // set at exit: the watcher stops at its next wake
bool g_releaseFailLogged = false;
// Never destroyed: the watcher thread is detached and still runs while static destructors run at
// std::exit (OSResetSystem, the game's exit), so its state must outlive them.
std::vector<Core>& g_cores = *new std::vector<Core>;
std::unordered_map<DWORD, ThreadInfo>& g_threads = *new std::unordered_map<DWORD, ThreadInfo>;

bool BuildCores() {
    DWORD_PTR systemMask = 0;
    if (!::GetProcessAffinityMask(::GetCurrentProcess(), &g_processMask, &systemMask)) return false;
    if (::GetActiveProcessorGroupCount() != 1) return false;
    DWORD len = 0;
    ::GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len);
    if (len == 0) return false;
    std::vector<uint8_t> buf(len);
    auto* info = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data());
    if (!::GetLogicalProcessorInformationEx(RelationProcessorCore, info, &len)) return false;
    BYTE bestClass = 0;
    for (DWORD off = 0; off < len;) {
        auto* e = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data() + off);
        if (e->Relationship == RelationProcessorCore) bestClass = (std::max)(bestClass, e->Processor.EfficiencyClass);
        off += e->Size;
    }
    for (DWORD off = 0; off < len;) {
        auto* e = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data() + off);
        off += e->Size;
        if (e->Relationship != RelationProcessorCore || e->Processor.EfficiencyClass != bestClass) continue;
        const DWORD_PTR mask = e->Processor.GroupMask[0].Mask;
        // Only whole hyper-threaded cores this process may use: on cores without hyper-threading
        // there is no neighbour to avoid.
        if ((mask & (mask - 1)) == 0 || (mask & g_processMask) != mask) continue;
        g_cores.push_back(Core{mask});
    }
    // Speed and cache of each core. Cores of one processor are not equal: Windows ranks them
    // (the "preferred cores" that reach the highest clock), and on processors with more than one
    // last-level cache, threads that pass work to each other are faster under the same one.
    // Looked up by name: the toolchain's headers only declare it for a newer target Windows version
    // than this build sets. Without it every core keeps rank 0 and cache 0 (the old rule).
    using CpuSetFn = BOOL(WINAPI*)(PSYSTEM_CPU_SET_INFORMATION, ULONG, PULONG, HANDLE, ULONG);
    const auto cpuSets = reinterpret_cast<CpuSetFn>(reinterpret_cast<void*>(
        ::GetProcAddress(::GetModuleHandleW(L"kernel32.dll"), "GetSystemCpuSetInformation")));
    ULONG setLen = 0;
    if (cpuSets != nullptr) cpuSets(nullptr, 0, &setLen, ::GetCurrentProcess(), 0);
    std::vector<uint8_t> setBuf(setLen);
    if (setLen != 0 && cpuSets(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(setBuf.data()), setLen, &setLen,
                               ::GetCurrentProcess(), 0)) {
        for (ULONG off = 0; off < setLen;) {
            auto* e = reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(setBuf.data() + off);
            off += e->Size;
            if (e->Type != CpuSetInformation || e->CpuSet.Group != 0 || e->CpuSet.LogicalProcessorIndex >= 64) continue;
            const DWORD_PTR bit = DWORD_PTR{1} << e->CpuSet.LogicalProcessorIndex;
            for (Core& c : g_cores) {
                if ((c.mask & bit) == 0) continue;
                c.rank = (std::max)(c.rank, static_cast<int>(e->CpuSet.SchedulingClass));
                c.cache = e->CpuSet.LastLevelCacheIndex;
                if (c.cpuSetCount < 8) c.cpuSetIds[c.cpuSetCount++] = e->CpuSet.Id;
            }
        }
    }
    return g_cores.size() >= static_cast<size_t>(kMaxHot) + 1;
}

bool IsOurs(DWORD id, HANDLE h) {
    if (id == g_gameThread) {
        return true;
    }
    PWSTR wide = nullptr;
    if (FAILED(::GetThreadDescription(h, &wide)) || wide == nullptr) {
        return false;
    }
    bool ours = false;
    for (const wchar_t* name : kPlacedThreads) {
        ours = ours || std::wcscmp(wide, name) == 0;
    }
    ::LocalFree(wide);
    return ours;
}

void RescanThreads() {
    const DWORD pid = ::GetCurrentProcessId();
    const DWORD self = ::GetCurrentThreadId();
    HANDLE snap = ::CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    for (auto& [id, t] : g_threads) t.seen = false;
    THREADENTRY32 te{};
    te.dwSize = sizeof(te);
    if (::Thread32First(snap, &te)) {
        do {
            if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
            auto it = g_threads.find(te.th32ThreadID);
            if (it != g_threads.end()) {
                it->second.seen = true;
                if (!it->second.ours) {
                    it->second.ours = IsOurs(te.th32ThreadID, it->second.handle); // a name may come later
                }
                continue;
            }
            HANDLE h = ::OpenThread(THREAD_QUERY_INFORMATION | THREAD_SET_INFORMATION | THREAD_QUERY_LIMITED_INFORMATION, FALSE, te.th32ThreadID);
            if (h == nullptr) continue;
            ThreadInfo t{};
            t.handle = h;
            t.seen = true;
            t.ours = IsOurs(te.th32ThreadID, h);
            ::QueryThreadCycleTime(h, &t.cycles);
            g_threads.emplace(te.th32ThreadID, t);
        } while (::Thread32Next(snap, &te));
    }
    ::CloseHandle(snap);
    for (auto it = g_threads.begin(); it != g_threads.end();) {
        if (it->second.seen) {
            ++it;
            continue;
        }
        if (it->second.core >= 0) g_cores[it->second.core].owner = 0;
        ::CloseHandle(it->second.handle);
        it = g_threads.erase(it);
    }
}

// ---- group mode ----

int DistinctCaches() {
    std::vector<int> seen;
    for (const Core& c : g_cores) {
        if (std::find(seen.begin(), seen.end(), c.cache) == seen.end()) seen.push_back(c.cache);
    }
    return static_cast<int>(seen.size());
}

// How many physical cores of a cache other work leaves free. `ownCores` is what the group itself
// uses there (0 for a cache it is not on).
double FreeCoresIn(int cache, double ownCores) {
    double cores = 0.0, occupied = 0.0;
    for (const Core& c : g_cores) {
        if (c.cache != cache) continue;
        cores += 1.0;
        occupied += (std::min)(1.0, c.busy);
    }
    return cores - (std::max)(0.0, occupied - ownCores);
}

int RankSumOf(int cache) {
    int sum = 0;
    for (const Core& c : g_cores) {
        if (c.cache == cache) sum += c.rank;
    }
    return sum;
}

bool LimitThreadToCache(ThreadInfo& t, int cache) {
    ULONG ids[64];
    ULONG count = 0;
    for (const Core& c : g_cores) {
        if (c.cache != cache) continue;
        for (int i = 0; i < c.cpuSetCount && count < 64; ++i) ids[count++] = c.cpuSetIds[i];
    }
    if (count == 0 || g_setThreadCpuSets == nullptr || !g_setThreadCpuSets(t.handle, ids, count)) return false;
    t.domain = cache;
    return true;
}

void UnlimitThread(DWORD id, ThreadInfo& t) {
    if (t.domain < 0) return;
    g_setThreadCpuSets(t.handle, nullptr, 0);
    t.domain = -1;
    if (g_log) RT_LOGF(RT_TAG_RUNTIME, "core placement: thread %lu released\n", id);
}

// One tick of group mode. `hot` is sorted, at most kMaxHot long.
void GroupTick(int tick, const std::vector<std::pair<double, DWORD>>& hot) {
    for (auto& [id, t] : g_threads) {
        if (t.domain < 0) continue;
        const DWORD tid = id;
        const bool inTop = std::any_of(hot.begin(), hot.end(), [tid](const auto& h) { return h.second == tid; });
        t.coldTicks = (t.share < kColdShare) ? t.coldTicks + 1 : 0;
        if (t.coldTicks >= kColdTicks || (!inTop && hot.size() == static_cast<size_t>(kMaxHot))) UnlimitThread(id, t);
    }
    if (tick < kGroupSettleTicks || hot.empty()) return;
    std::vector<int> caches;
    for (const Core& c : g_cores) {
        if (std::find(caches.begin(), caches.end(), c.cache) == caches.end()) caches.push_back(c.cache);
    }
    double own = 0.0; // cores' worth of work the group does on its cache
    for (const auto& [share, id] : hot) {
        if (g_threads[id].domain == g_groupCache && g_groupCache >= 0) own += (std::min)(1.0, share);
    }
    int want = g_groupCache;
    if (g_groupCache < 0) {
        // First decision: the cache with the faster cores. Where our own threads happen to run right
        // now cannot be told apart from other work, so room is judged from the next tick on.
        for (int cache : caches) {
            if (want < 0 || RankSumOf(cache) > RankSumOf(want)) want = cache;
        }
    } else {
        const double room = FreeCoresIn(g_groupCache, own);
        g_groupBadTicks = room < static_cast<double>(hot.size()) + 0.5 ? g_groupBadTicks + 1 : 0;
        if (g_groupBadTicks >= kGroupBadTicks) {
            for (int cache : caches) {
                if (cache != g_groupCache && FreeCoresIn(cache, 0.0) >= room + 1.0 &&
                    (want == g_groupCache || FreeCoresIn(cache, 0.0) > FreeCoresIn(want, 0.0))) {
                    want = cache;
                }
            }
            g_groupBadTicks = 0;
        }
    }
    if (want != g_groupCache) {
        RT_LOGF(RT_TAG_RUNTIME, "core placement: group %s cache %d (rank sum %d, %.1f cores free there)\n",
                g_groupCache < 0 ? "starts on" : "moves to", want, RankSumOf(want), FreeCoresIn(want, 0.0));
        g_groupCache = want;
    }
    for (const auto& [share, id] : hot) {
        ThreadInfo& t = g_threads[id];
        if (t.domain == g_groupCache) continue;
        if (LimitThreadToCache(t, g_groupCache)) {
            t.coldTicks = 0;
            if (g_log) {
                RT_LOGF(RT_TAG_RUNTIME, "core placement: thread %lu (%.0f%%) to cache %d\n", id, share * 100.0,
                        g_groupCache);
            }
        }
    }
}

void Release(DWORD id, ThreadInfo& t) {
    if (t.core < 0) return;
    if (::SetThreadAffinityMask(t.handle, g_processMask) == 0) {
        // Not given back (the process mask may have changed under us): the thread still sits on the
        // core, so the core stays taken rather than be handed to another thread as well.
        if (!g_releaseFailLogged) {
            g_releaseFailLogged = true;
            RT_LOGF(RT_TAG_RUNTIME, "core placement: could not release thread %lu (error %lu)\n", id, ::GetLastError());
        }
        return;
    }
    g_cores[t.core].owner = 0;
    if (g_log) RT_LOGF(RT_TAG_RUNTIME, "core placement: thread %lu released\n", id);
    t.core = -1;
}

// A core nobody of ours sits on and that counts as free, or -1 when there is none. Among those:
// one under the same cache as the threads already placed, then the fastest, then the emptiest.
int FindFreeCore(int only = -1) {
    int cache = -1;
    if (only >= 0) {
        // Only under this cache: the emptiest.
        int best = -1;
        for (int i = 0; i < static_cast<int>(g_cores.size()); ++i) {
            const Core& c = g_cores[i];
            if (c.cache != only || c.owner != 0 || c.busy >= kIdleCore || (c.mask & g_processMask) != c.mask) continue;
            if (best < 0 || c.busy < g_cores[best].busy) best = i;
        }
        return best;
    }
    if (g_together && g_home >= 0) {
        const int home = FindFreeCore(g_home);
        if (home >= 0) return home;
    }
    if (g_ranked) {
        for (const Core& c : g_cores) {
            if (c.owner != 0) {
                cache = c.cache;
                break;
            }
        }
    }
    int best = -1;
    for (int i = 0; i < static_cast<int>(g_cores.size()); ++i) {
        const Core& c = g_cores[i];
        if (c.owner != 0 || c.busy >= kIdleCore || (c.mask & g_processMask) != c.mask) continue;
        if (best < 0) {
            best = i;
            continue;
        }
        const Core& b = g_cores[best];
        if (g_ranked) {
            const bool cSame = cache >= 0 && c.cache == cache;
            const bool bSame = cache >= 0 && b.cache == cache;
            if (cSame != bSame) {
                if (cSame) best = i;
                continue;
            }
            if (c.rank != b.rank) {
                if (c.rank > b.rank) best = i;
                continue;
            }
        }
        if (c.busy < b.busy) best = i;
    }
    return best;
}

bool MoveTo(DWORD id, ThreadInfo& t, int to, double share, const char* why) {
    if (::SetThreadAffinityMask(t.handle, g_cores[to].mask) == 0) return false;
    if (g_log) {
        RT_LOGF(RT_TAG_RUNTIME, "core placement: thread %lu (%.0f%%) to core mask 0x%llx cache %d%s\n", id, share * 100.0,
                static_cast<unsigned long long>(g_cores[to].mask), g_cores[to].cache, why);
    }
    if (t.core >= 0) g_cores[t.core].owner = 0;
    t.core = to;
    t.coldTicks = 0;
    g_cores[to].owner = id;
    g_cores[to].busy = 1.0; // taken for the rest of this tick
    return true;
}

// Keeps the placed threads under one cache (g_together). Returns true when it moved one.
bool KeepTogether() {
    std::vector<DWORD> placed;
    bool homeUsed = false;
    for (auto& [id, t] : g_threads) {
        if (t.core < 0) continue;
        placed.push_back(id);
        homeUsed = homeUsed || g_cores[t.core].cache == g_home;
    }
    if (placed.empty()) {
        g_home = -1;
        g_homeStuck = 0;
        return false;
    }
    if (g_home < 0 || !homeUsed) {
        // Where the game thread is; without it, where the busiest placed thread is.
        DWORD lead = placed[0];
        for (DWORD id : placed) {
            if (id == g_gameThread || (lead != g_gameThread && g_threads[id].share > g_threads[lead].share)) lead = id;
        }
        g_home = g_cores[g_threads[lead].core].cache;
        g_homeStuck = 0;
    }
    bool moved = false, stray = false;
    for (DWORD id : placed) {
        ThreadInfo& t = g_threads[id];
        if (g_cores[t.core].cache == g_home) continue;
        const int to = FindFreeCore(g_home);
        if (to >= 0 && MoveTo(id, t, to, t.share, " (to the others' cache)")) {
            moved = true;
        } else {
            stray = true;
        }
    }
    if (!stray || moved) {
        g_homeStuck = 0;
        return moved;
    }
    if (++g_homeStuck < kHomeStuckTicks) return false;
    g_homeStuck = 0;
    // No room under the home cache for seconds: is there a cache that takes all of them? A core counts
    // when one of ours already sits on it or it is free.
    int best = -1, bestRoom = 0;
    for (const Core& probe : g_cores) {
        if (probe.cache == g_home) continue;
        int room = 0;
        for (const Core& c : g_cores) {
            if (c.cache != probe.cache || (c.mask & g_processMask) != c.mask) continue;
            if (c.owner != 0 || c.busy < kIdleCore) ++room;
        }
        if (room >= static_cast<int>(placed.size()) && room > bestRoom) {
            best = probe.cache;
            bestRoom = room;
        }
    }
    if (best >= 0) {
        RT_LOGF(RT_TAG_RUNTIME, "core placement: no room under cache %d, the placed threads go to cache %d\n", g_home, best);
        g_home = best; // the threads follow from the next tick on
    }
    return false;
}

// MKW_CORE_PLACEMENT=log, every ten seconds: what could make one start slower than another.
struct PowerInfo { // PROCESSOR_POWER_INFORMATION (powerbase.h), one per logical CPU
    ULONG number, maxMhz, currentMhz, mhzLimit, maxIdleState, currentIdleState;
};

void LogState(DWORD cpuCount, const std::vector<double>& cpuBusy) {
    // Where the runtime's busy threads are: name, cache, core mask, Windows priority, share of a CPU.
    char line[900];
    int n = 0;
    int firstCache = -1;
    bool split = false;
    for (const wchar_t* wanted : kPlacedThreads) {
        for (auto& [id, t] : g_threads) {
            if (!t.ours || t.share < 0.03) continue;
            PWSTR wide = nullptr;
            const bool named = SUCCEEDED(::GetThreadDescription(t.handle, &wide)) && wide != nullptr;
            const bool match = named ? std::wcscmp(wide, wanted) == 0
                                     : (id == g_gameThread && std::wcscmp(wanted, L"Main thread") == 0);
            if (named) ::LocalFree(wide);
            if (!match) continue;
            char where[64] = "not placed";
            if (t.core >= 0) {
                std::snprintf(where, sizeof(where), "cache %d mask 0x%llx", g_cores[t.core].cache,
                              static_cast<unsigned long long>(g_cores[t.core].mask));
                if (firstCache < 0) firstCache = g_cores[t.core].cache;
                split = split || g_cores[t.core].cache != firstCache;
            } else if (t.domain >= 0) {
                std::snprintf(where, sizeof(where), "limited to cache %d", t.domain);
            }
            n += std::snprintf(line + n, sizeof(line) - static_cast<size_t>(n), "%s'%ls' %s prio %d %.0f%%", n ? " | " : "",
                               wanted, where, ::GetThreadPriority(t.handle), t.share * 100.0);
            if (n > 700) break;
        }
    }
    if (n > 0) RT_LOGF(RT_TAG_RUNTIME, "core placement: where: %s | %s\n", line, split ? "SPLIT over caches" : "one cache");
    // Every logical CPU that did work in the last second (ours and everybody's), by cache.
    n = 0;
    std::vector<int> caches;
    for (const Core& c : g_cores) {
        if (std::find(caches.begin(), caches.end(), c.cache) == caches.end()) caches.push_back(c.cache);
    }
    for (int cache : caches) {
        n += std::snprintf(line + n, sizeof(line) - static_cast<size_t>(n), "%scache %d:", n ? " | " : "", cache);
        for (const Core& c : g_cores) {
            if (c.cache != cache) continue;
            for (DWORD cpu = 0; cpu < cpuCount && n < 800; ++cpu) {
                if (((c.mask >> cpu) & 1u) && cpuBusy[cpu] >= 0.03) {
                    n += std::snprintf(line + n, sizeof(line) - static_cast<size_t>(n), " cpu%lu %.0f%%", cpu, cpuBusy[cpu] * 100.0);
                }
            }
        }
    }
    RT_LOGF(RT_TAG_RUNTIME, "core placement: busy cpus: %s\n", line);
    // Parked CPUs, clock of each CPU, timer resolution, priority class.
    n = 0;
    using CpuSetFn = BOOL(WINAPI*)(PSYSTEM_CPU_SET_INFORMATION, ULONG, PULONG, HANDLE, ULONG);
    static const auto cpuSets = reinterpret_cast<CpuSetFn>(reinterpret_cast<void*>(
        ::GetProcAddress(::GetModuleHandleW(L"kernel32.dll"), "GetSystemCpuSetInformation")));
    ULONG setLen = 0;
    if (cpuSets != nullptr) cpuSets(nullptr, 0, &setLen, ::GetCurrentProcess(), 0);
    std::vector<uint8_t> setBuf(setLen);
    int parked = 0;
    if (setLen != 0 && cpuSets(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(setBuf.data()), setLen, &setLen,
                               ::GetCurrentProcess(), 0)) {
        for (ULONG off = 0; off < setLen;) {
            auto* e = reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(setBuf.data() + off);
            off += e->Size;
            if (e->Type != CpuSetInformation || (e->CpuSet.AllFlags & 1u) == 0) continue; // bit 0: parked
            ++parked;
            if (n < 300) n += std::snprintf(line + n, sizeof(line) - static_cast<size_t>(n), " %u", e->CpuSet.LogicalProcessorIndex);
        }
    }
    if (parked == 0) std::snprintf(line, sizeof(line), " none");
    char mhz[400] = "";
    using PowerFn = LONG(WINAPI*)(int, PVOID, ULONG, PVOID, ULONG);
    static const HMODULE powrprof = ::LoadLibraryW(L"powrprof.dll");
    static const auto power = powrprof == nullptr ? nullptr : reinterpret_cast<PowerFn>(reinterpret_cast<void*>(
        ::GetProcAddress(powrprof, "CallNtPowerInformation")));
    std::vector<PowerInfo> info(cpuCount);
    if (power != nullptr && power(11 /* ProcessorInformation */, nullptr, 0, info.data(),
                                  static_cast<ULONG>(info.size() * sizeof(PowerInfo))) == 0) {
        int m = 0;
        for (DWORD cpu = 0; cpu < cpuCount && m < 380; cpu += 2) { // one of each core's two
            m += std::snprintf(mhz + m, sizeof(mhz) - static_cast<size_t>(m), " %lu", info[cpu].currentMhz);
        }
        std::snprintf(mhz + m, sizeof(mhz) - static_cast<size_t>(m), " (limit %lu of %lu)", info[0].mhzLimit, info[0].maxMhz);
    }
    using TimerFn = LONG(WINAPI*)(PULONG, PULONG, PULONG);
    static const auto timer = reinterpret_cast<TimerFn>(reinterpret_cast<void*>(
        ::GetProcAddress(::GetModuleHandleW(L"ntdll.dll"), "NtQueryTimerResolution")));
    ULONG coarsest = 0, finest = 0, current = 0;
    if (timer != nullptr) timer(&coarsest, &finest, &current);
    RT_LOGF(RT_TAG_RUNTIME, "core placement: state: parked cpus%s | MHz per core%s | timer %.2f ms | priority class 0x%lx\n",
            line, mhz, current / 10000.0, ::GetPriorityClass(::GetCurrentProcess()));
}

void Watch() {
    ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    const DWORD cpuCount = ::GetActiveProcessorCount(0);
    std::vector<ULONG64> idleNow(cpuCount), idlePrev(cpuCount);
    ULONG bytes = cpuCount * sizeof(ULONG64);
    ::QueryIdleProcessorCycleTime(&bytes, idlePrev.data());
    ULONG64 tscPrev = __rdtsc();
    RescanThreads();
    bool settle = false; // the tick after a move measures a mix of old and new places
    std::vector<double> cpuBusy(cpuCount);
    for (int tick = 1;; ++tick) {
        ::Sleep(kTickMs);
        if (g_stop.load(std::memory_order_acquire)) return;
        // The process mask can change while we run (Task Manager, a launcher): threads placed on a core
        // outside the new mask get the new mask, and such cores are not used until they are back.
        DWORD_PTR processMask = 0, systemMask = 0;
        if (::GetProcessAffinityMask(::GetCurrentProcess(), &processMask, &systemMask) && processMask != g_processMask) {
            RT_LOGF(RT_TAG_RUNTIME, "core placement: process mask 0x%llx -> 0x%llx\n",
                    static_cast<unsigned long long>(g_processMask), static_cast<unsigned long long>(processMask));
            g_processMask = processMask;
            for (auto& [id, t] : g_threads) {
                if (t.core >= 0 && (g_cores[t.core].mask & g_processMask) != g_cores[t.core].mask) Release(id, t);
            }
        }
        if (tick % kRescanTicks == 0) RescanThreads();
        bytes = cpuCount * sizeof(ULONG64);
        if (!::QueryIdleProcessorCycleTime(&bytes, idleNow.data())) continue;
        const ULONG64 tscNow = __rdtsc();
        const double span = static_cast<double>(tscNow - tscPrev);
        tscPrev = tscNow;
        if (span <= 0.0) continue;
        for (DWORD cpu = 0; cpu < cpuCount; ++cpu) {
            cpuBusy[cpu] = std::clamp(1.0 - static_cast<double>(idleNow[cpu] - idlePrev[cpu]) / span, 0.0, 1.0);
        }
        for (auto& core : g_cores) {
            core.busy = 0.0;
            for (DWORD cpu = 0; cpu < cpuCount && cpu < 64; ++cpu) {
                if ((core.mask >> cpu) & 1u) core.busy += cpuBusy[cpu];
            }
        }
        idlePrev.swap(idleNow);
        std::vector<std::pair<double, DWORD>> hot;
        for (auto& [id, t] : g_threads) {
            ULONG64 c = 0;
            if (!::QueryThreadCycleTime(t.handle, &c)) continue;
            t.share = static_cast<double>(c - t.cycles) / span;
            t.cycles = c;
            if (t.share >= kHotShare && t.ours) hot.emplace_back(t.share, id);
        }
        if (g_log && tick % 10 == 0) {
            // Every busy thread of the process, with its name where it has one.
            std::vector<std::pair<double, DWORD>> all;
            for (auto& [id, t] : g_threads) {
                if (t.share >= 0.03) all.emplace_back(t.share, id);
            }
            std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            for (size_t i = 0; i < all.size() && i < 8; ++i) {
                char name[64] = "";
                PWSTR wide = nullptr;
                if (SUCCEEDED(::GetThreadDescription(g_threads[all[i].second].handle, &wide)) && wide != nullptr) {
                    ::WideCharToMultiByte(CP_UTF8, 0, wide, -1, name, sizeof(name) - 1, nullptr, nullptr);
                    ::LocalFree(wide);
                }
                const ThreadInfo& listed = g_threads[all[i].second];
                char where[32] = "";
                if (listed.domain >= 0) std::snprintf(where, sizeof(where), " (cache %d)", listed.domain);
                RT_LOGF(RT_TAG_RUNTIME, "core placement: thread %lu '%s' %.0f%% of a CPU%s\n", all[i].second, name,
                        all[i].first * 100.0, listed.domain >= 0 ? where : listed.core >= 0 ? " (placed)" : "");
            }
            LogState(cpuCount, cpuBusy);
        }
        if (settle) {
            settle = false;
            continue;
        }
        std::sort(hot.begin(), hot.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        if (hot.size() > static_cast<size_t>(kMaxHot)) hot.resize(kMaxHot);
        if (g_group) {
            GroupTick(tick, hot);
            continue;
        }
        // Give masks back: threads that went quiet, and placed threads pushed out of the top set.
        for (auto& [id, t] : g_threads) {
            if (t.core < 0) continue;
            const DWORD tid = id;
            const bool inTop = std::any_of(hot.begin(), hot.end(), [tid](const auto& h) { return h.second == tid; });
            t.coldTicks = (t.share < kColdShare) ? t.coldTicks + 1 : 0;
            if (t.coldTicks >= kColdTicks || (!inTop && hot.size() == static_cast<size_t>(kMaxHot))) {
                Release(id, t);
                settle = true;
            }
        }
        for (const auto& [share, id] : hot) {
            ThreadInfo& t = g_threads[id];
            if (t.core >= 0) {
                const double foreign = g_cores[t.core].busy - t.share;
                if (foreign < kForeignMove) continue;
            }
            const int to = FindFreeCore();
            if (to < 0) continue;
            if (MoveTo(id, t, to, share, t.core >= 0 ? " (moved)" : "")) settle = true;
        }
        if (g_together && KeepTogether()) settle = true;
    }
}

} // namespace

void StartCorePlacement() {
    const char* s = EnvSwitches::Get("MKW_CORE_PLACEMENT");
    if (s != nullptr && std::strcmp(s, "0") == 0) return;
    g_together = !(s != nullptr && (std::strcmp(s, "any") == 0 || std::strcmp(s, "anylog") == 0));
    g_log = s != nullptr && (std::strcmp(s, "log") == 0 || std::strcmp(s, "flatlog") == 0 || std::strcmp(s, "anylog") == 0 ||
                             std::strcmp(s, "rankedlog") == 0 || std::strcmp(s, "grouplog") == 0);
    g_group = s != nullptr && (std::strcmp(s, "group") == 0 || std::strcmp(s, "grouplog") == 0);
    g_ranked = s != nullptr && (std::strcmp(s, "ranked") == 0 || std::strcmp(s, "rankedlog") == 0);
    g_gameThread = ::GetCurrentThreadId();
    if (!BuildCores()) {
        RT_LOGF(RT_TAG_RUNTIME, "core placement: off (needs %d or more hyper-threaded cores in one group)\n",
                kMaxHot + 1);
        return;
    }
    if (g_group) {
        g_setThreadCpuSets = reinterpret_cast<SetThreadCpuSetsFn>(reinterpret_cast<void*>(
            ::GetProcAddress(::GetModuleHandleW(L"kernel32.dll"), "SetThreadSelectedCpuSets")));
        if (g_setThreadCpuSets == nullptr || DistinctCaches() < 2) {
            g_group = false; // nothing to choose between: the default rule
        }
    }
    if (g_group || g_ranked || DistinctCaches() < 2) g_together = false; // their own rules; nothing to keep together
    RT_LOGF(RT_TAG_RUNTIME, "core placement: on, %zu cores%s\n", g_cores.size(),
            g_group ? " (group: all busy threads under one cache)"
                    : g_ranked ? " (ranked: fastest free core under one cache first)"
                    : g_together ? " (placed threads kept under one cache)" : " (any: any free core)");
    if (g_log) {
        for (const Core& c : g_cores) {
            RT_LOGF(RT_TAG_RUNTIME, "core placement: core mask 0x%llx rank %d cache %d\n",
                    static_cast<unsigned long long>(c.mask), c.rank, c.cache);
        }
    }
    // The watcher is detached; at exit it stops at its next wake instead of moving threads while the
    // process ends (its state is never destroyed, see g_cores).
    std::atexit([] { g_stop.store(true, std::memory_order_release); });
    std::thread(Watch).detach();
}

// Unity builds put other sources after this one in the same translation unit.
#undef near
#undef far

#else

void StartCorePlacement() {}

#endif
