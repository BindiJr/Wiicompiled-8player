// Stand-in for xxHash in mkw_gx_vtx_shadow_tests, which builds in the dependency-free platform
// test configuration (no pinned dependencies). The tests only need a digest that changes when the
// bytes do: 64-bit FNV-1a.
#pragma once

#include <cstddef>
#include <cstdint>

using XXH64_hash_t = uint64_t;

inline XXH64_hash_t XXH3_64bits(const void* data, size_t size) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    uint64_t hash = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < size; ++i) {
        hash = (hash ^ bytes[i]) * 0x100000001B3ull;
    }
    return hash;
}
