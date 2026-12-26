// The debug menu's cheats: balances and the score multiplier, changed through the game's own code.
#pragma once
#include <array>

namespace gru {
// id_field: where TtgrCurrencyManager keeps the currency's id. The others are numbers in the player's data (TtgrUser): the field's name, its size and its range.
struct CheatItem { const char* name; const char* id_field; const char* user_field = nullptr; bool wide = false; long long least = 0, most = 999999999; };
inline constexpr std::array<CheatItem, 10> kCheatItems{{
    {"Gold Bars", "GoldBarCurrencyId"}, {"Diamonds", "DiamondCurrencyId"}, {"Dynamite", "DynamiteCurrencyId"}, {"Event Tokens", "TokenCurrencyId"},
    {"Magnet Tokens", "MagnetCurrencyId"}, {"Helmet Tokens", "HelmetCurrencyId"}, {"Plane Tokens", "PlaneCurrencyId"}, {"Double Bar Tokens", "DoublerCurrencyId"}, 
    {"Multiplier", nullptr, "Multiplier", false, 1, 9999}, {"High Score", nullptr, "HighScore", true, 0, 999999999999}}};
struct CheatGroup { const char* name; int first, count; };   // how the Statistics tab lists them
inline constexpr std::array<CheatGroup, 3> kCheatGroups{{{"Currency", 0, 4}, {"Upgrades", 4, 4}, {"Other", 8, 2}}};
using CheatValues = std::array<long long, kCheatItems.size()>;   // -1: not readable (the game is still starting, or has no such thing)
}  // namespace gru
