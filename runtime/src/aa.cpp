#include <string>
// Anti-aliasing and rendering diagnostics that live between the engine and the host's GLES.
//  - FXAA: before each frame is shown, the finished image is copied into a texture and redrawn through an edge-smoothing shader.
//    This runs in a private GLES context that shares the engine's context, so none of the engine's GL state is touched.
//  - Debug messages: in debug mode the host's GL driver reports errors and warnings to the log.
#include "gru/gles.h"
#include "gru/vk.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <vector>

namespace gru {
static int g_context_minor = 0;
void set_context_minor(int m) { g_context_minor = m; }
int context_minor() { return g_context_minor; }
namespace {
std::string g_aa = "off"; bool g_debug = false; void* g_config = nullptr;

using GLenum_ = unsigned; using GLint_ = int; using GLuint_ = unsigned; using GLsizei_ = int;
enum : unsigned { GL_VERTEX_SHADER_ = 0x8B31, GL_FRAGMENT_SHADER_ = 0x8B30, GL_COMPILE_STATUS_ = 0x8B81, GL_LINK_STATUS_ = 0x8B82, GL_TEXTURE_2D_ = 0x0DE1, GL_TEXTURE0_ = 0x84C0,
    GL_RGBA_ = 0x1908, GL_UNSIGNED_BYTE_ = 0x1401, GL_TEXTURE_MIN_FILTER_ = 0x2801, GL_TEXTURE_MAG_FILTER_ = 0x2800, GL_LINEAR_ = 0x2601, GL_TEXTURE_WRAP_S_ = 0x2802, GL_TEXTURE_WRAP_T_ = 0x2803,
    GL_CLAMP_TO_EDGE_ = 0x812F, GL_TRIANGLES_ = 4, GL_FRAMEBUFFER_ = 0x8D40, GL_READ_FRAMEBUFFER_ = 0x8CA8, GL_READ_FRAMEBUFFER_BINDING_ = 0x8CAA, GL_TEXTURE_BINDING_2D_ = 0x8069,
    GL_ACTIVE_TEXTURE_ = 0x84E0, GL_DEPTH_TEST_ = 0x0B71, GL_STENCIL_TEST_ = 0x0B90, GL_BLEND_ = 0x0BE2, GL_CULL_FACE_ = 0x0B44, GL_SCISSOR_TEST_ = 0x0C11, GL_DEBUG_OUTPUT_ = 0x92E0, GL_DEBUG_OUTPUT_SYNCHRONOUS_ = 0x8242 };

struct Gl {
    void (*GenTextures)(GLsizei_, GLuint_*); void (*BindTexture)(GLenum_, GLuint_); void (*TexImage2D)(GLenum_, GLint_, GLint_, GLsizei_, GLsizei_, GLint_, GLenum_, GLenum_, const void*);
    void (*TexParameteri)(GLenum_, GLenum_, GLint_); void (*CopyTexSubImage2D)(GLenum_, GLint_, GLint_, GLint_, GLint_, GLint_, GLsizei_, GLsizei_);
    GLuint_ (*CreateShader)(GLenum_); void (*ShaderSource)(GLuint_, GLsizei_, const char* const*, const GLint_*); void (*CompileShader)(GLuint_); void (*GetShaderiv)(GLuint_, GLenum_, GLint_*);
    void (*GetShaderInfoLog)(GLuint_, GLsizei_, GLsizei_*, char*); GLuint_ (*CreateProgram)(); void (*AttachShader)(GLuint_, GLuint_); void (*LinkProgram)(GLuint_); void (*GetProgramiv)(GLuint_, GLenum_, GLint_*);
    void (*UseProgram)(GLuint_); GLint_ (*GetUniformLocation)(GLuint_, const char*); void (*Uniform1i)(GLint_, GLint_); void (*Uniform2f)(GLint_, float, float);
    void (*Viewport)(GLint_, GLint_, GLsizei_, GLsizei_); void (*Disable)(GLenum_); void (*DrawArrays)(GLenum_, GLint_, GLsizei_); void (*GenVertexArrays)(GLsizei_, GLuint_*); void (*BindVertexArray)(GLuint_);
    void (*GetIntegerv)(GLenum_, GLint_*); void (*ActiveTexture)(GLenum_); void (*BindFramebuffer)(GLenum_, GLuint_); void (*Flush)(); void (*ColorMask)(unsigned char, unsigned char, unsigned char, unsigned char);
    void (*Enable)(GLenum_); void (*Scissor)(GLint_, GLint_, GLsizei_, GLsizei_); void (*ClearColor)(float, float, float, float); void (*Clear)(unsigned);
    bool load(GlHost& h) {
#define L(n) n = reinterpret_cast<decltype(n)>(h.proc("gl" #n)); if (!n) return false;
        L(GenTextures) L(BindTexture) L(TexImage2D) L(TexParameteri) L(CopyTexSubImage2D) L(CreateShader) L(ShaderSource) L(CompileShader) L(GetShaderiv) L(GetShaderInfoLog) L(CreateProgram) L(AttachShader) L(LinkProgram)
        L(GetProgramiv) L(UseProgram) L(GetUniformLocation) L(Uniform1i) L(Uniform2f) L(Viewport) L(Disable) L(DrawArrays) L(GenVertexArrays) L(BindVertexArray) L(GetIntegerv) L(ActiveTexture) L(BindFramebuffer) L(Flush) L(ColorMask) L(Enable) L(Scissor) L(ClearColor) L(Clear)
#undef L
        return true; }
};

const char* kVertex = "#version 300 es\nvoid main() { vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)); gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }\n";
// Edge-aware smoothing in the style of FXAA: find the edge direction from the luma of the four diagonal neighbours and blur along it.
const char* kFragment = R"(#version 300 es
precision highp float;
uniform sampler2D uTex; uniform vec2 uInv; out vec4 o;
float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
void main() {
    vec2 uv = gl_FragCoord.xy * uInv;
    vec4 m4 = texture(uTex, uv); vec3 rgbM = m4.rgb;
    vec3 rgbNW = texture(uTex, uv + vec2(-1.0, -1.0) * uInv).rgb, rgbNE = texture(uTex, uv + vec2(1.0, -1.0) * uInv).rgb;
    vec3 rgbSW = texture(uTex, uv + vec2(-1.0, 1.0) * uInv).rgb, rgbSE = texture(uTex, uv + vec2(1.0, 1.0) * uInv).rgb;
    float lM = luma(rgbM), lNW = luma(rgbNW), lNE = luma(rgbNE), lSW = luma(rgbSW), lSE = luma(rgbSE);
    float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE))), lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
    if (lMax - lMin < max(0.0312, lMax * 0.125)) { o = m4; return; }
    vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), (lNW + lSW) - (lNE + lSE));
    float reduce = max((lNW + lNE + lSW + lSE) * 0.03125, 0.0078125);
    dir = clamp(dir / (min(abs(dir.x), abs(dir.y)) + reduce), -8.0, 8.0) * uInv;
    vec3 a = 0.5 * (texture(uTex, uv + dir * (1.0 / 3.0 - 0.5)).rgb + texture(uTex, uv + dir * (2.0 / 3.0 - 0.5)).rgb);
    vec3 b = a * 0.5 + 0.25 * (texture(uTex, uv + dir * -0.5).rgb + texture(uTex, uv + dir * 0.5).rgb);
    float lB = luma(b); o = vec4((lB < lMin || lB > lMax) ? a : b, m4.a);
}
)";

