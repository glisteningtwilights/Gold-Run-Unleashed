// The launcher window: install your APK, change graphics settings, see your mods, press Play. Plain Win32 controls so it looks like any Windows app.
#include "installer.h"
#include "mods_list.h"
#include "settings.h"
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <atomic>
#include <thread>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include <stb_image.h>

using namespace gru_launcher;

namespace {
enum Id { kInstall = 100, kPlay, kApi, kRatio, kMode, kScale, kVsync, kDiscord, kPurchases, kAds, kImportMod, kOpenFolder, kStatus, kProgress, kModList };
constexpr UINT WM_INSTALL_DONE = WM_APP + 1, WM_INSTALL_PROGRESS = WM_APP + 2;

Layout g_layout; Graphics g_gfx; LauncherSettings g_set;
HWND g_win, g_status, g_progress, g_play, g_install, g_mods; HFONT g_font;
std::vector<unsigned char> g_banner; int g_bw = 0, g_bh = 0;
std::atomic<bool> g_busy{false}; std::string g_install_error;

std::wstring widen(const std::string& s) { if (s.empty()) return L""; int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0); std::wstring w(n - 1, 0); MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n); return w; }
std::string narrow(const std::wstring& w) { if (w.empty()) return ""; int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr); std::string s(n - 1, 0); WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr); return s; }

HWND make(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id) {
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, g_win, reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(c, WM_SETFONT, WPARAM(g_font), TRUE); return c;
}
HWND label(const wchar_t* text, int x, int y, int w) { return make(L"STATIC", text, 0, x, y + 3, w, 18, 0); }
HWND combo(int id, int x, int y, int w, std::initializer_list<const wchar_t*> items, int sel) {
    HWND c = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, x, y, w, 200, id);
    for (auto* i : items) SendMessageW(c, CB_ADDSTRING, 0, LPARAM(i));
    SendMessageW(c, CB_SETCURSEL, sel, 0); return c;
}
int sel(int id) { return int(SendDlgItemMessageW(g_win, id, CB_GETCURSEL, 0, 0)); }
bool checked(int id) { return SendDlgItemMessageW(g_win, id, BM_GETCHECK, 0, 0) == BST_CHECKED; }

void refresh_status() {
    InstallStatus st = check_install(g_layout);
    std::wstring t = st.installed ? L"Game ready (version " + widen(st.version) + L")" : (st.error.empty() ? L"No game installed yet. Choose your APK to set it up." : widen(st.error));
    SetWindowTextW(g_status, t.c_str());
    EnableWindow(g_play, st.installed && !g_busy); EnableWindow(g_install, !g_busy);
    SetWindowTextW(g_install, st.installed ? L"Reinstall from APK..." : L"Choose APK...");
    SendMessageW(g_mods, LB_RESETCONTENT, 0, 0);
    auto mods = list_mod_files(g_layout);
    if (mods.empty()) SendMessageW(g_mods, LB_ADDSTRING, 0, LPARAM(L"No mods installed"));
    for (auto& m : mods) SendMessageW(g_mods, LB_ADDSTRING, 0, LPARAM(widen(m).c_str()));
}

void read_controls() {
    static const char* apis[] = {"d3d11", "vulkan", "opengl"}; static const char* modes[] = {"windowed", "borderless", "fullscreen"};
    static const double scales[] = {0.75, 1.0, 1.25, 1.5, 2.0};
    g_gfx.api = apis[std::max(0, sel(kApi))]; g_gfx.aspect = Aspect(std::max(0, sel(kRatio))); g_gfx.window_mode = modes[std::max(0, sel(kMode))];
    g_gfx.scale = scales[std::max(0, sel(kScale))]; g_gfx.vsync = checked(kVsync);
    g_set.discord_presence = checked(kDiscord); g_set.purchases_enabled = checked(kPurchases); g_set.ads_mode = sel(kAds) == 1 ? "offline" : "instant_reward";
    std::string e; save_graphics(g_layout, g_gfx, e); save_launcher(g_layout, g_set, e);
}

void play() {
    read_controls();
    WindowSize ws = window_size(g_gfx);
    std::wstring exe = g_layout.player_exe().wstring();
    std::wstring cmd = L"\"" + exe + L"\" --libs \"" + (g_layout.libs() / "arm64-v8a").wstring() + L"\" --data \"" + g_layout.data().wstring() + L"\" --user \"" + g_layout.saves().wstring() +
        L"\" --apk \"" + g_layout.apk().wstring() + L"\" --backend " + widen(g_gfx.api) + L" --width " + std::to_wstring(ws.width) + L" --height " + std::to_wstring(ws.height);
    STARTUPINFOW si{sizeof si}; PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, g_layout.runtime().c_str(), &si, &pi)) { MessageBoxW(g_win, L"Could not start the game window (runtime\\gru_player.exe).", L"Gold Run: Unleashed", MB_ICONERROR); return; }
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
}

