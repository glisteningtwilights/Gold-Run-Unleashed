#include "datetime_win.h"
#include <algorithm>
#include <commctrl.h>
#include <uxtheme.h>

namespace {
enum { kCalendar = 300, kHour, kMinute, kHour2, kMinute2, kRowLabel = 320, kColon = 330, kNote = 340 };
struct Dialog {
    const WindowLook& look; bool dates; HWND win = nullptr; bool done = false, saved = false; int width = 390, height = 180, calendar_bottom = 0;
    std::function<std::wstring()> note;
    int S(int v) const { return MulDiv(v, look.dpi, 96); }
    HWND add(const wchar_t* cls, const std::wstring& text, DWORD style, int x, int y, int w, int h, int id, HFONT f) {
        HWND c = CreateWindowW(cls, text.c_str(), WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), win, reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
        SendMessageW(c, WM_SETFONT, WPARAM(f), TRUE); return c;
    }
    HWND combo(int id, int x, int y, int w, int count, int first, int shown) {
        HWND c = add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, x, y, w, 260, id, look.font); SetWindowTheme(c, look.dark ? L"DarkMode_CFD" : L"Explorer", nullptr);
        SendMessageW(c, CB_SETITEMHEIGHT, WPARAM(-1), S(20)); SendMessageW(c, CB_SETITEMHEIGHT, 0, S(22));
        wchar_t b[8]; for (int i = 0; i < count; i++) { swprintf(b, 8, L"%02d", first + i); SendMessageW(c, CB_ADDSTRING, 0, LPARAM(b)); } SendMessageW(c, CB_SETCURSEL, shown, 0); return c;
    }
    void clock(int hour_id, int minute_id, int colon_id, int x, int y, int hour, int minute) { combo(hour_id, x, y, 64, 24, 0, hour); add(L"STATIC", L":", SS_NOPREFIX | SS_CENTER, x + 66, y + 4, 12, 18, colon_id, look.bold); combo(minute_id, x + 80, y, 64, 60, 0, minute); }
    int get(int id) const { return int(SendDlgItemMessageW(win, id, CB_GETCURSEL, 0, 0)); }
    SYSTEMTIME chosen() const { SYSTEMTIME t{}; SendDlgItemMessageW(win, kCalendar, MCM_GETCURSEL, 0, LPARAM(&t)); t.wHour = WORD(get(kHour)); t.wMinute = WORD(get(kMinute)); t.wSecond = 0; t.wMilliseconds = 0; return t; }
    void update_note() { if (note) SetDlgItemTextW(win, kNote, note().c_str()); }
    void build_date(const SYSTEMTIME& t) {   // the calendar of Windows, in the launcher's colours
        HWND cal = CreateWindowExW(0, MONTHCAL_CLASSW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | MCS_NOTODAY | MCS_NOTODAYCIRCLE, S(20), S(16), S(200), S(160), win, reinterpret_cast<HMENU>(INT_PTR(kCalendar)), GetModuleHandleW(nullptr), nullptr);
        SendMessageW(cal, WM_SETFONT, WPARAM(look.font), TRUE); SetWindowTheme(cal, L"", L"");   // without the Windows theme it takes the colours given here
        // Windows draws the row of day names ("Mon", "Tue"...) in fixed dark-on-grey colours that cannot be changed, so in the dark theme the body is light to keep them readable
        const COLORREF body = look.dark ? RGB(238, 238, 242) : look.surface, ink = look.dark ? RGB(20, 20, 24) : look.text, faint = look.dark ? RGB(130, 130, 140) : look.muted;
        SendMessageW(cal, MCM_SETCOLOR, MCSC_BACKGROUND, body); SendMessageW(cal, MCM_SETCOLOR, MCSC_MONTHBK, body); SendMessageW(cal, MCM_SETCOLOR, MCSC_TEXT, ink);
        SendMessageW(cal, MCM_SETCOLOR, MCSC_TITLEBK, look.dark ? RGB(70, 70, 80) : look.bg); SendMessageW(cal, MCM_SETCOLOR, MCSC_TITLETEXT, look.dark ? RGB(255, 255, 255) : look.text); SendMessageW(cal, MCM_SETCOLOR, MCSC_TRAILINGTEXT, faint);
        SYSTEMTIME range[2]{}; GetLocalTime(&range[0]); SendMessageW(cal, MCM_SETRANGE, GDTR_MIN, LPARAM(range));   // nothing before today
        SYSTEMTIME day = t; day.wHour = day.wMinute = day.wSecond = day.wMilliseconds = 0; SendMessageW(cal, MCM_SETCURSEL, 0, LPARAM(&day));
        RECT need{}; SendMessageW(cal, MCM_GETMINREQRECT, 0, LPARAM(&need)); const int w = need.right - need.left, h = need.bottom - need.top, wdp = MulDiv(w, 96, look.dpi), hdp = MulDiv(h, 96, look.dpi);
        width = std::max(390, wdp + 48); SetWindowPos(cal, nullptr, S((width - wdp) / 2), S(16), w, h, SWP_NOZORDER); calendar_bottom = 16 + hdp + 16;
        add(L"STATIC", L"时间", SS_NOPREFIX, 24, calendar_bottom + 4, 60, 18, kRowLabel, look.font); clock(kHour, kMinute, kColon, 90, calendar_bottom, t.wHour, t.wMinute); calendar_bottom += 40;
    }
    void build_window(int from, int to) {
        add(L"STATIC", L"开始", SS_NOPREFIX, 24, 26, 60, 18, kRowLabel, look.font); clock(kHour, kMinute, kColon, 90, 22, from / 60, from % 60);
        add(L"STATIC", L"结束", SS_NOPREFIX, 24, 66, 60, 18, kRowLabel + 1, look.font); clock(kHour2, kMinute2, kColon + 1, 90, 62, to / 60, to % 60);
    }
    void finish(int y) {   // the note and the two buttons
        add(L"STATIC", L"", SS_NOPREFIX | SS_ENDELLIPSIS, 24, y, width - 48, 18, kNote, look.font); update_note();
        add(L"BUTTON", L"取消", BS_OWNERDRAW | WS_TABSTOP, width - 204, y + 30, 90, 30, IDCANCEL, look.font); add(L"BUTTON", L"确定", BS_OWNERDRAW | WS_TABSTOP, width - 104, y + 30, 90, 30, IDOK, look.bold); height = y + 78;
    }
};
LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto* p = reinterpret_cast<Dialog*>(GetWindowLongPtrW(h, GWLP_USERDATA)); if (!p) return DefWindowProcW(h, msg, wp, lp);
    switch (msg) {
        case WM_ERASEBKGND: { RECT r; GetClientRect(h, &r); FillRect(HDC(wp), &r, p->look.bg_brush); return 1; }
        case WM_CTLCOLORSTATIC: { const int id = GetDlgCtrlID(HWND(lp)); SetBkColor(HDC(wp), p->look.bg); SetTextColor(HDC(wp), id == kNote ? p->look.muted : p->look.text); return LRESULT(p->look.bg_brush); }
        case WM_CTLCOLORLISTBOX: case WM_CTLCOLOREDIT: SetBkColor(HDC(wp), p->look.surface); SetTextColor(HDC(wp), p->look.text); return LRESULT(p->look.surface_brush);
        case WM_DRAWITEM: p->look.draw_button(reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE;
        case WM_COMMAND: {
            const int id = LOWORD(wp);
            if (HIWORD(wp) == CBN_SELCHANGE) { p->update_note(); return 0; }
            if (HIWORD(wp) == BN_CLICKED && (id == IDOK || id == IDCANCEL)) { p->saved = id == IDOK; p->done = true; }
            return 0; }
        case WM_NOTIFY: if (reinterpret_cast<NMHDR*>(lp)->idFrom == kCalendar && (reinterpret_cast<NMHDR*>(lp)->code == MCN_SELCHANGE || reinterpret_cast<NMHDR*>(lp)->code == MCN_SELECT)) p->update_note(); return 0;
        case WM_CLOSE: p->done = true; return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
bool run(Dialog& d) {
    static const bool registered = [] { WNDCLASSW wc{}; wc.lpfnWndProc = proc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"GoldRunUnleashedDateTime"; wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1)); wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); return RegisterClassW(&wc) != 0; }();
    if (!registered) return false;
    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN; const WindowLook& look = d.look;
    d.win = CreateWindowW(L"GoldRunUnleashedDateTime", d.dates ? L"选择日期" : L"选择时间", style, 0, 0, 100, 100, look.owner, nullptr, GetModuleHandleW(nullptr), nullptr); if (!d.win) return false;
    SetWindowLongPtrW(d.win, GWLP_USERDATA, LONG_PTR(&d));
    using F = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD); static F dwm = reinterpret_cast<F>(GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmSetWindowAttribute")); BOOL dark = look.dark; if (dwm) dwm(d.win, 20, &dark, sizeof dark);
    return true;
}
void show(Dialog& d) {
    const WindowLook& look = d.look; const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    RECT r{0, 0, d.S(d.width), d.S(d.height)}, o; AdjustWindowRect(&r, style, FALSE); GetWindowRect(look.owner, &o); const int w = r.right - r.left, h = r.bottom - r.top;
    SetWindowPos(d.win, nullptr, std::max(0L, o.left + (o.right - o.left - w) / 2), std::max(0L, o.top + (o.bottom - o.top - h) / 2), w, h, SWP_NOZORDER);
    EnableWindow(look.owner, FALSE); ShowWindow(d.win, SW_SHOW); SetFocus(GetDlgItem(d.win, d.dates ? kCalendar : kHour));
    for (MSG m; !d.done;) { const BOOL got = GetMessageW(&m, nullptr, 0, 0); if (got <= 0) { if (got == 0) PostQuitMessage(int(m.wParam)); break; } if (!IsDialogMessageW(d.win, &m)) { TranslateMessage(&m); DispatchMessageW(&m); } }
}
void close(Dialog& d) { EnableWindow(d.look.owner, TRUE); SetWindowLongPtrW(d.win, GWLP_USERDATA, 0); DestroyWindow(d.win); SetForegroundWindow(d.look.owner); }
}  // namespace

