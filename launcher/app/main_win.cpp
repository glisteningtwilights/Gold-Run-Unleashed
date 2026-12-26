// The launcher window: Home (install and play), Options, Mods and a mod Creator.
// Flat design drawn with plain Win32. Buttons, checkboxes and tabs are owner-drawn so they follow the chosen theme and accent colour.
#include <miniz.h>
#include <fstream>
#include "events.h"
#include "installer.h"
#include "mods_create.h"
#include "mods.h"
#include "rewards_win.h"
#include "backups_win.h"
#include "worlds_win.h"
#include "assets.h"
#include "saves.h"
#include "settings.h"
#include "sha256.h"
#include "update_win.h"
#include "updater.h"
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <windowsx.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <ctime>
#include <iterator>
#include <memory>
#include <mutex>
#include <thread>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include <stb_image.h>

using namespace gru_launcher;

namespace {
enum Id { kTabHome = 90, kTabOptions, kTabPatches, kTabEvents, kTabAssets, kTabMods, kTabCreator,
          kInstall = 100, kPlay, kApi, kRatio, kMode, kScale, kRender, kAA, kVsync, kWide, kWidePatches, kFps, kDebug, kDiscord, kPurchases, kAds, kTheme, kAccent, kImportMod, kRemoveMod, kModUp, kModDown, kOpenFolder, kOpenLogs, kInvite, kOpenMods, kOpenDev,
          kModsEmpty, kModsHint, kStatus, kDetail, kProgress, kModList, kName, kModId, kAuthor, kDescription, kCreate, kCreateResult, kUpdate, kUpdateText, kReloadAssets, kCarnival, kFireworks, kCheckUpdate, kVersion, kPopInstall, kPopLater, kPopIgnore, kPopNotes, kPopTitle, kPopInfo, kAutoUpdate, kChannel, kBackups, kMainEvent, kTrackEvent, kMeowathon, kRoad, kMainDays, kTrackDays, kMeowathonDays, kRoadDays, kMainEnds, kTrackEnds, kMeowathonEnds, kRoadEnds, kRewards, kRestartEvents, kSoccer, kOffer, kOutfits = kOffer + 4, kArena, kCity, kQuestItems, kSideMode, kSideEdit, kAssetList, kAddAssets, kRemoveAssets, kAssetNote, kAssetPicks, kSideWorld, kSideWorldEnd = kSideWorld + 20, kDebugMenu, kHeading = 1 };
constexpr UINT WM_ASSETS_PROGRESS = WM_APP + 8, WM_ASSETS_DONE = WM_APP + 9;
constexpr UINT WM_INSTALL_DONE = WM_APP + 1, WM_INSTALL_PROGRESS = WM_APP + 2, WM_UPDATE_FOUND = WM_APP + 3, WM_UPDATE_PROGRESS = WM_APP + 4, WM_UPDATE_READY = WM_APP + 5, WM_UPDATE_FAILED = WM_APP + 6, WM_UPDATE_CHECKED = WM_APP + 7;

struct Palette { COLORREF bg, surface, hot, line, text, muted, accent, accent_hot, accent_down, on_accent, good, warn, bad; bool dark; };
Palette g_p;
HBRUSH g_bg_brush, g_surface_brush;

COLORREF mix(COLORREF a, COLORREF b, int pct) { auto m = [&](int x, int y) { return x + (y - x) * pct / 100; }; return RGB(m(GetRValue(a), GetRValue(b)), m(GetGValue(a), GetGValue(b)), m(GetBValue(a), GetBValue(b))); }
bool system_is_light() { DWORD v = 0, n = sizeof v; return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &n) == ERROR_SUCCESS && v; }
Palette make_palette(const std::string& theme, const std::string& accent) {
    bool dark = theme == "dark" || (theme == "system" && !system_is_light()); Palette p{};
    p.dark = dark;
    if (dark) { p.bg = RGB(0x1b, 0x1b, 0x1f); p.surface = RGB(0x25, 0x25, 0x2b); p.hot = RGB(0x30, 0x30, 0x38); p.line = RGB(0x38, 0x38, 0x41); p.text = RGB(0xec, 0xec, 0xf0); p.muted = RGB(0x9a, 0x9a, 0xa7); p.good = RGB(0x74, 0xd0, 0x94); p.warn = RGB(0xe6, 0xaa, 0x32); p.bad = RGB(0xff, 0x7d, 0x72); }
    else { p.bg = RGB(0xf4, 0xf4, 0xf6); p.surface = RGB(0xff, 0xff, 0xff); p.hot = RGB(0xe9, 0xe9, 0xee); p.line = RGB(0xd6, 0xd6, 0xde); p.text = RGB(0x1c, 0x1c, 0x21); p.muted = RGB(0x68, 0x68, 0x75); p.good = RGB(0x1f, 0x8a, 0x4c); p.warn = RGB(0xa8, 0x68, 0x00); p.bad = RGB(0xc0, 0x39, 0x2b); }
    struct A { const char* n; COLORREF c; }; static const A as[] = {{"blue", RGB(0x4c, 0x8d, 0xff)}, {"teal", RGB(0x2f, 0xb7, 0xa4)}, {"green", RGB(0x4c, 0xb8, 0x6a)}, {"violet", RGB(0x8c, 0x6b, 0xff)}, {"coral", RGB(0xff, 0x6b, 0x5e)}, {"gold", RGB(0xf2, 0xb6, 0x30)}};
    p.accent = as[0].c; for (auto& a : as) if (accent == a.n) p.accent = a.c;
    p.accent_hot = mix(p.accent, RGB(255, 255, 255), 14); p.accent_down = mix(p.accent, RGB(0, 0, 0), 16);
    double lum = (0.299 * GetRValue(p.accent) + 0.587 * GetGValue(p.accent) + 0.114 * GetBValue(p.accent)) / 255; p.on_accent = lum > 0.62 ? RGB(0x17, 0x17, 0x1a) : RGB(0xff, 0xff, 0xff);
    return p;
}

Layout g_layout; Graphics g_gfx; LauncherSettings g_set; Events g_events;
const std::string g_version = GRU_VERSION;   // the release this launcher belongs to ("dev" for a local build, which never updates)
// The debug menu is unfinished, so only nightly and local builds have its setting and start the game with it; releases and pre-releases do not.
const bool g_has_debug_menu = gru_launcher::channel_of(g_version) == "nightly" || gru_launcher::channel_of(g_version) == "dev";
enum class Latest { Unknown, Checking, Yes, No, Failed, Dev };   // is this build the newest one on its channel?
std::string g_check_error; Latest g_latest = Latest::Unknown; HWND g_version_text;
#ifndef GRU_COMMIT
#define GRU_COMMIT ""
#endif
ReleaseInfo g_update; bool g_update_found = false; std::atomic<bool> g_updating{false}; HWND g_update_text, g_update_btn; std::filesystem::path g_setup; std::string g_update_error;
HWND g_win, g_status, g_detail, g_progress, g_play, g_install, g_mods, g_hover, g_create_result;
HFONT g_font, g_bold, g_big, g_small;
std::vector<unsigned char> g_banner_src, g_banner; int g_bw = 0, g_bh = 0; int g_dpi = 96;
std::atomic<bool> g_busy{false}; std::string g_install_error; bool g_ready = false; int g_tab = 0;
std::mutex g_step_mu; std::string g_step; std::vector<HWND> g_pages[7];   // Home, Options, Patches, Events, Assets, Mods, Creator
std::vector<ModInfo> g_mod_list; std::vector<HBITMAP> g_mod_icons; HWND g_mods_empty;
const int kRow = 68, kModsH = 274, kPlainH = 362, kModsTabH = 400, kEventsTabH = 480, kAssetsTabH = 422; DWORD g_style = 0;
// Features that are not built yet stay out of sight (their saved values are kept). Flip this to see them.
constexpr bool kShowUnfinished = false;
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
HWND combo_named(int pg, int id, int x, int y, int w, const std::vector<Named>& items, const std::string& chosen) {
    HWND c = combo(pg, id, x, y, w, {}, 0); int at = 0; for (size_t i = 0; i < items.size(); i++) { SendMessageW(c, CB_ADDSTRING, 0, LPARAM(widen(items[i].name).c_str())); if (chosen == items[i].id) at = int(i); }
    SendMessageW(c, CB_SETCURSEL, WPARAM(at), 0); return c;
}
int sel(int id) { return int(SendDlgItemMessageW(g_win, id, CB_GETCURSEL, 0, 0)); }
bool checked(int id) { return GetWindowLongPtrW(GetDlgItem(g_win, id), GWLP_USERDATA) != 0; }
std::string text_of(int id) { wchar_t b[256] = L""; GetDlgItemTextW(g_win, id, b, 256); return narrow(b); }

void rebuild_banner() {   // blend the logo over the current background colour
    if (g_banner_src.empty()) return; g_banner = g_banner_src; int br = GetRValue(g_p.bg), bgc = GetGValue(g_p.bg), bb = GetBValue(g_p.bg);
    for (int i = 0; i < g_bw * g_bh; i++) { unsigned char* q = g_banner.data() + 4 * i; int a = q[3]; unsigned char r = q[0], g = q[1], b = q[2];
        q[0] = static_cast<unsigned char>((b * a + bb * (255 - a)) / 255); q[1] = static_cast<unsigned char>((g * a + bgc * (255 - a)) / 255); q[2] = static_cast<unsigned char>((r * a + br * (255 - a)) / 255); q[3] = 255; }
}

