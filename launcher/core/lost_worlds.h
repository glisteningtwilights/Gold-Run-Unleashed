// Side worlds the current game no longer has: takes one out of an older version and adds it to the current one, next to the worlds that are there.
// The current game's own objects are the pattern for everything (a prefab is a copy of one that works the same way), so that all scripts have what today's code expects.
#pragma once
#include "older.h"
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace gru_launcher {

struct NewLink { uint32_t at = 0; int kind = 0, part = 0, index = 0; std::string name; };   // where a script object refers to something: Unity's number for its kind; which part of the prefab it is on, and which of several there; or, with a name, a material or script object of the game
struct NewScript { std::string kind; Bytes data; std::vector<NewLink> links; };           // kind: its class, or '#' and Unity's number if it is something of the engine; data: all from its name on, or behind the thing it is on
struct NewPart { std::string path, name; Bytes mesh, place; std::string paint; std::vector<Bytes> boxes; bool on = true; int32_t layer = 0, tag = 0; std::vector<NewScript> scripts; };   // path: in the prefab it is copied from; name: as written there, for what is built from its parts; place: turned, moved, sized; paint: its material; boxes: what one runs into
struct NewPrefab { std::string name, like; int32_t id = 0, stock = 0; std::vector<NewPart> parts; std::map<std::string, std::string> sounds; Bytes room; };                    // like: the one it is a copy of; if there is none, it is built from its parts; id: the number by which pieces of runs refer to it; stock: how many are kept ready; sounds: which audio event of the other one becomes which; room: how much it takes up, three numbers, by which the game tells when one is past it; empty: as much as the other one
struct NewSound { std::string name, like; Bytes data; std::vector<std::pair<uint32_t, std::string>> links; std::vector<std::pair<std::string, std::string>> paths; };   // an audio event. data: all from its name on, with the places in it that refer to something with a name; if that cannot be read any more it is a copy of `like`; paths: what it plays now, and what that was called
struct NewPaint { std::string name, like; int32_t order = 0; std::map<std::string, Bytes> numbers; std::map<std::string, std::pair<std::string, Bytes>> pictures; };   // order: when it is drawn; pictures: by their place in the material, with how they are laid on
struct NewStage { std::string name; struct Pick { std::string piece; int32_t on = 0, weight = 0; }; struct Picks { std::vector<Pick> list; int32_t kind = 0; }; std::vector<Picks> picks; Bytes rest; };   // which pieces a stretch of the run is made of
struct NewPiece { std::string name; Bytes data; std::vector<std::pair<uint32_t, std::string>> follows; };   // follows: as in Follows, by name
struct Backdrop { std::string prefab; float follows = 0, off = 0; };
struct LostWorld {
    std::string name, key, like;                                         // "CandyWorld", "candyworld", and the world of the current game it is made after
    std::vector<float> air; std::vector<Backdrop> backdrops; std::string road; Bytes entrance, rules; int32_t ride = 0; std::string vehicle, floor; Bytes floor_data, camera, change;   // air: fog and how the ground bends; rules: whether the road shows, the subways are cleared, one looks back, the robber is there, on which board one rides, and where one falls to; ride: whose movements it needs; vehicle: which of the prefabs is for that; floor: the shape of the road, which also says how its picture is laid on, with everything about it if the current game has no such one; camera: 18 numbers on how it follows; change: from where to where, counted from the way out, light, air and camera turn into the next world's (when that is done, this one is cleared away)
    std::vector<NewPrefab> prefabs; std::vector<NewPaint> paints; std::vector<Texture> textures; std::map<std::string, Bytes> script_ids; std::vector<NewPiece> pieces; std::vector<NewStage> stages;
    std::vector<std::string> music; std::map<std::string, std::vector<std::string>> events;       // the audio events it plays, and what those are made of that the current game does not have
    NewScript controller;                                                // what does the special things in it, such as the haze under water; no kind: nothing special
    std::vector<NewSound> sounds;                                        // audio events the current game has lost
    std::map<int32_t, int32_t> instead;                                  // not a world, but things of the city's own in an older version: the numbers of the current game's prefabs and of those that stand in the city instead
};
Bytes pack(const LostWorld& w);
bool unpack(const Bytes& b, LostWorld& w);

// What one can ride on in a side world: the RunnerTrigger that starts it, WorldConfig.BoardingWorldType (-1: any), the PropType, the vehicle's prefab, and the world of the current game that is the pattern. On foot it is Santa's Village.
struct Ride { int trigger, board, prop; const char *vehicle, *like, *name; bool known; };   // known: false for what cannot be brought back yet
const std::vector<Ride>& rides();
struct LostKind { std::string world, name; std::map<std::string, std::string> things; int32_t number = 0; std::string own = ""; };   // "CandyWorld", "Candy"; things: only these prefabs, each with the one of the current game whose place it takes; number: or only one, which the current game's runs in that world still ask for by this number; own: the id of a world the current game has as well, of which this is the older version
struct WhereThings { std::map<int32_t, std::set<std::string>> by_number; std::map<std::string, std::set<std::string>> by_name; };   // the files that have the prefab with a number, or a vehicle

// The files of one version of the game, each read only once.
class GameFiles {
public:
    using Get = std::function<const Bytes&(const std::string&)>;
    struct One { const Bytes* bytes = nullptr; UnityFile f; std::map<int64_t, const UnityObject*> by; Older older; bool old = false; };   // old: from before Unity 5.5, and read from `older`
    struct At { std::string file; const One* in = nullptr; const UnityObject* o = nullptr; explicit operator bool() const { return o != nullptr; } const uint8_t* p() const { return in->bytes->data() + o->start; } size_t size() const { return o->size; } Bytes bytes() const { return Bytes(p(), p() + size()); } };
    explicit GameFiles(Get get) : get_(std::move(get)) {}
    const One* open(const std::string& file); At at(const std::string& file, int64_t id); At follow(const At& from, size_t offset);   // what it refers to there
    std::string script(const At& o);                                     // the class of a script object
private:
    std::string class_in(const std::string& file, int64_t id);
    Get get_; std::map<std::string, One> have_; std::map<std::string, std::map<int64_t, std::string>> names_;
};

std::map<std::string, std::pair<int32_t, int64_t>> resource_paths(const Bytes& file, const UnityFile& f);   // what can be loaded by path: which file (0: this one, else the one with that number in its list) and which object in it

using Prefabs = std::map<std::string, std::vector<Part>>;                // as prefabs() gives them
struct NowGame { GameFiles& files; const Prefabs& prefabs; const std::map<std::string, std::set<std::string>>& pools; const std::map<std::string, int64_t>& materials; };   // the current one: everything is in resources.assets
using Report = std::function<void(const std::string&)>;

// `settings`: the file its settings are in; `other`: finds what is kept outside of the files. False if it is not a side world (those have a way in of their own) or something it needs is missing.
bool find_lost_world(const LostKind& kind, GameFiles& old, const std::string& settings, const WhereThings& parts, const FindBytes& other, const NowGame& now, const Report& say, LostWorld& out);
// `event` under the name `as`, with its recordings moved to `folder` ("": where they were). What it plays is found separately.
bool take_sound(GameFiles& old, const GameFiles::At& event, const std::string& as, const std::string& folder, const NowGame& now, NewSound& out);
bool take_paint(GameFiles& old, const GameFiles::At& paint, const FindBytes& other, const NowGame& now, LostWorld& w);   // a material with its pictures, unless the current game has it
void widen_lost_world(LostWorld& w);   // for Widescreen Patches: what was made for the width of a phone goes on to both sides
bool add_lost_world(const LostWorld& w, const NowGame& now, Changes& changes, const Report& say);

using Follows = std::vector<std::pair<uint32_t, int64_t>>;                // where in a piece another one is named that may come after it, and which
Bytes piece_from_2020(const uint8_t* object, size_t size, Follows& follows);   // a piece of a run (all from its name on) as the current game has it; empty if it is not one
bool read_stage(const uint8_t* object, size_t size, bool now, const std::function<std::string(int64_t)>& piece, NewStage& out, bool early = false);   // early: from 2017 or 2018, which had other lists
Bytes write_stage(const NewStage& s, const std::function<int64_t(const std::string&)>& piece);   // from its name on; empty if a piece is missing

}  // namespace gru_launcher
