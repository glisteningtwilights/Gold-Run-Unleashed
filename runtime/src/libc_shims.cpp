// Minimal libc/pthread stand-ins for the guest (bionic) code. Anything not listed is logged as unimplemented.
#include "gru/machine.h"
#include <algorithm>
#include <cstring>

namespace gru {

void install_libc_shims(Machine& m) {
    auto& M = m;
    // ---- memory
    M.add_shim("malloc", [](Machine& m, const uint64_t* a) { uint64_t p = m.alloc(a[0] + 16, 16); m.mem().write<uint64_t>(p, a[0]); return p + 16; });
    M.add_shim("calloc", [](Machine& m, const uint64_t* a) { uint64_t n = a[0] * a[1]; uint64_t p = m.alloc(n + 16, 16); m.mem().write<uint64_t>(p, n); return p + 16; });
    M.add_shim("memalign", [](Machine& m, const uint64_t* a) { uint64_t p = m.alloc(a[1] + a[0] + 16, std::max<uint64_t>(a[0], 16)); return p + 16; });
    M.add_shim("posix_memalign", [](Machine& m, const uint64_t* a) { m.mem().write<uint64_t>(a[0], m.alloc(a[2] + 16, std::max<uint64_t>(a[1], 16))); return uint64_t(0); });
    M.add_shim("realloc", [](Machine& m, const uint64_t* a) {
        if (!a[0]) { uint64_t p = m.alloc(a[1] + 16, 16); m.mem().write<uint64_t>(p, a[1]); return p + 16; }
        uint64_t old = m.mem().read<uint64_t>(a[0] - 16); uint64_t p = m.alloc(a[1] + 16, 16); m.mem().write<uint64_t>(p, a[1]);
        uint64_t n = std::min(old, a[1]); if (n) std::memmove(m.mem().ptr(p + 16, n), m.mem().ptr(a[0], n), n); return p + 16; });
    M.add_shim("free", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("memcpy", [](Machine& m, const uint64_t* a) { if (a[2]) std::memmove(m.mem().ptr(a[0], a[2]), m.mem().ptr(a[1], a[2]), a[2]); return a[0]; });
    M.add_shim("memmove", [](Machine& m, const uint64_t* a) { if (a[2]) std::memmove(m.mem().ptr(a[0], a[2]), m.mem().ptr(a[1], a[2]), a[2]); return a[0]; });
    M.add_shim("memset", [](Machine& m, const uint64_t* a) { if (a[2]) std::memset(m.mem().ptr(a[0], a[2]), int(a[1]), a[2]); return a[0]; });
    M.add_shim("memcmp", [](Machine& m, const uint64_t* a) { return uint64_t(int64_t(a[2] ? std::memcmp(m.mem().ptr(a[0], a[2]), m.mem().ptr(a[1], a[2]), a[2]) : 0)); });
    M.add_shim("strlen", [](Machine& m, const uint64_t* a) { return uint64_t(m.cstr(a[0], 1 << 20).size()); });
    M.add_shim("strcmp", [](Machine& m, const uint64_t* a) { int r = m.cstr(a[0]).compare(m.cstr(a[1])); return uint64_t(int64_t(r < 0 ? -1 : r > 0)); });
    M.add_shim("strcpy", [](Machine& m, const uint64_t* a) { auto s = m.cstr(a[1]); std::memcpy(m.mem().ptr(a[0], s.size() + 1), s.c_str(), s.size() + 1); return a[0]; });
    // ---- process / runtime
    M.add_shim("__cxa_atexit", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("__cxa_guard_acquire", [](Machine& m, const uint64_t* a) { if (m.mem().read<uint8_t>(a[0])) return uint64_t(0); return uint64_t(1); });
    M.add_shim("__cxa_guard_release", [](Machine& m, const uint64_t* a) { m.mem().write<uint8_t>(a[0], 1); return uint64_t(0); });
    M.add_shim("__errno", [](Machine& m, const uint64_t*) { static uint64_t e = 0; if (!e) e = m.alloc(8); return e; });
    M.add_shim("abort", [](Machine& m, const uint64_t*) { m.cpu().halt(); return uint64_t(0); });
    M.add_shim("__stack_chk_fail", [](Machine& m, const uint64_t*) { m.cpu().halt(); return uint64_t(0); });
    M.add_shim("sysconf", [](Machine&, const uint64_t* a) { return a[0] == 39 ? uint64_t(4096) : a[0] == 97 ? uint64_t(8) : uint64_t(1); });  // _SC_PAGESIZE, _SC_NPROCESSORS_CONF
    for (const char* n : {"pthread_mutexattr_init", "pthread_mutexattr_settype", "pthread_mutexattr_destroy", "pthread_attr_init", "pthread_attr_destroy",
                          "pthread_attr_setstacksize", "pthread_attr_setdetachstate", "pthread_condattr_init", "pthread_condattr_setclock", "pthread_condattr_destroy",
                          "pthread_rwlock_init", "pthread_rwlock_rdlock", "pthread_rwlock_wrlock", "pthread_rwlock_unlock", "pthread_rwlock_destroy"})
        M.add_shim(n, [](Machine&, const uint64_t*) { return uint64_t(0); });
}

}  // namespace gru
