// The debug menu's Misc tab, put into effect on the running game.
#include "gru/il2cpp_bridge.h"
#include "gru/misc.h"
#include "gru/session.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace gru {
namespace {
constexpr uint64_t kRunData = 0x50;   // GameController: the run's data, a new one for each run
constexpr uint64_t kRunnerDoing = 0x300;   // in the run's data: 0 while running as usual
// Where things are, looked up again every half second so a new scene is picked up.
struct Runner {
    Machine* of = nullptr; uint64_t game = 0, runner_at = 0, speed_at = 0, god_field = 0, value = 0; int age = 0;
    bool find(Machine& m) {
        if (of == &m && game && --age > 0) return true;
        Il2cppBridge br(m);
        if (of != &m) { of = &m; value = m.alloc(8); runner_at = speed_at = god_field = 0; }
        game = br.call_static("Outfit7.TalkingTomGoldRun.Runner", "GameController", "get_Instance"); age = 30; if (!game) return false;
        const uint64_t runner = br.field_object(game, "CharacterPathKinematics"); if (!runner) return false;
        if (!speed_at) {
            auto field = [&](uint64_t object, const char* name) { return br.call_raw("il2cpp_class_get_field_from_name", {br.call_raw("il2cpp_object_get_class", {object}), m.alloc_cstr(name)}); };
            const uint64_t r = field(game, "CharacterPathKinematics"), s = field(runner, "RunningSpeed"); god_field = field(runner, "GodMode");
            if (!r || !s) return false;
            runner_at = br.call_raw("il2cpp_field_get_offset", {r}); speed_at = br.call_raw("il2cpp_field_get_offset", {s});
        }
        return true;
    }
} g_runner;

// Game speed is Unity's own time scale. Only a run is changed: menus, and a paused run, keep the speed the game gave them.
struct TimeScale {
    Machine* of = nullptr; uint64_t get = 0, set = 0, value = 0; float game = 1, given = 0; bool on = false;
    void apply(Machine& m, float times) {
        if (times == 1.0f && !on) return;   // the game is left alone until the slider has been used
        Il2cppBridge br(m);
        if (of != &m) {
            const uint64_t k = br.klass("UnityEngine", "Time"); if (!k) return;
            get = br.method(k, "get_timeScale", 0); set = br.method(k, "set_timeScale", 1); value = m.alloc(8); of = &m; game = 1; given = 0; on = false;
        }
        if (!get || !set) return;
        const uint64_t boxed = br.invoke(get, 0, {}), at = boxed ? br.unbox(boxed) : 0; if (!at) return;
        uint32_t bits = m.mem().read<uint32_t>(at); float now = 0; std::memcpy(&now, &bits, 4);
        if (!(now > 0)) return;   // the game has stopped time: that stays
        // what was given here can come back from the game (kept over a pause): that is not a speed of its own
        if (!(given > 0 && std::fabs(now - given) < 0.001f)) game = now;
        const float next = game * times;
        if (std::fabs(next - now) >= 0.001f) { std::memcpy(&bits, &next, 4); m.mem().write<uint32_t>(value, bits); br.invoke(set, 0, {value});
            if (std::getenv("GRU_MISC_LOG")) std::fprintf(stderr, "[misc] time scale %.2f (was %.2f, the game's %.2f)\n", next, now, game); }
        on = times != 1.0f; if (on) given = next;
    }
} g_time;

// The Summon tab's boosts, each started through the game's own method for it, which spends no tokens.
struct Boost { const char *name, *start, *active, *left, *total; };   // fields and properties of CharacterBoostController
constexpr Boost kBoosts[] = {
    {"jetpack", "OnJetPackStart", nullptr, "<JetPackCurrentDurationLeft>k__BackingField", "<JetPackTotalDuration>k__BackingField"},
    {"helmet", "OnHelmetStart", "HelmetOn", "<HelmetDurationLeft>k__BackingField", "<HelmetTotalDuration>k__BackingField"},
    {"magnet", "OnMagnetStart", "MagnetInProgress", "<MagnetCurrentDurationLeft>k__BackingField", "<MagnetTotalDuration>k__BackingField"},
    {"score multiplier", "OnMultiplierStart", "MultiplierOn", "<MultiplierCurrentDurationLeft>k__BackingField", "<MultiplierTotalDuration>k__BackingField"},
    {"double bars", "OnDoubleCoinsStart", "DoubleGoldBarsOn", "<DoubleCoinsCurrentDurationLeft>k__BackingField", "<DoubleCoinsTotalDuration>k__BackingField"},
    {"laser gun", "OnLaserGunStart", "LaserGunOn", "LaserGunCurrentDurationLeft", "MaxLaserGunDuration"},
};
constexpr int kBoostCount = int(sizeof kBoosts / sizeof *kBoosts);

struct Boosts {
    unsigned asked = 0, mine = 0;   // a bit each: waiting for the run to resume, and started from the menu and still going
    uint64_t run = 0; int age = 0;
    bool busy() const { return asked || mine; }
    void tick(Machine& m, uint64_t game, bool infinite) {
        const uint64_t data = m.mem().read<uint64_t>(game + kRunData); if (!data) return;
        if (data != run) { if (run) mine = 0; run = data; }
        if (m.mem().read<int32_t>(data + kRunnerDoing) != 0) return;   // not while down, arriving or leaving
        Il2cppBridge br(m);
        const uint64_t boosts = br.field_object(game, "CharacterBoostController"); if (!boosts) return;
        const uint64_t klass = br.call_raw("il2cpp_object_get_class", {boosts});
        auto at = [&](const char* name) -> uint64_t {
            const uint64_t f = br.call_raw("il2cpp_class_get_field_from_name", {klass, m.alloc_cstr(name)});
            return f ? boosts + br.call_raw("il2cpp_field_get_offset", {f}) : 0;
        };
        static Machine* of = nullptr; static uint64_t no = 0; if (of != &m) { of = &m; no = m.alloc(16); m.mem().write<uint64_t>(no, 0); m.mem().write<uint64_t>(no + 8, 0); }
        for (int i = 0; i < kBoostCount; i++) {
            const unsigned bit = 1u << i; if (!((asked | mine) & bit)) continue;
            const Boost& b = kBoosts[i];
            const uint64_t left_at = at(b.left), total_at = at(b.total), active_at = b.active ? at(b.active) : 0; if (!left_at || !total_at) { asked &= ~bit; mine &= ~bit; continue; }
            const float left = read(m, left_at), total = read(m, total_at);
            const bool active = active_at ? m.mem().read<uint8_t>(active_at) != 0 : left > 0;
            if (asked & bit) {
                asked &= ~bit; mine |= bit;
                if (!active) {
                    if (i == kBoostCount - 1) br.call_method(boosts, b.start); else br.call_method(boosts, b.start, {no, no + 8});   // false: its usual duration
                    std::fprintf(stderr, "[misc] boost: %s\n", b.name);
                }
            } else if (!active) { mine &= ~bit; std::fprintf(stderr, "[misc] boost over: %s\n", b.name); }
            else if (infinite && total > 0 && left < total * (i == 0 ? 0.25f : 0.9f)) {
                // the jetpack is only put back to half way, so its take-off is not begun again
                const float next = i == 0 ? total * 0.5f : total; uint32_t bits = 0; std::memcpy(&bits, &next, 4); m.mem().write<uint32_t>(left_at, bits);
            }
        }
    }
    static float read(Machine& m, uint64_t at) { const uint32_t bits = m.mem().read<uint32_t>(at); float v = 0; std::memcpy(&v, &bits, 4); return v; }
} g_boosts;
// The street gets faster and harder in stages; a new run can be moved on through them as soon as it begins, by the game's own method.
void skip_stages(Machine& m, uint64_t game, int stages) {
    Il2cppBridge br(m);
    const uint64_t streets = br.field_object(game, "WorldStreamingController"); if (!streets) return;
    static Machine* of = nullptr; static uint64_t value = 0; if (of != &m) { of = &m; value = m.alloc(8); }
    m.mem().write<uint32_t>(value, uint32_t(stages - 1));   // it moves on one more than it is told
    br.call_method(streets, "GoToNextStage", {value});
    const uint64_t top = br.call_method(streets, "GetMainWorldMaxStageIndex"), at = top ? br.unbox(top) : 0;
    std::fprintf(stderr, "[misc] start further along: %d (the street has %d)\n", stages, at ? m.mem().read<int32_t>(at) : -1);
}
}  // namespace

