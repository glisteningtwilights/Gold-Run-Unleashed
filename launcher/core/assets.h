// The Assets tab: looks taken from other versions of the game that the player has an APK of. Only what can be used is copied out, to assets/<version>/; the player's own game file is never changed.
#pragma once
#include "layout.h"
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace gru_launcher {

struct AssetKind { std::string id, category, name; std::vector<std::string> needed, extra; };   // the textures it consists of; it can be used if all the needed ones are there
const std::vector<AssetKind>& asset_kinds();                                         // everything that can be swapped, category by category

inline const std::string kCityAsset = "city";                                        // the first world's look. Chosen on the Events tab, so it is not among asset_kinds()
struct AssetSource { std::string version; std::set<std::string> assets; std::string city; };   // one imported version and the ids found in it; city: what its city looks like, "" if it has none that can be used
std::vector<AssetSource> asset_sources(const Layout& l);                             // newest version first
bool import_assets(const Layout& l, const std::filesystem::path& apk, const std::function<void(const std::string&, double)>& progress, std::string& version, std::string& error);
bool remove_assets(const Layout& l, const std::string& version, std::string& error);

using AssetChoices = std::map<std::string, std::string>;                             // asset id -> version; not listed: the current game's
AssetChoices load_asset_choices(const Layout& l);                                    // without those whose version is gone
bool save_asset_choices(const Layout& l, const AssetChoices& c, std::string& error);

// Makes cache/assets.apk, which the player reads the game's data from instead of the player's APK. `out` stays empty when everything is as in the current game.
// `c` may have kCityAsset in it as well.
bool build_assets(const Layout& l, const AssetChoices& c, std::filesystem::path& out, std::string& error);

struct ApkInfo { std::string package, version; };
ApkInfo read_manifest(const std::vector<unsigned char>& android_manifest);           // AndroidManifest.xml in its binary form; empty fields if it cannot be read
bool version_newer(const std::string& a, const std::string& b);

}  // namespace gru_launcher
