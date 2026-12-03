// Deterministic random seeds for replay work (docs/8-player/29-race-replays.md).
//
// The game's Random class seeds itself from the CPU time base when it is built or reset without a seed
// (Random::__ct, Random::Reset). GameScene::enter resets one such generator at every race start, so two
// runs of the same race with the same inputs still take different random branches (the CPU racers
// diverged within a second in the Dec 2, 2026 trace test). With MKW_RACE_DETERMINISTIC=1, those seeds
// come from a counter instead: the n-th time-seeded generator since boot always gets the same seed.
// The game's own code still runs; only the clock reading it seeds from is replaced.

#include "abi_bridge.h"
#include "guest_abi/guest_region.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "runtime_log.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace {

bool Deterministic() {
    static const bool on = [] {
        const char* text = std::getenv("MKW_RACE_DETERMINISTIC");
        return text != nullptr && text[0] != '\0' && text[0] != '0';
    }();
    return on;
}

// Writes the seed the way the game does: the low words of the state (+12) and of the seed (+20),
// 28 bits, high words zero.
uint32_t s_seedCount = 0; // time-seeded generators reseeded since boot (stored in race files)

void Reseed(uint32_t random, const char* what) {
    uint32_t& s_count = s_seedCount;
    ++s_count;
    const uint32_t seed = (s_count * 0x2545F491u + 0x9E3779B9u) & 0x0FFFFFFFu;
    Memory::Write32(random + 8, 0);
    Memory::Write32(random + 12, seed);
    Memory::Write32(random + 16, 0);
    Memory::Write32(random + 20, seed);
    if (s_count <= 64) {
        RT_LOGF("determinism", "%s #%u at 0x%08X seeded 0x%07X%c", what, s_count, random, seed, 10);
    }
}

} // namespace

// Random::__ct (no seed): seeds from the time base.
extern "C" void Random_Ct_80555464(CpuContext* ctx) {
    const uint32_t random = ctx->gpr[3];
    MKW_GUEST_FUNC(80555464)(ctx);
    if (Deterministic()) {
        Reseed(random, "Random::__ct");
    }
}
REGISTER_NATIVE_FUNCTION_AS(0x80555464, Random_Ct_80555464, "Random_Ct_80555464");

// Random::Reset: seeds again from the time base (GameScene::enter, every race start).
extern "C" void Random_Reset_805554d0(CpuContext* ctx) {
    const uint32_t random = ctx->gpr[3];
    MKW_GUEST_FUNC(805554D0)(ctx);
    if (Deterministic()) {
        Reseed(random, "Random::Reset");
    }
}
REGISTER_NATIVE_FUNCTION_AS(0x805554D0, Random_Reset_805554d0, "Random_Reset_805554d0");

