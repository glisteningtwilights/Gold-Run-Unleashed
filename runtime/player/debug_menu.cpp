#include "debug_menu.h"
#ifdef _WIN32
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <mutex>
#include <string>

namespace gru_player {
namespace {
constexpr int kEdit = 100, kAdd = 200, kSet = 300, kValue = 400, kCount = int(gru::kCheatItems.size());
std::atomic<HWND> g_menu{nullptr};
std::atomic<bool> g_open{false};
std::mutex g_mu; std::vector<CheatChange> g_changes; gru::CheatValues g_values;
HWND g_game = nullptr; void (*g_focus)(bool) = nullptr; HFONT g_font = nullptr;

std::wstring number(long long v) {   // 1234567 -> 1,234,567
    if (v < 0) return L"-";
    std::wstring s = std::to_wstring(v); for (int i = int(s.size()) - 3; i > 0; i -= 3) s.insert(size_t(i), L","); return s;
}
void hide(HWND h) { g_open = false; ShowWindow(h, SW_HIDE); SetFocus(g_game); SetForegroundWindow(g_game); }
void ask(HWND h, int item, bool set) {
    wchar_t text[32] = L""; GetDlgItemTextW(h, kEdit + item, text, 31); if (!text[0]) return;
    std::lock_guard<std::mutex> l(g_mu); g_changes.push_back({item, _wtoi64(text), set});
}
LRESULT CALLBACK menu_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_COMMAND: { const int id = LOWORD(wp);
            if (id >= kAdd && id < kAdd + kCount) ask(h, id - kAdd, false);
            else if (id >= kSet && id < kSet + kCount) ask(h, id - kSet, true);
            else if (id == IDCANCEL) hide(h);
            else if (id == IDOK) { const int at = GetDlgCtrlID(GetFocus()); if (at >= kEdit && at < kEdit + kCount) ask(h, at - kEdit, gru::kCheatItems[size_t(at - kEdit)].id_field == nullptr); }   // Enter: add, or set the multiplier
            return 0; }
        case WM_APP + 1: { gru::CheatValues v; { std::lock_guard<std::mutex> l(g_mu); v = g_values; }
            for (int i = 0; i < kCount; i++) SetDlgItemTextW(h, kValue + i, number(v[size_t(i)]).c_str());
            return 0; }
        case WM_ACTIVATE: {   // the game keeps running behind the menu; it only hears of it when another program takes over
            const HWND other = reinterpret_cast<HWND>(lp);
            if (g_focus && other != g_game && !debug_menu_owns(other)) g_focus(LOWORD(wp) != WA_INACTIVE);
            break; }
        case WM_CTLCOLORSTATIC: SetBkMode(reinterpret_cast<HDC>(wp), TRANSPARENT); return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
        case WM_CLOSE: hide(h); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
HWND create(HWND game) {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSW wc{}; wc.lpfnWndProc = menu_proc; wc.hInstance = inst; wc.lpszClassName = L"GoldRunUnleashedDebugMenu"; wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE); RegisterClassW(&wc);
    HDC dc = GetDC(game); const int dpi = GetDeviceCaps(dc, LOGPIXELSY); ReleaseDC(game, dc);
    auto s = [&](int v) { return MulDiv(v, dpi, 96); };
    const int width = 500, height = 50 + 32 * kCount;
    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU, ex = WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT;
    RECT r{0, 0, s(width), s(height)}; AdjustWindowRectEx(&r, style, FALSE, ex);
    RECT at; GetWindowRect(game, &at);
    HWND h = CreateWindowExW(ex, wc.lpszClassName, L"Debug menu (F1)", style, at.left + s(24), at.top + s(64), r.right - r.left, r.bottom - r.top, game, nullptr, inst, nullptr);
    if (!h) return h;
    if (!g_font) g_font = CreateFontW(-s(14), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    auto make = [&](const wchar_t* cls, const std::wstring& text, DWORD st, int x, int y, int w, int hgt, int id) {
        HWND c = CreateWindowExW(wcscmp(cls, L"EDIT") == 0 ? WS_EX_CLIENTEDGE : 0, cls, text.c_str(), WS_CHILD | WS_VISIBLE | st, s(x), s(y), s(w), s(hgt), h, reinterpret_cast<HMENU>(INT_PTR(id)), inst, nullptr);
        SendMessageW(c, WM_SETFONT, WPARAM(g_font), TRUE); return c; };
    for (int i = 0; i < kCount; i++) {
        const gru::CheatItem& item = gru::kCheatItems[size_t(i)]; const std::string name = item.name; const int y = 12 + 32 * i;
        make(L"STATIC", std::wstring(name.begin(), name.end()), SS_LEFT, 14, y + 4, 100, 20, -1);
        make(L"STATIC", L"-", SS_RIGHT, 116, y + 4, 100, 20, kValue + i);
        make(L"EDIT", item.id_field ? L"1000" : L"10", ES_NUMBER | ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, 228, y, 108, 25, kEdit + i); SendDlgItemMessageW(h, kEdit + i, EM_SETLIMITTEXT, 9, 0);
        make(L"BUTTON", L"Add", BS_PUSHBUTTON | WS_TABSTOP, 346, y - 1, 66, 27, kAdd + i);
        make(L"BUTTON", L"Set to", BS_PUSHBUTTON | WS_TABSTOP, 420, y - 1, 66, 27, kSet + i);
    }
    make(L"STATIC", L"Your save is backed up before the first change.", SS_LEFT, 14, 18 + 32 * kCount, 470, 20, -1);
    return h;
}
}  // namespace

void debug_menu_toggle(HWND game, void (*focus)(bool gained)) {
    g_game = game; g_focus = focus;
    HWND h = g_menu; if (h && IsWindowVisible(h)) { hide(h); return; }
    if (!h) { h = create(game); g_menu = h; }
    if (!h) return;
    g_open = true; ShowWindow(h, SW_SHOW); SetForegroundWindow(h); SetFocus(GetDlgItem(h, kEdit));
}
bool debug_menu_owns(HWND window) { const HWND h = g_menu; return h && window && (window == h || IsChild(h, window)); }
bool debug_menu_message(MSG& m) {
    const HWND h = g_menu; if (!h || !debug_menu_owns(m.hwnd)) return false;
    if (m.message == WM_KEYDOWN && m.wParam == VK_F1) { if (!(m.lParam & (1 << 30))) hide(h); return true; }
    return IsDialogMessageW(h, &m) != 0;
}
bool debug_menu_open() { return g_open; }
std::vector<CheatChange> debug_menu_changes() { std::vector<CheatChange> out; std::lock_guard<std::mutex> l(g_mu); out.swap(g_changes); return out; }
void debug_menu_show(const gru::CheatValues& now) {
    { std::lock_guard<std::mutex> l(g_mu); g_values = now; }
    if (const HWND h = g_menu) PostMessageW(h, WM_APP + 1, 0, 0);
}
}  // namespace gru_player
#endif
