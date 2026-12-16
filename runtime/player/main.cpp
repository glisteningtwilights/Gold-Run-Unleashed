// The game window: runs a Session and shows its frames. Windows uses a native window with ANGLE; other platforms run headless (development).
#include "audio_out.h"
#include "gru/gles.h"
#include "gru/session.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#endif

namespace {
struct Args {
    gru::SessionOptions opt; std::string backend = "d3d11"; int headless_frames = 0, shot_every = 0, tap_at = -1; float tap_x = 0, tap_y = 0; std::string shot; bool audio = true;
};

bool parse(int argc, char** argv, Args& a) {
    for (int i = 1; i < argc; i++) {
        std::string k = argv[i]; auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (k == "--libs") a.opt.lib_dir = val(); else if (k == "--data") a.opt.data_dir = val(); else if (k == "--user") a.opt.user_dir = val();
        else if (k == "--width") a.opt.width = std::atoi(val().c_str()); else if (k == "--height") a.opt.height = std::atoi(val().c_str()); else if (k == "--apk") a.opt.apk_path = val(); else if (k == "--backend") a.backend = val(); else if (k == "--headless") a.headless_frames = std::atoi(val().c_str()); else if (k == "--shot") { a.shot = val(); a.shot_every = std::atoi(val().c_str()); } else if (k == "--tap") std::sscanf(val().c_str(), "%d:%f:%f", &a.tap_at, &a.tap_x, &a.tap_y); else if (k == "--no-audio") a.audio = false;
        else { std::fprintf(stderr, "unknown option %s\n", k.c_str()); return false; }
    }
    if (a.opt.lib_dir.empty() || a.opt.data_dir.empty() || a.opt.user_dir.empty() || a.opt.apk_path.empty()) {
        std::fprintf(stderr, "usage: gru_player --libs <dir> --data <dir> --user <dir> --apk <file> [--backend d3d11|vulkan|opengl] [--headless <frames>] [--no-audio]\n"); return false; }
    return true;
}

using Clock = std::chrono::steady_clock;
void pace(Clock::time_point& next) {   // 60 frames per second
    next += std::chrono::microseconds(16667);
    auto now = Clock::now(); if (next > now) std::this_thread::sleep_for(next - now); else if (now - next > std::chrono::milliseconds(100)) next = now;
}

#ifdef _WIN32
gru::Session* g_session = nullptr; bool g_quit = false; bool g_mouse_down = false; int g_w = 540, g_h = 960;
LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto pos = [&](float& x, float& y) { RECT r; GetClientRect(h, &r); x = float(GET_X_LPARAM(lp)) * g_w / std::max<LONG>(1, r.right); y = float(GET_Y_LPARAM(lp)) * g_h / std::max<LONG>(1, r.bottom); };
    float x, y;
    switch (msg) {
        case WM_LBUTTONDOWN: SetCapture(h); g_mouse_down = true; pos(x, y); if (g_session) g_session->touch(gru::kActionDown, 0, x, y); return 0;
        case WM_MOUSEMOVE: if (g_mouse_down) { pos(x, y); if (g_session) g_session->touch(gru::kActionMove, 0, x, y); } return 0;
        case WM_LBUTTONUP: if (g_mouse_down) { g_mouse_down = false; ReleaseCapture(); pos(x, y); if (g_session) g_session->touch(gru::kActionUp, 0, x, y); } return 0;
        case WM_SETFOCUS: if (g_session) g_session->set_focus(true); return 0;
        case WM_KILLFOCUS: if (g_session) g_session->set_focus(false); return 0;
        case WM_CLOSE: g_quit = true; return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
#endif
}  // namespace

int main(int argc, char** argv) {
    Args a; if (!parse(argc, argv, a)) return 2;
    gru::set_graphics_backend(a.backend);
#ifdef _WIN32
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSW wc{}; wc.lpfnWndProc = proc; wc.hInstance = inst; wc.lpszClassName = L"GoldRunUnleashedWindow"; wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); RegisterClassW(&wc);
    RECT r{0, 0, a.opt.width, a.opt.height}; DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX; AdjustWindowRect(&r, style, FALSE);
    HWND hwnd = CreateWindowW(wc.lpszClassName, L"Gold Run: Unleashed", style, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
    if (!hwnd) return 1;
    g_w = a.opt.width; g_h = a.opt.height; ShowWindow(hwnd, SW_SHOW);
    gru::set_native_window(hwnd, a.opt.width, a.opt.height);
#endif
    if (a.audio) if (auto sink = gru::make_device_sink()) gru::set_audio_sink(sink); else std::fprintf(stderr, "no audio output device; running silent\n");
    gru::Session session; std::string err;
    if (!session.start(a.opt, err)) { std::fprintf(stderr, "could not start the game: %s\n", err.c_str()); return 1; }
    auto next = Clock::now();
#ifdef _WIN32
    g_session = &session;
    for (MSG msg; !g_quit;) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { if (msg.message == WM_QUIT) g_quit = true; TranslateMessage(&msg); DispatchMessageW(&msg); }
        session.frame(); pace(next);
    }
    g_session = nullptr; DestroyWindow(hwnd);
#else
    int presents = 0;   // development aids: save frames as PPM files and tap the screen
    gru::g_on_present = [&](int w, int h) {
        if (a.shot.empty() || a.shot_every <= 0 || ++presents % a.shot_every) return;
        using ReadPixels = void (*)(int, int, int, int, unsigned, unsigned, void*);
        auto rp = reinterpret_cast<ReadPixels>(gru::gl_host().proc("glReadPixels")); if (!rp) return;
        std::vector<unsigned char> px(size_t(w) * h * 4); rp(0, 0, w, h, 0x1908, 0x1401, px.data());
        std::string name = a.shot + "." + std::to_string(presents) + ".ppm"; FILE* f = std::fopen(name.c_str(), "wb"); if (!f) return;
        std::fprintf(f, "P6\n%d %d\n255\n", w, h);
        for (int y = h - 1; y >= 0; y--) for (int x = 0; x < w; x++) std::fwrite(&px[(size_t(y) * w + x) * 4], 1, 3, f);
        std::fclose(f); };
    for (int i = 0; i < (a.headless_frames ? a.headless_frames : 600); i++) {
        if (i == a.tap_at) session.touch(gru::kActionDown, 0, a.tap_x, a.tap_y);
        if (i == a.tap_at + 4) session.touch(gru::kActionUp, 0, a.tap_x, a.tap_y);
        session.frame(); pace(next);
    }
#endif
    return 0;
}
