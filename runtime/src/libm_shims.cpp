// libm, string, time and sorting stand-ins implemented on the host C library.
#include "gru/portable.h"
#include "gru/machine.h"
#include "gru/varargs.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <numeric>
#include <sys/time.h>
#include <vector>

namespace gru {
namespace {
double dget(Machine& m, int i) { uint64_t b = m.cpu().vec_lo(i); double d; std::memcpy(&d, &b, 8); return d; }
float fget(Machine& m, int i) { uint32_t b = uint32_t(m.cpu().vec_lo(i)); float f; std::memcpy(&f, &b, 4); return f; }
uint64_t dret(Machine& m, double d) { uint64_t b; std::memcpy(&b, &d, 8); m.cpu().set_vec_lo(0, b); return 0; }
uint64_t fret(Machine& m, float f) { uint32_t b; std::memcpy(&b, &f, 4); m.cpu().set_vec_lo(0, b); return 0; }
}

void install_libm_shims(Machine& M) {
#define D1(n) M.add_shim(#n, [](Machine& m, const uint64_t*) { return dret(m, ::n(dget(m, 0))); });
#define F1(n) M.add_shim(#n "f", [](Machine& m, const uint64_t*) { return fret(m, ::n##f(fget(m, 0))); });
#define D2(n) M.add_shim(#n, [](Machine& m, const uint64_t*) { return dret(m, ::n(dget(m, 0), dget(m, 1))); });
#define F2(n) M.add_shim(#n "f", [](Machine& m, const uint64_t*) { return fret(m, ::n##f(fget(m, 0), fget(m, 1))); });
    D1(sin) D1(cos) D1(tan) D1(asin) D1(acos) D1(atan) D1(exp) D1(exp2) D1(log) D1(log10) D1(log2) D1(sqrt) D1(cbrt) D1(tanh) D1(sinh) D1(cosh) D1(floor) D1(ceil) D1(round) D1(trunc) D1(fabs) D1(logb)
    F1(sin) F1(cos) F1(tan) F1(asin) F1(acos) F1(atan) F1(exp) F1(exp2) F1(log) F1(log10) F1(log2) F1(sqrt) F1(cbrt) F1(tanh) F1(sinh) F1(cosh) F1(floor) F1(ceil) F1(round) F1(trunc) F1(fabs)
    D2(pow) D2(atan2) D2(fmod) D2(hypot) D2(nextafter) F2(pow) F2(atan2) F2(fmod) F2(hypot)
    M.add_shim("ldexp", [](Machine& m, const uint64_t* a) { return dret(m, ::ldexp(dget(m, 0), int(a[0]))); });
    M.add_shim("ldexpf", [](Machine& m, const uint64_t* a) { return fret(m, ::ldexpf(fget(m, 0), int(a[0]))); });
    M.add_shim("scalbn", [](Machine& m, const uint64_t* a) { return dret(m, ::scalbn(dget(m, 0), int(a[0]))); });
    M.add_shim("modf", [](Machine& m, const uint64_t* a) { double ip; double r = ::modf(dget(m, 0), &ip); uint64_t b; std::memcpy(&b, &ip, 8); m.mem().write<uint64_t>(a[0], b); return dret(m, r); });
    M.add_shim("modff", [](Machine& m, const uint64_t* a) { float ip; float r = ::modff(fget(m, 0), &ip); m.mem().write<float>(a[0], ip); return fret(m, r); });
    M.add_shim("sincosf", [](Machine& m, const uint64_t* a) { float x = fget(m, 0); m.mem().write<float>(a[0], ::sinf(x)); m.mem().write<float>(a[1], ::cosf(x)); return uint64_t(0); });

    // sorting with guest comparators
    M.add_shim("qsort", [](Machine& m, const uint64_t* a) {
        uint64_t base = a[0], n = a[1], sz = a[2], cmp = a[3]; if (n < 2 || !sz) return uint64_t(0);
        std::vector<uint64_t> idx(n); std::iota(idx.begin(), idx.end(), 0);
        std::stable_sort(idx.begin(), idx.end(), [&](uint64_t x, uint64_t y) { return int32_t(m.nested_call(cmp, {base + x * sz, base + y * sz})) < 0; });
        std::vector<uint8_t> copy(n * sz); std::memcpy(copy.data(), m.mem().ptr(base, n * sz), n * sz);
        uint8_t* dst = m.mem().ptr(base, n * sz); for (uint64_t i = 0; i < n; i++) std::memcpy(dst + i * sz, &copy[idx[i] * sz], sz);
        return uint64_t(0); });
    M.add_shim("bsearch", [](Machine& m, const uint64_t* a) {
        uint64_t key = a[0], base = a[1], lo = 0, hi = a[2], sz = a[3], cmp = a[4];
        while (lo < hi) { uint64_t mid = (lo + hi) / 2; int32_t r = int32_t(m.nested_call(cmp, {key, base + mid * sz})); if (r == 0) return base + mid * sz; if (r < 0) hi = mid; else lo = mid + 1; }
        return uint64_t(0); });

    // strings
    M.add_shim("strnlen", [](Machine& m, const uint64_t* a) { uint64_t n = 0; while (n < a[1] && m.mem().read<uint8_t>(a[0] + n)) n++; return n; });
    M.add_shim("strspn", [](Machine& m, const uint64_t* a) { return uint64_t(m.cstr(a[0]).find_first_not_of(m.cstr(a[1])) == std::string::npos ? m.cstr(a[0]).size() : m.cstr(a[0]).find_first_not_of(m.cstr(a[1]))); });
    M.add_shim("strcspn", [](Machine& m, const uint64_t* a) { auto s = m.cstr(a[0]); auto p = s.find_first_of(m.cstr(a[1])); return uint64_t(p == std::string::npos ? s.size() : p); });
    M.add_shim("strncat", [](Machine& m, const uint64_t* a) { auto d = m.cstr(a[0]); auto s = m.cstr(a[1], a[2]); std::memcpy(m.mem().ptr(a[0] + d.size(), s.size() + 1), s.c_str(), s.size() + 1); return a[0]; });
    M.add_shim("strcasestr", [](Machine& m, const uint64_t* a) { auto h = m.cstr(a[0]), n = m.cstr(a[1]); for (auto& c : h) c = char(std::tolower(c)); for (auto& c : n) c = char(std::tolower(c)); auto p = h.find(n); return p == std::string::npos ? uint64_t(0) : a[0] + p; });
    M.add_shim("memrchr", [](Machine& m, const uint64_t* a) { for (uint64_t i = a[2]; i > 0; i--) if (m.mem().read<uint8_t>(a[0] + i - 1) == uint8_t(a[1])) return a[0] + i - 1; return uint64_t(0); });
    M.add_shim("strtok_r", [](Machine& m, const uint64_t* a) {
        uint64_t s = a[0] ? a[0] : m.mem().read<uint64_t>(a[2]); if (!s) return uint64_t(0);
        std::string delim = m.cstr(a[1]); auto in = [&](uint8_t c) { return delim.find(char(c)) != std::string::npos; };
        while (m.mem().read<uint8_t>(s) && in(m.mem().read<uint8_t>(s))) s++;
        if (!m.mem().read<uint8_t>(s)) { m.mem().write<uint64_t>(a[2], 0); return uint64_t(0); }
        uint64_t e = s; while (m.mem().read<uint8_t>(e) && !in(m.mem().read<uint8_t>(e))) e++;
        if (m.mem().read<uint8_t>(e)) { m.mem().write<uint8_t>(e, 0); m.mem().write<uint64_t>(a[2], e + 1); } else m.mem().write<uint64_t>(a[2], 0);
        return s; });
    auto strtod_impl = [](Machine& m, const uint64_t* a, bool dbl) { std::string s = m.cstr(a[0]); char* e; double v = std::strtod(s.c_str(), &e); if (a[1]) m.mem().write<uint64_t>(a[1], a[0] + (e - s.c_str())); return dbl ? dret(m, v) : fret(m, float(v)); };
    M.add_shim("strtod", [strtod_impl](Machine& m, const uint64_t* a) { return strtod_impl(m, a, true); });
    M.add_shim("strtof", [strtod_impl](Machine& m, const uint64_t* a) { return strtod_impl(m, a, false); });
    M.add_shim("atol", [](Machine& m, const uint64_t* a) { return uint64_t(std::atol(m.cstr(a[0]).c_str())); });
    M.add_shim("wcslen", [](Machine& m, const uint64_t* a) { uint64_t n = 0; while (m.mem().read<uint32_t>(a[0] + 4 * n)) n++; return n; });
    M.add_shim("wmemchr", [](Machine& m, const uint64_t* a) { for (uint64_t i = 0; i < a[2]; i++) if (m.mem().read<uint32_t>(a[0] + 4 * i) == uint32_t(a[1])) return a[0] + 4 * i; return uint64_t(0); });
    M.add_shim("wmemcmp", [](Machine& m, const uint64_t* a) { for (uint64_t i = 0; i < a[2]; i++) { uint32_t x = m.mem().read<uint32_t>(a[0] + 4 * i), y = m.mem().read<uint32_t>(a[1] + 4 * i); if (x != y) return uint64_t(int64_t(x < y ? -1 : 1)); } return uint64_t(0); });
    M.add_shim("__ctype_get_mb_cur_max", [](Machine&, const uint64_t*) { return uint64_t(1); });
    M.add_shim("srand48", [](Machine&, const uint64_t* a) { ::srand48(long(a[0])); return uint64_t(0); });
    M.add_shim("lrand48", [](Machine&, const uint64_t*) { return uint64_t(::lrand48()); });

    // time (bionic struct tm: 9 ints, padding, seconds east of UTC at +40, the zone's name at +48). Local time is the computer's: daily missions and contests start over at the player's own midnight.
    auto write_tm = [](Machine& m, uint64_t dst, const struct tm& t, int64_t east = 0) {
        int32_t f[9] = {t.tm_sec, t.tm_min, t.tm_hour, t.tm_mday, t.tm_mon, t.tm_year, t.tm_wday, t.tm_yday, t.tm_isdst};
        uint8_t b[56] = {}; std::memcpy(b, f, 36); std::memcpy(b + 40, &east, 8); std::memcpy(m.mem().ptr(dst, 56), b, 56); };
    auto read_tm = [](Machine& m, uint64_t src) { int32_t f[9]; std::memcpy(f, m.mem().ptr(src, 36), 36); struct tm t = {}; t.tm_sec = f[0]; t.tm_min = f[1]; t.tm_hour = f[2]; t.tm_mday = f[3]; t.tm_mon = f[4]; t.tm_year = f[5]; t.tm_wday = f[6]; t.tm_yday = f[7]; t.tm_isdst = 0; return t; };
    M.add_shim("gettimeofday", [](Machine& m, const uint64_t* a) { int64_t ns = Machine::wall_ns(); Machine::tick_ns(); if (a[0]) { m.mem().write<int64_t>(a[0], ns / 1000000000); m.mem().write<int64_t>(a[0] + 8, (ns % 1000000000) / 1000); } return uint64_t(0); });
    M.add_shim("time", [](Machine& m, const uint64_t* a) { int64_t t = Machine::wall_ns() / 1000000000; Machine::tick_ns(); if (a[0]) m.mem().write<int64_t>(a[0], t); return uint64_t(t); });
    M.add_shim("difftime", [](Machine& m, const uint64_t* a) { return dret(m, double(int64_t(a[0]) - int64_t(a[1]))); });
    auto when = [write_tm](Machine& m, uint64_t from, uint64_t to, bool local) {
        const time_t t = time_t(m.mem().read<int64_t>(from)); struct tm r = {}; if (!(local ? ::localtime_r(&t, &r) : ::gmtime_r(&t, &r))) return uint64_t(0);
        struct tm c = r; write_tm(m, to, r, local ? int64_t(::timegm(&c)) - int64_t(t) : 0); return to; };
    for (const bool local : {false, true}) {
        M.add_shim(local ? "localtime_r" : "gmtime_r", [when, local](Machine& m, const uint64_t* a) { return when(m, a[0], a[1], local); });
        M.add_shim(local ? "localtime" : "gmtime", [when, local](Machine& m, const uint64_t* a) { static uint64_t buf[2] = {}; if (!buf[local]) buf[local] = m.alloc(64); return when(m, a[0], buf[local], local); }); }
    M.add_shim("mktime", [read_tm, write_tm](Machine& m, const uint64_t* a) {   // also tidies the time it was given and fills in the time zone, from which the game works out the player's
        auto t = read_tm(m, a[0]); t.tm_isdst = m.mem().read<int32_t>(a[0] + 32); const time_t at = ::mktime(&t); if (at == time_t(-1)) return uint64_t(-1);
        struct tm c = t; write_tm(m, a[0], t, int64_t(::timegm(&c)) - int64_t(at)); return uint64_t(int64_t(at)); });
    M.add_shim("strftime", [read_tm](Machine& m, const uint64_t* a) { auto t = read_tm(m, a[3]); std::vector<char> b(a[1] + 1); size_t n = ::strftime(b.data(), a[1], m.cstr(a[2]).c_str(), &t); std::memcpy(m.mem().ptr(a[0], n + 1), b.data(), n + 1); return uint64_t(n); });

    // stdio odds and ends (all output goes to the host's stderr)
    M.add_shim("fputc", [](Machine&, const uint64_t* a) { std::fputc(int(a[0]), stderr); return a[0]; });
    M.add_shim("ferror", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("clearerr", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("setbuf", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("android_set_abort_message", [](Machine& m, const uint64_t* a) { std::fprintf(stderr, "[gru] abort message: %s\n", m.cstr(a[0]).c_str()); return uint64_t(0); });
    M.add_shim("__assert2", [](Machine& m, const uint64_t* a) { std::fprintf(stderr, "[gru] assertion failed: %s:%d %s: %s\n", m.cstr(a[0]).c_str(), int(a[1]), m.cstr(a[2]).c_str(), m.cstr(a[3]).c_str()); m.fatal(); return uint64_t(0); });
    M.add_shim("exit", [](Machine& m, const uint64_t* a) { std::fprintf(stderr, "[gru] guest called exit(%d)\n", int(a[0])); if (m.quit_hook) m.quit_hook(); m.fatal(); return uint64_t(0); });
    M.add_shim("raise", [](Machine& m, const uint64_t* a) { m.deliver_signal(m.cur_tid(), int(a[0])); return uint64_t(0); });
    M.add_shim("socket", [](Machine&, const uint64_t*) { return uint64_t(-1); });
    M.add_shim("getaddrinfo", [](Machine&, const uint64_t*) { return uint64_t(-2); });   // EAI_NONAME
    M.add_shim("gethostbyname", [](Machine&, const uint64_t*) { return uint64_t(0); });
}

}  // namespace gru
