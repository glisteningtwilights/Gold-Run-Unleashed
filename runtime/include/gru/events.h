// The game's limited-time events and world choices, run locally. On a phone a settings text from the publisher's servers switches events on; here the player's plan from the
// launcher does, with settings written by this project. Nothing is downloaded: the events and worlds are in the player's own copy of the game.
#pragma once
#include <cstdint>
#include <optional>
#include <set>
#include <string>

namespace gru {
class Machine;

// What the plan (the launcher's settings/events.json) comes to at a given moment.
struct EventSettings {
    std::string text;                 // for the game; empty if no event is on
    std::set<std::string> managers;   // the game classes that may read it
    std::optional<std::set<std::string>> side_worlds;   // the worlds behind the special gates, taking turns; empty: no such gates; not set: the game's own choice
    bool arena = false;               // Arena Wipeout
    bool soccer = false;              // soccer pitches along the way
    std::string soccer_rate;          // "rare", "some" or "often" (whenever the game picks one)
    std::string fireworks_rate;       // the same for streets with boxes of fireworks; empty: none
    bool carnival_props = false, carnival_event = false;   // Carnival decorations in every world; the event of that name
};
// An event lasts as many days as the plan says from the moment it was chosen, and then starts again as a new one. A broken or empty plan switches nothing on.
// `shop_packs` is the shop's list (see offers.h), which travels in the same text; empty if there is no shop.
EventSettings event_settings(const std::string& plan_json, int64_t now_ms, const std::string& shop_packs = {});
// Hands the settings to the game, and only to the managers named above: the rest of the game would otherwise read everything the text leaves out as switched off.
// Call once the game's own code is running but before it asks for its settings.
void install_events(Machine& m, const std::string& plan_json);
void stop_boss_snow(Machine& m);   // the boss fight is a world of its own that brings its own snow, whatever the city looks like
void events_between_frames(Machine& m);   // finishes what needs the game's own code; call while no game code is running
const std::string& active_event_settings();   // what the game is given when it asks; empty until installed
std::string pass_event_id();                  // the Lava Escape or Relic Rush that is on now; empty if neither
}  // namespace gru
