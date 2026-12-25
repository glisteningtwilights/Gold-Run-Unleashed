// Reads the files a Unity game keeps its assets in, across the engine versions the game has used, and swaps textures in the current game's data file.
#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace gru_launcher {

using Bytes = std::vector<uint8_t>;
using FindBytes = std::function<Bytes(const std::string& file, uint64_t offset, uint64_t size)>;   // finds part of a neighbouring file, for what is kept outside; empty if it is not there

struct Texture { std::string name; int width = 0, height = 0, format = 0, mips = 1; Bytes data; };   // format: Unity's own number for it; data: as the GPU gets it, or "crunched"

struct UnityObject { int64_t id = 0; uint64_t start = 0; uint32_t size = 0; int type = 0; uint64_t entry = 0; };   // start: from the beginning of the file; entry: where the list says so
struct ScriptKind { int32_t file = 0; int64_t script = 0; Bytes id, hash; };   // a kind of script object as a file describes it: which script (file: 0 for the same one, else 1 + the place in `others`), and two numbers of 16 bytes
struct UnityFile { std::vector<ScriptKind> scripts; std::vector<UnityObject> objects; std::vector<std::string> others; uint64_t data = 0; bool old = false; int engine = 0; };   // others: the files its objects refer to; data: where the objects begin; old: before Unity 5.5; engine: 5, 2017, 2018 ...
// The contents of one serialized file (format 14 to 22). Throws std::runtime_error if it is not one.
UnityFile read_unity_file(const uint8_t* file, size_t size);

// Reads a Texture2D object. False if the layout is not a known one.
bool read_texture(const uint8_t* object, size_t size, const FindBytes& other, Texture& out);
std::string texture_name(const uint8_t* object, size_t size);

// Turns a Mesh object of any known version into one for the current game. Only plain scenery, which from before Unity 5.5 has to be in Unity's packed form; empty otherwise.
Bytes convert_mesh(const uint8_t* object, size_t size, const FindBytes& other = {});
Bytes convert_mesh(const uint8_t* object, size_t size, const FindBytes& other, Bytes& place);   // one that bends, but has only one bone: how it is turned, moved and sized on that
bool repeat_places(Bytes& converted_mesh);                              // where on the picture each corner is counts for the second and third picture as well; false if it is packed
double mesh_share(const Bytes& mesh, const std::function<bool(int r, int g, int b)>& test);   // which part of a converted mesh's corners has a colour that passes the test; 0 if it has none
struct MeshLook { std::map<int, double> colours; float box[6] = {}; };   // colours: which share of the corners has it; box: middle and half size
MeshLook mesh_look(const Bytes& converted_mesh);
double colour_difference(const MeshLook& a, const MeshLook& b);          // 0 the same, 1 nothing in common

// A model as plain numbers, for putting several into one. Only from converted meshes with colours.
struct Matrix { float m[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}; Matrix operator*(const Matrix& b) const; Matrix inverse() const; };   // three rows of four
struct Shape { std::vector<float> places; std::vector<uint32_t> colours, corners; std::vector<float> picture = {}; };   // three numbers and one colour (red in the lowest byte) for each point; three points for each triangle; picture: where in its picture each point is, two numbers, or nothing at all
bool read_shape(const Bytes& converted_mesh, Shape& out, bool any = false);   // any: also one without colours, which is white then
std::vector<Shape> read_layers(const Bytes& converted_mesh);               // the same with its layers apart
void add_shape(Shape& to, const Shape& what, const Matrix& where);
Bytes make_mesh(const std::string& name, const std::vector<Shape>& layers);   // one layer for each material
struct Bend { Bytes bones; std::vector<float> share; std::vector<uint32_t> which; uint32_t switches = 0; };   // how a model bends: its bones as the engine writes them; for each point two bones, and how much each of them counts
bool read_bent(const uint8_t* object, size_t size, const FindBytes& other, Shape& out, Bend& bend);   // a Mesh object with bones; only one that is not packed, from Unity 2020 on
Bytes make_bent(const std::string& name, const std::vector<Shape>& layers, const Bend& bend);   // all layers with the same bones; `share` and `which` for all their points, one layer after another
inline Bytes make_mesh(const std::string& name, const Shape& shape) { return make_mesh(name, std::vector<Shape>{shape}); }

