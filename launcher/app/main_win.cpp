// The launcher window: install your APK, change graphics settings, see your mods, press Play.
// Flat dark design drawn with plain Win32; buttons and checkboxes are owner-drawn so they match.
#include "installer.h"
#include "mods_list.h"
#include "settings.h"
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <atomic>
#include <thread>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include <stb_image.h>

using namespace gru_launcher;

namespace {
enum Id { kInstall = 100, kPlay, kApi, kRatio, kMode, kScale, kVsync, kDebug, kDiscord, kPurchases, kAds, kImportMod, kOpenFolder, kStatus, kProgress, kModList };
constexpr UINT WM_INSTALL_DONE = WM_APP + 1, WM_INSTALL_PROGRESS = WM_APP + 2;

constexpr COLORREF kBg = RGB(0x16, 0x18, 0x1d), kSurface = RGB(0x22, 0x26, 0x2d), kSurfaceHot = RGB(0x2c, 0x31, 0x3a), kLine = RGB(0x30, 0x35, 0x3e),
    kText = RGB(0xe8, 0xe9, 0xec), kMuted = RGB(0x95, 0x9b, 0xa6), kGold = RGB(0xf2, 0xb6, 0x30), kGoldHot = RGB(0xff, 0xc7, 0x4a), kGoldDown = RGB(0xd8, 0x9d, 0x1f), kGood = RGB(0x6f, 0xcf, 0x8f);

Layout g_layout; Graphics g_gfx; LauncherSettings g_set;
HWND g_win, g_status, g_progress, g_play, g_install, g_mods, g_hover;
HFONT g_font, g_bold, g_big, g_small; HBRUSH g_bg_brush, g_surface_brush;
std::vector<unsigned char> g_banner; int g_bw = 0, g_bh = 0; int g_dpi = 96;
std::atomic<bool> g_busy{false}; std::string g_install_error; bool g_ready = false;

int S(int v) { return MulDiv(v, g_dpi, 96); }
std::wstring widen(const std::string& s) { if (s.empty()) return L""; int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0); std::wstring w(n - 1, 0); MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n); return w; }

HFONT font(int pt, int weight) { return CreateFontW(-MulDiv(pt, g_dpi, 72), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI"); }

HWND make(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id, HFONT f = nullptr) {
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), g_win, reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(c, WM_SETFONT, WPARAM(f ? f : g_font), TRUE); return c;
}
HWND label(const wchar_t* text, int x, int y, int w, HFONT f = nullptr) { return make(L"STATIC", text, SS_NOPREFIX, x, y + 4, w, 18, 0, f); }
HWND heading(const wchar_t* text, int x, int y, int w) { return make(L"STATIC", text, SS_NOPREFIX, x, y, w, 18, 1, g_small); }
HWND button(const wchar_t* text, int x, int y, int w, int h, int id, HFONT f = nullptr) { return make(L"BUTTON", text, BS_OWNERDRAW | WS_TABSTOP, x, y, w, h, id, f); }
HWND check(const wchar_t* text, int x, int y, int w, int id, bool on) { HWND c = make(L"BUTTON", text, BS_OWNERDRAW | WS_TABSTOP, x, y, w, 24, id); SetWindowLongPtrW(c, GWLP_USERDATA, on); return c; }
HWND combo(int id, int x, int y, int w, std::initializer_list<const wchar_t*> items, int sel) {
    HWND c = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, x, y, w, 220, id);
    SendMessageW(c, CB_SETITEMHEIGHT, WPARAM(-1), S(20)); SendMessageW(c, CB_SETITEMHEIGHT, 0, S(22));
    SetWindowTheme(c, L"DarkMode_CFD", nullptr);
    for (auto* i : items) SendMessageW(c, CB_ADDSTRING, 0, LPARAM(i));
    SendMessageW(c, CB_SETCURSEL, sel, 0); return c;
}
int sel(int id) { return int(SendDlgItemMessageW(g_win, id, CB_GETCURSEL, 0, 0)); }
bool checked(int id) { return GetWindowLongPtrW(GetDlgItem(g_win, id), GWLP_USERDATA) != 0; }