struct Fxaa {
    bool tried = false, ok = false; Gl gl{}; EGLContext ctx = nullptr; GLuint_ tex = 0, prog = 0, vao = 0; int tw = 0, th = 0; GLint_ u_tex = -1, u_inv = -1;
};
Fxaa g_fxaa;

GLuint_ compile(Gl& g, GLenum_ type, const char* src) {
    GLuint_ s = g.CreateShader(type); g.ShaderSource(s, 1, &src, nullptr); g.CompileShader(s); GLint_ ok = 0; g.GetShaderiv(s, GL_COMPILE_STATUS_, &ok);
    if (!ok) { char log[512] = ""; g.GetShaderInfoLog(s, 511, nullptr, log); std::fprintf(stderr, "[gru] anti-aliasing shader failed: %s\n", log); return 0; }
    return s;
}

bool setup(GlHost& host, EGLDisplay dpy, EGLContext unity_ctx, EGLSurface surf) {
    Fxaa& f = g_fxaa; f.tried = true;
    using QC = EGLBoolean (*)(EGLDisplay, EGLContext, EGLint, EGLint*); using CC = EGLBoolean (*)(EGLDisplay, const EGLint*, EGLConfig*, EGLint, EGLint*);
    using MK = EGLContext (*)(EGLDisplay, EGLConfig, EGLContext, const EGLint*); using MC = EGLBoolean (*)(EGLDisplay, EGLSurface, EGLSurface, EGLContext);
    auto qc = reinterpret_cast<QC>(host.proc("eglQueryContext")); auto cc = reinterpret_cast<CC>(host.proc("eglChooseConfig")); auto mk = reinterpret_cast<MK>(host.proc("eglCreateContext")); auto mc = reinterpret_cast<MC>(host.proc("eglMakeCurrent"));
    if (!qc || !cc || !mk || !mc) { std::fprintf(stderr, "[gru] aa: host EGL lacks a needed call\n"); return false; }
    if (!f.gl.load(host)) { std::fprintf(stderr, "[gru] aa: host GLES lacks a needed call\n"); return false; }
    (void)qc; EGLConfig cfg = reinterpret_cast<EGLConfig>(g_config);
    if (!cfg) {   // the engine made its context without naming a config: use the one the surface has
        using QS = EGLBoolean (*)(EGLDisplay, EGLSurface, EGLint, EGLint*); auto qs = reinterpret_cast<QS>(host.proc("eglQuerySurface")); EGLint id = 0, n = 0;
        if (!qs || !qs(dpy, surf, EGL_CONFIG_ID, &id)) { std::fprintf(stderr, "[gru] aa: cannot tell which config the surface uses\n"); return false; }
        EGLint at[] = {EGL_CONFIG_ID, id, EGL_NONE}; if (!cc(dpy, at, &cfg, 1, &n) || n < 1) { std::fprintf(stderr, "[gru] aa: cannot find config %d\n", id); return false; }
    }
    EGLint ca[] = {0x3098, 3, 0x30FB, context_minor(), EGL_NONE}; f.ctx = mk(dpy, cfg, unity_ctx, ca); if (!f.ctx) { std::fprintf(stderr, "[gru] aa: cannot create the second context\n"); return false; }
    EGLSurface rd = reinterpret_cast<EGLSurface(*)(EGLint)>(host.proc("eglGetCurrentSurface"))(EGL_READ), dr = reinterpret_cast<EGLSurface(*)(EGLint)>(host.proc("eglGetCurrentSurface"))(EGL_DRAW);
    if (!mc(dpy, surf, surf, f.ctx)) { std::fprintf(stderr, "[gru] aa: cannot use the second context\n"); return false; }
    Gl& g = f.gl; GLuint_ vs = compile(g, GL_VERTEX_SHADER_, kVertex), fs = compile(g, GL_FRAGMENT_SHADER_, kFragment); bool good = vs && fs;
    if (good) { f.prog = g.CreateProgram(); g.AttachShader(f.prog, vs); g.AttachShader(f.prog, fs); g.LinkProgram(f.prog); GLint_ ok = 0; g.GetProgramiv(f.prog, GL_LINK_STATUS_, &ok); good = ok != 0;
        f.u_tex = g.GetUniformLocation(f.prog, "uTex"); f.u_inv = g.GetUniformLocation(f.prog, "uInv"); g.GenVertexArrays(1, &f.vao); g.GenTextures(1, &f.tex); }
    mc(dpy, dr, rd, unity_ctx); return good;
}
}  // namespace

void aa_note_config(void* config) { g_config = config; }
void set_antialiasing(const std::string& mode) { g_aa = mode; }
const std::string& antialiasing() { return g_aa; }
void set_gl_debug(bool on) { g_debug = on; }
bool gl_debug() { return g_debug; }

