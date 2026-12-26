#include "backups_win.h"
#include "installer.h"
#include <shellapi.h>
#include <uxtheme.h>
#include <algorithm>

using namespace gru_launcher;

namespace {
enum { kList = 2101, kName, kNew, kLoad, kDelete, kImport, kExport, kFolder, kMuted };

struct Window {
    const WindowLook& look; const Layout& layout; const BackupActions& actions; HWND win = nullptr; bool done = false; std::vector<Backup> backups;

    int S(int v) const { return MulDiv(v, look.dpi, 96); }
    static std::wstring wide(const std::string& s) { int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0); std::wstring w(size_t(n), 0); MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n); w.pop_back(); return w; }
    static std::string narrow(const std::wstring& w) { int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr); std::string s(size_t(n), 0); WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr); s.pop_back(); return s; }
    static std::wstring now(const wchar_t* fmt) { SYSTEMTIME t; GetLocalTime(&t); wchar_t b[64]; swprintf(b, 64, fmt, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond); return b; }
    HWND item(int id) const { return GetDlgItem(win, id); }
    HWND add(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id, HFONT f = nullptr) {
        HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), win, reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
        SendMessageW(c, WM_SETFONT, WPARAM(f ? f : look.font), TRUE); return c;
    }
    void button(const wchar_t* text, int x, int y, int w, int id, HFONT f = nullptr) { add(L"BUTTON", text, BS_OWNERDRAW | WS_TABSTOP, x, y, w, 30, id, f); }
    int selected() const { const int i = int(SendDlgItemMessageW(win, kList, LB_GETCURSEL, 0, 0)); return i >= 0 && i < int(backups.size()) ? i : -1; }
    void enable() { const bool on = selected() >= 0; for (int id : {int(kLoad), int(kDelete)}) { EnableWindow(item(id), on); InvalidateRect(item(id), nullptr, FALSE); } }
    void refresh() {
        backups = list_backups(layout); HWND l = item(kList); SendMessageW(l, LB_RESETCONTENT, 0, 0);
        for (auto& b : backups) { const std::wstring row = b.file.stem().wstring() + L"\t" + wide(b.info.created); SendMessageW(l, LB_ADDSTRING, 0, LPARAM(row.c_str())); }
        enable();
    }
    void make_new() {
        if (!actions.saves_free(win)) return;
        wchar_t name[61] = L""; GetWindowTextW(item(kName), name, 61);
        const std::filesystem::path file = new_backup_path(layout, narrow(name), "Backup " + narrow(now(L"%04d-%02d-%02d %02d-%02d-%02d")));
        std::error_code ec; std::filesystem::create_directories(layout.backups(), ec); std::string err;
        if (!export_saves(layout, file, narrow(now(L"%04d-%02d-%02d %02d:%02d")), err)) { MessageBoxW(win, wide(err).c_str(), L"Could not back up", MB_ICONERROR); return; }
        SetWindowTextW(item(kName), L""); refresh(); SendMessageW(item(kList), LB_SETCURSEL, 0, 0); enable();
    }
    void load() {
        const int i = selected(); if (i < 0 || !actions.saves_free(win)) return;
        const Backup b = backups[size_t(i)];
        std::wstring ask = L"Load \"" + b.file.stem().wstring() + L"\"?";
        if (b.info.game_version != supported_build().version) ask += L"\n\nIt comes from a different game version (" + wide(b.info.game_version) + L"), so it may not work properly.";
        if (has_saves(layout)) ask += L"\n\nThis replaces your current progress. A copy of it is added to this list first, so you can go back.";
        if (MessageBoxW(win, ask.c_str(), L"Load backup", MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) != IDOK || !actions.saves_free(win)) return;
        const std::filesystem::path copy = new_backup_path(layout, "", "Before loading " + narrow(now(L"%04d-%02d-%02d %02d-%02d-%02d"))); std::string err;
        if (!import_saves(layout, b.file, copy, narrow(now(L"%04d-%02d-%02d %02d:%02d")), err)) MessageBoxW(win, wide(err).c_str(), L"Could not load", MB_ICONERROR);
        else MessageBoxW(win, L"The backup was loaded.", L"Load backup", MB_ICONINFORMATION);
        refresh();
    }
    void remove() {
        const int i = selected(); if (i < 0) return;
        const std::filesystem::path file = backups[size_t(i)].file;
        if (MessageBoxW(win, (L"Delete \"" + file.stem().wstring() + L"\"? It goes to the Recycle Bin.").c_str(), L"Delete backup", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) return;
        std::wstring from = file.wstring(); from.push_back(L'\0');   // the list of files ends with a second zero
        SHFILEOPSTRUCTW op{}; op.hwnd = win; op.wFunc = FO_DELETE; op.pFrom = from.c_str(); op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING;
        SHFileOperationW(&op); refresh();
    }
    void command(int id, int code) {
        if (code == LBN_SELCHANGE && id == kList) enable();
        else if (code == LBN_DBLCLK && id == kList) load();
        else if (code != BN_CLICKED) return;
        else if (id == kNew || id == IDOK) make_new();
        else if (id == kLoad) load();
        else if (id == kDelete) remove();
        else if (id == kImport) { actions.import_from(win); refresh(); }
        else if (id == kExport) actions.export_to(win);
        else if (id == kFolder) { std::error_code ec; std::filesystem::create_directories(layout.backups(), ec); ShellExecuteW(win, L"open", layout.backups().c_str(), nullptr, nullptr, SW_SHOW); }
        else if (id == IDCANCEL) done = true;
    }
    void build() {
        HWND name = add(L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 20, 18, 390, 26, kName); SendMessageW(name, EM_SETLIMITTEXT, 60, 0); SetWindowTheme(name, look.dark ? L"DarkMode_CFD" : L"Explorer", nullptr);
        SendMessageW(name, 0x1501 /* EM_SETCUEBANNER */, TRUE, LPARAM(L"Name (optional)"));
        button(L"Back up now", 420, 16, 140, kNew, look.bold);
        add(L"STATIC", L"BACKUP", SS_NOPREFIX, 24, 58, 200, 16, kMuted, look.small_font); add(L"STATIC", L"MADE ON", SS_NOPREFIX, 396, 58, 140, 16, kMuted, look.small_font);
        HWND l = add(L"LISTBOX", L"", WS_BORDER | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY | LBS_USETABSTOPS | LBS_NOINTEGRALHEIGHT, 20, 78, 540, 230, kList); SetWindowTheme(l, look.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        SendMessageW(l, LB_SETITEMHEIGHT, 0, S(22)); { HDC dc = GetDC(l); HGDIOBJ o = SelectObject(dc, look.font); SIZE z{}; GetTextExtentPoint32W(dc, L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz", 52, &z); SelectObject(dc, o); ReleaseDC(l, dc);
            const double unit = z.cx / 52.0 / 4; int stop = int(S(376) / unit); SendMessageW(l, LB_SETTABSTOPS, 1, LPARAM(&stop)); }   // tab stops count in quarters of an average letter
        button(L"Load", 20, 320, 60, kLoad); button(L"Delete", 86, 320, 66, kDelete); button(L"Open folder", 158, 320, 96, kFolder);   // the backups
        add(L"STATIC", L"", SS_ETCHEDVERT, 270, 320, 2, 30, kMuted);
        button(L"Export current save", 288, 320, 146, kExport); button(L"Import save file", 440, 320, 120, kImport);   // the save being played
        refresh();
    }
};

LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto* e = reinterpret_cast<Window*>(GetWindowLongPtrW(h, GWLP_USERDATA)); if (!e) return DefWindowProcW(h, msg, wp, lp);
    switch (msg) {
        case WM_ERASEBKGND: { RECT r; GetClientRect(h, &r); FillRect(HDC(wp), &r, e->look.bg_brush); return 1; }
        case WM_CTLCOLORSTATIC: { HDC dc = HDC(wp); SetBkColor(dc, e->look.bg); SetTextColor(dc, GetDlgCtrlID(HWND(lp)) == kMuted ? e->look.muted : e->look.text); return LRESULT(e->look.bg_brush); }
        case WM_CTLCOLORLISTBOX: case WM_CTLCOLOREDIT: { HDC dc = HDC(wp); SetBkColor(dc, e->look.surface); SetTextColor(dc, e->look.text); return LRESULT(e->look.surface_brush); }
        case WM_DRAWITEM: e->look.draw_button(reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE;
        case WM_COMMAND: e->command(LOWORD(wp), HIWORD(wp)); return 0;
        case WM_CLOSE: e->done = true; return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
}  // namespace

void show_backups(const WindowLook& look, const Layout& layout, const BackupActions& actions) {
    static const bool registered = [] { WNDCLASSW wc{}; wc.lpfnWndProc = proc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"GoldRunUnleashedBackups"; wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1)); wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); return RegisterClassW(&wc) != 0; }();
    if (!registered) return;
    Window e{look, layout, actions}; const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN; RECT r{0, 0, e.S(580), e.S(368)}, o; AdjustWindowRect(&r, style, FALSE); GetWindowRect(look.owner, &o);
    const int w = r.right - r.left, h = r.bottom - r.top;
    e.win = CreateWindowW(L"GoldRunUnleashedBackups", L"Save backups", style, std::max(0L, o.left + (o.right - o.left - w) / 2), std::max(0L, o.top + (o.bottom - o.top - h) / 2), w, h, look.owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!e.win) return; SetWindowLongPtrW(e.win, GWLP_USERDATA, LONG_PTR(&e));
    using F = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD); static F dwm = reinterpret_cast<F>(GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmSetWindowAttribute")); BOOL dark = look.dark; if (dwm) dwm(e.win, 20, &dark, sizeof dark);   // dark title bar
    e.build(); EnableWindow(look.owner, FALSE); ShowWindow(e.win, SW_SHOW); SetFocus(e.item(kList));
    for (MSG m; !e.done;) { const BOOL got = GetMessageW(&m, nullptr, 0, 0); if (got <= 0) { if (got == 0) PostQuitMessage(int(m.wParam)); break; } if (!IsDialogMessageW(e.win, &m)) { TranslateMessage(&m); DispatchMessageW(&m); } }
    EnableWindow(look.owner, TRUE); SetWindowLongPtrW(e.win, GWLP_USERDATA, 0); DestroyWindow(e.win); SetForegroundWindow(look.owner);
}
