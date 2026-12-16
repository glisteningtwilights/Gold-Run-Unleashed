// The launcher window: Home (install and play), Options, Mods and a mod Creator.
// Flat design drawn with plain Win32. Buttons, checkboxes and tabs are owner-drawn so they follow the chosen theme and accent colour.
#include "installer.h"
#include "mods_create.h"
#include "mods_list.h"
#include "settings.h"
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <atomic>
#include <mutex>
#include <thread>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include <stb_image.h>

using namespace gru_launcher;

namespace {
enum Id { kTabHome = 90, kTabOptions, kTabMods, kTabCreator,
          kInstall = 100, kPlay, kApi, kRatio, kMode, kScale, kVsync, kDebug, kDiscord, kPurchases, kAds, kTheme, kAccent, kImportMod, kOpenFolder, kOpenLogs, kOpenMods, kOpenDev,
          kStatus, kDetail, kProgress, kModList, kName, kModId, kAuthor, kDescription, kCreate, kCreateResult, kHeading = 1 };
constexpr UINT WM_INSTALL_DONE = WM_APP + 1, WM_INSTALL_PROGRESS = WM_APP + 2;

struct Palette { COLORREF bg, surface, hot, line, text, muted, accent, accent_hot, accent_down, on_accent, good; bool dark; };
Palette g_p;
HBRUSH g_bg_brush, g_surface_brush;

COLORREF mix(COLORREF a, COLORREF b, int pct) { auto m = [&](int x, int y) { return x + (y - x) * pct / 100; }; return RGB(m(GetRValue(a), GetRValue(b)), m(GetGValue(a), GetGValue(b)), m(GetBValue(a), GetBValue(b))); }
bool system_is_light() { DWORD v = 0, n = sizeof v; return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &n) == ERROR_SUCCESS && v; }
Palette make_palette(const std::string& theme, const std::string& accent) {
    bool dark = theme == "dark" || (theme == "system" && !system_is_light()); Palette p{};
    p.dark = dark;
    if (dark) { p.bg = RGB(0x1b, 0x1b, 0x1f); p.surface = RGB(0x25, 0x25, 0x2b); p.hot = RGB(0x30, 0x30, 0x38); p.line = RGB(0x38, 0x38, 0x41); p.text = RGB(0xec, 0xec, 0xf0); p.muted = RGB(0x9a, 0x9a, 0xa7); p.good = RGB(0x74, 0xd0, 0x94); }
    else { p.bg = RGB(0xf4, 0xf4, 0xf6); p.surface = RGB(0xff, 0xff, 0xff); p.hot = RGB(0xe9, 0xe9, 0xee); p.line = RGB(0xd6, 0xd6, 0xde); p.text = RGB(0x1c, 0x1c, 0x21); p.muted = RGB(0x68, 0x68, 0x75); p.good = RGB(0x1f, 0x8a, 0x4c); }
    struct A { const char* n; COLORREF c; }; static const A as[] = {{"blue", RGB(0x4c, 0x8d, 0xff)}, {"teal", RGB(0x2f, 0xb7, 0xa4)}, {"green", RGB(0x4c, 0xb8, 0x6a)}, {"violet", RGB(0x8c, 0x6b, 0xff)}, {"coral", RGB(0xff, 0x6b, 0x5e)}, {"gold", RGB(0xf2, 0xb6, 0x30)}};
    p.accent = as[0].c; for (auto& a : as) if (accent == a.n) p.accent = a.c;
    p.accent_hot = mix(p.accent, RGB(255, 255, 255), 14); p.accent_down = mix(p.accent, RGB(0, 0, 0), 16);
    double lum = (0.299 * GetRValue(p.accent) + 0.587 * GetGValue(p.accent) + 0.114 * GetBValue(p.accent)) / 255; p.on_accent = lum > 0.62 ? RGB(0x17, 0x17, 0x1a) : RGB(0xff, 0xff, 0xff);
    return p;
}

Layout g_layout; Graphics g_gfx; LauncherSettings g_set;
HWND g_win, g_status, g_detail, g_progress, g_play, g_install, g_mods, g_hover, g_create_result;
HFONT g_font, g_bold, g_big, g_small;
std::vector<unsigned char> g_banner_src, g_banner; int g_bw = 0, g_bh = 0; int g_dpi = 96;
std::atomic<bool> g_busy{false}; std::string g_install_error; bool g_ready = false; int g_tab = 0;
std::mutex g_step_mu; std::string g_step; std::vector<HWND> g_pages[4];
const int W = 640, M = 28, kHeader = 96, kTabs = 40, kTop = kHeader + kTabs + 18;

