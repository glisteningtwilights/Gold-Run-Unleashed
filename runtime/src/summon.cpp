// The debug menu's Summon tab, built on the developers' own switches that are still in the released game: a forced world change for the side worlds,
// and the two flags that make the next change a raccoon chase or a boss fight. Each is put back once the runner is there.
#include "gru/il2cpp_bridge.h"
#include "gru/misc.h"
#include "gru/session.h"
#include "gru/timers.h"
#include <cctype>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace gru {
uint64_t g_summoned_world = 0;
namespace {
std::string text(Machine& m, uint64_t s) {   // a managed string: length at 16, UTF-16 from 20 (world names are plain ASCII)
    std::string out; if (!s) return out;
    const int n = m.mem().read<int32_t>(s + 16); for (int i = 0; i < n && i < 100; i++) out += char(m.mem().read<uint16_t>(s + 20 + 2 * i));
    return out;
}
std::vector<uint64_t> items(Machine& m, uint64_t list) {   // a C# List: its array at 16, its count at 24
    std::vector<uint64_t> out; const uint64_t a = list ? m.mem().read<uint64_t>(list + 0x10) : 0;
    for (int i = 0, n = a ? m.mem().read<int32_t>(list + 0x18) : 0; i < n && i < 64; i++) out.push_back(m.mem().read<uint64_t>(a + 0x20 + 8 * i));
    return out;
}
// The game's own names are like "santaworld" and "angela1world".
std::string label(const std::string& name) {
    static const std::pair<const char*, const char*> known[] = {{"ancientworld", "Ancient"}, {"candyworld", "Candy"}, {"futuristicworld", "Cyber City"}, {"flyingworld", "Flying World"}, {"extractionmedievalworld", "Medieval"}, {"medievalworld", "Medieval"},
        {"olympicworld", "Olympic"}, {"spaceworld", "Outer Space"}, {"santaworld", "Santa's Village"}, {"skateworld", "Skate World"}, {"underwaterworld", "Underwater"}, {"veniceworld", "Venice Canals"}, {"extractionwackyplanet", "Wacky Planet"},
        {"wackyplanet", "Wacky Planet"}, {"waterparkworld", "Water Park"}, {"wildwestworld", "Wild West"}};
    for (const auto& k : known) if (name == k.first) return k.second;
    std::string out = name.size() > 5 && name.compare(name.size() - 5, 5, "world") == 0 ? name.substr(0, name.size() - 5) : name;
    if (!out.empty()) out[0] = char(std::toupper(static_cast<unsigned char>(out[0])));
    if (out.size() > 1 && std::isdigit(static_cast<unsigned char>(out.back()))) out.insert(out.size() - 1, " ");   // "Angela 1"
    return out;
}
// What was asked for and is still to happen. `list` holds only the chosen world while the game picks one.
struct Pending { bool on = false; Summon what{}; uint64_t world = 0, list = 0, first = 0, preferred = 0; int count = 0;
    uint64_t selector = 0, chances = 0; std::vector<uint64_t> offered; int32_t mode = 0; uint32_t chance = 0; bool rare = false;   // for a special world
} g_pending;

constexpr uint64_t kTransitionNext = 0x21;   // GameController: the next street piece is a way out of the street. ForceSwitchWorldDebug() only sets this outside the main world.
constexpr uint64_t kRunState = 0x50, kRunWorlds = 0x60;   // GameController: the run's data, and in it the side worlds open to this run
constexpr uint64_t kRunnerDoing = 0x300;   // in the run's data: 0 while running as usual
constexpr uint64_t kWorldNow = 0x2b8;   // in the run's data: the world the player is in
constexpr uint64_t kPreferredWorld = 0x1c0, kLastWorld = 0x1c8;   // GameController
// The special worlds (Santa's Village and the like) have entrances of their own, which the game lays now and then:
constexpr uint64_t kPieces = 0x370;   // GameController: what lays the street, and in it
constexpr uint64_t kSpecialChoice = 0x40, kSpecialPiece = 0x60;   // who picks the special world, and who decides that its entrance is due
constexpr uint64_t kOffered = 0x20, kChoiceMode = 0x28;   // the picker: its worlds, and how it picks (0: in turn)
constexpr uint64_t kPieceSettings = 0x20, kSpecialChance = 0x48;   // how often the entrance is due, 0 to 1
struct Run {
    Il2cppBridge br; Machine& m; uint64_t game = 0, universe = 0;
    uint64_t field(const char* name) {   // a field of GameController
        const uint64_t k = br.klass("Outfit7.TalkingTomGoldRun.Runner", "GameController"); if (!k) return 0;
        const uint64_t text = m.heap().alloc(64); if (!text) return 0; for (size_t i = 0;; i++) { m.mem().write<uint8_t>(text + i, uint8_t(name[i])); if (!name[i]) break; }
        const uint64_t f = br.call_raw("il2cpp_class_get_field_from_name", {k, text}); m.heap().free(text); return f;
    }
    explicit Run(Machine& machine) : br(machine), m(machine) {
        game = br.call_static("Outfit7.TalkingTomGoldRun.Runner", "GameController", "get_Instance");
        universe = game ? br.field_object(game, "UniverseConfig") : 0;
    }
    bool flag(const char* getter) { const uint64_t boxed = game ? br.call_method(game, getter) : 0, p = boxed ? br.unbox(boxed) : 0; return p && m.mem().read<uint8_t>(p) != 0; }
    void developer_switch(const char* name, bool on) {   // a static bool of GameController
        const uint64_t f = field(name); if (!f) return;
        static uint64_t value = 0; static Machine* of = nullptr; if (of != &m) { of = &m; value = m.alloc(8); }
        m.mem().write<uint8_t>(value, on ? 1 : 0); br.call_raw("il2cpp_field_static_set_value", {f, value});
    }
    bool running() {   // on the main road and on their feet: not down and waiting on Save Me, not arriving or leaving
        const uint64_t state = game ? m.mem().read<uint64_t>(game + kRunState) : 0;
        return state && m.mem().read<int32_t>(state + kRunnerDoing) == 0 && flag("get_IsInMainWorld");
    }
    uint64_t truck() {   // the boss controller, while the fight is still in its truck stage
        const uint64_t boss = game && flag("get_IsInBossFight") ? br.field_object(game, "BossFightController") : 0, data = boss ? br.call_method(boss, "get_BossFightData") : 0;
        const uint64_t stage = data ? br.call_method(data, "get_CurrentStage") : 0, p = stage ? br.unbox(stage) : 0;
        return p && m.mem().read<int32_t>(p) == 0 ? boss : 0;
    }
    std::vector<uint64_t> worlds() {   // every side world, the special ones after the ordinary ones
        std::vector<uint64_t> out; if (!universe) return out;
        for (const char* name : {"SideWorlds", "SpecialWorlds"}) for (uint64_t w : items(m, br.field_object(universe, name))) if (w) out.push_back(w);
        return out;
    }
    std::string name(uint64_t world) { return text(m, br.field_object(world, "WorldName")); }
    uint64_t run_worlds() {   // the list the run picks side worlds from (a NonReallocatingList keeps a List inside)
        const uint64_t state = game ? m.mem().read<uint64_t>(game + kRunState) : 0, outer = state ? m.mem().read<uint64_t>(state + kRunWorlds) : 0;
        return outer ? m.mem().read<uint64_t>(outer + 0x10) : 0;
    }
    uint64_t pieces() { return game ? m.mem().read<uint64_t>(game + kPieces) : 0; }
    void stop_rare() {   // the next transition may be any kind again
        if (!g_pending.rare) return;
        g_pending.rare = false; m.mem().write<uint32_t>(g_pending.chances + kSpecialChance, g_pending.chance);
    }
    // For one tunnel the game's picker offers only the world asked for, and its special entrance is certain to be due.
    bool special_entrance(uint64_t world, Pending& p) {
        const uint64_t f = pieces(), selector = f ? m.mem().read<uint64_t>(f + kSpecialChoice) : 0, piece = f ? m.mem().read<uint64_t>(f + kSpecialPiece) : 0;
        const uint64_t list = selector ? m.mem().read<uint64_t>(selector + kOffered) : 0, chances = piece ? m.mem().read<uint64_t>(piece + kPieceSettings) : 0;
        p.offered = items(m, list); if (p.offered.empty() || !chances) return false;
        const uint64_t array = m.mem().read<uint64_t>(list + 0x10);
        for (size_t i = 0; i < p.offered.size(); i++) m.mem().write<uint64_t>(array + 0x20 + 8 * i, world);
        p.selector = selector; p.mode = m.mem().read<int32_t>(selector + kChoiceMode); m.mem().write<int32_t>(selector + kChoiceMode, 0);
        g_summoned_world = world; p.chances = chances; p.chance = m.mem().read<uint32_t>(chances + kSpecialChance); m.mem().write<uint32_t>(chances + kSpecialChance, 0x40000000u /* 2.0f */); p.rare = true;
        return true;
    }
    void put_back() {
    if (!g_pending.on) return;
        if (g_pending.what == Summon::RaccoonChase) developer_switch("CoonChaseDebug", false);
        if (g_pending.what == Summon::BossFight) developer_switch("BossFightDebug", false);
        if (g_pending.what == Summon::SideWorld) developer_switch("NormalSideWorldDebug", false);
        stop_rare(); g_summoned_world = 0;
        const uint64_t f = g_pending.selector ? pieces() : 0;
        if (f && m.mem().read<uint64_t>(f + kSpecialChoice) == g_pending.selector) {   // not if the picker is gone with its run
            const uint64_t list = m.mem().read<uint64_t>(g_pending.selector + kOffered), array = list ? m.mem().read<uint64_t>(list + 0x10) : 0;
            if (array) for (size_t i = 0; i < g_pending.offered.size(); i++) m.mem().write<uint64_t>(array + 0x20 + 8 * i, g_pending.offered[i]);
            m.mem().write<int32_t>(g_pending.selector + kChoiceMode, g_pending.mode);
        }
        if (g_pending.list && g_pending.list == run_worlds()) {   // not if the list is gone with its run
            const uint64_t a = m.mem().read<uint64_t>(g_pending.list + 0x10); if (a) m.mem().write<uint64_t>(a + 0x20, g_pending.first); m.mem().write<int32_t>(g_pending.list + 0x18, g_pending.count);
        }
        if (g_pending.preferred && game) m.mem().write<uint64_t>(game + kPreferredWorld, g_pending.preferred);
        g_pending = {};
    }
};
}  // namespace

