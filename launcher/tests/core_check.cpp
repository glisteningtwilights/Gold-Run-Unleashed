// Dev check: installs from an APK bundle into a scratch folder and prints the result. usage: launcher_core_check <bundle> <folder>
#include "installer.h"
#include "settings.h"
#include "mods.h"
#include "mods_create.h"
#include <cstdio>
#include <fstream>
using namespace gru_launcher;
int main(int argc, char** argv) {
    if (argc < 3) return 2;
    Layout l{argv[2]}; std::string err;
    if (!install_game(l, argv[1], [](const std::string& s, double f) { std::printf("[%3.0f%%] %s\n", f * 100, s.c_str()); }, err)) { std::printf("install failed: %s\n", err.c_str()); return 1; }
    auto st = check_install(l); std::printf("installed=%d version=%s package=%s\n", st.installed, st.version.c_str(), st.package.c_str());
    Graphics g = load_graphics(l); g.aspect = Aspect::Tablet; std::string e2; save_graphics(l, g, e2);
    auto w = window_size(load_graphics(l)); std::printf("tablet window %dx%d\n", w.width, w.height);
    { LauncherSettings a; a.theme = "light"; a.accent = "coral"; a.discord_presence = false; a.debug_console = true; a.purchases_enabled = true; a.ads_mode = "offline"; a.last_tab = 2; a.window_x = 100; a.window_y = 50; std::string e3;
      bool ok = save_launcher(l, a, e3); LauncherSettings b = load_launcher(l);
      std::printf("launcher settings round trip: saved=%d %s\n", ok, (b.theme == "light" && b.accent == "coral" && !b.discord_presence && b.debug_console && b.purchases_enabled && b.ads_mode == "offline" && b.last_tab == 2 && b.window_x == 100 && b.window_y == 50) ? "ok" : "MISMATCH"); }
    // mod manager: make two dev mods, one needing the other, and exercise ordering and saving
    std::filesystem::path out; std::string me;
    create_mod_template(l, {"avery.base_tweak", "Base Tweak", "Avery", "Changes things."}, out, me);
    create_mod_template(l, {"avery.addon", "Addon", "Avery", "Needs the tweak."}, out, me);
    { std::ofstream f(l.mods() / "dev" / "avery.addon" / "mod.json"); f << R"({"id":"avery.addon","name":"Addon","version":"1.0.0","author":"Avery","description":"x","api":1,"depends":["avery.base_tweak","base:coins"],"replaces_base":true})"; }
    std::filesystem::create_directories(l.mods() / "dev" / "broken"); std::ofstream(l.mods() / "dev" / "broken" / "mod.json") << "{";
    auto mods = scan_mods(l); std::printf("mods found: %zu\n", mods.size());
    for (auto& m : mods) std::printf("  %-18s enabled=%d replaces_base=%d problem='%s' warning='%s'\n", m.id.c_str(), m.enabled, m.replaces_base, m.problem.c_str(), m.warning.c_str());
    size_t addon = 0; for (size_t i = 0; i < mods.size(); i++) if (mods[i].id == "avery.addon") addon = i;
    set_enabled(mods, addon, true); std::printf("addon warning with tweak off: '%s'\n", mods[addon].warning.c_str());
    move_mod(mods, addon, 1); save_load_order(l, mods, me);
    auto again = scan_mods(l); std::printf("after save: first=%s second=%s addon_enabled=%d\n", again[0].id.c_str(), again[1].id.c_str(), again[0].enabled || again[1].enabled);
    return st.installed ? 0 : 1;
}
