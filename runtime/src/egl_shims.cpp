#include <unordered_map>
#include <algorithm>
#include <zlib.h>
#include <thread>
#include <mutex>
#include <deque>
#include <condition_variable>
#include <chrono>
#include <string>
#include <functional>
#include <filesystem>
#include <cstring>
#include <atomic>
#include <cstdlib>
// EGL stand-ins. The engine's EGL calls are forwarded to the host's EGL (ANGLE on Windows). Window surfaces become
// host pbuffers for now; the launcher's window presents the frame from the swap callback.
#include <cstdio>
#include "gru/overlay.h"
#include "gru/android_java.h"
#include "gru/gles.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <map>
#include <vector>

namespace gru {
bool gl_debug();
bool present_offscreen(GlHost& host, EGLDisplay dpy, EGLSurface game, void* cfg, void* window, int test_w, int test_h, int interval);
void aa_note_config(void*); void aa_before_swap(GlHost& host, EGLDisplay dpy, EGLSurface surf); void gl_debug_attach(GlHost& host);
namespace {
std::map<std::string, uint64_t> g_egl_strings;
int g_w = 540, g_h = 960;
void* g_window = nullptr;
bool g_offscreen = false;   // the game draws into an off-screen surface that is shrunk into the window (see present_offscreen)
void* g_game_cfg = nullptr; uint64_t g_game_surface = 0; int g_game_w = 0, g_game_h = 0; int g_interval = 1;
std::string g_backend = "d3d11";
}  // namespace

void set_native_size(int width, int height) { g_w = width; g_h = height; }
void set_native_window(void* handle, int width, int height) { g_window = handle; g_w = width; g_h = height; }
void set_graphics_backend(const std::string& name) { g_backend = name; }
const std::string& graphics_backend() { return g_backend; }
void native_window_info(void*& handle, int& w, int& h) { handle = g_window; w = g_w; h = g_h; }


// Compiled shader programs are kept on disk between runs (ANGLE hands them over through the standard blob-cache hooks), so the pauses the first time a screen
// needs a shader only happen once instead of on every launch.
namespace {
std::string g_blob_dir; std::atomic<int> g_blob_hits{0}, g_blob_stores{0};
std::string blob_path(const void* key, long ksize) {
    uint64_t h = 1469598103934665603ull; for (long i = 0; i < ksize; i++) { h ^= static_cast<const uint8_t*>(key)[i]; h *= 1099511628211ull; }
    char n[40]; std::snprintf(n, sizeof n, "/%016llx.bin", static_cast<unsigned long long>(h)); return g_blob_dir + n;
}
void blob_set(const void* key, long ksize, const void* value, long vsize) {
    FILE* f = std::fopen(blob_path(key, ksize).c_str(), "wb"); if (!f) return;
    std::fwrite(&ksize, sizeof ksize, 1, f); std::fwrite(key, 1, size_t(ksize), f); std::fwrite(value, 1, size_t(vsize), f); std::fclose(f); g_blob_stores++;
}
long blob_get(const void* key, long ksize, void* value, long vsize) {
    FILE* f = std::fopen(blob_path(key, ksize).c_str(), "rb"); if (!f) return 0;
    long ks = 0; std::vector<uint8_t> k; long result = 0;
    if (std::fread(&ks, sizeof ks, 1, f) == 1 && ks == ksize) {
        k.resize(size_t(ks)); if (std::fread(k.data(), 1, size_t(ks), f) == size_t(ks) && std::memcmp(k.data(), key, size_t(ks)) == 0) {
            long pos = std::ftell(f); std::fseek(f, 0, SEEK_END); long total = std::ftell(f) - pos; std::fseek(f, pos, SEEK_SET);
            if (value && vsize >= total) { if (std::fread(value, 1, size_t(total), f) == size_t(total)) { result = total; g_blob_hits++; } } else result = total;
        }
    }
    std::fclose(f); return result;
}
void enable_shader_cache(EGLDisplay d, const std::string& dir, const std::function<void*(const char*)>& fn) {
    using F = void (*)(EGLDisplay, void (*)(const void*, long, const void*, long), long (*)(const void*, long, void*, long));
    auto f = reinterpret_cast<F>(fn("eglSetBlobCacheFuncsANDROID")); if (!f) { std::fprintf(stderr, "[gru] the host has no shader cache hook\n"); return; }
    std::error_code ec; std::filesystem::create_directories(dir, ec); g_blob_dir = dir; f(d, blob_set, blob_get); std::fprintf(stderr, "[gru] shader cache folder ready\n");
}
}  // namespace


// F12 capture: after each swap the finished frame is shrunk on the GPU, read back and written out by a helper thread.
namespace {
std::atomic<int> g_cap_left{0}; std::string g_cap_dir; std::chrono::steady_clock::time_point g_cap_t0; long g_cap_n = 0, g_swaps = 0;
struct CapJob { std::vector<uint8_t> px; int w, h; long n, swap; long ms; };
std::mutex g_cap_mu; std::condition_variable g_cap_cv; std::deque<CapJob> g_cap_q; bool g_cap_thread = false;
void put_be32(std::vector<uint8_t>& v, uint32_t x) { for (int i = 3; i >= 0; i--) v.push_back(uint8_t(x >> (i * 8))); }
void write_png(const std::string& path, const uint8_t* rgba, int w, int h) {
    std::vector<uint8_t> raw; raw.reserve(size_t(h) * (w * 3 + 1)); for (int y = 0; y < h; y++) { raw.push_back(0); for (int x = 0; x < w; x++) { const uint8_t* p = rgba + (size_t(y) * w + x) * 4; raw.push_back(p[0]); raw.push_back(p[1]); raw.push_back(p[2]); } }
    uLongf cl = compressBound(uLong(raw.size())); std::vector<uint8_t> z(cl); if (compress2(z.data(), &cl, raw.data(), uLong(raw.size()), 1) != Z_OK) return; z.resize(cl);
    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    auto chunk = [&](const char* t, const std::vector<uint8_t>& d) { put_be32(out, uint32_t(d.size())); std::vector<uint8_t> td(t, t + 4); td.insert(td.end(), d.begin(), d.end()); out.insert(out.end(), td.begin(), td.end()); put_be32(out, uint32_t(crc32(0, td.data(), uInt(td.size())))); };
    std::vector<uint8_t> ihdr; put_be32(ihdr, uint32_t(w)); put_be32(ihdr, uint32_t(h)); ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0}); chunk("IHDR", ihdr); chunk("IDAT", z); chunk("IEND", {});
    if (FILE* f = std::fopen(path.c_str(), "wb")) { std::fwrite(out.data(), 1, out.size(), f); std::fclose(f); }
}
void cap_writer() {
    for (;;) { CapJob j; { std::unique_lock<std::mutex> l(g_cap_mu); g_cap_cv.wait(l, [] { return !g_cap_q.empty(); }); j = std::move(g_cap_q.front()); g_cap_q.pop_front(); }
        char name[96]; std::snprintf(name, sizeof name, "/cap_%04ld_swap%ld_%ldms.png", j.n, j.swap, j.ms); write_png(g_cap_dir + name, j.px.data(), j.w, j.h); }
}
void capture_after_draw(GlHost& host) {
    if (g_cap_left <= 0 || g_w <= 0) return;
    using I = void (*)(unsigned, int*); using Gen = void (*)(int, unsigned*); using Bind = void (*)(unsigned, unsigned); using Rb = void (*)(unsigned, unsigned, int, int); using Fr = void (*)(unsigned, unsigned, unsigned, unsigned);
    using Blit = void (*)(int, int, int, int, int, int, int, int, unsigned, unsigned); using Rp = void (*)(int, int, int, int, unsigned, unsigned, void*);
    auto gi = reinterpret_cast<I>(host.proc("glGetIntegerv")); auto gf = reinterpret_cast<Gen>(host.proc("glGenFramebuffers")); auto gr = reinterpret_cast<Gen>(host.proc("glGenRenderbuffers"));
    auto bf = reinterpret_cast<Bind>(host.proc("glBindFramebuffer")); auto br = reinterpret_cast<Bind>(host.proc("glBindRenderbuffer")); auto rs = reinterpret_cast<Rb>(host.proc("glRenderbufferStorage"));
    auto fr = reinterpret_cast<Fr>(host.proc("glFramebufferRenderbuffer")); auto bl = reinterpret_cast<Blit>(host.proc("glBlitFramebuffer")); auto rp = reinterpret_cast<Rp>(host.proc("glReadPixels"));
    if (!gi || !gf || !gr || !bf || !br || !rs || !fr || !bl || !rp) { g_cap_left = 0; return; }
    const int cw = 360, ch = 640; static unsigned fbo = 0, rb = 0;
    int oldr = 0, oldd = 0, oldrb = 0; gi(0x8CAA, &oldr); gi(0x8CA6, &oldd); gi(0x8CA7, &oldrb);
    if (!fbo) { gf(1, &fbo); gr(1, &rb); br(0x8D41, rb); rs(0x8D41, 0x8058 /*GL_RGBA8*/, cw, ch); bf(0x8D40, fbo); fr(0x8D40, 0x8CE0, 0x8D41, rb); }
    bf(0x8CA8, 0); bf(0x8CA9, fbo); bl(0, 0, g_w, g_h, 0, 0, cw, ch, 0x4000, 0x2601);
    bf(0x8CA8, fbo); CapJob j; j.px.resize(size_t(cw) * ch * 4); j.w = cw; j.h = ch; rp(0, 0, cw, ch, 0x1908, 0x1401, j.px.data());
    bf(0x8CA8, unsigned(oldr)); bf(0x8CA9, unsigned(oldd)); br(0x8D41, unsigned(oldrb));
    for (int y = 0; y < ch / 2; y++) for (int x = 0; x < cw * 4; x++) std::swap(j.px[size_t(y) * cw * 4 + x], j.px[size_t(ch - 1 - y) * cw * 4 + x]);   // GL rows run bottom to top
    j.n = g_cap_n++; j.swap = g_swaps; j.ms = long(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - g_cap_t0).count());
    { std::lock_guard<std::mutex> l(g_cap_mu); g_cap_q.push_back(std::move(j)); } g_cap_cv.notify_one();
    if (--g_cap_left == 0) std::fprintf(stderr, "[gru] capture finished (%ld frames in %s)\n", g_cap_n, g_cap_dir.c_str());
}
}  // namespace
void request_capture(int frames, const std::string& dir) {
    if (g_cap_left > 0) return;
    std::error_code ec; std::filesystem::create_directories(dir, ec); g_cap_dir = dir; g_cap_n = 0; g_cap_t0 = std::chrono::steady_clock::now();
    if (!g_cap_thread) { g_cap_thread = true; std::thread(cap_writer).detach(); }
    std::fprintf(stderr, "[gru] capture started\n"); g_cap_left = frames;
}

