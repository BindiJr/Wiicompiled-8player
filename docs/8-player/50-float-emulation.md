# 50. Float emulation in the translated code (Dec 7, 2026)

Branch `w/float-emu`. Task: make the PowerPC float and paired-single emulation that all translated game code
calls cheaper, bit for bit the same, with identical pictures and race traces. Doc 25 (step 4a) had measured 16%
of the samples of one hot function (`0x80064F30`) in float emulation; the share of the whole game thread was not
known.

> **Dec 10, 2026 (U2, branch `w/upstream-dec10b`): passes 1 and 2 below were replaced by upstream #461**
> ("faster single precision loads and arithmetic"), which does the same thing independently: a float shadow per
> known-single FPR (NaN = unknown, so a subnormal `lfs` value never reaches the float ops), single ops in float with
> a two-compare result check, and an `lfs` widening with a cold exact path. Later upstream PRs (#463, #464) build on
> it, so keeping ours would have meant re-merging it every time (user: option A). Their helpers pass our exhaustive
> old-vs-new bit test, adapted (`runtime/tests/ppc_float_upstream_single_tests.cpp`): 0 mismatches over all 2^32 lfs
> patterns and 1.4 billion operand checks per FPSCR[NI] mode, except one class it counts apart: fadds/fmuls of two NaN
> operands return the other operand's payload (1,657 / 1,662 pairs per operand kind). x86 returns the first source's NaN
> and the compiler may commute + and *, so the old generic form is exposed the same way (and neither matches the
> PowerPC, which returns frA's). The kill switches
> `MKW_FLOAT_FAST_PATHS` and `--no-shadow-singles` are gone with our code. What follows is the history.

## Result in short

- **Float emulation is 10% of the busy game thread** at 8 screens (M8 race), so the 5% bar for going ahead is
  cleared. Another 5.6% is the paired-single loads and stores (`ppc_isa_quantized.h`, outside this task).
- **Two bit-exact fast paths** in [ppc_isa_float.h](../../runtime/include/isa/ppc_isa_float.h):
  1. `lfs` (single load) widening returns a double instead of bits, which removes two register-file crossings
     (vector to integer and back) from every single-float load.
  2. Single rounding (`fadds`, `fsubs`, `fmuls`, `fdivs`, `frsp`) checks its rare case with one double compare on
     the input, beside the conversion, instead of moving the result to an integer register to test its bits.
- **Checks:** exhaustive and large randomized old-vs-new tests (all 2^32 singles; 5.46 billion doubles per mode,
  rounding ties included; both FPSCR[NI] modes): 0 mismatches. Visual-Check: all 7 frames identical. Race traces
  (`MKW_RACE_DETERMINISTIC=1 MKW_RACE_TRACE=1`): identical over all 80 seconds, all 12 racers. M8: PASS.
- **Gain: not shown yet.** In the daytime sampler comparison the share of the two helpers fell (lfs path 4.6% to
  3.1% of busy samples, single rounding 3.5% to 3.3%), but the float header as a whole stayed at 10%: part of the
  time moved to the next instructions. Only the night A/B below can say whether frames got faster. Expect a small
  gain at best (well under 0.3 ms per frame), not the large one doc 25 hoped for.
- **A 3-line change outside this task's files** (`memory_access.h`, `memory.cpp`, approved by the conductor) makes
  the `lfs` callers use fast path 1.

## Step 1: the measurement

**Method.** The sampler (`MKW_PERF_SAMPLE`, doc 17) can't see this cost as functions: the float helpers are
inlined into the translated functions. So:
- A temporary sampler option, `MKW_PERF_SAMPLE_RIPFILE=<path>`, writes every sample's instruction address
  (exe-relative) per 30 s window. Not committed (it is `perf_sampler.cpp`, outside this task); the patch is in the
  shared notes folder (`float-emu/sampler-ripfile.patch`).
- A measurement build with `-gline-tables-only` added to the compile flags (PGO + thin LTO as usual; line tables
  don't change the code). Each sample address then resolves with `llvm-symbolizer --inlining` to its whole chain
  of inlined functions, so a sample inside `PpcForceSingleValueInline` inlined into `func_80085A10` is counted for
  the helper.
- A sample counts as float emulation when any frame of its chain is in `ppc_isa_float.h` or `ppc_isa_fpenv.h`.
  Scripts: `float-emu/float_share.py`, `chainshare.py` in the notes folder.

**Run.** M8 headless race (`MKW_BOOT_SECTION=23`, 8 screens, `--race-players=4 --race-cpu`), sampler at ~650 Hz,
three 30 s game-thread windows in the race, build of `2886e00`. Game busy ~9.4 ms per frame.

| Where the busy game-thread samples are | Share |
|---|---|
| Float emulation (`ppc_isa_float.h` / `ppc_isa_fpenv.h` in the chain) | **10.4%** |
| Paired-single loads and stores (`ppc_isa_quantized.h`) | 5.6% |
| Float loads and stores' own code (`FlatReadFloat32` and kin, `memory_access.h`) | 3.2% |
| Everything else | 78% |

Busy = all samples minus those waiting in the OS. Inside the float share (innermost float function):

| Helper | Share of busy | What it is |
|---|---|---|
| `PpcForceSingleValueInline` | 3.5% | rounding a double result to single (every `fadds`/`fsubs`/`fmuls`/`fdivs`/`frsp`) |
| `PpcConvertToDoubleBitsInline` (+ its bit casts) | ~3.1% | `lfs`: widening a loaded single to the double an FPR holds |
| `PpcConvertToSingleFTZInline` | 0.3% | single paired-single stores |
| `PpcApproximateReciprocal*` (`frsqrte`, `fres`) | 0.4% | estimate tables |
| `MkwGetHostFpControl` / `MkwApplyHostNiMode` | 0.3% | MXCSR reads on guest thread switches (`SwitchToThread`) |
| the paired-single arithmetic itself (`ps_madd`, `ps_mul`, ...) | ~1% | already plain SSE/FMA on x86 |
| the rest | ~1.5% | |

What it says: on x86 the paired-single arithmetic is already cheap (no NaN resolution: that's only on AArch64).
What costs is the conversion work around single precision: FPRs hold doubles, so every single op rounds to single
and back, and every `lfs` widens.

**Instruction level** (`mnem.py`: the instruction at each sample address and the one before):
- `PpcForceSingleValueInline`: 63% of its samples sit on its range check (`vmovd` to an integer register, `and`,
  `dec`, `cmp`, `jbe`), 33% on the conversion itself (`vcvtsd2ss`, waiting for the arithmetic before it).
- `lfs`: the widening came out as `vmovd` + `vcvtss2sd` + `vmovq xmm->gpr` + `vmovq gpr->xmm`. The fast and slow
  arms (the slow one handles denormals and NaN/infinity) returned bits, so clang merged them in an integer
  register, and every load paid two extra crossings between the vector and integer register files.

## Step 2: the fast paths

Both are in `ppc_isa_float.h`; `MKW_FLOAT_FAST_PATHS` (see the kill switch) selects them.

**1. `PpcConvertToDoubleInline(uint32_t)`**: the `lfs` widening as a double. Same test, same two arms, but both
arms return a double, so the merge stays in a vector register: `movbe`, the integer class test, `vmovd`,
`vcvtss2sd` straight into the destination register. In `func_80085A10` the `vmovq` crossings in its first 1 KB of
code went from 9 to 0. `PpcConvertToDoubleBitsInline` stays (reference form, other users), now built from the same
two pieces (`PpcSingleWidensOnHostInline`, `PpcConvertToDoubleBitsSlowInline`).

Wrapping the new function inside the bits form does not work: clang pulls the bit cast into the merge and the
integer merge comes back (checked in the generated assembly). So the three callers that want a double must call
the new function:

| File | Line | Change |
|---|---|---|
| `runtime/include/guest_abi/memory_access.h` | `ReadResolvedFloat32` | `return PpcConvertToDoubleInline(bits);` |
| `runtime/include/guest_abi/memory_access.h` | `FlatReadFloat32` | `return PpcConvertToDoubleInline(FlatRead32(address));` |
| `runtime/src/memory.cpp` | `ReadResolvedFallbackFloat32` | `return PpcConvertToDoubleInline(Memory::Read32(addr));` |

These files are outside this task's files; the conductor approved the change (Dec 7). The call sites are behind
the same kill switch: with `MKW_FLOAT_FAST_PATHS=0`, `PpcConvertToDoubleInline` is the old bit-cast form.

**2. Single rounding, range check on the input.** `PpcForceSingleValueSlowInline` (the masked conversion that
models the NI flush) is exact for every input; the plain `static_cast<float>` differs from it only when the result
is a single subnormal or ±FLT_MIN. The old form converted first and tested the result's bits. The new form tests
the input: slow when `0 < |value| < 2^-126 * (1 + 2^-22)` (FLT_MIN plus two float ulps, a superset of the inputs
that can round to a subnormal or FLT_MIN in any rounding mode). `vandpd`, `vucomisd`, `ja`, independent of the
conversion; the zero test is nested so the usual case is one compare and branch. NaN fails the compare and
converts as before; a double subnormal that DAZ reads as zero converts to the same ±0 the flush gives.

The known-single forms (`PpcKnownSingleArithmeticInline`) keep their bit test: their result is already a float,
and those are a fifth of the rounding sites.

**Kill switch.** `MKW_FLOAT_FAST_PATHS` is a compile-time switch (default 1). `0` builds the reference forms
exactly as before. No runtime `MKW_*` switch: a check of a global before every `lfs` and single op would cost
about what the fast paths save. To build without them, add `-DMKW_FLOAT_FAST_PATHS=0` to the compile flags (in a
work folder's copy of `LocalBuild.ps1`, the `$pgoFlags` line).

## Checks

**Old vs new, bit for bit** ([ppc_float_fast_path_tests.cpp](../../runtime/tests/ppc_float_fast_path_tests.cpp),
built by hand, not registered in `PlatformTests.cmake`, which is outside this task):

| What | Inputs | NI off | NI on |
|---|---|---|---|
| `lfs` widening: new double form vs the bits form vs a verbatim copy of the pre-change function (and vs the integer widening for denormals, Inf, NaN) | all 2^32 single bit patterns, out-of-line and inlined | 0 mismatches | 0 mismatches |
| single rounding: new vs a verbatim copy of the pre-change function | every single widened (2^32); every double exponent from 2^-160 to 2^-120 x the top 16 mantissa bits x 31 low-bit patterns at, around and between float rounding ties (subnormal ties included), both signs; 10^9 random double bit patterns; named edge values | 0 of 5,461,559,831 | 0 of 5,461,559,831 |

Also passes with `-DMKW_FLOAT_FAST_PATHS=0`. Build and run:

```powershell
clang++ -std=c++20 -O2 -march=x86-64-v3 -fno-fast-math -ffp-contract=off -Iruntime/include runtime/tests/ppc_float_fast_path_tests.cpp -o ppc_float_fast_path_tests.exe
```

(clang++ from `Toolkit\llvm-mingw\bin`; the exe needs `libc++.dll` on the path, e.g. a game folder. About 2.5
minutes.)

**In the game** (base: build of `2886e00`; new: `w/float-emu` plus the 3-line change; both PGO + thin LTO with the
temporary sampler option, which is idle unless switched on):
- Visual-Check (8p, 7 frames, deterministic race): **all identical** (max channel difference 0).
- Race traces from the same two runs (`MKW_RACE_TRACE=1`): **identical**, 80 lines, all 12 racers' places and
  progress every second.
- `Pre-Playtest-Check -Only M8` on the new build: **PASS** (55 s).

## Step 3: daytime sampler comparison (shares)

Same M8 sampler run on both builds, the two clean race windows each (the new build's first window was disturbed
by first-run shader compiles in a fresh folder). Shares of busy game-thread samples, chain counted:

| | base | new |
|---|---|---|
| `lfs` widening (any frame) | 3.08% | 2.61% |
| `lfs` incl. `FlatReadFloat32` / `ReadResolvedFloat32` | 4.61% | 3.12% |
| single rounding (`PpcForceSingleValue*`) | 3.51% | 3.27% |
| float header, any frame | 10.01% | 10.07% |

Reading: the helpers' own samples fell, but not the float header's total; the stalls partly moved to the
instructions that consume the results (a sampler counts the instruction that waits, not the one that is slow).
The sampler cannot settle this; frame times from the night run can. Daytime frame times were not compared (out of
scope, and the machine was shared by other sessions' builds).

## Night A/B (to run in a quiet window)

Two clean builds, no sampler patch, no line tables, both PGO + thin LTO, are ready (portable folders):
`FloatEmuBenchBase` (`2886e00`) and `FloatEmuBenchNew` (`w/float-emu` with the 3-line change; same code as the branch head), in
`%LOCALAPPDATA%\Programs\WiiCompiled`. Then, 8 screens at 60 fps, alternating, 4 runs each:

```powershell
.\Launcher\Bench-Race.ps1 -Exe "$env:LOCALAPPDATA\Programs\WiiCompiled\FloatEmuBenchBase\WiiCompiled.exe" -Configs ([ordered]@{ base = @{}; float = @{ EXE = "$env:LOCALAPPDATA\Programs\WiiCompiled\FloatEmuBenchNew\WiiCompiled.exe" } }) -Runs 4
```

Caveat: `Bench-Race.ps1` finds 0 windows on the current runtime (its regex expects the waits inside the
"per frame" line; `perf_stats.cpp` now prints them on a separate "waits/frame" line; fifo-pipe worker's note), so
until that's fixed, read "game busy" from the run logs by hand. Expected effect: game busy down by 0 to ~0.3 ms;
anything within ±0.25 ms is noise (doc 28).

## Not done, ideas for later

- **Paired-single loads and stores, 5.6%** (`ppc_isa_quantized.h`, not this task's file): the biggest float-side
  item left. `PpcStorePairPsqFloatBitsLanesInline` 1.4%, `PpcPsqSwapPairBytesInline` 1.1%,
  `PpcLoadPairPsqFloatBitsLanesInline` 0.6%. Worth the same instruction-level look (byte swaps of two lanes
  could be one `vpshufb`; check for register-file crossings).
- **Single stores** (`ConvertPpcDoubleToSingleBits`, `memory_access.h`): an integer narrowing after a
  `vmovq`; for a value that is a rounded single the known-single form already exists. With fast path 1, clang can
  now see that an `lfs` result is a widened float, so `lfs` → `stfs` copies may fold too; not checked.
- **`lfs` operands in single ops:** about 10,000 `fsubs`/`fadds` sites round a double result of two `lfs` values
  (`PpcForceSingleValueInline(f1.d - f2.d)`). They can't use float arithmetic directly, since DAZ would flush a
  denormal operand that the double form keeps. A translator-side "known not denormal" fact would be needed.
- **Translator:** register pressure in very large functions (doc 25: 10% host spills in `0x80064F30`) and the
  call-boundary register traffic remain the structural levers; they are outside this task.
- **MXCSR reads on thread switches** (0.3%): `SwitchToThread` reads MXCSR (`stmxcsr`) each switch; the mirrored
  NI flag could stand in for it (`ppc_isa_fpenv.h`, outside this task).

## Second pass: shadow singles (Dec 7, 2026, branch `w/float-emu2`)

The user asked for a further crack at bit-identical savings in the translator's output, on top of the first pass.

**What costs.** The first pass left the structural cost in place: an FPR holds a double, so every `lfs` widens
(cvtss2sd plus a class test), every single op rounds its double result to single and widens it back (cvtsd2ss,
cvtss2sd), and every `stfs` narrows again. In the matrix code that dominates the game thread (`func_80085A10`,
`PSMTXConcat` and friends: lfs, fmuls, fadds, stfs) that is two conversions per op and one per load and store, all
on the dependency chain.

**The change: shadow singles.** The translator already proves which FPRs hold an exact single at each point
(`KnownSingleFpr.cs`: an `lfs` result, a single-precision result, `frsp`, or a move/sign op of one; a forward
must-analysis over the CFG, cleared at calls, FPSCR writes and joins that disagree). Beside each resident FPR local
`fN` the generated body now declares a float local `fsN`. Every definition that makes `fN` known single also
writes `fsN` with the float `fN.d` is the exact widening of; the double is still written at every definition, so
every other reader (double ops, `stfd`, compares, calls, the context write-back) is unchanged, and clang drops the
widening where nothing reads it. Consumers:

- `fadds`/`fsubs`/`fmuls`/`fdivs` with both operands known single run in float on the shadows:
  `fsN = PpcShadowFaddsInline(fsA, fsB); fN.d = static_cast<double>(fsN);`
- `stfs` of a known single stores the shadow's bits: `FlatWriteSingle(addr, fsN)` (and the Ram, resolved and
  stack forms).
- `lfs`: `fsN = FlatReadSingle(addr); fN.d = PpcWidenSingleExactInline(fsN);` (the widening is the first pass's
  `PpcConvertToDoubleInline`, now only computed when the double is actually read).
- Single ops with an unknown operand keep the double forms but define the shadow from the float they rounded
  (`PpcFmulsToSingleInline` and kin, `PpcForceSingleValueInline(a + b)` directly), so the next op can be in float.

`PpcShadow*Inline` (ppc_isa_float.h): the float op, then `|result| >= 2^-100` (one compare and branch, false for
NaN too) or, for `fdivs`, also finite; anything else recomputes with the double form on the exactly widened
operands, which is what the generated code ran before. Why this is exact for every input is written above the
helpers: for normal, zero, infinite and NaN operands the float op and the double-then-single rounding agree
(53 >= 2 * 24 + 2; a single NaN operand is quieted with its payload either way); a single subnormal operand under
FPSCR[NI] (host DAZ) is read as zero by the float op but not by the double form, and every case where that changes
the rounded result produces a result below 2^-100, zero, infinite or NaN, which the test sends to the slow path.
The runtime never leaves round-to-nearest (FPSCR[RN] is not modelled), which the sum argument relies on.

**Kill switch.** `--no-shadow-singles` on the translate commands (`translate-recursive`, `translate-mod`): add it
to the translator arguments in a work folder's copy of `LocalBuild.ps1` and the whole game is regenerated with
the double forms. A command-line option rather than an environment variable, so the build's step provenance
records it (a changed option re-runs the translate step). The runtime helpers stay in the header either way.

**Reach** (sites in the regenerated base game):

| Form | Before | After |
|---|---|---|
| single ops in float (`PpcShadow*`) | 0 | 32,446 (fadds 8,876, fsubs 6,811, fmuls 15,048, fdivs 1,711) |
| single ops keeping a double form | 36,138 (18,524 `PpcForceSingleValueInline`, 15,090 single-multiplier fmuls, 2,524 generic fmuls) | 10,268 (5,965 rounding sites, 1,782 single-multiplier, 2,521 generic) |
| `lfs` as a float (`FlatReadSingle`, `ReadResolvedSingle`) | 0 | 77,745 |
| `stfs` as bits (`*WriteSingle`) | 0 | 45,041 of 56,989 (the rest: unknown values) |

**Checks.**
- Old-vs-new, bit for bit ([ppc_float_shadow_single_tests.cpp](../../runtime/tests/ppc_float_shadow_single_tests.cpp),
  built by hand like the first pass's test): both FPSCR[NI] host modes; all 2^32 singles for the exact widening
  (against `PpcConvertToDoubleInline` and the bits form) and for the store of a shadow (the stfs narrowing of the
  widened double gives the float's bits back); 40 M random triples for the fused family's shadow capture; per op
  144,715,072 operand pairs (every exponent with mantissa edges and random mantissas, both signs, zeros, denormals,
  infinities, NaNs, the values around 2^-100 and FLT_MIN; mantissa grids that land on rounding ties; 60 M random
  pairs biased to the small-magnitude range) against the double form the generated code used, against the stfs
  narrowing of that result, against the first pass's known-single form where it applied, and (fmuls) against the
  generic form. **0 mismatches, 1.2 billion checks.**
- The test caught one real bug on the way: with the bits read through a plain bit cast, LLVM rewrote the
  widening's exponent test into a floating-point class test (`llvm.is.fpclass`), which under DAZ reads a subnormal
  as zero, so every subnormal `lfs` value widened to 0.0 in NI mode. `PpcSingleBitsOpaqueInline` moves the bits
  with an opaque `movd`.
- The host does flush on `cvtsd2ss` under FTZ (the test prints it: 2^-140 converts to 0 with the flush bits set),
  contrary to an older comment in the header; nothing in either pass depends on it, since every tiny result takes
  the software path.
- Translator unit tests: the known-single suite extended with the shadow forms (shapes for loads, each op, sign ops,
  moves, resolved and stack forms, joins and calls); the suites asserting the double forms run with the shadows
  off. 1113 pass; `RepositoryWrapperNativesCallThroughToTheNextTranslation` fails on the base branch as well
  (`Kart_BRRESHandle_ct_80576b3c` in `detail_culling.part.h` never calls `MKW_GUEST_NEXT`; not this task).
- In the game (build `FloatEmu2Test`, PGO + thin LTO, the new translator; base `FloatEmuBenchNew`, the
  `w/float-emu` head): race traces (`MKW_RACE_DETERMINISTIC=1 MKW_RACE_TRACE=1`, 80 s, all 12 racers' places and
  progress every second) **identical, 80 lines, 0 differences**; Visual-Check (8p, 7 frames) **all identical**
  (max channel difference 0); `Pre-Playtest-Check -Only M8` **PASS** (55 s); all three repeated on the final build (with the zero rule) with
  the same results. The executable is 4.5 MB smaller (71.2 MB from 75.7 MB): fewer conversions and fewer slow-path
  copies.

**Result (daytime sampler, Dec 7 evening).** Same M8 sampler run on both measurement builds (line tables and
the ripfile patch; base `FloatEmuNew` = the `w/float-emu` head, new `FloatEmu2Measure` = this branch), back to
back, the two clean 30 s race windows each, chain counted. Shares of busy game-thread samples:

| | base | shadow singles |
|---|---|---|
| float header (`ppc_isa_float.h` / `ppc_isa_fpenv.h`, any frame) | 10.3% | 10.3% |
| of which single rounding (`PpcForceSingleValue*`) | 3.44% | 1.68% |
| of which the lfs widening (`PpcConvertToDouble*`, `PpcSingleWidensOnHost`) | 2.31% | 1.96% |
| of which the shadow checks (`PpcShadowSingleResultIsFast`, `PpcShadowZeroResultIsFast`, `PpcSingleBitsOpaque`) | - | 1.50% |
| of which the float ops themselves (`PpcShadowF*Inline`) | - | 0.6% |
| of which `PpcBitCastToFloatInline` (the lfs load's result, waiting on the load) | - | 0.81% |
| float loads' and stores' own code (`FlatReadFloat32`, `FlatWriteFloat32`, ...) | 3.2% | 1.7% |
| quantized loads and stores | 5.7% | 6.3% |
| `memory_access.h` innermost | 14.8% | 14.3% |

Reading: the conversions are gone where expected (single rounding halved, the float load/store helpers halved,
the executable 4.5 MB smaller), but the float header's total share did not move: the range checks that make the
float ops exact cost about what the conversions did (3 uops against 2, with 8 cycles less latency), and part of
the load latency that used to land on the widening now lands on the first instruction that uses the loaded float.
Game busy per frame in the two runs (sampler attached, so inflated): base 8.1-9.3 ms, new 8.0-9.7 ms in the
steady windows, within the +-0.25 ms noise of a daytime run. **Whether frames get faster can only be decided by
the night A/B below.** A first round without the zero rule had 0.6% of the game thread in the shadow slow paths
(exact zero results are common in matrix code), so an exact +-0 result is now fast when no operand is a subnormal;
its two bit tests are the 0.69% `PpcShadowZeroResultIsFast` above.

Why the checks cannot be dropped: the game sets FPSCR[NI] (`mtfsb1 29` at two sites in the translated code), so
the host runs with DAZ, and a single subnormal loaded by `lfs` is read as zero by a float op but not by the double
form. With NI off no check would be needed at all (the float op is exact for every input then).

**Night A/B** (8 screens, 60 fps, alternating; `FloatEmu2Test` is the clean build of this branch, PGO + thin LTO,
no sampler patch, no line tables; the base is the first pass's `FloatEmuBenchNew`):

```powershell
.\Launcher\Bench-Race.ps1 -Exe "$env:LOCALAPPDATA\Programs\WiiCompiled\FloatEmuBenchNew\WiiCompiled.exe" -Configs ([ordered]@{ base = @{}; shadow = @{ EXE = "$env:LOCALAPPDATA\Programs\WiiCompiled\FloatEmu2Test\WiiCompiled.exe" } }) -Runs 4
```

(Same `Bench-Race.ps1` caveat as above: read "game busy" from the run logs by hand until its window parsing is
fixed.) Expected effect: 0 to ~0.3 ms of game busy; anything within +-0.25 ms is noise.

**What is left in this area** (not done): the quantized pair loads and stores (6%: `PpcStorePairPsqFloatBitsLanes`
1.7%, `PpcPsqSwapPairBytes` 1.1%, the load lanes 0.7%; the instruction mix shows five broadcast constants per
store and the samples landing on the load's first consumer, so a rewrite with fewer constants might give ~0.5%);
the double write-back of shadowed FPRs at function exit (the exact widening still runs for every FPR a function
reports as written, since callers may read it from the context); `PsFromScalar` / FIFO float stores of shadowed
values (they narrow through `cvtsd2ss`, which flushes under FTZ, so the shadow's bits are not always what they
store). Each would need the same exhaustive exactness work.

**Mods.** Nothing here assumes the stock game's data or code. The known-single facts are derived from the
instructions the translator is given (a re-translated modded executable gets its own), every fast path is exact
for every bit pattern (the exhaustive tests above include denormals, NaNs with payloads, infinities and the
rounding ties custom data could contain), and quantized loads and stores (`psq_l`/`psq_st`, the GQR formats and
scales) are untouched by this pass. The first pass's assumptions are the same: bit-exact for all 2^32 singles and
the sampled doubles, no data assumptions.

## Translator: the next win (Dec 9, 2026, branch `w/translator-next`)

With 12 screens at 12.6 ms of game busy, the conductor asked for the next translator-level speedup, bit-exact,
choosing among (a) host stack spills / register pressure, (b) guest registers kept in host locals across calls
(the `ctx` traffic), and (c) fewer byte swaps on guest memory.

**Measurement.** A build of main `7e0ec3a9` with line tables and the ripfile sampler patch (as in step 1), one
headless boot race each at 8 screens and at 12 screens (`MKW_TWELVE_VIEW=1`), 3 x 30 s windows, game thread.
Each sample is matched to the instruction before it (a sample lands just after the slow instruction, doc 25)
and classified (`classify.py` in the conductor's session notes, folder `translator-next`): a host stack
operand (`[rsp+..]`) is a spill; a generated source line with `ctx->` is context traffic; `movbe`/`bswap` is
byte-swapped memory; the inlined header decides float, quantized and memory helpers. Shares of busy game-thread
samples, **translated code only** (outermost frame a `func_*`; the runtime is the other ~36%):

| Item | 8 screens | 12 screens | Notes |
|---|---|---|---|
| (a) host stack spills | 3.9% | 3.8% | spread thin: the top translated function has 0.33% |
| (b) `ctx` loads and stores | 5.7% | 6.1% | already dirty-tracked (`RegisterResidency`): what is left is the flush before and the reload after a real call |
| (c) byte-swapped guest memory (`movbe`/`bswap`) | 6.5% | 6.9% | the samples are the loads' latency; the swap itself is a cycle |
| float emulation (passes 1 and 2) | 10.6% | 9.7% | |
| quantized loads and stores | 5.7% | 5.7% | |
| **indirect call dispatch (`dispatch.h`)** | **5.1%** (7.0% with the runtime's own) | 5.0% | `FindRawByAddressPtr` 1.9%, `TryDispatchUnguardedRawCpuTarget` 1.0% |
| condition-register fields (`SetCRResident`, `SetCRFloatResident`) | 4.1% | 4.3% | the compare's operands' latency lands here too |

None of (a)-(c) has a concentrated, removable part: spills have no hot spot to attack, the remaining context
traffic is what calls need, and a byte swap cannot be dropped from a load whose value is used (only copies and
compares with constants could skip it, a small subset). The clearest removable cost is the **indirect call
lookup**: every `bctrl`/`bctr` (13,078 sites) hashes the target and loads a slot of a table sized for the whole
program (a cache miss), then the record.

**The change: indirect call site inline caches.** Each generated `bctrl`/`bctr` site declares a block-scoped
`static IndirectCallSiteCache indirect_site;` (constant-initialized, no guard) and calls
`InvokeIndirectCpuCached` / `InvokeIndirectJumpCached` (`runtime/include/guest_abi/dispatch.h`). The site keeps a
pointer to the last record it dispatched through the unguarded fast path; when the target matches, it calls the
record's entry with the same steps as `TryDispatchUnguardedRawCpuTarget` (same execution-address scope, same
context check), skipping the hash table. A miss runs the old path and refills the site. Why this is exact: the raw
dispatch table is built once in `TranslatedFunctionRegistry::Finalize` and never changes afterwards, records are
immutable, and only records that passed the unguarded checks (entry set, no GPR/FPR guard) are cached, so a hit
calls exactly the function the table lookup would have called. Targets with runtime call options are not in the
table, so they never enter a cache. **Kill switch:** `--no-indirect-call-cache` on `translate-recursive` /
`translate-mod` (a translator option, like `--no-shadow-singles`; the build provenance records it).

**Checks.**
- Translator tests: 1129 pass (3 new in `IndirectCallCacheCodeGenTests.cs`: one cache per site, the plain
  invokers with the option off, both forms otherwise the same; 4 existing tests now look for the cached call).
- `Test-SimDiff` on base (`7e0ec3a9`) and new: both PASS. Base against new: `off` byte-identical (6,430
  ticks); `on2` identical except the last, cut-off line; `on` has every racer's state identical on every tick, but
  the draws of generator `80864D50` (not a race generator; it is the one that differs between 8-view on and off)
  move between ticks. The base build does the same against itself (its `on` and `on2` differ on 44 lines, at the
  same ticks), so this is run-to-run variation already on main, not this change.
- Visual-Check: not identical, and not because of this change: in these runs **the base build did not repeat its
  own pictures** (base against base: all 7 frames differ, 3 to 2,870 pixels; new against new: 3 to 908; base
  against new: 292 to 2,961, the same range). These runs overlapped other sessions' builds and test games, and the
  `w/twelve-m1` merge reported 7/7 on a quiet machine, so the variation may depend on load (it also shows in the
  `80864D50` draws above). Not investigated here; to settle it, Visual-Check base against base on a quiet machine.
- `Pre-Playtest-Check -Only M8,B8` on the new build: PASS.

**Timing (night of Dec 10, 01:00-01:22, quiet machine, all 8 runs clean).** One warm-up per build, then 4
alternating pairs (headless 8-screen 60 fps boot races, Bench-Race's environment, 110 s, 25 race windows each), game
busy per frame, median / mean of the windows:

| Pair | base `7e0ec3a9` | indirect call caches | difference (median / mean) |
|---|---|---|---|
| 1 | 8.79 / 8.81 | 8.60 / 8.60 | -0.19 / -0.21 |
| 2 | 8.77 / 8.76 | 8.68 / 8.65 | -0.09 / -0.11 |
| 3 | 8.61 / 8.67 | 8.61 / 8.62 | 0.00 / -0.05 |
| 4 | 8.68 / 8.70 | 8.65 / 8.59 | -0.03 / -0.11 |
| **all** | 8.71 / 8.74 | 8.64 / 8.62 | **-0.08 / -0.12** |

Faster or equal in every pair (by the mean, faster in all four), about 0.1 ms of game busy at 8 screens, inside
the ~0.15 ms the lookup's share allowed. That passes the 0.05 ms small-win rule. The builds and the pair script
(`D:\mariokart_8_player\translator-next-ws\pair.ps1`: one shader warm-up per build, then alternating races,
a run that overlaps a build or another game marked DISTURBED) for a repeat:

```powershell
& D:\mariokart_8_player\translator-next-ws\pair.ps1 -Base TranslatorNextBase -New TranslatorNextNew -Pairs 4
```

Upper bound for comparison: the lookup's share, about 1.9% of game busy (~0.15 ms at 8 screens).

## Files

- `runtime/include/isa/ppc_isa_float.h`: the two fast paths, `MKW_FLOAT_FAST_PATHS`.
- `runtime/tests/ppc_float_fast_path_tests.cpp`: the old-vs-new tests.
- With the conductor's OK: `runtime/include/guest_abi/memory_access.h` (2 lines), `runtime/src/memory.cpp`
  (1 line): the `lfs` callers.
- No translator change and no `env_switches.cpp` row were needed.

Second pass (`w/float-emu2`):
- `runtime/include/isa/ppc_isa_float.h`: the shadow-single helpers (`PpcShadow*Inline`, `PpcWidenSingleExactInline`,
  `PpcSingleBitsOpaqueInline`, the `*ToSingleInline` forms).
- `runtime/include/guest_abi/memory_access.h`: `FlatReadSingle`, `ReadResolvedSingle`, `FlatWriteSingle`,
  `FlatWriteRamSingle`, `WriteResolvedSingle` (conductor's OK for the float store path).
- `translator/src/Translator.Core/CodeGen/CxxLinearCodeGenerator.KnownSingleFpr.cs` (the shadow plumbing),
  `.EmitInstruction.cs`, `.Inlines.cs`, `.RegisterResidency.cs`; `Translator.Cli/Program.cs` (`--no-shadow-singles`).
- `runtime/tests/ppc_float_shadow_single_tests.cpp`; `translator/tests/Translator.Tests/KnownSingleFprCodeGenTests.cs`,
  `ShadowSinglesTestScope.cs`.