// The objects in a file that are not in another one, by name in small letters, with everything in them. A second one of the same name is "name~2".
struct Ref { std::string file; int64_t id = 0; };                       // file as in `others`, or "" for the same one
struct Part { std::string path; int64_t object = 0; uint64_t active = 0; bool on = true; Ref mesh, material; uint64_t painted = 0; Matrix place; int64_t bent = 0; };   // path: "" for the outer one, "/a/b#1" further in; active: where in the file it is switched on; mesh.id 0: shows none; painted: where the material's id is; place: within the outer one; bent: what draws a model with bones there, which is not in `mesh`
std::map<std::string, std::vector<Part>> prefabs(const Bytes& file, const UnityFile& f, const std::function<bool(const std::string&)>& wanted);

struct Clip { Bytes object, sound; };                                    // an AudioClip, which has been the same in all versions, and the recording it plays
bool read_clip(const uint8_t* object, size_t size, const FindBytes& other, Clip& out);
// What an audio event plays, by the path the game asks for it.
std::vector<std::string> music_paths(const uint8_t* object, size_t size);
Bytes with_music(const uint8_t* object, size_t size, const std::vector<std::string>& paths);   // the same event playing something else

// A data.unity3d: files packed into one, in compressed blocks.
class DataFile {
public:
    struct Node { uint64_t start, size; uint32_t flags; std::string name; };
    bool open(const std::filesystem::path& file, std::string& error);
    const std::vector<Node>& nodes() const { return nodes_; }
    Bytes read(uint64_t start, uint64_t size);                                         // from the unpacked contents
    void write(uint64_t start, const Bytes& data);                                     // same length, kept in memory until save()
    uint64_t append(const Bytes& data, uint64_t base);                                 // adds to the end, which makes the last file longer; returns where it is in the unpacked contents: a multiple of 16 from `base`, the start of the file that refers to it
    void place(const std::string& name, const Bytes& data);                            // a new file, or a new version of one, at the end; append() does not work after this
    void stretch(const std::string& name);                                             // makes a file reach to the end as well, over those behind it: it can then refer to what was added
    bool save(const std::filesystem::path& file, std::string& error);                  // untouched blocks are copied as they are
private:
    struct Block { uint64_t start, at; uint32_t size, packed; uint16_t flags; };
    const Bytes& block(size_t i);
    size_t block_of(uint64_t at) const;
    std::filesystem::path path_; std::string version_, engine_; uint32_t format_ = 0, flags_ = 0; uint64_t total_ = 0;
    std::vector<Block> blocks_; std::vector<Node> nodes_; std::map<size_t, Bytes> changed_; Bytes tail_, cached_; size_t cached_at_ = size_t(-1);
};

// What to change in the current game's data file.
struct Changes {
    std::vector<Texture> textures;                                       // take the place of those with the same name
    std::map<int64_t, Bytes> objects;                                    // whole objects of resources.assets, by id
    std::set<uint64_t> off;                                              // where to switch objects off: Part::active
    std::map<uint64_t, Bytes> spots;                                     // anything else to write over what is there, by its place in resources.assets
    struct Link { std::string in, from, to; }; std::vector<Link> links;  // settings that refer to other settings, by name
    std::map<std::string, Clip> clips;                                   // new recordings, by the path the game asks for them
    struct Fresh { int64_t id = 0, like = 0; Bytes object; Texture picture = {}; int kind = -1; }; std::vector<Fresh> fresh;   // more objects for resources.assets, each of the same kind as one that is there, or one of `kinds`; for textures also the picture
    std::vector<ScriptKind> kinds;                                       // scripts that no object uses so far
    std::map<std::string, int64_t> paths;                                // those among them that the game asks for by a path
};
const std::string kSoundFile = "unleashed.resource";                     // the new recordings; goes next to data.unity3d
// `missing` gets the names of what was not found, `sound` the contents of kSoundFile.
bool change_data(const std::filesystem::path& original, const Changes& changes, const std::filesystem::path& out, Bytes& sound, std::vector<std::string>& missing, std::string& error);

}  // namespace gru_launcher
