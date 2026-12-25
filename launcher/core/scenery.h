// Finds which worlds, homes and city themes look different in another version of the game. There are no lists of pieces: the game itself says which scenery belongs to which world.
#pragma once
#include "lost_worlds.h"
#include "runs.h"
#include "unity_data.h"
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace gru_launcher {

struct Sky { std::vector<int> colours; float wide = 1, from = 0; };         // from the horizon up: 16 colours, and which stretch of them shows
struct SceneryPart { std::string prefab, path; Bytes mesh; Sky sky; std::vector<std::string> layers = {}; bool own = false; std::vector<float> place = {}; };   // path as in Part; neither mesh nor sky: to be switched off; layers: the materials of the mesh's further layers, by name; own: of all its layers, and the mesh that is there now stays for others; place: how it stands in what is around it, as the engine has it: a turn (4 numbers), a place (3), a size (3)
struct SceneryLook {
    std::string id, category, name;                                       // "city-halloween", "City themes", "Halloween"
    std::vector<SceneryPart> parts;
    std::string world; std::vector<float> fog;                            // for worlds: the name of its settings, and the fog in them: a colour, and from where to where
    float view = 0;                                                       // for worlds: how many metres ahead the road is put together; 0: as now
    std::vector<RunPiece> pieces; std::vector<Texture> textures;           // for worlds: how the runs there are laid out, and its road
    std::vector<std::string> events, music; std::map<std::string, Clip> clips;   // audio events that play something else, what they play, and the recordings themselves
    std::shared_ptr<LostWorld> lost;                                      // a whole side world the current game does not have, or some of what it consists of
};
const std::string kSideWorld = "side-";                                  // in front of a lost side world's key
const std::string kTunnel = "tunnel-";                                    // in front of a world that lacks only its big tunnel
const std::string kSounds = "sounds-";                                    // in front of what is only heard
const std::string kQuest = "quest-", kWinterQuest = "quest-christmas";      // in front of every set of twelve things that missions ask for; the second one is what the current game has
struct QuestSet { std::string name; std::string pictures[2]; };           // pictures: what two of its icons are called, in small letters; no other set has both
const std::vector<QuestSet>& quest_sets();                                // all that are known, the current game's first
const std::string kCity = "city-", kWinterCity = "city-christmas";        // the first one stands in front of every city theme; the second one is what the current game has

class Scenery {
public:
    Scenery(); ~Scenery();
    bool open(const std::filesystem::path& data, std::string& error);     // the current game
    void read(const std::string& name, const Bytes& file, const UnityFile& f);                                                   // each file of the other version ...
    std::vector<SceneryLook> compare(const std::string& version, const std::function<Bytes(const std::string&)>& whole);         // ... and then what is different in it
    bool apply(const SceneryLook& look, Changes& changes, bool wide) const;   // false if a lost world cannot be put into this game; wide: with more to both sides, for Widescreen Patches
    std::function<void(const std::string&)> report;                       // for the tests: why something was taken or not
private:
    void widen_look(SceneryLook& look, Changes& changes) const;
    struct Data; std::unique_ptr<Data> d;
};

}  // namespace gru_launcher
