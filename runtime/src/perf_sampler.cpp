#include "perf_sampler.h"

#include "abi_bridge.h"
#include "runtime_log.h"

#include <cstdlib>
#include <cstring>

#if defined(_WIN32) && defined(_M_X64) || defined(_WIN32) && defined(__x86_64__)
#define MKW_PERF_SAMPLER_SUPPORTED 1
#endif

#if defined(MKW_PERF_SAMPLER_SUPPORTED)

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace PerfSampler {
namespace {

using Clock = std::chrono::steady_clock;

constexpr int kMaxFrames = 96;
constexpr int kMaxThreads = 4;

struct Target {
    HANDLE handle = nullptr;
    const char* name = "";
};

struct ThreadStats {
    uint64_t samples = 0;
    uint64_t failed = 0;
    uint64_t leafNamed = 0;   // leaf frame is a registered guest function or hook
    uint64_t leafExe = 0;     // leaf in the executable, unnamed (runtime, GX, aurora)
    uint64_t leafOs = 0;      // leaf in ntdll / kernel32 / kernelbase / win32u (waits, sleeps)
    uint64_t leafOther = 0;   // other modules (GPU driver, audio, ...)
    std::unordered_map<uint64_t, uint32_t> inclusive; // function begin -> samples with it on the stack
    std::unordered_map<uint64_t, uint32_t> selfNamed; // innermost named frame -> samples
    std::unordered_map<uint64_t, uint32_t> leafUnnamed; // unnamed exe leaf function -> samples
};

std::mutex g_mutex;
Target g_targets[kMaxThreads];
std::atomic<int> g_targetCount{0};
ThreadStats g_stats[kMaxThreads];

int SampleHz() {
    static const int hz = [] {
        const char* text = std::getenv("MKW_PERF_SAMPLE");
        if (text == nullptr || std::strcmp(text, "0") == 0) {
            return 0;
        }
        const int value = std::atoi(text);
        return value <= 1 ? 1000 : std::min(value, 4000);
    }();
    return hz;
}

int EnvInt(const char* name, int fallback) {
    const char* text = std::getenv(name);
    return text != nullptr ? std::atoi(text) : fallback;
}

HMODULE g_exe = nullptr;
uint64_t g_exeBegin = 0;
uint64_t g_exeEnd = 0;

enum class Where { Exe, Os, Other };

Where ModuleOf(uint64_t address) {
    if (address >= g_exeBegin && address < g_exeEnd) {
        return Where::Exe;
    }
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(address), &module)) {
        return Where::Other;
    }
    static HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    static HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    static HMODULE kernelbase = GetModuleHandleW(L"kernelbase.dll");
    static HMODULE win32u = GetModuleHandleW(L"win32u.dll");
    if (module == ntdll || module == kernel32 || module == kernelbase || module == win32u) {
        return Where::Os;
    }
    return Where::Other;
}

// Name cache: function begin -> registry name ("" when unnamed).
std::unordered_map<uint64_t, std::string> g_names;

const std::string& NameOf(uint64_t begin) {
    auto it = g_names.find(begin);
    if (it != g_names.end()) {
        return it->second;
    }
    std::string name;
    if (begin >= g_exeBegin && begin < g_exeEnd) {
        if (const auto info = FindTranslatedFunctionByHostAddress(static_cast<uintptr_t>(begin));
            info && (reinterpret_cast<uint64_t>(info->entryPoint) == begin ||
                     reinterpret_cast<uint64_t>(info->rawCpuInvoker) == begin)) {
            char buffer[256];
            std::snprintf(buffer, sizeof(buffer), "%s [%08X]%s", info->name, info->address,
                          info->kind == FunctionKind::Native ? " (hook)" : "");
            name = buffer;
        }
    }
    return g_names.emplace(begin, std::move(name)).first->second;
}

std::string Describe(uint64_t begin) {
    const std::string& name = NameOf(begin);
    if (!name.empty()) {
        return name;
    }
    char buffer[64];
    if (begin >= g_exeBegin && begin < g_exeEnd) {
        std::snprintf(buffer, sizeof(buffer), "exe+0x%llX", static_cast<unsigned long long>(begin - g_exeBegin));
    } else {
        std::snprintf(buffer, sizeof(buffer), "0x%llX", static_cast<unsigned long long>(begin));
    }
    return buffer;
}

