// Where everything lives. One tidy folder next to the launcher; see docs/install-layout.md.
#pragma once
#include <filesystem>
#include <string>

namespace gru_launcher {

struct Layout {
    std::filesystem::path root;                                                        // the player's data: game, mods, saves, settings. The portable zip keeps it next to the launcher; the installed version keeps it in local app data
    std::filesystem::path program;                                                     // the folder holding GoldRunUnleashed.exe and runtime/ (empty: same as root)
    bool installed = false;                                                            // set up by the installer: updates are installed by the launcher itself
    std::filesystem::path program_dir() const { return program.empty() ? root : program; }
    std::filesystem::path runtime() const { return program_dir() / "runtime"; }                 // the game window program and its libraries
    std::filesystem::path game() const { return root / "game"; }                       // the player's APK and manifest
    std::filesystem::path apk() const { return game() / "base.apk"; }
    std::filesystem::path manifest() const { return game() / "manifest.json"; }
    std::filesystem::path unpacked() const { return game() / "unpacked"; }             // libraries and data taken from the APK; rebuilt on demand
    std::filesystem::path libs() const { return unpacked() / "lib"; }
    std::filesystem::path data() const { return unpacked() / "data"; }
    std::filesystem::path mods() const { return root / "mods"; }
    std::filesystem::path saves() const { return root / "saves"; }
    std::filesystem::path backups() const { return root / "backups"; }                 // the saves an import replaced; made when first needed
    std::filesystem::path settings() const { return root / "settings"; }
    std::filesystem::path logs() const { return root / "logs"; }
    std::filesystem::path cache() const { return root / "cache"; }
    std::filesystem::path player_exe() const { return runtime() / "GoldRun.exe"; }

    // Creates the folders (not game/unpacked). Returns false and sets `error` if the folder is not writable.
    bool create(std::string& error) const;
};

}  // namespace gru_launcher
