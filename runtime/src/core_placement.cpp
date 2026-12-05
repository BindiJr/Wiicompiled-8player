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
// It changes where threads run, never what they compute. On by default; MKW_CORE_PLACEMENT=0
// turns it off, MKW_CORE_PLACEMENT=log also logs every move.
#if defined(_WIN32)

#include <windows.h>
#include <tlhelp32.h>
#include <intrin.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <unordered_map>
#include <vector>

#include "runtime_log.h"

namespace {

constexpr int kMaxHot = 4; // game thread, GX worker, aurora's FIFO processor and render worker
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
};

struct ThreadInfo {
    HANDLE handle = nullptr;
    ULONG64 cycles = 0;
    double share = 0.0;
    int core = -1; // index into cores, -1 = not placed
    int coldTicks = 0;
    bool seen = false;
};

bool g_log = false;
DWORD_PTR g_processMask = 0;
std::vector<Core> g_cores;
std::unordered_map<DWORD, ThreadInfo> g_threads;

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
    return g_cores.size() >= static_cast<size_t>(kMaxHot) + 1;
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
                continue;
            }
            HANDLE h = ::OpenThread(THREAD_QUERY_INFORMATION | THREAD_SET_INFORMATION | THREAD_QUERY_LIMITED_INFORMATION, FALSE, te.th32ThreadID);
            if (h == nullptr) continue;
            ThreadInfo t{};
            t.handle = h;
            t.seen = true;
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

void Release(DWORD id, ThreadInfo& t) {
    if (t.core < 0) return;
    ::SetThreadAffinityMask(t.handle, g_processMask);
    g_cores[t.core].owner = 0;
    if (g_log) RT_LOGF(RT_TAG_RUNTIME, "core placement: thread %lu released\n", id);
    t.core = -1;
}

// The emptiest core nobody of ours sits on, or -1 when none counts as free.
int FindFreeCore() {
    int best = -1;
    for (int i = 0; i < static_cast<int>(g_cores.size()); ++i) {
        if (g_cores[i].owner != 0 || g_cores[i].busy >= kIdleCore) continue;
        if (best < 0 || g_cores[i].busy < g_cores[best].busy) best = i;
    }
    return best;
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
    for (int tick = 1;; ++tick) {
        ::Sleep(kTickMs);
        if (tick % kRescanTicks == 0) RescanThreads();
        bytes = cpuCount * sizeof(ULONG64);
        if (!::QueryIdleProcessorCycleTime(&bytes, idleNow.data())) continue;
        const ULONG64 tscNow = __rdtsc();
        const double span = static_cast<double>(tscNow - tscPrev);
        tscPrev = tscNow;
        if (span <= 0.0) continue;
        for (auto& core : g_cores) {
            core.busy = 0.0;
            for (DWORD cpu = 0; cpu < cpuCount; ++cpu) {
                if ((core.mask >> cpu) & 1u) {
                    const double idle = static_cast<double>(idleNow[cpu] - idlePrev[cpu]) / span;
                    core.busy += std::clamp(1.0 - idle, 0.0, 1.0);
                }
            }
        }
        idlePrev.swap(idleNow);
        std::vector<std::pair<double, DWORD>> hot;
        for (auto& [id, t] : g_threads) {
            ULONG64 c = 0;
            if (!::QueryThreadCycleTime(t.handle, &c)) continue;
            t.share = static_cast<double>(c - t.cycles) / span;
            t.cycles = c;
            if (t.share >= kHotShare) hot.emplace_back(t.share, id);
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
                RT_LOGF(RT_TAG_RUNTIME, "core placement: thread %lu '%s' %.0f%% of a CPU%s\n", all[i].second, name,
                        all[i].first * 100.0, g_threads[all[i].second].core >= 0 ? " (placed)" : "");
            }
        }
        if (settle) {
            settle = false;
            continue;
        }
        std::sort(hot.begin(), hot.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        if (hot.size() > static_cast<size_t>(kMaxHot)) hot.resize(kMaxHot);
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
            if (::SetThreadAffinityMask(t.handle, g_cores[to].mask) == 0) continue;
            if (g_log) {
                RT_LOGF(RT_TAG_RUNTIME, "core placement: thread %lu (%.0f%%) to core mask 0x%llx%s\n", id,
                        share * 100.0, static_cast<unsigned long long>(g_cores[to].mask),
                        t.core >= 0 ? " (moved)" : "");
            }
            if (t.core >= 0) g_cores[t.core].owner = 0;
            t.core = to;
            t.coldTicks = 0;
            g_cores[to].owner = id;
            g_cores[to].busy = 1.0; // taken for the rest of this tick
            settle = true;
        }
    }
}

} // namespace

void StartCorePlacement() {
    const char* s = std::getenv("MKW_CORE_PLACEMENT");
    if (s != nullptr && std::strcmp(s, "0") == 0) return;
    g_log = s != nullptr && std::strcmp(s, "log") == 0;
    if (!BuildCores()) {
        RT_LOGF(RT_TAG_RUNTIME, "core placement: off (needs %d or more hyper-threaded cores in one group)\n",
                kMaxHot + 1);
        return;
    }
    RT_LOGF(RT_TAG_RUNTIME, "core placement: on, %zu cores\n", g_cores.size());
    std::thread(Watch).detach();
}

// Unity builds put other sources after this one in the same translation unit.
#undef near
#undef far

#else

void StartCorePlacement() {}

#endif
