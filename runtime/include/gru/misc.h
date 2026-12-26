// The debug menu's Misc tab: switches that hold for as long as the game is open. None is saved.
#pragma once

namespace gru {
struct MiscSettings {
    bool god = false, freeze_speed = false, infinite_boosts = false;
    float run_speed = 1.0f, game_speed = 1.0f;
    int start_stage = 0;   // each new run begins this many stretches of street further on
};
void ask_boost(int which);   // jetpack, helmet, magnet, score multiplier, double bars, laser gun: starts once the run is going
}  // namespace gru
