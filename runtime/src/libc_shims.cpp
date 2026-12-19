// Minimal libc/pthread stand-ins for the guest (bionic) code. Anything not listed is logged as unimplemented.
#include "gru/machine.h"
#include <algorithm>
#include <cstdio>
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
    M.add_shim("memcpy", [](Machine& m, const uint64_t* a) {
        if (a[2]) { auto* d = m.mem().ptr(a[0], a[2]); auto* s = m.mem().ptr(a[1], a[2]);
            if (!d || !s) { std::fprintf(stderr, "[gru] memcpy bad range dst=0x%llx src=0x%llx len=0x%llx lr=0x%llx\n", (unsigned long long)a[0], (unsigned long long)a[1], (unsigned long long)a[2], (unsigned long long)m.cpu().reg(30)); m.fatal(); return a[0]; }
            std::memmove(d, s, a[2]); }
        return a[0]; });
    M.add_shim("memmove", [](Machine& m, const uint64_t* a) {
        if (a[2]) { auto* d = m.mem().ptr(a[0], a[2]); auto* s = m.mem().ptr(a[1], a[2]);
            if (!d || !s) { std::fprintf(stderr, "[gru] memmove bad range dst=0x%llx src=0x%llx len=0x%llx\n", (unsigned long long)a[0], (unsigned long long)a[1], (unsigned long long)a[2]); m.fatal(); return a[0]; }
            std::memmove(d, s, a[2]); }
        return a[0]; });
    M.add_shim("memset", [](Machine& m, const uint64_t* a) {
        if (a[2]) { auto* d = m.mem().ptr(a[0], a[2]); if (!d) { std::fprintf(stderr, "[gru] memset bad range dst=0x%llx len=0x%llx\n", (unsigned long long)a[0], (unsigned long long)a[2]); m.fatal(); return a[0]; } std::memset(d, int(a[1]), a[2]); }
        return a[0]; });
    M.add_shim("memcmp", [](Machine& m, const uint64_t* a) { return uint64_t(int64_t(a[2] ? std::memcmp(m.mem().ptr(a[0], a[2]), m.mem().ptr(a[1], a[2]), a[2]) : 0)); });
    M.add_shim("strlen", [](Machine& m, const uint64_t* a) { return uint64_t(m.cstr(a[0], 1 << 20).size()); });
    M.add_shim("strcmp", [](Machine& m, const uint64_t* a) { int r = m.cstr(a[0]).compare(m.cstr(a[1])); return uint64_t(int64_t(r < 0 ? -1 : r > 0)); });
    M.add_shim("strcpy", [](Machine& m, const uint64_t* a) { auto s = m.cstr(a[1]); std::memcpy(m.mem().ptr(a[0], s.size() + 1), s.c_str(), s.size() + 1); return a[0]; });
    // ---- process / runtime
    M.add_shim("__cxa_atexit", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("__cxa_guard_acquire", [](Machine& m, const uint64_t* a) { if (m.mem().read<uint8_t>(a[0])) return uint64_t(0); return uint64_t(1); });
    M.add_shim("__cxa_guard_release", [](Machine& m, const uint64_t* a) { m.mem().write<uint8_t>(a[0], 1); return uint64_t(0); });
    M.add_shim("__errno", [](Machine& m, const uint64_t*) { if (!m.errno_addr) m.errno_addr = m.alloc(8); return m.errno_addr; });
    M.add_shim("abort", [](Machine& m, const uint64_t*) { std::fprintf(stderr, "[gru] guest called abort(), lr=0x%llx\n", (unsigned long long)m.cpu().reg(30)); m.fatal(); return uint64_t(0); });
    M.add_shim("__stack_chk_fail", [](Machine& m, const uint64_t*) { std::fprintf(stderr, "[gru] stack check failed, lr=0x%llx\n", (unsigned long long)m.cpu().reg(30)); m.fatal(); return uint64_t(0); });
    M.add_shim("sysconf", [](Machine&, const uint64_t* a) { return a[0] == 39 ? uint64_t(4096) : a[0] == 97 ? uint64_t(8) : uint64_t(1); });  // _SC_PAGESIZE, _SC_NPROCESSORS_CONF
    for (const char* n : {"pthread_mutexattr_init", "pthread_mutexattr_settype", "pthread_mutexattr_destroy", "pthread_attr_init", "pthread_attr_destroy",
                          "pthread_attr_setstacksize", "pthread_attr_setdetachstate", "pthread_condattr_init", "pthread_condattr_setclock", "pthread_condattr_destroy",
                          "pthread_rwlock_init", "pthread_rwlock_rdlock", "pthread_rwlock_wrlock", "pthread_rwlock_unlock", "pthread_rwlock_destroy"})
        M.add_shim(n, [](Machine&, const uint64_t*) { return uint64_t(0); });
}

