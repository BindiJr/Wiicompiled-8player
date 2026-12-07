// Exhaustive old-vs-new checks for the float fast paths in ppc_isa_float.h (docs/8-player/50-float-emulation.md).
//
// lfs widening: for all 2^32 single bit patterns (normals, both zeros, every denormal, both infinities, every
// signaling and quiet NaN), in both FPSCR[NI] host modes (DAZ/FTZ off and on), PpcConvertToDoubleInline must give
// exactly the bits of PpcConvertToDoubleBitsInline and of a verbatim copy of it from before this change. The patterns the host
// arm rejects (denormals, Inf, NaN) must also match the integer widening PpcConvertToDoubleBitsSlowInline.
//
// Not registered in PlatformTests.cmake (outside the float-emu task's files); build and run by hand:
//   clang++ -std=c++20 -O2 -march=x86-64-v3 -fno-fast-math -ffp-contract=off -Iruntime/include
//           runtime/tests/ppc_float_fast_path_tests.cpp -o ppc_float_fast_path_tests.exe
// and once more with -DMKW_FLOAT_FAST_PATHS=0 (the kill switch: the reference forms must pass too).
#include "isa/ppc_isa_float.h"

#include <cstdint>
#include <cstdio>

namespace {

#if defined(__GNUC__)
#define MKW_TEST_NOINLINE __attribute__((noinline))
#else
#define MKW_TEST_NOINLINE
#endif

// PpcConvertToDoubleBitsInline as it was before the fast path (2886e00), verbatim.
MKW_TEST_NOINLINE uint64_t LegacyWiden(uint32_t value)
{
    // Normal singles and signed zeros widen exactly whatever the host DAZ/FTZ
    // state, so the host conversion (one cvtss2sd) gives the same bits as the
    // integer path below. Denormals (DAZ would flush them) and Inf/NaN (the
    // host would quiet an SNaN) stay on the integer path.
    const uint32_t expBits = value & 0x7F800000u;
    if ((expBits != 0 && expBits != 0x7F800000u) || (value & 0x7FFFFFFFu) == 0)
    {
        return PpcBitCastToU64Inline(static_cast<double>(PpcBitCastToFloatInline(value)));
    }

    uint64_t x = value;
    uint64_t exp = (x >> 23) & 0xFFu;
    uint64_t frac = x & 0x007FFFFFu;

    if (exp == 0 && frac != 0)
    {
        exp = 1023 - 126;
        do
        {
            frac <<= 1;
            --exp;
        } while ((frac & 0x00800000u) == 0);

        return ((x & 0x80000000ULL) << 32) | (exp << 52) | ((frac & 0x007FFFFFULL) << 29);
    }

    const uint64_t y = exp >> 7;
    const uint64_t z = (y << 61) | (y << 60) | (y << 59);
    return ((x & 0xC0000000ULL) << 32) | z | ((x & 0x3FFFFFFFULL) << 29);
}

MKW_TEST_NOINLINE uint64_t OldWiden(uint32_t v) { return PpcConvertToDoubleBitsInline(v); }
MKW_TEST_NOINLINE uint64_t NewWiden(uint32_t v) { return PpcBitCastToU64Inline(PpcConvertToDoubleInline(v)); }
MKW_TEST_NOINLINE uint64_t IntegerWiden(uint32_t v) { return PpcConvertToDoubleBitsSlowInline(v); }

// Also inlined into a loop body, as the translated code sees it (the noinline forms above pin the ABI form).
MKW_TEST_NOINLINE uint64_t InlinedMismatches(uint32_t first, uint32_t count)
{
    uint64_t bad = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t v = first + i;
        bad += PpcBitCastToU64Inline(PpcConvertToDoubleInline(v)) != PpcConvertToDoubleBitsInline(v);
    }
    return bad;
}

int CheckMode(bool ni)
{
    MkwApplyHostNiMode(ni ? 0x4u : 0u);
    uint64_t mismatches = 0;
    uint64_t hostArm = 0;
    uint32_t v = 0;
    do {
        const uint64_t o = OldWiden(v);
        const uint64_t n = NewWiden(v);
        const uint64_t r = IntegerWiden(v);
        const uint64_t l = LegacyWiden(v);
        const bool host = PpcSingleWidensOnHostInline(v);
        hostArm += host;
        if (n != o || n != l || (!host && n != r)) {
            if (mismatches < 10) {
                std::printf("  NI %d: %08X old %016llX new %016llX integer %016llX\n", ni, v,
                            static_cast<unsigned long long>(o), static_cast<unsigned long long>(n),
                            static_cast<unsigned long long>(r));
            }
            ++mismatches;
        }
    } while (++v != 0);
    // Whole space again through the inlined form, in 16 M chunks.
    uint64_t inlined = 0;
    for (uint64_t first = 0; first < (1ull << 32); first += (1u << 24)) {
        inlined += InlinedMismatches(static_cast<uint32_t>(first), 1u << 24);
    }
    MkwApplyHostNiMode(0u);
    std::printf("lfs widening, NI %s: 2^32 patterns (%llu by the host arm), %llu mismatches, %llu inlined mismatches\n",
                ni ? "on " : "off", static_cast<unsigned long long>(hostArm), static_cast<unsigned long long>(mismatches),
                static_cast<unsigned long long>(inlined));
    return mismatches == 0 && inlined == 0 ? 0 : 1;
}

} // namespace

int main()
{
    std::printf("MKW_FLOAT_FAST_PATHS=%d\n", MKW_FLOAT_FAST_PATHS);
    int failed = 0;
    failed |= CheckMode(false);
    failed |= CheckMode(true);
    std::printf("%s\n", failed ? "FAIL" : "PASS");
    return failed;
}
