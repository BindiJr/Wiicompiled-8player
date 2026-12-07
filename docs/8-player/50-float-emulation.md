# 50. Float emulation in the translated code (Dec 7, 2026)

Branch `w/float-emu`. Task: make the PowerPC float and paired-single emulation that all translated game code
calls cheaper, bit for bit the same, with identical pictures and race traces. Doc 25 (step 4a) had measured 16%
of the samples of one hot function (`0x80064F30`) in float emulation; the share of the whole game thread was not
known.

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

## Files

- `runtime/include/isa/ppc_isa_float.h`: the two fast paths, `MKW_FLOAT_FAST_PATHS`.
- `runtime/tests/ppc_float_fast_path_tests.cpp`: the old-vs-new tests.
- With the conductor's OK: `runtime/include/guest_abi/memory_access.h` (2 lines), `runtime/src/memory.cpp`
  (1 line): the `lfs` callers.
- No translator change and no `env_switches.cpp` row were needed.
