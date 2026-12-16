// zlib stand-ins: the engine's inflate calls run on the host zlib. z_stream has the same LP64 layout on both sides,
// so each guest stream is mirrored into a host stream around every call.
#include "gru/machine.h"
#include <cstring>
#include <map>
#include <memory>
#include <zlib.h>

namespace gru {

void install_zlib_shims(Machine& M) {
    static std::map<uint64_t, std::unique_ptr<z_stream>> streams;
    static auto sync_in = [](Machine& m, uint64_t g, z_stream& z) {
        uint8_t* p = m.mem().ptr(g, sizeof(z_stream)); if (!p) return false;
        uint64_t next_in, next_out; uint32_t avail_in, avail_out;
        std::memcpy(&next_in, p, 8); std::memcpy(&avail_in, p + 8, 4); std::memcpy(&next_out, p + 24, 8); std::memcpy(&avail_out, p + 32, 4);
        z.next_in = avail_in ? m.mem().ptr(next_in, avail_in) : nullptr; z.avail_in = avail_in;
        z.next_out = avail_out ? m.mem().ptr(next_out, avail_out) : nullptr; z.avail_out = avail_out;
        return true;
    };
    static auto sync_out = [](Machine& m, uint64_t g, z_stream& z) {
        uint8_t* p = m.mem().ptr(g, sizeof(z_stream)); uint64_t next_in, next_out; std::memcpy(&next_in, p, 8); std::memcpy(&next_out, p + 24, 8);
        uint64_t consumed = 0, produced = 0; (void)consumed; (void)produced;
        // advance guest pointers by what the host stream consumed/produced
        uint32_t ai = z.avail_in, ao = z.avail_out; uint32_t old_ai, old_ao; std::memcpy(&old_ai, p + 8, 4); std::memcpy(&old_ao, p + 32, 4);
        next_in += old_ai - ai; next_out += old_ao - ao;
        std::memcpy(p, &next_in, 8); std::memcpy(p + 8, &ai, 4); std::memcpy(p + 24, &next_out, 8); std::memcpy(p + 32, &ao, 4);
        uint64_t ti = z.total_in, to = z.total_out, ad = z.adler; std::memcpy(p + 16, &ti, 8); std::memcpy(p + 40, &to, 8); std::memcpy(p + 96, &ad, 8);
    };
    M.add_shim("inflateInit2_", [](Machine& m, const uint64_t* a) {   // strm, windowBits, version, size
        auto z = std::make_unique<z_stream>(); std::memset(z.get(), 0, sizeof(z_stream));
        int r = inflateInit2(z.get(), int(int32_t(a[1]))); if (r == Z_OK) streams[a[0]] = std::move(z); return uint64_t(int64_t(r)); });
    M.add_shim("inflateInit_", [](Machine&, const uint64_t* a) {
        auto z = std::make_unique<z_stream>(); std::memset(z.get(), 0, sizeof(z_stream));
        int r = inflateInit(z.get()); if (r == Z_OK) streams[a[0]] = std::move(z); return uint64_t(int64_t(r)); });
    M.add_shim("inflate", [](Machine& m, const uint64_t* a) {
        auto it = streams.find(a[0]); if (it == streams.end() || !sync_in(m, a[0], *it->second)) return uint64_t(int64_t(Z_STREAM_ERROR));
        int r = inflate(it->second.get(), int(int32_t(a[1]))); sync_out(m, a[0], *it->second); return uint64_t(int64_t(r)); });
    M.add_shim("inflateReset", [](Machine&, const uint64_t* a) { auto it = streams.find(a[0]); return uint64_t(int64_t(it == streams.end() ? Z_STREAM_ERROR : inflateReset(it->second.get()))); });
    M.add_shim("inflateEnd", [](Machine&, const uint64_t* a) { auto it = streams.find(a[0]); if (it == streams.end()) return uint64_t(int64_t(Z_STREAM_ERROR)); int r = inflateEnd(it->second.get()); streams.erase(it); return uint64_t(int64_t(r)); });
    M.add_shim("crc32", [](Machine& m, const uint64_t* a) { uint8_t* p = a[1] ? m.mem().ptr(a[1], uint32_t(a[2])) : nullptr; return uint64_t(::crc32(a[0], p, uint32_t(a[2]))); });
    M.add_shim("adler32", [](Machine& m, const uint64_t* a) { uint8_t* p = a[1] ? m.mem().ptr(a[1], uint32_t(a[2])) : nullptr; return uint64_t(::adler32(a[0], p, uint32_t(a[2]))); });
}

}  // namespace gru