// Called just before the engine's frame is shown. Does nothing unless FXAA is selected.
void aa_before_swap(GlHost& host, EGLDisplay dpy, EGLSurface surf) {
    if (g_aa != "fxaa" && g_aa != "lite" && g_aa != "smaa") return; Fxaa& f = g_fxaa;
    using CU = EGLContext (*)(); using SU = EGLSurface (*)(EGLint); using MC = EGLBoolean (*)(EGLDisplay, EGLSurface, EGLSurface, EGLContext); using QS = EGLBoolean (*)(EGLDisplay, EGLSurface, EGLint, EGLint*);
    auto cur = reinterpret_cast<CU>(host.proc("eglGetCurrentContext")); auto cs = reinterpret_cast<SU>(host.proc("eglGetCurrentSurface")); auto mc = reinterpret_cast<MC>(host.proc("eglMakeCurrent")); auto qs = reinterpret_cast<QS>(host.proc("eglQuerySurface"));
    if (!cur || !cs || !mc || !qs) return; EGLContext uctx = cur(); if (!uctx || surf == EGL_NO_SURFACE) return;
    if (!f.tried) { f.ok = setup(host, dpy, uctx, surf); if (!f.ok) std::fprintf(stderr, "[gru] anti-aliasing (FXAA) could not be set up; continuing without it\n"); else std::fprintf(stderr, "[gru] anti-aliasing: FXAA\n"); }
    if (!f.ok) return;
    EGLint w = 0, h = 0; qs(dpy, surf, EGL_WIDTH, &w); qs(dpy, surf, EGL_HEIGHT, &h); if (w <= 0 || h <= 0) return;
    EGLSurface rd = cs(EGL_READ), dr = cs(EGL_DRAW); Gl& g = f.gl;
    if (w != f.tw || h != f.th) {   // (re)allocate the copy of the frame in the private context
        if (!mc(dpy, surf, surf, f.ctx)) { f.ok = false; return; }
        g.ActiveTexture(GL_TEXTURE0_); g.BindTexture(GL_TEXTURE_2D_, f.tex); g.TexImage2D(GL_TEXTURE_2D_, 0, GL_RGBA_, w, h, 0, GL_RGBA_, GL_UNSIGNED_BYTE_, nullptr);
        g.TexParameteri(GL_TEXTURE_2D_, GL_TEXTURE_MIN_FILTER_, GL_LINEAR_); g.TexParameteri(GL_TEXTURE_2D_, GL_TEXTURE_MAG_FILTER_, GL_LINEAR_);
        g.TexParameteri(GL_TEXTURE_2D_, GL_TEXTURE_WRAP_S_, GL_CLAMP_TO_EDGE_); g.TexParameteri(GL_TEXTURE_2D_, GL_TEXTURE_WRAP_T_, GL_CLAMP_TO_EDGE_); g.Flush();
        f.tw = w; f.th = h; mc(dpy, dr, rd, uctx);
    }
    // 1. in the engine's context: copy the finished frame (the engine's own bindings are put back afterwards)
    GLint_ old_tex = 0, old_active = 0, old_read = 0; g.GetIntegerv(GL_ACTIVE_TEXTURE_, &old_active); g.ActiveTexture(GL_TEXTURE0_); g.GetIntegerv(GL_TEXTURE_BINDING_2D_, &old_tex);
    g.GetIntegerv(GL_READ_FRAMEBUFFER_BINDING_, &old_read); g.BindFramebuffer(GL_READ_FRAMEBUFFER_, 0);
    g.BindTexture(GL_TEXTURE_2D_, f.tex); g.CopyTexSubImage2D(GL_TEXTURE_2D_, 0, 0, 0, 0, 0, w, h);
    g.BindTexture(GL_TEXTURE_2D_, GLuint_(old_tex)); g.BindFramebuffer(GL_READ_FRAMEBUFFER_, GLuint_(old_read)); g.ActiveTexture(GLenum_(old_active)); g.Flush();
    // 2. in the private context: draw it back over the frame, smoothed
    if (!mc(dpy, surf, surf, f.ctx)) { mc(dpy, dr, rd, uctx); return; }
    g.BindFramebuffer(GL_FRAMEBUFFER_, 0); g.Viewport(0, 0, w, h);
    for (unsigned cap : {GL_DEPTH_TEST_, GL_STENCIL_TEST_, GL_BLEND_, GL_CULL_FACE_, GL_SCISSOR_TEST_}) g.Disable(cap);
    g.ColorMask(1, 1, 1, 1); g.UseProgram(f.prog); g.ActiveTexture(GL_TEXTURE0_); g.BindTexture(GL_TEXTURE_2D_, f.tex); g.Uniform1i(f.u_tex, 0); g.Uniform2f(f.u_inv, 1.0f / float(w), 1.0f / float(h));
    g.BindVertexArray(f.vao); g.DrawArrays(GL_TRIANGLES_, 0, 3);
    // the engine's swap then shows this; hand the surface back to the engine's context first
    g.Flush(); mc(dpy, dr, rd, uctx);
}

// ---- showing the frame
// The game draws into an off-screen surface at its own (often much larger) size. Each finished frame is copied into a texture, smoothed if FXAA is selected, and then
// shrunk with a box filter into a surface that is exactly the size of the window. Programs that draw on top of the window (frame-rate counters and the like) therefore
// see an ordinary window-sized picture instead of one three times too large.
namespace {
const char* kBoxFragment = R"(#version 300 es
precision highp float;
uniform sampler2D uTex; uniform vec2 uOut; uniform int uN; out vec4 o;
void main() {
    vec2 uv = gl_FragCoord.xy / uOut; vec2 foot = 1.0 / uOut; vec4 sum = vec4(0.0);
    for (int y = 0; y < uN; y++) for (int x = 0; x < uN; x++) sum += texture(uTex, uv + ((vec2(float(x), float(y)) + 0.5) / float(uN) - 0.5) * foot);
    o = sum / float(uN * uN);
}
)";
struct Present {
    bool tried = false, ok = false; Gl gl{}; EGLContext ctx = nullptr; EGLSurface win = nullptr; GLuint_ tex = 0, tex2 = 0, fbo = 0, fx = 0, box = 0, vao = 0; int tw = 0, th = 0, interval = -1; long count = 0;
    GLint_ fx_tex = -1, fx_inv = -1, bx_tex = -1, bx_out = -1, bx_n = -1;
    void (*GenFramebuffers)(GLsizei_, GLuint_*) = nullptr; void (*FramebufferTexture2D)(GLenum_, GLenum_, GLenum_, GLuint_, GLint_) = nullptr; void (*ReadPixels)(GLint_, GLint_, GLsizei_, GLsizei_, GLenum_, GLenum_, void*) = nullptr;
    void (*Uniform1i_)(GLint_, GLint_) = nullptr;
};
Present g_present;
GLuint_ link(Gl& g, const char* fs_src, const char* name) {
    GLuint_ vs = compile(g, GL_VERTEX_SHADER_, kVertex), fs = compile(g, GL_FRAGMENT_SHADER_, fs_src); if (!vs || !fs) return 0;
    GLuint_ pr = g.CreateProgram(); g.AttachShader(pr, vs); g.AttachShader(pr, fs); g.LinkProgram(pr); GLint_ ok = 0; g.GetProgramiv(pr, GL_LINK_STATUS_, &ok);
    if (!ok) { std::fprintf(stderr, "[gru] the %s shader did not link\n", name); return 0; }
    return pr;
}
}  // namespace

