#pragma once
#include <functional>
#include <string>

namespace gru {
class Machine;
extern std::function<void(const std::string& url)> g_open_link;   // asks the player and opens it; set before the session starts
void install_links(Machine& m);   // once the game's code is running
}  // namespace gru
