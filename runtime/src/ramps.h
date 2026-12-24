// The ramps of the worlds with a board (snow, skate, surf) and the slingshots of the Ancient world.
#pragma once
#include <cstdint>
#include "gru/machine.h"

namespace gru {
void install_ramps(Machine& m);
void ramps_between_frames(Machine& m);
}  // namespace gru