void start_install() {
    wchar_t file[MAX_PATH] = L""; OPENFILENAMEW o{sizeof o}; o.hwndOwner = g_win; o.lpstrFile = file; o.nMaxFile = MAX_PATH;
    o.lpstrFilter = L"APK bundles (*.apkm;*.xapk;*.apks;*.apk)\0*.apkm;*.xapk;*.apks;*.apk\0All files\0*.*\0"; o.lpstrTitle = L"Choose your Talking Tom Gold Run APK"; o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&o)) return;
    g_busy = true; refresh_status(); ShowWindow(g_progress, SW_SHOW); SendMessageW(g_progress, PBM_SETPOS, 0, 0);
    std::filesystem::path src = file;
    std::thread([src] {
        std::string err; bool ok = install_game(g_layout, src, [](const std::string&, double f) { PostMessageW(g_win, WM_INSTALL_PROGRESS, WPARAM(f * 100), 0); }, err);
        g_install_error = ok ? "" : err; PostMessageW(g_win, WM_INSTALL_DONE, ok, 0); }).detach();
}

void paint_banner(HDC dc, int width) {
    if (g_banner.empty()) return;
    int h = width * g_bh / g_bw; BITMAPINFO bi{}; bi.bmiHeader = {sizeof bi.bmiHeader, g_bw, -g_bh, 1, 32, BI_RGB};
    SetStretchBltMode(dc, HALFTONE); StretchDIBits(dc, 0, 0, width, h, 0, 0, g_bw, g_bh, g_banner.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
}

void load_banner() {
    int c; std::string p = (g_layout.runtime() / "banner.png").string();
    unsigned char* px = stbi_load(p.c_str(), &g_bw, &g_bh, &c, 4); if (!px) return;
    for (int i = 0; i < g_bw * g_bh; i++) { unsigned char* q = px + 4 * i; int a = q[3]; unsigned char r = q[0], b = q[2];   // RGBA over white -> BGRA for GDI
        q[0] = static_cast<unsigned char>((b * a + 255 * (255 - a)) / 255); q[1] = static_cast<unsigned char>((q[1] * a + 255 * (255 - a)) / 255); q[2] = static_cast<unsigned char>((r * a + 255 * (255 - a)) / 255); q[3] = 255; }
    g_banner.assign(px, px + size_t(g_bw) * g_bh * 4); stbi_image_free(px);
}

LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; GetClientRect(h, &r); paint_banner(dc, r.right); EndPaint(h, &ps); return 0; }
        case WM_COMMAND: {
            int id = LOWORD(wp), code = HIWORD(wp);
            if (id == kInstall && code == BN_CLICKED) start_install();
            else if (id == kPlay && code == BN_CLICKED) play();
            else if (id == kOpenFolder) ShellExecuteW(h, L"open", g_layout.root.c_str(), nullptr, nullptr, SW_SHOW);
            else if (id == kImportMod) {
                wchar_t file[MAX_PATH] = L""; OPENFILENAMEW o{sizeof o}; o.hwndOwner = h; o.lpstrFile = file; o.nMaxFile = MAX_PATH; o.lpstrFilter = L"Mods (*.tompack)\0*.tompack\0"; o.Flags = OFN_FILEMUSTEXIST;
                if (GetOpenFileNameW(&o)) { std::error_code ec; std::filesystem::copy_file(file, g_layout.mods() / std::filesystem::path(file).filename(), std::filesystem::copy_options::overwrite_existing, ec); refresh_status(); }
            } else if (code == CBN_SELCHANGE || code == BN_CLICKED) read_controls();
            return 0; }
        case WM_INSTALL_PROGRESS: SendMessageW(g_progress, PBM_SETPOS, wp, 0); return 0;
        case WM_INSTALL_DONE:
            g_busy = false; ShowWindow(g_progress, SW_HIDE); refresh_status();
            if (!wp) MessageBoxW(h, widen(g_install_error).c_str(), L"Could not install", MB_ICONERROR);
            return 0;
        case WM_CLOSE: DestroyWindow(h); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH); g_layout.root = std::filesystem::path(exe).parent_path();
    std::string err; if (!g_layout.create(err)) { MessageBoxW(nullptr, widen("This folder is not writable. Move Gold Run: Unleashed somewhere you can write to.\n\n" + err).c_str(), L"Gold Run: Unleashed", MB_ICONERROR); return 1; }
    INITCOMMONCONTROLSEX icc{sizeof icc, ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES}; InitCommonControlsEx(&icc);
    NONCLIENTMETRICSW ncm{sizeof ncm}; SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0); g_font = CreateFontIndirectW(&ncm.lfMessageFont);
    g_gfx = load_graphics(g_layout); g_set = load_launcher(g_layout); load_banner();
    WNDCLASSW wc{}; wc.lpfnWndProc = proc; wc.hInstance = inst; wc.lpszClassName = L"GoldRunUnleashedLauncher"; wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE); RegisterClassW(&wc);
    const int W = 560; int bh = g_bw ? (W - 16) * g_bh / g_bw : 0;   // client width and banner height
    RECT r{0, 0, W, bh + 396}; AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
    g_win = CreateWindowW(wc.lpszClassName, L"Gold Run: Unleashed", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
    int y = bh + 12, x = 16, col2 = 290;
    g_status = make(L"STATIC", L"", 0, x, y + 2, 360, 20, kStatus);
    g_install = make(L"BUTTON", L"Choose APK...", WS_TABSTOP, 392, y - 2, 152, 26, kInstall); y += 28;
    g_progress = make(PROGRESS_CLASSW, L"", PBS_SMOOTH, x, y, W - 32, 10, kProgress); ShowWindow(g_progress, SW_HIDE); y += 16;
    make(L"BUTTON", L"Graphics", BS_GROUPBOX, x, y, 262, 188, 0); make(L"BUTTON", L"Options", BS_GROUPBOX, col2, y, 254, 108, 0);
    int gy = y + 22; auto find = [](const std::string& v, std::initializer_list<const char*> l) { int i = 0; for (auto* s : l) { if (v == s) return i; i++; } return 0; };
    label(L"Graphics API", x + 12, gy, 90); combo(kApi, x + 108, gy, 138, {L"Direct3D 11", L"Vulkan", L"OpenGL"}, find(g_gfx.api, {"d3d11", "vulkan", "opengl"})); gy += 30;
    label(L"Window ratio", x + 12, gy, 90); combo(kRatio, x + 108, gy, 138, {L"Phone (9:16)", L"Tablet (3:4)", L"Desktop (16:9)", L"Unlocked"}, int(g_gfx.aspect)); gy += 30;
    label(L"Window mode", x + 12, gy, 90); combo(kMode, x + 108, gy, 138, {L"Windowed", L"Borderless", L"Fullscreen"}, find(g_gfx.window_mode, {"windowed", "borderless", "fullscreen"})); gy += 30;
    label(L"Window size", x + 12, gy, 90); int si = g_gfx.scale < 0.9 ? 0 : g_gfx.scale < 1.1 ? 1 : g_gfx.scale < 1.4 ? 2 : g_gfx.scale < 1.8 ? 3 : 4;
    combo(kScale, x + 108, gy, 138, {L"75%", L"100%", L"125%", L"150%", L"200%"}, si); gy += 30;
    make(L"BUTTON", L"Vertical sync", BS_AUTOCHECKBOX | WS_TABSTOP, x + 12, gy, 160, 20, kVsync); SendDlgItemMessageW(g_win, kVsync, BM_SETCHECK, g_gfx.vsync, 0);
    int oy = y + 22;
    make(L"BUTTON", L"Show what I'm playing on Discord", BS_AUTOCHECKBOX | WS_TABSTOP, col2 + 12, oy, 230, 20, kDiscord); SendDlgItemMessageW(g_win, kDiscord, BM_SETCHECK, g_set.discord_presence, 0); oy += 24;
    make(L"BUTTON", L"Real purchases (off: claim items free)", BS_AUTOCHECKBOX | WS_TABSTOP, col2 + 12, oy, 232, 20, kPurchases); SendDlgItemMessageW(g_win, kPurchases, BM_SETCHECK, g_set.purchases_enabled, 0); oy += 26;
    label(L"Ads", col2 + 12, oy, 40); combo(kAds, col2 + 60, oy, 180, {L"Instant reward", L"Offline"}, g_set.ads_mode == "offline");
    make(L"BUTTON", L"Mods", BS_GROUPBOX, col2, y + 114, 254, 74, 0);
    g_mods = make(L"LISTBOX", L"", WS_BORDER | WS_VSCROLL | LBS_NOSEL, col2 + 12, y + 132, 150, 48, kModList);
    make(L"BUTTON", L"Import...", WS_TABSTOP, col2 + 170, y + 132, 72, 22, kImportMod);
    y += 198;
    make(L"BUTTON", L"Open folder", WS_TABSTOP, x, y + 6, 100, 28, kOpenFolder);
    g_play = make(L"BUTTON", L"Play", BS_DEFPUSHBUTTON | WS_TABSTOP, W - 16 - 160, y, 160, 40, kPlay);
    refresh_status(); ShowWindow(g_win, show); UpdateWindow(g_win);
    for (MSG m; GetMessageW(&m, nullptr, 0, 0) > 0;) { if (!IsDialogMessageW(g_win, &m)) { TranslateMessage(&m); DispatchMessageW(&m); } }
    return 0;
}
