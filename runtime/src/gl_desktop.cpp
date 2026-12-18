// Native OpenGL: what has to change between the engine's OpenGL ES calls and a desktop core-profile context.
// Everything here only runs with --backend native-opengl (GlHost::desktop()).
#include "gru/gles.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace gru {
unsigned gl_emulated_default_fbo();   // gl_wgl.cpp: on Windows an off-screen surface's framebuffer stands in for framebuffer 0
unsigned gl_emulated_read_fbo();
namespace {

thread_local bool t_draw_default = false, t_read_default = false;   // the framebuffer bound for drawing / reading is the emulated "framebuffer 0"

// ES shader text -> desktop GLSL. The engine writes "#version 300 es" (or 310/320 es); desktop 4.5 core accepts the same code with a different version line.
std::string convert_shader(const std::string& src) {
    std::istringstream in(src); std::string out, line; bool es = false;
    while (std::getline(in, line)) {
        size_t i = line.find_first_not_of(" \t");
        if (i != std::string::npos && line.compare(i, 8, "#version") == 0) {
            if (line.find(" es") != std::string::npos) { es = true; out += "#version 450 core\n"; continue; }
        } else if (es && i != std::string::npos && line.compare(i, 10, "#extension") == 0) {
            // Extensions that only exist in ES (or whose features are core in 4.5) are dropped; the desktop compiler would refuse "require" for names it does not know.
            out += "// " + line + "\n"; continue;
        }
        out += line; out += '\n';
    }
    return es ? out : src;
}

// What the engine is told about the context. It believes it has OpenGL ES 3.2 and a typical phone-class extension list.
const char* const kExtensions[] = {
    "GL_EXT_texture_filter_anisotropic", "GL_EXT_color_buffer_float", "GL_EXT_color_buffer_half_float", "GL_EXT_texture_compression_s3tc", "GL_EXT_texture_compression_dxt1",
    "GL_EXT_texture_sRGB_decode", "GL_EXT_texture_border_clamp", "GL_OES_texture_float_linear", "GL_OES_texture_half_float_linear", "GL_EXT_texture_cube_map_array",
    "GL_EXT_draw_buffers_indexed", "GL_EXT_texture_buffer", "GL_EXT_copy_image", "GL_KHR_debug", "GL_EXT_shader_io_blocks", "GL_EXT_geometry_shader", "GL_EXT_tessellation_shader",
    "GL_OES_texture_storage_multisample_2d_array", "GL_EXT_primitive_bounding_box", "GL_OES_sample_variables", "GL_OES_shader_multisample_interpolation", "GL_EXT_texture_view"};
constexpr int kExtensionCount = int(sizeof kExtensions / sizeof *kExtensions);

std::map<const void*, unsigned> g_default_vao;   // desktop core contexts have no VAO 0
std::set<const void*> g_ready;
}  // namespace

// Called after eglMakeCurrent succeeds: one-time state the ES specification has on by default and core profile does not.
void gl_desktop_context_current(GlHost& host, const void* context) {
    if (!host.desktop() || !context || g_ready.count(context)) return;
    g_ready.insert(context);
    using En = void (*)(unsigned); using Gv = void (*)(int, unsigned*); using Bv = void (*)(unsigned);
    auto en = reinterpret_cast<En>(host.proc("glEnable")); auto gv = reinterpret_cast<Gv>(host.proc("glGenVertexArrays")); auto bv = reinterpret_cast<Bv>(host.proc("glBindVertexArray"));
    if (!en || !gv || !bv) return;
    en(0x8642 /*GL_PROGRAM_POINT_SIZE: ES lets shaders write gl_PointSize freely*/); en(0x8D69 /*GL_PRIMITIVE_RESTART_FIXED_INDEX: always on in ES*/); en(0x884F /*GL_TEXTURE_CUBE_MAP_SEAMLESS*/);
    unsigned vao = 0; gv(1, &vao); g_default_vao[context] = vao; bv(vao);
}