// window == nullptr is a test: the "window" is then a second off-screen surface of test_w x test_h.
bool present_offscreen(GlHost& host, EGLDisplay dpy, EGLSurface game, void* cfg, void* window, int test_w, int test_h, int interval) {
    Present& P = g_present; if (P.tried && !P.ok) return false;
    using CU = EGLContext (*)(); using SU = EGLSurface (*)(EGLint); using MC = EGLBoolean (*)(EGLDisplay, EGLSurface, EGLSurface, EGLContext); using QS = EGLBoolean (*)(EGLDisplay, EGLSurface, EGLint, EGLint*);
    using MK = EGLContext (*)(EGLDisplay, EGLConfig, EGLContext, const EGLint*); using WS = EGLSurface (*)(EGLDisplay, EGLConfig, EGLNativeWindowType, const EGLint*); using PS = EGLSurface (*)(EGLDisplay, EGLConfig, const EGLint*);
    using SB = EGLBoolean (*)(EGLDisplay, EGLSurface); using SI = EGLBoolean (*)(EGLDisplay, EGLint);
    auto cur = reinterpret_cast<CU>(host.proc("eglGetCurrentContext")); auto cs = reinterpret_cast<SU>(host.proc("eglGetCurrentSurface")); auto mc = reinterpret_cast<MC>(host.proc("eglMakeCurrent")); auto qs = reinterpret_cast<QS>(host.proc("eglQuerySurface"));
    auto mk = reinterpret_cast<MK>(host.proc("eglCreateContext")); auto cw = reinterpret_cast<WS>(host.proc("eglCreateWindowSurface")); auto cp = reinterpret_cast<PS>(host.proc("eglCreatePbufferSurface"));
    auto sb = reinterpret_cast<SB>(host.proc("eglSwapBuffers")); auto si = reinterpret_cast<SI>(host.proc("eglSwapInterval"));
    if (!cur || !cs || !mc || !qs || !mk || !sb) return false; EGLContext uctx = cur(); if (!uctx || game == EGL_NO_SURFACE) return false;
    EGLSurface rd = cs(EGL_READ), dr = cs(EGL_DRAW); Gl& g = P.gl;
    auto fail = [&](const char* why) { std::fprintf(stderr, "[gru] could not set up the window-sized picture: %s\n", why); P.tried = true; P.ok = false; mc(dpy, dr, rd, uctx); return false; };
    if (!P.tried) {
        P.tried = true;
        if (!g.load(host)) return fail("host GLES lacks a needed call");
        P.GenFramebuffers = reinterpret_cast<decltype(P.GenFramebuffers)>(host.proc("glGenFramebuffers")); P.FramebufferTexture2D = reinterpret_cast<decltype(P.FramebufferTexture2D)>(host.proc("glFramebufferTexture2D")); P.ReadPixels = reinterpret_cast<decltype(P.ReadPixels)>(host.proc("glReadPixels"));
        if (!P.GenFramebuffers || !P.FramebufferTexture2D) return fail("host GLES lacks framebuffers");
        EGLConfig c = reinterpret_cast<EGLConfig>(cfg);
        if (window) { if (!cw) return fail("no window-surface call"); P.win = cw(dpy, c, reinterpret_cast<EGLNativeWindowType>(window), nullptr); }
        else { EGLint at[] = {EGL_WIDTH, test_w, EGL_HEIGHT, test_h, EGL_NONE}; if (cp) P.win = cp(dpy, c, at); }
        if (!P.win) return fail("the window surface could not be created");
        EGLint ca[] = {0x3098, 3, 0x30FB, context_minor(), EGL_NONE}; P.ctx = mk(dpy, c, uctx, ca); if (!P.ctx) return fail("no second context");
        if (!mc(dpy, P.win, P.win, P.ctx)) return fail("the second context cannot draw to the window");
        P.fx = link(g, kFragment, "smoothing"); P.box = link(g, kBoxFragment, "shrinking"); if (!P.fx || !P.box) return fail("shaders");
        P.fx_tex = g.GetUniformLocation(P.fx, "uTex"); P.fx_inv = g.GetUniformLocation(P.fx, "uInv"); P.bx_tex = g.GetUniformLocation(P.box, "uTex"); P.bx_out = g.GetUniformLocation(P.box, "uOut");
        P.bx_n = g.GetUniformLocation(P.box, "uN"); g.GenVertexArrays(1, &P.vao); g.GenTextures(1, &P.tex); g.GenTextures(1, &P.tex2); P.GenFramebuffers(1, &P.fbo);
        mc(dpy, dr, rd, uctx); P.ok = true; std::fprintf(stderr, "[gru] the game is drawn off-screen and shrunk into the window\n");
    }
    EGLint w = 0, h = 0; qs(dpy, game, EGL_WIDTH, &w); qs(dpy, game, EGL_HEIGHT, &h); if (w <= 0 || h <= 0) return false;
    auto tex_setup = [&](GLuint_ t) { g.BindTexture(GL_TEXTURE_2D_, t); g.TexImage2D(GL_TEXTURE_2D_, 0, GL_RGBA_, w, h, 0, GL_RGBA_, GL_UNSIGNED_BYTE_, nullptr);
        g.TexParameteri(GL_TEXTURE_2D_, GL_TEXTURE_MIN_FILTER_, GL_LINEAR_); g.TexParameteri(GL_TEXTURE_2D_, GL_TEXTURE_MAG_FILTER_, GL_LINEAR_);
        g.TexParameteri(GL_TEXTURE_2D_, GL_TEXTURE_WRAP_S_, GL_CLAMP_TO_EDGE_); g.TexParameteri(GL_TEXTURE_2D_, GL_TEXTURE_WRAP_T_, GL_CLAMP_TO_EDGE_); };
    if (w != P.tw || h != P.th) {
        if (!mc(dpy, P.win, P.win, P.ctx)) { mc(dpy, dr, rd, uctx); return false; }
        g.ActiveTexture(GL_TEXTURE0_); tex_setup(P.tex); tex_setup(P.tex2); g.Flush(); P.tw = w; P.th = h; mc(dpy, dr, rd, uctx);
    }
    // 1. in the game's context: copy the finished frame (the game's own bindings are put back afterwards)
    GLint_ old_tex = 0, old_active = 0, old_read = 0; g.GetIntegerv(GL_ACTIVE_TEXTURE_, &old_active); g.ActiveTexture(GL_TEXTURE0_); g.GetIntegerv(GL_TEXTURE_BINDING_2D_, &old_tex);
    g.GetIntegerv(GL_READ_FRAMEBUFFER_BINDING_, &old_read); g.BindFramebuffer(GL_READ_FRAMEBUFFER_, 0);
    g.BindTexture(GL_TEXTURE_2D_, P.tex); g.CopyTexSubImage2D(GL_TEXTURE_2D_, 0, 0, 0, 0, 0, w, h);
    g.BindTexture(GL_TEXTURE_2D_, GLuint_(old_tex)); g.BindFramebuffer(GL_READ_FRAMEBUFFER_, GLuint_(old_read)); g.ActiveTexture(GLenum_(old_active)); g.Flush();
    // 2. in the private context: smooth, shrink into the window, show
    if (!mc(dpy, P.win, P.win, P.ctx)) { mc(dpy, dr, rd, uctx); return false; }
    static const bool vsync = std::getenv("GRU_VSYNC") != nullptr;   // the player paces frames itself; waiting for the display as well can drop a frame that is a hair late to half speed
    if (!vsync) interval = 0;
    if (si && interval != P.interval) { si(dpy, EGLint(interval)); P.interval = interval; }
    EGLint ww = 0, wh = 0; qs(dpy, P.win, EGL_WIDTH, &ww); qs(dpy, P.win, EGL_HEIGHT, &wh);
    bool shown = false;
    if (ww > 0 && wh > 0) {
        for (unsigned cap : {GL_DEPTH_TEST_, GL_STENCIL_TEST_, GL_BLEND_, GL_CULL_FACE_, GL_SCISSOR_TEST_}) g.Disable(cap);
        g.ColorMask(1, 1, 1, 1); g.ActiveTexture(GL_TEXTURE0_); g.BindVertexArray(P.vao);
        GLuint_ src = P.tex;
        if (g_aa == "fxaa" || g_aa == "lite" || g_aa == "smaa") {
            g.BindFramebuffer(GL_FRAMEBUFFER_, P.fbo); P.FramebufferTexture2D(GL_FRAMEBUFFER_, 0x8CE0, GL_TEXTURE_2D_, P.tex2, 0); g.Viewport(0, 0, w, h);
            g.UseProgram(P.fx); g.BindTexture(GL_TEXTURE_2D_, P.tex); g.Uniform1i(P.fx_tex, 0); g.Uniform2f(P.fx_inv, 1.0f / float(w), 1.0f / float(h)); g.DrawArrays(GL_TRIANGLES_, 0, 3); src = P.tex2;
        }
        g.BindFramebuffer(GL_FRAMEBUFFER_, 0); g.Viewport(0, 0, ww, wh);
        float ratio = float(w) / float(ww) > float(h) / float(wh) ? float(w) / float(ww) : float(h) / float(wh); int n = int(ratio + 0.999f); if (n < 1) n = 1; if (n > 4) n = 4;
        g.UseProgram(P.box); g.BindTexture(GL_TEXTURE_2D_, src); g.Uniform1i(P.bx_tex, 0); g.Uniform2f(P.bx_out, float(ww), float(wh)); g.Uniform1i(P.bx_n, n); g.DrawArrays(GL_TRIANGLES_, 0, 3);
        if (int b[4], t = 0; outline_box(ww, wh, b, t)) {   // around what has the focus: four filled strips, counted from the bottom here
            g.Enable(GL_SCISSOR_TEST_); g.ClearColor(1.0f, 215 / 255.0f, 40 / 255.0f, 1.0f); auto strip = [&](int x0, int y0, int x1, int y1) { g.Scissor(x0, wh - y1, x1 - x0, y1 - y0); g.Clear(0x4000); };
            strip(b[0], b[1], b[2], b[1] + t); strip(b[0], b[3] - t, b[2], b[3]); strip(b[0], b[1], b[0] + t, b[3]); strip(b[2] - t, b[1], b[2], b[3]); g.Disable(GL_SCISSOR_TEST_); }
        P.count++;
        if (const char* dump = std::getenv("GRU_PRESENT_DUMP")) if (P.count == (std::getenv("GRU_PRESENT_DUMP_AT") ? std::atol(std::getenv("GRU_PRESENT_DUMP_AT")) : 20) && P.ReadPixels) {
            std::vector<unsigned char> px(size_t(ww) * wh * 4); P.ReadPixels(0, 0, ww, wh, GL_RGBA_, GL_UNSIGNED_BYTE_, px.data());
            if (FILE* f = std::fopen(dump, "wb")) { std::fprintf(f, "P6\n%d %d\n255\n", ww, wh); for (int y = wh - 1; y >= 0; y--) for (int x = 0; x < ww; x++) std::fwrite(&px[(size_t(y) * ww + x) * 4], 1, 3, f); std::fclose(f); }
        }
        sb(dpy, P.win); shown = true;
    }
    mc(dpy, dr, rd, uctx);
    return shown;
}

