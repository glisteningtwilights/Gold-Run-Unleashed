#include "events.h"
#include <chrono>
#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>
#include <random>

namespace gru_launcher {
using nlohmann::json;

const std::vector<Named>& main_events() {
    static const std::vector<Named> v = {{"", "关闭"},   // titles as the game shows them
        {"world-bee-day", "嗡嗡冲刺"}, {"carnival", "狂欢节"}, {"catch-a-smiley", "抓住笑脸"}, {"world-cookie-day", "饼干狂飙"}, {"cops_and_robbers", "警察抓小偷"},
        {"cycle-tour", "骑行之旅"}, {"dino-world", "恐龙世界"}, {"dragon-dash", "神龙冲刺"}, {"fantastic_forces", "奇幻力量"}, {"festive-fun", "节日欢乐"},
        {"flower_power", "花之力量"}, {"china_new_year", "新春庙会（春节）"}, {"galactic_goodies", "银河宝物"}, {"earth-day", "绿色出发"}, {"halloween", "万圣节糖果"},
        {"magic-reigns", "魔法心愿"}, {"masquerade-ball", "假面舞会"}, {"anime_token_event", "热血动漫活动"}, {"moon-festival", "中秋节"}, {"neon-rush", "霓虹冲刺"},
        {"horse-year", "新年新跑"}, {"st-patricks-day", "圣帕特里克节冲刺"}, {"pirate-treasures", "海盗宝藏"}, {"ggj-restore-the-planet", "拯救地球"}, {"sea_stars", "海星"},
        {"snake-off", "贪吃蛇冲刺"}, {"sports_league", "体育联赛"}, {"sports_league_ginger", "体育联赛（守门员金杰）"}, {"lunar-celebrations", "新春庆典"}, {"street_jam", "街头狂欢"},
        {"wild_west", "狂野西部"}, {"wildlife-run", "野生动物跑"}, {"winter-dream", "冬日之梦"}, {"christmas", "冬季奇观（圣诞节）"}};
    return v;
}
const std::vector<Named>& track_events() { static const std::vector<Named> v = {{"", "关闭"}, {"lava-escape", "逃离岩浆"}, {"relic-rush", "遗物冲刺"}}; return v; }
const std::vector<Named>& meowathon_editions() {
    static const std::vector<Named> v = {{"", "关闭"}, {"wacky-space", "疯狂星球：太空汤姆"}, {"wacky-moon", "疯狂星球：中秋节"}, {"medieval-goddess", "中世纪：女神安吉拉"}, {"medieval-mushroom", "中世纪：蘑菇安吉拉"}}; return v; }
const std::vector<Named>& road_events() { static const std::vector<Named> v = {{"", "关闭"}, {"reward-track", "奖励之路"}, {"xmas-reward-track", "礼物之路"}}; return v; }
bool double_up_window(const std::string& text, int& from, int& to) {
    int a, b, c, d; char tail; if (sscanf(text.c_str(), "%d:%d-%d:%d%c", &a, &b, &c, &d, &tail) != 4 || a < 0 || a > 23 || c < 0 || c > 23 || b < 0 || b > 59 || d < 0 || d > 59) return false;
    from = a * 60 + b; to = c * 60 + d; return from < to;   // the game has no window that runs past midnight
}
std::string double_up_text(int from, int to) { char b[24]; snprintf(b, sizeof b, "%02d:%02d-%02d:%02d", from / 60, from % 60, to / 60, to % 60); return b; }
const std::vector<Named>& side_worlds() {
    static const std::vector<Named> v = {{"ancientworld", "远古"}, {"candyworld", "糖果"}, {"futuristicworld", "赛博都市"}, {"flyingworld", "飞行世界"}, {"extractionmedievalworld", "中世纪"}, {"olympicworld", "奥运"}, {"spaceworld", "外太空"}, {"santaworld", "圣诞老人村"},
        {"skateworld", "滑板世界"}, {"underwaterworld", "海底"}, {"veniceworld", "威尼斯运河"}, {"extractionwackyplanet", "疯狂星球"}, {"waterparkworld", "水上乐园"}, {"wildwestworld", "狂野西部"}}; return v; }
const std::set<std::string>& default_side_worlds() { static const std::set<std::string> v = {"ancientworld", "olympicworld", "santaworld"}; return v; }
const std::set<std::string>& own_side_worlds() { static const std::set<std::string> v = {"ancientworld", "extractionmedievalworld", "olympicworld", "santaworld", "extractionwackyplanet"}; return v; }
const std::vector<Named>& zone_rates() { static const std::vector<Named> v = {{"", "关闭"}, {"rare", "稀少"}, {"some", "普通"}, {"often", "频繁"}}; return v; }
const std::vector<Named>& shop_offers() { static const std::vector<Named> v = {{"ultimate", "终极礼包"}, {"mega", "超级特卖"}, {"vip", "VIP 角色"}, {"worlds", "全部世界"}}; return v; }
const std::vector<Named>& reward_types() {
    static const std::vector<Named> v = {{"bar-gold", "金条"}, {"diamond", "钻石"}, {"dynamite", "炸药"}, {"magnet", "磁铁"}, {"helmet", "头盔"}, {"plane", "飞机"}, {"doubler", "双倍"},
        {"lucky-cards", "幸运卡"}, {"free-vault", "保险库"}, {"diamond-vault", "钻石保险库"}, {"character", "角色"}}; return v; }
const std::vector<std::string>& track_characters() {
    static const std::vector<std::string> v = {"agent_tom", "aqua_hank", "astronaut_tom", "biker_tom", "birthday_tom", "bright_angela", "bunny_beauty_angela", "camo_tom", "captain_tom", "carnival_angela", "carnival_tom", "champion_tom",
        "chang_e_angela", "cowboy_angela", "cowboy_tom", "cyber_angela", "cyclist_angela", "digi_angela", "dino_tom", "elf_angela", "explorer_hank", "farming_ginger", "fireman_tom", "flower_becca",
        "football_tom", "general_tom", "genie_angela", "gingerbread_ben", "goalkeeper_ginger", "god_of_war_ben", "goddess_angela", "gymnast_angela", "hanfu_angela", "hawaiian_hank", "hyper_tom", "iron_ben",
        "jkfortun_tom", "king_tom", "kpop2_angela", "kpop_angela", "kungfu_hank", "lucky_angela", "magma_ben", "mighty_angela", "mighty_tom", "mooncake_ginger", "mummy_tom", "mushroom_angela", "neon_tom",
        "pandaa_tom", "persimmon_angela", "phoenix_angela", "pirate_angela", "pirate_ginger", "polar_bear_angela", "police_angela", "police_hank", "police_tom", "princess_angela", "recycling_angela",
        "relic_angela", "relic_becca", "robo_tom", "santa_tom", "shark_hank", "skater_angela", "skater_becca", "skibidi_ginger", "smart_penguin_tom", "snakeoff_tom", "snowman_tom", "space_tom", "splashy_tom",
        "star_angela", "stone_age_hank", "storm_becca", "streamer_tom", "sunny_tom", "super_angela", "super_ginger", "super_tom", "tang_suit_ginger", "tarantula_tom", "toadstool_angela", "unicorn_angela",
        "valentine_angela", "valkyrie_angela", "vr_gamer_tom", "warrior_ben", "willow_angela", "witch_angela", "xmas_ginger", "zombie_ben"};
    return v;
}
std::string character_name(const std::string& id) {
    std::string out; bool up = true; for (char c : id) { if (c == '_') { out += ' '; up = true; } else { out += up && c >= 'a' && c <= 'z' ? char(c - 32) : c; up = false; } } return out;
}

namespace {
bool known(const std::vector<Named>& v, const std::string& id) { return std::any_of(v.begin(), v.end(), [&](const Named& n) { return id == n.id; }); }
bool character_known(const std::string& id) { auto& v = track_characters(); return std::find(v.begin(), v.end(), id) != v.end(); }

json to_json(const Reward& r) { json j = {{"type", r.type}, {"amount", r.amount}}; if (r.type == "character") j["character"] = r.character; return j; }
void write_track(json& j, const Track& t) {
    json steps = json::array(); for (auto& s : t.steps) steps.push_back({{"tokens", s.tokens}, {"free", to_json(s.free)}, {"pass", to_json(s.pass)}});
    j["steps"] = steps; j["character_tokens"] = t.character_tokens; j["free_character"] = t.free_character; j["pass_character"] = t.pass_character;
}
Track read_track(const json& j) {   // throws json::exception on wrong types
    auto reward = [](const json& r) { Reward o; o.type = r.at("type").get<std::string>(); o.amount = r.value("amount", 1); o.character = r.value("character", std::string()); return o; };
    Track t; for (auto& s : j.at("steps")) t.steps.push_back({s.at("tokens").get<int>(), reward(s.at("free")), reward(s.at("pass"))});
    t.character_tokens = j.at("character_tokens").get<int>(); t.free_character = j.at("free_character").get<std::string>(); t.pass_character = j.at("pass_character").get<std::string>(); return t;
}
bool write_file(const std::filesystem::path& p, const json& j, std::string& error) {
    std::error_code ec; std::filesystem::path tmp = p; tmp += ".tmp";   // write beside it, then swap in, so a crash never leaves half a file
    { std::ofstream f(tmp, std::ios::trunc | std::ios::binary); if (f) f << j.dump(2) << "\n"; if (!f) { error = "无法写入 " + p.string(); return false; } }
    std::filesystem::rename(tmp, p, ec); if (ec) { std::filesystem::remove(p, ec); std::filesystem::rename(tmp, p, ec); }
    if (ec) { error = "无法替换 " + p.string() + "：" + ec.message(); return false; }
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

std::string track_warning(const Track& t) {   // not wrong, but past what has been tried in the game
    if (t.steps.size() > size_t(kMaxSteps)) return "奖励超过 " + std::to_string(kMaxSteps) + " 个：游戏可能不会显示该活动";
    if (t.character_tokens > kMaxTokens) return "代币超过 " + std::to_string(kMaxTokens) + "：游戏可能不会显示该活动";
    for (auto& s : t.steps) for (auto* r : {&s.free, &s.pass}) if (r->type != "character" && r->amount == 0) return "尚未测试过数量为 0 的情况：游戏可能不会显示该活动";
    for (auto& s : t.steps) for (auto* r : {&s.free, &s.pass}) if (r->amount > kMaxAmount) return "数量超过 " + std::to_string(kMaxAmount) + "：游戏可能不会显示该活动";
    return "";
}
std::string track_problem(const Track& t) {
    if (t.steps.size() < 2) return "角色之前至少需要 2 个奖励";
    if (t.steps.size() > size_t(kHardSteps)) return "最多只能有 " + std::to_string(kHardSteps) + " 个奖励";
    int last = 0, n = 0;
    for (auto& s : t.steps) {
        const std::string at = "奖励 " + std::to_string(++n);
        if (s.tokens <= last) return at + " 所需代币必须多于前一个"; last = s.tokens;
        for (auto* r : {&s.free, &s.pass}) { if (!known(reward_types(), r->type)) return at + " 含有未知的奖励类型：" + r->type; if (r->type == "character") { if (!character_known(r->character)) return at + " 含有未知的角色：" + r->character; continue; } if (r->amount < 0 || r->amount > kHardNumber) return at + " 的数量超出了 0 到 " + std::to_string(kHardNumber) + " 的范围"; }
    }
    n = 0;
    for (auto& s : t.steps) { ++n; if (s.free.type == "character" && s.pass.type == "character" && s.free.character == s.pass.character) return "奖励 " + std::to_string(n) + " 的“所有人”和“通行证”使用了同一角色，游戏不允许这样"; }
    if (t.character_tokens <= last) return "角色的代币需求必须多于最后一个奖励";
    if (t.character_tokens > kHardNumber) return "角色所需代币超过了 " + std::to_string(kHardNumber);
    if (!character_known(t.free_character)) return "未知角色：" + t.free_character;
    if (!character_known(t.pass_character)) return "未知角色：" + t.pass_character;
    if (t.free_character == t.pass_character) return "两个角色必须不同";
    return "";
}

bool export_track(const std::filesystem::path& file, const Track& t, std::string& error) { json j = {{"format", "gold-run-unleashed-rewards"}, {"version", 1}}; write_track(j, t); return write_file(file, j, error); }
bool import_track(const std::filesystem::path& file, Track& t, std::string& error) {
    std::ifstream f(file, std::ios::binary); if (!f) { error = "无法打开文件"; return false; }
    const json j = json::parse(f, nullptr, false); if (!j.is_object()) { error = "这不是奖励文件"; return false; }
    try { Track n = read_track(j); if (error = track_problem(n); !error.empty()) return false; t = n; return true; }
    catch (const json::exception&) { error = "this is not a rewards file, or part of it is missing"; return false; }
}

std::filesystem::path events_file(const Layout& l) { return l.settings() / "events.json"; }
Events load_events(const Layout& l) {
    Events e; std::ifstream f(events_file(l), std::ios::binary); const json j = f ? json::parse(f, nullptr, false) : json(); if (!j.is_object()) return e;
    auto slot = [&](const char* key, const std::vector<Named>& all, int days = 7) { Slot s; s.days = days; try { auto i = j.find(key); if (i != j.end()) { s.event = i->value("event", ""); s.days = std::clamp(i->value("days", days), 1, 60); s.started = i->value("started", int64_t(0)); s.end = i->value("end", int64_t(0)); } } catch (const json::exception&) { s = {}; s.days = days; }
        if (s.event == "medieval-toadstool") s.event = "medieval-goddess";   // its name in earlier versions
        if (!known(all, s.event)) s.event.clear();
        if (!s.event.empty() && s.end <= 0) {   // from before events had an end: the round it is in now, which is what they used to do
            const int64_t length = int64_t(s.days) * 86400000, now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(), first = std::min(s.started > 0 ? s.started : now, now);
            s.started = first; s.end = first + ((now - first) / length + 1) * length; }
        return s; };
    e.main = slot("main", main_events()); e.track = slot("track", track_events()); e.meowathon = slot("meowathon", meowathon_editions(), 21); e.road = slot("road", road_events());
    try { Track t = read_track(j.at("track")); if (track_problem(t).empty()) e.rewards = t; } catch (const json::exception&) {}
    try { e.arena = j.value("arena", false); if (j.value("soccer", false)) e.soccer = j.value("soccer_rate", "rare"); e.fireworks = j.value("fireworks", ""); e.double_up = j.value("double_up", ""); if (e.double_up == "all-day") e.double_up = "00:00-23:59"; e.carnival_props = j.value("carnival_props", j.value("city", "") == "carnival"); } catch (const json::exception&) {}
    try {
        if (j.contains("side_worlds")) { std::set<std::string> on; for (auto& w : j["side_worlds"]) if (known(side_worlds(), w.get<std::string>())) on.insert(w.get<std::string>()); e.side_worlds = on; }
        else if (const std::string only = j.value("side_world", ""); known(side_worlds(), only)) e.side_worlds = {only};   // earlier versions knew one world or the game's own choice
    } catch (const json::exception&) {}
    try { if (j.contains("shop")) { const json& s = j["shop"]; std::set<std::string> on; for (auto& o : s.at("offers")) if (known(shop_offers(), o.get<std::string>())) on.insert(o.get<std::string>()); e.outfits = s.at("outfits").get<bool>(); e.offers = on; } } catch (const json::exception&) {}
    if (!known(zone_rates(), e.soccer)) e.soccer = "rare"; if (!known(zone_rates(), e.fireworks)) e.fireworks.clear(); { int f, t; if (!double_up_window(e.double_up, f, t)) e.double_up.clear(); }
    expire_events(e, std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
    return e;
}
bool expire_events(Events& e, int64_t now) {
    bool any = false; for (Slot* s : {&e.main, &e.track, &e.meowathon, &e.road}) if (!s->event.empty() && s->end > 0 && s->end <= now) { s->event.clear(); s->end = 0; s->started = 0; any = true; }
    return any;
}
bool save_events(const Layout& l, const Events& e, std::string& error) {
    auto slot = [](const Slot& s) { return json{{"event", s.event}, {"days", s.days}, {"started", s.started}, {"end", s.end}}; };
    json track = slot(e.track); write_track(track, e.rewards);
    json j = {{"main", slot(e.main)}, {"track", track}, {"meowathon", slot(e.meowathon)}, {"road", slot(e.road)}, {"arena", e.arena}, {"soccer", !e.soccer.empty()}, {"soccer_rate", e.soccer}, {"shop", {{"offers", e.offers}, {"outfits", e.outfits}}}, {"side_worlds", e.side_worlds}, {"fireworks", e.fireworks}, {"double_up", e.double_up}, {"carnival_props", e.carnival_props}};
    std::error_code ec; std::filesystem::create_directories(l.settings(), ec); return write_file(events_file(l), j, error);
}
}  // namespace gru_launcher
