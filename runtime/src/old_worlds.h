// What the side-worlds brought back from an older APK need from the player: things the game no longer does by itself.
#pragma once
#include <cstdint>
#include <set>
#include <string>
#include "gru/machine.h"

namespace gru {
void install_old_worlds(Machine& m, uint64_t base, const std::set<std::string>& worlds);   // the launcher's ids of the ones that are on
void old_world_ready(Machine& m, const std::string& name, uint64_t world);                 // its WorldConfig is loaded
void old_worlds_between_frames(Machine& m);
}  // namespace gru