// One sample: suspend, read the context, unwind into `frames` (function begin addresses, leaf
// first), resume. Nothing here allocates: the suspended thread may hold the heap lock.
int CaptureStack(HANDLE thread, uint64_t* frames, uint64_t* leafRip) {
    if (SuspendThread(thread) == static_cast<DWORD>(-1)) {
        return -1;
    }
    CONTEXT context{};
    context.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    int count = 0;
    if (GetThreadContext(thread, &context)) {
        *leafRip = context.Rip;
        MEMORY_BASIC_INFORMATION stack{};
        uint64_t stackLow = context.Rsp;
        uint64_t stackHigh = 0;
        if (VirtualQuery(reinterpret_cast<void*>(context.Rsp), &stack, sizeof(stack)) == sizeof(stack) &&
            stack.State == MEM_COMMIT) {
            stackHigh = reinterpret_cast<uint64_t>(stack.BaseAddress) + stack.RegionSize;
        }
        for (int i = 0; i < kMaxFrames && context.Rip != 0; ++i) {
            if (context.Rsp < stackLow || context.Rsp + 8 > stackHigh || (context.Rsp & 7) != 0) {
                break;
            }
            DWORD64 imageBase = 0;
            PRUNTIME_FUNCTION entry = RtlLookupFunctionEntry(context.Rip, &imageBase, nullptr);
            if (entry == nullptr) {
                // A leaf function without unwind data: the return address is on top of the stack.
                frames[count++] = context.Rip;
                context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp);
                context.Rsp += 8;
                continue;
            }
            frames[count++] = imageBase + entry->BeginAddress;
            void* handlerData = nullptr;
            DWORD64 establisher = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, context.Rip, entry, &context, &handlerData, &establisher,
                             nullptr);
        }
    } else {
        count = -1;
    }
    ResumeThread(thread);
    return count;
}

void Record(ThreadStats& stats, const uint64_t* frames, int count, uint64_t leafRip) {
    ++stats.samples;
    const Where where = ModuleOf(leafRip);
    int named = -1;
    for (int i = 0; i < count; ++i) {
        if (!NameOf(frames[i]).empty()) {
            named = i;
            break;
        }
    }
    if (where == Where::Os) {
        ++stats.leafOs;
    } else if (where == Where::Other) {
        ++stats.leafOther;
    } else if (named == 0) {
        ++stats.leafNamed;
    } else {
        ++stats.leafExe;
        if (count > 0) {
            ++stats.leafUnnamed[frames[0]];
        }
    }
    // Self: the innermost named frame, for samples running code in the executable.
    if (where == Where::Exe && named >= 0) {
        ++stats.selfNamed[frames[named]];
    }
    // Inclusive: every distinct function on the stack, counted once.
    for (int i = 0; i < count; ++i) {
        bool seen = false;
        for (int j = 0; j < i; ++j) {
            if (frames[j] == frames[i]) {
                seen = true;
                break;
            }
        }
        if (!seen) {
            ++stats.inclusive[frames[i]];
        }
    }
}

void LogTop(const char* title, const std::unordered_map<uint64_t, uint32_t>& map, uint64_t samples, int top,
            bool namedOnly, double msPerSample) {
    std::vector<std::pair<uint64_t, uint32_t>> rows(map.begin(), map.end());
    if (namedOnly) {
        rows.erase(std::remove_if(rows.begin(), rows.end(), [](const auto& r) { return NameOf(r.first).empty(); }),
                   rows.end());
    }
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    RT_LOGF("perf", "  %s:\n", title);
    for (int i = 0; i < top && i < static_cast<int>(rows.size()); ++i) {
        const double share = 100.0 * rows[i].second / static_cast<double>(samples);
        RT_LOGF("perf", "    %5.1f%%  %6.2f ms/s  %s\n", share, rows[i].second * msPerSample,
                Describe(rows[i].first).c_str());
    }
}

void LogWindow(double seconds) {
    static const int top = EnvInt("MKW_PERF_SAMPLE_TOP", 40);
    const int count = g_targetCount.load();
    for (int t = 0; t < count; ++t) {
        ThreadStats& stats = g_stats[t];
        if (stats.samples == 0) {
            continue;
        }
        const double n = static_cast<double>(stats.samples);
        // Wall milliseconds per second each sample stands for.
        const double msPerSample = 1000.0 / n;
        RT_LOGF("perf",
                "sampler: thread %s, %.0f s, %llu samples (%llu failed) | leaf: game code/hooks %.1f%%, runtime %.1f%%, "
                "os/wait %.1f%%, other modules %.1f%%\n",
                g_targets[t].name, seconds, static_cast<unsigned long long>(stats.samples),
                static_cast<unsigned long long>(stats.failed), 100.0 * stats.leafNamed / n, 100.0 * stats.leafExe / n,
                100.0 * stats.leafOs / n, 100.0 * stats.leafOther / n);
        LogTop("inclusive (named)", stats.inclusive, stats.samples, top, true, msPerSample);
        LogTop("self (innermost named frame, exe code only)", stats.selfNamed, stats.samples, top, false, msPerSample);
        LogTop("unnamed runtime leaf functions", stats.leafUnnamed, stats.samples, top / 2, false, msPerSample);
        stats = ThreadStats{};
    }
}

