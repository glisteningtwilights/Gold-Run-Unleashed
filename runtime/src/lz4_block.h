// LZ4 block decompression (the format Unity packs its asset bundles in), with the same results as LZ4_decompress_safe.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace gru {
// Returns the number of bytes written to dst, or -1 if the block is damaged or does not fit.
inline int lz4_block_decompress(const uint8_t* src, int src_size, uint8_t* dst, int dst_capacity) {
    if (!src || src_size <= 0 || dst_capacity < 0) return -1;
    const uint8_t *in = src, *const in_end = src + src_size;
    uint8_t *out = dst, *const out_end = dst + dst_capacity;
    auto length = [&](size_t& n) {   // a length of 15 in the token continues in the following bytes
        if (n != 15) return true;
        for (;;) { if (in == in_end) return false; const uint8_t b = *in++; n += b; if (b != 255) return true; }
    };
    for (;;) {
        if (in == in_end) return -1;
        const unsigned token = *in++;
        size_t literals = token >> 4;
        if (!length(literals) || literals > size_t(in_end - in) || literals > size_t(out_end - out)) return -1;
        if (literals) { std::memcpy(out, in, literals); in += literals; out += literals; }
        if (in == in_end) return int(out - dst);   // the last sequence is literals only
        if (in_end - in < 2) return -1;
        const size_t offset = in[0] | (in[1] << 8); in += 2;
        size_t match = token & 15;
        if (!length(match)) return -1;
        match += 4;
        if (!offset || offset > size_t(out - dst) || match > size_t(out_end - out)) return -1;
        const uint8_t* from = out - offset;
        if (offset >= match) { std::memcpy(out, from, match); out += match; }
        else while (match--) *out++ = *from++;   // the copy overlaps itself: it repeats the last `offset` bytes
    }
}
}  // namespace gru
