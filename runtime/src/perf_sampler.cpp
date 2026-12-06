#include "perf_sampler.h"
#include "env_switches.h"

#include "abi_bridge.h"
#include "runtime_log.h"

#include <cstdlib>
#include <cstring>

#if defined(_WIN32) && defined(_M_X64) || defined(_WIN32) && defined(__x86_64__)
#define MKW_PERF_SAMPLER_SUPPORTED 1
#endif

#if defined(MKW_PERF_SAMPLER_SUPPORTED)

#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <array>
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
    // MKW_PERF_SAMPLE_FOCUS: per focus function, samples with it on the stack, split by its direct
    // callee (key: focus index << 56 ^ callee begin; callee 0 = the focus function's own code).
    uint32_t focusTotal[8] = {};
    std::unordered_map<uint64_t, uint32_t> focusCallee;
    std::unordered_map<uint32_t, uint32_t> funcHist;    // MKW_PERF_SAMPLE_FUNC: leaf offset -> samples
    uint64_t funcBegin = 0;
};

// MKW_PERF_SAMPLE_FUNC=<guest address, e.g. 80064F30>: also count where in that function's host code
// the samples land (offset from its start), to line up with a disassembly of the executable.
const std::string& HistTag() {
    static const std::string tag = [] {
        const char* text = EnvSwitches::Get("MKW_PERF_SAMPLE_FUNC");
        return text != nullptr && *text != 0 ? "[" + std::string(text) + "]" : std::string();
    }();
    return tag;
}

// The sampler thread is detached and still runs while static destructors run at std::exit, so the
// state it touches is never destroyed (allocated once and kept).
std::mutex& g_mutex = *new std::mutex;
Target g_targets[kMaxThreads];
std::atomic<int> g_targetCount{0};
std::array<ThreadStats, kMaxThreads>& g_stats = *new std::array<ThreadStats, kMaxThreads>{};

int SampleHz() {
    static const int hz = [] {
        const char* text = EnvSwitches::Get("MKW_PERF_SAMPLE");
        if (text == nullptr || std::strcmp(text, "0") == 0) {
            return 0;
        }
        const int value = std::atoi(text);
        return value <= 1 ? 1000 : std::min(value, 4000);
    }();
    return hz;
}