void install_misc_shims(Machine& M) {
    auto zero = [](Machine&, const uint64_t*) { return uint64_t(0); };
    M.add_shim("getpagesize", [](Machine&, const uint64_t*) { return uint64_t(4096); });
    M.add_shim("getpid", [](Machine&, const uint64_t*) { return uint64_t(4242); });
    // Application.Quit ends the process from native code. Nothing may really die here, so ask the host to close the window.
    auto leave = [](Machine& m, const char* what) { std::fprintf(stderr, "[gru] the engine asked to quit (%s)\n", what); if (m.quit_hook) m.quit_hook(); };
    M.add_shim("kill", [leave](Machine& m, const uint64_t* a) { if (int(a[1]) != 0) { leave(m, "kill"); m.fatal(); } return uint64_t(0); });
    M.add_shim("tkill", [leave](Machine& m, const uint64_t* a) { if (int(a[1]) == 9 || int(a[1]) == 15) { leave(m, "tkill"); m.fatal(); } return uint64_t(0); });
    M.add_shim("tgkill", [leave](Machine& m, const uint64_t* a) { if (int(a[2]) == 9 || int(a[2]) == 15) { leave(m, "tgkill"); m.fatal(); } return uint64_t(0); });
    M.add_shim("_exit", [leave](Machine& m, const uint64_t*) { leave(m, "_exit"); m.fatal(); return uint64_t(0); });
    M.add_shim("getuid", zero); M.add_shim("geteuid", zero);
    for (const char* n : {"getenv", "setenv", "unsetenv", "setlocale", "dladdr", "readlink", "sigaction", "sigaddset", "sigdelset", "sigemptyset", "sigfillset",
                          "pthread_sigmask", "sigprocmask", "signal", "prctl", "setrlimit", "getrlimit", "atexit", "isatty", "fcntl", "ioctl"})
        M.add_shim(n, zero);
    M.add_shim("clock", [](Machine&, const uint64_t*) { Machine::tick_ns(); return uint64_t(Machine::now_ns() / 1000); });
    M.add_shim("strncmp", [](Machine& m, const uint64_t* a) { int r = m.cstr(a[0]).substr(0, a[2]).compare(m.cstr(a[1]).substr(0, a[2])); return uint64_t(int64_t(r < 0 ? -1 : r > 0)); });
    M.add_shim("strlcpy", [](Machine& m, const uint64_t* a) { auto s = m.cstr(a[1]); if (a[2]) { size_t n = std::min<size_t>(s.size(), a[2] - 1); std::memcpy(m.mem().ptr(a[0], n + 1), s.c_str(), n); m.mem().write<uint8_t>(a[0] + n, 0); } return uint64_t(s.size()); });
    M.add_shim("strchr", [](Machine& m, const uint64_t* a) { for (uint64_t p = a[0];; p++) { uint8_t c = m.mem().read<uint8_t>(p); if (c == uint8_t(a[1])) return p; if (!c) return uint64_t(0); } });
    M.add_shim("strcat", [](Machine& m, const uint64_t* a) { auto d = m.cstr(a[0]); auto s = m.cstr(a[1]); std::memcpy(m.mem().ptr(a[0] + d.size(), s.size() + 1), s.c_str(), s.size() + 1); return a[0]; });
    M.add_shim("strncpy", [](Machine& m, const uint64_t* a) { auto s = m.cstr(a[1]); for (uint64_t i = 0; i < a[2]; i++) m.mem().write<uint8_t>(a[0] + i, i < s.size() ? uint8_t(s[i]) : 0); return a[0]; });
    M.add_shim("abs", [](Machine&, const uint64_t* a) { int32_t v = int32_t(a[0]); return uint64_t(uint32_t(v < 0 ? -v : v)); });
}

}  // namespace gru
