#include "gru/events.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <sstream>
#include "gru/il2cpp_bridge.h"
#include "gru/machine.h"

namespace gru {
namespace {
std::string g_settings;
constexpr int64_t kDay = 86400000, kWeek = 7 * kDay, kFirstMonday = 4 * kDay;   // Unix time began on a Thursday

// Lava Escape and Relic Rush are two themes of one event. Each step: the tokens it needs, the reward for everyone, and the pass holder's reward.
// The game wants at least three steps, a character on both sides of the last one, and the pass's full shop name (it fails to start without).
struct Theme { const char *name, *key, *pass, *free_character, *pass_character; };
constexpr Theme kThemes[] = {{"lava-escape", "LAVA", "com.outfit7.talkingtomgoldrun.lava_pass", "magma_ben", "streamer_tom"},
                             {"relic-rush", "RELIC", "com.outfit7.talkingtomgoldrun.lava_pass_relic", "relic_becca", "relic_angela"}};
struct Step { int tokens; const char *reward, *pass_reward; };
constexpr Step kSteps[] = {{50, "free-vault", "lucky-cards"}, {150, "lucky-cards", "free-vault"}, {300, "free-vault", "diamond-vault"}, {500, "lucky-cards", "lucky-cards"},
                           {800, "free-vault", "diamond-vault"}, {1200, "lucky-cards", "lucky-cards"}, {1700, "diamond-vault", "diamond-vault"}, {2300, "lucky-cards", "diamond-vault"}};
constexpr int kLastStep = 3000;

std::string floor_is_lava(const Theme& t, int64_t week, int64_t start) {
    std::ostringstream o;
    o << "{\"id\":\"local-" << t.name << "-" << week << "\",\"sT\":" << start << ",\"eT\":" << start + kWeek << ",\"dID\":7,\"iAPID\":\"" << t.pass << "\",\"aFAC\":3,\"fCD\":1.0,\"sSXI\":false,\"rNOR\":0,\"t\":\"" << t.key << "\",\"fLMC\":[";
    for (auto& s : kSteps) o << "{\"tRTU\":" << s.tokens << ",\"fRT\":\"" << s.reward << "\",\"fRA\":\"1\",\"sRT\":\"" << s.pass_reward << "\",\"sRA\":\"1\"},";
    o << "{\"tRTU\":" << kLastStep << ",\"fRT\":\"character\",\"fRA\":\"" << t.free_character << "\",\"sRT\":\"character\",\"sRA\":\"" << t.pass_character << "\"}]}";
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
    return "{\"c7\":{\"loe\":{\"lOFILEs\":[" + floor_is_lava(*themes[size_t(week) % themes.size()], week, start) + "]}}}";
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