// ---- debug messages from the host's GL driver
namespace {
#ifdef _WIN32
#define GRU_GLAPI __stdcall
#else
#define GRU_GLAPI
#endif
void GRU_GLAPI on_gl_message(unsigned source, unsigned type, unsigned id, unsigned severity, int length, const char* msg, const void*) {
    static std::set<std::string> seen; static int total = 0; if (!seen.insert(std::to_string(id) + std::string(msg, length > 0 ? size_t(length) : std::strlen(msg))).second || ++total > 400) return;
    std::fprintf(stderr, "[gl] %s (type 0x%x, id %u): %.*s\n", severity == 0x9146 ? "error" : severity == 0x9147 ? "warning" : "note", type, id, length > 0 ? length : int(std::strlen(msg)), msg); (void)source;
}
}  // namespace


// Describes a program's uniform blocks, samplers and vertex inputs next to what is actually bound, to show why a driver refused a draw.
static void dump_draw_state(GlHost& host, int prog, uint64_t count, uint64_t type, uint64_t offset, bool indexed) {
    using Pi = void (*)(unsigned, unsigned, int*); using Gi = void (*)(unsigned, int*); using Ii = void (*)(unsigned, unsigned, int*);
    using Ab = void (*)(unsigned, unsigned, unsigned, unsigned, int*, unsigned*, char*); using Ul = int (*)(unsigned, const char*); using Uv = void (*)(unsigned, int, int*);
    using At = void (*)(unsigned); using Va = void (*)(unsigned, unsigned, int*); using Bi = void (*)(unsigned, unsigned, unsigned, int*);
    using Gl = int (*)(unsigned, const char*);
    auto gp = reinterpret_cast<Pi>(host.proc("glGetProgramiv")); auto gi = reinterpret_cast<Gi>(host.proc("glGetIntegerv")); auto gib = reinterpret_cast<Ii>(host.proc("glGetIntegeri_v"));
    auto gau = reinterpret_cast<Ab>(host.proc("glGetActiveUniform")); auto gaa = reinterpret_cast<Ab>(host.proc("glGetActiveAttrib")); auto gul = reinterpret_cast<Ul>(host.proc("glGetUniformLocation"));
    auto guv = reinterpret_cast<Uv>(host.proc("glGetUniformiv")); auto at = reinterpret_cast<At>(host.proc("glActiveTexture")); auto gva = reinterpret_cast<Va>(host.proc("glGetVertexAttribiv"));
    auto gubi = reinterpret_cast<Bi>(host.proc("glGetActiveUniformBlockiv")); auto gal = reinterpret_cast<Gl>(host.proc("glGetAttribLocation"));
    if (!gp || !gi || !gib || !gau || !gaa || !gul || !guv || !at || !gva || !gubi || !gal) return;
    unsigned P = unsigned(prog); int n = 0;
    gp(P, 0x8A36, &n);
    for (int i = 0; i < n; i++) { int sz = 0, bind = 0, bsz = -1, buf = 0; gubi(P, unsigned(i), 0x8A40, &sz); gubi(P, unsigned(i), 0x8A3F, &bind); gib(0x8A2A, unsigned(bind), &bsz); gib(0x8A28, unsigned(bind), &buf);
        std::fprintf(stderr, "[gl]   prog %d block %d needs %d bytes, binding %d has buffer %d of %d bytes%s\n", prog, i, sz, bind, buf, bsz, (buf == 0 || (bsz > 0 && bsz < sz)) ? "  <-- too small" : ""); }
    int dfb = 0, tfa = 0, fbs = 0, catt = 0, cty = 0; gi(0x8CA6, &dfb); gi(0x8E24, &tfa);
    { using Cs = unsigned (*)(unsigned); using Fa = void (*)(unsigned, unsigned, unsigned, int*); auto cs = reinterpret_cast<Cs>(host.proc("glCheckFramebufferStatus")); auto fa = reinterpret_cast<Fa>(host.proc("glGetFramebufferAttachmentParameteriv"));
      if (cs) fbs = int(cs(0x8D40)); if (dfb && fa) { fa(0x8D40, 0x8CE0, 0x8CD1, &catt); fa(0x8D40, 0x8CE0, 0x8CD0, &cty); }
      std::fprintf(stderr, "[gl]   prog %d draw framebuffer %d status 0x%x, colour attachment %s %d, transform feedback active %d\n", prog, dfb, fbs, cty == 0x1702 ? "texture" : "other", catt, tfa); }
    int act = 0, nu = 0; gi(0x84E0, &act); gp(P, 0x8B86, &nu);
    for (int i = 0; i < nu; i++) { char nm[96] = {}; int len = 0, sz = 0; unsigned ty = 0; gau(P, unsigned(i), 96, 0, &sz, &ty, nm); (void)len;
        bool smp = ty == 0x8B5E || ty == 0x8B5F || ty == 0x8B60 || ty == 0x8B62 || ty == 0x8DC1 || ty == 0x8DC4 || ty == 0x8DC5 || ty == 0x8DCA || ty == 0x8DCB || ty == 0x8DD2 || ty == 0x8DD3 || ty == 0x8DD7 || ty == 0x8DD0; if (!smp) continue;
        int unit = -1, b2 = 0, bc = 0, ba = 0, b3 = 0; int loc = gul(P, nm); if (loc >= 0) guv(P, loc, &unit); if (unit < 0) continue;
        at(0x84C0u + unsigned(unit)); gi(0x8069, &b2); gi(0x8514, &bc); gi(0x8C1D, &ba); gi(0x806A, &b3);
        std::fprintf(stderr, "[gl]   prog %d sampler %s type 0x%x unit %d: tex2D %d cube %d 2Darray %d 3D %d%s%s\n", prog, nm, ty, unit, b2, bc, ba, b3,
            (ty == 0x8B5E && !b2) || (ty == 0x8B60 && !bc) ? "  <-- nothing bound of this kind" : "", (dfb && b2 && b2 == catt && cty == 0x1702) ? "  <-- FEEDBACK LOOP: this texture is also the render target" : "");
        if (b2) { using Tp = void (*)(unsigned, unsigned, int*); using Tl = void (*)(unsigned, int, unsigned, int*); auto tp = reinterpret_cast<Tp>(host.proc("glGetTexParameteriv")); auto tl = reinterpret_cast<Tl>(host.proc("glGetTexLevelParameteriv"));
            int imm = -1, minf = 0, magf = 0, bl = 0, ml = 0, w0 = 0, ifmt = 0, ws = 0; if (tp) { tp(0xDE1, 0x912F, &imm); tp(0xDE1, 0x2801, &minf); tp(0xDE1, 0x2800, &magf); tp(0xDE1, 0x813C, &bl); tp(0xDE1, 0x813D, &ml); } if (tl) { tl(0xDE1, 0, 0x1000, &w0); tl(0xDE1, 0, 0x1003, &ifmt); }
            (void)ws; std::fprintf(stderr, "[gl]     texture %d: immutable %d, min filter 0x%x, mag 0x%x, base level %d, max level %d, level0 width %d, internal format 0x%x%s\n", b2, imm, minf, magf, bl, ml, w0, ifmt, w0 == 0 ? "  <-- level 0 has no storage (incomplete)" : ""); } }
    at(unsigned(act));
    int na = 0; gp(P, 0x8B89, &na);
    for (int i = 0; i < na; i++) { char nm[96] = {}; int sz = 0; unsigned ty = 0; gaa(P, unsigned(i), 96, 0, &sz, &ty, nm); int loc = gal(P, nm); if (loc < 0) continue;
        int en = 0, st = 0, tp = 0, bf = 0, ig = 0; gva(unsigned(loc), 0x8622, &en); gva(unsigned(loc), 0x8624, &st); gva(unsigned(loc), 0x8625, &tp); gva(unsigned(loc), 0x889F, &bf); gva(unsigned(loc), 0x88FD, &ig);
        bool shader_int = ty == 0x1404 || ty == 0x1405 || (ty >= 0x8B53 && ty <= 0x8B55) || ty == 0x8DC6 || ty == 0x8DC7 || ty == 0x8DC8;
        std::fprintf(stderr, "[gl]   prog %d attrib %s loc %d shader type 0x%x enabled %d buffer %d stride %d attrib type 0x%x integer %d%s\n", prog, nm, loc, ty, en, bf, st, tp, ig,
            (en && shader_int != (ig != 0)) ? "  <-- integer/float mismatch" : (en && !bf ? "  <-- client memory" : "")); }
    {   // does the draw reach past the end of any buffer it reads from?
        using Bp = void (*)(unsigned, unsigned, int*); using Bb = void (*)(unsigned, unsigned); using Pv = void (*)(unsigned, unsigned, void**);
        using Mp = void* (*)(unsigned, long, long, unsigned); using Um = unsigned char (*)(unsigned);
        auto gbp = reinterpret_cast<Bp>(host.proc("glGetBufferParameteriv")); auto bb = reinterpret_cast<Bb>(host.proc("glBindBuffer")); auto gvp = reinterpret_cast<Pv>(host.proc("glGetVertexAttribPointerv"));
        auto mp = reinterpret_cast<Mp>(host.proc("glMapBufferRange")); auto um = reinterpret_cast<Um>(host.proc("glUnmapBuffer"));
        if (gbp && bb && gvp) {
            long max_index = -1; int isz = 0, ibuf = 0; gi(0x8895, &ibuf);
            if (indexed) { gbp(0x8893, 0x8764, &isz); unsigned long esz = type == 0x1401 ? 1 : type == 0x1403 ? 2 : 4; long off = long(offset); long need = off + long(count * esz);
                std::fprintf(stderr, "[gl]   prog %d index buffer %d: %d bytes, draw reads %ld..%ld (type 0x%llx)%s\n", prog, ibuf, isz, off, need, (unsigned long long)type, need > isz ? "  <-- reads past the end" : "");
                if (mp && um && ibuf && need <= isz) { auto* ip = static_cast<unsigned char*>(mp(0x8893, off, long(count * esz), 1)); if (ip) { for (unsigned long i = 0; i < count; i++) { long v = esz == 1 ? ip[i] : esz == 2 ? long(reinterpret_cast<unsigned short*>(ip)[i]) : long(reinterpret_cast<unsigned*>(ip)[i]); if (v > max_index) max_index = v; } um(0x8893); } } }
            int oldb = 0; gi(0x8894, &oldb);
            if (indexed && ibuf) { int mapped = 0; gbp(0x8893, 0x88BC, &mapped); if (mapped) std::fprintf(stderr, "[gl]   prog %d   index buffer %d is still MAPPED  <-- invalid to draw\n", prog, ibuf); }
            for (int i = 0; i < na; i++) { char nm[96] = {}; int sz = 0; unsigned ty = 0; gaa(P, unsigned(i), 96, 0, &sz, &ty, nm); int loc = gal(P, nm); if (loc < 0) continue;
                int en = 0, bf = 0, st = 0, comps = 0, tp = 0; gva(unsigned(loc), 0x8622, &en); if (!en) continue; gva(unsigned(loc), 0x889F, &bf); gva(unsigned(loc), 0x8624, &st); gva(unsigned(loc), 0x8623, &comps); gva(unsigned(loc), 0x8625, &tp);
                void* po = nullptr; gvp(unsigned(loc), 0x8645, &po); int bs = 0, mapped = 0; bb(0x8892, unsigned(bf)); gbp(0x8892, 0x8764, &bs); gbp(0x8892, 0x88BC, &mapped); if (mapped) std::fprintf(stderr, "[gl]   prog %d   buffer %d is still MAPPED  <-- invalid to draw\n", prog, bf);
                long esz2 = tp == 0x1406 ? 4 : (tp == 0x1403 || tp == 0x1402 || tp == 0x140B) ? 2 : 1; long last = long(reinterpret_cast<intptr_t>(po)) + (max_index >= 0 ? max_index : 0) * (st ? st : comps * esz2) + comps * esz2;
                std::fprintf(stderr, "[gl]   prog %d   %s: buffer %d is %d bytes, offset %lld, stride %d, max index %ld -> needs %ld%s\n", prog, nm, bf, bs, (long long)reinterpret_cast<intptr_t>(po), st, max_index, last, last > bs ? "  <-- reads past the end" : ""); }
            bb(0x8892, unsigned(oldb)); } }

}