void dark_menus(bool dark) {   // Windows has no documented way; these two exist from Windows 10 1903 on
    using V = LONG(WINAPI*)(OSVERSIONINFOW*); static const bool known = [] { OSVERSIONINFOW v{sizeof v}; const auto f = reinterpret_cast<V>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"))); return f && f(&v) == 0 && v.dwMajorVersion >= 10 && v.dwBuildNumber >= 18362; }();
    if (!known) return; const HMODULE m = GetModuleHandleW(L"uxtheme.dll"); const auto mode = reinterpret_cast<int(WINAPI*)(int)>(reinterpret_cast<void*>(GetProcAddress(m, MAKEINTRESOURCEA(135)))); const auto flush = reinterpret_cast<void(WINAPI*)()>(reinterpret_cast<void*>(GetProcAddress(m, MAKEINTRESOURCEA(136))));
    if (mode && flush) { mode(dark ? 2 : 3); flush(); }
}
void apply_theme() {
    g_p = make_palette(g_set.theme, g_set.accent);
    if (g_bg_brush) DeleteObject(g_bg_brush); if (g_surface_brush) DeleteObject(g_surface_brush);
    g_bg_brush = CreateSolidBrush(g_p.bg); g_surface_brush = CreateSolidBrush(g_p.surface);
    SetClassLongPtrW(g_win, GCLP_HBRBACKGROUND, LONG_PTR(g_bg_brush));
    const wchar_t* combo_theme = g_p.dark ? L"DarkMode_CFD" : L"Explorer"; const wchar_t* list_theme = g_p.dark ? L"DarkMode_Explorer" : L"Explorer";
    for (int id : {kApi, kRatio, kMode, kScale, kRender, kAA, kAds, kPurchases, kTheme, kAccent, kChannel, kMainEvent, kTrackEvent, kMeowathon, kRoad, kMainDays, kTrackDays, kMeowathonDays, kRoadDays, kArena, kCity, kQuestItems, kSoccer, kFireworks, kCarnival, kSideMode}) if (HWND c = GetDlgItem(g_win, id)) SetWindowTheme(c, combo_theme, nullptr);
    for (int id : {kName, kModId, kAuthor, kDescription}) if (HWND c = GetDlgItem(g_win, id)) SetWindowTheme(c, combo_theme, nullptr);
    for (int id : {kAssetList, kAssetPicks}) if (HWND c = GetDlgItem(g_win, id)) SetWindowTheme(c, list_theme, nullptr);
    dark_menus(g_p.dark);
    if (g_mods) SetWindowTheme(g_mods, list_theme, nullptr);
    if (g_progress) { SendMessageW(g_progress, PBM_SETBARCOLOR, 0, g_p.accent); SendMessageW(g_progress, PBM_SETBKCOLOR, 0, g_p.surface); }
    using F = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD); static F dwm = reinterpret_cast<F>(GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmSetWindowAttribute"));
    BOOL d = g_p.dark; if (dwm) dwm(g_win, 20, &d, sizeof d);   // dark title bar
    rebuild_banner(); RedrawWindow(g_win, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);   // tabs included
}

void fit_window(int t) {   // the Events and Mods tabs need more room than the others
    RECT r{0, 0, S(W), S(kTop + (t == 5 ? kModsTabH : t == 3 ? kEventsTabH : t == 4 ? kAssetsTabH : kPlainH))}; AdjustWindowRect(&r, g_style, FALSE);
    SetWindowPos(g_win, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// ---- mod manager
HBITMAP make_icon(const std::vector<unsigned char>& png, int sz) {   // the mod's own icon, scaled to sz x sz with premultiplied alpha
    if (png.empty()) return nullptr; int w, h, c; unsigned char* px = stbi_load_from_memory(png.data(), int(png.size()), &w, &h, &c, 4); if (!px) return nullptr;
    BITMAPINFO bi{}; bi.bmiHeader = {sizeof bi.bmiHeader, sz, -sz, 1, 32, BI_RGB}; void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp) {
        auto* o = static_cast<unsigned char*>(bits);
        for (int y = 0; y < sz; y++) for (int x = 0; x < sz; x++) {
            int x0 = x * w / sz, x1 = std::max(x0 + 1, (x + 1) * w / sz), y0 = y * h / sz, y1 = std::max(y0 + 1, (y + 1) * h / sz); long sr = 0, sg = 0, sb = 0, sa = 0, n = 0;
            for (int yy = y0; yy < y1 && yy < h; yy++) for (int xx = x0; xx < x1 && xx < w; xx++) { const unsigned char* q = px + 4 * (size_t(yy) * w + xx); sr += q[0] * q[3]; sg += q[1] * q[3]; sb += q[2] * q[3]; sa += q[3]; n++; }
            unsigned char* d = o + 4 * (size_t(y) * sz + x); if (!n) n = 1;
            d[0] = static_cast<unsigned char>(sb / 255 / n); d[1] = static_cast<unsigned char>(sg / 255 / n); d[2] = static_cast<unsigned char>(sr / 255 / n); d[3] = static_cast<unsigned char>(sa / n);
        }
    }
    stbi_image_free(px); return bmp;
}

void update_mods_widgets() { if (g_mods_empty) ShowWindow(g_mods_empty, g_tab == 4 && g_mod_list.empty() ? SW_SHOW : SW_HIDE); }

void refresh_mods() {
    if (!g_mods) return;
    int keep = int(SendMessageW(g_mods, LB_GETCURSEL, 0, 0));
    for (HBITMAP b : g_mod_icons) if (b) DeleteObject(b);
    g_mod_icons.clear(); g_mod_list = scan_mods(g_layout); SendMessageW(g_mods, LB_RESETCONTENT, 0, 0);
    for (auto& m : g_mod_list) { SendMessageW(g_mods, LB_ADDSTRING, 0, LPARAM(L"")); g_mod_icons.push_back(make_icon(m.icon_png, S(48))); }
    if (keep >= 0 && keep < int(g_mod_list.size())) SendMessageW(g_mods, LB_SETCURSEL, keep, 0);
    update_mods_widgets(); InvalidateRect(g_mods, nullptr, FALSE);
}
void persist_mods() { std::string e; save_load_order(g_layout, g_mod_list, e); }
int selected_mod() { int i = int(SendMessageW(g_mods, LB_GETCURSEL, 0, 0)); return i >= 0 && i < int(g_mod_list.size()) ? i : -1; }
void toggle_mod(int i) { if (i < 0 || i >= int(g_mod_list.size())) return; if (set_enabled(g_mod_list, size_t(i), !g_mod_list[i].enabled)) persist_mods(); InvalidateRect(g_mods, nullptr, FALSE); }
bool shift_mod(int i, int d, bool save = true) {
    if (i < 0 || !move_mod(g_mod_list, size_t(i), d)) return false;
    std::swap(g_mod_icons[i], g_mod_icons[i + d]); if (save) persist_mods(); SendMessageW(g_mods, LB_SETCURSEL, i + d, 0); InvalidateRect(g_mods, nullptr, FALSE); return true;
}
void remove_mod() {
    int i = selected_mod(); if (i < 0) return; const ModInfo& m = g_mod_list[size_t(i)];
    if (m.in_development) { MessageBoxW(g_win, L"This mod is a folder in mods\\dev, so it is yours to manage. Delete the folder when you no longer need it.", L"Gold Run: Unleashed", MB_ICONINFORMATION); return; }
    if (MessageBoxW(g_win, (L"Remove \"" + widen(m.name) + L"\"?\n\nIt goes to the Recycle Bin.").c_str(), L"Remove mod", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    std::wstring from = m.path.wstring(); from.push_back(L'\0'); SHFILEOPSTRUCTW op{}; op.wFunc = FO_DELETE; op.pFrom = from.c_str(); op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT;
    SHFileOperationW(&op); refresh_mods(); persist_mods();
}

RECT checkbox_rect(const RECT& row) { int bs = S(18); int top = row.top + (row.bottom - row.top - bs) / 2; return RECT{row.left + S(12), top, row.left + S(12) + bs, top + bs}; }

LRESULT CALLBACK list_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    static int drag = -1; static POINT start; static bool moving = false, moved = false;
    switch (msg) {
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; LRESULT hit = SendMessageW(h, LB_ITEMFROMPOINT, 0, lp); int i = LOWORD(hit);
            if (!HIWORD(hit) && i < int(g_mod_list.size())) {
                SendMessageW(h, LB_SETCURSEL, i, 0); SetFocus(h); RECT row; SendMessageW(h, LB_GETITEMRECT, i, LPARAM(&row)); RECT cb = checkbox_rect(row); InflateRect(&cb, S(8), S(14));
                if (PtInRect(&cb, p) || msg == WM_LBUTTONDBLCLK) { toggle_mod(i); return 0; }
                drag = i; start = p; moving = moved = false; SetCapture(h); InvalidateRect(h, nullptr, FALSE); return 0;
            }
            break; }
        case WM_MOUSEMOVE:
            if (drag >= 0) {   // drag a mod up or down to change its place in the order
                POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; if (!moving && std::abs(p.y - start.y) > S(6)) moving = true;
                if (moving) {
                    int n = int(g_mod_list.size()), t; RECT rc; GetClientRect(h, &rc);
                    if (p.y < 0) t = 0; else if (p.y >= rc.bottom) t = n - 1; else { t = LOWORD(SendMessageW(h, LB_ITEMFROMPOINT, 0, lp)); if (t >= n) t = n - 1; }
                    while (drag < t && shift_mod(drag, 1, false)) { drag++; moved = true; }
                    while (drag > t && shift_mod(drag, -1, false)) { drag--; moved = true; }
                }
                return 0;
            }
            break;
        case WM_LBUTTONUP: if (drag >= 0) { ReleaseCapture(); drag = -1; if (moved) persist_mods(); moving = moved = false; return 0; } break;
        case WM_CAPTURECHANGED: drag = -1; break;
        case WM_KEYDOWN:
            if (wp == VK_SPACE) { toggle_mod(selected_mod()); return 0; }
            if ((GetKeyState(VK_CONTROL) & 0x8000) && (wp == VK_UP || wp == VK_DOWN)) { shift_mod(selected_mod(), wp == VK_UP ? -1 : 1); return 0; }
            break;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

void draw_mod_row(const DRAWITEMSTRUCT* d) {
    HDC dc = d->hDC; RECT r = d->rcItem; int i = int(d->itemID);
    if (i < 0 || i >= int(g_mod_list.size())) { FillRect(dc, &r, g_surface_brush); return; }
    const ModInfo& m = g_mod_list[size_t(i)]; bool sel = d->itemState & ODS_SELECTED, bad = !m.problem.empty();
    auto fill = [&](RECT rc, COLORREF c) { HBRUSH b = CreateSolidBrush(c); FillRect(dc, &rc, b); DeleteObject(b); };
    fill(r, sel ? g_p.hot : g_p.surface); fill(RECT{r.left, r.bottom - 1, r.right, r.bottom}, g_p.line); if (sel) fill(RECT{r.left, r.top, r.left + S(3), r.bottom - 1}, g_p.accent);
    SetBkMode(dc, TRANSPARENT);
    // switch
    RECT cb = checkbox_rect(r);
    if (bad) { HBRUSH fb = CreateSolidBrush(mix(g_p.line, g_p.surface, 40)); FrameRect(dc, &cb, fb); DeleteObject(fb); }
    else if (m.enabled) { fill(cb, g_p.accent); HPEN p = CreatePen(PS_SOLID, std::max(2, S(2)), g_p.on_accent); HGDIOBJ o = SelectObject(dc, p);
        MoveToEx(dc, cb.left + S(4), cb.top + S(9), nullptr); LineTo(dc, cb.left + S(8), cb.top + S(13)); LineTo(dc, cb.right - S(4), cb.top + S(5)); SelectObject(dc, o); DeleteObject(p); }
    else { HBRUSH fb = CreateSolidBrush(g_p.muted); FrameRect(dc, &cb, fb); DeleteObject(fb); }
    // icon
    int is = S(48), ix = r.left + S(46), iy = r.top + (r.bottom - r.top - is) / 2;
    if (HBITMAP b = g_mod_icons[size_t(i)]) {
        HDC mem = CreateCompatibleDC(dc); HGDIOBJ old = SelectObject(mem, b); BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA}; AlphaBlend(dc, ix, iy, is, is, mem, 0, 0, is, is, bf); SelectObject(mem, old); DeleteDC(mem);
    } else {   // no icon of its own: the first letter of the name
        RECT ir{ix, iy, ix + is, iy + is}; fill(ir, mix(g_p.surface, g_p.accent, sel ? 18 : 24)); wchar_t ch[2] = {m.name.empty() ? L'?' : wchar_t(std::towupper(unsigned(widen(m.name)[0]))), 0};
        SelectObject(dc, g_big); SetTextColor(dc, g_p.accent); DrawTextW(dc, ch, 1, &ir, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    COLORREF dim = bad ? mix(g_p.muted, g_p.surface, 25) : g_p.muted, mainc = bad ? dim : g_p.text;
    int tx = ix + is + S(14), right = r.right - S(14); SIZE sz{};
    // name, version, author
    std::wstring name = widen(m.name); SelectObject(dc, g_bold); SetTextColor(dc, mainc); GetTextExtentPoint32W(dc, name.c_str(), int(name.size()), &sz);
    RECT nr{tx, r.top + S(9), right - S(40), r.top + S(29)}; DrawTextW(dc, name.c_str(), -1, &nr, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    std::wstring meta = (m.version.empty() ? L"" : L"v" + widen(m.version)) + (m.author.empty() ? L"" : (m.version.empty() ? L"by " : L"   by ") + widen(m.author));
    if (!meta.empty() && tx + sz.cx + S(10) < right - S(60)) { SelectObject(dc, g_font); SetTextColor(dc, dim); RECT mr{tx + sz.cx + S(10), r.top + S(9), right - S(40), r.top + S(29)}; DrawTextW(dc, meta.c_str(), -1, &mr, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX); }
    // position in the order
    SelectObject(dc, g_small); SetTextColor(dc, dim); std::wstring num = L"#" + std::to_wstring(i + 1); RECT pr{right - S(40), r.top + S(11), right, r.top + S(27)}; if (!bad) DrawTextW(dc, num.c_str(), -1, &pr, DT_RIGHT | DT_SINGLELINE | DT_NOPREFIX);
    // description
    SelectObject(dc, g_font); SetTextColor(dc, dim); std::wstring desc = widen(m.description.empty() ? "No description." : m.description); RECT dr{tx, r.top + S(30), right, r.top + S(48)};
    if (!bad) DrawTextW(dc, desc.c_str(), -1, &dr, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    // notices: what this mod does to the base game, and anything wrong
    int x = tx, by = r.top + S(bad ? 31 : 49); SelectObject(dc, g_small);
    auto badge = [&](const std::wstring& t, COLORREF c) {
        SIZE e{}; GetTextExtentPoint32W(dc, t.c_str(), int(t.size()), &e); int w = e.cx + S(14), h = S(17); if (x + w > right) return;
        HPEN pen = CreatePen(PS_SOLID, 1, c); HGDIOBJ op = SelectObject(dc, pen), ob = SelectObject(dc, GetStockObject(NULL_BRUSH)); RoundRect(dc, x, by, x + w, by + h, S(8), S(8)); SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(pen);
        SetTextColor(dc, c); RECT tr{x, by, x + w, by + h}; DrawTextW(dc, t.c_str(), -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX); x += w + S(8); };
    auto note = [&](const std::wstring& t, COLORREF c) { SelectObject(dc, g_font); SetTextColor(dc, c); RECT nr2{x, by - S(1), right, by + S(18)}; DrawTextW(dc, t.c_str(), -1, &nr2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX); };
    if (bad) note(L"Can't load: " + widen(m.problem), g_p.bad);
    else {
        if (m.replaces_base) badge(L"Replaces base game", g_p.warn);
        if (m.in_development) badge(L"In development", g_p.muted);
        if (!m.warning.empty()) note(widen(m.warning), g_p.warn); else if (!m.icon_note.empty()) note(widen(m.icon_note), g_p.muted);
    }
}

void refresh_update_ui();
void show_tab(int t) {
    g_tab = t; fit_window(t); for (int i = 0; i < 7; i++) for (HWND c : g_pages[i]) ShowWindow(c, i == t ? SW_SHOW : SW_HIDE);
    if (g_progress) ShowWindow(g_progress, t == 0 && g_busy ? SW_SHOW : SW_HIDE);
    if (t == 5) refresh_mods();
    update_mods_widgets(); refresh_update_ui(); InvalidateRect(g_win, nullptr, FALSE);
}

bool game_running();
void refresh_status() {
    InstallStatus st = check_install(g_layout); g_ready = st.installed;
    std::wstring t = g_busy ? L"Installing your game" : st.installed ? L"Ready to play" : (st.error.empty() ? L"Game not installed" : widen(st.error));
    std::wstring d;
    if (g_busy) { std::lock_guard<std::mutex> l(g_step_mu); d = widen(g_step); }
    else if (st.installed) d = L"Talking Tom Gold Run " + widen(st.version) + L"   ·   " + widen(g_layout.game().string());
    else d = L"Choose your own Talking Tom Gold Run APK bundle to set the game up. It is copied into the game folder and never leaves your computer.";
    SetWindowTextW(g_status, t.c_str()); SetWindowTextW(g_detail, d.c_str());
    EnableWindow(g_play, game_running() || (st.installed && !g_busy)); EnableWindow(g_install, !g_busy && !game_running());
    SetWindowTextW(g_install, st.installed ? L"Reinstall from APK" : L"Choose APK");
    InvalidateRect(g_win, nullptr, FALSE);
}

void save_all() {   // every launcher and graphics setting goes to settings\*.json; say so if that fails
    std::string e1, e2; bool a = save_graphics(g_layout, g_gfx, e1), b = save_launcher(g_layout, g_set, e2); static bool warned = false;
    if (!(a && b) && !warned) { warned = true; MessageBoxW(g_win, widen("Your settings could not be saved:\n" + (a ? e2 : e1) + "\n\nCheck that the launcher folder is writable.").c_str(), L"Gold Run: Unleashed", MB_ICONWARNING); }
}

// ---- updates. The check runs on a background thread at start; nothing happens when offline or when the project's builds cannot be read.
std::string update_channel() { if (!g_set.update_channel.empty()) return g_set.update_channel; std::string c = channel_of(g_version); return c == "dev" ? "stable" : c; }
void refresh_version() {
    std::string t = g_version == "dev" ? "Local build (updates are off)" : "Build " + g_version; std::string c = GRU_COMMIT; if (!c.empty()) t += "  -  commit " + c;
    switch (g_latest) { case Latest::Checking: t += "  -  checking..."; break; case Latest::Yes: t += "  -  up to date"; break; case Latest::No: t += "  -  update available"; break; case Latest::Failed: t = "Could not check for updates" + (g_check_error.empty() ? std::string() : " (" + g_check_error + ")") + "  -  " + t; break; default: break; }
    if (g_version_text) { SetWindowTextW(g_version_text, widen(t).c_str()); InvalidateRect(g_version_text, nullptr, TRUE); }
}
void refresh_update_ui() {
    bool show = g_update_found && g_tab == 0; if (g_update_text) ShowWindow(g_update_text, show || g_updating ? SW_SHOW : SW_HIDE); if (g_update_btn) ShowWindow(g_update_btn, show && !g_updating ? SW_SHOW : SW_HIDE);
}
void begin_update_download() {
    if (g_updating || !g_update_found || !is_trusted_download(g_update.setup_url)) return;
    g_updating = true; SetWindowTextW(g_update_text, (L"Downloading update " + widen(g_update.tag) + L"...").c_str()); refresh_update_ui();
    ReleaseInfo info = g_update; std::filesystem::path dir = g_layout.cache() / "update";
    std::thread([info, dir] {
        std::error_code ec; std::filesystem::remove_all(dir, ec); std::filesystem::path to = dir / info.setup_name; std::string err;
        int last = -1;
        if (!http_download(widen(info.setup_url), to, [&](double f) { int p = int(f * 100); if (p != last) { last = p; PostMessageW(g_win, WM_UPDATE_PROGRESS, WPARAM(p), 0); } }, err)) { g_update_error = err; PostMessageW(g_win, WM_UPDATE_FAILED, 0, 0); return; }
        if (info.setup_size > 0 && std::filesystem::file_size(to, ec) != std::uintmax_t(info.setup_size)) { g_update_error = "the download has the wrong size"; PostMessageW(g_win, WM_UPDATE_FAILED, 0, 0); return; }
        if (!info.setup_sha256.empty()) {
            Sha256 h; std::ifstream f(to, std::ios::binary); std::vector<char> b(1 << 16);
            while (f.read(b.data(), std::streamsize(b.size())) || f.gcount()) h.update(b.data(), size_t(f.gcount()));
            if (h.hex() != info.setup_sha256) { g_update_error = "the download does not match its checksum"; PostMessageW(g_win, WM_UPDATE_FAILED, 0, 0); return; }
        }
        g_setup = to; PostMessageW(g_win, WM_UPDATE_READY, 0, 0);
    }).detach();
}
void check_for_update(std::string channel) {
    if (channel_of(g_version) == "dev") { PostMessageW(g_win, WM_UPDATE_CHECKED, int(Latest::Dev), 0); return; }
    std::string body, err;
    const bool nightly = channel == "nightly";   // one rolling release, told apart by the commit its tag points to
    std::string ref;
    const bool got = http_get(nightly ? widen(kNightlyReleaseUrl) : std::wstring(L"https://api.github.com/repos/glisteningtwilights/Gold-Run-Unleashed/releases?per_page=100"), body, err) && (!nightly || http_get(widen(kNightlyRefUrl), ref, err));
    if (!got) { g_check_error = err; PostMessageW(g_win, WM_UPDATE_CHECKED, int(Latest::Failed), 0); return; }
    const std::optional<ReleaseInfo> up = nightly ? pick_nightly(parse_nightly(body, ref), g_version, GRU_COMMIT) : pick_update(parse_releases(body), g_version, channel);
    if (up) PostMessageW(g_win, WM_UPDATE_FOUND, 0, LPARAM(new ReleaseInfo(*up)));
    else PostMessageW(g_win, WM_UPDATE_CHECKED, int(Latest::Yes), 0);
}

void sync_widescreen() {
    const bool inWidescreen = g_gfx.widescreen == true;
    if (HWND c = GetDlgItem(g_win, kWidePatches)) EnableWindow(c, inWidescreen); 
}

// ---- the Events tab
constexpr int kDays[] = {1, 2, 3, 5, 7, 10, 14, 21, 30};
struct EventRow { int event, days, ends; Slot Events::*slot; const std::vector<Named>& (*all)(); };
const EventRow kEventRows[] = {{kMainEvent, kMainDays, kMainEnds, &Events::main, main_events}, {kTrackEvent, kTrackDays, kTrackEnds, &Events::track, track_events},
                               {kMeowathon, kMeowathonDays, kMeowathonEnds, &Events::meowathon, meowathon_editions}, {kRoad, kRoadDays, kRoadEnds, &Events::road, road_events}};
int64_t now_ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }
std::wstring ends_text(const Slot& s) {   // when the current round is over, in local time
    if (s.event.empty()) return L""; const int64_t length = s.days * int64_t(86400000), now = now_ms(), first = std::min(s.started, now), end = first + ((now - first) / length + 1) * length;
    const std::time_t t = std::time_t(end / 1000); wchar_t b[64] = L""; if (const std::tm* l = std::localtime(&t)) std::wcsftime(b, 64, L"until %d %b, %H:%M", l); return b;
}
void show_events() {
    for (auto& r : kEventRows) if (HWND c = GetDlgItem(g_win, r.ends)) { SetWindowTextW(c, ends_text(g_events.*r.slot).c_str()); EnableWindow(GetDlgItem(g_win, r.days), !(g_events.*r.slot).event.empty()); }
    bool any = false; for (auto& r : kEventRows) any |= !(g_events.*r.slot).event.empty(); if (HWND c = GetDlgItem(g_win, kRestartEvents)) { EnableWindow(c, any); InvalidateRect(c, nullptr, FALSE); }
    if (HWND c = GetDlgItem(g_win, kRewards)) { EnableWindow(c, !g_events.track.event.empty()); InvalidateRect(c, nullptr, FALSE); }
}
void save_events_ui() { std::string e; if (!save_events(g_layout, g_events, e)) MessageBoxW(g_win, widen("Your event choices could not be saved:\n" + e).c_str(), L"Gold Run: Unleashed", MB_ICONWARNING); }
// Side worlds: the game's own rotation, the player's pick (made in a window of its own), or none.
enum SideMode { kSideDefault, kSideCustom, kSideNone };
std::set<std::string> g_side_pick;   // the player's pick, kept while another choice is on
std::set<std::string> wanted_worlds() { const int mode = sel(kSideMode); return mode == kSideDefault ? default_side_worlds() : mode == kSideCustom ? g_side_pick : std::set<std::string>{}; }
AssetChoices g_assets; std::vector<AssetSource> g_sources;   // what was imported on the Assets tab, and what is used of it
std::vector<std::string> versions_of(const std::string& id) { std::vector<std::string> v; for (auto& s : g_sources) if (s.assets.count(id)) v.push_back(s.version); return v; }
void save_assets_ui() { std::string e; if (!save_asset_choices(g_layout, g_assets, e)) MessageBoxW(g_win, widen("Your choice could not be saved: " + e + ".").c_str(), L"Assets", MB_ICONWARNING); }
// Two lists of things from other versions, the city themes and what missions ask for. They show everything the game has had; what no added APK has is grey.
struct FromVersions { int id; const std::string& key; std::vector<CityTheme> (*all)(const std::vector<AssetSource>&); std::vector<CityTheme> list = {}; int at = 0; };   // key: what it is called among the choices; at: which one it showed last
FromVersions g_lists[] = {{kCity, kCityAsset, city_themes}, {kQuestItems, kQuestAsset, quest_items}};
void show_cities() {
    for (auto& f : g_lists) {
        HWND c = GetDlgItem(g_win, f.id); if (!c) return; f.list = f.all(g_sources); SendMessageW(c, CB_RESETCONTENT, 0, 0); const auto on = g_assets.find(f.key); int at = 0;
        for (size_t i = 0; i < f.list.size(); i++) { SendMessageW(c, CB_ADDSTRING, 0, LPARAM(widen(f.list[i].name).c_str())); if (on != g_assets.end() && on->second == f.list[i].id && f.list[i].there) at = int(i); } f.at = at; SendMessageW(c, CB_SETCURSEL, WPARAM(at), 0);
    }
}
void draw_city(const DRAWITEMSTRUCT* d) {
    const auto& list = g_lists[d->CtlID == kCity ? 0 : 1].list;
    HDC dc = d->hDC; RECT r = d->rcItem; const bool box = d->itemState & ODS_COMBOBOXEDIT, there = d->itemID < list.size() && list[d->itemID].there, on = !box && there && d->itemState & ODS_SELECTED;
    HBRUSH b = CreateSolidBrush(on ? g_p.hot : g_p.surface); FillRect(dc, &r, b); DeleteObject(b); if (d->itemID >= list.size()) return; SetBkMode(dc, TRANSPARENT); SelectObject(dc, g_font); SetTextColor(dc, there ? g_p.text : g_p.muted); r.left += S(4); r.right -= S(6);
    DrawTextW(dc, widen(list[d->itemID].name).c_str(), -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX); if (!there) DrawTextW(dc, L"not added", -1, &r, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}
std::string chosen(int id, const std::vector<Named>& all) { return all[size_t(std::clamp(sel(id), 0, int(all.size()) - 1))].id; }
void read_events() {   // changing an event or how long it lasts starts it from now
    if (!GetDlgItem(g_win, kMainEvent)) return; bool changed = false;
    for (auto& r : kEventRows) {
        Slot& s = g_events.*r.slot; const std::string event = r.all()[size_t(std::max(0, sel(r.event)))].id; const int days = kDays[std::clamp(sel(r.days), 0, int(std::size(kDays)) - 1)];
        if (event == s.event && days == s.days) continue;
        if (r.slot == &Events::track && !event.empty() && event != s.event) { const std::string other = event == "relic-rush" ? "lava-escape" : "relic-rush"; if (g_events.rewards == original_track(other)) g_events.rewards = original_track(event); }   // the player's own rewards are kept
        s = {event, days, now_ms()}; changed = true;
    }
    const std::set<std::string> side = wanted_worlds();
    for (auto& f : g_lists) if (const int look = sel(f.id); look != f.at && look >= 0 && look < int(f.list.size())) {   // only when it was changed: the APK of the one in use may be missing for now
        AssetChoices assets = g_assets; if (f.list[size_t(look)].there) { if (look) assets[f.key] = f.list[size_t(look)].id; else assets.erase(f.key); f.at = look; } else show_cities();   // a grey one: back to what it was
        if (assets != g_assets) { g_assets = assets; save_assets_ui(); } }
    const std::string soccer = chosen(kSoccer, zone_rates()), fireworks = chosen(kFireworks, zone_rates()); const bool carnival = sel(kCarnival) > 0; const bool arena = sel(kArena) > 0, outfits = checked(kOutfits);
    std::set<std::string> offers; for (size_t i = 0; i < shop_offers().size(); i++) if (checked(kOffer + int(i))) offers.insert(shop_offers()[i].id);
    if (offers != g_events.offers || outfits != g_events.outfits) { g_events.offers = offers; g_events.outfits = outfits; changed = true; }
    if (side != g_events.side_worlds || soccer != g_events.soccer || fireworks != g_events.fireworks || carnival != g_events.carnival_props || arena != g_events.arena) { g_events.side_worlds = side; g_events.soccer = soccer; g_events.fireworks = fireworks; g_events.carnival_props = carnival; g_events.arena = arena; changed = true; }
    if (changed) { save_events_ui(); show_events(); }
}
void draw_button(const DRAWITEMSTRUCT* d);
WindowLook window_look() { return {g_win, g_dpi, g_font, g_bold, g_small, g_p.bg, g_p.surface, g_p.text, g_p.muted, g_p.bad, g_bg_brush, g_surface_brush, g_p.dark, draw_button}; }
void side_worlds_ui() {   // choosing worlds also switches to them; none ticked is the same as None
    if (!pick_side_worlds(window_look(), kSideWorld, g_side_pick, [](const std::string& id) { return side_world_there(g_sources, id); })) return;
    SendDlgItemMessageW(g_win, kSideMode, CB_SETCURSEL, g_side_pick.empty() ? kSideNone : kSideCustom, 0); if (g_side_pick.empty()) g_side_pick = default_side_worlds(); read_events();
}
void rewards_ui() {
    const WindowLook look = window_look();
    if (!edit_rewards(look, g_events.track.event, g_events.rewards)) return;
    g_events.track.started = now_ms(); save_events_ui(); show_events();   // the game starts an event with different rewards from the beginning anyway
}
void restart_events_ui() {
    if (MessageBoxW(g_win, L"Start every chosen event again from now?\n\nTokens and rewards you have not claimed in them are lost.", L"Start events again", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    for (auto& r : kEventRows) (g_events.*r.slot).started = now_ms(); save_events_ui(); show_events();
}

// ---- the Assets tab
std::atomic<bool> g_importing{false}; std::string g_import_error, g_import_step;
struct AssetRow { std::string category; int asset; };   // asset -1: the category's own line
std::vector<AssetRow> g_asset_rows;
std::vector<AssetKind> g_kinds;   // what the rows' numbers mean
int chosen_source() { const int i = int(SendDlgItemMessageW(g_win, kAssetList, LB_GETCURSEL, 0, 0)); return i >= 0 && i < int(g_sources.size()) ? i : -1; }
void show_reload() {   // the button does what the chosen version needs
    const int i = chosen_source(); const bool lost = i >= 0 && g_sources[size_t(i)].lost; SetDlgItemTextW(g_win, kReloadAssets, lost ? L"Find APK..." : L"Reload APKs"); for (int id : {kAddAssets, kRemoveAssets, kReloadAssets}) { EnableWindow(GetDlgItem(g_win, id), !g_importing && (id == kAddAssets || !g_sources.empty())); InvalidateRect(GetDlgItem(g_win, id), nullptr, FALSE); }
}
void show_assets() {   // the added versions, and everything found in them
    g_sources = asset_sources(g_layout); g_assets = load_asset_choices(g_layout); g_kinds = asset_kinds(g_sources); show_cities(); HWND list = GetDlgItem(g_win, kAssetList), picks = GetDlgItem(g_win, kAssetPicks); if (!list || !picks) return;
    const int was = int(SendMessageW(picks, LB_GETTOPINDEX, 0, 0)), chosen_row = int(SendMessageW(picks, LB_GETCURSEL, 0, 0)), source = int(SendMessageW(list, LB_GETCURSEL, 0, 0)); g_asset_rows.clear();
    for (size_t i = 0; i < g_kinds.size(); i++) { const AssetKind& a = g_kinds[i]; if (g_asset_rows.empty() || g_asset_rows.back().category != a.category) g_asset_rows.push_back({a.category, -1}); g_asset_rows.push_back({a.category, int(i)}); }
    SendMessageW(list, LB_RESETCONTENT, 0, 0); for (auto& s : g_sources) SendMessageW(list, LB_ADDSTRING, 0, LPARAM(widen(s.version).c_str())); if (!g_sources.empty()) SendMessageW(list, LB_SETCURSEL, WPARAM(std::clamp(source, 0, int(g_sources.size()) - 1)), 0);
    SendMessageW(picks, WM_SETREDRAW, FALSE, 0); SendMessageW(picks, LB_RESETCONTENT, 0, 0); for (auto& r : g_asset_rows) SendMessageW(picks, LB_ADDSTRING, 0, LPARAM(widen(r.asset < 0 ? r.category : g_kinds[size_t(r.asset)].name).c_str()));
    SendMessageW(picks, LB_SETCURSEL, WPARAM(chosen_row < int(g_asset_rows.size()) ? chosen_row : -1), 0); SendMessageW(picks, LB_SETTOPINDEX, WPARAM(was), 0); SendMessageW(picks, WM_SETREDRAW, TRUE, 0); InvalidateRect(picks, nullptr, TRUE); show_reload(); if (g_importing) return;
    const bool lost = std::any_of(g_sources.begin(), g_sources.end(), [](auto& s) { return s.lost; }), old = std::any_of(g_sources.begin(), g_sources.end(), [](auto& s) { return s.old; });
    SetDlgItemTextW(g_win, kAssetNote, g_sources.empty() ? L"Add an APK of an older version to use its looks." : lost ? L"An APK was moved or deleted. It can't be used until you select where it is now." : old ? L"Reload the APKs to get everything this version of the launcher can use." : L"");
}
void draw_source(const DRAWITEMSTRUCT* d) {   // a version, and how much is in it or what is wrong with it
    HDC dc = d->hDC; RECT r = d->rcItem; if (d->itemID >= g_sources.size()) { FillRect(dc, &r, g_surface_brush); return; } const AssetSource& s = g_sources[d->itemID];
    HBRUSH b = CreateSolidBrush(d->itemState & ODS_SELECTED ? g_p.hot : g_p.surface); FillRect(dc, &r, b); DeleteObject(b); SetBkMode(dc, TRANSPARENT); SelectObject(dc, g_font); r.left += S(10); r.right -= S(10);
    SetTextColor(dc, s.lost ? g_p.muted : g_p.text); DrawTextW(dc, widen(s.version).c_str(), -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SetTextColor(dc, s.lost ? g_p.bad : g_p.muted); DrawTextW(dc, s.lost ? L"APK not found" : (std::to_wstring(s.assets.size()) + (s.assets.size() == 1 ? L" asset" : L" assets")).c_str(), -1, &r, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}
void draw_asset_row(const DRAWITEMSTRUCT* d) {   // the name on the left, the version in use on the right
    HDC dc = d->hDC; RECT r = d->rcItem; if (d->itemID >= g_asset_rows.size()) { FillRect(dc, &r, g_surface_brush); return; }
    const AssetRow& row = g_asset_rows[d->itemID]; const bool head = row.asset < 0, on = d->itemState & ODS_SELECTED; HBRUSH b = CreateSolidBrush(on ? g_p.hot : g_p.surface); FillRect(dc, &r, b); DeleteObject(b); SetBkMode(dc, TRANSPARENT);
    RECT t{r.left + S(head ? 10 : 24), r.top, r.right - S(34), r.bottom}; SelectObject(dc, head ? g_bold : g_font); SetTextColor(dc, g_p.text); DrawTextW(dc, widen(head ? row.category : g_kinds[size_t(row.asset)].name).c_str(), -1, &t, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    std::string now; if (!head) { const AssetKind& a = g_kinds[size_t(row.asset)]; now = version_in_use(g_sources, g_assets, a); SelectObject(dc, g_font); SetTextColor(dc, now.empty() ? g_p.muted : g_p.accent); if (now.empty()) now = a.ours ? "Current game" : "APK not found"; if (const OwnIcon* o = a.id == kIcon ? own_icon_in_use(g_assets) : nullptr) { now = o->name; SetTextColor(dc, g_p.accent); }
        if (a.id == kLoading) { if (auto i = g_assets.find(kLoading); i != g_assets.end() && i->second == kOwnImage) { now = "Your image"; SetTextColor(dc, g_p.accent); } } } else { now = "Change all"; SelectObject(dc, g_font); SetTextColor(dc, g_p.muted); }
    DrawTextW(dc, widen(now).c_str(), -1, &t, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    HPEN p = CreatePen(PS_SOLID, std::max(1, S(1)), g_p.muted); HGDIOBJ o = SelectObject(dc, p); const int x = r.right - S(22), y = (r.top + r.bottom) / 2 - S(2); MoveToEx(dc, x, y, nullptr); LineTo(dc, x + S(4), y + S(4)); LineTo(dc, x + S(9), y - S(1)); SelectObject(dc, o); DeleteObject(p);
}
void choose_loading_image() {
    wchar_t file[MAX_PATH] = L""; OPENFILENAMEW o{sizeof o}; o.hwndOwner = g_win; o.lpstrFile = file; o.nMaxFile = MAX_PATH; o.lpstrTitle = L"Choose a loading screen picture";
    o.lpstrFilter = L"Pictures (*.png;*.jpg;*.jpeg;*.webp)\0*.png;*.jpg;*.jpeg;*.webp\0"; o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR; if (!GetOpenFileNameW(&o)) return;
    std::string error; if (!keep_own_loading(g_layout, file, error)) { MessageBoxW(g_win, widen("The picture could not be used: " + error + ".").c_str(), L"Loading screen", MB_ICONWARNING); return; }
    g_assets[kLoading] = kOwnImage; save_assets_ui(); InvalidateRect(GetDlgItem(g_win, kAssetPicks), nullptr, FALSE);
}
void pick_version(int at) {   // a menu with the versions there are; a category's line changes everything in it
    if (at < 0 || at >= int(g_asset_rows.size())) return; HWND picks = GetDlgItem(g_win, kAssetPicks); const AssetRow row = g_asset_rows[size_t(at)]; std::vector<std::string> ids, versions; std::set<std::string> in_use;
    for (auto& r : g_asset_rows) if (r.asset >= 0 && (row.asset < 0 ? r.category == row.category : r.asset == row.asset)) ids.push_back(g_kinds[size_t(r.asset)].id);
    for (auto& s : g_sources) if (!s.lost && std::any_of(ids.begin(), ids.end(), [&](const std::string& id) { return s.assets.count(id) != 0; })) versions.push_back(s.version);
    bool ours = false; for (auto& k : g_kinds) if (std::find(ids.begin(), ids.end(), k.id) != ids.end()) { in_use.insert((k.id == kIcon && own_icon_in_use(g_assets)) || (k.id == kLoading && g_assets[kLoading] == kOwnImage) ? g_assets[k.id] : version_in_use(g_sources, g_assets, k)); ours |= k.ours; }
    HMENU menu = CreatePopupMenu(); auto add = [&](size_t n, const std::string& text, const std::string& v) { AppendMenuW(menu, MF_STRING | (in_use.size() == 1 && in_use.count(v) ? MF_CHECKED : 0), n, widen(text).c_str()); };
    const bool loading = row.asset >= 0 && ids[0] == kLoading;
    if (ours) add(1, "Current game", ""); for (size_t i = 0; i < versions.size(); i++) add(i + 2, versions[i], versions[i]);
    if (row.asset >= 0 && ids[0] == kIcon) { AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); for (size_t i = 0; i < own_icons().size(); i++) add(500 + i, own_icons()[i].name, "own:" + own_icons()[i].id); }   // the others it brings
    if (loading) { AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); add(600, "Choose image...", kOwnImage); }
    std::string unnamed; if (row.asset >= 0) for (auto& s : g_sources) for (auto& k : s.looks) if (k.id == ids[0] && !k.named) unnamed = s.version;
    if (!unnamed.empty()) { HMENU names = CreatePopupMenu(); for (size_t i = 1; i < known_city_names().size(); i++) AppendMenuW(names, MF_STRING, 1000 + i, widen(known_city_names()[i]).c_str()); AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); AppendMenuW(menu, MF_POPUP, UINT_PTR(names), L"This is"); }   // a theme that could not be told
    RECT r{}; SendMessageW(picks, LB_GETITEMRECT, WPARAM(at), LPARAM(&r)); POINT pt{r.right, r.bottom}; ClientToScreen(picks, &pt); const int chose = int(TrackPopupMenu(menu, TPM_RIGHTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, g_win, nullptr)); DestroyMenu(menu); if (!chose) return;
    if (chose == 600) { choose_loading_image(); return; }
    if (chose >= 1000) { g_assets[kNameOf + unnamed] = known_city_names()[size_t(chose - 1000)]; if (auto c = g_assets.find(kCityAsset); c != g_assets.end() && c->second == ids[0]) g_assets.erase(c); save_assets_ui(); show_assets(); return; }
    for (auto& id : ids) { if (chose == 1) { g_assets.erase(id); continue; } if (chose >= 500) { g_assets[id] = "own:" + own_icons()[size_t(chose - 500)].id; continue; } const std::string& v = versions[size_t(chose - 2)]; for (auto& s : g_sources) if (s.version == v && s.assets.count(id)) g_assets[id] = v; }   // those the version does not have stay as they are
    save_assets_ui(); show_cities(); InvalidateRect(picks, nullptr, FALSE);
    if (auto i = g_assets.find(kLoading); i == g_assets.end() || i->second != kOwnImage) { std::error_code none; std::filesystem::remove(own_loading_file(g_layout), none); }   // not kept once something else is chosen
}
LRESULT CALLBACK picks_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_LBUTTONUP) { const LRESULT done = DefSubclassProc(h, msg, wp, lp); const LRESULT hit = SendMessageW(h, LB_ITEMFROMPOINT, 0, lp); if (!HIWORD(hit)) pick_version(int(LOWORD(hit))); return done; }
    if (msg == WM_GETDLGCODE && wp == VK_RETURN) return DLGC_WANTALLKEYS; if (msg == WM_KEYDOWN && (wp == VK_RETURN || wp == VK_SPACE)) { pick_version(int(SendMessageW(h, LB_GETCURSEL, 0, 0))); return 0; }
    return DefSubclassProc(h, msg, wp, lp);
}
const wchar_t* const kApkFilter = L"APK files (*.apk;*.apkm;*.xapk;*.apks)\0*.apk;*.apkm;*.xapk;*.apks\0All files\0*.*\0";
void read_apks(const std::vector<std::pair<std::filesystem::path, std::string>>& list) {   // each with the version it has to be, or ""
    if (g_importing || list.empty()) return; g_importing = true; g_import_error.clear(); show_assets();
    std::thread([list] {
        std::string errors; for (size_t i = 0; i < list.size(); i++) { std::string version, err; const std::string count = list.size() > 1 ? std::to_string(i + 1) + " of " + std::to_string(list.size()) + ": " : "";
            if (!import_assets(g_layout, list[i].first, list[i].second, [&](const std::string& s, double f) { { std::lock_guard<std::mutex> l(g_step_mu); g_import_step = count + s + "   " + std::to_string(int(f * 100)) + "%"; } PostMessageW(g_win, WM_ASSETS_PROGRESS, 0, 0); }, version, err)) errors += (errors.empty() ? "" : "\n\n") + narrow(list[i].first.filename().wstring()) + "\n" + err + "."; }
        g_import_error = errors; PostMessageW(g_win, WM_ASSETS_DONE, 0, 0); }).detach();
}
void add_assets_ui() {   // one or more at a time
    std::vector<wchar_t> files(32768, 0); OPENFILENAMEW o{sizeof o}; o.hwndOwner = g_win; o.lpstrFile = files.data(); o.nMaxFile = DWORD(files.size()); o.lpstrTitle = L"Choose APKs of other versions";
    o.lpstrFilter = kApkFilter; o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_NOCHANGEDIR; if (!GetOpenFileNameW(&o)) return;
    std::vector<std::filesystem::path> list; const std::wstring first = files.data(); for (const wchar_t* p = files.data() + first.size() + 1; *p; p += std::wcslen(p) + 1) list.push_back(std::filesystem::path(first) / p); if (list.empty()) list.push_back(first);   // a folder and names, or one full path
    std::vector<std::pair<std::filesystem::path, std::string>> jobs; for (auto& f : list) jobs.push_back({f, ""}); read_apks(jobs);
}
void reload_assets_ui() {   // reads the APKs again; for one that is gone, asks where it is now
    const int i = chosen_source(); if (i < 0) return; std::vector<std::pair<std::filesystem::path, std::string>> jobs;
    if (g_sources[size_t(i)].lost) {
        wchar_t file[32768] = L""; const std::wstring title = L"Where is the APK of version " + widen(g_sources[size_t(i)].version) + L"?"; OPENFILENAMEW o{sizeof o}; o.hwndOwner = g_win; o.lpstrFile = file; o.nMaxFile = DWORD(std::size(file)); o.lpstrTitle = title.c_str(); o.lpstrFilter = kApkFilter; o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetOpenFileNameW(&o)) return; jobs.push_back({file, g_sources[size_t(i)].version});
    } else for (auto& s : g_sources) if (!s.lost) jobs.push_back({s.apk, s.version});
    read_apks(jobs);
}
void remove_assets_ui() {
    const int i = chosen_source(); if (i < 0) return; const std::string v = g_sources[size_t(i)].version;
    if (MessageBoxW(g_win, widen("Remove the assets of version " + v + "?\n\nWhatever uses them goes back to the current game's look.").c_str(), L"Remove assets", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    std::string e; if (!remove_assets(g_layout, v, e)) MessageBoxW(g_win, widen("They could not be removed: " + e).c_str(), L"Remove assets", MB_ICONWARNING); show_assets(); save_asset_choices(g_layout, g_assets, e);
}

void read_controls() {   // only controls that are on screen are read; everything else keeps its saved value
    static const char* apis[] = {"d3d11", "native-opengl", "native-vulkan"}; static const char* themes[] = {"dark", "light", "system"};
    static const char* accents[] = {"blue", "teal", "green", "violet", "coral", "gold"}; static const double scales[] = {0.75, 1.0, 1.25, 1.5, 2.0}; static const double renders[] = {1.0, 1.5, 2.0, 3.0}; static const char* aas[] = {"off", "lite", "fxaa", "smaa"};
    auto has = [](int id) { return GetDlgItem(g_win, id) != nullptr; };
    if (has(kApi)) g_gfx.api = apis[std::clamp(sel(kApi), 0, 2)];
    if (has(kRatio)) g_gfx.aspect = Aspect(std::max(0, sel(kRatio)));
    if (has(kMode)) g_gfx.window_mode = sel(kMode) > 0 ? "borderless" : "windowed";
    if (has(kScale)) g_gfx.scale = scales[std::max(0, sel(kScale))];
    if (has(kRender)) g_gfx.render_scale = renders[std::clamp(sel(kRender), 0, 3)];
    if (has(kAA)) g_gfx.anti_aliasing = aas[std::clamp(sel(kAA), 0, 3)];
    if (has(kVsync)) g_gfx.vsync = checked(kVsync);
    if (has(kWide)) g_gfx.widescreen = checked(kWide); sync_widescreen();
    if (has(kWidePatches)) g_gfx.widescreen_patches = checked(kWidePatches);
    if (has(kFps)) { static const int caps[] = {30, 60, 90, 120}; g_gfx.frame_limit = caps[std::clamp(sel(kFps), 0, 3)]; }
    read_events();
    if (has(kDiscord)) g_set.discord_presence = checked(kDiscord);
    if (has(kDebug)) g_set.debug_console = checked(kDebug);
    if (has(kDebugMenu)) g_set.debug_menu = checked(kDebugMenu);
    if (has(kAutoUpdate)) g_set.auto_update = checked(kAutoUpdate);
    if (has(kChannel)) g_set.update_channel = sel(kChannel) == 2 ? "nightly" : sel(kChannel) == 1 ? "prerelease" : "stable";
    static const char* offers[] = {"give", "ask", "off"};   // Instant, Ask, Offline
    if (has(kAds)) g_set.ads = offers[std::clamp(sel(kAds), 0, 2)];
    if (has(kPurchases)) g_set.purchases = offers[std::clamp(sel(kPurchases), 0, 2)];
    if (has(kTheme)) g_set.theme = themes[std::max(0, sel(kTheme))];
    if (has(kAccent)) g_set.accent = accents[std::max(0, sel(kAccent))];
    save_all();
}

// The window icon comes from the player's own APK (never shipped in this repo): copy it out once into the game folder.
std::filesystem::path ensure_icon() {
    std::filesystem::path icon = g_layout.game() / "app_icon.png"; std::error_code ec;
    if (std::filesystem::exists(icon, ec)) return icon;
    mz_zip_archive z{}; if (!mz_zip_reader_init_file(&z, g_layout.apk().string().c_str(), 0)) return {};
    std::filesystem::path out;
    for (const char* n : {"res/mipmap-xxxhdpi-v4/app_icon.png", "res/mipmap-xxhdpi-v4/app_icon.png", "res/mipmap-xhdpi-v4/app_icon.png"}) {
        int idx = mz_zip_reader_locate_file(&z, n, nullptr, 0); if (idx < 0) continue;
        size_t sz = 0; void* buf = mz_zip_reader_extract_to_heap(&z, mz_uint(idx), &sz, 0); if (!buf) continue;
        std::ofstream f(icon, std::ios::binary | std::ios::trunc); f.write(static_cast<const char*>(buf), std::streamsize(sz)); mz_free(buf);
        if (f) out = icon; break;
    }
    mz_zip_reader_end(&z); return out;
}

std::wstring time_now(const wchar_t* format) { SYSTEMTIME t; GetLocalTime(&t); wchar_t b[64]; swprintf(b, 64, format, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond); return b; }

HANDLE g_game = nullptr; DWORD g_game_pid = 0; ULONGLONG g_stop_asked = 0;
bool game_running() { if (!g_game) return false; if (WaitForSingleObject(g_game, 0) == WAIT_TIMEOUT) return true; CloseHandle(g_game); g_game = nullptr; return false; }
void update_play() {   // one game at a time: while it runs the big button stops it
    static int last = -1; int now = game_running() ? 1 : 0; if (now == last) return; last = now;
    SetWindowTextW(g_play, now ? L"Stop game" : L"Play"); EnableWindow(g_play, now || (g_ready && !g_busy)); EnableWindow(g_install, !now && !g_busy); InvalidateRect(g_play, nullptr, FALSE);
}
void stop_game() {   // ask the game window to close (it saves as it goes); end it if it has not closed a few seconds later
    if (!game_running()) return; g_stop_asked = GetTickCount64();
    EnumWindows([](HWND w, LPARAM) -> BOOL { DWORD pid = 0; GetWindowThreadProcessId(w, &pid); if (pid == g_game_pid) PostMessageW(w, WM_CLOSE, 0, 0); return TRUE; }, 0);
}
void play() {
    if (game_running()) { stop_game(); return; }
    if (g_importing && std::any_of(g_sources.begin(), g_sources.end(), [](auto& s) { return s.old && !s.lost; })) { MessageBoxW(g_win, L"The APKs of your assets are still being read. That takes about a minute; the Assets tab shows how far it is.", L"Play", MB_ICONINFORMATION); return; }
    read_controls(); const bool plan = g_events.any() || g_set.purchases != "off"; if (std::error_code none; plan && !std::filesystem::exists(events_file(g_layout), none)) save_events_ui();   // the shop's extras are on from the start
    std::filesystem::path swapped; std::string wrong; g_assets = load_asset_choices(g_layout);
    { const HCURSOR before = SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32514))); const bool ok = build_assets(g_layout, g_assets, g_gfx.widescreen && g_gfx.widescreen_patches, swapped, wrong); SetCursor(before);   // a moment, and only after a change
      if (!ok) MessageBoxW(g_win, widen("The game starts with its own looks, because the chosen assets could not be used: " + wrong + ".").c_str(), L"Assets", MB_ICONWARNING); }
    std::filesystem::path icon = picture_in_use(g_layout, kIcon), loading = picture_in_use(g_layout, kLoading); if (icon.empty()) icon = ensure_icon(); WindowSize ws = window_size(g_gfx); std::wstring exe = g_layout.player_exe().wstring();
    std::wstring cmd = L"\"" + exe + L"\" --libs \"" + (g_layout.libs() / "arm64-v8a").wstring() + L"\" --data \"" + g_layout.data().wstring() + L"\" --user \"" + g_layout.saves().wstring() +
        L"\" --cache \"" + g_layout.cache().wstring() + L"\" --apk \"" + g_layout.apk().wstring() + (swapped.empty() ? L"" : L"\" --assets \"" + swapped.wstring()) + L"\" --log \"" + (g_layout.logs() / "player.log").wstring() + L"\" --backend " + widen(g_gfx.api) +
        L" --width " + std::to_wstring(ws.width) + L" --height " + std::to_wstring(ws.height) + L" --aa " + widen(g_gfx.anti_aliasing) + L" --render-scale " + std::to_wstring(g_gfx.render_scale) + L" --fps " + std::to_wstring(g_gfx.frame_limit) + L" --window-mode " + widen(g_gfx.window_mode) + (g_gfx.aspect == Aspect::Unlocked ? L" --free" : L"") + (g_gfx.widescreen ? L" --widescreen" : L"") + (g_gfx.widescreen && g_gfx.widescreen_patches ? L" --widescreen-patches" : L"") + (plan ? L" --event-plan \"" + events_file(g_layout).wstring() + L"\"" : L"") + L" --ads " + widen(g_set.ads) + L" --purchases " + widen(g_set.purchases) + (g_set.debug_console ? L" --debug" : L"") + (icon.empty() ? L"" : L" --icon \"" + icon.wstring() + L"\"") + (loading.empty() ? L"" : L" --loading \"" + loading.wstring() + L"\"") + (city_has_snow(g_layout, g_assets) ? L"" : L" --no-city-snow");
    if (g_has_debug_menu && g_set.debug_menu) cmd += L" --debug-menu";
    { std::error_code none; std::filesystem::remove(g_layout.cache() / L"before-cheats.zip", none); }   // left by builds that backed up for the debug menu
    STARTUPINFOW si{sizeof si}; PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, g_layout.runtime().c_str(), &si, &pi)) { MessageBoxW(g_win, L"Could not start the game window (runtime\\GoldRun.exe).", L"Gold Run: Unleashed", MB_ICONERROR); return; }
    CloseHandle(pi.hThread); g_game = pi.hProcess; g_game_pid = pi.dwProcessId; g_stop_asked = 0; update_play();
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

// ---- save backups
bool saves_free(HWND owner) {   // the game keeps its save in memory and writes it as it goes, so it must be closed (also one that an earlier launcher started)
    if (!game_running() && !FindWindowW(L"GoldRunUnleashedWindow", nullptr)) return true;
    MessageBoxW(owner, L"Close the game first, then try again.", L"Gold Run: Unleashed", MB_ICONINFORMATION); return false;
}
void export_saves_ui(HWND owner) {
    if (!saves_free(owner)) return;
    if (!has_saves(g_layout)) { MessageBoxW(owner, L"There are no saves yet. Play the game first.", L"Export saves", MB_ICONINFORMATION); return; }
    wchar_t file[MAX_PATH]; swprintf(file, MAX_PATH, L"Gold Run saves %ls.zip", time_now(L"%04d-%02d-%02d").c_str());
    OPENFILENAMEW o{sizeof o}; o.hwndOwner = owner; o.lpstrFile = file; o.nMaxFile = MAX_PATH; o.lpstrFilter = L"Save backup (*.zip)\0*.zip\0"; o.lpstrDefExt = L"zip"; o.lpstrTitle = L"Export saves"; o.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&o)) return;
    std::string err; if (export_saves(g_layout, file, narrow(time_now(L"%04d-%02d-%02d %02d:%02d")), err)) MessageBoxW(owner, (std::wstring(L"Your saves were exported to\n\n") + file).c_str(), L"Export saves", MB_ICONINFORMATION);
    else MessageBoxW(owner, widen(err).c_str(), L"Could not export", MB_ICONERROR);
}
void import_saves_ui(HWND owner) {
    if (!saves_free(owner)) return;
    wchar_t file[MAX_PATH] = L""; OPENFILENAMEW o{sizeof o}; o.hwndOwner = owner; o.lpstrFile = file; o.nMaxFile = MAX_PATH; o.lpstrFilter = L"Save backup (*.zip)\0*.zip\0"; o.lpstrTitle = L"Import saves"; o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&o)) return;
    BackupInfo info; std::string err; if (!check_backup(file, info, err)) { MessageBoxW(owner, widen(err).c_str(), L"Could not import", MB_ICONERROR); return; }
    const bool replaces = has_saves(g_layout); std::wstring ask = L"Import the saves from this backup?";
    if (!info.created.empty()) ask += L"\n\nMade on " + widen(info.created) + L".";
    if (info.game_version != supported_build().version) ask += L"\n\nIt comes from a different game version (" + widen(info.game_version) + L"), so it may not work properly.";
    if (replaces) ask += L"\n\nThis replaces your current progress. A copy of it goes into the backups folder first, so you can go back.";
    if (MessageBoxW(owner, ask.c_str(), L"Import saves", MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) != IDOK || !saves_free(owner)) return;
    const std::filesystem::path copy = g_layout.backups() / (L"Before import " + time_now(L"%04d-%02d-%02d %02d-%02d-%02d") + L".zip");
    if (!import_saves(g_layout, file, copy, narrow(time_now(L"%04d-%02d-%02d %02d:%02d")), err)) { MessageBoxW(owner, widen(err).c_str(), L"Could not import", MB_ICONERROR); return; }
    MessageBoxW(owner, replaces ? (L"Your saves were imported. The previous ones were kept in\n\n" + copy.wstring()).c_str() : L"Your saves were imported.", L"Import saves", MB_ICONINFORMATION);
}

void backups_ui() { show_backups(window_look(), g_layout, {saves_free, export_saves_ui, import_saves_ui}); }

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
    if (id == kVsync || id == kWide || id == kWidePatches || (id >= kOffer && id <= kOutfits) || (id >= kSideWorld && id < kSideWorldEnd) || id == kDebug || id == kDebugMenu || id == kDiscord || id == kAutoUpdate) {   // checkbox
        FillRect(dc, &r, g_bg_brush); bool on = GetWindowLongPtrW(d->hwndItem, GWLP_USERDATA) != 0;
        int bs = S(16), top = (r.bottom - r.top - bs) / 2; RECT box{r.left, top, r.left + bs, top + bs};
        HBRUSH b = CreateSolidBrush(on ? (off ? g_p.line : g_p.accent) : (hot && !off ? g_p.hot : g_p.surface)); FillRect(dc, &box, b); DeleteObject(b);
        if (!on) { HBRUSH fb = CreateSolidBrush(g_p.line); FrameRect(dc, &box, fb); DeleteObject(fb); }
        else { HPEN p = CreatePen(PS_SOLID, std::max(2, S(2)), off ? g_p.muted : g_p.on_accent); HGDIOBJ o = SelectObject(dc, p);
            MoveToEx(dc, box.left + S(3), box.top + S(8), nullptr); LineTo(dc, box.left + S(7), box.top + S(12)); LineTo(dc, box.right - S(3), box.top + S(4)); SelectObject(dc, o); DeleteObject(p); }
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, off ? g_p.muted : g_p.text); RECT tr{r.left + bs + S(10), r.top, r.right, r.bottom}; SelectObject(dc, g_font);
        DrawTextW(dc, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (d->itemState & ODS_FOCUS) { RECT fr{box.left - 2, box.top - 2, box.right + 2, box.bottom + 2}; DrawFocusRect(dc, &fr); }
        return;
    }
    bool primary = id == kPlay || id == kCreate || id == kUpdate || id == kPopInstall || id == IDOK;
    COLORREF fill = off ? (primary ? mix(g_p.accent, g_p.bg, 65) : g_p.surface) : primary ? (down ? g_p.accent_down : hot ? g_p.accent_hot : g_p.accent) : (down ? g_p.line : hot ? g_p.hot : g_p.surface);
    HBRUSH b = CreateSolidBrush(fill); FillRect(dc, &r, b); DeleteObject(b);
    if (!primary) { HBRUSH fb = CreateSolidBrush(g_p.line); FrameRect(dc, &r, fb); DeleteObject(fb); }
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, off ? mix(g_p.muted, g_p.bg, 30) : primary ? g_p.on_accent : g_p.text); SelectObject(dc, id == kPlay ? g_big : g_font);
    DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    if (d->itemState & ODS_FOCUS && !primary) { RECT fr = r; InflateRect(&fr, -3, -3); DrawFocusRect(dc, &fr); }
}

