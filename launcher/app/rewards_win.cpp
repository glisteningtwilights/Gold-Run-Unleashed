#include "rewards_win.h"
#include <commdlg.h>
#include <uxtheme.h>
#include <algorithm>
#include <iterator>

using namespace gru_launcher;

namespace {
enum { kDifficulty = 2001, kGenerate, kOriginal, kImport, kExport, kSteps, kTokens, kFreeType, kFreeAmount, kPassType, kPassAmount, kAdd, kRemove, kCharTokens, kFreeChar, kPassChar, kProblem, kMuted };

struct Editor {
    const WindowLook& look; std::string event; Track track; HWND win = nullptr; bool filling = false, done = false, saved = false;

    int S(int v) const { return MulDiv(v, look.dpi, 96); }
    static std::wstring wide(const std::string& s) { int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0); std::wstring w(size_t(n), 0); MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n); w.pop_back(); return w; }
    HWND item(int id) const { return GetDlgItem(win, id); }
    LRESULT send(int id, UINT m, WPARAM w = 0, LPARAM l = 0) const { return SendDlgItemMessageW(win, id, m, w, l); }
    HWND add(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id, HFONT f = nullptr) {
        HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), win, reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
        SendMessageW(c, WM_SETFONT, WPARAM(f ? f : look.font), TRUE); return c;
    }
    void label(const wchar_t* text, int x, int y, int w) { add(L"STATIC", text, SS_NOPREFIX, x, y, w, 16, kMuted, look.small_font); }
    void button(const wchar_t* text, int x, int y, int w, int id, HFONT f = nullptr) { add(L"BUTTON", text, BS_OWNERDRAW | WS_TABSTOP, x, y, w, 30, id, f); }
    HWND combo(int id, int x, int y, int w) { HWND c = add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, x, y, w, 240, id); SendMessageW(c, CB_SETITEMHEIGHT, WPARAM(-1), S(20)); SendMessageW(c, CB_SETITEMHEIGHT, 0, S(22)); SetWindowTheme(c, look.dark ? L"DarkMode_CFD" : L"Explorer", nullptr); return c; }
    void number(int id, int x, int y, int w) { HWND c = add(L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL | ES_NUMBER, x, y, w, 26, id); SendMessageW(c, EM_SETLIMITTEXT, 7, 0); SetWindowTheme(c, look.dark ? L"DarkMode_CFD" : L"Explorer", nullptr); }

    static std::wstring reward_text(const Reward& r) { std::string name = r.type; for (auto& t : reward_types()) if (r.type == t.id) name = t.name; return std::to_wstring(r.amount) + L"  " + wide(name); }
    std::wstring row(size_t i) const { const Step& s = track.steps[i]; return std::to_wstring(i + 1) + L"\t" + std::to_wstring(s.tokens) + L"\t" + reward_text(s.free) + L"\t" + reward_text(s.pass); }
    int selected() const { const int i = int(send(kSteps, LB_GETCURSEL)); return i >= 0 && i < int(track.steps.size()) ? i : -1; }

    void show_problem() { const std::string p = track_problem(track); SetWindowTextW(item(kProblem), p.empty() ? L"" : wide("Not ready to save: " + p + ".").c_str()); EnableWindow(item(IDOK), p.empty()); InvalidateRect(item(IDOK), nullptr, FALSE); }
    void show_step() {
        filling = true; const int i = selected(); for (int id : {int(kTokens), int(kFreeType), int(kFreeAmount), int(kPassType), int(kPassAmount), int(kRemove)}) EnableWindow(item(id), i >= 0);
        if (i >= 0) {
            const Step& s = track.steps[size_t(i)]; SetDlgItemInt(win, kTokens, UINT(s.tokens), FALSE); SetDlgItemInt(win, kFreeAmount, UINT(s.free.amount), FALSE); SetDlgItemInt(win, kPassAmount, UINT(s.pass.amount), FALSE);
            for (size_t t = 0; t < reward_types().size(); t++) { if (s.free.type == reward_types()[t].id) send(kFreeType, CB_SETCURSEL, t); if (s.pass.type == reward_types()[t].id) send(kPassType, CB_SETCURSEL, t); }
        }
        filling = false;
    }
    void show_all(int select) {
        filling = true; send(kSteps, WM_SETREDRAW, FALSE); send(kSteps, LB_RESETCONTENT); for (size_t i = 0; i < track.steps.size(); i++) send(kSteps, LB_ADDSTRING, 0, LPARAM(row(i).c_str()));
        send(kSteps, WM_SETREDRAW, TRUE); InvalidateRect(item(kSteps), nullptr, TRUE); send(kSteps, LB_SETCURSEL, WPARAM(std::clamp(select, 0, std::max(0, int(track.steps.size()) - 1))));
        SetDlgItemInt(win, kCharTokens, UINT(track.character_tokens), FALSE); auto& c = track_characters();
        for (size_t i = 0; i < c.size(); i++) { if (c[i] == track.free_character) send(kFreeChar, CB_SETCURSEL, i); if (c[i] == track.pass_character) send(kPassChar, CB_SETCURSEL, i); }
        filling = false; show_step(); show_problem();
    }
    void read_controls() {   // every change counts at once; nothing is final until Save
        if (filling) return; auto value = [&](int id) { return int(std::min(GetDlgItemInt(win, id, nullptr, FALSE), UINT(9999999))); }; auto type = [&](int id) { return std::string(reward_types()[size_t(std::max<LRESULT>(0, send(id, CB_GETCURSEL)))].id); };
        if (const int i = selected(); i >= 0) {
            Step& s = track.steps[size_t(i)]; const Step n{value(kTokens), {type(kFreeType), value(kFreeAmount)}, {type(kPassType), value(kPassAmount)}};
            if (!(n == s)) { s = n; filling = true; send(kSteps, LB_DELETESTRING, WPARAM(i)); send(kSteps, LB_INSERTSTRING, WPARAM(i), LPARAM(row(size_t(i)).c_str())); send(kSteps, LB_SETCURSEL, WPARAM(i)); filling = false; }
        }
        auto& c = track_characters(); track.character_tokens = value(kCharTokens); if (LRESULT a = send(kFreeChar, CB_GETCURSEL); a >= 0) track.free_character = c[size_t(a)]; if (LRESULT b = send(kPassChar, CB_GETCURSEL); b >= 0) track.pass_character = c[size_t(b)];
        show_problem();
    }
    std::filesystem::path ask_file(bool save) {
        wchar_t file[MAX_PATH] = L""; if (save) wcscpy(file, event == "relic-rush" ? L"Relic Rush rewards.json" : L"Lava Escape rewards.json");
        OPENFILENAMEW o{}; o.lStructSize = sizeof o; o.hwndOwner = win; o.lpstrFile = file; o.nMaxFile = MAX_PATH; o.lpstrFilter = L"Rewards (*.json)\0*.json\0All files\0*.*\0"; o.lpstrDefExt = L"json";
        o.Flags = OFN_NOCHANGEDIR | (save ? OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST : OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST); return (save ? GetSaveFileNameW(&o) : GetOpenFileNameW(&o)) ? std::filesystem::path(file) : std::filesystem::path();
    }
    void command(int id, int code) {
        std::string err;
        if (code == EN_CHANGE && (id == kTokens || id == kFreeAmount || id == kPassAmount || id == kCharTokens)) read_controls();
        else if (code == CBN_SELCHANGE && (id == kFreeType || id == kPassType || id == kFreeChar || id == kPassChar)) read_controls();
        else if (code == LBN_SELCHANGE && id == kSteps) show_step();
        else if (code != BN_CLICKED) return;
        else if (id == kGenerate) { track = generate_track(event, int(send(kDifficulty, CB_GETCURSEL)), uint32_t(GetTickCount64() * 2654435761u)); show_all(0); }
        else if (id == kOriginal) { track = original_track(event); show_all(0); }
        else if (id == kImport) { if (auto f = ask_file(false); !f.empty()) { if (import_track(f, track, err)) show_all(0); else MessageBoxW(win, wide("These rewards could not be imported: " + err + ".").c_str(), L"Import rewards", MB_ICONWARNING); } }
        else if (id == kExport) {
            if (const std::string p = track_problem(track); !p.empty()) MessageBoxW(win, wide("Fix this first: " + p + ".").c_str(), L"Export rewards", MB_ICONWARNING);
            else if (auto f = ask_file(true); !f.empty() && !export_track(f, track, err)) MessageBoxW(win, wide("The rewards could not be exported: " + err + ".").c_str(), L"Export rewards", MB_ICONWARNING); }
        else if (id == kAdd) {   // a copy of the chosen one, halfway to the next
            if (track.steps.size() >= size_t(kMaxSteps)) { MessageBoxW(win, (L"There can be at most " + std::to_wstring(kMaxSteps) + L" rewards.").c_str(), L"Rewards", MB_ICONINFORMATION); return; }
            const int i = selected(); Step s = i >= 0 ? track.steps[size_t(i)] : Step{0, {"bar-gold", 50}, {"bar-gold", 800}}; const int next = i + 1 < int(track.steps.size()) ? track.steps[size_t(i + 1)].tokens : track.character_tokens;
            s.tokens += std::max(1, (next - s.tokens) / 2); track.steps.insert(track.steps.begin() + i + 1, s); show_all(i + 1); }
        else if (id == kRemove) { if (const int i = selected(); i >= 0) { track.steps.erase(track.steps.begin() + i); show_all(i); } }
        else if (id == IDOK) { saved = track_problem(track).empty(); done = saved; }
        else if (id == IDCANCEL) done = true;
    }
    void build() {
        const int w = 600; button(L"Generate", 20, 16, 100, kGenerate); HWND d = combo(kDifficulty, 128, 18, 120); for (auto* t : {L"Easy", L"Normal", L"Hard"}) SendMessageW(d, CB_ADDSTRING, 0, LPARAM(t)); SendMessageW(d, CB_SETCURSEL, 1, 0);
        button(L"Original", 264, 16, 100, kOriginal); button(L"Import...", 372, 16, 100, kImport); button(L"Export...", 480, 16, 100, kExport);
        label(L"#", 24, 60, 30); label(L"TOKENS NEEDED", 60, 60, 110); label(L"FOR EVERYONE", 180, 60, 150); label(L"WITH THE PASS", 380, 60, 150);
        HWND l = add(L"LISTBOX", L"", WS_BORDER | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY | LBS_USETABSTOPS | LBS_NOINTEGRALHEIGHT, 20, 80, w - 40, 230, kSteps); SetWindowTheme(l, look.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        SendMessageW(l, LB_SETITEMHEIGHT, 0, S(20)); { HDC dc = GetDC(l); HGDIOBJ o = SelectObject(dc, look.font); SIZE z{}; GetTextExtentPoint32W(dc, L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz", 52, &z); SelectObject(dc, o); ReleaseDC(l, dc);
            const double unit = z.cx / 52.0 / 4; int stops[] = {int(S(38) / unit), int(S(158) / unit), int(S(358) / unit)}; SendMessageW(l, LB_SETTABSTOPS, 3, LPARAM(stops)); }   // tab stops count in quarters of an average letter
        label(L"TOKENS", 20, 322, 80); label(L"FOR EVERYONE", 112, 322, 150); label(L"WITH THE PASS", 324, 322, 150);
        number(kTokens, 20, 340, 80); combo(kFreeType, 112, 340, 130); number(kFreeAmount, 248, 340, 64); combo(kPassType, 324, 340, 130); number(kPassAmount, 460, 340, 64);
        for (auto& t : reward_types()) for (int id : {int(kFreeType), int(kPassType)}) send(id, CB_ADDSTRING, 0, LPARAM(wide(t.name).c_str()));
        button(L"Add reward", 20, 376, 110, kAdd); button(L"Remove", 138, 376, 100, kRemove);
        label(L"LAST: A CHARACTER.  TOKENS", 20, 422, 190); label(L"FOR EVERYONE", 212, 422, 150); label(L"WITH THE PASS", 396, 422, 150);
        number(kCharTokens, 20, 440, 80); combo(kFreeChar, 212, 440, 176); combo(kPassChar, 396, 440, 176); for (auto& c : track_characters()) for (int id : {int(kFreeChar), int(kPassChar)}) send(id, CB_ADDSTRING, 0, LPARAM(wide(character_name(c)).c_str()));
        add(L"STATIC", L"", SS_NOPREFIX, 20, 484, 330, 34, kProblem, look.small_font); button(L"Cancel", 372, 484, 100, IDCANCEL); button(L"Save", 480, 484, 100, IDOK, look.bold);
        show_all(0);
    }
};

LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto* e = reinterpret_cast<Editor*>(GetWindowLongPtrW(h, GWLP_USERDATA)); if (!e) return DefWindowProcW(h, msg, wp, lp);
    switch (msg) {
        case WM_ERASEBKGND: { RECT r; GetClientRect(h, &r); FillRect(HDC(wp), &r, e->look.bg_brush); return 1; }
        case WM_CTLCOLORSTATIC: { HDC dc = HDC(wp); const int id = GetDlgCtrlID(HWND(lp)); SetBkColor(dc, e->look.bg); SetTextColor(dc, id == kProblem ? e->look.bad : id == kMuted ? e->look.muted : e->look.text); return LRESULT(e->look.bg_brush); }
        case WM_CTLCOLORLISTBOX: case WM_CTLCOLOREDIT: { HDC dc = HDC(wp); SetBkColor(dc, e->look.surface); SetTextColor(dc, e->look.text); return LRESULT(e->look.surface_brush); }
        case WM_DRAWITEM: e->look.draw_button(reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE;
        case WM_COMMAND: e->command(LOWORD(wp), HIWORD(wp)); return 0;
        case WM_CLOSE: e->done = true; return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
}  // namespace

bool edit_rewards(const WindowLook& look, const std::string& event, Track& track) {
    static const bool registered = [] { WNDCLASSW wc{}; wc.lpfnWndProc = proc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"GoldRunUnleashedRewards"; wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1)); wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); return RegisterClassW(&wc) != 0; }();
    if (!registered) return false;
    Editor e{look, event, track}; const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN; RECT r{0, 0, e.S(600), e.S(532)}, o; AdjustWindowRect(&r, style, FALSE); GetWindowRect(look.owner, &o);
    const int w = r.right - r.left, h = r.bottom - r.top;
    e.win = CreateWindowW(L"GoldRunUnleashedRewards", event == "relic-rush" ? L"Relic Rush rewards" : L"Lava Escape rewards", style, std::max(0L, o.left + (o.right - o.left - w) / 2), std::max(0L, o.top + (o.bottom - o.top - h) / 2), w, h, look.owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!e.win) return false; SetWindowLongPtrW(e.win, GWLP_USERDATA, LONG_PTR(&e));
    using F = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD); static F dwm = reinterpret_cast<F>(GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmSetWindowAttribute")); BOOL dark = look.dark; if (dwm) dwm(e.win, 20, &dark, sizeof dark);   // dark title bar
    e.build(); EnableWindow(look.owner, FALSE); ShowWindow(e.win, SW_SHOW); SetFocus(e.item(kSteps));
    for (MSG m; !e.done;) { const BOOL got = GetMessageW(&m, nullptr, 0, 0); if (got <= 0) { if (got == 0) PostQuitMessage(int(m.wParam)); break; } if (!IsDialogMessageW(e.win, &m)) { TranslateMessage(&m); DispatchMessageW(&m); } }
    EnableWindow(look.owner, TRUE); SetWindowLongPtrW(e.win, GWLP_USERDATA, 0); DestroyWindow(e.win); SetForegroundWindow(look.owner);
    if (!e.saved || e.track == track) return false; track = e.track; return true;
}
