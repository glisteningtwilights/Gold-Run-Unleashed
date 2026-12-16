#include "mods_create.h"
#include <fstream>
#include <nlohmann/json.hpp>

namespace gru_launcher {
namespace fs = std::filesystem;

bool valid_mod_id(const std::string& id) {
    size_t dot = id.find('.'); if (dot == std::string::npos || dot == 0 || dot + 1 >= id.size() || id.find('.', dot + 1) != std::string::npos) return false;
    for (char c : id) if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.')) return false;
    return true;
}

bool create_mod_template(const Layout& l, const NewMod& m, fs::path& created, std::string& error) {
    if (!valid_mod_id(m.id)) { error = "The id must look like yourname.modname, using lowercase letters, numbers and underscores."; return false; }
    fs::path dir = l.mods() / "dev" / m.id; std::error_code ec;
    if (fs::exists(dir)) { error = "A mod with that id already exists in mods/dev."; return false; }
    fs::create_directories(dir / "scripts", ec); if (ec) { error = "Could not create " + dir.string() + ": " + ec.message(); return false; }
    nlohmann::json j = {{"id", m.id}, {"name", m.name.empty() ? m.id : m.name}, {"version", "0.1.0"}, {"author", m.author}, {"description", m.description},
                        {"api", 1}, {"depends", nlohmann::json::array()}, {"replaces_base", false}, {"icon", "icon.png"}, {"scripts", {"scripts/main.lua"}}};
    std::ofstream(dir / "mod.json") << j.dump(2) << "\n";
    std::ofstream(dir / "scripts" / "main.lua") << "-- " << (m.name.empty() ? m.id : m.name) << "\n-- Scripts run in a sandbox. See the modding guide for what is available.\n";
    std::ofstream(dir / "README.txt") << "Put a 128x128 (or larger) icon.png next to mod.json.\nEdit mod.json to describe your mod. Use your own mod id as the prefix for anything you add, and base: for the game's own things.\n";
    created = dir; return true;
}
}  // namespace gru_launcher