void refresh_status() {
    InstallStatus st = check_install(g_layout); g_ready = st.installed;
    std::wstring t = st.installed ? L"Game ready  ·  version " + widen(st.version) : (st.error.empty() ? L"No game installed yet. Choose your APK to set it up." : widen(st.error));
    SetWindowTextW(g_status, t.c_str());
    EnableWindow(g_play, st.installed && !g_busy); EnableWindow(g_install, !g_busy);
    SetWindowTextW(g_install, st.installed ? L"Reinstall from APK" : L"Choose APK");
    SendMessageW(g_mods, LB_RESETCONTENT, 0, 0);
    auto mods = list_mod_files(g_layout);
    if (mods.empty()) SendMessageW(g_mods, LB_ADDSTRING, 0, LPARAM(L"No mods installed"));
    for (auto& m : mods) SendMessageW(g_mods, LB_ADDSTRING, 0, LPARAM(widen(m).c_str()));
    InvalidateRect(g_win, nullptr, FALSE);
}

void read_controls() {
    static const char* apis[] = {"d3d11", "vulkan", "opengl"}; static const char* modes[] = {"windowed", "borderless", "fullscreen"};
    static const double scales[] = {0.75, 1.0, 1.25, 1.5, 2.0};
    g_gfx.api = apis[std::max(0, sel(kApi))]; g_gfx.aspect = Aspect(std::max(0, sel(kRatio))); g_gfx.window_mode = modes[std::max(0, sel(kMode))];
    g_gfx.scale = scales[std::max(0, sel(kScale))]; g_gfx.vsync = checked(kVsync);
    g_set.discord_presence = checked(kDiscord); g_set.purchases_enabled = checked(kPurchases); g_set.debug_console = checked(kDebug); g_set.ads_mode = sel(kAds) == 1 ? "offline" : "instant_reward";
    std::string e; save_graphics(g_layout, g_gfx, e); save_launcher(g_layout, g_set, e);
}

