// Old-vs-new checks for the shadow singles in ppc_isa_float.h (docs/8-player/50-float-emulation.md, second pass).
//
// The translator now keeps, beside a known-single FPR's double, the float it is the exact widening of, runs
// fadds/fsubs/fmuls/fdivs on two such floats through PpcShadow*Inline, and stores a known single with its bits.
// Every one of those must give, bit for bit, what the double forms the generated code used before give:
//   lfs:    A = PpcConvertToDoubleInline(x)                              (the FPR after lfs of the bits x)
//   fadds:  static_cast<double>(PpcForceSingleValueInline(A + B))        (and the known-single form when both
//           operands are rounded singles), fsubs and fdivs alike
//   fmuls:  PpcFmulsSingleMultiplierInline(A, B) == PpcFmulsInline(A, B)  (a widened single needs no 25-bit rounding)
//   stfs:   ConvertPpcDoubleToSingleBits(result double)                  (memory_access.h, copied verbatim below)
// against
//   shadow: fa = bits x as a float, r = PpcShadow<op>Inline(fa, fb), FPR = static_cast<double>(r), stfs = bits of r.
// In both FPSCR[NI] host modes (DAZ/FTZ off and on): all 2^32 singles for the unary properties (widening, store),
// a structured operand set squared (every exponent, mantissa edges, zeros, denormals, infinities, NaNs), mantissa
// grids that produce rounding ties for every op, and random pairs biased towards the small-magnitude range where
// the shadow forms take their slow path.
//
// Registered in PlatformTests.cmake as mkw_ppc_float_shadow_single_tests (label "exhaustive", about a minute). By hand:
//   clang++ -std=c++20 -O2 -march=x86-64-v3 -fno-fast-math -Iruntime/include
//           runtime/tests/ppc_float_shadow_single_tests.cpp -o ppc_float_shadow_single_tests.exe
#include "isa/ppc_isa_float.h"
#include "isa/ppc_isa_fpenv.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <random>
#include <vector>

namespace {

#if defined(__GNUC__)
#define MKW_TEST_NOINLINE __attribute__((noinline))
#else
#define MKW_TEST_NOINLINE
#endif

// MemoryInline::ConvertPpcDoubleToSingleBits (memory_access.h), verbatim: the stfs narrowing.
MKW_TEST_NOINLINE uint32_t LegacyNarrow(double value)
{
    uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const uint32_t exponent = static_cast<uint32_t>((bits >> 52) & 0x7FFu);
    if (exponent - 874u <= 22u)
    {
        uint32_t narrowed = static_cast<uint32_t>(
            0x80000000ULL | ((bits & 0x000FFFFFFFFFFFFFULL) >> 21));
        narrowed >>= (905u - exponent);
        narrowed |= static_cast<uint32_t>((bits >> 32) & 0x80000000ULL);
        return narrowed;
    }
    return static_cast<uint32_t>(
        ((bits >> 32) & 0xC0000000ULL) | ((bits >> 29) & 0x3FFFFFFFULL));
}

uint64_t Bits(double value) { return PpcBitCastToU64Inline(value); }
uint32_t Bits(float value) { return PpcBitCastToU32Inline(value); }
float AsFloat(uint32_t bits) { return PpcBitCastToFloatInline(bits); }

struct Tally
{
    const char* name;
    uint64_t checked = 0;
    uint64_t mismatches = 0;
    int shown = 0;

    explicit Tally(const char* n) : name(n) {}