void ask_boost(int which) { if (which >= 0 && which < kBoostCount) g_boosts.asked |= 1u << which; }

// Called every frame. The game is left alone until a switch has been used.
void Session::apply_misc(const MiscSettings& want) {
    static bool god_given = false;
    static uint64_t run = 0; static float game_speed = 0, held = 0, written = 0;
    g_time.apply(*machine_, (want.game_speed != 1.0f || g_time.on) && in_run() && !run_paused() ? want.game_speed : 1.0f);
    const bool speed_wanted = want.run_speed != 1.0f || want.freeze_speed;
    if (!in_run() || !g_runner.find(*machine_)) return;
    auto& mem = machine_->mem();
    // every run is noticed as it begins, so that a setting changed during one waits for the next
    static uint64_t begun = 0; static bool to_skip = false;
    const uint64_t current = mem.read<uint64_t>(g_runner.game + kRunData);
    if (current && current != begun) { begun = current; to_skip = want.start_stage > 0; }
    if (to_skip && mem.read<int32_t>(current + kRunnerDoing) == 0 && !run_paused()) { to_skip = false; skip_stages(*machine_, g_runner.game, want.start_stage); }
    if (!want.god && !god_given && !speed_wanted && written == 0 && !g_boosts.busy()) return;
    const uint64_t runner = mem.read<uint64_t>(g_runner.game + g_runner.runner_at); if (!runner) return;

    if (g_boosts.busy() && !run_paused() && ++g_boosts.age >= 5) { g_boosts.age = 0; g_boosts.tick(*machine_, g_runner.game, want.infinite_boosts); }

    // the runner's own developer switch: it runs through obstacles instead of crashing into them
    if ((want.god || god_given) && g_runner.god_field) {
        Il2cppBridge br(*machine_);
        mem.write<uint8_t>(g_runner.value, want.god ? 1 : 0); br.call_raw("il2cpp_field_set_value", {runner, g_runner.god_field, g_runner.value});
        if (want.god != god_given) std::fprintf(stderr, "[misc] god mode %s\n", want.god ? "on" : "off");
        god_given = want.god;
    }

    // The running speed: the game sets it from each stretch of street as the run goes on. What it last set is kept, scaled and written back.
    const uint64_t data = mem.read<uint64_t>(g_runner.game + kRunData);
    if (data != run) { run = data; game_speed = held = written = 0; }
    if (!speed_wanted && written == 0) return;
    const uint32_t bits = mem.read<uint32_t>(runner + g_runner.speed_at); float now = 0; std::memcpy(&now, &bits, 4);
    if (!(now > 0)) return;
    if (now != written) game_speed = now;   // the game has set a new one
    if (!want.freeze_speed || held <= 0) held = game_speed;
    const float next = speed_wanted ? held * want.run_speed : game_speed;
    uint32_t out = 0; std::memcpy(&out, &next, 4); mem.write<uint32_t>(runner + g_runner.speed_at, out);
    written = speed_wanted ? next : 0;
    static int said = 0; if (std::getenv("GRU_MISC_LOG") && ++said % 60 == 0) std::fprintf(stderr, "[misc] speed: game %.2f, held %.2f, running %.2f\n", game_speed, held, next);
}
}  // namespace gru
