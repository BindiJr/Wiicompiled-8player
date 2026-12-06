// MKW_TIMEBASE_TRACE=1: logs every distinct guest function that reads the clock (OSGetTime, and the
// mftb/mftbu instructions in translated code), once each, with the time since boot. A debugging aid
// for determinism work (docs/8-player/31-visual-check.md): anything seeded from the clock during a
// race differs between two runs of the same deterministic race.

#include "abi_bridge.h"
#include "env_switches.h"
#include "runtime_log.h"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <unordered_set>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {
bool Enabled() {
    static const bool on = [] {
        const char* v = EnvSwitches::Get("MKW_TIMEBASE_TRACE");
        return v != nullptr && *v != 0 && *v != '0';
    }();
    return on;
}

std::mutex g_mutex;
std::unordered_set<uint64_t> g_seen;
const auto g_start = std::chrono::steady_clock::now();

double Seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - g_start).count();
}
} // namespace

// os_time.cpp: OSGetTime, with the guest return address.
void TimebaseTraceGuest(uint32_t lr) {
    if (!Enabled()) {
        return;
    }
    std::lock_guard lock{g_mutex};
    if (!g_seen.insert(0x100000000ull | lr).second) {
        return;
    }
    RT_LOGF("timebase", "OSGetTime called from guest 0x%08X (%.1f s)\n", lr, Seconds());
}

// ppc_helpers.cpp: mftb/mftbu, with the host return address inside the translated function.
void TimebaseTraceHost(void* returnAddress) {
    if (!Enabled()) {
        return;
    }
    const auto ret = reinterpret_cast<uint64_t>(returnAddress);
    uint64_t begin = ret;
#ifdef _WIN32
    DWORD64 imageBase = 0;
    if (PRUNTIME_FUNCTION entry = RtlLookupFunctionEntry(ret, &imageBase, nullptr)) {
        begin = imageBase + entry->BeginAddress;
    }
#endif
    std::lock_guard lock{g_mutex};
    if (!g_seen.insert(begin).second) {
        return;
    }
    if (const auto info = FindTranslatedFunctionByHostAddress(static_cast<uintptr_t>(begin))) {
        RT_LOGF("timebase", "mftb in %s [%08X] (%.1f s)\n", info->name, info->address, Seconds());
    } else {
        RT_LOGF("timebase", "mftb in host 0x%llX (%.1f s)\n", static_cast<unsigned long long>(begin), Seconds());
    }
}
