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
    t_stream->push_back(kind);
    t_stream->push_back(value);
    t_stream->push_back(size);
    return t_mode == Mode::Capture;
}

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
