// Objects of the Unity version the game used in 2023, as the engine and the scripts of the current game have them: the same settings, with the few that were added since.
#pragma once
#include "unity_data.h"

namespace gru_launcher {

struct Renewed { Bytes data; std::vector<std::pair<uint32_t, uint32_t>> links; size_t colours = 0; explicit operator bool() const { return !data.empty(); } };   // links: where in it something is referred to, and where that was in the old object; colours: where the first colours over time are

enum : int { kTrail = 96, kMotion = 111, kSkinned = 137, kSparks = 198, kSparksDrawn = 199 };   // Unity's numbers for: a trail, what plays animations, a model that bends, particles, and how those are drawn
Renewed renew(int type, const uint8_t* object, size_t size, int engine = 2020);             // one of those, all behind the thing it is on; empty if it does not fit
Renewed renew_script(const std::string& kind, const uint8_t* object, size_t size, std::string& kind_now);   // what moves the things the runner rides on, all from its name on

}  // namespace gru_launcher
