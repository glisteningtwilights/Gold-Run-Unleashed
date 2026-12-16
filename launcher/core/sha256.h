#pragma once
#include <cstdint>
#include <algorithm>
#include <cstring>
#include <string>

namespace gru_launcher {
class Sha256 {
public:
    Sha256() { static const uint32_t i[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19}; std::memcpy(h_, i, sizeof h_); }
    void update(const void* data, size_t n) {
        auto p = static_cast<const uint8_t*>(data); total_ += n;
        while (n) { size_t k = std::min(n, 64 - len_); std::memcpy(buf_ + len_, p, k); len_ += k; p += k; n -= k; if (len_ == 64) { block(buf_); len_ = 0; } }
    }
    std::string hex() {
        uint64_t bits = total_ * 8; uint8_t pad = 0x80; update(&pad, 1); pad = 0; while (len_ != 56) update(&pad, 1);
        uint8_t l[8]; for (int i = 0; i < 8; i++) l[i] = uint8_t(bits >> (56 - 8 * i)); update(l, 8);
        static const char* d = "0123456789abcdef"; std::string s; for (uint32_t w : h_) for (int i = 28; i >= 0; i -= 4) s += d[(w >> i) & 15]; return s;
    }
private:
    static uint32_t rr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
    void block(const uint8_t* b) {
        static const uint32_t K[64] = {0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
            0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
            0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
            0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
        uint32_t w[64]; for (int i = 0; i < 16; i++) w[i] = uint32_t(b[4*i]) << 24 | uint32_t(b[4*i+1]) << 16 | uint32_t(b[4*i+2]) << 8 | b[4*i+3];
        for (int i = 16; i < 64; i++) { uint32_t s0 = rr(w[i-15], 7) ^ rr(w[i-15], 18) ^ (w[i-15] >> 3), s1 = rr(w[i-2], 17) ^ rr(w[i-2], 19) ^ (w[i-2] >> 10); w[i] = w[i-16] + s0 + w[i-7] + s1; }
        uint32_t a = h_[0], bb = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6], hh = h_[7];
        for (int i = 0; i < 64; i++) { uint32_t t1 = hh + (rr(e, 6) ^ rr(e, 11) ^ rr(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i], t2 = (rr(a, 2) ^ rr(a, 13) ^ rr(a, 22)) + ((a & bb) ^ (a & c) ^ (bb & c));
            hh = g; g = f; f = e; e = d + t1; d = c; c = bb; bb = a; a = t1 + t2; }
        h_[0] += a; h_[1] += bb; h_[2] += c; h_[3] += d; h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += hh;
    }
    uint32_t h_[8]; uint8_t buf_[64]; size_t len_ = 0; uint64_t total_ = 0;
};
}  // namespace gru_launcher
