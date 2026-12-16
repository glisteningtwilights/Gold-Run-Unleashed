// First-run install: takes the player's own APK bundle and unpacks what the runtime needs into game/. Nothing is downloaded; nothing leaves the folder.
#pragma once
#include "layout.h"
#include <functional>
#include <string>

namespace gru_launcher {

struct SupportedBuild { const char* version; const char* package; const char* il2cpp_sha256; };
const SupportedBuild& supported_build();

struct InstallStatus {
    bool installed = false;                // game/base.apk and game/unpacked are present and match the manifest
    std::string version, package, error;
};

using Progress = std::function<void(const std::string& step, double fraction)>;

// `source` is an .apkm / .xapk / .apks bundle (base APK plus the arm64 split), or a standalone APK that contains the arm64 libraries.
bool install_game(const Layout& l, const std::filesystem::path& source, const Progress& progress, std::string& error);
InstallStatus check_install(const Layout& l);
// Deletes game/unpacked and rebuilds it from game/base.apk (and the stored split) when something is missing.
bool repair_unpacked(const Layout& l, const Progress& progress, std::string& error);

}  // namespace gru_launcher
