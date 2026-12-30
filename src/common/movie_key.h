#pragma once
#include <cstddef>
#include <cstdint>

// What names a movie's HD replacement: FNV-1a of the .bik file's first 4096 bytes, which hold its header and the table
// of its frames. The launcher and the game both use it (docs/hd_media.md).
inline constexpr size_t kMovieKeyBytes = 4096;
inline uint64_t MovieKey(const void* first_bytes) {
    const uint8_t* p = static_cast<const uint8_t*>(first_bytes);
    uint64_t h = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < kMovieKeyBytes; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
}
