// GLES commands that need more than argument forwarding: strings, string arrays, buffer mapping.
#include "gru/gles.h"
#include <GLES3/gl32.h>
#include <map>
#include <vector>

namespace gru {
bool gl_debug();
namespace {
struct Mapping { uint64_t guest = 0, capacity = 0; void* host = nullptr; uint64_t length = 0; GLbitfield access = 0; bool active = false; std::vector<uint8_t> orig; bool have_orig = false; int64_t offset = 0; };
std::map<GLuint, Mapping> g_maps;   // keyed by buffer object: games rebind a target while another buffer on it is still mapped

// The buffer currently bound to `target`, found through the matching *_BINDING query.
GLuint bound_buffer(GlHost& host, GLenum target) {
    GLenum q;
    switch (target) {
        case 0x8892: q = 0x8894; break; case 0x8893: q = 0x8895; break; case 0x8A11: q = 0x8A28; break; case 0x8F36: q = 0x8F36; break; case 0x8F37: q = 0x8F37; break;
        case 0x88EB: q = 0x88ED; break; case 0x88EC: q = 0x88EF; break; case 0x8C8E: q = 0x8C8F; break; case 0x92C0: q = 0x92C1; break; case 0x90D2: q = 0x90D3; break;
        case 0x8F3F: q = 0x8F43; break; case 0x90EE: q = 0x90EF; break; default: return 0; }
    using F = void (*)(GLenum, GLint*); static F f = reinterpret_cast<F>(host.proc("glGetIntegerv")); GLint id = 0; if (f) f(q, &id); return GLuint(id); }
std::map<std::string, uint64_t> g_strings;

uint64_t guest_string(Machine& m, const char* s) {
    if (!s) return 0;
    auto it = g_strings.find(s); if (it != g_strings.end()) return it->second;
    return g_strings[s] = m.alloc_cstr(s);
}
// Reads an array of guest string pointers into host strings.
std::vector<std::string> read_strings(Machine& m, uint64_t arr, uint64_t count, uint64_t lengths) {
    std::vector<std::string> out;
    for (uint64_t i = 0; i < count; i++) {
        uint64_t p = m.mem().read<uint64_t>(arr + 8 * i); int32_t len = lengths ? m.mem().read<int32_t>(lengths + 4 * i) : -1;
        out.push_back(len >= 0 ? std::string(reinterpret_cast<const char*>(m.mem().ptr(p, len ? len : 1)), len) : m.cstr(p, 1 << 22));
    }
    return out;
}
}  // namespace

void install_gles_manual(Machine& M, GlHost& host) {
    // Program binaries cached by the host driver do not survive a restart intact, so never offer the game that cache: it compiles from source instead.
    if (auto gi = M.shim("glGetIntegerv")) M.add_shim("glGetIntegerv", [gi](Machine& m, const uint64_t* a) { if (a[0] == 0x87FE /* GL_NUM_PROGRAM_BINARY_FORMATS */) { m.mem().write<int32_t>(a[1], 0); return uint64_t(0); } return gi(m, a); });
    M.add_shim("glProgramBinary", [](Machine&, const uint64_t*) { return uint64_t(0); });
    M.add_shim("glGetString", [&host](Machine& m, const uint64_t* a) {
        using F = const GLubyte* (*)(GLenum); static F f = reinterpret_cast<F>(host.proc("glGetString")); if (!f) return uint64_t(0);
        return guest_string(m, reinterpret_cast<const char*>(f(GLenum(a[0])))); });
    M.add_shim("glGetStringi", [&host](Machine& m, const uint64_t* a) {
        using F = const GLubyte* (*)(GLenum, GLuint); static F f = reinterpret_cast<F>(host.proc("glGetStringi")); if (!f) return uint64_t(0);
        return guest_string(m, reinterpret_cast<const char*>(f(GLenum(a[0]), GLuint(a[1])))); });
    M.add_shim("glShaderSource", [&host](Machine& m, const uint64_t* a) {
        using F = void (*)(GLuint, GLsizei, const GLchar* const*, const GLint*); static F f = reinterpret_cast<F>(host.proc("glShaderSource")); if (!f) return uint64_t(0);
        auto strs = read_strings(m, a[2], a[1], a[3]); std::vector<const GLchar*> ptrs; for (auto& s : strs) ptrs.push_back(s.c_str());
        f(GLuint(a[0]), GLsizei(a[1]), ptrs.data(), nullptr); return uint64_t(0); });
    M.add_shim("glCreateShaderProgramv", [&host](Machine& m, const uint64_t* a) {
        using F = GLuint (*)(GLenum, GLsizei, const GLchar* const*); static F f = reinterpret_cast<F>(host.proc("glCreateShaderProgramv")); if (!f) return uint64_t(0);
        auto strs = read_strings(m, a[2], a[1], 0); std::vector<const GLchar*> ptrs; for (auto& s : strs) ptrs.push_back(s.c_str());
        return uint64_t(f(GLenum(a[0]), GLsizei(a[1]), ptrs.data())); });
    M.add_shim("glTransformFeedbackVaryings", [&host](Machine& m, const uint64_t* a) {
        using F = void (*)(GLuint, GLsizei, const GLchar* const*, GLenum); static F f = reinterpret_cast<F>(host.proc("glTransformFeedbackVaryings")); if (!f) return uint64_t(0);
        auto strs = read_strings(m, a[2], a[1], 0); std::vector<const GLchar*> ptrs; for (auto& s : strs) ptrs.push_back(s.c_str());
        f(GLuint(a[0]), GLsizei(a[1]), ptrs.data(), GLenum(a[3])); return uint64_t(0); });
    M.add_shim("glGetUniformIndices", [&host](Machine& m, const uint64_t* a) {
        using F = void (*)(GLuint, GLsizei, const GLchar* const*, GLuint*); static F f = reinterpret_cast<F>(host.proc("glGetUniformIndices")); if (!f) return uint64_t(0);
        auto strs = read_strings(m, a[2], a[1], 0); std::vector<const GLchar*> ptrs; for (auto& s : strs) ptrs.push_back(s.c_str());
        f(GLuint(a[0]), GLsizei(a[1]), ptrs.data(), static_cast<GLuint*>(host_ptr(m, a[3]))); return uint64_t(0); });
    for (const char* n : {"glDebugMessageCallback", "glDebugMessageCallbackKHR"}) M.add_shim(n, [](Machine&, const uint64_t*) { return uint64_t(0); });

    // Buffer mapping: the guest cannot see host memory, so a guest-side staging copy is handed out and written back on unmap.
    auto map_range = [&host](Machine& m, GLenum target, GLintptr off, GLsizeiptr len, GLbitfield access) -> uint64_t {
        GLuint buf = bound_buffer(host, target);
        using F = void* (*)(GLenum, GLintptr, GLsizeiptr, GLbitfield); static F f = reinterpret_cast<F>(host.proc("glMapBufferRange")); if (!f) return 0;
        // The guest copy must start as what the buffer holds, because unmap writes the whole range back and the game may only change part of it.
        // A write-only mapping gives no promise about its contents (NVIDIA hands out scratch memory), so that content is read with glGetBufferSubData first.
        const bool keep_old = !(access & GL_MAP_INVALIDATE_BUFFER_BIT);
        auto& mp = g_maps[buf];
        if (mp.capacity < uint64_t(len)) { mp.guest = m.alloc(uint64_t(len) + 64, 64); mp.capacity = uint64_t(len); }
        if (keep_old && !(access & GL_MAP_READ_BIT)) {
            using Gs = void (*)(GLenum, GLintptr, GLsizeiptr, void*); static Gs gs = reinterpret_cast<Gs>(host.proc("glGetBufferSubData"));
            if (gs) gs(target, off, len, m.mem().ptr(mp.guest, size_t(len)));
        }
        // GL_MAP_FLUSH_EXPLICIT_BIT (0x10) tells the driver that only ranges passed to glFlushMappedBufferRange are written back. The guest's flush calls are not
        // forwarded (the whole mapping is copied in at unmap), so the driver is asked to treat the entire mapping as written when it is unmapped.
        void* h = f(target, off, len, access & ~GLbitfield(0x0010)); if (!h) return 0;
        if (keep_old && (access & GL_MAP_READ_BIT)) std::memcpy(m.mem().ptr(mp.guest, len), h, len);
        // With GL_MAP_INVALIDATE_RANGE_BIT the driver may hand out fresh storage, so bytes the game did not touch are lost unless the whole range is written back.
        mp.have_orig = keep_old && (access & GL_MAP_WRITE_BIT) && !(access & 0x0004);
        if (mp.have_orig) { const uint8_t* g = static_cast<const uint8_t*>(m.mem().ptr(mp.guest, size_t(len))); mp.orig.assign(g, g + size_t(len)); }
        mp.offset = int64_t(off); mp.host = h; mp.length = uint64_t(len); mp.access = access; mp.active = true; return mp.guest; };
    M.add_shim("glMapBufferRange", [map_range](Machine& m, const uint64_t* a) { return map_range(m, GLenum(a[0]), GLintptr(a[1]), GLsizeiptr(a[2]), GLbitfield(a[3])); });
    auto map_whole = [&host, map_range](Machine& m, const uint64_t* a) {
        using G = void (*)(GLenum, GLenum, GLint*); static G g = reinterpret_cast<G>(host.proc("glGetBufferParameteriv")); GLint size = 0; if (g) g(GLenum(a[0]), GL_BUFFER_SIZE, &size);
        GLenum acc = GLenum(a[1]); GLbitfield bits = acc == GL_WRITE_ONLY ? (GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT) : acc == GL_READ_ONLY ? GL_MAP_READ_BIT : (GL_MAP_READ_BIT | GL_MAP_WRITE_BIT);
        return map_range(m, GLenum(a[0]), 0, size, bits); };
    M.add_shim("glMapBuffer", map_whole); M.add_shim("glMapBufferOES", map_whole);
    auto unmap = [&host](Machine& m, const uint64_t* a) {
        using F = GLboolean (*)(GLenum); static F f = reinterpret_cast<F>(host.proc("glUnmapBuffer")); if (!f) return uint64_t(0);
        auto it = g_maps.find(bound_buffer(host, GLenum(a[0])));
        if (it != g_maps.end() && it->second.active) {
            auto& mp = it->second;
            if (mp.access & GL_MAP_WRITE_BIT) {
                const uint8_t* g = static_cast<const uint8_t*>(m.mem().ptr(mp.guest, mp.length)); uint8_t* d = static_cast<uint8_t*>(mp.host);
                if (!mp.have_orig) std::memcpy(d, g, mp.length);
                else {   // only the bytes the game changed go back: another thread may have updated other parts of this buffer while it was mapped
                    const uint8_t* o = mp.orig.data(); const size_t n = size_t(mp.length);
                    for (size_t i = 0; i < n;) {
                        if (g[i] == o[i]) { i++; continue; }
                        size_t j = i + 1, last = i; while (j < n && j - last <= 32) { if (g[j] != o[j]) last = j; j++; }
                        std::memcpy(d + i, g + i, last - i + 1); i = last + 1;
                    }
                }
            }
            mp.active = false; mp.have_orig = false; mp.orig.clear(); }
        // GRU_GL_DEBUG: check that what the game wrote really is in the buffer afterwards, and that the driver did not report the data lost
        const bool verify = gl_debug() && it != g_maps.end() && (it->second.access & GL_MAP_WRITE_BIT) && it->second.length;
        std::vector<uint8_t> wrote; if (verify) { const uint8_t* g = static_cast<const uint8_t*>(m.mem().ptr(it->second.guest, it->second.length)); wrote.assign(g, g + it->second.length); }
        const GLboolean ok = f(GLenum(a[0]));
        if (!ok) { static int n = 0; if (n++ < 20) std::fprintf(stderr, "[gl] glUnmapBuffer reported the buffer contents as lost (buffer %u)\n", it != g_maps.end() ? unsigned(it->first) : 0u); }
        if (verify && ok) {
            using Gs = void (*)(GLenum, GLintptr, GLsizeiptr, void*); static Gs gs = reinterpret_cast<Gs>(host.proc("glGetBufferSubData"));
            if (gs) { std::vector<uint8_t> back(wrote.size()); gs(GLenum(a[0]), GLintptr(it->second.offset), GLsizeiptr(back.size()), back.data()); size_t bad = 0, first = 0;
                for (size_t i = 0; i < back.size(); i++) if (back[i] != wrote[i]) { if (!bad) first = i; bad++; }
                static int n = 0; if (bad && n++ < 30) std::fprintf(stderr, "[gl] buffer %u: %zu of %zu bytes written by the game are not in the buffer (first at +%zu, map flags 0x%x)\n", unsigned(it->first), bad, back.size(), first, unsigned(it->second.access)); }
        }
        return uint64_t(ok); };
    M.add_shim("glUnmapBuffer", unmap); M.add_shim("glUnmapBufferOES", unmap);
    M.add_shim("glFlushMappedBufferRange", [](Machine&, const uint64_t*) { return uint64_t(0); });
}

}  // namespace gru
