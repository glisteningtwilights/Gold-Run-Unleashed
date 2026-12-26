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

// Auto collect is the game's own magnet, started without using one up and never allowed to run out.
void magnet(Machine& m, uint64_t game, bool wanted) {
    static bool ours = false;
    if (!wanted && !ours) return;
    Il2cppBridge br(m);
    const uint64_t data = m.mem().read<uint64_t>(game + kRunData); if (!data || m.mem().read<int32_t>(data + kRunnerDoing) != 0) return;   // not while down, arriving or leaving
    const uint64_t boosts = br.field_object(game, "CharacterBoostController"); if (!boosts) return;
    static Machine* of = nullptr; static uint64_t values = 0; if (of != &m) { of = &m; values = m.alloc(16); }
    auto boxed = [&](const char* getter) { const uint64_t b = br.call_method(boosts, getter), at = b ? br.unbox(b) : 0; return at; };
    const uint64_t at = boxed("get_MagnetCurrentDurationLeft"); if (!at) return;
    uint32_t bits = m.mem().read<uint32_t>(at); float left = 0; std::memcpy(&left, &bits, 4);
    constexpr float kLasts = 10.0f, kEnding = 0.05f;
    auto give = [&](float seconds) { std::memcpy(&bits, &seconds, 4); m.mem().write<uint32_t>(values + 8, bits); };
    if (wanted && left <= 0) {
        m.mem().write<uint8_t>(values, 1); give(kLasts);
        br.call_method(boosts, "OnMagnetStart", {values, values + 8}); ours = true;
        std::fprintf(stderr, "[misc] auto collect: magnet started\n");
    } else if (wanted && left < kLasts / 2) { give(kLasts); br.call_method(boosts, "set_MagnetCurrentDurationLeft", {values + 8}); ours = true; }
    else if (!wanted) { if (left > kEnding) { give(kEnding); br.call_method(boosts, "set_MagnetCurrentDurationLeft", {values + 8}); } ours = false; }   // it ends the game's own way
}
}  // namespace

// Called every frame. The game is left alone until a switch has been used.
void Session::apply_misc(const MiscSettings& want) {
    static bool god_given = false;
    static uint64_t run = 0; static float game_speed = 0, held = 0, written = 0;
    g_time.apply(*machine_, (want.game_speed != 1.0f || g_time.on) && in_run() && !run_paused() ? want.game_speed : 1.0f);
    const bool speed_wanted = want.run_speed != 1.0f || want.freeze_speed;
    static bool collecting = false; static int age = 0;
    if ((!want.god && !god_given && !speed_wanted && written == 0 && !want.auto_collect && !collecting) || !in_run() || !g_runner.find(*machine_)) return;
    auto& mem = machine_->mem();
    const uint64_t runner = mem.read<uint64_t>(g_runner.game + g_runner.runner_at); if (!runner) return;

    if ((want.auto_collect || collecting) && ++age >= 10 && !run_paused()) { age = 0; magnet(*machine_, g_runner.game, want.auto_collect); collecting = want.auto_collect; }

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
