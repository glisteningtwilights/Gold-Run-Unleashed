// Dev check: installs from an APK bundle into a scratch folder and prints the result. usage: launcher_core_check <bundle> <folder>
#include "installer.h"
#include "settings.h"
#include "mods.h"
#include "mods_create.h"
#include "updater.h"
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
    { LauncherSettings a; a.theme = "light"; a.accent = "coral"; a.discord_presence = false; a.debug_console = true; a.purchases = "give"; a.ads = "off"; a.last_tab = 2; a.window_x = 100; a.window_y = 50; std::string e3;
      bool ok = save_launcher(l, a, e3); LauncherSettings b = load_launcher(l);
      std::printf("launcher settings round trip: saved=%d %s\n", ok, (b.theme == "light" && b.accent == "coral" && !b.discord_presence && b.debug_console && b.purchases == "give" && b.ads == "off" && b.last_tab == 2 && b.window_x == 100 && b.window_y == 50) ? "ok" : "MISMATCH"); }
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
    { bool ok = is_newer("nightly-2026.12.18-050000", "nightly-2026.12.18-044832") && !is_newer("nightly-2026.12.18-044832", "nightly-2026.12.18-050000") && is_newer("v1.10.0", "v1.9.0") && !is_newer("v1.0.0", "v1.0.0")
                && is_newer("v1.0.0", "nightly-2026.12.18-044832");
      std::string body = R"([{"tag_name":"nightly-2026.12.18-050000","prerelease":true,"html_url":"u","assets":[{"name":"GoldRunUnleashed-win64-setup.exe","browser_download_url":"https://github.com/glisteningtwilights/Gold-Run-Unleashed/releases/download/t/s.exe","size":5,"digest":"sha256:ab"}]},
        {"tag_name":"v1.0.0","draft":true},{"tag_name":"nightly-2026.12.17-010101","prerelease":true,"assets":[{"name":"GoldRunUnleashed-Setup-y.exe","browser_download_url":"z"}]}])";
      auto rs = parse_releases(body); auto up = pick_update(rs, "nightly-2026.12.17-010101", "nightly");
      ok = ok && rs.size() == 2 && up && up->tag == "nightly-2026.12.18-050000" && up->setup_sha256 == "ab" && is_trusted_download(up->setup_url) && !pick_update(rs, "dev", "nightly") && !pick_update(rs, "nightly-2026.12.18-050000", "nightly");
      ok = ok && channel_of("v1.0.1-nightly.20261224073500") == "nightly" && channel_of("v1.0.1") == "stable" && is_newer("v1.0.1-nightly.20261224073500", "nightly-2026.12.24-071311") && !is_newer("nightly-2026.12.24-071311", "v1.0.1-nightly.20261224073500")
              && is_newer("v1.0.2-nightly.20270101000000", "v1.0.1-nightly.20261224073500") && is_newer("v1.0.10-nightly.20270201000000", "v1.0.9-nightly.20270101000000");
      auto mixed = parse_releases(R"([{"tag_name":"v1.0.1-nightly.20261224073500","prerelease":true,"assets":[{"name":"GoldRunUnleashed-win64-setup.exe","browser_download_url":"n"}]},{"tag_name":"v1.0.0","assets":[{"name":"GoldRunUnleashed-win64-setup.exe","browser_download_url":"s"}]}])");
      auto from_old = pick_update(mixed, "nightly-2026.12.24-071311", "nightly"), stable = pick_update(mixed, "v0.9.0", "stable");
      ok = ok && from_old && from_old->setup_url == "n" && stable && stable->tag == "v1.0.0" && !pick_update(mixed, "v1.0.0", "stable");
      ok = ok && channel_of("v1.0.2-prerelease.20270101000000") == "prerelease" && is_newer("v1.0.2-prerelease.20270102000000", "v1.0.2-prerelease.20270101000000") && !is_newer("v1.0.2-prerelease.20270101000000", "v1.0.2-prerelease.20270102000000");
      auto three = parse_releases(R"([{"tag_name":"pre-v1.0.1-prerelease.20270101000000","prerelease":true,"assets":[{"name":"GoldRunUnleashed-win64-setup.exe","browser_download_url":"p"}]},{"tag_name":"v1.0.0","assets":[{"name":"GoldRunUnleashed-win64-setup.exe","browser_download_url":"s"}]}])");
      auto pre = pick_update(three, "v1.0.0", "prerelease"), back = pick_update(three, "v1.0.1-nightly.20261224073500", "stable"); ok = ok && pre && pre->setup_url == "p" && back && back->setup_url == "s";
      const std::string rel = R"({"tag_name":"nightly","prerelease":true,"assets":[{"name":"GoldRunUnleashed-win64-setup.exe","size":7,"digest":"sha256:ab","browser_download_url":"https://github.com/glisteningtwilights/Gold-Run-Unleashed/releases/download/nightly/GoldRunUnleashed-win64-setup.exe"}]})";
      auto night = parse_nightly(rel, R"({"object":{"sha":"0123456789abcdef"}})"); auto got = pick_nightly(night, "v1.0.1-nightly.20261224073500", "fedcba9");
      ok = ok && got && got->setup_size == 7 && got->tag == "nightly 0123456" && is_trusted_download(got->setup_url) && !pick_nightly(night, "v1.0.1-nightly.20261224073500", "0123456") && !pick_nightly(night, "dev", "")
              && !parse_nightly(rel, "{}") && !parse_nightly("nonsense", R"({"object":{"sha":"0123456789abcdef"}})") && !pick_update(parse_releases("[" + rel + "]"), "v1.0.0", "stable") && !is_trusted_download("https://example.com/x.exe");
      std::printf("update logic: %s\n", ok ? "ok" : "FAILED"); if (!ok) return 1; }
    return st.installed ? 0 : 1;
}