int EnvInt(const char* name, int fallback) {
    const char* text = EnvSwitches::Get(name);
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
std::unordered_map<uint64_t, std::string>& g_names = *new std::unordered_map<uint64_t, std::string>;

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

// The sampled thread's stack, copied while it is suspended (only the sampler thread uses it).
constexpr uint64_t kStackCopyBytes = 512 * 1024;
alignas(16) uint8_t g_stackCopy[kStackCopyBytes];

// One sample: suspend, read the context and copy the stack above RSP, resume, then unwind the copy
// into `frames` (function begin addresses, leaf first). Only the suspend window must avoid locks:
// the suspended thread may hold the heap or loader lock, and RtlLookupFunctionEntry can take the
// latter (audit B5), so the unwinding runs after ResumeThread against the copy.
int CaptureStack(HANDLE thread, uint64_t* frames, uint64_t* leafRip) {
    if (SuspendThread(thread) == static_cast<DWORD>(-1)) {
        return -1;
    }
    CONTEXT context{};
    context.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    const bool haveContext = GetThreadContext(thread, &context) != 0;
    uint64_t stackLow = context.Rsp;
    uint64_t stackHigh = stackLow;
    if (haveContext) {
        MEMORY_BASIC_INFORMATION stack{};
        if (VirtualQuery(reinterpret_cast<void*>(context.Rsp), &stack, sizeof(stack)) == sizeof(stack) &&
            stack.State == MEM_COMMIT) {
            const uint64_t regionEnd = reinterpret_cast<uint64_t>(stack.BaseAddress) + stack.RegionSize;
            if (regionEnd > stackLow) {
                stackHigh = std::min(regionEnd, stackLow + kStackCopyBytes);
                std::memcpy(g_stackCopy, reinterpret_cast<const void*>(stackLow), stackHigh - stackLow);
            }
        }
    }
    ResumeThread(thread);
    if (!haveContext) {
        return -1;
    }
    *leafRip = context.Rip;
    // Stack addresses are read through the copy: address + delta. The walk keeps `context` in the
    // thread's real addresses and shifts RSP (and the frame register) only around RtlVirtualUnwind.
    const uint64_t delta = reinterpret_cast<uint64_t>(g_stackCopy) - stackLow;
    int count = 0;
    {
        for (int i = 0; i < kMaxFrames && context.Rip != 0; ++i) {
            // RtlVirtualUnwind reads the frame's saved registers and return address above RSP. Near
            // the top of a stack (guest threads are fibers, each with its own) the entry frames'
            // unwind data can point past the end of the region, and the read faults on this
            // thread. Those frames carry no useful names, so stop a margin short of the top.
            constexpr uint64_t kTopMargin = 512;
            if (context.Rsp < stackLow || context.Rsp + kTopMargin > stackHigh || (context.Rsp & 7) != 0) {
                break;
            }
            DWORD64 imageBase = 0;
            PRUNTIME_FUNCTION entry = RtlLookupFunctionEntry(context.Rip, &imageBase, nullptr);
            if (entry == nullptr) {
                // A leaf function without unwind data: the return address is on top of the stack.
                frames[count++] = context.Rip;
                context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp + delta);
                context.Rsp += 8;
                continue;
            }
            frames[count++] = imageBase + entry->BeginAddress;
            // A function with a frame register is unwound from that register, not from RSP. At an
            // arbitrary sample point it can hold anything (PGO-built code showed it), and
            // RtlVirtualUnwind would read through it and fault on this thread. Stop the walk
            // unless it points into the sampled thread's stack.
            // Split functions (PGO's hot/cold splitting) chain their cold part's unwind data to the
            // primary's; the frame register is in the primary.
            // The frame's size (pushes and allocations) from its unwind codes, summed over the chain:
            // unwinding a garbage frame near the top of a stack would otherwise step past the end of
            // the region (translated functions can reserve large frames) and fault on this thread.
            const auto* unwindInfo = reinterpret_cast<const uint8_t*>(imageBase + entry->UnwindData);
            uint64_t frameSize = 0;
            unsigned frameRegister = 0;
            unsigned frameOffset = 0;
            for (int chain = 0; chain < 8; ++chain) {
                const unsigned codes = unwindInfo[2];
                const auto* slots = reinterpret_cast<const uint16_t*>(unwindInfo + 4);
                for (unsigned c = 0; c < codes;) {
                    const unsigned op = (slots[c] >> 8) & 0x0Fu;
                    const unsigned info = slots[c] >> 12;
                    switch (op) {
                    case 0: frameSize += 8; c += 1; break;                                   // PUSH_NONVOL
                    case 1:                                                                   // ALLOC_LARGE
                        if (info == 0) { frameSize += uint64_t{slots[c + 1]} * 8; c += 2; }
                        else { frameSize += slots[c + 1] | (uint64_t{slots[c + 2]} << 16); c += 3; }
                        break;
                    case 2: frameSize += info * 8 + 8; c += 1; break;                        // ALLOC_SMALL
                    case 3: c += 1; break;                                                    // SET_FPREG
                    case 4: case 8: c += 2; break;                                            // SAVE_NONVOL, SAVE_XMM128
                    case 5: case 9: c += 3; break;                                            // ..._FAR
                    case 10: frameSize += info ? 48 : 40; c += 1; break;                      // PUSH_MACHFRAME
                    default: c += 2; break;                                                    // EPILOG/SPARE (v2)
                    }
                }
                if (frameRegister == 0) {
                    frameRegister = unwindInfo[3] & 0x0Fu;
                    frameOffset = unwindInfo[3] >> 4;
                }
                if (((unwindInfo[0] >> 3) & 0x4u) == 0) { // UNW_FLAG_CHAININFO
                    break;
                }
                const auto* chained = reinterpret_cast<const RUNTIME_FUNCTION*>(unwindInfo + 4 + ((codes + 1u) & ~1u) * 2u);
                unwindInfo = reinterpret_cast<const uint8_t*>(imageBase + chained->UnwindData);
            }
            if (frameRegister == 4) { // RSP is never a frame register; the unwind data is garbage
                break;
            }
            uint64_t frameBase = context.Rsp;
            DWORD64 realFrame = 0;
            if (frameRegister != 0) {
                const DWORD64 registers[16] = {context.Rax, context.Rcx, context.Rdx, context.Rbx,
                                               context.Rsp, context.Rbp, context.Rsi, context.Rdi,
                                               context.R8,  context.R9,  context.R10, context.R11,
                                               context.R12, context.R13, context.R14, context.R15};
                const DWORD64 frame = registers[frameRegister];
                if (frame < stackLow || frame + 8 > stackHigh) {
                    break;
                }
                frameBase = std::max<uint64_t>(frameBase, frame - uint64_t{frameOffset} * 16);
                realFrame = frame;
            }
            if (frameBase + frameSize + 8 > stackHigh) {
                break;
            }
            // CONTEXT keeps Rax..R15 contiguous in unwind register order.
            CONTEXT shifted = context;
            shifted.Rsp += delta;
            if (frameRegister != 0) {
                (&shifted.Rax)[frameRegister] = realFrame + delta;
            }
            void* handlerData = nullptr;
            DWORD64 establisher = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, context.Rip, entry, &shifted, &handlerData, &establisher,
                             nullptr);
            shifted.Rsp -= delta;
            // Registers the unwind popped hold the thread's real values; one it left alone keeps the
            // shifted address, so put the real one back.
            if (frameRegister != 0 && (&shifted.Rax)[frameRegister] == realFrame + delta) {
                (&shifted.Rax)[frameRegister] = realFrame;
            }
            context = shifted;
        }
    }
    return count;
}