int S(int v) { return MulDiv(v, g_dpi, 96); }
std::wstring widen(const std::string& s) { if (s.empty()) return L""; int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0); std::wstring w(n - 1, 0); MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n); return w; }
std::string narrow(const std::wstring& w) { if (w.empty()) return ""; int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr); std::string s(n - 1, 0); WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr); return s; }
HFONT font(int pt, int weight) { return CreateFontW(-MulDiv(pt, g_dpi, 72), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI"); }

HWND make(int page, const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id, HFONT f = nullptr) {
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), g_win, reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(c, WM_SETFONT, WPARAM(f ? f : g_font), TRUE); if (page >= 0) g_pages[page].push_back(c); return c;
}
HWND label(int pg, const wchar_t* text, int x, int y, int w, int id = 0, HFONT f = nullptr) { return make(pg, L"STATIC", text, SS_NOPREFIX, x, y + 4, w, 18, id, f); }
HWND heading(int pg, const wchar_t* text, int x, int y, int w) { return make(pg, L"STATIC", text, SS_NOPREFIX, x, y, w, 18, kHeading, g_small); }
HWND button(int pg, const wchar_t* text, int x, int y, int w, int h, int id, HFONT f = nullptr) { return make(pg, L"BUTTON", text, BS_OWNERDRAW | WS_TABSTOP, x, y, w, h, id, f); }
HWND check(int pg, const wchar_t* text, int x, int y, int w, int id, bool on) { HWND c = make(pg, L"BUTTON", text, BS_OWNERDRAW | WS_TABSTOP, x, y, w, 24, id); SetWindowLongPtrW(c, GWLP_USERDATA, on); return c; }
HWND combo(int pg, int id, int x, int y, int w, std::initializer_list<const wchar_t*> items, int sel) {
    HWND c = make(pg, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, x, y, w, 220, id);
    SendMessageW(c, CB_SETITEMHEIGHT, WPARAM(-1), S(20)); SendMessageW(c, CB_SETITEMHEIGHT, 0, S(22));
    for (auto* i : items) SendMessageW(c, CB_ADDSTRING, 0, LPARAM(i));
    SendMessageW(c, CB_SETCURSEL, sel, 0); return c;
}
HWND edit(int pg, int id, int x, int y, int w, int h = 24) { return make(pg, L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, x, y, w, h, id); }
int sel(int id) { return int(SendDlgItemMessageW(g_win, id, CB_GETCURSEL, 0, 0)); }
bool checked(int id) { return GetWindowLongPtrW(GetDlgItem(g_win, id), GWLP_USERDATA) != 0; }
std::string text_of(int id) { wchar_t b[256] = L""; GetDlgItemTextW(g_win, id, b, 256); return narrow(b); }

void rebuild_banner() {   // blend the logo over the current background colour
    if (g_banner_src.empty()) return; g_banner = g_banner_src; int br = GetRValue(g_p.bg), bgc = GetGValue(g_p.bg), bb = GetBValue(g_p.bg);
    for (int i = 0; i < g_bw * g_bh; i++) { unsigned char* q = g_banner.data() + 4 * i; int a = q[3]; unsigned char r = q[0], g = q[1], b = q[2];
        q[0] = static_cast<unsigned char>((b * a + bb * (255 - a)) / 255); q[1] = static_cast<unsigned char>((g * a + bgc * (255 - a)) / 255); q[2] = static_cast<unsigned char>((r * a + br * (255 - a)) / 255); q[3] = 255; }
}

void apply_theme() {
    g_p = make_palette(g_set.theme, g_set.accent);
    if (g_bg_brush) DeleteObject(g_bg_brush); if (g_surface_brush) DeleteObject(g_surface_brush);
    g_bg_brush = CreateSolidBrush(g_p.bg); g_surface_brush = CreateSolidBrush(g_p.surface);
    SetClassLongPtrW(g_win, GCLP_HBRBACKGROUND, LONG_PTR(g_bg_brush));
    const wchar_t* combo_theme = g_p.dark ? L"DarkMode_CFD" : L"Explorer"; const wchar_t* list_theme = g_p.dark ? L"DarkMode_Explorer" : L"Explorer";
    for (int id : {kApi, kRatio, kMode, kScale, kAds, kTheme, kAccent}) if (HWND c = GetDlgItem(g_win, id)) SetWindowTheme(c, combo_theme, nullptr);
    for (int id : {kName, kModId, kAuthor, kDescription}) if (HWND c = GetDlgItem(g_win, id)) SetWindowTheme(c, combo_theme, nullptr);
    if (g_mods) SetWindowTheme(g_mods, list_theme, nullptr);
    if (g_progress) { SendMessageW(g_progress, PBM_SETBARCOLOR, 0, g_p.accent); SendMessageW(g_progress, PBM_SETBKCOLOR, 0, g_p.surface); }
    using F = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD); static F dwm = reinterpret_cast<F>(GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmSetWindowAttribute"));
    BOOL d = g_p.dark; if (dwm) dwm(g_win, 20, &d, sizeof d);   // dark title bar
    rebuild_banner(); InvalidateRect(g_win, nullptr, TRUE); for (auto& pg : g_pages) for (HWND c : pg) InvalidateRect(c, nullptr, TRUE);
}

void show_tab(int t) {
    g_tab = t; for (int i = 0; i < 4; i++) for (HWND c : g_pages[i]) ShowWindow(c, i == t ? SW_SHOW : SW_HIDE);
    if (g_progress) ShowWindow(g_progress, t == 0 && g_busy ? SW_SHOW : SW_HIDE);
    InvalidateRect(g_win, nullptr, FALSE);
}

void refresh_mods() {
    SendMessageW(g_mods, LB_RESETCONTENT, 0, 0); auto mods = list_mod_files(g_layout); std::error_code ec;
    for (auto& e : std::filesystem::directory_iterator(g_layout.mods() / "dev", ec)) if (e.is_directory()) mods.push_back(e.path().filename().string() + "   (in development)");
    if (mods.empty()) SendMessageW(g_mods, LB_ADDSTRING, 0, LPARAM(L"No mods installed yet"));
    for (auto& m : mods) SendMessageW(g_mods, LB_ADDSTRING, 0, LPARAM(widen(m).c_str()));
}

void refresh_status() {
    InstallStatus st = check_install(g_layout); g_ready = st.installed;
    std::wstring t = g_busy ? L"Installing your game" : st.installed ? L"Ready to play" : (st.error.empty() ? L"Game not installed" : widen(st.error));
    std::wstring d;
    if (g_busy) { std::lock_guard<std::mutex> l(g_step_mu); d = widen(g_step); }
    else if (st.installed) d = L"Talking Tom Gold Run " + widen(st.version) + L"   ·   " + widen(g_layout.game().string());
    else d = L"Choose your own Talking Tom Gold Run APK bundle to set the game up. It is copied into the game folder and never leaves your computer.";
    SetWindowTextW(g_status, t.c_str()); SetWindowTextW(g_detail, d.c_str());
    EnableWindow(g_play, st.installed && !g_busy); EnableWindow(g_install, !g_busy);
    SetWindowTextW(g_install, st.installed ? L"Reinstall from APK" : L"Choose APK");
    refresh_mods(); InvalidateRect(g_win, nullptr, FALSE);
}

void read_controls() {
    static const char* apis[] = {"d3d11", "vulkan", "opengl"}; static const char* modes[] = {"windowed", "borderless", "fullscreen"}; static const char* themes[] = {"dark", "light", "system"};
    static const char* accents[] = {"blue", "teal", "green", "violet", "coral", "gold"}; static const double scales[] = {0.75, 1.0, 1.25, 1.5, 2.0};
    g_gfx.api = apis[std::max(0, sel(kApi))]; g_gfx.aspect = Aspect(std::max(0, sel(kRatio))); g_gfx.window_mode = modes[std::max(0, sel(kMode))];
    g_gfx.scale = scales[std::max(0, sel(kScale))]; g_gfx.vsync = checked(kVsync);
    g_set.discord_presence = checked(kDiscord); g_set.purchases_enabled = checked(kPurchases); g_set.debug_console = checked(kDebug); g_set.ads_mode = sel(kAds) == 1 ? "offline" : "instant_reward";
    g_set.theme = themes[std::max(0, sel(kTheme))]; g_set.accent = accents[std::max(0, sel(kAccent))];
    std::string e; save_graphics(g_layout, g_gfx, e); save_launcher(g_layout, g_set, e);
}

void play() {
    read_controls(); WindowSize ws = window_size(g_gfx); std::wstring exe = g_layout.player_exe().wstring();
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
    g_busy = true; { std::lock_guard<std::mutex> l(g_step_mu); g_step = "Starting"; } refresh_status(); ShowWindow(g_progress, SW_SHOW); SendMessageW(g_progress, PBM_SETPOS, 0, 0);
    std::filesystem::path src = file;
    std::thread([src] {
        std::string err; bool ok = install_game(g_layout, src, [](const std::string& s, double f) {
            { std::lock_guard<std::mutex> l(g_step_mu); g_step = s + "   " + std::to_string(int(f * 100)) + "%"; } PostMessageW(g_win, WM_INSTALL_PROGRESS, WPARAM(f * 100), 0); }, err);
        g_install_error = ok ? "" : err; PostMessageW(g_win, WM_INSTALL_DONE, ok, 0); }).detach();
}

void load_banner() {
    int c; std::string p = (g_layout.runtime() / "banner.png").string(); unsigned char* px = stbi_load(p.c_str(), &g_bw, &g_bh, &c, 4); if (!px) return;
    g_banner_src.assign(px, px + size_t(g_bw) * g_bh * 4); stbi_image_free(px);
}

void make_mod() {
    NewMod m{text_of(kModId), text_of(kName), text_of(kAuthor), text_of(kDescription)}; std::filesystem::path out; std::string err;
    if (create_mod_template(g_layout, m, out, err)) { SetWindowTextW(g_create_result, (L"Created " + out.wstring()).c_str()); refresh_mods(); ShellExecuteW(g_win, L"open", out.c_str(), nullptr, nullptr, SW_SHOW); }
    else SetWindowTextW(g_create_result, widen(err).c_str());
}

void draw_button(const DRAWITEMSTRUCT* d) {
    HDC dc = d->hDC; RECT r = d->rcItem; int id = int(d->CtlID); bool down = d->itemState & ODS_SELECTED, off = d->itemState & ODS_DISABLED, hot = d->hwndItem == g_hover;
    wchar_t text[96]; GetWindowTextW(d->hwndItem, text, 96);
    if (id >= kTabHome && id <= kTabCreator) {   // tab: text with an accent underline when selected
        bool on = g_tab == id - kTabHome; FillRect(dc, &r, g_bg_brush); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, on ? g_p.text : hot ? g_p.text : g_p.muted); SelectObject(dc, on ? g_bold : g_font);
        DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (on) { RECT u{r.left + S(10), r.bottom - S(3), r.right - S(10), r.bottom}; HBRUSH b = CreateSolidBrush(g_p.accent); FillRect(dc, &u, b); DeleteObject(b); }
        return;
    }
    if (id == kVsync || id == kDebug || id == kDiscord || id == kPurchases) {   // checkbox
        FillRect(dc, &r, g_bg_brush); bool on = GetWindowLongPtrW(d->hwndItem, GWLP_USERDATA) != 0;
        int bs = S(16), top = (r.bottom - r.top - bs) / 2; RECT box{r.left, top, r.left + bs, top + bs};
        HBRUSH b = CreateSolidBrush(on ? g_p.accent : (hot ? g_p.hot : g_p.surface)); FillRect(dc, &box, b); DeleteObject(b);
        if (!on) { HBRUSH fb = CreateSolidBrush(g_p.line); FrameRect(dc, &box, fb); DeleteObject(fb); }
        else { HPEN p = CreatePen(PS_SOLID, std::max(2, S(2)), g_p.on_accent); HGDIOBJ o = SelectObject(dc, p);
            MoveToEx(dc, box.left + S(3), box.top + S(8), nullptr); LineTo(dc, box.left + S(7), box.top + S(12)); LineTo(dc, box.right - S(3), box.top + S(4)); SelectObject(dc, o); DeleteObject(p); }
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, g_p.text); RECT tr{r.left + bs + S(10), r.top, r.right, r.bottom}; SelectObject(dc, g_font);
        DrawTextW(dc, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (d->itemState & ODS_FOCUS) { RECT fr{box.left - 2, box.top - 2, box.right + 2, box.bottom + 2}; DrawFocusRect(dc, &fr); }
        return;
    }
    bool primary = id == kPlay || id == kCreate;
    COLORREF fill = off ? (primary ? mix(g_p.accent, g_p.bg, 65) : g_p.surface) : primary ? (down ? g_p.accent_down : hot ? g_p.accent_hot : g_p.accent) : (down ? g_p.line : hot ? g_p.hot : g_p.surface);
    HBRUSH b = CreateSolidBrush(fill); FillRect(dc, &r, b); DeleteObject(b);
    if (!primary) { HBRUSH fb = CreateSolidBrush(g_p.line); FrameRect(dc, &r, fb); DeleteObject(fb); }
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, off ? mix(g_p.muted, g_p.bg, 30) : primary ? g_p.on_accent : g_p.text); SelectObject(dc, id == kPlay ? g_big : g_font);
    DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    if (d->itemState & ODS_FOCUS && !primary) { RECT fr = r; InflateRect(&fr, -3, -3); DrawFocusRect(dc, &fr); }
}

LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; GetClientRect(h, &r); FillRect(dc, &r, g_bg_brush);
            if (!g_banner.empty()) { int bh = S(kHeader - 16), bw = bh * g_bw / g_bh; BITMAPINFO bi{}; bi.bmiHeader = {sizeof bi.bmiHeader, g_bw, -g_bh, 1, 32, BI_RGB};
                SetStretchBltMode(dc, HALFTONE); SetBrushOrgEx(dc, 0, 0, nullptr); StretchDIBits(dc, S(M - 8), S(8), bw, bh, 0, 0, g_bw, g_bh, g_banner.data(), &bi, DIB_RGB_COLORS, SRCCOPY); }
            HPEN p = CreatePen(PS_SOLID, 1, g_p.line); HGDIOBJ o = SelectObject(dc, p); MoveToEx(dc, 0, S(kHeader + kTabs), nullptr); LineTo(dc, r.right, S(kHeader + kTabs)); SelectObject(dc, o); DeleteObject(p);
            EndPaint(h, &ps); return 0; }
        case WM_CTLCOLORSTATIC: { HDC dc = HDC(wp); HWND c = HWND(lp); int id = GetDlgCtrlID(c); SetBkColor(dc, g_p.bg);
            SetTextColor(dc, id == kStatus ? (g_ready ? g_p.good : g_p.text) : (id == kHeading || id == kDetail || id == kCreateResult) ? g_p.muted : g_p.text); return LRESULT(g_bg_brush); }
        case WM_CTLCOLORLISTBOX: case WM_CTLCOLOREDIT: { HDC dc = HDC(wp); SetBkColor(dc, g_p.surface); SetTextColor(dc, g_p.text); return LRESULT(g_surface_brush); }
        case WM_DRAWITEM: draw_button(reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE;
        case WM_TIMER: { POINT p; GetCursorPos(&p); HWND w = WindowFromPoint(p); if (w != g_hover) { HWND old = g_hover; g_hover = w; if (old) InvalidateRect(old, nullptr, FALSE); if (w) InvalidateRect(w, nullptr, FALSE); } return 0; }
        case WM_COMMAND: {
            int id = LOWORD(wp), code = HIWORD(wp);
            if (id >= kTabHome && id <= kTabCreator && code == BN_CLICKED) { show_tab(id - kTabHome); for (int t = kTabHome; t <= kTabCreator; t++) InvalidateRect(GetDlgItem(h, t), nullptr, FALSE); }
            else if (id == kInstall && code == BN_CLICKED) start_install();
            else if (id == kPlay && code == BN_CLICKED) play();
            else if (id == kOpenFolder) ShellExecuteW(h, L"open", g_layout.root.c_str(), nullptr, nullptr, SW_SHOW);
            else if (id == kOpenLogs) ShellExecuteW(h, L"open", g_layout.logs().c_str(), nullptr, nullptr, SW_SHOW);
            else if (id == kOpenMods) ShellExecuteW(h, L"open", g_layout.mods().c_str(), nullptr, nullptr, SW_SHOW);
            else if (id == kOpenDev) { std::error_code ec; std::filesystem::create_directories(g_layout.mods() / "dev", ec); ShellExecuteW(h, L"open", (g_layout.mods() / "dev").c_str(), nullptr, nullptr, SW_SHOW); }
            else if (id == kCreate && code == BN_CLICKED) make_mod();
            else if (id == kImportMod) {
                wchar_t file[MAX_PATH] = L""; OPENFILENAMEW o{sizeof o}; o.hwndOwner = h; o.lpstrFile = file; o.nMaxFile = MAX_PATH; o.lpstrFilter = L"Mods (*.tompack)\0*.tompack\0"; o.Flags = OFN_FILEMUSTEXIST;
                if (GetOpenFileNameW(&o)) { std::error_code ec; std::filesystem::copy_file(file, g_layout.mods() / std::filesystem::path(file).filename(), std::filesystem::copy_options::overwrite_existing, ec); refresh_mods(); }
            } else if (id == kVsync || id == kDebug || id == kDiscord || id == kPurchases) {
                HWND c = GetDlgItem(h, id); SetWindowLongPtrW(c, GWLP_USERDATA, !GetWindowLongPtrW(c, GWLP_USERDATA)); InvalidateRect(c, nullptr, FALSE); read_controls();
            } else if (code == CBN_SELCHANGE) { read_controls(); if (id == kTheme || id == kAccent) apply_theme(); }
            return 0; }
        case WM_INSTALL_PROGRESS: SendMessageW(g_progress, PBM_SETPOS, wp, 0); refresh_status(); return 0;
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
    g_gfx = load_graphics(g_layout); g_set = load_launcher(g_layout); load_banner(); g_p = make_palette(g_set.theme, g_set.accent);
    g_bg_brush = CreateSolidBrush(g_p.bg); g_surface_brush = CreateSolidBrush(g_p.surface);
    WNDCLASSW wc{}; wc.lpfnWndProc = proc; wc.hInstance = inst; wc.lpszClassName = L"GoldRunUnleashedLauncher"; wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); wc.hbrBackground = g_bg_brush; RegisterClassW(&wc);
    const int H = kTop + 290;
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN; RECT r{0, 0, S(W), S(H)}; AdjustWindowRect(&r, style, FALSE);
    g_win = CreateWindowW(wc.lpszClassName, L"Gold Run: Unleashed", style, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);

    const wchar_t* names[] = {L"Home", L"Options", L"Mods", L"Creator"};   // tabs
    for (int i = 0; i < 4; i++) button(-1, names[i], M + i * 96, kHeader, 92, kTabs, kTabHome + i);
    const int y = kTop, cw = W - 2 * M;

    // Home
    g_status = make(0, L"STATIC", L"", SS_NOPREFIX, M, y, cw, 26, kStatus, g_big);
    g_detail = make(0, L"STATIC", L"", SS_NOPREFIX | SS_ENDELLIPSIS, M, y + 30, cw, 20, kDetail);
    g_progress = make(-1, PROGRESS_CLASSW, L"", PBS_SMOOTH, M, y + 58, cw, 5, kProgress); ShowWindow(g_progress, SW_HIDE); SetWindowTheme(g_progress, L"", L"");
    g_play = button(0, L"Play", M, y + 76, cw, 56, kPlay);
    g_install = button(0, L"Choose APK", M, y + 148, 170, 32, kInstall);
    button(0, L"Open game folder", M + 182, y + 148, 150, 32, kOpenFolder); button(0, L"Open logs", M + 344, y + 148, 110, 32, kOpenLogs);
    label(0, L"Your APK stays in the game folder on this computer. Nothing is uploaded.", M, y + 196, cw, kDetail);
    // Options
    auto find = [](const std::string& v, std::initializer_list<const char*> l) { int i = 0; for (auto* s : l) { if (v == s) return i; i++; } return 0; };
    const int lx = M, rx = M + 318, cb = 108, cwid = 166;
    heading(1, L"GRAPHICS", lx, y, 270); int gy = y + 26;
    label(1, L"Graphics API", lx, gy, 104); combo(1, kApi, lx + cb, gy, cwid, {L"Direct3D 11", L"Vulkan", L"OpenGL"}, find(g_gfx.api, {"d3d11", "vulkan", "opengl"})); gy += 34;
    label(1, L"Window ratio", lx, gy, 104); combo(1, kRatio, lx + cb, gy, cwid, {L"Phone  9:16", L"Tablet  3:4", L"Desktop  16:9", L"Unlocked"}, int(g_gfx.aspect)); gy += 34;
    label(1, L"Window mode", lx, gy, 104); combo(1, kMode, lx + cb, gy, cwid, {L"Windowed", L"Borderless", L"Fullscreen"}, find(g_gfx.window_mode, {"windowed", "borderless", "fullscreen"})); gy += 34;
    label(1, L"Window size", lx, gy, 104); int si = g_gfx.scale < 0.9 ? 0 : g_gfx.scale < 1.1 ? 1 : g_gfx.scale < 1.4 ? 2 : g_gfx.scale < 1.8 ? 3 : 4;
    combo(1, kScale, lx + cb, gy, cwid, {L"75%", L"100%", L"125%", L"150%", L"200%"}, si); gy += 40;
    check(1, L"Vertical sync", lx, gy, 270, kVsync, g_gfx.vsync); gy += 30;
    check(1, L"Debug console while playing", lx, gy, 270, kDebug, g_set.debug_console);
    heading(1, L"GAME", rx, y, 270); int oy = y + 26;
    check(1, L"Show what I'm playing on Discord", rx, oy, 280, kDiscord, g_set.discord_presence); oy += 30;
    check(1, L"Real purchases (off: claim items free)", rx, oy, 280, kPurchases, g_set.purchases_enabled); oy += 34;
    label(1, L"Ads", rx, oy, 44); combo(1, kAds, rx + 52, oy, 218, {L"Instant reward", L"Offline"}, g_set.ads_mode == "offline"); oy += 48;
    heading(1, L"APPEARANCE", rx, oy, 270); oy += 26;
    label(1, L"Theme", rx, oy, 60); combo(1, kTheme, rx + 68, oy, 202, {L"Dark", L"Light", L"Match Windows"}, find(g_set.theme, {"dark", "light", "system"})); oy += 34;
    label(1, L"Accent", rx, oy, 60); combo(1, kAccent, rx + 68, oy, 202, {L"Blue", L"Teal", L"Green", L"Violet", L"Coral", L"Gold"}, find(g_set.accent, {"blue", "teal", "green", "violet", "coral", "gold"}));
    // Mods
    heading(2, L"INSTALLED MODS", M, y, 300);
    g_mods = make(2, L"LISTBOX", L"", WS_BORDER | WS_VSCROLL | LBS_NOSEL | LBS_NOINTEGRALHEIGHT, M, y + 26, cw, 150, kModList);
    button(2, L"Import mod...", M, y + 190, 130, 32, kImportMod); button(2, L"Open mods folder", M + 142, y + 190, 150, 32, kOpenMods);
    label(2, L"Mods are .tompack files. Mods you are building show up here too.", M, y + 236, cw, 0);
    // Creator
    heading(3, L"NEW MOD", M, y, 300); int cy = y + 26;
    label(3, L"Name", M, cy, 90); edit(3, kName, M + 100, cy, 300); cy += 34;
    label(3, L"Mod id", M, cy, 90); edit(3, kModId, M + 100, cy, 300); label(3, L"like yourname.coolmod", M + 412, cy, 170, kHeading); cy += 34;
    label(3, L"Author", M, cy, 90); edit(3, kAuthor, M + 100, cy, 300); cy += 34;
    label(3, L"Description", M, cy, 90); edit(3, kDescription, M + 100, cy, 456); cy += 42;
    button(3, L"Create mod", M, cy, 140, 34, kCreate); button(3, L"Open dev folder", M + 152, cy, 150, 34, kOpenDev);
    g_create_result = label(3, L"", M, cy + 44, cw, kCreateResult);
    apply_theme(); show_tab(0); refresh_status(); ShowWindow(g_win, show); UpdateWindow(g_win); SetTimer(g_win, 1, 60, nullptr);
    for (MSG m; GetMessageW(&m, nullptr, 0, 0) > 0;) { if (!IsDialogMessageW(g_win, &m)) { TranslateMessage(&m); DispatchMessageW(&m); } }
    return 0;
}
