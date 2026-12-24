#include "ramps.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "gru/detour.h"

// A ramp throws the runner up with a fixed speed, so how far he flies depends on how fast he runs. The side-worlds are laid out for 16 and 24, and in older versions one always ran that fast there.
// Later the game kept the city's speed in them (WorldStreamingController.GetStageAtMainWorldSpeed), which begins at 12: he then came down in front of the rail or the bus he should land on.
// So the flight is slowed down or sped up until it reaches as far as it was made for: rising by the same factor as the running speed, falling by its square.
// The throw also counted from the road, so that he dropped by half his height at the top of the ramp. The gold bars behind the ramps show the way that was meant, the same in all layouts:
// from the top 1.1 upwards, and back at that height after 0.75 seconds.
namespace gru {
namespace {
constexpr uint64_t kInJump = 0x34, kJumpHeight = 0x170, kSpeed = 0x178, kJumpSpeed = 0x1ac, kGravity = 0x204, kBlock = 0x348;   // CharacterPathKinematics: in a jump, JumpPosition, CurrentSpeed, JumpSpeed, Gravity, LevelBlockBehaviour
constexpr uint64_t kHeight = 0x48, kOnRamp = 0x15f;             // where he really is, WorldSpacePosition.y; IsOnJumpRamp
constexpr float kThrow = 10, kTopRise = 5.87f, kTopFall = -15.64f;   // JumpRamp.JumpVelocity; what the way of the gold bars takes, from the top of a ramp
bool g_ramp = false; uint64_t g_new = 0;                        // a ramp was just touched; whom it throws
struct { uint64_t who = 0; float was = 0, now = 0, by = 1; bool climbs = false; float left = 0; } g_flight;   // who flies, with which gravity otherwise and until he lands, how much faster than planned he runs, whether he may still be on the ramp, JumpSpeed as it was left

// The speed the piece he is on was laid out for: that of the stage in the world's own settings with the same pieces.
float made_for(GuestMemory& g, uint64_t who) {
    const uint64_t block = g.read<uint64_t>(who + kBlock), stage = block ? g.read<uint64_t>(block + 0x90) : 0, world = block ? g.read<uint64_t>(block + 0x98) : 0, pieces = stage ? g.read<uint64_t>(stage + 0x18) : 0;
    const uint64_t stages = world ? g.read<uint64_t>(world + 0x38) : 0, items = stages ? g.read<uint64_t>(stages + 0x10) : 0; if (!pieces || !items) return 0;
    for (int i = 0, n = std::min(g.read<int32_t>(stages + 0x18), 50); i < n; i++) if (const uint64_t s = g.read<uint64_t>(items + 0x20 + 8 * uint64_t(i)); s && g.read<uint64_t>(s + 0x18) == pieces) return g.read<float>(s + 0x10);
    return 0;
}
void landed(GuestMemory& g) { if (g_flight.who && g.read<float>(g_flight.who + kGravity) == g_flight.now) g.write<float>(g_flight.who + kGravity, g_flight.was); g_flight = {}; }
}  // namespace

void install_ramps(Machine& m) {
    const ElfImage* img = m.image("libil2cpp.so"); if (!img) return; const uint64_t base = img->base;
    const bool ok = detour(m, base + 0x2c91c20, {0xF81D0FFEu, 0xA90157F6u, 0xA9024FF4u, 0xB00066D6u}, "gru_ramp", [](Machine&, const uint64_t*) -> uint64_t { g_ramp = true; return 0; }) &&   // JumpRamp.OnCustomTriggerEnter
        detour(m, base + 0x2cbb488, {0xD10183FFu, 0x6D012BEBu, 0x6D0223E9u, 0xA9035FFEu}, "gru_ramp_jump", [](Machine& mc, const uint64_t* a) -> uint64_t {                                    // AbstractCharacterPathKinematics.Jump
            if (g_flight.who == a[0]) landed(mc.mem()); if (g_ramp) { g_ramp = false; g_new = a[0]; } else if (g_new == a[0]) g_new = 0; return 0; });
    if (!ok) std::fprintf(stderr, "[ramps] left as they are in this game build\n");
}

void ramps_between_frames(Machine& m) {
    g_ramp = false; auto& g = m.mem(); if (g_flight.who && !g.read<uint8_t>(g_flight.who + kInJump)) landed(g);
    if (g_flight.who && g_flight.climbs && g.read<float>(g_flight.who + kJumpSpeed) != g_flight.left) {   // unless he has not moved since, as in a pause
        const float at = g.read<float>(g_flight.who + kHeight), flight = g.read<float>(g_flight.who + kJumpHeight);
        if (at > flight + 0.02f) { g_flight.now = kTopFall * g_flight.by * g_flight.by; g.write<float>(g_flight.who + kGravity, g_flight.now); g.write<float>(g_flight.who + kJumpHeight, at); g.write<float>(g_flight.who + kJumpSpeed, g_flight.left = kTopRise * g_flight.by); }   // the ramp still carries him: the flight begins here
        else if (!g.read<uint8_t>(g_flight.who + kOnRamp)) g_flight.climbs = false; }
    const uint64_t who = g_new; if (!who) return; g_new = 0; if (!g.read<uint8_t>(who + kInJump)) return;
    const float speed = g.read<float>(who + kSpeed), made = made_for(g, who), gravity = g.read<float>(who + kGravity); if (made < 5 || speed < 5 || gravity > -1) return;
    const float by = std::clamp(speed / made, 0.4f, 2.0f), time = std::max(0.0f, (kThrow - g.read<float>(who + kJumpSpeed)) / -gravity); if (time > 0.3f) return;   // time: since the ramp threw him
    g_flight = {who, gravity, gravity * by * by, by, true}; g.write<float>(who + kGravity, g_flight.now); g.write<float>(who + kJumpSpeed, kThrow * by + g_flight.now * time); g.write<float>(who + kJumpHeight, kThrow * by * time + g_flight.now * time * time / 2);
}
}  // namespace gru