SummonState Session::summon_state() {
    SummonState out; out.in_run = in_run(); if (!out.in_run) return out;
    Run r(*machine_); if (!r.game) return out;
    out.main_road = r.running(); out.boss = r.truck() != 0;
    for (uint64_t w : r.worlds()) out.worlds.push_back(label(r.name(w)));
    // the game's "SideWorlds" are the characters' own; the ones it calls special (Santa's Village and the like) follow them
    if (r.universe) for (uint64_t w : items(*machine_, r.br.field_object(r.universe, "SideWorlds"))) if (w) out.homes++;
    return out;
}

bool Session::summon(Summon what, int world) {
    if (what == Summon::SkipTimer) return skip_timer(*machine_, Timer(world));   // works from the menus too
    Run r(*machine_); if (!r.game || !r.universe || !in_run()) return false;
    if (what == Summon::Boost) { ask_boost(world); return true; }   // misc.cpp starts and keeps it
    if (what == Summon::Plane) {   // the truck turns into the plane, as it does when it has taken enough bombs
        const uint64_t boss = r.truck(); if (!boss) return false;
        r.br.call_method(boss, "StartPlaneSequence"); std::fprintf(stderr, "[summon] the plane\n"); return true;
    }
    if (!r.running()) { const uint64_t state = r.m.mem().read<uint64_t>(r.game + kRunState); std::fprintf(stderr, "[summon] not now (runner %d)\n", state ? r.m.mem().read<int32_t>(state + kRunnerDoing) : -1); return false; }
    r.put_back();
    Pending p; p.on = true; p.what = what;
    if (what == Summon::SideWorld) {
        const auto all = r.worlds(); if (world < 0 || world >= int(all.size())) return false;
        p.world = all[size_t(world)];
        const bool special = world >= int(items(r.m, r.br.field_object(r.universe, "SideWorlds")).size()) && r.special_entrance(p.world, p);
        // the game picks from the run's own list of the worlds this save has opened: for this one tunnel it holds only the world asked for
        p.list = r.run_worlds();
        const uint64_t array = p.list ? r.m.mem().read<uint64_t>(p.list + 0x10) : 0; if (!array || r.m.mem().read<int32_t>(array + 0x18) < 1) return false;
        p.first = r.m.mem().read<uint64_t>(array + 0x20); p.count = r.m.mem().read<int32_t>(p.list + 0x18);
        r.m.mem().write<uint64_t>(array + 0x20, p.world); r.m.mem().write<int32_t>(p.list + 0x18, 1);
        // and it leaves out the world visited last, and may go to one of its own choosing instead: neither, for this tunnel.
        // The second must not be empty (the game throws), so it names the street itself, which is never gone to through a tunnel.
        p.preferred = r.m.mem().read<uint64_t>(r.game + kPreferredWorld);
        const uint64_t street = r.m.mem().read<uint64_t>(r.m.mem().read<uint64_t>(r.game + kRunState) + kWorldNow);
        r.m.mem().write<uint64_t>(r.game + kLastWorld, 0); if (p.preferred) r.m.mem().write<uint64_t>(r.game + kPreferredWorld, street);
        if (!special) r.developer_switch("NormalSideWorldDebug", true);   // or the next one may be a raccoon chase or a special world
        r.m.mem().write<uint8_t>(r.game + kTransitionNext, 1);
        std::fprintf(stderr, "[summon] side world %s\n", r.name(p.world).c_str());
    } else {
        p.world = r.br.field_object(r.universe, what == Summon::RaccoonChase ? "RacoonChaseWorld" : "BossFightWorld");
        r.developer_switch(what == Summon::RaccoonChase ? "CoonChaseDebug" : "BossFightDebug", true);
        std::fprintf(stderr, "[summon] %s\n", what == Summon::RaccoonChase ? "raccoon chase" : "boss fight");
    }
    g_pending = p; return true;
}

void Session::summon_tick() {   // puts things back once what was asked for has arrived, or the run is over
    if (!g_pending.on) return;
    Run r(*machine_);
    bool done = !in_run() || !r.game;
    if (!done && g_pending.what == Summon::BossFight) done = r.flag("get_IsInBossFight");
    else if (!done) done = !r.flag("get_IsInMainWorld");
    if (done) { std::fprintf(stderr, "[summon] done\n"); r.put_back(); }
    // the tunnel's piece has been laid: raccoons and bosses may come again, even if the player runs past it
    else if (g_pending.what == Summon::SideWorld && !r.m.mem().read<uint8_t>(r.game + kTransitionNext)) { r.developer_switch("NormalSideWorldDebug", false); r.stop_rare(); }
}
}  // namespace gru
