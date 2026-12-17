// Finds installed mods, reads their manifests and keeps the load order and the on/off choices.
// A mod is either a .tompack file in mods/ (a zip with mod.json at its top) or a folder in mods/dev/ that is being built.
#pragma once
#include "layout.h"
#include <string>
#include <vector>

namespace gru_launcher {

struct ModInfo {
    std::string id, name, version, author, description;
    bool replaces_base = false;                 // the mod says it changes base game content
    std::vector<std::string> depends;
    std::filesystem::path path;                 // the .tompack file or the dev folder
    bool in_development = false;                // a folder in mods/dev
    bool enabled = false;
    std::string problem;                        // set when the mod cannot be used; it stays off
    std::string warning;                        // set when it can be used but something is off (a needed mod is missing or off)
    std::string icon_note;                      // the icon is too small or not a PNG
    std::vector<unsigned char> icon_png;        // the mod's own icon file, empty if it has none
};

// All mods, in load order (the first one loads first; mods lower down load later and win conflicts). New mods start switched off at the end.
std::vector<ModInfo> scan_mods(const Layout& l);
// Remembers the order and the on/off state in mods/load_order.json.
bool save_load_order(const Layout& l, const std::vector<ModInfo>& mods, std::string& error);
// Switching a mod on needs it to be usable. Returns false (and leaves it off) otherwise.
bool set_enabled(std::vector<ModInfo>& mods, size_t index, bool on);
// Moves one mod up (-1) or down (+1) the order.
bool move_mod(std::vector<ModInfo>& mods, size_t index, int direction);
// Recomputes the warnings that depend on the other mods (missing or switched-off dependencies, wrong order).
void check_dependencies(std::vector<ModInfo>& mods);
// Reads a manifest from JSON text; returns an empty problem string when it is valid. Exposed for the authoring tools.
std::string parse_manifest(const std::string& json_text, ModInfo& out);

}  // namespace gru_launcher
