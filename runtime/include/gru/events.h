// The game's limited-time events, run locally. On a phone a settings text from the publisher's servers switches them on; here the player's choice in the launcher does,
// with settings written by this project. Nothing is downloaded: the events themselves are in the player's own copy of the game.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gru {
class Machine;

// Event names as the launcher passes them: "lava-escape", "relic-rush". Unknown names are ignored.
std::vector<std::string> split_event_list(const std::string& comma_separated);
// The settings text for the chosen events at `now_ms` (UTC, Unix time). Empty if there is nothing to switch on. An event lasts from Monday to Monday (UTC) and then
// starts again as a new one; events that share a slot in the game take turns by the week.
std::string event_settings(const std::vector<std::string>& events, int64_t now_ms);
// Hands the settings to the game, and only to its event managers: the rest of the game would otherwise read everything the text leaves out as switched off.
// Call once the game's own code is running but before it asks for its settings. Returns false (and the events stay off) if this is not the expected game build.
bool install_events(Machine& m, const std::vector<std::string>& events);
const std::string& active_event_settings();   // what the game is given when it asks; empty until installed
}  // namespace gru
