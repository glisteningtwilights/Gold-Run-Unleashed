// Reads the files a Unity game keeps its assets in, across the engine versions the game has used, and swaps textures in the current game's data file.
#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace gru_launcher {

using Bytes = std::vector<uint8_t>;

struct Texture { std::string name; int width = 0, height = 0, format = 0, mips = 1; Bytes data; };   // format: Unity's own number for it; data: as the GPU gets it, or "crunched"

struct UnityObject { int64_t id = 0; uint64_t start = 0; uint32_t size = 0; int type = 0; };   // start: from the beginning of the file
// The list of objects in one serialized file (format 14 to 22). Throws std::runtime_error if it is not one.
std::vector<UnityObject> list_objects(const uint8_t* file, size_t size);

// Reads a Texture2D object. `other` finds the bytes [offset, offset + size) of a neighbouring file by name, for textures kept outside. False if the layout is not a known one.
bool read_texture(const uint8_t* object, size_t size, const std::function<Bytes(const std::string&, uint64_t, uint64_t)>& other, Texture& out);
std::string texture_name(const uint8_t* object, size_t size);

// A data.unity3d: files packed into one, in compressed blocks.
class DataFile {
public:
    struct Node { uint64_t start, size; uint32_t flags; std::string name; };
    bool open(const std::filesystem::path& file, std::string& error);
    const std::vector<Node>& nodes() const { return nodes_; }
    Bytes read(uint64_t start, uint64_t size);                                         // from the unpacked contents
    void write(uint64_t start, const Bytes& data);                                     // same length, kept in memory until save()
    uint64_t append_to_last(const Bytes& data);                                        // makes the last file longer; returns where in that file the data starts
    bool save(const std::filesystem::path& file, std::string& error);                  // untouched blocks are copied as they are
private:
    struct Block { uint64_t start, at; uint32_t size, packed; uint16_t flags; };
    const Bytes& block(size_t i);
    size_t block_of(uint64_t at) const;
    std::filesystem::path path_; std::string version_, engine_; uint32_t format_ = 0, flags_ = 0; uint64_t total_ = 0;
    std::vector<Block> blocks_; std::vector<Node> nodes_; std::map<size_t, Bytes> changed_; Bytes tail_, cached_; size_t cached_at_ = size_t(-1);
};

// Replaces textures of the same name in the current game's data file. `missing` gets the names that were not found.
bool swap_textures(const std::filesystem::path& original, const std::vector<Texture>& textures, const std::filesystem::path& out, std::vector<std::string>& missing, std::string& error);

}  // namespace gru_launcher