// ---- the "update available" window: what the new version is, when it came out, its notes, and three ways to answer
HWND g_popup = nullptr; bool g_popup_shown = false, g_manual_check = false;
void begin_update_download();
void close_popup() { EnableWindow(g_win, TRUE); if (g_popup) { HWND p = g_popup; g_popup = nullptr; DestroyWindow(p); } SetForegroundWindow(g_win); }
std::wstring popup_date(const std::string& iso) {   // "2026-12-17T21:13:41Z" (UTC) shown as local time
    SYSTEMTIME u{}; int y, mo, d, hh, mi, ss; if (std::sscanf(iso.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &hh, &mi, &ss) != 6) return L"";
    u.wYear = WORD(y); u.wMonth = WORD(mo); u.wDay = WORD(d); u.wHour = WORD(hh); u.wMinute = WORD(mi); u.wSecond = WORD(ss);
    SYSTEMTIME l{}; if (!SystemTimeToTzSpecificLocalTime(nullptr, &u, &l)) l = u;
    static const wchar_t* months[] = {L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec"};
    wchar_t b[64]; swprintf(b, 64, L"%d %ls %d, %02d:%02d", int(l.wDay), months[std::clamp(int(l.wMonth), 1, 12) - 1], int(l.wYear), int(l.wHour), int(l.wMinute)); return b;
}
std::wstring popup_notes(const std::string& body) {   // the release notes without the download list, in plain text
    std::string t = body; size_t cut = t.find("### Downloads"); if (cut != std::string::npos) t.resize(cut);
    std::string out, line; t += "\n";
    for (char c : t) { if (c == '\r') continue; if (c != '\n') { line += c; continue; }
        size_t p; while ((p = line.find("**")) != std::string::npos) line.erase(p, 2);
        size_t h = 0; while (h < line.size() && line[h] == '#') h++; if (h) line.erase(0, h + (h < line.size() && line[h] == ' ' ? 1 : 0));
        out += line + "\r\n"; line.clear(); }
    while (out.size() >= 4 && out.compare(out.size() - 4, 4, "\r\n\r\n") == 0) out.resize(out.size() - 2);
    return widen(out);
}
LRESULT CALLBACK popup_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND: { RECT r; GetClientRect(h, &r); FillRect(HDC(wp), &r, g_bg_brush); return 1; }
        case WM_CTLCOLORSTATIC: { HDC dc = HDC(wp); SetBkColor(dc, g_p.bg); SetTextColor(dc, GetDlgCtrlID(HWND(lp)) == kPopInfo ? g_p.muted : g_p.text); return LRESULT(g_bg_brush); }
        case WM_CTLCOLOREDIT: { HDC dc = HDC(wp); SetBkColor(dc, g_p.surface); SetTextColor(dc, g_p.text); return LRESULT(g_surface_brush); }
        case WM_DRAWITEM: draw_button(reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE;
        case WM_COMMAND: {
            int id = LOWORD(wp);
            if (id == kPopInstall) { close_popup(); if (g_layout.installed) { if (game_running()) MessageBoxW(g_win, L"Close the game first, then press Update now.", L"Gold Run: Unleashed", MB_ICONINFORMATION); else begin_update_download(); } else ShellExecuteW(g_win, L"open", widen(g_update.page_url).c_str(), nullptr, nullptr, SW_SHOW); }
            else if (id == kPopLater) close_popup();
            else if (id == kPopIgnore) { close_popup(); g_set.auto_update = false; if (HWND c = GetDlgItem(g_win, kAutoUpdate)) { SetWindowLongPtrW(c, GWLP_USERDATA, 0); InvalidateRect(c, nullptr, FALSE); } save_all(); }
            return 0; }
        case WM_CLOSE: close_popup(); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
void show_update_popup() {
    if (g_popup) return; g_popup_shown = true;
    static bool registered = false; if (!registered) { registered = true; WNDCLASSW wc{}; wc.lpfnWndProc = popup_proc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"GoldRunUnleashedUpdate"; wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1)); wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); RegisterClassW(&wc); }
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN; const int pw = 540, ph = 430; RECT r{0, 0, S(pw), S(ph)}; AdjustWindowRect(&r, style, FALSE);
    RECT wr; GetWindowRect(g_win, &wr); int x = wr.left + ((wr.right - wr.left) - (r.right - r.left)) / 2, y = wr.top + ((wr.bottom - wr.top) - (r.bottom - r.top)) / 2;
    g_popup = CreateWindowW(L"GoldRunUnleashedUpdate", L"Update available", style, x, std::max(y, 0), r.right - r.left, r.bottom - r.top, g_win, nullptr, GetModuleHandleW(nullptr), nullptr);
    auto ctl = [&](const wchar_t* cls, const wchar_t* text, DWORD st, int cx, int cy, int cw, int ch, int id, HFONT f) {
        HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | st, S(cx), S(cy), S(cw), S(ch), g_popup, reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr); SendMessageW(c, WM_SETFONT, WPARAM(f), TRUE); return c; };
    ctl(L"STATIC", L"A new version is available", SS_NOPREFIX, 20, 18, 500, 26, kPopTitle, g_big);
    ctl(L"STATIC", widen("Version  " + g_update.tag).c_str(), SS_NOPREFIX | SS_ENDELLIPSIS, 20, 54, 500, 20, kPopTitle + 100, g_bold);
    std::wstring when = popup_date(g_update.published_at); ctl(L"STATIC", (L"Released  " + when + L"        You have  " + widen(g_version)).c_str(), SS_NOPREFIX | SS_ENDELLIPSIS, 20, 76, 500, 20, kPopInfo, g_font);
    HWND notes = ctl(L"EDIT", L"", WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, 20, 108, 500, 250, kPopNotes, g_font);
    SetWindowTextW(notes, popup_notes(g_update.body).c_str()); SetWindowTheme(notes, g_p.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    HWND b1 = ctl(L"BUTTON", g_layout.installed ? L"Install update" : L"Open download page", BS_OWNERDRAW | WS_TABSTOP, 20, 374, 160, 38, kPopInstall, g_bold);
    ctl(L"BUTTON", L"Close for now", BS_OWNERDRAW | WS_TABSTOP, 190, 374, 150, 38, kPopLater, g_font); ctl(L"BUTTON", L"Ignore (turn updates off)", BS_OWNERDRAW | WS_TABSTOP, 350, 374, 170, 38, kPopIgnore, g_font);
    using F = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD); static F dwm = reinterpret_cast<F>(GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmSetWindowAttribute")); BOOL d = g_p.dark; if (dwm) dwm(g_popup, 20, &d, sizeof d);
    EnableWindow(g_win, FALSE); ShowWindow(g_popup, SW_SHOW); SetFocus(b1);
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
        case WM_SETCURSOR: if (GetDlgCtrlID(HWND(wp)) == kInvite) { SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32649) /* IDC_HAND */)); return TRUE; } break;
        case WM_CTLCOLORSTATIC: { HDC dc = HDC(wp); HWND c = HWND(lp); int id = GetDlgCtrlID(c); SetBkColor(dc, id == kModsEmpty ? g_p.surface : g_p.bg);
            SetTextColor(dc, id == kInvite ? g_p.accent : id == kVersion ? (g_latest == Latest::Yes ? g_p.good : (g_latest == Latest::No || g_latest == Latest::Failed) ? g_p.bad : g_p.muted) : id == kStatus ? (g_ready ? g_p.good : g_p.text) : (id == kHeading || (id >= kMainEnds && id <= kRoadEnds) || id == kDetail || id == kCreateResult || id == kModsHint || id == kModsEmpty) ? g_p.muted : g_p.text); return LRESULT(id == kModsEmpty ? g_surface_brush : g_bg_brush); }
        case WM_CTLCOLORLISTBOX: case WM_CTLCOLOREDIT: { HDC dc = HDC(wp); SetBkColor(dc, g_p.surface); SetTextColor(dc, g_p.text); return LRESULT(g_surface_brush); }
        case WM_MEASUREITEM: { auto* mi = reinterpret_cast<MEASUREITEMSTRUCT*>(lp); if (mi->CtlID == kModList) { mi->itemHeight = UINT(S(kRow)); return TRUE; } break; }
        case WM_DRAWITEM: { auto* di = reinterpret_cast<DRAWITEMSTRUCT*>(lp); if (di->CtlID == kModList) draw_mod_row(di); else if (di->CtlID == kAssetPicks) draw_asset_row(di); else if (di->CtlID == kCity || di->CtlID == kQuestItems) draw_city(di); else if (di->CtlID == kAssetList) draw_source(di); else draw_button(di); return TRUE; }
        case WM_TIMER: { if (g_stop_asked && game_running() && GetTickCount64() - g_stop_asked > 4000) { TerminateProcess(g_game, 0); g_stop_asked = 0; } update_play(); POINT p; GetCursorPos(&p); HWND w = WindowFromPoint(p); if (w != g_hover) { HWND old = g_hover; g_hover = w; if (old) InvalidateRect(old, nullptr, FALSE); if (w) InvalidateRect(w, nullptr, FALSE); } return 0; }
        case WM_COMMAND: {
            int id = LOWORD(wp), code = HIWORD(wp);
            if (id >= kTabHome && id <= kTabCreator && code == BN_CLICKED) { show_tab(id - kTabHome); for (int t = kTabHome; t <= kTabCreator; t++) InvalidateRect(GetDlgItem(h, t), nullptr, FALSE); }
            else if (id == kInstall && code == BN_CLICKED) start_install();
            else if (id == kInvite && code == STN_CLICKED) ShellExecuteW(h, L"open", L"https://discord.gg/qMBw89yzd2", nullptr, nullptr, SW_SHOW);
            else if (id == kPlay && code == BN_CLICKED) play();
            else if (id == kUpdate && code == BN_CLICKED) { if (g_layout.installed) { if (game_running()) MessageBoxW(h, L"Close the game first, then update.", L"Gold Run: Unleashed", MB_ICONINFORMATION); else begin_update_download(); } else ShellExecuteW(h, L"open", widen(g_update.page_url).c_str(), nullptr, nullptr, SW_SHOW); }
            else if (id == kCheckUpdate && code == BN_CLICKED) { if (!g_updating && g_latest != Latest::Checking) { g_manual_check = true; g_latest = Latest::Checking; refresh_version(); std::thread(check_for_update, update_channel()).detach(); } }
            else if (id == kOpenFolder) ShellExecuteW(h, L"open", g_layout.root.c_str(), nullptr, nullptr, SW_SHOW);
            else if (id == kRewards && code == BN_CLICKED) rewards_ui();
            else if (id == kSideEdit && code == BN_CLICKED) side_worlds_ui();
            else if (id == kAddAssets && code == BN_CLICKED) add_assets_ui();
            else if (id == kRemoveAssets && code == BN_CLICKED) remove_assets_ui();
            else if (id == kReloadAssets && code == BN_CLICKED) reload_assets_ui();
            else if (id == kAssetList && code == LBN_SELCHANGE) show_reload();
            else if (id == kRestartEvents && code == BN_CLICKED) restart_events_ui();
            else if (id == kBackups && code == BN_CLICKED) backups_ui();
            else if (id == kOpenLogs) ShellExecuteW(h, L"open", g_layout.logs().c_str(), nullptr, nullptr, SW_SHOW);
            else if (id == kModUp && code == BN_CLICKED) shift_mod(selected_mod(), -1);
            else if (id == kModDown && code == BN_CLICKED) shift_mod(selected_mod(), 1);
            else if (id == kRemoveMod && code == BN_CLICKED) remove_mod();
            else if (id == kOpenMods) ShellExecuteW(h, L"open", g_layout.mods().c_str(), nullptr, nullptr, SW_SHOW);
            else if (id == kOpenDev) { std::error_code ec; std::filesystem::create_directories(g_layout.mods() / "dev", ec); ShellExecuteW(h, L"open", (g_layout.mods() / "dev").c_str(), nullptr, nullptr, SW_SHOW); }
            else if (id == kCreate && code == BN_CLICKED) make_mod();
            else if (id == kImportMod) {
                wchar_t file[MAX_PATH] = L""; OPENFILENAMEW o{sizeof o}; o.hwndOwner = h; o.lpstrFile = file; o.nMaxFile = MAX_PATH; o.lpstrFilter = L"Mods (*.tompack)\0*.tompack\0"; o.Flags = OFN_FILEMUSTEXIST;
                if (GetOpenFileNameW(&o)) { std::error_code ec; std::filesystem::copy_file(file, g_layout.mods() / std::filesystem::path(file).filename(), std::filesystem::copy_options::overwrite_existing, ec); refresh_mods(); }
            } else if (id == kVsync || id == kWide || id == kWidePatches || (id >= kOffer && id <= kOutfits) || (id >= kSideWorld && id < kSideWorldEnd) || id == kDebug || id == kDebugMenu || id == kDiscord || id == kAutoUpdate) {
                HWND c = GetDlgItem(h, id); SetWindowLongPtrW(c, GWLP_USERDATA, !GetWindowLongPtrW(c, GWLP_USERDATA)); InvalidateRect(c, nullptr, FALSE); read_controls();
            } else if (code == CBN_SELCHANGE) { read_controls(); if (id == kTheme || id == kAccent) apply_theme(); }
            return 0; }
        case WM_UPDATE_CHECKED: g_manual_check = false; g_latest = Latest(wp); refresh_version(); return 0;
        case WM_UPDATE_FOUND: {
            g_latest = Latest::No; refresh_version();
            std::unique_ptr<ReleaseInfo> up(reinterpret_cast<ReleaseInfo*>(lp)); g_update = *up; g_update_found = true;
            SetWindowTextW(g_update_text, widen(g_layout.installed ? "Update available: " + g_update.tag : "Update available: " + g_update.tag + " (download it from the releases page)").c_str());
            bool popup = g_manual_check || !g_popup_shown; g_manual_check = false; refresh_update_ui(); if (popup && !game_running()) show_update_popup();
            return 0; }
        case WM_UPDATE_PROGRESS: SetWindowTextW(g_update_text, (L"Downloading update " + widen(g_update.tag) + L"... " + std::to_wstring(int(wp)) + L"%").c_str()); return 0;
        case WM_UPDATE_FAILED: g_updating = false; SetWindowTextW(g_update_text, widen("Update failed: " + g_update_error).c_str()); refresh_update_ui(); return 0;
        case WM_UPDATE_READY: {
            SetWindowTextW(g_update_text, L"Installing the update...");
            std::wstring cmd = L"\"" + g_setup.wstring() + L"\" /SILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS /RESTARTAPPLICATIONS";
            STARTUPINFOW si{sizeof si}; PROCESS_INFORMATION pi{};
            if (CreateProcessW(g_setup.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); SendMessageW(h, WM_CLOSE, 0, 0); }
            else { g_updating = false; SetWindowTextW(g_update_text, L"The update could not be started."); refresh_update_ui(); }
            return 0; }
        case WM_ASSETS_PROGRESS: { std::lock_guard<std::mutex> l(g_step_mu); if (g_importing) SetDlgItemTextW(h, kAssetNote, widen(g_import_step).c_str()); return 0; }
        case WM_ASSETS_DONE: g_importing = false; show_assets(); if (!g_import_error.empty()) MessageBoxW(h, widen("Could not be added:\n\n" + g_import_error).c_str(), L"Add APK", MB_ICONWARNING); return 0;
        case WM_INSTALL_PROGRESS: SendMessageW(g_progress, PBM_SETPOS, wp, 0); refresh_status(); return 0;
        case WM_INSTALL_DONE:
            g_busy = false; ShowWindow(g_progress, SW_HIDE); refresh_status();
            if (!wp) MessageBoxW(h, widen(g_install_error).c_str(), L"Could not install", MB_ICONERROR);
            return 0;
        case WM_CLOSE: {
            RECT wr; if (GetWindowRect(h, &wr)) { g_set.window_x = wr.left; g_set.window_y = wr.top; } g_set.last_tab = g_tab; read_controls(); DestroyWindow(h); return 0; }
        case WM_DESTROY: KillTimer(h, 1); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    SetProcessDPIAware(); { HDC dc = GetDC(nullptr); g_dpi = GetDeviceCaps(dc, LOGPIXELSX); ReleaseDC(nullptr, dc); }
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH); g_layout.program = std::filesystem::path(exe).parent_path(); g_layout.root = g_layout.program;
    if (std::filesystem::exists(g_layout.program / "GoldRunUnleashed.install")) {   // set up by the installer: the program lives in its own folder and the player's data in local app data
        const wchar_t* la = _wgetenv(L"LOCALAPPDATA"); if (la && *la) { g_layout.root = std::filesystem::path(la) / "Gold Run Unleashed"; g_layout.installed = true; } }
    std::string err; if (!g_layout.create(err)) { MessageBoxW(nullptr, widen("This folder is not writable. Move Gold Run: Unleashed somewhere you can write to.\n\n" + err).c_str(), L"Gold Run: Unleashed", MB_ICONERROR); return 1; }
    INITCOMMONCONTROLSEX icc{sizeof icc, ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES}; InitCommonControlsEx(&icc);
    g_font = font(10, FW_NORMAL); g_bold = font(10, FW_SEMIBOLD); g_big = font(13, FW_SEMIBOLD); g_small = font(8, FW_SEMIBOLD);
    g_gfx = load_graphics(g_layout); g_set = load_launcher(g_layout); g_events = load_events(g_layout); load_banner(); g_p = make_palette(g_set.theme, g_set.accent);
    g_bg_brush = CreateSolidBrush(g_p.bg); g_surface_brush = CreateSolidBrush(g_p.surface);
    WNDCLASSW wc{}; wc.lpfnWndProc = proc; wc.hInstance = inst; wc.lpszClassName = L"GoldRunUnleashedLauncher"; wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1)); wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); wc.hbrBackground = g_bg_brush; RegisterClassW(&wc);
    const int H = kTop + kPlainH;
    DWORD style = g_style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN; RECT r{0, 0, S(W), S(H)}; AdjustWindowRect(&r, style, FALSE);
    g_win = CreateWindowW(wc.lpszClassName, L"Gold Run: Unleashed", style, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);

    const wchar_t* names[] = {L"Home", L"Options", L"Patches", L"Events", L"Assets", L"Mods", L"Creator"};   // tabs
    for (int i = 0; i < (kShowUnfinished ? 7 : 5); i++) button(-1, names[i], M + i * 96, kHeader, 92, kTabs, kTabHome + i);
    const int y = kTop, cw = W - 2 * M;

    // Home
    g_status = make(0, L"STATIC", L"", SS_NOPREFIX, M, y, cw, 26, kStatus, g_big);
    g_detail = make(0, L"STATIC", L"", SS_NOPREFIX | SS_ENDELLIPSIS, M, y + 30, cw, 20, kDetail);
    g_progress = make(-1, PROGRESS_CLASSW, L"", PBS_SMOOTH, M, y + 58, cw, 5, kProgress); ShowWindow(g_progress, SW_HIDE); SetWindowTheme(g_progress, L"", L"");
    g_play = button(0, L"Play", M, y + 76, cw, 56, kPlay);
    g_install = button(0, L"Choose APK", M, y + 148, 170, 32, kInstall);
    button(0, L"Open game folder", M + 182, y + 148, 150, 32, kOpenFolder); button(0, L"Open logs", M + 344, y + 148, 110, 32, kOpenLogs);
    button(0, L"Save backups", M, y + 188, 170, 32, kBackups);
    label(0, L"Your APK and saves stay on this computer. Nothing is uploaded.", M, y + 236, cw - 130, kDetail);
    make(0, L"STATIC", L"Join our Discord", SS_NOTIFY | SS_RIGHT | SS_NOPREFIX, M + cw - 120, y + 240, 120, 18, kInvite);
    g_update_text = label(0, L"", M, y + 272, cw - 160, kUpdateText); g_update_btn = button(0, g_layout.installed ? L"Update now" : L"Open download page", M + cw - 150, y + 266, 150, 32, kUpdate);
    ShowWindow(g_update_text, SW_HIDE); ShowWindow(g_update_btn, SW_HIDE);
    g_version_text = label(0, L"", M, y + 310, cw - 170, kVersion); button(0, L"Check for updates", M + cw - 160, y + 306, 160, 30, kCheckUpdate); refresh_version();
    // Options
    auto find = [](const std::string& v, std::initializer_list<const char*> l) { int i = 0; for (auto* s : l) { if (v == s) return i; i++; } return 0; };
    const int lx = M, rx = M + 318, cb = 108, cwid = 166;
    heading(1, L"GRAPHICS", lx, y, 270); int gy = y + 26;
    label(1, L"Graphics API", lx, gy, 104); combo(1, kApi, lx + cb, gy, cwid, {L"Direct3D 11 (ANGLE)", L"OpenGL (native)", L"Vulkan (native)"}, find(g_gfx.api, {"d3d11", "native-opengl", "native-vulkan"})); gy += 34;
    label(1, L"Window ratio", lx, gy, 104); combo(1, kRatio, lx + cb, gy, cwid, {L"Phone  9:16", L"Tablet  3:4", L"Desktop  16:9", L"Free  (any shape)"}, std::min(int(g_gfx.aspect), 3)); gy += 34;
    label(1, L"Window size", lx, gy, 104); int si = g_gfx.scale < 0.9 ? 0 : g_gfx.scale < 1.1 ? 1 : g_gfx.scale < 1.4 ? 2 : g_gfx.scale < 1.8 ? 3 : 4;
    combo(1, kScale, lx + cb, gy, cwid, {L"75%", L"100%", L"125%", L"150%", L"200%"}, si); gy += 34;
    label(1, L"Window mode", lx, gy, 104); combo(1, kMode, lx + cb, gy, cwid, {L"Windowed", L"Fullscreen (borderless)"}, g_gfx.window_mode == "windowed" ? 0 : 1); gy += 34;
    label(1, L"Render quality", lx, gy, 104); combo(1, kRender, lx + cb, gy, cwid, {L"Standard  1x", L"Good  1.5x - high", L"Sharp  2x - very high", L"Ultra  3x - extreme"}, g_gfx.render_scale < 1.25 ? 0 : g_gfx.render_scale < 1.75 ? 1 : g_gfx.render_scale < 2.5 ? 2 : 3); gy += 34;
    label(1, L"Anti-aliasing", lx, gy, 104); combo(1, kAA, lx + cb, gy, cwid, {L"Off", L"Lite (custom) - low", L"FXAA - medium", L"SMAA - high"}, g_gfx.anti_aliasing == "smaa" ? 3 : g_gfx.anti_aliasing == "fxaa" ? 2 : g_gfx.anti_aliasing == "lite" ? 1 : 0); gy += 36;
    { static const int caps[] = {30, 60, 90, 120}; int fi = 1, best = 1 << 30;   // the closest listed limit to what is saved (0 = no limit)
      for (int i = 0; i < 4; i++) { int d = std::abs(caps[i] - (g_gfx.frame_limit == 0 ? 120 : g_gfx.frame_limit)); if (d < best) { best = d; fi = i; } }
      label(1, L"FPS cap", lx, gy, 104); combo(1, kFps, lx + cb, gy, cwid, {L"30 FPS", L"60 FPS (default)", L"90 FPS", L"120 FPS"}, fi); }
    int oy = y;
    if (kShowUnfinished) {
        check(1, L"Vertical sync", lx, y + 270, 270, kVsync, g_gfx.vsync);
        heading(1, L"GAME", rx, oy, 270); oy += 26;
        check(1, L"Show what I'm playing on Discord", rx, oy, 280, kDiscord, g_set.discord_presence); oy += 44;
    }
    heading(1, L"APPEARANCE", rx, oy, 270); oy += 26;
    label(1, L"Theme", rx, oy, 60); combo(1, kTheme, rx + 68, oy, 202, {L"Dark", L"Light", L"Match Windows"}, find(g_set.theme, {"dark", "light", "system"})); oy += 34;
    label(1, L"Accent", rx, oy, 60); combo(1, kAccent, rx + 68, oy, 202, {L"Blue", L"Teal", L"Green", L"Violet", L"Coral", L"Gold"}, find(g_set.accent, {"blue", "teal", "green", "violet", "coral", "gold"}));
    oy += 44; heading(1, L"UPDATES", rx, oy, 270); oy += 26;
    check(1, L"Tell me when an update is out", rx, oy, 280, kAutoUpdate, g_set.auto_update); oy += 34;
    { std::string cur = update_channel(); label(1, L"Updates from", rx, oy, 86); combo(1, kChannel, rx + 94, oy, 176, {L"Releases", L"Pre-releases", L"Nightly builds"}, cur == "nightly" ? 2 : cur == "prerelease" ? 1 : 0); oy += 44; }
    heading(1, L"DIAGNOSTICS", rx, oy, 270); oy += 26;
    check(1, L"Debug console while playing", rx, oy, 280, kDebug, g_set.debug_console); oy += 30;
    if (g_has_debug_menu) check(1, L"Debug menu (F1 while playing)", rx, oy, 280, kDebugMenu, g_set.debug_menu);
    // Patches
    heading(2, L"WIDESCREEN", M, y, 300);
    check(2, L"Allow Widescreen", M, y + 26, 300, kWide, g_gfx.widescreen);
    check(2, L"Widescreen Patches (experimental)", M, y + 56, 300, kWidePatches, g_gfx.widescreen_patches); sync_widescreen();
    heading(2, L"ADS AND PURCHASES (EXPERIMENTAL)", M, y + 106, 400);
    label(2, L"Watching an ad", M, y + 132, 124); combo(2, kAds, M + 132, y + 132, 220, {L"Instant", L"Ask", L"Offline"}, find(g_set.ads, {"give", "ask", "off"}));
    label(2, L"Buying something", M, y + 166, 124); combo(2, kPurchases, M + 132, y + 166, 220, {L"Instant", L"Ask", L"Offline"}, find(g_set.purchases, {"give", "ask", "off"}));
    label(2, L"Show in the shop", M, y + 204, 124);
    for (size_t i = 0; i <= shop_offers().size(); i++) { const bool sets = i == shop_offers().size();   // three to a row
        check(2, sets ? L"Outfit sets" : widen(shop_offers()[i].name).c_str(), M + 132 + int(i % 3) * 150, y + 202 + int(i / 3) * 28, 146, kOffer + int(i), sets ? g_events.outfits : g_events.offers.count(shop_offers()[i].id) != 0); }
    // Events
    heading(3, L"EVENTS (EXPERIMENTAL)", M, y, 300); int ey = y + 26; static const wchar_t* rows[] = {L"Main event", L"Track event", L"Meowathon", L"Reward path"};
    for (int i = 0; i < 4; i++) {
        const EventRow& r = kEventRows[i]; const Slot& s = g_events.*r.slot; label(3, rows[i], M, ey, 120); combo_named(3, r.event, M + 124, ey, 220, r.all(), s.event);
        int di = 4; for (int d = 0; d < int(std::size(kDays)); d++) if (kDays[d] == s.days) di = d;
        combo(3, r.days, M + 354, ey, 92, {L"1 day", L"2 days", L"3 days", L"5 days", L"7 days", L"10 days", L"14 days", L"21 days", L"30 days"}, di); label(3, L"", M + 456, ey, cw - 456, r.ends); ey += 32;
    }
    label(3, L"Arena Wipeout", M, ey, 120); combo(3, kArena, M + 124, ey, 220, {L"Off", L"On"}, g_events.arena); ey += 40;
    button(3, L"Customise track rewards...", M + 124, ey, 220, 30, kRewards); button(3, L"Start events again", M + 354, ey, 180, 30, kRestartEvents); ey += 46;
    heading(3, L"WORLDS (EXPERIMENTAL)", M, ey, 300); ey += 26;
    for (const auto& [name, id] : {std::pair(L"City look", kCity), std::pair(L"Quest collectibles", kQuestItems)}) {   // filled once the added versions are read
        label(3, name, M, ey, 120); HWND c = make(3, L"COMBOBOX", L"", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_TABSTOP | WS_VSCROLL, M + 124, ey, 220, 340, id); SendMessageW(c, CB_SETITEMHEIGHT, WPARAM(-1), S(20)); SendMessageW(c, CB_SETITEMHEIGHT, 0, S(22)); ey += 32; }
    label(3, L"Carnival props", M, ey, 120); combo(3, kCarnival, M + 124, ey, 220, {L"Off", L"On"}, g_events.carnival_props); ey += 32;
    label(3, L"Soccer zones", M, ey, 120); combo_named(3, kSoccer, M + 124, ey, 220, zone_rates(), g_events.soccer); ey += 32;
    label(3, L"Firework zones", M, ey, 120); combo_named(3, kFireworks, M + 124, ey, 220, zone_rates(), g_events.fireworks); ey += 32;
    label(3, L"Side worlds", M, ey, 120); g_side_pick = g_events.side_worlds.empty() ? default_side_worlds() : g_events.side_worlds;
    combo(3, kSideMode, M + 124, ey, 220, {L"Default rotation", L"Custom rotation", L"None"}, g_events.side_worlds == default_side_worlds() ? kSideDefault : g_events.side_worlds.empty() ? kSideNone : kSideCustom);
    button(3, L"Choose worlds...", M + 354, ey - 2, 180, 28, kSideEdit); ey += 32;
    show_events();
    // Assets
    heading(4, L"OTHER VERSIONS (EXPERIMENTAL)", M, y, 300); int ay = y + 24;
    make(4, L"LISTBOX", L"", WS_BORDER | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS, M, ay, cw - 150, 106, kAssetList); SendDlgItemMessageW(g_win, kAssetList, LB_SETITEMHEIGHT, 0, S(24));
    button(4, L"Add APK...", M + cw - 138, ay, 138, 30, kAddAssets); button(4, L"Reload APKs", M + cw - 138, ay + 38, 138, 30, kReloadAssets); button(4, L"Remove", M + cw - 138, ay + 76, 138, 30, kRemoveAssets); ay += 108; label(4, L"", M, ay, cw, kAssetNote); ay += 32;
    heading(4, L"ASSETS", M, ay, 300); ay += 24;
    HWND picks = make(4, L"LISTBOX", L"", WS_BORDER | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS, M, ay, cw, 218, kAssetPicks); SendMessageW(picks, LB_SETITEMHEIGHT, 0, S(28)); SetWindowSubclass(picks, picks_proc, 1, 0);
    show_assets();
    if (kShowUnfinished) {
    // Mods
    heading(5, L"MODS", M, y, 300);
    g_mods = make(5, L"LISTBOX", L"", WS_BORDER | WS_VSCROLL | WS_TABSTOP | WS_CLIPSIBLINGS | LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT | LBS_NOTIFY, M, y + 26, cw, kModsH, kModList);
    SendMessageW(g_mods, LB_SETITEMHEIGHT, 0, S(kRow)); SetWindowSubclass(g_mods, list_proc, 1, 0);
    g_mods_empty = make(5, L"STATIC", L"No mods yet.\nUse Import mod to add a .tompack file, or build your own on the Creator tab.", SS_CENTER | SS_NOPREFIX | WS_CLIPSIBLINGS, M + 40, y + 26 + 96, cw - 80, 54, kModsEmpty);
    const int by = y + 26 + kModsH + 12;
    button(5, L"Move up", M, by, 80, 32, kModUp); button(5, L"Move down", M + 90, by, 96, 32, kModDown);
    button(5, L"Import mod...", M + 214, by, 116, 32, kImportMod); button(5, L"Remove", M + 340, by, 80, 32, kRemoveMod); button(5, L"Open folder", M + 430, by, 110, 32, kOpenMods);
    make(5, L"STATIC", L"Tick a mod to switch it on. Mods lower in the list load later and win when two change the same thing. Drag a mod to reorder it, or press Ctrl + Up or Down.", SS_NOPREFIX, M, by + 42, cw, 36, kModsHint, g_small);
    // Creator
    heading(6, L"NEW MOD", M, y, 300); int cy = y + 26;
    label(6, L"Name", M, cy, 90); edit(6, kName, M + 100, cy, 300); cy += 34;
    label(6, L"Mod id", M, cy, 90); edit(6, kModId, M + 100, cy, 300); label(6, L"like yourname.coolmod", M + 412, cy, 170, kHeading); cy += 34;
    label(6, L"Author", M, cy, 90); edit(6, kAuthor, M + 100, cy, 300); cy += 34;
    label(6, L"Description", M, cy, 90); edit(6, kDescription, M + 100, cy, 456); cy += 42;
    button(6, L"Create mod", M, cy, 140, 34, kCreate); button(6, L"Open dev folder", M + 152, cy, 150, 34, kOpenDev);
    g_create_result = label(6, L"", M, cy + 44, cw, kCreateResult);
    }
    apply_theme(); refresh_mods(); show_tab(std::clamp(g_set.last_tab, 0, kShowUnfinished ? 6 : 4));
    if (g_set.window_x != -32768) { POINT pt{g_set.window_x + 40, g_set.window_y + 20}; if (MonitorFromPoint(pt, MONITOR_DEFAULTTONULL)) SetWindowPos(g_win, nullptr, g_set.window_x, g_set.window_y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); }
     refresh_status(); ShowWindow(g_win, show); UpdateWindow(g_win); SetTimer(g_win, 1, 60, nullptr);
    if (g_set.auto_update && channel_of(g_version) != "dev") std::thread(check_for_update, update_channel()).detach();
    { std::vector<std::pair<std::filesystem::path, std::string>> again; for (auto& s : g_sources) if (s.old && !s.lost) again.push_back({s.apk, s.version}); read_apks(again); }   // this launcher can use more of them than the one they were added with
    for (MSG m; GetMessageW(&m, nullptr, 0, 0) > 0;) { if (!IsDialogMessageW(g_win, &m)) { TranslateMessage(&m); DispatchMessageW(&m); } }
    return 0;
}
