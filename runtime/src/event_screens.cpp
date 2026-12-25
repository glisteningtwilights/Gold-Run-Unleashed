// Widescreen Patches: the event screens (the main event, Lava Escape and Relic Rush, Meowathon).
#include "gru/android_java.h"
#include "gru/detour.h"
#include "gru/il2cpp_bridge.h"
#include "gru/session.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace gru {
// These screens are made for a tall window: in a wide one the texts lie over the characters and only a slice of the lists shows. Drawn smaller, in an area larger by the same factor so that
// the edges stay at the window's edges, they get back the height they were made for. Everything is put back when the window is no longer wide.
std::atomic<int> g_screen_soon{0};
void Session::event_screens_tick() {
    if (!patches_ || !wide_) return;
    Il2cppBridge br(*machine_); auto& mem = machine_->mem();
    const uint64_t obj = br.klass("UnityEngine", "Object"), find = obj ? br.method(obj, "FindObjectsOfType", 2) : 0; if (!find) return;
    if (!patch_buf_) patch_buf_ = machine_->alloc(64);
    auto str = [&](uint64_t o) { std::string r; if (!o) return r; int n = mem.read<int32_t>(o + 0x10); for (int k = 0; k < n && k < 40; k++) { uint16_t c = mem.read<uint16_t>(o + 0x14 + 2 * k); r += c < 128 ? char(c) : '?'; } return r; };
    auto get = [&](uint64_t o, const char* n, float* out, int count) { uint64_t b = br.call_method(o, n); uint64_t p = b ? br.unbox(b) : 0; if (!p) return false; for (int i = 0; i < count; i++) out[i] = mem.read<float>(p + 4 * i); return true; };
    auto put = [&](uint64_t o, const char* n, float x, float y) { mem.write<float>(patch_buf_, x); mem.write<float>(patch_buf_ + 4, y); br.call_method(o, n, {patch_buf_}); };
    struct Fit { std::array<float, 2> size; float extra[2], scale; }; static std::map<uint64_t, Fit> fits; static std::map<uint64_t, std::array<float, 2>> wider; static std::map<uint64_t, std::array<float, 3>> narrowed; static std::set<uint64_t> joined;   // what we changed -> its own size or scale
    auto text = [&](const char* t) { static std::map<std::string, uint64_t> made; auto& b = made[t]; if (!b) b = machine_->alloc_cstr(t); return br.call_raw("il2cpp_string_new", {b}); };
    auto child = [&](uint64_t t, const char* path) { return t ? br.call_method(t, "Find", {text(path)}) : 0; };
    auto name_of = [&](uint64_t t) { return str(br.call_method(t, "get_name")); };
    auto children = [&](uint64_t t) { std::vector<uint64_t> out; const uint64_t b = t ? br.call_method(t, "get_childCount") : 0, q = b ? br.unbox(b) : 0; const int n = q ? mem.read<int32_t>(q) : 0;
        for (int i = 0; i < n && i < 40; i++) { mem.write<int32_t>(patch_buf_, i); if (uint64_t c = br.call_method(t, "GetChild", {patch_buf_})) out.push_back(c); } return out; };
    auto scale = [&](uint64_t t, float x, float y, float z) { mem.write<float>(patch_buf_, x); mem.write<float>(patch_buf_ + 4, y); mem.write<float>(patch_buf_ + 8, z); br.call_method(t, "set_localScale", {patch_buf_}); };
    auto fit = [&](uint64_t t, float k, float width = 0) {   // t fills its parent; k = how much smaller it is drawn, 1 puts it back; width = not as wide as its parent but this, in its own measure
        float now[2], rect[4]; if (!t || !get(t, "get_sizeDelta", now, 2) || !get(t, "get_rect", rect, 4)) return; auto it = fits.find(t);
        const bool ours = it != fits.end() && std::fabs(now[0] - it->second.size[0] - it->second.extra[0]) < 1 && std::fabs(now[1] - it->second.size[1] - it->second.extra[1]) < 1;
        if (k >= 1) { if (ours) { put(t, "set_sizeDelta", it->second.size[0], it->second.size[1]); scale(t, 1, 1, 1); } if (it != fits.end()) fits.erase(it); return; }
        Fit f{}; f.scale = k; f.size = ours ? it->second.size : std::array<float, 2>{now[0], now[1]};
        for (int i = 0; i < 2; i++) f.extra[i] = (rect[2 + i] - (ours ? it->second.extra[i] : 0)) * (1 / k - 1);   // of the size it has when untouched
        if (width > 0) f.extra[0] = width - (rect[2] - (ours ? it->second.extra[0] : 0));
        if (ours && std::fabs(f.extra[0] - it->second.extra[0]) < 1 && std::fabs(f.extra[1] - it->second.extra[1]) < 1 && it->second.scale == k) return;
        put(t, "set_sizeDelta", f.size[0] + f.extra[0], f.size[1] + f.extra[1]); scale(t, k, k, 1); fits[t] = f;
    };
    auto widen = [&](uint64_t t, float x, bool both = false) {   // x = the sideways scale it needs, at least its own; both = upwards as well
        float sc[3]; if (!t || !get(t, "get_localScale", sc, 3)) return; auto it = wider.find(t); const bool ours = it != wider.end() && std::fabs(sc[0] - it->second[1]) < 0.001f;
        const float own = ours ? it->second[0] : sc[0], w = std::max(own, x); if (std::fabs(sc[0] - w) > 0.001f) scale(t, w, both ? w : sc[1], sc[2]); if (w > own) wider[t] = {own, w}; else wider.erase(t);
    };
    auto narrow = [&](uint64_t t, float widest) {   // a bar as wide as its row: at most this wide and in the middle, 0 puts it back
        float a0[2], a1[2], size[2], pos[2], pivot[2], rect[4]; if (!get(t, "get_anchorMin", a0, 2) || !get(t, "get_anchorMax", a1, 2) || a0[0] != 0 || a1[0] != 1 || !get(t, "get_sizeDelta", size, 2) || !get(t, "get_anchoredPosition", pos, 2) || !get(t, "get_pivot", pivot, 2) || !get(t, "get_rect", rect, 4)) return;
        auto it = narrowed.find(t); const bool ours = it != narrowed.end() && std::fabs(size[0] - it->second[0] + it->second[2]) < 1; const float own = ours ? it->second[0] : size[0], at = ours ? it->second[1] : pos[0], row = rect[2] - size[0];
        const float cut = widest > 0 ? std::max(0.0f, row - widest) : 0; if (ours ? std::fabs(cut - it->second[2]) < 1 : cut == 0) return;
        put(t, "set_sizeDelta", own - cut, size[1]); put(t, "set_anchoredPosition", at + cut * (0.5f - pivot[0]), pos[1]); if (cut > 0) narrowed[t] = {own, at, cut}; else narrowed.erase(t);
    };
    auto join = [&](uint64_t t, bool on) {   // t is drawn on a canvas of its own on top of the list, which cannot cut it off at its edges: back into the list, or as it was
        const uint64_t k = br.klass("UnityEngine", "Canvas"), own = k && t ? br.call_method(t, "GetComponent", {br.type_object(k)}) : 0, b = own ? br.call_method(own, "get_overrideSorting") : 0, q = b ? br.unbox(b) : 0; if (!q) return;
        const bool above = mem.read<uint8_t>(q) != 0; if (on ? !above : above || !joined.count(own)) return;
        mem.write<uint64_t>(patch_buf_, on ? 0 : 1); br.call_method(own, "set_overrideSorting", {patch_buf_}); if (on) joined.insert(own); else joined.erase(own);
    };
    static const char* kEliminated = "pnl_content/DialogRoot/SaveMeDialog/pnl_content/pnl_obstacleArenaSaveMe/ObstacleArenaDialogBase/VFXParent/";   // Arena Wipeout's red stripes
    uint64_t ck = br.klass("UnityEngine", "Canvas"), carr = ck ? br.invoke(find, 0, {br.type_object(ck), 0}) : 0; const int cn = carr ? mem.read<int32_t>(carr + 0x18) : 0;
    for (int j = 0; j < cn && j < 200; j++) {
        uint64_t c = mem.read<uint64_t>(carr + 0x20 + 8 * j); if (!c || str(br.call_method(c, "get_name")) != "Canvas") continue;
        uint64_t root = br.call_method(c, "get_transform"), top = root; float rect[4]; for (uint64_t up = root; up; up = br.call_method(up, "get_parent")) top = up;
        if (!root || !get(root, "get_rect", rect, 4) || rect[3] < 1) continue;
        const float aspect = rect[2] / rect[3], tall = aspect > 1.2f ? std::min(1.0f, rect[3] / 1920) : 1.0f; const std::string screen = name_of(top);   // 1920 = what they are made for on a tall phone
        if (screen.rfind("FloorIsLavaCharacterSelection", 0) == 0 || screen.rfind("ExtractionMode", 0) == 0) { fit(child(root, "pnl_content"), tall); widen(child(top, "3D/Camera/CharacterSelectionBG"), aspect > 1.05f ? 3.3f * aspect : 0); }
        else if (screen.rfind("ExtractionGameOver", 0) == 0) narrow(child(root, "pnl_content/pnl_bottom"), aspect > 0.85f ? rect[3] * 0.75f : 0);   // the button, as at the end of other runs
        else if (screen.rfind("Runner", 0) == 0) for (const char* stripes : {"LinePlane1", "LinePlane2"}) widen(child(root, (std::string(kEliminated) + stripes).c_str()), aspect > 1.4f ? 200 * aspect : 0);
        else if (screen.rfind("DynamicPrefab", 0) == 0) for (uint64_t page : children(child(root, "pnl_content/pnl_animatedContent/pnl_runtimeContent"))) {
            const std::string what = name_of(page);
            if (what.rfind("DP_TokenEvent", 0) == 0) {   // the list once more, so that the picture, the rewards and the shop fit together, and as wide as a phone, which the pictures are made for
                fit(page, tall); fit(child(page, "pnl_wrapper/scroller"), tall < 1 ? tall * 0.92f : 1, 1080);
                for (uint64_t row : children(child(page, "pnl_wrapper/scroller/Container"))) {
                    const std::string kind = name_of(row);
                    if (kind.rfind("RestoreThePlanet", 0) == 0) for (const char* part : {"Container/pnl_progressBar", "Container/pnl_treeScreen", "Container/pnl_treeScreen/InputSystem"}) join(child(row, part), tall < 1);   // its shop front is wider
                    if (kind.rfind("EarthDay", 0) == 0) if (uint64_t picture = child(row, "Container/pnl_background/img_treeArea")) { widen(picture, tall < 1 ? 1.2f : 0, true); put(picture, "set_anchoredPosition", 0, tall < 1 ? -110.0f : 0); }   // its picture is narrower
                }
            }
            else if (what.rfind("DP_ObstacleArenaTournamentProgression", 0) == 0) fit(page, tall < 1 ? tall * 0.86f : 1);
            else if (what.rfind("DP_FloorIsLavaProgression", 0) == 0) {
                fit(page, tall);
                for (uint64_t part : children(child(page, "pnl_header"))) { float r[4]; if (name_of(part).rfind("img_", 0) == 0 && get(part, "get_rect", r, 4) && r[2] > 1000) widen(part, rect[2] / tall / r[2] * 1.07f); }   // the lava, the sand
            }
        }
    }
}

// The patches look at what is showing twice a second. When a screen or a page is made, the look above is repeated a few times right away, so that it is not seen changing.
void Session::notice_new_screens(uint64_t base) {
    const auto soon = [](Machine&, const uint64_t*) -> uint64_t { g_screen_soon = 24; return 0; };
    detour(*machine_, base + 0x2d25f84, {0xA9BE57FEu, 0xA9014FF4u, 0xB0006235u, 0xD0005094u}, "gru_screen_made", soon);   // StateControllerUiBehaviour.Awake
    detour(*machine_, base + 0x2d6cb1c, {0xF81D0FFEu, 0xA90157F6u, 0xA9024FF4u, 0xD0005FF4u}, "gru_page_made", soon);     // DynamicPrefabEnterHolderUiController.SetUiData
}
}  // namespace gru
