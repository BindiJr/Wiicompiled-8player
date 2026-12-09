#pragma once

// GX output recorder for studies and check modes that compare what game code sends to the GX layer
// (docs/8-player/25-performance-roadmap.md phase 5, docs/8-player/32-draw-replay-study.md).
//
// Game code reaches the GX layer through gather-pipe writes (GX_HLE_FIFO_Write8/16/32/Float,
// GX_HLE_FIFO_WriteBurst), GXCallDisplayList, and native GX setters, which all record themselves for
// the GX worker with GxWorker::Submit. While a recording is open on this thread, each of those appends
// an entry to the stream:
//   Record   append, then emit as usual (to record what the original sends)
//   Capture  append and do NOT emit (FIFO and display lists only; to see what a native version would
//            send, without sending it)
// The worker thread never records: recording is per thread and only the game thread opens one.
//
// Entries are three words: kind, value, size (FIFO: one entry per byte; display list: address and
// size; submit: a hash of the captured arguments, and the call type's index in SubmitNames()).

#include <cstdint>
#include <cstring>
#include <vector>

namespace GxRecord {

enum class Mode : uint8_t { Off, Record, Capture };

// kSetArray: GXSetArray, value (attribute << 24) | stride, size the base address; its own recorded
// call follows as a kSubmit entry.
enum Kind : uint32_t { kFifo = 1, kCallDisplayList = 3, kSetZCompLoc = 4, kSubmit = 5, kSetArray = 6 };

inline thread_local Mode t_mode = Mode::Off;
inline thread_local std::vector<uint32_t>* t_stream = nullptr;

inline bool Active() noexcept { return t_mode != Mode::Off; }

// Appends an entry; returns true when the caller must not emit (capture).
inline bool Note(uint32_t kind, uint32_t value, uint32_t size) {
    if (t_stream != nullptr) {
        t_stream->push_back(kind);
        t_stream->push_back(value);
        t_stream->push_back(size);
    }
    return t_mode == Mode::Capture;
}

// ---------------------------------------------------------------------------------------------
// Tape: a recording that can be sent again (draw replay, docs/8-player/33-draw-replay.md).
// While a tape is open on this thread (TapeScope; mode Record), every GX entry appends one op, in
// order, as 32-bit words. The first word is the op in its low byte and a detail in the rest:
//   kTapeFifo     detail = write size (1, 2, 4); then the value. One gather-pipe write.
//   kTapeBurst    then the byte count and the bytes (padded to words). One gather-pipe burst.
//   kTapeClosure  one recorded GX call as the worker will run it: then the call type's index in
//                 SubmitNames(), the closure's size, its run function (two words), a spare word
//                 (0), and the bytes (padded). detail bit 0: not trivially copyable (can't be
//                 sent again).
//   kTapeNative   a GX entry point that is sent again by calling it (it has game-thread work of its
//                 own, or reads camera data through a pointer): detail = which (NativeId); then its
//                 three arguments and the closure it recorded, laid out as in kTapeClosure from the
//                 type index on (type index 0xFFFFFFFF and size 0 when it recorded none).
//   kTapeGuest    written by the tape's owner, not by the GX layer (a guest call to make again).
enum TapeOp : uint32_t { kTapeFifo = 1, kTapeBurst = 2, kTapeClosure = 3, kTapeNative = 4, kTapeGuest = 5 };
enum NativeId : uint32_t {
    kNativeSetArray = 1,       // attribute, base, stride
    kNativeCallDisplayList,    // address, size
    kNativeLoadPosMtxImm,      // matrix address, id
    kNativeLoadNrmMtxImm,      // matrix address, id
    kNativeLoadTexMtxImm,      // matrix address, id, type
    kNativeLoadPosMtxIndx,     // index, id
    kNativeLoadNrmMtxIndx3x3,  // index, id
    kNativeLoadLightObjImm,    // light address, id
    kNativeSetFog,             // type, colour address (the ranges are in the closure)
    kNativeLoadTexObj,         // texture object address, texture map
};
constexpr uint32_t kTapeNativeHeaderWords = 4;  // op, three arguments
constexpr uint32_t kTapeClosureHeaderWords = 5; // type index, size, run (2), a spare word

struct Tape {
    std::vector<uint32_t> words;
    // Set when something was recorded that can't be sent again: a closure that isn't trivially
    // copyable, or more than one closure inside one native entry.
    bool unsupported = false;
    void Clear() {
        words.clear();
        unsupported = false;
    }
};
inline thread_local Tape* t_tape = nullptr;
// A tape in capture mode: everything is put on the tape and nothing is sent (a dry run).
inline bool DryRun() noexcept { return t_mode == Mode::Capture && t_tape != nullptr; }
// Index of the open native op's closure slot (0 = none): the next closure is stored there.
inline thread_local uint32_t t_tapeNativeSlot = 0;

inline uint32_t HashBytes(const void* data, uint32_t size) {
    uint64_t h = 1469598103934665603ull;
    const auto* p = static_cast<const uint8_t*>(data);
    for (uint32_t i = 0; i < size; ++i) {
        h = (h ^ p[i]) * 1099511628211ull;
    }
    return static_cast<uint32_t>(h ^ (h >> 32));
}

inline void TapeFifo(uint32_t value, uint32_t sizeBytes) {
    if (Tape* t = t_tape) {
        t->words.push_back(kTapeFifo | (sizeBytes << 8));
        t->words.push_back(value);
    }
}
inline void TapeBurst(const uint8_t* data, uint32_t sizeBytes) {
    if (Tape* t = t_tape) {
        const size_t at = t->words.size();
        t->words.resize(at + 2 + (sizeBytes + 3) / 4, 0);
        t->words[at] = kTapeBurst;
        t->words[at + 1] = sizeBytes;
        std::memcpy(&t->words[at + 2], data, sizeBytes);
    }
}
inline void TapeClosureBody(Tape* t, size_t at, uint32_t typeIndex, void (*run)(void*), const void* closure,
                            uint32_t size) {
    const auto runBits = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(run));
    t->words.resize(at + kTapeClosureHeaderWords + (size + 3) / 4, 0);
    t->words[at] = typeIndex;
    t->words[at + 1] = size;
    t->words[at + 2] = static_cast<uint32_t>(runBits);
    t->words[at + 3] = static_cast<uint32_t>(runBits >> 32);
    // Was a hash of the bytes; nothing reads it (the bytes follow), and hashing every recorded call
    // byte by byte cost more than copying it. The word stays so the layout is unchanged.
    t->words[at + 4] = 0;
    std::memcpy(&t->words[at + kTapeClosureHeaderWords], closure, size);
}
inline void TapeClosure(uint32_t typeIndex, void (*run)(void*), const void* closure, uint32_t size, bool copyable) {
    Tape* t = t_tape;
    if (t == nullptr) {
        return;
    }
    if (!copyable) {
        t->unsupported = true;
    }
    if (t_tapeNativeSlot != 0) {
        if (t->words[t_tapeNativeSlot + 1] != 0 || t->words[t_tapeNativeSlot] != 0xFFFFFFFFu) {
            t->unsupported = true; // a second closure inside one native entry
            return;
        }
        if (t_tapeNativeSlot + kTapeClosureHeaderWords != t->words.size()) {
            t->unsupported = true; // something else was recorded in between
            return;
        }
        TapeClosureBody(t, t_tapeNativeSlot, typeIndex, run, closure, size);
        return;
    }
    const size_t at = t->words.size();
    t->words.push_back(kTapeClosure | (copyable ? 0u : 0x100u));
    TapeClosureBody(t, at + 1, typeIndex, run, closure, size);
}

