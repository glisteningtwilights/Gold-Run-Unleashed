// The game window: runs a Session and shows its frames. Windows uses a native window with ANGLE; other platforms run headless (development).
#include "audio_out.h"
#include "gru/gles.h"
#include "gru/session.h"
#include <atomic>
#include <chrono>
#include <mutex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#include <fcntl.h>
#include <io.h>
#endif

namespace {
struct Args {
    gru::SessionOptions opt; std::string backend = "d3d11"; int headless_frames = 0, shot_every = 0, tap_at = -1; float tap_x = 0, tap_y = 0; std::string shot, log; bool audio = true, debug = false;
};

bool parse(int argc, char** argv, Args& a) {
    for (int i = 1; i < argc; i++) {
        std::string k = argv[i]; auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (k == "--libs") a.opt.lib_dir = val(); else if (k == "--data") a.opt.data_dir = val(); else if (k == "--user") a.opt.user_dir = val();
        else if (k == "--width") a.opt.width = std::atoi(val().c_str()); else if (k == "--height") a.opt.height = std::atoi(val().c_str()); else if (k == "--apk") a.opt.apk_path = val(); else if (k == "--backend") a.backend = val(); else if (k == "--headless") a.headless_frames = std::atoi(val().c_str()); else if (k == "--shot") { a.shot = val(); a.shot_every = std::atoi(val().c_str()); } else if (k == "--tap") std::sscanf(val().c_str(), "%d:%f:%f", &a.tap_at, &a.tap_x, &a.tap_y); else if (k == "--debug") a.debug = true; else if (k == "--log") a.log = val(); else if (k == "--no-audio") a.audio = false;
        else { std::fprintf(stderr, "unknown option %s\n", k.c_str()); return false; }
    }
    if (a.opt.lib_dir.empty() || a.opt.data_dir.empty() || a.opt.user_dir.empty() || a.opt.apk_path.empty()) {
        std::fprintf(stderr, "usage: gru_player --libs <dir> --data <dir> --user <dir> --apk <file> [--backend d3d11|vulkan|opengl] [--headless <frames>] [--no-audio]\n"); return false; }
    return true;
}

#ifdef _WIN32
// Everything the program prints goes to the log file, and also to a console window in debug mode.
void start_logging(const Args& a) {
    HANDLE con = nullptr;
    if (a.debug && AllocConsole()) { con = GetStdHandle(STD_OUTPUT_HANDLE); SetConsoleTitleW(L"Gold Run: Unleashed (debug)"); }
    HANDLE rd, wr; if (!CreatePipe(&rd, &wr, nullptr, 0)) return;
    int fd = _open_osfhandle(reinterpret_cast<intptr_t>(wr), 0); _dup2(fd, 1); _dup2(fd, 2); std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string path = a.log;
    std::thread([rd, con, path] {
        FILE* f = path.empty() ? nullptr : std::fopen(path.c_str(), "wb"); char buf[4096]; DWORD n;
        while (ReadFile(rd, buf, sizeof buf, &n, nullptr) && n) { if (f) { std::fwrite(buf, 1, n, f); std::fflush(f); } if (con) { DWORD w; WriteFile(con, buf, n, &w, nullptr); } }
    }).detach();
}
#else
void start_logging(const Args& a) {
    if (!a.log.empty()) { if (!std::freopen(a.log.c_str(), "w", stderr)) return; if (!std::freopen(a.log.c_str(), "a", stdout)) return; }
}
#endif

using Clock = std::chrono::steady_clock;
void pace(Clock::time_point& next) {   // 60 frames per second
    next += std::chrono::microseconds(16667);
    auto now = Clock::now(); if (next > now) std::this_thread::sleep_for(next - now); else if (now - next > std::chrono::milliseconds(100)) next = now;
}

#ifdef _WIN32
struct Input { int kind; float x, y; };   // kind: touch action, or -1 focus lost / -2 focus gained
std::mutex g_mu; std::vector<Input> g_inputs; std::atomic<bool> g_quit{false}; std::atomic<bool> g_failed{false};
void push(int k, float x = 0, float y = 0) { std::lock_guard<std::mutex> l(g_mu); g_inputs.push_back({k, x, y}); }
bool g_mouse_down = false; int g_w = 540, g_h = 960;
std::atomic<bool> g_shown{false};
LONG WINAPI crash(EXCEPTION_POINTERS* e) {
    HMODULE mod = nullptr; GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(e->ExceptionRecord->ExceptionAddress), &mod);
    wchar_t name[MAX_PATH] = L"?"; if (mod) GetModuleFileNameW(mod, name, MAX_PATH);
    std::fprintf(stderr, "CRASH: exception %08lx at %p (module %ls +%llx)\n", e->ExceptionRecord->ExceptionCode, e->ExceptionRecord->ExceptionAddress, name,
        static_cast<unsigned long long>(reinterpret_cast<char*>(e->ExceptionRecord->ExceptionAddress) - reinterpret_cast<char*>(mod)));
    std::fflush(stderr); return EXCEPTION_CONTINUE_SEARCH;
}
LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto pos = [&](float& x, float& y) { RECT r; GetClientRect(h, &r); x = float(GET_X_LPARAM(lp)) * g_w / std::max<LONG>(1, r.right); y = float(GET_Y_LPARAM(lp)) * g_h / std::max<LONG>(1, r.bottom); };
    float x, y;
    switch (msg) {
        case WM_LBUTTONDOWN: SetCapture(h); g_mouse_down = true; pos(x, y); push(gru::kActionDown, x, y); return 0;
        case WM_MOUSEMOVE: if (g_mouse_down) { pos(x, y); push(gru::kActionMove, x, y); } return 0;
        case WM_LBUTTONUP: if (g_mouse_down) { g_mouse_down = false; ReleaseCapture(); pos(x, y); push(gru::kActionUp, x, y); } return 0;
        case WM_KEYDOWN: case WM_SYSKEYDOWN: {   // WASD and the arrow keys swipe: left, right, up (jump), down (slide)
            if (lp & (1 << 30)) return 0;   // ignore key repeat
            switch (wp) { case 'A': case VK_LEFT: push(100); break; case 'D': case VK_RIGHT: push(101); break; case 'W': case VK_UP: case VK_SPACE: push(102); break; case 'S': case VK_DOWN: push(103); break; }
            return 0; }
        case WM_SETFOCUS: push(-2); return 0;
        case WM_KILLFOCUS: push(-1); return 0;
        case WM_ERASEBKGND: if (g_shown) return 1; break;
        case WM_PAINT: if (!g_shown) { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; GetClientRect(h, &r); FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(230, 230, 230)); DrawTextW(dc, L"Starting the game...\nThe first start can take a minute or two.", -1, &r, DT_CENTER | DT_VCENTER | DT_WORDBREAK); EndPaint(h, &ps); return 0; } break;
        case WM_CLOSE: g_quit = true; PostQuitMessage(0); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