// The game's threads all run on one host thread, but each guest thread makes its own OpenGL context current (the render thread and the loading threads
// use different, shared contexts). Whenever a different guest thread issues a GL or EGL call, its context is made current again first.
struct ThreadCtx { uint64_t dpy = 0, draw = 0, read = 0, ctx = 0; bool operator==(const ThreadCtx& o) const { return dpy == o.dpy && draw == o.draw && read == o.read && ctx == o.ctx; } };
static std::unordered_map<int, ThreadCtx> g_thread_ctx; static int g_host_owner = -1; static ThreadCtx g_host_ctx;

void install_gl_thread_contexts(Machine& M, GlHost& host) {
    std::vector<std::string> names; for (const std::string& n : M.shim_names()) if ((n.rfind("gl", 0) == 0 || n.rfind("egl", 0) == 0) && n != "eglMakeCurrent" && n != "eglGetProcAddress") names.push_back(n);
    if (std::getenv("GRU_GL_STATS")) {   // debugging aid: how often the game calls each GL function (printed when the player exits)
        static std::map<std::string, unsigned long> counts; static bool hooked = false;
        if (!hooked) { hooked = true; std::atexit([] { std::vector<std::pair<unsigned long, std::string>> v; for (auto& kv : counts) v.push_back({kv.second, kv.first}); std::sort(v.rbegin(), v.rend()); for (auto& e : v) std::fprintf(stderr, "[glstats] %lu %s\n", e.first, e.second.c_str()); }); }
        for (const std::string& n : names) { Machine::Shim inner = M.shim(n); M.add_shim(n, [inner, n](Machine& m, const uint64_t* a) { counts[n]++; return inner(m, a); }); }
    }
    if (std::getenv("GRU_NO_CTX_SWITCH")) return;
    for (const std::string& n : names) {
        Machine::Shim inner = M.shim(n);
        M.add_shim(n, [inner, &host](Machine& m, const uint64_t* a) -> uint64_t {
            const int tid = m.cur_tid();
            if (tid != g_host_owner) {
                auto it = g_thread_ctx.find(tid);
                if (it != g_thread_ctx.end() && it->second.ctx) {
                    if (!(it->second == g_host_ctx)) {
                        using F = EGLBoolean (*)(EGLDisplay, EGLSurface, EGLSurface, EGLContext); static auto f = reinterpret_cast<F>(host.proc("eglMakeCurrent"));
                        const ThreadCtx& c = it->second;
                        if (f && f(reinterpret_cast<EGLDisplay>(c.dpy), reinterpret_cast<EGLSurface>(c.draw), reinterpret_cast<EGLSurface>(c.read), reinterpret_cast<EGLContext>(c.ctx))) {
                            g_host_ctx = c; if (host.desktop()) gl_desktop_context_current(host, reinterpret_cast<const void*>(c.ctx)); }
                    }
                    g_host_owner = tid;
                }
            }
            return inner(m, a); });
    }
}

