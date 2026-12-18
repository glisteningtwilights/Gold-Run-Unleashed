// Native OpenGL: ASTC textures. Desktop drivers (NVIDIA above all) cannot sample ASTC, and the engine uses it because an OpenGL ES 3.2 device must support it.
// ASTC storage is replaced by RGBA8 (or SRGB8_ALPHA8) storage of the same size, and uploads of ASTC blocks are decoded on the CPU (astcenc, Apache-2.0) and sent as plain pixels.
#include "gru/gles.h"
#include "gru/varargs.h"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <cstring>
#include <functional>
#include <vector>
#include "astcenc.h"

namespace gru {
namespace {

struct Block { int w, h; bool srgb; };
bool block_of(unsigned fmt, Block& b) {
    static const int dims[14][2] = {{4, 4}, {5, 4}, {5, 5}, {6, 5}, {6, 6}, {8, 5}, {8, 6}, {8, 8}, {10, 5}, {10, 6}, {10, 8}, {10, 10}, {12, 10}, {12, 12}};
    if (fmt >= 0x93B0 && fmt <= 0x93BD) { b = {dims[fmt - 0x93B0][0], dims[fmt - 0x93B0][1], false}; return true; }   // COMPRESSED_RGBA_ASTC_4x4_KHR .. 12x12
    if (fmt >= 0x93D0 && fmt <= 0x93DD) { b = {dims[fmt - 0x93D0][0], dims[fmt - 0x93D0][1], true}; return true; }    // COMPRESSED_SRGB8_ALPHA8_ASTC_4x4_KHR .. 12x12
    return false;
}
unsigned decoded_format(const Block& b) { return b.srgb ? 0x8C43 /*SRGB8_ALPHA8*/ : 0x8058 /*RGBA8*/; }

astcenc_context* context_for(const Block& b) {
    static std::vector<std::pair<unsigned, astcenc_context*>> cache; const unsigned key = unsigned(b.w << 16 | b.h << 8 | (b.srgb ? 1 : 0));
    for (auto& c : cache) if (c.first == key) return c.second;
    astcenc_config cfg; astcenc_context* ctx = nullptr;
    if (astcenc_config_init(b.srgb ? ASTCENC_PRF_LDR_SRGB : ASTCENC_PRF_LDR, unsigned(b.w), unsigned(b.h), 1, ASTCENC_PRE_FASTEST, ASTCENC_FLG_DECOMPRESS_ONLY, &cfg) != ASTCENC_SUCCESS || astcenc_context_alloc(&cfg, 1, &ctx, nullptr) != ASTCENC_SUCCESS) ctx = nullptr;
    cache.emplace_back(key, ctx); return ctx;
}
bool decode(const Block& b, const uint8_t* data, size_t size, int w, int h, uint8_t* out) {
    astcenc_context* c = context_for(b); if (!c) return false;
    astcenc_image img{}; img.dim_x = unsigned(w); img.dim_y = unsigned(h); img.dim_z = 1; img.data_type = ASTCENC_TYPE_U8; void* slice = out; img.data = &slice;
    const astcenc_swizzle sw{ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A};
    astcenc_decompress_reset(c); const astcenc_error e = astcenc_decompress_image(c, data, size, &img, &sw, 0);
    return e == ASTCENC_SUCCESS;
}
size_t compressed_size(const Block& b, int w, int h) { return size_t((w + b.w - 1) / b.w) * size_t((h + b.h - 1) / b.h) * 16; }
}  // namespace

void install_gl_astc(Machine& M, GlHost& host) {
    using Shim = std::function<uint64_t(Machine&, const uint64_t*)>;
    // The compressed data is either a guest pointer or, with a pixel-unpack buffer bound, an offset into that buffer: this fetches it as bytes.
    auto fetch = [&host](Machine& m, uint64_t ptr, size_t size, std::vector<uint8_t>& tmp) -> const uint8_t* {
        using Gi = void (*)(unsigned, int*); using Bs = void (*)(unsigned, intptr_t, intptr_t, void*); static auto gi = reinterpret_cast<Gi>(host.proc("glGetIntegerv")); static auto bs = reinterpret_cast<Bs>(host.proc("glGetBufferSubData"));
        int pbo = 0; if (gi) gi(0x88EF /*GL_PIXEL_UNPACK_BUFFER_BINDING*/, &pbo);
        if (pbo && bs) { tmp.resize(size); bs(0x88EC, intptr_t(ptr), intptr_t(size), tmp.data()); return tmp.data(); }
        return static_cast<const uint8_t*>(m.mem().ptr(ptr, size));
    };
    // Uploads decoded pixels with no pixel-unpack buffer in the way.
    auto unpack_off = [&host](const std::function<void()>& f) {
        using Gi = void (*)(unsigned, int*); using Bb = void (*)(unsigned, unsigned); static auto gi = reinterpret_cast<Gi>(host.proc("glGetIntegerv")); static auto bb = reinterpret_cast<Bb>(host.proc("glBindBuffer"));
        using Pi = void (*)(unsigned, int); static auto pi = reinterpret_cast<Pi>(host.proc("glPixelStorei"));
        static const unsigned names[] = {0x0CF2, 0x806E, 0x0CF4, 0x0CF3, 0x806B, 0x0CF5};   // row length, image height, skip pixels/rows/images, alignment
        int saved[6] = {}, want[6] = {0, 0, 0, 0, 0, 4};
        if (gi && pi) for (int i = 0; i < 6; i++) { gi(names[i], &saved[i]); pi(names[i], want[i]); }
        int pbo = 0; if (gi) gi(0x88EF, &pbo); if (pbo && bb) bb(0x88EC, 0); f(); if (pbo && bb) bb(0x88EC, unsigned(pbo));
        if (gi && pi) for (int i = 0; i < 6; i++) pi(names[i], saved[i]);
    };
    auto missing_data = [](uint64_t ptr) { return ptr == 0; };

    for (const char* name : {"glTexStorage2D", "glTexStorage3D"}) {   // same size, decoded format
        Shim orig = M.shim(name); const bool three = !std::strcmp(name, "glTexStorage3D");
        M.add_shim(name, [&host, orig, three, name](Machine& m, const uint64_t* a) {
            Block b; if (!block_of(unsigned(a[2]), b)) return orig(m, a);
            using F2 = void (*)(unsigned, int, unsigned, int, int); using F3 = void (*)(unsigned, int, unsigned, int, int, int);
            const unsigned fmt = decoded_format(b);
            if (three) { static auto f = reinterpret_cast<F3>(host.proc("glTexStorage3D")); if (f) f(unsigned(a[0]), int(a[1]), fmt, int(a[3]), int(a[4]), int(a[5])); }
            else { static auto f = reinterpret_cast<F2>(host.proc("glTexStorage2D")); if (f) f(unsigned(a[0]), int(a[1]), fmt, int(a[3]), int(a[4])); }
            (void)name; return uint64_t(0); });
    }
    {   // glCompressedTexImage2D(target, level, format, w, h, border, size, data)
        Shim orig = M.shim("glCompressedTexImage2D");
        M.add_shim("glCompressedTexImage2D", [&host, orig, fetch, unpack_off, missing_data](Machine& m, const uint64_t* a) {
            Block b; if (!block_of(unsigned(a[2]), b)) return orig(m, a);
            using F = void (*)(unsigned, int, int, int, int, int, unsigned, unsigned, const void*); static auto f = reinterpret_cast<F>(host.proc("glTexImage2D")); if (!f) return uint64_t(0);
            const int w = int(a[3]), h = int(a[4]); std::vector<uint8_t> rgba(size_t(w) * h * 4), tmp; bool ok = false;
            if (!missing_data(a[7])) { const uint8_t* src = fetch(m, a[7], compressed_size(b, w, h), tmp); ok = src && decode(b, src, compressed_size(b, w, h), w, h, rgba.data()); }
            unpack_off([&] { f(unsigned(a[0]), int(a[1]), int(decoded_format(b)), w, h, 0, 0x1908, 0x1401, ok ? rgba.data() : nullptr); }); return uint64_t(0); });
    }
    {   // glCompressedTexSubImage2D(target, level, x, y, w, h, format, size, data)
        Shim orig = M.shim("glCompressedTexSubImage2D");
        M.add_shim("glCompressedTexSubImage2D", [&host, orig, fetch, unpack_off](Machine& m, const uint64_t* a) {
            Block b; if (!block_of(unsigned(a[6]), b)) return orig(m, a);
            using F = void (*)(unsigned, int, int, int, int, int, unsigned, unsigned, const void*); static auto f = reinterpret_cast<F>(host.proc("glTexSubImage2D")); if (!f) return uint64_t(0);
            const int w = int(a[4]), h = int(a[5]); std::vector<uint8_t> rgba(size_t(w) * h * 4), tmp; const size_t need = compressed_size(b, w, h);
            ArgReader r(m, 0, a, 0); for (int i = 0; i < 8; i++) r.next_int(); const uint64_t data_arg = r.next_int();
            const uint8_t* src = fetch(m, data_arg, need, tmp); if (!src || !decode(b, src, need, w, h, rgba.data())) return uint64_t(0);
            unpack_off([&] { f(unsigned(a[0]), int(a[1]), int(a[2]), int(a[3]), w, h, 0x1908, 0x1401, rgba.data()); }); return uint64_t(0); });
    }
    {   // glCompressedTexImage3D(target, level, format, w, h, depth, border, size, data)
        Shim orig = M.shim("glCompressedTexImage3D");
        M.add_shim("glCompressedTexImage3D", [&host, orig, fetch, unpack_off, missing_data](Machine& m, const uint64_t* a) {
            Block b; if (!block_of(unsigned(a[2]), b)) return orig(m, a);
            using F = void (*)(unsigned, int, int, int, int, int, int, unsigned, unsigned, const void*); static auto f = reinterpret_cast<F>(host.proc("glTexImage3D")); if (!f) return uint64_t(0);
            const int w = int(a[3]), h = int(a[4]), d = int(a[5]); const size_t layer = compressed_size(b, w, h); std::vector<uint8_t> rgba(size_t(w) * h * 4 * size_t(d)), tmp; bool ok = false;
            ArgReader r(m, 0, a, 0); for (int i = 0; i < 8; i++) r.next_int(); const uint64_t data_arg = r.next_int();
            if (!missing_data(data_arg)) { const uint8_t* src = fetch(m, data_arg, layer * size_t(d), tmp); ok = src; for (int z = 0; ok && z < d; z++) ok = decode(b, src + layer * size_t(z), layer, w, h, rgba.data() + size_t(w) * h * 4 * size_t(z)); }
            unpack_off([&] { f(unsigned(a[0]), int(a[1]), int(decoded_format(b)), w, h, d, 0, 0x1908, 0x1401, ok ? rgba.data() : nullptr); }); return uint64_t(0); });
    }
    {   // glCompressedTexSubImage3D(target, level, x, y, z, w, h, depth, format, size, data): arguments 9 and 10 sit on the guest stack, so they are read through ArgReader
        Shim orig = M.shim("glCompressedTexSubImage3D");
        M.add_shim("glCompressedTexSubImage3D", [&host, orig, fetch, unpack_off](Machine& m, const uint64_t* a) {
            ArgReader r(m, 0, a, 0); uint64_t v[11]; for (auto& x : v) x = r.next_int();
            Block b; if (!block_of(unsigned(v[8]), b)) return orig(m, a);
            using F = void (*)(unsigned, int, int, int, int, int, int, int, unsigned, unsigned, const void*); static auto f = reinterpret_cast<F>(host.proc("glTexSubImage3D")); if (!f) return uint64_t(0);
            const int w = int(v[5]), h = int(v[6]), d = int(v[7]); const size_t layer = compressed_size(b, w, h); std::vector<uint8_t> rgba(size_t(w) * h * 4 * size_t(d)), tmp;
            const uint8_t* src = fetch(m, v[10], layer * size_t(d), tmp); if (!src) return uint64_t(0);
            for (int z = 0; z < d; z++) if (!decode(b, src + layer * size_t(z), layer, w, h, rgba.data() + size_t(w) * h * 4 * size_t(z))) return uint64_t(0);
            unpack_off([&] { f(unsigned(v[0]), int(v[1]), int(v[2]), int(v[3]), int(v[4]), w, h, d, 0x1908, 0x1401, rgba.data()); }); return uint64_t(0); });
    }
}

}  // namespace gru
