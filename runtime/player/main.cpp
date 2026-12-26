// The game window: runs a Session and shows its frames. Windows uses a native window with ANGLE; other platforms run headless (development).
#include "old_logs.h"
#include "splash.h"
#include "audio_out.h"
#include "gru/overlay.h"
#include "gru/gles.h"
#include "gru/vk.h"
#include "gru/session.h"
#include "gru/events.h"
#include "gru/links.h"
#include "gru/prof.h"
#include "gru/il2cpp_bridge.h"
#include <atomic>
#include <fstream>
#include <iterator>
#include <chrono>
#include <mutex>
#include <cmath>
#include "gru/android_java.h"
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <fcntl.h>
#include <io.h>
#endif

namespace {
std::atomic<bool> g_quit{false}, g_asking{false};   // g_asking: the error box is open, so no frames finish
struct Args {
    int fps = 60;   // frame-rate limit, 0 = none
    gru::SessionOptions opt; std::string backend = "d3d11"; int headless_frames = 0, shot_every = 0, tap_at = -1; float tap_x = 0, tap_y = 0; std::string shot, log, cache; bool audio = true, debug = false; std::string aa = "off", script, il2cpp_find, il2cpp_eval, icon, loading; float render_scale = 1.0f; std::string window_mode = "windowed"; bool debug_menu = false; std::string cheat_backup, cheat_backup_to; bool free_window = false, widescreen = false, widescreen_patches = false;
};

gru::Offer offer(const std::string& s) { return s == "ask" ? gru::Offer::Ask : s == "give" ? gru::Offer::Give : gru::Offer::Off; }

// Paths come in the system's own encoding, like the other options.
std::string read_text(const std::string& path) { std::ifstream f(path, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }

bool parse(int argc, char** argv, Args& a) {
    for (int i = 1; i < argc; i++) {
        std::string k = argv[i]; auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (k == "--libs") a.opt.lib_dir = val(); else if (k == "--data") a.opt.data_dir = val(); else if (k == "--user") a.opt.user_dir = val();
        else if (k == "--width") a.opt.width = std::atoi(val().c_str()); else if (k == "--height") a.opt.height = std::atoi(val().c_str()); else if (k == "--apk") a.opt.apk_path = val(); else if (k == "--assets") a.opt.assets_path = val(); else if (k == "--backend") a.backend = val(); else if (k == "--headless") a.headless_frames = std::atoi(val().c_str()); else if (k == "--shot") { a.shot = val(); a.shot_every = std::atoi(val().c_str()); } else if (k == "--tap") std::sscanf(val().c_str(), "%d:%f:%f", &a.tap_at, &a.tap_x, &a.tap_y); else if (k == "--debug") a.debug = true; else if (k == "--debug-menu") a.debug_menu = true; else if (k == "--cheat-backup") { a.cheat_backup = val(); a.cheat_backup_to = val(); } else if (k == "--icon") a.icon = val(); else if (k == "--loading") a.loading = val(); else if (k == "--no-city-snow") a.opt.city_snow = false; else if (k == "--cache") a.opt.cache_dir = val(); else if (k == "--render-scale") a.render_scale = float(std::atof(val().c_str())); else if (k == "--aa") a.aa = val(); else if (k == "--script") a.script = val(); else if (k == "--il2cpp-find") a.il2cpp_find = val(); else if (k == "--il2cpp-eval") a.il2cpp_eval = val(); else if (k == "--log") a.log = val(); else if (k == "--no-audio") a.audio = false;
        else if (k == "--fps") { int f = std::atoi(val().c_str()); a.fps = (f <= 0 || f > 120) ? 120 : f; } else if (k == "--window-mode") a.window_mode = val(); else if (k == "--free") a.free_window = true; else if (k == "--widescreen") a.widescreen = true; else if (k == "--widescreen-patches") a.widescreen_patches = true; else if (k == "--ads") gru::g_offers.ads = offer(val()); else if (k == "--purchases") gru::g_offers.purchases = offer(val()); else if (k == "--event-plan") a.opt.event_plan = read_text(val());
        else { std::fprintf(stderr, "unknown option %s\n", k.c_str()); return false; }
    }
    if (a.opt.lib_dir.empty() || a.opt.data_dir.empty() || a.opt.user_dir.empty() || a.opt.apk_path.empty()) {
        std::fprintf(stderr, "usage: gru_player --libs <dir> --data <dir> --user <dir> --apk <file> [--backend d3d11|opengl|native-vulkan] [--headless <frames>] [--no-audio]\n"); return false; }
    return true;
}

#ifdef _WIN32
// The launcher leaves a backup of the saves as they are at the start; the first cheat keeps it.
void backup_before_cheats(const Args& a) {
    static bool done = false; if (done || a.cheat_backup.empty()) return; done = true;
    std::ifstream from(a.cheat_backup, std::ios::binary); if (!from) return;   // nothing saved yet
    std::ofstream to(a.cheat_backup_to, std::ios::binary); to << from.rdbuf();
    std::fprintf(stderr, to ? "[cheat] the save from before is in %s\n" : "[cheat] the backup could not be written to %s\n", a.cheat_backup_to.c_str());
}
#endif

// Everything the program prints goes to the log file; debug mode also shows it live in a console window.
void start_logging(const Args& a) {
    if (!a.log.empty()) {
        gru::keep_old_logs(a.log, 4);   // with the new one that makes five
        if (!std::freopen(a.log.c_str(), "w", stderr)) return;
#ifdef _WIN32
        _dup2(_fileno(stderr), _fileno(stdout));   // one shared file position, so the two never overwrite each other
#else
        if (!std::freopen(a.log.c_str(), "a", stdout)) return;
#endif
    }
    std::setvbuf(stderr, nullptr, _IONBF, 0); std::setvbuf(stdout, nullptr, _IONBF, 0);
}

#ifdef _WIN32
// The debug console opens after the game window is up, so the window (and its taskbar icon) comes first and the console does not take the taskbar slot.
static void start_console(const Args& a) {
    if (a.debug && AllocConsole()) {
        SetConsoleTitleW(L"Gold Run: Unleashed (debug)");
        HANDLE con = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE | FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        std::string path = a.log;
        std::thread([con, path] {   // follow the log file and copy new text to the console
            FILE* f = nullptr; while (!f && !g_quit) { f = path.empty() ? nullptr : std::fopen(path.c_str(), "rb"); if (!f) Sleep(100); }
            char buf[4096]; while (f && !g_quit) { size_t n = std::fread(buf, 1, sizeof buf, f); if (n) { DWORD w; WriteFile(con, buf, DWORD(n), &w, nullptr); } else { std::clearerr(f); Sleep(100); } }
        }).detach();
    }
}
#endif
using Clock = std::chrono::steady_clock;
std::atomic<int> g_fps{60};   // the frame-rate limit from --fps; 0 = none
void pace(Clock::time_point& next) {   // the frame-rate limit, 60 by default (not while the game is still loading: those frames are not shown, and the engine loads a little each frame)
    const int fps = g_fps.load();
    if (!gru::g_content_seen || fps <= 0) { next = Clock::now(); return; }
    next += std::chrono::microseconds(1000000 / fps);
    auto now = Clock::now();
    if (next > now) {
#ifdef _WIN32
        // Windows sleeps in steps of about 15 ms, so a plain sleep to the next frame time overshoots and halves the frame rate. A high-resolution timer covers most of the wait
        // and the last stretch is spent yielding, which lands on the deadline within a fraction of a millisecond.
        static HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 0x2 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
        const auto coarse = next - std::chrono::microseconds(1500);
        if (timer && coarse > now) { LARGE_INTEGER due; due.QuadPart = -std::chrono::duration_cast<std::chrono::nanoseconds>(coarse - now).count() / 100; if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer, 100); }
        while (Clock::now() < next) std::this_thread::yield();
#else
        std::this_thread::sleep_for(next - now);
#endif
    } else if (now - next > std::chrono::milliseconds(100)) next = now;
}

#ifdef _WIN32
struct Input { int kind; float x, y; };   // kind: touch action, or -1 focus lost / -2 focus gained
std::mutex g_mu; std::vector<Input> g_inputs; std::atomic<bool> g_failed{false};
void push(int k, float x = 0, float y = 0) { std::lock_guard<std::mutex> l(g_mu); g_inputs.push_back({k, x, y}); }

// The debug menu takes what is meant for it out of the game's input: F1 (kind 117), Esc, the mouse while it is over the menu, and typing.
float g_menu_x = -1, g_menu_y = -1;   // the mouse, as the debug menu last saw it
template <class Running, class Pause> void menu_input(std::vector<Input>& in, Running running, Pause pause) {
    static bool dragging = false;
    std::erase_if(in, [&](const Input& e) {
        if (e.kind >= 200 && e.kind <= 202) { g_menu_x = e.x; g_menu_y = e.y; }
        if (e.kind == 117) { const bool open = !gru::overlay::open(); gru::overlay::set_open(open); dragging = false; if (open && running()) pause(); return true; }
        if (!gru::overlay::open()) return false;
        if (e.kind == 110) { gru::overlay::set_open(false); dragging = false; return true; }   // Esc
        if (e.kind == 120) { gru::overlay::character(uint32_t(e.x)); return gru::overlay::wants_text(); }
        if (e.kind >= 100 && e.kind <= 115) return gru::overlay::wants_text();
        if (e.kind == 200) { gru::overlay::mouse_move(e.x, e.y); return dragging || gru::overlay::over(e.x, e.y); }
        if (e.kind == 201) { gru::overlay::mouse_move(e.x, e.y); if (!gru::overlay::over(e.x, e.y)) return false; dragging = true; gru::overlay::mouse_button(true); return true; }
        if (e.kind == 202) { if (!dragging) return false; gru::overlay::mouse_move(e.x, e.y); gru::overlay::mouse_button(false); dragging = false; return true; }
        if (e.kind == 203) { if (!gru::overlay::over(g_menu_x, g_menu_y)) return false; gru::overlay::wheel(e.x); return true; }
        return false;
    });
}

// Xbox controllers through XInput (loaded on demand, so a PC without it just has no pad). The pad is turned into the same events the keyboard makes, which the game's own
// controller input already understands: D-pad and left stick move, A confirms (jumps in a run), B / Start go back or pause, X hits the robber in a run (garage action in menus),
// Y buys the head start, LB / RB switch tabs. Held directions repeat like held keys do.
struct PadState { WORD buttons = 0; short lx = 0, ly = 0; };
static bool read_pad(PadState& out) {
    struct XS { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };
    typedef DWORD (WINAPI *GetStateFn)(DWORD, XS*);
    static GetStateFn fn = [] { for (const wchar_t* n : {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"}) if (HMODULE h = LoadLibraryW(n)) if (auto f = GetProcAddress(h, "XInputGetState")) return reinterpret_cast<GetStateFn>(f); return GetStateFn(nullptr); }();
    if (!fn) return false;
    static ULONGLONG next_probe = 0; static DWORD slot = 0; const ULONGLONG now = GetTickCount64();
    XS st{}; if (now < next_probe && slot == 0xFFFFFFFF) return false;
    for (DWORD i = 0; i < 4; i++) if (fn(i, &st) == 0) { slot = i; out.buttons = st.buttons; out.lx = st.lx; out.ly = st.ly; return true; }
    slot = 0xFFFFFFFF; next_probe = now + 1500; return false;   // no pad: look again every second or so (asking an empty slot is slow)
}
static void poll_pad(bool in_run) {
    static PadState prev; static ULONGLONG held_since[8] = {}, last_fire[8] = {}; static bool had = false;
    PadState s; if (!read_pad(s)) { if (had) { had = false; prev = PadState(); std::fprintf(stderr, "[input] gamepad disconnected\n"); } return; } if (!had) std::fprintf(stderr, "[input] gamepad connected\n"); had = true;
    static int said = 0; if (said < 40 && (s.buttons != prev.buttons)) { said++; std::fprintf(stderr, "[input] gamepad buttons 0x%04x stick %d,%d%s\n", s.buttons, s.lx, s.ly, in_run ? " (in a run)" : ""); }
    const ULONGLONG now = GetTickCount64();
    // the stick counts as one direction at a time, the one it leans furthest into: a left / right push that drifts a little upwards no longer jumps.
    // Vertical needs a firmer push (and clearly more than the sideways part) than horizontal.
    auto down = [](const PadState& p, int d) {
        const int ax = std::abs(int(p.lx)), ay = std::abs(int(p.ly));
        const bool horiz = ax > 16000 && ax * 10 >= ay * 8, vert = ay > 22000 && ay * 10 > ax * 14;
        switch (d) { case 0: return bool(p.buttons & 0x0004) || (horiz && p.lx < 0); case 1: return bool(p.buttons & 0x0008) || (horiz && p.lx > 0); case 2: return bool(p.buttons & 0x0001) || (vert && p.ly > 0); default: return bool(p.buttons & 0x0002) || (vert && p.ly < 0); } };
    static const int dirkind[4] = {100, 101, 102, 103};
    for (int d = 0; d < 4; d++) {
        const bool now_down = down(s, d), was = down(prev, d);
        if (now_down && !was) { push(dirkind[d]); held_since[d] = last_fire[d] = now; }
        else if (now_down && now - held_since[d] > 400 && now - last_fire[d] > 130 && !in_run) { push(dirkind[d]); last_fire[d] = now; }   // held keys repeat in menus; a run takes one move per press
    }
    auto pressed = [&](WORD b) { return (s.buttons & b) && !(prev.buttons & b); };
    if (pressed(0x1000)) push(in_run ? 105 : 104);                 // A
    if (pressed(0x2000) || pressed(0x0010)) push(110);             // B, Start
    if (pressed(0x4000)) push(in_run ? 109 : 115);                 // X
    if (pressed(0x8000)) push(108);                                // Y
    if (pressed(0x0100)) push(106);                                // LB
    if (pressed(0x0200)) push(107);                                // RB
    prev = s;
}
bool g_mouse_down = false; std::atomic<int> g_w{540}, g_h{960};   // g_w, g_h: the size the game draws at (input is mapped onto it)
HWND g_hwnd = nullptr, g_backdrop = nullptr; bool g_free = false, g_fullscreen = false; double g_ratio = 0.5625; float g_rs = 1.0f;   // g_ratio: width / height when the shape is locked
WINDOWPLACEMENT g_saved_place{}; std::atomic<int> g_cur_cw{0}, g_cur_ch{0}; std::atomic<int> g_want_w{0}, g_want_h{0}; std::atomic<ULONGLONG> g_want_tick{0};
DWORD windowed_style() { return WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_THICKFRAME | (g_free ? WS_MAXIMIZEBOX : 0); }   // a locked shape can be resized but not maximized
void game_size(int cw, int ch, int& gw, int& gh) {   // the window's client size -> what the game draws at (render quality multiplies it, within what a GPU can hold)
    float rs = g_rs; while (rs > 1.0f && (cw * rs > 4096.0f || ch * rs > 4096.0f)) rs -= 0.25f; rs = std::max(rs, 1.0f);
    gw = std::max(2, int(cw * rs + 0.5f)); gh = std::max(2, int(ch * rs + 0.5f));
}
void set_fullscreen(bool fs) {
    if (!g_hwnd || fs == g_fullscreen) return;
    if (fs) {
        g_saved_place.length = sizeof g_saved_place; GetWindowPlacement(g_hwnd, &g_saved_place);
        MONITORINFO mi{sizeof mi}; GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi);
        const RECT m = mi.rcMonitor; int w = m.right - m.left, h = m.bottom - m.top, x = m.left, y = m.top;
        if (!g_free) {   // a locked shape fills as much of the screen as it can, with black around it
            if (w > h * g_ratio) { int nw = int(h * g_ratio + 0.5); x += (w - nw) / 2; w = nw; } else { int nh = int(w / g_ratio + 0.5); y += (h - nh) / 2; h = nh; }
            if (g_backdrop) { SetWindowPos(g_backdrop, HWND_TOP, m.left, m.top, m.right - m.left, m.bottom - m.top, SWP_NOACTIVATE | SWP_SHOWWINDOW); }
        }
        g_fullscreen = true; ShowWindow(g_hwnd, SW_RESTORE);
        SetWindowLongPtrW(g_hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(g_hwnd, HWND_TOP, x, y, w, h, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    } else {
        g_fullscreen = false; if (g_backdrop) ShowWindow(g_backdrop, SW_HIDE);
        SetWindowLongPtrW(g_hwnd, GWL_STYLE, windowed_style() | WS_VISIBLE);
        if (g_saved_place.length) SetWindowPlacement(g_hwnd, &g_saved_place);
        SetWindowPos(g_hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    }
}
std::atomic<int> g_cursor_kind{2};   // the Windows pointer: 0 arrow, 1 hand (over a button), 2 busy (loading)
float g_ptr_x = 0, g_ptr_y = 0; bool g_ptr_dirty = false; double g_last_frame_ms = 0;   // how long the last game frame took
std::atomic<bool> g_shown{false}; std::atomic<double> g_fraction{0.0}; std::mutex g_status_mu; std::string g_status = "Starting";
std::string g_capture_dir; bool g_debug = false, g_debug_menu = false; std::atomic<long> g_frames_done{0};
gru_player::Splash g_splash; HWND g_vk_child = nullptr;
ULONGLONG g_started = 0;
void paint_splash(HDC dc, int w, int hgt) {
    gru_player::Bitmap canvas = gru_player::compose_splash_animated(g_splash, w, hgt, double(GetTickCount64() - g_started) / 1000.0);
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -hgt; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    SetDIBitsToDevice(dc, 0, 0, w, hgt, 0, 0, 0, hgt, canvas.bgra.data(), &bi, DIB_RGB_COLORS);
}
gru_player::LoadingScreen g_loading; double g_shown_progress = 0.0;
constexpr ULONGLONG kSplashMs = ULONGLONG(gru_player::kSplashSeconds * 1000.0);   // the Outfit7 launch screen's own length
void paint_loading(HWND h, HDC dc) {
    if (g_splash.ok && (!g_loading.ok || GetTickCount64() - g_started < kSplashMs)) { RECT q; GetClientRect(h, &q); paint_splash(dc, q.right, q.bottom); return; }
    if (g_loading.ok) {   // then the game's own loading screen, its bar following the real start-up progress
        RECT q; GetClientRect(h, &q); g_shown_progress += (double(gru::g_game_progress.load()) - g_shown_progress) * 0.25;   // the game says how far along it is, the same as on the phone
        gru_player::Bitmap b = gru_player::compose_loading(g_loading, q.right, q.bottom, g_shown_progress);
        BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = b.w; bi.bmiHeader.biHeight = -b.h; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        SetDIBitsToDevice(dc, 0, 0, b.w, b.h, 0, 0, 0, b.h, b.bgra.data(), &bi, DIB_RGB_COLORS);
        if (g_debug) {   // the game's own loading text style (white, bold, outlined in #143B66 3 dp wide) above the bar, saying what is going on
            const int pw = gru_player::loading_panel_width(b.w, b.h), px0 = (b.w - pw) / 2; const double dp = pw / 360.0; std::string s; { std::lock_guard<std::mutex> l(g_status_mu); s = g_status; }
            char line[200]; std::snprintf(line, sizeof line, "%s  %d%%", s.c_str(), int(gru::g_game_progress.load() * 100.0f + 0.5f)); std::wstring ws; for (const char* c = line; *c; c++) ws += wchar_t((unsigned char)*c);
            HFONT f = CreateFontW(-int(18 * dp + 0.5), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI"); HGDIOBJ old = SelectObject(dc, f); SetBkMode(dc, TRANSPARENT);
            const int bar_top = b.h - int(24 * dp + 0.5) - int(32 * dp + 0.5), gap = int(8 * dp + 0.5), ow = std::max(1, int(3 * dp + 0.5));
            RECT base{px0 + int(pw * 0.05), bar_top - gap - int(30 * dp), px0 + int(pw * 0.95), bar_top - gap};
            SetTextColor(dc, RGB(0x14, 0x3B, 0x66));
            for (int k = 0; k < 16; k++) { double a = k * 3.14159265 / 8; RECT r = base; OffsetRect(&r, int(std::lround(ow * std::cos(a))), int(std::lround(ow * std::sin(a)))); DrawTextW(dc, ws.c_str(), -1, &r, DT_CENTER | DT_BOTTOM | DT_WORDBREAK); }
            SetTextColor(dc, RGB(255, 255, 255)); DrawTextW(dc, ws.c_str(), -1, &base, DT_CENTER | DT_BOTTOM | DT_WORDBREAK);
            SelectObject(dc, old); DeleteObject(f); }
        return; }   // a plain dark screen with the game name, a status line and a progress bar
    RECT r; GetClientRect(h, &r); HBRUSH bg = CreateSolidBrush(RGB(0x1b, 0x1b, 0x1f)); FillRect(dc, &r, bg); DeleteObject(bg);
    int w = r.right, hgt = r.bottom; HFONT title = CreateFontW(-MulDiv(18, 96, 72), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    HFONT small = CreateFontW(-MulDiv(10, 96, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI"); SetBkMode(dc, TRANSPARENT);
    RECT t{0, hgt / 2 - 60, w, hgt / 2 - 20}; SelectObject(dc, title); SetTextColor(dc, RGB(0xec, 0xec, 0xf0)); DrawTextW(dc, L"Gold Run: Unleashed", -1, &t, DT_CENTER | DT_SINGLELINE);
    std::string s; { std::lock_guard<std::mutex> l(g_status_mu); s = g_status; } std::wstring ws(s.begin(), s.end());
    RECT st{0, hgt / 2 + 18, w, hgt / 2 + 44}; SelectObject(dc, small); SetTextColor(dc, RGB(0x9a, 0x9a, 0xa6)); DrawTextW(dc, ws.c_str(), -1, &st, DT_CENTER | DT_SINGLELINE);
    int bw = std::min(w - 80, 320), bx = (w - bw) / 2, by = hgt / 2; RECT track{bx, by, bx + bw, by + 6}; HBRUSH tb = CreateSolidBrush(RGB(0x35, 0x35, 0x3d)); FillRect(dc, &track, tb); DeleteObject(tb);
    double f = g_fraction; RECT fill{bx, by, bx + int(bw * f), by + 6};
    if (f >= 0.85) { int span = bw / 4, pos = int((GetTickCount() / 8) % (bw + span)) - span; fill = {bx + std::max(0, pos), by, bx + std::min(bw, pos + span), by + 6}; }   // unknown length: sweep
    HBRUSH fb = CreateSolidBrush(RGB(0x4c, 0x8d, 0xff)); if (fill.right > fill.left) FillRect(dc, &fill, fb); DeleteObject(fb);
    DeleteObject(title); DeleteObject(small);
}
LONG WINAPI crash(EXCEPTION_POINTERS* e) {
    HMODULE mod = nullptr; GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(e->ExceptionRecord->ExceptionAddress), &mod);
    wchar_t name[MAX_PATH] = L"?"; if (mod) GetModuleFileNameW(mod, name, MAX_PATH);
    std::fprintf(stderr, "CRASH: exception %08lx at %p (module %ls +%llx)\n", e->ExceptionRecord->ExceptionCode, e->ExceptionRecord->ExceptionAddress, name,
        static_cast<unsigned long long>(reinterpret_cast<char*>(e->ExceptionRecord->ExceptionAddress) - reinterpret_cast<char*>(mod)));
    std::fflush(stderr); return EXCEPTION_CONTINUE_SEARCH;
}
void log_stack(const char* why) {   // module + offset for each frame, so a crash can be found in the build without symbols
    void* frames[24]; const USHORT n = RtlCaptureStackBackTrace(0, 24, frames, nullptr);
    std::fprintf(stderr, "[crash] %s, call stack:\n", why);
    for (USHORT i = 0; i < n; i++) {
        HMODULE m = nullptr; wchar_t nm[MAX_PATH] = L"?";
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(frames[i]), &m) && m) GetModuleFileNameW(m, nm, MAX_PATH);
        const wchar_t* base = wcsrchr(nm, L'\\'); std::fprintf(stderr, "[crash]   %ls +%llx\n", base ? base + 1 : nm, static_cast<unsigned long long>(reinterpret_cast<char*>(frames[i]) - reinterpret_cast<char*>(m)));
    }
    std::fflush(stderr);
}
LONG WINAPI first_chance(EXCEPTION_POINTERS* e) {
    if (e->ExceptionRecord->ExceptionCode == 0x20474343) {   // a C++ exception is being thrown; the first few are written down with where they came from
        static std::atomic<int> seen{0}; if (seen.fetch_add(1) < 12) log_stack("a C++ exception was thrown");
        return EXCEPTION_CONTINUE_SEARCH;
    }   // the translated game code faults on purpose, so only faults inside real modules (the exe, the graphics driver, system DLLs) are written down
    const DWORD code = e->ExceptionRecord->ExceptionCode;
    if (code != 0xC0000005 && code != 0xC00000FD && code != 0xC0000409 && code != 0xC0000374 && code != 0xC000001D && code != 0xC0000094) return EXCEPTION_CONTINUE_SEARCH;
    HMODULE mod = nullptr; if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(e->ExceptionRecord->ExceptionAddress), &mod) || !mod) {
        if (code == 0xC0000005 && e->ExceptionRecord->NumberParameters > 1) {   // translated code touched memory the host refuses: write down which guest memory that was
            static std::atomic<int> seen{0};
            if (seen.fetch_add(1) < 8 && gru::Machine::current) {
                auto* m = gru::Machine::current; const void* addr = reinterpret_cast<void*>(e->ExceptionRecord->ExceptionInformation[1]); const std::string* sh = m->in_shim.load();
                std::fprintf(stderr, "[crash] translated code faulted: %s of host %p (%s); guest thread %d, host call in progress '%s'\n", e->ExceptionRecord->ExceptionInformation[0] ? "write" : "read", addr, m->mem().describe_host(addr).c_str(), m->cur_tid(), sh ? sh->c_str() : "-");
                MEMORY_BASIC_INFORMATION mbi{}; if (VirtualQuery(addr, &mbi, sizeof mbi)) std::fprintf(stderr, "[crash] that host page is %s (protect 0x%lx, type 0x%lx, allocation base %p)\n", mbi.State == MEM_COMMIT ? "committed" : mbi.State == MEM_RESERVE ? "reserved only" : "free", (unsigned long)mbi.Protect, (unsigned long)mbi.Type, mbi.AllocationBase);
                std::fflush(stderr); }
        }
        return EXCEPTION_CONTINUE_SEARCH; }
    wchar_t name[MAX_PATH] = L"?"; GetModuleFileNameW(mod, name, MAX_PATH);
    std::fprintf(stderr, "[crash] first-chance exception %08lx at %p in %ls +%llx (access %llu address %p)\n", code, e->ExceptionRecord->ExceptionAddress, name,
        static_cast<unsigned long long>(reinterpret_cast<char*>(e->ExceptionRecord->ExceptionAddress) - reinterpret_cast<char*>(mod)),
        e->ExceptionRecord->NumberParameters > 0 ? static_cast<unsigned long long>(e->ExceptionRecord->ExceptionInformation[0]) : 0ull, e->ExceptionRecord->NumberParameters > 1 ? reinterpret_cast<void*>(e->ExceptionRecord->ExceptionInformation[1]) : nullptr);
    std::fflush(stderr); return EXCEPTION_CONTINUE_SEARCH;
}
LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto pos = [&](float& x, float& y) { RECT r; GetClientRect(h, &r); x = float(GET_X_LPARAM(lp)) * g_w / std::max<LONG>(1, r.right); y = float(GET_Y_LPARAM(lp)) * g_h / std::max<LONG>(1, r.bottom); };
    float x, y;
    auto pointer = [] { const int k = g_cursor_kind; return k == 3 ? HCURSOR(nullptr) : LoadCursorW(nullptr, MAKEINTRESOURCEW(k == 1 ? 32649 : k == 2 ? 32650 : 32512)); };   // 3 = hidden   // IDC_HAND, IDC_APPSTARTING, IDC_ARROW
    switch (msg) {
        case WM_SETCURSOR: if (LOWORD(lp) == HTCLIENT) { SetCursor(pointer()); return TRUE; } break;
        case WM_APP + 7: { POINT pt; RECT cr; if (GetCursorPos(&pt) && ScreenToClient(h, &pt) && GetClientRect(h, &cr) && PtInRect(&cr, pt)) SetCursor(pointer()); return 0; }   // the main loop changed the pointer: apply it now, not at the next mouse move
        // A real mouse: the game gets hover, button and wheel events as a mouse (kinds 200..203), not as a finger.
        case WM_LBUTTONDOWN: SetCapture(h); g_mouse_down = true; pos(x, y); push(201, x, y); return 0;
        case WM_MOUSEMOVE: pos(x, y); push(200, x, y); return 0;
        case WM_LBUTTONUP: if (g_mouse_down) { g_mouse_down = false; ReleaseCapture(); pos(x, y); push(202, x, y); } return 0;
        case WM_MOUSEWHEEL: push(203, float(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA, 0); return 0;
        case WM_KEYDOWN: case WM_SYSKEYDOWN: {   // WASD and the arrow keys: left, right, up (jump), down (slide), sent straight to the game
            if (wp == VK_F4 && (GetKeyState(VK_MENU) & 0x8000)) return DefWindowProcW(h, msg, wp, lp);   // Alt+F4 closes the window
            if (g_debug_menu && gru::overlay::wants_text()) {   // typing an amount: the editing keys go to the menu (and may repeat)
                static const std::pair<WPARAM, gru::overlay::Key> edit[] = {{VK_BACK, gru::overlay::Key::Backspace}, {VK_DELETE, gru::overlay::Key::Delete}, {VK_LEFT, gru::overlay::Key::Left}, {VK_RIGHT, gru::overlay::Key::Right},
                    {VK_HOME, gru::overlay::Key::Home}, {VK_END, gru::overlay::Key::End}, {VK_RETURN, gru::overlay::Key::Enter}, {VK_TAB, gru::overlay::Key::Tab}};
                for (const auto& k : edit) if (wp == k.first && !(GetKeyState(VK_MENU) & 0x8000)) { gru::overlay::key(k.second); return 0; }
            }
            if (lp & (1 << 30)) return 0;   // ignore key repeat
            if (wp == VK_F1 && g_debug_menu) { if (g_shown) push(117); return 0; }
            if (wp == VK_F12) { push(111); return 0; }
            if (wp == VK_F9) { push(112); return 0; }
            if (wp == VK_F8) { push(113); return 0; }
            if (wp == VK_F7) { push(114); return 0; }
            if (wp == VK_F11 || (wp == VK_RETURN && (GetKeyState(VK_MENU) & 0x8000))) { set_fullscreen(!g_fullscreen); return 0; }
            if (wp == VK_ESCAPE) { push(110); return 0; }
            switch (wp) { case 'A': case VK_LEFT: push(100); break; case 'D': case VK_RIGHT: push(101); break; case 'W': case VK_UP: push(102); break; case VK_SPACE: push(105); break; case 'Q': push(106); break; case 'E': push(107); break; case 'H': push(108); break; case 'R': push(109); break; case 'B': push(115); break; case VK_RETURN: push(104); break; case 'S': case VK_DOWN: push(103); break; }
            return 0; }
        case WM_CHAR: push(120, float(wp)); return 0;   // for a text field; ignored otherwise
        case WM_GETMINMAXINFO: { auto* mm = reinterpret_cast<MINMAXINFO*>(lp); RECT fr{0, 0, 320, int(320 / (g_free ? 1.0 : g_ratio) * (g_free ? 0.5625 : 1.0))}; if (g_free) fr.bottom = 180; AdjustWindowRect(&fr, windowed_style(), FALSE); mm->ptMinTrackSize.x = fr.right - fr.left; mm->ptMinTrackSize.y = fr.bottom - fr.top; return 0; }
        case WM_SIZING: {   // a locked shape keeps its ratio while the edge is dragged
            if (g_free || g_fullscreen) break;
            RECT* r = reinterpret_cast<RECT*>(lp); RECT fr{0, 0, 0, 0}; AdjustWindowRect(&fr, windowed_style(), FALSE); const int fw = fr.right - fr.left, fh = fr.bottom - fr.top;
            int cw = (r->right - r->left) - fw, ch = (r->bottom - r->top) - fh;
            const bool horiz = wp == WMSZ_LEFT || wp == WMSZ_RIGHT, top = wp == WMSZ_TOP || wp == WMSZ_TOPLEFT || wp == WMSZ_TOPRIGHT, left = wp == WMSZ_LEFT || wp == WMSZ_TOPLEFT || wp == WMSZ_BOTTOMLEFT;
            if (wp == WMSZ_TOP || wp == WMSZ_BOTTOM) { cw = int(ch * g_ratio + 0.5); if (left) r->left = r->right - cw - fw; else r->right = r->left + cw + fw; }
            else { ch = int(cw / g_ratio + 0.5); if (top) r->top = r->bottom - ch - fh; else r->bottom = r->top + ch + fh; }
            (void)horiz; return TRUE;
        }
        case WM_SIZE: if (wp != SIZE_MINIMIZED) { int cw = LOWORD(lp), ch = HIWORD(lp); if (cw > 0 && ch > 0) { g_want_w = cw; g_want_h = ch; g_want_tick = GetTickCount64(); } } return 0;
        case WM_SETFOCUS: push(-2); return 0;
        case WM_KILLFOCUS: push(-1); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: if (!g_shown) { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); HDC mem = CreateCompatibleDC(dc); RECT r; GetClientRect(h, &r); HBITMAP bmp = CreateCompatibleBitmap(dc, r.right, r.bottom);
            HGDIOBJ old = SelectObject(mem, bmp); paint_loading(h, mem); BitBlt(dc, 0, 0, r.right, r.bottom, mem, 0, 0, SRCCOPY); SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem); EndPaint(h, &ps); return 0; } break;
        case WM_TIMER: if (!g_shown) InvalidateRect(h, nullptr, FALSE); return 0;
        case WM_CLOSE: g_quit = true; PostQuitMessage(0); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
#endif
}  // namespace

static bool g_fallback = false;   // the graphics API the user picked could not be used

static int g_down_x = 0, g_down_y = 0; static bool g_focused = true;
int main(int argc, char** argv) {
    Args a; if (!parse(argc, argv, a)) return 2;
    start_logging(a);
    // Native OpenGL needs a 4.3 core context. When the PC cannot give one the game starts on Direct3D 11 instead; the log says so, and so does the window title.
    std::string fallback_note;
    if (a.backend == "native-opengl") { std::string info; if (std::getenv("GRU_TEST_GL_FALLBACK")) info = "(test: GRU_TEST_GL_FALLBACK is set)"; else if (gru::native_gl_probe(info)) { std::fprintf(stderr, "[gru] native OpenGL: %s\n", info.c_str()); info.clear(); }
        if (!info.empty()) { fallback_note = info; a.backend = "d3d11"; } }
    std::fprintf(stderr, "Gold Run: Unleashed player, backend %s, window %dx%d\n", a.backend.c_str(), a.opt.width, a.opt.height);
    std::fprintf(stderr, "player built %s %s\n", __DATE__, __TIME__);
    if (!fallback_note.empty()) std::fprintf(stderr, "[gru] FALLBACK: OpenGL (native) was selected but is not available: %s. Running on Direct3D 11 (ANGLE) instead.\n", fallback_note.c_str());
    g_fallback = !fallback_note.empty();
    std::setvbuf(stderr, nullptr, _IONBF, 0);
#ifdef _WIN32
    SetUnhandledExceptionFilter(crash); AddVectoredExceptionHandler(1, first_chance);
    std::atexit([] { std::fprintf(stderr, "[gru] the process is exiting\n"); std::fflush(stderr); }); std::set_terminate([] { std::fprintf(stderr, "[crash] std::terminate called\n"); std::fflush(stderr); std::abort(); });
    SetErrorMode(SEM_FAILCRITICALERRORS);
#endif
    gru::set_graphics_backend(a.backend); gru::set_antialiasing(a.aa); gru::set_gl_debug(a.debug || std::getenv("GRU_GL_DEBUG"));
    g_fps = a.fps; gru::g_display_hz = std::max(60, a.fps);
    gru::set_vulkan_present(a.backend == "native-vulkan" ? (a.fps == 0 ? 2 : a.fps > 60 ? 1 : 0) : 0);   // above the display rate Vulkan must not wait for the display
    gru::g_prof.on = a.debug || std::getenv("GRU_PROF");   // debug mode explains its slow frames
    gru::gpu_time_start_os_counters();
#ifdef _WIN32
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSW wc{}; wc.lpfnWndProc = proc; wc.hInstance = inst; wc.lpszClassName = L"GoldRunUnleashedWindow"; wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));  wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)); RegisterClassW(&wc);
    // The game draws at render_scale times the window size (the art is made for about 1080 pixels wide, so a 540-pixel window needs 2x to stay sharp) and the surface is shrunk to the window.
    const int win_w = a.opt.width, win_h = a.opt.height; { float rs = std::min(std::max(a.render_scale, 1.0f), 4.0f); gru::set_vulkan_render_scale(a.backend == "native-vulkan" ? rs : 1.0f);   // Vulkan draws at rs times the window and shrinks it itself (vk_scale.cpp)
       a.opt.width = int(win_w * rs + 0.5f); a.opt.height = int(win_h * rs + 0.5f); gru::set_fixed_surface(rs > 1.0f);
      std::fprintf(stderr, "window %dx%d, rendering at %dx%d\n", win_w, win_h, a.opt.width, a.opt.height); }
    g_debug = a.debug; g_debug_menu = a.debug_menu;
    { std::string l = a.log; size_t sl = l.find_last_of("/\\"); g_capture_dir = (sl == std::string::npos ? std::string(".") : l.substr(0, sl)) + "/capture"; }
    g_splash = gru_player::load_splash(a.opt.apk_path); g_loading = gru_player::load_loading_screen(a.opt.apk_path, a.loading); g_started = GetTickCount64(); if (!g_splash.sound.empty()) gru::play_clip(g_splash.sound); std::fprintf(stderr, g_splash.ok ? "launch screen read from the APK\n" : "launch screen not available; using a plain one\n");
    g_free = a.free_window; g_ratio = double(win_w) / std::max(1, win_h); g_rs = win_w > 0 ? float(a.opt.width) / win_w : 1.0f;
    gru::overlay::set_render_scale(g_rs);
    RECT r{0, 0, win_w, win_h}; DWORD style = windowed_style(); AdjustWindowRect(&r, style, FALSE);
    HWND hwnd = CreateWindowW(wc.lpszClassName, g_fallback ? L"Gold Run: Unleashed (Direct3D 11 - OpenGL was not available)" : L"Gold Run: Unleashed", style, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
    if (!hwnd) return 1;
    g_hwnd = hwnd; g_saved_place.length = sizeof g_saved_place; GetWindowPlacement(hwnd, &g_saved_place);
    { WNDCLASSW bw{}; bw.lpfnWndProc = DefWindowProcW; bw.hInstance = inst; bw.lpszClassName = L"GoldRunUnleashedBackdrop"; bw.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)); RegisterClassW(&bw);
      g_backdrop = CreateWindowExW(WS_EX_NOACTIVATE, bw.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, inst, nullptr); }
    if (!a.icon.empty()) {   // the game's own icon, read from the player's APK by the launcher; wrapped as a PNG-in-ICO so Windows can use it directly
        std::ifstream f(a.icon, std::ios::binary); std::vector<unsigned char> png((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (gru_player::Bitmap b; png.size() > 12 && std::memcmp(png.data(), "RIFF", 4) == 0 && gru_player::load_picture(a.icon, b)) {   // Windows does not know WebP: the plain pixels instead, from the bottom up, and an empty mask
            BITMAPINFOHEADER h{}; h.biSize = sizeof h; h.biWidth = b.w; h.biHeight = b.h * 2; h.biPlanes = 1; h.biBitCount = 32; png.assign(sizeof h, 0); std::memcpy(png.data(), &h, sizeof h);
            for (int y = b.h; y--;) for (int x = 0; x < b.w; x++) { const uint8_t* p = &b.bgra[(size_t(y) * size_t(b.w) + size_t(x)) * 4]; for (int c = 0; c < 3; c++) png.push_back(p[3] ? uint8_t(std::min(255, p[c] * 255 / p[3])) : 0); png.push_back(p[3]); }
            png.insert(png.end(), size_t((b.w + 31) / 32 * 4) * size_t(b.h), 0); }
        if (png.size() > 24) for (int sz : {32, 16}) {
            HICON ic = CreateIconFromResourceEx(png.data(), DWORD(png.size()), TRUE, 0x00030000, sz, sz, LR_DEFAULTCOLOR);
            if (ic) SendMessageW(hwnd, WM_SETICON, sz == 32 ? ICON_BIG : ICON_SMALL, reinterpret_cast<LPARAM>(ic));
        }
    }
    ShowWindow(hwnd, SW_SHOW); UpdateWindow(hwnd); if (a.window_mode != "windowed") set_fullscreen(true);
    { RECT c0; GetClientRect(hwnd, &c0); g_cur_cw = c0.right; g_cur_ch = c0.bottom; int gw, gh; game_size(c0.right, c0.bottom, gw, gh); a.opt.width = gw; a.opt.height = gh; g_w = gw; g_h = gh; }   // the game starts at the size the window really has
    start_console(a); SetForegroundWindow(hwnd);
    gru::set_native_window(hwnd, a.opt.width, a.opt.height); UpdateWindow(hwnd); SetTimer(hwnd, 1, 33, nullptr);
    if (a.backend == "native-vulkan") {   // Vulkan presents into a child window of its own, kept hidden until the game has something to show, so the launcher's loading screen is not painted over by black frames
        WNDCLASSW cw{}; cw.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT { return m == WM_NCHITTEST ? HTTRANSPARENT : DefWindowProcW(h, m, w, l); };
        cw.hInstance = inst; cw.lpszClassName = L"GoldRunUnleashedSurface"; cw.hbrBackground = nullptr; RegisterClassW(&cw);
        RECT cr; GetClientRect(hwnd, &cr);
        g_vk_child = CreateWindowExW(0, cw.lpszClassName, L"", WS_CHILD | WS_DISABLED | WS_CLIPSIBLINGS, 0, 0, cr.right, cr.bottom, hwnd, nullptr, inst, nullptr);
        gru::set_vulkan_window(g_vk_child, cr.right, cr.bottom);
    }
    gru::g_on_present = [](int, int) { if (gru::g_content_seen && gru::g_loading_hidden && gru::g_ui_settled) { if (!g_shown && g_vk_child) ShowWindow(g_vk_child, SW_SHOWNA); g_shown = true; } };   // keep the loading screen until the game draws something other than black
    a.opt.on_step = [](const std::string& s, double f) { { std::lock_guard<std::mutex> l(g_status_mu); g_status = s; } g_fraction = f; };
#endif
    if (a.audio) if (auto sink = gru::make_device_sink()) gru::set_audio_sink(sink); else std::fprintf(stderr, "no audio output device; running silent\n");
#ifdef _WIN32
    // The game runs on its own thread so the window stays responsive while it loads (the first start takes a while).
    std::thread game([&] {
        gru::g_offers.ask = [](const std::string& title, const std::string& question) {
            auto wide = [](const std::string& s) { std::wstring w(size_t(MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), nullptr, 0)), L'\0'); MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), w.data(), int(w.size())); return w; };
            g_asking = true; const bool yes = MessageBoxW(g_hwnd, wide(question).c_str(), wide(title).c_str(), MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND) == IDYES; g_asking = false; return yes; };
        gru::g_open_link = [](const std::string& url) {
            const std::wstring address(url.begin(), url.end());   // plain ASCII, checked where it comes from
            g_asking = true; const bool yes = MessageBoxW(g_hwnd, (L"Open this link in your browser?\n\n" + address).c_str(), L"Open link", MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND) == IDYES; g_asking = false;
            if (yes) ShellExecuteW(nullptr, L"open", address.c_str(), nullptr, nullptr, SW_SHOWNORMAL); };
        gru::Session session; std::string err;
        if (!session.start(a.opt, err)) { std::fprintf(stderr, "could not start the game: %s\n", err.c_str()); g_failed = true; g_quit = true; return; }
        session.set_fatal_error_callback([](const std::string& message) {
#ifdef _WIN32
            static std::string last; if (message == last || g_quit) return; last = message;   // the same error again is only logged
            std::wstring what(size_t(MultiByteToWideChar(CP_UTF8, 0, message.c_str(), int(message.size()), nullptr, 0)), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, message.c_str(), int(message.size()), what.data(), int(what.size()));
            if (what.size() > 600) what = what.substr(0, 600) + L"...";
            const std::wstring body = L"The game hit an error:\n\n" + what + L"\n\nKeep playing? Something may look or behave wrong until you restart.\n\nYes: keep playing\nNo: close the game\n\nDetails are in logs\\player.log.";
            g_asking = true;
            const int choice = MessageBoxW(g_hwnd, body.c_str(), L"Gold Run: Unleashed", MB_YESNO | MB_ICONERROR | MB_SETFOREGROUND);
            g_asking = false;
            if (choice == IDNO) { std::fprintf(stderr, "[gru] closing after the error, as chosen\n"); if (g_hwnd) PostMessageW(g_hwnd, WM_CLOSE, 0, 0); else g_quit = true; }
#else
            (void)message;
#endif
        });
        session.set_quit_callback([] { std::fprintf(stderr, "[gru] the game asked to quit\n"); if (g_hwnd) PostMessageW(g_hwnd, WM_CLOSE, 0, 0); else g_quit = true; });   // its own exit confirmation (Esc on the home screen)
        if (const char* pf = std::getenv("GRU_PROFILE")) { const int secs = std::max(1, std::atoi(pf)); session.machine().report_idle = true; std::thread([&session, secs] { int n = 0; for (;;) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); session.machine().request_sample(); if (++n % (secs * 50) == 0) session.machine().request_sample_print();
            if (n % 50 == 0) { auto& m = session.machine(); const std::string* name = m.in_shim.load(std::memory_order_acquire); const int64_t since = m.in_shim_since.load(); const int th = m.in_shim_thread.load();
                const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
                if (name && now - since > 2000) std::fprintf(stderr, "[gru] the game has been inside the host call '%s' (thread %d) for %lld s\n", name->c_str(), th, (long long)((now - since) / 1000)); } } }).detach(); }   // development aid: sample where the game spends its time, print the table every N seconds
        if (const char* wd = std::getenv("GRU_WATCHDOG")) { const int secs = std::max(1, std::atoi(wd)); std::thread([&session, secs] { for (;;) { std::this_thread::sleep_for(std::chrono::seconds(secs)); session.machine().request_dump(); } }).detach(); }   // development aid: every N seconds, say where each guest thread is
        std::fprintf(stderr, "game started\n");
        struct Joiner { std::thread t; ~Joiner() { if (t.joinable()) t.join(); } } hang_watch;   // if no frame finishes for a while, the log says where the game is stuck
        hang_watch.t = std::thread([&session] {
            long last = -1; int still = 0, dumps = 0;
            while (!g_quit) {
                for (int k = 0; k < 10 && !g_quit; k++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
                const long now_frames = g_frames_done; if (now_frames != last || g_asking) { last = now_frames; still = 0; continue; }
                if (++still < 10) continue;   // ten seconds without a finished frame
                auto& m = session.machine(); const std::string* name = m.in_shim.load(std::memory_order_acquire);
                const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
                if (name) std::fprintf(stderr, "[hang] no frame has finished for %d s; the game is inside the host call '%s' (thread %d) for %lld s\n", still, name->c_str(), m.in_shim_thread.load(), (long long)((now - m.in_shim_since.load()) / 1000));
                else std::fprintf(stderr, "[hang] no frame has finished for %d s; the game is running its own code\n", still);
                if (dumps < 6) { dumps++; m.request_dump(); }
                if (still == 13) m.print_threads_unsafe();
            }
        });
        auto next = Clock::now(); auto t0 = next; long frames = 0, hidden_at = -1; long long work_us = 0, wait_us = 0;
        while (!g_quit) {
            if (frames % 300 == 0) { std::fprintf(stderr, "frame %ld after %lld s, per frame: game %.1f ms, wait %.1f ms\n", frames, static_cast<long long>(std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - t0).count()), work_us / 300000.0, wait_us / 300000.0); work_us = wait_us = 0; }
            frames++; g_frames_done = frames;
            if (const int ww = g_want_w, wh = g_want_h; ww > 0 && (ww != g_cur_cw || wh != g_cur_ch) && GetTickCount64() - g_want_tick >= 150) {   // the window changed size and has stopped changing: the game follows
                int gw, gh; game_size(ww, wh, gw, gh); g_cur_cw = ww; g_cur_ch = wh;
                if (g_vk_child) SetWindowPos(g_vk_child, nullptr, 0, 0, ww, wh, SWP_NOZORDER | SWP_NOACTIVATE);
                g_w = gw; g_h = gh; session.resize(gw, gh);
            }
            if (g_focused) poll_pad(session.in_run() && !session.run_paused());
            std::vector<Input> in; { std::lock_guard<std::mutex> l(g_mu); in.swap(g_inputs); }
            auto running = [&] { return session.in_run() && !session.run_paused(); };   // a paused run is a menu: the keys then navigate it
            if (g_debug_menu) menu_input(in, running, [&] { session.toggle_pause(); });
            for (auto& e : in) { if (e.kind == -2 || e.kind == -1) std::fprintf(stderr, "[window] focus %s at frame %ld\n", e.kind == -2 ? "gained" : "lost", frames); if (e.kind == -2) { g_focused = true; session.set_focus(true); } else if (e.kind == -1) { g_focused = false; session.set_focus(false); } else if (e.kind == 120) session.type(uint32_t(e.x)); else if (e.kind >= 100 && e.kind <= 110 && session.typing()) {} else if (e.kind == 110) session.escape(); else if (e.kind == 115) session.garage_action(); else if (e.kind == 112 && g_debug) session.ui_probe(); else if (e.kind == 113 && g_debug) session.input_probe(); else if (e.kind == 114 && g_debug) session.garage_probe(); else if (e.kind == 111 && g_debug) { char ts[40]; std::time_t t = std::time(nullptr); std::strftime(ts, sizeof ts, "%Y-%m-%d_%H-%M-%S", std::localtime(&t)); gru::request_capture(300, g_capture_dir + "/" + ts); } else if (e.kind >= 200) {   // mouse
                static float mx = 0, my = 0; static bool left = false, down_in_run = false; static int said = 0;
                if (e.kind == 200) { g_ptr_x = e.x; g_ptr_y = e.y; g_ptr_dirty = true; if (e.x != mx || e.y != my) session.clear_highlight(); mx = e.x; my = e.y; if (!left && !running()) session.mouse(gru::kActionHoverMove, mx, my, 0); }   // a held-button drag is never sent, and the release lands where the press did: the game can never see a swipe
                else if (e.kind == 201) { mx = e.x; my = e.y; left = true; g_down_x = int(mx); g_down_y = int(my); down_in_run = running() && !session.ui_button_at(mx / std::max(1.f, float(g_w)), my / std::max(1.f, float(g_h))); { static int n = 0; if (n++ < 200) std::fprintf(stderr, "[input] click at %.0f,%.0f%s\n", mx, my, down_in_run ? " (in a run, not on a button: only hits the robber)" : ""); } session.clear_highlight();
                    if (down_in_run) { session.nav_command(9); }   // in a run the game gets no mouse at all, so nothing can read it as a swipe or a steer; a click hits the robber, like R
                    else if (session.exit_dialog_click(mx / std::max(1.f, float(g_w)), my / std::max(1.f, float(g_h)))) { down_in_run = true; }   // pressed as a controller would; the up event is swallowed too
                    else { session.mouse(gru::kActionHoverMove, mx, my, 0); session.mouse(gru::kActionDown, mx, my, 1); session.mouse(gru::kActionButtonPress, mx, my, 1, 1); } }
                else if (e.kind == 202) { mx = e.x; my = e.y; left = false; if (!down_in_run) { session.mouse(gru::kActionButtonRelease, g_down_x, g_down_y, 0, 1); session.mouse(gru::kActionUp, g_down_x, g_down_y, 0); } }
                else if (e.kind == 203) { session.clear_highlight(); static const float wheel = [] { const char* v = std::getenv("GRU_WHEEL_SCALE"); float f = v ? float(std::atof(v)) : 120.f; return f > 0 ? f : 120.f; }(); const float sens = session.scroll_sensitivity_at(mx / std::max(1.f, float(g_w)), my / std::max(1.f, float(g_h))); session.mouse(gru::kActionScroll, mx, my, 0, 0, e.x * wheel / std::max(1.f, sens), 0); if (said < 8) { said++; std::fprintf(stderr, "[input] mouse wheel %.1f at %.0f,%.0f\n", e.x, mx, my); } }
            } else if (e.kind >= 100) { static const int nav[] = {3, 4, 1, 2, 5, 5}; if (e.kind >= 106 && e.kind <= 109) { static const int extra[] = {10, 7, 8, 9}; session.nav_command(extra[e.kind - 106]); } else if (e.kind < 106) { if (e.kind < 104 && running()) session.move_character(e.kind - 100); else if (e.kind == 105 && running()) session.move_character(2); else if (e.kind != 104 || !running()) { if (e.kind == 104 && session.exit_dialog_submit()) {} else session.nav_command(nav[e.kind - 100]); } } } else { if (e.kind == gru::kActionDown) session.clear_highlight(); session.touch(e.kind, 0, e.x, e.y); } }
            if (g_debug_menu) {   // what the debug menu asked for, and the balances it shows
                const auto changes = gru::overlay::changes();
                for (const auto& c : changes) { backup_before_cheats(a); if (!session.cheat(c.item, c.amount, c.set)) std::fprintf(stderr, "[cheat] could not change %s\n", gru::kCheatItems[size_t(c.item)].name); }
                if (!changes.empty() || (gru::overlay::open() && frames % 30 == 1)) gru::overlay::show(session.cheat_values());
                const auto gifts = gru::overlay::gifts();
                for (const auto& g : gifts) { backup_before_cheats(a); session.give_item(g.kind, g.id); }
                static bool items_shown = false;   // the lists are read when the menu opens and after a gift, not all the time
                if (!gru::overlay::open()) items_shown = false;
                else if (!gifts.empty() || (!items_shown && frames % 30 == 1)) { const auto items = session.item_state(); items_shown = !items[0].empty(); gru::overlay::show_items(items); }
                for (const auto& s : gru::overlay::summons()) if (!session.summon(s.what, s.world)) std::fprintf(stderr, "[summon] not possible right now\n");
                if (gru::overlay::open() && frames % 30 == 1) gru::overlay::show_summon(session.summon_state());
                if (frames % 10 == 0) session.summon_tick();
            }
            {   // the Windows pointer follows what is under it: a hand over a button, busy while the game loads
                // Where the buttons are is looked up in the game a few times a second at most, only when the mouse has moved, never while a screen is changing
                // (a moment after any click or key) and never right after a slow frame. Moving the mouse only tests the last look-up.
                static ULONGLONG busy_until = 0, last_look = 0; static bool recheck = false, have = false, hidden = false; const ULONGLONG now = GetTickCount64();
                int kind = g_cursor_kind; bool changed = false;
                for (auto& e : in) { if (e.kind >= 100 && e.kind < 200) hidden = true; else if (e.kind >= 200 && e.kind <= 203) { if (hidden) recheck = true; hidden = false; } }   // the pointer gets out of the way while keys or a pad are used, and returns when the mouse moves
                for (auto& e : in) if ((e.kind >= 100 && e.kind < 200) || e.kind == 201 || e.kind == 202 || e.kind == 110 || e.kind == 115) { busy_until = now + 450; recheck = true; have = false; session.clear_hover(); changed = true; }
                if (!g_shown) kind = 2;
                else if (hidden) kind = 3;
                else if (g_focused) {
                    if (now >= busy_until && now - last_look >= 300 && (g_ptr_dirty || recheck || kind == 2) && g_last_frame_ms < 40.0) { session.refresh_hover(); last_look = now; recheck = false; have = true; changed = true; }
                    if (changed || g_ptr_dirty) { kind = have && session.hover_at(g_ptr_x / std::max(1.f, float(g_w)), g_ptr_y / std::max(1.f, float(g_h))) ? 1 : 0; if (have) g_ptr_dirty = false; }
                }
                if (g_shown && gru::overlay::over(g_menu_x, g_menu_y)) kind = 0;   // an arrow over the debug menu
                if (kind != g_cursor_kind) { g_cursor_kind = kind; if (g_hwnd) PostMessageW(g_hwnd, WM_APP + 7, 0, 0); }
            }
            // The engine picks texture quality when it starts and sizes some UI from it. Once the game has hidden its loading screen, texture reduction is kept off,
            // and the game stays hidden for a moment longer so the UI is laid out at full size before the player sees it.
            if (gru::g_loading_hidden && hidden_at < 0) { hidden_at = frames; if (a.widescreen) { session.widescreen(true); session.widescreen_patches(a.widescreen_patches); } }
            if (hidden_at >= 0 && a.widescreen_patches && (frames % 30 == 0 || (gru::g_patch_soon > 0 && gru::g_patch_soon-- % 4 == 0))) session.patch_tick();
            if (hidden_at >= 0 && a.widescreen_patches && gru::g_screen_soon > 0 && gru::g_screen_soon-- % 4 == 0) session.event_screens_tick();
            if (hidden_at >= 0 && a.widescreen_patches && (frames % 6 == 3 || session.slots_closed())) session.slots_tick();
            if (hidden_at >= 0) { if (frames - hidden_at < 600 ? frames % 2 == 0 : frames % 20 == 0) session.quality(true); if (frames - hidden_at >= 45) gru::g_ui_settled = true; }
            if (hidden_at >= 0 && frames % 20 == 0) session.frame_rate(a.fps);   // the game sets its own limit (60) and may do so again
            if (hidden_at >= 0) session.safer_area_kick();   // the game checks its screen layout on a slow timer here, so new screens would start small for a couple of seconds
            static const bool probe = std::getenv("GRU_PROBE") != nullptr;
            if (a.debug && !probe && frames % 300 == 0 && gru::g_content_seen) session.time_probe();   // debug mode: the game's own clock against real time (slow motion shows here)
            if (probe && frames % 60 == 0 && gru::g_content_seen) { session.time_probe(); if (frames % 180 == 0) session.canvas_probe(); }
            { const auto f0 = Clock::now(); session.highlight_tick(); session.frame(); const auto f1 = Clock::now();
              if (f1 - f0 < std::chrono::milliseconds(4)) session.yield_to_background(); pace(next); const auto f2 = Clock::now(); g_last_frame_ms = std::chrono::duration_cast<std::chrono::microseconds>(f1 - f0).count() / 1000.0; work_us += std::chrono::duration_cast<std::chrono::microseconds>(f1 - f0).count(); wait_us += std::chrono::duration_cast<std::chrono::microseconds>(f2 - f1).count(); }
        }
        std::thread([] { std::this_thread::sleep_for(std::chrono::seconds(4)); std::fprintf(stderr, "[gru] closing took too long; ending now\n"); std::fflush(stderr); std::_Exit(0); }).detach();   // never leave the program running unseen
        session.close();
    });
    for (MSG msg; !g_quit;) {
        if (!GetMessageW(&msg, nullptr, 0, 0)) { g_quit = true; break; }
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    g_quit = true; game.join(); DestroyWindow(hwnd);
    if (g_failed) MessageBoxW(nullptr, L"The game could not start. Details are in logs\\player.log.", L"Gold Run: Unleashed", MB_ICONERROR);
#else
    if (a.backend == "native-vulkan") { const float rs = std::min(std::max(a.render_scale, 1.0f), 4.0f); gru::set_vulkan_render_scale(rs); a.opt.width = int(a.opt.width * rs + 0.5f); a.opt.height = int(a.opt.height * rs + 0.5f); }   // same as the Windows window code above
    gru::overlay::set_render_scale(std::min(std::max(a.render_scale, 1.0f), 4.0f));
    gru::Session session; std::string err;
    if (!session.start(a.opt, err)) { std::fprintf(stderr, "could not start the game: %s\n", err.c_str()); return 1; }
    auto next = Clock::now();
    if (const char* wd = std::getenv("GRU_WATCHDOG")) { const int secs = std::max(1, std::atoi(wd)); std::thread([&session, secs] { for (;;) { std::this_thread::sleep_for(std::chrono::seconds(secs)); session.machine().request_dump(); } }).detach(); }   // development aid: every N seconds, say where each guest thread is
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
    // --script "frame:tap:x:y,frame:key:androidKeycode,frame:click:x:y,frame:hover:x:y": scripted input for tests (keys are held 3 frames, taps and clicks 4)
    struct Step { int frame; std::string what; float x, y; int code; }; std::vector<Step> steps;
    for (size_t p = 0; p < a.script.size();) { size_t e = a.script.find(',', p); if (e == std::string::npos) e = a.script.size(); std::string t = a.script.substr(p, e - p); p = e + 1;
        Step s{}; char w[16] = ""; if (std::sscanf(t.c_str(), "%d:%15[a-z]:%f:%f", &s.frame, w, &s.x, &s.y) >= 3) { s.what = w; s.code = int(s.x); steps.push_back(s); } }
    static std::atomic<int> hl_frame{0};
    std::thread([&session] { int last = -1, still = 0; for (;;) { std::this_thread::sleep_for(std::chrono::seconds(1)); int f = hl_frame; if (f != last) { last = f; still = 0; continue; } if (++still == 25 || still == 50) { std::fprintf(stderr, "[hang] headless: no frame has finished for %d s\n", still); session.machine().print_threads_unsafe(); session.machine().request_dump(); } } }).detach();
    for (int i = 0; i < (a.headless_frames ? a.headless_frames : 600); i++) {
        hl_frame = i;
        if (a.widescreen && i == 450) { session.widescreen(true); session.widescreen_patches(a.widescreen_patches); }
        if (a.widescreen_patches && i > 450 && (i % 30 == 0 || (gru::g_patch_soon > 0 && gru::g_patch_soon-- % 4 == 0))) session.patch_tick();
        if (i > 450 && a.widescreen_patches && gru::g_screen_soon > 0 && gru::g_screen_soon-- % 4 == 0) session.event_screens_tick();
        if (a.widescreen_patches && i > 450 && (i % 6 == 3 || session.slots_closed())) session.slots_tick();
        if (i >= 450 && i % 20 == 0) session.frame_rate(a.fps);
        { const auto asked = gru::overlay::changes(); for (const auto& c : asked) std::fprintf(stderr, "[cheat] menu asked %d %lld %d -> %d\n", c.item, c.amount, int(c.set), session.cheat(c.item, c.amount, c.set));
          if (!asked.empty() || (gru::overlay::open() && i % 30 == 1)) gru::overlay::show(session.cheat_values()); }
        { const auto gifts = gru::overlay::gifts(); for (const auto& g : gifts) session.give_item(g.kind, g.id);
          if (!gifts.empty() || (gru::overlay::open() && i % 30 == 1)) { const auto items = session.item_state(); for (size_t k = 0; k < items.size(); k++) { int have = 0; for (const auto& it : items[k]) have += it.owned; std::fprintf(stderr, "[items] %s: %d of %zu\n", gru::kItemKindNames[k], have, items[k].size()); } gru::overlay::show_items(items); } }
        for (const auto& s2 : gru::overlay::summons()) std::fprintf(stderr, "[summon] menu asked %d %d -> %d\n", int(s2.what), s2.world, session.summon(s2.what, s2.world));
        if (gru::overlay::open() && i % 30 == 1) gru::overlay::show_summon(session.summon_state());
        if (i % 10 == 0) session.summon_tick();
        for (auto& st : steps) {
            if (st.what == "tap") { if (i == st.frame) session.touch(gru::kActionDown, 0, st.x, st.y); if (i == st.frame + 4) session.touch(gru::kActionUp, 0, st.x, st.y); }
            else if (st.what == "swipe") {   // code: 0 left, 1 right, 2 up, 3 down
                static const float dx[] = {-1, 1, 0, 0}, dy[] = {0, 0, -1, 1}; int k = i - st.frame; if (k >= 0 && k <= 5) { float t = k <= 4 ? k * 0.25f : 1.0f, d = a.opt.height * 0.18f;
                    session.touch(k == 0 ? gru::kActionDown : k == 5 ? gru::kActionUp : gru::kActionMove, 1, a.opt.width * 0.5f + dx[st.code & 3] * d * t, a.opt.height * 0.55f + dy[st.code & 3] * d * t); } }
            else if (st.what == "wide") { if (i == st.frame) { session.wide_probe(); session.widescreen(st.code != 0); session.wide_probe(); } }
            else if (st.what == "resize") { if (i == st.frame) session.resize(int(st.x), int(st.y)); }
            else if (st.what == "cheat") { if (i == st.frame) { std::fprintf(stderr, "[cheat] asked %d %d -> %d\n", st.code, int(st.y), session.cheat(st.code, (long long)st.y, false)); } if (i == st.frame + 2) { const auto v = session.cheat_values(); for (size_t k = 0; k < v.size(); k++) std::fprintf(stderr, "[cheat] %s = %lld\n", gru::kCheatItems[k].name, v[k]); } }
            else if (st.what == "menu") { if (i == st.frame) gru::overlay::set_open(st.code != 0); }
            else if (st.what == "ui") {   // a click on the debug menu
                if (i == st.frame) gru::overlay::mouse_move(st.x, st.y); if (i == st.frame + 2) gru::overlay::mouse_button(true); if (i == st.frame + 4) gru::overlay::mouse_button(false); }
            else if (st.what == "uikey") { if (i == st.frame) gru::overlay::key(gru::overlay::Key(st.code)); }
            else if (st.what == "uitype") { if (i == st.frame) gru::overlay::character(uint32_t(st.code)); }
            else if (st.what == "quality") { if (i == st.frame) session.quality(st.code != 0); }
            else if (st.what == "capture") { if (i == st.frame) gru::request_capture(st.code ? st.code : 30, "/tmp/capture_test"); }
            else if (st.what == "move") { if (i == st.frame) std::fprintf(stderr, "[move %d] -> %d\n", st.code, session.move_character(st.code)); }
            else if (st.what == "pause") { if (i == st.frame) std::fprintf(stderr, "[pause] toggle -> %d\n", session.toggle_pause()); }
            else if (st.what == "nav") { if (i == st.frame) session.nav_command(st.code); }   // code: 1 up, 2 down, 3 left, 4 right, 5 confirm
            else if (st.what == "type") { if (i == st.frame) session.type(uint32_t(st.code)); }
            else if (st.what == "pad") { if (i == st.frame) session.key(st.code, true, 0, 0, true); if (i == st.frame + 3) session.key(st.code, false, 0, 0, true); }
            else if (st.what == "key") { if (i == st.frame) session.key(st.code, true); if (i == st.frame + 3) session.key(st.code, false); }
            else if (st.what == "hover") { if (i == st.frame) session.mouse(gru::kActionHoverMove, st.x, st.y, 0); }
            else if (st.what == "click") {
                if (i == st.frame) session.mouse(gru::kActionHoverMove, st.x, st.y, 0);
                if (i == st.frame + 1) { session.mouse(gru::kActionDown, st.x, st.y, 1); session.mouse(gru::kActionButtonPress, st.x, st.y, 1, 1); }
                if (i == st.frame + 5) { session.mouse(gru::kActionButtonRelease, st.x, st.y, 0, 1); session.mouse(gru::kActionUp, st.x, st.y, 0); }
            }
        }
        if (i == a.tap_at) session.touch(gru::kActionDown, 0, a.tap_x, a.tap_y);
        if (i == a.tap_at + 4) session.touch(gru::kActionUp, 0, a.tap_x, a.tap_y);
        if (std::getenv("GRU_PROBE") && i % 60 == 0 && gru::g_content_seen) { session.time_probe(); if (i % 180 == 0) session.canvas_probe(); }
        { static long hid = -1; if (gru::g_loading_hidden && hid < 0) hid = i; if (hid >= 0) session.safer_area_kick();
        if (std::getenv("GRU_PROBE") && hid >= 0 && i - hid < 45 && (i - hid) % 3 == 0) session.canvas_probe(); }
        gru::g_ui_settled = true; if (std::getenv("GRU_QUALITY_GUARD") && gru::g_loading_hidden && (i < 600 ? i % 2 == 0 : i % 20 == 0)) session.quality(true);
        { const auto f0 = Clock::now(); session.highlight_tick(); session.frame(); if (Clock::now() - f0 < std::chrono::milliseconds(4)) session.yield_to_background(); } pace(next);
        if (std::getenv("GRU_JAVALOG") && i + 1 == (a.headless_frames ? a.headless_frames : 600)) session.print_java_calls(std::getenv("GRU_JAVALOG"));
        if (!a.il2cpp_eval.empty() && (i == 400 || i == 401)) {   // development aid: "Namespace.Class:static|method|method..." walks a chain of calls and prints the class of each result
            gru::Il2cppBridge br(session.machine()); std::string e = a.il2cpp_eval; size_t c = e.find(':'), bar = e.find('|', c); std::string full = e.substr(0, c); size_t dot = full.rfind('.');
            uint64_t o = br.call_static(full.substr(0, dot), full.substr(dot + 1), e.substr(c + 1, bar == std::string::npos ? std::string::npos : bar - c - 1));
            std::fprintf(stderr, "[eval] static -> %s (0x%llx)\n", br.class_name(o).c_str(), (unsigned long long)o);
            while (bar != std::string::npos && o) { size_t nb = e.find('|', bar + 1); std::string m = e.substr(bar + 1, nb == std::string::npos ? std::string::npos : nb - bar - 1); bar = nb; bool f = false; o = br.call_method(o, m, {}, &f); std::fprintf(stderr, "[eval] %s%s -> %s (0x%llx)\n", m.c_str(), f ? "" : " (not found)", br.class_name(o).c_str(), (unsigned long long)o); }
        }
        if (!a.il2cpp_find.empty() && i == 120) {   // development aid: list managed methods by name (NAME or NAME@CLASS)
            gru::Il2cppBridge br(session.machine()); std::string n = a.il2cpp_find, c; if (auto at = n.find('@'); at != std::string::npos) { c = n.substr(at + 1); n = n.substr(0, at); }
            std::fprintf(stderr, "il2cpp bridge %s\n", br.ok() ? "ready" : "unavailable");
            for (auto& r : br.find(n, c)) std::fprintf(stderr, "[il2cpp] %s.%s::%s(%d)%s\n", r.ns.c_str(), r.cls.c_str(), r.name.c_str(), r.params, r.is_static ? " static" : "");
        }
    }
    session.close();
#endif
    return 0;
}
