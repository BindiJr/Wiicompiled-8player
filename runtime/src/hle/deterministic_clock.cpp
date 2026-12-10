// Deterministic clock reads for the spectator Miis (docs/8-player/31-visual-check.md).
//
// With MKW_RACE_DETERMINISTIC=1, the game's Random generators are seeded from a counter
// (race_determinism.cpp), so the race itself repeats exactly. The crowd doesn't: the Miis in the
// stands are picked by RFL's random Mii functions and set up by MiiHeadsModel::Init, which read the
// time base directly (mftb; found with MKW_TIMEBASE_TRACE=1). Two runs of the same race then show
// different spectators, so their pictures differ.
//
// Here, only with MKW_RACE_DETERMINISTIC=1 and only while one of those functions runs, mftb/mftbu
// return a clock made from that function's address and how many times it has been called (and
// still advancing with each read, so nothing waiting on it can hang). Everything else reads the
// real clock.
//   MiiHeadsModel::Init              PAL 0x807DC048  USA 0x807CBAB0
//   RFL middle-DB random (unnamed)   PAL 0x800C99B0, 0x800C9B00, 0x800CA520, 0x800CA660
//                                    USA 0x800C9910, 0x800C9A60, 0x800CA480, 0x800CA5C0

#include "abi_bridge.h"
#include "env_switches.h"
#include "guest_function_imports.h"
#include "mkw/guest_addresses.h"

#include <atomic>
#include <cstdint>
#include <cstdlib>

namespace {
bool Deterministic() {
    static const bool on = [] {
        const char* text = EnvSwitches::Get("MKW_RACE_DETERMINISTIC");
        return text != nullptr && text[0] != '\0' && text[0] != '0';
    }();
    return on;
}

thread_local uint32_t t_depth = 0;
thread_local uint64_t t_clock = 0;

class Scope {
public:
    // palAddress salts the clock and is the same in every region (the PAL name, not MKW_ADDR), so a race
    // repeats across regions too.
    Scope(uint32_t palAddress, std::atomic<uint32_t>& calls) : m_active(Deterministic()) {
        if (!m_active) {
            return;
        }
        if (t_depth++ == 0) {
            const uint64_t n = calls.fetch_add(1, std::memory_order_relaxed) + 1;
            uint64_t h = (static_cast<uint64_t>(palAddress) << 20) ^ (n * 0x9E3779B97F4A7C15ull);
            h ^= h >> 29;
            h *= 0xBF58476D1CE4E5B9ull;
            h ^= h >> 32;
            t_clock = 0x0000001000000000ull + (h & 0x0000000FFFFFFFFFull);
        }
    }
    ~Scope() {
        if (m_active) {
            --t_depth;
        }
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    bool m_active;
};

std::atomic<uint32_t> g_heads{0}, g_rfl0{0}, g_rfl1{0}, g_rfl2{0}, g_rfl3{0};
} // namespace

// ppc_helpers.cpp (PPC_Mftb / PPC_Mftbu): true with the time base to return while inside one of the
// functions above.
bool DeterministicClockRead(uint64_t& timeBase) {
    if (t_depth == 0) {
        return false;
    }
    t_clock += 1000; // ~20 us per read at the Wii's 60.75 MHz time base
    timeBase = t_clock;
    return true;
}

extern "C" void MiiHeadsModel_Init_807dc048(CpuContext* ctx) {
    Scope scope(mkw::addr::kMiiHeadsModelInit, g_heads);
    MKW_GUEST_NEXT(807DC048)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807DC048, MiiHeadsModel_Init_807dc048, "MiiHeadsModel_Init_807dc048");

extern "C" void RFL_MiddleDbRandom0_800c99b0(CpuContext* ctx) {
    Scope scope(mkw::addr::kRflMiddleDbRandom0, g_rfl0);
    MKW_GUEST_NEXT(800C99B0)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x800C99B0, RFL_MiddleDbRandom0_800c99b0, "RFL_MiddleDbRandom0_800c99b0");

extern "C" void RFL_MiddleDbRandom1_800c9b00(CpuContext* ctx) {
    Scope scope(mkw::addr::kRflMiddleDbRandom1, g_rfl1);
    MKW_GUEST_NEXT(800C9B00)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x800C9B00, RFL_MiddleDbRandom1_800c9b00, "RFL_MiddleDbRandom1_800c9b00");

extern "C" void RFL_MiddleDbRandom2_800ca520(CpuContext* ctx) {
    Scope scope(mkw::addr::kRflMiddleDbRandom2, g_rfl2);
    MKW_GUEST_NEXT(800CA520)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x800CA520, RFL_MiddleDbRandom2_800ca520, "RFL_MiddleDbRandom2_800ca520");

extern "C" void RFL_MiddleDbRandom3_800ca660(CpuContext* ctx) {
    Scope scope(mkw::addr::kRflMiddleDbRandom3, g_rfl3);
    MKW_GUEST_NEXT(800CA660)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x800CA660, RFL_MiddleDbRandom3_800ca660, "RFL_MiddleDbRandom3_800ca660");
