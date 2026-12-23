#pragma once
#include <string>

namespace gru {
class Machine;
std::string system_country();                    // the computer's own region, two letters; what the game starts with
void set_country(const std::string& code);       // the choice, at start and whenever it changes
void install_country(Machine& m);                // once the game's code is running
void country_between_frames(Machine& m);         // call while no game code is running
}  // namespace gru
