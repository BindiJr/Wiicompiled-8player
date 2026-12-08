# 52, Results: the three cheap experiments (Dec 7, 2026, branch `w/perf-cheap`)

Results for section 1 of doc 52 (`52-performance-next.md`, which was not committed when this branch was cut;
fold this file into it as its "Results" section). None of the three changes the product: one was already
in, one is parked, one showed no win.

| # | Experiment | Outcome |
|---|---|---|
| E1 | x86-64-v3 build | **Already in the product.** Nothing built. |
| E2 | Large pages for guest memory | **Parked by the user.** Nothing edited. |
| E3 | Hot functions first in the exe | **No win seen.** Not kept. |

## E1: the build is already x86-64-v3

- `Launcher/LocalBuild.ps1` builds everything, translated code included, with `-march=x86-64-v3`
  (`MKW_X86_CPU_PROFILE`, `runtime/cmake/RuntimeLibrary.cmake`) and falls back to `v2` on a CPU without it. The
  exe has its own start-up CPU check (`runtime/src/host_cpu_baseline.cpp`, built for the plain baseline).
- Checked in the Dec 7 exe by disassembling it: 452,000 `MOVBE` and 71,000 BMI-family instructions inside
  translated functions (53,000 plain `BSWAP` remain).
- All 89 translated compile lines carry `-ffp-contract=off`.
- The exe does contain fused multiply-adds in translated code (2,164 instructions). They are deliberate: the
  PowerPC's own fused instructions (`fmadd`, `ps_madd` and relatives) are emulated with `std::fma` and
  `_mm_fmadd_ps` in `runtime/include/isa/ppc_isa_float.h`. The compiler is not contracting anything.
- What v3 buys over v2 was not measured (the conductor asked for no A/B).

## E2: large pages (parked)

Not built. What was found before it was parked:

- The Windows account does not hold the "Lock pages in memory" right (`whoami /priv` lists no
  `SeLockMemoryPrivilege`). Without it large pages cannot be allocated, so nothing could be tested on this PC.
  Granting it is a security setting for the user to change (Local Security Policy, then sign out and in).
- Guest RAM is section-backed views inside a fixed 4 GiB reservation (`runtime/src/guest_flat_memory.cpp`,
  regions from `memory.cpp`). It relies on 4 KiB page protection: the executable-write guard protects single
  code pages, and deferred EFB ranges are protected at run time. A large page can only be protected whole, so
  only 2 MiB chunks without any guarded range could be large, and the EFB ranges are not known up front.
- So this is a design job, not a cheap experiment.

## E3: hot functions first (no win)

**What the linker already does.** With PGO and thin LTO, lld sorts functions by the profile's call graph on
its own. In the base exe, 64% of the sampled time of the three busy runtime threads (game thread, GX worker,
FIFO processor) already sits in the first 2 MiB of the 55 MiB of code, and 73% in the first 4 MiB. The rest is
spread out (7% around 18 MiB, 4% around 50 MiB).

**What was tried.** One sampler run (`MKW_PERF_SAMPLE=1`, 60 s window, `MKW_PERF_SAMPLE_TOP=6000`,
`MKW_PERF_SAMPLE_THREAD=Aurora FIFO`) gave 1,845 functions with at least one sample. They were written to an
order file, hottest first, and passed to the linker (`-Wl,--Xlink=/order:@file`). All but 9 (C library imports)
ended up in that order at the start of the code.

**Checks, order build against its base:** Visual-Check identical (7 of 7 frames); race traces (completion,
place and inputs of every racer on every tick, three runs of Test-SimDiff) identical over all ticks; M8 passes.
The random-draw column of the traces differs, as it does between two runs of the same base build.

**A/B** (8 alternating rounds, 8 screens, 75 s, both builds with the slow-start fix from `w/replay-loaders`).
Rounds 1 and 2 ran beside another session's compile and are left out. Rounds 3 to 8, median and range, ms per
frame:

| | Game busy | Busy + end-of-frame wait | Idle |
|---|---|---|---|
| Base | 9.98 (9.76 to 10.12) | 10.54 (10.41 to 10.67) | 5.84 |
| Hot functions first | 9.97 (9.72 to 10.23) | 10.55 (10.31 to 10.73) | 5.83 |

No difference. The runs spread over about 0.3 ms, so an effect under roughly 0.1 ms would not show. The PC was
not quiet: two background programs (a software updater and the NVIDIA overlay) used about 0.8 of a logical CPU
each through every run, the same for both builds. Not rerun on a quiet PC; with the linker's own sort already
doing most of it, a rerun is unlikely to change the answer.

**Kept:** nothing in the build. The order file would also have to be remade after every change to the code.