void play() {
    read_controls();
    WindowSize ws = window_size(g_gfx);
    std::wstring exe = g_layout.player_exe().wstring();
    std::wstring cmd = L"\"" + exe + L"\" --libs \"" + (g_layout.libs() / "arm64-v8a").wstring() + L"\" --data \"" + g_layout.data().wstring() + L"\" --user \"" + g_layout.saves().wstring() +
        L"\" --apk \"" + g_layout.apk().wstring() + L"\" --log \"" + (g_layout.logs() / "player.log").wstring() + L"\" --backend " + widen(g_gfx.api) +
        L" --width " + std::to_wstring(ws.width) + L" --height " + std::to_wstring(ws.height) + (g_set.debug_console ? L" --debug" : L"");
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

void load_banner() {
    int c; std::string p = (g_layout.runtime() / "banner.png").string();
    unsigned char* px = stbi_load(p.c_str(), &g_bw, &g_bh, &c, 4); if (!px) return;
    for (int i = 0; i < g_bw * g_bh; i++) { unsigned char* q = px + 4 * i; int a = q[3]; unsigned char r = q[0], b = q[2];   // blend over the window colour, RGBA -> BGRA for GDI
        q[0] = static_cast<unsigned char>((b * a + 0x1d * (255 - a)) / 255); q[1] = static_cast<unsigned char>((q[1] * a + 0x18 * (255 - a)) / 255); q[2] = static_cast<unsigned char>((r * a + 0x16 * (255 - a)) / 255); q[3] = 255; }
    g_banner.assign(px, px + size_t(g_bw) * g_bh * 4); stbi_image_free(px);
}

void line(HDC dc, int x1, int y, int x2) { HPEN p = CreatePen(PS_SOLID, 1, kLine); HGDIOBJ o = SelectObject(dc, p); MoveToEx(dc, x1, y, nullptr); LineTo(dc, x2, y); SelectObject(dc, o); DeleteObject(p); }

void draw_button(const DRAWITEMSTRUCT* d) {
    HDC dc = d->hDC; RECT r = d->rcItem; int id = int(d->CtlID); bool down = d->itemState & ODS_SELECTED, off = d->itemState & ODS_DISABLED, hot = d->hwndItem == g_hover;
    wchar_t text[96]; GetWindowTextW(d->hwndItem, text, 96);
    if (id == kVsync || id == kDebug || id == kDiscord || id == kPurchases) {   // checkbox
        FillRect(dc, &r, g_bg_brush); bool on = GetWindowLongPtrW(d->hwndItem, GWLP_USERDATA) != 0;
        int bs = S(16), top = (r.bottom - r.top - bs) / 2; RECT box{r.left, top, r.left + bs, top + bs};
        HBRUSH b = CreateSolidBrush(on ? kGold : (hot ? kSurfaceHot : kSurface)); FillRect(dc, &box, b); DeleteObject(b);
        if (!on) { HBRUSH fb = CreateSolidBrush(kLine); FrameRect(dc, &box, fb); DeleteObject(fb); }
        else { HPEN p = CreatePen(PS_SOLID, std::max(2, S(2)), RGB(0x1b, 0x1b, 0x1b)); HGDIOBJ o = SelectObject(dc, p);
            MoveToEx(dc, box.left + S(3), box.top + S(8), nullptr); LineTo(dc, box.left + S(7), box.top + S(12)); LineTo(dc, box.right - S(3), box.top + S(4)); SelectObject(dc, o); DeleteObject(p); }
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, kText); RECT tr{r.left + bs + S(10), r.top, r.right, r.bottom}; SelectObject(dc, g_font);
        DrawTextW(dc, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (d->itemState & ODS_FOCUS) { RECT fr{box.left - 2, box.top - 2, box.right + 2, box.bottom + 2}; DrawFocusRect(dc, &fr); }
        return;
    }
    bool primary = id == kPlay;
    COLORREF fill = off ? (primary ? RGB(0x4a, 0x42, 0x2c) : kSurface) : primary ? (down ? kGoldDown : hot ? kGoldHot : kGold) : (down ? kLine : hot ? kSurfaceHot : kSurface);
    HBRUSH b = CreateSolidBrush(fill); FillRect(dc, &r, b); DeleteObject(b);
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, off ? RGB(0x77, 0x7c, 0x86) : primary ? RGB(0x1b, 0x1b, 0x1b) : kText); SelectObject(dc, primary ? g_big : g_font);
    DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    if (d->itemState & ODS_FOCUS && !primary) { RECT fr = r; InflateRect(&fr, -3, -3); DrawFocusRect(dc, &fr); }
}

LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; GetClientRect(h, &r); FillRect(dc, &r, g_bg_brush);
            if (!g_banner.empty()) { int bw = r.right, bh = bw * g_bh / g_bw; BITMAPINFO bi{}; bi.bmiHeader = {sizeof bi.bmiHeader, g_bw, -g_bh, 1, 32, BI_RGB};
                SetStretchBltMode(dc, HALFTONE); SetBrushOrgEx(dc, 0, 0, nullptr); StretchDIBits(dc, 0, 0, bw, bh, 0, 0, g_bw, g_bh, g_banner.data(), &bi, DIB_RGB_COLORS, SRCCOPY); }
            EndPaint(h, &ps); return 0; }
        case WM_CTLCOLORSTATIC: { HDC dc = HDC(wp); HWND c = HWND(lp); SetBkColor(dc, kBg); SetTextColor(dc, c == g_status ? (g_ready ? kGood : kText) : GetDlgCtrlID(c) == 1 ? kMuted : kText); return LRESULT(g_bg_brush); }
        case WM_CTLCOLORLISTBOX: case WM_CTLCOLOREDIT: { HDC dc = HDC(wp); SetBkColor(dc, kSurface); SetTextColor(dc, kText); return LRESULT(g_surface_brush); }
        case WM_DRAWITEM: draw_button(reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE;
        case WM_TIMER: {   // hover highlight for the owner-drawn buttons
            POINT p; GetCursorPos(&p); HWND w = WindowFromPoint(p); if (w != g_hover) { HWND old = g_hover; g_hover = w; if (old) InvalidateRect(old, nullptr, FALSE); if (w) InvalidateRect(w, nullptr, FALSE); } return 0; }
        case WM_COMMAND: {
            int id = LOWORD(wp), code = HIWORD(wp);
            if (id == kInstall && code == BN_CLICKED) start_install();
            else if (id == kPlay && code == BN_CLICKED) play();
            else if (id == kOpenFolder) ShellExecuteW(h, L"open", g_layout.root.c_str(), nullptr, nullptr, SW_SHOW);
            else if (id == kImportMod) {
                wchar_t file[MAX_PATH] = L""; OPENFILENAMEW o{sizeof o}; o.hwndOwner = h; o.lpstrFile = file; o.nMaxFile = MAX_PATH; o.lpstrFilter = L"Mods (*.tompack)\0*.tompack\0"; o.Flags = OFN_FILEMUSTEXIST;
                if (GetOpenFileNameW(&o)) { std::error_code ec; std::filesystem::copy_file(file, g_layout.mods() / std::filesystem::path(file).filename(), std::filesystem::copy_options::overwrite_existing, ec); refresh_status(); }
            } else if (id == kVsync || id == kDebug || id == kDiscord || id == kPurchases) {
                HWND c = GetDlgItem(h, id); SetWindowLongPtrW(c, GWLP_USERDATA, !GetWindowLongPtrW(c, GWLP_USERDATA)); InvalidateRect(c, nullptr, FALSE); read_controls();
            } else if (code == CBN_SELCHANGE) read_controls();
            return 0; }
        case WM_INSTALL_PROGRESS: SendMessageW(g_progress, PBM_SETPOS, wp, 0); return 0;
        case WM_INSTALL_DONE:
            g_busy = false; ShowWindow(g_progress, SW_HIDE); refresh_status();
            if (!wp) MessageBoxW(h, widen(g_install_error).c_str(), L"Could not install", MB_ICONERROR);
            return 0;
        case WM_CLOSE: DestroyWindow(h); return 0;
        case WM_DESTROY: KillTimer(h, 1); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    SetProcessDPIAware(); { HDC dc = GetDC(nullptr); g_dpi = GetDeviceCaps(dc, LOGPIXELSX); ReleaseDC(nullptr, dc); }
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH); g_layout.root = std::filesystem::path(exe).parent_path();
    std::string err; if (!g_layout.create(err)) { MessageBoxW(nullptr, widen("This folder is not writable. Move Gold Run: Unleashed somewhere you can write to.\n\n" + err).c_str(), L"Gold Run: Unleashed", MB_ICONERROR); return 1; }
    INITCOMMONCONTROLSEX icc{sizeof icc, ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES}; InitCommonControlsEx(&icc);
    g_font = font(10, FW_NORMAL); g_bold = font(10, FW_SEMIBOLD); g_big = font(13, FW_SEMIBOLD); g_small = font(8, FW_SEMIBOLD);
    g_bg_brush = CreateSolidBrush(kBg); g_surface_brush = CreateSolidBrush(kSurface);
    g_gfx = load_graphics(g_layout); g_set = load_launcher(g_layout); load_banner();
    const int W = 640, M = 24; int banner_h = g_bw ? W * g_bh / g_bw : 0;
    WNDCLASSW wc{}; wc.lpfnWndProc = proc; wc.hInstance = inst; wc.lpszClassName = L"GoldRunUnleashedLauncher"; wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); wc.hbrBackground = g_bg_brush; RegisterClassW(&wc);
    const int H = banner_h + 20 + 112 + 236 + 70;
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX; RECT r{0, 0, S(W), S(H)}; AdjustWindowRect(&r, style, FALSE);
    g_win = CreateWindowW(wc.lpszClassName, L"Gold Run: Unleashed", style, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);

    int y = banner_h + 20;
    g_status = make(L"STATIC", L"", SS_NOPREFIX | SS_CENTERIMAGE, M, y, 380, 28, kStatus, g_bold);
    g_install = button(L"Choose APK", W - M - 160, y, 160, 28, kInstall);
    g_progress = make(PROGRESS_CLASSW, L"", PBS_SMOOTH, M, y + 34, W - 2 * M, 4, kProgress); ShowWindow(g_progress, SW_HIDE); SetWindowTheme(g_progress, L"", L"");
    SendMessageW(g_progress, PBM_SETBARCOLOR, 0, kGold); SendMessageW(g_progress, PBM_SETBKCOLOR, 0, kSurface);
    g_play = button(L"Play", M, y + 44, W - 2 * M, 52, kPlay);
    y += 112; const int lx = M, rx = M + 322, cw = 270;
    auto find = [](const std::string& v, std::initializer_list<const char*> l) { int i = 0; for (auto* s : l) { if (v == s) return i; i++; } return 0; };

    heading(L"GRAPHICS", lx, y, cw); int gy = y + 26;
    label(L"Graphics API", lx, gy, 100); combo(kApi, lx + 106, gy, 164, {L"Direct3D 11", L"Vulkan", L"OpenGL"}, find(g_gfx.api, {"d3d11", "vulkan", "opengl"})); gy += 34;
    label(L"Window ratio", lx, gy, 100); combo(kRatio, lx + 106, gy, 164, {L"Phone  9:16", L"Tablet  3:4", L"Desktop  16:9", L"Unlocked"}, int(g_gfx.aspect)); gy += 34;
    label(L"Window mode", lx, gy, 100); combo(kMode, lx + 106, gy, 164, {L"Windowed", L"Borderless", L"Fullscreen"}, find(g_gfx.window_mode, {"windowed", "borderless", "fullscreen"})); gy += 34;
    label(L"Window size", lx, gy, 100); int si = g_gfx.scale < 0.9 ? 0 : g_gfx.scale < 1.1 ? 1 : g_gfx.scale < 1.4 ? 2 : g_gfx.scale < 1.8 ? 3 : 4;
    combo(kScale, lx + 106, gy, 164, {L"75%", L"100%", L"125%", L"150%", L"200%"}, si); gy += 38;
    check(L"Vertical sync", lx, gy, 270, kVsync, g_gfx.vsync);

    heading(L"OPTIONS", rx, y, cw); int oy = y + 26;
    check(L"Show what I'm playing on Discord", rx, oy, 290, kDiscord, g_set.discord_presence); oy += 32;
    check(L"Real purchases (off: claim items free)", rx, oy, 290, kPurchases, g_set.purchases_enabled); oy += 32;
    check(L"Debug console while playing", rx, oy, 290, kDebug, g_set.debug_console); oy += 36;
    label(L"Ads", rx, oy, 40); combo(kAds, rx + 56, oy, 214, {L"Instant reward", L"Offline"}, g_set.ads_mode == "offline"); oy += 44;
    heading(L"MODS", rx, oy, cw); oy += 24;
    g_mods = make(L"LISTBOX", L"", WS_BORDER | WS_VSCROLL | LBS_NOSEL | LBS_NOINTEGRALHEIGHT, rx, oy, 178, 44, kModList); SetWindowTheme(g_mods, L"DarkMode_Explorer", nullptr);
    button(L"Import", rx + 186, oy, 84, 28, kImportMod);
    button(L"Open game folder", lx, y + 236 + 6, 140, 28, kOpenFolder);
    refresh_status(); ShowWindow(g_win, show); UpdateWindow(g_win); SetTimer(g_win, 1, 60, nullptr);
    for (MSG m; GetMessageW(&m, nullptr, 0, 0) > 0;) { if (!IsDialogMessageW(g_win, &m)) { TranslateMessage(&m); DispatchMessageW(&m); } }
    return 0;
}