void SamplerMain() {
    const int hz = SampleHz();
    const auto period = std::chrono::nanoseconds(1000000000LL / hz);
    const double delay = EnvInt("MKW_PERF_SAMPLE_DELAY", 40);
    const double window = std::max(1, EnvInt("MKW_PERF_SAMPLE_WINDOW", 30));
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    const auto start = Clock::now();
    auto windowStart = start;
    bool counting = false;
    uint64_t frames[kMaxFrames];
    RT_LOGF("perf", "sampler: %d Hz, starting after %.0f s, %.0f s windows\n", hz, delay, window);
    for (;;) {
        if (timer != nullptr) {
            LARGE_INTEGER due;
            due.QuadPart = -static_cast<LONGLONG>(period.count() / 100);
            SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
            WaitForSingleObject(timer, INFINITE);
        } else {
            Sleep(1);
        }
        const auto now = Clock::now();
        const double elapsed = std::chrono::duration<double>(now - start).count();
        if (!counting) {
            if (elapsed < delay) {
                continue;
            }
            counting = true;
            windowStart = now;
        }
        const int count = g_targetCount.load(std::memory_order_acquire);
        for (int t = 0; t < count; ++t) {
            uint64_t leafRip = 0;
            const int depth = CaptureStack(g_targets[t].handle, frames, &leafRip);
            if (depth < 0) {
                ++g_stats[t].failed;
                continue;
            }
            Record(g_stats[t], frames, depth, leafRip);
        }
        const double inWindow = std::chrono::duration<double>(now - windowStart).count();
        if (inWindow >= window) {
            LogWindow(inWindow);
            windowStart = now;
        }
    }
}

void StartOnce() {
    static std::once_flag once;
    std::call_once(once, [] {
        g_exe = GetModuleHandleW(nullptr);
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(g_exe);
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const char*>(g_exe) + dos->e_lfanew);
        g_exeBegin = reinterpret_cast<uint64_t>(g_exe);
        g_exeEnd = g_exeBegin + nt->OptionalHeader.SizeOfImage;
        std::thread(SamplerMain).detach();
    });
}

// MKW_PIN_THREADS (experiment): pins the game thread and the GX worker to fixed logical
// processors, to test whether they slow each other down by sharing a physical core.
//   split     game thread and GX worker on two different physical cores (cores 2 and 4)
//   siblings  both on the two hyper-threads of one physical core (core 2), as a control
void PinCurrentThread(const char* name) {
    static const char* const mode = std::getenv("MKW_PIN_THREADS");
    if (mode == nullptr || (std::strcmp(mode, "split") != 0 && std::strcmp(mode, "siblings") != 0)) {
        return;
    }
    // Logical processor masks per physical core.
    static const std::vector<ULONG_PTR> cores = [] {
        std::vector<ULONG_PTR> masks;
        DWORD bytes = 0;
        GetLogicalProcessorInformation(nullptr, &bytes);
        std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> info(bytes / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION));
        if (!info.empty() && GetLogicalProcessorInformation(info.data(), &bytes)) {
            for (const auto& entry : info) {
                if (entry.Relationship == RelationProcessorCore) {
                    masks.push_back(entry.ProcessorMask);
                }
            }
        }
        return masks;
    }();
    if (cores.size() < 5) {
        return;
    }
    const bool game = std::strcmp(name, "game") == 0;
    const ULONG_PTR coreMask = cores[(std::strcmp(mode, "split") == 0 && !game) ? 4 : 2];
    // The core's first or second logical processor.
    ULONG_PTR pick = coreMask & (~coreMask + 1); // lowest bit
    if (std::strcmp(mode, "siblings") == 0 && !game) {
        const ULONG_PTR rest = coreMask & ~pick;
        pick = rest != 0 ? (rest & (~rest + 1)) : pick;
    }
    const DWORD_PTR previous = SetThreadAffinityMask(GetCurrentThread(), pick);
    RT_LOGF("perf", "pinned thread '%s' to logical processor mask 0x%llX (%s)%s\n", name,
            static_cast<unsigned long long>(pick), mode, previous == 0 ? " FAILED" : "");
}

} // namespace

void NoteCurrentThread(const char* name) noexcept {
    thread_local bool noted = false;
    if (noted) {
        return;
    }
    noted = true;
    PinCurrentThread(name);
    if (SampleHz() == 0) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const int index = g_targetCount.load();
    if (index >= kMaxThreads) {
        return;
    }
    HANDLE handle = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &handle,
                         THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0)) {
        return;
    }
    g_targets[index] = {handle, name};
    g_targetCount.store(index + 1, std::memory_order_release);
    RT_LOGF("perf", "sampler: sampling thread '%s'\n", name);
    StartOnce();
}

} // namespace PerfSampler

#else

namespace PerfSampler {
void NoteCurrentThread(const char*) noexcept {}
} // namespace PerfSampler

#endif
