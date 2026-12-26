#include "gru/summon.h"
#include "gru/portable.h"
#include "gru/events.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <map>
#include <random>
#include <nlohmann/json.hpp>
#include "gru/detour.h"
#include "old_worlds.h"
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
// The game holds most events' times against the player's own clock, Lava Escape's against UTC, and Meowathon's against both: UTC to pick the event, the player's clock to count down. These move the times to suit.
// A start is never made later, as an event whose start changes would begin again.
int64_t local_offset(int64_t ms) { const time_t t = time_t(ms / 1000); struct tm r = {}; return localtime_r(&t, &r) ? (int64_t(timegm(&r)) - int64_t(t)) * 1000 : 0; }
json timed_local(const Slot& s, bool picked_by_utc) {
    json out = timed(s); const int64_t end = local_offset(s.end);
    out["sT"] = s.start + std::min<int64_t>(0, local_offset(s.start)); out["eT"] = s.end + (picked_by_utc ? std::max<int64_t>(0, end) : end); return out;
}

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
    // Two kinds of shard, one for each friend, whose rewards follow each other. Order and prices are the real ones, as seen in recordings of the event: an outfit costs 150 shards, or 300 in
    // the Medieval world where gold and diamonds come first; 1000 gold costs 16 and 15 diamonds 70. Two things were not to be seen: the price of the vault, and when the second Medieval outfit comes.
    struct Edition { const char *name, *id, *trial; bool gifts_first; int price; std::array<const char*, 2> first, second; };
    static const Edition kEditions[] = {{"wacky-space", "wacky_planet", "star_angela", false, 150, {"space_tom", nullptr}, {"star_angela", nullptr}}, {"wacky-moon", "wacky_planet_2a", "chang_e_angela", false, 150, {"hanfu_angela", "chang_e_angela"}, {"tang_suit_ginger", "mooncake_ginger"}},
        {"medieval-goddess", "medieval_1a", "warrior_ben", true, 300, {"goddess_angela", "bright_angela"}, {"warrior_ben", "god_of_war_ben"}}, {"medieval-mushroom", "medieval_2a", "warrior_ben", true, 300, {"mushroom_angela", "toadstool_angela"}, {"warrior_ben", "god_of_war_ben"}}};
    auto e = std::find_if(std::begin(kEditions), std::end(kEditions), [&](const Edition& x) { return s.event == x.name; }); if (e == std::end(kEditions)) return nullptr;
    auto prize = [](const char* type, const char* value, int amount, int price) { return json{{"t", type}, {"v", value}, {"amt", amount}, {"p", price}}; };
    const json gold = prize("CURRENCY", "bar-gold", 1000, 16), diamonds = prize("CURRENCY", "diamond", 15, 70), vault = prize("ADDON", "diamond-vault", 1, 100);
    auto list = [&](const std::array<const char*, 2>& outfits) {   // "nR" once each and in this order, then "r" over and over (which may not hold an outfit); p is what each costs on its own
        json once = json::array(); for (const char* o : outfits) if (o) { if (e->gifts_first) { once.push_back(gold); once.push_back(diamonds); } once.push_back(prize("ADDON", o, 1, e->price)); }
        return json{{"nR", once}, {"r", {gold, diamonds, vault}}}; };
    json out = timed_local(s, true); out["sT"] = out["sT"].get<int64_t>() + 1000;   // a second later than in earlier versions, so that a round begun with their other reward list starts over instead of skipping the outfits
    out.update({{"eid", e->id}, {"tC", e->trial}, {"pO", {0, 1}}, {"p", {list(e->first), list(e->second)}},
        {"gP", {{"m", "hybrid"}, {"lG", {{{"sid", 1}, {"bn", 6}, {"rn", 1}}, {{"sid", 2}, {"bn", 8}, {"rn", 1}}, {{"sid", 3}, {"bn", 8}, {"rn", -1}}}}}}});
    return out;
}

// Road to Rewards: a path of small gifts, claimed one after another; some want a video or dynamite first. Magnets, helmets and planes have no picture here and give nothing.
json road(const Slot& s) {
    auto deal = [](int videos, int dynamite, const char* what, int amount, const char* type = "CURRENCY") { return json{{"vR", videos}, {"dR", dynamite}, {"r", {{{"t", type}, {"v", what}, {"a", amount}}}}}; };
    json out = timed_local(s, false); out.update({{"t", s.event}, {"cSDI", 0}, {"d", {deal(0, 0, "bar-gold", 100), deal(1, 0, "dynamite", 3), deal(0, 5, "bar-gold", 500), deal(1, 0, "free-vault", 1, "ADDON"), deal(0, 0, "diamond", 2),
        deal(1, 0, "lucky-cards", 1, "ADDON"), deal(0, 10, "bar-gold", 1000), deal(1, 0, "diamond-vault", 1, "ADDON"), deal(0, 0, "dynamite", 5), deal(1, 0, "diamond", 10)}}});
    return out;
}
}  // namespace

