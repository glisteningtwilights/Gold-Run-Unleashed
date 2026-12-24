#include "events.h"
#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>
#include <random>

namespace gru_launcher {
using nlohmann::json;

const std::vector<Named>& main_events() {
    static const std::vector<Named> v = {{"", "Off"},   // titles as the game shows them
        {"world-bee-day", "Buzzing Sprint"}, {"carnival", "Carnival"}, {"catch-a-smiley", "Catch Your Smiley"}, {"world-cookie-day", "Cookie Rush"}, {"cops_and_robbers", "Cops and Robbers"},
        {"cycle-tour", "Cycle Tour"}, {"dino-world", "Dino World"}, {"dragon-dash", "Dragon Dash"}, {"fantastic_forces", "Fantastic Forces"}, {"festive-fun", "Festive Fun"},
        {"flower_power", "Flower Power"}, {"china_new_year", "Fortune Festival (Chinese New Year)"}, {"galactic_goodies", "Galactic Goodies"}, {"earth-day", "Grow and Go"}, {"halloween", "Halloween Treats"},
        {"magic-reigns", "Magic Wish"}, {"masquerade-ball", "Masquerade Ball"}, {"anime_token_event", "Mighty Anime Event"}, {"moon-festival", "Moon Festival"}, {"neon-rush", "Neon Rush"},
        {"horse-year", "New Year, New Run"}, {"st-patricks-day", "Paddy's Day Dash"}, {"pirate-treasures", "Pirate Treasures"}, {"ggj-restore-the-planet", "Restore the Planet"}, {"sea_stars", "Sea Stars"},
        {"snake-off", "Snake Dash"}, {"sports_league", "Sports League"}, {"sports_league_ginger", "Sports League (Goalkeeper Ginger)"}, {"lunar-celebrations", "Spring Celebration"}, {"street_jam", "Street Jam"},
        {"wild_west", "Wild West"}, {"wildlife-run", "Wildlife Run"}, {"winter-dream", "Winter Dream"}, {"christmas", "Winter Wonders (Christmas)"}};
    return v;
}
const std::vector<Named>& track_events() { static const std::vector<Named> v = {{"", "Off"}, {"lava-escape", "Lava Escape"}, {"relic-rush", "Relic Rush"}}; return v; }
const std::vector<Named>& meowathon_editions() {
    static const std::vector<Named> v = {{"", "Off"}, {"wacky-space", "Wacky Planet: Space Tom"}, {"wacky-moon", "Wacky Planet: Moon Festival"}, {"medieval-goddess", "Medieval: Goddess Angela"}, {"medieval-mushroom", "Medieval: Mushroom Angela"}}; return v; }
const std::vector<Named>& road_events() { static const std::vector<Named> v = {{"", "Off"}, {"reward-track", "Road to Rewards"}, {"xmas-reward-track", "Present Path"}}; return v; }
const std::vector<Named>& side_worlds() {
    static const std::vector<Named> v = {{"ancientworld", "Ancient"}, {"candyworld", "Candy"}, {"futuristicworld", "Cyber City"}, {"flyingworld", "Flying World"}, {"extractionmedievalworld", "Medieval"}, {"olympicworld", "Olympic"}, {"spaceworld", "Outer Space"}, {"santaworld", "Santa's Village"},
        {"skateworld", "Skate World"}, {"underwaterworld", "Underwater"}, {"veniceworld", "Venice Canals"}, {"extractionwackyplanet", "Wacky Planet"}, {"waterparkworld", "Water Park"}, {"wildwestworld", "Wild West"}}; return v; }
const std::set<std::string>& default_side_worlds() { static const std::set<std::string> v = {"ancientworld", "olympicworld", "santaworld"}; return v; }
const std::set<std::string>& own_side_worlds() { static const std::set<std::string> v = {"ancientworld", "extractionmedievalworld", "olympicworld", "santaworld", "extractionwackyplanet"}; return v; }
const std::vector<Named>& zone_rates() { static const std::vector<Named> v = {{"", "Off"}, {"rare", "Rare"}, {"some", "Normal"}, {"often", "Frequent"}}; return v; }
const std::vector<Named>& shop_offers() { static const std::vector<Named> v = {{"ultimate", "Ultimate Bundle"}, {"mega", "Mega Sale"}, {"vip", "VIP Characters"}, {"worlds", "All Worlds"}}; return v; }
const std::vector<Named>& reward_types() {
    static const std::vector<Named> v = {{"bar-gold", "Gold"}, {"diamond", "Diamonds"}, {"dynamite", "Dynamite"}, {"magnet", "Magnet"}, {"helmet", "Helmet"}, {"plane", "Plane"}, {"doubler", "Doubler"},
        {"lucky-cards", "Lucky Cards"}, {"free-vault", "Vault"}, {"diamond-vault", "Diamond Vault"}}; return v; }
const std::vector<std::string>& track_characters() {
    static const std::vector<std::string> v = {"agent_tom", "aqua_hank", "astronaut_tom", "biker_tom", "bright_angela", "bunny_beauty_angela", "camo_tom", "captain_tom", "carnival_angela", "carnival_tom", "champion_tom",
        "chang_e_angela", "cowboy_angela", "cowboy_tom", "cyber_angela", "cyclist_angela", "digi_angela", "dino_tom", "elf_angela", "explorer_hank", "farming_ginger", "fireman_tom", "flower_becca", "football_tom", "general_tom",
        "genie_angela", "gingerbread_ben", "goalkeeper_ginger", "god_of_war_ben", "goddess_angela", "gymnast_angela", "hanfu_angela", "hawaiian_hank", "hyper_tom", "iron_ben", "king_tom", "kpop_angela", "kungfu_hank", "lucky_angela",
        "magma_ben", "mighty_angela", "mighty_tom", "mooncake_ginger", "mummy_tom", "mushroom_angela", "neon_tom", "persimmon_angela", "phoenix_angela", "pirate_angela", "pirate_ginger", "polar_bear_angela", "princess_angela",
        "recycling_angela", "relic_angela", "relic_becca", "robo_tom", "santa_tom", "shark_hank", "skater_angela", "skater_becca", "smart_penguin_tom", "snowman_tom", "space_tom", "splashy_tom", "star_angela", "stone_age_hank",
        "storm_becca", "streamer_tom", "sunny_tom", "super_angela", "super_ginger", "super_tom", "tang_suit_ginger", "tarantula_tom", "toadstool_angela", "unicorn_angela", "valentine_angela", "valkyrie_angela", "vr_gamer_tom",
        "warrior_ben", "willow_angela", "witch_angela", "xmas_ginger", "zombie_ben"};
    return v;
}
std::string character_name(const std::string& id) {
    std::string out; bool up = true; for (char c : id) { if (c == '_') { out += ' '; up = true; } else { out += up && c >= 'a' && c <= 'z' ? char(c - 32) : c; up = false; } } return out;
}

namespace {
bool known(const std::vector<Named>& v, const std::string& id) { return std::any_of(v.begin(), v.end(), [&](const Named& n) { return id == n.id; }); }
bool character_known(const std::string& id) { auto& v = track_characters(); return std::find(v.begin(), v.end(), id) != v.end(); }

json to_json(const Reward& r) { return {{"type", r.type}, {"amount", r.amount}}; }
void write_track(json& j, const Track& t) {
    json steps = json::array(); for (auto& s : t.steps) steps.push_back({{"tokens", s.tokens}, {"free", to_json(s.free)}, {"pass", to_json(s.pass)}});
    j["steps"] = steps; j["character_tokens"] = t.character_tokens; j["free_character"] = t.free_character; j["pass_character"] = t.pass_character;
}
Track read_track(const json& j) {   // throws json::exception on wrong types
    auto reward = [](const json& r) { Reward o; o.type = r.at("type").get<std::string>(); o.amount = r.value("amount", 1); return o; };
    Track t; for (auto& s : j.at("steps")) t.steps.push_back({s.at("tokens").get<int>(), reward(s.at("free")), reward(s.at("pass"))});
    t.character_tokens = j.at("character_tokens").get<int>(); t.free_character = j.at("free_character").get<std::string>(); t.pass_character = j.at("pass_character").get<std::string>(); return t;
}
bool write_file(const std::filesystem::path& p, const json& j, std::string& error) {
    std::error_code ec; std::filesystem::path tmp = p; tmp += ".tmp";   // write beside it, then swap in, so a crash never leaves half a file
    { std::ofstream f(tmp, std::ios::trunc | std::ios::binary); if (f) f << j.dump(2) << "\n"; if (!f) { error = "cannot write " + p.string(); return false; } }
    std::filesystem::rename(tmp, p, ec); if (ec) { std::filesystem::remove(p, ec); std::filesystem::rename(tmp, p, ec); }
    if (ec) { error = "cannot replace " + p.string() + ": " + ec.message(); return false; }
    return true;
}
}  // namespace

// As players recorded it (talkingtomgoldrun.fandom.com/wiki/Lava_Escape).
Track original_track(const std::string& event) {
    const char *gold = "bar-gold", *gems = "diamond", *tnt = "dynamite", *cards = "lucky-cards", *vault = "free-vault", *big = "diamond-vault"; Track t;
    t.steps = {{50, {vault, 1}, {big, 1}}, {550, {gold, 45}, {gems, 20}}, {1100, {gems, 1}, {cards, 1}}, {1700, {gold, 60}, {gold, 830}}, {2300, {cards, 1}, {tnt, 20}}, {2900, {gold, 155}, {gems, 30}},
        {3500, {gold, 80}, {gold, 900}}, {4200, {gems, 2}, {gold, 920}}, {5200, {gold, 95}, {gems, 30}}, {6200, {cards, 1}, {"magnet", 1}}, {7000, {gold, 105}, {gold, 980}}, {7800, {gems, 3}, {gems, 30}},
        {9400, {gold, 120}, {cards, 1}}, {10700, {gems, 3}, {gold, 1000}}, {11700, {"helmet", 1}, {tnt, 30}}, {12700, {gold, 140}, {cards, 1}}, {13700, {gold, 150}, {gold, 1100}}, {14800, {gems, 4}, {gems, 30}},
        {16300, {gold, 165}, {gold, 1100}}, {17200, {cards, 1}, {"plane", 1}}, {18200, {gold, 175}, {cards, 1}}, {19200, {gems, 5}, {tnt, 20}}, {20300, {gold, 190}, {gold, 1100}}, {21900, {gold, 200}, {gems, 40}},
        {23000, {"doubler", 1}, {big, 1}}, {24100, {gold, 210}, {tnt, 30}}, {25700, {gold, 220}, {cards, 1}}, {26800, {gems, 5}, {gems, 40}}, {28000, {gold, 235}, {gold, 1400}}, {29500, {tnt, 15}, {tnt, 50}},
        {31200, {gold, 245}, {gold, 1400}}, {32200, {gems, 5}, {gems, 40}}, {33200, {gold, 260}, {tnt, 30}}, {35000, {gold, 270}, {cards, 1}}};
    t.character_tokens = 37200; const bool relic = event == "relic-rush"; t.free_character = relic ? "relic_becca" : "explorer_hank"; t.pass_character = relic ? "relic_angela" : "streamer_tom"; return t;
}

Track generate_track(const std::string& event, int difficulty, uint32_t seed) {
    std::mt19937 rng(seed); auto pick = [&](int from, int to) { return from + int(rng() % uint32_t(to - from + 1)); };   // the same everywhere, unlike the standard distributions
    static const int kSteps[] = {18, 26, 34}, kTotal[] = {8000, 20000, 38000}; const int d = std::clamp(difficulty, 0, 2), n = kSteps[d]; Track t;
    auto round_to = [](double v, int unit) { return std::max(unit, int(v / unit + 0.5) * unit); };
    auto reward = [&](bool pass, double way, const std::string& avoid) {   // gold and diamonds grow along the way; the pass side is worth several times more
        for (;;) {
            const int roll = pick(0, 99); Reward r;
            if (roll < 45) r = {"bar-gold", pass ? round_to(700 + 700 * way + pick(-60, 60), 10) : round_to(45 + 230 * way + pick(-10, 10), 5)};
            else if (roll < 65) r = {"diamond", pass ? round_to(20 + 20 * way, 5) : 1 + int(4 * way + 0.5)};
            else if (roll < 78) r = {"dynamite", pass ? round_to(20 + 30 * way, 5) : 3 + int(12 * way)};
            else if (roll < 88) r = {"lucky-cards", 1};
            else if (roll < 94) { static const char* boosts[] = {"magnet", "helmet", "plane", "doubler"}; r = {boosts[pick(0, 3)], pass ? 2 : 1}; }
            else r = {pass ? "diamond-vault" : "free-vault", 1};
            if (r.type != avoid || r.type == "bar-gold") return r;
        }
    };
    double weight = 0; std::vector<double> gaps; for (int i = 0; i <= n; i++) { gaps.push_back((i == 0 ? 0.1 : 0.7 + 0.6 * i / n) * pick(80, 120)); weight += gaps.back(); }
    double sum = 0; std::string last_free, last_pass;
    for (int i = 0; i <= n; i++) {
        sum += gaps[size_t(i)]; const int before = t.steps.empty() ? 0 : t.steps.back().tokens, tokens = std::max(before + 50, round_to(kTotal[d] * sum / weight, 50));
        if (i == n) { t.character_tokens = tokens; break; }
        const double way = double(i) / n; Step s{tokens, i == 0 ? Reward{"free-vault", 1} : reward(false, way, last_free), i == 0 ? Reward{"diamond-vault", 1} : reward(true, way, last_pass)};
        last_free = s.free.type; last_pass = s.pass.type; t.steps.push_back(s);
    }
    if (event == "relic-rush") { t.free_character = "relic_becca"; t.pass_character = "relic_angela"; }   // the event's own pair
    else { auto& c = track_characters(); const int a = pick(0, int(c.size()) - 1); int b = pick(0, int(c.size()) - 2); if (b >= a) b++; t.free_character = c[size_t(a)]; t.pass_character = c[size_t(b)]; }
    return t;
}

std::string track_problem(const Track& t) {
    if (t.steps.size() < 2) return "there must be at least 2 rewards before the characters";
    if (t.steps.size() > size_t(kMaxSteps)) return "there can be at most " + std::to_string(kMaxSteps) + " rewards";
    int last = 0, n = 0;
    for (auto& s : t.steps) {
        const std::string at = "reward " + std::to_string(++n);
        if (s.tokens <= last) return at + " needs more tokens than the one before it"; last = s.tokens;
        for (auto* r : {&s.free, &s.pass}) { if (!known(reward_types(), r->type)) return at + " has an unknown reward type: " + r->type; if (r->amount < 1 || r->amount > kMaxAmount) return at + " has an amount outside 1 to " + std::to_string(kMaxAmount); }
    }
    if (t.character_tokens <= last) return "the characters need more tokens than the last reward";
    if (t.character_tokens > kMaxTokens) return "the characters need more than " + std::to_string(kMaxTokens) + " tokens";
    if (!character_known(t.free_character)) return "unknown character: " + t.free_character;
    if (!character_known(t.pass_character)) return "unknown character: " + t.pass_character;
    if (t.free_character == t.pass_character) return "the two characters must be different";
    return "";
}

bool export_track(const std::filesystem::path& file, const Track& t, std::string& error) { json j = {{"format", "gold-run-unleashed-rewards"}, {"version", 1}}; write_track(j, t); return write_file(file, j, error); }
bool import_track(const std::filesystem::path& file, Track& t, std::string& error) {
    std::ifstream f(file, std::ios::binary); if (!f) { error = "the file cannot be opened"; return false; }
    const json j = json::parse(f, nullptr, false); if (!j.is_object()) { error = "this is not a rewards file"; return false; }
    try { Track n = read_track(j); if (error = track_problem(n); !error.empty()) return false; t = n; return true; }
    catch (const json::exception&) { error = "this is not a rewards file, or part of it is missing"; return false; }
}

std::filesystem::path events_file(const Layout& l) { return l.settings() / "events.json"; }
Events load_events(const Layout& l) {
    Events e; std::ifstream f(events_file(l), std::ios::binary); const json j = f ? json::parse(f, nullptr, false) : json(); if (!j.is_object()) return e;
    auto slot = [&](const char* key, const std::vector<Named>& all, int days = 7) { Slot s; s.days = days; try { auto i = j.find(key); if (i != j.end()) { s.event = i->value("event", ""); s.days = std::clamp(i->value("days", days), 1, 60); s.started = i->value("started", int64_t(0)); } } catch (const json::exception&) { s = {}; s.days = days; }
        if (s.event == "medieval-toadstool") s.event = "medieval-goddess";   // its name in earlier versions
        if (!known(all, s.event)) s.event.clear(); return s; };
    e.main = slot("main", main_events()); e.track = slot("track", track_events()); e.meowathon = slot("meowathon", meowathon_editions(), 21); e.road = slot("road", road_events());
    try { Track t = read_track(j.at("track")); if (track_problem(t).empty()) e.rewards = t; } catch (const json::exception&) {}
    try { e.arena = j.value("arena", false); if (j.value("soccer", false)) e.soccer = j.value("soccer_rate", "rare"); e.fireworks = j.value("fireworks", ""); e.carnival_props = j.value("carnival_props", j.value("city", "") == "carnival"); } catch (const json::exception&) {}
    try {
        if (j.contains("side_worlds")) { std::set<std::string> on; for (auto& w : j["side_worlds"]) if (known(side_worlds(), w.get<std::string>())) on.insert(w.get<std::string>()); e.side_worlds = on; }
        else if (const std::string only = j.value("side_world", ""); known(side_worlds(), only)) e.side_worlds = {only};   // earlier versions knew one world or the game's own choice
    } catch (const json::exception&) {}
    try { if (j.contains("shop")) { const json& s = j["shop"]; std::set<std::string> on; for (auto& o : s.at("offers")) if (known(shop_offers(), o.get<std::string>())) on.insert(o.get<std::string>()); e.outfits = s.at("outfits").get<bool>(); e.offers = on; } } catch (const json::exception&) {}
    if (!known(zone_rates(), e.soccer)) e.soccer = "rare"; if (!known(zone_rates(), e.fireworks)) e.fireworks.clear();
    return e;
}
bool save_events(const Layout& l, const Events& e, std::string& error) {
    auto slot = [](const Slot& s) { return json{{"event", s.event}, {"days", s.days}, {"started", s.started}}; };
    json track = slot(e.track); write_track(track, e.rewards);
    json j = {{"main", slot(e.main)}, {"track", track}, {"meowathon", slot(e.meowathon)}, {"road", slot(e.road)}, {"arena", e.arena}, {"soccer", !e.soccer.empty()}, {"soccer_rate", e.soccer}, {"shop", {{"offers", e.offers}, {"outfits", e.outfits}}}, {"side_worlds", e.side_worlds}, {"fireworks", e.fireworks}, {"carnival_props", e.carnival_props}};
    std::error_code ec; std::filesystem::create_directories(l.settings(), ec); return write_file(events_file(l), j, error);
}
}  // namespace gru_launcher
