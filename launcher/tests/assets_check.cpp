// Dev check for the Assets tab's files. usage: launcher_assets_check [<folder of an installed game> <old APK>...]; without arguments only the parts that need no game are checked.
#include "assets.h"
#include <chrono>
#include <cstdio>
#include <fstream>
#include "unity_data.h"
using namespace gru_launcher;
namespace {
int failed = 0; void check(bool ok, const char* what) { std::printf("%s    %s\n", ok ? "ok" : "FAILED", what); failed += !ok; }
}
int main(int argc, char** argv) {
    check(version_newer("6.8.0.3640", "1.2.2.360") && version_newer("26.6.5.21458", "6.8.0.3640") && !version_newer("6.8.0", "6.8.0"), "versions are compared by number");
    check(read_manifest({}).package.empty() && read_manifest({3, 0, 8, 0, 255, 255, 255, 255, 1, 0, 28, 0, 200, 0, 0, 0}).version.empty(), "a damaged manifest gives nothing");
    const auto dir = std::filesystem::temp_directory_path() / "gru_assets_check"; std::error_code ec; std::filesystem::remove_all(dir, ec); std::filesystem::create_directories(dir / "assets" / "6.8.0.1", ec);
    Layout t; t.root = t.program = dir; std::string e; check(asset_sources(t).empty(), "a folder without assets is not a version");
    { std::ofstream(dir / "assets" / "6.8.0.1" / "assets.json") << "{\"textures\":{\"Tom_Default_Body_TEX_RGB\":{},\"Ben_Default_Body_TEX_RGB\":{}}}"; std::ofstream(dir / "assets" / "6.8.0.1" / "Tom_Default_Body_TEX_RGB.tex") << "x"; }
    auto s = asset_sources(t); check(s.size() == 1 && s[0].assets == std::set<std::string>{"character-tom"}, "only assets whose files are there count");
    check(save_asset_choices(t, {{"character-tom", "6.8.0.1"}, {"character-ben", "6.8.0.1"}, {"character-hank", "1.0"}}, e) && load_asset_choices(t) == AssetChoices{{"character-tom", "6.8.0.1"}}, "choices without their assets fall back to the current game");
    check(!remove_assets(t, "../settings", e) && remove_assets(t, "6.8.0.1", e) && load_asset_choices(t).empty(), "a version can be removed, and nothing outside its folder");
    std::filesystem::path none; check(build_assets(t, {}, none, e) && none.empty(), "without choices nothing is built"); std::filesystem::remove_all(dir, ec);
    if (argc > 2) {
        Layout l; l.root = l.program = argv[1]; AssetChoices c;
        for (int i = 2; i < argc; i++) { std::string v, err; const auto t0 = std::chrono::steady_clock::now(); const bool ok = import_assets(l, argv[i], {}, v, err); std::printf("import: %s %s (%.1f s)\n", v.c_str(), ok ? "ok" : err.c_str(), std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()); }
        for (auto& a : asset_sources(l)) { std::printf("%s (city: %s):", a.version.c_str(), a.city.c_str()); for (auto& id : a.assets) { std::printf(" %s", id.c_str()); c.emplace(id, a.version); } std::printf("\n"); }
        {   // a mesh of the current game has to come out as it went in, but for its two sharpness hints
            DataFile d; std::string err; d.open(l.data() / "data.unity3d", err); int all = 0, taken = 0, same = 0;
            for (auto& n : d.nodes()) if (n.name == "resources.assets") { const Bytes b = d.read(n.start, n.size); for (auto& o : read_unity_file(b.data(), b.size()).objects) if (o.type == 43) {
                all++; const Bytes m = convert_mesh(b.data() + o.start, o.size); if (m.empty()) continue; taken++; Bytes was(b.begin() + std::ptrdiff_t(o.start), b.begin() + std::ptrdiff_t(o.start + o.size)); if (was.size() == m.size()) std::copy(m.end() - 24, m.end() - 16, was.end() - 24); same += was == m; } }
            std::printf("current meshes: %d, convertible %d, unchanged by it %d\n", all, taken, same); check(taken > 0 && same == taken, "converting a current mesh changes nothing"); }
        for (int again = 0; again < 2; again++) { std::filesystem::path out; std::string err; const auto t0 = std::chrono::steady_clock::now(); const bool ok = build_assets(l, c, out, err); std::printf("build: %s %s (%.1f s)\n", ok ? "ok" : err.c_str(), out.string().c_str(), std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()); }
    }
    return failed;
}
