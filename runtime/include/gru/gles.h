#pragma once
#include <cstdint>
#include <cstring>
#include <set>
#include <string>
#include "gru/machine.h"
#include "gru/varargs.h"

namespace gru {

// The host's EGL and GLES libraries (ANGLE on Windows, Mesa or the system's on Linux).
class GlHost {
public:
    GlHost();
    bool ok() const { return egl_ != nullptr && gles_ != nullptr; }
    void* proc(const char* name);              // GLES/EGL function pointer, or null
    bool desktop() const { return desktop_; }  // native OpenGL: a desktop GL context instead of ES
    void missing(const char* name);            // logs a command the host does not provide (once)
    std::string error;
private:
    void* egl_ = nullptr; void* gles_ = nullptr; bool desktop_ = false; std::set<std::string> missing_;
};

// Guest pointer -> host pointer. Values outside guest memory (buffer offsets) pass through unchanged.
void* host_ptr(Machine& m, uint64_t guest);

// Called after each eglSwapBuffers with the surface size; the launcher shows the frame, tests read pixels.
extern std::function<void(int width, int height)> g_on_present;
void request_capture(int frames, const std::string& dir);   // F12: save the next frames, shrunk, as numbered PNGs with their real times (to see what is on screen)
void set_fixed_surface(bool on);   // render at the engine's size and let the host stretch the result to the window (supersampling)
extern std::atomic<int> g_display_hz;   // the refresh rate the game is told its display has (the FPS cap, at least 60)
extern std::atomic<bool> g_content_seen;   // set once a presented frame holds something other than black

// Windows: the launcher's window. When set, the game's window surface is a real EGL window surface on it instead of an off-screen buffer.
void set_native_size(int width, int height);
void set_surface_size(int width, int height);   // what the engine is told the window size is (ANativeWindow_getWidth / _getHeight)   // size of the surface the game draws to
void set_native_window(void* handle, int width, int height);
// Windows: which API ANGLE drives ("d3d11" or "opengl"; default "d3d11").
void set_graphics_backend(const std::string& name);
const std::string& graphics_backend();   // "native-vulkan" selects the Vulkan pass-through (see vk.h)
void native_window_info(void*& handle, int& w, int& h);
// Windows: can this PC give native OpenGL a 4.3 core context? `info` is the driver's name when it can and the reason when it cannot (gl_wgl.cpp).
bool native_gl_probe(std::string& info);

// Anti-aliasing: "off" or "fxaa" (more modes later). Debug: the host's GL driver reports problems to the log.
void set_context_minor(int minor);   // the ES 3.x minor version the game's context got
int context_minor();
void set_antialiasing(const std::string& mode);
void set_gl_debug(bool on);

void install_gl_diagnostics(Machine& M, GlHost& host);   // logs failed shader builds; GRU_GLLOG=1 also lists texture formats
void install_gles_generated(Machine& M, GlHost& host);
void install_gles_manual(Machine& M, GlHost& host);
void install_gl_desktop(Machine& M, GlHost& host);   // native OpenGL only: ES to desktop translation (gl_desktop.cpp)
void gl_desktop_context_current(GlHost& host, const void* context);
void install_egl_shims(Machine& M, GlHost& host);
void install_gl_thread_contexts(Machine& M, GlHost& host);
void gpu_time_gl_frame(GlHost& host);   // debug mode: GPU time per frame (gpu_time.cpp)
void install_gl_shadow(Machine& M, GlHost& host);   // draws with a colour texture bound to a shadow sampler get a lit depth texture instead   // after every GL and EGL shim is in place
GlHost& gl_host();
void install_graphics(Machine& M, int width, int height);

}  // namespace gru
