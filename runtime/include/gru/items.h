// The debug menu's Items tab: the characters (skins are characters of their own), bikes and skateboards, and which the player has.
#pragma once
#include <array>
#include <string>
#include <vector>

namespace gru {
struct Item { std::string id, name; bool owned = false; };
inline constexpr int kItemKinds = 3;
inline constexpr const char* kItemKindNames[kItemKinds] = {"Characters", "Bikes", "Skateboards"};
using ItemState = std::array<std::vector<Item>, kItemKinds>;
}  // namespace gru
