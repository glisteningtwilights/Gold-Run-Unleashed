#include "layout.h"

namespace gru_launcher {
bool Layout::create(std::string& error) const {
    std::error_code ec;
    for (const auto& p : {game(), mods(), saves(), settings(), logs(), cache()}) {
        std::filesystem::create_directories(p, ec);
        if (ec) { error = "cannot create " + p.string() + ": " + ec.message(); return false; }
    }
    return true;
}
}  // namespace gru_launcher
