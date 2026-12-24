// The pieces a run is put together from: what stands, lies and drives where. Reads them from the first versions of the game and writes them for the current one.
#pragma once
#include "unity_data.h"

namespace gru_launcher {

struct Placed {   // kind: "Prop", "Obstacle", "MissionItemSpawnPoint", "Pickup" (number: its chance) or "DriveIn" (number: its speed), which moves its parts; last: the one of them that ends it
    std::string kind, prefab; int64_t group = 0; float x = 0, y = 0, z = 0, number = 0; int last = 0; std::vector<Placed> parts;
};
struct RunPiece { std::string name; std::vector<float> lanes; std::vector<Placed> things; };   // lanes: from where to where each of the three goes, six numbers each

using PrefabIds = std::map<int32_t, std::string>;                        // the numbers by which the pieces refer to prefabs
using ScriptName = std::function<std::string(const std::string& file, int64_t id)>;   // file as in `others`, or "" for the same one

// Reads a piece as versions around 1.2.2 have it, each thing in an object of its own. False if it is not one or has something else in it.
bool read_old_piece(const Bytes& file, const UnityFile& f, const std::map<int64_t, const UnityObject*>& by, const UnityObject& piece, const ScriptName& script, const PrefabIds& ids, RunPiece& out);

std::set<int32_t> prefabs_in_piece(const uint8_t* object, size_t size);  // of the current game; empty if it is not a piece
// The current game's piece laid out like the old one. What only the current game has in it (tokens, things for missions, power-ups) takes the place of bars of gold, which can always be reached.
// `length`: how long a prefab is. Empty if something in the old one has no number in `ids`.
Bytes lay_out(const Bytes& now, const RunPiece& old, const std::map<std::string, int32_t>& ids, const std::function<float(const std::string&)>& length);

}  // namespace gru_launcher
