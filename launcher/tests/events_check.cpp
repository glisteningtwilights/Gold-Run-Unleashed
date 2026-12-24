// Checks the reward ladders and that the Events tab's choices survive being saved.
#include "events.h"
#include <cstdio>
#include <fstream>
using namespace gru_launcher;

int main() {
    int bad = 0; auto check = [&](bool ok, const char* what) { std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what); if (!ok) bad++; };
    const auto dir = std::filesystem::temp_directory_path() / "gru_events_check"; std::filesystem::remove_all(dir); std::filesystem::create_directories(dir); std::string err;
    check(track_problem(original_track("lava-escape")).empty() && track_problem(original_track("relic-rush")).empty(), "the original rewards are valid");
    bool all = true, varied = false; for (uint32_t s = 0; s < 3000; s++) { Track t = generate_track(s % 2 ? "relic-rush" : "lava-escape", int(s % 3), s); if (!track_problem(t).empty()) { all = false; std::printf("%u: %s\n", s, track_problem(t).c_str()); break; } varied |= !(t == generate_track("lava-escape", int(s % 3), s + 1)); }
    check(all, "3000 generated ladders are valid"); check(varied && generate_track("lava-escape", 1, 7) == generate_track("lava-escape", 1, 7), "seeds give different ladders, the same seed the same one");
    Track t = generate_track("lava-escape", 2, 42), back; check(export_track(dir / "r.json", t, err) && import_track(dir / "r.json", back, err) && back == t, "export and import give the same ladder");
    auto refuse = [&](const char* text, const char* what) { { std::ofstream(dir / "x.json") << text; } Track u = t; err.clear(); check(!import_track(dir / "x.json", u, err) && !err.empty() && u == t, what); };
    refuse("hello", "refuses a file that is not JSON"); refuse("[]", "refuses a list"); refuse("{\"steps\":5}", "refuses wrong types"); refuse("{\"steps\":[],\"character_tokens\":5,\"free_character\":\"x\",\"pass_character\":\"y\"}", "refuses an empty ladder");
    Track w = t; w.steps[3].tokens = w.steps[2].tokens; check(!track_problem(w).empty(), "finds steps in the wrong order"); w = t; w.steps[0].free.type = "money"; check(!track_problem(w).empty(), "finds unknown rewards"); w = t; w.pass_character = w.free_character; check(!track_problem(w).empty(), "finds the same character twice");
    Layout l; l.program = l.root = dir; Events e; e.main = {"halloween", 3, 1234567890123}; e.track = {"relic-rush", 14, 5}; e.rewards = t; e.arena = true; e.soccer = "some"; e.offers = {"vip"}; e.outfits = false; e.side_worlds = {"santaworld", "extractionmedievalworld"}; e.carnival_props = true; e.fireworks = "often";
    Events r = (save_events(l, e, err), load_events(l)); check(r.main.event == "halloween" && r.main.days == 3 && r.main.started == 1234567890123 && r.track.event == "relic-rush" && r.track.days == 14 && r.rewards == t && r.soccer == "some" && r.offers == e.offers && !r.outfits && r.arena && r.side_worlds == e.side_worlds && r.carnival_props && r.fireworks == "often" && r.any(), "choices survive saving");
    { std::ofstream(events_file(l)) << "{\"main\":{\"event\":\"nope\",\"days\":\"x\"},\"track\":7,\"side_worlds\":3,\"shop\":{\"offers\":4}}"; } r = load_events(l); check(!r.any() && track_problem(r.rewards).empty(), "a broken file means nothing is on"); check(r.offers.size() == shop_offers().size() && r.outfits, "the shop shows everything unless told otherwise");
    { std::ofstream(events_file(l)) << "{\"soccer\":true}"; } check(load_events(l).soccer == "rare", "soccer zones chosen in an older version stay on");
    { std::ofstream(events_file(l)) << "{\"city\":\"carnival\"}"; } check(load_events(l).carnival_props, "the Carnival city of an older version becomes the Carnival props");
    { std::ofstream(events_file(l)) << "{\"side_world\":\"ancientworld\"}"; } check(load_events(l).side_worlds == std::set<std::string>{"ancientworld"}, "a single side world chosen in an older version stays chosen");
    { std::ofstream(events_file(l)) << "{\"side_world\":\"\"}"; } check(load_events(l).side_worlds == default_side_worlds(), "the older random choice is the game's own rotation");
    e.side_worlds.clear(); r = (save_events(l, e, err), load_events(l)); check(r.side_worlds.empty(), "no side worlds at all can be chosen");
    std::filesystem::remove_all(dir); return bad;
}
