// The Events tab's choices: which of the game's limited-time events and worlds to run on this computer. Kept in settings/events.json, which the player reads at start.
#pragma once
#include "layout.h"
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace gru_launcher {

struct Named { const char *id, *name; };   // what the player understands, what the launcher shows
const std::vector<Named>& main_events();        // one at a time: they share one place in the game
const std::vector<Named>& track_events();       // Lava Escape and Relic Rush, also one at a time
const std::vector<Named>& meowathon_editions();
const std::vector<Named>& road_events();
const std::vector<Named>& side_worlds();        // any of them can take turns; those of lost_kinds() only while an APK that has them is imported
const std::set<std::string>& default_side_worlds();   // the game's own rotation
const std::vector<std::string>& missing_side_worlds();   // side worlds the game once had, whose art is not in the supported APK
const std::vector<Named>& zone_rates();         // how often a soccer pitch or a street with fireworks comes along
const std::vector<Named>& shop_offers();        // bundles for the shop's special offers
const std::vector<Named>& reward_types();
const std::vector<std::string>& track_characters();
std::string character_name(const std::string& id);   // "skater_becca" -> "Skater Becca"

struct Reward { std::string type = "bar-gold"; int amount = 1; bool operator==(const Reward&) const = default; };
struct Step { int tokens = 0; Reward free, pass; bool operator==(const Step&) const = default; };   // tokens: counted from the start of the event
struct Track {   // a reward ladder: the steps, then a character for everyone and one for pass holders
    std::vector<Step> steps; int character_tokens = 0; std::string free_character, pass_character; bool operator==(const Track&) const = default;
};
constexpr int kMaxSteps = 60, kMaxTokens = 1000000, kMaxAmount = 100000;

Track original_track(const std::string& event);                                   // the recorded Lava Escape rewards (Relic Rush's own are not known; it uses the same steps)
Track generate_track(const std::string& event, int difficulty, uint32_t seed);    // 0 easy, 1 normal, 2 hard
std::string track_problem(const Track& t);                                        // empty if the game can use it, otherwise what is wrong
bool export_track(const std::filesystem::path& file, const Track& t, std::string& error);
bool import_track(const std::filesystem::path& file, Track& t, std::string& error);

struct Slot { std::string event; int days = 7; int64_t started = 0; };   // empty event: off. When its days are over it starts again.
struct Events {
    Slot main, track, meowathon{"", 21}, road; Track rewards = original_track("lava-escape");
    bool arena = false, carnival_props = false; std::string soccer, fireworks; std::set<std::string> side_worlds = default_side_worlds();   // soccer, fireworks: "" is off
    std::set<std::string> offers{"ultimate", "mega", "vip", "worlds"}; bool outfits = true;   // the shop's special offers and outfit sets, for when purchases are on
    bool any() const { return !main.event.empty() || !track.event.empty() || !meowathon.event.empty() || !road.event.empty() || arena || !soccer.empty() || !fireworks.empty() || carnival_props || side_worlds != default_side_worlds(); }
};
std::filesystem::path events_file(const Layout& l);
Events load_events(const Layout& l);
bool save_events(const Layout& l, const Events& e, std::string& error);

}  // namespace gru_launcher