void install_gl_desktop(Machine& M, GlHost& host) {
    if (!host.desktop()) return;
    M.add_shim("glShaderSource", [&host](Machine& m, const uint64_t* a) {
        using F = void (*)(unsigned, int, const char* const*, const int*); static F f = reinterpret_cast<F>(host.proc("glShaderSource")); if (!f) return uint64_t(0);
        std::string all;
        for (uint64_t i = 0; i < a[1]; i++) {
            uint64_t p = m.mem().read<uint64_t>(a[2] + 8 * i); int32_t len = a[3] ? m.mem().read<int32_t>(a[3] + 4 * i) : -1;
            all += len >= 0 ? std::string(reinterpret_cast<const char*>(m.mem().ptr(p, len ? len : 1)), size_t(len)) : m.cstr(p, 1 << 22);
        }
        const std::string conv = convert_shader(all); const char* s = conv.c_str(); f(unsigned(a[0]), 1, &s, nullptr); return uint64_t(0); });

    // Identity: ES 3.2 on top of whatever the driver is.
    auto strings = std::make_shared<std::map<unsigned, uint64_t>>();
    M.add_shim("glGetString", [&host, strings](Machine& m, const uint64_t* a) {
        using F = const unsigned char* (*)(unsigned); static F f = reinterpret_cast<F>(host.proc("glGetString")); if (!f) return uint64_t(0);
        const unsigned name = unsigned(a[0]); auto it = strings->find(name); if (it != strings->end()) return it->second;
        std::string s;
        if (name == 0x1F02) s = std::string("OpenGL ES 3.2 gru-native (") + reinterpret_cast<const char*>(f(0x1F02)) + ")";   // GL_VERSION
        else if (name == 0x8B8C) s = "OpenGL ES GLSL ES 3.20";                                                                   // GL_SHADING_LANGUAGE_VERSION
        else if (name == 0x1F03) { for (int i = 0; i < kExtensionCount; i++) { if (i) s += ' '; s += kExtensions[i]; } }       // GL_EXTENSIONS
        else if (const char* r = reinterpret_cast<const char*>(f(name))) s = r;
        else return uint64_t(0);
        return (*strings)[name] = m.alloc_cstr(s.c_str()); });
    auto ext_strings = std::make_shared<std::vector<uint64_t>>(kExtensionCount, 0);
    M.add_shim("glGetStringi", [ext_strings](Machine& m, const uint64_t* a) {
        if (unsigned(a[0]) != 0x1F03 || a[1] >= uint64_t(kExtensionCount)) return uint64_t(0);
        uint64_t& g = (*ext_strings)[a[1]]; if (!g) g = m.alloc_cstr(kExtensions[a[1]]); return g; });
    if (auto gi = M.shim("glGetIntegerv")) M.add_shim("glGetIntegerv", [gi](Machine& m, const uint64_t* a) {
        int v = -1; switch (unsigned(a[0])) {
            case 0x0D52: case 0x0D53: case 0x0D54: case 0x0D55: v = 8; break;   // colour bits of the default framebuffer (core profile has no such query)
            case 0x0D56: v = 24; break; case 0x0D57: v = 8; break;               // depth, stencil
            case 0x821B: v = 3; break; case 0x821C: v = 2; break;                // GL_MAJOR_VERSION, GL_MINOR_VERSION as ES 3.2
            case 0x821D: v = kExtensionCount; break; }
        if (v < 0 && (unsigned(a[0]) == 0x8CA6 || unsigned(a[0]) == 0x8CAA || unsigned(a[0]) == 0x8CA9 || unsigned(a[0]) == 0x8CA8)) {   // the emulated framebuffer 0 reports as 0
            const bool read = unsigned(a[0]) == 0x8CAA || unsigned(a[0]) == 0x8CA8; if (read ? t_read_default : t_draw_default) { m.mem().write<int32_t>(a[1], 0); return uint64_t(0); } }                            // GL_NUM_EXTENSIONS
        if (v >= 0) { m.mem().write<int32_t>(a[1], v); return uint64_t(0); }
        return gi(m, a); });
    // Off-screen surfaces draw into an emulated framebuffer 0 (Windows): the calls that treat framebuffer 0 specially are translated.
    M.add_shim("glBindFramebuffer", [&host](Machine&, const uint64_t* a) {
        using F = void (*)(unsigned, unsigned); static F f = reinterpret_cast<F>(host.proc("glBindFramebuffer")); if (!f) return uint64_t(0);
        const unsigned target = unsigned(a[0]); unsigned id = unsigned(a[1]); const bool draw = target == 0x8D40 || target == 0x8CA9, read = target == 0x8D40 || target == 0x8CA8;
        if (!id) { const unsigned d = draw ? gl_emulated_default_fbo() : 0, r = read ? gl_emulated_read_fbo() : 0; if (draw) t_draw_default = d != 0; if (read) t_read_default = r != 0;
                   id = draw ? d : r; if (target == 0x8D40 && d != r) { f(0x8CA9, d); f(0x8CA8, r); return uint64_t(0); } }
        else { if (draw) t_draw_default = false; if (read) t_read_default = false; }
        f(target, id); return uint64_t(0); });
    M.add_shim("glDrawBuffers", [&host, g = M.shim("glDrawBuffers")](Machine& m, const uint64_t* a) {   // on the emulated framebuffer 0 the colour buffer is attachment 0, not GL_BACK
        if (!t_draw_default || !a[0] || a[1] == 0) return g(m, a);
        uint64_t b[2] = {a[0], a[1]}; std::vector<unsigned> v(a[0]); for (uint64_t i = 0; i < a[0]; i++) { unsigned x = m.mem().read<uint32_t>(a[1] + 4 * i); v[i] = x == 0x0405 ? 0x8CE0 : x; }
        using F = void (*)(int, const unsigned*); static F f = reinterpret_cast<F>(host.proc("glDrawBuffers")); (void)b; if (f) f(int(a[0]), v.data()); return uint64_t(0); });
    M.add_shim("glReadBuffer", [&host, g = M.shim("glReadBuffer")](Machine& m, const uint64_t* a) {
        if (!t_read_default || unsigned(a[0]) != 0x0405) return g(m, a);
        using F = void (*)(unsigned); static F f = reinterpret_cast<F>(host.proc("glReadBuffer")); if (f) f(0x8CE0); return uint64_t(0); });
    for (const char* name : {"glInvalidateFramebuffer", "glDiscardFramebufferEXT"}) {   // attachments GL_COLOR/GL_DEPTH/GL_STENCIL name the default framebuffer's buffers
        M.add_shim(name, [&host, g = M.shim(name)](Machine& m, const uint64_t* a) {
            if (!t_draw_default || !a[2]) return g ? g(m, a) : uint64_t(0);
            std::vector<unsigned> v(a[1]); for (uint64_t i = 0; i < a[1]; i++) { unsigned x = m.mem().read<uint32_t>(a[2] + 4 * i); v[i] = x == 0x1800 ? 0x8CE0 : x == 0x1801 ? 0x8D00 : x == 0x1802 ? 0x8D20 : x; }
            using F = void (*)(unsigned, int, const unsigned*); static F f = reinterpret_cast<F>(host.proc("glInvalidateFramebuffer")); if (f) f(unsigned(a[0]), int(a[1]), v.data()); return uint64_t(0); });
    }
    // VAO 0 does not exist in core profile: the context's own default stands in for it.
    M.add_shim("glBindVertexArray", [&host](Machine&, const uint64_t* a) {
        using F = void (*)(unsigned); static F f = reinterpret_cast<F>(host.proc("glBindVertexArray")); if (!f) return uint64_t(0);
        unsigned v = unsigned(a[0]);
        if (!v) { using C = void* (*)(); static C cur = reinterpret_cast<C>(host.proc("eglGetCurrentContext")); auto it = g_default_vao.find(cur ? cur() : nullptr); if (it != g_default_vao.end()) v = it->second; }
        f(v); return uint64_t(0); });
}

}  // namespace gru