void install_egl_shims(Machine& M, GlHost& host) {
    auto fn = [&host](const char* n) { return host.proc(n); };
    M.add_shim("eglGetDisplay", [fn](Machine&, const uint64_t*) {
        using P = EGLDisplay (*)(EGLenum, void*, const EGLint*); using D = EGLDisplay (*)(EGLNativeDisplayType);
#ifdef _WIN32
        if (auto p = reinterpret_cast<P>(fn("eglGetPlatformDisplayEXT"))) {   // ANGLE: pick the API it drives
            EGLint type = g_backend == "opengl" ? 0x320D : 0x3208;
            EGLint at[] = {0x3203 /*EGL_PLATFORM_ANGLE_TYPE_ANGLE*/, type, EGL_NONE};
            if (auto d = p(0x3202 /*EGL_PLATFORM_ANGLE_ANGLE*/, EGL_DEFAULT_DISPLAY, at)) return reinterpret_cast<uint64_t>(d);
        }
#else
        if (auto p = reinterpret_cast<P>(fn("eglGetPlatformDisplayEXT"))) return reinterpret_cast<uint64_t>(p(EGL_PLATFORM_SURFACELESS_MESA, nullptr, nullptr));
#endif
        auto d = reinterpret_cast<D>(fn("eglGetDisplay")); return d ? reinterpret_cast<uint64_t>(d(EGL_DEFAULT_DISPLAY)) : uint64_t(0); });
    M.add_shim("eglInitialize", [fn](Machine& m, const uint64_t* a) {
        using F = EGLBoolean (*)(EGLDisplay, EGLint*, EGLint*); auto f = reinterpret_cast<F>(fn("eglInitialize"));
        uint64_t ok = f ? uint64_t(f(reinterpret_cast<EGLDisplay>(a[0]), static_cast<EGLint*>(host_ptr(m, a[1])), static_cast<EGLint*>(host_ptr(m, a[2])))) : uint64_t(0);
        if (ok) enable_shader_cache(reinterpret_cast<EGLDisplay>(a[0]), m.cache_dir + "/shaders", fn);
        return ok; });
    M.add_shim("eglTerminate", [](Machine&, const uint64_t*) { return uint64_t(1); });
    const bool desktop = host.desktop();
    M.add_shim("eglBindAPI", [fn, desktop](Machine&, const uint64_t* a) { using F = EGLBoolean (*)(EGLenum); auto f = reinterpret_cast<F>(fn("eglBindAPI")); return f ? uint64_t(f(desktop ? EGL_OPENGL_API : EGLenum(a[0]))) : uint64_t(0); });   // native OpenGL ignores the engine's ask for the ES API
    M.add_shim("eglGetError", [fn](Machine&, const uint64_t*) { using F = EGLint (*)(); auto f = reinterpret_cast<F>(fn("eglGetError")); return f ? uint64_t(f()) : uint64_t(0x3000); });
    M.add_shim("eglChooseConfig", [fn, desktop](Machine& m, const uint64_t* a) {   // keep only attributes the host understands; draw to pbuffers
        const bool both = g_window && !std::getenv("GRU_OLD_PRESENT");
        std::vector<EGLint> at = {EGL_SURFACE_TYPE, both ? (EGL_WINDOW_BIT | EGL_PBUFFER_BIT) : g_window ? EGL_WINDOW_BIT : EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, desktop ? EGL_OPENGL_BIT : EGL_OPENGL_ES3_BIT};
        for (uint64_t p = a[1]; p;) { int32_t k = m.mem().read<int32_t>(p), v = m.mem().read<int32_t>(p + 4); p += 8; if (k == EGL_NONE) break;
            if (k == EGL_RED_SIZE || k == EGL_GREEN_SIZE || k == EGL_BLUE_SIZE || k == EGL_ALPHA_SIZE || k == EGL_DEPTH_SIZE || k == EGL_STENCIL_SIZE) { at.push_back(k); at.push_back(v); } }
        using F = EGLBoolean (*)(EGLDisplay, const EGLint*, EGLConfig*, EGLint, EGLint*); auto f = reinterpret_cast<F>(fn("eglChooseConfig"));
        at.push_back(EGL_NONE);
        if (!f) return uint64_t(0);
        uint64_t ok = f(reinterpret_cast<EGLDisplay>(a[0]), at.data(), static_cast<EGLConfig*>(host_ptr(m, a[2])), EGLint(a[3]), static_cast<EGLint*>(host_ptr(m, a[4])));
        if (both && (!ok || m.mem().read<int32_t>(a[4]) < 1)) {   // no config can do both: show the game directly in the window instead
            at[1] = EGL_WINDOW_BIT; ok = f(reinterpret_cast<EGLDisplay>(a[0]), at.data(), static_cast<EGLConfig*>(host_ptr(m, a[2])), EGLint(a[3]), static_cast<EGLint*>(host_ptr(m, a[4]))); }
        return uint64_t(ok); });
    M.add_shim("eglGetConfigs", [fn](Machine& m, const uint64_t* a) {
        using F = EGLBoolean (*)(EGLDisplay, EGLConfig*, EGLint, EGLint*); auto f = reinterpret_cast<F>(fn("eglGetConfigs"));
        return f ? uint64_t(f(reinterpret_cast<EGLDisplay>(a[0]), static_cast<EGLConfig*>(host_ptr(m, a[1])), EGLint(a[2]), static_cast<EGLint*>(host_ptr(m, a[3])))) : uint64_t(0); });
    M.add_shim("eglGetConfigAttrib", [fn](Machine& m, const uint64_t* a) {
        using F = EGLBoolean (*)(EGLDisplay, EGLConfig, EGLint, EGLint*); auto f = reinterpret_cast<F>(fn("eglGetConfigAttrib"));
        return f ? uint64_t(f(reinterpret_cast<EGLDisplay>(a[0]), reinterpret_cast<EGLConfig>(a[1]), EGLint(a[2]), static_cast<EGLint*>(host_ptr(m, a[3])))) : uint64_t(0); });
    M.add_shim("eglCreateContext", [fn, desktop](Machine& m, const uint64_t* a) {
        std::vector<EGLint> at; int want = 0; for (uint64_t p = a[3]; p;) { int32_t k = m.mem().read<int32_t>(p), v = m.mem().read<int32_t>(p + 4); p += 8; if (k == EGL_NONE) break; if (k == EGL_CONTEXT_CLIENT_VERSION) { at.push_back(k); at.push_back(v); want = v; } }
        if (gl_debug()) { at.push_back(0x31B0 /*EGL_CONTEXT_OPENGL_DEBUG*/); at.push_back(1); }
        at.push_back(EGL_NONE);
        using F = EGLContext (*)(EGLDisplay, EGLConfig, EGLContext, const EGLint*); auto f = reinterpret_cast<F>(fn("eglCreateContext")); aa_note_config(reinterpret_cast<void*>(a[1]));
        if (!f) return uint64_t(0);
        auto dpy = reinterpret_cast<EGLDisplay>(a[0]); auto cfg = reinterpret_cast<EGLConfig>(a[1]); auto share = reinterpret_cast<EGLContext>(a[2]);
        if (desktop) {
            if (auto bind = reinterpret_cast<EGLBoolean (*)(EGLenum)>(fn("eglBindAPI"))) bind(EGL_OPENGL_API);   // the engine never asks for the desktop API itself; the current thread must have it bound   // a desktop core context: ES 3.x maps almost one to one onto 4.3 and newer. The engine is told it got ES 3.2 (the answers to glGetString are rewritten to match).
            for (int minor : {5, 3}) {
                std::vector<EGLint> nv = {0x3098, 4, 0x30FB, minor, 0x30FD /*EGL_CONTEXT_OPENGL_PROFILE_MASK*/, 1 /*CORE*/};
                if (gl_debug()) { nv.push_back(0x31B0); nv.push_back(1); } nv.push_back(EGL_NONE);
                if (EGLContext c = f(dpy, cfg, share, nv.data())) { std::fprintf(stderr, "[gru] native OpenGL context: 4.%d core\n", minor); set_context_minor(2); return reinterpret_cast<uint64_t>(c); }
            }
            std::fprintf(stderr, "[gru] native OpenGL: the driver gave no 4.3 or newer core context\n"); return uint64_t(0);
        }
        // ANGLE hands out exactly the version asked for (3.0), while phones report 3.2 and the game picks its code paths from that. Ask for the newest first.
        int top = std::getenv("GRU_ES_MAX") ? std::atoi(std::getenv("GRU_ES_MAX")) : 2;
        if (want == 3) for (int minor = top; minor >= 1; minor--) {
            std::vector<EGLint> nv = {0x3098 /*EGL_CONTEXT_MAJOR_VERSION*/, 3, 0x30FB /*EGL_CONTEXT_MINOR_VERSION*/, minor};
            if (gl_debug()) { nv.push_back(0x31B0); nv.push_back(1); } nv.push_back(EGL_NONE);
            if (EGLContext c = f(dpy, cfg, share, nv.data())) { std::fprintf(stderr, "[gru] OpenGL ES context: 3.%d\n", minor); set_context_minor(minor); return reinterpret_cast<uint64_t>(c); }
        }
        std::fprintf(stderr, "[gru] OpenGL ES context: 3.0\n"); set_context_minor(0);
        return reinterpret_cast<uint64_t>(f(dpy, cfg, share, at.data())); });
    auto pbuffer = [fn](Machine&, const uint64_t* a) {
        EGLint at[] = {EGL_WIDTH, g_w, EGL_HEIGHT, g_h, EGL_NONE}; g_game_cfg = reinterpret_cast<void*>(a[1]);
        using F = EGLSurface (*)(EGLDisplay, EGLConfig, const EGLint*); auto f = reinterpret_cast<F>(fn("eglCreatePbufferSurface"));
        return f ? reinterpret_cast<uint64_t>(f(reinterpret_cast<EGLDisplay>(a[0]), reinterpret_cast<EGLConfig>(a[1]), at)) : uint64_t(0); };
    M.add_shim("eglCreateWindowSurface", [fn, pbuffer](Machine& m, const uint64_t* a) {
        if (!g_window) return pbuffer(m, a);
        if (!std::getenv("GRU_OLD_PRESENT")) {   // the game gets an off-screen surface of its own size; the window itself is only drawn to at the end of each frame
            if (g_game_surface && g_game_w == g_w && g_game_h == g_h) return g_game_surface;
            if (g_game_surface) {   // the window changed size: the game gets a new off-screen surface of the new size (the old one goes once nothing draws to it)
                using D = EGLBoolean (*)(EGLDisplay, EGLSurface); if (auto d = reinterpret_cast<D>(fn("eglDestroySurface"))) d(reinterpret_cast<EGLDisplay>(a[0]), reinterpret_cast<EGLSurface>(g_game_surface));
                g_game_surface = 0; }
            if (uint64_t s = pbuffer(m, a)) { g_game_surface = s; g_game_w = g_w; g_game_h = g_h; g_offscreen = true; return s; }
            std::fprintf(stderr, "[gru] could not make an off-screen surface; drawing straight into the window\n");
        }
        // A window can only have one swap chain. The engine drops and recreates its surface when the app pauses or resumes,
        // and eglDestroySurface keeps the surface alive, so the same one is handed out again.
        static uint64_t surface = 0; if (surface) return surface;
        using F = EGLSurface (*)(EGLDisplay, EGLConfig, EGLNativeWindowType, const EGLint*); auto f = reinterpret_cast<F>(fn("eglCreateWindowSurface"));
        if (!f) return uint64_t(0);
        extern bool g_fixed_surface;
        if (g_fixed_surface) {   // EGL_ANGLE_window_fixed_size: the surface keeps the engine's size and ANGLE stretches it to the window
            const EGLint fixed[] = {0x3201 /*EGL_FIXED_SIZE_ANGLE*/, 1, EGL_WIDTH, g_w, EGL_HEIGHT, g_h, EGL_NONE};
            surface = reinterpret_cast<uint64_t>(f(reinterpret_cast<EGLDisplay>(a[0]), reinterpret_cast<EGLConfig>(a[1]), reinterpret_cast<EGLNativeWindowType>(g_window), fixed));
            if (!surface) std::fprintf(stderr, "[gru] the host cannot render at a different size from the window; using the window size\n");
        }
        if (!surface) surface = reinterpret_cast<uint64_t>(f(reinterpret_cast<EGLDisplay>(a[0]), reinterpret_cast<EGLConfig>(a[1]), reinterpret_cast<EGLNativeWindowType>(g_window), nullptr));
        if (!surface) { using E = EGLint (*)(); auto err = reinterpret_cast<E>(fn("eglGetError")); std::fprintf(stderr, "[gru] could not create the window surface: EGL error 0x%x (window %p, %dx%d)\n", err ? unsigned(err()) : 0u, g_window, g_w, g_h); }
        return surface; });
    M.add_shim("eglCreatePbufferSurface", pbuffer);
    M.add_shim("eglDestroySurface", [](Machine&, const uint64_t*) { return uint64_t(1); });
    M.add_shim("eglDestroyContext", [](Machine&, const uint64_t*) { return uint64_t(1); });
    M.add_shim("eglMakeCurrent", [fn, &host](Machine& m, const uint64_t* a) {
        using F = EGLBoolean (*)(EGLDisplay, EGLSurface, EGLSurface, EGLContext); auto f = reinterpret_cast<F>(fn("eglMakeCurrent"));
        uint64_t r = f ? uint64_t(f(reinterpret_cast<EGLDisplay>(a[0]), reinterpret_cast<EGLSurface>(a[1]), reinterpret_cast<EGLSurface>(a[2]), reinterpret_cast<EGLContext>(a[3]))) : uint64_t(0);
        if (r) {
            ThreadCtx rec{a[0], a[1], a[2], a[3]}; g_thread_ctx[m.cur_tid()] = rec; g_host_owner = m.cur_tid(); g_host_ctx = rec;
            gl_debug_attach(host); if (host.desktop()) gl_desktop_context_current(host, reinterpret_cast<const void*>(a[3])); }
        return r; });
    M.add_shim("eglSwapBuffers", [fn, &host](Machine&, const uint64_t* a) {
        const bool test_present = !g_window && std::getenv("GRU_TEST_PRESENT");
        static const bool finish_each = std::getenv("GRU_GL_FINISH") != nullptr;   // debugging aid: wait for the GPU to finish every frame before it is shown
        if (host.desktop()) gpu_time_gl_frame(host);
        if (finish_each) { using Fin = void (*)(); static auto fin = reinterpret_cast<Fin>(host.proc("glFinish")); if (fin) fin(); }
        if (!g_offscreen && !test_present) aa_before_swap(host, reinterpret_cast<EGLDisplay>(a[0]), reinterpret_cast<EGLSurface>(a[1]));
        overlay::draw_gl(host, g_w, g_h);
        g_swaps++; if (g_content_seen) capture_after_draw(host);
        static int black_frames = 0; if (!g_content_seen && ++black_frames > 4000) g_content_seen = true;
        static int hidden_wait = 0; if (g_content_seen && !g_loading_hidden && ++hidden_wait > 3000) g_loading_hidden = true;   // safety net: if the game never says its loading screen is done, show it anyway   // safety net: never hide the game forever
        if (!g_content_seen) {   // sample a grid of pixels of the finished frame: the engine presents plain black for a while at start-up
            using Rp = void (*)(int, int, int, int, unsigned, unsigned, void*); using Gi = void (*)(unsigned, int*); using Bf = void (*)(unsigned, unsigned);
            auto rp = reinterpret_cast<Rp>(host.proc("glReadPixels")); auto gi = reinterpret_cast<Gi>(host.proc("glGetIntegerv")); auto bf = reinterpret_cast<Bf>(host.proc("glBindFramebuffer"));
            if (rp && gi && bf) {
                int old = 0; gi(0x8CAA, &old); bf(0x8CA8, 0);
                for (int iy = 1; iy < 8 && !g_content_seen; iy++) for (int ix = 1; ix < 8; ix++) {
                    unsigned char px[4] = {0, 0, 0, 0}; rp(g_w * ix / 8, g_h * iy / 8, 1, 1, 0x1908, 0x1401, px);
                    if (px[0] + px[1] + px[2] > 24) { g_content_seen = true; std::fprintf(stderr, "[gru] the game is drawing\n"); break; }
                }
                bf(0x8CA8, unsigned(old));
            }
        }
        if (g_offscreen || test_present) {
            if (g_window && !(g_content_seen && g_loading_hidden && g_ui_settled)) return uint64_t(1);   // the launcher's loading screen stays up
            int tw = 0, th = 0; if (test_present) std::sscanf(std::getenv("GRU_TEST_PRESENT"), "%dx%d", &tw, &th);
            bool shown = present_offscreen(host, reinterpret_cast<EGLDisplay>(a[0]), reinterpret_cast<EGLSurface>(a[1]), g_game_cfg, g_window, tw, th, g_interval);
            if (!shown && g_offscreen && !test_present) return uint64_t(1);
            if (g_on_present) g_on_present(g_w, g_h); return uint64_t(1);
        }
        using F = EGLBoolean (*)(EGLDisplay, EGLSurface); auto f = reinterpret_cast<F>(fn("eglSwapBuffers"));
        if (!(g_content_seen && g_loading_hidden && g_ui_settled) && g_window) return uint64_t(1);   // plain black frames are not shown: the launcher's loading screen stays up (no flicker between the two)
        uint64_t r = f ? uint64_t(f(reinterpret_cast<EGLDisplay>(a[0]), reinterpret_cast<EGLSurface>(a[1]))) : 0;
        if (g_on_present) g_on_present(g_w, g_h); return r; });
    M.add_shim("eglSwapInterval", [fn](Machine&, const uint64_t* a) { g_interval = int(a[1]); if (g_offscreen) return uint64_t(1); using F = EGLBoolean (*)(EGLDisplay, EGLint); auto f = reinterpret_cast<F>(fn("eglSwapInterval")); return f && g_window ? uint64_t(f(reinterpret_cast<EGLDisplay>(a[0]), EGLint(a[1]))) : uint64_t(1); });
    M.add_shim("eglQuerySurface", [fn](Machine& m, const uint64_t* a) {
        if (g_window && (int32_t(a[2]) == EGL_WIDTH || int32_t(a[2]) == EGL_HEIGHT)) {   // the window's real size
            using F = EGLBoolean (*)(EGLDisplay, EGLSurface, EGLint, EGLint*); auto f = reinterpret_cast<F>(fn("eglQuerySurface")); EGLint v = 0;
            if (f && f(reinterpret_cast<EGLDisplay>(a[0]), reinterpret_cast<EGLSurface>(a[1]), EGLint(a[2]), &v) && v > 0) { m.mem().write<int32_t>(a[3], v); return uint64_t(1); } }
        int32_t attr = int32_t(a[2]); int v = attr == EGL_WIDTH ? g_w : attr == EGL_HEIGHT ? g_h : 0; m.mem().write<int32_t>(a[3], v); return uint64_t(1); });
    M.add_shim("eglQueryString", [fn](Machine& m, const uint64_t* a) {
        using F = const char* (*)(EGLDisplay, EGLint); auto f = reinterpret_cast<F>(fn("eglQueryString")); const char* s = f ? f(reinterpret_cast<EGLDisplay>(a[0]), EGLint(a[1])) : nullptr;
        if (!s) return uint64_t(0); auto it = g_egl_strings.find(s); if (it != g_egl_strings.end()) return it->second; return g_egl_strings[s] = m.alloc_cstr(s); });
    for (const char* n : {"eglGetCurrentContext", "eglGetCurrentDisplay", "eglGetCurrentSurface"}) {
        std::string name = n; M.add_shim(n, [fn, name](Machine&, const uint64_t* a) { using F = void* (*)(EGLint); using G = void* (*)(); void* p = fn(name.c_str());
            if (!p) return uint64_t(0); return reinterpret_cast<uint64_t>(name == "eglGetCurrentSurface" ? reinterpret_cast<F>(p)(EGLint(a[0])) : reinterpret_cast<G>(p)()); }); }
    M.add_shim("eglGetProcAddress", [](Machine& m, const uint64_t* a) { return m.stub_for(m.cstr(a[0])); });
    M.add_shim("eglReleaseThread", [](Machine&, const uint64_t*) { return uint64_t(1); });
    M.add_shim("eglSurfaceAttrib", [](Machine&, const uint64_t*) { return uint64_t(1); });
    M.add_shim("eglWaitClient", [](Machine&, const uint64_t*) { return uint64_t(1); });
}

}  // namespace gru