// Opens a native op for the enclosing GX entry point (no-op without a tape).
class TapeNative {
public:
    TapeNative(NativeId id, uint32_t a0, uint32_t a1 = 0, uint32_t a2 = 0) {
        Tape* t = t_tape;
        if (t == nullptr || t_tapeNativeSlot != 0) {
            return;
        }
        t->words.push_back(kTapeNative | (static_cast<uint32_t>(id) << 8));
        t->words.push_back(a0);
        t->words.push_back(a1);
        t->words.push_back(a2);
        m_open = true;
        t_tapeNativeSlot = static_cast<uint32_t>(t->words.size());
        t->words.push_back(0xFFFFFFFFu); // no closure yet
        t->words.push_back(0);
        t->words.push_back(0);
        t->words.push_back(0);
        t->words.push_back(0);
    }
    ~TapeNative() {
        if (m_open) {
            t_tapeNativeSlot = 0;
        }
    }
    TapeNative(const TapeNative&) = delete;
    TapeNative& operator=(const TapeNative&) = delete;

private:
    bool m_open = false;
};

// Opens a tape for the current scope. Record: everything is also sent as usual. Capture: a dry run,
// nothing is sent (gather-pipe writes, display-list calls and recorded GX calls only go on the tape).
class TapeScope {
public:
    explicit TapeScope(Tape& tape, Mode mode = Mode::Record) noexcept
        : m_mode(t_mode), m_tape(t_tape), m_slot(t_tapeNativeSlot) {
        t_mode = mode;
        t_tape = &tape;
        t_tapeNativeSlot = 0;
    }
    ~TapeScope() {
        t_mode = m_mode;
        t_tape = m_tape;
        t_tapeNativeSlot = m_slot;
    }
    TapeScope(const TapeScope&) = delete;
    TapeScope& operator=(const TapeScope&) = delete;

private:
    Mode m_mode;
    Tape* m_tape;
    uint32_t m_slot;
};

// Suspends recording for the current scope (to send a tape again without recording it).
class Pause {
public:
    Pause() noexcept : m_mode(t_mode) { t_mode = Mode::Off; }
    ~Pause() { t_mode = m_mode; }
    Pause(const Pause&) = delete;
    Pause& operator=(const Pause&) = delete;

private:
    Mode m_mode;
};

// Names of recorded call types (GxWorker::Submit's __PRETTY_FUNCTION__, which names the lambda's
// file and line); an entry's size field is the index. Only the game thread registers.
inline std::vector<const char*>& SubmitNames() {
    static std::vector<const char*> names;
    return names;
}
inline uint32_t RegisterSubmitName(const char* name) {
    SubmitNames().push_back(name);
    return static_cast<uint32_t>(SubmitNames().size() - 1);
}

// For GxWorker::Submit: one entry per recorded call: a hash of its captured arguments' bytes, and
// which call type it is.
inline void NoteSubmit(uint32_t typeIndex, const void* closure, uint32_t size) {
    if (t_stream == nullptr) {
        return;
    }
    uint64_t h = 1469598103934665603ull;
    const auto* p = static_cast<const uint8_t*>(closure);
    for (uint32_t i = 0; i < size; ++i) {
        h = (h ^ p[i]) * 1099511628211ull;
    }
    Note(kSubmit, static_cast<uint32_t>(h ^ (h >> 32)), typeIndex);
}

// Opens a recording into `stream` for the current scope.
class Scope {
public:
    Scope(Mode mode, std::vector<uint32_t>& stream) noexcept : m_mode(t_mode), m_stream(t_stream) {
        t_mode = mode;
        t_stream = &stream;
    }
    ~Scope() {
        t_mode = m_mode;
        t_stream = m_stream;
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    Mode m_mode;
    std::vector<uint32_t>* m_stream;
};

} // namespace GxRecord
