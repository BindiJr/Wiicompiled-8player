// Draw replay (docs/8-player/33-draw-replay.md): at 8 screens the game draws every model once per
// screen. The first draw of a model in a frame runs as usual and everything it sends to the GX layer
// is put on a tape (gx_record.h). Later draws of the same model for other screens skip the game's
// draw code and send the tape again with that screen's camera data.
//
// MKW_DRAW_REPLAY:
//   0        off: the wrapper only forwards
//   check    draw everything as usual; for every repeat, first do a dry run of the replay (nothing
//            is sent) and compare what it would have sent with what the real draw sends
//   survey   check, plus which GX calls the draws make and which guest memory a draw changes
//   unset/1  replay (default since Dec 12, timing doc 33: about 0.66 ms less game time per frame at
//            8 screens): a repeat is replayed once its model has passed enough checks; every so often
//            a repeat is checked again instead
// MKW_DRAW_REPLAY_PROFILE=1 adds where a replay's time goes, by kind of op, to the log.
// MKW_DRAW_REPLAY_NATIVE=0: a replay calls the game's per-shape matrix code again, as before
// (default: it sends that code's recorded output with this screen's matrices, see NativeLoad).
// USA build only (G3DState's small-data offsets are read from its code).
//
// One wrapper on nw4r::g3d::DrawResMdlDirectly (PAL 0x80069000; one call draws one model's opaque
// or translucent shapes) and one on G3DState::LoadFog (PAL 0x80063EE0).
//
// What makes a replay exact:
// - The key: r3 model, r7/r8 opaque and translucent byte code, r9 replacement, r10 draw mode. r4-r6
//   are the screen's view matrix arrays (position, normal, texture).
// - g3d skips state the model drawn before already set (G3DState's caches). A tape must hold the
//   model's whole state, so G3DState::Invalidate(all) runs before every recorded draw, and after
//   every replay (the game's caches don't know what a replay sent).
// - Camera data: GXSetArray of a matrix array is sent with this screen's array; matrix loads from
//   those arrays, indexed matrix loads and light loads are made again by calling the GX entry point
//   (it reads this screen's data); fog is loaded again by calling the game's own LoadFog. A matrix
//   loaded from the game's stack was computed by the draw code: its recorded value is sent again,
//   which is only right when it doesn't depend on the camera, and that is what the checks decide.
// - Draws sorted by depth (draw mode bits 0/1) depend on the camera in their order: never replayed.
// - Everything else on the tape (gather-pipe writes, display-list calls, GX calls) is sent again
//   as recorded.

#include "abi_bridge.h"
#include "env_switches.h"
#include "guest_abi/guest_abi.h"
#include "guest_function_imports.h"
#include "gx_record.h"
#include "gx/gx_vtx_shadow.h"
#include "gx_worker.h"
#include "memory.h"
#include "runtime_log.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

extern "C" void GX_HLE_FIFO_Write8(uint8_t val);
extern "C" void GX_HLE_FIFO_Write16(uint16_t val);
extern "C" void GX_HLE_FIFO_Write32(uint32_t val);
extern "C" void GX_HLE_FIFO_WriteBurst(const uint8_t* data, uint32_t sizeBytes);
extern "C" void GX__SetArray_8016e32c(uint32_t a, uint32_t ba, uint32_t str);
extern "C" void GX__CallDisplayList_80172f64(uint32_t listAddr, uint32_t nbytes);
extern "C" void GX__LoadPosMtxImm_8017310c(uint32_t ma, uint32_t id);
extern "C" void GX__LoadPosMtxIndx_8017315c(uint32_t mi, uint32_t id);
extern "C" void GX__LoadNrmMtxImm_80173188(uint32_t ma, uint32_t id);
extern "C" void GX__LoadNrmMtxIndx3x3_801731e0(uint32_t mi, uint32_t id);
extern "C" void GX__LoadTexMtxImm_80173234(uint32_t ma, uint32_t id, uint32_t t);
extern "C" void GX__LoadLightObjImm_80170320(uint32_t la, uint32_t lid);
extern "C" void GX__LoadTexObj_80170f2c(uint32_t oa, uint32_t tid);
extern "C" void G3DState_LoadFog_80063ee0(CpuContext* ctx);
extern "C" void G3DState_LoadResTexSrt_80063410(CpuContext* ctx);
extern "C" void G3DState_LoadTexSrtB_800636c0(CpuContext* ctx);
extern "C" void G3DState_LoadTexSrtC_80063870(CpuContext* ctx);
void GxMarkGuestTexObjLoaded(); // gx_texture.cpp
void GX_HLE_FIFO_WriteBurstByRef(const uint8_t* data, uint32_t sizeBytes, const uint32_t* copySpans,
                                 uint32_t copySpanCount); // gx_fifo.cpp

bool DrawReplayStudyModel(CpuContext* ctx, void (*original)(CpuContext*)); // draw_replay_study.cpp

