// The debug menu's Misc tab: switches that hold for as long as the game is open. None is saved.
#pragma once

namespace gru {
struct MiscSettings { bool god = false, freeze_speed = false, auto_collect = false; float run_speed = 1.0f, game_speed = 1.0f; };
}  // namespace gru
