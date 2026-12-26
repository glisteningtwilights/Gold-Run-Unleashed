// The debug menu's Summon tab: what it can ask for and what it is told.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gru {
enum class Summon { SideWorld, RaccoonChase, BossFight, Plane, Boost, SkipTimer };
struct SummonState {
    bool in_run = false, main_road = false, boss = false;
    std::vector<std::string> worlds;   // the side worlds this run knows, by the game's own names
    int homes = 0;                     // how many of them, from the start of the list, are the characters' home worlds
};
extern uint64_t g_summoned_world;   // the special world asked for: the events tab's own random pick gives way to it
}  // namespace gru