bool pick_date_time(const WindowLook& look, SYSTEMTIME& when, const std::function<std::wstring(const SYSTEMTIME&)>& note) {
    Dialog d{look, true}; if (!run(d)) return false;
    d.note = [&] { return note ? note(d.chosen()) : std::wstring(); }; d.build_date(when); d.finish(d.calendar_bottom); show(d);
    if (d.saved) { const SYSTEMTIME t = d.chosen(); when.wYear = t.wYear; when.wMonth = t.wMonth; when.wDay = t.wDay; when.wHour = t.wHour; when.wMinute = t.wMinute; when.wSecond = 0; when.wMilliseconds = 0; }
    close(d); return d.saved;
}
bool pick_time_window(const WindowLook& look, int& from, int& to, const std::function<std::wstring(int, int)>& note) {
    Dialog d{look, false}; if (!run(d)) return false;
    d.note = [&] { return note ? note(d.get(kHour) * 60 + d.get(kMinute), d.get(kHour2) * 60 + d.get(kMinute2)) : std::wstring(); }; d.build_window(from, to); d.finish(108); show(d);
    if (d.saved) { from = d.get(kHour) * 60 + d.get(kMinute); to = d.get(kHour2) * 60 + d.get(kMinute2); }
    close(d); return d.saved;
}
