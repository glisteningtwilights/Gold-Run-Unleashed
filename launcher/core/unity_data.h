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

struct Texture { std::string name; int width = 0, height = 0, format = 0, mips = 1; Bytes data; };   // format: Unity's own number for it; data: as the GPU gets it, or "crunched"

struct UnityObject { int64_t id = 0; uint64_t start = 0; uint32_t size = 0; int type = 0; uint64_t entry = 0; };   // start: from the beginning of the file; entry: where the list says so
struct UnityFile { std::vector<UnityObject> objects; std::vector<std::string> others; uint64_t data = 0; bool old = false; };   // others: the files its objects refer to; data: where the objects begin; old: before Unity 5.5
// The contents of one serialized file (format 14 to 22). Throws std::runtime_error if it is not one.
UnityFile read_unity_file(const uint8_t* file, size_t size);

// Reads a Texture2D object. `other` finds the bytes [offset, offset + size) of a neighbouring file by name, for textures kept outside. False if the layout is not a known one.
bool read_texture(const uint8_t* object, size_t size, const std::function<Bytes(const std::string&, uint64_t, uint64_t)>& other, Texture& out);
std::string texture_name(const uint8_t* object, size_t size);

// Turns a Mesh object of any known version into one for the current game. Only plain scenery, which from before Unity 5.5 has to be in Unity's packed form; empty otherwise.
Bytes convert_mesh(const uint8_t* object, size_t size);
double mesh_share(const Bytes& mesh, const std::function<bool(int r, int g, int b)>& test);   // which part of a converted mesh's corners has a colour that passes the test; 0 if it has none
// The mesh that each named object in a file shows itself. Names are in small letters: "name", or "outer/name" for an object directly in another. -> (file as in `others`, or "" for this one; the mesh's id).
struct MeshRef { std::string file; int64_t id = 0; };
std::map<std::string, MeshRef> shown_meshes(const Bytes& file, const UnityFile& f, const std::set<std::string>& names);

// A data.unity3d: files packed into one, in compressed blocks.
class DataFile {
public:
    struct Node { uint64_t start, size; uint32_t flags; std::string name; };
    bool open(const std::filesystem::path& file, std::string& error);
    const std::vector<Node>& nodes() const { return nodes_; }
    Bytes read(uint64_t start, uint64_t size);                                         // from the unpacked contents
    void write(uint64_t start, const Bytes& data);                                     // same length, kept in memory until save()
    uint64_t append(const Bytes& data, uint64_t base);                                 // adds to the end, which makes the last file longer; returns where it is in the unpacked contents: a multiple of 16 from `base`, the start of the file that refers to it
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
    std::vector<Texture> textures;                                     // take the place of those with the same name
    std::map<std::string, Bytes> meshes;                               // object, named as for shown_meshes() -> what it is to show
    std::vector<std::string> hide;                                     // objects to switch off, named the same way
    struct Link { std::string in, from, to; }; std::vector<Link> links;   // settings that refer to other settings, by name
};
// `missing` gets the names of what was not found.
bool change_data(const std::filesystem::path& original, const Changes& changes, const std::filesystem::path& out, std::vector<std::string>& missing, std::string& error);

}  // namespace gru_launcher
