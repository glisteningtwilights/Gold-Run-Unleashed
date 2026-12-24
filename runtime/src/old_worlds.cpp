#include "old_worlds.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include "gru/detour.h"
#include "gru/il2cpp_bridge.h"

namespace gru {
namespace {
// The surfboard uses the skateboard's animations, and the sounds come with those. The game still has two sounds of a board on water, so those are played in their place. Of the ones for
// jumping, landing and ducking only the names are left, even in 6.8.0: if the launcher found the real ones in another version they are played, else the splash of a turn stands in.
struct Swap { const char *skate, *surf, *instead; };
constexpr const char* kLanding = "surf-land.Audio";   // the board plays this by itself when it is there, so that the skateboard's only has to be left out
constexpr Swap kSwaps[] = {{"Skate-BoardingLoop.Audio", "surf-waterLP.Audio", ""}, {"Skate-Turn.Audio", "surf-turn.Audio", ""}, {"Skate-Jump.Audio", "surfboard-jump.Audio", "surf-turn.Audio"}, {"Skate-Land.Audio", kLanding, "surf-turn.Audio"},
    {"surf-jump.Audio", "surfboard-jump.Audio", ""}, {"surf-duck.Audio", "surfboard-duck.Audio", ""}, {"tomT4_tomSkate_Duck.Audio", "surfboard-duck.Audio", ""}, {"SnowBoard-Turn.Audio", kLanding, ""}};
constexpr const char* kBrought[] = {"surfboard-jump.Audio", "surfboard-duck.Audio", kLanding};   // under Audio/Unleashed, where the launcher puts what it brings along
// They are loaded along with these animations' events.
constexpr const char* kEvents[] = {"tomT4_tomSkateBRun", "tomT4_tomSkateSwitchLaneBRun_Left", "tomT4_tomSkateBJump2_Intro", "tomT4_tomSkateBJump2_Outro", "tomT4_tomSnowBRun", "tomT4_tomSnowBRJumpLeft", "tomT4_tomSnowBDuck", "tomT4_tomSnowBJump_Intro", "tomT4_tomSnowBJump_Outro", "tomT4_tomSkate_Duck"};
std::map<uint64_t, uint64_t> g_sounds;   // sound asset -> the one to play instead, 0 for none
bool g_look = false;

std::string text(GuestMemory& g, uint64_t s) {
    std::string t; for (int i = 0, n = s ? std::min(g.read<int32_t>(s + 0x10), 80) : 0; i < n; i++) t += char(g.read<uint16_t>(s + 0x14 + 2 * i)); return t;
}
void find_sounds(Machine& m) {
    Il2cppBridge il(m); auto& g = m.mem(); static const uint64_t room = m.alloc(96); static std::set<uint64_t> held; const uint64_t events = il.klass("Outfit7.Animation", "AnimationClipEvent"), k = il.klass("Outfit7.Audio", "AudioEventData");
    auto load = [&](const std::string& path, uint64_t events) { if (!events) return;
        for (size_t i = 0; i <= path.size(); i++) g.write<uint8_t>(room + i, uint8_t(path.c_str()[i]));
        if (const uint64_t o = il.call_static("UnityEngine", "Resources", "Load", {il.call_raw("il2cpp_string_new", {room}), il.type_object(events)}); o && held.insert(o).second) il.call_raw("il2cpp_gchandle_new", {o, 0});
    };
    for (const char* e : kEvents) load(std::string("Characters/Animations/") + e + ".animevent", events); for (const char* e : kBrought) load(std::string("Audio/Unleashed/") + e, k);
    const uint64_t all = k ? il.call_static("UnityEngine", "Resources", "FindObjectsOfTypeAll", {il.type_object(k)}) : 0;
    std::map<std::string, uint64_t> by_name; for (int i = 0, n = all ? g.read<int32_t>(all + 0x18) : 0; i < n; i++) if (uint64_t o = g.read<uint64_t>(all + 0x20 + 8 * i)) by_name.emplace(text(g, il.call_method(o, "get_name")), o);
    g_sounds.clear(); std::string gone;
    for (auto& s : kSwaps) { const auto from = by_name.find(s.skate), real = by_name.find(s.surf), other = by_name.find(s.instead);
        if (from == by_name.end()) gone += std::string(" ") + s.skate; else if (real != by_name.end()) g_sounds[from->second] = s.surf == std::string(kLanding) ? 0 : real->second; else if (other != by_name.end()) g_sounds[from->second] = other->second; else gone += std::string(" ") + s.surf; }
    std::fprintf(stderr, "[worlds] surfboard: %zu sounds%s%s\n", g_sounds.size(), gone.empty() ? "" : ", not loaded:", gone.c_str());
}
// CharacterAnimationEvents.CharacterPropsController, IsInSurfWorld
bool surfing(Machine& m, uint64_t events) {
    auto& g = m.mem(); if (std::string(m.cstr(g.read<uint64_t>(g.read<uint64_t>(events) + 0x10))) != "CharacterAnimationEvents") return false;
    const uint64_t props = g.read<uint64_t>(events + 0x58); return props && g.read<uint8_t>(props + 0x43);
}
// For a function that plays the sound in argument `at`.
Machine::Shim sound_shim(int at) {
    return [at](Machine& m, const uint64_t* a) -> uint64_t {
        const auto s = g_sounds.find(a[at]); if (s == g_sounds.end() || !surfing(m, a[0])) return 0;
        if (!s->second) return 1; set_argument(m, at, s->second); return 0; };
}

uint64_t g_water = 0, g_set_offset = 0, g_offset = 0;   // the canals' material, Material.set_mainTextureOffset, room for its argument
}  // namespace

void install_old_worlds(Machine& m, uint64_t base, const std::set<std::string>& worlds) {
    if (worlds.count("wildwestworld")) {
        // CharacterPathKinematics.Jump2Lanes: the end of a ramp that throws the runner across. The jump goes on from the height above the last thing stood on instead of from where the runner is,
        // so he often dropped back into the ramp or in front of the rails he should land on. Those are 1.9 high and begin 11 further on, which takes a little more speed upwards when he is slow.
        if (!detour(m, base + 0x2ccfd50, {0xF81D0FFEu, 0xA90157F6u, 0xA9024FF4u, 0x12800028u}, "gru_far_jump", [](Machine& mc, const uint64_t* a) -> uint64_t {
                auto& g = mc.mem(); auto at = [&](uint64_t field) { return g.read<float>(a[0] + field); };
                const float up = std::max(at(0x48) - at(0x94), at(0x170)), fly = 11.5f / std::max(at(0x178), 1.0f), need = (2.3f - up) / fly + std::fabs(at(0x204)) * fly / 2;   // position, ground, JumpPosition; CurrentSpeed; Gravity
                g.write<float>(a[0] + 0x170, up); if (need > at(0x1ac)) g.write<float>(a[0] + 0x1ac, need); return 0; }))   // JumpSpeed
            std::fprintf(stderr, "[worlds] the ramps cannot be corrected in this game build\n");
    }
    if (worlds.count("veniceworld")) {
        const bool ok = detour(m, base + 0x2cbcb34, {0xF81C0FFEu, 0xA9015FF8u, 0xA90257F6u, 0xA9034FF4u}, "gru_loop_sound", sound_shim(2)) &&   // BaseAnimationEvents.PlayLoopAudioEvent(slot, sound)
            detour(m, base + 0x2cbceb0, {0xFC1C0FE8u, 0xF90007FEu, 0xA9015FF8u, 0xA90257F6u}, "gru_one_sound", sound_shim(1)) &&               // PlayOneShotAudioEvent(sound, volume)
            detour(m, base + 0x2cbce2c, {0x6DBC23E9u, 0xF9000BFEu, 0xA90257F6u, 0xA9034FF4u}, "gru_varied_sound", sound_shim(1)) &&            // PlayOneShotAudioEventWithRandomVolume
            detour(m, base + 0x2d2fb74, {0xF81E0FFEu, 0xA9014FF4u, 0xF00061D4u, 0xAA0003F3u}, "gru_board_on", [](Machine& mc, const uint64_t* a) -> uint64_t {   // CharacterPropsController.AttachBoard
                if (mc.mem().read<uint8_t>(a[0] + 0x43)) g_look = true; return 0; });
        if (!ok) std::fprintf(stderr, "[worlds] the surfboard keeps the skateboard's sounds in this game build\n");
    }
}

void old_world_ready(Machine& m, const std::string& name, uint64_t world) {
    if (name != "veniceworld") return;
    Il2cppBridge il(m); g_water = il.field_object(world, "WorldRoadMaterial"); if (!g_water) return;
    il.call_raw("il2cpp_gchandle_new", {g_water, 0}); g_offset = m.alloc(8, 8); g_set_offset = il.method(il.klass("UnityEngine", "Material"), "set_mainTextureOffset", 1);
}

void old_worlds_between_frames(Machine& m) {
    if (g_look) { g_look = false; find_sounds(m); }
    if (g_water && g_set_offset) {   // the canals flow, as their old shader made them
        static const auto start = std::chrono::steady_clock::now(); const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() * 0.91;
        auto& g = m.mem(); g.write<float>(g_offset, 0.38f); g.write<float>(g_offset + 4, float(t - std::floor(t))); Il2cppBridge(m).invoke(g_set_offset, g_water, {g_offset});
    }
}
}  // namespace gru