void gl_debug_attach(GlHost& host) {
    if (!g_debug) return; static EGLContext done = nullptr; using CU = EGLContext (*)(); auto cur = reinterpret_cast<CU>(host.proc("eglGetCurrentContext")); EGLContext c = cur ? cur() : nullptr; if (!c || c == done) return; done = c;
    using En = void (*)(unsigned); using Cb = void (*)(void (GRU_GLAPI*)(unsigned, unsigned, unsigned, unsigned, int, const char*, const void*), const void*);
    auto en = reinterpret_cast<En>(host.proc("glEnable")); auto cb = reinterpret_cast<Cb>(host.proc("glDebugMessageCallback")); if (!cb) cb = reinterpret_cast<Cb>(host.proc("glDebugMessageCallbackKHR"));
    if (!en || !cb) { std::fprintf(stderr, "[gl] the graphics driver has no debug output\n"); return; }
    { using Ge = unsigned (*)(); auto ge = reinterpret_cast<Ge>(host.proc("glGetError")); if (ge) ge();
        en(GL_DEBUG_OUTPUT_); if (unsigned e = ge ? ge() : 0) std::fprintf(stderr, "[gl] glEnable(DEBUG_OUTPUT) failed: 0x%x (the context is probably not a debug context)\n", e);
        en(GL_DEBUG_OUTPUT_SYNCHRONOUS_); if (unsigned e = ge ? ge() : 0) std::fprintf(stderr, "[gl] glEnable(DEBUG_OUTPUT_SYNCHRONOUS) failed: 0x%x\n", e);
        cb(on_gl_message, nullptr); if (unsigned e = ge ? ge() : 0) std::fprintf(stderr, "[gl] glDebugMessageCallback failed: 0x%x\n", e); }
    using GS = const unsigned char* (*)(unsigned); if (auto gs = reinterpret_cast<GS>(host.proc("glGetString"))) std::fprintf(stderr, "[gl] %s | %s | %s\n", gs(0x1F00), gs(0x1F01), gs(0x1F02));
    using GI = const unsigned char* (*)(unsigned, unsigned); using Iv = void (*)(unsigned, int*); auto gi = reinterpret_cast<GI>(host.proc("glGetStringi")); auto iv = reinterpret_cast<Iv>(host.proc("glGetIntegerv"));
    if (gi && iv) { int n = 0; iv(0x821D, &n); std::string all; for (int i = 0; i < n; i++) { if (auto e = gi(0x1F03, unsigned(i))) { all += reinterpret_cast<const char*>(e); all += ' '; } } std::fprintf(stderr, "[gl] extensions: %s\n", all.c_str()); }
}

