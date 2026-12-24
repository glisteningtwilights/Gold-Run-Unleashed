// The game's files from before Unity 5.5 (2016 and 2017) and from Unity 2018 and 2019 (2019 to 2022), with the objects a side world is made of laid out as in the versions of 2023, so that everything else has to know only those.
#pragma once
#include "unity_data.h"
#include <map>
#include <set>

namespace gru_launcher {

struct Older { Bytes bytes; UnityFile f; std::map<int64_t, std::string> classes; std::set<int64_t> known, odd; };   // classes: of the script objects; known: those of them that were brought up to date; odd: those that are laid out in another way than any known one
using ClassOf = std::function<std::string(const std::string& file, int64_t id)>;                              // the name of a script; file as in `others`, or "" for the same one
using PrefabAt = std::function<int64_t(const std::string& path)>;                                              // the number of a prefab in the same file; 0: not there
Older bring_up_to_date(const Bytes& file, const UnityFile& f, const ClassOf& class_of, const PrefabAt& prefab_at = {});

// Where a piece of a run (as the current game has it, from its name on) has the numbers of prefabs, also those in its boxes of power-ups.
std::vector<size_t> prefab_numbers(const Bytes& piece);

}  // namespace gru_launcher