// MKW_PERF_SAMPLE_FOCUS=name[,name...]: functions whose registry name contains one of these (e.g.
// "func_80064A90" for nw4r::g3d::detail::LoadMaterial, or a hook's name) get a breakdown of their
// inclusive time by direct callee: how much is their own code and how much each function they call.
std::vector<std::string>& g_focusNames = *new std::vector<std::string>;
std::unordered_map<uint64_t, int>& g_focusOf = *new std::unordered_map<uint64_t, int>; // function begin -> focus index, or -1

void LoadFocusNames() {
    static bool loaded = false;
    if (loaded) {
        return;
    }
    loaded = true;
    const char* v = EnvSwitches::Get("MKW_PERF_SAMPLE_FOCUS");
    if (v == nullptr) {
        return;
    }
    std::string text = v;
    size_t at = 0;
    while (at <= text.size() && g_focusNames.size() < 8) {
        const size_t comma = text.find(',', at);
        const std::string name = text.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
        if (!name.empty()) {
            g_focusNames.push_back(name);
        }
        if (comma == std::string::npos) {
            break;
        }
        at = comma + 1;
    }
}

int FocusOf(uint64_t begin) {
    const auto it = g_focusOf.find(begin);
    if (it != g_focusOf.end()) {
        return it->second;
    }
    int index = -1;
    const std::string& name = NameOf(begin);
    for (size_t i = 0; i < g_focusNames.size() && !name.empty(); ++i) {
        if (name.find(g_focusNames[i]) != std::string::npos) {
            index = static_cast<int>(i);
            break;
        }
    }
    g_focusOf.emplace(begin, index);
    return index;
}

