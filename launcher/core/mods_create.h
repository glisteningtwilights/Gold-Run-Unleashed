// Starts a new mod: a folder with a manifest, a script stub and a readme, ready to edit. Loose folders under mods/dev/ load like installed mods.
#pragma once
#include "layout.h"
#include <string>

namespace gru_launcher {

struct NewMod { std::string id; std::string name; std::string author; std::string description; };

// ids look like "yourname.coolmod": lowercase letters, digits and underscores, one dot.
bool valid_mod_id(const std::string& id);
bool create_mod_template(const Layout& l, const NewMod& m, std::filesystem::path& created, std::string& error);

}  // namespace gru_launcher