// Recording and playing back the human racers' inputs (docs/8-player/29-race-replays.md).
//
// The boundary is the one the game's own ghosts use: each racer's controller holder (RaceinfoPlayer
// +72) holds the frame's race input state at +0x28 (a vtable, then 20 bytes: buttons, raw buttons, the
// stick, the raw stick, trick, raw trick, flags). After Input::Manager::Update (players 5-8's holders
// included, eight_view_mode.cpp), MKW_RACE_RECORD=<file> saves that state for every racer driven by a
// real controller holder; MKW_RACE_PLAY=<file> writes the saved state back on the same input tick, so
// the karts read the recorded inputs and the race runs again (CPUs, items and physics re-simulated,
// which needs MKW_RACE_DETERMINISTIC=1).
//
// The race file (v2, little-endian): "MKWRACE2", then blocks, each a u8 type and its body:
//   1 race:  u32 race, u32 seed counter (MKW_RACE_DETERMINISTIC's), u32 scenario size, the race's
//            Racedata scenario (Racedata +0x20: every racer's character, vehicle, type, team, the
//            course, mode, CC, laps, seeds), as it was when the race started.
//   2 input: u32 race, u32 tick, u8 stage, u8 racer, 20 bytes of input state.
// A tick is one Input::Manager::Update from the race's start (stage 0), so loading time does not
// matter. Playback checks each race's scenario against the recorded one and logs any difference.
namespace {

const uint32_t kRaceinfoPtr = MKW_GADDR(809BD730);
const uint32_t kRacedataPtr = MKW_GADDR(809BD728);
constexpr uint32_t kRaceScenario = 0x20;
constexpr uint32_t kScenarioSize = 0xBF0;
constexpr uint32_t kScenarioCompared = 0xB48 + 0x34; // racers and settings (not the ghost pointers after)
constexpr uint32_t kRaceinfoPlayers = 0xC;
constexpr uint32_t kRaceinfoStage = 0x28;
constexpr uint32_t kPlayerHolder = 72;
constexpr uint32_t kHolderState = 0x28 + 4; // past the state's vtable
constexpr uint32_t kStateBytes = 20;
constexpr uint32_t kManagerFirstHolder = 4;
constexpr uint32_t kMaxRacers = 12;
constexpr char kMagic[8] = {'M', 'K', 'W', 'R', 'A', 'C', 'E', '2'};
constexpr uint8_t kBlockRace = 1;
constexpr uint8_t kBlockInput = 2;

uint64_t Key(uint32_t race, uint32_t tick, uint32_t racer) {
    return (static_cast<uint64_t>(race) << 40) | (static_cast<uint64_t>(tick & 0xFFFFFFFF) << 8) | (racer & 0xFF);
}

struct RecordedRace {
    uint32_t seedCounter = 0;
    std::vector<uint8_t> scenario;
};

struct InputTape {
    bool loaded = false;
    std::FILE* out = nullptr;
    std::unordered_map<uint64_t, std::array<uint8_t, kStateBytes>> play;
    std::unordered_map<uint32_t, RecordedRace> races;
    int32_t race = -1;
    int32_t lastStage = -1;
    uint32_t tick = 0;
    uint32_t recorded = 0, played = 0, missing = 0;
    int32_t loggedRace = -1;
};

template <typename T>
bool ReadValue(std::FILE* in, T& value) {
    return std::fread(&value, sizeof(T), 1, in) == 1;
}
template <typename T>
void WriteValue(std::FILE* out, const T& value) {
    std::fwrite(&value, sizeof(T), 1, out);
}

void LoadTape(InputTape& t, const char* path) {
    std::FILE* in = std::fopen(path, "rb");
    if (in == nullptr) {
        RT_LOGF("race-inputs", "cannot open %s%c", path, 10);
        return;
    }
    char magic[8] = {};
    if (std::fread(magic, 1, sizeof(magic), in) != sizeof(magic) || std::memcmp(magic, kMagic, 8) != 0) {
        RT_LOGF("race-inputs", "%s is not a race file (v2)%c", path, 10);
        std::fclose(in);
        return;
    }
    uint8_t type = 0;
    while (ReadValue(in, type)) {
        if (type == kBlockRace) {
            uint32_t race = 0, counter = 0, size = 0;
            if (!ReadValue(in, race) || !ReadValue(in, counter) || !ReadValue(in, size) || size > 0x10000) {
                break;
            }
            RecordedRace& r = t.races[race];
            r.seedCounter = counter;
            r.scenario.resize(size);
            if (std::fread(r.scenario.data(), 1, size, in) != size) {
                break;
            }
        } else if (type == kBlockInput) {
            uint32_t race = 0, tick = 0;
            uint8_t stage = 0, racer = 0;
            std::array<uint8_t, kStateBytes> s{};
            if (!ReadValue(in, race) || !ReadValue(in, tick) || !ReadValue(in, stage) || !ReadValue(in, racer) ||
                std::fread(s.data(), 1, kStateBytes, in) != kStateBytes) {
                break;
            }
            t.play[Key(race, tick, racer)] = s;
        } else {
            RT_LOGF("race-inputs", "%s: unknown block %u, stopped reading%c", path, type, 10);
            break;
        }
    }
    std::fclose(in);
    t.loaded = true;
    RT_LOGF("race-inputs", "playing back %zu racer-ticks of %zu race(s) from %s%c", t.play.size(), t.races.size(), path, 10);
}

InputTape& Tape() {
    static InputTape tape = [] {
        InputTape t;
        if (const char* path = std::getenv("MKW_RACE_RECORD"); path != nullptr && path[0] != 0) {
            t.out = std::fopen(path, "wb");
            if (t.out != nullptr) {
                std::fwrite(kMagic, 1, sizeof(kMagic), t.out);
            }
            RT_LOGF("race-inputs", "recording racers' inputs to %s%s%c", path, t.out != nullptr ? "" : " (cannot open)", 10);
        }
        if (const char* path = std::getenv("MKW_RACE_PLAY"); path != nullptr && path[0] != 0) {
            LoadTape(t, path);
        }
        return t;
    }();
    return tape;
}

// A race started: write its scenario (recording), or compare it with the recorded one (playback).
void StartRace(InputTape& tape) {
    const uint32_t racedata = Memory::Read32(kRacedataPtr);
    std::vector<uint8_t> scenario(kScenarioSize);
    if (mkw::IsGuestPointer(racedata)) {
        for (uint32_t b = 0; b < kScenarioSize; ++b) {
            scenario[b] = Memory::Read8(racedata + kRaceScenario + b);
        }
    }
    const uint32_t race = static_cast<uint32_t>(tape.race);
    if (tape.out != nullptr) {
        WriteValue(tape.out, kBlockRace);
        WriteValue(tape.out, race);
        WriteValue(tape.out, s_seedCount);
        WriteValue(tape.out, kScenarioSize);
        std::fwrite(scenario.data(), 1, scenario.size(), tape.out);
        std::fflush(tape.out);
    }
    if (tape.loaded) {
        const auto it = tape.races.find(race);
        if (it == tape.races.end()) {
            RT_LOGF("race-inputs", "race %u: not in the race file%c", race, 10);
            return;
        }
        const std::vector<uint8_t>& want = it->second.scenario;
        uint32_t differ = 0, first = 0;
        for (uint32_t b = 0; b < kScenarioCompared && b < want.size(); ++b) {
            if (want[b] != scenario[b]) {
                if (differ++ == 0) {
                    first = b;
                }
            }
        }
        RT_LOGF("race-inputs", "race %u: scenario %s (%u byte(s) differ, first at +0x%X); seed counter %u, recorded %u%c",
                race, differ == 0 ? "matches the recording" : "DIFFERS from the recording", differ, first, s_seedCount,
                it->second.seedCounter, 10);
    }
}

} // namespace

