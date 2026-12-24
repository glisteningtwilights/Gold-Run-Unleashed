#include "worlds_win.h"
#include <algorithm>
#include <uxtheme.h>

using namespace gru_launcher;
namespace {
constexpr int kHead = 10, kWidth = 440, kRowH = 28;
struct Picker {
    const WindowLook& look; int first; HWND win = nullptr; bool done = false, saved = false;
    int S(int v) const { return MulDiv(v, look.dpi, 96); }
    HWND add(const wchar_t* cls, const std::wstring& text, DWORD style, int x, int y, int w, int h, int id, HFONT f) {
        HWND c = CreateWindowW(cls, text.c_str(), WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), win, reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
        SendMessageW(c, WM_SETFONT, WPARAM(f), TRUE); return c;
    }
    HWND box(int i, const std::string& name, int at, int y, bool on, bool can) {   // two to a row
        HWND c = add(L"BUTTON", std::wstring(name.begin(), name.end()), BS_OWNERDRAW | WS_TABSTOP, 20 + at % 2 * 200, y + at / 2 * kRowH, 190, 24, first + i, look.font);
        SetWindowLongPtrW(c, GWLP_USERDATA, on); EnableWindow(c, can); return c;
    }
    int build(const std::set<std::string>& picked, const std::function<bool(const std::string&)>& there) {
        int y = 18, i = 0, here = 0; std::vector<std::string> missing = missing_side_worlds();
        add(L"STATIC", L"IN THE ROTATION", SS_NOPREFIX, 20, y, 380, 18, kHead, look.small_font); y += 24;
        for (auto& w : side_worlds()) { if (there(w.id)) box(i, w.name, here++, y, picked.count(w.id) != 0, true); else missing.push_back(w.name); i++; }
        std::sort(missing.begin(), missing.end()); const int gone = int(missing.size()), all = i;
        y += (here + 1) / 2 * kRowH + 14; add(L"STATIC", L"MISSING ASSETS", SS_NOPREFIX, 20, y, 380, 18, kHead, look.small_font); y += 24;
        for (auto& w : missing) { box(i, w, i - all, y, false, false); i++; }
        y += (gone + 1) / 2 * kRowH + 14;
        add(L"BUTTON", L"Cancel", BS_OWNERDRAW | WS_TABSTOP, kWidth - 228, y, 100, 30, IDCANCEL, look.font); add(L"BUTTON", L"Save", BS_OWNERDRAW | WS_TABSTOP, kWidth - 120, y, 100, 30, IDOK, look.bold); return y + 48;
    }
};

LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto* p = reinterpret_cast<Picker*>(GetWindowLongPtrW(h, GWLP_USERDATA)); if (!p) return DefWindowProcW(h, msg, wp, lp);
    switch (msg) {
        case WM_ERASEBKGND: { RECT r; GetClientRect(h, &r); FillRect(HDC(wp), &r, p->look.bg_brush); return 1; }
        case WM_CTLCOLORSTATIC: SetBkColor(HDC(wp), p->look.bg); SetTextColor(HDC(wp), p->look.muted); return LRESULT(p->look.bg_brush);
        case WM_DRAWITEM: p->look.draw_button(reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE;
        case WM_COMMAND: {
            const int id = LOWORD(wp); if (HIWORD(wp) != BN_CLICKED) return 0;
            if (id == IDOK || id == IDCANCEL) { p->saved = id == IDOK; p->done = true; }
            else if (HWND c = GetDlgItem(h, id); c && id >= p->first) { SetWindowLongPtrW(c, GWLP_USERDATA, !GetWindowLongPtrW(c, GWLP_USERDATA)); InvalidateRect(c, nullptr, FALSE); }
            return 0; }
        case WM_CLOSE: p->done = true; return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
}  // namespace

bool pick_side_worlds(const WindowLook& look, int first_box, std::set<std::string>& picked, const std::function<bool(const std::string&)>& there) {
    static const bool registered = [] { WNDCLASSW wc{}; wc.lpfnWndProc = proc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"GoldRunUnleashedWorlds"; wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1)); wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); return RegisterClassW(&wc) != 0; }();
    if (!registered) return false;
    Picker p{look, first_box}; const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    p.win = CreateWindowW(L"GoldRunUnleashedWorlds", L"Custom rotation", style, 0, 0, 100, 100, look.owner, nullptr, GetModuleHandleW(nullptr), nullptr); if (!p.win) return false;
    SetWindowLongPtrW(p.win, GWLP_USERDATA, LONG_PTR(&p));
    using F = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD); static F dwm = reinterpret_cast<F>(GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmSetWindowAttribute")); BOOL dark = look.dark; if (dwm) dwm(p.win, 20, &dark, sizeof dark);   // dark title bar
    RECT r{0, 0, p.S(kWidth), p.S(p.build(picked, there))}, o; AdjustWindowRect(&r, style, FALSE); GetWindowRect(look.owner, &o); const int w = r.right - r.left, h = r.bottom - r.top;
    SetWindowPos(p.win, nullptr, std::max(0L, o.left + (o.right - o.left - w) / 2), std::max(0L, o.top + (o.bottom - o.top - h) / 2), w, h, SWP_NOZORDER);
    EnableWindow(look.owner, FALSE); ShowWindow(p.win, SW_SHOW); SetFocus(GetDlgItem(p.win, first_box));
    for (MSG m; !p.done;) { const BOOL got = GetMessageW(&m, nullptr, 0, 0); if (got <= 0) { if (got == 0) PostQuitMessage(int(m.wParam)); break; } if (!IsDialogMessageW(p.win, &m)) { TranslateMessage(&m); DispatchMessageW(&m); } }
    if (p.saved) { picked.clear(); for (size_t i = 0; i < side_worlds().size(); i++) if (HWND c = GetDlgItem(p.win, first_box + int(i)); c && GetWindowLongPtrW(c, GWLP_USERDATA)) picked.insert(side_worlds()[i].id); }
    EnableWindow(look.owner, TRUE); SetWindowLongPtrW(p.win, GWLP_USERDATA, 0); DestroyWindow(p.win); SetForegroundWindow(look.owner); return p.saved;
}
