# 62. Can sound run on its own thread, exactly?

Research only (Dec 8, 2026): code reading, no builds, no measurements. Follows doc 60's "sound on its own
host thread" line and [28](28-wild-performance-ideas.md) idea 15.

## Answer

**No-go for now.** Three reasons:

- **The size of the prize is not known.** The 1.6 ms in doc 60 is a sampler share. Sound code is made of
  very short functions called over 100,000 times a second, which is exactly where doc 61 showed the sampler
  overstating by about ten times. The only on/off frame-time evidence we have for sound is listed below, and
  it does not add up to 1.6 ms.
- **At 60 fps with spare time it buys nothing you can see.** The sound thread mostly runs while the game
  thread waits for the next screen refresh (about 8 ms of every 16.7 ms frame in an 8-screen race today).
  Work done in that wait does not delay the frame. Moving sound only helps when the game thread has no wait
  left.
- **It cannot be checked the way our exact changes are checked.** There is no "run both and compare" for two
  threads running at once. Mistakes show up as rare crashes or stuck sounds, not as a failed test.

**What would change the answer:** the one cheap measurement at the end of this doc showing 1 ms or more,
together with a mode the user cares about where the game thread is the limit. Then the design to build is the
**draw-window** one below, not free-running threads.

## What sound work runs on the game thread

All guest threads are fibers on one host thread, so everything in this table counts as game-thread time. The
mixing itself already runs on its own host thread (the mix worker in `ax_mix.cpp`).

| Piece | What it does | When it runs |
|---|---|---|
| Audio pump (`Audio_HLE_Tick`, `audio.cpp`) | Every 3 ms of real time one block is due: wait for the mix worker, hand the block to the sound device, run the game's block callback | From the idle loop in `SelectThread`, from the 1 ms slices of the frame-end wait (`HoldUntil`, `vi.cpp`), and while the game thread waits on aurora (`main.cpp`) |
| AX frame callback (`__AXOutAiCallback` → `__AXOutNewFrame`) | Copies voice parameters for the mixer, starts the next mix, runs the sound library's callbacks (`AxManager::AxCallbackFunc`, `VoiceManager::NotifyVoiceUpdate`), sends the sound thread a message | Inside the pump, as an interrupt callback (interrupts off, no thread switch) |
| Sound thread (`SoundThread::SoundThreadFunc` → `FrameProcess`) | Takes the sound lock, updates every player (sequence, stream, wave), channels and voices (`SeqPlayer::Update`, `ChannelManager`, `VoiceManager::UpdateAllVoices`), calls the registered player callbacks | A guest thread. It runs only when the main guest thread blocks: at the frame-end wait and at a few waits inside the frame |
| Game-side sound (`Audio::Manager::Calc`, `SoundArchivePlayer::Update`, starting and moving sounds) | The race's own sound logic: which sounds play, 3D positions for up to 8 listeners | Main guest thread, in the race update. **Stays on the game thread in every design** |

Two facts from the code that matter later:

- **Sound already runs on real time, not on game time.** The pump counts elapsed wall-clock microseconds
  (`ConsumeAudioPollDeltaMicros`), catches up after stalls, and defers a block while the mix worker is busy.
  So how many sound frames fall into a game frame, and where, already differs from run to run.
