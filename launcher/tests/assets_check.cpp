// Dev check for the Assets tab's files. usage: launcher_assets_check [<folder of an installed game> <old APK>...]; without arguments only the parts that need no game are checked.
#include "assets.h"
#include "events.h"
#include "lost_worlds.h"
#include "renew.h"
#include "scenery.h"
#include <algorithm>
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
    { std::ofstream(dir / "assets" / "6.8.0.1" / "assets.json") << "{\"format\":99,\"textures\":{\"Tom_Default_Body_TEX_RGB\":{},\"Ben_Default_Body_TEX_RGB\":{}}}"; std::ofstream(dir / "assets" / "6.8.0.1" / "Tom_Default_Body_TEX_RGB.tex") << "x"; }
    auto s = asset_sources(t); check(s.size() == 1 && !s[0].old && s[0].lost && s[0].assets == std::set<std::string>{"character-tom"}, "only assets whose files are there count");
    check(save_asset_choices(t, {{"character-tom", "6.8.0.1"}, {"character-ben", "6.8.0.1"}, {"character-hank", "1.0"}}, e) && load_asset_choices(t) == AssetChoices{{"character-tom", "6.8.0.1"}}, "choices without their assets fall back to the current game");
    { std::ofstream(dir / "assets" / "6.8.0.1" / "assets.json") << "{\"format\":1,\"textures\":{}}"; } check(asset_sources(t)[0].old && load_asset_choices(t).count("character-ben"), "until an older import is made again, its choices are kept");
    check(!remove_assets(t, "../settings", e) && remove_assets(t, "6.8.0.1", e) && load_asset_choices(t).empty(), "a version can be removed, and nothing outside its folder");
    std::filesystem::path none; check(build_assets(t, {}, false, none, e) && none.empty(), "without choices nothing is built"); std::filesystem::remove_all(dir, ec);
    {
        Shape one, two, back; one.places = {0, 0, 0, 1, 0, 0, 0, 0, 2}; one.colours = {0xff0000ff, 0xff00ff00, 0xffff0000}; one.corners = {0, 1, 2}; Matrix m; m.m[11] = 10; m.m[0] = -1; add_shape(two, one, Matrix()); add_shape(two, one, m);
        const Bytes mesh = make_mesh("both", two); check(read_shape(mesh, back) && back.places == two.places && back.colours == two.colours && back.corners == std::vector<uint32_t>{0, 1, 2, 3, 5, 4}, "two models put into one can be read back, and the mirrored one is turned around");
        check(convert_mesh(mesh.data(), mesh.size()) == mesh && mesh_share(mesh, [](int r, int g, int b) { return r == 255 && !g && !b; }) > 0.3 && mesh_look(mesh).box[5] == 6, "and have the right colours and size");
        const Bytes layered = make_mesh("layers", std::vector<Shape>{one, two}); check(read_shape(layered, back) && back.colours.size() == 9 && back.corners.size() == 9 && layered.size() > make_mesh("layers", back).size(), "a model can have a layer for each material");
        Shape laid = one; laid.picture = {0, 0, 1, 0, 0.5f, 1}; const auto apart = read_layers(make_mesh("laid", std::vector<Shape>{two, laid})); check(apart.size() == 2 && apart[0].places.size() == two.places.size() && apart[1].places == one.places && apart[1].picture == laid.picture, "its layers can be taken apart again, with where they are in their pictures");
        read_shape(mesh, back);
        Shape three; add_shape(three, back, m); Shape four; add_shape(four, three, m.inverse()); check(four.places == back.places, "moving a model there and back changes nothing");
    }
    {
        LostWorld w, back; w.name = "SomeWorld"; w.key = "someworld"; w.air = {1, 2}; w.prefabs.push_back({"a", "b", -5, 3, {{"/x", "x", {1, 2, 3}, {}, "paint", {{4}}, false}}}); w.pieces.push_back({"one", {9}, {{0, "two"}}}); NewStage st; st.name = "stage"; st.picks.resize(8); st.picks[0].list.push_back({"one", 1, 10}); st.rest = {0, 0, 0, 0}; w.stages.push_back(st); w.instead[-7] = 9; w.sounds.push_back({"a.Audio", "", {1, 2}, {{4, "mixer"}}, {{"x/a", "y/a"}}});
        check(unpack(pack(w), back) && pack(back) == pack(w) && back.prefabs[0].id == -5 && !back.prefabs[0].parts[0].on && back.pieces[0].follows[0].second == "two" && back.instead.at(-7) == 9 && back.sounds[0].paths[0].second == "y/a" && back.sounds[0].links[0].first == 4 && !unpack({1, 2}, back), "a lost side world can be kept in a file");
        // Something to run into from 2017: whose, which material, a switch, size, middle. Today it is a script with the middle first.
        Bytes box(24, 0); box[4] = 7; auto put = [&](float x) { const auto* p = reinterpret_cast<const uint8_t*>(&x); box.insert(box.end(), p, p + 4); }; box.insert(box.end(), {1, 1, 0, 0}); for (float x : {1.f, 2.f, 8.f, 0.f, 1.f, 4.f}) put(x);
        UnityFile f; f.old = true; UnityObject o; o.id = 5; o.size = uint32_t(box.size()); o.type = 65; f.objects.push_back(o); const Older now = bring_up_to_date(box, f, [](const std::string&, int64_t) { return std::string(); }); const UnityObject& n = now.f.objects[0];
        const float* at = reinterpret_cast<const float*>(now.bytes.data() + n.start + 36); check(n.type == 114 && n.size == 60 && now.bytes[n.start + 4] == 7 && now.bytes[n.start + 32] == 1 && at[1] == 1.f && at[2] == 4.f && at[5] == 8.f && now.classes.at(5) == "O7BoxCollider", "what one runs into is brought up to date from 2017");
        Bytes object(28, 0); const Bytes text = write_stage(st, [](const std::string& n) { return n == "one" ? 77 : 0; }); object.insert(object.end(), text.begin(), text.end()); NewStage again;
        check(read_stage(object.data(), object.size(), true, [](int64_t id) { return id == 77 ? std::string("one") : ""; }, again) && again.name == "stage" && again.picks[0].list.size() == 1 && again.rest == st.rest && write_stage(st, [](const std::string&) { return 0; }).empty(), "which pieces a run is made of is written as it is read");
        std::string kind; auto number = [](Bytes& b, int32_t v) { const auto* p = reinterpret_cast<const uint8_t*>(&v); b.insert(b.end(), p, p + 4); };
        Bytes motion(12, 0); for (int32_t v : {1, 0, 7, 0, 1, 0, 8, 0, 2, 1, 3}) number(motion, v); const Renewed moves = renew(kMotion, motion.data(), motion.size()); check(moves && moves.data.size() == motion.size() - 12 + 4 && moves.links.size() == 2 && moves.links[1].second == 32 && !renew(kMotion, motion.data(), motion.size() - 4), "what plays animations is brought up to date");
        Bytes machine(28, 0); for (int32_t v : {0, 5, 1, 0, 0, 1, 1, 0, 0, 9, 0, 21, 0, 1, 0, 1, 0, 1, 0}) number(machine, v); const Renewed clips = renew_script("AnimationStateMachine", machine.data(), machine.size(), kind); check(kind == "AnimationStateMachineOld" && clips.data.size() == machine.size() - 28 + 4 && clips.links.size() == 1 && clips.links[0].second == machine.size() - 36, "and what chooses them");
        { AssetSource has; has.looks.push_back({"quest-space", "Quest collectibles", "Space"}); has.looks.push_back({"quest-1.0", "Quest collectibles", "Items from 1.0"}); const auto q = quest_items({has}); auto there = [&](const char* id) { for (auto& t : q) if (t.id == id) return int(t.there); return -1; };
          check(q[0].id == kWinterQuest && q[0].there && there("quest-space") == 1 && there("quest-1.0") == 1 && there("quest-chinatown") == 0 && q.size() == quest_sets().size() + 1, "what missions ask for: today's first, those of the added versions can be chosen, the others are known"); has.lost = true; check(quest_items({has}).size() == quest_sets().size() && !quest_items({has})[1].there, "and without the APK it cannot"); }
        check(side_world_there({}, "ancientworld") && !side_world_there({}, "candyworld"), "a lost side world is only there with a version that has it");
        std::set<std::string> ids; for (auto& w : side_worlds()) ids.insert(w.id); check(ids.size() == side_worlds().size() && std::includes(ids.begin(), ids.end(), own_side_worlds().begin(), own_side_worlds().end()) && !side_world_there({}, "futuristicworld"), "every side world has a name, the current game's own ones too");
    }
    if (argc > 2) {
        Layout l; l.root = l.program = argv[1]; AssetChoices c;
        for (int i = 2; i < argc; i++) { std::string v, err; const auto t0 = std::chrono::steady_clock::now(); const bool ok = import_assets(l, argv[i], "", {}, v, err); std::printf("import: %s %s (%.1f s)\n", v.c_str(), ok ? "ok" : err.c_str(), std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()); }
        const auto sources = asset_sources(l); for (auto& a : sources) std::printf("%s: %zu assets%s\n", a.version.c_str(), a.assets.size(), a.lost ? ", APK not found" : "");
        for (auto& k : asset_kinds(sources)) { std::printf("  %s: %s (%s):", k.category.c_str(), k.name.c_str(), k.id.c_str()); for (auto& a : sources) if (a.assets.count(k.id)) { std::printf(" %s", a.version.c_str()); c.emplace(k.id, a.version); } std::printf("%s\n", k.ours ? "" : ", not in the current game"); if (!k.ours) c.emplace(kCityAsset, k.id); }
        for (auto& t : city_themes(sources)) std::printf("  %s%s;", t.name.c_str(), t.there ? "" : " (missing)"); std::printf("\n");
        {   // a mesh of the current game has to come out as it went in, but for its two sharpness hints
            DataFile d; std::string err; d.open(l.data() / "data.unity3d", err); int all = 0, taken = 0, same = 0;
            for (auto& n : d.nodes()) if (n.name == "resources.assets") { const Bytes b = d.read(n.start, n.size); for (auto& o : read_unity_file(b.data(), b.size()).objects) if (o.type == 43) {
                all++; const Bytes m = convert_mesh(b.data() + o.start, o.size); if (m.empty()) continue; taken++; Bytes was(b.begin() + std::ptrdiff_t(o.start), b.begin() + std::ptrdiff_t(o.start + o.size)); if (was.size() == m.size()) std::copy(m.end() - 24, m.end() - 16, was.end() - 24); same += was == m; } }
            std::printf("current meshes: %d, convertible %d, unchanged by it %d\n", all, taken, same); check(taken > 0 && same == taken, "converting a current mesh changes nothing"); }
        for (int again = 0; again < 2; again++) { std::filesystem::path out; std::string err; const auto t0 = std::chrono::steady_clock::now(); const bool ok = build_assets(l, c, again, out, err); std::printf("build: %s %s (%.1f s)\n", ok ? "ok" : err.c_str(), out.string().c_str(), std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()); }
    }
    return failed;
}
