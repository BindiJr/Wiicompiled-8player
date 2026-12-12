// Old-vs-new checks for upstream #461's single-precision forms in ppc_isa_float.h (U2: upstream's shadow singles
// replaced our float pass 2, docs/8-player/50-float-emulation.md). Adapted from our pass-2 test.
//
// The generated code now keeps, beside a known-single FPR's double, a float shadow (NaN = unknown) and runs
// fadds/fsubs/fmuls/fdivs on two known singles through PpcF<op>sSingleInline(a, b, as, bs). Each must give, bit for
// bit, what the plain double forms give:
//   lfs:    A = the exact widening of the bits x (PpcConvertToDoubleBitsInline, the reference form)
//   fadds:  static_cast<double>(PpcForceSingleValueInline(A + B)), fsubs and fdivs alike
//   fmuls:  PpcFmulsInline(A, B)
// against
//   new:    A = PpcWidenSingleBitsInline(x, as) (the lfs widening with its shadow), r = PpcF<op>sSingleInline(A, B, as, bs).
// Operands come two ways: an lfs of any bit pattern (its shadow from the widening), and a value rounded to single by
// an earlier op in the same NI mode (shadow = static_cast<float>(value), as the translator emits it).
// In both FPSCR[NI] host modes: all 2^32 singles for the widening and its shadow, a structured operand set squared,
// mantissa grids that make rounding ties, and random pairs biased to the small-magnitude range.
//
// In PlatformTests.cmake with the "exhaustive" label (ctest -L exhaustive). By hand (libc++.dll on PATH):
//   clang++ -std=c++20 -O2 -march=x86-64-v3 -fno-fast-math -ffp-contract=off -Iruntime/include
//           runtime/tests/ppc_float_upstream_single_tests.cpp -o ppc_float_upstream_single_tests.exe
#include "isa/ppc_isa_float.h"
#include "isa/ppc_isa_fpenv.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