// MKW_RACE_MEMDIFF=1 (research for live replays, docs/8-player/29): which guest memory one second and ten
// seconds of racing change. Copies all of MEM1 and MEM2 ten seconds into the race, then logs the changed
// 4 KB pages, merged into ranges (gaps under 64 KB joined), 1 s and 10 s later.
namespace {

struct MemDiffProbe {
    std::vector<uint8_t> mem1, mem2;
    int32_t stage2Ticks = -1;
    bool done = false;
};

void LogChangedRanges(const std::vector<uint8_t>& before, uint32_t base, size_t size, const char* name, uint32_t seconds) {
    const uint8_t* now = Memory::GetPointer(base, size);
    if (now == nullptr) {
        return;
    }
    constexpr size_t kPage = 4096;
    constexpr size_t kJoin = 16; // pages
    size_t changed = 0;
    std::vector<std::pair<size_t, size_t>> ranges; // first page, last page
    for (size_t page = 0; page < size / kPage; ++page) {
        if (std::memcmp(before.data() + page * kPage, now + page * kPage, kPage) == 0) {
            continue;
        }
        ++changed;
        if (!ranges.empty() && page - ranges.back().second <= kJoin) {
            ranges.back().second = page;
        } else {
            ranges.emplace_back(page, page);
        }
    }
    RT_LOGF("race-memdiff", "%u s: %s %zu of %zu pages changed (%zu KB) in %zu ranges%c", seconds, name, changed,
            size / kPage, changed * 4, ranges.size(), 10);
    for (const auto& r : ranges) {
        size_t inRange = 0;
        for (size_t page = r.first; page <= r.second; ++page) {
            inRange += std::memcmp(before.data() + page * kPage, now + page * kPage, kPage) != 0 ? 1 : 0;
        }
        RT_LOGF("race-memdiff", "  0x%08X-0x%08X %6zu KB span, %5zu KB changed%c",
                base + static_cast<uint32_t>(r.first * kPage), base + static_cast<uint32_t>((r.second + 1) * kPage),
                (r.second - r.first + 1) * 4, inRange * 4, 10);
    }
}

void RunMemDiffProbe(int32_t stage) {
    static const bool on = std::getenv("MKW_RACE_MEMDIFF") != nullptr;
    static MemDiffProbe probe;
    if (!on || probe.done) {
        return;
    }
    probe.stage2Ticks = stage == 2 ? probe.stage2Ticks + 1 : -1;
    if (probe.stage2Ticks == 600) {
        const uint8_t* m1 = Memory::GetPointer(Memory::kMem1CachedBase, Memory::kMem1Size);
        const uint8_t* m2 = Memory::GetPointer(Memory::kMem2CachedBase, Memory::kMem2Size);
        if (m1 == nullptr || m2 == nullptr) {
            RT_LOGF("race-memdiff", "no host view of guest memory%c", 10);
            probe.done = true;
            return;
        }
        probe.mem1.assign(m1, m1 + Memory::kMem1Size);
        probe.mem2.assign(m2, m2 + Memory::kMem2Size);
        RT_LOGF("race-memdiff", "baseline copied 10 s into the race%c", 10);
    } else if (probe.stage2Ticks == 660 || probe.stage2Ticks == 1200) {
        const uint32_t seconds = probe.stage2Ticks == 660 ? 1u : 10u;
        LogChangedRanges(probe.mem1, Memory::kMem1CachedBase, Memory::kMem1Size, "MEM1", seconds);
        LogChangedRanges(probe.mem2, Memory::kMem2CachedBase, Memory::kMem2Size, "MEM2", seconds);
        if (seconds == 10) {
            probe.done = true;
            probe.mem1 = {};
            probe.mem2 = {};
        }
    }
}

} // namespace

