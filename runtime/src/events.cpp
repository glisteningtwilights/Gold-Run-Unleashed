#include "gru/events.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <map>
#include <nlohmann/json.hpp>
#include "gru/detour.h"
#include "offers.h"
#include "gru/il2cpp_bridge.h"

namespace gru {
namespace {
using nlohmann::json;
EventSettings g_active;
constexpr int64_t kDay = 86400000;

std::string text_at(const json& j, const char* key) { auto i = j.find(key); return i != j.end() && i->is_string() ? i->get<std::string>() : std::string(); }
int64_t number_at(const json& j, const char* key, int64_t fallback) { auto i = j.find(key); return i != j.end() && i->is_number() ? i->get<int64_t>() : fallback; }

struct Slot { std::string event; int64_t start = 0, end = 0; int days = 7; };   // one chosen event and its current round
Slot slot(const json& plan, const char* key, int64_t now) {
    Slot s; auto i = plan.find(key); if (i == plan.end() || !i->is_object()) return s;
    s.event = text_at(*i, "event"); s.days = int(std::clamp<int64_t>(number_at(*i, "days", 7), 1, 60));
    const int64_t length = s.days * kDay, first = std::min(number_at(*i, "started", now), now);
    s.start = first + (now - first) / length * length; s.end = s.start + length; return s;
}
json timed(const Slot& s) { return {{"sT", s.start}, {"eT", s.end}, {"dID", s.days}}; }

// Lava Escape and Relic Rush: two themes of one event, a ladder of rewards for everyone and for pass holders.
// The game wants at least three steps, a character on both sides of the last one, and the pass's full shop name (it fails to start without). It counts each step from the one before.
json track(const Slot& s, const json& plan) {
    const bool relic = s.event == "relic-rush"; const json& p = plan.at("track"); json steps = json::array(); int64_t reached = 0;
    auto add = [&](int64_t tokens, const std::string& ft, const std::string& fa, const std::string& pt, const std::string& pa) {
        if (tokens <= reached) return; steps.push_back({{"tRTU", tokens - reached}, {"fRT", ft}, {"fRA", fa}, {"sRT", pt}, {"sRA", pa}}); reached = tokens; };
    for (auto& e : p.value("steps", json::array())) {
        const json f = e.value("free", json::object()), h = e.value("pass", json::object());
        add(number_at(e, "tokens", 0), text_at(f, "type"), std::to_string(number_at(f, "amount", 1)), text_at(h, "type"), std::to_string(number_at(h, "amount", 1)));
    }
    add(number_at(p, "character_tokens", 0), "character", text_at(p, "free_character"), "character", text_at(p, "pass_character"));
    if (steps.size() < 3 || steps.back()["fRT"] != "character" || text_at(p, "free_character").empty() || text_at(p, "pass_character").empty()) return nullptr;
    json e = timed(s); e.update({{"id", "local-" + s.event + "-" + std::to_string(s.start)}, {"iAPID", std::string("com.outfit7.talkingtomgoldrun.lava_pass") + (relic ? "_relic" : "")}, {"aFAC", 2}, {"fCD", 2.0},
                                 {"sSXI", false}, {"rNOR", 0}, {"t", relic ? "RELIC" : "LAVA"}, {"fLMC", steps}});
    return e;
}

// Meowathon: run through a special world, collect character shards and bring them out. Each edition's shards belong to two characters.
json meowathon(const Slot& s) {
    // Two kinds of shard, one for each friend. The four that came with two outfits first give the simpler one, then the fancier one. Which outfits belong to an edition is read off
    // the shard pictures; the real prices were on the server, so these are made to fit what a run gives: a spot for a shard has one in 10% of cases in the first stage, 19% in the second
    // and 46% in the third, about one, two and six shards of either kind together.
    struct Edition { const char *name, *id; std::array<const char*, 2> first, second; };
    static const Edition kEditions[] = {{"wacky-space", "wacky_planet", {"space_tom", nullptr}, {"star_angela", nullptr}}, {"wacky-moon", "wacky_planet_2a", {"hanfu_angela", "chang_e_angela"}, {"tang_suit_ginger", "mooncake_ginger"}},
        {"medieval-goddess", "medieval_1a", {"bright_angela", "goddess_angela"}, {"warrior_ben", "god_of_war_ben"}}, {"medieval-mushroom", "medieval_2a", {"toadstool_angela", "mushroom_angela"}, {"warrior_ben", "god_of_war_ben"}}};
    auto e = std::find_if(std::begin(kEditions), std::end(kEditions), [&](const Edition& x) { return s.event == x.name; }); if (e == std::end(kEditions)) return nullptr;
    auto prize = [](const char* type, const char* value, int amount, int price) { return json{{"t", type}, {"v", value}, {"amt", amount}, {"p", price}}; };
    auto list = [&](const std::array<const char*, 2>& outfits) {   // "nR" once each and in this order, then "r" over and over (which may not hold an outfit); p is what each costs on its own
        json once = {prize("CURRENCY", "bar-gold", 200, 1), prize("CURRENCY", "dynamite", 3, 2), prize("CURRENCY", "bar-gold", 400, 2), prize("CURRENCY", "diamond", 5, 3), prize("ADDON", "free-vault", 1, 3), prize("ADDON", outfits[0], 1, 6)};
        if (outfits[1]) for (auto& p : {prize("CURRENCY", "bar-gold", 600, 3), prize("CURRENCY", "dynamite", 5, 3), prize("CURRENCY", "diamond", 10, 4), prize("ADDON", "diamond-vault", 1, 5), prize("ADDON", outfits[1], 1, 10)}) once.push_back(p);
        return json{{"nR", once}, {"r", {prize("CURRENCY", "bar-gold", 300, 3), prize("CURRENCY", "dynamite", 5, 3), prize("CURRENCY", "diamond", 5, 4)}}}; };
    json out = timed(s); out.update({{"eid", e->id}, {"tC", e->first[1] ? e->first[1] : e->first[0]}, {"pO", {0, 1}}, {"p", {list(e->first), list(e->second)}},
        {"gP", {{"m", "hybrid"}, {"lG", {{{"sid", 1}, {"bn", 6}, {"rn", 1}}, {{"sid", 2}, {"bn", 8}, {"rn", 1}}, {{"sid", 3}, {"bn", 8}, {"rn", -1}}}}}}});
    return out;
}

// Road to Rewards: a path of small gifts, claimed one after another; some want a video or dynamite first.
json road(const Slot& s) {
    auto deal = [](int videos, int dynamite, const char* what, int amount) { return json{{"vR", videos}, {"dR", dynamite}, {"r", {{{"t", "CURRENCY"}, {"v", what}, {"a", amount}}}}}; };
    json out = timed(s); out.update({{"t", s.event}, {"cSDI", 0}, {"d", {deal(0, 0, "bar-gold", 100), deal(1, 0, "dynamite", 3), deal(0, 5, "bar-gold", 500), deal(1, 0, "magnet", 2), deal(0, 0, "diamond", 2),
        deal(1, 0, "helmet", 2), deal(0, 10, "bar-gold", 1000), deal(1, 0, "plane", 1), deal(0, 0, "dynamite", 5), deal(1, 0, "diamond", 10)}}});
    return out;
}
}  // namespace

EventSettings event_settings(const std::string& plan_json, int64_t now, const std::string& packs) {
    EventSettings out; json plan = json::parse(plan_json, nullptr, false); if (!plan.is_object()) plan = json::object();
    json ext = json::object(), live = json::object();
    try {
        if (Slot s = slot(plan, "main", now); s.event == "pirate-treasures") {   // the game itself lets the digging event take the main event's place
            json e = timed(s); e["t"] = s.event; live["dEC"] = {e}; out.managers.insert({"DiggingEventManager", "TokenEventManager"});
        } else if (!s.event.empty()) {
            json e = timed(s); e["t"] = s.event; e["pLE"] = false; if (s.event == "carnival") { e["rWTEC"] = {{"nOTpJ", 1}, {"nOTpRB", 1}, {"nOTpBI", 1}}; out.managers.insert("RunnerReskinManager"); }
            ext["tLOEs"] = {e}; out.managers.insert("TokenEventManager");
        }
        if (Slot s = slot(plan, "track", now); !s.event.empty()) if (json e = track(s, plan); !e.is_null()) { live["lOFILEs"] = {e}; out.managers.insert("FloorIsLavaManager"); }
        if (Slot s = slot(plan, "meowathon", now); !s.event.empty()) if (json e = meowathon(s); !e.is_null()) { live["eMv2"] = {e}; out.managers.insert("ExtractionModeManager"); }
        if (Slot s = slot(plan, "road", now); !s.event.empty()) { live["cOs"] = {road(s)}; out.managers.insert("CascadeOfferManager"); }
        out.soccer = plan.value("soccer", false); out.soccer_rate = text_at(plan, "soccer_rate"); out.arena = plan.value("arena", false);
        out.side_world = text_at(plan, "side_world"); out.carnival_city = text_at(plan, "city") == "carnival";
    } catch (const json::exception& e) { std::fprintf(stderr, "[events] the event plan could not be read: %s\n", e.what()); return {}; }
    json shop = json::object();
    if (!packs.empty() && plan.contains("shop") && plan["shop"].is_object()) {   // what the shop shows besides its ordinary packs. More bundles exist, but their pictures were on the server
        static const std::map<std::string, std::string> kOffers = {{"ultimate", "unlock.fullgame.low"}, {"mega", "unlock.mega.sale.v2"}, {"vip", "unlock.vip.characters"}, {"worlds", "unlock.all.worlds"}};
        json offers = json::array(), outfits = json::array();
        for (auto& o : plan["shop"].value("offers", json::array())) if (o.is_string()) {
            const auto known = kOffers.find(o.get<std::string>()); if (known == kOffers.end()) continue;
            const std::string id = "com.outfit7.talkingtomgoldrun." + known->second; offers.push_back({{"id", id}, {"iId", id}, {"iN", false}});
        }
        if (plan["shop"].value("outfits", false)) for (const char* who : {"agent_tom", "astronaut_tom", "captain_tom", "carnival_angela", "carnival_tom", "champion_tom", "cowboy_angela", "cowboy_tom", "cyber_angela", "cyclist_angela", "digi_angela",
            "dino_tom", "elf_angela", "fireman_tom", "football_tom", "general_tom", "genie_angela", "gingerbread_ben", "goalkeeper_ginger", "gymnast_angela", "hyper_tom", "iron_ben", "king_tom", "kpop2_angela", "kungfu_hank", "lucky_angela",
            "mighty_angela", "mighty_tom", "mummy_tom", "persimmon_angela", "phoenix_angela", "pirate_angela", "pirate_ginger", "police_angela", "police_hank", "police_tom", "princess_angela", "recycling_angela", "robo_tom", "santa_tom",
            "shark_hank", "skater_angela", "snowman_tom", "splashy_tom", "stone_age_hank", "storm_becca", "super_angela", "super_ginger", "super_tom", "tarantula_tom", "unicorn_angela", "valentine_angela", "valkyrie_angela", "vr_gamer_tom",
            "witch_angela", "zombie_ben"}) outfits.push_back({{"id", who}, {"sh", true}, {"n", false}, {"s", false}, {"p", false}});   // the game picks four of those not owned yet
        if (!offers.empty()) ext["sIS"] = offers;
        if (!outfits.empty()) shop["cIO"] = outfits;
        out.managers.insert("ShopConfigurationManager");
    }
    if (!packs.empty()) { ext["sIts"] = json::parse(packs); out.managers.insert("BackendIapPackManager"); }
    out.managers.insert("DailyContestConfigurationManager");   // the Daily Contest next to the race button is complete in the game (times, prices, rewards) and only waits to hear that its settings were looked at
    if (!out.managers.empty()) { json all = {{"c7", {{"loe", live}}}}; if (!shop.empty()) all["c7"]["iSBC"] = shop; if (!ext.empty()) all["ext"] = ext; out.text = all.dump(); }
    return out;
}

const std::string& active_event_settings() { return g_active.text; }

namespace {
uint64_t g_universe = 0;   // the game's list of worlds
constexpr uint64_t kSpecial = 0x38, kMeowathon = 0x70;   // UniverseConfig.SpecialWorlds, ExtractionModeWorlds
std::string world_name(GuestMemory& g, uint64_t world) {
    const uint64_t s = world ? g.read<uint64_t>(world + 0x18) : 0; std::string t; if (!s) return t;   // WorldConfig.WorldName
    for (int i = 0, n = std::min(g.read<int32_t>(s + 0x10), 64); i < n; i++) t += char(g.read<uint16_t>(s + 0x14 + 2 * i)); return t;
}
uint64_t find_world(GuestMemory& g, uint64_t field, const std::string& name) {   // in one of the universe's lists
    const uint64_t list = g.read<uint64_t>(g_universe + field), items = list ? g.read<uint64_t>(list + 0x10) : 0;
    for (int i = 0, n = items ? g.read<int32_t>(list + 0x18) : 0; i < n; i++) { const uint64_t w = g.read<uint64_t>(items + 0x20 + 8 * i); if (world_name(g, w) == name) return w; }
    return 0;
}

// Meowathon's worlds have no way back to the city: runs in them end at an extraction point. The side-world is a copy with ordinary streets where the tunnel out and the
// checkpoints would be, so Meowathon itself keeps its own.
uint64_t g_side_copy = 0;
uint64_t side_copy(Machine& m, uint64_t world) {
    Il2cppBridge il(m); auto& g = m.mem();
    auto copy = [&](uint64_t object) {   // field by field, and never collected
        const uint64_t klass = g.read<uint64_t>(object); const uint32_t size = uint32_t(il.call_raw("il2cpp_class_instance_size", {klass})); const uint64_t made = size < 0x1000 ? il.call_raw("il2cpp_object_new", {klass}) : 0;
        if (made) { il.call_raw("il2cpp_gchandle_new", {made, 1}); for (uint32_t i = 0x10; i + 4 <= size; i += 4) g.write<uint32_t>(made + i, g.read<uint32_t>(object + i)); } return made; };
    const uint64_t made = copy(world), stages = g.read<uint64_t>(world + 0x38), exits = stages ? copy(stages) : 0; if (!made || !exits) return 0;   // WorldConfig.Stages
    const uint64_t old = g.read<uint64_t>(stages + 0x10); const int count = g.read<int32_t>(stages + 0x18);
    const uint64_t items = il.call_raw("il2cpp_array_new_specific", {g.read<uint64_t>(old), uint64_t(count)}); if (!items) return 0; il.call_raw("il2cpp_gchandle_new", {items, 1});
    for (int i = 0; i < count; i++) { const uint64_t stage = copy(g.read<uint64_t>(old + 0x20 + 8 * i)); if (!stage) return 0; g.write<int32_t>(stage + 0x14, 1); g.write<uint64_t>(items + 0x20 + 8 * i, stage); }   // each one street long
    g.write<uint64_t>(exits + 0x10, items); g.write<uint64_t>(made + 0x50, exits); g.write<uint64_t>(made + 0x58, exits);   // CheckpointStages, BigTransitionStages
    return made;
}

bool choose_side_world(Machine& m, uint64_t base) {
        if (!detour(m, base + 0x2c67b70, {0xA9BE57FEu, 0xA9014FF4u, 0xF0006815u, 0x2A0103F3u}, "gru_universe", [](Machine&, const uint64_t* a) -> uint64_t { g_universe = a[0]; return 0; })) return false;   // UniverseConfig.GetWorldByIndex
    if (!detour(m, base + 0x2cab764, {0xD10103FFu, 0xF90013FEu, 0xA9034FF4u, 0xF00065F4u}, "gru_side_world", [](Machine& mc, const uint64_t*) -> uint64_t {   // SpecialSideWorldSelector.GetNextSpecialWorld
            auto& g = mc.mem(); if (!g_universe) return 0;
            if (uint64_t w = find_world(g, kSpecial, g_active.side_world)) return w;
            const uint64_t w = g_side_copy;   // Meowathon's worlds work as side-worlds too, once the game counts them as such (it only lets the player out of those)
            if (w) g.write<uint64_t>(g.read<uint64_t>(g.read<uint64_t>(g_universe + kSpecial) + 0x10) + 0x20, w);
            return w; })) return false;
    if (g_active.side_world.rfind("extraction", 0) != 0) return true;
    // Those worlds have no tunnel exit at their start, which is what brings the light back after the gate. If it stays dark, bring it back ourselves.
    return detour(m, base + 0x2c20b58, {0x6DBC2BEBu, 0x6D0123E9u, 0xA90257FEu, 0xA9034FF4u}, "gru_tunnel_light", [](Machine& mc, const uint64_t* a) -> uint64_t {   // CameraFollowPlayer.UpdateSmallTunnelTransitionStepUp
        using clock = std::chrono::steady_clock; static float last = -1; static clock::time_point changed, before;
        auto& g = mc.mem(); const auto now = clock::now(); float p = g.read<float>(a[0] + 0x128);
        if (p != last || now - before > std::chrono::milliseconds(500)) changed = now;
        else if (now - changed > std::chrono::milliseconds(300)) { p = std::min(1.0f, p + std::min(0.1f, std::chrono::duration<float>(now - before).count()) / 0.6f); g.write<float>(a[0] + 0x128, p); }
        last = p; before = now; return 0; });
}
}  // namespace

void events_between_frames(Machine& m) {
    if (g_side_copy || !g_universe || g_active.side_world.rfind("extraction", 0) != 0) return;
    if (const uint64_t w = find_world(m.mem(), kMeowathon, g_active.side_world)) g_side_copy = side_copy(m, w); else g_active.side_world.clear();
}

void install_events(Machine& m, const std::string& plan_json) {
    using namespace std::chrono;
    g_active = event_settings(plan_json, duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count(), g_offers.purchases != Offer::Off ? shop_packs() : std::string());
    const ElfImage* img = m.image("libil2cpp.so"); if (!img) { g_active = {}; return; }
    auto& mem = m.mem(); const uint64_t base = img->base;
    if (!g_active.text.empty()) {
        // Every manager signs up for the settings through RegisterAndTriggerConfigurationChanged(listener); the ones without an event on are not signed up at all.
        const uint64_t ready = base + 0x29c5064;   // get_Ready, "are there settings from the server?": keeps saying no, as without events
        if (mem.read<uint32_t>(ready) == 0xF9401808u && mem.read<uint32_t>(ready + 4) == 0xF100011Fu &&
            detour(m, base + 0x1938db0, {0xD101C3FFu, 0xF90023FEu, 0xA90557F6u, 0xA9064FF4u}, "gru_event_gate", [](Machine& mc, const uint64_t* a) -> uint64_t {
                auto& g = mc.mem(); const uint64_t target = a[1] ? g.read<uint64_t>(a[1] + 0x20) : 0, klass = target ? g.read<uint64_t>(target) : 0;   // Delegate.m_target, its class, the class's name
                return klass && g_active.managers.count(mc.cstr(g.read<uint64_t>(klass + 0x10))) ? 0 : 1; })) {
            mem.write<uint32_t>(ready, 0x52800000u); mem.write<uint32_t>(ready + 4, 0xD65F03C0u); m.invalidate_code(ready, 8);
            std::fprintf(stderr, "[events] on: %s\n", g_active.text.c_str());
        } else { g_active.text.clear(); std::fprintf(stderr, "[events] this game build differs: events stay off\n"); }
    }
    if (!g_active.side_world.empty()) std::fprintf(stderr, "[events] side-world %s: %s\n", g_active.side_world.c_str(), choose_side_world(m, base) ? "chosen" : "not possible in this game build");
    if (g_active.arena) {
        const uint64_t at = base + 0x2b006b4; const bool ok = mem.read<uint32_t>(at) == 0x39406108u;   // ObstacleArenaManager.get_Enabled: its settings come with rewards in the game itself, only switched off
        if (ok) { mem.write<uint32_t>(at, 0x52800028u); m.invalidate_code(at, 4); }
        std::fprintf(stderr, "[events] arena wipeout: %s\n", ok ? "on" : "not possible in this game build");
    }
    if (g_active.soccer) {
        // SpecialSegmentLevelBlockGenerator.IsFootballLevelBlockValid: the pitches come with the Sports League event or with a switch that always says no in this build, and otherwise
        // by a chance that is 0 without the server's settings. "often" turns the switch to yes; the others give the chance, for the event too.
        const uint64_t at = base + 0x2caaba4; const bool ok = mem.read<uint32_t>(at) == 0x370000C0u && mem.read<uint32_t>(at + 0x10) == 0x97F8C005u && mem.read<uint32_t>(at + 0x60) == 0xBD401101u;
        if (ok && g_active.soccer_rate == "often") mem.write<uint32_t>(at + 0x10, 0x52800020u);
        else if (ok) { mem.write<uint32_t>(at, 0xD503201Fu); mem.write<uint32_t>(at + 0x10, 0x52800000u); mem.write<uint32_t>(at + 0x60, g_active.soccer_rate == "some" ? 0x1E2C1001u : 0x1E281001u); }   // fmov s1, 0.5 or 0.125
        if (ok) m.invalidate_code(at, 0x64);
        std::fprintf(stderr, "[events] soccer zones: %s\n", ok ? "on" : "not possible in this game build");
    }
    if (g_active.carnival_city) {
        const uint64_t at = base + 0x2adabd0;   // RunnerReskinManager.get_EnableCarnivalReskins
        const bool ok = mem.read<uint32_t>(at) == 0xA9BF4FFEu && mem.read<uint32_t>(at + 4) == 0xAA0003F3u;
        if (ok) { mem.write<uint32_t>(at, 0x52800020u); mem.write<uint32_t>(at + 4, 0xD65F03C0u); m.invalidate_code(at, 8); }
        std::fprintf(stderr, "[events] carnival city: %s\n", ok ? "on" : "not possible in this game build");
    }
}
}  // namespace gru
