// printf-family stand-ins. Formatting is done by the host's snprintf, one conversion at a time.
#include "gru/machine.h"
#include "gru/varargs.h"
#include <cstdio>
#include <cstring>

namespace gru {
std::string format(Machine& m, const std::string& fmt, ArgReader& r) {
    std::string out;
    for (size_t i = 0; i < fmt.size(); i++) {
        if (fmt[i] != '%') { out += fmt[i]; continue; }
        size_t j = i + 1; std::string spec = "%";
        while (j < fmt.size() && std::strchr("-+ #0", fmt[j])) spec += fmt[j++];
        auto num = [&]() { if (j < fmt.size() && fmt[j] == '*') { spec += std::to_string(int(r.next_int())); j++; } else while (j < fmt.size() && isdigit(fmt[j])) spec += fmt[j++]; };
        num(); if (j < fmt.size() && fmt[j] == '.') { spec += fmt[j++]; num(); }
        int longs = 0; bool is_size = false;
        while (j < fmt.size() && std::strchr("hlzjtL", fmt[j])) { if (fmt[j] == 'l') longs++; if (fmt[j] == 'z' || fmt[j] == 'j' || fmt[j] == 't') is_size = true; j++; }
        if (j >= fmt.size()) break;
        char c = fmt[j]; char buf[512];
        if (c == '%') out += '%';
        else if (c == 's') { std::string s = m.cstr(r.next_int(), 1 << 16); spec += 's'; std::vector<char> b(s.size() + 512); std::snprintf(b.data(), b.size(), spec.c_str(), s.c_str()); out += b.data(); }
        else if (c == 'c') { spec += 'c'; std::snprintf(buf, sizeof buf, spec.c_str(), int(r.next_int())); out += buf; }
        else if (c == 'p') { std::snprintf(buf, sizeof buf, "0x%llx", (unsigned long long)r.next_int()); out += buf; }
        else if (std::strchr("di", c)) { uint64_t v = r.next_int(); spec += (longs || is_size) ? "lld" : "d"; if (longs || is_size) std::snprintf(buf, sizeof buf, spec.c_str(), (long long)v); else std::snprintf(buf, sizeof buf, spec.c_str(), int(v)); out += buf; }
        else if (std::strchr("uxXo", c)) { uint64_t v = r.next_int(); spec += (longs || is_size) ? "ll" : ""; spec += c; if (longs || is_size) std::snprintf(buf, sizeof buf, spec.c_str(), (unsigned long long)v); else std::snprintf(buf, sizeof buf, spec.c_str(), unsigned(v)); out += buf; }
        else if (std::strchr("fFeEgGaA", c)) { double d = r.next_double(false); spec += c; std::snprintf(buf, sizeof buf, spec.c_str(), d); out += buf; }
        i = j;
    }
    return out;
}
static uint64_t put(Machine& m, uint64_t dst, uint64_t cap, const std::string& s) {
    if (cap) { size_t n = std::min<size_t>(s.size(), cap - 1); if (auto* p = m.mem().ptr(dst, n + 1)) { std::memcpy(p, s.data(), n); p[n] = 0; } }
    return s.size();
}

void install_printf_shims(Machine& M) {
    // fixed args come first in registers; the reader continues from the next register
    M.add_shim("sprintf", [](Machine& m, const uint64_t* a) { ArgReader r(m, 0, a, 2); return put(m, a[0], 1 << 20, format(m, m.cstr(a[1]), r)); });
    M.add_shim("snprintf", [](Machine& m, const uint64_t* a) { ArgReader r(m, 0, a, 3); return put(m, a[0], a[1], format(m, m.cstr(a[2]), r)); });
    M.add_shim("vsnprintf", [](Machine& m, const uint64_t* a) { ArgReader r(m, 1, a, 3); return put(m, a[0], a[1], format(m, m.cstr(a[2]), r)); });
    M.add_shim("vsprintf", [](Machine& m, const uint64_t* a) { ArgReader r(m, 1, a, 2); return put(m, a[0], 1 << 20, format(m, m.cstr(a[1]), r)); });
    M.add_shim("printf", [](Machine& m, const uint64_t* a) { ArgReader r(m, 0, a, 1); auto s = format(m, m.cstr(a[0]), r); std::fputs(s.c_str(), stderr); return uint64_t(s.size()); });
    M.add_shim("__android_log_print", [](Machine& m, const uint64_t* a) { ArgReader r(m, 0, a, 3); auto s = format(m, m.cstr(a[2]), r); std::fprintf(stderr, "[android:%s] %s\n", m.cstr(a[1]).c_str(), s.c_str()); return uint64_t(0); });
    M.add_shim("__android_log_vprint", [](Machine& m, const uint64_t* a) { ArgReader r(m, 1, a, 3); auto s = format(m, m.cstr(a[2]), r); std::fprintf(stderr, "[android:%s] %s\n", m.cstr(a[1]).c_str(), s.c_str()); return uint64_t(0); });
    M.add_shim("__android_log_write", [](Machine& m, const uint64_t* a) { std::fprintf(stderr, "[android:%s] %s\n", m.cstr(a[1]).c_str(), m.cstr(a[2]).c_str()); return uint64_t(0); });
    M.add_shim("fprintf", [](Machine& m, const uint64_t* a) { ArgReader r(m, 0, a, 2); auto s = format(m, m.cstr(a[1]), r); std::fputs(s.c_str(), stderr); return uint64_t(s.size()); });
    M.add_shim("vfprintf", [](Machine& m, const uint64_t* a) { ArgReader r(m, 1, a, 2); auto s = format(m, m.cstr(a[1]), r); std::fputs(s.c_str(), stderr); return uint64_t(s.size()); });
    M.add_shim("vprintf", [](Machine& m, const uint64_t* a) { ArgReader r(m, 1, a, 1); auto s = format(m, m.cstr(a[0]), r); std::fputs(s.c_str(), stderr); return uint64_t(s.size()); });
    M.add_shim("vasprintf", [](Machine& m, const uint64_t* a) { ArgReader r(m, 1, a, 2); auto s = format(m, m.cstr(a[1]), r); const uint64_t p = m.heap().alloc(s.size() + 1); if (!p) return ~uint64_t(0); std::memcpy(m.mem().ptr(p, s.size() + 1), s.c_str(), s.size() + 1); m.mem().write<uint64_t>(a[0], p); return uint64_t(s.size()); });
    M.add_shim("puts", [](Machine& m, const uint64_t* a) { std::fprintf(stderr, "%s\n", m.cstr(a[0]).c_str()); return uint64_t(1); });
}

}  // namespace gru