    void Fail(bool ni, uint32_t x, uint32_t y, uint64_t expected, uint64_t got)
    {
        ++mismatches;
        if (shown++ < 6)
        {
            std::printf("  MISMATCH %s ni=%d x=%08X y=%08X expected=%016llX got=%016llX\n", name, ni ? 1 : 0, x, y,
                        static_cast<unsigned long long>(expected), static_cast<unsigned long long>(got));
        }
    }
};

// The old forms on two lfs operands (bit patterns x, y) and the shadow forms on the same, per op.
enum class Op { Add, Sub, Mul, Div };

MKW_TEST_NOINLINE double OldForm(Op op, uint32_t x, uint32_t y)
{
    const double a = PpcConvertToDoubleInline(x);
    const double b = PpcConvertToDoubleInline(y);
    switch (op)
    {
    case Op::Add: return static_cast<double>(PpcForceSingleValueInline(a + b));
    case Op::Sub: return static_cast<double>(PpcForceSingleValueInline(a - b));
    case Op::Mul: return PpcFmulsSingleMultiplierInline(a, b);
    case Op::Div: return static_cast<double>(PpcForceSingleValueInline(a / b));
    }
    return 0.0;
}

// The generic fmuls form, which the same site used when the multiplier was not known single.
MKW_TEST_NOINLINE double OldGenericMul(uint32_t x, uint32_t y)
{
    return PpcFmulsInline(PpcConvertToDoubleInline(x), PpcConvertToDoubleInline(y));
}

// The known-single forms (both operands rounded singles); only comparable when no operand is a
// subnormal under NI, since the translator never selected them for one.
MKW_TEST_NOINLINE double OldKnownSingleForm(Op op, uint32_t x, uint32_t y)
{
    const double a = PpcConvertToDoubleInline(x);
    const double b = PpcConvertToDoubleInline(y);
    switch (op)
    {
    case Op::Add: return PpcFaddsKnownSingleInline(a, b);
    case Op::Sub: return PpcFsubsKnownSingleInline(a, b);
    case Op::Mul: return PpcFmulsKnownSingleInline(a, b);
    case Op::Div: return PpcFdivsKnownSingleInline(a, b);
    }
    return 0.0;
}

MKW_TEST_NOINLINE float ShadowForm(Op op, uint32_t x, uint32_t y)
{
    const float a = AsFloat(x);
    const float b = AsFloat(y);
    switch (op)
    {
    case Op::Add: return PpcShadowFaddsInline(a, b);
    case Op::Sub: return PpcShadowFsubsInline(a, b);
    case Op::Mul: return PpcShadowFmulsInline(a, b);
    case Op::Div: return PpcShadowFdivsInline(a, b);
    }
    return 0.0f;
}

bool IsSubnormalSingle(uint32_t x)
{
    const uint32_t magnitude = x & 0x7FFFFFFFu;
    return magnitude != 0 && magnitude < 0x00800000u;
}

const char* OpName(Op op)
{
    switch (op)
    {
    case Op::Add: return "fadds";
    case Op::Sub: return "fsubs";
    case Op::Mul: return "fmuls";
    case Op::Div: return "fdivs";
    }
    return "?";
}

struct OpTallies
{
    Tally fpr;        // the FPR double after the op
    Tally store;      // stfs of the result
    Tally known;      // against the known-single form where it applied
    Tally genericMul; // fmuls: the generic form agrees with the single-multiplier form
    explicit OpTallies(Op op)
        : fpr(OpName(op)), store(OpName(op)), known(OpName(op)), genericMul(OpName(op)) {}
};

void CheckPair(Op op, bool ni, uint32_t x, uint32_t y, OpTallies& t)
{
    const double expected = OldForm(op, x, y);
    const float shadow = ShadowForm(op, x, y);
    const double widened = static_cast<double>(shadow);
    ++t.fpr.checked;
    if (Bits(widened) != Bits(expected)) t.fpr.Fail(ni, x, y, Bits(expected), Bits(widened));
    ++t.store.checked;
    const uint32_t expectedStore = LegacyNarrow(expected);
    if (Bits(shadow) != expectedStore) t.store.Fail(ni, x, y, expectedStore, Bits(shadow));
    if (!ni || (!IsSubnormalSingle(x) && !IsSubnormalSingle(y)))
    {
        ++t.known.checked;
        const double known = OldKnownSingleForm(op, x, y);
        if (Bits(known) != Bits(widened)) t.known.Fail(ni, x, y, Bits(known), Bits(widened));
    }
    if (op == Op::Mul)
    {
        ++t.genericMul.checked;
        const double generic = OldGenericMul(x, y);
        if (Bits(generic) != Bits(expected)) t.genericMul.Fail(ni, x, y, Bits(expected), Bits(generic));
    }
}

std::vector<uint32_t> StructuredOperands()
{
    std::vector<uint32_t> set;
    std::mt19937 rng(0x5EED1234u);
    const uint32_t mantissas[] = { 0u, 1u, 2u, 3u, 0x000001u, 0x000400u, 0x3FFFFFu, 0x400000u, 0x400001u,
                                   0x7FFFFEu, 0x7FFFFFu, 0x555555u, 0x2AAAAAu };
    for (uint32_t exponent = 0; exponent < 256; ++exponent)
    {
        for (uint32_t m : mantissas) set.push_back((exponent << 23) | m);
        for (int i = 0; i < 4; ++i) set.push_back((exponent << 23) | (rng() & 0x7FFFFFu));
    }
    // Around the shadow threshold 2^-100 (exponent 27), FLT_MIN (exponent 1) and the largest subnormal.
    for (uint32_t bits : { 0x0D800000u, 0x0D7FFFFFu, 0x0D800001u, 0x0DFFFFFFu, 0x0E000000u, 0x00800000u, 0x007FFFFFu,
                           0x00800001u, 0x00000001u, 0x7F800000u, 0x7F800001u, 0x7FC00000u, 0x7FC00001u, 0x7FBFFFFFu,
                           0x7FFFFFFFu, 0x00400000u, 0x3F800000u, 0x3F800001u, 0x40000000u, 0x7F7FFFFFu })
        set.push_back(bits);
    const size_t positive = set.size();
    for (size_t i = 0; i < positive; ++i) set.push_back(set[i] | 0x80000000u);
    return set;
}

uint32_t RandomOperand(std::mt19937_64& rng)
{
    const uint64_t r = rng();
    const uint32_t bits = static_cast<uint32_t>(r);
    switch ((r >> 32) & 7u)
    {
    case 0: // any exponent
        return bits;
    case 1: // subnormal
        return (bits & 0x807FFFFFu);
    case 2: // 2^-130 .. 2^-96: around the threshold and the flush range
        return (bits & 0x807FFFFFu) | (((static_cast<uint32_t>(r >> 35) % 34u) + 0u) << 23) ;
    case 3: // ordinary magnitudes, exponents 100..156
        return (bits & 0x807FFFFFu) | ((100u + static_cast<uint32_t>(r >> 35) % 57u) << 23);
    case 4: // large, near overflow
        return (bits & 0x807FFFFFu) | ((240u + static_cast<uint32_t>(r >> 35) % 15u) << 23);
    default: // same magnitude class as case 3 but a few low mantissa bits only (tie material)
        return (bits & 0x8000000Fu) | ((100u + static_cast<uint32_t>(r >> 35) % 57u) << 23);
    }
}

int Run(bool ni)
{
    MkwApplyHostNiMode(ni ? 0x4u : 0x0u);
    std::printf("== FPSCR[NI] %s (MXCSR flush bits %s)\n", ni ? "on" : "off", g_mkwHostNiActive ? "set" : "clear");
    int failures = 0;

    // Informational: whether the host conversion flushes a double below FLT_MIN under FTZ.
    {
        volatile double tiny = 0x1p-140;
        const float converted = static_cast<float>(tiny);
        std::printf("  host cvtsd2ss of 2^-140: %08X (%s)\n", Bits(converted), Bits(converted) == 0 ? "flushed" : "kept");
    }

    // Unary, all 2^32 singles: the exact widening and the store of a shadow.
    {
        Tally widen("widen"), store("store-of-shadow"), legacyWiden("widen-bits");
        for (uint64_t v = 0; v <= 0xFFFFFFFFull; ++v)
        {
            const uint32_t x = static_cast<uint32_t>(v);
            const float f = AsFloat(x);
            const double widened = PpcWidenSingleExactInline(f);
            const double reference = PpcConvertToDoubleInline(x);
            ++widen.checked;
            if (Bits(widened) != Bits(reference)) widen.Fail(ni, x, 0, Bits(reference), Bits(widened));
            ++legacyWiden.checked;
            if (Bits(widened) != PpcConvertToDoubleBitsInline(x)) legacyWiden.Fail(ni, x, 0, PpcConvertToDoubleBitsInline(x), Bits(widened));
            ++store.checked;
            const uint32_t narrowed = LegacyNarrow(reference);
            if (narrowed != x) store.Fail(ni, x, 0, x, narrowed);
        }
        for (const Tally* t : { &widen, &legacyWiden, &store })
        {
            std::printf("  %-18s %12llu checked, %llu mismatches\n", t->name, static_cast<unsigned long long>(t->checked),
                        static_cast<unsigned long long>(t->mismatches));
            failures += t->mismatches != 0;
        }
    }

    // The fused family's shadow: the plain narrowing of the helper's result equals the stfs narrowing.
    {
        Tally fused("fmadds-capture");
        std::mt19937_64 rng(0xFADD5u);
        for (int i = 0; i < 20000000; ++i)
        {
            const uint32_t x = RandomOperand(rng), y = RandomOperand(rng), z = RandomOperand(rng);
            const double result = PPC_Fmadds(PpcConvertToDoubleInline(x), PpcConvertToDoubleInline(y), PpcConvertToDoubleInline(z));
            const float captured = static_cast<float>(result);
            ++fused.checked;
            if (Bits(captured) != LegacyNarrow(result) || Bits(static_cast<double>(captured)) != Bits(result))
                fused.Fail(ni, x, y, LegacyNarrow(result), Bits(captured));
            const double msub = PPC_Fmsubs(PpcConvertToDoubleInline(x), PpcConvertToDoubleInline(y), PpcConvertToDoubleInline(z));
            const float capturedMsub = static_cast<float>(msub);
            ++fused.checked;
            if (Bits(capturedMsub) != LegacyNarrow(msub) || Bits(static_cast<double>(capturedMsub)) != Bits(msub))
                fused.Fail(ni, x, y, LegacyNarrow(msub), Bits(capturedMsub));
        }
        std::printf("  %-18s %12llu checked, %llu mismatches\n", fused.name, static_cast<unsigned long long>(fused.checked),
                    static_cast<unsigned long long>(fused.mismatches));
        failures += fused.mismatches != 0;
    }

    for (Op op : { Op::Add, Op::Sub, Op::Mul, Op::Div })
    {
        OpTallies t(op);
        // Structured set squared.
        const std::vector<uint32_t> set = StructuredOperands();
        for (uint32_t x : set)
            for (uint32_t y : set)
                CheckPair(op, ni, x, y, t);
        // Mantissa grids: products and sums of 24-bit significands with few low bits set land on ties.
        for (uint32_t ea : { 1u, 2u, 26u, 27u, 28u, 64u, 127u, 128u, 200u })
            for (uint32_t eb : { 1u, 27u, 100u, 127u, 128u, 130u, 253u })
                for (uint32_t ma = 0; ma < 256; ++ma)
                    for (uint32_t mb = 0; mb < 256; ++mb)
                    {
                        const uint32_t x = (ea << 23) | (ma << 15) | (ma & 0x1Fu);
                        const uint32_t y = (eb << 23) | (mb << 15) | ((mb * 7u) & 0x7FFu);
                        CheckPair(op, ni, x, y, t);
                        CheckPair(op, ni, x, y | 0x80000000u, t);
                    }
        // Random.
        std::mt19937_64 rng(0xC0FFEEu + static_cast<uint64_t>(op));
        for (int i = 0; i < 60000000; ++i)
            CheckPair(op, ni, RandomOperand(rng), RandomOperand(rng), t);

        std::printf("  %-6s fpr %12llu/%llu  store %12llu/%llu  known-single %12llu/%llu", OpName(op),
                    static_cast<unsigned long long>(t.fpr.checked), static_cast<unsigned long long>(t.fpr.mismatches),
                    static_cast<unsigned long long>(t.store.checked), static_cast<unsigned long long>(t.store.mismatches),
                    static_cast<unsigned long long>(t.known.checked), static_cast<unsigned long long>(t.known.mismatches));
        if (op == Op::Mul)
            std::printf("  generic %12llu/%llu", static_cast<unsigned long long>(t.genericMul.checked),
                        static_cast<unsigned long long>(t.genericMul.mismatches));
        std::printf("  (checked/mismatches)\n");
        failures += (t.fpr.mismatches | t.store.mismatches | t.known.mismatches | t.genericMul.mismatches) != 0;
    }
    return failures;
}

} // namespace

int main()
{
    int failures = Run(false);
    failures += Run(true);
    std::printf(failures == 0 ? "ALL PASS\n" : "FAILURES: %d\n", failures);
    return failures == 0 ? 0 : 1;
}
