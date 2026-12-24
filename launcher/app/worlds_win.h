// The window that picks which side worlds take turns. Worlds whose art is not in the supported game are listed too, but cannot be ticked.
#pragma once
#include "rewards_win.h"
#include <functional>
#include <set>
#include <string>

// `there`: whether a world can be ticked. Waits until the window is closed. True if the player pressed Save; the choice is then in `picked`. The tick boxes get the ids from `first_box` on, which is how the launcher's drawing knows them.
bool pick_side_worlds(const WindowLook& look, int first_box, std::set<std::string>& picked, const std::function<bool(const std::string&)>& there);