namespace {

#if defined(__GNUC__)
#define MKW_TEST_NOINLINE __attribute__((noinline))
#else
#define MKW_TEST_NOINLINE
#endif

uint64_t Bits(double value) { return PpcBitCastToU64Inline(value); }
uint32_t Bits(float value) { return PpcBitCastToU32Inline(value); }

struct Tally
{
    const char* name;
    uint64_t checked = 0;
    uint64_t mismatches = 0;
    // Both operands NaN, results differing only in which operand's payload came out (x86 returns the first
    // source's NaN, and the compiler may commute + and *): counted apart, see NanPairDiffers.
    uint64_t nanPairPayload = 0;
    int shown = 0;
    explicit Tally(const char* n) : name(n) {}
    void Fail(bool ni, uint64_t x, uint64_t y, uint64_t expected, uint64_t got)
    {
        ++mismatches;
        if (shown++ < 6)
            std::printf("  MISMATCH %s ni=%d x=%016llX y=%016llX expected=%016llX got=%016llX\n", name, ni ? 1 : 0,
                        static_cast<unsigned long long>(x), static_cast<unsigned long long>(y),
                        static_cast<unsigned long long>(expected), static_cast<unsigned long long>(got));
    }
    int Report() const
    {
        std::printf("  %-28s %14llu checked, %llu mismatches, %llu two-NaN payload choices\n", name,
                    static_cast<unsigned long long>(checked), static_cast<unsigned long long>(mismatches),
                    static_cast<unsigned long long>(nanPairPayload));
        return mismatches != 0;
    }
};

enum class Op { Add, Sub, Mul, Div };

// An FPR operand: its double and its float shadow, as the generated code holds them.
struct Operand { double d; float s; };

MKW_TEST_NOINLINE Operand FromLfs(uint32_t x)
{
    float shadow = 0.0f;
    const double d = PpcWidenSingleBitsInline(x, shadow);
    return { d, shadow };
}

MKW_TEST_NOINLINE double Reference(Op op, double a, double b)
{
    switch (op)
    {
    case Op::Add: return static_cast<double>(PpcForceSingleValueInline(a + b));
    case Op::Sub: return static_cast<double>(PpcForceSingleValueInline(a - b));
    case Op::Mul: return PpcFmulsInline(a, b);
    case Op::Div: return static_cast<double>(PpcForceSingleValueInline(a / b));
    }
    return 0.0;
}

MKW_TEST_NOINLINE double New(Op op, const Operand& a, const Operand& b)
{
    switch (op)
    {
    case Op::Add: return PpcFaddsSingleInline(a.d, b.d, a.s, b.s);
    case Op::Sub: return PpcFsubsSingleInline(a.d, b.d, a.s, b.s);
    case Op::Mul: return PpcFmulsSingleInline(a.d, b.d, a.s, b.s);
    case Op::Div: return PpcFdivsSingleInline(a.d, b.d, a.s, b.s);
    }
    return 0.0;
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

// A value rounded to single by an earlier op in this mode: the result of `x + 0` through the reference form,
// with the shadow the translator writes for it (static_cast<float> of the rounded double).
MKW_TEST_NOINLINE Operand Rounded(uint32_t x)
{
    const double exact = PpcBitCastToDoubleInline(PpcConvertToDoubleBitsInline(x));
    const double d = static_cast<double>(PpcForceSingleValueInline(exact));
    return { d, static_cast<float>(d) };
}

// Both operands NaN and both results NaN carrying one of the two operands' payloads (quieted).
bool NanPairPayload(double a, double b, double expected, double got)
{
    if (!std::isnan(a) || !std::isnan(b) || !std::isnan(expected) || !std::isnan(got)) return false;
    const uint64_t quiet = 0x0008000000000000ull;
    const uint64_t qa = Bits(a) | quiet, qb = Bits(b) | quiet;
    const auto single = [](uint64_t v) { return Bits(static_cast<double>(static_cast<float>(PpcBitCastToDoubleInline(v)))); };
    const uint64_t e = Bits(expected), g = Bits(got);
    const auto oneOf = [&](uint64_t v) { return v == qa || v == qb || v == single(qa) || v == single(qb); };
    return oneOf(e) && oneOf(g);
}

void Check(Tally& t, bool ni, uint64_t xa, uint64_t yb, double a, double b, double expected, double got)
{
    ++t.checked;
    if (Bits(got) == Bits(expected)) return;
    if (NanPairPayload(a, b, expected, got)) { ++t.nanPairPayload; return; }
    t.Fail(ni, xa, yb, Bits(expected), Bits(got));
}

void CheckPair(Op op, bool ni, uint32_t x, uint32_t y, Tally& lfs, Tally& rounded, Tally& mixed)
{
    const double ax = PpcBitCastToDoubleInline(PpcConvertToDoubleBitsInline(x));
    const double ay = PpcBitCastToDoubleInline(PpcConvertToDoubleBitsInline(y));
    {
        Check(lfs, ni, x, y, ax, ay, Reference(op, ax, ay), New(op, FromLfs(x), FromLfs(y)));
    }
    {
        const Operand rx = Rounded(x), ry = Rounded(y);
        Check(rounded, ni, Bits(rx.d), Bits(ry.d), rx.d, ry.d, Reference(op, rx.d, ry.d), New(op, rx, ry));
    }
    {
        const Operand rx = Rounded(x);
        Check(mixed, ni, Bits(rx.d), y, rx.d, ay, Reference(op, rx.d, ay), New(op, rx, FromLfs(y)));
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
    case 0: return bits;
    case 1: return bits & 0x807FFFFFu;
    case 2: return (bits & 0x807FFFFFu) | ((static_cast<uint32_t>(r >> 35) % 34u) << 23);
    case 3: return (bits & 0x807FFFFFu) | ((100u + static_cast<uint32_t>(r >> 35) % 57u) << 23);
    case 4: return (bits & 0x807FFFFFu) | ((240u + static_cast<uint32_t>(r >> 35) % 15u) << 23);
    default: return (bits & 0x8000000Fu) | ((100u + static_cast<uint32_t>(r >> 35) % 57u) << 23);
    }
}

int Run(bool ni)
{
    MkwApplyHostNiMode(ni ? 0x4u : 0x0u);
    std::printf("== FPSCR[NI] %s (MXCSR flush bits %s)\n", ni ? "on" : "off", g_mkwHostNiActive ? "set" : "clear");
    int failures = 0;
    {
        Tally widen("lfs widening"), shadow("lfs shadow");
        for (uint64_t v = 0; v <= 0xFFFFFFFFull; ++v)
        {
            const uint32_t x = static_cast<uint32_t>(v);
            const Operand o = FromLfs(x);
            const uint64_t reference = PpcConvertToDoubleBitsInline(x);
            ++widen.checked;
            if (Bits(o.d) != reference) widen.Fail(ni, x, 0, reference, Bits(o.d));
            // The shadow is exactly the float whose widening is the double, or a NaN (unknown).
            ++shadow.checked;
            if (!std::isnan(o.s) && Bits(static_cast<double>(o.s)) != reference) shadow.Fail(ni, x, 0, reference, Bits(o.s));
            // ...and never a single subnormal (DAZ would read it as zero).
            const uint32_t m = Bits(o.s) & 0x7FFFFFFFu;
            if (!std::isnan(o.s) && m != 0 && m < 0x00800000u) shadow.Fail(ni, x, 1, 0, Bits(o.s));
        }
        failures += widen.Report() + shadow.Report();
    }
    for (Op op : { Op::Add, Op::Sub, Op::Mul, Op::Div })
    {
        char n1[40], n2[40], n3[40];
        std::snprintf(n1, sizeof n1, "%s lfs operands", OpName(op));
        std::snprintf(n2, sizeof n2, "%s rounded operands", OpName(op));
        std::snprintf(n3, sizeof n3, "%s mixed", OpName(op));
        Tally lfs(n1), rounded(n2), mixed(n3);
        const std::vector<uint32_t> set = StructuredOperands();
        for (uint32_t x : set)
            for (uint32_t y : set)
                CheckPair(op, ni, x, y, lfs, rounded, mixed);
        for (uint32_t ea : { 1u, 2u, 26u, 27u, 28u, 64u, 127u, 128u, 200u })
            for (uint32_t eb : { 1u, 27u, 100u, 127u, 128u, 130u, 253u })
                for (uint32_t ma = 0; ma < 256; ++ma)
                    for (uint32_t mb = 0; mb < 256; ++mb)
                    {
                        const uint32_t x = (ea << 23) | (ma << 15) | (ma & 0x1Fu);
                        const uint32_t y = (eb << 23) | (mb << 15) | ((mb * 7u) & 0x7FFu);
                        CheckPair(op, ni, x, y, lfs, rounded, mixed);
                        CheckPair(op, ni, x, y | 0x80000000u, lfs, rounded, mixed);
                    }
        std::mt19937_64 rng(0xC0FFEEu + static_cast<uint64_t>(op));
        for (int i = 0; i < 30000000; ++i)
            CheckPair(op, ni, RandomOperand(rng), RandomOperand(rng), lfs, rounded, mixed);
        failures += lfs.Report() + rounded.Report() + mixed.Report();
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
