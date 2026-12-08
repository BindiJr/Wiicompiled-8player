#pragma once

// Hook fingerprints (docs/8-player/51-mod-support.md section 3).
//
// Every address the runtime hooks (PPC_NATIVE_OVERRIDE*, REGISTER_NATIVE_*) assumes the game's code there is
// stock. A code mod translated into the build can change that code. At start-up the original guest bytes of
// each hooked function are hashed and compared with a table generated offline from the clean image
// (translator `emit-hook-fingerprints`), and every difference is logged as a conflict.
//
// The pure part (hash, compare) has no runtime dependencies, so the host test can drive it with made-up bytes.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace HookFingerprints {

struct Row {
    uint32_t palAddress;  // PAL address, as the hook registrations name it
    uint32_t size;        // bytes hashed: up to the next function start in MAP.txt
    uint64_t hash;        // FNV-1a 64 of those bytes in this region's clean image
    bool eightPlayer;     // registered from an 8-player source file
    bool wrapper;         // REGISTER_NATIVE_WRAPPER_AS: a mod's version still runs inside the hook
    const char* name;     // registered symbol
};

uint64_t Fnv1a64(const uint8_t* data, size_t size) noexcept;

struct Mismatch {
    const Row* row;
    uint32_t address;  // in the running region
    bool unreadable;   // the address did not map or the bytes could not be read
    uint64_t actual;
};

// mapAddress turns a PAL address into the running region's (false: not mapped). read returns a pointer to
// `size` guest bytes in guest byte order, or nullptr.
using MapAddressFn = std::function<bool(uint32_t pal, uint32_t& address)>;
using ReadFn = std::function<const uint8_t*(uint32_t address, uint32_t size)>;

std::vector<Mismatch> Compare(const Row* rows, size_t count, const MapAddressFn& mapAddress, const ReadFn& read);

// The log line for one mismatch.
std::string Describe(const Mismatch& mismatch);

// Runs the check against guest memory for the running region and logs the result: one summary line, plus one
// "CONFLICT" line per mismatch. Runs once; later calls do nothing. Call after the data sections are loaded.
void RunStartupCheck();

} // namespace HookFingerprints
