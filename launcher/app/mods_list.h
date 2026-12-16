#pragma once
#include "layout.h"
#include <string>
#include <vector>

namespace gru_launcher {
// Installed mods are .tompack files in mods/. Until the mod system reads manifests, the list shows file names.
inline std::vector<std::string> list_mod_files(const Layout& l) {
    std::vector<std::string> out; std::error_code ec;
    for (auto& e : std::filesystem::directory_iterator(l.mods(), ec)) if (e.path().extension() == ".tompack") out.push_back(e.path().filename().string());
    return out;
}
}  // namespace gru_launcher
