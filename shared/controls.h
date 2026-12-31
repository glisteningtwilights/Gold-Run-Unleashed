// Key and controller bindings, shared by the launcher (which edits them) and the player (which reads them).
// Stored as settings/controls.json; anything missing or invalid falls back to the defaults.
#pragma once
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#ifdef _WIN32
#include <windows.h>
#endif

namespace gru_controls {

enum Action { Left, Right, Up, Down, JumpSelect, Back, TabLeft, TabRight, HeadStart, HitRobber, kActionCount };
struct ActionInfo { const char* id; const char* name; bool pad_rebindable; };
inline const ActionInfo* actions() {
    static const ActionInfo a[kActionCount] = {
        {"left", "Move left", true}, {"right", "Move right", true}, {"up", "Move up / jump", true}, {"down", "Move down / slide", true},
        {"jump_select", "Jump / select", true}, {"back", "Back / pause", true}, {"tab_left", "Previous tab", true}, {"tab_right", "Next tab", true},
        {"head_start", "Head start", true}, {"hit_robber", "Hit robber / action", true}};
    return a;
}

// XInput button masks
enum : int { kDpadUp = 0x0001, kDpadDown = 0x0002, kDpadLeft = 0x0004, kDpadRight = 0x0008, kStart = 0x0010, kBackBtn = 0x0020, kLeftStick = 0x0040, kRightStick = 0x0080,
             kLB = 0x0100, kRB = 0x0200, kA = 0x1000, kB = 0x2000, kX = 0x4000, kY = 0x8000,
             kLT = 0x10000, kRT = 0x20000 };   // the triggers are not buttons in XInput; the player and launcher add these two bits when a trigger is pressed more than about a third of the way

struct Binding { int keys[2] = {0, 0}; int pads[2] = {0, 0}; };   // keys: Windows virtual-key codes; pads: XInput button masks; 0 = nothing
struct Controls { Binding b[kActionCount]; };

inline Controls defaults() {
    Controls c;
    c.b[Left].keys[0] = 'A';  c.b[Left].keys[1] = 0x25;    c.b[Right].keys[0] = 'D'; c.b[Right].keys[1] = 0x27;
    c.b[Left].pads[0] = kDpadLeft; c.b[Right].pads[0] = kDpadRight; c.b[Up].pads[0] = kDpadUp; c.b[Down].pads[0] = kDpadDown;   // the left stick moves as well, always
    c.b[Up].keys[0] = 'W';    c.b[Up].keys[1] = 0x26;      c.b[Down].keys[0] = 'S';  c.b[Down].keys[1] = 0x28;
    c.b[JumpSelect].keys[0] = 0x20; c.b[JumpSelect].keys[1] = 0x0D; c.b[JumpSelect].pads[0] = kA;
    c.b[Back].keys[0] = 0x1B; c.b[Back].pads[0] = kB; c.b[Back].pads[1] = kStart;
    c.b[TabLeft].keys[0] = 'Q'; c.b[TabLeft].pads[0] = kLB;   c.b[TabRight].keys[0] = 'E'; c.b[TabRight].pads[0] = kRB;
    c.b[HeadStart].keys[0] = 'H'; c.b[HeadStart].pads[0] = kY;
    c.b[HitRobber].keys[0] = 'R'; c.b[HitRobber].keys[1] = 'B'; c.b[HitRobber].pads[0] = kX;
    return c;
}
inline bool is_default(const Controls& c) {
    const Controls d = defaults();
    for (int i = 0; i < kActionCount; i++) for (int s = 0; s < 2; s++) if (c.b[i].keys[s] != d.b[i].keys[s] || c.b[i].pads[s] != d.b[i].pads[s]) return false;
    return true;
}

// Keys that keep their own job in the player (debug menu, screenshots, fullscreen ...) or are modifiers.
inline bool reserved_key(int vk) { return vk == 0x70 || (vk >= 0x76 && vk <= 0x78) || vk == 0x7A || vk == 0x7B || vk == 0x10 || vk == 0x11 || vk == 0x12 || vk == 0x5B || vk == 0x5C || vk == 0x5D || vk == 0x14; }
inline bool valid_key(int vk) { return vk > 0 && vk < 0xFF && !reserved_key(vk); }
inline bool valid_pad(int m) { return m == kDpadUp || m == kDpadDown || m == kDpadLeft || m == kDpadRight || m == kStart || m == kBackBtn || m == kLeftStick || m == kRightStick || m == kLB || m == kRB || m == kLT || m == kRT || m == kA || m == kB || m == kX || m == kY; }

inline int action_for_key(const Controls& c, int vk) {
    for (int i = 0; i < kActionCount; i++) if (vk && (c.b[i].keys[0] == vk || c.b[i].keys[1] == vk)) return i;
    return -1;
}

// Give a key / button to an action's slot; whichever action had it loses it. Returns that action, or -1.
inline int assign_key(Controls& c, int action, int slot, int vk) {
    int took = -1;
    if (vk) for (int i = 0; i < kActionCount; i++) for (int s = 0; s < 2; s++) if (c.b[i].keys[s] == vk && !(i == action && s == slot)) { c.b[i].keys[s] = 0; if (i != action) took = i; }
    c.b[action].keys[slot] = vk; return took;
}
inline int assign_pad(Controls& c, int action, int slot, int mask) {
    int took = -1;
    if (mask) for (int i = 0; i < kActionCount; i++) for (int s = 0; s < 2; s++) if (c.b[i].pads[s] == mask && !(i == action && s == slot)) { c.b[i].pads[s] = 0; if (i != action) took = i; }
    c.b[action].pads[slot] = mask; return took;
}

inline std::string key_name(int vk) {
    if (!vk) return "";
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, char(vk));
    if (vk >= 0x70 && vk <= 0x87) return "F" + std::to_string(vk - 0x6F);
    if (vk >= 0x60 && vk <= 0x69) return "Num " + std::to_string(vk - 0x60);
    switch (vk) { case 0x08: return "Backspace"; case 0x09: return "Tab"; case 0x0D: return "Enter"; case 0x1B: return "Esc"; case 0x20: return "Space"; case 0x21: return "Page Up"; case 0x22: return "Page Down";
        case 0x23: return "End"; case 0x24: return "Home"; case 0x25: return "Left"; case 0x26: return "Up"; case 0x27: return "Right"; case 0x28: return "Down"; case 0x2D: return "Insert"; case 0x2E: return "Delete";
        case 0x6A: return "Num *"; case 0x6B: return "Num +"; case 0x6D: return "Num -"; case 0x6E: return "Num ."; case 0x6F: return "Num /"; }
#ifdef _WIN32
    wchar_t w[64] = L""; const LONG scan = LONG(MapVirtualKeyW(UINT(vk), MAPVK_VK_TO_VSC)) << 16;
    if (scan && GetKeyNameTextW(scan, w, 64) > 0) { std::string out; for (const wchar_t* p = w; *p; p++) out += *p < 128 ? char(*p) : '?'; return out; }
#endif
    char b[16]; std::snprintf(b, sizeof b, "Key %d", vk); return b;
}
inline std::string pad_name(int m) {
    switch (m) { case kA: return "A"; case kB: return "B"; case kX: return "X"; case kY: return "Y"; case kLB: return "LB"; case kRB: return "RB"; case kLT: return "LT"; case kRT: return "RT"; case kDpadUp: return "D-pad up"; case kDpadDown: return "D-pad down"; case kDpadLeft: return "D-pad left"; case kDpadRight: return "D-pad right"; case kStart: return "Start"; case kBackBtn: return "Back (View)";
        case kLeftStick: return "Left stick click"; case kRightStick: return "Right stick click"; default: return ""; }
}

