// Writable file system stand-ins: the engine extracts and caches files under its data directory, so files can be
// created, written, renamed, listed and removed there. Also the string helpers libc exposes that the engine uses.
#include "gru/portable.h"
#include "gru/machine.h"
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <filesystem>
#include <sys/stat.h>
#include <unistd.h>

namespace gru {
namespace fs = std::filesystem;

void install_fs_shims(Machine& M) {
    auto path = [](Machine& m, uint64_t g) { return m.host_path(m.cstr(g)); };
    auto ret = [](int r) { return uint64_t(int64_t(r)); };

    // the guest passes aarch64 Linux flag values, which differ from the host's (O_DIRECTORY, O_NOFOLLOW, O_DIRECT, O_LARGEFILE)
    auto host_flags = [](int g) {
        int h = g & 3; if (h == 3) h = O_RDWR;
        if (g & 0100) h |= O_CREAT; if (g & 0200) h |= O_EXCL; if (g & 01000) h |= O_TRUNC; if (g & 02000) h |= O_APPEND;
#ifdef O_DIRECTORY
        if (g & 040000) h |= O_DIRECTORY;
#endif
#ifdef O_NOFOLLOW
        if (g & 0100000) h |= O_NOFOLLOW;
#endif
#ifdef O_CLOEXEC
        if (g & 02000000) h |= O_CLOEXEC;
#endif
        return h | O_BINARY; };
    auto open_impl = [path, host_flags](Machine& m, const uint64_t* a) {
        int fl = host_flags(int(a[1])), mode = mode_t(a[2] ? a[2] : 0644);
        if (fl & (O_WRONLY | O_RDWR | O_CREAT)) { std::error_code ec; fs::create_directories(fs::path(path(m, a[0])).parent_path(), ec); }
        int fd = ::open(path(m, a[0]).c_str(), fl, mode);
        static int traced = 0; if (traced < 30 && std::getenv("GRU_SYSLOG") && !m.sysinfo_dir.empty() && path(m, a[0]).compare(0, m.sysinfo_dir.size(), m.sysinfo_dir) == 0) { traced++; std::fprintf(stderr, "[sysinfo] open %s -> fd %d (errno %d)\n", m.cstr(a[0]).c_str(), fd, fd < 0 ? errno : 0); if (fd >= 0) sysinfo_fds().insert(fd); }
        if (fd < 0) { int e = errno; m.set_errno(e); if (m.trace && e != ENOENT) std::fprintf(stderr, "[gru] open failed: %s (flags 0x%x) errno %d\n", path(m, a[0]).c_str(), unsigned(a[1]), e); }
        return uint64_t(int64_t(fd)); };
    M.add_shim("open", open_impl); M.add_shim("open64", open_impl); M.add_shim("openat", [path, host_flags](Machine& m, const uint64_t* a) {
        int fl = host_flags(int(a[2])); if (fl & (O_WRONLY | O_RDWR | O_CREAT)) { std::error_code ec; fs::create_directories(fs::path(path(m, a[1])).parent_path(), ec); }
        return uint64_t(int64_t(::open(path(m, a[1]).c_str(), fl, mode_t(a[3] ? a[3] : 0644)))); });
    M.add_shim("write", [](Machine& m, const uint64_t* a) {
        auto* p = m.mem().ptr(a[1], a[2]); if (!p) return uint64_t(-1);
        if (a[0] == 1 || a[0] == 2) { std::fwrite(p, 1, a[2], stderr); std::fflush(stderr); return a[2]; }
        return uint64_t(int64_t(::write(int(a[0]), p, a[2]))); });
    M.add_shim("pwrite", [](Machine& m, const uint64_t* a) { auto* p = m.mem().ptr(a[1], a[2]); return p ? uint64_t(int64_t(::pwrite(int(a[0]), p, a[2], off_t(a[3])))) : uint64_t(-1); });
    M.add_shim("pwrite64", [](Machine& m, const uint64_t* a) { auto* p = m.mem().ptr(a[1], a[2]); return p ? uint64_t(int64_t(::pwrite(int(a[0]), p, a[2], off_t(a[3])))) : uint64_t(-1); });
    M.add_shim("ftruncate", [ret](Machine&, const uint64_t* a) { return ret(::ftruncate(int(a[0]), off_t(a[1]))); });
    M.add_shim("ftruncate64", [ret](Machine&, const uint64_t* a) { return ret(::ftruncate(int(a[0]), off_t(a[1]))); });
    M.add_shim("fsync", [ret](Machine&, const uint64_t* a) { return ret(::fsync(int(a[0]))); });
    M.add_shim("fdatasync", [ret](Machine&, const uint64_t* a) { return ret(::fsync(int(a[0]))); });
    M.add_shim("fcntl", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("unlink", [path, ret](Machine& m, const uint64_t* a) { return ret(::unlink(path(m, a[0]).c_str())); });
    M.add_shim("remove", [path, ret](Machine& m, const uint64_t* a) { return ret(std::remove(path(m, a[0]).c_str())); });
    M.add_shim("rmdir", [path, ret](Machine& m, const uint64_t* a) { return ret(::rmdir(path(m, a[0]).c_str())); });
    M.add_shim("rename", [path, ret](Machine& m, const uint64_t* a) { return ret(std::rename(path(m, a[0]).c_str(), path(m, a[1]).c_str())); });
    M.add_shim("mkdir", [path](Machine& m, const uint64_t* a) { std::error_code ec; fs::create_directory(path(m, a[0]), ec); return uint64_t(ec && !fs::is_directory(path(m, a[0])) ? -1 : 0); });
    M.add_shim("chmod", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("utime", [](Machine&, const uint64_t*) { return uint64_t(0); });

    // free space: report plenty (bionic aarch64 struct statfs: bsize at +8, blocks +16, bfree +24, bavail +32)
    auto statfs_impl = [](Machine& m, const uint64_t* a) {
        uint8_t b[120] = {}; uint64_t bs = 4096, blocks = 1ull << 28, ff = 1ull << 27;
        std::memcpy(b + 8, &bs, 8); std::memcpy(b + 16, &blocks, 8); std::memcpy(b + 24, &ff, 8); std::memcpy(b + 32, &ff, 8);
        auto* p = m.mem().ptr(a[1], sizeof b); if (!p) return uint64_t(-1); std::memcpy(p, b, sizeof b); return uint64_t(0); };
    for (const char* n : {"statfs", "statfs64", "statvfs", "statvfs64"}) M.add_shim(n, statfs_impl);
    for (const char* n : {"fstatfs", "fstatfs64", "fstatvfs", "fstatvfs64"}) M.add_shim(n, statfs_impl);

    // directories
    struct Dir { std::vector<std::string> names; size_t next = 0; uint64_t ent = 0; };
    static std::map<uint64_t, Dir> dirs;
    M.add_shim("opendir", [path](Machine& m, const uint64_t* a) {
        std::error_code ec; fs::directory_iterator it(path(m, a[0]), ec); if (ec) { m.set_errno(ec.value()); if (ec.value() != ENOENT) std::fprintf(stderr, "[file] could not list %s: %s (%d)\n", path(m, a[0]).c_str(), ec.message().c_str(), ec.value()); return uint64_t(0); }
        Dir d; d.names = {".", ".."}; for (auto& e : it) d.names.push_back(e.path().filename().string());
        uint64_t h = m.alloc(16); d.ent = m.alloc(280); dirs[h] = std::move(d); return h; });
    auto readdir_impl = [](Machine& m, const uint64_t* a) {
        auto it = dirs.find(a[0]); if (it == dirs.end() || it->second.next >= it->second.names.size()) return uint64_t(0);
        Dir& d = it->second; const std::string& n = d.names[d.next++]; uint8_t b[280] = {}; uint64_t ino = d.next; uint16_t reclen = 280; uint8_t type = 0;
        std::memcpy(b, &ino, 8); std::memcpy(b + 16, &reclen, 2); b[18] = type; std::strncpy(reinterpret_cast<char*>(b + 19), n.c_str(), 255);
        std::memcpy(m.mem().ptr(d.ent, 280), b, 280); return d.ent; };
    M.add_shim("readdir", readdir_impl); M.add_shim("readdir64", readdir_impl);
    M.add_shim("closedir", [](Machine&, const uint64_t* a) { dirs.erase(a[0]); return uint64_t(0); });

    // string functions
    M.add_shim("strstr", [](Machine& m, const uint64_t* a) { std::string h = m.cstr(a[0]), n = m.cstr(a[1]); auto p = h.find(n); return p == std::string::npos ? uint64_t(0) : a[0] + p; });
    M.add_shim("strrchr", [](Machine& m, const uint64_t* a) { std::string h = m.cstr(a[0]); char c = char(a[1]); if (c == 0) return a[0] + h.size(); auto p = h.rfind(c); return p == std::string::npos ? uint64_t(0) : a[0] + p; });
    M.add_shim("strdup", [](Machine& m, const uint64_t* a) { const std::string s = m.cstr(a[0], 1 << 24); const uint64_t p = m.heap().alloc(s.size() + 1); if (p) std::memcpy(m.mem().ptr(p, s.size() + 1), s.c_str(), s.size() + 1); return p; });
    M.add_shim("strcasecmp", [](Machine& m, const uint64_t* a) { return uint64_t(int64_t(::strcasecmp(m.cstr(a[0]).c_str(), m.cstr(a[1]).c_str()))); });
    M.add_shim("strncasecmp", [](Machine& m, const uint64_t* a) { return uint64_t(int64_t(::strncasecmp(m.cstr(a[0], a[2]).c_str(), m.cstr(a[1], a[2]).c_str(), a[2]))); });
    M.add_shim("strpbrk", [](Machine& m, const uint64_t* a) { std::string h = m.cstr(a[0]), s = m.cstr(a[1]); auto p = h.find_first_of(s); return p == std::string::npos ? uint64_t(0) : a[0] + p; });
    M.add_shim("fseeko", [](Machine&, const uint64_t*) { return uint64_t(-1); });   // replaced in sys_shims where FILE* are known
    M.add_shim("getpwuid", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("getpriority", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("sigaltstack", [](Machine&, const uint64_t*) { return uint64_t(0); });
}

}  // namespace gru
