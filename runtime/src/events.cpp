#include "gru/events.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include "gru/il2cpp_bridge.h"
#include "gru/machine.h"

namespace gru {
namespace {
std::string g_settings;
constexpr int64_t kDay = 86400000, kWeek = 7 * kDay, kFirstMonday = 4 * kDay;   // Unix time began on a Thursday

// Lava Escape and Relic Rush are two themes of one event. Each edition offers two characters: the last reward for everyone, and the pass holder's.
// The game wants at least three steps, a character on both sides of the last one, and the pass's full shop name (it fails to start without).
struct Characters { const char *free, *pass; };
struct Theme { const char *name, *key, *pass; std::vector<Characters> editions; };   // the editions follow each other
const Theme kThemes[] = {{"lava-escape", "LAVA", "com.outfit7.talkingtomgoldrun.lava_pass", {{"explorer_hank", "streamer_tom"}, {"skater_becca", "biker_tom"}, {"magma_ben", "aqua_hank"}}},
                         {"relic-rush", "RELIC", "com.outfit7.talkingtomgoldrun.lava_pass_relic", {{"relic_becca", "relic_angela"}}}};
// The original Lava Escape's steps, as players recorded them (talkingtomgoldrun.fandom.com/wiki/Lava_Escape): tokens needed, reward for everyone, pass reward.
// Relic Rush's own are not known, so it uses the same.
constexpr const char *kGold = "bar-gold", *kDiamonds = "diamond", *kDynamite = "dynamite", *kCards = "lucky-cards", *kVault = "free-vault", *kDiamondVault = "diamond-vault";
struct Reward { const char* type; int amount; };
struct Step { int tokens; Reward reward, pass_reward; };
constexpr Step kSteps[] = {
    {50, {kVault, 1}, {kDiamondVault, 1}}, {550, {kGold, 45}, {kDiamonds, 20}}, {1100, {kDiamonds, 1}, {kCards, 1}},
    {1700, {kGold, 60}, {kGold, 830}}, {2300, {kCards, 1}, {kDynamite, 20}}, {2900, {kGold, 155}, {kDiamonds, 30}},
    {3500, {kGold, 80}, {kGold, 900}}, {4200, {kDiamonds, 2}, {kGold, 920}}, {5200, {kGold, 95}, {kDiamonds, 30}},
    {6200, {kCards, 1}, {"magnet", 1}}, {7000, {kGold, 105}, {kGold, 980}}, {7800, {kDiamonds, 3}, {kDiamonds, 30}},
    {9400, {kGold, 120}, {kCards, 1}}, {10700, {kDiamonds, 3}, {kGold, 1000}}, {11700, {"helmet", 1}, {kDynamite, 30}},
    {12700, {kGold, 140}, {kCards, 1}}, {13700, {kGold, 150}, {kGold, 1100}}, {14800, {kDiamonds, 4}, {kDiamonds, 30}},
    {16300, {kGold, 165}, {kGold, 1100}}, {17200, {kCards, 1}, {"plane", 1}}, {18200, {kGold, 175}, {kCards, 1}},
    {19200, {kDiamonds, 5}, {kDynamite, 20}}, {20300, {kGold, 190}, {kGold, 1100}}, {21900, {kGold, 200}, {kDiamonds, 40}},
    {23000, {"doubler", 1}, {kDiamondVault, 1}}, {24100, {kGold, 210}, {kDynamite, 30}}, {25700, {kGold, 220}, {kCards, 1}},
    {26800, {kDiamonds, 5}, {kDiamonds, 40}}, {28000, {kGold, 235}, {kGold, 1400}}, {29500, {kDynamite, 15}, {kDynamite, 50}},
    {31200, {kGold, 245}, {kGold, 1400}}, {32200, {kDiamonds, 5}, {kDiamonds, 40}}, {33200, {kGold, 260}, {kDynamite, 30}},
    {35000, {kGold, 270}, {kCards, 1}},
};
constexpr int kLastStep = 37200;

std::string floor_is_lava(const Theme& t, int64_t week, int64_t edition, int64_t start) {
    if (const char* e = std::getenv("GRU_EVENT_EDITION")) edition = std::atoi(e);   // development aid
    const Characters& c = t.editions[size_t(edition) % t.editions.size()];
    std::ostringstream o;
    o << "{\"id\":\"local-" << t.name << "-" << week << "\",\"sT\":" << start << ",\"eT\":" << start + kWeek << ",\"dID\":7,\"iAPID\":\"" << t.pass << "\",\"aFAC\":2,\"fCD\":2.0,\"sSXI\":false,\"rNOR\":0,\"t\":\"" << t.key << "\",\"fLMC\":[";
    int reached = 0;   // the game counts each step from the one before
    for (auto& s : kSteps) { o << "{\"tRTU\":" << s.tokens - reached << ",\"fRT\":\"" << s.reward.type << "\",\"fRA\":\"" << s.reward.amount << "\",\"sRT\":\"" << s.pass_reward.type << "\",\"sRA\":\"" << s.pass_reward.amount << "\"},"; reached = s.tokens; }
    o << "{\"tRTU\":" << kLastStep - reached << ",\"fRT\":\"character\",\"fRA\":\"" << c.free << "\",\"sRT\":\"character\",\"sRA\":\"" << c.pass << "\"}]}";
    return o.str();
}
}  // namespace

std::vector<std::string> split_event_list(const std::string& s) {
    std::vector<std::string> out; std::stringstream in(s); std::string e; while (std::getline(in, e, ',')) if (!e.empty()) out.push_back(e); return out;
}

std::string event_settings(const std::vector<std::string>& events, int64_t now_ms) {
    const int64_t week = (now_ms - kFirstMonday) / kWeek, start = kFirstMonday + week * kWeek;
    std::vector<const Theme*> themes;
    for (auto& t : kThemes) if (std::find(events.begin(), events.end(), t.name) != events.end()) themes.push_back(&t);
    if (themes.empty()) return {};
    return "{\"c7\":{\"loe\":{\"lOFILEs\":[" + floor_is_lava(*themes[size_t(week) % themes.size()], week, week / int64_t(themes.size()), start) + "]}}}";
}

const std::string& active_event_settings() { return g_settings; }

bool install_events(Machine& m, const std::vector<std::string>& events) {
    using namespace std::chrono;
    const std::string text = event_settings(events, duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
    if (text.empty()) return false;
    const ElfImage* img = m.image("libil2cpp.so"); if (!img) return false;
    auto& mem = m.mem(); const uint64_t base = img->base, code = base + 0x1938db0, ready = base + 0x29c5064;   // BackendConfigurationManager.RegisterAndTriggerConfigurationChanged, get_Ready
    const uint32_t was[4] = {0xD101C3FFu, 0xF90023FEu, 0xA90557F6u, 0xA9064FF4u}, ready_was[2] = {0xF9401808u, 0xF100011Fu};
    for (int i = 0; i < 4; i++) if (mem.read<uint32_t>(code + i * 4) != was[i]) { std::fprintf(stderr, "[events] this game build differs: events stay off\n"); return false; }
    for (int i = 0; i < 2; i++) if (mem.read<uint32_t>(ready + i * 4) != ready_was[i]) { std::fprintf(stderr, "[events] this game build differs: events stay off\n"); return false; }
    // Every manager signs up for the settings through that one function. (listener delegate) -> may it?
    m.add_shim("gru_event_gate", [](Machine& mc, const uint64_t* a) -> uint64_t {
        auto& g = mc.mem(); const uint64_t target = a[0] ? g.read<uint64_t>(a[0] + 0x20) : 0, klass = target ? g.read<uint64_t>(target) : 0;   // Delegate.m_target, its class, the class's name
        const std::string name = klass ? mc.cstr(g.read<uint64_t>(klass + 0x10)) : "";
        return name == "FloorIsLavaManager" ? 1 : 0; });
    // keep the arguments, ask, and either return "nothing new" or do what the four replaced instructions did and carry on
    const uint32_t body[18] = {0xA9BE07E0u, 0xA9017BE2u, 0xAA0103E0u, 0x580001F0u, 0xD63F0200u, 0x34000120u, 0xA9417BE2u, 0xA8C207E0u, was[0], was[1], was[2], was[3], 0x58000110u, 0xD61F0200u,
                               0xA9417BE2u, 0x910083FFu, 0xD65F03C0u, 0xD503201Fu};
    const uint64_t at = m.alloc(96, 16);
    for (int i = 0; i < 18; i++) mem.write<uint32_t>(at + i * 4, body[i]);
    mem.write<uint64_t>(at + 72, m.stub_for("gru_event_gate")); mem.write<uint64_t>(at + 80, code + 16); m.invalidate_code(at, 96);
    mem.write<uint32_t>(code, 0x58000050u); mem.write<uint32_t>(code + 4, 0xD61F0200u); mem.write<uint64_t>(code + 8, at); m.invalidate_code(code, 16);   // ldr x16, #8; br x16
    mem.write<uint32_t>(ready, 0x52800000u); mem.write<uint32_t>(ready + 4, 0xD65F03C0u); m.invalidate_code(ready, 8);   // "are there settings from the server?": no, as without events
    g_settings = text; std::fprintf(stderr, "[events] on: %s\n", text.c_str()); return true;
}
}  // namespace gru