- **The sound thread never interrupts game code here.** On the console the library is built for a sound
  thread that can cut in at any interrupt (library design; MKW's thread priorities were not checked). In this
  runtime it only gets the processor at the main thread's blocking points.

### What it costs: frame-time evidence only

| Evidence (alternating on/off runs, game busy time) | Result |
|---|---|
| Native voice update on vs off ([25](25-performance-roadmap.md), Dec 4) | −1.0 ms on a slow morning, −0.36 ms on a quieter pair |
| Native sound loops on vs off (doc 60 result, Dec 8) | −0.03 to −0.09 ms, inside noise |
| Lock fast path on vs off ([61](61-mutex-fast-path.md), Dec 8) | −0.03 ms, inside noise |
| Whole sound path on vs off | **never measured** |

Sampler shares for comparison, not as evidence: 1.3 to 1.55 ms before the native voice update (docs 17, 25),
0.5 ms for the sound thread alone in doc 48, 1.6 ms in doc 60 (sound thread 1.1, AX callback 0.5). The spread
between those profiles is itself a warning.

**Honest range for all sound on the game thread: 0.5 to 1.6 ms, unknown inside that.** Of it, the AX callback
part and the game-side part cannot move, so the movable part is at most about two thirds.

## What that work reads and writes, and where the game touches the same things

| Shared thing | Sound side | Game side | Protected today by |
|---|---|---|---|
| Sound library objects: sounds, players, sequence tracks, channels, voices, the lists that link them | `FrameProcess` and everything under it rewrites them every 3 ms | `SoundArchivePlayer::Update` once a frame; every start, stop, volume, pitch and 3D update from race code and from the 8-view hooks | The sound lock (an `OSMutex` in the `SoundThread` object). 243 lock call sites in the translated game |
| AX voice parameter blocks (320 bytes a voice) and AX's voice lists | Voice updates write them; the AX callback reads and copies them; the mix worker reads and writes them | Game code that starts or drops a voice | "Interrupts off" sections; for the mix worker, the join before every AX frame |
| The interrupt flag | Interrupts off/on around every small update | The same in OS, GX, memory and input code: 853 call sites in the translated game | Nothing: it is one host flag plus one bit in the running thread's context, because only one guest thread runs at a time |
| "Who is the current thread" (guest word `0x800000E4`, and the current context next to it) | Read by the lock code to see who owns a lock | The same (60 `OSGetCurrentThread` call sites, plus the OS hooks) | Nothing: there is one word, and one running thread |
| Scheduler state: run queues, wait queues, message queues, alarms | Sound thread sleeps on its message queue; the AX callback wakes it | Every wait and wake in the game | Nothing: single thread |
| Streamed music | Stream player asks for data through the sound library's task thread, which reads the disc | Disc hooks and their callbacks | Single thread |
| Heaps | Sound has its own heaps, but frees and allocations go through the shared allocator code | All game allocations | Per-heap locks where the game asked for them; otherwise single thread |
| Runtime side | Translated code on a second host thread | | Dispatch memo is per thread already; the fiber manager, the interrupt mirror, deferred-callback state and the perf counters assume one guest host thread |

The first two rows are the ones the library's authors planned for: they are locked because the console's
sound thread really does cut in. The rest are operating-system state that the console keeps per processor and
this runtime keeps once.

## Can it stay exact?

**The race simulation: probably yes.** Test-SimDiff already compares runs whose sound timing differs (real-time
pump above) and they match, tick for tick. So the race does not read anything whose value depends on when
sound frames ran. This is an inference from the test passing, not a proof that no game code reads sound state;
menus and the start-of-race sequence were not examined.

**What you hear: not bit-exact, and it is not today either.** A sound started by the game is picked up by the
next sound frame, which may be 0 to 3 ms later than in another run.

**Memory safety is the real question, and it is not covered by any test we have.** Two host threads running
guest code at once need:

1. **A real lock behind "interrupts off".** Today the hook flips a flag. With two threads it must stop the
   other thread, and it must be released when a thread goes to sleep with interrupts off (the OS does that on
   purpose) and taken back on wake. It sits under 853 call sites and costs every one of them, on the game
   thread too.
2. **A current thread per host thread.** The word at `0x800000E4` can name only one thread. The OS hooks can
   keep a per-host-thread value, but translated code that reads the word directly would get the wrong answer.
   How many such reads exist is not known (the generated code hides the constant; needs a census).
3. **A second scheduler path.** The sound host thread cannot use `SelectThread`'s idle loop (it pumps the
   screen refresh, alarms and audio). It needs its own "sleep until a message arrives", and message sends from
   the game thread must wake it across threads.
4. **The lock hooks made real across threads** (`OSLockMutex` / `OSUnlockMutex`, with their priority and wait
   queue rules).
5. **The mix worker's rule kept:** nothing may read mix output before the join. Today the join and the AX
   frame are on one thread, in order.

Each of these is in a shared OS file (`os_scheduler.cpp`, `os_interrupt.cpp`, `os_message.cpp`,
`fiber_manager.cpp`). None can be verified by running both versions and comparing.

## The design worth trying, if it is ever a go: the draw window

Instead of letting the two threads run freely, let the sound thread run **only while the game thread is
drawing**, and make the game thread wait for it to park before it leaves the draw.

- Drawing is about 5.5 ms of an 8-screen frame and, as far as this reading goes, calls no sound library
  code: game-side sound runs in the update, before the draw.
- So the two never touch the sound objects at the same moment, and the fine-grained locking in points 1 and 4
  is not needed for them. What remains shared during the window is OS state (points 2 and 3, and a
  per-thread interrupt flag instead of a global lock).
- Cost: sound frames wait for the next window (up to about 10 ms; today they also wait for the next blocking
  point). The game thread may wait up to one sound frame (about 0.2 ms) at the end of the draw.
- Gain: the sound thread's part only (sampler: 1.1 ms; real value unknown, likely lower). The AX callback
  stays on the game thread.

## Size

| Step | What | Size | Exactness check |
|---|---|---|---|
| 0 | Measure the ceiling (plan below) | Half a day | n/a |
| 1 | Census: which guest functions the sound thread runs, which pages it writes, which of those the draw touches; count direct reads of the current-thread word | 2 to 3 days | n/a |
| 2 | **Smallest prototype: the sound guest thread on a second host thread, with a baton.** The game thread hands over at the points where the sound thread runs today and waits for it to finish. Nothing runs at the same time, so nothing can race; it proves the plumbing (points 2 and 3) | 1 to 2 weeks, all in shared OS files, one worker alone | Test-SimDiff, M8/B8, and sound output identical to today for a fixed block schedule |
| 3 | Open the draw window: the game thread keeps going during the draw instead of waiting | 1 week plus soak time | Test-SimDiff and long soak runs only; no compare mode exists |

Three to four weeks in total, with step 3 carrying a risk no test removes. For comparison, the whole movable
prize is probably under 1 ms and only shows when the game thread has no spare time.

## Measurement plan (not run)

A test-only switch that never starts the audio block clock (leave `g_ai.enabled` false in `AIStartDMA`), then
three alternating headless M8 pairs with it on and off: the drop in game busy time is the true cost of the AX
callback plus the sound thread, and the ceiling for everything above. If it is under 1 ms, close this idea.
