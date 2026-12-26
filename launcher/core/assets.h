// The Assets tab: looks taken from other versions of the game that the player has an APK of. Only what can be used is copied out, to assets/<version>/; the player's own game file is never changed.
#pragma once
#include "layout.h"
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace gru_launcher {

struct AssetKind { std::string id, category, name; std::vector<std::string> needed, extra; bool ours = true; };   // needed, extra: textures; ours: the current game has one as well
struct AssetLook { std::string id, category, name; bool named = true; size_t parts = 0; };   // scenery found in a version: a world, a home or a city theme; named: false if only the version it is from is known; parts: of how many models and recordings, for city themes and sounds
struct AssetSource {   // one imported version
    std::string version; std::set<std::string> assets; std::vector<AssetLook> looks;   // the ids of everything found in it, and the names of the scenery among them
    std::map<std::string, std::filesystem::path> pictures;                            // the game icon and the loading screen, those among the ids that are not part of the game's data
    std::filesystem::path apk; bool lost = false, old = false;                        // where its APK was; lost: it is not there now, and nothing of it can be used until it is found; old: imported by an earlier launcher, reading the APK again may give more
};
std::vector<AssetSource> asset_sources(const Layout& l);                             // newest version first
std::vector<AssetKind> asset_kinds(const std::vector<AssetSource>& sources);         // everything found, category by category
// `expected`: the version it has to be, for reading an APK again; empty for a new one.
bool import_assets(const Layout& l, const std::filesystem::path& apk, const std::string& expected, const std::function<void(const std::string&, double)>& progress, std::string& version, std::string& error);
bool remove_assets(const Layout& l, const std::string& version, std::string& error);

using AssetChoices = std::map<std::string, std::string>;                             // asset id -> version; not listed: the current game's, or for something it does not have, the newest
inline const std::string kQuestAsset = "quest";                                      // like kCityAsset: the id of the things that missions ask for
inline const std::string kCityAsset = "city", kNameOf = "name:";                     // two other entries: the id of the city theme in use, chosen on the Events tab, and "name:<version>" -> what the player called its city
AssetChoices load_asset_choices(const Layout& l);                                    // without those whose version was removed
bool save_asset_choices(const Layout& l, const AssetChoices& c, std::string& error);
std::string version_in_use(const std::vector<AssetSource>& sources, const AssetChoices& c, const AssetKind& a);   // "" for the current game's

struct CityTheme { std::string id, name; bool there; };                              // there: can be chosen
std::vector<CityTheme> city_themes(const std::vector<AssetSource>& sources);         // all that are known, the current game's first
std::vector<CityTheme> quest_items(const std::vector<AssetSource>& sources);         // the same for the things that missions ask for
const std::vector<std::string>& known_city_names();
bool side_world_there(const std::vector<AssetSource>& sources, const std::string& id);   // whether the game has it, or one of the versions does

inline const std::string kIcon = "game-icon", kLoading = "loading-screen";
struct OwnIcon { std::string id, name; };                                            // the current game brings more icons than the one it uses; chosen as "own:<id>" instead of a version
const std::vector<OwnIcon>& own_icons();
const OwnIcon* own_icon_in_use(const AssetChoices& c);                               // null if it is none of them
inline const std::string kOwnImage = "own:image";                                     // the loading screen chosen as a picture of the player's own
std::filesystem::path own_loading_file(const Layout& l);                              // our copy of it
bool keep_own_loading(const Layout& l, const std::filesystem::path& picture, std::string& error);   // PNG, JPEG or WebP
std::filesystem::path picture_in_use(const Layout& l, const std::string& id);        // the file of one of these two; empty for the current game's
bool city_has_snow(const Layout& l, const AssetChoices& c);                          // whether snow falls in the city theme in use

// Makes cache/assets.apk, which the player reads the game's data from instead of the player's APK. `out` stays empty when everything is as in the current game.
bool build_assets(const Layout& l, const AssetChoices& c, bool wide, std::filesystem::path& out, std::string& error);

struct ApkInfo { std::string package, version; };
ApkInfo read_manifest(const std::vector<unsigned char>& android_manifest);           // AndroidManifest.xml in its binary form; empty fields if it cannot be read
bool version_newer(const std::string& a, const std::string& b);

}  // namespace gru_launcher
