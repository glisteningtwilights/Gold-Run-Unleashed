// The log of the run before is kept under its date instead of being written over.
#pragma once
#include <sys/stat.h>
#include <algorithm>
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

namespace gru {
// Gives the log at `log` the date and time it was last written to as part of its name (player.log -> player-2026-12-24_17-09-31.log), and deletes the oldest of those until `keep` are left.
inline void keep_old_logs(const std::string& log, size_t keep) {
    namespace fs = std::filesystem; std::error_code ec; const fs::path now(log); const std::string stem = now.stem().string() + "-", end = now.extension().string();
    struct stat s{}; if (::stat(log.c_str(), &s) == 0 && s.st_size > 0) {
        char when[32]; const std::time_t t = s.st_mtime; const std::tm* local = std::localtime(&t); if (local && std::strftime(when, sizeof when, "%Y-%m-%d_%H-%M-%S", local)) {
            const fs::path old = now.parent_path() / (stem + when + end); fs::rename(now, old, ec); if (ec) fs::copy_file(now, old, fs::copy_options::overwrite_existing, ec); }   // a copy if another program holds on to it
    }
    std::vector<fs::path> all; for (fs::directory_iterator i(now.has_parent_path() ? now.parent_path() : fs::path("."), ec), none; !ec && i != none; i.increment(ec)) {
        const std::string n = i->path().filename().string(); if (n.size() == stem.size() + 19 + end.size() && n.compare(0, stem.size(), stem) == 0 && n.compare(n.size() - end.size(), end.size(), end) == 0) all.push_back(i->path()); }
    std::sort(all.begin(), all.end()); for (size_t i = 0; i + keep < all.size(); i++) fs::remove(all[i], ec);
}
}  // namespace gru