// MKW_RACE_REWIND=all|heaps (research for live replays, docs/8-player/29): can a race go back in time and
// re-run? 10 s into the race the whole of guest memory is copied; at 20 s every page that changed since is
// copied back (except the OS's low memory, every guest thread's OSThread and stack, and with "heaps" also
// the program's static data), the input tick goes back to the snapshot's, and the human racers' inputs of
// those 10 s are played back from memory. If the race state is all in what was restored, seconds 21-30 of
// MKW_RACE_TRACE repeat seconds 11-20 exactly, and the race then carries on live.
namespace {

constexpr uint32_t kOsThreadSize = 0x318;
constexpr uint32_t kThreadNext = 0x2FC;
constexpr uint32_t kThreadStackTop = 0x304;
constexpr uint32_t kThreadStackEnd = 0x308;
constexpr uint32_t kThreadListHead = 0x800000DC;
constexpr uint32_t kArenaLow = 0x80000030;

struct Rewind {
    int mode = 0; // 0 off, 1 all, 2 heaps
    std::vector<uint8_t> mem1, mem2;
    std::unordered_map<uint64_t, std::array<uint8_t, kStateBytes>> inputs; // (race, tick, racer)
    int32_t stage2Ticks = -1;
    uint32_t snapshotTick = 0;
    uint32_t replayUntil = 0; // play inputs from memory up to this tick (after a rewind)
    bool rewound = false;
};

Rewind& RewindState() {
    static Rewind r = [] {
        Rewind x;
        if (const char* text = std::getenv("MKW_RACE_REWIND"); text != nullptr) {
            x.mode = std::strcmp(text, "heaps") == 0 ? 2 : 1;
        }
        return x;
    }();
    return r;
}

// Guest ranges the rewind must not touch: [begin, end).
std::vector<std::pair<uint32_t, uint32_t>> ExcludedRanges(int mode) {
    std::vector<std::pair<uint32_t, uint32_t>> out;
    out.emplace_back(0x80000000u, 0x80004000u); // OS low memory and globals
    if (mode == 2) {
        out.emplace_back(0x80004000u, Memory::Read32(kArenaLow)); // the program's static data
    }
    uint32_t thread = Memory::Read32(kThreadListHead);
    for (int guard = 0; mkw::IsGuestPointer(thread) && guard < 64; ++guard) {
        out.emplace_back(thread, thread + kOsThreadSize);
        const uint32_t top = Memory::Read32(thread + kThreadStackTop);
        const uint32_t end = Memory::Read32(thread + kThreadStackEnd);
        if (mkw::IsGuestPointer(end) && top > end && top - end < 0x100000) {
            out.emplace_back(end, top);
        }
        thread = Memory::Read32(thread + kThreadNext);
    }
    return out;
}

// Copies back the bytes of [base, base+size) that differ from the snapshot, outside the excluded ranges.
// Returns the bytes copied.
size_t RestoreRegion(const std::vector<uint8_t>& snap, uint32_t base, size_t size,
                     const std::vector<std::pair<uint32_t, uint32_t>>& excluded) {
    uint8_t* now = Memory::GetPointer(base, size);
    if (now == nullptr || snap.size() != size) {
        return 0;
    }
    constexpr size_t kPage = 4096;
    size_t copied = 0;
    for (size_t page = 0; page < size / kPage; ++page) {
        const size_t off = page * kPage;
        if (std::memcmp(snap.data() + off, now + off, kPage) == 0) {
            continue;
        }
        const uint32_t a = base + static_cast<uint32_t>(off);
        const uint32_t b = a + static_cast<uint32_t>(kPage);
        // Walk the page, skipping excluded parts.
        uint32_t cur = a;
        while (cur < b) {
            uint32_t stop = b;
            bool skip = false;
            for (const auto& [ea, eb] : excluded) {
                if (cur >= ea && cur < eb) {
                    skip = true;
                    stop = std::min(stop, eb);
                } else if (ea > cur && ea < stop) {
                    stop = ea;
                }
            }
            if (!skip) {
                std::memcpy(now + (cur - base), snap.data() + (cur - base), stop - cur);
                copied += stop - cur;
            }
            cur = stop;
        }
    }
    return copied;
}

// Runs after the tape's own work each input tick. Returns true when it rewound (the caller then skips
// this tick's playback: memory already holds the snapshot tick's inputs).
bool RunRewind(InputTape& tape, int32_t stage, uint32_t humans, uint32_t players) {
    Rewind& r = RewindState();
    if (r.mode == 0) {
        return false;
    }
    r.stage2Ticks = stage == 2 ? r.stage2Ticks + 1 : (r.rewound ? r.stage2Ticks : -1);
    const uint32_t race = static_cast<uint32_t>(tape.race);
    // Keep every human input in memory (the rewind plays them back).
    for (uint32_t i = 0; i < kMaxRacers; ++i) {
        if ((humans & (1u << i)) == 0) {
            continue;
        }
        const uint32_t holder = Memory::Read32(Memory::Read32(players + i * 4) + kPlayerHolder);
        const uint32_t state = holder + kHolderState;
        if (r.rewound && tape.tick <= r.replayUntil) {
            const auto it = r.inputs.find(Key(race, tape.tick, i));
            if (it != r.inputs.end()) {
                for (uint32_t b = 0; b < kStateBytes; ++b) {
                    Memory::Write8(state + b, it->second[b]);
                }
            }
            continue;
        }
        std::array<uint8_t, kStateBytes> s{};
        for (uint32_t b = 0; b < kStateBytes; ++b) {
            s[b] = Memory::Read8(state + b);
        }
        r.inputs[Key(race, tape.tick, i)] = s;
    }
    if (!r.rewound && r.stage2Ticks == 600) {
        const uint8_t* m1 = Memory::GetPointer(Memory::kMem1CachedBase, Memory::kMem1Size);
        const uint8_t* m2 = Memory::GetPointer(Memory::kMem2CachedBase, Memory::kMem2Size);
        if (m1 != nullptr && m2 != nullptr) {
            r.mem1.assign(m1, m1 + Memory::kMem1Size);
            r.mem2.assign(m2, m2 + Memory::kMem2Size);
            r.snapshotTick = tape.tick;
            RT_LOGF("race-rewind", "snapshot at input tick %u (10 s of race)%c", tape.tick, 10);
        }
    } else if (!r.rewound && r.stage2Ticks == 1200 && !r.mem1.empty()) {
        const auto excluded = ExcludedRanges(r.mode);
        const auto t0 = std::chrono::steady_clock::now();
        const size_t b1 = RestoreRegion(r.mem1, Memory::kMem1CachedBase, Memory::kMem1Size, excluded);
        const size_t b2 = RestoreRegion(r.mem2, Memory::kMem2CachedBase, Memory::kMem2Size, excluded);
        const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
        r.replayUntil = tape.tick;
        tape.tick = r.snapshotTick;
        r.rewound = true;
        r.mem1 = {};
        r.mem2 = {};
        RT_LOGF("race-rewind", "rewound to input tick %u (%s): restored %zu KB of MEM1, %zu KB of MEM2 in %lld us, %zu ranges kept; replaying inputs up to tick %u%c",
                r.snapshotTick, r.mode == 2 ? "heaps" : "all", b1 / 1024, b2 / 1024, static_cast<long long>(us),
                excluded.size(), r.replayUntil, 10);
        return true;
    }
    return false;
}

} // namespace

