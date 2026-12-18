// dlopen/dlsym, stdio, setjmp/longjmp and string-number stand-ins.
#include "gru/machine.h"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

namespace gru {
bool vulkan_wanted();

void install_sys_shims(Machine& M) {
    // ---- dynamic loading: libraries already loaded resolve to their exports; anything else (GL, EGL, Vulkan, audio...) resolves to import stubs by name
    static std::map<uint64_t, std::string> handles; static uint64_t next_handle = 0x50000000;
    M.add_shim("dlopen", [](Machine& m, const uint64_t* a) {
        std::string n = a[0] ? m.cstr(a[0]) : std::string("<self>"); std::fprintf(stderr, "[gru] dlopen(%s)\n", n.c_str());
        if (n.find("vulkan") != std::string::npos && !vulkan_wanted()) return uint64_t(0);   // the engine falls back to GLES unless the Vulkan pass-through was chosen
        uint64_t h = next_handle; next_handle += 8; handles[h] = n; return h; });
    M.add_shim("dlsym", [](Machine& m, const uint64_t* a) {
        std::string sym = m.cstr(a[1]); uint64_t e = m.find_export(sym); if (m.trace) std::fprintf(stderr, "[gru] dlsym(%s) -> %s\n", sym.c_str(), e ? "export" : "stub"); if (e) return e;
        return m.stub_for(sym); });
    M.add_shim("dlclose", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("dlerror", [](Machine&, const uint64_t*) { return uint64_t(0); });

    // dl_iterate_phdr: lets the engine discover the libraries we loaded. struct dl_phdr_info: addr, name, phdr, phnum.
    M.add_shim("dl_iterate_phdr", [](Machine& m, const uint64_t* a) {
        uint64_t info = m.alloc(64);
        for (const ElfImage* img : m.all_images()) {
            m.mem().write<uint64_t>(info, img->base); m.mem().write<uint64_t>(info + 8, m.alloc_cstr("/data/app/lib/arm64/" + img->name));
            m.mem().write<uint64_t>(info + 16, img->base + img->phoff); m.mem().write<uint16_t>(info + 24, img->phnum);
            uint64_t r = m.nested_call(a[0], {info, 64, a[1]}); if (r) return r;
        }
        return uint64_t(0); });

    // ---- stdio on host files
    static std::map<uint64_t, FILE*> files;
    M.add_shim("fopen", [](Machine& m, const uint64_t* a) {
        std::string p = m.host_path(m.cstr(a[0]));
        std::string raw = m.cstr(a[1]), mode;   // Android's modes carry flags Windows rejects (such as "re" = close-on-exec), which made fopen fail; keep only r/w/a/+
        for (char c : raw) if (c == 'r' || c == 'w' || c == 'a' || c == '+') mode += c;
        if (mode.empty()) mode = "r"; mode += 'b';   // the engine expects bytes untouched
        FILE* f = std::fopen(p.c_str(), mode.c_str());
        static int traced = 0; if (std::getenv("GRU_SYSLOG") && !m.sysinfo_dir.empty() && p.compare(0, m.sysinfo_dir.size(), m.sysinfo_dir) == 0 && traced++ < 20) std::fprintf(stderr, "[sysinfo] fopen %s -> %s\n", m.cstr(a[0]).c_str(), f ? "ok" : "FAILED");
        if (!f) return uint64_t(0);
        uint64_t h = m.alloc(16); files[h] = f; return h; });
    M.add_shim("fclose", [](Machine&, const uint64_t* a) { auto it = files.find(a[0]); if (it == files.end()) return uint64_t(-1); std::fclose(it->second); files.erase(it); return uint64_t(0); });
    M.add_shim("fread", [](Machine& m, const uint64_t* a) { auto it = files.find(a[3]); auto* p = m.mem().ptr(a[0], a[1] * a[2]); return (it == files.end() || !p) ? uint64_t(0) : uint64_t(std::fread(p, a[1], a[2], it->second)); });
    M.add_shim("fgets", [](Machine& m, const uint64_t* a) { auto it = files.find(a[2]); auto* p = m.mem().ptr(a[0], a[1]); return (it == files.end() || !p || !std::fgets(reinterpret_cast<char*>(p), int(a[1]), it->second)) ? uint64_t(0) : a[0]; });
    M.add_shim("fseek", [](Machine&, const uint64_t* a) { auto it = files.find(a[0]); return it == files.end() ? uint64_t(-1) : uint64_t(int64_t(std::fseek(it->second, long(a[1]), int(a[2])))); });
    M.add_shim("ftell", [](Machine&, const uint64_t* a) { auto it = files.find(a[0]); return it == files.end() ? uint64_t(-1) : uint64_t(std::ftell(it->second)); });
    M.add_shim("feof", [](Machine&, const uint64_t* a) { auto it = files.find(a[0]); return it == files.end() ? uint64_t(1) : uint64_t(std::feof(it->second) != 0); });
    M.add_shim("fseeko", [](Machine&, const uint64_t* a) { auto it = files.find(a[0]); return it == files.end() ? uint64_t(-1) : uint64_t(int64_t(std::fseek(it->second, long(a[1]), int(a[2])))); });
    M.add_shim("fflush", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("fwrite", [](Machine& m, const uint64_t* a) { auto* p = m.mem().ptr(a[0], a[1] * a[2]); auto it = files.find(a[3]); if (p) std::fwrite(p, a[1], a[2], it != files.end() ? it->second : stderr); return a[2]; });
    M.add_shim("fputs", [](Machine& m, const uint64_t* a) { std::fputs(m.cstr(a[0]).c_str(), stderr); return uint64_t(1); });

    // ---- setjmp / longjmp: jmp_buf layout is ours (x19-x30, sp, d8-d15), always 8-byte slots
    auto save = [](Machine& m, const uint64_t* a) {
        CpuState s = m.cpu().save(); uint64_t b = a[0];
        for (int i = 0; i < 12; i++) m.mem().write<uint64_t>(b + 8 * i, s.x[19 + i]);   // x19..x30
        m.mem().write<uint64_t>(b + 96, s.sp);
        for (int i = 0; i < 8; i++) m.mem().write<uint64_t>(b + 104 + 8 * i, s.v[8 + i][0]);
        return uint64_t(0); };
    for (const char* n : {"setjmp", "_setjmp", "sigsetjmp", "__sigsetjmp"}) M.add_shim(n, save);
    auto restore = [](Machine& m, const uint64_t* a) {
        uint64_t b = a[0]; for (int i = 0; i < 12; i++) m.cpu().set_reg(19 + i, m.mem().read<uint64_t>(b + 8 * i));
        m.cpu().set_sp(m.mem().read<uint64_t>(b + 96));
        for (int i = 0; i < 8; i++) m.cpu().set_vec_lo(8 + i, m.mem().read<uint64_t>(b + 104 + 8 * i));
        return a[1] ? a[1] : uint64_t(1); };
    for (const char* n : {"longjmp", "_longjmp", "siglongjmp"}) M.add_shim(n, restore);

    // ---- misc
    M.add_shim("memchr", [](Machine& m, const uint64_t* a) { for (uint64_t i = 0; i < a[2]; i++) if (m.mem().read<uint8_t>(a[0] + i) == uint8_t(a[1])) return a[0] + i; return uint64_t(0); });
    M.add_shim("newlocale", [](Machine&, const uint64_t*) { return uint64_t(0x1000); });
    M.add_shim("uselocale", [](Machine&, const uint64_t*) { return uint64_t(0x1000); });
    M.add_shim("freelocale", [](Machine&, const uint64_t*) { return uint64_t(0); });
    auto strto = [](Machine& m, const uint64_t* a) { std::string s = m.cstr(a[0]); char* end; unsigned long long v = std::strtoull(s.c_str(), &end, int(a[2])); if (a[1]) m.mem().write<uint64_t>(a[1], a[0] + (end - s.c_str())); return uint64_t(v); };
    for (const char* n : {"strtoull", "strtoul", "strtol", "strtoll"}) M.add_shim(n, strto);
    M.add_shim("atoi", [](Machine& m, const uint64_t* a) { return uint64_t(int64_t(std::atoi(m.cstr(a[0]).c_str()))); });
    M.add_shim("ALooper_forThread", [](Machine& m, const uint64_t*) { static uint64_t l = 0; if (!l) l = m.alloc(16); return l; });
    M.add_shim("ANativeWindow_fromSurface", [](Machine& m, const uint64_t*) { static uint64_t w = 0; if (!w) w = m.alloc(64); return w; });
}

}  // namespace gru
