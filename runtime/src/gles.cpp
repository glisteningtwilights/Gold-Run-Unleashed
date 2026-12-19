#include <string>
#include "gru/gles.h"
#include "gru/vk.h"
#include <cstdio>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace gru {

std::function<void(int, int)> g_on_present;
std::atomic<int> g_display_hz{60};
std::atomic<bool> g_content_seen{false};
bool g_fixed_surface = false;
void set_fixed_surface(bool on) { g_fixed_surface = on; }

namespace {
void* open_lib(const char* name) {
#ifdef _WIN32
    return reinterpret_cast<void*>(LoadLibraryA(name));
#else
    return dlopen(name, RTLD_NOW | RTLD_GLOBAL);
#endif
}
void* sym(void* lib, const char* name) {
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(lib), name));
#else
    return dlsym(lib, name);
#endif
}
}  // namespace

GlHost::GlHost() {
#ifdef _WIN32
    desktop_ = graphics_backend() == "native-opengl";   // our own OpenGL path: a small EGL look-alike over WGL (gl_wgl.cpp), the engine's GLES calls go to the desktop driver
    if (desktop_) { egl_ = gles_ = reinterpret_cast<void*>(1); return; }
    egl_ = open_lib("libEGL.dll"); gles_ = open_lib("libGLESv2.dll");
#else
    desktop_ = graphics_backend() == "native-opengl";   // our own OpenGL path: the engine's GLES calls go to the desktop driver (see native-opengl plan)
    egl_ = open_lib("libEGL.so.1"); gles_ = desktop_ ? (open_lib("libGL.so.1") ? open_lib("libGL.so.1") : open_lib("libOpenGL.so.0")) : open_lib("libGLESv2.so.2");
#endif
    if (!ok()) error = "could not load the host's EGL/GLES libraries (ANGLE on Windows)";
}

int context_minor();
static const char* es32_suffix(const std::string& n) {
    static const char* const ext[] = {"glDrawElementsBaseVertex", "glDrawRangeElementsBaseVertex", "glDrawElementsInstancedBaseVertex", "glMultiDrawElementsBaseVertex",
        "glEnablei", "glDisablei", "glIsEnabledi", "glBlendEquationi", "glBlendEquationSeparatei", "glBlendFunci", "glBlendFuncSeparatei", "glColorMaski",
        "glCopyImageSubData", "glTexBuffer", "glTexBufferRange", "glFramebufferTexture", "glPrimitiveBoundingBox", "glPatchParameteri",
        "glTexParameterIiv", "glTexParameterIuiv", "glGetTexParameterIiv", "glGetTexParameterIuiv", "glSamplerParameterIiv", "glSamplerParameterIuiv",
        "glGetSamplerParameterIiv", "glGetSamplerParameterIuiv", "glGetTexLevelParameteriv"};
    static const char* const khr[] = {"glDebugMessageControl", "glDebugMessageInsert", "glDebugMessageCallback", "glGetDebugMessageLog", "glPushDebugGroup",
        "glPopDebugGroup", "glObjectLabel", "glGetObjectLabel", "glObjectPtrLabel", "glGetObjectPtrLabel", "glGetPointerv", "glGetnUniformfv", "glGetnUniformiv", "glGetnUniformuiv", "glReadnPixels"};
    for (const char* e : ext) if (n == e) return "EXT";
    for (const char* e : khr) if (n == e) return "KHR";
    if (n == "glMinSampleShading") return "OES";
    return nullptr;
}

void* wgl_proc(const char* name);
void* GlHost::proc(const char* name) {
    if (!ok()) return nullptr;
#ifdef _WIN32
    if (desktop_) return wgl_proc(name);
#endif
    if (!desktop_ && context_minor() < 2) if (const char* suf = es32_suffix(name)) {
        // The context is OpenGL ES 3.1 (ANGLE on D3D11): the core 3.2 entry points are rejected there, but the extension forms work.
        std::string alt = std::string(name) + suf;
        void* p = sym(gles_, alt.c_str());
        if (!p) { using F = void* (*)(const char*); if (auto g = reinterpret_cast<F>(sym(egl_, "eglGetProcAddress"))) p = g(alt.c_str()); }
        if (p) return p;
    }
    if (desktop_ && name[0] == 'g') {   // with the desktop API bound, the EGL loader returns the desktop entry points (core ones too)
        using F = void* (*)(const char*); if (auto g = reinterpret_cast<F>(sym(egl_, "eglGetProcAddress"))) if (void* q = g(name)) return q;
    }
    void* p = sym(name[0] == 'e' ? egl_ : gles_, name);
    if (!p) { using F = void* (*)(const char*); if (auto g = reinterpret_cast<F>(sym(egl_, "eglGetProcAddress"))) p = g(name); }
    return p;
}

void GlHost::missing(const char* name) { if (missing_.insert(name).second) std::fprintf(stderr, "[gru] host has no %s\n", name); }

void* host_ptr(Machine& m, uint64_t g) {
    if (!g) return nullptr;
    if (void* p = m.mem().ptr(g, 1)) return p;
    return reinterpret_cast<void*>(g);   // buffer offset or opaque host value
}

GlHost& gl_host() { static GlHost h; return h; }

static int w = 540, h = 960;   // the size ANativeWindow_getWidth and _getHeight report
void set_surface_size(int width, int height) { w = width; h = height; }

void install_graphics(Machine& M, int width, int height) {
    w = width; h = height;
    GlHost& host = gl_host();
    if (!host.ok()) std::fprintf(stderr, "[gru] %s\n", host.error.c_str());
    install_gles_generated(M, host);
    install_gles_manual(M, host);
    install_gl_desktop(M, host);
    install_egl_shims(M, host);
    if (vulkan_wanted()) install_vulkan(M);
    install_gl_diagnostics(M, host);
    install_gl_shadow(M, host);
    install_gl_thread_contexts(M, host);
    M.add_shim("ANativeWindow_getWidth", [](Machine&, const uint64_t*) { return uint64_t(w); });
    M.add_shim("ANativeWindow_getHeight", [](Machine&, const uint64_t*) { return uint64_t(h); });
    M.add_shim("ANativeWindow_getFormat", [](Machine&, const uint64_t*) { return uint64_t(1); });   // RGBA_8888
    for (const char* n : {"ANativeWindow_setBuffersGeometry", "ANativeWindow_acquire", "ANativeWindow_release", "ALooper_acquire"})
        M.add_shim(n, [](Machine&, const uint64_t*) { return uint64_t(0); });
}

}  // namespace gru