EventSettings event_settings(const std::string& plan_json, int64_t now, const std::string& packs) {
    EventSettings out; json plan = json::parse(plan_json, nullptr, false); if (!plan.is_object()) plan = json::object();
    json ext = json::object(), live = json::object();
    try {
        if (Slot s = slot(plan, "main", now); s.event == "pirate-treasures") {   // the game itself lets the digging event take the main event's place
            json e = timed_local(s, false); e["t"] = s.event; live["dEC"] = {e}; out.managers.insert({"DiggingEventManager", "TokenEventManager"});
        } else if (!s.event.empty()) {
            json e = timed_local(s, false); e["t"] = s.event; e["pLE"] = false; if (s.event == "carnival") { out.carnival_event = true; e["rWTEC"] = {{"nOTpJ", 1}, {"nOTpRB", 1}, {"nOTpBI", 1}}; out.managers.insert("RunnerReskinManager"); }
            ext["tLOEs"] = {e}; out.managers.insert("TokenEventManager");
        }
        if (Slot s = slot(plan, "track", now); !s.event.empty()) if (json e = track(s, plan); !e.is_null()) { live["lOFILEs"] = {e}; out.managers.insert("FloorIsLavaManager"); }
        if (Slot s = slot(plan, "meowathon", now); !s.event.empty()) if (json e = meowathon(s); !e.is_null()) { live["eMv2"] = {e}; out.managers.insert("ExtractionModeManager"); }
        if (Slot s = slot(plan, "road", now); !s.event.empty()) { live["cOs"] = {road(s)}; out.managers.insert("CascadeOfferManager"); }
        out.soccer = plan.value("soccer", false); out.soccer_rate = text_at(plan, "soccer_rate"); out.arena = plan.value("arena", false);
        if (plan.contains("side_worlds") && plan["side_worlds"].is_array()) { std::set<std::string> on; for (auto& w : plan["side_worlds"]) if (w.is_string()) on.insert(w.get<std::string>());
            if (on != std::set<std::string>{"ancientworld", "olympicworld", "santaworld"}) out.side_worlds = on; }   // those three are the game's own rotation
        out.carnival_props = plan.value("carnival_props", false) || text_at(plan, "city") == "carnival"; out.fireworks_rate = text_at(plan, "fireworks");   // earlier launchers had the props among the city looks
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
std::string pass_event_id() {
    const json all = json::parse(g_active.text, nullptr, false); const json::json_pointer at("/c7/loe/lOFILEs/0/id");
    return all.is_object() && all.contains(at) ? all.at(at).get<std::string>() : std::string();
}

namespace {
constexpr uint64_t kSpecial = 0x38;   // UniverseConfig.SpecialWorlds
std::string world_name(GuestMemory& g, uint64_t world) {
    const uint64_t s = world ? g.read<uint64_t>(world + 0x18) : 0; std::string t; if (!s) return t;   // WorldConfig.WorldName
    for (int i = 0, n = std::min(g.read<int32_t>(s + 0x10), 64); i < n; i++) t += char(g.read<uint16_t>(s + 0x14 + 2 * i)); return t;
}
// The side-worlds to take turns. Medieval and Wacky Planet are left over in the game with their own tunnels and checkpoints, unused. Two things of theirs are gone: the list of scenery to
// load, which Meowathon's version of the same world has, and the picture of the big tunnel out, for which another world's tunnel stands in.
struct SideWorld { const char *id, *name, *scenery; };   // the launcher's id, the world, and where its scenery comes from ("": it has its own)
constexpr SideWorld kSideWorlds[] = {{"ancientworld", "ancientworld", ""}, {"olympicworld", "olympicworld", ""}, {"santaworld", "santaworld", ""},
    {"extractionmedievalworld", "medievalworld", "extractionmedievalworld"}, {"extractionwackyplanet", "wackyplanet", "extractionwackyplanet"}};
constexpr uint64_t kPools = 0xb8, kTunnelOut = 0x58;   // WorldConfig.WorldPrefabPoolsConfigRef, BigTransitionStages
std::vector<uint64_t> g_side_worlds; bool g_side_done = false;
std::set<uint64_t> g_lent;   // the worlds whose scenery list was added to

std::vector<uint64_t> loaded(Il2cppBridge& il, GuestMemory& g, const char* ns, const char* cls) {   // every object of a class that the game has in memory
    std::vector<uint64_t> out; const uint64_t k = il.klass(ns, cls), all = k ? il.call_static("UnityEngine", "Resources", "FindObjectsOfTypeAll", {il.type_object(k)}) : 0;
    for (int i = 0, n = all ? g.read<int32_t>(all + 0x18) : 0; i < n; i++) if (uint64_t o = g.read<uint64_t>(all + 0x20 + 8 * i)) out.push_back(o);
    return out;
}
void set_items(Il2cppBridge& il, GuestMemory& g, uint64_t list, const std::vector<uint64_t>& items) {   // a C# List's contents; the new array is never collected
    const uint64_t made = il.call_raw("il2cpp_array_new_specific", {g.read<uint64_t>(g.read<uint64_t>(list + 0x10)), items.size()}); if (!made) return; il.call_raw("il2cpp_gchandle_new", {made, 1});
    for (size_t i = 0; i < items.size(); i++) g.write<uint64_t>(made + 0x20 + 8 * i, items[i]);
    g.write<uint64_t>(list + 0x10, made); g.write<int32_t>(list + 0x18, int32_t(items.size()));
}
std::vector<uint64_t> items_of(GuestMemory& g, uint64_t list) {
    std::vector<uint64_t> out; const uint64_t a = list ? g.read<uint64_t>(list + 0x10) : 0; for (int i = 0, n = a ? g.read<int32_t>(list + 0x18) : 0; i < n; i++) out.push_back(g.read<uint64_t>(a + 0x20 + 8 * i)); return out;
}
const char* lend(Machine& m, Il2cppBridge& il, GuestMemory& g, uint64_t world, uint64_t scenery, uint64_t other) {   // make a leftover world complete; returns what is missing, or nothing
    const uint64_t pool_type = il.klass("Outfit7.TalkingTomGoldRun.Utils.Pooling", "WorldPrefabPoolsConfig"); if (!pool_type) return "the scenery list's class";
    auto pools = [&](uint64_t w) { const uint64_t ref = g.read<uint64_t>(w + kPools); return ref ? il.call_method(ref, "Load", {il.type_object(pool_type)}) : 0; };
    const uint64_t mine = pools(scenery), theirs = pools(other); if (!mine) return "its scenery list"; if (!theirs) return "the tunnel world's scenery list";
    // What is added here is lost if the list is ever read from the game's files again, so it has to stay loaded: HideFlags.DontUnloadUnusedAsset for when the engine tidies up (between
    // menus), and see choose_side_worlds for when the game puts a world away after a run.
    il.call_raw("il2cpp_gchandle_new", {mine, 0}); const uint64_t keep = m.alloc(8); g.write<uint64_t>(keep, 32);
    bool can = false; il.call_method(mine, "set_hideFlags", {keep}, &can); if (!can) return "a way to keep its scenery list loaded";
    auto all = items_of(g, g.read<uint64_t>(mine + 0x20)); size_t added = 0;   // PoolValues
    auto name_of = [&](uint64_t pool) { const uint64_t prefab = g.read<uint64_t>(pool + 0x10), name = prefab ? il.call_method(prefab, "get_name") : 0; std::string t; for (int i = 0, n = name ? std::min(g.read<int32_t>(name + 0x10), 80) : 0; i < n; i++) t += char(g.read<uint16_t>(name + 0x14 + 2 * i)); return t; };
    bool own = false; for (uint64_t pool : all) own |= name_of(pool).compare(0, 7, "Tunnel_") == 0;   // its real one, from an older version: the launcher put it there
    for (uint64_t pool : items_of(g, g.read<uint64_t>(theirs + 0x20))) {
        const uint64_t prefab = g.read<uint64_t>(pool + 0x10); const std::string t = name_of(pool);
        if (t != "special_subway_exit" && (own || t.find("Tunnel") == std::string::npos)) continue;
        bool have = false; for (uint64_t p : all) have |= g.read<uint64_t>(p + 0x10) == prefab; added++; if (!have) all.push_back(pool);
    }
    if (added < (own ? 1u : 2u)) return "the big tunnel";
    set_items(il, g, g.read<uint64_t>(mine + 0x20), all);
    g.write<uint64_t>(world + kPools, g.read<uint64_t>(scenery + kPools)); if (!own) g.write<uint64_t>(world + kTunnelOut, g.read<uint64_t>(other + kTunnelOut)); else std::fprintf(stderr, "[events] %s has its own tunnel\n", world_name(g, world).c_str()); g_lent.insert(world); g_lent.insert(scenery); return nullptr;
}

bool choose_side_worlds(Machine& m, uint64_t base) {
    if (g_active.side_worlds->empty()) {   // none at all: SpecialSideWorldLevelBlockGenerator.CanSpawnSpecialWorldEntrance ends in "no"
        const uint64_t at = base + 0x2ca8bf4; if (m.mem().read<uint32_t>(at) != 0x1A9F87E0u) return false; m.mem().write<uint32_t>(at, 0x52800000u); m.invalidate_code(at, 4); g_side_done = true; return true; }
    if (!detour(m, base + 0x2c0defc, {0xD100C3FFu, 0xA90157FEu, 0xA9024FF4u, 0xB0006AF5u}, "gru_keep_world", [](Machine&, const uint64_t* a) -> uint64_t { return g_lent.count(a[1]); })) return false;   // PrefabPoolManager.UnloadWorldPrefabPools
    return detour(m, base + 0x2cab764, {0xD10103FFu, 0xF90013FEu, 0xA9034FF4u, 0xF00065F4u}, "gru_side_world", [](Machine&, const uint64_t*) -> uint64_t {   // SpecialSideWorldSelector.GetNextSpecialWorld
        if (g_summoned_world) return g_summoned_world;
        static std::mt19937 dice{std::random_device{}()}; static size_t last = size_t(-1); const size_t n = g_side_worlds.size(); if (!n) return 0;
        size_t i = dice() % n; if (n > 1 && i == last) i = (i + 1 + dice() % (n - 1)) % n; last = i; return g_side_worlds[i]; });   // never the same one twice in a row, like the game
}
}  // namespace

// The worlds arrive one after another while the game loads, so what is not there yet is looked for again.
void events_between_frames(Machine& m) {
    if (g_active.side_worlds) old_worlds_between_frames(m);
    static int wait = 0, tries = 0; if (g_side_done || !g_active.side_worlds || wait++ % 30) return;
    Il2cppBridge il(m); auto& g = m.mem(); const char* ns = "Outfit7.TalkingTomGoldRun.Runner.Universe";
    const auto universes = loaded(il, g, ns, "UniverseConfig"), worlds = universes.empty() ? universes : loaded(il, g, ns, "WorldConfig"); if (worlds.empty()) return;
    auto find = [&](const std::string& name) -> uint64_t { for (uint64_t w : worlds) if (world_name(g, w) == name) return w; return 0; };
    static std::set<std::string> ready; const uint64_t other = find("ancientworld"); const size_t before = ready.size(); std::string missing; tries++;
    std::vector<SideWorld> all(std::begin(kSideWorlds), std::end(kSideWorlds)); for (auto& id : *g_active.side_worlds) if (std::none_of(all.begin(), all.end(), [&](const SideWorld& s) { return id == s.id; })) all.push_back({id.c_str(), id.c_str(), ""});   // one that the launcher added to the game's data
    for (auto& s : all) if (g_active.side_worlds->count(s.id) && !ready.count(s.id)) {
        const uint64_t older = find(std::string("old") + s.id);              // an older version of it that the launcher added
        const uint64_t w = older ? older : find(s.name), scenery = *s.scenery ? find(s.scenery) : 0;
        const char* gap = !w ? "the world" : older || !*s.scenery ? nullptr : !scenery ? "the world its scenery comes from" : !other ? "the world its tunnel comes from" : lend(m, il, g, w, scenery, other);
        if (gap) { missing += std::string(missing.empty() ? "" : ", ") + s.name + ": " + gap; continue; }
        ready.insert(s.id); g_side_worlds.push_back(w); il.call_raw("il2cpp_gchandle_new", {w, 0}); old_world_ready(m, s.name, w); std::fprintf(stderr, "[events] side-world %s: in the rotation\n", s.name);
    }
    if (ready.size() > before) for (uint64_t u : universes) if (const uint64_t list = g.read<uint64_t>(u + kSpecial); list && g.read<uint64_t>(list + 0x10)) set_items(il, g, list, g_side_worlds);   // the game lets the player out again only of worlds it counts as special
    g_side_done = missing.empty() || tries >= 200;
    if (!missing.empty() && (tries == 1 || g_side_done)) std::fprintf(stderr, "[events] side-worlds %s: %s\n", g_side_done ? "given up on" : "not loaded yet", missing.c_str());
}

void stop_boss_snow(Machine& m) {
    const ElfImage* img = m.image("libil2cpp.so"); if (!img) return; auto& mem = m.mem(); const uint64_t hard = img->base + 0x2c65838, soft = img->base + 0x2c65984;   // BossFightWorldController.OnHardWorldLoad, OnSoftWorldLoad: the calls that start it
    const bool ok = mem.read<uint32_t>(hard) == 0x94000A50u && mem.read<uint32_t>(soft) == 0x94000004u;
    if (ok) for (uint64_t at : {hard, soft}) { mem.write<uint32_t>(at, 0xD503201Fu); m.invalidate_code(at, 4); }
    if (!ok) std::fprintf(stderr, "[events] the boss fight's snow cannot be left out in this game build\n");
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
            // Road to Rewards writes its start down in UTC but counts by the player's clock, so west of Greenwich it would stay away for hours: DateTime.UtcNow -> DateTime.Now, where it is picked and where it starts.
            struct Call { uint64_t at; uint32_t was, now; };
            for (const Call& c : {Call{0x2b2bd18, 0x942383F9u, 0x9423F7ABu}, Call{0x2b2c86c, 0x94238124u, 0x9423F4D6u}}) if (mem.read<uint32_t>(base + c.at) == c.was) { mem.write<uint32_t>(base + c.at, c.now); m.invalidate_code(base + c.at, 4); }
                else std::fprintf(stderr, "[events] road to rewards: its clock is not where it should be in this game build\n");
            std::fprintf(stderr, "[events] on: %s\n", g_active.text.c_str());
        } else { g_active.text.clear(); std::fprintf(stderr, "[events] this game build differs: events stay off\n"); }
    }
    if (g_active.side_worlds && !choose_side_worlds(m, base)) { g_active.side_worlds.reset(); std::fprintf(stderr, "[events] side-worlds: cannot be chosen in this game build\n"); }
    if (g_active.side_worlds) install_old_worlds(m, base, *g_active.side_worlds);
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
    if (!g_active.fireworks_rate.empty()) {
        // SpecialSegmentLevelBlockGenerator.IsFireworkLevelBlockValid: streets with boxes of fireworks to kick, by a chance that is 0 without the server's settings.
        const uint64_t at = base + 0x2caad20; const bool ok = mem.read<uint32_t>(at) == 0xBD401501u && mem.read<uint32_t>(at + 4) == 0x1E212000u;
        if (ok) { mem.write<uint32_t>(at, g_active.fireworks_rate == "often" ? 0x1E2E1001u : g_active.fireworks_rate == "some" ? 0x1E2C1001u : 0x1E281001u); m.invalidate_code(at, 4); }   // fmov s1, 1, 0.5 or 0.125
        std::fprintf(stderr, "[events] firework zones: %s\n", ok ? "on" : "not possible in this game build");
    }
    if (g_active.carnival_props) {
        const uint64_t at = base + 0x2adabd0;   // RunnerReskinManager.get_EnableCarnivalReskins
        const bool ok = mem.read<uint32_t>(at) == 0xA9BF4FFEu && mem.read<uint32_t>(at + 4) == 0xAA0003F3u;
        if (ok) { mem.write<uint32_t>(at, 0x52800020u); mem.write<uint32_t>(at + 4, 0xD65F03C0u); m.invalidate_code(at, 8); }
        std::fprintf(stderr, "[events] carnival props: %s\n", ok ? "on" : "not possible in this game build");
    }
    if (g_active.carnival_props || g_active.carnival_event) {
        // CarnivalConfettiVfxController.InitializeAndStart plays it only with the event, and only in a run that starts in the first world: straight on to Play instead.
        const uint64_t at = base + 0x2c498ec; const bool ok = mem.read<uint32_t>(at) == 0xF81D0FFEu && mem.read<uint32_t>(base + 0x2c49a90) == 0x14000007u;
        if (ok) { mem.write<uint32_t>(at, 0xAA1F03E1u); mem.write<uint32_t>(at + 4, 0x1400006Fu); m.invalidate_code(at, 8); }
        std::fprintf(stderr, "[events] confetti: %s\n", ok ? "on" : "not possible in this game build");
    }
}
}  // namespace gru
