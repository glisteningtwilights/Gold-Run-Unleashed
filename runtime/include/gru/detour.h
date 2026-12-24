// Puts our own code in front of one of the game's functions.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include "gru/machine.h"

namespace gru {
// Whenever the function at `at` is called, `shim` runs first with the same integer arguments. If it returns 0 the function carries on as normal, otherwise it is skipped and
// the shim's result is returned in its place. `was` is what the function's first four instructions must be: if they differ, nothing is changed and the result is false.
bool detour(Machine& m, uint64_t at, const std::array<uint32_t, 4>& was, const std::string& name, Machine::Shim shim);
// Inside a shim: gives the function that carries on another integer argument (0-5) than it was called with.
void set_argument(Machine& m, int index, uint64_t value);
}  // namespace gru