void RaceInputsAfterInputUpdate(uint32_t manager) {
    {
        const uint32_t raceinfo = Memory::Read32(kRaceinfoPtr);
        RunMemDiffProbe(mkw::IsGuestPointer(raceinfo) ? static_cast<int32_t>(Memory::Read32(raceinfo + kRaceinfoStage)) : -1);
    }
    InputTape& tape = Tape();
    if (tape.out == nullptr && !tape.loaded && RewindState().mode == 0) {
        return;
    }
    const uint32_t raceinfo = Memory::Read32(kRaceinfoPtr);
    if (!mkw::IsGuestPointer(raceinfo) || !mkw::IsGuestPointer(manager)) {
        tape.lastStage = -1;
        return;
    }
    const uint32_t players = Memory::Read32(raceinfo + kRaceinfoPlayers);
    const int32_t stage = static_cast<int32_t>(Memory::Read32(raceinfo + kRaceinfoStage));
    if (!mkw::IsGuestPointer(players) || stage < 0 || stage > 4) {
        tape.lastStage = -1;
        return;
    }
    if (tape.lastStage < 0 || stage < tape.lastStage) {
        ++tape.race; // a new race started
        tape.tick = 0;
        StartRace(tape);
    } else {
        ++tape.tick;
    }
    tape.lastStage = stage;
    const uint32_t race = static_cast<uint32_t>(tape.race);
    const uint32_t realHolderVtable = Memory::Read32(manager + kManagerFirstHolder);
    uint32_t humans = 0;
    for (uint32_t i = 0; i < kMaxRacers; ++i) {
        const uint32_t player = Memory::Read32(players + i * 4);
        if (!mkw::IsGuestPointer(player)) {
            break;
        }
        const uint32_t holder = Memory::Read32(player + kPlayerHolder);
        if (!mkw::IsGuestPointer(holder) || Memory::Read32(holder) != realHolderVtable) {
            continue; // CPU (AI holder) or ghost: re-simulated, not recorded
        }
        humans |= 1u << i;
        const uint32_t state = holder + kHolderState;
        if (tape.out != nullptr) {
            std::array<uint8_t, kStateBytes> s{};
            for (uint32_t b = 0; b < kStateBytes; ++b) {
                s[b] = Memory::Read8(state + b);
            }
            WriteValue(tape.out, kBlockInput);
            WriteValue(tape.out, race);
            WriteValue(tape.out, tape.tick);
            WriteValue(tape.out, static_cast<uint8_t>(stage));
            WriteValue(tape.out, static_cast<uint8_t>(i));
            std::fwrite(s.data(), 1, kStateBytes, tape.out);
            ++tape.recorded;
        }
        if (tape.loaded) {
            const auto it = tape.play.find(Key(race, tape.tick, i));
            if (it == tape.play.end()) {
                ++tape.missing;
                continue;
            }
            for (uint32_t b = 0; b < kStateBytes; ++b) {
                Memory::Write8(state + b, it->second[b]);
            }
            ++tape.played;
        }
    }
    RunRewind(tape, stage, humans, players);
    if (tape.out != nullptr && tape.tick % 60 == 0) {
        std::fflush(tape.out);
    }
    if (tape.loggedRace != tape.race && stage == 2) {
        tape.loggedRace = tape.race;
        RT_LOGF("race-inputs", "race %u: human racers mask 0x%03X at tick %u (real holder vtable 0x%08X)%c", race, humans,
                tape.tick, realHolderVtable, 10);
    }
    if (tape.tick % 600 == 0 && tape.tick != 0) {
        RT_LOGF("race-inputs", "race %u tick %u (stage %d): recorded %u, played %u, missing %u%c", race, tape.tick, stage,
                tape.recorded, tape.played, tape.missing, 10);
    }
}
