# 61. Lock fast path (doc 60, option 6)

**Result: exact, but it saves about 0.03 ms a frame, which is inside the run-to-run noise.** The 0.5 to 0.8 ms
that doc 60 hoped for is not there. **Shelved (Dec 8, 2026, user's call):** the code is not in
`eight-player-split-screen`; it stays on branch `w/mutex-fastpath` (commit 15822eb) behind
`MKW_MUTEX_FASTPATH`, off by default, if anyone wants to pick it up.

## What it does

The game's sound thread takes a lock it already holds many times a second. For such a call the
`OSLockMutex` / `OSUnlockMutex` hooks in `runtime/src/hle/os/os_scheduler.cpp` only change the lock's
count, wrapped in an interrupt disable/restore pair that leaves everything as it was. The fast path does
only the count change.

It is taken when all of these hold:

- the running thread is the lock's owner;
- for unlock, the count is not 1 (count 1 releases the lock, which stays the full hook's job);
- the current context's interrupt bit already agrees with the host flag, so skipping the
  disable/restore pair changes nothing.

Every other call goes through the full hook, unchanged.

| `MKW_MUTEX_FASTPATH` | Behaviour |
|---|---|
| unset or `0` | full hook only (default) |
| `1` | fast path on |
| `check` | runs both paths on every call the fast path would take and compares the lock (wait queue, owner, count, links), the thread's lock fields, the interrupt state and r3; logs the first mismatch and a count every 262,144 compared calls |

## Checks (Dec 8, 2026, build of branch `w/mutex-fastpath`, headless, `AURORA_GEOMETRY_REUSE=1`)

| Check | Result |
|---|---|
| Check mode, one M8 race | 7,602,176 calls compared, 0 mismatches; 5,333,388 calls took the full hook |
| Visual-Check, on vs off | 7 of 7 frames identical |
| Test-SimDiff, on | PASS (on = off over 2811 ticks) |
| M8 and B8, switch on | PASS |
| M8 and B8, switch off | PASS |

About 129,000 lock or unlock calls a second; the fast path takes 59% of them. The rest are first locks
and final unlocks of a free lock.

## Time

Four alternating headless M8 pairs, average of the last 15 four-second windows of each run:

| Pair | Off: game busy (ms) | On: game busy (ms) | Off: game CPU (ms) | On: game CPU (ms) |
|---|---|---|---|---|
| 1 | 8.372 | 8.284 | 8.453 | 8.363 |
| 2 | 8.200 | 8.368 | 8.282 | 8.460 |
| 3 | 8.362 | 8.235 | 8.433 | 8.314 |
| 4 | 8.424 | 8.338 | 8.505 | 8.418 |
| **Average** | **8.340** | **8.306** | **8.418** | **8.389** |

On is 0.03 ms lower by both measures. Three pairs favour on by about 0.09 ms and one favours off by
0.17 ms, so the difference is not established.

## Why the sampler said more

One sampler race each way shows the four lock and interrupt hooks at 28 to 32 ms per second of samples
with the switch off and about 12 with it on. Read as time, that would be 0.3 ms a frame, ten times what
the frame times show. So for very short functions called over 100,000 times a second the sampler's
numbers overstate the cost, and doc 60's 0.36 to 0.63 ms for the lock hooks was such an overstatement.
Other doc 60 entries built on the same kind of function (short, very frequent hooks) should be read
with that in mind; an on/off frame-time pair is the test that counts.

## Not done

- A fast path for the other 41% of calls (taking a free lock, releasing with no waiter). It changes
  list links and priority, so it needs its own check; by the numbers above it would be worth about as
  little.
- Turning the switch on by default.