void Record(ThreadStats& stats, const uint64_t* frames, int count, uint64_t leafRip) {
    LoadFocusNames();
    if (!g_focusNames.empty()) {
        bool seen[8] = {};
        // Outermost first is not needed: the innermost occurrence of a focus gives its direct callee.
        for (int i = 0; i < count; ++i) {
            const int f = FocusOf(frames[i]);
            if (f < 0 || seen[f]) {
                continue;
            }
            seen[f] = true;
            ++stats.focusTotal[f];
            const uint64_t callee = i == 0 ? 0 : frames[i - 1];
            ++stats.focusCallee[(static_cast<uint64_t>(f) << 56) ^ callee];
        }
    }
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
    if (where == Where::Exe && count > 0 && !HistTag().empty() &&
        NameOf(frames[0]).find(HistTag()) != std::string::npos && leafRip >= frames[0]) {
        stats.funcBegin = frames[0];
        ++stats.funcHist[static_cast<uint32_t>(leafRip - frames[0])];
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
        for (size_t f = 0; f < g_focusNames.size(); ++f) {
            if (stats.focusTotal[f] == 0) {
                continue;
            }
            RT_LOGF("perf", "  focus %s: %.2f ms/s inclusive, by direct callee:\n", g_focusNames[f].c_str(),
                    stats.focusTotal[f] * msPerSample);
            std::vector<std::pair<uint64_t, uint32_t>> rows;
            for (const auto& [key, n] : stats.focusCallee) {
                if ((key >> 56) == f) {
                    rows.emplace_back(key & 0x00FFFFFFFFFFFFFFull, n);
                }
            }
            std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
            for (size_t i = 0; i < rows.size() && i < 25; ++i) {
                RT_LOGF("perf", "    %5.1f%%  %6.2f ms/s  %s\n", 100.0 * rows[i].second / stats.focusTotal[f],
                        rows[i].second * msPerSample, rows[i].first == 0 ? "(own code)" : Describe(rows[i].first).c_str());
            }
        }
        if (!stats.funcHist.empty()) {
            std::vector<std::pair<uint32_t, uint32_t>> rows(stats.funcHist.begin(), stats.funcHist.end());
            std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
            uint64_t total = 0;
            for (const auto& r : rows) {
                total += r.second;
            }
            RT_LOGF("perf", "  histogram %s at exe+0x%llX: %llu samples\n", HistTag().c_str(),
                    static_cast<unsigned long long>(stats.funcBegin - g_exeBegin), static_cast<unsigned long long>(total));
            for (int i = 0; i < 80 && i < static_cast<int>(rows.size()); ++i) {
                RT_LOGF("perf", "    +0x%X %u\n", rows[i].first, rows[i].second);
            }
        }
        stats = ThreadStats{};
    }
}

void AttachNamedThread();

void SamplerMain() {
    // Above the game threads, so the sampler is not preempted while a sampled thread is suspended.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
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
            AttachNamedThread();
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

// MKW_PERF_SAMPLE_THREAD=<text>: also sample the first thread of the process whose description
// contains the text (e.g. "Aurora FIFO processor"), for threads that never call NoteCurrentThread.
void AttachNamedThread() {
    const char* want = EnvSwitches::Get("MKW_PERF_SAMPLE_THREAD");
    if (want == nullptr || *want == 0) {
        return;
    }
    static std::string s_name;
    const DWORD pid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return;
    }
    THREADENTRY32 te{};
    te.dwSize = sizeof(te);
    HANDLE found = nullptr;
    if (Thread32First(snap, &te)) {
        do {
            if (te.th32OwnerProcessID != pid || te.th32ThreadID == GetCurrentThreadId()) {
                continue;
            }
            HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION |
                                      THREAD_QUERY_LIMITED_INFORMATION,
                                  FALSE, te.th32ThreadID);
            if (h == nullptr) {
                continue;
            }
            PWSTR wide = nullptr;
            char name[96] = "";
            if (SUCCEEDED(GetThreadDescription(h, &wide)) && wide != nullptr) {
                WideCharToMultiByte(CP_UTF8, 0, wide, -1, name, sizeof(name) - 1, nullptr, nullptr);
                LocalFree(wide);
            }
            if (name[0] != 0 && std::strstr(name, want) != nullptr) {
                s_name = name;
                found = h;
                break;
            }
            CloseHandle(h);
        } while (Thread32Next(snap, &te));
    }
    CloseHandle(snap);
    if (found == nullptr) {
        RT_LOGF("perf", "sampler: no thread named like '%s'\n", want);
        return;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const int index = g_targetCount.load();
    if (index >= kMaxThreads) {
        CloseHandle(found);
        return;
    }
    g_targets[index] = {found, s_name.c_str()};
    g_targetCount.store(index + 1, std::memory_order_release);
    RT_LOGF("perf", "sampler: sampling thread '%s'\n", s_name.c_str());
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

} // namespace

void NoteCurrentThread(const char* name) noexcept {
    thread_local bool noted = false;
    if (noted) {
        return;
    }
    noted = true;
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
