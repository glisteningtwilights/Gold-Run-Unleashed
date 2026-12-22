// ASTC decoding spread over the PC's cores. A screen full of new textures is decoded while the game waits, so large images are split between threads.
#pragma once
#include <algorithm>
#include <cstdint>
#include <thread>
#include <vector>
#include "astcenc.h"

namespace gru {
// Threads an astcenc context is made for: the cores of this PC, up to 8.
inline unsigned astc_threads() { static const unsigned n = std::clamp(std::thread::hardware_concurrency(), 1u, 8u); return n; }

// astcenc_decompress_image for a context allocated for astc_threads(). Small images are not worth starting threads for.
inline astcenc_error astc_decompress(astcenc_context* c, const uint8_t* data, size_t size, astcenc_image& img, const astcenc_swizzle& sw) {
    astcenc_decompress_reset(c);
    const unsigned n = img.dim_x * img.dim_y >= 128 * 128 ? astc_threads() : 1;
    std::vector<std::thread> helpers;
    for (unsigned i = 1; i < n; i++) helpers.emplace_back([&, i] { astcenc_decompress_image(c, data, size, &img, &sw, i); });
    const astcenc_error e = astcenc_decompress_image(c, data, size, &img, &sw, 0);
    for (auto& t : helpers) t.join();
    return e;
}
}  // namespace gru
