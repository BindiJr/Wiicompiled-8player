// Exhaustive old-vs-new checks for the float fast paths in ppc_isa_float.h (docs/8-player/50-float-emulation.md).
//
// lfs widening: for all 2^32 single bit patterns (normals, both zeros, every denormal, both infinities, every
// signaling and quiet NaN), in both FPSCR[NI] host modes (DAZ/FTZ off and on), PpcConvertToDoubleInline must give
// exactly the bits of PpcConvertToDoubleBitsInline and of a verbatim copy of it from before this change. The patterns the host
// arm rejects (denormals, Inf, NaN) must also match the integer widening PpcConvertToDoubleBitsSlowInline.
//
// Single rounding (fadds/fsubs/fmuls/fdivs/frsp and the single-multiplier fmuls all round through
// PpcForceSingleValueInline): the fast form against a verbatim copy of the form before this change, in both NI
// modes, for every float bit pattern widened to double, a dense sweep of doubles from 2^-160 to 2^-120 (the only
// range where the two forms take different arms: every exponent, the top 16 mantissa bits exhaustively, each with
// low-bit patterns at, around and between float rounding ties) and a billion random double bit patterns (NaNs,
// infinities, denormals, ordinary values).
//
// Registered in PlatformTests.cmake as mkw_ppc_float_fast_path_tests (label "exhaustive", about two minutes). By hand:
//   clang++ -std=c++20 -O2 -march=x86-64-v3 -fno-fast-math -ffp-contract=off -Iruntime/include
//           runtime/tests/ppc_float_fast_path_tests.cpp -o ppc_float_fast_path_tests.exe
// and once more with -DMKW_FLOAT_FAST_PATHS=0 (the kill switch: the reference forms must pass too).
#include "isa/ppc_isa_float.h"

#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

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

// PpcForceSingleValueInline as it was before the fast path (2886e00), verbatim.
MKW_TEST_NOINLINE float LegacyForceSingle(double value)
{
    const float converted = static_cast<float>(value);
    if ((PpcBitCastToU32Inline(converted) & 0x7FFFFFFFu) - 1u < 0x00800000u) [[unlikely]]
        return PpcForceSingleValueSlowInline(value);
    return converted;
}
MKW_TEST_NOINLINE float NewForceSingle(double value) { return PpcForceSingleValueInline(value); }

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

struct RoundingCount {
    uint64_t checked = 0;
    uint64_t mismatches = 0;
};

void CompareRounding(double value, bool ni, RoundingCount& count)
{
    const uint32_t o = PpcBitCastToU32Inline(LegacyForceSingle(value));
    const uint32_t n = PpcBitCastToU32Inline(NewForceSingle(value));
    ++count.checked;
    if (o != n) {
        if (count.mismatches < 10) {
            std::printf("  NI %d: %016llX old %08X new %08X\n", ni,
                        static_cast<unsigned long long>(PpcBitCastToU64Inline(value)), o, n);
        }
        ++count.mismatches;
    }
}

int CheckRounding(bool ni)
{
    MkwApplyHostNiMode(ni ? 0x4u : 0u);
    RoundingCount count;
    // Every float, widened (lfs results, known-single values).
    uint32_t v = 0;
    do {
        CompareRounding(PpcBitCastToDoubleInline(PpcConvertToDoubleBitsInline(v)), ni, count);
    } while (++v != 0);
    // The boundary range, both signs. Low 36 bits: zero, one, the float tie (bit 28) and its neighbours, all ones,
    // and the subnormal ties of every shift (a single subnormal keeps fewer bits, so its tie sits higher).
    std::vector<uint64_t> lows = {0, 1, 0x0FFFFFFFull, 0x10000000ull, 0x10000001ull, 0x1FFFFFFFull, 0xFFFFFFFFFull};
    for (int bit = 28; bit < 36; ++bit) {
        lows.push_back(1ull << bit);
        lows.push_back((1ull << bit) - 1);
        lows.push_back((1ull << bit) + 1);
    }
    for (uint64_t exponent = 1023 - 160; exponent <= 1023 - 120; ++exponent) {
        for (uint64_t top = 0; top < (1ull << 16); ++top) {
            for (const uint64_t low : lows) {
                const uint64_t bits = (exponent << 52) | (top << 36) | low;
                CompareRounding(PpcBitCastToDoubleInline(bits), ni, count);
                CompareRounding(PpcBitCastToDoubleInline(bits | 0x8000000000000000ull), ni, count);
            }
        }
    }
    // Random bit patterns (xorshift64*, fixed seed).
    uint64_t state = 0x9E3779B97F4A7C15ull;
    for (uint64_t i = 0; i < 1000000000ull; ++i) {
        state ^= state >> 12;
        state ^= state << 25;
        state ^= state >> 27;
        CompareRounding(PpcBitCastToDoubleInline(state * 0x2545F4914F6CDD1Dull), ni, count);
    }
    // Named values.
    const double named[] = {0.0, -0.0, 0x1p-126, -0x1p-126, 0x1.000002p-126, 0x1.000004p-126, 0x1.000003fffffffp-126,
                            0x1.fffffep-127, 0x1.ffffffp-127, 0x1p-149, 0x1p-150, 0x1.0000000000001p-150, 0x1p-151,
                            0x1p-1074, 0x1p-1022, 1.0, 3.4028234663852886e38, 3.4028235677973366e38,
                            std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(),
                            std::numeric_limits<double>::quiet_NaN(), PpcBitCastToDoubleInline(0x7FF0000000000001ull),
                            PpcBitCastToDoubleInline(0xFFF8000000000123ull)};
    for (const double value : named) {
        CompareRounding(value, ni, count);
    }
    MkwApplyHostNiMode(0u);
    std::printf("single rounding, NI %s: %llu values, %llu mismatches\n", ni ? "on " : "off",
                static_cast<unsigned long long>(count.checked), static_cast<unsigned long long>(count.mismatches));
    return count.mismatches == 0 ? 0 : 1;
}

} // namespace

int main()
{
    std::printf("MKW_FLOAT_FAST_PATHS=%d\n", MKW_FLOAT_FAST_PATHS);
    int failed = 0;
    failed |= CheckMode(false);
    failed |= CheckMode(true);
    failed |= CheckRounding(false);
    failed |= CheckRounding(true);
    std::printf("%s\n", failed ? "FAIL" : "PASS");
    return failed;
}
