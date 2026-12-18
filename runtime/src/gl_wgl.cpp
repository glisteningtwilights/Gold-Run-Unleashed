// Native OpenGL on Windows: a small EGL look-alike on top of WGL, so the engine's EGL calls (and the player's window code) run unchanged on the desktop driver.
// Only used with --backend native-opengl. One pixel format and one hidden helper window serve every context; off-screen surfaces ("pbuffers") are
// emulated with a renderbuffer-backed framebuffer that stands in for framebuffer 0 (see gl_desktop.cpp).
#ifdef _WIN32
#include "gru/gles.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include <EGL/egl.h>

namespace gru {
namespace {

struct Ctx { HGLRC rc = nullptr; bool draw_def = false, read_def = false; };   // draw_def/read_def: this context's framebuffer binding is the emulated "framebuffer 0"
struct Surf { bool dead = false, window = false; HWND hwnd = nullptr; HDC hdc = nullptr; int w = 0, h = 0; unsigned color = 0, depth = 0; std::unordered_map<const Ctx*, unsigned> fbos; };

std::mutex g_mu;
HMODULE g_gl = nullptr; HWND g_dummy = nullptr; HDC g_dummy_dc = nullptr; HGLRC g_boot = nullptr; int g_format = 0; bool g_init_tried = false, g_init_ok = false;
int g_err = EGL_SUCCESS;
thread_local Ctx* t_ctx = nullptr; thread_local Surf* t_draw = nullptr; thread_local Surf* t_read = nullptr;
std::map<std::string, void*> g_procs;
std::vector<struct Surf*> g_dead;   // off-screen surfaces the engine destroyed; their GPU memory is released once nothing here still draws to them

using PFN_create = HGLRC (WINAPI*)(HDC); using PFN_delete = BOOL (WINAPI*)(HGLRC); using PFN_make = BOOL (WINAPI*)(HDC, HGLRC); using PFN_get = PROC (WINAPI*)(LPCSTR);
using PFN_current = HGLRC (WINAPI*)(); using PFN_attribs = HGLRC (WINAPI*)(HDC, HGLRC, const int*); using PFN_interval = BOOL (WINAPI*)(int);
PFN_create w_create; PFN_make w_make; PFN_get w_get; PFN_current w_current; PFN_attribs w_attribs; PFN_interval w_interval;

bool init() {   // the helper window, the pixel format and the context-creation entry point; done once
    if (g_init_tried) return g_init_ok; g_init_tried = true;
    g_gl = LoadLibraryA("opengl32.dll"); if (!g_gl) return false;
    w_create = reinterpret_cast<PFN_create>(GetProcAddress(g_gl, "wglCreateContext")); w_make = reinterpret_cast<PFN_make>(GetProcAddress(g_gl, "wglMakeCurrent"));
    w_get = reinterpret_cast<PFN_get>(GetProcAddress(g_gl, "wglGetProcAddress")); w_current = reinterpret_cast<PFN_current>(GetProcAddress(g_gl, "wglGetCurrentContext"));
    if (!w_create || !w_make || !w_get || !w_current) return false;
    WNDCLASSA wc{}; wc.lpfnWndProc = DefWindowProcA; wc.hInstance = GetModuleHandleA(nullptr); wc.lpszClassName = "gru_gl_helper"; wc.style = CS_OWNDC; RegisterClassA(&wc);
    g_dummy = CreateWindowExA(0, wc.lpszClassName, "", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, wc.hInstance, nullptr); if (!g_dummy) return false;
    g_dummy_dc = GetDC(g_dummy);
    PIXELFORMATDESCRIPTOR pfd{}; pfd.nSize = sizeof pfd; pfd.nVersion = 1; pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER; pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32; pfd.cAlphaBits = 8; pfd.cDepthBits = 24; pfd.cStencilBits = 8; pfd.iLayerType = PFD_MAIN_PLANE;
    g_format = ChoosePixelFormat(g_dummy_dc, &pfd); if (!g_format || !SetPixelFormat(g_dummy_dc, g_format, &pfd)) return false;
    g_boot = w_create(g_dummy_dc); if (!g_boot || !w_make(g_dummy_dc, g_boot)) return false;   // a legacy context, only to reach wglCreateContextAttribsARB
    w_attribs = reinterpret_cast<PFN_attribs>(w_get("wglCreateContextAttribsARB")); w_interval = reinterpret_cast<PFN_interval>(w_get("wglSwapIntervalEXT"));
    w_make(nullptr, nullptr);
    return g_init_ok = w_attribs != nullptr;
}

bool set_format(HDC dc) {   // a window can take a pixel format only once; the same one as the helper's is used everywhere
    if (GetPixelFormat(dc) == g_format) return true; if (GetPixelFormat(dc) != 0) return false;
    PIXELFORMATDESCRIPTOR pfd{}; DescribePixelFormat(dc, g_format, sizeof pfd, &pfd); return SetPixelFormat(dc, g_format, &pfd) != 0;
}

// Host GL entry points needed for the emulated default framebuffer.
void* gl_fn(const char* name) {
    void* p = reinterpret_cast<void*>(w_get(name)); auto v = reinterpret_cast<intptr_t>(p); if (!p || v == 1 || v == 2 || v == 3 || v == -1) p = reinterpret_cast<void*>(GetProcAddress(g_gl, name)); return p;
}

unsigned surface_fbo(Surf* s) {   // the framebuffer that stands in for framebuffer 0 on an off-screen surface, in the current context
    if (!s || s->window || !t_ctx) return 0;
    auto it = s->fbos.find(t_ctx); if (it != s->fbos.end()) return it->second;
    using CR = void (*)(int, unsigned*); using RS = void (*)(unsigned, int, int, int); using CF = void (*)(int, unsigned*); using FR = void (*)(unsigned, unsigned, unsigned, unsigned);
    static auto cr = reinterpret_cast<CR>(gl_fn("glCreateRenderbuffers")); static auto rs = reinterpret_cast<RS>(gl_fn("glNamedRenderbufferStorage"));
    static auto cf = reinterpret_cast<CF>(gl_fn("glCreateFramebuffers")); static auto fr = reinterpret_cast<FR>(gl_fn("glNamedFramebufferRenderbuffer"));
    if (!cr || !rs || !cf || !fr) return 0;
    if (!s->color) { cr(1, &s->color); rs(s->color, 0x8058 /*RGBA8*/, s->w, s->h); cr(1, &s->depth); rs(s->depth, 0x88F0 /*DEPTH24_STENCIL8*/, s->w, s->h); }
    unsigned f = 0; cf(1, &f); fr(f, 0x8CE0, 0x8D41, s->color); fr(f, 0x821A /*DEPTH_STENCIL_ATTACHMENT*/, 0x8D41, s->depth);
    return s->fbos[t_ctx] = f;
}

unsigned surface_fbo(Surf* s);

// glBindFramebuffer as every caller sees it (the engine's calls and the player's own: capture, content check, present): 0 means the surface the thread draws to.
void bind_framebuffer(unsigned target, unsigned id) {
    using F = void (*)(unsigned, unsigned); static F f = reinterpret_cast<F>(gl_fn("glBindFramebuffer")); if (!f) return;
    const bool draw = target == 0x8D40 || target == 0x8CA9, read = target == 0x8D40 || target == 0x8CA8;
    if (!t_ctx) { f(target, id); return; }
    if (id) { if (draw) t_ctx->draw_def = false; if (read) t_ctx->read_def = false; f(target, id); return; }
    const unsigned d = draw ? surface_fbo(t_draw) : 0, r = read ? surface_fbo(t_read) : 0;
    if (draw) t_ctx->draw_def = d != 0; if (read) t_ctx->read_def = r != 0;
    if (target == 0x8D40) { if (d != r) { f(0x8CA9, d); f(0x8CA8, r); } else f(target, d); return; }
    f(target, draw ? d : r);
}

// Frees the GPU memory of destroyed off-screen surfaces (the engine makes a new one every time the window changes size). A framebuffer belongs to the context that made it,
// so each one is deleted from its own context; a surface this thread still draws to waits until it is switched away.
void reap_surfaces() {
    if (!t_ctx) return;
    using DF = void (*)(int, const unsigned*); static auto df = reinterpret_cast<DF>(gl_fn("glDeleteFramebuffers")); static auto dr = reinterpret_cast<DF>(gl_fn("glDeleteRenderbuffers"));
    if (!df || !dr) return;
    std::lock_guard<std::mutex> l(g_mu);
    for (size_t i = 0; i < g_dead.size();) {
        Surf* s = g_dead[i]; if (s == t_draw || s == t_read) { i++; continue; }
        auto it = s->fbos.find(t_ctx); if (it != s->fbos.end()) { df(1, &it->second); s->fbos.erase(it); }
        if (s->color) { dr(1, &s->color); dr(1, &s->depth); s->color = s->depth = 0; }
        if (s->fbos.empty()) { delete s; g_dead.erase(g_dead.begin() + long(i)); } else i++;
    }
}

EGLDisplay v_display = reinterpret_cast<EGLDisplay>(uintptr_t(1)); Ctx* v_ctx_new(HGLRC rc) { auto* c = new Ctx; c->rc = rc; return c; }

EGLBoolean ok_() { return EGL_TRUE; }
EGLDisplay egl_get_display(...) { return v_display; }
EGLBoolean egl_initialize(EGLDisplay, EGLint* major, EGLint* minor) { std::lock_guard<std::mutex> l(g_mu); if (!init()) { g_err = EGL_NOT_INITIALIZED; return EGL_FALSE; } if (major) *major = 1; if (minor) *minor = 4; return EGL_TRUE; }
EGLBoolean egl_bind_api(EGLenum) { return EGL_TRUE; }
EGLint egl_get_error() { int e = g_err; g_err = EGL_SUCCESS; return e; }
EGLBoolean egl_choose_config(EGLDisplay, const EGLint*, EGLConfig* configs, EGLint size, EGLint* num) { if (configs && size > 0) configs[0] = reinterpret_cast<EGLConfig>(uintptr_t(1)); if (num) *num = 1; return EGL_TRUE; }
EGLBoolean egl_get_configs(EGLDisplay d, EGLConfig* configs, EGLint size, EGLint* num) { return egl_choose_config(d, nullptr, configs, size, num); }
EGLBoolean egl_config_attrib(EGLDisplay, EGLConfig, EGLint attr, EGLint* value) {
    int v = 0; switch (attr) {
        case EGL_RED_SIZE: case EGL_GREEN_SIZE: case EGL_BLUE_SIZE: case EGL_ALPHA_SIZE: v = 8; break; case EGL_BUFFER_SIZE: v = 32; break; case EGL_DEPTH_SIZE: v = 24; break; case EGL_STENCIL_SIZE: v = 8; break;
        case EGL_SURFACE_TYPE: v = EGL_WINDOW_BIT | EGL_PBUFFER_BIT; break; case EGL_RENDERABLE_TYPE: v = EGL_OPENGL_ES3_BIT | EGL_OPENGL_BIT; break; case EGL_CONFIG_ID: v = 1; break;
        case EGL_MAX_PBUFFER_WIDTH: case EGL_MAX_PBUFFER_HEIGHT: v = 16384; break; case EGL_CONFORMANT: v = EGL_OPENGL_ES3_BIT; break; default: v = 0; }
    if (value) *value = v; return EGL_TRUE;
}
EGLContext egl_create_context(EGLDisplay, EGLConfig, EGLContext share, const EGLint* attribs) {
    std::lock_guard<std::mutex> l(g_mu); if (!init()) { g_err = EGL_NOT_INITIALIZED; return EGL_NO_CONTEXT; }
    bool debug = false; for (const EGLint* p = attribs; p && *p != EGL_NONE; p += 2) if (p[0] == 0x31B0) debug = p[1] != 0;
    HGLRC shared = share ? reinterpret_cast<Ctx*>(share)->rc : nullptr;
    for (int minor : {5, 3}) {   // the version the engine asked for is an ES one; a desktop core context of 4.3 or newer covers it
        int at[] = {0x2091, 4, 0x2092, minor, 0x9126, 1, 0x2094, debug ? 1 : 0, 0};
        if (HGLRC rc = w_attribs(g_dummy_dc, shared, at)) { std::fprintf(stderr, "[gru] native OpenGL context: 4.%d core (WGL)\n", minor); return reinterpret_cast<EGLContext>(v_ctx_new(rc)); }
    }
    g_err = EGL_BAD_MATCH; return EGL_NO_CONTEXT;
}
EGLSurface egl_create_pbuffer(EGLDisplay, EGLConfig, const EGLint* attribs) {
    auto* s = new Surf; for (const EGLint* p = attribs; p && *p != EGL_NONE; p += 2) { if (p[0] == EGL_WIDTH) s->w = p[1]; if (p[0] == EGL_HEIGHT) s->h = p[1]; }
    if (s->w <= 0) s->w = 1; if (s->h <= 0) s->h = 1; return reinterpret_cast<EGLSurface>(s);
}
EGLSurface egl_create_window(EGLDisplay, EGLConfig, EGLNativeWindowType win, const EGLint*) {
    std::lock_guard<std::mutex> l(g_mu); if (!init()) return EGL_NO_SURFACE;
    auto* s = new Surf; s->window = true; s->hwnd = reinterpret_cast<HWND>(win); s->hdc = GetDC(s->hwnd);
    if (!s->hdc || !set_format(s->hdc)) { std::fprintf(stderr, "[gru] native OpenGL: the window cannot take the pixel format\n"); g_err = EGL_BAD_NATIVE_WINDOW; delete s; return EGL_NO_SURFACE; }
    RECT r; GetClientRect(s->hwnd, &r); s->w = r.right - r.left; s->h = r.bottom - r.top; return reinterpret_cast<EGLSurface>(s);
}
EGLBoolean egl_make_current(EGLDisplay, EGLSurface draw, EGLSurface read, EGLContext ctx) {
    auto* c = reinterpret_cast<Ctx*>(ctx); auto* d = reinterpret_cast<Surf*>(draw);
    if (!c) { w_make(nullptr, nullptr); t_ctx = nullptr; t_draw = t_read = nullptr; return EGL_TRUE; }
    HDC dc = d && d->window ? d->hdc : g_dummy_dc;
    if (!w_make(dc, c->rc)) { g_err = EGL_BAD_MATCH; return EGL_FALSE; }
    t_ctx = c; t_draw = d; t_read = reinterpret_cast<Surf*>(read);
    if (c->draw_def) bind_framebuffer(0x8CA9, 0);   // the surface may be a different one now: framebuffer 0 has to stand in for the new one
    if (c->read_def) bind_framebuffer(0x8CA8, 0);
    reap_surfaces(); return EGL_TRUE;
}
EGLBoolean egl_swap(EGLDisplay, EGLSurface surf) { auto* s = reinterpret_cast<Surf*>(surf); if (s && s->window) return SwapBuffers(s->hdc) ? EGL_TRUE : EGL_FALSE; return EGL_TRUE; }
EGLBoolean egl_swap_interval(EGLDisplay, EGLint n) { if (w_interval) w_interval(n); return EGL_TRUE; }
EGLBoolean egl_query_surface(EGLDisplay, EGLSurface surf, EGLint attr, EGLint* value) {
    auto* s = reinterpret_cast<Surf*>(surf); if (!s || !value) return EGL_FALSE;
    if (s->window) { RECT r; GetClientRect(s->hwnd, &r); s->w = r.right - r.left; s->h = r.bottom - r.top; }
    *value = attr == EGL_WIDTH ? s->w : attr == EGL_HEIGHT ? s->h : 0; return EGL_TRUE;
}
const char* egl_query_string(EGLDisplay, EGLint name) { return name == EGL_VENDOR ? "gru" : name == EGL_VERSION ? "1.4 gru-wgl" : name == EGL_EXTENSIONS ? "" : "OpenGL OpenGL_ES"; }
EGLContext egl_cur_context() { return reinterpret_cast<EGLContext>(t_ctx); }
EGLDisplay egl_cur_display() { return t_ctx ? v_display : EGL_NO_DISPLAY; }
EGLSurface egl_cur_surface(EGLint which) { return reinterpret_cast<EGLSurface>(which == EGL_READ ? t_read : t_draw); }
EGLBoolean egl_destroy_surface(EGLDisplay, EGLSurface surf) {
    auto* s = reinterpret_cast<Surf*>(surf); if (!s || s->window || s->dead) return EGL_TRUE;   // (the window surface lives as long as the window)
    s->dead = true; { std::lock_guard<std::mutex> l(g_mu); g_dead.push_back(s); } reap_surfaces(); return EGL_TRUE;
}
EGLBoolean egl_destroy_context(EGLDisplay, EGLContext) { return EGL_TRUE; }
}  // namespace

// The emulated framebuffer 0 of the surface this thread draws to (0: use the real default framebuffer).
bool gl_draw_is_default() { return t_ctx && t_ctx->draw_def; }
bool gl_read_is_default() { return t_ctx && t_ctx->read_def; }

bool native_gl_probe(std::string& info) {
    std::lock_guard<std::mutex> l(g_mu);
    if (!init()) { info = "the OpenGL driver could not be set up (opengl32.dll, the helper window or wglCreateContextAttribsARB is missing)"; return false; }
    using Del = BOOL (WINAPI*)(HGLRC); using Gs = const unsigned char* (WINAPI*)(unsigned); auto del = reinterpret_cast<Del>(GetProcAddress(g_gl, "wglDeleteContext")); auto gs = reinterpret_cast<Gs>(GetProcAddress(g_gl, "glGetString"));
    for (int minor : {5, 3}) {
        int at[] = {0x2091, 4, 0x2092, minor, 0x9126, 1, 0x2094, 0, 0};
        HGLRC rc = w_attribs(g_dummy_dc, nullptr, at); if (!rc) continue;
        if (w_make(g_dummy_dc, rc)) { const char* r = gs ? reinterpret_cast<const char*>(gs(0x1F01)) : nullptr; const char* v = gs ? reinterpret_cast<const char*>(gs(0x1F02)) : nullptr;
            info = std::string(r ? r : "?") + ", OpenGL " + (v ? v : "?"); w_make(nullptr, nullptr); if (del) del(rc); return true; }
        if (del) del(rc);
    }
    HGLRC legacy = w_create(g_dummy_dc); std::string name = "no usable driver";   // what the PC does offer, to put in the log
    if (legacy && w_make(g_dummy_dc, legacy)) { const char* r = gs ? reinterpret_cast<const char*>(gs(0x1F01)) : nullptr; const char* v = gs ? reinterpret_cast<const char*>(gs(0x1F02)) : nullptr; name = std::string(r ? r : "?") + ", OpenGL " + (v ? v : "?"); w_make(nullptr, nullptr); }
    if (legacy && del) del(legacy);
    info = "this PC's OpenGL driver cannot provide an OpenGL 4.3 core context (it reports: " + name + ")"; return false;
}

void* wgl_proc(const char* name) {
    static const std::map<std::string, void*> egl = {
        {"eglGetPlatformDisplayEXT", reinterpret_cast<void*>(egl_get_display)}, {"eglGetDisplay", reinterpret_cast<void*>(egl_get_display)}, {"eglInitialize", reinterpret_cast<void*>(egl_initialize)},
        {"eglBindAPI", reinterpret_cast<void*>(egl_bind_api)}, {"eglGetError", reinterpret_cast<void*>(egl_get_error)}, {"eglChooseConfig", reinterpret_cast<void*>(egl_choose_config)},
        {"eglGetConfigs", reinterpret_cast<void*>(egl_get_configs)}, {"eglGetConfigAttrib", reinterpret_cast<void*>(egl_config_attrib)}, {"eglCreateContext", reinterpret_cast<void*>(egl_create_context)},
        {"eglCreatePbufferSurface", reinterpret_cast<void*>(egl_create_pbuffer)}, {"eglCreateWindowSurface", reinterpret_cast<void*>(egl_create_window)}, {"eglMakeCurrent", reinterpret_cast<void*>(egl_make_current)},
        {"eglSwapBuffers", reinterpret_cast<void*>(egl_swap)}, {"eglSwapInterval", reinterpret_cast<void*>(egl_swap_interval)}, {"eglQuerySurface", reinterpret_cast<void*>(egl_query_surface)},
        {"eglQueryString", reinterpret_cast<void*>(egl_query_string)}, {"eglGetCurrentContext", reinterpret_cast<void*>(egl_cur_context)}, {"eglGetCurrentDisplay", reinterpret_cast<void*>(egl_cur_display)},
        {"eglGetCurrentSurface", reinterpret_cast<void*>(egl_cur_surface)}, {"eglDestroySurface", reinterpret_cast<void*>(egl_destroy_surface)}, {"eglDestroyContext", reinterpret_cast<void*>(egl_destroy_context)}};
    if (name[0] == 'e' && name[1] == 'g' && name[2] == 'l') { auto it = egl.find(name); return it == egl.end() ? nullptr : it->second; }
    if (!std::strcmp(name, "glBindFramebuffer")) return reinterpret_cast<void*>(bind_framebuffer);
    std::lock_guard<std::mutex> l(g_mu); if (!init()) return nullptr;
    auto it = g_procs.find(name); if (it != g_procs.end()) return it->second;
    HGLRC prev = w_current(); if (!prev) w_make(g_dummy_dc, g_boot);   // wglGetProcAddress needs a current context on this thread
    void* p = gl_fn(name); if (!prev) w_make(nullptr, nullptr);
    if (p) g_procs[name] = p; return p;
}

}  // namespace gru
#else
#include <string>
namespace gru { bool native_gl_probe(std::string&) { return true; } bool gl_draw_is_default() { return false; } bool gl_read_is_default() { return false; } void* wgl_proc(const char*) { return nullptr; } }
#endif