namespace {

using GxRecord::kTapeBurst;
using GxRecord::kTapeClosure;
using GxRecord::kTapeClosureHeaderWords;
using GxRecord::kTapeFifo;
using GxRecord::kTapeGuest;
using GxRecord::kTapeNative;
using GxRecord::kTapeNativeHeaderWords;
using GxRecord::Tape;

enum class Mode { Off, Check, Survey, Replay };
using Clock = std::chrono::steady_clock;

Mode GetMode() {
    static const Mode mode = [] {
        const char* v = EnvSwitches::Get("MKW_DRAW_REPLAY");
        if (v != nullptr && std::strcmp(v, "0") == 0) {
            return Mode::Off;
        }
        if (v == nullptr || *v == 0) {
            v = "1"; // the default
        }
        if (GuestRegion::Current() != GuestRegion::Id::NtscU) {
            RT_LOGF("draw-replay", "draw replay: USA build only (G3DState's small-data layout); off\n");
            return Mode::Off;
        }
        const Mode m = std::strcmp(v, "check") == 0    ? Mode::Check
                       : std::strcmp(v, "survey") == 0 ? Mode::Survey
                                                       : Mode::Replay;
        RT_LOGF("draw-replay", "draw replay: %s\n",
                m == Mode::Check ? "check mode (everything drawn as usual)"
                : m == Mode::Survey ? "survey mode (everything drawn as usual)"
                                    : "on");
        return m;
    }();
    return mode;
}

// Replay mode: a model's repeats are replayed after this many checks in a row passed, and after
// that every kVerifyEvery-th repeat is checked instead of replayed.
constexpr uint32_t kTrustChecks = 16;
constexpr uint32_t kVerifyEvery = 64;
// A model's first draw is only recorded while it has had a repeat within this many frames.
constexpr uint32_t kRepeatMemoryFrames = 4;

constexpr uint32_t kGuestLoadFog = 1;
constexpr uint32_t kGuestLoadResTexSrt = 2;
constexpr uint32_t kGuestLoadTexSrtB = 3;
constexpr uint32_t kGuestLoadTexSrtC = 4;
// G3DState as a game load sees it: its first block (GenMode and the texture, TEV and shape caches)
// up to the view-array pointers, and its small-data words (the "call the next display list through
// GX" byte, the current-matrix, texture-matrix, TEV and misc caches). A load a replay calls again
// must find them as they were when it was recorded: the draw code a replay skips would have set them.
constexpr uint32_t kStateBlockBytes = 0x230;
constexpr uint32_t kViewArraysOffset = 0x230; // position, normal, texture array pointers
constexpr int32_t kSmallDataStart = -27328;   // r13-relative (USA build)
constexpr uint32_t kSmallDataBytes = 32;
constexpr uint32_t kStateWords = (kStateBlockBytes + kSmallDataBytes) / 4;
constexpr uint32_t kGuestHeaderWords = 5; // op, argument, words of the ops it covers, r4, r5
// Bit in a game-load mark's first word: the state follows the header. A texture-matrix load known
// not to depend on the camera is recorded without it (it won't be called again).
constexpr uint32_t kGuestHasState = 0x10000;
constexpr uint32_t GuestId(uint32_t word0) { return (word0 >> 8) & 0xFF; }
constexpr uint32_t GuestWords(uint32_t word0) {
    return kGuestHeaderWords + ((word0 & kGuestHasState) != 0 ? kStateWords : 0);
}

uint32_t StateBlockAddress() { return MKW_GADDR(802B8040); }

void SaveState(const CpuContext* ctx, uint32_t* out) {
    std::memcpy(out, Memory::GetPointer(StateBlockAddress(), kStateBlockBytes), kStateBlockBytes);
    std::memcpy(out + kStateBlockBytes / 4, Memory::GetPointer(ctx->gpr[13] + kSmallDataStart, kSmallDataBytes),
                kSmallDataBytes);
}

void RestoreState(const CpuContext* ctx, const uint32_t* in) {
    std::memcpy(Memory::GetPointer(StateBlockAddress(), kStateBlockBytes), in, kStateBlockBytes);
    std::memcpy(Memory::GetPointer(ctx->gpr[13] + kSmallDataStart, kSmallDataBytes), in + kStateBlockBytes / 4,
                kSmallDataBytes);
}

constexpr uint32_t kInvalidateAll = 0x7FF;

// G3DState's fog cache (flags, loaded index); LoadFog skips the load while bits 0-1 are set and the
// index matches.
uint32_t FogCacheAddress() { return MKW_GADDR(802B8A80); }

void InvalidateG3dState(CpuContext* ctx) {
    ctx->gpr[3] = kInvalidateAll;
    MKW_GUEST_FUNC(80064450)(ctx); // G3DState::Invalidate (a leaf: writes its caches only)
}

struct Key {
    uint32_t mdl, opa, xlu, repl, mode;
    bool operator==(const Key& o) const {
        return mdl == o.mdl && opa == o.opa && xlu == o.xlu && repl == o.repl && mode == o.mode;
    }
};
struct KeyHash {
    size_t operator()(const Key& k) const {
        uint64_t h = k.mdl;
        for (uint32_t v : {k.opa, k.xlu, k.repl, k.mode}) {
            h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
            h *= 0xff51afd7ed558ccdull;
        }
        return static_cast<size_t>(h ^ (h >> 29));
    }
};

// A draw's camera arguments, and its stack pointer (to tell stack temporaries).
struct Args {
    uint32_t sp, pos, nrm, tex;
};

struct Recording {
    Tape tape;
    // The tape as a replay sends it (made at the first repeat): runs of gather-pipe writes joined
    // into one burst each, and the ops a game load covers left out (the load sends its own).
    std::vector<uint32_t> program;
    // For each kBurstByRef burst of program, in order: a count, then offset/length pairs (Compile).
    std::vector<uint32_t> copySpans;
    Args args{};
    bool recorded = false;
    bool compiled = false;
    bool unusable = false; // set by Compile: can't be replayed after all
};

// What the checks have seen of one texture-matrix load (a game loader called for one material with
// the same arguments): how often what it sent was the same for another screen as in the recording,
// and whether it ever differed (then it depends on the camera and a replay calls it again).
struct LoadInfo {
    uint32_t same = 0;
    bool dependent = false;
    // Its recorded output can't be sent again with another screen's matrices (see NativeLoad).
    bool nativeBad = false;
};
// A load is sent as recorded once it was the same this many times and never differed.
constexpr uint32_t kTrustLoad = 8;

// Every load's record, by signature. It is looked up for each load mark of each recorded draw and
// again when the tape is compiled (about 1,800 times a frame at 8 screens), so it is one open table
// (linear probing, at most half full) instead of a hash map with a heap block per load. A pointer
// or reference into it is only good until the next insert.
class LoadTable {
public:
    LoadInfo* Find(uint64_t signature) {
        if (m_slots.empty()) {
            return nullptr;
        }
        const uint64_t key = signature != 0 ? signature : 1; // 0 marks a free slot
        for (size_t i = key & m_mask;; i = (i + 1) & m_mask) {
            Slot& slot = m_slots[i];
            if (slot.key == key) {
                return &slot.info;
            }
            if (slot.key == 0) {
                return nullptr;
            }
        }
    }
    LoadInfo& operator[](uint64_t signature) {
        if (LoadInfo* found = Find(signature)) {
            return *found;
        }
        if ((m_used + 1) * 2 > m_slots.size()) {
            Grow();
        }
        ++m_used;
        return *Place(signature != 0 ? signature : 1);
    }
    void clear() {
        if (m_used != 0) {
            std::fill(m_slots.begin(), m_slots.end(), Slot{});
            m_used = 0;
        }
    }

private:
    struct Slot {
        uint64_t key = 0;
        LoadInfo info;
    };
    LoadInfo* Place(uint64_t key) {
        size_t i = key & m_mask;
        while (m_slots[i].key != 0) {
            i = (i + 1) & m_mask;
        }
        m_slots[i].key = key;
        return &m_slots[i].info;
    }
    void Grow() {
        std::vector<Slot> old = std::move(m_slots);
        m_slots.assign(old.empty() ? 2048 : old.size() * 2, Slot{});
        m_mask = m_slots.size() - 1;
        for (const Slot& slot : old) {
            if (slot.key != 0) {
                *Place(slot.key) = slot.info;
            }
        }
    }
    std::vector<Slot> m_slots;
    size_t m_mask = 0;
    size_t m_used = 0;
};

struct KeyState {
    uint32_t okChecks = 0;
    uint32_t sinceVerify = 0;
    uint32_t lastRepeatFrame = 0;
    uint32_t failures = 0;
    // The frame of its latest first draw, and that draw's place in the pool (valid in that frame).
    uint32_t drawnFrame = 0;
    uint32_t recording = 0;
    bool hadRepeat = false;
    bool banned = false;
};

enum Counter {
    kDraws,
    kFirstRecorded,
    kFirstPlain,
    kReplayed,
    kCheckedOk,
    kCheckedBad,
    kPlainZSort,
    kPlainBanned,
    kPlainUnsupported,
    kPlainNoRecording,
    kCompiles,
    kCounterCount
};
const char* const kCounterNames[kCounterCount] = {"draws",        "first recorded", "first plain",    "replayed",
                                                  "check ok",     "check MISMATCH", "plain: z-sort",  "plain: banned",
                                                  "plain: tape unsupported", "plain: no recording",
                                                  "of which compile"};

struct State {
    std::vector<Recording> pool;
    uint32_t poolUsed = 0;
    std::unordered_map<Key, KeyState, KeyHash> keys;
    LoadTable loads;
    uint64_t loadsAsRecorded = 0, loadsCalled = 0, loadsNative = 0;
    uint64_t marksWithState = 0, marksWithout = 0;
    Tape predicted, real;
    bool inDraw = false;
    uint32_t frameNo = 1;
    bool drewThisFrame = false;
    uint32_t framesWithDraws = 0;
    uint64_t counts[kCounterCount] = {};
    uint64_t ticks[kCounterCount] = {}; // time-stamp counter; Report turns them into ms
    uint64_t tapeWords = 0;
    std::map<std::string, uint64_t> causes;
    uint32_t causeLogs = 0;
    // Per loader: loads compared with the recording in a check, and what first differed.
    // (Keyed by a number, see CountCheckedLoad; the value is the label and the count.)
    std::unordered_map<uint64_t, std::pair<std::string, uint64_t>> loadStats;
    // Survey.
    std::map<std::string, uint64_t> opCounts;
    std::map<uint32_t, uint64_t> memWrites; // guest address (word) -> draws that changed it
    uint64_t memSamples = 0;
    uint64_t drawSeq = 0;
    std::vector<uint8_t> ram1, ram2;
    std::vector<uint8_t> scratchBytes, runA, runB;
    std::vector<uint32_t> scratchSpans;
};
State g;

// MKW_DRAW_REPLAY_PROFILE=1: where a replay's time goes, by kind of op (time-stamp counter).
enum ProfileSlot { kProfFifo, kProfClosure, kProfSetArray, kProfDisplayList, kProfMtxIndx, kProfMtxImm, kProfTexObj,
                   kProfLight, kProfVerbatim, kProfRestore, kProfFog, kProfTexSrt, kProfEnvMtx, kProfSlotCount };
const char* const kProfNames[kProfSlotCount] = {"gather pipe", "GX calls", "GXSetArray", "display lists", "indexed matrices",
                                                "immediate matrices", "texture objects", "lights", "as recorded",
                                                "state restore", "fog load", "texture-matrix loads",
                                                "environment matrices"};
uint64_t g_profTicks[kProfSlotCount];
uint64_t g_profCount[kProfSlotCount];
uint64_t g_profStartTsc = 0;
Clock::time_point g_profStartTime;
bool Profiling() {
    static const bool on = [] {
        const char* v = EnvSwitches::Get("MKW_DRAW_REPLAY_PROFILE");
        return v != nullptr && *v != 0 && std::strcmp(v, "0") != 0;
    }();
    return on;
}
struct Prof {
    explicit Prof(ProfileSlot slot) : m_slot(slot), m_start(Profiling() ? __builtin_ia32_rdtsc() : 0) {}
    ~Prof() {
        if (m_start != 0) {
            g_profTicks[m_slot] += __builtin_ia32_rdtsc() - m_start;
            ++g_profCount[m_slot];
        }
    }
    ProfileSlot m_slot;
    uint64_t m_start;
};
uint32_t ClosureWords(const uint32_t* c) { return kTapeClosureHeaderWords + (c[1] + 3) / 4; }

// An op only a program holds (Compile): an environment-map texture matrix the per-shape matrix
// code loaded, made again for this screen. Words: op, the shape's data, the matrix id, its type.
constexpr uint32_t kTapeEnvMtx = 0x40;
constexpr uint32_t kEnvMtxWords = 4;

// Words of the op at w (0: not an op).
uint32_t OpWords(const uint32_t* w) {
    switch (w[0] & 0xFF) {
    case kTapeFifo: return 2;
    case kTapeBurst: return 2 + (w[1] + 3) / 4;
    case kTapeClosure: return 1 + ClosureWords(w + 1);
    case kTapeNative: return kTapeNativeHeaderWords + ClosureWords(w + kTapeNativeHeaderWords);
    case kTapeGuest: return GuestWords(w[0]);
    case kTapeEnvMtx: return kEnvMtxWords;
    default: return 0;
    }
}

const char* NativeName(uint32_t id) {
    switch (id) {
    case GxRecord::kNativeSetArray: return "GXSetArray";
    case GxRecord::kNativeCallDisplayList: return "GXCallDisplayList";
    case GxRecord::kNativeLoadPosMtxImm: return "GXLoadPosMtxImm";
    case GxRecord::kNativeLoadNrmMtxImm: return "GXLoadNrmMtxImm";
    case GxRecord::kNativeLoadTexMtxImm: return "GXLoadTexMtxImm";
    case GxRecord::kNativeLoadPosMtxIndx: return "GXLoadPosMtxIndx";
    case GxRecord::kNativeLoadNrmMtxIndx3x3: return "GXLoadNrmMtxIndx3x3";
    case GxRecord::kNativeLoadLightObjImm: return "GXLoadLightObjImm";
    case GxRecord::kNativeSetFog: return "GXSetFog";
    case GxRecord::kNativeLoadTexObj: return "GXLoadTexObj";
    default: return "?";
    }
}

// "file.cpp:line" of a recorded GX call type.
std::string ClosureName(uint32_t typeIndex) {
    const auto& names = GxRecord::SubmitNames();
    const char* name = typeIndex < names.size() ? names[typeIndex] : "?";
    const char* at = std::strstr(name, "lambda at ");
    std::string where = at != nullptr ? std::string(at + 10) : std::string(name);
    const size_t slash = where.find_last_of("/\\");
    if (slash != std::string::npos) where = where.substr(slash + 1);
    while (!where.empty() && (where.back() == ']' || where.back() == ')')) where.pop_back();
    const size_t colon = where.find_last_of(':'); // drop the column
    if (colon != std::string::npos && where.find(':') != colon) where = where.substr(0, colon);
    return where;
}

// Where a pointer argument of a recorded draw points.
enum class Where { PosArray, NrmArray, TexArray, Stack, Other };

// The arrays' sizes aren't known here, so a pointer belongs to the nearest array base at or below
// it, within this many bytes. A wrong guess sends a wrong address, which the checks catch.
constexpr uint32_t kArraySpan = 0x4000;
constexpr uint32_t kStackSpan = 0x10000;

Where Classify(uint32_t p, const Args& a) {
    if (p < a.sp && a.sp - p <= kStackSpan) {
        return Where::Stack;
    }
    Where best = Where::Other;
    uint32_t bestOffset = kArraySpan;
    const auto consider = [&](uint32_t base, Where w) {
        if (base != 0 && p >= base && p - base < bestOffset) {
            bestOffset = p - base;
            best = w;
        }
    };
    consider(a.pos, Where::PosArray);
    consider(a.nrm, Where::NrmArray);
    consider(a.tex, Where::TexArray);
    return best;
}

uint32_t ArrayBase(const Args& a, Where w) {
    return w == Where::PosArray ? a.pos : w == Where::NrmArray ? a.nrm : a.tex;
}

const char* WhereName(Where w) {
    switch (w) {
    case Where::PosArray: return "position array";
    case Where::NrmArray: return "normal array";
    case Where::TexArray: return "texture-matrix array";
    case Where::Stack: return "stack";
    default: return "other memory";
    }
}

// Whether a recorded GX call type was recorded in gx_vertex.cpp (or can't be told).
bool ClosureTouchesVertexState(uint32_t typeIndex) {
    static std::vector<int8_t> s_known; // -1 not looked up, 0 no, 1 yes (game thread only)
    if (typeIndex >= s_known.size()) {
        s_known.resize(typeIndex + 1, -1);
    }
    if (s_known[typeIndex] < 0) {
        const auto& names = GxRecord::SubmitNames();
        const char* name = typeIndex < names.size() ? names[typeIndex] : nullptr;
        s_known[typeIndex] = name == nullptr || std::strstr(name, "lambda at ") == nullptr ||
                                     std::strstr(name, "gx_vertex") != nullptr
                                 ? 1
                                 : 0;
    }
    return s_known[typeIndex] != 0;
}

// Sends the closure stored at c (type index, size, run, hash, bytes) again as recorded.
void SendClosure(const uint32_t* c, bool dry) {
    if (c[0] == 0xFFFFFFFFu) {
        return; // the entry recorded no call
    }
    const auto run = reinterpret_cast<void (*)(void*)>(
        static_cast<uintptr_t>(static_cast<uint64_t>(c[2]) | (static_cast<uint64_t>(c[3]) << 32)));
    if (dry) {
        GxRecord::TapeClosure(c[0], run, c + kTapeClosureHeaderWords, c[1], true);
    } else {
        // A recorded GX call reaches the worker without passing the setter hooks, so the game
        // thread's vertex-state copy can't follow it (audit C4). Only the setters in gx_vertex.cpp
        // change what the copy holds (descriptor, attribute formats, the open primitive); a call
        // recorded anywhere else (GXSetZCompLoc, a matrix or texture load) leaves the copy right.
        // Dropping it for those cost a worker sync at the next GXGetVtxDesc: about 15 a frame.
        if (ClosureTouchesVertexState(c[0])) {
            GxVtxShadow::Invalidate();
        }
        GxWorker::SubmitRecorded(run, c + kTapeClosureHeaderWords, c[1]);
    }
}

// A native entry whose recorded call is sent again as it is (its pointer argument was a stack
// temporary). In a dry run the entry goes on the tape in the same shape a real call would have.
void SendNativeVerbatim(const uint32_t* w, bool dry) {
    const uint32_t* c = w + kTapeNativeHeaderWords;
    if (dry) {
        Tape* t = GxRecord::t_tape;
        t->words.insert(t->words.end(), w, w + kTapeNativeHeaderWords + ClosureWords(c));
    } else {
        SendClosure(c, false);
    }
}

void SendNative(const uint32_t* w, const Args& first, const Args& now, bool dry) {
    const uint32_t id = w[0] >> 8;
    const uint32_t a0 = w[1], a1 = w[2], a2 = w[3];
    switch (id) {
    case GxRecord::kNativeSetArray: {
        Prof prof(kProfSetArray);
        uint32_t base = a1;
        if (base != 0) {
            if (base == first.pos) base = now.pos;
            else if (base == first.nrm) base = now.nrm;
            else if (base == first.tex) base = now.tex;
        }
        GX__SetArray_8016e32c(a0, base, a2);
        break;
    }
    case GxRecord::kNativeCallDisplayList: {
        Prof prof(kProfDisplayList);
        GX__CallDisplayList_80172f64(a0, a1);
        break;
    }
    case GxRecord::kNativeLoadPosMtxIndx: {
        Prof prof(kProfMtxIndx);
        GX__LoadPosMtxIndx_8017315c(a0, a1);
        break;
    }
    case GxRecord::kNativeLoadNrmMtxIndx3x3: {
        Prof prof(kProfMtxIndx);
        GX__LoadNrmMtxIndx3x3_801731e0(a0, a1);
        break;
    }
    case GxRecord::kNativeLoadPosMtxImm:
    case GxRecord::kNativeLoadNrmMtxImm:
    case GxRecord::kNativeLoadTexMtxImm:
    case GxRecord::kNativeLoadTexObj:
    case GxRecord::kNativeLoadLightObjImm: {
        Where where = Classify(a0, first);
        if (where != Where::Stack && (id == GxRecord::kNativeLoadTexObj || id == GxRecord::kNativeLoadLightObjImm)) {
            where = Where::Other; // only matrices come from the view matrix arrays
        }
        if (where == Where::Stack) {
            Prof prof(kProfVerbatim);
            SendNativeVerbatim(w, dry);
            if (id == GxRecord::kNativeLoadTexObj && !dry) {
                GxMarkGuestTexObjLoaded();
            }
            break;
        }
        // From a view matrix array: this screen's array. Anywhere else: the same address, read now.
        const uint32_t p = where == Where::Other ? a0 : ArrayBase(now, where) + (a0 - ArrayBase(first, where));
        Prof prof(id == GxRecord::kNativeLoadTexObj ? kProfTexObj : id == GxRecord::kNativeLoadLightObjImm ? kProfLight
                                                                                                         : kProfMtxImm);
        if (id == GxRecord::kNativeLoadPosMtxImm) GX__LoadPosMtxImm_8017310c(p, a1);
        else if (id == GxRecord::kNativeLoadNrmMtxImm) GX__LoadNrmMtxImm_80173188(p, a1);
        else if (id == GxRecord::kNativeLoadTexMtxImm) GX__LoadTexMtxImm_80173234(p, a1, a2);
        else if (id == GxRecord::kNativeLoadTexObj) GX__LoadTexObj_80170f2c(p, a1);
        else GX__LoadLightObjImm_80170320(p, a1);
        break;
    }
    default: SendNativeVerbatim(w, dry); break; // GXSetFog outside LoadFog: as recorded
    }
}

uint64_t LoadSignature(uint32_t id, uint32_t argument, uint32_t r4, uint32_t r5) {
    uint64_t h = id;
    for (uint32_t v : {argument, r4, r5}) {
        h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
        h *= 0xff51afd7ed558ccdull;
    }
    return h ^ (h >> 31);
}
uint64_t LoadSignature(const uint32_t* w) { return LoadSignature(GuestId(w[0]), w[1], w[3], w[4]); }
// What is known of a load (null: nothing yet). One lookup answers LoadTrusted and NativeLoad.
const LoadInfo* FindLoad(uint64_t signature) {
    return g.loads.Find(signature);
}
bool LoadTrusted(const LoadInfo* known) {
    return known != nullptr && !known->dependent && known->same >= kTrustLoad;
}

// MKW_DRAW_REPLAY_NATIVE=0 turns the native per-shape matrix replay off.
bool NativeEnabled() {
    static const bool s_on = [] {
        const char* v = EnvSwitches::Get("MKW_DRAW_REPLAY_NATIVE");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    return s_on;
}

// The per-shape matrix code (loader C: USA 0x800637D0) sets a shape's current matrices, its
// environment-map texture matrices and its texture scales, then calls the shape's display list.
// Everything it sends that depends on the camera comes from this screen's view matrix arrays, so a
// replay doesn't need the game's code for it: the recorded output is sent again op by op, with
//   - matrix loads from a view matrix array made again from this screen's array (SendNative), and
//   - each environment-map matrix (a GXLoadTexMtxImm of a matrix built on the stack) made again by
//     LoadEnvMtx from this screen's normal array, the way the game's code builds it.
// A load whose recorded output holds anything else from the stack is called again as before, and so
// is any load of a model whose check failed (nativeBad).
bool NativeLoad(uint32_t id, const LoadInfo* known) {
    if (id != kGuestLoadTexSrtC || !NativeEnabled()) {
        return false;
    }
    return known == nullptr || !known->nativeBad;
}

// Whether the ops a load recorded (count words at w) can be sent again as NativeLoad describes.
bool NativeEligible(const uint32_t* w, uint32_t count, const Args& first) {
    for (uint32_t i = 0; i < count;) {
        const uint32_t op = w[i] & 0xFF;
        const uint32_t len = OpWords(w + i);
        if (len == 0 || op == kTapeGuest) {
            return false;
        }
        if (op == kTapeNative) {
            const uint32_t id = w[i] >> 8;
            if ((id == GxRecord::kNativeLoadPosMtxImm || id == GxRecord::kNativeLoadNrmMtxImm) &&
                Classify(w[i + 1], first) == Where::Stack) {
                return false; // a matrix the caller computed: only the game's code knows how
            }
        }
        i += len;
    }
    return true;
}

// nw4r::math::MTX34InvTranspose (USA 0x800855D0) exactly as the translator emits it where the
// per-shape matrix code calls it: the same helper calls in the same order, so the same bits.
// out and in are guest addresses (a 3x3 and a 3x4). False: the matrix has no inverse.
bool InvTransposeAsTranslated(CpuContext* ctx, uint32_t r3, uint32_t r4) {
    PPC_FPR f0{}, f1{}, f2{}, f3{}, f4{}, f5{}, f6{}, f7{}, f8{}, f9{}, f10{}, f11{}, f12{}, f13{};
    uint32_t cr = 0;
    const uint32_t mkw_gqr0 = ctx->gqr[0];
    PpcSetPairedFprInline(f0, PPC_PsqLGqrInline<1u, 0u>(ctx, mkw_gqr0, r4));
    PpcSetPairedFprInline(f1, PPC_PsqLGqrInline<0u, 0u>(ctx, mkw_gqr0, r4 + 4));
    PpcSetPairedFprInline(f2, PPC_PsqLGqrInline<1u, 0u>(ctx, mkw_gqr0, r4 + 16));
    PpcSetPairedFprInline(f6, PPC_PsMerge10Inline(f1.d, f0.d));
    PpcSetPairedFprInline(f3, PPC_PsqLGqrInline<0u, 0u>(ctx, mkw_gqr0, r4 + 20));
    PpcSetPairedFprInline(f4, PPC_PsqLGqrInline<1u, 0u>(ctx, mkw_gqr0, r4 + 32));
    PpcSetPairedFprInline(f7, PPC_PsMerge10Inline(f3.d, f2.d));
    PpcSetPairedFprInline(f5, PPC_PsqLGqrInline<0u, 0u>(ctx, mkw_gqr0, r4 + 36));
    PpcSetPairedFprInline(f11, PPC_PsMulInline(f3.d, f6.d));
    PpcSetPairedFprInline(f8, PPC_PsMerge10Inline(f5.d, f4.d));
    PpcSetPairedFprInline(f13, PPC_PsMulInline(f5.d, f7.d));
    PpcSetPairedFprInline(f11, PPC_PsMsubInline(f1.d, f7.d, f11.d));
    PpcSetPairedFprInline(f12, PPC_PsMulInline(f1.d, f8.d));
    PpcSetPairedFprInline(f13, PPC_PsMsubInline(f3.d, f8.d, f13.d));
    PpcSetPairedFprInline(f12, PPC_PsMsubInline(f5.d, f6.d, f12.d));
    PpcSetPairedFprInline(f10, PPC_PsMulInline(f3.d, f4.d));
    PpcSetPairedFprInline(f9, PPC_PsMulInline(f0.d, f5.d));
    PpcSetPairedFprInline(f8, PPC_PsMulInline(f1.d, f2.d));
    PpcSetPairedFprInline(f10, PPC_PsMsubInline(f2.d, f5.d, f10.d));
    PpcSetPairedFprInline(f9, PPC_PsMsubInline(f1.d, f4.d, f9.d));
    PpcSetPairedFprInline(f8, PPC_PsMsubInline(f0.d, f3.d, f8.d));
    PpcSetPairedFprInline(f7, PPC_PsMulInline(f0.d, f13.d));
    PpcSetPairedFprInline(f1, PPC_PsSubInline(f1.d, f1.d));
    PpcSetPairedFprInline(f7, PPC_PsMaddInline(f2.d, f12.d, f7.d));
    PpcSetPairedFprInline(f7, PPC_PsMaddInline(f4.d, f11.d, f7.d));
    SetCRFloatResident(cr, static_cast<uint32_t>(0) & 7u, PpcGetPs0Inline(f7.d), PpcGetPs0Inline(f1.d));
    if ((cr & 0x20000000u) != 0) {
        return false;
    }
    PpcSetPairedFprInline(f0, PPC_Fres(f7.d));
    PpcSetPairedFprInline(f6, PPC_PsAddInline(f0.d, f0.d));
    PpcSetPairedFprInline(f5, PPC_PsMulInline(f0.d, f0.d));
    PpcSetPairedFprInline(f0, PPC_PsNmsubInline(f7.d, f5.d, f6.d));
    PpcSetPairedFprInline(f6, PPC_PsAddInline(f0.d, f0.d));
    PpcSetPairedFprInline(f5, PPC_PsMulInline(f0.d, f0.d));
    PpcSetPairedFprInline(f0, PPC_PsNmsubInline(f7.d, f5.d, f6.d));
    PpcSetPairedFprInline(f13, PPC_PsMuls0Inline(f13.d, f0.d));
    PpcSetPairedFprInline(f12, PPC_PsMuls0Inline(f12.d, f0.d));
    PPC_PsqStGqrInline<0u, 0u>(ctx, mkw_gqr0, r3, f13.d);
    PpcSetPairedFprInline(f11, PPC_PsMuls0Inline(f11.d, f0.d));
    PPC_PsqStGqrInline<0u, 0u>(ctx, mkw_gqr0, r3 + 12, f12.d);
    PpcSetPairedFprInline(f10, PPC_PsMuls0Inline(f10.d, f0.d));
    PPC_PsqStGqrInline<0u, 0u>(ctx, mkw_gqr0, r3 + 24, f11.d);
    PpcSetPairedFprInline(f9, PPC_PsMuls0Inline(f9.d, f0.d));
    PPC_PsqStGqrInline<1u, 0u>(ctx, mkw_gqr0, r3 + 8, f10.d);
    PpcSetPairedFprInline(f8, PPC_PsMuls0Inline(f8.d, f0.d));
    PPC_PsqStGqrInline<1u, 0u>(ctx, mkw_gqr0, r3 + 20, f9.d);
    PPC_PsqStGqrInline<1u, 0u>(ctx, mkw_gqr0, r3 + 32, f8.d);
    return true;
}

// r2-relative float constants of the USA build that the per-shape matrix code reads.
constexpr int32_t kSda2One = -29512;     // 1.0f: the diagonal when a matrix has no inverse
constexpr int32_t kSda2Zero = -29524;    // 0.0f: the rest of it
constexpr int32_t kSda2PadZero = -29540; // 0.0f: the fourth column of the 3x4 that is loaded

// One environment-map texture matrix of a shape, as the per-shape matrix code makes it (USA
// 0x800637D0 with 0x800609C0): the shape's 3x3 from this screen's normal array, or without one the
// inverse transpose of its position matrix, widened to 3x4 on the stack and loaded.
void LoadEnvMtx(CpuContext* ctx, uint32_t shape, uint32_t id, uint32_t type, const Args& now) {
    const uint32_t index = Memory::Read32(shape + 8) & 0xFFFFu;
    const uint32_t sp = ctx->gpr[1];
    const uint32_t mtx = sp - 56; // where the game's own frame keeps it
    uint32_t m[9];
    if (now.nrm != 0) {
        const uint32_t from = now.nrm + index * 36u;
        for (uint32_t k = 0; k < 9; ++k) {
            m[k] = Memory::Read32(from + 4u * k);
        }
    } else {
        const uint32_t tmp = sp - 96;
        if (InvTransposeAsTranslated(ctx, tmp, now.pos + index * 48u)) {
            for (uint32_t k = 0; k < 9; ++k) {
                m[k] = Memory::Read32(tmp + 4u * k);
            }
        } else {
            const uint32_t one = Memory::Read32(ctx->gpr[2] + kSda2One);
            const uint32_t zero = Memory::Read32(ctx->gpr[2] + kSda2Zero);
            for (uint32_t k = 0; k < 9; ++k) {
                m[k] = (k % 4u) == 0 ? one : zero;
            }
        }
    }
    const uint32_t pad = Memory::Read32(ctx->gpr[2] + kSda2PadZero);
    for (uint32_t row = 0; row < 3; ++row) {
        for (uint32_t col = 0; col < 3; ++col) {
            Memory::Write32(mtx + 16u * row + 4u * col, m[3u * row + col]);
        }
        Memory::Write32(mtx + 16u * row + 12u, pad);
    }
    GX__LoadTexMtxImm_80173234(mtx, id, type);
}

// Whether LoadResTexSrt computes any of this material's texture matrices from the camera or a
// light: an enabled texture matrix (4 flag bits each in the data's first word) with a mapping mode
// other than plain texture coordinates (the byte at +170 of its 52-byte entry; USA 0x80063370).
// Such a load is never sent as recorded, however often its output was the same: cameras that
// look the same way (all screens on the start grid) give the same matrices until they turn.
bool TexSrtUsesCamera(uint32_t texSrt) {
    if (texSrt == 0) {
        return false;
    }
    const uint32_t flags = Memory::Read32(texSrt);
    for (uint32_t i = 0; i < 8; ++i) {
        if (((flags >> (4u * i)) & 1u) != 0 && Memory::Read8(texSrt + 52u * i + 170u) != 0) {
            return true;
        }
    }
    return false;
}

// Set on a program's burst op: the worker reads the bytes from the program itself (see Compile).
constexpr uint32_t kBurstByRef = 0x100;
// MKW_DRAW_REPLAY_BYREF=0: every burst is copied into the gather-pipe record as before.
bool ByRefEnabled() {
    static const bool s_on = [] {
        const char* v = EnvSwitches::Get("MKW_DRAW_REPLAY_BYREF");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    return s_on;
}
// True while the worker may still be reading a program's bytes: nothing may change them.
bool g_refsOutstanding = false;
// Per report: bursts a replay sent by reference and as a copy, bytes of each, and why bursts
// weren't marked at Compile.
uint64_t g_burstByRef = 0, g_burstCopied = 0, g_bytesByRef = 0, g_bytesCopied = 0;
uint64_t g_compiled = 0, g_compiledNotClean = 0, g_burstsNeutral = 0, g_burstsOther = 0;

// Reads a burst as GX commands from a command boundary. Returns whether it is whole commands of
// the kinds a model draw sends, with no primitive. spans gets (offset, length) of the commands the
// game thread's vertex-state copy has to see: CP register loads and display-list calls. BP, XF and
// indexed XF loads, NOPs and cache invalidates don't touch the copy (GxVtxShadow's FeedFifo).
bool ClassifyBurst(const uint8_t* p, size_t n, std::vector<uint32_t>& spans) {
    for (size_t i = 0; i < n;) {
        const uint8_t cmd = p[i];
        size_t len = 0;
        bool forCopy = false;
        if (cmd == 0x00 || cmd == 0x48) {
            len = 1;
        } else if (cmd == 0x61 || cmd == 0x20 || cmd == 0x28 || cmd == 0x30 || cmd == 0x38) {
            len = 5;
        } else if (cmd == 0x10) {
            if (i + 3 > n) {
                return false;
            }
            len = 5 + ((static_cast<size_t>(p[i + 1]) << 8 | p[i + 2]) + 1) * 4;
        } else if (cmd == 0x08) {
            len = 6;
            forCopy = true;
        } else if (cmd == 0x40) {
            len = 9;
            forCopy = true;
        } else {
            return false;
        }
        if (i + len > n) {
            return false;
        }
        if (forCopy) {
            if (!spans.empty() && spans[spans.size() - 2] + spans.back() == i) {
                spans.back() += static_cast<uint32_t>(len); // adjoins the span before
            } else {
                spans.push_back(static_cast<uint32_t>(i));
                spans.push_back(static_cast<uint32_t>(len));
            }
        }
        i += len;
    }
    return true;
}

// Makes rec.program from rec.tape. When every burst of the recording is whole commands (so each
// starts at a command boundary), all are marked kBurstByRef: a replay has the worker read them
// from the program, and feeds the vertex-state copy only the commands it has to see (rec.copySpans:
// per burst a count, then that many offset/length pairs).
void CompileBody(Recording& rec);
void Compile(Recording& rec) {
    const uint64_t start = __builtin_ia32_rdtsc();
    CompileBody(rec);
    ++g.counts[kCompiles];
    g.ticks[kCompiles] += __builtin_ia32_rdtsc() - start;
}
void CompileBody(Recording& rec) {
    rec.compiled = true;
    rec.unusable = false;
    std::vector<uint32_t>& out = rec.program;
    out.clear();
    out.reserve(rec.tape.words.size() * 3 / 2 + 16); // the most a program can need (a lone byte: 2 words to 3)
    rec.copySpans.clear();
    const uint32_t* words = rec.tape.words.data();
    const size_t n = rec.tape.words.size();
    size_t burstAt = SIZE_MAX; // index of the open burst op in out
    size_t nativeEnd = 0;      // tape index after the ops of the load being sent natively
    uint32_t nativeShape = 0;  // that load's argument
    // The open burst's bytes: a tape of n words holds fewer than 4n bytes of gather-pipe data, so
    // the scratch never grows inside the loop and a write is one store.
    if (g.scratchBytes.size() < n * 4 + 8) {
        g.scratchBytes.resize(n * 4 + 8);
    }
    uint8_t* const bytes = g.scratchBytes.data();
    size_t byteCount = 0;
    bool allClean = true;
    const auto closeBurst = [&] {
        if (burstAt == SIZE_MAX) {
            return;
        }
        std::vector<uint32_t>& spans = g.scratchSpans;
        spans.clear();
        const bool clean = ClassifyBurst(bytes, byteCount, spans);
        allClean = allClean && clean;
        ++(clean ? g_burstsNeutral : g_burstsOther);
        if (clean) {
            out[burstAt] |= kBurstByRef;
            rec.copySpans.push_back(static_cast<uint32_t>(spans.size() / 2));
            rec.copySpans.insert(rec.copySpans.end(), spans.begin(), spans.end());
        }
        out[burstAt + 1] = static_cast<uint32_t>(byteCount);
        const size_t at = out.size();
        out.resize(at + (byteCount + 3) / 4, 0);
        std::memcpy(&out[at], bytes, byteCount);
        burstAt = SIZE_MAX;
    };
    for (size_t i = 0; i < n;) {
        const uint32_t* w = words + i;
        const uint32_t op = w[0] & 0xFF;
        if (op == kTapeFifo || op == kTapeBurst) {
            if (burstAt == SIZE_MAX) {
                burstAt = out.size();
                out.push_back(kTapeBurst);
                out.push_back(0);
                byteCount = 0;
            }
            if (op == kTapeFifo) {
                // The low `size` bytes of the value, most significant first (1, 2 or 4 of them).
                const uint32_t size = w[0] >> 8;
                const uint32_t be = __builtin_bswap32(w[1] << (8u * (4u - size)));
                std::memcpy(bytes + byteCount, &be, 4);
                byteCount += size;
                i += 2;
            } else {
                std::memcpy(bytes + byteCount, w + 2, w[1]);
                byteCount += w[1];
                i += 2 + (w[1] + 3) / 4;
            }
            continue;
        }
        if (op == kTapeGuest && GuestId(w[0]) != kGuestLoadFog) {
            const uint64_t signature = LoadSignature(w);
            const LoadInfo* const known = FindLoad(signature);
            if (LoadTrusted(known)) {
                // Doesn't depend on the camera: what it sent goes out as recorded (the ops follow).
                ++g.loadsAsRecorded;
                i += GuestWords(w[0]);
                continue;
            }
            if (NativeLoad(GuestId(w[0]), known)) {
                if (NativeEligible(w + GuestWords(w[0]), w[2], rec.args)) {
                    // Its recorded output goes out op by op, with this screen's matrices.
                    ++g.loadsNative;
                    nativeEnd = i + GuestWords(w[0]) + w[2];
                    nativeShape = w[1];
                    i += GuestWords(w[0]);
                    continue;
                }
                g.loads[signature].nativeBad = true;
            }
            ++g.loadsCalled;
            if ((w[0] & kGuestHasState) == 0) {
                // Recorded as trusted or as native, since found to need the game's code.
                rec.unusable = true;
                return;
            }
        }
        closeBurst();
        if (op == kTapeNative && i < nativeEnd && (w[0] >> 8) == GxRecord::kNativeLoadTexMtxImm &&
            Classify(w[1], rec.args) == Where::Stack) {
            out.insert(out.end(), {kTapeEnvMtx, nativeShape, w[2], w[3]});
            i += OpWords(w);
            continue;
        }
        const uint32_t len = OpWords(w);
        const size_t at = out.size();
        out.insert(out.end(), w, w + len);
        i += len;
        if (op == kTapeGuest) {
            out[at + 2] = 0;
            i += w[2]; // what the load sent: it sends its own in a replay
        }
    }
    closeBurst();
    ++g_compiled;
    g_compiledNotClean += allClean ? 0 : 1;
    if (!allClean) {
        for (size_t i = 0; i < out.size();) {
            if ((out[i] & 0xFF) == kTapeBurst) {
                out[i] &= ~kBurstByRef;
            }
            const uint32_t len = OpWords(&out[i]);
            if (len == 0) {
                break;
            }
            i += len;
        }
    }
}

// Sends a recording again for a draw with the camera arguments `now`. dry: into the open capture
// tape instead of to the GX layer.
void Send(const Recording& rec, const Args& now, CpuContext* ctx, bool dry) {
    const uint32_t* words = rec.program.data();
    const size_t n = rec.program.size();
    size_t spanAt = 0; // in rec.copySpans
    for (size_t i = 0; i < n;) {
        const uint32_t* w = words + i;
        switch (w[0] & 0xFF) {
        case kTapeFifo: {
            Prof prof(kProfFifo);
            const uint32_t size = w[0] >> 8;
            if (size == 1) GX_HLE_FIFO_Write8(static_cast<uint8_t>(w[1]));
            else if (size == 2) GX_HLE_FIFO_Write16(static_cast<uint16_t>(w[1]));
            else GX_HLE_FIFO_Write32(w[1]);
            i += 2;
            break;
        }
        case kTapeBurst: {
            Prof prof(kProfFifo);
            if (!dry && (w[0] & kBurstByRef) != 0 && ByRefEnabled()) {
                g_refsOutstanding = true;
                ++g_burstByRef;
                g_bytesByRef += w[1];
                const auto* bytes = reinterpret_cast<const uint8_t*>(w + 2);
                GX_HLE_FIFO_WriteBurstByRef(bytes, w[1], rec.copySpans.data() + spanAt + 1, rec.copySpans[spanAt]);
                spanAt += 1 + 2 * rec.copySpans[spanAt];
            } else {
                if (!dry) {
                    ++g_burstCopied;
                    g_bytesCopied += w[1];
                }
                GX_HLE_FIFO_WriteBurst(reinterpret_cast<const uint8_t*>(w + 2), w[1]);
            }
            i += 2 + (w[1] + 3) / 4;
            break;
        }
        case kTapeClosure: {
            Prof prof(kProfClosure);
            SendClosure(w + 1, dry);
            i += 1 + ClosureWords(w + 1);
            break;
        }
        case kTapeNative:
            SendNative(w, rec.args, now, dry);
            i += kTapeNativeHeaderWords + ClosureWords(w + kTapeNativeHeaderWords);
            break;
        case kTapeEnvMtx: {
            Prof prof(kProfEnvMtx);
            LoadEnvMtx(ctx, w[1], w[2], w[3], now);
            i += kEnvMtxWords;
            break;
        }
        case kTapeGuest: {
            {
                Prof prof(kProfRestore);
                RestoreState(ctx, w + kGuestHeaderWords);
            }
            Prof prof(GuestId(w[0]) == kGuestLoadFog ? kProfFog : kProfTexSrt);
            // The draw code sets the view arrays at its start; the loads read them from here.
            const uint32_t arrays = StateBlockAddress() + kViewArraysOffset;
            Memory::Write32(arrays, now.pos);
            Memory::Write32(arrays + 4, now.nrm);
            Memory::Write32(arrays + 8, now.tex);
            if (GuestId(w[0]) == kGuestLoadFog) {
                // The game's own fog load, made again for this screen: clear its cache so it loads.
                const uint32_t cache = FogCacheAddress();
                Memory::Write32(cache, Memory::Read32(cache) & ~3u);
                ctx->gpr[3] = w[1];
                G3DState_LoadFog_80063ee0(ctx);
            } else {
                // The game's own texture-matrix load: its argument points at the material's data
                // pointer, which goes in a frame of its own below the stack pointer.
                const uint32_t sp = ctx->gpr[1];
                const uint32_t frame = sp - 32;
                Memory::Write32(frame, sp);
                Memory::Write32(frame + 8, w[1]);
                ctx->gpr[1] = frame;
                ctx->gpr[3] = frame + 8;
                ctx->gpr[4] = w[3];
                ctx->gpr[5] = w[4];
                const uint32_t id = GuestId(w[0]);
                if (id == kGuestLoadResTexSrt) G3DState_LoadResTexSrt_80063410(ctx);
                else if (id == kGuestLoadTexSrtB) G3DState_LoadTexSrtB_800636c0(ctx);
                else G3DState_LoadTexSrtC_80063870(ctx);
                ctx->gpr[1] = sp;
            }
            i += GuestWords(w[0]) + w[2];
            break;
        }
        default: return; // not reached: tapes are written by the recorder
        }
    }
}

// --- Comparing a dry run with the real draw ------------------------------------------------------

// Names the gather-pipe command that holds byte `at` of `bytes` (a run of consecutive writes).
std::string FifoCommandAt(const std::vector<uint8_t>& b, size_t at) {
    size_t i = 0;
    char buf[96];
    const auto u32 = [&b](size_t k) {
        return (static_cast<uint32_t>(b[k]) << 24) | (static_cast<uint32_t>(b[k + 1]) << 16) |
               (static_cast<uint32_t>(b[k + 2]) << 8) | b[k + 3];
    };
    while (i < b.size()) {
        const uint8_t op = b[i];
        size_t len = 1;
        buf[0] = 0;
        if (op == 0x00 || op == 0x48) {
            std::snprintf(buf, sizeof(buf), "NOP");
        } else if (op == 0x08 && i + 6 <= b.size()) {
            std::snprintf(buf, sizeof(buf), "CP reg 0x%02X", b[i + 1]);
            len = 6;
        } else if (op == 0x61 && i + 5 <= b.size()) {
            std::snprintf(buf, sizeof(buf), "BP reg 0x%02X", b[i + 1]);
            len = 5;
        } else if (op == 0x10 && i + 5 <= b.size()) {
            const uint32_t h = u32(i + 1);
            const uint32_t count = ((h >> 16) & 0xFFFFu) + 1u;
            std::snprintf(buf, sizeof(buf), "XF 0x%04X x%u", h & 0xFFFFu, count);
            len = 5 + 4ull * count;
        } else if ((op == 0x20 || op == 0x28 || op == 0x30 || op == 0x38) && i + 5 <= b.size()) {
            std::snprintf(buf, sizeof(buf), "indexed load 0x%02X", op);
            len = 5;
        } else if (op == 0x40 && i + 9 <= b.size()) {
            std::snprintf(buf, sizeof(buf), "call-list command");
            len = 9;
        } else {
            return "draw or vertex data";
        }
        if (at < i + len) {
            return buf;
        }
        i += len;
    }
    return "gather-pipe data";
}

// The gather-pipe bytes of the run of FIFO ops starting at word offset `start` of a tape; returns the
// word offset after the run.
// Marks of game loads inside the run are passed over (what a load sent is data like any other).
size_t FifoRun(const uint32_t* words, size_t count, size_t start, std::vector<uint8_t>& bytes) {
    bytes.clear();
    size_t i = start;
    while (i < count) {
        const uint32_t* w = words + i;
        const uint32_t op = w[0] & 0xFF;
        if (op == kTapeGuest) {
            i += GuestWords(w[0]);
            continue;
        }
        if (op == kTapeFifo) {
            const uint32_t size = w[0] >> 8;
            for (uint32_t k = 0; k < size; ++k) {
                bytes.push_back(static_cast<uint8_t>(w[1] >> (8u * (size - 1u - k))));
            }
            i += 2;
        } else if (op == kTapeBurst) {
            const auto* p = reinterpret_cast<const uint8_t*>(w + 2);
            bytes.insert(bytes.end(), p, p + w[1]);
            i += 2 + (w[1] + 3) / 4;
        } else {
            break;
        }
    }
    return i;
}

std::string OpLabel(const uint32_t* w, const Args& args) {
    char buf[160];
    switch (w[0] & 0xFF) {
    case kTapeFifo: return "gather-pipe write";
    case kTapeBurst: return "gather-pipe burst";
    case kTapeClosure: return "GX call " + ClosureName(w[1]);
    case kTapeNative: {
        const uint32_t id = w[0] >> 8;
        if (id >= GxRecord::kNativeLoadPosMtxImm && id <= GxRecord::kNativeLoadTexMtxImm) {
            std::snprintf(buf, sizeof(buf), "%s from %s", NativeName(id), WhereName(Classify(w[1], args)));
        } else if (id == GxRecord::kNativeLoadLightObjImm || id == GxRecord::kNativeLoadTexObj) {
            const Where where = Classify(w[1], args);
            std::snprintf(buf, sizeof(buf), "%s from %s", NativeName(id),
                          WhereName(where == Where::Stack ? where : Where::Other));
        } else if (id == GxRecord::kNativeSetArray) {
            std::snprintf(buf, sizeof(buf), "GXSetArray attr %u", w[1]);
        } else {
            std::snprintf(buf, sizeof(buf), "%s", NativeName(id));
        }
        return buf;
    }
    case kTapeGuest: {
        const uint32_t id = GuestId(w[0]);
        return id == kGuestLoadFog ? "LoadFog" : id == kGuestLoadResTexSrt ? "LoadResTexSrt"
               : id == kGuestLoadTexSrtB ? "texture-matrix load B" : "texture-matrix load C";
    }
    default: return "?";
    }
}

// The words that differ between two ops of the same kind (for the log).
std::string DiffWords(const uint32_t* a, uint32_t la, const uint32_t* b, uint32_t lb) {
    std::string out = " [words " + std::to_string(la) + "/" + std::to_string(lb) + ":";
    char buf[64];
    int shown = 0;
    for (uint32_t k = 0; k < la && k < lb && shown < 10; ++k) {
        if (a[k] != b[k]) {
            std::snprintf(buf, sizeof(buf), " %u:%08X/%08X", k, a[k], b[k]);
            out += buf;
            ++shown;
        }
    }
    return out + "]";
}

// True when the two tapes would have the GX layer do the same. Otherwise `cause` names the first
// difference. p: the dry run (pointer arguments as the replay would pass them), r: the real draw.
// The mark of a game load (kTapeGuest) is passed over on either side: what counts is what was sent,
// whether a load sent it again or the replay sent it as recorded.
// Where two tapes first differ, as pointers: the words for the log are only made when they are
// wanted (Describe). A check compares every texture-matrix load of a draw as well, and the ones
// that follow the camera differ every time, so writing each difference out cost more than finding it.
struct Diff {
    enum Kind : uint8_t { kNone, kFifo, kOrder, kOp, kReplayMore, kRealMore };
    Kind kind = kNone;
    const uint32_t* a = nullptr; // the dry run's op (kReplayMore/kRealMore: the first extra op)
    const uint32_t* b = nullptr; // the real draw's op
    uint32_t la = 0, lb = 0;
    size_t fifoAt = 0; // kFifo: the differing byte, in g.runB (as left by the comparison)
};

bool Compare(const uint32_t* pw, size_t pn, const uint32_t* rw, size_t rn, Diff& diff) {
    size_t i = 0, j = 0;
    const auto isFifo = [](uint32_t op) { return op == kTapeFifo || op == kTapeBurst; };
    for (;;) {
        while (i < pn && (pw[i] & 0xFF) == kTapeGuest) i += GuestWords(pw[i]);
        while (j < rn && (rw[j] & 0xFF) == kTapeGuest) j += GuestWords(rw[j]);
        if (i >= pn || j >= rn) {
            break;
        }
        const uint32_t* a = pw + i;
        const uint32_t* b = rw + j;
        const uint32_t op = a[0] & 0xFF;
        if (isFifo(op) && isFifo(b[0] & 0xFF)) {
            // Gather-pipe data is compared as bytes, however it was split into writes.
            i = FifoRun(pw, pn, i, g.runA);
            j = FifoRun(rw, rn, j, g.runB);
            if (g.runA != g.runB) {
                size_t at = 0;
                while (at < g.runA.size() && at < g.runB.size() && g.runA[at] == g.runB[at]) {
                    ++at;
                }
                diff.kind = Diff::kFifo;
                diff.fifoAt = std::min(at, g.runB.empty() ? 0 : g.runB.size() - 1);
                return false;
            }
            continue;
        }
        if (op != (b[0] & 0xFF)) {
            diff.kind = Diff::kOrder;
            diff.a = a;
            diff.b = b;
            return false;
        }
        const uint32_t la = OpWords(a), lb = OpWords(b);
        bool same = true;
        switch (op) {
        case kTapeClosure:
            same = la == lb && std::memcmp(a, b, la * 4ull) == 0;
            break;
        case kTapeNative: {
            const uint32_t id = a[0] >> 8;
            if (a[0] != b[0]) {
                same = false;
            } else if (id == GxRecord::kNativeSetArray || id == GxRecord::kNativeCallDisplayList) {
                // Their recorded call only repeats the arguments.
                same = a[1] == b[1] && a[2] == b[2] && a[3] == b[3];
            } else if (id == GxRecord::kNativeLoadPosMtxIndx || id == GxRecord::kNativeLoadNrmMtxIndx3x3) {
                same = la == lb && std::memcmp(a, b, la * 4ull) == 0;
            } else if (id == GxRecord::kNativeLoadTexObj) {
                // Its recorded call: the object's address, the texture map, the object's 32 bytes and
                // a "has bytes" flag followed by three padding bytes (which hold whatever was there).
                constexpr uint32_t c = kTapeNativeHeaderWords + kTapeClosureHeaderWords;
                same = la == lb && la == c + 11 && a[2] == b[2] && a[4] == b[4] && a[5] == b[5] && a[6] == b[6] &&
                       a[7] == b[7] && std::memcmp(a + c, b + c, 10 * 4) == 0 && (a[c + 10] & 0xFF) == (b[c + 10] & 0xFF);
            } else {
                // The recorded call holds the values read through the pointer; the pointer itself
                // (argument 0; GXSetFog: argument 1) needn't be equal.
                const uint32_t ptrArg = id == GxRecord::kNativeSetFog ? 2 : 1;
                same = la == lb;
                for (uint32_t k = 1; same && k < la; ++k) {
                    same = k == ptrArg || a[k] == b[k];
                }
            }
            break;
        }
        default: same = false; break;
        }
        if (!same) {
            diff.kind = Diff::kOp;
            diff.a = a;
            diff.b = b;
            diff.la = la;
            diff.lb = lb;
            return false;
        }
        i += la;
        j += lb;
    }
    if (i < pn || j < rn) {
        diff.kind = i < pn ? Diff::kReplayMore : Diff::kRealMore;
        diff.a = i < pn ? pw + i : rw + j;
        return false;
    }
    return true;
}

// The difference in words. Call it before the next comparison (kFifo reads g.runB).
void Describe(const Diff& diff, const Args& now, std::string& cause, std::string& detail) {
    switch (diff.kind) {
    case Diff::kFifo: cause = "gather pipe: " + FifoCommandAt(g.runB, diff.fifoAt); break;
    case Diff::kOrder: cause = "order: " + OpLabel(diff.a, now) + " vs " + OpLabel(diff.b, now); break;
    case Diff::kOp:
        cause = OpLabel(diff.b, now);
        detail = DiffWords(diff.a, diff.la, diff.b, diff.lb);
        break;
    case Diff::kReplayMore: cause = "replay has more: " + OpLabel(diff.a, now); break;
    case Diff::kRealMore: cause = "real draw has more: " + OpLabel(diff.a, now); break;
    default: break;
    }
}

// Counts one checked load for the report ("<loader>: same as recorded" or "<loader>: differs at
// <op>"). The count is kept under a number made from what the label is made from, and the label
// itself is only written the first time that number is seen in a report.
void CountCheckedLoad(const uint32_t* load, const Diff& diff, const Args& now) {
    uint64_t key = GuestId(load[0]);
    bool plain = true; // the label follows from the key alone
    if (diff.kind == Diff::kOp) {
        const uint32_t* b = diff.b;
        const uint32_t op = b[0] & 0xFF;
        uint64_t what = b[0];
        if (op == kTapeClosure) {
            what = (static_cast<uint64_t>(b[1]) << 8) | op; // the call type
        } else if (op == kTapeNative) {
            const uint32_t id = b[0] >> 8;
            if (id == GxRecord::kNativeSetArray) {
                what |= static_cast<uint64_t>(b[1]) << 32; // the attribute
            } else if ((id >= GxRecord::kNativeLoadPosMtxImm && id <= GxRecord::kNativeLoadTexMtxImm) ||
                       id == GxRecord::kNativeLoadLightObjImm || id == GxRecord::kNativeLoadTexObj) {
                what |= (static_cast<uint64_t>(Classify(b[1], now)) + 1) << 32; // where its pointer points
            }
        }
        key |= (what << 8) | 0x80;
    } else if (diff.kind != Diff::kNone) {
        plain = false;
    }
    std::string label;
    if (!plain) {
        std::string cause, detail;
        Describe(diff, now, cause, detail);
        label = OpLabel(load, now) + ": differs at " + cause;
        key = (std::hash<std::string>{}(label) << 1) | 1ull;
        key |= 1ull << 63;
    }
    auto& stat = g.loadStats[key];
    if (stat.second++ == 0) {
        if (plain && diff.kind == Diff::kNone) {
            label = OpLabel(load, now) + ": same as recorded";
        } else if (plain) {
            label = OpLabel(load, now) + ": differs at " + OpLabel(diff.b, now);
        }
        stat.first = std::move(label);
    }
}

// --- Survey ---------------------------------------------------------------------------------------

void SurveyTape(const Tape& t, const Args& args) {
    const uint32_t* words = t.words.data();
    for (size_t i = 0; i < t.words.size();) {
        const uint32_t* w = words + i;
        const uint32_t len = OpWords(w);
        if (len == 0) {
            break;
        }
        ++g.opCounts[OpLabel(w, args)];
        i += len;
    }
}

constexpr uint32_t kMem1 = 0x80000000u, kMem1Size = 0x01800000u;
constexpr uint32_t kMem2 = 0x90000000u, kMem2Size = 0x04000000u;
constexpr uint64_t kSurveyEvery = 1009; // draws between memory samples

bool SnapshotRam() {
    try {
        const uint8_t* m1 = Memory::GetPointer(kMem1, kMem1Size);
        const uint8_t* m2 = Memory::GetPointer(kMem2, kMem2Size);
        if (m1 == nullptr || m2 == nullptr) {
            return false;
        }
        g.ram1.assign(m1, m1 + kMem1Size);
        g.ram2.assign(m2, m2 + kMem2Size);
        return true;
    } catch (...) {
        return false;
    }
}

void DiffRam(uint32_t base, const std::vector<uint8_t>& before, uint32_t sp) {
    const uint8_t* now = Memory::GetPointer(base, before.size());
    const size_t words = before.size() / 8;
    for (size_t k = 0; k < words; ++k) {
        uint64_t x, y;
        std::memcpy(&x, before.data() + k * 8, 8);
        std::memcpy(&y, now + k * 8, 8);
        if (x == y) {
            continue;
        }
        for (uint32_t half = 0; half < 2; ++half) {
            const uint32_t addr = base + static_cast<uint32_t>(k * 8) + half * 4;
            if (std::memcmp(before.data() + k * 8 + half * 4, now + k * 8 + half * 4, 4) == 0) {
                continue;
            }
            if (addr < sp && sp - addr <= kStackSpan) {
                continue; // the draw's own stack frames
            }
            ++g.memWrites[addr];
        }
    }
}

// --- The draw wrapper -----------------------------------------------------------------------------

double Ms(Clock::time_point since) { return std::chrono::duration<double, std::milli>(Clock::now() - since).count(); }

void Original(CpuContext* ctx) { MKW_GUEST_NEXT(80069000)(ctx); }

// The wrapper's own timers read the time-stamp counter (two clock reads per draw cost more than the
// rest of its bookkeeping).
uint64_t Ticks() { return __builtin_ia32_rdtsc(); }
void Count(Counter c, uint64_t since) {
    ++g.counts[c];
    g.ticks[c] += Ticks() - since;
}

void Plain(CpuContext* ctx, Counter c) {
    const uint64_t start = Ticks();
    g.inDraw = true;
    Original(ctx);
    g.inDraw = false;
    Count(c, start);
}

Recording& NewRecording(KeyState& ks) {
    if (g.poolUsed == g.pool.size()) {
        g.pool.emplace_back();
    }
    Recording& rec = g.pool[g.poolUsed];
    ks.drawnFrame = g.frameNo;
    ks.recording = g.poolUsed++;
    rec.tape.Clear();
    rec.recorded = false;
    rec.compiled = false;
    return rec;
}

// After a checked repeat: for each texture-matrix load, was what it sent for this screen (real) the
// same as in the recording (first)? failed: the check didn't pass, so nothing here is trusted.
void ObserveLoads(const Tape& first, const Tape& real, const Args& now, bool failed) {
    const auto next = [](const Tape& t, size_t& i) -> const uint32_t* {
        while (i < t.words.size()) {
            const uint32_t* w = t.words.data() + i;
            const uint32_t len = OpWords(w);
            if (len == 0) {
                break;
            }
            i += len;
            if ((w[0] & 0xFF) == kTapeGuest) {
                return w;
            }
        }
        return nullptr;
    };
    size_t i = 0, j = 0;
    for (;;) {
        const uint32_t* a = next(first, i);
        const uint32_t* b = next(real, j);
        if (a == nullptr) {
            break;
        }
        if (GuestId(a[0]) == kGuestLoadFog && (b == nullptr || GuestId(b[0]) == kGuestLoadFog)) {
            continue;
        }
        LoadInfo& info = g.loads[LoadSignature(a)];
        info.nativeBad = info.nativeBad || failed;
        if (failed || b == nullptr || GuestId(a[0]) != GuestId(b[0]) || a[1] != b[1] || a[3] != b[3] || a[4] != b[4]) {
            info.dependent = true; // the loads don't line up: don't trust any of them
            if (b == nullptr) {
                continue;
            }
            g.loads[LoadSignature(b)].dependent = true;
            continue;
        }
        Diff diff;
        if (Compare(a + GuestWords(a[0]), a[2], b + GuestWords(b[0]), b[2], diff)) {
            ++info.same;
        } else {
            info.dependent = true;
        }
        CountCheckedLoad(a, diff, now);
    }
}

// A repeat drawn as usual and compared with a dry run of the replay. Returns whether they matched.
bool CheckedRepeat(CpuContext* ctx, Recording& rec, const Args& now, const Key& key) {
    const uint64_t start = Ticks();
    const CpuContext saved = *ctx;
    g.predicted.Clear();
    g.inDraw = true;
    InvalidateG3dState(ctx);
    if (!rec.compiled) {
        Compile(rec);
    }
    {
        GxRecord::TapeScope scope(g.predicted, GxRecord::Mode::Capture);
        Send(rec, now, ctx, true);
    }
    *ctx = saved;
    InvalidateG3dState(ctx);
    *ctx = saved;
    g.real.Clear();
    {
        GxRecord::TapeScope scope(g.real);
        Original(ctx);
    }
    g.inDraw = false;
    Diff diff;
    const bool ok = !g.predicted.unsupported && !g.real.unsupported &&
                    Compare(g.predicted.words.data(), g.predicted.words.size(), g.real.words.data(),
                            g.real.words.size(), diff);
    std::string cause, detail;
    if (!ok) {
        Describe(diff, now, cause, detail); // before ObserveLoads compares again
    }
    ObserveLoads(rec.tape, g.real, now, !ok);
    if (!ok) {
        if (cause.empty()) {
            cause = "a GX call that can't be sent again";
        }
        ++g.causes[cause];
        if (g.causeLogs < 40) {
            ++g.causeLogs;
            RT_LOGF("draw-replay", "mismatch: model 0x%08X mode 0x%X (opa 0x%08X xlu 0x%08X repl 0x%08X): %s%s\n",
                    key.mdl, key.mode, key.opa, key.xlu, key.repl, cause.c_str(), detail.c_str());
        }
    }
    Count(ok ? kCheckedOk : kCheckedBad, start);
    return ok;
}

void Replay(CpuContext* ctx, Recording& rec, const Args& now) {
    const uint64_t start = Ticks();
    if (!rec.compiled) {
        Compile(rec);
    }
    // The game's own loads a replay calls run from the same cache state as when they were recorded.
    InvalidateG3dState(ctx);
    g.inDraw = true;
    Send(rec, now, ctx, false);
    g.inDraw = false;
    InvalidateG3dState(ctx);
    Count(kReplayed, start);
}

// The draw as usual, from a clean G3DState cache, put on rec's tape.
void RecordedDraw(CpuContext* ctx, Recording& rec, const Args& now, bool survey) {
    const uint64_t start = Ticks();
    const CpuContext saved = *ctx;
    InvalidateG3dState(ctx);
    *ctx = saved;
    const bool sample = survey && (++g.drawSeq % kSurveyEvery) == 0 && SnapshotRam();
    g.inDraw = true;
    {
        GxRecord::TapeScope scope(rec.tape);
        Original(ctx);
    }
    g.inDraw = false;
    rec.args = now;
    rec.recorded = true;
    g.tapeWords += rec.tape.words.size();
    if (sample) {
        // What the draw left behind once its caches are invalid again (what a replay must match).
        const CpuContext after = *ctx;
        InvalidateG3dState(ctx);
        *ctx = after;
        DiffRam(kMem1, g.ram1, now.sp);
        DiffRam(kMem2, g.ram2, now.sp);
        ++g.memSamples;
    }
    if (survey) {
        SurveyTape(rec.tape, now);
    }
    Count(kFirstRecorded, start);
}

void Report() {
    const double f = g.framesWithDraws;
    // Ticks to ms, from the time since the last report (the first one: since the first frame).
    const uint64_t tsc = __builtin_ia32_rdtsc();
    const double msPerTick = g_profStartTsc != 0 ? Ms(g_profStartTime) / static_cast<double>(tsc - g_profStartTsc) : 0.0;
    g_profStartTsc = tsc;
    g_profStartTime = Clock::now();
    char line[900];
    int len = std::snprintf(line, sizeof(line), "per frame:");
    for (int c = 0; c < kCounterCount; ++c) {
        if (g.counts[c] == 0) {
            continue;
        }
        len += std::snprintf(line + len, sizeof(line) - len, " | %s %.1f (%.3f ms)", kCounterNames[c], g.counts[c] / f,
                             g.ticks[c] * msPerTick / f);
    }
    if (g_compiled != 0) {
        RT_LOGF("draw-replay",
                "  bursts per frame: %.1f by reference (%.0f bytes), %.1f copied (%.0f bytes) | compiled %.1f, "
                "%.1f not whole-command | bursts marked %.1f, not marked %.1f\n",
                g_burstByRef / f, g_bytesByRef / f, g_burstCopied / f, g_bytesCopied / f, g_compiled / f,
                g_compiledNotClean / f, g_burstsNeutral / f, g_burstsOther / f);
        g_burstByRef = g_burstCopied = g_bytesByRef = g_bytesCopied = 0;
        g_compiled = g_compiledNotClean = g_burstsNeutral = g_burstsOther = 0;
    }
    if (g.loadsAsRecorded + g.loadsCalled + g.loadsNative != 0) {
        len += std::snprintf(line + len, sizeof(line) - len,
                             " | texture-matrix loads: %.1f as recorded, %.1f native, %.1f called again",
                             g.loadsAsRecorded / f, g.loadsNative / f, g.loadsCalled / f);
        len += std::snprintf(line + len, sizeof(line) - len, " | loads recorded: %.1f with state, %.1f without",
                             g.marksWithState / f, g.marksWithout / f);
        g.marksWithState = g.marksWithout = 0;
        g.loadsAsRecorded = g.loadsCalled = g.loadsNative = 0;
    }
    if (g.counts[kFirstRecorded] != 0) {
        len += std::snprintf(line + len, sizeof(line) - len, " | tape %.0f words/recording",
                             static_cast<double>(g.tapeWords) / g.counts[kFirstRecorded]);
    }
    RT_LOGF("draw-replay", "%s\n", line);
    std::vector<std::pair<uint64_t, std::string>> causes;
    for (const auto& [k, v] : g.causes) causes.emplace_back(v, k);
    std::sort(causes.rbegin(), causes.rend());
    for (size_t i = 0; i < causes.size() && i < 12; ++i) {
        RT_LOGF("draw-replay", "  mismatch cause: %.2f per frame  %s\n", causes[i].first / f, causes[i].second.c_str());
    }
    std::map<std::string, uint64_t> loadCauses; // by label, in the label's order
    for (const auto& [key, stat] : g.loadStats) {
        loadCauses[stat.first] += stat.second;
    }
    for (const auto& [k, v] : loadCauses) {
        RT_LOGF("draw-replay", "  checked load: %.2f per frame  %s\n", v / f, k.c_str());
    }
    g.loadStats.clear();
    if (GetMode() == Mode::Survey) {
        std::vector<std::pair<uint64_t, std::string>> ops;
        for (const auto& [k, v] : g.opCounts) ops.emplace_back(v, k);
        std::sort(ops.rbegin(), ops.rend());
        for (const auto& [count, name] : ops) {
            RT_LOGF("draw-replay", "  survey op: %.1f per frame  %s\n", count / f, name.c_str());
        }
        RT_LOGF("draw-replay", "  survey memory: %llu draws sampled, %zu words changed outside the stack\n",
                static_cast<unsigned long long>(g.memSamples), g.memWrites.size());
        // Runs of neighbouring words, most often changed first.
        struct Run {
            uint32_t first, last;
            uint64_t hits;
        };
        std::vector<Run> runs;
        for (const auto& [addr, hits] : g.memWrites) {
            if (!runs.empty() && addr - runs.back().last <= 16) {
                runs.back().last = addr;
                runs.back().hits = std::max(runs.back().hits, hits);
            } else {
                runs.push_back({addr, addr, hits});
            }
        }
        std::sort(runs.begin(), runs.end(), [](const Run& a, const Run& b) { return a.hits > b.hits; });
        for (size_t i = 0; i < runs.size() && i < 40; ++i) {
            RT_LOGF("draw-replay", "  survey memory: 0x%08X-0x%08X changed in %llu of %llu sampled draws\n", runs[i].first,
                    runs[i].last + 3, static_cast<unsigned long long>(runs[i].hits),
                    static_cast<unsigned long long>(g.memSamples));
        }
        g.opCounts.clear();
    }
    if (Profiling()) {
        for (int k = 0; k < kProfSlotCount; ++k) {
            if (g_profCount[k] != 0 && msPerTick != 0.0) {
                RT_LOGF("draw-replay", "  replay profile: %-20s %.1f per frame, %.3f ms per frame\n", kProfNames[k],
                        g_profCount[k] / f, g_profTicks[k] * msPerTick / f);
            }
            g_profTicks[k] = 0;
            g_profCount[k] = 0;
        }
    }
    std::fill(std::begin(g.counts), std::end(g.counts), 0);
    std::fill(std::begin(g.ticks), std::end(g.ticks), 0);
    g.tapeWords = 0;
    g.causes.clear();
    g.framesWithDraws = 0;
}

} // namespace

// draw_replay_study.cpp's end-of-frame call (vi.cpp, before each frame ends).
void DrawReplayEndFrame() {
    if (GetMode() == Mode::Off) {
        return;
    }
    if (g_refsOutstanding) {
        // The worker reads this frame's programs in place; the next frame compiles into them.
        GxWorker::Sync();
        g_refsOutstanding = false;
    }
    g.poolUsed = 0;
    ++g.frameNo;
    if (g_profStartTsc == 0) {
        g_profStartTsc = __builtin_ia32_rdtsc();
        g_profStartTime = Clock::now();
    }
    if (!g.drewThisFrame) {
        // No models this frame (loading, a scene change): what was learned is about models that may
        // be gone, so it starts over.
        g.keys.clear();
        g.loads.clear();
        return;
    }
    g.drewThisFrame = false;
    if (++g.framesWithDraws >= 240) {
        Report();
    }
}

extern "C" void DrawResMdlDirectly_80069000(CpuContext* ctx) {
    if (DrawReplayStudyModel(ctx, &Original)) {
        return;
    }
    const Mode mode = GetMode();
    if (mode == Mode::Off || g.inDraw || GxRecord::Active() || !GxWorker::ShouldDefer()) {
        Original(ctx);
        return;
    }
    // r3 points at the model handle (a pointer to the model's data).
    const Key key{Memory::Read32(ctx->gpr[3]), ctx->gpr[7], ctx->gpr[8], ctx->gpr[9], ctx->gpr[10]};
    const Args now{ctx->gpr[1], ctx->gpr[4], ctx->gpr[5], ctx->gpr[6]};
    g.drewThisFrame = true;
    ++g.counts[kDraws];
    // Sorted by depth: the order of the shapes follows the camera.
    if (((key.mode & 1) != 0 && key.opa != 0) || ((key.mode & 2) != 0 && key.xlu != 0)) {
        Plain(ctx, kPlainZSort);
        return;
    }
    // One lookup per draw: a key's state also says where this frame's first draw of it is.
    KeyState& ks = g.keys[key];
    const bool first = ks.drawnFrame != g.frameNo;
    if (mode != Mode::Replay) {
        if (first) {
            RecordedDraw(ctx, NewRecording(ks), now, mode == Mode::Survey);
        } else {
            Recording& rec = g.pool[ks.recording];
            if (!rec.compiled && !rec.tape.unsupported) {
                Compile(rec);
            }
            if (rec.tape.unsupported || rec.unusable) {
                const CpuContext saved = *ctx;
                InvalidateG3dState(ctx);
                *ctx = saved;
                Plain(ctx, kPlainUnsupported);
            } else {
                CheckedRepeat(ctx, rec, now, key);
            }
        }
        return;
    }
    if (first) {
        const bool record = !ks.banned && ks.hadRepeat && g.frameNo - ks.lastRepeatFrame <= kRepeatMemoryFrames;
        Recording& rec = NewRecording(ks);
        if (record) {
            RecordedDraw(ctx, rec, now, false);
        } else {
            Plain(ctx, kFirstPlain);
        }
        return;
    }
    ks.hadRepeat = true;
    ks.lastRepeatFrame = g.frameNo;
    Recording& rec = g.pool[ks.recording];
    if (ks.banned) {
        Plain(ctx, kPlainBanned);
    } else if (!rec.recorded) {
        Plain(ctx, kPlainNoRecording);
    } else if (rec.tape.unsupported) {
        ks.banned = true;
        Plain(ctx, kPlainUnsupported);
    } else if (!rec.compiled && (Compile(rec), rec.unusable)) {
        Plain(ctx, kPlainUnsupported);
    } else if (rec.unusable) {
        Plain(ctx, kPlainUnsupported);
    } else if ((now.pos == 0) != (rec.args.pos == 0) || (now.nrm == 0) != (rec.args.nrm == 0) ||
               (now.tex == 0) != (rec.args.tex == 0)) {
        Plain(ctx, kPlainUnsupported); // this screen passes other view arrays than the recorded one
    } else if (ks.okChecks < kTrustChecks || ++ks.sinceVerify >= kVerifyEvery) {
        ks.sinceVerify = 0;
        if (CheckedRepeat(ctx, rec, now, key)) {
            ++ks.okChecks;
        } else if (ks.failures++ == 0) {
            ks.okChecks = 0; // its texture-matrix loads are now all called again: learn once more
        } else {
            ks.banned = true;
        }
    } else {
        Replay(ctx, rec, now);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80069000, DrawResMdlDirectly_80069000, "DrawResMdlDirectly_80069000");

// nw4r::g3d::G3DState::LoadFog(index) (PAL 0x80063EE0, USA 0x80063E40): sends the fog a material
// uses, unless its cache says that fog is loaded. While a draw is put on a tape, what the load sends
// is marked as one "load fog" entry, so a replay calls this again for its own screen instead of
// sending the first screen's fog.
namespace {
// Runs a game load with what it sends marked on the open tape as one entry (id, argument).
void MarkedGuestLoad(CpuContext* ctx, Tape* tape, uint32_t id, uint32_t argument, void (*original)(CpuContext*)) {
    const size_t at = tape->words.size();
    const bool more = id == kGuestLoadTexSrtC; // the only one with further arguments
    const uint32_t r4 = more ? ctx->gpr[4] : 0, r5 = more ? ctx->gpr[5] : 0;
    // The state is kept unless this load is known not to be called again in a replay.
    bool withState = true; // fog is always called again
    if (id != kGuestLoadFog) {
        const uint64_t signature = LoadSignature(id, argument, r4, r5);
        if (id == kGuestLoadResTexSrt && TexSrtUsesCamera(argument)) {
            g.loads[signature].dependent = true; // so it is neither trusted nor native: with state
        } else {
            const LoadInfo* const known = FindLoad(signature);
            withState = !(LoadTrusted(known) || NativeLoad(id, known));
        }
    }
    const uint32_t word0 = kTapeGuest | (id << 8) | (withState ? kGuestHasState : 0);
    const uint32_t header = GuestWords(word0);
    tape->words.resize(at + header);
    uint32_t* w = &tape->words[at];
    w[0] = word0;
    w[1] = argument;
    w[2] = 0;
    w[3] = r4;
    w[4] = r5;
    if (withState) {
        SaveState(ctx, w + kGuestHeaderWords);
    }
    if (!GxRecord::DryRun()) {
        ++(withState ? g.marksWithState : g.marksWithout);
    }
    original(ctx);
    const size_t inner = tape->words.size() - (at + header);
    if (inner == 0) {
        tape->words.resize(at); // nothing was sent (its cache had everything)
    } else {
        tape->words[at + 2] = static_cast<uint32_t>(inner);
    }
}
} // namespace

extern "C" void G3DState_LoadFog_80063ee0(CpuContext* ctx) {
    Tape* tape = GxRecord::t_tape;
    if (tape == nullptr || !g.inDraw) {
        MKW_GUEST_NEXT(80063EE0)(ctx);
        return;
    }
    MarkedGuestLoad(ctx, tape, kGuestLoadFog, ctx->gpr[3], [](CpuContext* c) { MKW_GUEST_NEXT(80063EE0)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x80063EE0, G3DState_LoadFog_80063ee0, "G3DState_LoadFog_80063ee0");

// nw4r::g3d::G3DState::LoadResTexSrt(ResTexSrt&) (PAL 0x80063410, USA 0x80063370): computes and
// loads a material's texture matrices. Environment and projection mapping use the camera, so a
// replay calls this again instead of sending the first screen's matrices. r3 points at the handle
// (the material's texture-SRT data pointer), which is what the tape keeps.
extern "C" void G3DState_LoadResTexSrt_80063410(CpuContext* ctx) {
    Tape* tape = GxRecord::t_tape;
    if (tape == nullptr || !g.inDraw) {
        MKW_GUEST_NEXT(80063410)(ctx);
        return;
    }
    MarkedGuestLoad(ctx, tape, kGuestLoadResTexSrt, Memory::Read32(ctx->gpr[3]),
                    [](CpuContext* c) { MKW_GUEST_NEXT(80063410)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x80063410, G3DState_LoadResTexSrt_80063410, "G3DState_LoadResTexSrt_80063410");

// The two texture-matrix loaders LoadMaterial's replacement variant (USA 0x80064F30) calls instead
// (PAL 0x800636C0 and 0x80063870, USA 0x80063620 and 0x800637D0; r3 points at the material handle,
// the second also takes r4 and r5 from LoadMaterial's own arguments). Marked the same way.
extern "C" void G3DState_LoadTexSrtB_800636c0(CpuContext* ctx) {
    Tape* tape = GxRecord::t_tape;
    if (tape == nullptr || !g.inDraw) {
        MKW_GUEST_NEXT(800636C0)(ctx);
        return;
    }
    MarkedGuestLoad(ctx, tape, kGuestLoadTexSrtB, Memory::Read32(ctx->gpr[3]),
                    [](CpuContext* c) { MKW_GUEST_NEXT(800636C0)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x800636C0, G3DState_LoadTexSrtB_800636c0, "G3DState_LoadTexSrtB_800636c0");

extern "C" void G3DState_LoadTexSrtC_80063870(CpuContext* ctx) {
    Tape* tape = GxRecord::t_tape;
    if (tape == nullptr || !g.inDraw) {
        MKW_GUEST_NEXT(80063870)(ctx);
        return;
    }
    MarkedGuestLoad(ctx, tape, kGuestLoadTexSrtC, Memory::Read32(ctx->gpr[3]),
                    [](CpuContext* c) { MKW_GUEST_NEXT(80063870)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x80063870, G3DState_LoadTexSrtC_80063870, "G3DState_LoadTexSrtC_80063870");
