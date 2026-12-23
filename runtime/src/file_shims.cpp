// File and time stand-ins. Guest paths under /data/Data map to the host data directory set with Machine::set_data_dir.
#include "gru/portable.h"
#include "gru/machine.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace gru {

void install_file_shims(Machine& M) {
    static auto host_path = [](Machine& m, uint64_t g) { return m.host_path(m.cstr(g)); };
    static std::map<int, int> fds;   // guest fd -> host fd (identity for now)
    M.add_shim("open", [](Machine& m, const uint64_t* a) { int fd = ::open(host_path(m, a[0]).c_str(), O_RDONLY | O_BINARY); return uint64_t(int64_t(fd)); });
    M.add_shim("open64", [](Machine& m, const uint64_t* a) { int fd = ::open(host_path(m, a[0]).c_str(), O_RDONLY | O_BINARY); return uint64_t(int64_t(fd)); });
    M.add_shim("write", [](Machine& m, const uint64_t* a) {
        auto* p = m.mem().ptr(a[1], a[2]); if (!p) return uint64_t(-1);
        if (a[0] == 1 || a[0] == 2) { std::fwrite(p, 1, a[2], stderr); std::fflush(stderr); }
        return a[2]; });
    M.add_shim("close", [](Machine&, const uint64_t* a) { sysinfo_fds().erase(int(a[0])); return uint64_t(int64_t(a[0] > 2 ? ::close(int(a[0])) : 0)); });
    M.add_shim("dup", [](Machine&, const uint64_t* a) { return uint64_t(int64_t(::dup(int(a[0])))); });
    M.add_shim("lseek", [](Machine&, const uint64_t* a) { return uint64_t(::lseek(int(a[0]), int64_t(a[1]), int(a[2]))); });
    M.add_shim("lseek64", [](Machine&, const uint64_t* a) { return uint64_t(::lseek(int(a[0]), int64_t(a[1]), int(a[2]))); });
    M.add_shim("read", [](Machine& m, const uint64_t* a) { auto* p = m.mem().ptr(a[1], a[2]); if (!p) return uint64_t(-1); int r = ::read(int(a[0]), p, a[2]);
        static int rtraced = 0; if (rtraced < 30 && std::getenv("GRU_SYSLOG") && sysinfo_fds().count(int(a[0]))) { rtraced++; std::fprintf(stderr, "[sysinfo] read fd %d wants %llu -> %d: \"", int(a[0]), (unsigned long long)a[2], r); for (int i = 0; i < r && i < 24; i++) std::fputc(reinterpret_cast<char*>(p)[i] == '\n' ? ' ' : reinterpret_cast<char*>(p)[i], stderr); std::fprintf(stderr, "\"\n"); }
        return uint64_t(int64_t(r)); });
    M.add_shim("pread", [](Machine& m, const uint64_t* a) { auto* p = m.mem().ptr(a[1], a[2]); return p ? uint64_t(::pread(int(a[0]), p, a[2], int64_t(a[3]))) : uint64_t(-1); });
    M.add_shim("pread64", [](Machine& m, const uint64_t* a) { auto* p = m.mem().ptr(a[1], a[2]); return p ? uint64_t(::pread(int(a[0]), p, a[2], int64_t(a[3]))) : uint64_t(-1); });
    auto stat_impl = [](Machine& m, const uint64_t* a) {   // stat(path, buf) / lstat
        struct stat st; if (::stat(m.host_path(m.cstr(a[0])).c_str(), &st) != 0) return uint64_t(-1);
        std::vector<uint8_t> b(128, 0); uint32_t mode = st.st_mode; int64_t sz = st.st_size;
        std::memcpy(&b[16], &mode, 4); std::memcpy(&b[48], &sz, 8); int64_t bs = 4096; std::memcpy(&b[56], &bs, 8); std::memcpy(m.mem().ptr(a[2 - 1], 128), b.data(), 128); return uint64_t(0); };
    M.add_shim("stat", stat_impl); M.add_shim("stat64", stat_impl); M.add_shim("lstat", stat_impl);
    M.add_shim("access", [](Machine& m, const uint64_t* a) { return uint64_t(int64_t(::access(host_path(m, a[0]).c_str(), int(a[1])))); });
    auto fstat_impl = [](Machine& m, const uint64_t* a) {   // bionic aarch64 struct stat: size at +48, mode at +16
        struct stat st; if (::fstat(int(a[0]), &st) != 0) return uint64_t(-1);
        uint8_t buf[128] = {}; uint32_t mode = st.st_mode; int64_t size = st.st_size; int64_t blksize = 4096;
        std::memcpy(buf + 16, &mode, 4); std::memcpy(buf + 48, &size, 8); std::memcpy(buf + 56, &blksize, 8);
        std::memcpy(m.mem().ptr(a[1], 128), buf, 128); return uint64_t(0); };
    M.add_shim("fstat", fstat_impl); M.add_shim("fstat64", fstat_impl);
    M.add_shim("mmap", [](Machine& m, const uint64_t* a) {   // addr, len, prot, flags, fd, offset
        uint64_t len = a[1]; int fd = int(int64_t(a[4])); bool fixed = (a[3] & 0x10) != 0;
        uint64_t p = m.map_pages(a[0], len, fixed); if (p == uint64_t(-1)) return uint64_t(-1);
        if (fd >= 0) { auto* h = m.mem().ptr(p, len); if (h) { ssize_t n = ::pread(fd, h, len, int64_t(a[5])); (void)n; } }
        else if (fixed) { if (auto* h = m.mem().ptr(p, len)) std::memset(h, 0, len); }
        return p; });
    M.add_shim("munmap", [](Machine& m, const uint64_t* a) { m.unmap_pages(a[0], a[1]); return uint64_t(0); });
    M.add_shim("mprotect", [](Machine& m, const uint64_t* a) { m.mem().commit(a[0], a[1]); return uint64_t(0); });
    M.add_shim("madvise", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("clock_gettime", [](Machine& m, const uint64_t* a) {
        int64_t ns = (a[0] == 0 || a[0] == 5 || a[0] == 8) ? Machine::wall_ns() : Machine::now_ns(); Machine::tick_ns();   // REALTIME clocks; everything else is monotonic
        m.mem().write<int64_t>(a[1], ns / 1000000000); m.mem().write<int64_t>(a[1] + 8, ns % 1000000000); return uint64_t(0); });
    M.add_shim("getauxval", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("__system_property_get", [](Machine&, const uint64_t*) { return uint64_t(0); });
}

}  // namespace gru