inline Controls from_json(const nlohmann::json& j) {
    Controls c = defaults();
    if (!j.is_object()) return c;
    for (int i = 0; i < kActionCount; i++) {
        auto it = j.find(actions()[i].id); if (it == j.end() || !it->is_object()) continue;
        Binding nb = c.b[i];   // what the file does not say stays as it is by default
        for (int s = 0; s < 2; s++) {
            const auto k = it->find("keys"); if (k != it->end() && k->is_array() && size_t(s) < k->size() && (*k)[size_t(s)].is_number_integer()) { const int v = (*k)[size_t(s)].get<int>(); nb.keys[s] = v == 0 || valid_key(v) ? v : 0; }
            const auto p = it->find("pad"); if (actions()[i].pad_rebindable && p != it->end() && p->is_array() && size_t(s) < p->size() && (*p)[size_t(s)].is_number_integer()) { const int v = (*p)[size_t(s)].get<int>(); nb.pads[s] = v == 0 || valid_pad(v) ? v : 0; }
        }
        c.b[i] = nb;
    }
    // a key or button used twice: the first action keeps it
    for (int i = 0; i < kActionCount; i++) for (int s = 0; s < 2; s++) {
        if (int v = c.b[i].keys[s]) for (int k = 0; k < kActionCount; k++) for (int t = 0; t < 2; t++) if ((k > i || (k == i && t > s)) && c.b[k].keys[t] == v) c.b[k].keys[t] = 0;
        if (int v = c.b[i].pads[s]) for (int k = 0; k < kActionCount; k++) for (int t = 0; t < 2; t++) if ((k > i || (k == i && t > s)) && c.b[k].pads[t] == v) c.b[k].pads[t] = 0;
    }
    return c;
}
inline nlohmann::json to_json(const Controls& c) {
    nlohmann::json j = {{"version", 1}};
    for (int i = 0; i < kActionCount; i++) {
        nlohmann::json o = {{"keys", {c.b[i].keys[0], c.b[i].keys[1]}}};
        if (actions()[i].pad_rebindable) o["pad"] = {c.b[i].pads[0], c.b[i].pads[1]};
        j[actions()[i].id] = o;
    }
    return j;
}
inline Controls load(const std::filesystem::path& file) {
    std::ifstream in(file); if (!in) return defaults();
    nlohmann::json j = nlohmann::json::parse(in, nullptr, false); return j.is_discarded() ? defaults() : from_json(j);
}
inline bool save(const std::filesystem::path& file, const Controls& c, std::string& error) {
    std::error_code ec; std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::trunc); if (!out) { error = "无法写入 " + file.string(); return false; }
    out << to_json(c).dump(2) << "\n"; return bool(out);
}

}  // namespace gru_controls