// ---- shader and texture diagnostics: failed shader builds are always logged so a missing piece of the picture can be traced;
// GRU_GLLOG=1 also lists texture formats as the engine creates them.
void install_gl_diagnostics(Machine& M, GlHost& host) {
    static int failures = 0, tex_lines = 0; static bool trace_tex = std::getenv("GRU_GLLOG") != nullptr;
    auto wrap_build = [&M, &host](const char* name, const char* what, const char* status_fn, const char* log_fn, unsigned status_enum) {
        Machine::Shim inner = M.shim(name); if (!inner) return;
        M.add_shim(name, [inner, &host, what, status_fn, log_fn, status_enum, name](Machine& m, const uint64_t* a) -> uint64_t {
            uint64_t r = inner(m, a);
            using Iv = void (*)(unsigned, unsigned, int*); using Lg = void (*)(unsigned, int, int*, char*);
            auto iv = reinterpret_cast<Iv>(host.proc(status_fn)); auto lg = reinterpret_cast<Lg>(host.proc(log_fn));
            if (iv && lg && failures < 40) { int ok = 1; iv(unsigned(a[0]), status_enum, &ok);
                if (!ok) { char log[1024] = ""; lg(unsigned(a[0]), 1023, nullptr, log); failures++; std::fprintf(stderr, "[gl] %s failed (%s id %u): %s\n", what, name, unsigned(a[0]), log); } }
            return r; }); };
    wrap_build("glCompileShader", "shader compile", "glGetShaderiv", "glGetShaderInfoLog", 0x8B81);
    wrap_build("glLinkProgram", "program link", "glGetProgramiv", "glGetProgramInfoLog", 0x8B82);
    if (std::getenv("GRU_NOSWIZZLE")) if (Machine::Shim par = M.shim("glTexParameteri")) M.add_shim("glTexParameteri", [par](Machine& m, const uint64_t* a) -> uint64_t { if (a[1] >= 0x8E42 && a[1] <= 0x8E46) return 0; return par(m, a); });
    {   // ANGLE skips a draw it considers invalid and sets an error; the same call can be silently accepted by other drivers.
        static int draw_errors = 0;
        for (const char* name : {"glDrawElements", "glDrawArrays", "glDrawElementsInstanced", "glDrawArraysInstanced", "glDrawRangeElements"}) {
            Machine::Shim inner = M.shim(name); if (!inner) continue;
            M.add_shim(name, [inner, name, &host](Machine& m, const uint64_t* a) -> uint64_t {
                uint64_t r = inner(m, a);
                if (trace_tex) { using Ge = unsigned (*)(); using Iv = void (*)(unsigned, int*); static auto ge = reinterpret_cast<Ge>(host.proc("glGetError")); static auto iv = reinterpret_cast<Iv>(host.proc("glGetIntegerv"));
                    if (ge) { unsigned e = ge(); if (e) { int prog = 0; if (iv) iv(0x8B8D, &prog); if (draw_errors++ < 60) std::fprintf(stderr, "[gl] %s raised error 0x%x (program %d, mode 0x%llx, count %lld)\n", name, e, prog, (unsigned long long)a[0], (long long)int(a[1])); static std::set<int> shown; if (draw_errors <= 60 && shown.size() < 14 && shown.insert(prog).second) dump_draw_state(host, prog, uint64_t(uint32_t(a[1])), strcmp(name, "glDrawElements") == 0 ? a[2] : 0, strcmp(name, "glDrawElements") == 0 ? a[3] : 0, strcmp(name, "glDrawElements") == 0); } } }
                return r; });
        }
    }
    if (trace_tex) {   // check for an error after every other GL call as well, so an error is pinned on the call that raised it
        static const char* const names[] = {
#include "gl_names.inc"
            nullptr };
        static int call_errors = 0;
        for (const char* const* np = names; *np; np++) {
            const char* name = *np; Machine::Shim inner = M.shim(name); if (!inner) continue;
            M.add_shim(name, [inner, name, &host](Machine& m, const uint64_t* a) -> uint64_t {
                uint64_t r = inner(m, a);
                { using Ge = unsigned (*)(); static auto ge = reinterpret_cast<Ge>(host.proc("glGetError"));
                    if (ge) { unsigned e = ge(); if (e && call_errors++ < 120) { std::fprintf(stderr, "[gl] %s raised error 0x%x (args 0x%llx 0x%llx 0x%llx 0x%llx)\n", name, e, (unsigned long long)a[0], (unsigned long long)a[1], (unsigned long long)a[2], (unsigned long long)a[3]);
                        static int probes = 0;
                        if (std::strcmp(name, "glBindTexture") == 0 && probes < 4) { probes++;   // find out which kind of texture this name really is
                            using Bt = void (*)(unsigned, unsigned); using Gi = void (*)(unsigned, int*); using It = unsigned char (*)(unsigned);
                            auto bt = reinterpret_cast<Bt>(host.proc("glBindTexture")); auto gi = reinterpret_cast<Gi>(host.proc("glGetIntegerv")); auto it = reinterpret_cast<It>(host.proc("glIsTexture"));
                            unsigned tex = unsigned(a[1]); std::fprintf(stderr, "[gl]   texture %u: glIsTexture=%d\n", tex, it ? int(it(tex)) : -1);
                            const unsigned targets[] = {0xDE1, 0x8513, 0x8C1A, 0x806F, 0x9009 /*cube array*/, 0x8D65, 0x9100};
                            const unsigned bindings[] = {0x8069, 0x8514, 0x8C1D, 0x806A, 0x900A, 0x8D67, 0x9104};
                            if (bt && gi) for (int i = 0; i < 7; i++) { int old = 0; gi(bindings[i], &old); ge(); bt(targets[i], tex); unsigned er = ge();
                                if (!er) std::fprintf(stderr, "[gl]   texture %u can be bound as target 0x%x\n", tex, targets[i]); bt(targets[i], unsigned(old)); ge(); } }
                    } } }
                return r; });
        }
    }
    if (!trace_tex) return;
    static int sub_lines = 0, copy_lines = 0;
    if (Machine::Shim sub = M.shim("glTexSubImage2D")) M.add_shim("glTexSubImage2D", [sub](Machine& m, const uint64_t* a) -> uint64_t { if (a[6] == 0x1903 && sub_lines++ < 60) std::fprintf(stderr, "[gltex] glTexSubImage2D R8 level=%llu at %llu,%llu size %llux%llu type=0x%llx\n", (unsigned long long)a[1], (unsigned long long)a[2], (unsigned long long)a[3], (unsigned long long)a[4], (unsigned long long)a[5], (unsigned long long)a[7]); return sub(m, a); });
    for (const char* name : {"glCopyImageSubData", "glCopyImageSubDataEXT", "glCopyImageSubDataOES", "glCopyTexSubImage2D", "glBlitFramebuffer", "glGenerateMipmap"}) {
        Machine::Shim inner = M.shim(name); if (!inner) continue;
        M.add_shim(name, [inner, name](Machine& m, const uint64_t* a) -> uint64_t { if (copy_lines++ < 80) std::fprintf(stderr, "[gltex] %s\n", name); return inner(m, a); });
    }
    for (const char* name : {"glTexStorage2D", "glTexImage2D", "glCompressedTexImage2D"}) {
        Machine::Shim inner = M.shim(name); if (!inner) continue;
        M.add_shim(name, [inner, name](Machine& m, const uint64_t* a) -> uint64_t { if (tex_lines++ < 600) std::fprintf(stderr, "[gltex] %s target=0x%llx a1=0x%llx format=0x%llx a3=%llu a4=%llu\n", name, (unsigned long long)a[0], (unsigned long long)a[1], (unsigned long long)a[2], (unsigned long long)a[3], (unsigned long long)a[4]); return inner(m, a); });
    }
    if (Machine::Shim par = M.shim("glTexParameteri")) M.add_shim("glTexParameteri", [par](Machine& m, const uint64_t* a) -> uint64_t { if (a[1] >= 0x8E42 && a[1] <= 0x8E46 && tex_lines++ < 600) std::fprintf(stderr, "[gltex] swizzle 0x%llx = 0x%llx\n", (unsigned long long)a[1], (unsigned long long)a[2]); return par(m, a); });
}
}  // namespace gru
