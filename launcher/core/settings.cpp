#include "settings.h"
#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>

namespace gru_launcher {
using nlohmann::json;

const char* aspect_name(Aspect a) {
    switch (a) { case Aspect::Phone: return "phone"; case Aspect::Tablet: return "tablet"; case Aspect::Desktop: return "desktop"; default: return "unlocked"; }
}
Aspect aspect_from_name(const std::string& s) {
    if (s == "tablet") return Aspect::Tablet; if (s == "desktop") return Aspect::Desktop; if (s == "unlocked") return Aspect::Unlocked; return Aspect::Phone;
}

WindowSize window_size(const Graphics& g) {
    double s = std::clamp(g.scale, 0.5, 4.0); int w = 540, h = 960;
    switch (g.aspect) {
        case Aspect::Phone: w = 540; h = 960; break;
        case Aspect::Tablet: w = 720; h = 960; break;
        case Aspect::Desktop: w = 1280; h = 720; break;
        case Aspect::Unlocked: w = 1280; h = 720; break;   // free mode: starts landscape, then the window is resized any way the player likes
    }
    return {int(w * s + 0.5), int(h * s + 0.5)};
}

namespace {
json read(const std::filesystem::path& p) {
    std::ifstream f(p); if (!f) return json::object();
    json j = json::parse(f, nullptr, false); return j.is_object() ? j : json::object();
}
bool write(const std::filesystem::path& p, const json& j, std::string& error) {
    std::error_code ec; std::filesystem::create_directories(p.parent_path(), ec);
    std::filesystem::path tmp = p; tmp += ".tmp";   // write beside it, then swap in, so a crash never leaves half a file
    { std::ofstream f(tmp, std::ios::trunc | std::ios::binary); if (!f) { error = "cannot write " + p.string(); return false; } f << j.dump(2) << "\n"; if (!f) { error = "cannot write " + p.string(); return false; } }
    std::filesystem::rename(tmp, p, ec); if (ec) { std::filesystem::remove(p, ec); std::filesystem::rename(tmp, p, ec); }
    if (ec) { error = "cannot replace " + p.string() + ": " + ec.message(); return false; }
    return true;
}
}  // namespace

Graphics load_graphics(const Layout& l) {
    Graphics g; json j = read(l.settings() / "graphics.json");
    g.api = j.value("api", g.api); g.compat_layer = j.value("compat_layer", g.compat_layer); g.window_mode = j.value("window_mode", g.window_mode);
    g.aspect = aspect_from_name(j.value("aspect", std::string(aspect_name(g.aspect)))); g.scale = j.value("scale", g.scale);
    g.render_scale = std::clamp(j.value("render_scale", g.render_scale), 1.0, 4.0);
    g.anti_aliasing = j.value("anti_aliasing", g.anti_aliasing); if (g.anti_aliasing != "fxaa" && g.anti_aliasing != "lite" && g.anti_aliasing != "smaa") g.anti_aliasing = "off";
    g.vsync = j.value("vsync", g.vsync); g.widescreen = j.value("widescreen", g.widescreen); g.widescreen_patches = j.value("widescreen_patches", g.widescreen_patches); g.frame_limit = j.value("frame_limit", g.frame_limit);
    if (g.frame_limit < 0) g.frame_limit = 60;   // 0 stays "no limit"
    if (g.api == "opengl") g.api = "native-opengl";   // the old OpenGL entry went through ANGLE; it is now our own OpenGL path
    if (g.api != "d3d11" && g.api != "native-vulkan" && g.api != "native-opengl") g.api = "d3d11";   // "vulkan" (through ANGLE) was removed and falls back to Direct3D 11
    return g;
}
bool save_graphics(const Layout& l, const Graphics& g, std::string& error) {
    json j = {{"api", g.api}, {"compat_layer", g.compat_layer}, {"window_mode", g.window_mode}, {"aspect", aspect_name(g.aspect)}, {"scale", g.scale}, {"render_scale", g.render_scale},
              {"anti_aliasing", g.anti_aliasing}, {"vsync", g.vsync}, {"widescreen", g.widescreen}, {"widescreen_patches", g.widescreen_patches}, {"frame_limit", g.frame_limit}};
    return write(l.settings() / "graphics.json", j, error);
}
std::string event_list(const LauncherSettings& s) {
    std::string out; if (s.event_lava_escape) out = "lava-escape"; if (s.event_relic_rush) out += (out.empty() ? "" : ",") + std::string("relic-rush"); return out;
}
LauncherSettings load_launcher(const Layout& l) {
    LauncherSettings s; json j = read(l.settings() / "launcher.json");
    s.theme = j.value("theme", s.theme); s.accent = j.value("accent", s.accent); s.discord_presence = j.value("discord_presence", s.discord_presence); s.debug_console = j.value("debug_console", s.debug_console); s.purchases_enabled = j.value("purchases_enabled", s.purchases_enabled); s.ads_mode = j.value("ads_mode", s.ads_mode); s.auto_update = j.value("auto_update", s.auto_update); s.update_channel = j.value("update_channel", s.update_channel);
    s.event_lava_escape = j.value("event_lava_escape", s.event_lava_escape); s.event_relic_rush = j.value("event_relic_rush", s.event_relic_rush);
    s.last_tab = j.value("last_tab", s.last_tab); s.window_x = j.value("window_x", s.window_x); s.window_y = j.value("window_y", s.window_y);
    return s;
}
bool save_launcher(const Layout& l, const LauncherSettings& s, std::string& error) {
    json j = {{"theme", s.theme}, {"accent", s.accent}, {"discord_presence", s.discord_presence}, {"debug_console", s.debug_console}, {"purchases_enabled", s.purchases_enabled}, {"ads_mode", s.ads_mode}, {"auto_update", s.auto_update}, {"update_channel", s.update_channel}, {"event_lava_escape", s.event_lava_escape}, {"event_relic_rush", s.event_relic_rush},
              {"last_tab", s.last_tab}, {"window_x", s.window_x}, {"window_y", s.window_y}};
    return write(l.settings() / "launcher.json", j, error);
}
}  // namespace gru_launcher
