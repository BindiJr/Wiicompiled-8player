// The pure half of hook_fingerprints.h: hashing and comparing. Built into the runtime and into the host test.
#include "hook_fingerprints.h"

#include <cinttypes>
#include <cstdio>

namespace HookFingerprints {

uint64_t Fnv1a64(const uint8_t* data, size_t size) noexcept {
    uint64_t hash = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < size; ++i) {
        hash ^= data[i];
        hash *= 0x100000001B3ull;
    }
    return hash;
}

std::vector<Mismatch> Compare(const Row* rows, size_t count, const MapAddressFn& mapAddress, const ReadFn& read) {
    std::vector<Mismatch> out;
    for (size_t i = 0; i < count; ++i) {
        const Row& row = rows[i];
        uint32_t address = 0;
        const uint8_t* bytes = mapAddress(row.palAddress, address) ? read(address, row.size) : nullptr;
        if (bytes == nullptr) {
            out.push_back({&row, address, true, 0});
            continue;
        }
        const uint64_t actual = Fnv1a64(bytes, row.size);
        if (actual != row.hash) {
            out.push_back({&row, address, false, actual});
        }
    }
    return out;
}

std::string Describe(const Mismatch& m) {
    char line[512];
    if (m.unreadable) {
        std::snprintf(line, sizeof(line),
                      "hook fingerprint: could not read the code of %s (PAL 0x%08" PRIX32 "); not checked",
                      m.row->name, m.row->palAddress);
    } else {
        std::snprintf(line, sizeof(line),
                      "CONFLICT: the code at 0x%08" PRIX32 " (%s, %s) differs from the stock game (a mod changed "
                      "it); %s",
                      m.address, m.row->name, m.row->eightPlayer ? "8-player hook" : "runtime hook",
                      m.row->wrapper ? "the mod's version runs inside our wrapper"
                                     : "our hook replaces the function, so the mod's change is lost");
    }
    return line;
}

} // namespace HookFingerprints