#endif
}  // namespace

int main(int argc, char** argv) {
    Args a; if (!parse(argc, argv, a)) return 2;
    start_logging(a);
    std::fprintf(stderr, "Gold Run: Unleashed player, backend %s, window %dx%d\n", a.backend.c_str(), a.opt.width, a.opt.height);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
#ifdef _WIN32
    SetUnhandledExceptionFilter(crash);
#endif
    gru::set_graphics_backend(a.backend);
#ifdef _WIN32
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSW wc{}; wc.lpfnWndProc = proc; wc.hInstance = inst; wc.lpszClassName = L"GoldRunUnleashedWindow"; wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)); RegisterClassW(&wc);
    RECT r{0, 0, a.opt.width, a.opt.height}; DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX; AdjustWindowRect(&r, style, FALSE);
    HWND hwnd = CreateWindowW(wc.lpszClassName, L"Gold Run: Unleashed", style, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
    if (!hwnd) return 1;
    g_w = a.opt.width; g_h = a.opt.height; ShowWindow(hwnd, SW_SHOW);
    gru::set_native_window(hwnd, a.opt.width, a.opt.height); UpdateWindow(hwnd);
    gru::g_on_present = [](int, int) { g_shown = true; };
#endif
    if (a.audio) if (auto sink = gru::make_device_sink()) gru::set_audio_sink(sink); else std::fprintf(stderr, "no audio output device; running silent\n");
#ifdef _WIN32
    // The game runs on its own thread so the window stays responsive while it loads (the first start takes a while).
    std::thread game([&] {
        gru::Session session; std::string err;
        if (!session.start(a.opt, err)) { std::fprintf(stderr, "could not start the game: %s\n", err.c_str()); g_failed = true; g_quit = true; return; }
        std::fprintf(stderr, "game started\n");
        auto next = Clock::now(); auto t0 = next; long frames = 0;
        std::vector<int> swipes; int swipe_step = -1, swipe_dir = 0;   // a key press becomes a short touch swipe over six frames
        const float cx = a.opt.width * 0.5f, cy = a.opt.height * 0.55f, dist = a.opt.height * 0.18f;
        while (!g_quit) {
            if (frames % 300 == 0) std::fprintf(stderr, "frame %ld after %lld s\n", frames, static_cast<long long>(std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - t0).count()));
            frames++;
            std::vector<Input> in; { std::lock_guard<std::mutex> l(g_mu); in.swap(g_inputs); }
            for (auto& e : in) { if (e.kind == -2) session.set_focus(true); else if (e.kind == -1) session.set_focus(false); else if (e.kind >= 100) swipes.push_back(e.kind - 100); else session.touch(e.kind, 0, e.x, e.y); }
            if (swipe_step < 0 && !swipes.empty()) { swipe_dir = swipes.front(); swipes.erase(swipes.begin()); swipe_step = 0; }
            if (swipe_step >= 0) {
                static const float dx[] = {-1, 1, 0, 0}, dy[] = {0, 0, -1, 1}; float t = swipe_step <= 4 ? swipe_step * 0.25f : 1.0f;
                float x = cx + dx[swipe_dir] * dist * t, y = cy + dy[swipe_dir] * dist * t;
                session.touch(swipe_step == 0 ? gru::kActionDown : swipe_step == 5 ? gru::kActionUp : gru::kActionMove, 1, x, y);
                swipe_step = swipe_step == 5 ? -1 : swipe_step + 1;
            }
            session.frame(); pace(next);
        }
    });
    for (MSG msg; !g_quit;) {
        if (!GetMessageW(&msg, nullptr, 0, 0)) { g_quit = true; break; }
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    g_quit = true; game.join(); DestroyWindow(hwnd);
    if (g_failed) MessageBoxW(nullptr, L"The game could not start. Details are in logs\\player.log.", L"Gold Run: Unleashed", MB_ICONERROR);
#else
    gru::Session session; std::string err;
    if (!session.start(a.opt, err)) { std::fprintf(stderr, "could not start the game: %s\n", err.c_str()); return 1; }
    auto next = Clock::now();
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
