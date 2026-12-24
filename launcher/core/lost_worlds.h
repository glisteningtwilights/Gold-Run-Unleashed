// Side worlds the current game no longer has: takes one out of an older version and adds it to the current one, next to the worlds that are there.
// The current game's own objects are the pattern for everything (a prefab is a copy of one that works the same way), so that all scripts have what today's code expects.
#pragma once
#include "unity_data.h"
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace gru_launcher {

struct NewPart { std::string path; Bytes mesh, place; std::string paint; std::vector<Bytes> boxes; bool on = true; };   // path: in the prefab it is copied from; place: turned, moved, sized; paint: its material; boxes: what one runs into
struct NewPrefab { std::string name, like; int32_t id = 0, stock = 0; std::vector<NewPart> parts; };                    // id: the number by which pieces of runs refer to it; stock: how many are kept ready
struct NewPaint { std::string name, like, texture; std::map<std::string, Bytes> numbers; };
struct NewStage { std::string name; struct Pick { std::string piece; int32_t on = 0, weight = 0; }; struct Picks { std::vector<Pick> list; int32_t kind = 0; }; std::vector<Picks> picks; Bytes rest; };   // which pieces a stretch of the run is made of
struct NewPiece { std::string name; Bytes data; std::vector<std::pair<uint32_t, std::string>> follows; };   // follows: as in Follows, by name
struct Backdrop { std::string prefab; float follows = 0, off = 0; };
struct LostWorld {
    std::string name, key, like;                                         // "CandyWorld", "candyworld", and the world of the current game it is made after
    std::vector<float> air; std::vector<Backdrop> backdrops; std::string road; Bytes entrance;   // air: fog and how the ground bends
    std::vector<NewPrefab> prefabs; std::vector<NewPaint> paints; std::vector<Texture> textures; std::vector<NewPiece> pieces; std::vector<NewStage> stages;
    std::vector<std::string> music; std::map<std::string, std::vector<std::string>> events;       // the audio events it plays, and what those are made of that the current game does not have
};
Bytes pack(const LostWorld& w);
bool unpack(const Bytes& b, LostWorld& w);

struct LostKind { const char *world, *id, *name, *tag, *like, *like_tag; };   // the tag is what its prefabs have in their names
const std::vector<LostKind>& lost_kinds();

// The files of one version of the game, each read only once.
class GameFiles {
public:
    using Get = std::function<const Bytes&(const std::string&)>;
    struct One { const Bytes* bytes = nullptr; UnityFile f; std::map<int64_t, const UnityObject*> by; };
    struct At { std::string file; const One* in = nullptr; const UnityObject* o = nullptr; explicit operator bool() const { return o != nullptr; } const uint8_t* p() const { return in->bytes->data() + o->start; } size_t size() const { return o->size; } Bytes bytes() const { return Bytes(p(), p() + size()); } };
    explicit GameFiles(Get get) : get_(std::move(get)) {}
    const One* open(const std::string& file); At at(const std::string& file, int64_t id); At follow(const At& from, size_t offset);   // what it refers to there
    std::string script(const At& o);                                     // the class of a script object
private:
    Get get_; std::map<std::string, One> have_;
};

using Prefabs = std::map<std::string, std::vector<Part>>;                // as prefabs() gives them
struct NowGame { GameFiles& files; const Prefabs& prefabs; const std::map<std::string, std::set<std::string>>& pools; const std::map<std::string, int64_t>& materials; };   // the current one: everything is in resources.assets
using Report = std::function<void(const std::string&)>;

// `settings`: the file its settings are in; `parts`: the files that have prefabs in them; `other`: finds what is kept outside of those. False if something it needs is missing.
bool find_lost_world(const LostKind& kind, GameFiles& old, const std::string& settings, const std::set<std::string>& parts, const FindBytes& other, const NowGame& now, const Report& say, LostWorld& out);
bool add_lost_world(const LostWorld& w, const NowGame& now, Changes& changes, const Report& say);

using Follows = std::vector<std::pair<uint32_t, int64_t>>;                // where in a piece another one is named that may come after it, and which
Bytes piece_from_2020(const uint8_t* object, size_t size, Follows& follows);   // a piece of a run (all from its name on) as the current game has it; empty if it is not one
bool read_stage(const uint8_t* object, size_t size, bool now, const std::function<std::string(int64_t)>& piece, NewStage& out);
Bytes write_stage(const NewStage& s, const std::function<int64_t(const std::string&)>& piece);   // from its name on; empty if a piece is missing

}  // namespace gru_launcher
